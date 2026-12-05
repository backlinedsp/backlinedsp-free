#pragma once

// Captura de la ventana del editor de un plugin para su miniatura (WS-086 b, ADR-0009 decisión 1). En main y sólo con
// la ventana visible y sin minimizar: capturar una ventana oculta devuelve negro en los 6 editores del spike y deja el
// hilo main al 91-104 % de un núcleo hasta que se vuelve a mostrar (hallazgo 1), así que con la ventana oculta no se
// llama a ninguna API de captura. En Windows, PrintWindow(PW_CLIENTONLY | PW_RENDERFULLCONTENT) sobre un DIB de 32
// bits: el único método que dio la imagen correcta con Direct2D, GDI, OpenGL, VST3 y CLAP. Main no copia píxeles: el
// DIB pasa en propiedad (CapturedFrame::owner) al hilo de trabajo del almacén, que recorta la barra de host y lo
// libera. WS-243 (macOS, EditorCapture_mac.mm): la vista del editor se dibuja a sí misma en un mapa de bits propio
// (`-[NSView displayRectIgnoringOpacity:inContext:]`, como `cacheDisplayInRect:toBitmapImageRep:`), en el motor y
// sin el permiso de «Grabación de pantalla». Lo que dibuja con Metal u OpenGL no sale: Blank. Linux: Unsupported.
// Sin cabeceras de JUCE ni del SO. No es API pública.

#include <cstddef>
#include <cstdint>
#include <memory>

namespace backlinedsp::plugins_detail
{
/// Píxeles capturados, BGRA de 8 bits de arriba abajo (alfa sin significado). `pixels` vive mientras viva `owner`.
/// Se puede leer y destruir en cualquier hilo. @thread any @owner `owner` (compartido) @blocking no
struct CapturedFrame
{
    int width = 0;  ///< píxeles físicos, ya sin la barra de host
    int height = 0; ///< filas útiles desde `pixels`
    std::size_t stride = 0;
    const std::uint8_t* pixels = nullptr;
    std::shared_ptr<void> owner; ///< el DIB (HBITMAP) en Windows, el búfer en macOS; se libera al soltarlo

    [[nodiscard]] bool valid() const noexcept
    {
        return pixels != nullptr && width > 0 && height > 0 && stride >= static_cast<std::size_t>(width) * 4;
    }
};

/// Por qué no hay imagen. @thread any @owner valor @blocking rt
enum class CaptureStatus : std::uint8_t
{
    Ok,
    NoWindow,   ///< el handle es nulo o ya no es una ventana
    Hidden,     ///< la ventana no está visible: no se captura (hallazgo 1)
    Minimized,  ///< minimizada: tampoco
    Empty,      ///< área cliente vacía (o sólo la barra de host)
    Failed,     ///< la API de captura falló
    Blank,      ///< WS-120: ningún método dio una imagen con contenido (negra o de un solo color): no se guarda
    Unsupported ///< sin captura en este sistema todavía (Linux)
};

/// Texto de CaptureStatus ("ok", "hidden"…) para logs y tests. @thread any @owner valor @blocking rt
const char* toString(CaptureStatus status) noexcept;

/// Método de captura (WS-120), en el orden en que se prueban; máscara de bits en `captureEditorWindowWith`.
/// @thread any @owner valor @blocking rt
enum class CaptureMethod : std::uint8_t
{
    None = 0,
    PrintWindow =
        1, ///< PrintWindow(PW_CLIENTONLY | PW_RENDERFULLCONTENT): con marco funciona; sin marco puede salir negro
    PrintWindowWhole = 2, ///< PrintWindow(PW_RENDERFULLCONTENT) de la ventana entera y recorte al área cliente
    Children = 4,         ///< PrintWindow(PW_RENDERFULLCONTENT) de cada ventana hija visible, compuestas en su sitio
    ScreenBlt = 8,        ///< BitBlt del escritorio sobre el área cliente: sólo con la ventana en pantalla y sin tapar
    ViewCache = 16        ///< macOS (WS-243): la vista, sus subvistas y sus capas se dibujan en un mapa de bits propio
};

/// Todos los métodos. Cada sistema sólo prueba los suyos (Windows los cuatro primeros, macOS ViewCache).
inline constexpr std::uint8_t kAllCaptureMethods = 31;

/// Texto de CaptureMethod ("printWindow", "screenBlt", "none"). @thread any @owner valor @blocking rt
const char* toString(CaptureMethod method) noexcept;

/// ¿La imagen no tiene contenido? «Vacío» es negro casi puro (lo que devuelve PrintWindow cuando no puede capturar el
/// editor): muestrea una rejilla de hasta 32 x 32 puntos y exige que casi todos sean oscuros. Un color uniforme que no
/// sea negro es una captura legítima. Una imagen no válida cuenta como vacía.
/// @thread any @owner sin transferencia @blocking no
[[nodiscard]] bool isBlankFrame(const CapturedFrame& frame) noexcept;

/// Resultado de una captura. @thread main @owner valor @blocking no
struct CaptureResult
{
    CaptureStatus status = CaptureStatus::NoWindow;
    CapturedFrame frame;
    double mainMs = 0.0;                        ///< lo que bloqueó main (comprobaciones + PrintWindow + GdiFlush)
    double scale = 1.0;                         ///< píxeles físicos / lógicos de la ventana (DPI / 96)
    CaptureMethod method = CaptureMethod::None; ///< WS-120: el método que dio la imagen (None si no hay)
    bool printWindowBlank = false;              ///< WS-120: PrintWindow se probó y devolvió una imagen sin contenido
};

/// Como `captureEditorWindow` pero con sólo los métodos de la máscara (bits de CaptureMethod; para medir y probar).
/// @thread main @owner el llamante recibe el DIB @blocking sí
CaptureResult captureEditorWindowWith(void* nativeWindow, int cropTopLogical, std::uint8_t methods);

/// ¿Se puede capturar ya? Visible y no minimizada (Windows y macOS); false en Linux.
/// @thread main @owner sin transferencia @blocking no
bool editorWindowCapturable(void* nativeWindow) noexcept;

/// Captura el área cliente de `nativeWindow` (HWND en Windows; en macOS el NSView* de `getWindowHandle()` de JUCE o un
/// NSWindow*) sin sus `cropTopLogical` primeras filas lógicas (la barra de host). Con la ventana oculta o minimizada
/// devuelve Hidden o Minimized sin llamar a ninguna API de captura. WS-120: prueba PrintWindow y, si la imagen no tiene
/// contenido (editores sin marco), el BitBlt del escritorio (sólo con la ventana entera en pantalla y sin tapar); si
/// tampoco, devuelve Blank y no hay `frame`: nunca se entrega una imagen negra. macOS: ViewCache.
/// @thread main @owner el llamante recibe el DIB @blocking sí (PrintWindow: 5-28 ms medidos en el spike; macOS: ver
/// WS-243)
CaptureResult captureEditorWindow(void* nativeWindow, int cropTopLogical);

#if defined(__APPLE__)
/// macOS (WS-243): captura el contenido de la vista `nsView` (NSView* o NSWindow*) con los métodos de la máscara SIN
/// mirar si su ventana está en pantalla: la parte de `captureEditorWindowWith` que viene después de esa comprobación.
/// Sirve para probar la captura con vistas fuera de pantalla (sin abrir ventanas en el escritorio). NoWindow sólo si no
/// hay vista; Empty, Failed, Blank y Ok como en `captureEditorWindow`. `scale` = factor de la ventana (1 sin ventana).
/// @thread main @owner el llamante recibe el búfer @blocking sí (dibuja la vista)
CaptureResult captureViewContent(void* nsView, int cropTopLogical, std::uint8_t methods);
#endif
} // namespace backlinedsp::plugins_detail
