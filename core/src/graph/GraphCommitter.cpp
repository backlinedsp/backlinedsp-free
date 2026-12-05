#include "graph/GraphCommitter.h"

#include <utility>

namespace backlinedsp::graph_detail
{
GraphCommitter::GraphCommitter(std::size_t retireCapacity) : exchange_(createGraphExchange(retireCapacity))
{
}

CommitResult GraphCommitter::commit(const GraphDescription& description, std::span<const PluginSlot> plugins)
{
    CommitResult result = compileAndPublish(description, options_, plugins);
    if (result.ok())
        description_ = description;
    return result;
}

CommitResult GraphCommitter::setCompileOptions(const GraphCompileOptions& options, std::span<const PluginSlot> plugins)
{
    CommitResult result = compileAndPublish(description_, options, plugins);
    if (result.ok())
        options_ = options;
    return result;
}

CommitResult GraphCommitter::compileAndPublish(const GraphDescription& description, const GraphCompileOptions& options,
                                               std::span<const PluginSlot> plugins)
{
    CompileRequest request;
    request.description = &description;
    request.plugins = plugins;
    request.options = options;
    request.maxBlockSize = target_.maxBlockSize;
    request.sampleRate = target_.sampleRate;
    request.numPhysicalInputs = target_.numInputs;
    request.numPhysicalOutputs = target_.numOutputs;
    request.shareSendLines = target_.shareSendLines;

    CompileOutcome outcome = compileGraph(request, lines_);
    CommitResult result;
    result.error = outcome.error;
    result.detail = std::move(outcome.detail);
    if (!result.ok())
        return result; // el grafo vivo, la descripción, el informe y la generación no cambian

    if (binder_ != nullptr)
        binder_->bind(*outcome.graph, description);
    const std::uint64_t generation = exchange_->publish(std::move(outcome.graph));
    lines_.markPublished(generation); // las líneas que el plan nuevo no usa se retiran en esta generación
    if (binder_ != nullptr)
        binder_->published(generation);
    report_ = std::move(outcome.report);
    report_.generation = generation;
    latencies_ = std::move(outcome.latencies);
    generation_ = generation;
    result.generation = generation;
    result.warnings = std::move(outcome.warnings);
    return result;
}
} // namespace backlinedsp::graph_detail
