// GraphExchange (ADR-0005 §5 y anexo B; adopción en dos bloques de ADR-0006 §5 y anexo A, `acquire`).

#include "backlinedsp/graph/GraphExchange.h"

#include "audio/SpscQueue.h"
#include "graph/CompiledGraph.h"

#include <algorithm>
#include <atomic>

namespace backlinedsp
{
namespace
{
/// Slot atómico `pending` (main -> audio), grafo vivo y escenificado (sólo audio, o main con el callback parado) y
/// cola SPSC de retirados (audio -> main). El audio nunca libera memoria: sólo hace exchange, loads, stores y un push.
class GraphExchangeImpl final : public GraphExchange
{
public:
    explicit GraphExchangeImpl(std::size_t retireCapacity)
        : capacity_(std::max<std::size_t>(retireCapacity, 1)), retired_(capacity_)
    {
    }

    ~GraphExchangeImpl() override
    {
        // Sólo con el callback parado: main es dueño de todo lo que queda.
        delete pending_.exchange(nullptr, std::memory_order_acq_rel);
        delete staged_;
        delete live_;
        collectRetired();
    }

    std::uint64_t publish(std::unique_ptr<CompiledGraph> next) override
    {
        if (next == nullptr)
            return 0;
        const std::uint64_t generation = ++nextGeneration_;
        next->generation = generation;
        // Un pendiente que el audio no llegó a tomar vuelve aquí y lo destruye main: el audio nunca lo vio.
        delete pending_.exchange(next.release(), std::memory_order_acq_rel);
        return generation;
    }

    GraphFrame acquire() noexcept override
    {
        const std::uint32_t blocks = fadeBlocks_.load(std::memory_order_relaxed);
        if (live_ == nullptr)
        {
            // a) Arranque: se adopta en el acto y empieza su fundido de entrada.
            CompiledGraph* first = pending_.exchange(nullptr, std::memory_order_acq_rel);
            if (first == nullptr)
                return {};
            live_ = first;
            firstBlockPending_ = false;
            liveGeneration_.store(first->generation, std::memory_order_release);
            return startFadeIn(blocks);
        }
        if (firstBlockPending_)
        {
            // Primer bloque tras adoptWhileStopped(): entra con fundido y no escenifica nada.
            firstBlockPending_ = false;
            return startFadeIn(blocks);
        }
        if (fadeInDone_ < blocks)
        {
            // b) Resto del fundido de entrada: no se escenifica otro hasta que acabe.
            return {live_, nullptr, false, true, fadeInDone_++, blocks};
        }
        if (staged_ != nullptr)
        {
            // c) Resto del fundido de salida del vivo y, tras su último bloque, la adopción. El hueco en la cola se
            // comprobó al escenificar y sólo el audio empuja.
            if (stagingDone_ < blocks)
                return {live_, staged_, false, false, stagingDone_++, blocks};
            const bool pushed = retired_.tryPush(live_);
            (void)pushed;
            live_ = staged_;
            staged_ = nullptr;
            liveGeneration_.store(live_->generation, std::memory_order_release); // la cola antes que la generación
            return startFadeIn(blocks);
        }
        // d) Escenificar sólo si hay hueco para retirar el vivo al adoptar (sizeApprox nunca subestima el hueco desde
        // el productor: main sólo puede vaciar).
        if (retired_.sizeApprox() < capacity_)
        {
            CompiledGraph* incoming = pending_.exchange(nullptr, std::memory_order_acq_rel);
            if (incoming != nullptr)
            {
                staged_ = incoming;
                stagingDone_ = 1;
                return {live_, staged_, false, false, 0, blocks};
            }
        }
        return {live_, nullptr, false, false, 0, blocks};
    }

    std::size_t collectRetired() override
    {
        std::size_t count = 0;
        CompiledGraph* graph = nullptr;
        while (retired_.tryPop(graph))
        {
            delete graph;
            ++count;
        }
        return count;
    }

    std::uint64_t liveGeneration() const noexcept override
    {
        return liveGeneration_.load(std::memory_order_acquire);
    }

    void adoptWhileStopped() override
    {
        collectRetired();
        if (staged_ != nullptr)
        {
            delete live_;
            live_ = staged_;
            staged_ = nullptr;
        }
        if (CompiledGraph* next = pending_.exchange(nullptr, std::memory_order_acq_rel); next != nullptr)
        {
            delete live_;
            live_ = next;
        }
        if (live_ != nullptr)
        {
            firstBlockPending_ = true;
            liveGeneration_.store(live_->generation, std::memory_order_release);
        }
    }

    void setFadeBlocks(std::uint32_t blocks) override
    {
        fadeBlocks_.store(std::max<std::uint32_t>(blocks, 1), std::memory_order_relaxed);
    }

    std::uint32_t fadeBlocks() const noexcept override
    {
        return fadeBlocks_.load(std::memory_order_relaxed);
    }

private:
    /// Primer bloque de `live_`: adopción y primer bloque de su fundido de entrada.
    GraphFrame startFadeIn(std::uint32_t blocks) noexcept
    {
        fadeInDone_ = 1;
        return {live_, nullptr, true, true, 0, blocks};
    }

    static_assert(std::atomic<CompiledGraph*>::is_always_lock_free, "el slot pending debe ser lock-free");
    static_assert(std::atomic<std::uint64_t>::is_always_lock_free, "liveGeneration debe ser lock-free");

    const std::size_t capacity_;
    audio_detail::SpscQueue<CompiledGraph*> retired_;
    std::atomic<CompiledGraph*> pending_{nullptr};
    std::atomic<std::uint64_t> liveGeneration_{0};
    std::uint64_t nextGeneration_ = 0; ///< sólo main
    CompiledGraph* live_ = nullptr;    ///< sólo audio (main con el callback parado)
    CompiledGraph* staged_ = nullptr;  ///< sólo audio (main con el callback parado)
    bool firstBlockPending_ = false;   ///< lo fija main con el callback parado; lo consume el audio
    std::uint32_t fadeInDone_ = 0;     ///< bloques del fundido de entrada de `live_` ya devueltos (sólo audio)
    std::uint32_t stagingDone_ = 0;    ///< bloques del fundido de salida hacia `staged_` ya devueltos (sólo audio)
    std::atomic<std::uint32_t> fadeBlocks_{1}; ///< K: lo fija main con el callback parado
};
} // namespace

std::unique_ptr<GraphExchange> createGraphExchange(std::size_t retireCapacity)
{
    return std::make_unique<GraphExchangeImpl>(retireCapacity);
}
} // namespace backlinedsp
