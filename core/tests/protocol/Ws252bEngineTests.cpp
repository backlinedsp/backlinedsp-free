// WS-252 (parte b): el bus de escucha en el motor real (EngineImpl): órdenes `listen.set` / `listen.clear`, estado
// `listen` y `solo`, SHOW (E5), sesión (guardar, cargar, nueva) y la reacción a los cambios de destino de los solos
// (CA-b5: un único aviso `solo.cleared` con `reason: "listenChanged"`). Sin audio y con el dispositivo simulado en
// tiempo real (sin hardware ni ventanas). ASCII en los nombres (ctest).

#include "Ws025Support.h"
#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/engine/Engine.h"
#include "backlinedsp/session/SessionIo.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using json = nlohmann::json;
using namespace std::chrono_literals;

namespace
{
/// Dos canales (ch1 out 1, ch2 out 2); el resto de salidas del dispositivo están libres.
SessionModel twoChannels()
{
    SessionModel session = routingSession();
    session.audio.sampleRate = 48000.0;
    session.audio.bufferSize = 64;
    session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
    session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
    session.plugins.clear();
    session.snapshots.clear();
    session.channels.resize(2);
    for (auto& channel : session.channels)
    {
        channel.sends.clear();
        channel.chain.clear();
    }
    session.channels[0].in = {1};
    session.channels[0].out = {1};
    session.channels[1].in = {2};
    session.channels[1].out = {2};
    session.activeSnapshot.reset();
    session.nextId.pl = 1;
    session.nextId.ch = 3;
    return session;
}

ListenSet listenSet(std::vector<int> out, std::optional<std::string> point = {}, std::optional<float> gainDb = {})
{
    ListenSet set;
    set.out = std::move(out);
    set.point = std::move(point);
    set.gainDb = gainDb;
    return set;
}

/// Avisos que llegan mientras el test habla con el motor.
struct Notices
{
    std::vector<Notice> all;

    [[nodiscard]] int count(const std::string& code) const
    {
        return static_cast<int>(std::count_if(all.begin(), all.end(), [&](const Notice& n) { return n.code == code; }));
    }
    [[nodiscard]] const Notice* find(const std::string& code) const
    {
        for (const auto& notice : all)
            if (notice.code == code)
                return &notice;
        return nullptr;
    }
};

void collect(const std::vector<ServerMessage>& seen, Notices& notices)
{
    for (const auto& message : seen)
        if (const auto* notice = std::get_if<Notice>(&message))
            notices.all.push_back(*notice);
}

/// `state.get` guardando los avisos que lleguen por el camino.
json stateOf(TestEngine& e, Notices& notices)
{
    std::vector<ServerMessage> seen;
    e.call(StateGet{}, &seen);
    collect(seen, notices);
    for (const auto& message : seen)
        if (const auto* full = std::get_if<StateFull>(&message))
            return json::parse(full->state);
    FAIL("state.get no devolvio state.full");
    return {};
}

Result callWith(TestEngine& e, const Command& command, Notices& notices)
{
    std::vector<ServerMessage> seen;
    const auto result = e.call(command, &seen);
    collect(seen, notices);
    return result;
}

/// Espera (hasta `timeout`) a que el estado cumpla `predicate`, juntando los avisos.
bool waitFor(TestEngine& e, Notices& notices, const std::function<bool(const json&)>& predicate,
             std::chrono::milliseconds timeout = 10s)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline)
    {
        if (predicate(stateOf(e, notices)))
            return true;
        std::this_thread::sleep_for(25ms);
    }
    return false;
}

/// Sigue juntando avisos `duration` más (por si llegara alguno de más).
void settle(TestEngine& e, Notices& notices, std::chrono::milliseconds duration)
{
    const auto deadline = std::chrono::steady_clock::now() + duration;
    while (std::chrono::steady_clock::now() < deadline)
    {
        stateOf(e, notices);
        std::this_thread::sleep_for(25ms);
    }
}

bool listenAvailable(const json& state)
{
    return state.at("listen").at("available").get<bool>();
}

/// Motor real con el dispositivo simulado (8 salidas; un segundo dispositivo de salida con `secondOutputs`).
struct AudioEngineRig
{
    explicit AudioEngineRig(SessionModel session, int secondOutputs = 0)
        : engine(std::make_unique<TestEngine>(std::move(session),
                                              [secondOutputs](EngineOptions& options)
                                              {
                                                  options.audio = EngineAudioMode::Device;
                                                  options.audioEngineFactory = [secondOutputs]
                                                  {
                                                      audio_detail::SimulatedAudioOptions simulated;
                                                      simulated.secondDeviceOutputs = secondOutputs;
                                                      return audio_detail::createSimulatedAudioEngine(simulated);
                                                  };
                                                  options.pluginFormats = []
                                                  { return std::vector<std::unique_ptr<PluginFormat>>{}; };
                                              }))
    {
    }

    audio_detail::ScopedJuceRuntime juce; // primero: el último en destruirse
    std::unique_ptr<TestEngine> engine;
};

/// Condición 1 de la QA de la b: motor real con el dispositivo simulado en modo MANUAL (como el AudioRig de WS-219 b2).
/// El test hace de hilo de audio a la cadencia del dispositivo (64 muestras a 48 kHz) y graba las salidas físicas.
/// Entradas constantes: 0,25 en la 1 y la 2 (ch1 y ch2), 0 en las demás.
struct ManualAudioEngineRig
{
    struct Holder
    {
        std::atomic<audio_detail::SimulatedAudioEngine*> sim{nullptr};
    };

    explicit ManualAudioEngineRig(SessionModel session)
    {
        const auto holder = holder_;
        engine = std::make_unique<TestEngine>(
            std::move(session),
            [holder](EngineOptions& options)
            {
                options.audio = EngineAudioMode::Device;
                options.audioEngineFactory = [holder]
                {
                    audio_detail::SimulatedAudioOptions simulated;
                    simulated.realtime = false;
                    simulated.input = [](int channel, std::int64_t) { return channel <= 2 ? 0.25f : 0.0f; };
                    auto sim = std::make_unique<audio_detail::SimulatedAudioEngine>(simulated);
                    holder->sim = sim.get();
                    return sim;
                };
                options.pluginFormats = [] { return std::vector<std::unique_ptr<PluginFormat>>{}; };
            });
    }

    audio_detail::SimulatedAudioEngine& sim()
    {
        auto* simulated = holder_->sim.load();
        REQUIRE(simulated != nullptr);
        return *simulated;
    }

    /// Entrega bloques durante `duration` a la cadencia del dispositivo (750 bloques por segundo); si el hilo duerme de
    /// más, se pone al día de golpe (como un driver que llega tarde). Mientras el dispositivo se abre, no entrega nada.
    void renderFor(std::chrono::milliseconds duration)
    {
        auto& simulated = sim();
        const auto start = std::chrono::steady_clock::now();
        std::int64_t done = 0;
        while (true)
        {
            const auto elapsed = std::chrono::steady_clock::now() - start;
            const auto due = std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count() * 3 / 4000;
            while (done < due && simulated.renderBlocks(1) == 1)
                ++done;
            if (elapsed >= duration)
                return;
            std::this_thread::sleep_for(std::chrono::microseconds(500));
        }
    }

    audio_detail::ScopedJuceRuntime juce; // primero: el último en destruirse
    std::shared_ptr<Holder> holder_ = std::make_shared<Holder>();
    std::unique_ptr<TestEngine> engine;
};
} // namespace

// --- CA-b2 sin audio: órdenes, estado, SHOW y sesión
// -------------------------------------------------------------------

TEST_CASE("ws252b engine: listen.set designates, adjusts and clears; the state shows it", "[ws252b][engine][listen]")
{
    TestEngine e(twoChannels());
    Notices notices;
    auto state = stateOf(e, notices);
    CHECK_FALSE(state.at("listen").at("designated").get<bool>());
    CHECK(state.at("listen").at("reason") == "none");
    CHECK(state.at("solo").at("active") == json::array());
    CHECK(state.at("solo").at("routing") == "inPlace");

    const auto set = callWith(e, listenSet({3, 4}), notices);
    REQUIRE(set.ok);
    state = stateOf(e, notices);
    const auto& listen = state.at("listen");
    CHECK(listen.at("designated").get<bool>());
    CHECK(listen.at("outputs") == json::array({3, 4}));
    CHECK(listen.at("point") == "pfl");
    CHECK(listen.at("levelDb") == -10.0);
    CHECK_FALSE(listen.at("available").get<bool>()); // sin audio no hay dispositivo
    CHECK(listen.at("reason") == "noDevice");
    CHECK(state.at("session").at("dirty").get<bool>()); // la escucha es parte de la sesión

    ListenSet adjust;
    adjust.point = "afl";
    adjust.gainDb = -20.0f;
    REQUIRE(callWith(e, adjust, notices).ok);
    state = stateOf(e, notices);
    CHECK(state.at("listen").at("point") == "afl");
    CHECK(state.at("listen").at("levelDb") == -20.0);
    CHECK(state.at("listen").at("outputs") == json::array({3, 4}));

    REQUIRE(callWith(e, ListenClear{}, notices).ok);
    state = stateOf(e, notices);
    CHECK_FALSE(state.at("listen").at("designated").get<bool>());
    CHECK(state.at("listen").at("outputs") == json::array());
    CHECK(callWith(e, ListenClear{}, notices).ok); // sin escucha: ok sin efecto
}

TEST_CASE("ws252b engine: overlaps are rejected with routing.listenOverlap and change nothing",
          "[ws252b][engine][listen]")
{
    TestEngine e(twoChannels());
    Notices notices;
    const auto overlap = callWith(e, listenSet({2, 3}), notices); // 2 es la salida de ch2
    CHECK_FALSE(overlap.ok);
    CHECK(errorCodeOf(overlap) == "routing.listenOverlap");
    CHECK(json::parse(overlap.error->details).at("channels") == json::array({"ch2"}));
    CHECK_FALSE(stateOf(e, notices).at("listen").at("designated").get<bool>());

    REQUIRE(callWith(e, listenSet({7, 8}), notices).ok);
    ChannelSet set;
    set.channelId = ChannelId{1};
    set.out = std::vector<int>{1, 8};
    const auto toListen = callWith(e, set, notices);
    CHECK(errorCodeOf(toListen) == "routing.listenOverlap");
    CHECK(callWith(e, ChannelAddBus{"Bus", 2, {7}}, notices).ok == false);
    CHECK(errorCodeOf(callWith(e, ChannelAddBus{"Bus", 2, {7}}, notices)) == "routing.listenOverlap");
    const auto state = stateOf(e, notices);
    CHECK(state.at("channels").at("ch1").at("out") == json::array({1}));
    CHECK(state.at("channelOrder").size() == 2); // ningún bus nuevo
    set.out = std::vector<int>{1, 4};
    CHECK(callWith(e, set, notices).ok);
}

TEST_CASE("ws252b engine: SHOW locks the listen outputs but not the point or the level",
          "[ws252b][engine][listen][show]")
{
    TestEngine e(twoChannels());
    Notices notices;
    REQUIRE(callWith(e, listenSet({7, 8}), notices).ok);
    REQUIRE(callWith(e, ShowSet{true}, notices).ok);

    const auto locked = callWith(e, listenSet({5, 6}), notices);
    CHECK_FALSE(locked.ok);
    CHECK(errorCodeOf(locked) == "show.locked");
    CHECK(errorCodeOf(callWith(e, ListenClear{}, notices)) == "show.locked");
    auto state = stateOf(e, notices);
    CHECK(state.at("listen").at("outputs") == json::array({7, 8}));

    ListenSet adjust;
    adjust.point = "afl";
    adjust.gainDb = -18.0f;
    CHECK(callWith(e, adjust, notices).ok); // E5: el nivel y el punto siguen operativos
    state = stateOf(e, notices);
    CHECK(state.at("listen").at("point") == "afl");
    CHECK(state.at("listen").at("levelDb") == -18.0);

    REQUIRE(callWith(e, ShowSet{false}, notices).ok);
    CHECK(callWith(e, listenSet({5, 6}), notices).ok);
}

TEST_CASE("ws252b engine: the listen is saved with the session and comes back on load, not on a new session",
          "[ws252b][engine][listen][session]")
{
    TestEngine e(twoChannels());
    Notices notices;
    REQUIRE(callWith(e, listenSet({5, 6}, "afl", -15.0f), notices).ok);
    const auto file = (e.dataDir.path / "ws252b-listen.backline").string();
    REQUIRE(callWith(e, SessionSave{file}, notices).ok);
    {
        std::ifstream in(file, std::ios::binary);
        const auto saved = json::parse(in);
        REQUIRE(saved.contains("listen"));
        CHECK(saved.at("listen").at("outputs") == json::array({5, 6}));
        CHECK(saved.at("listen").at("point") == "afl");
        CHECK(saved.at("listen").at("levelDb") == -15.0);
    }

    REQUIRE(callWith(e, SessionNew{}, notices).ok);
    auto state = stateOf(e, notices);
    CHECK_FALSE(state.at("listen").at("designated").get<bool>()); // una sesión nueva no hereda la escucha

    REQUIRE(callWith(e, SessionLoad{file}, notices).ok);
    state = stateOf(e, notices);
    CHECK(state.at("listen").at("outputs") == json::array({5, 6}));
    CHECK(state.at("listen").at("point") == "afl");
    CHECK(state.at("listen").at("levelDb") == -15.0);
    CHECK_FALSE(state.at("session").at("dirty").get<bool>());
}

// --- con el dispositivo simulado
// --------------------------------------------------------------------------------------

TEST_CASE("ws252b engine: changing where the solos sound clears them with ONE solo.cleared notice (CA-b5)",
          "[ws252b][engine][listen][audio]")
{
    SessionModel session = twoChannels();
    session.listen.outputs = {3, 4};
    AudioEngineRig rig(session);
    auto& e = *rig.engine;
    Notices notices;
    REQUIRE(waitFor(e, notices, [](const json& s) { return listenAvailable(s); }));
    auto state = stateOf(e, notices);
    CHECK(state.at("listen").at("reason") == "ok");
    CHECK(state.at("listen").at("freeOutputs") == json::array({3, 4, 5, 6, 7, 8})); // las que no usa ningún canal
    CHECK(state.at("solo").at("routing") == "listen");

    REQUIRE(callWith(e, ChannelSolo{ChannelId{1}, true}, notices).ok);
    state = stateOf(e, notices);
    CHECK(state.at("solo").at("active") == json::array({"ch1"}));
    CHECK(state.at("solo").at("routing") == "listen"); // el solo suena por la escucha, no por la PA
    CHECK(state.at("channels").at("ch1").at("solo").get<bool>());
    notices.all.clear();

    // Otras salidas: el destino de los solos cambia, así que se quitan (una sola vez) y avisan.
    REQUIRE(callWith(e, listenSet({5, 6}), notices).ok);
    REQUIRE(waitFor(e, notices, [](const json& s) { return s.at("solo").at("active").empty(); }));
    settle(e, notices, 1500ms); // por si llegara un segundo aviso
    CHECK(notices.count("solo.cleared") == 1);
    const auto* cleared = notices.find("solo.cleared");
    REQUIRE(cleared != nullptr);
    CHECK(cleared->reason == "listenOutputsChanged"); // WS-257: la causa
    CHECK(cleared->message == "Se han quitado los solos: la salida de escucha cambió o se quitó.");
    CHECK(cleared->level == NoticeLevel::Warning);
    // Las salidas 5-6 existen en el dispositivo: sólo hay que abrirlas (el audio se reabre), no es «falta» ninguna.
    CHECK(notices.count("listen.unavailable") == 0);
    state = stateOf(e, notices);
    CHECK_FALSE(state.at("channels").at("ch1").at("solo").get<bool>());
    REQUIRE(waitFor(e, notices, [](const json& s) { return listenAvailable(s); })); // el dispositivo se reabre con 5-6
    CHECK(stateOf(e, notices).at("listen").at("outputs") == json::array({5, 6}));

    // Un solo nuevo suena por la escucha nueva; quitar la escucha lo devuelve a la PA y avisa otra vez.
    REQUIRE(callWith(e, ChannelSolo{ChannelId{2}, true}, notices).ok);
    notices.all.clear();
    REQUIRE(callWith(e, ListenClear{}, notices).ok);
    REQUIRE(waitFor(e, notices, [](const json& s) { return s.at("solo").at("active").empty(); }));
    settle(e, notices, 500ms);
    CHECK(notices.count("solo.cleared") == 1);
    REQUIRE(notices.find("solo.cleared") != nullptr);
    CHECK(notices.find("solo.cleared")->reason == "listenOutputsChanged"); // WS-257: quitar la escucha
    CHECK(stateOf(e, notices).at("solo").at("routing") == "inPlace");

    // Sin escucha, el solo es el de siempre (en la PA) y cambiar el nivel de una escucha ya no existe.
    REQUIRE(callWith(e, ChannelSolo{ChannelId{2}, true}, notices).ok);
    state = stateOf(e, notices);
    CHECK(state.at("solo").at("active") == json::array({"ch2"}));
    CHECK(state.at("solo").at("routing") == "inPlace");
}

TEST_CASE("ws252b engine: only the level or the point changing does not clear the solos",
          "[ws252b][engine][listen][audio]")
{
    SessionModel session = twoChannels();
    session.listen.outputs = {3, 4};
    AudioEngineRig rig(session);
    auto& e = *rig.engine;
    Notices notices;
    REQUIRE(waitFor(e, notices, [](const json& s) { return listenAvailable(s); }));
    REQUIRE(callWith(e, ChannelSolo{ChannelId{1}, true}, notices).ok);
    ListenSet adjust;
    adjust.point = "afl";
    adjust.gainDb = -30.0f;
    REQUIRE(callWith(e, adjust, notices).ok);
    settle(e, notices, 600ms);
    const auto state = stateOf(e, notices);
    CHECK(state.at("solo").at("active") == json::array({"ch1"}));
    CHECK(state.at("listen").at("point") == "afl");
    CHECK(state.at("listen").at("levelDb") == -30.0);
    CHECK(notices.count("solo.cleared") == 0);
}

TEST_CASE("ws252b engine: a device without the listen outputs leaves it unavailable with a notice (CA-b3)",
          "[ws252b][engine][listen][audio][device]")
{
    SessionModel session = twoChannels();
    session.listen.outputs = {3, 4};
    AudioEngineRig rig(session, /*secondOutputs=*/2); // el dispositivo B sólo tiene 2 salidas
    auto& e = *rig.engine;
    Notices notices;
    REQUIRE(waitFor(e, notices, [](const json& s) { return listenAvailable(s); }));
    REQUIRE(callWith(e, ChannelSolo{ChannelId{1}, true}, notices).ok);
    notices.all.clear();

    AudioSetDevice change;
    change.setup = {std::string(audio_detail::kSimulatedBackend),
                    std::string(audio_detail::kSimulatedDevice),
                    std::string(audio_detail::kSimulatedDeviceB),
                    48000.0,
                    64,
                    {},
                    {}};
    const auto changed = callWith(e, change, notices);
    INFO(errorCodeOf(changed));
    REQUIRE(changed.ok);
    REQUIRE(waitFor(e, notices, [](const json& s) { return s.at("listen").at("reason") == "missingChannels"; }));
    settle(e, notices, 500ms);
    const auto state = stateOf(e, notices);
    CHECK_FALSE(state.at("listen").at("available").get<bool>());
    CHECK(state.at("listen").at("missing") == json::array({3, 4}));
    CHECK(state.at("listen").at("outputs") == json::array({3, 4})); // sigue designada: vuelve si el dispositivo vuelve
    CHECK(state.at("solo").at("active") == json::array());          // T4: los solos se quitan al cambiar de dispositivo
    CHECK(state.at("solo").at("routing") == "inPlace");
    CHECK(notices.count("solo.cleared") == 1);
    REQUIRE(notices.find("solo.cleared") != nullptr);
    CHECK(notices.find("solo.cleared")->reason == "deviceChanged"); // WS-257: otro dispositivo
    CHECK(notices.find("solo.cleared")->message ==
          "Se han quitado los solos: el dispositivo de audio cambió o dejó de estar disponible.");
    CHECK(notices.count("listen.unavailable") == 1);
    REQUIRE(notices.find("listen.unavailable") != nullptr);
    CHECK(notices.find("listen.unavailable")->reason == "missingChannels");
    CHECK(notices.find("listen.unavailable")->level == NoticeLevel::Warning);

    // WS-252 (condición 9 de la QA): el informe de diagnóstico conserva el `reason` de esos dos avisos
    const auto report = callWith(e, DiagnosticsReport{"json", true}, notices);
    REQUIRE(report.ok);
    std::map<std::string, std::string> reasons;
    std::string codes;
    const auto reportDoc = json::parse(json::parse(report.data).at("text").get<std::string>());
    for (const auto& entry : reportDoc.at("notices"))
    {
        codes += entry.at("code").get<std::string>() + (entry.contains("reason") ? "(reason) " : " ");
        if (entry.contains("reason"))
            reasons[entry.at("code").get<std::string>()] = entry.at("reason").get<std::string>();
    }
    INFO(codes);
    CHECK(reasons["solo.cleared"] == "deviceChanged");
    CHECK(reasons["listen.unavailable"] == "missingChannels");

    // Sin escucha disponible el solo es el de siempre (en la PA).
    REQUIRE(callWith(e, ChannelSolo{ChannelId{2}, true}, notices).ok);
    CHECK(stateOf(e, notices).at("solo").at("routing") == "inPlace");
}

TEST_CASE("ws252b engine: listen.clear with a solo on never raises the listen while it fades (QA condition 1)",
          "[ws252b][ws252b-cond][engine][listen][audio]")
{
    // Condición 1 de la QA de la b, de punta a punta: escucha 3-4 a -20 dB, solo de ch1 por la escucha, `listen.clear`.
    // La sesión vuelve al nivel de fábrica (-10 dB) y EngineImpl pasa a AudioHost un ListenConfig{}: el bus viejo
    // conserva su nivel mientras la toma se cierra, así que las salidas de escucha bajan sin subir en ninguna muestra,
    // llegan a 0 y ahí se quedan; la PA (ch1 y ch2) no cambia ni una muestra. Sin el arreglo de AudioHost, +10 dB en
    // los auriculares durante el cierre. (La duración de la rampa la mide el test de host: aquí el audio va a la
    // cadencia del reloj real y un commit puede adelantarse a ella.)
    SessionModel session = twoChannels();
    session.listen.outputs = {3, 4};
    session.listen.levelDb = -20.0f;
    ManualAudioEngineRig rig(session);
    auto& e = *rig.engine;
    Notices notices;
    bool available = false;
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    while (!available && std::chrono::steady_clock::now() < deadline)
    {
        rig.renderFor(20ms);
        available = listenAvailable(stateOf(e, notices));
    }
    REQUIRE(available);
    REQUIRE(callWith(e, ChannelSolo{ChannelId{1}, true}, notices).ok);
    rig.renderFor(200ms); // el commit de la toma se adopta y la toma se abre con su rampa de 10 ms
    REQUIRE(stateOf(e, notices).at("solo").at("routing") == "listen");

    auto& sim = rig.sim();
    sim.startCapture(48000); // 1 s por salida: de sobra para los ≈ 0,33 s que siguen
    rig.renderFor(30ms);
    notices.all.clear();
    REQUIRE(callWith(e, ListenClear{}, notices).ok);
    rig.renderFor(300ms);
    const auto main1 = sim.captured(1);
    const auto main2 = sim.captured(2);
    const auto listen3 = sim.captured(3);
    const auto listen4 = sim.captured(4);
    REQUIRE(listen3.size() > 2000);
    REQUIRE(listen4.size() == listen3.size());

    const float level = listen3.front(); // el nivel de la escucha antes de quitarla
    CHECK(level == Catch::Approx(0.25f * std::pow(10.0f, -20.0f / 20.0f)).margin(1e-6));
    for (const auto* listen : {&listen3, &listen4})
    {
        std::size_t rises = 0;
        float previous = level;
        std::size_t firstZero = listen->size();
        for (std::size_t i = 0; i < listen->size(); ++i)
        {
            rises += (*listen)[i] > previous ? 1u : 0u;
            previous = (*listen)[i];
            if (firstZero == listen->size() && (*listen)[i] == 0.0f)
                firstZero = i;
        }
        CHECK(rises == 0); // ni una muestra sube
        CHECK(*std::max_element(listen->begin(), listen->end()) <= level);
        REQUIRE(firstZero < listen->size());
        CHECK(std::all_of(listen->begin() + static_cast<std::ptrdiff_t>(firstZero), listen->end(),
                          [](float v) { return v == 0.0f; })); // llega a 0 y ahí se queda
    }
    CHECK(std::all_of(main1.begin(), main1.end(), [](float v) { return v == 0.25f; })); // la PA, intacta
    CHECK(std::all_of(main2.begin(), main2.end(), [](float v) { return v == 0.25f; })); // el solo no calla a ch2

    REQUIRE(waitFor(e, notices, [](const json& s) { return s.at("solo").at("active").empty(); }));
    CHECK(notices.count("solo.cleared") == 1);
    const auto state = stateOf(e, notices);
    CHECK_FALSE(state.at("listen").at("designated").get<bool>());
    CHECK(state.at("listen").at("levelDb") == -10.0); // la sesión vuelve al nivel de fábrica; los auriculares no
    CHECK(state.at("solo").at("routing") == "inPlace");
}
