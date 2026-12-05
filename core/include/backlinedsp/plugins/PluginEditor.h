#pragma once

// Ventanas de editor de plugin (WS-032). Viven en el proceso motor, dueño de la instancia (ADR-0003 §a): ventana de
// nivel superior con barra de host (anterior/siguiente, bypass, A/B, fijar, cerrar) y el editor del plugin como hija.
// La UI sólo pide abrir, mostrar, ocultar o cerrar por protocolo; nunca se reparenta entre procesos.
// Foco (SPIKE-ipc): en Windows sólo funciona que la UI llame a AllowSetForegroundWindow(pid del motor) dentro del
// manejador del clic y que el motor llame a SetForegroundWindow; toFront() de JUCE no basta. La implementación usa
// ventanas JUCE en core/src (rol motor).

#include "backlinedsp/Ids.h"
#include "backlinedsp/plugins/PluginTypes.h" // WS-115: EditorSize

#include <cstdint>

namespace backlinedsp
{
/// Editores ocultos que se conservan precreados para la navegación anterior/siguiente; el resto se destruye. Un editor
/// oculto retiene su memoria (unos 60 MB en TDR Nova, SPIKE-ipc). Ajustar tras WS-032.
inline constexpr int kMaxHiddenEditors = 2;

/// Marco de la ventana del editor (WS-086 b, ADR-0009 decisión 6). Se decide al crear la ventana: cambiarlo después la
/// recrearía y robaría el primer plano (WS-012), así que para cambiarlo hay que cerrar y volver a abrir.
/// @thread any @owner valor @blocking rt
enum class EditorFrame : std::uint8_t
{
    Native, ///< barra de título y bordes del SO más la barra de host (anterior, siguiente, bypass, cerrar)
    None    ///< sin marco nativo ni barra de host: sólo el editor del plugin (editor integrado en el hueco de la app)
};

/// WS-115: cómo hacer que el editor quepa en el área pedida. @thread any @owner valor @blocking rt
enum class EditorFit : std::uint8_t
{
    Auto, ///< redimensionar dentro de sus límites; si no basta, escala de contenido; si tampoco, recorte con barras
    None  ///< comportamiento de WS-063 (tamaño propio, sin recorte) salvo el tope del área útil de la pantalla
};

/// WS-115: mecanismo que hizo caber el editor (lo aplicado). @thread any @owner valor @blocking rt
enum class EditorFitBy : std::uint8_t
{
    None,   ///< cabía a su tamaño (o EditorFit::None sin tope de pantalla)
    Resize, ///< el editor redimensionable se adaptó al área
    Scale,  ///< escala de contenido menor que 1 (o mayor, con maxScale > 1)
    Clip    ///< recortado dentro de la ventana con barras de desplazamiento (puede llevar además escala)
};

/// WS-115: escala de contenido mínima, paso y tope admitido de `maxScale`.
inline constexpr double kEditorMinContentScale = 0.5;
inline constexpr double kEditorContentScaleStep = 0.05;
inline constexpr double kEditorMaxScaleLimit = 2.0;

/// Dónde y cómo mostrar el editor, en píxeles lógicos del escritorio (WS-063). Lo que pide el cliente en open()/show();
/// lo que el motor publica en `onEditorChanged` y en `state.editors` es lo realmente aplicado.
/// `x, y, width, height` son el área cliente de la ventana (barra de host + editor, sin el marco nativo). Pedido:
/// `fullscreen` = ocupar el área útil de `display` (si no existe, el principal); si no, con `width, height` > 0 el
/// editor se ajusta a esa área (WS-115, `fit`) y con 0 conserva su tamaño propio y sólo se coloca en (x, y), sin pasar
/// nunca del área útil de la pantalla. Aplicado: `display` es la pantalla donde queda la ventana y `fullscreen` sólo
/// es true si la ventana cubre el área útil de esa pantalla.
/// @thread any @owner valor @blocking no
struct EditorPlacement
{
    int x = 0;
    int y = 0;
    int width = 0; ///< 0 = tamaño propio del editor
    int height = 0;
    int display = 0;        ///< índice de pantalla del SO
    bool fullscreen = true; ///< "plugin a pantalla completa"
    /// WS-086 (b): pedido = marco con el que open() crea la ventana (se ignora si ya existe y en show()/showAt());
    /// aplicado = el de la ventana. Con None, `x, y, width, height` son sólo el editor (no hay barra de host).
    EditorFrame frame = EditorFrame::Native;
    // --- WS-115 ---
    EditorFit fit = EditorFit::Auto; ///< pedido; en lo aplicado, el último pedido
    /// Pedido: tope de la escala de contenido, entre kEditorMinContentScale y kEditorMaxScaleLimit. Con más de 1 un
    /// editor no redimensionable con escala se amplía hasta llenar el área.
    double maxScale = 1.0;
    double scale = 1.0;                    ///< aplicado: escala de contenido del editor (1 = natural)
    bool clipped = false;                  ///< aplicado: el editor no cabe y se ve recortado con barras
    EditorFitBy fitBy = EditorFitBy::None; ///< aplicado
    /// WS-123, sólo aplicado: ventana dueña de la del editor (HWND como número, leído del SO al publicar); 0 = ninguna.
    /// Lo pedido va en EditorFocus::ownerWindow.
    std::uint64_t owner = 0;
    /// WS-134, sólo aplicado: HWND actual de la ventana del editor (número; 0 = sin ventana). Cambia si WS-126 la
    /// recrea; el estado lo publica en `editors[id].window` junto a `owner`.
    std::uint64_t window = 0;
};

/// Petición de foco que acompaña a open() y show(). bringToFront = false en órdenes que no nacen de un clic (MIDI,
/// remoto, snapshots, temporizadores): el permiso de primer plano de Windows caduca al salir del manejador del clic.
/// clientPid permite al motor devolver el primer plano a la UI al ocultar o cerrar (AllowSetForegroundWindow).
/// @thread any @owner valor @blocking rt
struct EditorFocus
{
    bool bringToFront = false;
    std::int64_t clientPid = 0; ///< pid de la UI que lo pide; 0 = desconocido
    /// WS-123: ventana de la UI local que será dueña de la del editor (HWND como número; 0 = ninguna, sin cambios). La
    /// ventana con dueño queda siempre encima de él, no sale en Alt+Tab ni en la barra de tareas y se oculta y vuelve
    /// con él al minimizarlo y restaurarlo. Se fija al crear la ventana o al mostrarla estando oculta; con la ventana
    /// visible no se cambia (hay que cerrarla y volver a abrirla). Sólo Windows; en el resto se ignora.
    std::uint64_t ownerWindow = 0;
};

/// Estado de la ventana de editor de una instancia. @thread any @owner valor @blocking rt
enum class EditorVisibility : std::uint8_t
{
    Closed, ///< sin ventana (memoria liberada)
    Hidden, ///< creada y oculta: reaparece en ~30 ms pero retiene memoria
    Visible
};

/// Resultado de abrir o mostrar. foreground = el SO dejó la ventana en primer plano; si es false, la UI ofrece
/// "Mostrar plugin" para reintentar desde un clic. @thread any @owner valor @blocking rt
struct EditorShowResult
{
    bool ok = false;
    bool foreground = false;
};

/// Acción pedida desde la barra de host de la ventana del editor. @thread any @owner valor @blocking rt
enum class EditorAction : std::uint8_t
{
    Previous, ///< editor del plugin anterior de la cadena, en la misma ventana
    Next,     ///< editor del siguiente
    ToggleBypass,
    Close
};

/// Avisos de las ventanas de editor; el motor los convierte en deltas de `state.full.editors`.
/// @thread main @owner quien llama a PluginEditorHost::setListener() @blocking no
class EditorListener
{
public:
    virtual ~EditorListener() = default;

    /// El usuario pulsó un botón de la barra de host. @thread main @owner sin transferencia @blocking no
    virtual void onEditorAction(PluginId plugin, EditorAction action) = 0;

    /// La ventana cambió de visibilidad, de posición o de tamaño.
    /// @thread main @owner `placement` prestado durante la llamada @blocking no
    virtual void onEditorChanged(PluginId plugin, EditorVisibility visibility, const EditorPlacement& placement) = 0;

    /// WS-115: tamaño natural y límites del editor, leídos al crearlo (antes de ajustarlo al área) y cada vez que
    /// cambian (el plugin cambia su tamaño, o el ajuste prueba la escala de contenido). `scalableKnown` = false: la
    /// ventana aún no probó la escala y `size.scalable` no dice nada (vale lo medido en frío). Por defecto se ignora.
    /// @thread main @owner `size` prestado durante la llamada @blocking no
    virtual void onEditorSizeKnown(PluginId plugin, const EditorSize& size, bool scalableKnown)
    {
        (void)plugin;
        (void)size;
        (void)scalableKnown;
    }
};

/// Abre, muestra, oculta y cierra editores de las instancias del motor. Una ventana como máximo por instancia.
/// @thread main @owner composition root del rol motor @blocking ver métodos
class PluginEditorHost
{
public:
    virtual ~PluginEditorHost() = default;

    /// Crea (si hace falta), coloca y muestra el editor. ok = false si la instancia no existe o no tiene editor.
    /// @thread main @owner sin transferencia @blocking sí (crear el editor: 0,1-0,9 s la primera vez, SPIKE-ipc)
    virtual EditorShowResult open(PluginId plugin, const EditorPlacement& placement, const EditorFocus& focus) = 0;

    /// Vuelve a mostrar un editor oculto en su última posición. @thread main @owner sin transferencia
    /// @blocking sí (el plugin repinta; ~30 ms)
    virtual EditorShowResult show(PluginId plugin, const EditorFocus& focus) = 0;

    /// Como show(), pero antes recoloca la ventana según `placement` (open() sin crear: «Fijar» sin cerrar). Por
    /// defecto ignora `placement`. (WS-063) @thread main @owner sin transferencia @blocking sí
    virtual EditorShowResult showAt(PluginId plugin, const EditorPlacement& placement, const EditorFocus& focus)
    {
        (void)placement;
        return show(plugin, focus);
    }

    /// Oculta sin destruir (no libera memoria). Si ya hay kMaxHiddenEditors ocultos, cierra el más antiguo.
    /// @thread main @owner sin transferencia @blocking no
    virtual void hide(PluginId plugin) = 0;

    /// Destruye la ventana y el editor, liberando su memoria. Obligatorio antes de AudioGraph::retirePlugin().
    /// @thread main @owner sin transferencia @blocking sí (el plugin destruye su vista)
    virtual void close(PluginId plugin) = 0;

    /// Cierra todos (apagado, carga de sesión). @thread main @owner sin transferencia @blocking sí
    virtual void closeAll() = 0;

    /// Estado de la ventana de una instancia. @thread main @owner valor @blocking no
    virtual EditorVisibility visibility(PluginId plugin) const = 0;

    /// Registra el listener (nullptr = ninguno). @thread main @owner no toma la propiedad @blocking no
    virtual void setListener(EditorListener* listener) = 0;
};
} // namespace backlinedsp
