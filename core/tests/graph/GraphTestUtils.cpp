#include "GraphTestUtils.h"

#include "graph/GraphCompiler.h"

#include <cmath>
#include <stdexcept>

namespace backlinedsp::test
{
ChannelStrip linearChannel(std::uint32_t id, std::vector<int> inputs, std::vector<int> outputs,
                           std::vector<std::uint32_t> chain)
{
    ChannelStrip strip;
    strip.id = ChannelId{id};
    strip.inputs = std::move(inputs);
    strip.outputs = std::move(outputs);
    for (std::uint32_t plugin : chain)
        strip.chain.push_back(PluginId{plugin});
    return strip;
}

ChannelStrip busChannel(std::uint32_t id, int width, std::vector<int> outputs, std::vector<std::uint32_t> chain)
{
    ChannelStrip strip = linearChannel(id, {}, std::move(outputs), std::move(chain));
    strip.kind = ChannelKind::Bus;
    strip.busWidth = width;
    return strip;
}

SendStrip sendToBus(std::uint32_t nd, std::uint32_t bus, bool preFader)
{
    SendStrip send;
    send.id = ndNode(nd);
    send.toBus = ChannelId{bus};
    send.preFader = preFader;
    return send;
}

SendStrip sendToKey(std::uint32_t nd, std::uint32_t plugin)
{
    SendStrip send;
    send.id = ndNode(nd);
    send.toSidechain = PluginId{plugin};
    return send;
}

InputFn impulseAt(std::vector<int> channels)
{
    return [channels](int channel, std::int64_t sample)
    {
        if (sample != 0)
            return 0.0f;
        for (int c : channels)
            if (c == channel)
                return 1.0f;
        return 0.0f;
    };
}

GraphRig::GraphRig(int maxBlockSamples, int inputs, int outputs, std::size_t retireCapacity)
    : committer(retireCapacity), maxBlock(maxBlockSamples), numInputs(inputs), numOutputs(outputs)
{
    committer.setTarget({maxBlock, numInputs, numOutputs});
}

FakePlugin& GraphRig::addPlugin(std::uint32_t id, int numChannels, FakePlugin::Config config)
{
    auto fake = std::make_unique<FakePlugin>(config);
    ProcessSetup setup;
    setup.maxBlockSize = maxBlock;
    setup.numChannels = numChannels;
    setup.sidechainChannels = fake->description().sidechainChannels; // con bus siempre (ADR-0006 §3)
    if (!fake->prepare(setup))
        throw std::runtime_error("FakePlugin::prepare falló");
    auto& ref = *fake;
    plugins_[id] = std::move(fake);
    return ref;
}

FakePlugin& GraphRig::plugin(std::uint32_t id)
{
    return *plugins_.at(id);
}

std::vector<graph_detail::PluginSlot> GraphRig::slots() const
{
    std::vector<graph_detail::PluginSlot> result;
    for (const auto& [id, fake] : plugins_)
        result.push_back(
            {PluginId{id}, fake.get(), fake->lastSetup().numChannels, fake->lastSetup().sidechainChannels});
    return result;
}

CommitResult GraphRig::commit(const GraphDescription& description)
{
    const auto table = slots();
    return committer.commit(description, table);
}

CommitResult GraphRig::commitRack(const RackLayout& rack)
{
    return commit(describeRack(rack));
}

CommitResult GraphRig::setOptions(const GraphCompileOptions& options)
{
    const auto table = slots();
    return committer.setCompileOptions(options, table);
}

Capture GraphRig::render(int blocks, const InputFn& input, std::vector<GraphFrame>* frames)
{
    const auto n = static_cast<std::size_t>(maxBlock);
    std::vector<std::vector<float>> in(static_cast<std::size_t>(numInputs), std::vector<float>(n));
    std::vector<std::vector<float>> out(static_cast<std::size_t>(numOutputs), std::vector<float>(n));
    std::vector<const float*> inPtrs;
    std::vector<float*> outPtrs;
    for (auto& v : in)
        inPtrs.push_back(v.data());
    for (auto& v : out)
        outPtrs.push_back(v.data());
    Capture capture(static_cast<std::size_t>(numOutputs));
    for (int b = 0; b < blocks; ++b)
    {
        for (int c = 0; c < numInputs; ++c)
            for (std::size_t i = 0; i < n; ++i)
                in[static_cast<std::size_t>(c)][i] =
                    input ? input(c + 1, position_ + static_cast<std::int64_t>(i)) : 0.0f;
        for (auto& v : out)
            std::fill(v.begin(), v.end(), 0.0f);
        DeviceBlock block{
            inPtrs.data(), numInputs, outPtrs.data(), numOutputs, maxBlock, static_cast<std::uint64_t>(b), 0};
        const GraphFrame frame = committer.exchange().acquire();
        if (frames != nullptr)
            frames->push_back(frame);
        if (frame.live != nullptr)
            graph_detail::runPlan(*frame.live, block, maxBlock);
        for (int c = 0; c < numOutputs; ++c)
            capture[static_cast<std::size_t>(c)].insert(capture[static_cast<std::size_t>(c)].end(),
                                                        out[static_cast<std::size_t>(c)].begin(),
                                                        out[static_cast<std::size_t>(c)].end());
        position_ += maxBlock;
    }
    committer.exchange().collectRetired();
    return capture;
}

void GraphRig::renderRaw(const DeviceBlock& block)
{
    const GraphFrame frame = committer.exchange().acquire();
    if (frame.live != nullptr)
        graph_detail::runPlan(*frame.live, block, block.numSamples);
    committer.exchange().collectRetired();
}

std::string connectionName(const Connection& connection)
{
    return graph_detail::formatNodeId(connection.from) + "->" + graph_detail::formatNodeId(connection.to) +
           (connection.toPort == InputPort::Sidechain ? ":sc" : "");
}

std::map<std::string, int> delayMap(const LatencyReport& report)
{
    std::map<std::string, int> result;
    for (const auto& d : report.delays)
        result[connectionName(d.connection)] = d.delaySamples;
    return result;
}

std::map<std::string, std::pair<int, int>> pathMap(const LatencyReport& report)
{
    std::map<std::string, std::pair<int, int>> result;
    for (const auto& p : report.channels)
        result["ch" + std::to_string(p.channel.value)] = {p.samples, p.compensationSamples};
    return result;
}

std::optional<std::pair<int, int>> nodeLatency(const LatencyReport& report, NodeId node)
{
    for (const auto& n : report.nodes)
        if (n.node == node)
            return std::pair<int, int>{n.inputSamples, n.outputSamples};
    return std::nullopt;
}

std::map<std::int64_t, float> nonZero(const std::vector<float>& signal)
{
    std::map<std::int64_t, float> result;
    for (std::size_t i = 0; i < signal.size(); ++i)
        if (std::fabs(signal[i]) > 1e-6f)
            result[static_cast<std::int64_t>(i)] = signal[i];
    return result;
}

bool hasWarning(const CommitResult& result, GraphWarningKind kind, NodeId node, std::optional<int> value)
{
    for (const auto& w : result.warnings)
        if (w.kind == kind && w.node == node && (!value || w.value == *value))
            return true;
    return false;
}

TransitionSets transitionSets(const CompiledGraph& before, const GraphDescription& beforeDesc,
                              const CompiledGraph& after, const GraphDescription& afterDesc)
{
    std::set<std::uint64_t> oldIds;
    std::set<std::uint64_t> newIds;
    for (const auto& id : before.identities)
        oldIds.insert(id.id);
    for (const auto& id : after.identities)
        newIds.insert(id.id);
    TransitionSets sets;
    for (const auto& id : before.identities)
        if (newIds.count(id.id) == 0)
            sets.fadeOut.insert(connectionName(beforeDesc.connections[before.edges[id.edge].connection]));
    for (const auto& id : after.identities)
    {
        const std::string name = connectionName(afterDesc.connections[after.edges[id.edge].connection]);
        (oldIds.count(id.id) == 0 ? sets.fadeIn : sets.kept).insert(name);
    }
    return sets;
}

RackLayout buildScenario(GraphRig& rig, bool worst, bool zeroCost)
{
    return buildScenario([&rig](std::uint32_t id, const FakePlugin::Config& config) { rig.addPlugin(id, 2, config); },
                         worst, zeroCost);
}

RackLayout buildScenario(const AddPluginFn& add, bool worst, bool zeroCost)
{
    static constexpr int kLatencyPool[] = {0, 0, 0, 64, 0, 70, 0, 184, 0, 0, 0, 32}; // pdc_model.py (WS-003)
    constexpr int kChannels = 64;
    constexpr int kSlots = 8;
    constexpr int kBuses = 8;
    RackLayout rack;
    std::uint32_t nextPlugin = 1;
    std::uint32_t nextNd = 1;
    for (int c = 1; c <= kChannels; ++c)
    {
        ChannelStrip strip = linearChannel(static_cast<std::uint32_t>(c), {2 * c - 1, 2 * c}, {2 * c - 1, 2 * c}, {});
        for (int k = 0; k < kSlots; ++k)
        {
            int latency = kLatencyPool[(c + 3 * k) % 12];
            if (worst && c == 1 && k == 0)
                latency = 1074; // Graillon 3 (WS-003)
            FakePlugin::Config config;
            config.latency = latency;
            config.zeroCost = zeroCost;
            add(nextPlugin, config);
            strip.chain.push_back(PluginId{nextPlugin++});
        }
        for (int b = 1; b <= kBuses; ++b)
            strip.sends.push_back(sendToBus(nextNd++, static_cast<std::uint32_t>(kChannels + b)));
        rack.channels.push_back(std::move(strip));
    }
    for (int b = 1; b <= kBuses; ++b)
    {
        FakePlugin::Config config;
        config.zeroCost = zeroCost;
        add(nextPlugin, config);
        rack.channels.push_back(
            busChannel(static_cast<std::uint32_t>(kChannels + b), 2, {127 + 2 * b, 128 + 2 * b}, {nextPlugin++}));
    }
    return rack;
}
} // namespace backlinedsp::test
