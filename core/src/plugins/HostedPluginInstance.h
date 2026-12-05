#pragma once

// Interfaz interna común a las instancias de plugin del host (WS-014 b). La implementan JucePluginInstance (VST3/AU,
// WS-012) y ClapPluginInstance (WS-014) para que el grafo (WS-011), el motor (WS-056) y el host de editores traten
// igual los dos formatos: un solo listener de eventos y una sola forma de crear la ventana del editor. Sin cabeceras de
// JUCE ni de clap. No es API pública.
//
// Editor: la instancia crea una EditorSurface (ventana de nivel superior del motor con la barra de host y el editor
// del plugin debajo, ADR-0003 §a). La ventana se construye y se configura fuera del escritorio y se añade oculta; el
// host de editores (JucePluginEditorHost) la coloca, la muestra con o sin foco, la oculta y la destruye. Todo en main:
// la GUI nunca toca el hilo de audio.

#include "backlinedsp/plugins/PluginEditor.h"
#include "backlinedsp/plugins/PluginInstance.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace backlinedsp::plugins_detail
{
/// Periodo del temporizador de main que entrega los eventos de cada instancia. Ajustar tras WS-011.
inline constexpr int kPluginEventPollIntervalMs = 20;

/// Mensaje de log del plugin (CLAP `clap.log`), ya en main. @thread main @owner valor @blocking no
struct PluginLogMessage
{
    int severity = 0; ///< clap_log_severity
    std::string text;
    bool fromAudioThread = false;
};

/// Avisos de una instancia, de cualquier formato, siempre en main (dispatchPendingEvents()).
/// @thread main @owner quien llama a setEventListener(); debe vivir mientras esté registrado @blocking no
class PluginEventListener
{
public:
    virtual ~PluginEventListener() = default;

    /// La latencia reportada cambió después de prepare() (cambio en caliente). latencySamples() ya la devuelve.
    /// @thread main @owner `instance` prestada durante la llamada @blocking no
    virtual void onPluginLatencyChanged(PluginInstance& instance, int latencySamples) = 0;

    /// El plugin cambió nombres, metadatos o la lista de parámetros; ParameterModel::layoutRevision() ya subió.
    /// @thread main @owner `instance` prestada durante la llamada @blocking no
    virtual void onPluginParameterLayoutChanged(PluginInstance& instance, std::uint32_t layoutRevision) = 0;

    /// El plugin pidió un reinicio y el host lo hizo (CLAP request_restart: deactivate + activate). Mientras duró dio
    /// silencio y descartó los recall que llegaron; `droppedRecallEvents` es el total acumulado de la instancia, para
    /// que el motor reintente el último recall (WS-019, WS-056). Por defecto se ignora.
    /// @thread main @owner `instance` prestada durante la llamada @blocking no
    virtual void onPluginRestarted(PluginInstance& instance, std::uint64_t droppedRecallEvents);

    /// Mensaje de log del plugin (sólo CLAP). Por defecto se ignora. @thread main @owner `message` prestado
    /// @blocking no
    virtual void onPluginLog(PluginInstance& instance, const PluginLogMessage& message);

    /// WS-264 (b): el temporizador de main de la instancia (kPluginEventPollIntervalMs), que atiende sus avisos fuera
    /// de cualquier Engine::pump(), contuvo una excepción C++ de dispatchPendingEvents() (código del plugin o del
    /// envoltorio). `what` es su texto. Por defecto se ignora. @thread main @owner `what` prestado @blocking no
    virtual void onPluginException(PluginInstance& instance, const std::string& what);
};

//======================================================================================================================
// Editor

/// Altura de la barra de host de la ventana del editor, en píxeles lógicos.
inline constexpr int kEditorHostBarHeight = 32;

/// Lo que el plugin pide sobre su propia ventana (CLAP request_show/request_hide/closed). @thread any @owner valor
/// @blocking rt
enum class EditorSurfaceRequest : std::uint8_t
{
    Show,
    Hide,
    Close ///< el plugin destruyó su GUI (o perdió la conexión con ella): el host debe cerrar el editor
};

/// Avisos de una superficie a su host de editores. Llegan en main y nunca dentro de una llamada del plugin que la
/// superficie esté atendiendo: el host puede destruir la superficie desde el aviso.
/// @thread main @owner el host de editores; vive más que la superficie @blocking no
class EditorSurfaceClient
{
public:
    virtual ~EditorSurfaceClient() = default;

    /// Botón de la barra de host o de cierre de la ventana. @thread main @blocking no
    virtual void onSurfaceAction(EditorAction action) = 0;

    /// La ventana se movió o cambió de tamaño (el editor pidió otro tamaño). @thread main @blocking no
    virtual void onSurfaceChanged() = 0;

    /// El plugin pidió mostrar, ocultar o cerrar su editor. @thread main @blocking no
    virtual void onSurfaceRequest(EditorSurfaceRequest request) = 0;
};

/// Cómo crear la superficie. @thread main @owner valor @blocking no
struct EditorSurfaceOptions
{
    std::string title; ///< título de la ventana y de la barra (UTF-8)
    int x = 0;         ///< posición prevista (elige la pantalla y su escala antes de crear la vista del plugin)
    int y = 0;
    /// WS-086 (b): None = ventana sin marco nativo ni barra de host, configurada así antes de añadirla al escritorio.
    EditorFrame frame = EditorFrame::Native;
    /// WS-115: false = el ajuste nunca usa escala de contenido (el plugin la rechazó: se recorta).
    bool contentScale = true;
    /// WS-123: ventana dueña (HWND como número; 0 = ninguna). Se fija con la ventana ya creada y aún oculta, antes de
    /// incrustar la vista del plugin y de mostrarla.
    std::uint64_t ownerWindow = 0;
};

/// Diagnóstico de una superficie (tests, mediciones y WS-032). @thread main @owner valor @blocking no
struct EditorSurfaceInfo
{
    std::string api;          ///< "juce" (editor JUCE) o la API de ventana CLAP ("win32", "cocoa")
    std::string preferredApi; ///< CLAP get_preferred_api ("" si el plugin no la da)
    bool preferredFloating = false;
    bool floating = false;  ///< CLAP: ventana flotante del plugin (no incrustada)
    bool resizable = false; ///< el editor acepta tamaños pedidos por el host
    double scale = 1.0;     ///< escala de la pantalla aplicada (píxeles físicos / lógicos)
    int contentWidth = 0;   ///< tamaño del editor del plugin bajo la barra, en píxeles lógicos
    int contentHeight = 0;
    // --- WS-115 ---
    double contentScale = 1.0; ///< escala de contenido aplicada al editor (1 = natural)
    bool clipped = false;      ///< el editor no cabe en la ventana y se ve recortado con barras de desplazamiento
    EditorFitBy fitBy = EditorFitBy::None;
    // --- WS-126 (diagnóstico de la vigilancia del ajuste, ver kEditorFitWatchMs) ---
    std::uint32_t lateFitCorrections = 0; ///< veces que el editor se salió del área tras un ajuste y se corrigió
    std::uint32_t fitChecks = 0;          ///< comprobaciones hechas
    double fitCheckMaxMs = 0.0;           ///< la comprobación más larga, en ms
    double fitCheckTotalMs = 0.0;         ///< suma de todas las comprobaciones, en ms
    /// WS-126 (diagnóstico): lo que el host vio de la escala de contenido en este editor (cada petición con el tamaño
    /// visible antes y después, y cada tamaño que pidió el editor por su cuenta), con ms desde que se creó. Vacío si el
    /// formato no lo registra. El resultado de IPlugViewContentScaleSupport::setContentScaleFactor queda dentro de
    /// JUCE.
    std::string scaleTrace;
};

/// WS-115: cómo ajustar el editor en arrange(). @thread main @owner valor @blocking no
struct EditorFitOptions
{
    EditorFit mode = EditorFit::Auto;
    double maxScale = 1.0; ///< tope de la escala de contenido (kEditorMinContentScale a kEditorMaxScaleLimit)
};

/// WS-115: tamaño natural y límites del editor según la superficie. `scalableKnown` = la superficie ya probó la escala
/// de contenido (al ajustar); si no, `size.scalable` no dice nada y vale lo medido en frío.
/// @thread main @owner valor @blocking no
struct EditorSizeReport
{
    EditorSize size;
    bool scalableKnown = false;
};

/// WS-115: coste de medir el editor en frío (sin ventana), en milisegundos. @thread main @owner valor @blocking no
struct EditorMeasureStats
{
    double createMs = 0.0;  ///< crear el editor (VST3: la vista; CLAP: gui.create)
    double probeMs = 0.0;   ///< leer tamaño y límites y probar la escala de contenido
    double destroyMs = 0.0; ///< destruirlo
    std::string error;      ///< por qué no se midió (vacío si se midió)

    double totalMs() const noexcept
    {
        return createMs + probeMs + destroyMs;
    }
};

/// Resultado de un redimensionado pedido por el host: tamaño final del editor, en píxeles lógicos.
/// @thread main @owner valor @blocking no
struct EditorResizeResult
{
    bool ok = false; ///< false = el editor no admite ese tamaño (o no es redimensionable): sin cambios
    int width = 0;
    int height = 0;
};

/// Marco nativo de una ventana: lo que hay entre el borde exterior y el área cliente. @thread main @owner valor
/// @blocking no
struct EditorFrameInsets
{
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
};

/// Ventana de editor de una instancia, creada oculta y ya en el escritorio. Destruirla destruye primero el editor del
/// plugin (CLAP gui.destroy, editor JUCE) y después la ventana.
/// @thread main @owner el host de editores @blocking ver métodos
class EditorSurface
{
public:
    virtual ~EditorSurface() = default;

    /// Ventana de nivel superior del motor (HWND en Windows, NSView* en macOS). @thread main @owner prestado
    /// @blocking no
    virtual void* nativeWindowHandle() const = 0;

    /// Ventana nativa donde está incrustada la vista del plugin (CLAP set_parent); nullptr en editores JUCE y
    /// flotantes.
    /// @thread main @owner prestado @blocking no
    virtual void* pluginParentHandle() const = 0;

    /// @thread main @blocking no
    virtual void setTopLeftPosition(int x, int y) = 0;

    /// Muestra u oculta la ventana (y la vista del plugin). Con `activate` = false se muestra sin activarse.
    /// @thread main @blocking sí (el plugin repinta)
    virtual void setVisible(bool visible, bool activate) = 0;

    /// Con `bringToFront`, la trae al primer plano (SPIKE-ipc: SetForegroundWindow). Devuelve si está en primer plano.
    /// @thread main @blocking no
    virtual bool applyFocus(bool bringToFront) = 0;

    /// Posición y tamaño de la ventana (con la barra), en píxeles lógicos. @thread main @owner valor @blocking no
    virtual EditorPlacement placement() const = 0;

    /// Redimensionado pedido por el host del editor del plugin (sin la barra), en píxeles lógicos.
    /// @thread main @owner valor @blocking sí (el plugin se redimensiona)
    virtual EditorResizeResult resizeContent(int width, int height) = 0;

    /// Grosor del marco nativo (barra de título y bordes) alrededor del área cliente de la ventana, en píxeles
    /// lógicos. Cero si no se conoce. (WS-063) @thread main @owner valor @blocking no
    virtual EditorFrameInsets frameInsets() const = 0;

    /// Coloca la ventana respecto al área cliente (barra de host + editor) `x, y, width, height`, en píxeles lógicos
    /// del escritorio (WS-063). Con `fit.mode` = None: si el editor es redimensionable lo adapta a esa área (dentro de
    /// sus límites) y la ventana se centra en el área sin recortarse (si no cabe, queda anclada a la esquina). WS-115,
    /// con Auto: redimensión dentro de límites (conservando la proporción que imponga el plugin); si no basta, escala
    /// de contenido min(área / editor) acotada a [kEditorMinContentScale, fit.maxScale] en pasos de
    /// kEditorContentScaleStep; si el plugin la ignora o aún no cabe, recorte con barras: la ventana nunca pasa del
    /// área. Devuelve lo aplicado (x, y, width, height, scale, clipped, fitBy).
    /// @thread main @owner valor @blocking sí (el plugin se redimensiona)
    virtual EditorPlacement arrange(int x, int y, int width, int height, const EditorFitOptions& fit) = 0;

    /// WS-115: tamaño natural (a escala 1, sin barra) y límites del editor. @thread main @owner valor @blocking no
    virtual EditorSizeReport editorSize() const = 0;

    /// WS-115: el último ajuste pidió escala de contenido con la vista del plugin ya incrustada y el plugin no cambió
    /// de tamaño. Algunos (UA) sí escalan su vista interna sin decirlo y no la deshacen: la ventana hay que recrearla
    /// sin escala (EditorSurfaceOptions::contentScale = false). @thread main @owner valor @blocking no
    virtual bool contentScaleRejected() const
    {
        return false;
    }

    /// @thread main @owner valor @blocking no
    virtual EditorSurfaceInfo info() const = 0;

    /// WS-086 (b): marco con el que se creó la ventana. @thread main @owner valor @blocking no
    virtual EditorFrame frame() const
    {
        return EditorFrame::Native;
    }

    /// WS-086 (b): alto de la barra de host en la parte superior del área cliente, en píxeles lógicos (0 sin marco).
    /// La captura de la miniatura la recorta. @thread main @owner valor @blocking no
    virtual int hostBarHeight() const
    {
        return kEditorHostBarHeight;
    }

    /// WS-123: ventana dueña actual según el SO (HWND como número; 0 = ninguna o fuera de Windows). Si la dueña se
    /// destruye, el SO deja la ventana sin dueño y esto vuelve a 0. @thread main @owner valor @blocking no
    virtual std::uint64_t ownerWindow() const
    {
        return 0;
    }

    /// WS-123: hace a `owner` (una ventana de nivel superior de otro proceso o de éste) dueña de la ventana del editor
    /// y le quita WS_EX_APPWINDOW (así no sale en Alt+Tab ni en la barra de tareas) y el botón de minimizar (se
    /// minimiza con la dueña). Sólo con la ventana oculta: con la ventana visible no hace nada. false si no se aplicó
    /// (ventana visible, `owner` no es una ventana, fuera de Windows). @thread main @owner sin transferencia @blocking
    /// no
    virtual bool setOwnerWindow(std::uint64_t owner)
    {
        (void)owner;
        return false;
    }
};

//======================================================================================================================
/// Instancia del host (JUCE o CLAP). Además de PluginInstance, lo que el grafo, el motor y el host de editores
/// necesitan de cualquier formato.
/// @thread ver métodos @owner como PluginInstance @blocking ver métodos
class HostedPluginInstance : public PluginInstance
{
public:
    /// Cola del plugin en segundos; infinito = genera sonido sin entrada. 0 antes de prepare(). @thread any
    /// @owner valor @blocking rt
    virtual double tailSeconds() const noexcept = 0;

    /// Registra el listener (nullptr = ninguno). @thread main @owner no toma la propiedad @blocking no
    virtual void setEventListener(PluginEventListener* listener) = 0;

    /// Atiende en el acto lo pendiente y entrega los avisos (también lo hace un temporizador de main cada
    /// kPluginEventPollIntervalMs). @thread main @owner sin transferencia @blocking sí (puede llamar al plugin)
    virtual void dispatchPendingEvents() = 0;

    /// ¿prepare() correcto y sin release() posterior? @thread any @owner valor @blocking rt
    virtual bool isPrepared() const noexcept = 0;

    /// Formato con el que se preparó (válido si isPrepared()). @thread main @owner valor @blocking no
    virtual ProcessSetup currentSetup() const = 0;

    /// Duración de la última llamada a getState()/setState(), en microsegundos. @thread main @owner valor @blocking no
    virtual std::int64_t lastStateCallMicros() const noexcept = 0;

    /// Crea la ventana del editor, oculta, ya en el escritorio y con la vista del plugin incrustada. nullptr y `error`
    /// si el plugin no tiene editor o falla al crearlo. Hay como mucho una superficie viva por instancia; la superficie
    /// debe destruirse antes que la instancia (PluginEditorHost::close() antes de retirar el plugin).
    /// @thread main @owner el llamante recibe la superficie; `client` debe vivir más que ella
    /// @blocking sí (0,1-0,9 s la primera vez, SPIKE-ipc)
    virtual std::unique_ptr<EditorSurface> createEditorSurface(const EditorSurfaceOptions& options,
                                                               EditorSurfaceClient& client, std::string& error) = 0;

    /// WS-115: mide el editor en frío, sin ventana: lo crea, lee su tamaño natural y sus límites, prueba la escala de
    /// contenido y lo destruye. nullopt (con `stats.error`) si no tiene editor, ya hay uno abierto (nunca se crea un
    /// segundo: algunos plugins se caen) o falla. @thread main @owner valor
    /// @blocking sí (crea y destruye el editor; coste en `stats`)
    virtual std::optional<EditorSize> measureEditor(EditorMeasureStats& stats)
    {
        stats.error = "el formato no mide el editor";
        return std::nullopt;
    }
};

/// La instancia del host detrás de un PluginInstance, o nullptr si es de otro tipo (mocks, módulos envoltorio).
/// @thread any @owner puntero prestado @blocking rt
HostedPluginInstance* asHostedPluginInstance(PluginInstance* instance) noexcept;
} // namespace backlinedsp::plugins_detail
