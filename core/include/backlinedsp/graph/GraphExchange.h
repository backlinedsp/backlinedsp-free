#pragma once

// Traspaso lock-free de grafos compilados entre main (productor) y audio (consumidor): "preparar en main, aplicar con
// swap atómico, liberar en main" (ADR-0005), con la adopción en dos bloques de ADR-0006 §5. Lo usa
// AudioGraph; se expone para poder probarlo aislado (WS-011).

#include <cstddef>
#include <cstdint>
#include <memory>

namespace backlinedsp
{
/// Grafo listo para el audio: orden de proceso, buffers, identidades de conexión para las transiciones, medidores y
/// punteros prestados (no propios) a las PluginInstance, a las líneas de retardo del PDC y a los bloques de control,
/// que posee AudioGraph para que sobrevivan a las recompilaciones (ADR-0006 §5). Opaco: se define en core/src/graph
/// (WS-011).
/// @thread construido y destruido en main; leído sólo por audio mientras está vivo @owner GraphExchange @blocking rt
class CompiledGraph;

/// Capacidad de la cola audio -> main de grafos retirados. Ajustar tras WS-003/WS-007.
inline constexpr std::size_t kGraphRetireQueueCapacity = 8;

/// Lo que el audio procesa en un bloque. Con `incoming` no nulo es uno de los `fadeBlocks` últimos bloques de `live`
/// (el número `fadeBlock` del fundido de salida): se funden de salida las conexiones que `incoming` cambia. Con
/// `fadingIn` es uno de los `fadeBlocks` primeros de `live` (`firstBlock` en el primero): se funden de entrada las que
/// cambiaron (ADR-0006 §5 y anexo I punto 5: fundido mínimo de 64 muestras).
/// @thread audio @owner punteros prestados hasta el próximo acquire() @blocking rt
struct GraphFrame
{
    CompiledGraph* live = nullptr;     ///< grafo con el que procesar este bloque; nullptr = aún no hay ninguno
    CompiledGraph* incoming = nullptr; ///< grafo escenificado: se adopta tras el último bloque del fundido de salida
    bool firstBlock = false;           ///< primer bloque de `live`
    bool fadingIn = false;             ///< bloque del fundido de entrada de `live` (WS-011 c)
    std::uint32_t fadeBlock = 0;       ///< posición de este bloque en su fundido, de 0 a fadeBlocks - 1 (WS-011 c)
    std::uint32_t fadeBlocks = 1;      ///< bloques de cada fundido de salida y de entrada (WS-011 c)
};

/// Intercambio de grafos compilados. Protocolo (ADR-0005 anexo B, con la adopción de ADR-0006 §5); K = fadeBlocks():
///  1. main: publish(next) deja `next` en un slot atómico `pending` (exchange). Si había otro pendiente que el audio no
///     llegó a tomar, main lo recupera del exchange y lo destruye él mismo: el audio nunca lo vio.
///  2. audio: acquire() al inicio de cada bloque.
///     a) Sin grafo vivo (arranque): exchange(pending, nullptr) y, si hay uno, lo adopta en el acto con firstBlock y
///        empieza su fundido de entrada.
///     b) En los K bloques del fundido de entrada del vivo: {vivo, nullptr, fadingIn}; no escenifica nada.
///     c) Con uno escenificado: sus K bloques de fundido de salida devuelven {vivo, escenificado, fadeBlock = 0..K-1};
///        en el siguiente lo adopta, empuja el vivo a la cola SPSC de retirados (el hueco se comprobó en d) y devuelve
///        {nuevo, nullptr, firstBlock, fadingIn}.
///     d) Si no, y la cola de retirados tiene hueco: exchange(pending, nullptr); si obtiene uno lo escenifica y
///        devuelve {vivo, escenificado, fadeBlock = 0}. Con la cola llena no toma nada y reintenta en el siguiente.
///     Un grafo recién adoptado vive al menos K bloques antes de escenificar otro. El audio nunca libera memoria.
///  3. main: collectRetired() vacía la cola y destruye los grafos retirados.
/// Con K = 1 (bloques de 64 muestras o más) es la adopción en dos bloques original: escenificar en k y adoptar en k+1.
/// @thread ver métodos (main produce, audio consume) @owner AudioGraph @blocking ver métodos
class GraphExchange
{
public:
    virtual ~GraphExchange() = default;

    /// Publica `next` para el próximo bloque. Devuelve su generación (1, 2, 3…).
    /// @thread main @owner toma la propiedad de `next` @blocking no (puede destruir un pendiente no adoptado)
    virtual std::uint64_t publish(std::unique_ptr<CompiledGraph> next) = 0;

    /// Grafos de este bloque según el paso 2 del protocolo; live == nullptr si aún no hay ninguno.
    /// @thread audio @owner punteros prestados hasta el próximo acquire() @blocking rt
    virtual GraphFrame acquire() noexcept = 0;

    /// Destruye los grafos que el audio retiró. Devuelve cuántos.
    /// @thread main @owner destruye lo retirado @blocking no (libera memoria, nunca en audio)
    virtual std::size_t collectRetired() = 0;

    /// Generación del grafo que el audio usa ahora (0 = ninguno); cambia al adoptar (paso 2b), no al escenificar. El
    /// audio empuja el viejo a la cola antes de publicarla (release). Una instancia o línea de retardo retirada en la
    /// generación G puede destruirse cuando liveGeneration() >= G y, después, collectRetired() vació la cola.
    /// @thread any @owner valor @blocking rt
    virtual std::uint64_t liveGeneration() const noexcept = 0;

    /// Con el callback parado (dispositivo cerrado), adopta el escenificado y después el pendiente, sin fundido de
    /// salida, y retira los anteriores desde main. El primer bloque del adoptado empieza su fundido de entrada.
    /// @thread main, sólo con el callback parado @owner sin transferencia @blocking no
    virtual void adoptWhileStopped() = 0;

    /// Fija K, los bloques de cada fundido de salida y de entrada (mínimo 1; 1 por defecto). AudioGraph lo pone en
    /// prepareToRender() a ⌈kMinTransitionFadeSamples / maxBlockSize⌉ para que ningún fundido baje de 64 muestras
    /// (ADR-0006 anexo I punto 5). Añadido en WS-011 c.
    /// @thread main, sólo con el callback parado @owner sin transferencia @blocking no
    virtual void setFadeBlocks(std::uint32_t blocks) = 0;

    /// K vigente. @thread any @owner valor @blocking rt
    [[nodiscard]] virtual std::uint32_t fadeBlocks() const noexcept = 0;
};

/// Crea el intercambio (WS-011). @thread main @owner el llamante recibe la propiedad @blocking no
std::unique_ptr<GraphExchange> createGraphExchange(std::size_t retireCapacity = kGraphRetireQueueCapacity);
} // namespace backlinedsp
