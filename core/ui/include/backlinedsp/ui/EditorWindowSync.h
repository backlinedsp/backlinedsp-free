#pragma once

// WS-092: orden Z del editor nativo incrustado en el hueco de la pantalla de plugin (ADR-0009, decisión 6 y anexo A5).
// El editor vive en una ventana del proceso motor (no se reparenta: `SetParent` descartado). Para que se vea "dentro"
// de la pantalla, la ventana de la app se coloca justo DEBAJO de la del editor con `SetWindowPos(app, insertAfter =
// editor, SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE)` (0,3 ms medidos). Todo el código del sistema operativo vive detrás
// de esta interfaz mínima para poder sustituirla en las pruebas. Nunca activa nada ni pide el primer plano.
//
// WS-242 (macOS): mismo esquema con `-[NSWindow orderWindow:NSWindowBelow relativeTo:<número de ventana del editor>]`
// (los números de ventana son globales en el servidor de ventanas). Como en macOS el sistema sube la ventana de la app
// sobre el editor al activarla o al pulsar en ella, y no hay ventanas con dueño entre procesos, la implementación de
// macOS además AVISA (setEventHandler) de lo que puede haberla subido o haber dejado el editor en otro Space, para
// que la pantalla vuelva a colocar el orden enseguida en vez de esperar al sondeo de 250 ms. En Windows y Linux nunca
// avisa y los métodos nuevos devuelven el valor neutro: su comportamiento no cambia.

#include <cstdint>
#include <functional>
#include <memory>

namespace backlinedsp::ui
{
class EditorWindowSync
{
public:
    virtual ~EditorWindowSync() = default;

    /// Coloca la ventana de la app (`appWindow`, el handle nativo del nivel superior: HWND en Windows) justo debajo de
    /// la del editor (`editorWindow`, el `result.window` del motor). true si el sistema lo aplicó; false si algún
    /// handle es nulo o ya no existe. @thread UI
    virtual bool placeBelow(std::int64_t editorWindow, void* appWindow) = 0;

    /// WS-242: qué avisa el sistema (sólo macOS).
    enum class SystemEvent : std::uint8_t
    {
        Reordered,   ///< la app se activó, se pulsó en ella, una ventana suya pasó a ser la principal, se minimizó,
                     ///< restauró, ocultó o mostró: volver a mirar minimizado/oculto y el orden Z
        SpaceChanged ///< cambió el Space activo, la ventana entró o salió de pantalla completa o cambió de pantalla
    };
    using EventHandler = std::function<void(SystemEvent)>;
    /// Quién recibe los avisos (vacío = nadie). Se llama en el hilo de mensajes, fuera del evento que lo provocó. Por
    /// defecto no avisa nunca. @thread UI
    virtual void setEventHandler(EventHandler handler)
    {
        (void)handler;
    }
    /// La ventana de la app está oculta por el sistema sin estar minimizada (macOS: app oculta con Cmd+H). Por defecto
    /// false. @thread UI
    virtual bool appConcealed(void* appWindow)
    {
        (void)appWindow;
        return false;
    }
    /// La ventana de la app está visible en el Space activo y la del editor no (se quedó en otro Space): hay que volver
    /// a mostrarla en su sitio. Por defecto false. @thread UI
    virtual bool editorOffActiveSpace(std::int64_t editorWindow, void* appWindow)
    {
        (void)editorWindow;
        (void)appWindow;
        return false;
    }

    /// Implementación del sistema: en Windows usa `SetWindowPos`; en macOS `orderWindow:relativeTo:` y los avisos de
    /// WS-242 (`appWindow` es el NSView* del peer); en Linux no hace nada.
    static std::shared_ptr<EditorWindowSync> createNative();
};
} // namespace backlinedsp::ui
