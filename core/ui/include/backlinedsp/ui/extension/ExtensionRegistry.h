#pragma once

// Registro de las extensiones de la interfaz (WS-190 b, ADR-0015, I1). Lo crea `RackView` con las extensiones que la
// app le entrega (`AppRootOptions::extensions` → `AppShellOptions::extensions` → `RackViewOptions::extensions`) y es
// quien las resuelve para quien las pinta: qué pestañas, entradas de paleta, capas y secciones de Ajustes hay, con su
// `Availability` y su `LockInfo`, y la unión de `cutDetail`. `Hidden` no sale en ninguna lista; `Locked` sale marcada
// para que el contenedor pinte la tarjeta. Un id repetido (de extensión, de contribución del mismo tipo o de ayuda) se
// rechaza SIN romper nada: se queda la primera, se anota en `rejected()` y en el log de JUCE (no hay `jassert`: el
// rechazo es un camino normal que las pruebas comprueban).
// @thread main @owner RackView @blocking no

#include "backlinedsp/ui/CortesPanel.h"
#include "backlinedsp/ui/extension/UiExtension.h"
#include "backlinedsp/ui/rack/PaletteLogic.h"
#include "backlinedsp/ui/rack/SessionLogic.h" // ExtensionMenuEntry

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp::ui::ext
{
/// Una contribución con lo que el contenedor necesita para pintarla. @thread main @owner valor @blocking no
template <class Contribution> struct Resolved
{
    UiExtension* owner = nullptr;                        ///< quien la aporta (para `runAction`)
    Availability availability = Availability::Available; ///< nunca `Hidden`
    LockInfo lock;                                       ///< sólo con `Locked`
    Contribution contribution;
};

class ExtensionRegistry
{
public:
    explicit ExtensionRegistry(UiExtensions extensions = {});
    ~ExtensionRegistry();
    ExtensionRegistry(const ExtensionRegistry&) = delete;
    ExtensionRegistry& operator=(const ExtensionRegistry&) = delete;

    /// Sin ninguna extensión aceptada: no hay nada que añadir; las extensiones sólo suman pestañas al panel de cortes.
    /// En la app la barra existe siempre («Avisos» e «Historial de cortes»); en un `RackView` sin shell la parte de
    /// avisos está apagada por defecto.
    [[nodiscard]] bool empty() const noexcept
    {
        return extensions_.empty();
    }
    [[nodiscard]] const UiExtensions& extensions() const noexcept
    {
        return extensions_;
    }
    [[nodiscard]] UiExtension* find(std::string_view id) const noexcept;
    /// Lo que se rechazó y por qué (ids repetidos), en orden. Vacío si todo entró.
    [[nodiscard]] const std::vector<std::string>& rejected() const noexcept
    {
        return rejected_;
    }

    /// Registra los textos de ayuda de las extensiones no ocultas y les llama a `attach` (antes de crear ninguna
    /// vista). Idempotente mientras no se llame a `detach`.
    void attach(ExtensionContext& context);
    /// Llama a `detach` a cada extensión y retira sus textos de ayuda. Idempotente.
    void detach();
    [[nodiscard]] bool attached() const noexcept
    {
        return attached_;
    }

    // ---- Contribuciones resueltas (sin las de extensiones `Hidden`, en el orden de registro)
    [[nodiscard]] std::vector<Resolved<CutsTabContribution>> cutsTabs();
    [[nodiscard]] std::vector<Resolved<LayerContribution>> layers();
    [[nodiscard]] std::vector<Resolved<SettingsContribution>> settingsSections();

    /// Las entradas de la paleta que se ofrecen hoy (sin las ocultas, sin las que necesitan enlace si no lo hay y sin
    /// las que SHOW no permite). Con `Locked` se ofrecen igual (WS-269: atenuadas, `dimmed`, con
    /// `LockInfo::badge` en `hint`): al elegirlas, `runPaletteCommand` explica.
    [[nodiscard]] std::vector<PaletteCommand> paletteCommands(bool linkAlive, bool showMode);
    /// Ejecuta la entrada con ese id de contribución. `Locked` sin `readOnlyWhenLocked`: no la ejecuta y enseña la
    /// explicación de `LockInfo` con `context.showNotice`. false si no existe o está oculta.
    bool runPaletteCommand(std::string_view contributionId, ExtensionContext& context);

    /// WS-353 (d): las entradas de menú que se ofrecen hoy (sin las de extensiones ocultas, en orden de registro; las
    /// `Locked` marcadas como tales, con su rótulo; las de `MenuTarget` fuera de rango se rechazan con aviso, una vez).
    /// Se consulta en cada refresco de la shell (no sólo al abrir un menú): la extensión devuelve el título en el
    /// idioma vigente en cada llamada.
    [[nodiscard]] std::vector<ExtensionMenuEntry> menuEntries();
    /// Ejecuta la entrada de menú con ese id. `Locked` sin `readOnlyWhenLocked`: no la ejecuta y enseña la explicación
    /// de `LockInfo` con `context.showNotice`. false si no existe o está oculta.
    bool runMenuEntry(std::string_view contributionId, ExtensionContext& context);

    /// WS-269: pasa `change` a cada extensión no oculta (en orden de registro; siempre, con el panel cerrado también)
    /// y dice si cambió la disponibilidad o el `LockInfo` de alguna desde la última vez (o desde `attach`). `Hidden` se
    /// decide al adjuntar: una extensión que pasa de o a `Hidden` en caliente se anota en `rejected()` (una vez); si
    /// estaba oculta sigue oculta, y si no lo estaba se trata como `Locked`. @thread main @blocking no
    bool handleChange(const RackChange& change);
    /// WS-269: la app decide de nuevo qué extensiones están ocultas (es lo que hace `RackView::refreshExtensions`, la
    /// llamada explícita de la app: «cambió la disponibilidad»). No la usa `handleChange`. Sin efecto antes de
    /// `attach`. Cumple el contrato de ciclo de vida (WS-269 d2b, CA-b9): una oculta que pasa a visible recibe su
    /// ayuda y `attach` (con el contexto de `attach`) y una adjuntada que pasa a oculta recibe `detach` y retira su
    /// ayuda; `detach()` del registro llama una sola vez a cada adjuntada.
    void redecideHidden();
    /// WS-269: la disponibilidad que ve el registro (la de la extensión con el contrato de `Hidden` aplicado).
    [[nodiscard]] Availability effectiveAvailability(const UiExtension& extension) const noexcept;

    /// Unión (una por línea) de `cutDetail` de las extensiones `Available`; vacío si ninguna dice nada.
    [[nodiscard]] std::string cutDetail(const CutEntry& entry) const;

private:
    void reject(std::string message);
    void rejectOnce(std::string message); ///< como `reject`, sin repetir un mensaje ya anotado
    void attachOne(std::size_t i);        ///< ayuda y `attach` de la extensión `i` (WS-269)
    void detachOne(std::size_t i);        ///< `detach` y retirada de la ayuda de la extensión `i`, si estaba adjuntada
    /// Firma de `availability()` + `lockInfo()` efectivos de todas las extensiones (WS-269).
    [[nodiscard]] std::string signature() const;

    UiExtensions extensions_;
    std::vector<std::string> rejected_;
    std::vector<std::vector<help::Entry>> helpOf_; ///< WS-269: la ayuda que entró de cada extensión (por posición)
    std::vector<bool> attachedExt_;                ///< WS-269: a cuáles se les llamó a `attach` y aún no a `detach`
    ExtensionContext* context_ = nullptr;          ///< WS-269: el de `attach`, para adjuntar las que pasan a visibles
    bool attached_ = false;
    std::vector<bool> hiddenAtAttach_; ///< WS-269: `Hidden` al adjuntar (mismo orden que `extensions_`)
    std::vector<bool> hotHiddenNoted_; ///< WS-269: ya se anotó el cambio de o a `Hidden` en caliente
    std::string signature_;            ///< WS-269: la última firma vista
};

/// Las pestañas aportadas por el registro tal como las recibe el panel de cortes (sin las `Hidden`): la única
/// implementación, la usan `RackView::refreshExtensions` y las pruebas. `context` debe vivir lo que las pestañas.
[[nodiscard]] std::vector<CortesTabSpec> cutsTabSpecs(ExtensionRegistry& registry, ExtensionContext& context);
} // namespace backlinedsp::ui::ext
