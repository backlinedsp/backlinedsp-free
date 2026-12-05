#pragma once

// PluginEditorHost con ventanas JUCE en el proceso motor (WS-012; independiente del formato desde WS-014 b): una
// ventana de nivel superior por instancia con la barra de host (anterior, siguiente, bypass, cerrar) y el editor del
// plugin debajo. El nombre se refiere a las ventanas (JUCE), no al formato: la ventana la crea la propia instancia
// (HostedPluginInstance::createEditorSurface), con el AudioProcessorEditor en VST3/AU y la extensión clap.gui en CLAP.
// close() destruye ventana y editor (libera su memoria); hide() sólo oculta. Foco según SPIKE-ipc: con
// EditorFocus::bringToFront se llama a SetForegroundWindow (la UI ya llamó a AllowSetForegroundWindow); sin él la
// ventana se crea y se muestra sin activarse (sin los toFront(true) de JUCE), para no robar el primer plano, y si aun
// así se activa (p. ej. al reparentar la vista del plugin) se devuelve el primer plano a quien lo tenía: guarda acotada
// en el tiempo que un clic del usuario en la ventana desarma (WS-012 CA3). Lo que el plugin pida sobre su ventana
// (CLAP request_show/request_hide/closed) se atiende en un mensaje posterior de main. WS-063: open()/showAt()
// aplican `display`, `fullscreen` y el tamaño de EditorPlacement (ver su comentario) y lo publicado es lo aplicado.
// WS-123: con EditorFocus::ownerWindow la ventana nace con dueño (la de la app, aunque sea de otro proceso), fijado con
// ella aún oculta; con la ventana visible no se cambia. Lo publicado (EditorPlacement::owner) se lee del SO. WS-183:
// antes de destruir u ocultar una ventana que tiene el primer plano, se cede a la otra flotante más alta o, si era la
// última, a su dueña (decideForegroundHandoff). Sin cabeceras de JUCE aquí. No es API pública.

#include "backlinedsp/plugins/EditorDisplay.h"
#include "backlinedsp/plugins/PluginEditor.h"
#include "backlinedsp/plugins/PluginInstance.h"
#include "plugins/HostedPluginInstance.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace backlinedsp::plugins_detail
{
/// Busca la instancia de un PluginId (normalmente AudioGraph::findPlugin). @thread main @owner puntero prestado
/// @blocking no
using PluginResolver = std::function<PluginInstance*(PluginId)>;

/// Pantalla del escritorio (WS-063); la definición es pública desde WS-068 (a).
using ::backlinedsp::EditorDisplay;

/// Lista de pantallas. @thread main @owner copia @blocking no
using DisplayProvider = std::function<std::vector<EditorDisplay>()>;

// --- WS-125: guardián del primer plano
// ---------------------------------------------------------------------------------
/// Entrada del usuario (ratón o teclado) más reciente que esto cuenta como gesto suyo: el guardián no interviene (un
/// plugin que abre su diálogo tras un clic o un atajo dentro del editor no debe ver cómo se va detrás).
constexpr std::uint32_t kForegroundUserInputMs = 500;
/// Ventana tras un `bringToFront` del cliente en la que las activaciones son suyas.
constexpr std::uint32_t kForegroundClientAskMs = 2000;

/// Lo que sabe el guardián cuando una ventana del motor se activa (prevención) o toma el primer plano (reacción).
/// @thread any @owner valor @blocking no
struct ForegroundActivation
{
    bool enabled = true;                      ///< la capa (prevenir o devolver) está activa
    bool foreignForeground = false;           ///< el primer plano era de otra aplicación (ni del motor ni de nadie)
    bool clientAsked = false;                 ///< dentro de kForegroundClientAskMs tras un bringToFront
    std::uint32_t msSinceInput = 0xFFFFFFFFu; ///< desde la última entrada del usuario (GetLastInputInfo)
    bool buttonDownOverOurs = false;          ///< botón del ratón pulsado con el cursor sobre una ventana del motor
};

/// true si el guardián debe intervenir: rechazar la activación o devolver el primer plano. Excepciones: capa apagada,
/// primer plano que no es de otra aplicación, petición del cliente, entrada del usuario reciente o botón pulsado sobre
/// una ventana del motor. @thread any @owner valor @blocking no
bool foregroundGuardianActs(const ForegroundActivation& activation) noexcept;
// --- fin WS-125 ---

// --- WS-183: ceder el primer plano antes de destruir u ocultar la ventana de un editor ---
// Destruir u ocultar la ventana activa hace que Windows active otra. Con una ventana con marco nativo (la flotante:
// WS_OVERLAPPED, sin WS_POPUP) no prueba antes a la dueña sino la siguiente del orden Z, que puede ser de otra
// aplicación (feedback de la beta.9: al cerrar la última flotante con la X o con «Cerrar» quedaba delante una carpeta
// del Explorador). El host, mientras su proceso aún tiene el primer plano, lo cede justo antes. Regla del proyecto
// (2026-11-13): si quedan otras flotantes visibles, a la más alta de ellas en el orden Z; si era la última, a la
// ventana principal de BacklineDSP (la dueña, WS-123); nunca a otra aplicación. Sin dueña conocida (clientes remotos:
// no aplican ownerWindow), sólo de flotante a flotante. En editor.hide (el ocultado por tapar PÁNICO, WS-179) las otras
// flotantes no sirven: el motor no sabe cuáles están sobre los controles de directo ni cuáles se ocultan en la misma
// pasada, y lo que importa es que PÁNICO y su atajo queden accesibles: a la principal (decisión del proyecto; queda
// pendiente de confirmar). En Anterior/Siguiente de la barra de host (navegación), al editor que se abre a
// continuación, nunca a la principal. Análisis en WS-183.

/// Lo que se sabe justo antes de destruir u ocultar la ventana de un editor. @thread any @owner valor @blocking no
struct ForegroundHandoff
{
    bool enabled = true;             ///< la cesión está activa (BACKLINEDSP_NO_FOREGROUND_HANDOFF=1 la apaga)
    bool foregroundIsWindow = false; ///< el primer plano es la ventana que se va
    bool foregroundIsOwned = false;  ///< el primer plano es una ventana que ella posee (menú o diálogo del plugin)
    bool hasOwner = false;           ///< la ventana tiene dueña (WS-123: la ventana principal de la app)
    bool ownerVisible = false;
    bool ownerEnabled = false;
    bool ownerMinimised = false;
    bool guardRefused = false; ///< la guarda de la apertura sin foco (WS-012) acaba de devolver el primer plano
    /// WS-183 (QA, H1): false en la navegación (Anterior/Siguiente): el primer plano va al editor siguiente o a nadie,
    /// nunca a la principal.
    bool ownerAllowed = true;
};

/// Otra ventana flotante de editor (marco nativo) del mismo host, candidata a recibir el primer plano.
/// @thread any @owner valor @blocking no
struct ForegroundCandidate
{
    void* window = nullptr; ///< handle nativo
    int zIndex = -1; ///< posición en el orden Z de las ventanas de nivel superior (0 = la más alta; -1 = no está)
    bool visible = false;
    bool enabled = false;
    bool minimised = false;
    /// No debe recibir el primer plano: está sobre los controles de directo (PÁNICO, SHOW, cues) o se oculta en la
    /// misma pasada. El host la marca así en editor.hide, porque no sabe dónde están esos controles.
    bool avoid = false;
};

/// A quién se cede el primer plano. @thread any @owner valor @blocking no
enum class ForegroundTarget : std::uint8_t
{
    None, ///< no se toca nada (primer plano ajeno, dueña minimizada u oculta, guarda, cesión apagada, nadie a quien)
    Floating, ///< la otra flotante más alta del orden Z (ForegroundDecision::window)
    Owner     ///< la ventana principal de BacklineDSP (la dueña)
};

/// @thread any @owner valor @blocking no
struct ForegroundDecision
{
    ForegroundTarget target = ForegroundTarget::None;
    void* window = nullptr; ///< la flotante elegida (sólo con Floating)
};

/// Decide a quién se cede el primer plano antes de destruir u ocultar la ventana de un editor. «No tocar» si la cesión
/// está apagada, la guarda lo acaba de devolver, el primer plano no es de la ventana (ni de una suya: otra aplicación o
/// la propia app) o la ventana tiene dueña pero está oculta o minimizada (límite: entonces elige Windows). Si no, la
/// flotante de `others` visible, habilitada, sin minimizar, sin `avoid` y más alta en el orden Z (también sin dueña: QA
/// H2); si no hay ninguna, la dueña si existe, está habilitada y `ownerAllowed`; si no, nada (sin dueña conocida o en
/// la navegación). @thread any @owner valor @blocking no
ForegroundDecision decideForegroundHandoff(const ForegroundHandoff& handoff,
                                           const std::vector<ForegroundCandidate>& others) noexcept;

/// Lo mínimo del sistema de ventanas para ceder el primer plano. En Windows: GetForegroundWindow, GetWindow(GW_OWNER),
/// IsWindowVisible, IsWindowEnabled, IsIconic y SetForegroundWindow; fuera de Windows no hay primer plano que ceder
/// (macOS no está cubierto: WS-042/WS-032). Handles nativos como void*. Los tests lo sustituyen por un doble.
/// @thread main @owner compartido por el host @blocking no
class ForegroundSystem
{
public:
    virtual ~ForegroundSystem() = default;
    /// Ventana en primer plano; nullptr si ninguna.
    virtual void* foregroundWindow() const = 0;
    /// Dueña de `window` (GW_OWNER); nullptr si no tiene.
    virtual void* ownerOf(void* window) const = 0;
    virtual bool isVisible(void* window) const = 0;
    virtual bool isEnabled(void* window) const = 0;
    virtual bool isMinimised(void* window) const = 0;
    /// Posición de `window` en el orden Z de las ventanas de nivel superior (0 = la más alta); -1 si no está.
    virtual int zIndex(void* window) const = 0;
    /// Pasa el primer plano a `window` (permitido: el proceso que llama lo tiene). true si el sistema aceptó la
    /// petición; el host comprueba después con foregroundWindow() que de verdad cambió (QA, H5).
    virtual bool setForeground(void* window) = 0;

    /// La del sistema.
    static std::shared_ptr<ForegroundSystem> createNative();
};

/// Lee con `system` lo que decide la cesión para `window` (la ventana que se va a destruir u ocultar). `enabled` y
/// `guardRefused` se copian tal cual. @thread main @owner valor @blocking no
ForegroundHandoff observeForegroundHandoff(const ForegroundSystem& system, void* window, bool enabled,
                                           bool guardRefused);
// --- fin WS-183 ---

/// @thread main @owner composition root del rol motor @blocking ver PluginEditorHost
class JucePluginEditorHost final : public PluginEditorHost
{
public:
    /// @thread main @owner copia `resolver` @blocking no
    explicit JucePluginEditorHost(PluginResolver resolver);
    ~JucePluginEditorHost() override; ///< cierra todas las ventanas

    JucePluginEditorHost(const JucePluginEditorHost&) = delete;
    JucePluginEditorHost& operator=(const JucePluginEditorHost&) = delete;

    EditorShowResult open(PluginId plugin, const EditorPlacement& placement, const EditorFocus& focus) override;
    EditorShowResult show(PluginId plugin, const EditorFocus& focus) override;
    EditorShowResult showAt(PluginId plugin, const EditorPlacement& placement, const EditorFocus& focus) override;
    void hide(PluginId plugin) override;
    void close(PluginId plugin) override;
    void closeAll() override;
    EditorVisibility visibility(PluginId plugin) const override;
    void setListener(EditorListener* listener) override;

    /// Sustituye la lista de pantallas con la que se colocan las ventanas (por defecto las del escritorio de JUCE).
    /// Para tests con pantallas virtuales fuera del escritorio; nullptr = las reales. (WS-063)
    /// @thread main @owner copia @blocking no
    void setDisplayProvider(DisplayProvider provider);

    /// Handle nativo de la ventana (HWND en Windows, NSView* en macOS); nullptr si está cerrada. Para capturas y tests.
    /// @thread main @owner puntero prestado @blocking no
    void* nativeWindowHandle(PluginId plugin) const;

    /// Ventanas creadas (visibles u ocultas). @thread main @owner valor @blocking no
    std::size_t openWindowCount() const;

    /// Veces que la ventana de `plugin` se activó sin petición de foco ni clic del usuario y devolvió el primer plano
    /// (0 si está cerrada). Diagnóstico y tests. @thread main @owner valor @blocking no
    std::uint32_t refusedActivations(PluginId plugin) const;

    // --- WS-014 b ----------------------------------------------------------------------------------------------------
    /// Redimensiona el editor del plugin (sin la barra) a `width` x `height` píxeles lógicos si el editor lo admite
    /// (CLAP can_resize + adjust_size + set_size; JUCE isResizable + setSize) y ajusta la ventana. Para WS-032.
    /// @thread main @owner valor @blocking sí (el plugin se redimensiona)
    EditorResizeResult resize(PluginId plugin, int width, int height);

    /// Diagnóstico de la ventana (API, flotante, escala, tamaño del editor); nullopt si está cerrada.
    /// @thread main @owner valor @blocking no
    std::optional<EditorSurfaceInfo> surfaceInfo(PluginId plugin) const;

    /// Marco nativo (barra de título y bordes) de la ventana de `plugin`; nullopt si está cerrada. Tests. (WS-063)
    /// @thread main @owner valor @blocking no
    std::optional<EditorFrameInsets> frameInsets(PluginId plugin) const;

    /// Ventana nativa donde está incrustada la vista del plugin (CLAP set_parent); nullptr si está cerrada, es un
    /// editor JUCE o es flotante. Tests. @thread main @owner puntero prestado @blocking no
    void* pluginParentHandle(PluginId plugin) const;

    // --- WS-086 (b) --------------------------------------------------------------------------------------------------
    /// Se llama dentro de hide(), close() y closeAll() justo antes de ocultar o destruir una ventana VISIBLE (con una
    /// oculta no se llama): la miniatura del editor se captura ahí. El gancho no debe abrir, ocultar ni cerrar
    /// editores. nullptr = ninguno. @thread main @owner copia @blocking lo que tarde el gancho
    void setBeforeHideHook(std::function<void(PluginId)> hook);

    /// Marco con el que se creó la ventana; nullopt si está cerrada. @thread main @owner valor @blocking no
    std::optional<EditorFrame> frame(PluginId plugin) const;

    /// Alto de la barra de host en píxeles lógicos (0 sin marco o cerrada). @thread main @owner valor @blocking no
    int hostBarHeight(PluginId plugin) const;

    // --- WS-115 ------------------------------------------------------------------------------------------------------
    /// Permite (por defecto) o no la escala de contenido al ajustar el editor de `plugin`. Se desactiva sola si el
    /// plugin la rechaza con la vista incrustada (la ventana se recrea sin ella); el motor la desactiva de entrada si
    /// la caché del catálogo dice que el tipo no la admite. Vale para las ventanas que se creen después.
    /// @thread main @owner sin transferencia @blocking no
    void setContentScaleAllowed(PluginId plugin, bool allowed);

    /// Veces que se recreó la ventana de `plugin` porque rechazó la escala de contenido (diagnóstico y tests).
    /// @thread main @owner valor @blocking no
    std::uint32_t contentScaleRecreations(PluginId plugin) const;

    /// WS-126 (diagnóstico): de la última vez que se recreó la ventana de `plugin` por la escala, el motivo y la traza
    /// de escala de la ventana destruida (EditorSurfaceInfo::scaleTrace); vacío si no se recreó.
    /// @thread main @owner valor @blocking no
    std::string recreationNote(PluginId plugin) const;

    // --- WS-125 ------------------------------------------------------------------------------------------------------
    /// Guardián del primer plano del proceso (ver ForegroundKeeper en el .cpp): `prevent` rechaza la activación de una
    /// ventana nuestra sin petición del cliente ni gesto del usuario mientras el primer plano es de otra aplicación;
    /// `giveBack` devuelve el primer plano si aun así una ventana nuestra lo toma. Ambos activos por defecto; el motor
    /// los fija con EngineOptions::foregroundGuardian; BACKLINEDSP_NO_FOREGROUND_GUARDIAN=1 en el entorno impide poner
    /// los ganchos en cualquier proceso; los tests combinan las capas. @thread main @owner sin transferencia @blocking
    /// no
    static void setForegroundKeeper(bool prevent, bool giveBack);
    static bool foregroundPreventionEnabled();
    static bool foregroundReturnEnabled();
    /// ¿Están puestos los ganchos del guardián? Sólo con algún host vivo, alguna capa activa, sin
    /// BACKLINEDSP_NO_FOREGROUND_GUARDIAN=1 en el entorno y en el hilo de mensajes; se quitan con el último host, en el
    /// hilo que los puso. @thread main @owner valor @blocking no
    static bool foregroundHooksInstalled();

    /// Registro de devoluciones del guardián (una línea por devolución, como mucho 64 sin recoger). El motor lo vacía
    /// en cada pump() y lo pasa al registro de su informe de diagnóstico. @thread main @owner valor @blocking no
    static std::vector<std::string> takeForegroundLog();
    /// Añade una línea al registro (el guardián; los tests, para comprobar el camino hasta el informe).
    /// @thread main @owner copia @blocking no
    static void appendForegroundLog(std::string line);

    /// Activaciones rechazadas por el guardián (diagnóstico). @thread main @owner valor @blocking no
    static std::uint32_t foregroundActivationsRefused();

    /// Veces que el guardián devolvió el primer plano a otra aplicación (diagnóstico). @thread main @owner valor
    /// @blocking no
    static std::uint32_t foregroundReturns();

    // --- WS-183 ------------------------------------------------------------------------------------------------------
    /// Sistema de ventanas con el que se cede el primer plano antes de destruir u ocultar un editor (ver
    /// ForegroundSystem); nullptr = el del sistema. Para tests con un doble. @thread main @owner compartido
    /// @blocking no
    void setForegroundSystem(std::shared_ptr<ForegroundSystem> system);

    /// WS-183 (QA, H1): Anterior/Siguiente de la barra de host. Oculta el editor de `from` después de que el llamante
    /// haya abierto o mostrado el de `to`; si el primer plano era la ventana de `from` (o una suya), pasa a la de `to`
    /// (si está a la vista); nunca a la ventana principal ni a otra. Si el primer plano no era de `from`, no se toca.
    /// @thread main @owner sin transferencia @blocking sí (como hide)
    void hideForNavigation(PluginId from, PluginId to);

    /// Activa (por defecto) o apaga en todo el proceso la cesión del primer plano (WS-183). Además,
    /// BACKLINEDSP_NO_FOREGROUND_HANDOFF=1 en el entorno la apaga (probe A/B con el motor en otro proceso). Devuelve lo
    /// que había (para restaurarlo). @thread main @owner sin transferencia @blocking no
    static bool setForegroundHandoffEnabled(bool enabled);
    /// ¿Está activa la cesión (opción y entorno)? @thread any @owner valor @blocking no
    static bool foregroundHandoffEnabled();

    /// Veces que se cedió el primer plano antes de destruir u ocultar un editor, a otra flotante o a la dueña, y el
    /// primer plano cambió de verdad (diagnóstico y tests). @thread any @owner valor @blocking no
    static std::uint32_t foregroundHandoffs();
    /// WS-183 (QA, H5): cesiones que el sistema rechazó o tras las que el primer plano no estaba en el destino. No se
    /// reintentan; cada una deja una línea «WS-183: …» en el registro del guardián (takeForegroundLog), que el motor
    /// pasa a su informe como `editor.foregroundHandoff`. @thread any @owner valor @blocking no
    static std::uint32_t foregroundHandoffsUnconfirmed();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace backlinedsp::plugins_detail
