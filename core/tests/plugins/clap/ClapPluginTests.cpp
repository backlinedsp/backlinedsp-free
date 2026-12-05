// WS-014 (a) CA1/CA2/CA4: hosting CLAP propio (core/src/plugins/clap) contra el plugin de prueba ws-test.clap, cargado
// por la ruta del árbol de build (WS_TEST_CLAP). Sin plugins instalados, sin dispositivos de audio y sin ventanas.
// Cada TEST_CASE crea su ScopedJuceRuntime: el hilo del test es "main" (ADR-0005) y los std::thread hacen de audio.

#include "../AllocationCounter.h"
#include "TestClapControl.h"

#include "audio/JuceRuntime.h"
#include "plugins/JucePluginInstance.h"
#include "plugins/ParamProjection.h"
#include "plugins/clap/ClapLibrary.h"
#include "plugins/clap/ClapPluginFormat.h"
#include "plugins/clap/ClapPluginInstance.h"
#include "session/PathRoots.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

using namespace backlinedsp;
using namespace backlinedsp::plugins_detail;
using backlinedsp::audio_detail::ScopedJuceRuntime;
using backlinedsp::test::allocateProbe;
using backlinedsp::test::ScopedAllocationCounter;
using Catch::Approx;

namespace
{
namespace fs = std::filesystem;

fs::path testClapPath()
{
    return fs::path(WS_TEST_CLAP).lexically_normal();
}

constexpr ProcessSetup kStereo64{48000.0, 64, 2};

struct LoadedClap
{
    std::unique_ptr<ClapPluginInstance> instance;
    PluginDescription description;
    const ws_test_clap_control* control = nullptr;

    double query(int what) const
    {
        return control->query(instance->clapPlugin(), what);
    }

    double plain(clap_id param) const
    {
        return control->plain(instance->clapPlugin(), param);
    }

    const clap_plugin_t* plugin() const
    {
        return instance->clapPlugin();
    }
};

PluginDescription describeVariant(const std::string& uid)
{
    auto format = createClapFormat();
    const auto descriptions = format->describeFile(testClapPath());
    const auto it = std::find_if(descriptions.begin(), descriptions.end(),
                                 [&uid](const PluginDescription& d) { return d.ref.uid == uid; });
    INFO("ws-test.clap debe describir " << uid);
    REQUIRE(it != descriptions.end());
    return *it;
}

LoadedClap loadClap(const std::string& uid = kWsTestClapId)
{
    LoadedClap loaded;
    loaded.description = describeVariant(uid);
    auto format = createClapFormat();
    std::unique_ptr<PluginInstance> created;
    std::string error;
    int calls = 0;
    format->instantiate(loaded.description, kStereo64,
                        [&](std::unique_ptr<PluginInstance> instance, std::string message)
                        {
                            ++calls;
                            created = std::move(instance);
                            error = std::move(message);
                        });
    REQUIRE(calls == 1);
    INFO(error);
    REQUIRE(error.empty());
    REQUIRE(created != nullptr);
    auto* clap = asClapPluginInstance(created.get());
    REQUIRE(clap != nullptr);
    created.release();
    loaded.instance.reset(clap);
    loaded.control =
        static_cast<const ws_test_clap_control*>(loaded.plugin()->get_extension(loaded.plugin(), kWsTestClapControlId));
    REQUIRE(loaded.control != nullptr);
    return loaded;
}

struct Block
{
    Block(int lanes, int samples)
        : data(static_cast<std::size_t>(lanes), std::vector<float>(static_cast<std::size_t>(samples), 0.0f))
    {
        for (auto& lane : data)
            pointers.push_back(lane.data());
        block = AudioBlock{pointers.data(), lanes, samples};
    }

    void fill(float value)
    {
        for (auto& lane : data)
            std::fill(lane.begin(), lane.end(), value);
    }

    std::vector<std::vector<float>> data;
    std::vector<float*> pointers;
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

const ParamUpdate* findUpdate(const std::vector<ParamUpdate>& updates, ParamIndex index)
{
    for (const auto& update : updates)
        if (update.index == index)
            return &update;
    return nullptr;
}

ParamIndex indexOf(ParameterModel& model, clap_id id)
{
    const auto index = model.find(ParamId{id});
    REQUIRE(index.has_value());
    return *index;
}

float normalized(double plain, double minValue, double maxValue)
{
    return static_cast<float>((plain - minValue) / (maxValue - minValue));
}

/// Ejecuta `work` en un hilo aparte (hace de hilo de audio) y espera a que termine.
template <typename Fn> void onAudioThread(Fn&& work)
{
    std::thread audio(std::forward<Fn>(work));
    audio.join();
}

struct Recorder final : PluginEventListener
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

    void onPluginLog(PluginInstance&, const PluginLogMessage& message) override
    {
        logs.push_back(message);
        logThreads.push_back(std::this_thread::get_id());
    }

    std::vector<int> latencies;
    std::vector<std::thread::id> threads;
    std::vector<std::uint32_t> layouts;
    std::vector<PluginLogMessage> logs;
    std::vector<std::thread::id> logThreads;
};

const clap_host_thread_check_t& hostThreadCheck(const LoadedClap& loaded)
{
    const auto* host = loaded.instance->clapHost();
    const auto* check = static_cast<const clap_host_thread_check_t*>(host->get_extension(host, CLAP_EXT_THREAD_CHECK));
    REQUIRE(check != nullptr);
    return *check;
}
} // namespace

//======================================================================================================================
TEST_CASE("clap: format is built in and describeFile reads ids ports editor and latency", "[clap][format]")
{
    ScopedJuceRuntime runtime;
    PluginFormatRegistry registry;
    for (auto& format : createBuiltInPluginFormats())
        registry.add(std::move(format));
    auto* format = registry.find(PluginFormatId::Clap);
    REQUIRE(format != nullptr);
    CHECK(format->id() == PluginFormatId::Clap);
    CHECK(registry.find(PluginFormatId::Vst3) != nullptr);

    const auto paths = format->defaultSearchPaths();
    REQUIRE_FALSE(paths.empty());
    const auto roots = session_detail::defaultPathRoots();
    CHECK(paths[0] == roots.at("CLAP"));

    const auto file = testClapPath();
    const auto descriptions = format->describeFile(file);
    REQUIRE(descriptions.size() == 3);
    const auto& plain = descriptions[0];
    CHECK(plain.ref.format == PluginFormatId::Clap);
    CHECK(plain.ref.uid == kWsTestClapId);
    CHECK(plain.ref.name == "WS TestClap");
    CHECK(plain.ref.vendor == "BacklineDSP");
    CHECK(plain.ref.version == "1.2.3");
    CHECK(plain.category == "audio-effect|utility");
    CHECK(plain.numInputs == 2);
    CHECK(plain.numOutputs == 2);
    CHECK(plain.sidechainChannels == 0);
    CHECK_FALSE(plain.hasEditor);
    CHECK_FALSE(plain.isInstrument);
    CHECK_FALSE(plain.acceptsMidi);
    CHECK(fs::path(std::u8string(plain.absolutePath.begin(), plain.absolutePath.end())) == file);
    CHECK_FALSE(plain.ref.path.empty());
    // WS-240: en macOS ws-test.clap es un bundle (carpeta): describeFile deja el tamaño en 0, como los bundles de JUCE
    // (el escáner lo rellena después con la firma del bundle); un archivo da su tamaño.
    CHECK(plain.fileSize ==
          (fs::is_directory(file) ? std::int64_t{0} : static_cast<std::int64_t>(fs::file_size(file))));
    CHECK(plain.fileModifiedUnixMs > 0);

    CHECK(descriptions[1].ref.uid == kWsTestClapSidechainId);
    CHECK(descriptions[1].sidechainChannels == 2);
#if defined(_WIN32)
    CHECK(descriptions[1].hasEditor); // declara clap.gui con la API nativa (la GUI de prueba sólo existe en Win32)
#endif
    CHECK(descriptions[2].ref.uid == kWsTestClapStereoId);
    CHECK(descriptions[2].sidechainChannels == 0);

    // Latencia: sólo con la sonda (activa a 48 kHz/512); PluginDescription no tiene campo de latencia.
    const auto probed = describeClapFile(file, true);
    REQUIRE(probed.size() == 3);
    CHECK(probed[0].latencySamples == std::optional<int>{0});
    CHECK(probed[1].latencySamples == std::optional<int>{0});
    CHECK(probed[2].latencySamples == std::optional<int>{32});
    CHECK_FALSE(describeClapFile(file, false)[2].latencySamples.has_value());

    // Un archivo que no existe no carga (LoadError en el escáner); un binario sin clap_entry no es un plugin.
    CHECK_THROWS(format->describeFile(file.parent_path() / "no-such-plugin.clap"));
#if defined(_WIN32)
    wchar_t system[MAX_PATH] = {};
    GetSystemDirectoryW(system, MAX_PATH);
    CHECK(format->describeFile(fs::path(system) / L"version.dll").empty());
#endif
}

TEST_CASE("clap: load by uid through the registry and refuse unknown uids or paths", "[clap][instance]")
{
    ScopedJuceRuntime runtime;
    PluginFormatRegistry registry;
    for (auto& format : createBuiltInPluginFormats())
        registry.add(std::move(format));
    auto* format = registry.find(PluginFormatId::Clap);
    REQUIRE(format != nullptr);

    const auto description = describeVariant(kWsTestClapSidechainId);
    std::unique_ptr<PluginInstance> loaded;
    int calls = 0;
    format->instantiate(description, kStereo64,
                        [&](std::unique_ptr<PluginInstance> instance, std::string error)
                        {
                            ++calls;
                            CHECK(error.empty());
                            loaded = std::move(instance);
                        });
    REQUIRE(calls == 1); // resuelve dentro de la llamada, una sola vez
    REQUIRE(loaded != nullptr);
    CHECK(loaded->description().ref.uid == kWsTestClapSidechainId);
#if defined(_WIN32)
    CHECK(loaded->hasEditor());
#endif
    CHECK(asClapPluginInstance(loaded.get()) != nullptr);
    CHECK(asJucePluginInstance(loaded.get()) == nullptr);

    auto unknown = description;
    unknown.ref.uid = "ws.test.clap.missing";
    std::string error;
    format->instantiate(unknown, kStereo64,
                        [&](std::unique_ptr<PluginInstance> instance, std::string message)
                        {
                            CHECK(instance == nullptr);
                            error = std::move(message);
                        });
    CHECK(error.rfind("plugin.loadFailed", 0) == 0);

    auto noPath = description;
    noPath.absolutePath.clear();
    error.clear();
    format->instantiate(noPath, kStereo64,
                        [&](std::unique_ptr<PluginInstance> instance, std::string message)
                        {
                            CHECK(instance == nullptr);
                            error = std::move(message);
                        });
    CHECK(error.rfind("plugin.loadFailed", 0) == 0);
}

TEST_CASE("clap: parameter metadata maps ids ranges flags and groups", "[clap][params]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    auto& params = loaded.instance->parameters();
    REQUIRE(params.size() == 10);

    const auto gain = indexOf(params, kWsGain);
    CHECK(gain.value == 0);
    CHECK(params.info(gain).id == ParamId{kWsGain});
    CHECK(params.info(gain).name == "Gain");
    CHECK(params.info(gain).numSteps == 0);
    CHECK(params.info(gain).defaultValue == Approx(60.0 / 72.0));
    CHECK(hasFlag(params.info(gain).flags, ParamFlags::Automatable));
    CHECK(params.value(gain) == Approx(60.0 / 72.0)); // valor inicial leído con get_value

    const auto& mode = params.info(indexOf(params, kWsMode));
    CHECK(mode.numSteps == 3);
    CHECK(hasFlag(mode.flags, ParamFlags::Discrete));
    CHECK_FALSE(hasFlag(mode.flags, ParamFlags::Boolean));

    const auto enabled = indexOf(params, kWsEnabled);
    CHECK(params.info(enabled).numSteps == 2);
    CHECK(hasFlag(params.info(enabled).flags, ParamFlags::Boolean));
    CHECK(params.value(enabled) == 1.0f);

    CHECK(hasFlag(params.info(indexOf(params, kWsBypass)).flags, ParamFlags::Bypass));
    const auto& level = params.info(indexOf(params, kWsLevel));
    CHECK(hasFlag(level.flags, ParamFlags::ReadOnly));
    CHECK_FALSE(hasFlag(level.flags, ParamFlags::Automatable));
    CHECK(params.info(indexOf(params, kWsLatency)).numSteps == 16385);
    CHECK(params.info(indexOf(params, kWsFreq)).group == "Band 1");
    CHECK(hasFlag(params.info(indexOf(params, kWsUnused)).flags, ParamFlags::Hidden));
    CHECK_FALSE(params.find(ParamId{999999}).has_value());
    CHECK(params.info(ParamIndex{999}).name.empty());
    CHECK(params.layoutRevision() == 0);
}

TEST_CASE("clap: setValue clamps quantizes and reaches the plugin in the next block", "[clap][params]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    auto& params = loaded.instance->parameters();
    REQUIRE(loaded.instance->prepare(kStereo64));
    drain(params); // el precalentamiento publica Level y Probe (salidas del plugin)
    const auto gain = indexOf(params, kWsGain);
    const auto mode = indexOf(params, kWsMode);

    params.setValue(mode, 0.4f, ChangeSource::Client);
    CHECK(params.value(mode) == 0.5f); // 3 pasos: 0, 0,5, 1
    params.setValue(gain, 1.7f, ChangeSource::Midi);
    CHECK(params.value(gain) == 1.0f);
    params.setValue(gain, std::nanf(""), ChangeSource::Client);
    CHECK(params.value(gain) == 0.0f);
    params.setValue(gain, 0.5f, ChangeSource::Client); // -24 dB
    params.setValue(ParamIndex{999}, 0.5f, ChangeSource::Client);
    params.setValue(indexOf(params, kWsLevel), 0.8f, ChangeSource::Client); // read-only: se ignora

    const auto updates = drain(params);
    const auto* gainUpdate = findUpdate(updates, gain);
    REQUIRE(gainUpdate != nullptr);
    CHECK(gainUpdate->value == 0.5f);
    CHECK(gainUpdate->source == ChangeSource::Client);
    REQUIRE(findUpdate(updates, mode) != nullptr);
    CHECK(updates.size() == 2); // coalescido: un cambio por parámetro

    Block block(2, 64);
    block.fill(1.0f);
    loaded.instance->process(block.block, {});
    CHECK(loaded.plain(kWsGain) == Approx(-24.0));
    CHECK(loaded.plain(kWsMode) == Approx(1.0));
    CHECK(block.data[0][10] == Approx(std::pow(10.0, -24.0 / 20.0)).margin(1e-5));
    CHECK(block.data[1][63] == Approx(std::pow(10.0, -24.0 / 20.0)).margin(1e-5));
}

TEST_CASE("clap: valueToText and textToValue ask the plugin", "[clap][params]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    auto& params = loaded.instance->parameters();
    const auto gain = indexOf(params, kWsGain);
    const auto mode = indexOf(params, kWsMode);
    CHECK(params.valueToText(gain, 0.5f) == "-24.0 dB");
    CHECK(params.valueToText(mode, 0.5f) == "Warm");
    CHECK(params.valueToText(indexOf(params, kWsBypass), 1.0f) == "On");
    const auto value = params.textToValue(gain, "-24.0 dB");
    REQUIRE(value.has_value());
    CHECK(*value == Approx(0.5f).margin(1e-5));
    CHECK(params.textToValue(gain, "+12").value_or(-1.0f) == Approx(1.0f));
    CHECK(params.textToValue(mode, "Hot").value_or(-1.0f) == Approx(1.0f));
    CHECK_FALSE(params.textToValue(gain, "loud").has_value());
    CHECK_FALSE(params.textToValue(gain, "").has_value());
    CHECK(params.valueToText(ParamIndex{999}, 0.5f).empty());
    CHECK(loaded.query(kQueryWrongThreadCalls) == 0);
}

TEST_CASE("clap: client gestures are published and never sent to the plugin", "[clap][params]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    auto& params = loaded.instance->parameters();
    REQUIRE(loaded.instance->prepare(kStereo64));
    const auto gain = indexOf(params, kWsGain);
    drain(params);

    params.gesture(gain, GesturePhase::Begin, ChangeSource::Client);
    auto updates = drain(params);
    REQUIRE(updates.size() == 1);
    CHECK(updates[0].gestureActive);
    CHECK(updates[0].source == ChangeSource::Client);

    params.setValue(gain, 0.75f, ChangeSource::Client);
    updates = drain(params);
    REQUIRE(updates.size() == 1);
    CHECK(updates[0].gestureActive); // el gesto sigue abierto mientras se arrastra

    Block block(2, 64);
    loaded.instance->process(block.block, {});
    CHECK(loaded.query(kQueryHostGestureEvents) == 0);
    CHECK(loaded.plain(kWsGain) == Approx(-6.0));

    params.gesture(gain, GesturePhase::End, ChangeSource::Client);
    updates = drain(params);
    REQUIRE(updates.size() == 1);
    CHECK_FALSE(updates[0].gestureActive);
}

TEST_CASE("clap: editor edits use request_flush and are flushed on main when the audio does not process",
          "[clap][params][flush]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    auto& params = loaded.instance->parameters();
    const auto gain = indexOf(params, kWsGain);
    const auto enabled = indexOf(params, kWsEnabled);

    SECTION("not prepared: flush on main as main")
    {
        loaded.control->begin_gesture(loaded.plugin(), kWsGain);
        CHECK(drain(params).empty()); // nada llega hasta que main atiende el request_flush
        loaded.instance->dispatchPendingEvents();
        auto updates = drain(params);
        REQUIRE(updates.size() == 1);
        CHECK(updates[0].gestureActive);
        CHECK(updates[0].source == ChangeSource::Plugin);

        loaded.control->edit(loaded.plugin(), kWsGain, -12.0); // gesto + valor + fin
        loaded.control->end_gesture(loaded.plugin(), kWsGain);
        runtime.runFor(kPluginEventPollIntervalMs * 4); // lo atiende el temporizador de main
        updates = drain(params);
        REQUIRE(updates.size() == 1);
        CHECK(updates[0].value == Approx(normalized(-12.0, -60.0, 12.0)));
        CHECK(updates[0].source == ChangeSource::Plugin);
        CHECK_FALSE(updates[0].gestureActive);
        CHECK(loaded.query(kQueryFlushCalls) >= 2);
    }

    SECTION("prepared with the audio stopped: flush on main in the audio role after the idle time")
    {
        REQUIRE(loaded.instance->prepare(kStereo64));
        Block block(2, 64);
        onAudioThread([&] { loaded.instance->process(block.block, {}); });
        const double flushesBefore = loaded.query(kQueryFlushCalls);
        loaded.control->edit(loaded.plugin(), kWsEnabled, 0.0);
        loaded.instance->dispatchPendingEvents(); // el audio acaba de procesar: todavía no
        CHECK(loaded.query(kQueryFlushCalls) == flushesBefore);
        runtime.runFor(kClapAudioIdleMs + kPluginEventPollIntervalMs * 6);
        CHECK(loaded.query(kQueryFlushCalls) == flushesBefore + 1);
        const auto updates = drain(params);
        const auto* update = findUpdate(updates, enabled);
        REQUIRE(update != nullptr);
        CHECK(update->value == 0.0f);
        CHECK(update->source == ChangeSource::Plugin);
    }

    SECTION("prepared with the audio running: process delivers it, no flush")
    {
        REQUIRE(loaded.instance->prepare(kStereo64));
        Block block(2, 64);
        onAudioThread([&] { loaded.instance->process(block.block, {}); });
        const double flushesBefore = loaded.query(kQueryFlushCalls);
        loaded.control->edit(loaded.plugin(), kWsGain, 0.0);
        loaded.instance->dispatchPendingEvents();
        onAudioThread([&] { loaded.instance->process(block.block, {}); });
        CHECK(loaded.query(kQueryFlushCalls) == flushesBefore);
        const auto updates = drain(params);
        const auto* update = findUpdate(updates, gain);
        REQUIRE(update != nullptr);
        CHECK(update->value == Approx(normalized(0.0, -60.0, 12.0)));
    }
    CHECK(loaded.query(kQueryWrongThreadCalls) == 0);
}

TEST_CASE("clap: plugin output events from the audio thread are published without allocating", "[clap][params][rt]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    auto& params = loaded.instance->parameters();
    REQUIRE(loaded.instance->prepare(kStereo64));
    drain(params);

    Block block(2, 64);
    std::uint64_t allocations = 99;
    onAudioThread(
        [&]
        {
            block.fill(0.5f);
            ScopedAllocationCounter counter;
            for (int i = 0; i < 100; ++i)
                loaded.instance->process(block.block, {});
            allocations = counter.allocations() + counter.deallocations();
        });
    CHECK(allocations == 0);

    const auto updates = drain(params);
    const auto* level = findUpdate(updates, indexOf(params, kWsLevel));
    REQUIRE(level != nullptr);
    CHECK(level->source == ChangeSource::Plugin);
    CHECK(level->value == Approx(0.5f).margin(1e-4));
    CHECK(params.value(indexOf(params, kWsProbe)) == Approx(2.0f / 3.0f)); // en process: audio y no main
}

TEST_CASE("clap: initial latency is read after prepare without a hot change event", "[clap][latency]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap(kWsTestClapStereoId);
    Recorder events;
    loaded.instance->setEventListener(&events);
    CHECK(loaded.instance->latencySamples() == 0);
    REQUIRE(loaded.instance->prepare(kStereo64));
    CHECK(loaded.instance->latencySamples() == 32);
    CHECK(loaded.query(kQueryProcessCalls) == 1); // bloque de precalentamiento
    CHECK(loaded.query(kQueryLastMinFrames) == 1);
    CHECK(loaded.query(kQueryLastMaxFrames) == 64);
    loaded.instance->dispatchPendingEvents();
    runtime.runFor(60);
    CHECK(events.latencies.empty());
    loaded.instance->setEventListener(nullptr);
}

TEST_CASE("clap: hot latency change requested from the audio thread restarts on main", "[clap][latency][rt]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    auto& params = loaded.instance->parameters();
    Recorder events;
    loaded.instance->setEventListener(&events);
    REQUIRE(loaded.instance->prepare(kStereo64));
    CHECK(loaded.query(kQueryStartCalls) == 1); // start_processing en el precalentamiento

    params.setValue(indexOf(params, kWsLatency), normalized(128.0, 0.0, 16384.0), ChangeSource::Client);
    Block block(2, 64);
    std::uint64_t allocations = 99;
    onAudioThread(
        [&]
        {
            ScopedAllocationCounter counter;
            loaded.instance->process(block.block, {}); // el plugin recibe el valor y pide request_restart
            allocations = counter.allocations() + counter.deallocations();
        });
    CHECK(allocations == 0);
    CHECK(loaded.instance->latencySamples() == 0);
    CHECK(events.latencies.empty()); // nada se entrega desde el audio

    loaded.instance->dispatchPendingEvents(); // main pide aparcar: el audio acaba de procesar
    CHECK(loaded.instance->restartCount() == 0);
    block.fill(1.0f);
    onAudioThread(
        [&]
        {
            ScopedAllocationCounter counter;
            loaded.instance->process(block.block, {}); // stop_processing y relevo a main
            allocations = counter.allocations() + counter.deallocations();
        });
    CHECK(allocations == 0);
    CHECK(block.data[0][5] == 0.0f); // silencio mientras main reinicia
    CHECK(loaded.query(kQueryStopCalls) == 1);

    loaded.instance->dispatchPendingEvents(); // deactivate -> activate -> latency.get
    CHECK(loaded.instance->restartCount() == 1);
    CHECK(loaded.instance->latencySamples() == 128);
    REQUIRE(events.latencies == std::vector<int>{128});
    CHECK(events.threads[0] == std::this_thread::get_id());
    CHECK(loaded.query(kQueryActivateCalls) == 2);
    CHECK(loaded.query(kQueryDeactivateCalls) == 1);
    CHECK(loaded.query(kQueryStartCalls) == 2); // precalentamiento tras el reinicio
    CHECK(loaded.query(kQueryActiveLatency) == 128);

    // El audio sigue: la salida es la entrada retrasada 128 muestras.
    Block impulse(2, 256);
    impulse.data[0][0] = 1.0f;
    onAudioThread([&] { loaded.instance->process(impulse.block, {}); });
    CHECK(impulse.data[0][128] == Approx(1.0f));
    CHECK(impulse.data[0][0] == 0.0f);
    loaded.instance->dispatchPendingEvents();
    CHECK(events.latencies.size() == 1); // sin repetición
    CHECK(loaded.query(kQueryWrongThreadCalls) == 0);
    loaded.instance->setEventListener(nullptr);
}

TEST_CASE("clap: hot latency change with the audio stopped completes after the idle time", "[clap][latency]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    Recorder events;
    loaded.instance->setEventListener(&events);
    REQUIRE(loaded.instance->prepare(kStereo64));

    loaded.control->request_latency(loaded.plugin(), 64); // como el editor del plugin, desde main
    runtime.runFor(kClapAudioIdleMs * 3 + kPluginEventPollIntervalMs * 5);
    REQUIRE(events.latencies == std::vector<int>{64});
    CHECK(loaded.instance->latencySamples() == 64);
    CHECK(loaded.instance->restartCount() == 1);
    CHECK(loaded.query(kQueryStopCalls) == 1); // en main, en papel de audio
    CHECK(loaded.query(kQueryWrongThreadCalls) == 0);
    loaded.instance->setEventListener(nullptr);
}

TEST_CASE("clap: values set before prepare reach activate and a restart asked inside activate is not looped",
          "[clap][latency]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    auto& params = loaded.instance->parameters();
    params.setValue(indexOf(params, kWsLatency), normalized(256.0, 0.0, 16384.0), ChangeSource::Session);
    REQUIRE(loaded.instance->prepare(kStereo64)); // flush en main antes de activate: la latencia entra en este activate
    CHECK(loaded.instance->latencySamples() == 256);
    CHECK(loaded.query(kQueryActivateCalls) == 1);
    loaded.instance->dispatchPendingEvents();
    CHECK(loaded.instance->restartCount() == 0);

    auto always = loadClap(kWsTestClapStereoId);
    always.control->restart_on_activate(always.plugin(), true);
    REQUIRE(always.instance->prepare(kStereo64));
    runtime.runFor(kClapAudioIdleMs * 2 + kPluginEventPollIntervalMs * 5);
    CHECK(always.instance->restartCount() == 0); // la petición durante activate ya la cubre esa activación
    CHECK(always.query(kQueryActivateCalls) == 1);
    CHECK(always.query(kQueryWrongThreadCalls) == 0);
}

TEST_CASE("clap: state round trip restores parameters and opaque data", "[clap][state]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    auto& params = loaded.instance->parameters();
    const auto gain = indexOf(params, kWsGain);
    const auto mode = indexOf(params, kWsMode);
    params.setValue(gain, 0.25f, ChangeSource::Client);
    params.setValue(mode, 1.0f, ChangeSource::Client);

    const auto saved = loaded.instance->getState(); // entrega antes los setValue() pendientes (flush en main)
    REQUIRE(saved.has_value());
    CHECK(saved->codec == "clap.state");
    CHECK(saved->codec == kClapStateCodec);
    CHECK(saved->data.size() == 4 + 8 + 10 * 8);
    CHECK(loaded.plain(kWsGain) == Approx(-42.0));
    CHECK(loaded.instance->lastStateCallMicros() >= 0);

    params.setValue(gain, 0.9f, ChangeSource::Client);
    params.setValue(mode, 0.0f, ChangeSource::Client);
    loaded.instance->dispatchPendingEvents();
    CHECK(loaded.plain(kWsGain) == Approx(-60.0 + 0.9 * 72.0).margin(1e-3));
    drain(params);

    REQUIRE(loaded.instance->setState(*saved));
    CHECK(params.value(gain) == Approx(0.25f).margin(1e-6));
    CHECK(params.value(mode) == 1.0f);
    CHECK(loaded.plain(kWsGain) == Approx(-42.0));
    const auto updates = drain(params);
    const auto* gainUpdate = findUpdate(updates, gain);
    REQUIRE(gainUpdate != nullptr);
    CHECK(gainUpdate->source == ChangeSource::Session);

    const auto again = loaded.instance->getState();
    REQUIRE(again.has_value());
    CHECK(again->data == saved->data); // round trip exacto del blob

    PluginState wrongCodec = *saved;
    wrongCodec.codec = "juce.vst3";
    CHECK_FALSE(loaded.instance->setState(wrongCodec));
    PluginState garbage{std::string(kClapStateCodec), {std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}}};
    CHECK_FALSE(loaded.instance->setState(garbage));
    CHECK(loaded.query(kQueryRejectedStates) == 1);
    CHECK(params.value(gain) == Approx(0.25f).margin(1e-6));

    CHECK(loaded.instance->dirtyMarks() == 0);
    loaded.control->mark_dirty(loaded.plugin());
    CHECK(loaded.instance->dirtyMarks() == 1);
    CHECK(loaded.query(kQueryWrongThreadCalls) == 0);
}

TEST_CASE("clap: bypass parameter is flagged and keeps latency and processing", "[clap][bypass]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap(kWsTestClapStereoId); // latencia 32, sin in-place: el host copia la entrada
    auto& params = loaded.instance->parameters();
    REQUIRE(loaded.instance->prepare(kStereo64));

    std::optional<ParamIndex> bypass;
    for (std::uint32_t i = 0; i < params.size(); ++i)
        if (hasFlag(params.info(ParamIndex{i}).flags, ParamFlags::Bypass))
            bypass = ParamIndex{i};
    REQUIRE(bypass.has_value());
    CHECK(params.info(*bypass).id == ParamId{kWsBypass});

    params.setValue(indexOf(params, kWsGain), 0.5f, ChangeSource::Client); // -24 dB si procesara
    params.setValue(*bypass, 1.0f, ChangeSource::Client);
    const double callsBefore = loaded.query(kQueryProcessCalls);
    Block block(2, 64);
    block.data[0][0] = 1.0f;
    loaded.instance->process(block.block, {});
    CHECK(loaded.query(kQueryProcessCalls) == callsBefore + 1); // el host sigue llamando a process()
    CHECK(block.data[0][32] == Approx(1.0f));                   // seco y retrasado la latencia
    CHECK(block.data[0][0] == 0.0f);
    CHECK(loaded.instance->latencySamples() == 32); // la latencia no cambia en bypass

    for (const auto& projected : projectParameters(params))
        CHECK(projected.id != ParamId{kWsBypass}); // el bypass propio no entra en la proyección
}

TEST_CASE("clap: tail is reported and refreshed when the plugin signals a change from audio", "[clap][tail]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    auto& params = loaded.instance->parameters();
    CHECK(loaded.instance->tailSeconds() == 0.0);
    REQUIRE(loaded.instance->prepare(kStereo64));
    CHECK(loaded.instance->tailSeconds() == 0.0);

    params.setValue(indexOf(params, kWsTail), normalized(2.5, 0.0, 30.0), ChangeSource::Client);
    Block block(2, 64);
    onAudioThread([&] { loaded.instance->process(block.block, {}); }); // tail.changed desde el audio
    CHECK(loaded.instance->tailSeconds() == 0.0);
    loaded.instance->dispatchPendingEvents();
    CHECK(loaded.instance->tailSeconds() == Approx(2.5));
}

TEST_CASE("clap: parameter info rescan bumps the revision and value rescan republishes", "[clap][params]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    auto& params = loaded.instance->parameters();
    Recorder events;
    loaded.instance->setEventListener(&events);

    loaded.control->rename(loaded.plugin(), kWsGain, "Gain"); // rescan sin cambios reales: no sube la revisión
    loaded.instance->dispatchPendingEvents();
    CHECK(params.layoutRevision() == 0);
    CHECK(events.layouts.empty());

    loaded.control->rename(loaded.plugin(), kWsGain, "Volume");
    loaded.instance->dispatchPendingEvents();
    CHECK(params.layoutRevision() == 1);
    CHECK(events.layouts == std::vector<std::uint32_t>{1});
    CHECK(params.info(indexOf(params, kWsGain)).name == "Volume");

    drain(params);
    loaded.control->set_silently(loaded.plugin(), kWsGain, -6.0); // rescan VALUES, sin eventos
    loaded.instance->dispatchPendingEvents();
    const auto updates = drain(params);
    REQUIRE(updates.size() == 1);
    CHECK(updates[0].value == Approx(normalized(-6.0, -60.0, 12.0)));
    CHECK(updates[0].source == ChangeSource::Plugin);
    loaded.instance->setEventListener(nullptr);
}

TEST_CASE("clap: process before prepare is silent and long blocks are split", "[clap][process]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    Block block(2, 200);
    block.fill(1.0f);
    loaded.instance->process(block.block, {});
    CHECK(block.data[0][0] == 0.0f);
    CHECK(block.data[1][199] == 0.0f);
    CHECK(loaded.query(kQueryProcessCalls) == 0);

    REQUIRE(loaded.instance->prepare(kStereo64));
    block.fill(1.0f);
    loaded.instance->process(block.block, {});
    CHECK(loaded.query(kQueryMaxFrames) == 64);
    CHECK(loaded.query(kQueryProcessCalls) == 1 + 4); // precalentamiento + 64 + 64 + 64 + 8
    CHECK(block.data[0][199] == Approx(1.0f));        // 0 dB, latencia 0

    loaded.instance->release();
    CHECK_FALSE(loaded.instance->isPrepared());
    CHECK(loaded.query(kQueryStopCalls) == 1);
    CHECK(loaded.query(kQueryDeactivateCalls) == 1);
    loaded.instance->release(); // dos veces no hace nada
    CHECK(loaded.query(kQueryDeactivateCalls) == 1);
    CHECK(loaded.query(kQueryWrongThreadCalls) == 0);
}

TEST_CASE("clap: prepare rejects unsupported layouts and configures mono through configurable ports", "[clap][process]")
{
    ScopedJuceRuntime runtime;
    auto stereoOnly = loadClap(kWsTestClapStereoId);
    CHECK_FALSE(stereoOnly.instance->prepare(ProcessSetup{48000.0, 64, 1}));
    CHECK_FALSE(stereoOnly.instance->prepare(ProcessSetup{48000.0, 64, 3}));
    CHECK_FALSE(stereoOnly.instance->prepare(ProcessSetup{0.0, 64, 2}));
    CHECK_FALSE(stereoOnly.instance->isPrepared());
    CHECK(stereoOnly.instance->prepare(kStereo64));
    CHECK(stereoOnly.instance->currentSetup().numChannels == 2);

    auto mono = loadClap();
    REQUIRE(mono.instance->prepare(ProcessSetup{44100.0, 128, 1}));
    CHECK(mono.query(kQueryMainChannels) == 1);
    CHECK(mono.instance->ports().inputs[0].channels == 1);
    Block block(1, 128);
    block.fill(0.5f);
    mono.instance->process(block.block, {});
    CHECK(block.data[0][100] == Approx(0.5f));
}

TEST_CASE("clap: sidechain port receives the key lanes and the output stays in main", "[clap][sidechain][rt]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap(kWsTestClapSidechainId);
    REQUIRE(loaded.instance->ports().sidechainInput == 1);
    REQUIRE(loaded.instance->prepare(ProcessSetup{48000.0, 64, 2, 2}));
    CHECK(loaded.instance->currentSetup().sidechainChannels == 2);

    Block withKey(4, 64);                                // lanes Main y después Sidechain (ProcessSetup)
    AudioBlock mainOnly{withKey.pointers.data(), 2, 64}; // sin lanes de key: el puerto recibe silencio
    const auto fillLanes = [&]
    {
        std::fill(withKey.data[0].begin(), withKey.data[0].end(), 0.5f);
        std::fill(withKey.data[1].begin(), withKey.data[1].end(), 0.5f);
        std::fill(withKey.data[2].begin(), withKey.data[2].end(), 0.25f);
        std::fill(withKey.data[3].begin(), withKey.data[3].end(), -0.25f);
    };
    std::uint64_t allocations = 99;
    double keyPeakWithKey = -1.0, keyPeakMainOnly = -1.0, keyChannels = -1.0;
    float outWithKey = 0.0f, outMainOnly = 0.0f, keyLaneAfter = 0.0f;
    onAudioThread(
        [&]
        {
            ScopedAllocationCounter counter;
            fillLanes();
            loaded.instance->process(withKey.block, {});
            keyPeakWithKey = loaded.query(kQueryKeyPeak);
            keyChannels = loaded.query(kQueryKeyChannels);
            outWithKey = withKey.data[1][10];
            keyLaneAfter = withKey.data[2][10];
            fillLanes();
            loaded.instance->process(mainOnly, {});
            keyPeakMainOnly = loaded.query(kQueryKeyPeak);
            outMainOnly = withKey.data[0][10];
            allocations = counter.allocations() + counter.deallocations();
        });
    CHECK(allocations == 0);
    CHECK(keyChannels == 2);
    CHECK(keyPeakWithKey == Approx(0.25));
    CHECK(outWithKey == Approx(0.5f));    // la key no se mezcla en la salida (0 dB, latencia 0)
    CHECK(keyLaneAfter == Approx(0.25f)); // las lanes Sidechain son entrada: no se escriben
    CHECK(keyPeakMainOnly == 0.0);
    CHECK(outMainOnly == Approx(0.5f));
}

TEST_CASE("clap: sidechain is optional and refused without a declared port", "[clap][sidechain]")
{
    ScopedJuceRuntime runtime;
    auto plain = loadClap();
    CHECK(plain.instance->ports().sidechainInput == -1);
    CHECK_FALSE(plain.instance->prepare(ProcessSetup{48000.0, 64, 2, 2})); // sin puerto: plugin.layoutUnsupported
    CHECK_FALSE(plain.instance->isPrepared());
    CHECK(plain.instance->prepare(kStereo64));

    auto keyed = loadClap(kWsTestClapSidechainId);
    CHECK_FALSE(keyed.instance->prepare(ProcessSetup{48000.0, 64, 2, 3})); // v1: key de 1 o 2 canales
    REQUIRE(keyed.instance->prepare(ProcessSetup{48000.0, 64, 1, 1}));     // canal mono con key mono
    Block monoWithKey(2, 64);
    monoWithKey.data[1].assign(64, 0.5f);
    keyed.instance->process(monoWithKey.block, {});
    CHECK(keyed.query(kQueryKeyChannels) == 1);
    CHECK(keyed.query(kQueryKeyPeak) == Approx(0.5));

    REQUIRE(keyed.instance->prepare(kStereo64)); // sin key pedida: el puerto recibe silencio
    Block block(2, 64);
    block.fill(0.5f);
    keyed.instance->process(block.block, {});
    CHECK(keyed.query(kQueryKeyPeak) == 0.0);
    CHECK(block.data[0][3] == Approx(0.5f));
}

TEST_CASE("clap: recall events win over setValue in the same block", "[clap][params]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    auto& params = loaded.instance->parameters();
    REQUIRE(loaded.instance->prepare(kStereo64));
    const auto gain = indexOf(params, kWsGain);
    params.setValue(gain, 0.2f, ChangeSource::Client);
    drain(params);

    const std::array<ParamEvent, 1> recall{ParamEvent{gain, 0.5f, 0}};
    Block block(2, 64);
    block.fill(1.0f);
    loaded.instance->process(block.block, recall);
    CHECK(block.data[0][5] == Approx(std::pow(10.0, -24.0 / 20.0)).margin(1e-5));
    CHECK(params.value(gain) == 0.5f);
    CHECK(loaded.plain(kWsGain) == Approx(-24.0));
    const auto updates = drain(params); // gain (recall) y Level (salida del plugin)
    const auto* gainUpdate = findUpdate(updates, gain);
    REQUIRE(gainUpdate != nullptr);
    CHECK(gainUpdate->source == ChangeSource::Snapshot);
    CHECK(gainUpdate->value == 0.5f);
}

TEST_CASE("clap: process does not allocate in the host over 2000 blocks with recall and setValue", "[clap][rt]")
{
    ScopedJuceRuntime runtime;
    for (const std::string uid : {kWsTestClapId, kWsTestClapStereoId, kWsTestClapSidechainId})
    {
        INFO("plugin " << uid);
        auto loaded = loadClap(uid);
        auto& params = loaded.instance->parameters();
        const int keyLanes = loaded.description.sidechainChannels;
        REQUIRE(loaded.instance->prepare(ProcessSetup{48000.0, 64, 2, keyLanes}));
        const auto gain = indexOf(params, kWsGain);
        const auto freq = indexOf(params, kWsFreq);
        loaded.control->log_on_next_process(loaded.plugin(), CLAP_LOG_INFO); // el log desde el audio no asigna

        Block block(2 + keyLanes, 64);
        const std::array<ParamEvent, 2> recall{ParamEvent{gain, 0.6f, 0}, ParamEvent{freq, 0.1f, 0}};
        std::atomic<bool> done{false};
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
                done = true;
            });
        // main mueve un parámetro mientras el audio procesa (cola SPSC main -> audio).
        for (int i = 0; !done && i < 200; ++i)
        {
            params.setValue(gain, static_cast<float>(i % 100) / 100.0f, ChangeSource::Client);
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
        audio.join();
        CHECK(allocations == 0);
        CHECK(loaded.query(kQueryWrongThreadCalls) == 0);
        loaded.instance->dispatchPendingEvents();
        CHECK(loaded.instance->takeLogMessages().size() == 1);
    }

    // El contador funciona: una asignación en el mismo hilo sí se cuenta.
    ScopedAllocationCounter sanity;
    allocateProbe(); // WS-240: una asignación que clang no puede eliminar (un make_unique sin usar, sí)
    CHECK(sanity.allocations() == 1);
}

TEST_CASE("clap: thread-check answers by role on main, audio and other threads", "[clap][threads]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    const auto& check = hostThreadCheck(loaded);
    const auto* host = loaded.instance->clapHost();
    CHECK(check.is_main_thread(host));
    CHECK_FALSE(check.is_audio_thread(host));
    CHECK(loaded.control->thread_check(loaded.plugin()) == 1);

    bool otherMain = true, otherAudio = true;
    int otherFromPlugin = -1;
    std::thread other(
        [&]
        {
            otherMain = check.is_main_thread(host);
            otherAudio = check.is_audio_thread(host);
            otherFromPlugin = loaded.control->thread_check(loaded.plugin());
        });
    other.join();
    CHECK_FALSE(otherMain);
    CHECK_FALSE(otherAudio);
    CHECK(otherFromPlugin == 0);

    // Dentro de process(): audio y no main, tanto en el precalentamiento (en main) como en el hilo de audio.
    auto& params = loaded.instance->parameters();
    REQUIRE(loaded.instance->prepare(kStereo64));
    CHECK(params.value(indexOf(params, kWsProbe)) == Approx(2.0f / 3.0f));
    Block block(2, 64);
    onAudioThread([&] { loaded.instance->process(block.block, {}); });
    CHECK(params.value(indexOf(params, kWsProbe)) == Approx(2.0f / 3.0f));
    CHECK(check.is_main_thread(host)); // fuera de process, main vuelve a ser main

    // Un recorrido completo (flush, estado, reinicio, release) sin llamadas en el hilo equivocado.
    loaded.control->edit(loaded.plugin(), kWsGain, -3.0);
    runtime.runFor(kClapAudioIdleMs + kPluginEventPollIntervalMs * 6);
    REQUIRE(loaded.instance->getState().has_value());
    loaded.control->request_latency(loaded.plugin(), 16);
    runtime.runFor(kClapAudioIdleMs + kPluginEventPollIntervalMs * 6);
    CHECK(loaded.instance->latencySamples() == 16);
    loaded.instance->release();
    CHECK(loaded.query(kQueryWrongThreadCalls) == 0);
}

TEST_CASE("clap: log messages are queued and delivered on main, never synchronously", "[clap][log][rt]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    Recorder events;
    loaded.instance->setEventListener(&events);
    REQUIRE(loaded.instance->prepare(kStereo64));

    loaded.control->log_on_next_process(loaded.plugin(), CLAP_LOG_WARNING);
    Block block(2, 64);
    std::uint64_t allocations = 99;
    std::size_t logsDuringProcess = 99;
    onAudioThread(
        [&]
        {
            ScopedAllocationCounter counter;
            loaded.instance->process(block.block, {});
            allocations = counter.allocations() + counter.deallocations();
            logsDuringProcess = events.logs.size();
        });
    CHECK(allocations == 0);
    CHECK(logsDuringProcess == 0);
    CHECK(events.logs.empty());
    loaded.instance->dispatchPendingEvents();
    REQUIRE(events.logs.size() == 1);
    CHECK(events.logs[0].severity == CLAP_LOG_WARNING);
    CHECK(events.logs[0].text == "ws-test-clap: log desde process");
    CHECK(events.logs[0].fromAudioThread);
    CHECK(events.logThreads[0] == std::this_thread::get_id());

    loaded.control->log(loaded.plugin(), CLAP_LOG_INFO, "desde main");
    CHECK(events.logs.size() == 1); // también se encola desde main
    std::thread other([&] { loaded.control->log(loaded.plugin(), CLAP_LOG_ERROR, "desde otro hilo"); });
    other.join();
    loaded.instance->dispatchPendingEvents();
    REQUIRE(events.logs.size() == 3);
    CHECK(events.logs[1].text == "desde main");
    CHECK_FALSE(events.logs[1].fromAudioThread);
    CHECK(events.logs[2].text == "desde otro hilo");
    CHECK(events.logThreads[2] == std::this_thread::get_id());
    CHECK(loaded.instance->droppedLogMessages() == 0);

    loaded.instance->setEventListener(nullptr); // sin listener se guardan para takeLogMessages()
    loaded.control->log(loaded.plugin(), CLAP_LOG_DEBUG, "guardado");
    const auto kept = loaded.instance->takeLogMessages();
    REQUIRE(kept.size() == 1);
    CHECK(kept[0].text == "guardado");
}

TEST_CASE("clap: request_callback from any thread runs on_main_thread on main", "[clap][threads]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    std::thread other([&] { loaded.control->request_callback(loaded.plugin()); });
    other.join();
    CHECK(loaded.query(kQueryOnMainThreadCalls) == 0);
    runtime.runFor(kPluginEventPollIntervalMs * 5); // lo atiende el temporizador de main
    CHECK(loaded.query(kQueryOnMainThreadCalls) == 1);
    CHECK(loaded.query(kQueryWrongThreadCalls) == 0);
}

TEST_CASE("clap: clean unload destroys the plugin, deinitializes and unloads the binary", "[clap][unload]")
{
    ScopedJuceRuntime runtime;
    const auto openBefore = ClapLibrary::openCount();
    Recorder events;
    {
        auto loaded = loadClap();
        auto second = loadClap(kWsTestClapStereoId);
        CHECK(ClapLibrary::openCount() == openBefore + 1); // un binario compartido por las dos instancias
        CHECK(loaded.query(kQueryLiveInstances) == 2);
        CHECK(loaded.query(kQueryEntryInits) >= 1);
        loaded.instance->setEventListener(&events);
        REQUIRE(loaded.instance->prepare(kStereo64));
        loaded.control->request_latency(loaded.plugin(), 77); // aviso pendiente que no debe llegar tras destruir
        second.instance.reset();
        CHECK(loaded.query(kQueryLiveInstances) == 1);
        CHECK(ClapLibrary::openCount() == openBefore + 1);
    }
    CHECK(ClapLibrary::openCount() == openBefore);
#if defined(_WIN32)
    CHECK(GetModuleHandleW(testClapPath().filename().wstring().c_str()) == nullptr); // binario descargado
#endif
    runtime.runFor(kPluginEventPollIntervalMs * 4);
    CHECK(events.latencies.empty());
}
