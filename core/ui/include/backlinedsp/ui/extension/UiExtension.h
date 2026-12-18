#pragma once

// Enchufe de la interfaz (WS-190 b, ADR-0015, I1): una edición añade pestañas del panel de cortes, capas de la ventana,
// entradas de la paleta y de la barra de menús, secciones de Ajustes y textos de ayuda sin que `core/ui` sepa qué
// edición es. `core/ui` no sabe de licencias: sólo ve `Availability` y `LockInfo`, que decide la app. Las extensiones
// se montan al compilar: la app de cada edición las mete en `AppRootOptions::extensions` y el AppRoot las pasa a la
// ventana (AppShell → RackView → `ExtensionRegistry`). Una extensión habla con el motor sólo por `IRackSource` (vía
// `ExtensionContext`): las órdenes tipadas de core, y las de los módulos del motor con `sendExtensionCommand` y
// `engineModules()` (WS-260 e5, enchufe del motor, ADR-0015 I2).
//
// Hilo y propiedad (ADR-0005, anexo A): todo corre en el hilo de mensajes de la interfaz; nada de esto se toca desde el
// hilo de audio, el de red ni los hilos del motor. Ninguna llamada bloquea.
//   - `UiExtension` @thread main @owner shared_ptr (la app que la crea y el `ExtensionRegistry`; las pruebas también la
//     retienen) @blocking no
//   - `ExtensionView` @thread main @owner su contenedor de core/ui (la pestaña, la capa o la sección) @blocking no
//   - `ExtensionContext` @thread main @owner AppShell (vive lo mismo que la ventana) @blocking no
//   - contribuciones y `LockInfo` @thread main @owner valor @blocking no

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/DesignComponent.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/rack/AppShellLogic.h" // ShellNotice
#include "backlinedsp/ui/rack/CutsModel.h"     // CutEntry
#include "backlinedsp/ui/rack/RackState.h"     // IRackSource, RackChange

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace backlinedsp::ui::ext
{
/// Cómo se presenta una contribución. @thread main @owner valor @blocking no
enum class Availability : std::uint8_t
{
    Available, ///< se usa
    Locked,    ///< se ve atenuada; en lugar de la vista enseña la tarjeta LockInfo (Pro sin licencia válida)
    Hidden     ///< no aparece en ningún sitio
};

/// Explicación de lo atenuado. UTF-8. @thread main @owner valor @blocking no
struct LockInfo
{
    std::string title;       ///< «Función de BacklineDSP Pro»
    std::string reason;      ///< el motivo concreto, en frases completas (WS-269: lo decide la app según el caso)
    std::string actionLabel; ///< «Cargar licencia…»; vacío = sin botón
    std::string actionId;    ///< lo recibe `UiExtension::runAction()` al pulsar el botón
    /// WS-269: frase de la línea de motivo al elegir la entrada de paleta bloqueada; vacío = «title. reason»
    std::string line;
    /// WS-269: rótulo a la derecha de la entrada de paleta bloqueada (letra de la interfaz); vacío = ninguno
    std::string badge;
    /// WS-269: id de ayuda del botón de la tarjeta; vacío = sin ayuda (como antes)
    std::string actionHelpId;
    bool operator==(const LockInfo&) const = default;
};

/// Cuerpo de una pestaña, capa o sección aportada. @thread main @owner su contenedor de core/ui @blocking no
class ExtensionView : public DesignComponent
{
public:
    /// Alto que necesita con ese ancho; el contenedor pone el Viewport. @blocking no
    virtual int layoutFor(int width) = 0;
    /// Pasa a verse o deja de verse (empezar o parar peticiones periódicas). @blocking no
    virtual void shownChanged(bool shown)
    {
        (void)shown;
    }
    /// Lo que cambió en la fuente (mismo flujo que `RackView`). @blocking no
    virtual void handleChange(const RackChange& change)
    {
        (void)change;
    }
    /// Reloj de 1 s del contenedor (textos «hace N s»), con el reloj del contenedor. @blocking no
    virtual void tick(std::int64_t nowMs)
    {
        (void)nowMs;
    }

    // ---- Lo que el contenedor pone al crear la vista (WS-261): una vista que lleva sus propios datos (la lista de
    // procesos de la Pro) pide volver a medirse cuando le llegan y lee el reloj del contenedor. Ambos pueden estar
    // vacíos (una vista suelta en una prueba): la vista debe aguantarlo.
    /// Pide al contenedor que vuelva a repartir el panel (cambió algo que altera lo que mide `layoutFor`). No la
    /// llames desde `layoutFor`. @blocking no
    std::function<void()> requestLayout;
    /// Reloj de pared del contenedor en ms desde 1970 (las pruebas lo inyectan). Vacío = el del sistema.
    std::function<std::int64_t()> clock;
    /// Ahora, según `clock`.
    [[nodiscard]] std::int64_t nowMs() const
    {
        return clock ? clock() : juce::Time::currentTimeMillis();
    }
    /// Llama a `requestLayout` si existe.
    void relayout() const
    {
        if (requestLayout)
            requestLayout();
    }
};

/// WS-269 (d2b): entrada de la lista de avisos que pone una extensión. Siempre ámbar (nunca afecta al sonido, así que
/// nunca sale en rojo) y no es de la sesión (no se va al abrir otra). La clave de la lista es
/// «ext:<extensionId>:<key>». @thread main @owner valor @blocking no
struct ExtensionAlert
{
    std::string extensionId;
    std::string key;
    std::string text;
    std::string actionLabel; ///< rótulo del botón de la fila; vacío = sin botón
    std::string actionId;    ///< lo recibe `UiExtension::runAction` al tocar el botón
    bool operator==(const ExtensionAlert&) const = default;
};

/// Lo que la ventana presta a las extensiones; vive lo mismo que la shell. @thread main @owner AppShell @blocking no
class ExtensionContext
{
public:
    virtual ~ExtensionContext() = default;
    virtual IRackSource& source() = 0; ///< estado y órdenes tipadas de core
    [[nodiscard]] virtual bool showMode() const = 0;
    [[nodiscard]] virtual bool linkAlive() const = 0;
    virtual void showNotice(const ShellNotice& notice, int durationMs) = 0;
    virtual void copyToClipboard(const std::string& utf8, const std::string& statusText) = 0;
    /// Capa aportada (`LayerContribution`): la shell la abre bajo la barra superior, como Ajustes (cierra la anterior,
    /// el panel de cortes y la paleta; id desconocido, oculto o no permitido con SHOW = no hace nada).
    virtual void openLayer(std::string_view layerId) = 0;
    virtual void openCutsPanel(std::string_view tabId) = 0; ///< el panel de cortes en esa pestaña ("" = «Cortes»)
    /// Ajustes en esa sección aportada (p. ej. un botón de licencia).
    virtual void openSettings(std::string_view sectionId) = 0;
    [[nodiscard]] virtual std::filesystem::path userDataDirectory() const = 0;

    // --- WS-260 (e5): módulos del motor. No son puras: AppShell y el contexto mínimo del Rack usan lo de source().
    /// Módulos del motor (`welcome.modules` y `modules.<id>`). Por defecto, los de source(). @blocking no
    [[nodiscard]] virtual const EngineModules& engineModules()
    {
        return source().engineModules();
    }
    /// Orden a un módulo del motor (`<módulo>.<orden>`); ver IRackSource::sendExtensionCommand. Por defecto, por
    /// source(). La respuesta llega una vez, en el hilo de mensajes, mientras viva la FUENTE aunque la vista que la
    /// pidió ya no exista: quien capture una vista o un componente debe protegerse (`juce::Component::SafePointer` o un
    /// token `std::weak_ptr`), y el callback no debe destruir la fuente. @blocking no
    virtual CommandResult sendExtensionCommand(std::string type, std::string jsonData,
                                               std::function<void(const ExtensionReply&)> onReply)
    {
        return source().sendExtensionCommand(std::move(type), std::move(jsonData), std::move(onReply));
    }
    // --- fin WS-260 (e5) ---

    // --- WS-269 (d2b): lista de avisos, reinicio del motor y diálogo de archivo. No son puras: el contexto mínimo del
    // Rack y los de prueba no hacen nada (por defecto).
    /// Pone (o sustituye, con la misma clave) un aviso de la extensión en la lista de avisos. La lista no se abre sola.
    /// El botón de la fila llama a `UiExtension::runAction(actionId)` de esa extensión; ese camino no destruye el botón
    /// mientras se ejecuta (la lista retira las filas con diferido) y puede volver a llamar a
    /// `postAlert`/`removeAlert`.
    virtual void postAlert(const ExtensionAlert& alert)
    {
        (void)alert;
    }
    /// Quita el aviso `<extensionId>:<key>` de la lista (no existir no es un error).
    virtual void removeAlert(std::string_view extensionId, std::string_view key)
    {
        (void)extensionId;
        (void)key;
    }
    /// Por qué no se puede «Reiniciar el motor» ahora (motor ajeno, SHOW, cambios que no se pueden guardar, reinicio en
    /// curso o ninguna forma de reiniciar); vacío = se puede. Por defecto, un motivo fijo.
    [[nodiscard]] virtual std::string engineRestartBlockedReason() const
    {
        return i18n::tr("app.settings.engineRestart.blocked");
    }
    /// Empieza «Reiniciar el motor» SIN la pregunta de confirmación (quien llama ya avisó del corte), con las mismas
    /// comprobaciones; si algo lo impide devuelve el motivo y no hace nada. Vacío = empezó (el progreso sale en la
    /// lista, como siempre). Por defecto, `engineRestartBlockedReason()`.
    virtual std::string requestEngineRestart()
    {
        return engineRestartBlockedReason();
    }
    /// Diálogo del sistema para elegir un archivo que abrir, por la guarda única de diálogos de la ventana. true = se
    /// pidió y `chosen` se llamará UNA vez, desde el hilo de mensajes (ruta vacía si se canceló o la guarda estaba
    /// ocupada); false = no hay diálogo (sin ventana o sin inyectar) y `chosen` no se llama. Por defecto, false.
    virtual bool chooseFileToOpen(std::string title, std::string patterns,
                                  std::function<void(const std::filesystem::path&)> chosen)
    {
        (void)title;
        (void)patterns;
        (void)chosen;
        return false;
    }
    // --- fin WS-269 (d2b) ---

    // --- WS-353 (c): navegación a un canal de la propia aplicación.
    /// Lleva a la pantalla del canal `channelId` («ch2»): la misma que abre el nombre del canal en el Rack. Como hace
    /// Ajustes al navegar (`onOpenMapping`), cierra antes la capa aportada que estuviera abierta. Un id vacío, mal
    /// formado o de un canal que no existe NO hace nada (ni cierra la capa). La shell NO lo bloquea con SHOW (ir a
    /// mirar un canal no edita nada): quien lo ofrece decide qué hacer con SHOW (la revisión de la Pro atenúa su
    /// botón). Lo ignoran los contextos sin shell (por defecto no hace nada). Añadido compatible. @blocking no
    virtual void goToChannel(std::string_view channelId)
    {
        (void)channelId;
    }
    // --- fin WS-353 (c) ---
};

/// Pestaña del panel de cortes. «Cortes» es de core y va siempre la primera; con una sola pestaña no hay barra.
struct CutsTabContribution
{
    std::string id;             ///< identifica la pestaña: lo usa `ExtensionContext::openCutsPanel`
    std::string title;          ///< «Procesos»
    std::string accessibleName; ///< «Pestaña Procesos del equipo»
    std::string helpId;         ///< id de ayuda del botón de la pestaña
    /// Con `Locked`: true = la vista se ve en sólo lectura con la tarjeta encima (lo que la sesión ya tiene
    /// programado); false = la tarjeta ocupa el lugar de la vista y la vista ni se crea.
    bool readOnlyWhenLocked = false;
    std::function<std::unique_ptr<ExtensionView>(ExtensionContext&)> create;
};

/// Capa de la ventana, como Ajustes: «Revisión antes del show», «Informe del bolo», «Historial». WS-353 (c): la shell
/// la aloja (`ExtensionLayerHost`) al llamar a `ExtensionContext::openLayer`: cabecera con `title` y «Cerrar», Esc la
/// cierra y el cuerpo es la vista de `create`. Con `Locked` y sin `readOnlyWhenLocked` el cuerpo es la tarjeta de
/// `LockInfo`; con `readOnlyWhenLocked` se crea la vista igual. Una sola capa aportada a la vez, que se excluye con
/// Ajustes. Una extensión que pasa a `Hidden` en caliente se trata como `Locked` (la capa sigue con su tarjeta); la
/// capa sólo se cierra si deja de existir en el registro. La vista puede cerrar la capa, abrir otra o ir a un canal
/// desde su propio botón: se destruye después, fuera de su callback. Con SHOW: `readOnlyInShow` = se abre (la vista
/// decide qué deja de hacer); false = no se abre.
struct LayerContribution
{
    std::string id, title, helpId;
    bool readOnlyInShow = true; ///< con SHOW se abre igual, en sólo lectura (ADR-0012 decisión 5)
    bool readOnlyWhenLocked = false;
    std::function<std::unique_ptr<ExtensionView>(ExtensionContext&)> create;
};

/// Entrada de la paleta (Ctrl+K).
struct PaletteContribution
{
    std::string id;    ///< «acme.ejemplo.open»
    std::string title; ///< texto visible de la entrada
    std::string alias; ///< texto de búsqueda no visible
    bool needsLink = false;
    bool allowedInShow = true;
    /// Con `Locked`: true = se ejecuta igual (abre su vista en sólo lectura); false = la entrada se ve y, al elegirla,
    /// enseña la explicación de `LockInfo` en un aviso en lugar de ejecutarse.
    bool readOnlyWhenLocked = false;
    std::function<void(ExtensionContext&)> run;
};

/// Menú de la barra al que va una entrada aportada (WS-353 d). El orden es el de la barra.
enum class MenuTarget : std::uint8_t
{
    File,
    View,
    Audio,
    Help
};

/// Entrada de la barra de menús (WS-353 d). Va al final del menú de destino, sin separador, en el orden de registro
/// de las extensiones. Con `Locked` sale atenuada (con el rótulo `badge` o, si no tiene, `LockInfo::badge`) y, al
/// elegirla, enseña la explicación de `LockInfo` en un aviso (como la paleta). Sin extensiones los menús no cambian.
/// Sirve también en la barra del sistema de macOS: usa el mismo modelo. Sin mnemónicos propios.
struct MenuContribution
{
    std::string id;    ///< «acme.ejemplo.menu»: estable; es lo que recibe la orden al elegirla
    std::string title; ///< texto visible, ya en el idioma vigente (se pide cada vez que se abre el menú)
    MenuTarget menu = MenuTarget::View;
    /// Rótulo a la derecha de la entrada (p. ej. «Pro»); vacío = ninguno. Con `Locked` y vacío se usa
    /// `LockInfo::badge`. `core/ui` no sabe qué significa: sólo lo pinta.
    std::string badge;
    bool needsLink = false;
    bool allowedInShow = true;
    /// Con `Locked`: true = se ejecuta igual (abre su vista en sólo lectura); false = enseña la explicación.
    bool readOnlyWhenLocked = false;
    std::function<void(ExtensionContext&)> run;
};

/// Sección de Ajustes, detrás de las de core (WS-269 d2b: Ajustes las lista tras «Datos y sesión»; con `Locked` el
/// botón sale atenuado y la vista se crea en sólo lectura).
struct SettingsContribution
{
    std::string id, title;
    std::string helpId; ///< WS-269: ayuda del botón de la sección
    bool readOnlyWhenLocked = false;
    std::function<std::unique_ptr<ExtensionView>(ExtensionContext&, bool editable)> create;
};

/// Paquete de contribuciones de una función. Lo crea la app y lo recibe `AppRootOptions::extensions`.
/// @thread main @owner shared_ptr (la app y el `ExtensionRegistry`) @blocking no
class UiExtension
{
public:
    virtual ~UiExtension() = default;
    [[nodiscard]] virtual std::string_view id() const noexcept = 0; ///< «core.processes», «acme.diagnostics»
    /// La decide la app (licencia). `Locked` atenúa todas sus contribuciones; `Hidden` las quita.
    [[nodiscard]] virtual Availability availability() const noexcept = 0;
    [[nodiscard]] virtual LockInfo lockInfo() const
    {
        return {};
    }
    /// WS-269: lo que cambió en la fuente, a todas las extensiones no ocultas, siempre (también con el panel cerrado) y
    /// antes de que el Rack lo reparta. Aquí se relee lo que decide la disponibilidad; después el registro compara
    /// `availability()` y `lockInfo()` y, si cambiaron, rehace las pestañas. Contrato: `availability()` puede pasar
    /// entre `Available` y `Locked` después de `attach`; `Hidden` se decide al adjuntar. Vuelve en < 1 ms.
    /// @thread main @blocking no
    virtual void handleChange(const RackChange& change)
    {
        (void)change;
    }
    /// Se llama al pulsar el botón de la tarjeta `LockInfo` con su `actionId`.
    virtual void runAction(std::string_view actionId, ExtensionContext& context)
    {
        (void)actionId;
        (void)context;
    }

    virtual std::vector<CutsTabContribution> cutsTabs()
    {
        return {};
    }
    virtual std::vector<LayerContribution> layers()
    {
        return {};
    }
    virtual std::vector<PaletteContribution> paletteCommands()
    {
        return {};
    }
    virtual std::vector<SettingsContribution> settingsSections()
    {
        return {};
    }
    /// WS-353 (d): entradas de la barra de menús.
    virtual std::vector<MenuContribution> menuEntries()
    {
        return {};
    }
    /// Textos de ayuda (ids con su prefijo). Deben ser literales: `help::Entry` guarda `string_view`. Un id que ya
    /// existe (de core o de otra extensión) se rechaza entero con un aviso en el registro (ver
    /// `help::registerEntries`).
    [[nodiscard]] virtual std::vector<help::Entry> helpEntries() const
    {
        return {};
    }
    /// Frase extra en el detalle de un corte del historial de la pestaña Cortes; vacío = nada. Sólo se pide a las
    /// extensiones `Available`.
    [[nodiscard]] virtual std::string cutDetail(const CutEntry& entry) const
    {
        (void)entry;
        return {};
    }

    virtual void attach(ExtensionContext& context) ///< tras crear la shell
    {
        (void)context;
    }
    virtual void detach()
    {
    } ///< antes de destruirla
};

using UiExtensions = std::vector<std::shared_ptr<UiExtension>>;
} // namespace backlinedsp::ui::ext
