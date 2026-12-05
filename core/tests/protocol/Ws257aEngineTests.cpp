// WS-257 (a): el motor real (EngineImpl) con los avisos que tienen sujeto: `session.pluginMissing` con su `nodeId`,
// `channel.chainOutGainRetired` con su `channelId` (también en el informe de diagnóstico) y `solo.cleared` con su causa
// (`listenOutputsChanged` / `deviceChanged`) y su texto. Dispositivo simulado en tiempo real, sin hardware ni ventanas.
// Nombres de TEST_CASE en ASCII.

#include "Ws025Support.h"
#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/engine/Engine.h"
#include "backlinedsp/session/SessionIo.h"
#include "plugins/ParamProjection.h"

#include "../engine/FaultyPluginFormat.h" // tras los anteriores: usa PluginModel y ParamProjection sin incluirlos

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <functional>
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

struct Notices
{
    std::vector<Notice> all;

    [[nodiscard]] std::vector<Notice> of(const std::string& code) const
    {
        std::vector<Notice> out;
        for (const auto& notice : all)
            if (notice.code == code)
                out.push_back(notice);
        return out;
    }
};

void collect(const std::vector<ServerMessage>& seen, Notices& notices)
{
    for (const auto& message : seen)
        if (const auto* notice = std::get_if<Notice>(&message))
            notices.all.push_back(*notice);
}

Result callWith(TestEngine& e, const Command& command, Notices& notices)
{
    std::vector<ServerMessage> seen;
    const auto result = e.call(command, &seen);
    collect(seen, notices);
    return result;
}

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

ListenSet listenSet(std::vector<int> out)
{
    ListenSet set;
    set.out = std::move(out);
    return set;
}

/// Motor real con el dispositivo simulado (8 salidas) y un segundo dispositivo de salida con `secondOutputs`.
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
} // namespace

TEST_CASE("ws257a engine: session.pluginMissing carries the nodeId of the missing plugin", "[ws257a][engine]")
{
    // Sin `scanner.start`: el catálogo del test (en la carpeta de datos del caso) sólo tiene el plugin de prueba, así
    // que los plugins de la sesión del fixture (pl1, pl2) no están y la carga de esa sesión los marca como faltantes.
    TestEngine e(routingSession(), {}, [](const std::filesystem::path& data) { writeFaultyCatalog(data); });
    const auto file = e.dataDir.path / "con-faltantes.backline";
    REQUIRE(saveSessionFile(file, routingSession(), false).ok);
    Notices notices;
    REQUIRE(callWith(e, SessionLoad{file.string()}, notices).ok);
    settle(e, notices, 300ms);
    const auto missing = notices.of("session.pluginMissing");
    REQUIRE(missing.size() == 2);
    std::vector<std::uint32_t> ids;
    for (const auto& notice : missing)
    {
        CHECK(notice.level == NoticeLevel::Warning);
        CHECK(notice.nodeId.isValid());
        CHECK_FALSE(notice.channelId.isValid());
        CHECK(notice.message.find("Falta ") == 0);
        ids.push_back(notice.nodeId.value);
    }
    for (const auto& notice : missing)
        WARN("aviso " << notice.code << " | nodeId=" << toString(notice.nodeId) << " | " << notice.message);
    std::sort(ids.begin(), ids.end());
    CHECK(ids == std::vector<std::uint32_t>{1, 2});
    // Un cliente antiguo que no lee el campo recibe el mismo aviso: el campo va en el JSON como `nodeId` opcional.
    CHECK(json::parse(serialize(ServerMessage{missing.front()}))
              .at("data")
              .at("nodeId")
              .get<std::string>()
              .rfind("pl", 0) == 0);
}

TEST_CASE("ws257a engine: channel.chainOutGainRetired carries channelId and the report keeps it", "[ws257a][engine]")
{
    TestEngine e(routingSession());
    Notices notices;
    ChannelSet set;
    set.channelId = ChannelId{1};
    set.retiredChainOutGainDb = true;
    REQUIRE(callWith(e, set, notices).ok);
    const auto retired = notices.of("channel.chainOutGainRetired");
    REQUIRE(retired.size() == 1);
    WARN("aviso " << retired.front().code << " | channelId=" << toString(retired.front().channelId) << " | "
                  << retired.front().message);
    CHECK(retired.front().channelId == ChannelId{1});
    CHECK_FALSE(retired.front().nodeId.isValid());
    CHECK(retired.front().message ==
          "Voz principal: la ganancia de salida de la cadena ya no existe; chainOutGainDb se ignora. Ajusta el fader "
          "si hace falta.");

    // CA-a6, del motor al informe: el JSON lleva el sujeto y el Markdown «(ch1)».
    const auto report = callWith(e, DiagnosticsReport{"json", true}, notices);
    REQUIRE(report.ok);
    const auto doc = json::parse(json::parse(report.data).at("text").get<std::string>());
    bool found = false;
    for (const auto& entry : doc.at("notices"))
        if (entry.at("code") == "channel.chainOutGainRetired")
        {
            found = true;
            CHECK(entry.at("channelId") == "ch1");
            CHECK_FALSE(entry.contains("nodeId"));
        }
    CHECK(found);
    const auto markdown = callWith(e, DiagnosticsReport{"markdown", true}, notices);
    REQUIRE(markdown.ok);
    CHECK(json::parse(markdown.data).at("text").get<std::string>().find("Ajusta el fader si hace falta. (ch1)") !=
          std::string::npos);
}

TEST_CASE("ws257a engine: solo cleared says the cause", "[ws257a][engine][listen][audio]")
{
    SessionModel session = twoChannels();
    session.listen.outputs = {3, 4};
    AudioEngineRig rig(session, /*secondOutputs=*/8); // el dispositivo B tiene las salidas de escucha
    auto& e = *rig.engine;
    Notices notices;
    REQUIRE(waitFor(e, notices, [](const json& s) { return listenAvailable(s); }));

    const auto expectOne = [&](const std::string& reason, const std::string& text)
    {
        settle(e, notices, 1200ms); // por si llegara un segundo aviso
        const auto cleared = notices.of("solo.cleared");
        REQUIRE(cleared.size() == 1); // un solo aviso por cambio
        WARN("aviso solo.cleared | reason=" << cleared.front().reason << " | " << cleared.front().message);
        CHECK(cleared.front().reason == reason);
        CHECK(cleared.front().message == text);
        CHECK(cleared.front().level == NoticeLevel::Warning);
        notices.all.clear();
    };
    const std::string kOutputsText = "Se han quitado los solos: la salida de escucha cambió o se quitó.";
    const std::string kDeviceText =
        "Se han quitado los solos: el dispositivo de audio cambió o dejó de estar disponible.";

    // listen.set a otras salidas.
    REQUIRE(callWith(e, ChannelSolo{ChannelId{1}, true}, notices).ok);
    notices.all.clear();
    REQUIRE(callWith(e, listenSet({5, 6}), notices).ok);
    REQUIRE(waitFor(e, notices, [](const json& s) { return s.at("solo").at("active").empty(); }));
    expectOne("listenOutputsChanged", kOutputsText);
    REQUIRE(waitFor(e, notices, [](const json& s) { return listenAvailable(s); }));

    // listen.clear.
    REQUIRE(callWith(e, ChannelSolo{ChannelId{2}, true}, notices).ok);
    notices.all.clear();
    REQUIRE(callWith(e, ListenClear{}, notices).ok);
    REQUIRE(waitFor(e, notices, [](const json& s) { return s.at("solo").at("active").empty(); }));
    expectOne("listenOutputsChanged", kOutputsText);

    // listen.set designando una escucha nueva con un solo en la PA.
    REQUIRE(callWith(e, ChannelSolo{ChannelId{1}, true}, notices).ok);
    notices.all.clear();
    REQUIRE(callWith(e, listenSet({3, 4}), notices).ok);
    REQUIRE(waitFor(e, notices, [](const json& s) { return s.at("solo").at("active").empty(); }));
    expectOne("listenOutputsChanged", kOutputsText);
    REQUIRE(waitFor(e, notices, [](const json& s) { return listenAvailable(s); }));

    // audio.setDevice al dispositivo B (que tiene las salidas): cambia el dispositivo, no las salidas.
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
    REQUIRE(callWith(e, change, notices).ok);
    REQUIRE(waitFor(e, notices, [](const json& s) { return s.at("solo").at("active").empty(); }));
    expectOne("deviceChanged", kDeviceText);
    REQUIRE(waitFor(e, notices, [](const json& s) { return listenAvailable(s); }));

    // Sólo el nivel o el punto: ningún aviso (y el solo sigue).
    REQUIRE(callWith(e, ChannelSolo{ChannelId{1}, true}, notices).ok);
    notices.all.clear();
    ListenSet adjust;
    adjust.point = "afl";
    adjust.gainDb = -30.0f;
    REQUIRE(callWith(e, adjust, notices).ok);
    settle(e, notices, 600ms);
    CHECK(notices.of("solo.cleared").empty());
    CHECK(stateOf(e, notices).at("solo").at("active") == json::array({"ch1"}));

    // session.load con solos puestos: no hay causa «sesión» (los solos se vacían sin aviso, como antes).
    const auto file = e.dataDir.path / "otra.backline";
    SessionModel other = twoChannels();
    other.listen.outputs = {3, 4};
    REQUIRE(saveSessionFile(file, other, false).ok);
    notices.all.clear();
    REQUIRE(callWith(e, SessionLoad{file.string()}, notices).ok);
    settle(e, notices, 800ms);
    CHECK(notices.of("solo.cleared").empty());
}

TEST_CASE("ws257a engine: solo cleared without a known cause is generic", "[ws257a][engine][listen][audio]")
{
    // Ronda 2: una sesión cargada con la escucha 3-4 solapada por ch3 (SessionIo no valida el solape). Con un solo en
    // la PA, quitar ch3 deja disponible la escucha: el destino cambia sin `listen.set` y sin cambio de dispositivo. La
    // causa no es ni «salidas» ni «dispositivo»: `reason` vacío y el texto genérico de WS-253.
    SessionModel session = twoChannels();
    session.listen.outputs = {3, 4};
    ChannelModel third = session.channels[1];
    third.id = ChannelId{3};
    third.name = "Solapa";
    third.out = {3};
    session.channels.push_back(third);
    session.nextId.ch = 4;
    AudioEngineRig rig(session);
    auto& e = *rig.engine;
    Notices notices;
    REQUIRE(waitFor(e, notices, [](const json& s) { return s.at("listen").at("reason") == "overlap"; }));
    REQUIRE(callWith(e, ChannelSolo{ChannelId{1}, true}, notices).ok);
    notices.all.clear();
    REQUIRE(callWith(e, ChannelRemove{ChannelId{3}}, notices).ok);
    REQUIRE(waitFor(e, notices, [](const json& s) { return s.at("solo").at("active").empty(); }));
    settle(e, notices, 1200ms);
    const auto cleared = notices.of("solo.cleared");
    REQUIRE(cleared.size() == 1);
    WARN("aviso solo.cleared | reason='" << cleared.front().reason << "' | " << cleared.front().message);
    CHECK(cleared.front().reason.empty());
    CHECK(cleared.front().message ==
          "Se han quitado los solos: ha cambiado por dónde suenan (la salida de escucha o el dispositivo).");
    CHECK_FALSE(json::parse(serialize(ServerMessage{cleared.front()})).at("data").contains("reason"));
}

// =====================================================================================================================
// WS-271 (b): tests de lo que el motor ya hace (WS-271, parte b). Ningún cambio de producción. Prefijo `ws271
// `.
// =====================================================================================================================

namespace
{
/// Los avisos de caducidad de una escucha que recibió el cliente, por texto exacto. Espera hasta `count` o `timeout`.
bool collectNotices(TestEngine& e, Notices& notices, std::size_t count, std::chrono::milliseconds timeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline)
    {
        const auto message = e.client.receive(100ms);
        if (!message)
            continue;
        if (const auto* notice = std::get_if<Notice>(&*message))
            notices.all.push_back(*notice);
        if (notices.all.size() >= count)
            return true;
    }
    return notices.all.size() >= count;
}

/// Un aviso por código y sujeto exactos: `nodeId` o `channelId` (el otro, sin asignar).
const Notice* findBySubject(const Notices& notices, const std::string& code, PluginId node, ChannelId channel)
{
    for (const auto& notice : notices.all)
        if (notice.code == code && notice.nodeId == node && notice.channelId == channel)
            return &notice;
    return nullptr;
}
} // namespace

TEST_CASE("ws271 listen expiry notices carry their subject", "[ws271][engine][listen]")
{
    // T-b6 (punto 16). `plugin.listenExpired` y `channel.listenExpired` llevan `nodeId` / `channelId` (sólo uno de los
    // dos) y su texto nombra al plugin o al canal con las reglas de reserva de EngineImpl, nunca con `plN`/`chN`: del
    // plugin, la etiqueta, el nombre del catálogo o el uid (más el canal en cuya cadena está); del canal, su nombre o
    // «Canal N». Las cinco retenciones se toman a la vez y caducan juntas a los 2 s (sin renovarlas).
    SessionModel session = routingSession();
    for (auto& plugin : session.plugins)
        if (plugin.id == PluginId{2})
            plugin.label.clear(); // pl2: sin etiqueta, el nombre del catálogo («TDR Nova»)
    PluginModel third;
    third.id = PluginId{3};
    third.ref.format = PluginFormatId::Vst3;
    third.ref.uid = "ws271.uid-only"; // pl3: sin etiqueta ni nombre, el uid
    session.plugins.push_back(third);
    REQUIRE(session.channels.size() >= 2);
    session.channels[1].name.clear(); // ch2: sin nombre, «Canal 2»
    session.channels[1].chain = {PluginId{3}};
    session.nextId.pl = 4;
    TestEngine e(session);

    for (const std::uint32_t id : {1u, 2u, 3u})
        REQUIRE(e.call(PluginListenBypass{PluginId{id}, true}).ok);
    for (const std::uint32_t id : {1u, 2u})
        REQUIRE(e.call(ChannelListenInput{ChannelId{id}, true}).ok);
    Notices notices;
    REQUIRE(collectNotices(e, notices, 5, 4500ms));

    const std::string tail = " se soltó: el cliente dejó de confirmar la pulsación";
    const std::string plugin = "«Escuchar sin plugin» de ";
    const std::string input = "«Escuchar entrada» de ";
    const std::vector<std::pair<std::uint32_t, std::string>> plugins = {
        {1, plugin + "EQ voz (Voz principal)" + tail},
        {2, plugin + "TDR Nova (Voz principal)" + tail},
        {3, plugin + "ws271.uid-only (Canal 2)" + tail}};
    for (const auto& [id, text] : plugins)
    {
        const Notice* notice = findBySubject(notices, "plugin.listenExpired", PluginId{id}, ChannelId{});
        INFO("pl" << id);
        REQUIRE(notice != nullptr);
        CHECK(notice->level == NoticeLevel::Warning);
        CHECK(notice->message == text);
        WARN("aviso " << notice->code << " | nodeId=" << toString(notice->nodeId) << " | " << notice->message);
    }
    const std::vector<std::pair<std::uint32_t, std::string>> channels = {{1, input + "Voz principal" + tail},
                                                                         {2, input + "Canal 2" + tail}};
    for (const auto& [id, text] : channels)
    {
        const Notice* notice = findBySubject(notices, "channel.listenExpired", PluginId{}, ChannelId{id});
        INFO("ch" << id);
        REQUIRE(notice != nullptr);
        CHECK(notice->level == NoticeLevel::Warning);
        CHECK(notice->message == text);
        WARN("aviso " << notice->code << " | channelId=" << toString(notice->channelId) << " | " << notice->message);
    }
    for (const auto& notice : notices.all)
        CHECK(notice.message.find("pl3") == std::string::npos);
    CHECK(notices.all.size() == 5);
}

TEST_CASE("ws271 report after a rejected channel keeps the detail and the subject", "[ws271][engine][audio]")
{
    // T-b7 (punto 19). Un canal que el motor de audio rechaza (aquí, con tres entradas: el compilador no lo monta)
    // avisa `audio.channelRejected` con `channelId` y el texto corto; el motivo y el detalle técnico (con ids) NO se
    // difunden y quedan en el informe de diagnóstico, con el sujeto, en JSON y en Markdown.
    AudioEngineRig rig(twoChannels());
    auto& e = *rig.engine;
    Notices notices;
    settle(e, notices, 300ms);
    notices.all.clear();

    SessionModel bad = twoChannels();
    bad.channels[1].name = "Voz";
    bad.channels[1].in = {1, 2, 2}; // tres entradas: no compila
    const auto file = e.dataDir.path / "rechazado.backline";
    REQUIRE(saveSessionFile(file, bad, false).ok);
    REQUIRE(callWith(e, SessionLoad{file.string()}, notices).ok);
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    while (notices.of("audio.channelRejected").empty() && std::chrono::steady_clock::now() < deadline)
    {
        stateOf(e, notices);
        std::this_thread::sleep_for(25ms);
    }
    settle(e, notices, 300ms);
    const auto rejected = notices.of("audio.channelRejected");
    REQUIRE(rejected.size() == 1);
    CHECK(rejected.front().channelId == ChannelId{2});
    CHECK_FALSE(rejected.front().nodeId.isValid());
    CHECK(rejected.front().level == NoticeLevel::Error);
    CHECK(rejected.front().message == "Voz no suena: no se pudo montar en el motor.");
    CHECK(notices.of("audio.channelRejectedDetail").empty()); // no se difunde
    WARN("aviso " << rejected.front().code << " | channelId=" << toString(rejected.front().channelId) << " | "
                  << rejected.front().message);

    // El informe de diagnóstico (JSON): el aviso y el detalle, los dos con `channelId`; el detalle lleva ids y motivo.
    const auto report = callWith(e, DiagnosticsReport{"json", true}, notices);
    REQUIRE(report.ok);
    const auto doc = json::parse(json::parse(report.data).at("text").get<std::string>());
    bool sawRejected = false;
    bool sawDetail = false;
    std::string detailText;
    for (const auto& entry : doc.at("notices"))
    {
        if (entry.at("code") == "audio.channelRejected")
        {
            sawRejected = true;
            CHECK(entry.at("channelId") == "ch2");
        }
        if (entry.at("code") == "audio.channelRejectedDetail")
        {
            sawDetail = true;
            CHECK(entry.at("channelId") == "ch2");
            detailText = entry.at("message").get<std::string>();
        }
    }
    CHECK(sawRejected);
    REQUIRE(sawDetail);
    CHECK(detailText.find("ch2") != std::string::npos);
    CHECK(detailText.find("El audio rechazó el cambio") != std::string::npos);
    WARN("informe (JSON): audio.channelRejectedDetail | channelId=ch2 | " << detailText);

    // Markdown: el mismo detalle con el sujeto «(ch2)» al final de la línea.
    const auto markdown = callWith(e, DiagnosticsReport{"markdown", true}, notices);
    REQUIRE(markdown.ok);
    const auto text = json::parse(markdown.data).at("text").get<std::string>();
    CHECK(text.find("El audio rechazó el cambio") != std::string::npos);
    CHECK(text.find("(ch2)") != std::string::npos);
    CHECK(notices.of("audio.channelRejectedDetail").empty()); // tampoco al pedir el informe
}

TEST_CASE("ws271 solo cleared is generic when a channel stops overlapping the listen by changing its outputs",
          "[ws271][engine][listen][audio]")
{
    // T-b8 (punto 23). Como `ws257a engine: solo cleared without a known cause is generic`, pero el solape se quita
    // cambiando las salidas del canal (`channel.set {out}`) en vez de quitándolo: la escucha pasa a estar disponible
    // sin `listen.set` y sin cambio de dispositivo, así que la causa no es «salidas» ni «dispositivo»: `reason` vacío y
    // el texto genérico. Un solo aviso.
    SessionModel session = twoChannels();
    session.listen.outputs = {3, 4};
    ChannelModel third = session.channels[1];
    third.id = ChannelId{3};
    third.name = "Solapa";
    third.out = {3};
    session.channels.push_back(third);
    session.nextId.ch = 4;
    AudioEngineRig rig(session);
    auto& e = *rig.engine;
    Notices notices;
    REQUIRE(waitFor(e, notices, [](const json& s) { return s.at("listen").at("reason") == "overlap"; }));
    REQUIRE(callWith(e, ChannelSolo{ChannelId{1}, true}, notices).ok);
    notices.all.clear();
    ChannelSet move;
    move.channelId = ChannelId{3};
    move.out = std::vector<int>{7};
    REQUIRE(callWith(e, move, notices).ok);
    REQUIRE(waitFor(e, notices, [](const json& s) { return s.at("solo").at("active").empty(); }));
    settle(e, notices, 1200ms);
    const auto cleared = notices.of("solo.cleared");
    REQUIRE(cleared.size() == 1);
    WARN("aviso solo.cleared | reason='" << cleared.front().reason << "' | " << cleared.front().message);
    CHECK(cleared.front().reason.empty());
    CHECK(cleared.front().message ==
          "Se han quitado los solos: ha cambiado por dónde suenan (la salida de escucha o el dispositivo).");
    CHECK_FALSE(json::parse(serialize(ServerMessage{cleared.front()})).at("data").contains("reason"));
    CHECK(listenAvailable(stateOf(e, notices)));
}

namespace
{
/// Motor real con el simulado que el test puede hacer fallar al abrir (`failNextOpens`).
struct FailingOpenRig
{
    explicit FailingOpenRig(SessionModel session)
        : engine(std::make_unique<TestEngine>(
              std::move(session),
              [this](EngineOptions& options)
              {
                  options.audio = EngineAudioMode::Device;
                  options.audioEngineFactory = [this]
                  {
                      audio_detail::SimulatedAudioOptions simulated;
                      auto simulator = std::make_unique<audio_detail::SimulatedAudioEngine>(simulated);
                      sim = simulator.get();
                      return std::unique_ptr<AudioEngine>(std::move(simulator));
                  };
                  options.pluginFormats = [] { return std::vector<std::unique_ptr<PluginFormat>>{}; };
              }))
    {
    }

    audio_detail::ScopedJuceRuntime juce; // primero: el último en destruirse
    audio_detail::SimulatedAudioEngine* sim = nullptr;
    std::unique_ptr<TestEngine> engine;
};
} // namespace

TEST_CASE("ws271 solo cleared says deviceChanged when the device cannot be opened", "[ws271][engine][listen][audio]")
{
    // T-b9 (punto 24). Reabrir el MISMO dispositivo (otro bloque) no cambia el dispositivo con el que se juzga la
    // escucha mientras dura, pero si la apertura falla y no se puede volver al anterior, el dispositivo pasa a `Failed`
    // (ninguno): el destino de los solos cambia por el dispositivo, no por las salidas, y el aviso dice
    // `deviceChanged`.
    SessionModel session = twoChannels();
    session.listen.outputs = {3, 4};
    FailingOpenRig rig(session);
    auto& e = *rig.engine;
    REQUIRE(rig.sim != nullptr);
    Notices notices;
    REQUIRE(waitFor(e, notices, [](const json& s) { return listenAvailable(s); }));
    REQUIRE(callWith(e, ChannelSolo{ChannelId{1}, true}, notices).ok);
    notices.all.clear();

    rig.sim->failNextOpens("ws271 el driver no abre"); // la apertura y la vuelta al anterior fallan
    AudioSetDevice change;
    change.setup = {std::string(audio_detail::kSimulatedBackend),
                    std::string(audio_detail::kSimulatedDevice),
                    std::string(audio_detail::kSimulatedDevice),
                    48000.0,
                    128, // otro bloque: se reabre el mismo dispositivo
                    {},
                    {}};
    const auto answer = callWith(e, change, notices);
    CHECK_FALSE(answer.ok);
    REQUIRE(waitFor(e, notices, [](const json& s) { return s.at("solo").at("active").empty(); }));
    settle(e, notices, 1200ms);
    const auto cleared = notices.of("solo.cleared");
    REQUIRE(cleared.size() == 1);
    WARN("aviso solo.cleared | reason=" << cleared.front().reason << " | " << cleared.front().message);
    CHECK(cleared.front().reason == "deviceChanged");
    CHECK(cleared.front().message ==
          "Se han quitado los solos: el dispositivo de audio cambió o dejó de estar disponible.");
    CHECK(notices.of("audio.deviceFailed").size() == 1);
    CHECK_FALSE(listenAvailable(stateOf(e, notices)));
    rig.sim->failNextOpens({}); // el motor no se queda atascado
}
