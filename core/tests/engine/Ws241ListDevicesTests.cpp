// WS-241: audio.listDevices ya no bloquea el hilo de órdenes del motor mientras el sistema arranca (macOS: CoreMIDI y
// HAL). Costura: EngineOptions::audioWarmUp con un calentamiento lento (5 s, como el peor caso medido de 4,75 s) y el
// AudioEngine simulado (sin hardware, sin abrir nada). El hilo del test hace de main (mide cada pump()) y un cliente en
// otro hilo manda la lista, `ping` y otra orden. Nombres de TEST_CASE en ASCII.

#include "../protocol/Ws025Support.h"
#include "audio/SimulatedAudioEngine.h"
#include "audio/SystemAudioWarmUp.h"
#include "engine/AudioCommands.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace std::chrono_literals;
using json = nlohmann::json;
using Clock = std::chrono::steady_clock;

namespace
{
double msBetween(Clock::time_point from, Clock::time_point to)
{
    return std::chrono::duration<double, std::milli>(to - from).count();
}

std::unique_ptr<AudioEngine> simulatedEngine()
{
    audio_detail::SimulatedAudioOptions sim;
    sim.realtime = false; // sólo se lista: sin hilo de audio
    return audio_detail::createSimulatedAudioEngine(sim);
}

/// Lo que el listado de antes (sin calentamiento) contestaba con el backend simulado: `backends` con audioBackendJson.
json expectedListing()
{
    auto engine = simulatedEngine();
    json backends = json::array();
    for (const auto& backend : engine->listBackends())
        backends.push_back(audioBackendJson(engine->listDeviceNames(backend)));
    return json{{"backends", backends}};
}

/// Estado que el calentamiento de prueba comparte con el test (y que su hilo suelta al terminar).
struct WarmProbe
{
    std::atomic<bool> release{false};  ///< el test lo suelta (calentamiento con compuerta)
    std::atomic<bool> finished{false}; ///< el trabajo terminó
    std::atomic<int> runs{0};
};

/// Motor real sin hilo de pump (lo hace el test) con el AudioEngine simulado y el calentamiento `warmUp`.
struct ManualEngine
{
    /// `real` = sin fábrica: el AudioEngine de JUCE (createAudioEngine) y la lista MIDI del sistema, como el motor de
    /// `--audio=off` (sólo lista nombres; no abre ningún dispositivo).
    explicit ManualEngine(std::function<void()> warmUp, bool real = false)
    {
        const auto file = dataDir.path / "ws241.wstage";
        REQUIRE(saveSessionFile(file, routingSession(), false).ok);
        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = file;
        options.firstPort = testPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.recoverAutosave = false;
        options.autosave = false;
        options.midiInbox = std::make_shared<MidiInbox>(64);
        options.limits = EditionLimits{};
        if (!real)
            options.audioEngineFactory = [] { return simulatedEngine(); };
        options.audioWarmUp = std::move(warmUp);
        engine = createEngine(options);
        started = engine->start();
        REQUIRE(started.ok);
        discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());
    }

    ~ManualEngine()
    {
        engine->stop();
    }

    EngineClient::Options clientOptions() const
    {
        EngineClient::Options o;
        o.port = started.port;
        o.token = discovery->token;
        return o;
    }

    DataDirGuard dataDir;
    std::unique_ptr<Engine> engine;
    EngineStartResult started;
    std::optional<EngineDiscoveryInfo> discovery;
};

/// Lo que ve el cliente (lo escribe su hilo; el test lo lee tras join()).
struct ClientLog
{
    bool connected = false;
    Clock::time_point listSentAt{};
    std::optional<Clock::time_point> listAnsweredAt;
    std::optional<Result> listResult;
    std::vector<double> pingRttMs;
    std::vector<Clock::time_point> pongAt;
    std::optional<Result> muteResult;
    std::optional<Clock::time_point> muteAnsweredAt;
};
} // namespace

TEST_CASE("ws241 engine: a slow audio warm-up never blocks pump and the list arrives when it ends",
          "[ws241][engine][audio]")
{
    auto probe = std::make_shared<WarmProbe>();
    ManualEngine m(
        [probe]
        {
            ++probe->runs;
            std::this_thread::sleep_for(5000ms); // el peor caso medido con el servidor MIDI parado: 4750 ms
            probe->finished = true;
        });

    std::atomic<bool> clientDone{false};
    ClientLog log;
    std::thread client(
        [&]
        {
            EngineClient c;
            log.connected = c.connect(m.clientOptions(), 5s);
            if (!log.connected)
            {
                clientDone = true;
                return;
            }
            log.listSentAt = Clock::now();
            const auto listId = c.sendCommand(AudioListDevices{});
            // Otra orden mientras el listado espera: se contesta ya.
            ChannelSet mute;
            mute.channelId = ChannelId{2};
            mute.mute = true;
            const auto muteId = c.sendCommand(mute);
            std::uint64_t seq = 0;
            std::optional<std::uint64_t> pendingPing;
            Clock::time_point pingSentAt{};
            const auto deadline = Clock::now() + 15s;
            while (!log.listAnsweredAt && Clock::now() < deadline)
            {
                if (!pendingPing)
                {
                    pendingPing = ++seq;
                    pingSentAt = Clock::now();
                    c.send(Ping{*pendingPing});
                }
                const auto message = c.receive(300ms);
                if (!message)
                    continue;
                if (const auto* pong = std::get_if<Pong>(&*message); pong && pendingPing && pong->seq == *pendingPing)
                {
                    log.pingRttMs.push_back(msBetween(pingSentAt, Clock::now()));
                    log.pongAt.push_back(Clock::now());
                    pendingPing.reset();
                    std::this_thread::sleep_for(200ms); // un ping cada ~200 ms, como un latido apretado
                }
                else if (const auto* result = std::get_if<Result>(&*message))
                {
                    if (result->requestId == listId)
                    {
                        log.listAnsweredAt = Clock::now();
                        log.listResult = *result;
                    }
                    else if (result->requestId == muteId)
                    {
                        log.muteAnsweredAt = Clock::now();
                        log.muteResult = *result;
                    }
                }
            }
            c.close();
            clientDone = true;
        });

    // El test hace de main: pump() cada milisegundo, midiendo cada vuelta.
    double maxPumpMs = 0.0;
    std::size_t pumps = 0;
    const auto deadline = Clock::now() + 20s;
    while (!clientDone && Clock::now() < deadline)
    {
        const auto t0 = Clock::now();
        m.engine->pump();
        maxPumpMs = std::max(maxPumpMs, msBetween(t0, Clock::now()));
        ++pumps;
        std::this_thread::sleep_for(1ms);
    }
    client.join();

    REQUIRE(log.connected);
    REQUIRE(log.listAnsweredAt.has_value());
    const auto listMs = msBetween(log.listSentAt, *log.listAnsweredAt);
    const auto maxRtt = log.pingRttMs.empty() ? -1.0 : *std::max_element(log.pingRttMs.begin(), log.pingRttMs.end());
    std::size_t pongsWhileListing = 0;
    for (const auto& at : log.pongAt)
        if (at < *log.listAnsweredAt)
            ++pongsWhileListing;
    std::printf("[ws241] pumps=%zu maxPumpMs=%.2f listMs=%.1f pongs=%zu pongsWhileListing=%zu maxPingRttMs=%.2f "
                "muteMs=%.1f\n",
                pumps, maxPumpMs, listMs, log.pingRttMs.size(), pongsWhileListing, maxRtt,
                log.muteAnsweredAt ? msBetween(log.listSentAt, *log.muteAnsweredAt) : -1.0);

    CHECK(maxPumpMs < 250.0); // CA1: ninguna vuelta de main pasa de 250 ms
    CHECK(probe->runs == 1);
    CHECK(probe->finished);
    CHECK(listMs >= 4900.0);        // la respuesta llega al terminar el calentamiento...
    CHECK(listMs < 7000.0);         // ...y no mucho después
    CHECK(pongsWhileListing >= 10); // el motor contesta `ping` durante el listado
    CHECK(maxRtt < 250.0);
    REQUIRE(log.muteResult.has_value()); // y atiende otras órdenes
    CHECK(log.muteResult->ok);
    CHECK(*log.muteAnsweredAt < *log.listAnsweredAt);
    CHECK(msBetween(log.listSentAt, *log.muteAnsweredAt) < 1000.0);
    // CA4: mismo contenido que el listado de antes con el backend simulado.
    REQUIRE(log.listResult->ok);
    CHECK(json::parse(log.listResult->data) == expectedListing());
}

TEST_CASE("ws241 engine: stopping with a list waiting answers engine.busy and the warm-up thread ends on its own",
          "[ws241][engine][audio]")
{
    auto probe = std::make_shared<WarmProbe>();
    std::weak_ptr<WarmProbe> watch = probe;
    std::optional<ManualEngine> m;
    m.emplace(
        [probe]
        {
            ++probe->runs;
            const auto limit = Clock::now() + 10s;
            while (!probe->release && Clock::now() < limit)
                std::this_thread::sleep_for(5ms);
            probe->finished = true;
        });

    std::atomic<bool> sent{false};
    std::atomic<bool> clientDone{false};
    std::optional<Result> answer;
    std::thread client(
        [&]
        {
            EngineClient c;
            if (c.connect(m->clientOptions(), 5s))
            {
                const auto id = c.sendCommand(AudioListDevices{});
                sent = true;
                answer = c.waitForResult(id, nullptr, 10s);
            }
            sent = true;
            clientDone = true;
        });

    const auto deadline = Clock::now() + 10s;
    while (!sent && Clock::now() < deadline)
    {
        m->engine->pump();
        std::this_thread::sleep_for(1ms);
    }
    for (int i = 0; i < 200; ++i) // 200 vueltas: la orden ya está en la cola del calentamiento
    {
        m->engine->pump();
        std::this_thread::sleep_for(1ms);
    }
    CHECK(probe->runs == 1);
    CHECK_FALSE(probe->finished); // el listado sigue en curso al cerrar

    const auto t0 = Clock::now();
    m->engine->stop();
    const auto stopMs = msBetween(t0, Clock::now());
    while (!clientDone && Clock::now() < deadline + 5s)
        std::this_thread::sleep_for(5ms);
    client.join();
    std::printf("[ws241] stopMs=%.1f answered=%d\n", stopMs, answer.has_value() ? 1 : 0);

    CHECK(stopMs < 1000.0); // sin cuelgue: stop() no espera al calentamiento
    REQUIRE(answer.has_value());
    CHECK_FALSE(answer->ok);
    REQUIRE(answer->error.has_value());
    CHECK(errorCodeOf(*answer) == "engine.busy");
    CHECK(json::parse(answer->error->details)["reason"] == "engineStopping");

    // Sin fugas: al soltar la compuerta el hilo termina y suelta su copia del estado.
    probe->release = true;
    probe.reset();
    m.reset();
    const auto freeDeadline = Clock::now() + 2s;
    while (!watch.expired() && Clock::now() < freeDeadline)
        std::this_thread::sleep_for(5ms);
    CHECK(watch.expired());
}

TEST_CASE("ws241 commands: the list after a warm-up is the same as without it and queued commands keep their order",
          "[ws241][audio]")
{
    std::uint64_t revision = 7;
    const auto collect = [](std::vector<Result>& into) { return [&into](Result r) { into.push_back(std::move(r)); }; };

    // Sin calentamiento: como antes, se contesta dentro de handle().
    AudioCommands plain([] { return simulatedEngine(); }, [&] { return revision; });
    std::vector<Result> plainResults;
    CommandEnvelope list;
    list.requestId = 1;
    list.command = AudioListDevices{};
    ReplyFn reply = collect(plainResults);
    REQUIRE(plain.handle(list, reply));
    CHECK_FALSE(plain.warmingUp());
    REQUIRE(plainResults.size() == 1);

    // Con calentamiento: handle() vuelve en el acto y las dos órdenes esperan en cola.
    auto probe = std::make_shared<WarmProbe>();
    int providerCalls = 0;
    AudioCommands warm([] { return simulatedEngine(); }, [&] { return revision; },
                       [&]() -> AudioCommands::WarmUp
                       {
                           ++providerCalls;
                           return [probe]
                           {
                               while (!probe->release)
                                   std::this_thread::sleep_for(1ms);
                               probe->finished = true;
                           };
                       });
    std::vector<Result> warmResults;
    reply = collect(warmResults);
    const auto t0 = Clock::now();
    REQUIRE(warm.handle(list, reply));
    CommandEnvelope describe;
    describe.requestId = 2;
    AudioDescribeDevice d;
    d.setup.backend = "Simulated";
    describe.command = d;
    reply = collect(warmResults);
    REQUIRE(warm.handle(describe, reply));
    CHECK(msBetween(t0, Clock::now()) < 50.0);
    CHECK(warm.warmingUp());
    for (int i = 0; i < 20; ++i)
        warm.pump();
    CHECK(warmResults.empty());
    probe->release = true;
    const auto deadline = Clock::now() + 5s;
    while (warmResults.size() < 2 && Clock::now() < deadline)
    {
        warm.pump();
        std::this_thread::sleep_for(1ms);
    }
    REQUIRE(warmResults.size() == 2);
    CHECK_FALSE(warm.warmingUp());
    CHECK(providerCalls == 1);
    CHECK(warmResults[0].requestId == 1);
    CHECK(warmResults[1].requestId == 2);
    CHECK(warmResults[0].ok);
    CHECK(warmResults[0].revision == 7);
    CHECK(warmResults[0].data == plainResults[0].data); // CA4: el mismo texto exacto
    CHECK(json::parse(warmResults[0].data) == expectedListing());

    // Con el motor ya creado no se vuelve a calentar: se contesta en el acto.
    reply = collect(warmResults);
    REQUIRE(warm.handle(list, reply));
    CHECK(warmResults.size() == 3);
    CHECK(providerCalls == 1);
}

TEST_CASE("ws241 commands: reset answers the waiting commands and an empty warm-up keeps the old path",
          "[ws241][audio]")
{
    auto probe = std::make_shared<WarmProbe>();
    std::vector<Result> results;
    {
        AudioCommands commands([] { return simulatedEngine(); }, [] { return std::uint64_t{3}; },
                               [probe]() -> AudioCommands::WarmUp
                               {
                                   return [probe]
                                   {
                                       while (!probe->release)
                                           std::this_thread::sleep_for(1ms);
                                       probe->finished = true;
                                   };
                               });
        CommandEnvelope list;
        list.requestId = 11;
        list.command = AudioListDevices{};
        ReplyFn reply = [&](Result r) { results.push_back(std::move(r)); };
        REQUIRE(commands.handle(list, reply));
        CHECK(results.empty());
        const auto t0 = Clock::now();
        commands.reset();
        CHECK(msBetween(t0, Clock::now()) < 50.0);
        REQUIRE(results.size() == 1);
        CHECK(results[0].requestId == 11);
        CHECK_FALSE(results[0].ok);
        CHECK(errorCodeOf(results[0]) == "engine.busy");
        CHECK_FALSE(commands.warmingUp());
    }
    CHECK(results.size() == 1); // el destructor no vuelve a contestar
    probe->release = true;
    const auto deadline = Clock::now() + 2s;
    while (!probe->finished && Clock::now() < deadline)
        std::this_thread::sleep_for(1ms);
    CHECK(probe->finished);

    // Calentamiento vacío (Windows, o el sistema ya caliente): se contesta dentro de handle(), como antes de WS-241.
    std::vector<Result> direct;
    AudioCommands empty([] { return simulatedEngine(); }, [] { return std::uint64_t{1}; },
                        []() -> AudioCommands::WarmUp { return {}; });
    CommandEnvelope list;
    list.requestId = 12;
    list.command = AudioListDevices{};
    ReplyFn reply = [&](Result r) { direct.push_back(std::move(r)); };
    REQUIRE(empty.handle(list, reply));
    CHECK(direct.size() == 1);
    CHECK_FALSE(empty.warmingUp());
}

TEST_CASE("ws241 audio: the system warm-up runs once per process and is a no-op off macOS", "[ws241][audio]")
{
    const auto t0 = Clock::now();
    audio_detail::warmUpSystemAudio(); // macOS: CoreMIDI y HAL sin crear cliente ni abrir nada
    const auto firstMs = msBetween(t0, Clock::now());
    CHECK_FALSE(audio_detail::systemAudioNeedsWarmUp());
    const auto t1 = Clock::now();
    audio_detail::warmUpSystemAudio();
    const auto secondMs = msBetween(t1, Clock::now());
    std::printf("[ws241] warmUpSystemAudio first=%.1f ms second=%.1f ms\n", firstMs, secondMs);
#if !defined(__APPLE__)
    CHECK(firstMs < 5.0); // nada que calentar
#endif
}

TEST_CASE("ws241 commands: control orders held until the warm-up run in arrival order after it", "[ws241][audio]")
{
    AudioCommands commands([] { return simulatedEngine(); }, [] { return std::uint64_t{5}; },
                           []() -> AudioCommands::WarmUp { return {}; });
    std::vector<std::uint64_t> order;
    const auto runner = [&order](const CommandEnvelope& e, ReplyFn reply)
    {
        order.push_back(e.requestId);
        Result r;
        r.requestId = e.requestId;
        r.ok = true;
        reply(std::move(r));
    };
    std::vector<Result> results;
    const auto collect = [&results](Result r) { results.push_back(std::move(r)); };

    // Sin calentamiento en marcha y sin trabajo: no se retiene (el motor la atiende ya, como antes).
    CommandEnvelope devices;
    devices.requestId = 21;
    devices.command = ControlDevices{};
    ReplyFn reply = collect;
    CHECK_FALSE(commands.holdUntilWarm(devices, reply, {}, runner));
    CHECK(static_cast<bool>(reply)); // no se la quedó

    // Con trabajo: se lanza y la orden espera; una de audio que llega detrás también espera, y salen en orden.
    auto probe = std::make_shared<WarmProbe>();
    REQUIRE(commands.holdUntilWarm(
        devices, reply,
        [probe]
        {
            while (!probe->release)
                std::this_thread::sleep_for(1ms);
        },
        runner));
    CHECK(commands.warmingUp());
    CommandEnvelope list;
    list.requestId = 22;
    list.command = AudioListDevices{};
    reply = collect;
    REQUIRE(commands.handle(list, reply));
    CommandEnvelope setDevice;
    setDevice.requestId = 23;
    setDevice.command = ControlSetDevice{};
    reply = collect;
    REQUIRE(commands.holdUntilWarm(setDevice, reply, {}, runner)); // ya hay calentamiento: a la cola sin otro
    for (int i = 0; i < 10; ++i)
        commands.pump();
    CHECK(results.empty());
    probe->release = true;
    const auto deadline = Clock::now() + 5s;
    while (results.size() < 3 && Clock::now() < deadline)
    {
        commands.pump();
        std::this_thread::sleep_for(1ms);
    }
    REQUIRE(results.size() == 3);
    CHECK(results[0].requestId == 21);
    CHECK(results[1].requestId == 22);
    CHECK(results[2].requestId == 23);
    CHECK(order == std::vector<std::uint64_t>{21, 23});
    CHECK(json::parse(results[1].data) == expectedListing());
}

// Medida (oculta: no corre en la suite): el motor de `--audio=off` con el AudioEngine de JUCE y la lista MIDI del
// sistema, sin costura. Mide la vuelta de pump() más larga mientras se contestan audio.listDevices y control.devices en
// un proceso nuevo (lo que la UI pide al conectar). Sólo lista nombres: no abre ningún dispositivo.
TEST_CASE("ws241 real: audio.listDevices and control.devices on the system services keep pump short", "[.][ws241-real]")
{
    ManualEngine m({}, true);
    std::atomic<bool> clientDone{false};
    std::optional<Result> list;
    std::optional<Result> midi;
    double listMs = -1.0;
    double midiMs = -1.0;
    std::thread client(
        [&]
        {
            EngineClient c;
            if (c.connect(m.clientOptions(), 5s))
            {
                const auto t0 = Clock::now();
                const auto listId = c.sendCommand(AudioListDevices{});
                const auto midiId = c.sendCommand(ControlDevices{});
                const auto deadline = Clock::now() + 15s;
                while ((!list || !midi) && Clock::now() < deadline)
                    if (const auto message = c.receive(300ms))
                        if (const auto* result = std::get_if<Result>(&*message))
                        {
                            if (result->requestId == listId)
                            {
                                list = *result;
                                listMs = msBetween(t0, Clock::now());
                            }
                            else if (result->requestId == midiId)
                            {
                                midi = *result;
                                midiMs = msBetween(t0, Clock::now());
                            }
                        }
                c.close();
            }
            clientDone = true;
        });
    double maxPumpMs = 0.0;
    std::size_t pumps = 0;
    const auto deadline = Clock::now() + 20s;
    while (!clientDone && Clock::now() < deadline)
    {
        const auto t0 = Clock::now();
        m.engine->pump();
        maxPumpMs = std::max(maxPumpMs, msBetween(t0, Clock::now()));
        ++pumps;
        std::this_thread::sleep_for(1ms);
    }
    client.join();
    REQUIRE(list.has_value());
    REQUIRE(midi.has_value());
    const auto backends = json::parse(list->data)["backends"];
    std::printf("[ws241-real] pumps=%zu maxPumpMs=%.2f listMs=%.1f controlDevicesMs=%.1f backends=%zu "
                "systemAudioNeedsWarmUp=%d\n",
                pumps, maxPumpMs, listMs, midiMs, backends.size(), audio_detail::systemAudioNeedsWarmUp() ? 1 : 0);
    CHECK(list->ok);
    CHECK(midi->ok);
    CHECK(maxPumpMs < 250.0);
}
