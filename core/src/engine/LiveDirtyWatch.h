#pragma once

// WS-249 (a, CA-a5): comprobación de `dirty` con carátula abierta, con coste acotado. Un cambio hecho sólo dentro de la
// carátula de un plugin (un preset, una muestra: estado que no es un parámetro) nadie lo notifica al motor; para que la
// sesión pase a `dirty` igualmente, el motor mira de vez en cuando el estado de los plugins QUE TIENEN LA CARÁTULA
// ABIERTA y lo compara con una referencia propia de cada uno. Nunca serializa la sesión: el coste de una pasada es el
// getState() de UN plugin más una comparación de bytes, independiente del tamaño de la sesión (la primera versión
// capturaba todos los plugins y serializaba la sesión entera cada 1,5 s: 237 ms de main con una sesión de 9,3 MB).
//
// Reglas:
//  - Una carátula recién abierta no se compara enseguida: algunos plugins cambian su estado al abrirla (tamaño,
//  pestaña,
//    analizador). La primera muestra se toma `settleDelay` después de verla abierta y la referencia se fija cuando dos
//    muestras seguidas son iguales; mientras tanto nada de lo que cambie cuenta como cambio.
//  - Con referencia, una muestra distinta es un cambio hecho en la carátula: quien llama marca la sesión como
//    modificada y el plugin para el autoguardado, y la referencia pasa a ser esa muestra (WS-254): cada cambio se
//    cuenta una vez y quien llama sigue llamando a pump() con la sesión ya modificada (antes se paraba y el
//    autoguardado no recibía los cambios siguientes hechos sólo en la carátula).
//  - Como mucho una pasada por llamada a pump(): la del plugin más atrasado. Cada plugin espera entre dos pasadas
//    max(minInterval, dutyFactor x lo que tardó su última pasada), con tope maxInterval: uno lento se mira menos (con
//    el factor por defecto, ninguno ocupa más del 1 % de main), pero una pasada no se puede partir: su coste es el de
//    un getState() de ese plugin.
//  - Un plugin que no entrega su estado no cuenta como cambio (el cierre sigue del lado seguro: WS-233).
//  - Tras guardar, la referencia de los que ya la tenían pasa a ser lo guardado (rearm); tras un cue, todos vuelven a
//    esperar a que su estado se estabilice (resettle); al cambiar de sesión, clear().
// Sin JUCE. No es API pública.

#include "backlinedsp/Ids.h"
#include "backlinedsp/engine/Engine.h" // LiveDirtyPass
#include "backlinedsp/plugins/PluginTypes.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>

namespace backlinedsp::engine_detail
{
/// Tiempos de LiveDirtyWatch. @thread any @owner valor @blocking no
struct LiveDirtyTiming
{
    std::chrono::milliseconds settleDelay{1000};  ///< primera muestra tras ver la carátula abierta (o tras un cue)
    std::chrono::milliseconds minInterval{1000};  ///< mínimo entre dos pasadas del mismo plugin
    std::chrono::milliseconds maxInterval{30000}; ///< máximo, para plugins muy lentos
    double dutyFactor = 100.0;                    ///< intervalo >= dutyFactor x lo que tardó la pasada anterior
};

/// Ver la cabecera. @thread main @owner EngineImpl @blocking ver pump()
class LiveDirtyWatch
{
public:
    using Clock = std::chrono::steady_clock;
    /// Estado vivo de un plugin; nullopt (o vacío) si no lo entrega. @thread main
    using Probe = std::function<std::optional<PluginState>(PluginId)>;
    /// Estado guardado de un plugin (rearm); nullptr si no hay uno fiable (p. ej. su getState falló al guardar).
    using Saved = std::function<const PluginState*(PluginId)>;

    /// `clock` vacío = steady_clock (los tests lo sustituyen). @blocking no
    explicit LiveDirtyWatch(LiveDirtyTiming timing = {}, std::function<Clock::time_point()> clock = {});

    /// Lista de plugins con la carátula abierta: olvida los que ya no están y empieza a vigilar los nuevos (su primera
    /// muestra, settleDelay después). @blocking no
    void setOpenEditors(std::span<const PluginId> open);

    /// Como mucho una pasada: la del plugin más atrasado cuya hora haya llegado (getState() + comparación). nullopt si
    /// no tocaba ninguna. Si `armed && changed`, el estado cambió respecto a la referencia, que pasa a ser el nuevo
    /// (WS-254).
    /// @blocking sí (lo que tarde `probe`, el getState() de un plugin)
    std::optional<LiveDirtyPass> pump(const Probe& probe);

    /// Tras guardar: los que tenían referencia pasan a tener la guardada (`saved`; sin ella, vuelven a esperar a que
    /// su estado se estabilice). Los que aún esperaban siguen esperando. @blocking no (copia los blobs guardados)
    void rearm(const Saved& saved);

    /// Tras un cue (o cualquier cambio conocido del estado de los plugins): todos olvidan su referencia y vuelven a
    /// esperar settleDelay y dos muestras iguales. @blocking no
    void resettle();

    /// Sesión sustituida: nada que vigilar hasta la próxima setOpenEditors(). @blocking no
    void clear();

    /// Plugins vigilados (diagnóstico y tests). @blocking no
    [[nodiscard]] std::size_t watched() const noexcept;

    /// ¿Tiene ya referencia? (diagnóstico y tests). @blocking no
    [[nodiscard]] bool armed(PluginId plugin) const;

private:
    struct Entry
    {
        bool armed = false;
        std::optional<PluginState> sample; ///< armed: la referencia; si no, la última muestra (o ninguna)
        Clock::time_point due{};
        Clock::duration interval{};
    };

    Clock::duration intervalFor(double ms) const;
    Clock::time_point now() const;

    LiveDirtyTiming timing_;
    std::function<Clock::time_point()> clock_;
    std::map<std::uint32_t, Entry> entries_;
};
} // namespace backlinedsp::engine_detail
