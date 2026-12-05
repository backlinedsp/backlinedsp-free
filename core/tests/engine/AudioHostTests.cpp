// WS-056: AudioHost (audio real del rol motor) sin hardware: dispositivo simulado en modo manual, TestPlugin (VST3 de
// prueba), FakePlugin y, si están en el árbol, ws-test.clap y el plugin de tortura. El hilo del test es main; los
// bloques los entrega el test (o un ScopedTestThread que hace de hilo de audio). Nombres en ASCII (ctest en Windows).
// WS-065: ninguna aserción fuera del hilo del test ni dentro de callbacks; los hilos auxiliares se unen al salir del
// ámbito aunque un REQUIRE lance (core/tests/support/ScopedTestThread.h).

#include "Ws056Support.h"

#include "../plugins/AllocationCounter.h"
#include "../support/ScopedTestThread.h"
#include "audio/DeviceCatalog.h"
#include "audio/EngineStateMachine.h" // WS-065: toString(EngineState) en el mensaje de un timeout
#include "engine/AudioState.h"        // WS-060 (b): `opening` en el documento
#include "plugins/JucePluginFormats.h"
#include "plugins/clap/ClapPluginFormat.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::ws056;
using Catch::Approx;

namespace
{
std::size_t mismatches(const std::vector<float>& out, int channel, std::int64_t start, std::size_t from,
                       const std::function<float(int, std::int64_t)>& input)
{
    std::size_t bad = 0;
    for (std::size_t i = from; i < out.size(); ++i)
        if (out[i] != input(channel, start + static_cast<std::int64_t>(i)))
            ++bad;
    return bad;
}

const PathLatency* pathOf(const AudioRuntime& rt, std::uint32_t channel)
{
    for (const auto& p : rt.latency.channels)
        if (p.channel.value == channel)
            return &p;
    return nullptr;
}

const AudioRuntime::Plugin* pluginOf(const AudioRuntime& rt, std::uint32_t plugin)
{
    for (const auto& p : rt.plugins)
        if (p.id.value == plugin)
            return &p;
    return nullptr;
}

ParamProjection* paramOf(SessionModel& s, std::uint32_t plugin, std::uint32_t param)
{
    for (auto& p : s.plugins)
        if (p.id.value == plugin)
            for (auto& projection : p.params)
                if (projection.id.value == param)
                    return &projection;
    return nullptr;
}

std::function<float(int, std::int64_t)> constant(float value)
{
    return [value](int, std::int64_t) { return value; };
}

std::function<float(int, std::int64_t)> impulseAt(std::int64_t at)
{
    return [at](int, std::int64_t sample) { return sample == at ? 1.0f : 0.0f; };
}
} // namespace

TEST_CASE("ws056 host: empty chains pass input to output bit exact with zero added latency", "[ws056][host]")
{
    HostRig rig;
    rig.session.channels = {channel(1, {1}, {1}), channel(2, {2}, {2})};
    rig.session.nextId.ch = 3;
    REQUIRE(rig.start());
    CHECK(rig.sim->openCount() == 1);
    CHECK(rig.sim->openedSetup().inputChannels == std::vector<int>{1, 2});

    const auto start = rig.sim->samplePosition();
    const auto out = rig.renderAll(40);
    REQUIRE(out[0].size() == 40u * 64u);
    // El primer bloque tras abrir entra con fundido (ADR-0006 anexo B); desde el segundo, la salida es la entrada.
    CHECK(mismatches(out[0], 1, start, 64, rampInput) == 0);
    CHECK(mismatches(out[1], 2, start, 64, rampInput) == 0);
    const auto rt = rig.host->runtime();
    REQUIRE(pathOf(rt, 1) != nullptr);
    CHECK(pathOf(rt, 1)->samples == 0); // latencia añadida por el host = 0 (checklist v1)
    CHECK(pathOf(rt, 2)->samples == 0);
}

TEST_CASE("ws056 host: latency in one chain is compensated at the shared output", "[ws056][host][pdc]")
{
    RigOptions options;
    options.input = impulseAt(5000);
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}, {1}), channel(2, {2}, {1})};
    rig.session.plugins = {pluginModel(1, fakeRef(kFakeDelay64))};
    rig.session.nextId = {3, 2, 1, 1};
    REQUIRE(rig.start());
    const auto start = rig.sim->samplePosition();
    const auto out = rig.render(200);
    std::vector<std::pair<std::int64_t, float>> hits;
    for (std::size_t i = 0; i < out.size(); ++i)
        if (std::fabs(out[i]) > 1e-6f)
            hits.emplace_back(start + static_cast<std::int64_t>(i), out[i]);
    // Las dos ramas llegan juntas: un único pico de 2,0 retrasado 64 muestras.
    REQUIRE(hits.size() == 1);
    CHECK(hits[0].first == 5064);
    CHECK(hits[0].second == Approx(2.0f));
    const auto rt = rig.host->runtime();
    CHECK(pathOf(rt, 1)->samples == 64);
    CHECK(pathOf(rt, 2)->samples == 64);
    CHECK(pathOf(rt, 2)->compensationSamples == 64);
    CHECK_FALSE(rt.latency.delays.empty());
    CHECK(pluginOf(rt, 1)->latencySamples == 64);
}

TEST_CASE("ws056 host: commit error leaves session and audio unchanged", "[ws056][host][commit]")
{
    HostRig rig;
    rig.session.channels = {channel(1, {1}, {1})};
    rig.session.nextId.ch = 2;
    REQUIRE(rig.start());
    rig.render(4);
    const auto before = rig.session.channels;
    const auto generation = rig.generation();

    SECTION("three inputs: the node width is not 1 or 2")
    {
        ChannelSet set;
        set.channelId = ChannelId{1};
        set.in = std::vector<int>{1, 2, 3};
        set.gainDb = -12.0f; // va en el mismo comando: tampoco debe aplicarse
        const auto outcome = rig.apply(set);
        REQUIRE_FALSE(outcome.ok());
        CHECK(outcome.error->code == ErrorCode::ProtocolBadMessage);
        CHECK(outcome.error->details.find("invalidNode") != std::string::npos);
    }
    SECTION("physical channel zero")
    {
        ChannelSet set;
        set.channelId = ChannelId{1};
        set.out = std::vector<int>{0};
        const auto outcome = rig.apply(set);
        REQUIRE_FALSE(outcome.ok());
        CHECK(outcome.error->code == ErrorCode::ProtocolBadMessage);
        CHECK(outcome.error->details.find("invalidChannel") != std::string::npos);
    }
    CHECK(rig.session.channels == before);
    CHECK(rig.generation() == generation);
    const auto start = rig.sim->samplePosition();
    const auto out = rig.render(20);
    CHECK(mismatches(out, 1, start, 0, rampInput) == 0); // ni hueco ni ganancia: el audio no se enteró
}

TEST_CASE("ws056 host: param set reaches the plugin without recompiling", "[ws056][host][params]")
{
    RigOptions options;
    options.input = constant(0.5f);
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}, {1})};
    rig.session.plugins = {pluginModel(1, testPluginRef())};
    rig.session.nextId = {2, 2, 1, 1};
    REQUIRE(rig.start());
    REQUIRE(rig.host->instanceStatus(PluginId{1}) == InstanceStatus::Ready);
    REQUIRE(paramOf(rig.session, 1, 1001) != nullptr); // proyección real del plugin
    CHECK(paramOf(rig.session, 1, 1001)->text == "0.0 dB");
    auto out = rig.render(8);
    CHECK(out.back() == Approx(0.5f));
    const auto generation = rig.generation();

    const auto outcome = rig.apply(ParamSet{PluginId{1}, ParamId{1001}, testGainNormalized(-6.0f)});
    REQUIRE(outcome.ok());
    CHECK(rig.generation() == generation); // sin recompilar
    CHECK(paramOf(rig.session, 1, 1001)->text == "-6.0 dB");
    out = rig.render(8);
    CHECK(out.back() == Approx(0.5f * std::pow(10.0f, -6.0f / 20.0f)).margin(1e-4));
}

TEST_CASE("ws056 host: send level and channel gain go through controls without recompiling", "[ws056][host][controls]")
{
    RigOptions options;
    options.input = constant(0.5f);
    HostRig rig(options);
    auto ch1 = channel(1, {1}, {1});
    ch1.sends.push_back(SendModel{makeNodeId(NodeSpace::Host, 1), ChannelId{2}, PluginId{}, false, 0.0f, false});
    auto bus = channel(2, {}, {2});
    bus.kind = ChannelKind::Bus;
    bus.busWidth = 1;
    rig.session.channels = {ch1, bus};
    rig.session.nextId = {3, 1, 1, 2};
    REQUIRE(rig.start());
    auto out = rig.renderAll(10);
    CHECK(out[0].back() == Approx(0.5f));
    CHECK(out[1].back() == Approx(0.5f)); // el envío post-fader llega al bus
    const auto generation = rig.generation();

    SendSet send;
    send.channelId = ChannelId{1};
    send.nodeId = makeNodeId(NodeSpace::Host, 1);
    send.gainDb = -6.0f;
    REQUIRE(rig.apply(send).ok());
    ChannelSet gain;
    gain.channelId = ChannelId{1};
    gain.gainDb = -12.0f;
    REQUIRE(rig.apply(gain).ok());
    CHECK(rig.generation() == generation);
    out = rig.renderAll(20);
    const float trim = std::pow(10.0f, -12.0f / 20.0f);
    CHECK(out[0].back() == Approx(0.5f * trim).margin(1e-4));
    CHECK(out[1].back() == Approx(0.5f * trim * std::pow(10.0f, -6.0f / 20.0f)).margin(1e-4));
}

TEST_CASE("ws056 host: recall applies channels and sends in one block with a ramp", "[ws056][host][recall]")
{
    RigOptions options;
    options.input = constant(0.5f);
    HostRig rig(options);
    auto ch1 = channel(1, {1}, {1});
    ch1.sends.push_back(SendModel{makeNodeId(NodeSpace::Host, 1), ChannelId{2}, PluginId{}, true, 0.0f, false});
    auto bus = channel(2, {}, {2});
    bus.kind = ChannelKind::Bus;
    bus.busWidth = 1;
    rig.session.channels = {ch1, bus};
    Snapshot quiet;
    quiet.id = SnapshotId{1};
    quiet.name = "Bajo";
    quiet.channels = {{ChannelId{1}, -20.0f, false}, {ChannelId{2}, 0.0f, false}};
    quiet.sends = {{makeNodeId(NodeSpace::Host, 1), -20.0f, false}};
    rig.session.snapshots = {quiet};
    rig.session.nextId = {3, 1, 2, 2};
    REQUIRE(rig.start());
    rig.renderAll(10);
    const auto generation = rig.generation();

    REQUIRE(rig.apply(SnapshotRecall{SnapshotId{1}}).ok());
    CHECK(rig.session.channels[0].gainDb == -20.0f);
    CHECK(rig.session.channels[0].sends[0].gainDb == -20.0f);
    CHECK(rig.generation() == generation);
    const auto out = rig.renderAll(30);
    const float target = 0.5f * std::pow(10.0f, -20.0f / 20.0f);
    CHECK(out[0].back() == Approx(target).margin(1e-4));
    CHECK(out[1].back() == Approx(target).margin(1e-4)); // envío pre-fader: sólo su propio nivel
    // La rampa empieza en el mismo bloque en el canal y en el envío, y no salta (sin clics).
    const auto firstChange = [](const std::vector<float>& signal)
    {
        for (std::size_t i = 0; i < signal.size(); ++i)
            if (std::fabs(signal[i] - 0.5f) > 1e-6f)
                return i;
        return signal.size();
    };
    CHECK(firstChange(out[0]) / 64 == firstChange(out[1]) / 64);
    const auto ramp = static_cast<float>(48000 * 10 / 1000); // kHostControlRampMs a 48 kHz
    const float perSample = (0.5f - target) / ramp;
    CHECK(maxStep(out[0], 0, out[0].size()) <= perSample * 1.5f);
    CHECK(maxStep(out[1], 0, out[1].size()) <= perSample * 1.5f);
}

TEST_CASE("ws056 host: hot latency change recompiles PDC after the settle time", "[ws056][host][latency]")
{
    HostRig rig;
    rig.session.channels = {channel(1, {1}, {1}, {1}), channel(2, {2}, {1})};
    rig.session.plugins = {pluginModel(1, testPluginRef())};
    rig.session.nextId = {3, 2, 1, 1};
    REQUIRE(rig.start());
    REQUIRE(rig.testFormat->lastCreated != nullptr);
    const auto generation = rig.generation();
    CHECK(pathOf(rig.host->runtime(), 2)->samples == 0);

    rig.testFormat->lastCreated->setLatencyFromMainThread(128);
    const auto changedAt = rig.now;
    std::optional<std::chrono::milliseconds> recompiledAfter;
    for (int i = 0; i < 20 && !recompiledAfter; ++i)
    {
        rig.tick(kGraphMaintenanceIntervalMs);
        rig.render(1);
        if (rig.generation() != generation)
            recompiledAfter = std::chrono::duration_cast<std::chrono::milliseconds>(rig.now - changedAt);
    }
    REQUIRE(recompiledAfter.has_value());
    CHECK(recompiledAfter->count() >= kLatencySettleMs);
    CHECK(recompiledAfter->count() <= kLatencySettleMs + 2 * kGraphMaintenanceIntervalMs);
    const auto rt = rig.host->runtime();
    CHECK(pluginOf(rt, 1)->latencySamples == 128);
    CHECK(pathOf(rt, 2)->compensationSamples == 128); // el canal seco se alinea con el nuevo valor
    std::cout << "[06] ws056 latencia en caliente: recompilado " << recompiledAfter->count()
              << " ms despues del cambio (kLatencySettleMs = " << kLatencySettleMs << ")" << std::endl;
}

TEST_CASE("ws056 host: plugin not in catalog is missing, dry and announced", "[ws056][host][catalog]")
{
    HostRig rig;
    PluginRef ghost{PluginFormatId::Vst3, "ws.not.installed", "Fantasma", "Nadie", "1.0", ""};
    rig.session.channels = {channel(1, {1}, {1}, {1})};
    rig.session.plugins = {pluginModel(1, ghost)};
    rig.session.nextId = {2, 2, 1, 1};
    REQUIRE(rig.start());
    CHECK(rig.session.plugins[0].missing);
    CHECK(rig.host->instanceStatus(PluginId{1}) == InstanceStatus::NotInCatalog);
    CHECK(rig.hasNotice("plugin.notInCatalog"));
    const auto start = rig.sim->samplePosition();
    const auto out = rig.render(10);
    CHECK(mismatches(out, 1, start, 64, rampInput) == 0); // en seco

    // plugin.load de algo que no está en el catálogo: se acepta como faltante (regla de WS-056), sin instancia.
    rig.notices.clear();
    const auto outcome = rig.apply(PluginLoad{ChannelId{1}, std::nullopt, ghost});
    REQUIRE(outcome.ok());
    CHECK(rig.session.plugins.back().missing);
    rig.pump();
    CHECK(rig.hasNotice("plugin.notInCatalog"));
}

TEST_CASE("ws056 host: with an empty catalog plugins stay dry without being marked missing", "[ws056][host][catalog]")
{
    HostRig rig;
    rig.catalog.entries.clear(); // nunca escaneado: como EngineImpl (WS-013), no se sabe si faltan
    rig.session.channels = {channel(1, {1}, {1}, {1})};
    rig.session.plugins = {pluginModel(1, testPluginRef())};
    rig.session.nextId = {2, 2, 1, 1};
    REQUIRE(rig.start());
    CHECK_FALSE(rig.session.plugins[0].missing);
    CHECK(rig.host->instanceStatus(PluginId{1}) == InstanceStatus::NotInCatalog);
    CHECK(rig.hasNotice("plugin.notInCatalog"));
    CHECK(test::TestPlugin::liveInstances() == 0);
    const auto start = rig.sim->samplePosition();
    const auto out = rig.render(10);
    CHECK(mismatches(out, 1, start, 64, rampInput) == 0); // en seco

    // Tras un escaneo que lo encuentra, se carga sin tocar la sesión.
    rig.catalog.entries.push_back(test::testPluginDescription());
    rig.host->catalogChanged();
    rig.pump();
    CHECK(rig.host->instanceStatus(PluginId{1}) == InstanceStatus::Ready);
}

TEST_CASE("ws056 host: plugin load failures reject the command and keep the session", "[ws056][host][catalog]")
{
    SECTION("the format cannot create it")
    {
        HostRig rig;
        PluginDescription broken = test::testPluginDescription();
        broken.ref.uid = "ws.test.broken";
        rig.catalog.entries.push_back(broken);
        rig.session.channels = {channel(1, {1}, {1})};
        rig.session.nextId.ch = 2;
        REQUIRE(rig.start());
        const auto generation = rig.generation();
        const auto outcome = rig.apply(PluginLoad{ChannelId{1}, std::nullopt, broken.ref});
        REQUIRE_FALSE(outcome.ok());
        CHECK(outcome.error->code == ErrorCode::PluginLoadFailed);
        CHECK(rig.session.plugins.empty());
        CHECK(rig.session.channels[0].chain.empty());
        CHECK(rig.generation() == generation);
    }
    SECTION("it does not accept the channel width")
    {
        RigOptions options;
        options.testPlugin.stereoOnly = true;
        HostRig rig(options);
        rig.session.channels = {channel(1, {1}, {1})}; // mono
        rig.session.nextId.ch = 2;
        REQUIRE(rig.start());
        const auto outcome = rig.apply(PluginLoad{ChannelId{1}, std::nullopt, testPluginRef()});
        REQUIRE_FALSE(outcome.ok());
        CHECK(outcome.error->code == ErrorCode::PluginLayoutUnsupported);
        CHECK(rig.session.plugins.empty());
        CHECK(test::TestPlugin::liveInstances() == 0);
    }
}

TEST_CASE("ws056 host: channel width change reinstantiates the plugin keeping its state", "[ws056][host][width]")
{
    RigOptions options;
    options.input = constant(0.25f);
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}, {1})};
    rig.session.plugins = {pluginModel(1, testPluginRef())};
    rig.session.nextId = {2, 2, 1, 1};
    REQUIRE(rig.start());
    REQUIRE(rig.apply(ParamSet{PluginId{1}, ParamId{1001}, testGainNormalized(-12.0f)}).ok());
    auto* first = rig.testFormat->lastCreated;

    ChannelSet set;
    set.channelId = ChannelId{1};
    set.in = std::vector<int>{1, 2};
    REQUIRE(rig.apply(set).ok());
    // La entrada 2 no estaba abierta: el host reabre el dispositivo, ahora en el hilo de dispositivos (WS-060 b).
    REQUIRE(rig.pumpUntil([&] { return !rig.host->runtime().opening && rig.running(); }));
    CHECK(rig.sim->openedSetup().inputChannels == std::vector<int>{1, 2});
    CHECK(rig.testFormat->lastCreated != first); // instancia nueva, preparada en estéreo
    CHECK(rig.host->instanceStatus(PluginId{1}) == InstanceStatus::Ready);
    CHECK(paramOf(rig.session, 1, 1001)->value == Approx(testGainNormalized(-12.0f)).margin(1e-3));
    for (int i = 0; i < 5; ++i)
    {
        rig.render(2);
        rig.tick();
    }
    CHECK(test::TestPlugin::liveInstances() == 1); // la vieja se destruyó tras su último grafo
    const auto out = rig.render(10);
    CHECK(out.back() == Approx(0.25f * std::pow(10.0f, -12.0f / 20.0f)).margin(1e-4));
}

TEST_CASE("ws056 host: device open waits for the enumeration lock without blocking main", "[ws056][host][device]")
{
    HostRig rig;
    rig.session.channels = {channel(1, {1}, {1})};
    rig.session.nextId.ch = 2;
    rig.create();

    std::atomic<bool> held{false};
    std::atomic<bool> release{false};
    test::ScopedTestThread prober(
        [&]
        {
            // Como una sonda de WASAPI exclusivo en el hilo de dispositivos: tiene el candado de enumeración.
            const std::lock_guard<std::recursive_mutex> lock(audio_detail::enumerationMutex());
            held = true;
            while (!release.load())
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        },
        [&] { release = true; }); // WS-065: si un REQUIRE lanza, suelta el candado y se une
    while (!held)
        std::this_thread::yield();

    rig.host->begin(rig.session);
    double worstMs = 0.0;
    for (int i = 0; i < 30; ++i)
    {
        const auto t0 = std::chrono::steady_clock::now();
        rig.pump();
        worstMs =
            std::max(worstMs, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    }
    CHECK_FALSE(rig.running());
    CHECK(rig.sim->openCount() == 0);
    CHECK(rig.host->runtime().starting);
    CHECK(worstMs < 50.0); // main nunca espera al candado

    // Suelta el candado de enumeración y se une.
    prober.join();
    CHECK(rig.pumpUntil([&] { return rig.running(); })); // WS-060 (b): el open() vuelve del hilo de dispositivos
    std::cout << "[06] ws056 candado de enumeracion ocupado: peor pump " << worstMs << " ms, abre al soltarlo"
              << std::endl;
}

TEST_CASE("ws056 host: device open failure leaves the engine working without audio", "[ws056][host][device]")
{
    HostRig rig;
    rig.session.channels = {channel(1, {1}, {1})};
    rig.session.nextId.ch = 2;
    rig.create();
    rig.sim->failNextOpens("fallo simulado del driver");
    rig.host->begin(rig.session);
    REQUIRE(rig.pumpUntil([&] { return rig.host->runtime().status.state == EngineState::Error; }));
    const auto rt = rig.host->runtime();
    CHECK(rt.status.state == EngineState::Error);
    CHECK(rt.status.lastError.find("fallo simulado") != std::string::npos);
    CHECK(rig.hasNotice("audio.deviceFailed"));
    // El motor sigue: el grafo acepta cambios y los plugins cargan aunque no haya audio.
    CHECK(rig.apply(PluginLoad{ChannelId{1}, std::nullopt, testPluginRef()}).ok());
    CHECK(rig.host->instanceStatus(PluginId{1}) == InstanceStatus::Ready);

    rig.sim->failNextOpens({});
    std::optional<std::optional<ErrorInfo>> answer;
    AudioDeviceSetup setup{std::string(audio_detail::kSimulatedBackend),
                           std::string(audio_detail::kSimulatedDevice),
                           std::string(audio_detail::kSimulatedDevice),
                           48000.0,
                           64,
                           {},
                           {}};
    rig.host->requestDevice(setup, [&](std::optional<ErrorInfo> error) { answer = error; });
    REQUIRE(rig.pumpUntil([&] { return answer.has_value(); }));
    CHECK_FALSE(answer->has_value());
    CHECK(rig.running());
}

TEST_CASE("ws056 host: open and close the simulated device 100 times without leaks", "[ws056][host][device][leaks]")
{
    HostRig rig;
    rig.session.channels = {channel(1, {1}, {1}, {1}), channel(2, {2}, {2}, {2})};
    rig.session.plugins = {pluginModel(1, testPluginRef()), pluginModel(2, fakeRef(kFakeDelay64))};
    rig.session.nextId = {3, 3, 1, 1};
    REQUIRE(rig.start());
    const auto blocks = rig.graphImpl().controlBlockCount();
    const int live = test::TestPlugin::liveInstances();

    std::int64_t netAt20 = 0;
    std::int64_t netAt100 = 0;
    const test::ScopedAllocationCounter counter;
    for (int cycle = 1; cycle <= 100; ++cycle)
    {
        bool done = false;
        AudioDeviceSetup setup{std::string(audio_detail::kSimulatedBackend),
                               std::string(audio_detail::kSimulatedDevice),
                               std::string(audio_detail::kSimulatedDevice),
                               48000.0,
                               cycle % 2 == 0 ? 64 : 128,
                               {},
                               {}};
        rig.host->requestDevice(setup, [&](std::optional<ErrorInfo> error) { done = !error; });
        REQUIRE(rig.pumpUntil([&] { return done; }));
        rig.sim->renderBlocks(4);
        rig.tick();
        if (cycle == 20)
            netAt20 =
                static_cast<std::int64_t>(counter.allocations()) - static_cast<std::int64_t>(counter.deallocations());
    }
    netAt100 = static_cast<std::int64_t>(counter.allocations()) - static_cast<std::int64_t>(counter.deallocations());
    CHECK(rig.sim->openCount() == 101);
    CHECK(rig.graphImpl().controlBlockCount() == blocks);
    CHECK(rig.graphImpl().retiredPluginCount() == 0);
    CHECK(test::TestPlugin::liveInstances() == live);
    CHECK(rig.fakeFormat->created == 1); // reabrir re-prepara, no re-instancia
    CHECK(netAt100 - netAt20 <= 0);      // el ciclo no deja memoria del hilo de main por el camino
    std::cout << "[06] ws056 100 aperturas: bloques de control " << blocks << ", instancias TestPlugin " << live
              << ", saldo de asignaciones de main entre el ciclo 20 y el 100 = " << (netAt100 - netAt20) << std::endl;
}

TEST_CASE("ws056 host: no allocation in the audio callback while main edits", "[ws056][host][rt]")
{
    RigOptions options;
    options.input = [](int channel, std::int64_t sample)
    { return 0.25f * std::sin(0.01f * static_cast<float>(sample) * static_cast<float>(channel)); };
    HostRig rig(options);
    auto ch1 = channel(1, {1}, {1}, {1});
    ch1.sends.push_back(SendModel{makeNodeId(NodeSpace::Host, 1), ChannelId{3}, PluginId{}, false, -6.0f, false});
    auto bus = channel(3, {}, {2});
    bus.kind = ChannelKind::Bus;
    rig.session.channels = {ch1, channel(2, {2}, {2}, {2}), bus};
    rig.session.plugins = {pluginModel(1, testPluginRef()), pluginModel(2, fakeRef(kFakeDelay64))};
    Snapshot a;
    a.id = SnapshotId{1};
    a.channels = {{ChannelId{1}, -3.0f, false}};
    a.sends = {{makeNodeId(NodeSpace::Host, 1), -12.0f, false}};
    a.plugins = {{PluginId{1}, false, {{ParamId{1001}, testGainNormalized(-6.0f)}}}};
    Snapshot b = a;
    b.id = SnapshotId{2};
    b.channels = {{ChannelId{1}, 0.0f, true}};
    b.plugins = {{PluginId{1}, true, {{ParamId{1001}, testGainNormalized(0.0f)}}}};
    rig.session.snapshots = {a, b};
    rig.session.nextId = {4, 3, 3, 2};
    REQUIRE(rig.start());

    std::atomic<bool> stop{false};
    std::atomic<std::uint64_t> allocations{0};
    std::atomic<std::uint64_t> blocks{0};
    test::ScopedTestThread audio(
        [&]
        {
            const test::ScopedAllocationCounter counter;
            while (!stop.load())
                blocks += rig.sim->renderBlocks(1);
            allocations = counter.allocations();
        },
        [&] { stop = true; }); // WS-065: se une al salir aunque algo lance
    for (int round = 0; round < 60; ++round)
    {
        rig.apply(ParamSet{PluginId{1}, ParamId{1001}, testGainNormalized(-0.1f * static_cast<float>(round))});
        ChannelSet gain;
        gain.channelId = ChannelId{2};
        gain.gainDb = -0.2f * static_cast<float>(round % 20);
        rig.apply(gain);
        rig.apply(SnapshotRecall{SnapshotId{round % 2 == 0 ? 1u : 2u}});
        if (round % 10 == 3)
            rig.apply(PluginLoad{ChannelId{2}, std::nullopt, fakeRef(kFakeDelay64)}); // commit con transición
        if (round % 10 == 7 && rig.session.plugins.size() > 2)
            rig.apply(PluginRemove{rig.session.plugins.back().id});
        rig.tick(17); // mantenimiento, medidores y retiro de grafos e instancias
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    audio.join();
    CHECK(blocks.load() > 100);
    CHECK(allocations.load() == 0);
    std::cout << "[06] ws056 callback: " << blocks.load() << " bloques con commits, recalls y controles desde main, "
              << allocations.load() << " asignaciones en el hilo de audio" << std::endl;
}

TEST_CASE("ws056 host: nan from a plugin is sanitized counted and announced", "[ws056][host][sanitize]")
{
    RigOptions options;
    options.input = constant(0.5f);
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}, {1})};
    rig.session.plugins = {pluginModel(1, fakeRef(kFakeNaN))};
    rig.session.nextId = {2, 2, 1, 1};
    REQUIRE(rig.start());
    const auto out = rig.render(20);
    CHECK(std::all_of(out.begin(), out.end(), [](float v) { return std::isfinite(v); }));
    rig.tick();
    rig.tick();
    const auto rt = rig.host->runtime();
    CHECK(rt.render.nonFiniteOutputs >= 20);
    CHECK(pluginOf(rt, 1)->nonFiniteBlocks >= 20);
    CHECK(rig.hasNotice("plugin.nonFinite"));
    const auto announced = std::count_if(rig.notices.begin(), rig.notices.end(),
                                         [](const Notice& n) { return n.code == "plugin.nonFinite"; });
    rig.render(20);
    rig.tick();
    CHECK(std::count_if(rig.notices.begin(), rig.notices.end(),
                        [](const Notice& n) { return n.code == "plugin.nonFinite"; }) == announced); // una vez
}

TEST_CASE("ws056 host: editor commands reach the editor host without windows", "[ws056][host][editor]")
{
    HostRig rig;
    rig.session.channels = {channel(1, {1}, {1}, {1})};
    rig.session.plugins = {pluginModel(1, testPluginRef())};
    rig.session.nextId = {2, 2, 1, 1};
    REQUIRE(rig.start());
    const auto open = rig.host->editorCommand(EditorOpen{PluginId{1}, {}, {}}, rig.session);
    REQUIRE_FALSE(open.ok());
    CHECK(open.error->code == ErrorCode::PluginNoEditor); // el TestPlugin no tiene editor
    const auto missing = rig.host->editorCommand(EditorShow{PluginId{9}, {}}, rig.session);
    REQUIRE_FALSE(missing.ok());
    CHECK(missing.error->code == ErrorCode::NotFoundNode);
    // Mismo contrato que WS-012 (applyEditorCommand): sin editor, cualquier editor.* responde plugin.noEditor.
    const auto close = rig.host->editorCommand(EditorClose{PluginId{1}}, rig.session);
    REQUIRE_FALSE(close.ok());
    CHECK(close.error->code == ErrorCode::PluginNoEditor);
    CHECK(rig.host->runtime().editors.empty());
    CHECK_FALSE(pluginOf(rig.host->runtime(), 1)->hasEditor);
}

TEST_CASE("ws056 host: meters report physical channel and plugin points", "[ws056][host][meters]")
{
    RigOptions options;
    options.input = constant(0.5f);
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}, {1})};
    rig.session.plugins = {pluginModel(1, testPluginRef())};
    rig.session.nextId = {2, 2, 1, 1};
    REQUIRE(rig.start());
    std::optional<MetersFrame> frame;
    for (int i = 0; i < 10 && !frame; ++i)
    {
        rig.render(30); // > 1/30 s de audio: el RMS de los medidores físicos se publica
        frame = rig.tick(kMeterRateHz > 0 ? 1000 / kMeterRateHz + 1 : 34).meters;
    }
    REQUIRE(frame.has_value());
    const auto peakOf = [&](MeterPoint point, std::uint32_t owner)
    {
        float peak = -1.0f;
        for (const auto& r : frame->readings)
            if (r.key.point == point && r.key.owner == owner)
                peak = std::max(peak, r.peak);
        return peak;
    };
    CHECK(peakOf(MeterPoint::PhysicalInput, 1) == Approx(0.5f));
    CHECK(peakOf(MeterPoint::PhysicalOutput, 1) == Approx(0.5f));
    CHECK(peakOf(MeterPoint::ChannelPost, 1) == Approx(0.5f));
    CHECK(peakOf(MeterPoint::PluginOutput, 1) == Approx(0.5f));
}

TEST_CASE("ws056 host: solo mutes the other input channels", "[ws056][host][solo]")
{
    RigOptions options;
    options.input = constant(0.5f);
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}), channel(2, {2}, {2})};
    rig.session.nextId.ch = 3;
    REQUIRE(rig.start());
    rig.soloed = {ChannelId{1}};
    rig.host->syncControls(rig.session, rig.soloed);
    auto out = rig.renderAll(20);
    CHECK(out[0].back() == Approx(0.5f));
    CHECK(out[1].back() == 0.0f);
    CHECK_FALSE(rig.session.channels[1].mute); // el solo no toca el mute de la sesión
    rig.soloed.clear();
    rig.tick(); // el mantenimiento también converge
    out = rig.renderAll(20);
    CHECK(out[1].back() == Approx(0.5f));
}

TEST_CASE("ws056 host: session plugins load one per pump before the device opens", "[ws056][host][startup]")
{
    HostRig rig;
    rig.session.channels = {channel(1, {1}, {1}, {1, 2, 3})};
    rig.session.plugins = {pluginModel(1, testPluginRef()), pluginModel(2, fakeRef(kFakeDelay64)),
                           pluginModel(3, testPluginRef())};
    rig.session.nextId = {2, 4, 1, 1};
    rig.create();
    rig.host->begin(rig.session);
    std::vector<int> readyPerPump;
    for (int i = 0; i < 3; ++i)
    {
        rig.pump();
        int ready = 0;
        for (std::uint32_t id = 1; id <= 3; ++id)
            ready += rig.host->instanceStatus(PluginId{id}) == InstanceStatus::Ready ? 1 : 0;
        readyPerPump.push_back(ready);
        CHECK(rig.sim->openCount() == 0); // el dispositivo espera a la cadena completa
        CHECK(rig.host->runtime().starting);
    }
    CHECK(readyPerPump == std::vector<int>{1, 2, 3});
    CHECK(rig.pumpUntil([&] { return rig.running(); }));
}

TEST_CASE("ws056 host: a channel that does not compile is silenced and the rest keeps playing", "[ws056][host][load]")
{
    HostRig rig;
    rig.session.channels = {channel(1, {1}, {1}), channel(2, {1, 2, 2}, {2})}; // ch2 con tres entradas
    rig.session.nextId.ch = 3;
    REQUIRE(rig.start());
    CHECK(rig.hasNotice("audio.channelRejected"));
    const auto start = rig.sim->samplePosition();
    const auto out = rig.renderAll(10);
    CHECK(mismatches(out[0], 1, start, 64, rampInput) == 0);
    CHECK(std::all_of(out[1].begin(), out[1].end(), [](float v) { return v == 0.0f; }));
    // Un comando sobre el canal bueno no lo bloquea el malo; arreglar el malo lo hace sonar.
    CHECK(rig.apply(PluginLoad{ChannelId{1}, std::nullopt, fakeRef(kFakeDelay64)}).ok());
    ChannelSet fix;
    fix.channelId = ChannelId{2};
    fix.in = std::vector<int>{2};
    REQUIRE(rig.apply(fix).ok());
    rig.render(4);
    const auto start2 = rig.sim->samplePosition();
    const auto fixed = rig.renderAll(10);
    CHECK(mismatches(fixed[1], 2, start2, 0, rampInput) == 0);
}

TEST_CASE("ws056 host: removing a plugin retires and destroys its instance", "[ws056][host][retire]")
{
    HostRig rig;
    rig.session.channels = {channel(1, {1}, {1}, {1})};
    rig.session.plugins = {pluginModel(1, testPluginRef())};
    rig.session.nextId = {2, 2, 1, 1};
    REQUIRE(rig.start());
    REQUIRE(test::TestPlugin::liveInstances() == 1);
    REQUIRE(rig.apply(PluginRemove{PluginId{1}}).ok());
    CHECK(rig.session.plugins.empty());
    for (int i = 0; i < 5; ++i)
    {
        rig.render(2);
        rig.tick();
    }
    CHECK(test::TestPlugin::liveInstances() == 0);
    CHECK(rig.host->instanceStatus(PluginId{1}) == InstanceStatus::None);
}

TEST_CASE("ws056 host: control commands are classified apart from structural ones", "[ws056][host][commit]")
{
    CHECK(isStructuralCommand(PluginLoad{}));
    CHECK(isStructuralCommand(RoutingConnect{}));
    CHECK_FALSE(isStructuralCommand(ParamSet{}));
    CHECK_FALSE(isStructuralCommand(SnapshotRecall{}));
    ChannelSet gain;
    gain.gainDb = -3.0f;
    CHECK_FALSE(isStructuralCommand(gain));
    ChannelSet patch;
    patch.out = std::vector<int>{3};
    CHECK(isStructuralCommand(patch));
    SendSet level;
    level.gainDb = -6.0f;
    CHECK_FALSE(isStructuralCommand(level));
    SendSet prePost;
    prePost.pre = true;
    CHECK(isStructuralCommand(prePost));
    CHECK(errorCodeFor(CommitError::Cycle) == ErrorCode::RoutingCycle);
    CHECK(errorCodeFor(CommitError::InvalidChannel) == ErrorCode::ProtocolBadMessage);
    CHECK(errorCodeFor(CommitError::LayoutMismatch) == ErrorCode::PluginLayoutUnsupported);
}

#ifdef WS_TORTURE_VST3
TEST_CASE("ws056 host: torture plugin hot latency recompiles PDC within the settle time", "[ws056][host][torture]")
{
    HostRig rig;
    auto vst3 = plugins_detail::createJuceVst3Format();
    REQUIRE(vst3 != nullptr);
    auto path = std::filesystem::path(WS_TORTURE_VST3).lexically_normal();
    if (!path.has_filename())
        path = path.parent_path();
    const auto described = vst3->describeFile(path);
    REQUIRE_FALSE(described.empty());
    rig.catalog.entries.push_back(described.front());
    // El VST3 real sustituye al de prueba para el formato VST3 (PluginFormatRegistry::add con el mismo id).
    rig.extraFormats.push_back(std::move(vst3));
    rig.session.channels = {channel(1, {1}, {1}, {1}), channel(2, {2}, {1})};
    rig.session.plugins = {pluginModel(1, described.front().ref)};
    rig.session.nextId = {3, 2, 1, 1};
    REQUIRE(rig.start());
    REQUIRE(rig.host->instanceStatus(PluginId{1}) == InstanceStatus::Ready);
    REQUIRE_FALSE(rig.session.plugins[0].params.empty()); // proyección real del plugin

    // Latencia 300 por el parámetro "Latency" (0..16384 muestras), como lo movería un cliente.
    ParamId latencyId{};
    bool foundLatency = false;
    for (const auto& p : rig.session.plugins[0].params)
        if (p.name == "Latency")
        {
            latencyId = p.id;
            foundLatency = true;
        }
    REQUIRE(foundLatency);
    const auto generation = rig.generation();
    REQUIRE(rig.apply(ParamSet{PluginId{1}, latencyId, 300.0f / 16384.0f}).ok());
    const auto t0 = std::chrono::steady_clock::now();
    std::optional<double> recompiledMs;
    for (int i = 0; i < 100 && !recompiledMs; ++i)
    {
        rig.juce.runFor(5); // el plugin aplica la latencia en su temporizador de main
        rig.render(4);
        rig.tick(5);
        if (rig.generation() != generation)
            recompiledMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    }
    REQUIRE(recompiledMs.has_value());
    const auto rt = rig.host->runtime();
    CHECK(pluginOf(rt, 1)->latencySamples == 300);
    CHECK(pathOf(rt, 2)->compensationSamples == 300);
    std::cout << "[06] ws056 tortura: latencia 0 -> 300 por param.set, PDC recompilado a los " << *recompiledMs
              << " ms (reloj de pared; espera de kLatencySettleMs con el reloj de main del test)" << std::endl;
}

TEST_CASE("ws056 host: torture plugin nan output is sanitized", "[ws056][host][torture]")
{
#if defined(_WIN32)
    _putenv_s("WS_TORTURE", "output=nan");
#else
    setenv("WS_TORTURE", "output=nan", 1);
#endif
    {
        HostRig rig;
        auto vst3 = plugins_detail::createJuceVst3Format();
        auto path = std::filesystem::path(WS_TORTURE_VST3).lexically_normal();
        if (!path.has_filename())
            path = path.parent_path();
        const auto described = vst3->describeFile(path);
        REQUIRE_FALSE(described.empty());
        rig.catalog.entries.push_back(described.front());
        rig.extraFormats.push_back(std::move(vst3));
        rig.session.channels = {channel(1, {1}, {1}, {1})};
        rig.session.plugins = {pluginModel(1, described.front().ref)};
        rig.session.nextId = {2, 2, 1, 1};
        REQUIRE(rig.start());
        const auto out = rig.render(20);
        CHECK(std::all_of(out.begin(), out.end(), [](float v) { return std::isfinite(v); }));
        rig.tick();
        CHECK(rig.host->runtime().render.nonFiniteOutputs > 0);
        CHECK(rig.hasNotice("plugin.nonFinite"));
    }
#if defined(_WIN32)
    _putenv_s("WS_TORTURE", "");
#else
    unsetenv("WS_TORTURE");
#endif
}
#endif

#ifdef WS_TEST_CLAP
TEST_CASE("ws056 host: recall lost during a clap restart is retried", "[ws056][host][clap]")
{
    RigOptions options;
    options.input = constant(0.5f);
    HostRig rig(options);
    auto clap = plugins_detail::createClapFormat();
    const auto described = clap->describeFile(std::filesystem::path(WS_TEST_CLAP));
    const auto it = std::find_if(described.begin(), described.end(),
                                 [](const PluginDescription& d) { return d.ref.uid == "ws.test.clap"; });
    REQUIRE(it != described.end());
    rig.catalog.entries.push_back(*it);
    rig.extraFormats.push_back(std::move(clap));
    rig.session.channels = {channel(1, {1, 2}, {1}, {1})};
    rig.session.plugins = {pluginModel(1, it->ref)};
    Snapshot quiet;
    quiet.id = SnapshotId{1};
    quiet.plugins = {{PluginId{1}, false, {{ParamId{1001}, testGainNormalized(-20.0f)}}}};
    rig.session.snapshots = {quiet};
    rig.session.nextId = {2, 2, 2, 1};
    REQUIRE(rig.start());
    REQUIRE(rig.host->instanceStatus(PluginId{1}) == InstanceStatus::Ready);
    rig.render(4);

    // Cambiar la latencia con el plugin activo le hace pedir request_restart (CLAP 1.2).
    REQUIRE(rig.apply(ParamSet{PluginId{1}, ParamId{1006}, 64.0f / 16384.0f}).ok());
    rig.render(2); // el audio aplica el parámetro y el plugin pide el reinicio
    rig.tick();    // main pide aparcar
    rig.render(2); // el audio aparca el plugin
    REQUIRE(rig.apply(SnapshotRecall{SnapshotId{1}}).ok());
    rig.render(2); // el recall llega con el plugin aparcado: se pierde y se cuenta
    for (int i = 0; i < 20 && rig.host->recallRetries() == 0; ++i)
    {
        rig.tick();
        rig.render(2);
    }
    CHECK(rig.host->recallRetries() >= 1);
    for (int i = 0; i < 10; ++i)
    {
        rig.tick();
        rig.render(2);
    }
    const auto out = rig.render(20);
    CHECK(out.back() == Approx(0.5f * std::pow(10.0f, -20.0f / 20.0f)).margin(2e-3));
}
#endif

// --- WS-060 (b): robustez del dispositivo -------------------------------------------------------------------------
// open()/close() en el hilo de dispositivos del host, vuelta al anterior si el nuevo falla, `opening` y shutdown con
// tope. Sin hardware: el simulado con retardo de apertura inyectado (`openDelayMs`).

namespace
{
using namespace std::chrono_literals;

AudioDeviceSetup simulatedSetup(double sampleRate = 48000.0, int bufferSize = 64)
{
    return AudioDeviceSetup{std::string(audio_detail::kSimulatedBackend),
                            std::string(audio_detail::kSimulatedDevice),
                            std::string(audio_detail::kSimulatedDevice),
                            sampleRate,
                            bufferSize,
                            {},
                            {}};
}

/// WS-065: hueco de la respuesta de requestDevice() compartido con el callback. Si el test deja de esperar (timeout o
/// un REQUIRE que lanza), una respuesta tardía cae aquí y no en la pila de una función que ya volvió. Vacío = sin
/// respuesta todavía; dentro, sin valor = abrió.
using DeviceAnswer = std::shared_ptr<std::optional<std::optional<ErrorInfo>>>;

/// requestDevice() sin esperar.
DeviceAnswer requestDeviceAsync(HostRig& rig, const AudioDeviceSetup& setup)
{
    auto answer = std::make_shared<std::optional<std::optional<ErrorInfo>>>();
    rig.host->requestDevice(setup, [answer](std::optional<ErrorInfo> error) { *answer = std::move(error); });
    return answer;
}

/// Lo que se sabe del dispositivo cuando una petición no responde (mensaje del fallo).
std::string deviceDiagnostics(const HostRig& rig)
{
    std::ostringstream text;
    const auto rt = rig.host->runtime();
    text << "host: estado " << audio_detail::toString(rt.status.state) << ", opening " << rt.opening << ", starting "
         << rt.starting << ", lastError '" << rt.status.lastError << "'";
    if (rig.sim != nullptr)
        text << "; simulado: opening " << rig.sim->opening() << ", reconfigurando " << rig.sim->reconfiguring()
             << ", aperturas " << rig.sim->openCount() << ", cierres " << rig.sim->closeCount() << ", bloques "
             << rig.sim->blocksProcessed();
    return text.str();
}

/// requestDevice() y pump con plazo hasta la respuesta. Sin valor dentro = abrió. WS-065: sin respuesta en `timeout`
/// es un fallo de este test con el estado del dispositivo (FAIL lanza en el hilo del test y los hilos auxiliares se
/// unen al salir, ver ScopedTestThread), nunca un fin del proceso.
std::optional<ErrorInfo> requestAndWait(HostRig& rig, const AudioDeviceSetup& setup,
                                        std::chrono::milliseconds timeout = 10s)
{
    const auto answer = requestDeviceAsync(rig, setup);
    if (!rig.pumpUntil([&] { return answer->has_value(); }, timeout))
        FAIL("requestDevice sin respuesta en " << timeout.count() << " ms; " << deviceDiagnostics(rig));
    return answer->value_or(std::nullopt);
}

nlohmann::json detailsOf(const ErrorInfo& error)
{
    return error.details.empty() ? nlohmann::json::object() : nlohmann::json::parse(error.details);
}

double msSince(Clock::time_point t0)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}
} // namespace

TEST_CASE("ws060 host: set device to a missing device keeps the previous one playing", "[ws060][host][device]")
{
    HostRig rig;
    rig.session.channels = {channel(1, {1}, {1}), channel(2, {2}, {2})};
    rig.session.nextId.ch = 3;
    REQUIRE(rig.start());
    const auto sessionAudio = rig.session.audio;

    AudioDeviceSetup missingOutput = simulatedSetup();
    missingOutput.inputDevice = "Interfaz que no existe";
    missingOutput.outputDevice = "Interfaz que no existe";
    AudioDeviceSetup missingBackend = simulatedSetup();
    missingBackend.backend = "ASIO";
    missingBackend.inputDevice = "Universal Audio Volt";
    missingBackend.outputDevice = "Universal Audio Volt";
    for (const auto& setup : {missingOutput, missingBackend})
    {
        rig.notices.clear();
        const auto error = requestAndWait(rig, setup);
        REQUIRE(error.has_value());
        CHECK(error->code == ErrorCode::AudioDeviceFailed);
        CHECK(error->message.find("no existe") != std::string::npos); // estricto: no se sustituye por el del sistema
        CHECK(detailsOf(*error)["restored"] == true);
        CHECK(rig.hasNotice("audio.deviceFailed"));
        CHECK_FALSE(rig.hasNotice("audio.deviceMissing"));
        const auto rt = rig.host->runtime();
        CHECK(rig.running());
        CHECK_FALSE(rt.opening);
        CHECK(rt.status.deviceName == audio_detail::kSimulatedDevice);
        CHECK(rt.status.lastError.find("no existe") != std::string::npos); // el fallo sigue a la vista
        REQUIRE(rt.device.has_value());
        CHECK(rt.device->outputDevice == audio_detail::kSimulatedDevice);
    }
    // El anterior ni se cerró: falló la sonda, antes de llegar al hilo de dispositivos.
    CHECK(rig.sim->openCount() == 1);
    CHECK(rig.sim->closeCount() == 0);
    CHECK(rig.session.audio.deviceName == sessionAudio.deviceName); // el host no toca la preferencia
    // Y suena: con cadenas vacías la entrada llega a la salida bit a bit.
    const auto start = rig.sim->samplePosition();
    const auto out = rig.renderAll(10);
    CHECK(mismatches(out[0], 1, start, 64, rampInput) == 0); // el primer bloque tras abrir entra con fundido
}

TEST_CASE("ws060 host: an open that fails reopens the previous device", "[ws060][host][device]")
{
    HostRig rig;
    rig.session.channels = {channel(1, {1}, {1}, {1})};
    rig.session.plugins = {pluginModel(1, testPluginRef())};
    rig.session.nextId = {2, 2, 1, 1};
    REQUIRE(rig.start());
    REQUIRE(rig.host->instanceStatus(PluginId{1}) == InstanceStatus::Ready);

    const auto error = requestAndWait(rig, simulatedSetup(12345.0, 128)); // la sonda pasa, open() falla
    REQUIRE(error.has_value());
    CHECK(error->code == ErrorCode::AudioDeviceFailed);
    CHECK(error->message.find("12345") != std::string::npos);
    const auto details = detailsOf(*error);
    CHECK(details["restored"] == true);
    CHECK_FALSE(details.contains("restoreError"));
    const auto rt = rig.host->runtime();
    CHECK(rig.running());
    CHECK(rt.status.sampleRate == 48000.0); // el anterior, con su formato
    CHECK(rt.status.bufferSize == 64);
    CHECK(rt.status.lastError.find("12345") != std::string::npos);
    REQUIRE(rt.lastOpenMs.has_value());
    CHECK(rig.sim->openCount() == 2); // arranque + vuelta al anterior (el fallido no cuenta)
    CHECK(rig.sim->openedSetup().sampleRate == 48000.0);
    CHECK(rig.host->instanceStatus(PluginId{1}) == InstanceStatus::Ready); // el grafo se re-prepara, sin re-instanciar
    CHECK(rig.sim->renderBlocks(8) == 8);
    CHECK(rig.graphImpl().renderDiagnostics().nonFiniteOutputs == 0);

    // Tras la vuelta, un pedido bueno abre y limpia el error.
    CHECK_FALSE(requestAndWait(rig, simulatedSetup(48000.0, 128)).has_value());
    CHECK(rig.host->runtime().status.bufferSize == 128);
    CHECK(rig.host->runtime().status.lastError.empty());
}

TEST_CASE("ws060 host: a failed open without a previous device leaves error", "[ws060][host][device]")
{
    HostRig rig;
    rig.session.channels = {channel(1, {1}, {1})};
    rig.session.nextId.ch = 2;
    rig.create();
    rig.sim->failNextOpens("fallo simulado del driver");
    rig.host->begin(rig.session);
    REQUIRE(rig.pumpUntil([&] { return rig.host->runtime().status.state == EngineState::Error; }));
    rig.sim->failNextOpens({});

    AudioDeviceSetup missing = simulatedSetup();
    missing.outputDevice = "Interfaz que no existe";
    for (const auto& setup : {missing, simulatedSetup(12345.0, 64)})
    {
        const auto error = requestAndWait(rig, setup);
        REQUIRE(error.has_value());
        CHECK(error->code == ErrorCode::AudioDeviceFailed);
        CHECK(detailsOf(*error)["restored"] == false); // no había a qué volver
        const auto rt = rig.host->runtime();
        CHECK(rt.status.state == EngineState::Error);
        CHECK_FALSE(rt.status.lastError.empty());
        CHECK(rt.status.sampleRate == 0.0); // sin dispositivo no se publica el formato rechazado (hallazgo 2 de (a))
        CHECK_FALSE(rt.device.has_value());
    }
    CHECK(rig.sim->openCount() == 0);
}

TEST_CASE("ws060 host: when the previous device cannot be reopened the error says so", "[ws060][host][device]")
{
    HostRig rig;
    rig.session.channels = {channel(1, {1}, {1})};
    rig.session.nextId.ch = 2;
    REQUIRE(rig.start());
    rig.sim->failNextOpens("el driver se quedó colgado"); // falla el nuevo y también la vuelta al anterior
    const auto error = requestAndWait(rig, simulatedSetup(48000.0, 128));
    REQUIRE(error.has_value());
    const auto details = detailsOf(*error);
    CHECK(details["restored"] == false);
    CHECK(details["restoreError"].get<std::string>().find("colgado") != std::string::npos);
    const auto rt = rig.host->runtime();
    CHECK(rt.status.state == EngineState::Error);
    CHECK(rt.status.lastError.find("tampoco se pudo volver") != std::string::npos);
    CHECK(rig.hasNotice("audio.deviceFailed"));

    rig.sim->failNextOpens({}); // el motor no se queda atascado: el siguiente pedido abre
    CHECK_FALSE(requestAndWait(rig, simulatedSetup()).has_value());
    CHECK(rig.running());
}

TEST_CASE("ws060 host: main keeps serving commands while the device opens on the device thread",
          "[ws060][host][device][thread]")
{
    RigOptions options;
    options.openDelayMs = 400; // un driver lento (WASAPI + sonda de cadencia de WS-010)
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}, {1})};
    rig.session.plugins = {pluginModel(1, testPluginRef())};
    rig.session.nextId = {2, 2, 1, 1};
    rig.create();
    const auto t0 = Clock::now();
    rig.host->begin(rig.session);

    double worstPump = 0.0;
    const auto timedPump = [&]
    {
        const auto p0 = Clock::now();
        rig.pump();
        worstPump = std::max(worstPump, msSince(p0));
    };
    while (!rig.sim->opening() && msSince(t0) < 5000.0)
        timedPump();
    REQUIRE(rig.sim->opening());
    CHECK(rig.host->runtime().opening);
    CHECK(rig.host->runtime().starting);

    double worstCommand = 0.0;
    int commands = 0;
    while (rig.sim->opening() && msSince(t0) < 5000.0)
    {
        const auto c0 = Clock::now();
        const auto outcome =
            rig.apply(ParamSet{PluginId{1}, ParamId{1001}, testGainNormalized(-0.25f * static_cast<float>(commands))});
        worstCommand = std::max(worstCommand, msSince(c0));
        CHECK(outcome.ok());
        ++commands;
        timedPump();
        std::this_thread::sleep_for(5ms);
    }
    while (!rig.running() && msSince(t0) < 5000.0)
        timedPump();
    REQUIRE(rig.running());
    const auto rt = rig.host->runtime();
    REQUIRE(rt.lastOpenMs.has_value());
    CHECK(*rt.lastOpenMs >= 400.0);
    CHECK(commands >= 20);
    CHECK(worstCommand < 50.0);
    CHECK(worstPump < 50.0); // incluye soltar el grafo al lanzar y prepararlo al volver
    CHECK(rig.sim->renderBlocks(4) == 4);
    std::cout << "[06] ws060 open() de " << *rt.lastOpenMs << " ms en el hilo de dispositivos: " << commands
              << " param.set atendidos, peor param.set " << worstCommand << " ms, peor pump " << worstPump
              << " ms, de begin() a running " << msSince(t0) << " ms" << std::endl;
}

TEST_CASE("ws060 host: opening is published with the requested device and no description",
          "[ws060][host][device][state]")
{
    RigOptions options;
    options.openDelayMs = 200;
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1})};
    rig.session.nextId.ch = 2;
    REQUIRE(rig.start());
    nlohmann::json running = nlohmann::json::object();
    applyAudioRuntime(running, rig.host->runtime());
    CHECK(running["engine"]["audio"]["state"] == "running");
    CHECK(running["engine"]["audio"]["openMs"].get<double>() >= 200.0);
    CHECK(running["engine"]["audio"].contains("device"));

    const auto answer = requestDeviceAsync(rig, simulatedSetup(96000.0, 256)); // WS-065: hueco compartido
    REQUIRE(rig.pumpUntil([&] { return rig.sim->opening(); }));
    nlohmann::json opening = nlohmann::json::object();
    applyAudioRuntime(opening, rig.host->runtime());
    const auto& audio = opening["engine"]["audio"];
    CHECK(audio["state"] == "opening");
    CHECK(audio["deviceName"] == std::string(audio_detail::kSimulatedDevice));
    // Contrato de WS-060: sampleRate/bufferSize reflejan siempre lo abierto; mientras el hilo abre, nada.
    CHECK_FALSE(audio.contains("sampleRate"));
    CHECK_FALSE(audio.contains("bufferSize"));
    CHECK_FALSE(audio.contains("device")); // no hay dispositivo abierto que describir
    REQUIRE(rig.pumpUntil([&] { return answer->has_value(); }));
    CHECK_FALSE(answer->value().has_value());
    nlohmann::json after = nlohmann::json::object();
    applyAudioRuntime(after, rig.host->runtime());
    CHECK(after["engine"]["audio"]["state"] == "running");
    CHECK(after["engine"]["audio"]["sampleRate"] == 96000.0);
}

TEST_CASE("ws060 host: a second set device during an open waits and gets its own result", "[ws060][host][device]")
{
    RigOptions options;
    options.openDelayMs = 150;
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1})};
    rig.session.nextId.ch = 2;
    REQUIRE(rig.start());
    const auto first = requestDeviceAsync(rig, simulatedSetup(48000.0, 128)); // WS-065: huecos compartidos
    REQUIRE(rig.pumpUntil([&] { return rig.sim->opening(); }));
    const auto second = requestDeviceAsync(rig, simulatedSetup(12345.0, 256));
    REQUIRE(rig.pumpUntil([&] { return first->has_value() && second->has_value(); }));
    CHECK_FALSE(first->value().has_value()); // el primero abrió (128)
    REQUIRE(second->value().has_value());    // el segundo falló y volvió al primero, no al del arranque
    CHECK(detailsOf(*second->value())["restored"] == true);
    CHECK(rig.running());
    CHECK(rig.host->runtime().status.bufferSize == 128);
    CHECK(rig.sim->openCount() == 3); // arranque, primero y vuelta
}

TEST_CASE("ws060 host: shutdown during opening waits for the open and leaves no thread",
          "[ws060][host][device][shutdown]")
{
    RigOptions options;
    options.openDelayMs = 300;
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1})};
    rig.session.nextId.ch = 2;
    const auto threadsBefore = liveAudioHostDeviceThreads();
    rig.create();
    rig.host->begin(rig.session);
    REQUIRE(rig.pumpUntil([&] { return rig.sim->opening(); }));
    CHECK(liveAudioHostDeviceThreads() == threadsBefore + 1);

    const auto t0 = Clock::now();
    rig.host->shutdown();
    const double ms = msSince(t0);
    CHECK_FALSE(rig.sim->opening()); // esperó a que el driver terminara
    CHECK(rig.sim->openCount() == 1);
    CHECK(rig.sim->closeCount() == 1);                    // y cerró lo que abrió, en el hilo de dispositivos
    CHECK(liveAudioHostDeviceThreads() == threadsBefore); // hilo destruido (join)
    CHECK(ms < 2000.0);
    rig.host->shutdown(); // idempotente
    rig.host.reset();
    CHECK(liveAudioHostDeviceThreads() == threadsBefore);
    std::cout << "[06] ws060 shutdown durante opening (open() de 300 ms): " << ms << " ms hasta cerrar sin hilos"
              << std::endl;
}

TEST_CASE("ws060 host: shutdown gives up on a hung open after the timeout", "[ws060][host][device][shutdown]")
{
    RigOptions options;
    options.openDelayMs = 1200; // driver "colgado" más que el tope
    options.shutdownTimeout = 100ms;
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1})};
    rig.session.nextId.ch = 2;
    const auto threadsBefore = liveAudioHostDeviceThreads();
    rig.create();
    rig.host->begin(rig.session);
    REQUIRE(rig.pumpUntil([&] { return rig.sim->opening(); }));

    const auto t0 = Clock::now();
    rig.host->shutdown();
    const double ms = msSince(t0);
    CHECK(ms < 800.0); // el tope, no lo que tarda el driver
    auto* abandoned = rig.sim;
    rig.host.reset(); // el host y el grafo se destruyen sin esperar al driver
    // Abandonados a propósito: el AudioEngine y su hilo siguen dentro del driver (fuga deliberada documentada).
    CHECK(liveAudioHostDeviceThreads() == threadsBefore + 1);
    // Que el "driver" acabe antes del test siguiente: suelta el candado de enumeración y el hilo queda en reposo.
    const auto deadline = Clock::now() + 5s;
    while (abandoned->opening() && Clock::now() < deadline)
        std::this_thread::sleep_for(5ms);
    CHECK_FALSE(abandoned->opening());
    std::cout << "[06] ws060 shutdown con un open() colgado (1200 ms, tope 100 ms): " << ms << " ms" << std::endl;
}

TEST_CASE("ws060 host: no allocation in the audio callback across reopens on the device thread", "[ws060][host][rt]")
{
    RigOptions options;
    options.input = [](int channel, std::int64_t sample)
    { return 0.25f * std::sin(0.01f * static_cast<float>(sample) * static_cast<float>(channel)); };
    options.openDelayMs = 20;
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}, {1}), channel(2, {2}, {2}, {2})};
    rig.session.plugins = {pluginModel(1, testPluginRef()), pluginModel(2, fakeRef(kFakeDelay64))};
    rig.session.nextId = {3, 3, 1, 1};
    REQUIRE(rig.start());

    std::atomic<bool> stop{false};
    std::atomic<std::uint64_t> allocations{0};
    std::atomic<std::uint64_t> blocks{0};
    // WS-065: el "driver" entrega bloques sin pausa (el peor caso para el candado del simulado) y se une al salir
    // aunque requestAndWait() falle (antes, un std::thread unible terminaba el proceso con 0xC0000409).
    test::ScopedTestThread audio(
        [&]
        {
            const test::ScopedAllocationCounter counter;
            while (!stop.load())
            {
                const auto done = rig.sim->renderBlocks(1);
                blocks += done;
                if (done == 0)
                    std::this_thread::yield(); // reabriendo en otro hilo: el "driver" no entrega bloques
            }
            allocations = counter.allocations();
        },
        [&] { stop = true; });
    int failures = 0;
    double worstRequestMs = 0.0;
    double totalRequestMs = 0.0;
    for (int cycle = 0; cycle < 12; ++cycle)
    {
        // Pares: reabrir con otro buffer; múltiplos de 3: un open() que falla y vuelve al anterior.
        const auto setup = cycle % 3 == 2 ? simulatedSetup(12345.0, 64) : simulatedSetup(48000.0, cycle % 2 ? 128 : 64);
        const auto t0 = Clock::now();
        const auto error = requestAndWait(rig, setup);
        const double ms = msSince(t0);
        worstRequestMs = std::max(worstRequestMs, ms);
        totalRequestMs += ms;
        failures += error ? 1 : 0;
        rig.apply(ParamSet{PluginId{1}, ParamId{1001}, testGainNormalized(-0.5f * static_cast<float>(cycle))});
        rig.tick(17);
        std::this_thread::sleep_for(3ms);
    }
    audio.join();
    CHECK(failures == 4);
    CHECK(rig.running());
    CHECK(blocks.load() > 100);
    CHECK(allocations.load() == 0);
    std::cout << "[06] ws060 callback: " << blocks.load() << " bloques durante 12 reaperturas en el hilo de "
              << "dispositivos (4 con vuelta al anterior), " << allocations.load()
              << " asignaciones en el hilo de audio; peticion de dispositivo: peor " << worstRequestMs << " ms, media "
              << totalRequestMs / 12.0 << " ms (open() de 20 ms)" << std::endl;
}

// --- WS-065: prioridad de las reaperturas sobre un driver sin pausa; un fallo del rig es un fallo de test ---------

namespace
{
/// Renderer que retiene un bloque a voluntad (el hilo de audio queda dentro de render(), con el candado del simulado
/// tomado) y anota cuántos bloques había entregado al preparar y al soltar. render() no asigna: sólo atómicos y una
/// espera activa con tope del hilo de audio del test.
class HoldingRenderer final : public AudioRenderer
{
public:
    void prepareToRender(const RenderSpec&) override
    {
        rendersAtPrepare.store(renders.load());
        prepares.fetch_add(1);
    }

    void render(const DeviceBlock&) noexcept override
    {
        renders.fetch_add(1);
        if (!hold.load())
            return;
        inside.store(true);
        const auto deadline = Clock::now() + 10s; // el test lo suelta; el tope sólo evita colgar la pasada
        while (hold.load() && Clock::now() < deadline)
            std::this_thread::yield();
        inside.store(false);
    }

    void releaseRender() override
    {
        rendersAtRelease.store(renders.load());
        releases.fetch_add(1);
    }

    std::atomic<bool> hold{false};
    std::atomic<bool> inside{false};
    std::atomic<std::uint64_t> renders{0};
    std::atomic<std::uint64_t> rendersAtPrepare{0};
    std::atomic<std::uint64_t> rendersAtRelease{0};
    std::atomic<int> prepares{0};
    std::atomic<int> releases{0};
};

/// Espera activa del hilo del test hasta `done()` o `timeout`.
bool waitFor(const std::function<bool()>& done, std::chrono::milliseconds timeout = 10s)
{
    const auto deadline = Clock::now() + timeout;
    while (!done())
    {
        if (Clock::now() >= deadline)
            return false;
        std::this_thread::yield();
    }
    return true;
}

/// `reconfigure` desde otro hilo mientras `held` retiene un bloque en el hilo de audio (con el candado del simulado).
/// Deja en `rendersWhenHeld` los bloques entregados hasta el retenido incluido y devuelve lo que tardó en terminar tras
/// soltarlo (ms). Las aserciones van aquí, en el hilo del test; el otro hilo sólo deja una bandera.
double reconfigureWhileHeld(const audio_detail::SimulatedAudioEngine& sim, HoldingRenderer& held,
                            const std::function<void()>& reconfigure, std::uint64_t& rendersWhenHeld)
{
    held.hold = true;
    REQUIRE(waitFor([&] { return held.inside.load(); }));
    std::atomic<bool> finished{false};
    test::ScopedTestThread other(
        [&]
        {
            reconfigure();
            finished = true;
        },
        [&] { held.hold = false; }); // si un REQUIRE lanza: suelta el bloque para que entre y se pueda unir
    REQUIRE(waitFor([&] { return sim.reconfiguring(); })); // anunciado: espera el candado que tiene el audio
    rendersWhenHeld = held.renders.load();
    const auto released = Clock::now();
    held.hold = false;
    REQUIRE(waitFor([&] { return finished.load(); }));
    const double ms = msSince(released);
    other.join();
    return ms;
}
} // namespace

TEST_CASE("ws065 sim: open close and set renderer waiting for the lock go before the next block",
          "[ws065][sim][device]")
{
    // Determinista: el hilo de audio queda retenido dentro de un bloque (con el candado) mientras otro hilo pide
    // reconfigurar. Al soltarlo, ningún bloque más llega al renderer antes de que la reconfiguración entre: sin la
    // prioridad de WS-065 el hilo de audio, que entrega sin pausa, recuperaba el candado y el otro esperaba segundos.
    HoldingRenderer first; // antes que el simulado: si un REQUIRE lanza, su destructor aún los suelta
    HoldingRenderer second;
    audio_detail::SimulatedAudioOptions options;
    options.realtime = false;
    options.inputs = 2;
    options.outputs = 2;
    audio_detail::SimulatedAudioEngine sim(options);
    sim.setRenderer(&first);
    REQUIRE(sim.open(simulatedSetup()).ok);

    std::atomic<bool> stop{false};
    test::ScopedTestThread audio(
        [&]
        {
            while (!stop.load())
                if (sim.renderBlocks(1) == 0)
                    std::this_thread::yield();
        },
        [&]
        {
            stop = true;
            first.hold = false;
            second.hold = false;
        });

    std::uint64_t held = 0;
    const double openMs = reconfigureWhileHeld(sim, first, [&] { (void)sim.open(simulatedSetup(48000.0, 128)); }, held);
    CHECK(first.rendersAtRelease.load() == held); // open() soltó y preparó el renderer sin otro bloque en medio
    CHECK(first.rendersAtPrepare.load() == held);
    CHECK(sim.openedSetup().bufferSize == 128);

    const double rendererMs = reconfigureWhileHeld(sim, first, [&] { sim.setRenderer(&second); }, held);
    CHECK(first.rendersAtRelease.load() == held); // setRenderer() soltó el anterior tras el bloque retenido
    CHECK(first.renders.load() == held);          // y no le llegó ninguno más
    REQUIRE(waitFor([&] { return second.renders.load() > 0; }));

    const double closeMs = reconfigureWhileHeld(sim, second, [&] { sim.close(); }, held);
    CHECK(second.rendersAtRelease.load() == held);
    CHECK(second.renders.load() == held);
    CHECK_FALSE(sim.reconfiguring());
    audio.join();
    std::cout << "[06] ws065 prioridad sobre un driver sin pausa (tras soltar el bloque retenido): open " << openMs
              << " ms, setRenderer " << rendererMs << " ms, close " << closeMs << " ms" << std::endl;
}

TEST_CASE("ws065 sim: render blocks stops between blocks when a reconfiguration is waiting", "[ws065][sim]")
{
    HoldingRenderer renderer; // antes que el simulado (ver el test anterior)
    audio_detail::SimulatedAudioOptions options;
    options.realtime = false;
    audio_detail::SimulatedAudioEngine sim(options);
    sim.setRenderer(&renderer);
    REQUIRE(sim.open(simulatedSetup()).ok);
    CHECK(sim.renderBlocks(8) == 8); // sin nadie esperando, los que se piden
    CHECK_FALSE(sim.reconfiguring());

    // Un lote largo retenido en su primer bloque; otro hilo pide cerrar: el lote para tras ese bloque.
    std::atomic<std::uint64_t> delivered{0};
    renderer.hold = true;
    test::ScopedTestThread audio([&] { delivered = sim.renderBlocks(1000); }, [&] { renderer.hold = false; });
    REQUIRE(waitFor([&] { return renderer.inside.load(); }));
    test::ScopedTestThread closer([&] { sim.close(); }, [&] { renderer.hold = false; });
    REQUIRE(waitFor([&] { return sim.reconfiguring(); }));
    renderer.hold = false;
    audio.join();
    closer.join();
    CHECK(delivered.load() == 1);
    CHECK(sim.renderBlocks(1) == 0); // cerrado
    CHECK(sim.closeCount() == 1);
}

TEST_CASE("ws065 rig: a late device answer after a timeout lands in its own slot and the rig goes on", "[ws065][rig]")
{
    RigOptions options;
    options.openDelayMs = 150;
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1})};
    rig.session.nextId.ch = 2;
    REQUIRE(rig.start());

    // El rig deja de esperar antes de que el hilo de dispositivos vuelva: falla con su plazo, sin terminar nada.
    const auto answer = requestDeviceAsync(rig, simulatedSetup(48000.0, 128));
    CHECK_FALSE(rig.pumpUntil([&] { return answer->has_value(); }, 1ms));
    CHECK_FALSE(answer->has_value());
    // La respuesta llega después a su hueco (no a la pila de quien la pidió) y el rig sigue sirviendo peticiones.
    REQUIRE(rig.pumpUntil([&] { return answer->has_value(); }));
    CHECK_FALSE(answer->value().has_value());
    CHECK_FALSE(requestAndWait(rig, simulatedSetup(48000.0, 256)).has_value());
    CHECK(rig.host->runtime().status.bufferSize == 256);
}

TEST_CASE("ws065 rig: a device request timeout with the audio thread running fails the test, not the process",
          "[ws065][rig][!shouldfail]")
{
    // CA3 de WS-065. Este test DEBE fallar (Catch2 lo da por bueno con [!shouldfail]): requestAndWait() con un plazo
    // de 1 ms ante un open() de 300 ms, con el hilo de audio del test en marcha. Si el FAIL terminara el proceso (como
    // el REQUIRE con un std::thread unible de antes), ctest lo vería como fallo y los demás tests se perderían.
    RigOptions options;
    options.openDelayMs = 300;
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1})};
    rig.session.nextId.ch = 2;
    REQUIRE(rig.start());
    std::atomic<bool> stop{false};
    test::ScopedTestThread audio(
        [&]
        {
            while (!stop.load())
                if (rig.sim->renderBlocks(1) == 0)
                    std::this_thread::yield();
        },
        [&] { stop = true; });
    (void)requestAndWait(rig, simulatedSetup(48000.0, 128), 1ms); // FAIL: "requestDevice sin respuesta en 1 ms; ..."
    SUCCEED("no debería llegar aquí");
}

TEST_CASE("ws065 demo: a failing REQUIRE with a joinable std::thread ends the process", "[.ws065-abort-demo]")
{
    // Oculto (no lo descubre ctest): reproduce a mano el fin de proceso de antes de WS-065. Al lanzar el REQUIRE, la
    // pila se deshace con un std::thread unible: ~thread() llama a std::terminate y, con MSVC, abort() termina con
    // __fastfail (0xC0000409, STATUS_STACK_BUFFER_OVERRUN), sin informe de Catch2 ni más tests.
    //   backlinedsp-tests.exe "[ws065-abort-demo]"   -> código de salida 3221226505 (0xC0000409) en Windows
    std::atomic<bool> stop{false};
    std::thread audio(
        [&]
        {
            while (!stop.load())
                std::this_thread::sleep_for(1ms);
        });
    REQUIRE(false); // como el REQUIRE(pumpUntil(...)) de requestAndWait() cuando requestDevice() no respondía
    stop = true;
    audio.join();
}
