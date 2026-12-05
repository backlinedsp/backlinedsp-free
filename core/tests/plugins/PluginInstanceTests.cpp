// WS-012 CA1: PluginInstance + ParameterModel sobre JUCE con el TestPlugin interno (sin plugins instalados).
// Cada TEST_CASE crea su ScopedJuceRuntime: el hilo del test es "main" (ADR-0005) y los std::thread hacen de audio.

#include "AllocationCounter.h"
#include "TestPlugin.h"

#include "audio/JuceRuntime.h"
#include "plugins/JucePluginEditorHost.h"
#include "plugins/JucePluginFormats.h"
#include "plugins/JucePluginInstance.h"
#include "plugins/ParamProjection.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::plugins_detail;
using backlinedsp::audio_detail::ScopedJuceRuntime;
using backlinedsp::test::allocateProbe;
using backlinedsp::test::ScopedAllocationCounter;
using backlinedsp::test::TestPlugin;
using backlinedsp::test::TestPluginFormat;
using Catch::Approx;

namespace
{
struct Loaded
{
    std::unique_ptr<JucePluginInstance> instance;
    TestPlugin* plugin = nullptr;
};

Loaded loadTestPlugin(TestPlugin::Options options = {})
{
    TestPluginFormat format(PluginFormatId::Vst3, options);
    std::unique_ptr<PluginInstance> created;
    std::string error;
    int calls = 0;
    format.instantiate(test::testPluginDescription(), ProcessSetup{},
                       [&](std::unique_ptr<PluginInstance> instance, std::string message)
                       {
                           ++calls;
                           created = std::move(instance);
                           error = std::move(message);
                       });
    REQUIRE(calls == 1);
    REQUIRE(error.empty());
    REQUIRE(created != nullptr);
    auto* juceInstance = asJucePluginInstance(created.get());
    REQUIRE(juceInstance != nullptr);
    created.release();
    return {std::unique_ptr<JucePluginInstance>(juceInstance), format.lastCreated};
}

struct StereoBlock
{
    explicit StereoBlock(int samples)
        : left(static_cast<std::size_t>(samples)), right(static_cast<std::size_t>(samples))
    {
        pointers = {left.data(), right.data()};
        block = AudioBlock{pointers.data(), 2, samples};
    }

    void fill(float value)
    {
        std::fill(left.begin(), left.end(), value);
        std::fill(right.begin(), right.end(), value);
    }

    std::vector<float> left;
    std::vector<float> right;
    std::array<float*, 2> pointers{};
    AudioBlock block{};
};

std::vector<ParamUpdate> drain(ParameterModel& model)
{
    std::array<ParamUpdate, 64> buffer{};
    std::vector<ParamUpdate> all;
    for (;;)
    {
        const auto count = model.takeUpdates(buffer);
        all.insert(all.end(), buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(count));
        if (count < buffer.size())
            return all;
    }
}

const ParamUpdate* findUpdate(const std::vector<ParamUpdate>& updates, int index)
{
    for (const auto& update : updates)
        if (update.index.value == static_cast<std::uint32_t>(index))
            return &update;
    return nullptr;
}

struct RecordingEvents final : PluginEventListener
{
    void onPluginLatencyChanged(PluginInstance&, int latencySamples) override
    {
        latencies.push_back(latencySamples);
        threads.push_back(std::this_thread::get_id());
    }

    void onPluginParameterLayoutChanged(PluginInstance&, std::uint32_t revision) override
    {
        layouts.push_back(revision);
    }

    std::vector<int> latencies;
    std::vector<std::thread::id> threads;
    std::vector<std::uint32_t> layouts;
};

constexpr ProcessSetup kStereo64{48000.0, 64, 2};

/// Valor normalizado 0..1; AudioParameterFloat::getValue() es privado, se accede por la base.
const juce::AudioProcessorParameter& asBase(const juce::AudioProcessorParameter& parameter)
{
    return parameter;
}
} // namespace

TEST_CASE("plugins: load by uid through the format registry", "[plugins][instance]")
{
    ScopedJuceRuntime runtime;
    PluginFormatRegistry registry;
    for (auto& format : createBuiltInPluginFormats())
        registry.add(std::move(format));
    REQUIRE(registry.find(PluginFormatId::Vst3) != nullptr); // VST3 nativo de JUCE en Windows

    // Un formato con el mismo id sustituye al nativo (así envuelve un módulo opcional).
    auto testFormat = std::make_unique<TestPluginFormat>(PluginFormatId::Vst3);
    auto* testFormatPtr = testFormat.get();
    registry.add(std::move(testFormat));
    REQUIRE(registry.find(PluginFormatId::Vst3) == testFormatPtr);

    std::unique_ptr<PluginInstance> loaded;
    int calls = 0;
    registry.find(PluginFormatId::Vst3)
        ->instantiate(test::testPluginDescription(), kStereo64,
                      [&](std::unique_ptr<PluginInstance> instance, std::string error)
                      {
                          ++calls;
                          CHECK(error.empty());
                          loaded = std::move(instance);
                      });
    REQUIRE(calls == 1); // resuelve dentro de la llamada, una sola vez
    REQUIRE(loaded != nullptr);
    CHECK(loaded->description().ref.uid == test::kTestPluginUid);
    CHECK(loaded->description().ref.name == "WS TestPlugin");

    auto unknown = test::testPluginDescription();
    unknown.ref.uid = "ws.test.missing";
    std::string error;
    registry.find(PluginFormatId::Vst3)
        ->instantiate(unknown, kStereo64,
                      [&](std::unique_ptr<PluginInstance> instance, std::string message)
                      {
                          CHECK(instance == nullptr);
                          error = std::move(message);
                      });
    CHECK(error.rfind("plugin.loadFailed", 0) == 0);
}

TEST_CASE("plugins: registry replaces by id and lists ids", "[plugins][registry]")
{
    PluginFormatRegistry registry;
    CHECK(registry.find(PluginFormatId::Vst3) == nullptr);
    registry.add(std::make_unique<TestPluginFormat>(PluginFormatId::Vst3));
    registry.add(std::make_unique<TestPluginFormat>(PluginFormatId::Clap));
    registry.add(nullptr);
    CHECK(registry.ids() == std::vector<PluginFormatId>{PluginFormatId::Vst3, PluginFormatId::Clap});
    auto replacement = std::make_unique<TestPluginFormat>(PluginFormatId::Vst3);
    auto* replacementPtr = replacement.get();
    registry.add(std::move(replacement));
    CHECK(registry.ids().size() == 2);
    CHECK(registry.find(PluginFormatId::Vst3) == replacementPtr);
    CHECK(registry.find(PluginFormatId::AudioUnit) == nullptr);
}

TEST_CASE("plugins: parameter metadata maps ids names units groups and flags", "[plugins][params]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadTestPlugin();
    auto& params = loaded.instance->parameters();
    REQUIRE(params.size() == test::kTestParamCount);

    const auto gain = params.find(ParamId{1001});
    REQUIRE(gain.has_value());
    CHECK(gain->value == test::kGain);
    CHECK(params.info(*gain).name == "Gain");
    CHECK(params.info(*gain).unit == "dB");
    CHECK(params.info(*gain).numSteps == 0);
    CHECK(hasFlag(params.info(*gain).flags, ParamFlags::Automatable));

    const auto& mode = params.info(ParamIndex{test::kMode});
    CHECK(mode.id == ParamId{1002});
    CHECK(mode.numSteps == 3);
    CHECK(hasFlag(mode.flags, ParamFlags::Discrete));

    const auto& enabled = params.info(ParamIndex{test::kEnabled});
    CHECK(enabled.numSteps == 2);
    CHECK(hasFlag(enabled.flags, ParamFlags::Boolean));

    CHECK(hasFlag(params.info(ParamIndex{test::kBypass}).flags, ParamFlags::Bypass));

    const auto& level = params.info(ParamIndex{test::kLevel});
    CHECK(hasFlag(level.flags, ParamFlags::ReadOnly));
    CHECK_FALSE(hasFlag(level.flags, ParamFlags::Automatable));

    const auto& band = params.info(ParamIndex{test::kBandFreq});
    CHECK(band.id == ParamId{2001});
    CHECK(band.group == "Band 1");
    CHECK(band.unit == "Hz");

    const auto driveId = paramIdFromJuceId("drive");
    CHECK(driveId.value <= 0x7FFF'FFFFu);
    CHECK(params.find(driveId) == std::optional<ParamIndex>{ParamIndex{test::kDrive}});
    CHECK_FALSE(params.find(ParamId{999999}).has_value());
    CHECK(params.value(ParamIndex{test::kDrive}) == Approx(0.25f));
    CHECK(params.layoutRevision() == 0);
}

TEST_CASE("plugins: setValue clamps quantizes and reaches the plugin in the next block", "[plugins][params]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadTestPlugin();
    auto& params = loaded.instance->parameters();
    REQUIRE(loaded.instance->prepare(kStereo64));

    params.setValue(ParamIndex{test::kMode}, 0.4f, ChangeSource::Client);
    CHECK(params.value(ParamIndex{test::kMode}) == 0.5f); // 3 pasos: 0, 0,5, 1
    params.setValue(ParamIndex{test::kGain}, 1.7f, ChangeSource::Midi);
    CHECK(params.value(ParamIndex{test::kGain}) == 1.0f);
    params.setValue(ParamIndex{test::kGain}, std::nanf(""), ChangeSource::Client);
    CHECK(params.value(ParamIndex{test::kGain}) == 0.0f);
    params.setValue(ParamIndex{test::kGain}, 0.5f, ChangeSource::Client); // -24 dB
    params.setValue(ParamIndex{999}, 0.5f, ChangeSource::Client);         // fuera de rango: se ignora

    const auto updates = drain(params);
    const auto* gainUpdate = findUpdate(updates, test::kGain);
    REQUIRE(gainUpdate != nullptr);
    CHECK(gainUpdate->value == 0.5f);
    CHECK(gainUpdate->source == ChangeSource::Client);
    REQUIRE(findUpdate(updates, test::kMode) != nullptr);
    CHECK(updates.size() == 2); // coalescido: un cambio por parámetro

    StereoBlock block(64);
    block.fill(1.0f);
    loaded.instance->process(block.block, {});
    CHECK(block.left[10] == Approx(juce::Decibels::decibelsToGain(-24.0f)).margin(1e-5));
    CHECK(block.right[63] == Approx(juce::Decibels::decibelsToGain(-24.0f)).margin(1e-5));
}

TEST_CASE("plugins: read-only parameters ignore host writes", "[plugins][params]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadTestPlugin();
    auto& params = loaded.instance->parameters();
    params.setValue(ParamIndex{test::kLevel}, 0.8f, ChangeSource::Client);
    CHECK(params.value(ParamIndex{test::kLevel}) == 0.0f);
    CHECK(drain(params).empty());
}

TEST_CASE("plugins: valueToText and textToValue ask the plugin", "[plugins][params]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadTestPlugin();
    auto& params = loaded.instance->parameters();
    CHECK(params.valueToText(ParamIndex{test::kGain}, 0.5f) == "-24.0 dB");
    CHECK(params.valueToText(ParamIndex{test::kMode}, 0.5f) == "Warm");
    const auto value = params.textToValue(ParamIndex{test::kGain}, "-24.0 dB");
    REQUIRE(value.has_value());
    CHECK(*value == Approx(0.5f).margin(1e-5));
    CHECK(params.textToValue(ParamIndex{test::kGain}, "+12").value_or(-1.0f) == Approx(1.0f));
    CHECK_FALSE(params.textToValue(ParamIndex{test::kGain}, "loud").has_value());
    CHECK_FALSE(params.textToValue(ParamIndex{test::kGain}, "").has_value());
    CHECK(params.valueToText(ParamIndex{999}, 0.5f).empty());
}

TEST_CASE("plugins: client gestures are published and not sent to the plugin", "[plugins][params]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadTestPlugin();
    auto& params = loaded.instance->parameters();
    const float before = asBase(loaded.plugin->gain()).getValue();

    params.gesture(ParamIndex{test::kGain}, GesturePhase::Begin, ChangeSource::Client);
    auto updates = drain(params);
    REQUIRE(updates.size() == 1);
    CHECK(updates[0].gestureActive);
    CHECK(updates[0].source == ChangeSource::Client);
    CHECK(asBase(loaded.plugin->gain()).getValue() == before);

    params.setValue(ParamIndex{test::kGain}, 0.75f, ChangeSource::Client);
    updates = drain(params);
    REQUIRE(updates.size() == 1);
    CHECK(updates[0].gestureActive); // el gesto sigue abierto mientras se arrastra

    params.gesture(ParamIndex{test::kGain}, GesturePhase::End, ChangeSource::Client);
    updates = drain(params);
    REQUIRE(updates.size() == 1);
    CHECK_FALSE(updates[0].gestureActive);
}

TEST_CASE("plugins: plugin edits and gestures reach takeUpdates coalesced", "[plugins][params]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadTestPlugin();
    auto& params = loaded.instance->parameters();

    loaded.plugin->beginEditorGesture(test::kGain);
    auto updates = drain(params);
    REQUIRE(updates.size() == 1);
    CHECK(updates[0].gestureActive);
    CHECK(updates[0].source == ChangeSource::Plugin);

    loaded.plugin->gain().setValueNotifyingHost(0.25f);
    loaded.plugin->gain().setValueNotifyingHost(0.3f);
    updates = drain(params);
    REQUIRE(updates.size() == 1); // dos cambios, un delta con el último valor
    CHECK(updates[0].value == Approx(0.3f).margin(1e-5));
    CHECK(updates[0].source == ChangeSource::Plugin);
    CHECK(updates[0].gestureActive);
    CHECK(params.value(ParamIndex{test::kGain}) == Approx(0.3f).margin(1e-5));

    loaded.plugin->endEditorGesture(test::kGain);
    updates = drain(params);
    REQUIRE(updates.size() == 1);
    CHECK_FALSE(updates[0].gestureActive);

    loaded.plugin->simulateEditorEdit(test::kDrive, 0.9f);
    updates = drain(params);
    REQUIRE(updates.size() == 1);
    CHECK(updates[0].index.value == test::kDrive);
    CHECK(updates[0].value == Approx(0.9f));
}

TEST_CASE("plugins: plugin changes from the audio thread are published without allocating", "[plugins][params][rt]")
{
    ScopedJuceRuntime runtime;
    TestPlugin::Options options;
    options.reportLevelFromAudio = true;
    auto loaded = loadTestPlugin(options);
    REQUIRE(loaded.instance->prepare(kStereo64));
    drain(loaded.instance->parameters());

    StereoBlock block(64);
    std::uint64_t allocations = 99;
    std::thread audio(
        [&]
        {
            block.fill(0.5f);
            ScopedAllocationCounter counter;
            for (int i = 0; i < 100; ++i)
                loaded.instance->process(block.block, {});
            allocations = counter.allocations() + counter.deallocations();
        });
    audio.join();
    CHECK(allocations == 0);

    const auto updates = drain(loaded.instance->parameters());
    const auto* level = findUpdate(updates, test::kLevel);
    REQUIRE(level != nullptr);
    CHECK(level->source == ChangeSource::Plugin);
    CHECK(level->value == Approx(0.5f).margin(1e-4));
}

TEST_CASE("plugins: takeUpdates keeps leftovers when the output buffer is small", "[plugins][params]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadTestPlugin();
    auto& params = loaded.instance->parameters();
    for (std::uint32_t i : {0u, 1u, 2u, 5u, 6u})
        params.setValue(ParamIndex{i}, 1.0f, ChangeSource::Session);

    std::array<ParamUpdate, 2> small{};
    CHECK(params.takeUpdates(small) == 2);
    CHECK(params.takeUpdates(small) == 2);
    CHECK(params.takeUpdates(small) == 1);
    CHECK(params.takeUpdates(small) == 0);
}

TEST_CASE("plugins: initial latency is read after prepare without a hot-change event", "[plugins][latency]")
{
    ScopedJuceRuntime runtime;
    TestPlugin::Options options;
    options.latencyAfterPrepare = 64; // como TDR Nova: sólo aparece tras prepareToPlay
    auto loaded = loadTestPlugin(options);
    RecordingEvents events;
    loaded.instance->setEventListener(&events);

    CHECK(loaded.instance->latencySamples() == 0);
    REQUIRE(loaded.instance->prepare(kStereo64));
    CHECK(loaded.instance->latencySamples() == 64);
    CHECK(loaded.plugin->processCalls() == 1); // bloque de precalentamiento
    loaded.instance->dispatchPendingEvents();
    runtime.runFor(60);
    CHECK(events.latencies.empty());
    loaded.instance->setEventListener(nullptr);
}

TEST_CASE("plugins: hot latency change from main fires one event", "[plugins][latency]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadTestPlugin();
    RecordingEvents events;
    loaded.instance->setEventListener(&events);
    REQUIRE(loaded.instance->prepare(kStereo64));

    loaded.plugin->setLatencyFromMainThread(128);
    CHECK(loaded.instance->latencySamples() == 128); // la caché atómica cambia en el acto
    loaded.instance->dispatchPendingEvents();
    REQUIRE(events.latencies == std::vector<int>{128});
    loaded.instance->dispatchPendingEvents();
    CHECK(events.latencies.size() == 1); // sin repetición

    loaded.plugin->setLatencyFromMainThread(32);
    runtime.runFor(kPluginEventPollIntervalMs * 5); // ahora lo entrega el temporizador de main
    CHECK(events.latencies == std::vector<int>{128, 32});
    loaded.instance->setEventListener(nullptr);
}

TEST_CASE("plugins: hot latency change from the audio thread is delivered on main", "[plugins][latency][rt]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadTestPlugin();
    RecordingEvents events;
    loaded.instance->setEventListener(&events);
    REQUIRE(loaded.instance->prepare(kStereo64));

    loaded.plugin->requestLatencyFromAudioThread(256);
    StereoBlock block(64);
    std::uint64_t allocations = 99;
    std::thread audio(
        [&]
        {
            ScopedAllocationCounter counter;
            loaded.instance->process(block.block, {});
            allocations = counter.allocations() + counter.deallocations();
        });
    audio.join();
    CHECK(allocations == 0);
    CHECK(loaded.instance->latencySamples() == 256);
    CHECK(events.latencies.empty()); // nada se entrega desde el audio

    runtime.runFor(kPluginEventPollIntervalMs * 5);
    REQUIRE(events.latencies == std::vector<int>{256});
    CHECK(events.threads[0] == std::this_thread::get_id());
    loaded.instance->setEventListener(nullptr);
}

TEST_CASE("plugins: state round trip restores parameters and opaque data", "[plugins][state]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadTestPlugin();
    auto& params = loaded.instance->parameters();
    params.setValue(ParamIndex{test::kGain}, 0.25f, ChangeSource::Client);
    params.setValue(ParamIndex{test::kMode}, 1.0f, ChangeSource::Client);
    loaded.plugin->notes = "voz principal";

    const auto saved = loaded.instance->getState();
    REQUIRE(saved.has_value());
    CHECK(saved->codec == test::kTestPluginCodec);
    CHECK(saved->data.size() > 12);
    CHECK(loaded.instance->lastStateCallMicros() >= 0);

    params.setValue(ParamIndex{test::kGain}, 0.9f, ChangeSource::Client);
    params.setValue(ParamIndex{test::kMode}, 0.0f, ChangeSource::Client);
    loaded.plugin->notes = "otra";
    drain(params);

    REQUIRE(loaded.instance->setState(*saved));
    CHECK(params.value(ParamIndex{test::kGain}) == Approx(0.25f).margin(1e-5));
    CHECK(params.value(ParamIndex{test::kMode}) == 1.0f);
    CHECK(asBase(loaded.plugin->gain()).getValue() == Approx(0.25f).margin(1e-5));
    CHECK(loaded.plugin->notes == "voz principal");
    const auto updates = drain(params);
    const auto* gainUpdate = findUpdate(updates, test::kGain);
    REQUIRE(gainUpdate != nullptr);
    CHECK(gainUpdate->source == ChangeSource::Session);

    const auto again = loaded.instance->getState();
    REQUIRE(again.has_value());
    CHECK(again->data == saved->data); // round trip exacto del blob

    PluginState wrongCodec = *saved;
    wrongCodec.codec = "juce.vst3";
    CHECK_FALSE(loaded.instance->setState(wrongCodec));
    PluginState garbage{std::string(test::kTestPluginCodec),
                        {std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}, std::byte{5}, std::byte{6},
                         std::byte{7}, std::byte{8}}};
    loaded.instance->setState(garbage);
    CHECK(loaded.plugin->rejectedStates() == 1);
    CHECK(params.value(ParamIndex{test::kGain}) == Approx(0.25f).margin(1e-5));
}

TEST_CASE("plugins: bypass parameter is flagged and keeps latency and processing", "[plugins][bypass]")
{
    ScopedJuceRuntime runtime;
    TestPlugin::Options options;
    options.latencyAfterPrepare = 32;
    auto loaded = loadTestPlugin(options);
    auto& params = loaded.instance->parameters();
    REQUIRE(loaded.instance->prepare(kStereo64));

    std::optional<ParamIndex> bypass;
    for (std::uint32_t i = 0; i < params.size(); ++i)
        if (hasFlag(params.info(ParamIndex{i}).flags, ParamFlags::Bypass))
            bypass = ParamIndex{i};
    REQUIRE(bypass.has_value());
    CHECK(bypass->value == test::kBypass);

    params.setValue(ParamIndex{test::kGain}, 0.5f, ChangeSource::Client); // -24 dB si procesara
    params.setValue(*bypass, 1.0f, ChangeSource::Client);
    const int callsBefore = loaded.plugin->processCalls();
    StereoBlock block(64);
    block.fill(0.0f);
    block.left[0] = 1.0f;
    loaded.instance->process(block.block, {});
    CHECK(loaded.plugin->processCalls() == callsBefore + 1); // el host sigue llamando a process()
    CHECK(block.left[32] == Approx(1.0f));                   // seco y retrasado la latencia
    CHECK(block.left[0] == 0.0f);
    CHECK(loaded.instance->latencySamples() == 32); // la latencia no cambia en bypass

    for (const auto& projected : projectParameters(params))
        CHECK(projected.id != ParamId{1004}); // el bypass propio no entra en la proyección
}

TEST_CASE("plugins: tail length is reported and refreshed on change", "[plugins][tail]")
{
    ScopedJuceRuntime runtime;
    TestPlugin::Options options;
    options.tailSeconds = 2.5;
    auto loaded = loadTestPlugin(options);
    CHECK(loaded.instance->tailSeconds() == 2.5);
    REQUIRE(loaded.instance->prepare(kStereo64));
    CHECK(loaded.instance->tailSeconds() == 2.5);

    loaded.plugin->setTail(4.0);
    loaded.plugin->setLatencyFromMainThread(16); // el plugin avisa de un cambio: el host relee la cola
    loaded.instance->dispatchPendingEvents();
    CHECK(loaded.instance->tailSeconds() == 4.0);
}

TEST_CASE("plugins: parameter layout change bumps revision and notifies", "[plugins][params]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadTestPlugin();
    auto& params = loaded.instance->parameters();
    RecordingEvents events;
    loaded.instance->setEventListener(&events);

    loaded.plugin->announceParameterInfo(); // aviso sin cambios reales: no sube la revisión
    loaded.instance->dispatchPendingEvents();
    CHECK(params.layoutRevision() == 0);
    CHECK(events.layouts.empty());

    loaded.plugin->renameDrive("Saturation");
    loaded.instance->dispatchPendingEvents();
    CHECK(params.layoutRevision() == 1);
    CHECK(events.layouts == std::vector<std::uint32_t>{1});
    CHECK(params.info(ParamIndex{test::kDrive}).name == "Saturation");
    loaded.instance->setEventListener(nullptr);
}

TEST_CASE("plugins: process before prepare is silent and long blocks are split", "[plugins][process]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadTestPlugin();
    StereoBlock block(200);
    block.fill(1.0f);
    loaded.instance->process(block.block, {});
    CHECK(block.left[0] == 0.0f);
    CHECK(block.right[199] == 0.0f);
    CHECK(loaded.plugin->processCalls() == 0);

    REQUIRE(loaded.instance->prepare(kStereo64));
    block.fill(1.0f);
    loaded.instance->process(block.block, {});
    CHECK(loaded.plugin->maxBlockSeen() == 64);
    CHECK(loaded.plugin->processCalls() == 1 + 4); // precalentamiento + 64 + 64 + 64 + 8
    CHECK(block.left[199] == Approx(1.0f));        // ganancia 0 dB, latencia 0

    loaded.instance->release();
    CHECK_FALSE(loaded.instance->isPrepared());
    CHECK(loaded.plugin->releaseCalls() == 1);
}

TEST_CASE("plugins: prepare rejects unsupported layouts", "[plugins][process]")
{
    ScopedJuceRuntime runtime;
    TestPlugin::Options options;
    options.stereoOnly = true;
    auto loaded = loadTestPlugin(options);
    CHECK_FALSE(loaded.instance->prepare(ProcessSetup{48000.0, 64, 1}));
    CHECK_FALSE(loaded.instance->prepare(ProcessSetup{48000.0, 64, 3}));
    CHECK_FALSE(loaded.instance->prepare(ProcessSetup{0.0, 64, 2}));
    CHECK(loaded.instance->prepare(kStereo64));
    CHECK(loaded.instance->currentSetup().numChannels == 2);

    auto mono = loadTestPlugin();
    CHECK(mono.instance->prepare(ProcessSetup{44100.0, 128, 1}));
}

TEST_CASE("plugins: sidechain bus is prepared and receives the key lanes", "[plugins][sidechain][rt]")
{
    ScopedJuceRuntime runtime;
    TestPlugin::Options options;
    options.sidechain = true;
    auto loaded = loadTestPlugin(options);
    CHECK(declaredSidechainChannels(*loaded.plugin) == 2);
    REQUIRE(loaded.instance->prepare(ProcessSetup{48000.0, 64, 2, 2}));
    CHECK(loaded.instance->currentSetup().sidechainChannels == 2);
    CHECK(loaded.plugin->getChannelCountOfBus(true, 1) == 2);

    // AudioBlock con las lanes Main y después las de Sidechain (ProcessSetup): main a 0,5 y key a 0,25.
    std::array<std::vector<float>, 4> lanes;
    for (auto& lane : lanes)
        lane.assign(64, 0.0f);
    std::array<float*, 4> pointers{lanes[0].data(), lanes[1].data(), lanes[2].data(), lanes[3].data()};
    AudioBlock withKey{pointers.data(), 4, 64};
    AudioBlock mainOnly{pointers.data(), 2, 64}; // sin lanes de key: el host da silencio al bus desde su scratch
    const auto fillLanes = [&]
    {
        std::fill(lanes[0].begin(), lanes[0].end(), 0.5f);
        std::fill(lanes[1].begin(), lanes[1].end(), 0.5f);
        std::fill(lanes[2].begin(), lanes[2].end(), 0.25f);
        std::fill(lanes[3].begin(), lanes[3].end(), -0.25f);
    };

    std::uint64_t allocations = 99;
    float keyPeakWithKey = -1.0f, keyPeakMainOnly = -1.0f, outWithKey = 0.0f, outMainOnly = 0.0f;
    int keyChannelsSeen = -1;
    std::thread audio(
        [&]
        {
            ScopedAllocationCounter counter;
            fillLanes();
            loaded.instance->process(withKey, {});
            keyPeakWithKey = loaded.plugin->lastKeyPeak();
            keyChannelsSeen = loaded.plugin->lastKeyChannels();
            outWithKey = lanes[1][10];
            fillLanes();
            loaded.instance->process(mainOnly, {});
            keyPeakMainOnly = loaded.plugin->lastKeyPeak();
            outMainOnly = lanes[0][10];
            allocations = counter.allocations() + counter.deallocations();
        });
    audio.join();
    CHECK(allocations == 0);
    CHECK(keyChannelsSeen == 2);
    CHECK(keyPeakWithKey == Approx(0.25f));
    CHECK(outWithKey == Approx(0.5f)); // la key no se mezcla en la salida (0 dB, latencia 0)
    CHECK(keyPeakMainOnly == 0.0f);
    CHECK(outMainOnly == Approx(0.5f));
}

TEST_CASE("plugins: sidechain is optional and refused without a declared bus", "[plugins][sidechain]")
{
    ScopedJuceRuntime runtime;
    auto plain = loadTestPlugin();
    CHECK(declaredSidechainChannels(*plain.plugin) == 0);
    CHECK_FALSE(plain.instance->prepare(ProcessSetup{48000.0, 64, 2, 2})); // sin bus: plugin.layoutUnsupported
    CHECK_FALSE(plain.instance->isPrepared());
    CHECK(plain.instance->prepare(kStereo64));

    TestPlugin::Options options;
    options.sidechain = true;
    auto keyed = loadTestPlugin(options);
    CHECK_FALSE(keyed.instance->prepare(ProcessSetup{48000.0, 64, 2, 3})); // v1: key de 1 o 2 canales
    REQUIRE(keyed.instance->prepare(ProcessSetup{48000.0, 64, 1, 1}));     // canal mono con key mono
    CHECK(keyed.plugin->getChannelCountOfBus(true, 1) == 1);
    REQUIRE(keyed.instance->prepare(kStereo64)); // sin key pedida: el bus queda desactivado
    CHECK(keyed.plugin->getChannelCountOfBus(true, 1) == 0);
    StereoBlock block(64);
    block.fill(0.5f);
    keyed.instance->process(block.block, {});
    CHECK(keyed.plugin->lastKeyChannels() == 0);
    CHECK(block.left[3] == Approx(0.5f));
}

TEST_CASE("plugins: recall events win over setValue in the same block", "[plugins][params]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadTestPlugin();
    auto& params = loaded.instance->parameters();
    REQUIRE(loaded.instance->prepare(kStereo64));
    params.setValue(ParamIndex{test::kGain}, 0.2f, ChangeSource::Client);
    drain(params);

    const std::array<ParamEvent, 1> recall{ParamEvent{ParamIndex{test::kGain}, 0.5f, 0}};
    StereoBlock block(64);
    block.fill(1.0f);
    loaded.instance->process(block.block, recall);
    CHECK(block.left[5] == Approx(juce::Decibels::decibelsToGain(-24.0f)).margin(1e-5));
    CHECK(params.value(ParamIndex{test::kGain}) == 0.5f);
    const auto updates = drain(params);
    REQUIRE(updates.size() == 1);
    CHECK(updates[0].source == ChangeSource::Snapshot);
}

TEST_CASE("plugins: process does not allocate in the host wrapper", "[plugins][rt]")
{
    ScopedJuceRuntime runtime;
    TestPlugin::Options options;
    options.latencyAfterPrepare = 100;
    options.reportLevelFromAudio = true;
    auto loaded = loadTestPlugin(options);
    REQUIRE(loaded.instance->prepare(ProcessSetup{48000.0, 64, 2}));

    StereoBlock block(64);
    const std::array<ParamEvent, 2> recall{ParamEvent{ParamIndex{test::kGain}, 0.6f, 0},
                                           ParamEvent{ParamIndex{test::kDrive}, 0.1f, 0}};
    std::uint64_t allocations = 99;
    std::thread audio(
        [&]
        {
            ScopedAllocationCounter counter;
            for (int i = 0; i < 2000; ++i)
            {
                block.fill(0.25f);
                loaded.instance->process(block.block, (i % 10 == 0) ? std::span<const ParamEvent>(recall)
                                                                    : std::span<const ParamEvent>{});
            }
            allocations = counter.allocations() + counter.deallocations();
        });
    audio.join();
    CHECK(allocations == 0);

    // El contador funciona: una asignación en el mismo hilo sí se cuenta.
    ScopedAllocationCounter sanity;
    allocateProbe(); // WS-240: una asignación que clang no puede eliminar (un make_unique sin usar, sí)
    CHECK(sanity.allocations() == 1);
}

// WS-240: el contador de la sanity del hilo de audio funciona en esta plataforma (en macOS la comprobación con un
// make_unique sin usar daba 0 porque clang elimina el new, y los «no allocation» habrían pasado sin contar nada).
TEST_CASE("allocation counter: counts the armed thread only, including allocations inside the standard library",
          "[plugins][rt][alloc]")
{
    ScopedAllocationCounter counter;
    allocateProbe();
    CHECK(counter.allocations() == 1);
    CHECK(counter.deallocations() == 1);

    // Otro hilo sin contador armado: lo suyo no cuenta aquí (el estado es por hilo). Crear el std::thread sí asigna
    // en este hilo (su estado interno, dentro de la biblioteca estándar).
    std::uint64_t otherThread = 0;
    std::thread other(
        [&otherThread]
        {
            ScopedAllocationCounter inner;
            allocateProbe();
            otherThread = inner.allocations();
        });
    other.join();
    CHECK(otherThread == 1);
    CHECK(counter.allocations() >= 2);
}

TEST_CASE("plugins: parameter projection lists automatable host-visible params with text", "[plugins][state]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadTestPlugin();
    loaded.instance->parameters().setValue(ParamIndex{test::kGain}, 0.5f, ChangeSource::Client);
    const auto projection = projectParameters(loaded.instance->parameters());
    CHECK(projection.size() == 5); // sin el medidor (ReadOnly) ni el bypass propio
    REQUIRE_FALSE(projection.empty());
    CHECK(projection[0].id == ParamId{1001});
    CHECK(projection[0].name == "Gain");
    CHECK(projection[0].value == 0.5f);
    CHECK(projection[0].text == "-24.0 dB");
}

TEST_CASE("plugins: clean unload destroys the plugin and stops events", "[plugins][unload]")
{
    ScopedJuceRuntime runtime;
    const int liveBefore = TestPlugin::liveInstances();
    RecordingEvents events;
    {
        auto loaded = loadTestPlugin();
        CHECK(TestPlugin::liveInstances() == liveBefore + 1);
        loaded.instance->setEventListener(&events);
        REQUIRE(loaded.instance->prepare(kStereo64));
        loaded.plugin->setLatencyFromMainThread(77); // evento pendiente que no debe llegar tras destruir
    }
    CHECK(TestPlugin::liveInstances() == liveBefore);
    runtime.runFor(kPluginEventPollIntervalMs * 4);
    CHECK(events.latencies.empty());
}

TEST_CASE("plugins: editor host refuses unknown and editor-less plugins without windows", "[plugins][editor]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadTestPlugin();
    std::map<std::uint32_t, PluginInstance*> instances{{1, loaded.instance.get()}};
    JucePluginEditorHost host(
        [&](PluginId id) -> PluginInstance*
        {
            const auto it = instances.find(id.value);
            return it == instances.end() ? nullptr : it->second;
        });
    CHECK_FALSE(host.open(PluginId{2}, {}, {}).ok);
    CHECK_FALSE(host.open(PluginId{1}, {}, {}).ok); // el TestPlugin no tiene editor
    CHECK_FALSE(host.show(PluginId{1}, {}).ok);
    host.hide(PluginId{1});
    host.close(PluginId{1});
    CHECK(host.visibility(PluginId{1}) == EditorVisibility::Closed);
    CHECK(host.openWindowCount() == 0);
    CHECK(host.nativeWindowHandle(PluginId{1}) == nullptr);
}
