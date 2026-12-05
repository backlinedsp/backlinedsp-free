#pragma once

// WS-123 (parte UI): la ventana del editor es *propiedad* (owned) de la ventana de la app. Esta clase reúne lo que
// hace falta para ello y lo comparten el panel del hueco (PluginScreen) y las ventanas flotantes (FloatingEditors):
//
//  - qué HWND se manda como `ownerWindow` en `editor.open`/`editor.show` (sólo en Windows y sólo con la conexión local;
//    0 mientras las ventanas están soltadas),
//  - si un editor publicado ya tiene a la app como dueña (`editors[id].owner`): entonces no hace falta `placeBelow` ni
//    el sondeo de 250 ms; si no (0, motor antiguo, otro HWND, soltado) vale el respaldo de WS-092,
//  - la mitigación «soltar y recuperar» (ADR-0009, punto 4 bis): antes de las órdenes que pueden bloquear main del
//    motor y mientras el latido diga que está ocupado o no conteste, suelta TODAS las ventanas owned de otros
//    procesos y las recupera cuando el motor vuelve a estar libre (decide OwnerCoupling, ejecuta OwnedWindows),
//  - tras recuperar, o al reconectar con el motor, cierra y reabre con dueño los editores que no lo recuperaron.
//
// Habla con el motor sólo por IRackSource (avisos de LinkEvent y el estado publicado). @thread UI

#include "backlinedsp/ui/OwnedWindows.h"
#include "backlinedsp/ui/rack/OwnerCouplingLogic.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <thread>
#include <vector>

namespace backlinedsp::ui
{
/// Margen entre recuperar la propiedad y comprobar que el motor publicó a la app como dueña (el motor lo lee del SO
/// al publicar). Pasado el margen, el editor que no la tenga se cierra y se reabre con dueño.
inline constexpr std::int64_t kOwnerVerifyGraceMs = 1500;

class EditorOwnership
{
public:
    /// Quien muestra editores (el panel, las flotantes). @thread UI
    class Listener
    {
    public:
        virtual ~Listener() = default;
        /// Cambió el acoplamiento (se soltaron o recuperaron las ventanas): revisar si hace falta el respaldo.
        virtual void ownershipChanged()
        {
        }
        /// El editor de `plugin` no tiene a la app como dueña pasada la comprobación: si es suyo, lo cierra y lo vuelve
        /// a abrir con dueño y devuelve true.
        virtual bool reopenOwned(PluginId plugin)
        {
            (void)plugin;
            return false;
        }
    };

    struct Stats
    {
        int releases = 0;      ///< veces que se soltó
        int recoveries = 0;    ///< veces que se recuperó
        int reopens = 0;       ///< editores cerrados y reabiertos por no tener dueño
        int lastReleased = 0;  ///< ventanas soltadas la última vez
        int lastRecovered = 0; ///< ventanas recuperadas la última vez
        double lastReleaseMs = 0.0;
        double lastRecoverMs = 0.0;
    };

    /// `windows` nulo = la del sistema (OwnedWindows::createNative). Se engancha como observador de `source`.
    explicit EditorOwnership(IRackSource& source, std::shared_ptr<OwnedWindows> windows = nullptr);
    ~EditorOwnership();
    EditorOwnership(const EditorOwnership&) = delete;
    EditorOwnership& operator=(const EditorOwnership&) = delete;

    /// HWND de la ventana de nivel superior de la app (el `getNativeHandle()` del peer de la ventana principal).
    void setAppWindowProvider(std::function<void*()> provider);
    /// Sólo pruebas: reloj en ms (por defecto, steadyNowMs).
    void setClock(std::function<std::int64_t()> clock);
    /// Sólo pruebas y medidas: con false la mitigación «soltar y recuperar» no actúa (los dueños siguen aplicándose);
    /// sirve para medir cuánto se congela la app sin ella. Por defecto true.
    void setMitigationEnabled(bool enabled) noexcept
    {
        mitigation_ = enabled;
    }
    [[nodiscard]] bool mitigationEnabled() const noexcept
    {
        return mitigation_;
    }

    void addListener(Listener* listener);
    void removeListener(Listener* listener);

    /// Windows, conexión local y ventana de la app conocida.
    [[nodiscard]] bool enabled() const;
    /// HWND de la app como número, 0 si no está habilitado.
    [[nodiscard]] std::uint64_t appWindowNumber() const;
    /// Lo que va en `focus.ownerWindow`: el HWND de la app, o 0 si no está habilitado o las ventanas están soltadas
    /// (con el motor ocupado no se vuelve a acoplar nada).
    [[nodiscard]] std::uint64_t ownerWindowForCommand() const;
    /// El motor publica a la app como dueña de esa ventana.
    [[nodiscard]] bool ownsEditor(const EditorWindowInfo& published) const;
    /// Dueña publicada y acoplamiento activo: el SO coloca la ventana, sin `placeBelow` ni sondeo.
    [[nodiscard]] bool coupledFor(const EditorWindowInfo& published) const;
    [[nodiscard]] bool released() const noexcept
    {
        return logic_.released();
    }
    [[nodiscard]] const OwnerCoupling& logic() const noexcept
    {
        return logic_;
    }
    [[nodiscard]] const OwnedWindows& windows() const noexcept
    {
        return *windows_;
    }
    [[nodiscard]] const Stats& stats() const noexcept
    {
        return stats_;
    }

    /// Paso periódico desde el temporizador de la vista (tras `IRackSource::update`): estado del enlace, silencio del
    /// latido y comprobación de dueños. Barato. @thread UI
    void poll();
    /// Espera a que termine la suelta en hilo auxiliar que haya en curso (la reactiva). Toda otra llamada a las
    /// ventanas la espera antes, así que sólo hace falta para leer `windows()` o `stats()` tras un aviso `pong`.
    /// Barata.
    void waitBackground();

    /// Sólo pruebas: aviso del enlace como lo entregaría la fuente.
    void onLink(const LinkEvent& event);

private:
    void apply(OwnerCoupling::Action action, std::int64_t now);
    void releaseInBackground(void* app);
    void verifyOwners();
    void notifyChanged();
    [[nodiscard]] std::int64_t now() const;

    IRackSource& source_;
    std::shared_ptr<OwnedWindows> windows_;
    std::function<void*()> appProvider_;
    std::function<std::int64_t()> clock_;
    std::vector<Listener*> listeners_;
    OwnerCoupling logic_;
    Stats stats_;
    bool lastUp_ = false;
    std::thread releaseThread_; ///< suelta reactiva: el motor está ocupado, no se espera en el hilo de la UI
    std::atomic<int> backgroundReleased_{0};
    std::atomic<double> backgroundReleaseMs_{0.0};
    bool mitigation_ = true;
    std::int64_t verifyAtMs_ = 0; ///< 0 = nada que comprobar
};
} // namespace backlinedsp::ui
