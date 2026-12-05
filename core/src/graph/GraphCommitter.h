#pragma once

// Tubería de commit en main (ADR-0006 anexo B, `commit`): compila, publica en GraphExchange y, sólo si compila, guarda
// la descripción, el informe de latencia y las latencias asumidas. Con error, el grafo vivo, description() y la
// generación no cambian. AudioGraph la compone con la tabla de plugins, los controles, el render y el mantenimiento;
// le enlaza sus recursos estables con un CompileBinder antes de publicar. No es API pública.

#include "backlinedsp/graph/AudioGraph.h"
#include "backlinedsp/graph/GraphExchange.h"
#include "graph/DelayLine.h"
#include "graph/GraphCompiler.h"

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace backlinedsp::graph_detail
{
/// Formato del dispositivo con el que se compila: tamaño de los buffers y canales físicos disponibles (avisos
/// MissingPhysicalChannel). @thread main @owner valor @blocking no
struct CompileTarget
{
    int maxBlockSize = kDefaultCompileBlockSize;
    int numInputs = -1;          ///< < 0: sin dispositivo abierto
    int numOutputs = -1;         ///< < 0: sin dispositivo abierto
    double sampleRate = 48000.0; ///< rampas de control del plan
    bool shareSendLines = true;  ///< CompileRequest::shareSendLines (false sólo para medir)
};

/// Enlaza un plan recién compilado con los recursos estables de AudioGraph (bloques de control, líneas de bypass,
/// tablas del recall y medidores) antes de publicarlo, y se entera de la generación publicada para retirar lo que el
/// plan nuevo ya no usa (ADR-0006 §5). @thread main @owner AudioGraph @blocking no
class CompileBinder
{
public:
    virtual ~CompileBinder() = default;

    /// Antes de publicar `graph` (compilado de `description`). @thread main @owner sin transferencia @blocking no
    virtual void bind(CompiledGraph& graph, const GraphDescription& description) = 0;

    /// Se publicó el plan enlazado en bind() con `generation`. @thread main @owner sin transferencia @blocking no
    virtual void published(std::uint64_t generation) = 0;
};

/// @thread main (salvo exchange().acquire(), que es del audio) @owner AudioGraph @blocking ver métodos
class GraphCommitter
{
public:
    /// @thread main @owner crea el intercambio y el pool de líneas @blocking no
    explicit GraphCommitter(std::size_t retireCapacity = kGraphRetireQueueCapacity);

    GraphCommitter(const GraphCommitter&) = delete;
    GraphCommitter& operator=(const GraphCommitter&) = delete;

    /// Fija el formato para las próximas compilaciones (prepareToRender lo llama con el callback parado).
    /// @thread main @owner sin transferencia @blocking no
    void setTarget(const CompileTarget& target) noexcept
    {
        target_ = target;
    }

    [[nodiscard]] const CompileTarget& target() const noexcept
    {
        return target_;
    }

    /// Enlazador de recursos (nullptr = ninguno: tests del compilador). @thread main @owner no toma la propiedad
    /// @blocking no
    void setBinder(CompileBinder* binder) noexcept
    {
        binder_ = binder;
    }

    /// Valida, compila y publica `description` con las opciones vigentes.
    /// @thread main @owner sin transferencia @blocking no (asigna; nunca espera al audio)
    CommitResult commit(const GraphDescription& description, std::span<const PluginSlot> plugins);

    /// Recompila la descripción vigente con `options`; si falla, las opciones no cambian.
    /// @thread main @owner sin transferencia @blocking no (asigna)
    CommitResult setCompileOptions(const GraphCompileOptions& options, std::span<const PluginSlot> plugins);

    [[nodiscard]] const GraphDescription& description() const noexcept
    {
        return description_;
    }

    [[nodiscard]] GraphCompileOptions compileOptions() const noexcept
    {
        return options_;
    }

    /// Informe del último grafo publicado. @thread main @owner referencia prestada hasta el próximo commit
    [[nodiscard]] const LatencyReport& latencyReport() const noexcept
    {
        return report_;
    }

    /// Latencias reportadas por los plugins del último grafo publicado (ordenadas por id).
    [[nodiscard]] const std::vector<PluginLatency>& assumedLatencies() const noexcept
    {
        return latencies_;
    }

    /// Generación del último grafo publicado (0 = ninguno). No es la viva: ver GraphExchange::liveGeneration().
    [[nodiscard]] std::uint64_t generation() const noexcept
    {
        return generation_;
    }

    [[nodiscard]] GraphExchange& exchange() noexcept
    {
        return *exchange_;
    }

    [[nodiscard]] DelayLinePool& delayLines() noexcept
    {
        return lines_;
    }

private:
    CommitResult compileAndPublish(const GraphDescription& description, const GraphCompileOptions& options,
                                   std::span<const PluginSlot> plugins);

    DelayLinePool lines_; ///< antes que el intercambio: los grafos (que las referencian) se destruyen primero
    std::unique_ptr<GraphExchange> exchange_;
    CompileTarget target_;
    GraphDescription description_;
    GraphCompileOptions options_;
    LatencyReport report_;
    std::vector<PluginLatency> latencies_;
    std::uint64_t generation_ = 0;
    CompileBinder* binder_ = nullptr;
};
} // namespace backlinedsp::graph_detail
