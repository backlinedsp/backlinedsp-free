// WS-257 (a): los avisos de fallo de un plugin o de un canal dicen de quién hablan (`nodeId` / `channelId`) y su texto
// nombra al plugin o al canal, nunca con `plN`/`chN`/`ndN`. AudioHost directo (hilo del test = main, sin motor ni
// ventanas): el plugin de prueba con fallos programables (FaultyPluginFormat.h) y el banco de WS-056 (HostRig).
// Nombres de TEST_CASE en ASCII; sin plugins, ventanas ni dispositivos reales.

#include "Ws056Support.h"
#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "engine/AudioHost.h"
#include "plugins/ParamProjection.h"

#include "FaultyPluginFormat.h" // tras los anteriores: usa PluginModel y ParamProjection sin incluirlos

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <regex>
#include <string>
#include <thread>
#include <vector>

using namespace backlinedsp;

namespace
{
using Clock = std::chrono::steady_clock;

/// Cada texto recogido de un aviso de plugin o canal: ni `plN`, ni `chN`, ni `ndN`.
bool hasInternalId(const std::string& text)
{
    static const std::regex ids(R"(\b(pl|ch|nd)[0-9]+\b)");
    return std::regex_search(text, ids);
}

/// Sesión con ch1 (pl1: el plugin de prueba, etiqueta «Faulty») y ch2 (sin plugins).
SessionModel faultyHostSession()
{
    SessionModel session;
    session.id = "ws257a";
    session.name = "WS-257 a";
    session.audio.sampleRate = 48000.0;
    session.audio.bufferSize = 64;
    session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
    session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
    for (std::uint32_t id = 1; id <= 2; ++id)
    {
        ChannelModel channel;
        channel.id = ChannelId{id};
        channel.name = "Canal " + std::to_string(id);
        channel.color = "#E0A030";
        channel.in = {static_cast<int>(id)};
        channel.out = {static_cast<int>(id)};
        session.channels.push_back(channel);
    }
    session.channels.front().chain = {PluginId{1}};
    session.plugins.push_back(testing::faultyPluginModel(1));
    session.nextId = {3, 2, 1, 1};
    return session;
}

/// AudioHost con el plugin de prueba (plan `plan`) y un dispositivo simulado en modo manual. Recoge avisos y líneas del
/// informe de cada pump(). @thread main
struct FaultyHost
{
    explicit FaultyHost(SessionModel sessionIn, std::shared_ptr<testing::FaultPlan> planIn,
                        bool catalogHasPlugin = true, bool openDevice = true)
        : plan(std::move(planIn)), catalog(plan), session(std::move(sessionIn))
    {
        if (catalogHasPlugin)
            catalog.entries = {testing::faultyDescription()};
        else
        {
            auto other = testing::faultyDescription();
            other.ref.uid = "ws257a.other"; // el catálogo no está vacío: se sabe que el plugin de la sesión falta
            other.ref.name = "Otro";
            catalog.entries = {other};
        }
        AudioHostOptions options;
        options.openDevice = openDevice;
        options.foregroundGuardian = false;
        options.engineFactory = []
        {
            audio_detail::SimulatedAudioOptions simulated;
            simulated.inputs = 2;
            simulated.outputs = 2;
            simulated.realtime = false;
            return std::make_unique<audio_detail::SimulatedAudioEngine>(simulated);
        };
        options.formatsFactory = [shared = plan]
        {
            std::vector<std::unique_ptr<PluginFormat>> formats;
            formats.push_back(std::make_unique<testing::FaultyFormat>(shared));
            return formats;
        };
        host = std::make_unique<AudioHost>(std::move(options), catalog);
        host->begin(session);
    }

    ~FaultyHost()
    {
        host.reset(); // instancias antes que el runtime de JUCE
    }

    void pump()
    {
        auto result = host->pump(session, soloed);
        for (auto& notice : result.notices)
            notices.push_back(std::move(notice));
        for (auto& line : result.log)
            log.push_back(std::move(line));
    }

    bool pumpUntil(const std::function<bool()>& done, std::chrono::milliseconds timeout = std::chrono::seconds(10))
    {
        const auto deadline = Clock::now() + timeout;
        while (true)
        {
            pump();
            if (done())
                return true;
            if (Clock::now() >= deadline)
                return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    [[nodiscard]] std::vector<Notice> noticesOf(const std::string& code) const
    {
        std::vector<Notice> out;
        for (const auto& notice : notices)
            if (notice.code == code)
                out.push_back(notice);
        return out;
    }

    audio_detail::ScopedJuceRuntime juce; ///< primero: el hilo del test es el de mensajes de JUCE
    std::shared_ptr<testing::FaultPlan> plan;
    testing::FaultyCatalog catalog;
    SessionModel session;
    std::vector<ChannelId> soloed;
    std::vector<Notice> notices;
    std::vector<Notice> log;
    std::unique_ptr<AudioHost> host;
};
} // namespace

TEST_CASE("ws257a engine: plugin notices carry nodeId", "[ws257a][audio]")
{
    SECTION("plugin.loadFailed when the device opens (WS-268)")
    {
        auto plan = std::make_shared<testing::FaultPlan>();
        plan->prepareSkips = 1; // pasa adoptNew y falla al abrir el dispositivo
        plan->prepareRejects = true;
        FaultyHost e(faultyHostSession(), plan);
        REQUIRE(e.pumpUntil([&] { return !e.noticesOf("plugin.loadFailed").empty(); }));
        const auto sent = e.noticesOf("plugin.loadFailed");
        REQUIRE(sent.size() == 1);
        CHECK(sent.front().nodeId == PluginId{1});
        CHECK_FALSE(sent.front().channelId.isValid());
        CHECK(sent.front().level == NoticeLevel::Error);
        // CA-a4: el nombre del plugin, sin `plN` ni etiqueta con formato.
        CHECK(sent.front().message == "No se pudo cargar Faulty: no acepta 1 canal a 48000 Hz. Suena en seco.");
    }
    SECTION("plugin.loadFailed when a session loads a plugin that does not prepare")
    {
        auto plan = std::make_shared<testing::FaultPlan>();
        plan->prepareRejects = true;
        FaultyHost e(faultyHostSession(), plan);
        REQUIRE(e.pumpUntil([&] { return !e.noticesOf("plugin.loadFailed").empty(); }));
        const auto sent = e.noticesOf("plugin.loadFailed");
        CHECK(sent.front().nodeId == PluginId{1});
        CHECK(sent.front().message == "No se pudo cargar Faulty: no acepta 1 canal a 48000 Hz. Suena en seco.");
    }
    SECTION("plugin.loadFailed with an exception of the plugin and when creating it throws")
    {
        auto plan = std::make_shared<testing::FaultPlan>();
        plan->prepare = 1;
        FaultyHost e(faultyHostSession(), plan);
        REQUIRE(e.pumpUntil([&] { return !e.noticesOf("plugin.loadFailed").empty(); }));
        const auto sent = e.noticesOf("plugin.loadFailed");
        CHECK(sent.front().nodeId == PluginId{1});
        CHECK(sent.front().message ==
              "No se pudo cargar Faulty: no acepta 1 canal a 48000 Hz (excepción del plugin: ws264 prepare). "
              "Suena en seco.");

        auto creating = std::make_shared<testing::FaultPlan>();
        creating->instantiate = 1;
        FaultyHost c(faultyHostSession(), creating);
        REQUIRE(c.pumpUntil([&] { return !c.noticesOf("plugin.loadFailed").empty(); }));
        const auto created = c.noticesOf("plugin.loadFailed");
        CHECK(created.front().nodeId == PluginId{1});
        CHECK(created.front().message ==
              "No se pudo cargar Faulty: el plugin lanzó una excepción al crearse: ws264 instantiate. Suena en seco.");
    }
    SECTION("plugin.notInCatalog")
    {
        auto plan = std::make_shared<testing::FaultPlan>();
        FaultyHost e(faultyHostSession(), plan, /*catalogHasPlugin=*/false, /*openDevice=*/false);
        REQUIRE(e.pumpUntil([&] { return !e.noticesOf("plugin.notInCatalog").empty(); }));
        const auto sent = e.noticesOf("plugin.notInCatalog");
        REQUIRE(sent.size() == 1);
        CHECK(sent.front().nodeId == PluginId{1});
        CHECK(sent.front().message ==
              "Faulty no está en el catálogo de plugins de esta máquina. Suena en seco. Escanea los plugins o "
              "sustitúyelo.");
    }
    SECTION("plugin.stateRejected, with and without an exception of the plugin")
    {
        auto plan = std::make_shared<testing::FaultPlan>();
        auto session = faultyHostSession();
        PluginState blob;
        blob.codec = "ws264";
        for (const char c : std::string("0.600000"))
            blob.data.push_back(static_cast<std::byte>(c));
        session.plugins.front().state = blob;
        plan->setState = 1;
        FaultyHost e(session, plan, true, false);
        REQUIRE(e.pumpUntil([&] { return !e.noticesOf("plugin.stateRejected").empty(); }));
        const auto sent = e.noticesOf("plugin.stateRejected");
        REQUIRE(sent.size() == 1);
        CHECK(sent.front().nodeId == PluginId{1});
        CHECK(sent.front().message ==
              "Faulty rechazó su estado guardado: arranca con sus valores por defecto (excepción del plugin: ws264 "
              "setState).");

        auto foreign = faultyHostSession();
        PluginState other;
        other.codec = "otro-codec"; // el plugin no lo reconoce: setState devuelve false sin lanzar
        foreign.plugins.front().state = other;
        FaultyHost f(foreign, std::make_shared<testing::FaultPlan>(), true, false);
        REQUIRE(f.pumpUntil([&] { return !f.noticesOf("plugin.stateRejected").empty(); }));
        CHECK(f.noticesOf("plugin.stateRejected").front().message ==
              "Faulty rechazó su estado guardado: arranca con sus valores por defecto.");
        CHECK(f.noticesOf("plugin.stateRejected").front().nodeId == PluginId{1});
    }
    SECTION("plugin.exception")
    {
        auto plan = std::make_shared<testing::FaultPlan>();
        plan->valueToText = 1; // el texto de un valor lanza al proyectar los parámetros de la instancia nueva
        FaultyHost e(faultyHostSession(), plan, true, false);
        REQUIRE(e.pumpUntil([&] { return !e.noticesOf("plugin.exception").empty(); }));
        const auto sent = e.noticesOf("plugin.exception");
        CHECK(sent.front().nodeId == PluginId{1});
        CHECK_FALSE(sent.front().channelId.isValid());
        CHECK_FALSE(hasInternalId(sent.front().message));
    }
    SECTION("no text of a plugin notice names plN, chN or ndN")
    {
        auto plan = std::make_shared<testing::FaultPlan>();
        plan->prepareSkips = 1;
        plan->prepareRejects = true;
        FaultyHost e(faultyHostSession(), plan);
        REQUIRE(e.pumpUntil([&] { return !e.noticesOf("plugin.loadFailed").empty(); }));
        for (const auto& notice : e.notices)
            CHECK_FALSE(hasInternalId(notice.message));
    }
}

TEST_CASE("ws257a engine: plugin.nonFinite and plugin.latencyDiffers name the plugin", "[ws257a][audio]")
{
    using namespace backlinedsp::ws056;
    RigOptions options;
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}, {1})};
    rig.session.plugins = {pluginModel(1, fakeRef(kFakeNaN))};
    rig.session.nextId = {2, 2, 1, 1};
    REQUIRE(rig.start());
    rig.render(20);
    rig.tick();
    rig.tick();
    const auto it = std::find_if(rig.notices.begin(), rig.notices.end(),
                                 [](const Notice& n) { return n.code == "plugin.nonFinite"; });
    REQUIRE(it != rig.notices.end());
    CHECK(it->nodeId == PluginId{1});
    CHECK_FALSE(it->channelId.isValid());
    CHECK(it->message == "Fake ws.fake.nan entrega muestras NaN o infinitas: el motor las silencia.");
    CHECK_FALSE(hasInternalId(it->message));
}

TEST_CASE("ws257a engine: channel notices carry channelId", "[ws257a][audio]")
{
    using namespace backlinedsp::ws056;
    HostRig rig;
    rig.session.channels = {channel(1, {1}, {1}), channel(2, {1, 2, 2}, {2})}; // ch2 con tres entradas: no compila
    rig.session.channels[1].name = "Voz";
    rig.session.nextId.ch = 3;
    rig.create();
    rig.host->begin(rig.session);
    std::vector<Notice> log;
    // Los avisos de la reconciliación salen en los primeros pump(); las líneas del informe, en su AudioPumpResult.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!rig.running() && std::chrono::steady_clock::now() < deadline)
    {
        auto result = rig.pump();
        for (auto& line : result.log)
            log.push_back(std::move(line));
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    REQUIRE(rig.running());
    const auto rejected = std::find_if(rig.notices.begin(), rig.notices.end(),
                                       [](const Notice& n) { return n.code == "audio.channelRejected"; });
    REQUIRE(rejected != rig.notices.end());
    CHECK(rejected->channelId == ChannelId{2});
    CHECK_FALSE(rejected->nodeId.isValid());
    CHECK(rejected->level == NoticeLevel::Error);
    // CA-a4: el aviso lleva la plantilla de reserva con el nombre del canal, sin el motivo ni los ids.
    CHECK(rejected->message == "Voz no suena: no se pudo montar en el motor.");
    CHECK_FALSE(hasInternalId(rejected->message));
    // El motivo y el detalle técnico (con ids) no se difunden: sólo van al informe (`pendingLog` -> `result.log`).
    CHECK(std::none_of(rig.notices.begin(), rig.notices.end(),
                       [](const Notice& n) { return n.code == "audio.channelRejectedDetail"; }));
    const auto detail =
        std::find_if(log.begin(), log.end(), [](const Notice& n) { return n.code == "audio.channelRejectedDetail"; });
    REQUIRE(detail != log.end());
    WARN("informe " << detail->code << " | channelId=" << toString(detail->channelId) << " | " << detail->message
                    << " (no se difunde)");
    WARN("aviso " << rejected->code << " | channelId=" << toString(rejected->channelId) << " | " << rejected->message);
    CHECK(detail->channelId == ChannelId{2});
    CHECK(detail->message.find("ch2") != std::string::npos);
    CHECK(detail->message.find("El audio rechazó el cambio") != std::string::npos);
}

TEST_CASE("ws257a engine: texts name the plugin or the channel", "[ws257a][audio]")
{
    // CA-a4: los textos exactos de cada aviso (con el nombre del plugin o del canal) y ninguno con plN, chN o ndN.
    std::vector<std::string> texts;
    const auto keep = [&](const std::vector<Notice>& notices, const std::string& code, const std::string& expected)
    {
        const auto it = std::find_if(notices.begin(), notices.end(), [&](const Notice& n) { return n.code == code; });
        INFO(code);
        REQUIRE(it != notices.end());
        CHECK(it->message == expected);
        // La demostración de uso (08-funcionamiento): el aviso real con su sujeto y su texto.
        WARN("aviso " << it->code << " | nodeId=" << (it->nodeId.isValid() ? toString(it->nodeId) : "-")
                      << " channelId=" << (it->channelId.isValid() ? toString(it->channelId) : "-") << " | "
                      << it->message);
        texts.push_back(it->message);
    };
    {
        auto plan = std::make_shared<testing::FaultPlan>();
        plan->prepareSkips = 1;
        plan->prepareRejects = true;
        FaultyHost e(faultyHostSession(), plan);
        REQUIRE(e.pumpUntil([&] { return !e.noticesOf("plugin.loadFailed").empty(); }));
        keep(e.notices, "plugin.loadFailed", "No se pudo cargar Faulty: no acepta 1 canal a 48000 Hz. Suena en seco.");
    }
    {
        auto plan = std::make_shared<testing::FaultPlan>();
        plan->prepare = 1;
        FaultyHost e(faultyHostSession(), plan);
        REQUIRE(e.pumpUntil([&] { return !e.noticesOf("plugin.loadFailed").empty(); }));
        keep(e.notices, "plugin.loadFailed",
             "No se pudo cargar Faulty: no acepta 1 canal a 48000 Hz (excepción del plugin: ws264 prepare). Suena "
             "en seco.");
    }
    {
        auto plan = std::make_shared<testing::FaultPlan>();
        auto session = faultyHostSession();
        PluginState blob;
        blob.codec = "ws264";
        blob.data.push_back(static_cast<std::byte>('0'));
        session.plugins.front().state = blob;
        plan->setState = 1;
        FaultyHost e(session, plan, true, false);
        REQUIRE(e.pumpUntil([&] { return !e.noticesOf("plugin.stateRejected").empty(); }));
        keep(e.notices, "plugin.stateRejected",
             "Faulty rechazó su estado guardado: arranca con sus valores por defecto (excepción del plugin: ws264 "
             "setState).");
    }
    {
        FaultyHost e(faultyHostSession(), std::make_shared<testing::FaultPlan>(), false, false);
        REQUIRE(e.pumpUntil([&] { return !e.noticesOf("plugin.notInCatalog").empty(); }));
        keep(e.notices, "plugin.notInCatalog",
             "Faulty no está en el catálogo de plugins de esta máquina. Suena en seco. Escanea los plugins o "
             "sustitúyelo.");
    }
    {
        using namespace backlinedsp::ws056;
        HostRig rig;
        rig.session.channels = {channel(1, {1}, {1}, {1})};
        rig.session.plugins = {pluginModel(1, fakeRef(kFakeNaN))};
        rig.session.nextId = {2, 2, 1, 1};
        REQUIRE(rig.start());
        rig.render(20);
        rig.tick();
        rig.tick();
        keep(rig.notices, "plugin.nonFinite",
             "Fake ws.fake.nan entrega muestras NaN o infinitas: el motor las silencia.");
    }
    {
        using namespace backlinedsp::ws056;
        HostRig rig;
        rig.session.channels = {channel(1, {1}, {1}), channel(2, {1, 2, 2}, {2})};
        rig.session.nextId.ch = 3;
        REQUIRE(rig.start());
        keep(rig.notices, "audio.channelRejected", "Canal 2 no suena: no se pudo montar en el motor.");
    }
    REQUIRE(texts.size() == 6);
    for (const auto& text : texts)
    {
        INFO(text);
        CHECK_FALSE(hasInternalId(text));
    }
}

// =====================================================================================================================
// WS-271 (a1): los riesgos R2-R5 del motor que quedaron tras WS-268 (WS-271, apartado de riesgos). HostRig de
// WS-056: el simulado en modo manual, así que el test hace de driver y decide cuándo hay un bloque de audio. El plugin
// de prueba va en el formato LV2 (sustituye al FakeFormat del banco). Sin ventanas ni dispositivos reales.
// =====================================================================================================================

namespace
{
constexpr float kWs271Recall = 0.8f; ///< pl1/1 en sn1

ws056::RigOptions ws271RigOptions()
{
    ws056::RigOptions options;
    options.foregroundGuardian = false; // sin ganchos de primer plano: ningún test de esta parte abre ventanas
    return options;
}

/// HostRig con ch1 (1 -> 1) con pl1 («Faulty», el plugin de prueba) y ch2 (2 -> 2), a 48 kHz y bloque de 64. sn1: ch1
/// a -6 dB y pl1/1 a 0,8. sn2: sólo canales (ch1 y ch2 a 0 dB). @thread main
class Ws271Rig
{
public:
    explicit Ws271Rig(std::shared_ptr<testing::FaultPlan> planIn) : plan(std::move(planIn)), rig(ws271RigOptions())
    {
        rig.catalog.entries.push_back(testing::faultyDescription());
        auto owned = std::make_unique<testing::FaultyFormat>(plan);
        format = owned.get(); // vive lo que viva el AudioHost (lo posee su registro de formatos)
        rig.extraFormats.push_back(std::move(owned));
        auto& s = rig.session;
        s.audio.sampleRate = 48000.0;
        s.channels = {ws056::channel(1, {1}, {1}, {1}), ws056::channel(2, {2}, {2})};
        s.plugins = {testing::faultyPluginModel(1)};
        Snapshot withPlugin;
        withPlugin.id = SnapshotId{1};
        withPlugin.name = "Con plugin";
        withPlugin.channels = {{ChannelId{1}, -6.0f, false, {}}};
        withPlugin.plugins = {SnapshotPlugin{PluginId{1}, false, {{ParamId{1}, kWs271Recall}}, {}}};
        Snapshot channelsOnly;
        channelsOnly.id = SnapshotId{2};
        channelsOnly.name = "Solo canales";
        channelsOnly.channels = {{ChannelId{1}, 0.0f, false, {}}, {ChannelId{2}, 0.0f, false, {}}};
        s.snapshots = {withPlugin, channelsOnly};
        s.nextId = {3, 2, 3, 1};
    }

    bool start()
    {
        return rig.start();
    }

    /// `audio.setDevice` al simulado con otra tasa (bloque de 64) y pump hasta la respuesta: el open() va en el hilo
    /// de dispositivos (WS-060 b). En el pump que lo termina se prepara el grafo y se recogen sus cambios (WS-268), sin
    /// ningún bloque de audio (modo manual). true = abrió.
    bool reopenAt(double sampleRate)
    {
        auto answer = std::make_shared<std::optional<std::optional<ErrorInfo>>>();
        rig.host->requestDevice(AudioDeviceSetup{std::string(audio_detail::kSimulatedBackend),
                                                 std::string(audio_detail::kSimulatedDevice),
                                                 std::string(audio_detail::kSimulatedDevice),
                                                 sampleRate,
                                                 64,
                                                 {},
                                                 {}},
                                [answer](std::optional<ErrorInfo> error) { *answer = std::move(error); });
        return rig.pumpUntil([&] { return answer->has_value(); }) && !answer->value().has_value();
    }

    /// Lo que publica el motor de pl1 (estado `plugins.pl1` del protocolo).
    [[nodiscard]] AudioRuntime::Plugin published() const
    {
        for (const auto& plugin : rig.host->runtime().plugins)
            if (plugin.id == PluginId{1})
                return plugin;
        return {};
    }

    [[nodiscard]] std::vector<Notice> noticesOf(const std::string& code) const
    {
        std::vector<Notice> out;
        for (const auto& notice : rig.notices)
            if (notice.code == code)
                out.push_back(notice);
        return out;
    }

    /// Valor de pl1/1 en el modelo de la sesión.
    [[nodiscard]] float modelValue() const
    {
        return rig.session.plugins.front().params.front().value;
    }

    /// `blocks` bloques de audio y un pump (con el reloj de main 20 ms más adelante), `times` veces.
    void cycle(int times = 1, int blocks = 4)
    {
        for (int i = 0; i < times; ++i)
        {
            rig.render(blocks);
            rig.tick();
        }
    }

    std::shared_ptr<testing::FaultPlan> plan;
    ws056::HostRig rig;
    testing::FaultyFormat* format = nullptr;
};

void showNotice(const Notice& notice)
{
    WARN("aviso " << notice.code << " (" << (notice.level == NoticeLevel::Error ? "error" : "otro") << ") | nodeId="
                  << (notice.nodeId.isValid() ? toString(notice.nodeId) : "-") << " | " << notice.message);
}
} // namespace

TEST_CASE("ws271 resend survives a recall that supersedes it", "[ws271][audio]")
{
    // CA-a1-1 (R2): al recuperarse, los parámetros del modelo se reenvían en un RecallPlan (WS-268, D5). Si otro recall
    // llega antes de que el audio tome ese plan, el grafo lo sustituye: el reenvío se vuelve a encolar y sale en cuanto
    // no haya recall en vuelo, una sola vez (sin bucle).
    auto plan = std::make_shared<testing::FaultPlan>();
    Ws271Rig e(plan);
    REQUIRE(e.start());
    e.cycle();
    REQUIRE(e.published().status == InstanceStatus::Ready);

    // A 96 kHz el plugin no se deja preparar: suena en seco. sn1 cambia el modelo y el plugin no lo recibe.
    plan->rejectSampleRate = 96000.0;
    REQUIRE(e.reopenAt(96000.0));
    REQUIRE(e.published().status == InstanceStatus::LoadFailed);
    REQUIRE(e.rig.apply(SnapshotRecall{SnapshotId{1}}).ok());
    e.cycle(2);
    CHECK(e.modelValue() == kWs271Recall);
    CHECK(plan->processedValue.load() == -1.0f);

    // Vuelve a 48 kHz: se recupera y el reenvío queda entregado al grafo, sin ningún bloque de audio que lo tome.
    plan->rejectSampleRate = 0.0;
    REQUIRE(e.reopenAt(48000.0));
    REQUIRE(e.published().status == InstanceStatus::Ready);
    REQUIRE(e.rig.graphImpl().recallInFlight()); // el reenvío, pendiente
    // Sin ningún bloque entre medias, un recall que no nombra a pl1 sustituye el reenvío.
    REQUIRE(e.rig.apply(SnapshotRecall{SnapshotId{2}}).ok());

    for (int i = 0; i < 50 && plan->processedValue.load() != kWs271Recall; ++i)
        e.cycle();
    CHECK(plan->processedValue.load() == kWs271Recall);
    // Sin bucle: una vez aplicado, ningún recall más en 20 vueltas de audio y pump.
    const auto applied = e.rig.graphImpl().recallsApplied();
    e.cycle(20);
    CHECK(e.rig.graphImpl().recallsApplied() == applied);
    WARN("R2: valor que tiene el plugin tras recuperarse y un recall que sustituyó el reenvío = "
         << plan->processedValue.load() << " (modelo " << e.modelValue() << "); recalls aplicados " << applied << " -> "
         << e.rig.graphImpl().recallsApplied() << " en 20 vueltas más");
}

TEST_CASE("ws271 unprepared instance: published latency, editor and bypass", "[ws271][audio]")
{
    // CA-a1-2 (R3 y punto 4). Sin preparar (en seco, Sum de paso fuera de slotTable) la latencia publicada es 0, la que
    // usa el grafo; vuelve a la del plugin al recuperarse. D4: el editor y el bypass no cambian.
    auto plan = std::make_shared<testing::FaultPlan>();
    plan->latency = 64;
    Ws271Rig e(plan);
    REQUIRE(e.start());
    e.cycle();
    REQUIRE(e.published().status == InstanceStatus::Ready);
    CHECK(e.published().latencySamples == 64);

    plan->rejectSampleRate = 96000.0;
    REQUIRE(e.reopenAt(96000.0));
    REQUIRE(e.published().status == InstanceStatus::LoadFailed);
    CHECK(e.published().latencySamples == 0);
    WARN("R3: sin preparar a 96 kHz: instance=" << toString(e.published().status)
                                                << " latencySamples=" << e.published().latencySamples
                                                << " (el plugin declara " << plan->latency.load() << ")");

    // Editor: la instancia existe, así que editor.open llega al plugin. createEditorSurface lanza antes de crear nada
    // (ninguna ventana): el fallo de abrir el editor, no «sin editor».
    plan->editorPresent = true;
    plan->createEditor = 1;
    const auto opened = e.rig.host->editorCommand(EditorOpen{PluginId{1}, {}, {}}, e.rig.session);
    REQUIRE(opened.error.has_value());
    CHECK(opened.error->code == ErrorCode::PluginNoEditor);
    CHECK(opened.error->message == "No se pudo crear el editor de pl1");
    CHECK(plan->createEditor.load() == 0); // llegó a createEditorSurface
    plan->editorPresent = false;
    CHECK(e.rig.host->openEditors().empty());

    // Bypass: se acepta y el bloque nuevo lo hereda al recuperarse.
    REQUIRE(e.rig.apply(PluginBypass{PluginId{1}, true}).ok());
    e.cycle();

    plan->rejectSampleRate = 0.0;
    REQUIRE(e.reopenAt(48000.0));
    e.cycle();
    REQUIRE(e.published().status == InstanceStatus::Ready);
    CHECK(e.published().latencySamples == 64);
    CHECK(e.rig.session.plugins.front().bypass);
    const auto controls = e.rig.graphImpl().controls();
    const auto bypass = std::find_if(controls.plugins.begin(), controls.plugins.end(),
                                     [](const PluginControl& c) { return c.plugin == PluginId{1}; });
    REQUIRE(bypass != controls.plugins.end());
    CHECK(bypass->bypass);
    WARN("R3: recuperado a 48 kHz: instance=" << toString(e.published().status) << " latencySamples="
                                              << e.published().latencySamples << " bypass=" << bypass->bypass
                                              << " | editor.open sin preparar: " << opened.error->message);
}

TEST_CASE("ws271 async arrival whose prepare fails notifies plugin.loadFailed", "[ws271][audio]")
{
    // CA-a1-3 (R4 a): la instancia llega más tarde (AUv3) y su prepare() la rechaza: un aviso, como en la
    // reconciliación, y la instancia `layoutUnsupported`. No se repite en las reconciliaciones siguientes.
    auto plan = std::make_shared<testing::FaultPlan>();
    plan->asyncInstantiate = true;
    Ws271Rig e(plan);
    REQUIRE(e.start());
    REQUIRE(e.rig.host->instanceStatus(PluginId{1}) == InstanceStatus::Pending);
    plan->prepareRejects = true;
    REQUIRE(e.format->deliverArrivals() == 1u);
    e.cycle(3);

    const auto sent = e.noticesOf("plugin.loadFailed");
    REQUIRE(sent.size() == 1);
    showNotice(sent.front());
    CHECK(sent.front().level == NoticeLevel::Error);
    CHECK(sent.front().nodeId == PluginId{1});
    CHECK(sent.front().message == "No se pudo cargar Faulty: no acepta 1 canal a 48000 Hz. Suena en seco.");
    CHECK(e.rig.host->instanceStatus(PluginId{1}) == InstanceStatus::LayoutUnsupported);
    CHECK(e.published().status == InstanceStatus::LayoutUnsupported);

    e.rig.host->catalogChanged(); // otra reconciliación tolerante: «ya falló así»
    e.cycle(3);
    CHECK(e.noticesOf("plugin.loadFailed").size() == 1);
}

TEST_CASE("ws271 async arrival without instance drops the loader prefix", "[ws271][audio]")
{
    // CA-a1-3 (R4 b): sin instancia, el texto no lleva el prefijo `plugin.loadFailed: ` del cargador (como el camino
    // síncrono).
    auto plan = std::make_shared<testing::FaultPlan>();
    plan->asyncInstantiate = true;
    plan->asyncWithoutInstance = true;
    Ws271Rig e(plan);
    REQUIRE(e.start());
    REQUIRE(e.rig.host->instanceStatus(PluginId{1}) == InstanceStatus::Pending);
    REQUIRE(e.format->deliverArrivals() == 1u);
    e.cycle(3);

    const auto sent = e.noticesOf("plugin.loadFailed");
    REQUIRE(sent.size() == 1);
    showNotice(sent.front());
    CHECK(sent.front().level == NoticeLevel::Error);
    CHECK(sent.front().nodeId == PluginId{1});
    CHECK(sent.front().message == "No se pudo cargar Faulty: ws271 async. Suena en seco.");
    CHECK_FALSE(hasInternalId(sent.front().message));
    CHECK(e.rig.host->instanceStatus(PluginId{1}) == InstanceStatus::LoadFailed);
    CHECK(e.published().status == InstanceStatus::LoadFailed);
}

TEST_CASE("ws271 recreated instance that cannot be prepared notifies plugin.loadFailed", "[ws271][audio]")
{
    // CA-a1-4 (R5, D3): channel.set de mono a estéreo retira la instancia y crea otra; si la nueva no se deja preparar,
    // el aviso de la reconciliación tolerante (con `nodeId`) y la instancia `layoutUnsupported`. La orden sigue
    // contestando ok (la vieja ya se retiró) y el aviso no se repite en las reconciliaciones siguientes.
    auto plan = std::make_shared<testing::FaultPlan>();
    Ws271Rig e(plan);
    REQUIRE(e.start());
    e.cycle();
    REQUIRE(e.published().status == InstanceStatus::Ready);
    REQUIRE(e.noticesOf("plugin.loadFailed").empty());

    plan->prepareRejects = true;
    ChannelSet stereo;
    stereo.channelId = ChannelId{1};
    stereo.in = std::vector<int>{1, 2};
    const auto outcome = e.rig.apply(stereo);
    CHECK(outcome.ok());
    e.cycle(3);

    const auto sent = e.noticesOf("plugin.loadFailed");
    REQUIRE(sent.size() == 1);
    showNotice(sent.front());
    CHECK(sent.front().level == NoticeLevel::Error);
    CHECK(sent.front().nodeId == PluginId{1});
    CHECK(sent.front().message == "No se pudo cargar Faulty: no acepta 2 canales a 48000 Hz. Suena en seco.");
    CHECK(e.rig.host->instanceStatus(PluginId{1}) == InstanceStatus::LayoutUnsupported);
    CHECK(e.published().status == InstanceStatus::LayoutUnsupported);

    e.rig.host->catalogChanged(); // reconciliación tolerante
    e.cycle(3);
    ChannelSet gain; // y otra orden de estructura (estricta)
    gain.channelId = ChannelId{2};
    gain.gainDb = -3.0f;
    REQUIRE(e.rig.apply(gain).ok());
    e.cycle(3);
    CHECK(e.noticesOf("plugin.loadFailed").size() == 1);
}

// --- WS-271 (a2) ---------------------------------------------------------------------------------------------------

TEST_CASE("ws271 resend survives a stop before the audio takes it", "[ws271][audio]")
{
    // Hueco de R2 (hallazgo 1 de la QA de a1). El reenvío de WS-268 queda pendiente en el grafo y el dispositivo se
    // para antes de que el audio lo tome: releaseRender() no lo descarta. Un recall que llega con el audio parado se
    // aplica en el acto, en main; el reenvío, más antiguo, se aplica después, al arrancar. El plugin tiene que acabar
    // con el valor del modelo, sin bucle.
    constexpr float kOther = 0.3f; ///< pl1/1 en sn3
    auto plan = std::make_shared<testing::FaultPlan>();
    Ws271Rig e(plan);
    Snapshot other;
    other.id = SnapshotId{3};
    other.name = "Otro valor";
    other.plugins = {SnapshotPlugin{PluginId{1}, false, {{ParamId{1}, kOther}}, {}}};
    e.rig.session.snapshots.push_back(other);
    e.rig.session.nextId.sn = 4;
    REQUIRE(e.start());
    e.cycle();
    const auto pluginValue = [&]
    {
        PluginInstance* instance = e.rig.graphImpl().findPlugin(PluginId{1});
        return instance != nullptr ? instance->parameters().value(ParamIndex{0}) : -1.0f;
    };

    // Como en CA-a1-1: a 96 kHz sin preparar, sn1 cambia el modelo y no llega al plugin. De vuelta a 48 kHz se
    // recupera y el reenvío queda pendiente en el grafo.
    plan->rejectSampleRate = 96000.0;
    REQUIRE(e.reopenAt(96000.0));
    REQUIRE(e.rig.apply(SnapshotRecall{SnapshotId{1}}).ok());
    e.cycle(2);
    plan->rejectSampleRate = 0.0;
    REQUIRE(e.reopenAt(48000.0));
    REQUIRE(e.published().status == InstanceStatus::Ready);
    REQUIRE(e.rig.graphImpl().recallInFlight()); // el reenvío, pendiente

    // Otra apertura sin ningún bloque entre medias: dispatchOpen() suelta el grafo (detachEngine) y el reenvío sigue
    // pendiente con el audio parado.
    auto answer = std::make_shared<std::optional<std::optional<ErrorInfo>>>();
    e.rig.host->requestDevice(AudioDeviceSetup{std::string(audio_detail::kSimulatedBackend),
                                               std::string(audio_detail::kSimulatedDevice),
                                               std::string(audio_detail::kSimulatedDevice),
                                               48000.0,
                                               64,
                                               {},
                                               {}},
                              [answer](std::optional<ErrorInfo> error) { *answer = std::move(error); });
    REQUIRE(e.rig.pumpUntil([&] { return !e.rig.graphImpl().rendering(); }));
    REQUIRE(e.rig.graphImpl().recallInFlight());

    // Con el audio parado, sn3 se aplica en el acto: el plugin y el modelo, a 0,3.
    REQUIRE(e.rig.apply(SnapshotRecall{SnapshotId{3}}).ok());
    CHECK(e.modelValue() == kOther);
    CHECK(pluginValue() == kOther);

    // El dispositivo vuelve y el audio toma el reenvío antiguo (0,8). Al final, el plugin con el valor del modelo.
    REQUIRE(e.rig.pumpUntil([&] { return answer->has_value(); }));
    REQUIRE_FALSE(answer->value().has_value());
    REQUIRE(e.rig.graphImpl().rendering());
    e.cycle(10);
    CHECK(e.modelValue() == kOther);
    CHECK(pluginValue() == kOther);
    const auto applied = e.rig.graphImpl().recallsApplied();
    e.cycle(20);
    CHECK(e.rig.graphImpl().recallsApplied() == applied);
    CHECK(pluginValue() == kOther);
    WARN("R2 (parada): valor que tiene el plugin tras parar el dispositivo con el reenvío pendiente, un recall con el "
         "audio parado y volver a arrancar = "
         << pluginValue() << " (modelo " << e.modelValue() << "); recalls aplicados " << applied << " -> "
         << e.rig.graphImpl().recallsApplied() << " en 20 vueltas más");
}

TEST_CASE("ws271 prepare outside pump: release and prepare that throw are contained and notified on the next pump",
          "[ws271][audio]")
{
    // T-a2 (lo que se puede probar del camino de R1). El reintento de JuceAudioEngine tras perder el dispositivo suelta
    // y vuelve a preparar el grafo desde su temporizador, fuera de AudioHost::pump() (el simulado no pierde el
    // dispositivo). Aquí el test hace lo mismo entre dos pump(), sin bloque de audio en curso: un release() que lanza
    // (al soltar y al volver a preparar) y un prepare() que rechaza la tasa o lanza se quedan en el grafo, y el pump
    // siguiente avisa y publica el estado.
    auto plan = std::make_shared<testing::FaultPlan>();
    Ws271Rig e(plan);
    REQUIRE(e.start());
    e.cycle();
    REQUIRE(e.published().status == InstanceStatus::Ready);
    auto& graph = e.rig.graphImpl();

    plan->releaseThrows = 2;
    plan->rejectSampleRate = 96000.0;
    CHECK_NOTHROW(graph.releaseRender());
    CHECK_NOTHROW(graph.prepareToRender(RenderSpec{96000.0, 64, 2, 2}));
    CHECK(plan->releaseThrows.load() == 0);
    CHECK(e.noticesOf("plugin.loadFailed").empty()); // fuera de pump() nadie avisa todavía
    e.rig.tick();
    auto sent = e.noticesOf("plugin.loadFailed");
    REQUIRE(sent.size() == 1);
    showNotice(sent.front());
    CHECK(sent.front().nodeId == PluginId{1});
    CHECK(sent.front().message == "No se pudo cargar Faulty: no acepta 1 canal a 96000 Hz. Suena en seco.");
    CHECK(e.published().status == InstanceStatus::LoadFailed);
    CHECK(e.published().latencySamples == 0);

    // prepare() lanza con otra tasa: el mismo camino, con la excepción en el texto.
    plan->prepare = 1;
    CHECK_NOTHROW(graph.releaseRender());
    CHECK_NOTHROW(graph.prepareToRender(RenderSpec{44100.0, 64, 2, 2}));
    CHECK(plan->prepare.load() == 0);
    e.rig.tick();
    sent = e.noticesOf("plugin.loadFailed");
    REQUIRE(sent.size() == 2);
    showNotice(sent.back());
    CHECK(sent.back().message ==
          "No se pudo cargar Faulty: no acepta 1 canal a 44100 Hz (excepción del plugin: ws264 prepare). Suena en "
          "seco.");

    // De vuelta al formato del dispositivo: se recupera en el pump siguiente, sin aviso, y el audio sigue.
    plan->rejectSampleRate = 0.0;
    CHECK_NOTHROW(graph.releaseRender());
    CHECK_NOTHROW(graph.prepareToRender(RenderSpec{48000.0, 64, 2, 2}));
    e.rig.tick();
    CHECK(e.published().status == InstanceStatus::Ready);
    e.cycle(3);
    CHECK(e.noticesOf("plugin.loadFailed").size() == 2);
    REQUIRE(e.rig.apply(SnapshotRecall{SnapshotId{1}}).ok());
    e.cycle(2);
    CHECK(plan->processedValue.load() == kWs271Recall);
    WARN("T-a2: tras soltar y preparar el grafo fuera de pump() (release que lanza, prepare que rechaza 96 kHz y que "
         "lanza a 44,1 kHz) y volver a 48 kHz: instance="
         << toString(e.published().status) << ", avisos plugin.loadFailed = " << sent.size()
         << ", el recall llega al plugin (" << plan->processedValue.load() << ")");
}

// --- WS-271 (a3): un plan de recall pendiente al parar el dispositivo (H7 de la revisión de a2) ---------------------

namespace
{
constexpr float kWs271Stopped = 0.3f; ///< pl1/1 en sn3

/// El valor que tiene de verdad el plugin pl1 (su caché, la que escriben setValue, el recall y el propio plugin).
float pluginValueOf(Ws271Rig& e)
{
    PluginInstance* instance = e.rig.graphImpl().findPlugin(PluginId{1});
    return instance != nullptr ? instance->parameters().value(ParamIndex{0}) : -1.0f;
}

/// Ws271Rig con sn3 (pl1/1 a 0,3), arrancado y con un bloque de audio.
void startWithThirdSnapshot(Ws271Rig& e)
{
    Snapshot third;
    third.id = SnapshotId{3};
    third.name = "Otro valor";
    third.plugins = {SnapshotPlugin{PluginId{1}, false, {{ParamId{1}, kWs271Stopped}}, {}}};
    e.rig.session.snapshots.push_back(third);
    e.rig.session.nextId.sn = 4;
    REQUIRE(e.start());
    e.cycle();
    REQUIRE(e.published().status == InstanceStatus::Ready);
}

/// sn1 (pl1/1 a 0,8) con el audio en marcha y ningún bloque: el plan queda pendiente en el grafo. Después, otra
/// apertura del mismo dispositivo y pump hasta que dispatchOpen() suelta el grafo (detachEngine): el plan sigue
/// pendiente con el audio parado (releaseRender() no lo descarta). Devuelve el hueco de la respuesta de la apertura.
std::shared_ptr<std::optional<std::optional<ErrorInfo>>> pendRecallAndStop(Ws271Rig& e)
{
    REQUIRE(e.rig.apply(SnapshotRecall{SnapshotId{1}}).ok());
    REQUIRE(e.rig.graphImpl().recallInFlight());
    auto answer = std::make_shared<std::optional<std::optional<ErrorInfo>>>();
    e.rig.host->requestDevice(AudioDeviceSetup{std::string(audio_detail::kSimulatedBackend),
                                               std::string(audio_detail::kSimulatedDevice),
                                               std::string(audio_detail::kSimulatedDevice),
                                               48000.0,
                                               64,
                                               {},
                                               {}},
                              [answer](std::optional<ErrorInfo> error) { *answer = std::move(error); });
    REQUIRE(e.rig.pumpUntil([&] { return !e.rig.graphImpl().rendering(); }));
    REQUIRE(e.rig.graphImpl().recallInFlight());
    return answer;
}

/// Termina la apertura y arranca el audio, que toma el plan pendiente (sn1, 0,8). Al final, el plugin con el valor del
/// modelo (`expected`, lo cambiado con el audio parado) y sin bucle: ningún recall más en 20 vueltas de audio y pump.
void restartAndCheck(Ws271Rig& e, const std::shared_ptr<std::optional<std::optional<ErrorInfo>>>& answer,
                     float expected, const char* what)
{
    REQUIRE(e.rig.pumpUntil([&] { return answer->has_value(); }));
    REQUIRE_FALSE(answer->value().has_value());
    REQUIRE(e.rig.graphImpl().rendering());
    e.cycle(10);
    CHECK(e.modelValue() == expected);
    CHECK(pluginValueOf(e) == expected);
    const auto applied = e.rig.graphImpl().recallsApplied();
    e.cycle(20);
    CHECK(e.rig.graphImpl().recallsApplied() == applied);
    CHECK(pluginValueOf(e) == expected);
    WARN("H7 (" << what << "): sn1 pendiente al parar el dispositivo y " << what
                << " con el audio parado; tras arrancar, valor que tiene el plugin = " << pluginValueOf(e)
                << " (modelo " << e.modelValue() << "); recalls aplicados " << applied << " -> "
                << e.rig.graphImpl().recallsApplied() << " en 20 vueltas más");
}
} // namespace

TEST_CASE("ws271 recall pending at a stop does not override a recall made while stopped", "[ws271][audio]")
{
    // H7: un recall del usuario queda pendiente en el grafo y el dispositivo se para antes de que el audio lo tome.
    // Otro recall con el audio parado se aplica en el acto, en main; el pendiente, más antiguo, se aplicaría encima al
    // arrancar. El plugin tiene que acabar con el valor del modelo.
    auto plan = std::make_shared<testing::FaultPlan>();
    Ws271Rig e(plan);
    startWithThirdSnapshot(e);
    const auto answer = pendRecallAndStop(e);
    REQUIRE(e.rig.apply(SnapshotRecall{SnapshotId{3}}).ok());
    CHECK(pluginValueOf(e) == kWs271Stopped); // con el audio parado, en el acto
    restartAndCheck(e, answer, kWs271Stopped, "snapshot.recall sn3");
}

TEST_CASE("ws271 recall pending at a stop does not override a param.set made while stopped", "[ws271][audio]")
{
    // H7, variante: un `param.set` (o MIDI u OSC: AudioHost::applyParam) con el audio parado.
    constexpr float kSet = 0.5f;
    auto plan = std::make_shared<testing::FaultPlan>();
    Ws271Rig e(plan);
    startWithThirdSnapshot(e);
    const auto answer = pendRecallAndStop(e);
    REQUIRE(e.rig.apply(ParamSet{PluginId{1}, ParamId{1}, kSet}).ok());
    CHECK(pluginValueOf(e) == kSet);
    restartAndCheck(e, answer, kSet, "param.set 0,5");
}

TEST_CASE("ws271 recall pending at a stop does not override a change from the plugin while stopped", "[ws271][audio]")
{
    // H7, variante: el propio plugin cambia el parámetro con el audio parado (su editor; aquí, el plugin de prueba lo
    // entrega en su siguiente takeUpdates(), sin ninguna ventana). El motor lo adopta en el modelo al leer las
    // actualizaciones (AudioHost::flushParamUpdates, que EngineImpl y el mantenimiento de pump() llaman).
    constexpr float kFromPlugin = 0.6f;
    auto plan = std::make_shared<testing::FaultPlan>();
    Ws271Rig e(plan);
    startWithThirdSnapshot(e);
    const auto answer = pendRecallAndStop(e);
    plan->pluginChangeValue = kFromPlugin;
    plan->pluginChangePending = true;
    e.rig.host->flushParamUpdates(e.rig.session);
    REQUIRE_FALSE(plan->pluginChangePending.load());
    CHECK(e.modelValue() == kFromPlugin);
    CHECK(pluginValueOf(e) == kFromPlugin);
    restartAndCheck(e, answer, kFromPlugin, "cambio desde el plugin 0,6");
}

// =====================================================================================================================
// WS-274: un plan de recall que el audio no llegó a tomar, durante una pérdida del dispositivo (el grafo sigue
// preparado y no hay bloques), con el eco del plugin y con una instancia recreada. WS-274, apartados 2 y
// §4. La pérdida en el banco manual es «tick() sin render()»: como tras handleDeviceLost(), que no suelta el renderer.
// La vuelta, «render() otra vez» (con el mismo formato no se vuelve a preparar: sameSpec).
// =====================================================================================================================

namespace
{
constexpr float kWs274Set = 0.5f;        ///< param.set durante la pérdida
constexpr float kWs274FromPlugin = 0.6f; ///< el propio plugin, durante la pérdida

/// La pérdida: varias vueltas de pump sin ningún bloque, con el grafo preparado.
void loseDevice(Ws271Rig& e, int ticks = 5)
{
    REQUIRE(e.rig.graphImpl().rendering());
    for (int i = 0; i < ticks; ++i)
        e.rig.tick();
    REQUIRE(e.rig.graphImpl().rendering());
}

/// Arranca el Ws271Rig con eco de recall (como un plugin real), recuerda sn1 (pl1/1 a 0,8) con el audio en marcha y sin
/// ningún bloque (queda pendiente) y pierde el dispositivo.
void startPendAndLose(Ws271Rig& e)
{
    e.plan->echoRecall = true;
    REQUIRE(e.start());
    e.cycle();
    REQUIRE(e.published().status == InstanceStatus::Ready);
    REQUIRE(e.rig.apply(SnapshotRecall{SnapshotId{1}}).ok());
    REQUIRE(e.rig.graphImpl().recallInFlight());
    loseDevice(e);
    REQUIRE(e.rig.graphImpl().recallInFlight()); // sigue pendiente durante la pérdida
}

/// El audio vuelve: 10 vueltas de bloques y pump (con `everyTick`, el modelo no se mueve de `expected` en ninguna: sin
/// parpadeo) y después 20 más sin ningún recall nuevo (sin bucle). Al final, plugin y modelo en `expected`.
void returnAndCheck(Ws271Rig& e, float expected, const char* what, bool everyTick = false)
{
    int flickers = 0;
    float firstWrong = expected;
    for (int i = 0; i < 10; ++i)
    {
        e.cycle();
        if (e.modelValue() != expected && flickers++ == 0)
            firstWrong = e.modelValue();
    }
    if (everyTick)
    {
        INFO("primer valor distinto del modelo tras volver: " << firstWrong);
        CHECK(flickers == 0);
    }
    CHECK(e.modelValue() == expected);
    CHECK(pluginValueOf(e) == expected);
    const auto applied = e.rig.graphImpl().recallsApplied();
    e.cycle(20);
    CHECK(e.rig.graphImpl().recallsApplied() == applied);
    CHECK(pluginValueOf(e) == expected);
    WARN("WS-274 (" << what << "): al volver, valor que tiene el plugin = " << pluginValueOf(e) << " (modelo "
                    << e.modelValue() << ", esperado " << expected << "); vueltas con el modelo distinto = " << flickers
                    << "; recalls aplicados " << applied << " -> " << e.rig.graphImpl().recallsApplied()
                    << " en 20 vueltas más");
}
} // namespace

TEST_CASE("ws274 param set during a device loss is not overridden by the pending recall", "[ws274][audio]")
{
    // CA-a-1 (caso 1a): sn1 queda pendiente durante la pérdida y un `param.set` (o MIDI, OSC) se aplica en el acto. Al
    // volver, el plan viejo no lo pisa: plugin y modelo en 0,5.
    Ws271Rig e(std::make_shared<testing::FaultPlan>());
    startPendAndLose(e);
    REQUIRE(e.rig.apply(ParamSet{PluginId{1}, ParamId{1}, kWs274Set}).ok());
    CHECK(pluginValueOf(e) == kWs274Set);
    loseDevice(e);
    returnAndCheck(e, kWs274Set, "param.set 0,5 durante la pérdida");
}

TEST_CASE("ws274 plugin change during a device loss is not overridden by the pending recall", "[ws274][audio]")
{
    // CA-a-2 (caso 1a, el editor): el propio plugin cambia el parámetro durante la pérdida y el motor lo adopta.
    Ws271Rig e(std::make_shared<testing::FaultPlan>());
    startPendAndLose(e);
    e.plan->pluginChangeValue = kWs274FromPlugin;
    e.plan->pluginChangePending = true;
    e.rig.host->flushParamUpdates(e.rig.session);
    REQUIRE_FALSE(e.plan->pluginChangePending.load());
    CHECK(e.modelValue() == kWs274FromPlugin);
    loseDevice(e);
    returnAndCheck(e, kWs274FromPlugin, "cambio desde el plugin 0,6 durante la pérdida");
}

TEST_CASE("ws274 recall superseded during a device loss keeps the plugins of the first one", "[ws274][audio]")
{
    // CA-a-3 (caso 1b): sn1 (pl1 a 0,8 y ch1 a -6 dB) y después sn5 (sólo ch2), los dos durante la pérdida. sn5
    // sustituye a sn1 en el grafo, que pierde sus parámetros (contrato de AudioGraph.h). Al volver, pl1 con el valor
    // del modelo (0,8). Control: ch1 a -6 dB llega al audio, como ya fija el grafo para los controles de un plan
    // sustituido.
    Ws271Rig e(std::make_shared<testing::FaultPlan>());
    Snapshot channelTwo;
    channelTwo.id = SnapshotId{5};
    channelTwo.name = "Solo ch2";
    channelTwo.channels = {{ChannelId{2}, -3.0f, false, {}}};
    e.rig.session.snapshots.push_back(channelTwo);
    e.rig.session.nextId.sn = 6;
    startPendAndLose(e);
    REQUIRE(e.rig.apply(SnapshotRecall{SnapshotId{5}}).ok());
    CHECK(e.modelValue() == kWs271Recall); // el modelo, el de sn1
    loseDevice(e);
    returnAndCheck(e, kWs271Recall, "sn1 sustituido por sn5 durante la pérdida");
    // ch1 a -6 dB: el pico de la rampa de entrada (997 x 0,0009) por el factor de -6 dB.
    const auto out = e.rig.render(40);
    float peak = 0.0f;
    for (const float sample : out)
        peak = std::max(peak, std::fabs(sample));
    INFO("pico de la salida 1 = " << peak);
    CHECK(std::fabs(peak / (997.0f * 0.0009f) - 0.501187f) < 0.01f);
}

TEST_CASE("ws274 recall echo is not adopted before the resend", "[ws274][audio]")
{
    // CA-a-4 (caso 2, la carrera): como CA-a-1, pero al volver el primer bloque termina y el eco del plan viejo se lee
    // (flushParamUpdates) ANTES del pump que entrega el reenvío. El modelo sigue en 0,5 en todo momento.
    Ws271Rig e(std::make_shared<testing::FaultPlan>());
    startPendAndLose(e);
    REQUIRE(e.rig.apply(ParamSet{PluginId{1}, ParamId{1}, kWs274Set}).ok());
    loseDevice(e);
    e.rig.render(1); // vuelve el audio: este bloque toma el plan viejo y deja su eco (0,8)
    e.rig.host->flushParamUpdates(e.rig.session);
    CHECK(e.modelValue() == kWs274Set);
    returnAndCheck(e, kWs274Set, "carrera: eco leído antes del reenvío", true);
}

TEST_CASE("ws274 recall echo does not flicker the model after the audio returns", "[ws274][audio]")
{
    // CA-a-5 (caso 2, sin parpadeo): como CA-a-1, en el orden normal del pump (notePrepareChanges y después maintain).
    // Tras cada vuelta, el modelo vale 0,5: el eco del plan viejo no pasa nunca al modelo.
    Ws271Rig e(std::make_shared<testing::FaultPlan>());
    startPendAndLose(e);
    REQUIRE(e.rig.apply(ParamSet{PluginId{1}, ParamId{1}, kWs274Set}).ok());
    loseDevice(e);
    returnAndCheck(e, kWs274Set, "orden normal, sin parpadeo", true);
}

TEST_CASE("ws274 replaced plugin does not receive the pending recall of the old one", "[ws274][audio]")
{
    // CA-a-6 (caso 3): sn1 pendiente y `plugin.replace pl1` por «Faulty B» (otro plugin, el mismo índice de parámetro)
    // antes de ningún bloque. El plugin nuevo se queda con el valor que tiene tras la sustitución (el de su modelo),
    // nunca con el 0,8 pensado para el anterior.
    Ws271Rig e(std::make_shared<testing::FaultPlan>());
    e.rig.catalog.entries.push_back(testing::faultyDescriptionB());
    const auto replace = [&]
    {
        REQUIRE(e.rig.apply(PluginReplace{PluginId{1}, testing::faultyDescriptionB().ref}).ok());
        REQUIRE(e.rig.host->instanceStatus(PluginId{1}) == InstanceStatus::Ready);
        const float afterReplace = e.modelValue();
        CHECK(pluginValueOf(e) == afterReplace);
        return afterReplace;
    };
    const auto neverOld = [&](float expected)
    {
        int old = 0;
        for (int i = 0; i < 10; ++i)
        {
            e.cycle();
            if (pluginValueOf(e) == kWs271Recall || e.modelValue() == kWs271Recall)
                ++old;
        }
        CHECK(old == 0);
        CHECK(pluginValueOf(e) == expected);
        CHECK(e.modelValue() == expected);
        WARN("WS-274 (plugin.replace con sn1 pendiente): valor de Faulty B = "
             << pluginValueOf(e) << " (modelo " << e.modelValue() << ", esperado " << expected << ")");
    };

    SECTION("with the graph released (another open of the device)")
    {
        e.plan->echoRecall = true;
        startWithThirdSnapshot(e);
        const auto answer = pendRecallAndStop(e);
        const float afterReplace = replace();
        REQUIRE(e.rig.pumpUntil([&] { return answer->has_value(); }));
        REQUIRE(e.rig.graphImpl().rendering());
        neverOld(afterReplace);
    }
    SECTION("during a device loss (prepared and no blocks)")
    {
        startPendAndLose(e);
        const float afterReplace = replace();
        loseDevice(e);
        neverOld(afterReplace);
    }
}

TEST_CASE("ws274 stopped path with recall echoes ends at the model value", "[ws274][audio]")
{
    // CA-a-8 (no regresión): los tres escenarios de WS-271 a3 (grafo suelto por otra apertura) con un plugin que hace
    // el eco del recall, como los reales. Verdes y sin parpadeo del modelo al volver.
    Ws271Rig e(std::make_shared<testing::FaultPlan>());
    e.plan->echoRecall = true;
    startWithThirdSnapshot(e);
    const auto answer = pendRecallAndStop(e);
    float expected = 0.0f;
    const char* what = "";
    SECTION("snapshot.recall sn3 while stopped")
    {
        REQUIRE(e.rig.apply(SnapshotRecall{SnapshotId{3}}).ok());
        expected = kWs271Stopped;
        what = "grafo suelto, sn3";
    }
    SECTION("param.set while stopped")
    {
        REQUIRE(e.rig.apply(ParamSet{PluginId{1}, ParamId{1}, kWs274Set}).ok());
        expected = kWs274Set;
        what = "grafo suelto, param.set 0,5";
    }
    SECTION("change from the plugin while stopped")
    {
        e.plan->pluginChangeValue = kWs274FromPlugin;
        e.plan->pluginChangePending = true;
        e.rig.host->flushParamUpdates(e.rig.session);
        expected = kWs274FromPlugin;
        what = "grafo suelto, cambio desde el plugin 0,6";
    }
    CHECK(e.modelValue() == expected);
    REQUIRE(e.rig.pumpUntil([&] { return answer->has_value(); }));
    REQUIRE(e.rig.graphImpl().rendering());
    returnAndCheck(e, expected, what, true);
}

TEST_CASE("ws274 same plugin recreated with another width loses the pending recall and plugin and model agree",
          "[ws274][audio]")
{
    // D2 (WS-274, §7): con sn1 pendiente, `channel.set` de mono a estéreo vuelve a crear pl1 (el mismo plugin, otro
    // ancho). La instancia nueva recibe el estado de la vieja, que aún no tenía el recall, y el modelo se vuelve a
    // proyectar de ella. Ese plugin pierde el recall pendiente (D-6) y suena lo que enseña el modelo, nunca el 0,8.
    // Determinista mientras el plan siga pendiente al retirar (H3 de la revisión), que es el caso de las dos secciones.
    Ws271Rig e(std::make_shared<testing::FaultPlan>());
    const auto widen = [&]
    {
        ChannelSet stereo;
        stereo.channelId = ChannelId{1};
        stereo.in = std::vector<int>{1, 2};
        REQUIRE(e.rig.apply(stereo).ok());
        REQUIRE(e.rig.host->instanceStatus(PluginId{1}) == InstanceStatus::Ready);
        const float afterWiden = e.modelValue();
        CHECK(afterWiden == testing::kFaultyDefault); // la vieja aún no tenía el recall: su estado es el de antes
        CHECK(pluginValueOf(e) == afterWiden);
        return afterWiden;
    };
    const auto agreeWithoutRecall = [&](float expected, const char* what)
    {
        int old = 0;
        for (int i = 0; i < 10; ++i)
        {
            e.cycle();
            if (pluginValueOf(e) == kWs271Recall || e.modelValue() == kWs271Recall)
                ++old;
        }
        CHECK(old == 0);
        CHECK(pluginValueOf(e) == expected);
        CHECK(e.modelValue() == expected);
        const auto applied = e.rig.graphImpl().recallsApplied();
        e.cycle(20);
        CHECK(e.rig.graphImpl().recallsApplied() == applied);
        WARN("WS-274 D2 (" << what << "): tras recrear pl1 en estéreo con sn1 pendiente, plugin = " << pluginValueOf(e)
                           << ", modelo = " << e.modelValue() << " (sin el 0,8 del recall)");
    };

    SECTION("with the graph released (another open of the device)")
    {
        e.plan->echoRecall = true;
        startWithThirdSnapshot(e);
        const auto answer = pendRecallAndStop(e);
        const float afterWiden = widen();
        REQUIRE(e.rig.pumpUntil([&] { return answer->has_value(); }));
        REQUIRE(e.rig.graphImpl().rendering());
        agreeWithoutRecall(afterWiden, "grafo suelto");
    }
    SECTION("during a device loss (prepared and no blocks)")
    {
        startPendAndLose(e);
        const float afterWiden = widen();
        loseDevice(e);
        agreeWithoutRecall(afterWiden, "pérdida");
    }
}

// =====================================================================================================================
// WS-275: tras una pérdida del dispositivo que vuelve sola, el PRIMER bloque ya suena con los valores del modelo. El
// reintento de JuceAudioEngine arranca el stream en main y se queda ~1,75 s en la sonda de cadencia sin ningún pump:
// lo que el pump no haya puesto antes en el plan pendiente suena todo ese tiempo. AudioHost sustituye el plan pendiente
// por la diferencia modelo/caché en el mismo pump del cambio (flushResendParams, modo b). En el banco: la pérdida es
// «tick() sin render()» y la vuelta, `render(1)` antes de ningún `tick()`. WS-275, apartados 2 y 3.
// =====================================================================================================================

namespace
{
constexpr float kWs275Minus6 = 0.501187f; ///< factor de -6 dB (ch1 en sn1)
constexpr float kWs275Minus3 = 0.707946f; ///< factor de -3 dB (ch2 en sn5)

/// Valor de la caché del parámetro 1 de `id` (lo escribe el audio al adoptar un recall y main con setValue).
float cachedValueOf(Ws271Rig& e, std::uint32_t id)
{
    PluginInstance* instance = e.rig.graphImpl().findPlugin(PluginId{id});
    return instance != nullptr ? instance->parameters().value(ParamIndex{0}) : -1.0f;
}

/// Ganancia de la salida física `channel` en `blocks` bloques: su pico dividido por el de la rampa de entrada.
float outputGain(Ws271Rig& e, int channel, int blocks = 40)
{
    const auto out = e.rig.render(blocks, channel);
    float peak = 0.0f;
    for (const float sample : out)
        peak = std::max(peak, std::fabs(sample));
    return peak / (997.0f * 0.0009f);
}

void addSnapshot(Ws271Rig& e, Snapshot snapshot)
{
    e.rig.session.nextId.sn = std::max(e.rig.session.nextId.sn, snapshot.id.value + 1);
    e.rig.session.snapshots.push_back(std::move(snapshot));
}

/// sn3: pl1/1 a 0,3.
Snapshot ws275Third()
{
    Snapshot third;
    third.id = SnapshotId{3};
    third.name = "Otro valor";
    third.plugins = {SnapshotPlugin{PluginId{1}, false, {{ParamId{1}, kWs271Stopped}}, {}}};
    return third;
}

/// sn5: sólo ch2 a -3 dB.
Snapshot ws275ChannelTwo()
{
    Snapshot channelTwo;
    channelTwo.id = SnapshotId{5};
    channelTwo.name = "Solo ch2";
    channelTwo.channels = {{ChannelId{2}, -3.0f, false, {}}};
    return channelTwo;
}
} // namespace

TEST_CASE("ws275 first block after a device loss carries a param set made during the loss", "[ws275][audio]")
{
    // CA-a-1 (caso 1a de WS-274): sn1 pendiente durante la pérdida y un `param.set` de pl1 a 0,5. El primer bloque que
    // vuelve ya deja 0,5 en pl1: el plan pendiente se sustituyó en el pump del cambio, no tras la sonda del reintento.
    Ws271Rig e(std::make_shared<testing::FaultPlan>());
    startPendAndLose(e);
    REQUIRE(e.rig.apply(ParamSet{PluginId{1}, ParamId{1}, kWs274Set}).ok());
    loseDevice(e);
    CHECK(e.modelValue() == kWs274Set);
    e.rig.render(1); // vuelve el audio: el primer bloque toma el plan pendiente
    CHECK(pluginValueOf(e) == kWs274Set);
    CHECK(e.modelValue() == kWs274Set);
    WARN("WS-275 (param.set 0,5 durante la pérdida): tras el PRIMER bloque, pl1 = " << pluginValueOf(e) << " (modelo "
                                                                                    << e.modelValue() << ")");
    returnAndCheck(e, kWs274Set, "WS-275, param.set durante la pérdida", true);
}

TEST_CASE("ws275 first block after a device loss carries a plugin change made during the loss", "[ws275][audio]")
{
    // CA-a-2 (1a, el editor; la segunda llamada): el propio plugin cambia durante la pérdida y el `maintain` de un solo
    // pump lo lee. La llamada a flushResendParams tras `maintain` sustituye el plan en ese mismo pump.
    Ws271Rig e(std::make_shared<testing::FaultPlan>());
    startPendAndLose(e);
    e.plan->pluginChangeValue = kWs274FromPlugin;
    e.plan->pluginChangePending = true;
    e.rig.tick(); // un solo pump: su maintain lee el cambio del plugin
    REQUIRE_FALSE(e.plan->pluginChangePending.load());
    CHECK(e.modelValue() == kWs274FromPlugin);
    e.rig.render(1);
    CHECK(pluginValueOf(e) == kWs274FromPlugin);
    WARN("WS-275 (cambio del plugin 0,6, un solo pump): tras el PRIMER bloque, pl1 = " << pluginValueOf(e));
    returnAndCheck(e, kWs274FromPlugin, "WS-275, cambio del plugin durante la pérdida", true);
}

TEST_CASE("ws275 first block after a device loss carries both recalls made during the loss", "[ws275][audio]")
{
    // CA-a-3 (1b): sn1 (pl1 a 0,8, ch1 a -6 dB) y sn5 (ch2 a -3 dB), los dos durante la pérdida. sn5 sustituye a sn1 y
    // el modo (b) sustituye a sn5 con la diferencia de pl1: el primer bloque deja pl1 en 0,8. Los controles de los dos
    // planes sustituidos llegan igual (el grafo los publica desde main).
    Ws271Rig e(std::make_shared<testing::FaultPlan>());
    addSnapshot(e, ws275ChannelTwo());
    startPendAndLose(e);
    REQUIRE(e.rig.apply(SnapshotRecall{SnapshotId{5}}).ok());
    loseDevice(e);
    e.rig.render(1);
    CHECK(pluginValueOf(e) == kWs271Recall);
    WARN("WS-275 (sn1 y sn5 durante la pérdida): tras el PRIMER bloque, pl1 = " << pluginValueOf(e));
    returnAndCheck(e, kWs271Recall, "WS-275, dos recalls durante la pérdida", true);
    const float ch1 = outputGain(e, 1);
    const float ch2 = outputGain(e, 2);
    INFO("ganancias de salida: ch1 = " << ch1 << ", ch2 = " << ch2);
    CHECK(std::fabs(ch1 - kWs275Minus6) < 0.01f);
    CHECK(std::fabs(ch2 - kWs275Minus3) < 0.01f);
}

TEST_CASE("ws275 rebuilding the pending recall keeps the plugins the user did not touch", "[ws275][audio]")
{
    // CA-a-4: un snapshot con pl1 a 0,8 y pl2 a 0,7 queda pendiente y llega un `param.set` sólo de pl1 (0,5). El plan
    // nuevo cubre también los plugins del pendiente (planInFlight): pl2 no pierde su 0,7.
    auto plan = std::make_shared<testing::FaultPlan>();
    plan->echoRecall = true;
    Ws271Rig e(plan);
    e.rig.session.channels[1].chain = {PluginId{2}};
    e.rig.session.plugins.push_back(testing::faultyPluginModel(2));
    e.rig.session.nextId.pl = 3;
    Snapshot both;
    both.id = SnapshotId{6};
    both.name = "Los dos";
    both.plugins = {SnapshotPlugin{PluginId{1}, false, {{ParamId{1}, kWs271Recall}}, {}},
                    SnapshotPlugin{PluginId{2}, false, {{ParamId{1}, 0.7f}}, {}}};
    addSnapshot(e, both);
    REQUIRE(e.start());
    e.cycle();
    REQUIRE(e.rig.apply(SnapshotRecall{SnapshotId{6}}).ok());
    REQUIRE(e.rig.graphImpl().recallInFlight());
    loseDevice(e);
    REQUIRE(e.rig.apply(ParamSet{PluginId{1}, ParamId{1}, kWs274Set}).ok());
    loseDevice(e);
    e.rig.render(1);
    CHECK(cachedValueOf(e, 1) == kWs274Set);
    CHECK(cachedValueOf(e, 2) == 0.7f);
    WARN("WS-275 (pl1 tocado, pl2 no): tras el PRIMER bloque, pl1 = " << cachedValueOf(e, 1)
                                                                      << ", pl2 = " << cachedValueOf(e, 2));
    e.cycle(10);
    CHECK(cachedValueOf(e, 1) == kWs274Set);
    CHECK(cachedValueOf(e, 2) == 0.7f);
    CHECK(e.rig.session.plugins[0].params.front().value == kWs274Set);
    CHECK(e.rig.session.plugins[1].params.front().value == 0.7f);
}

TEST_CASE("ws275 a change back to the old value drops the pending recall", "[ws275][audio]")
{
    // CA-a-5 (el plan nuevo vacío): `param.set` de pl1 a su valor de antes, que deja la caché igual que el modelo. La
    // diferencia sale vacía y el plan vacío se entrega igual: sustituye al pendiente y le quita su 0,8.
    Ws271Rig e(std::make_shared<testing::FaultPlan>());
    startPendAndLose(e);
    REQUIRE(e.rig.apply(ParamSet{PluginId{1}, ParamId{1}, testing::kFaultyDefault}).ok());
    loseDevice(e);
    e.rig.render(1);
    CHECK(pluginValueOf(e) == testing::kFaultyDefault);
    WARN("WS-275 (vuelta al valor de antes): tras el PRIMER bloque, pl1 = " << pluginValueOf(e));
    returnAndCheck(e, testing::kFaultyDefault, "WS-275, vuelta al valor de antes", true);
}

TEST_CASE("ws275 a long device loss rebuilds the pending recall once per change", "[ws275][audio]")
{
    // CA-a-6: durante una pérdida larga el pump no trabaja de más. 100 vueltas sin cambios son la referencia (llamadas
    // a find del plugin). Tras cada cambio (un recall que sustituye al pendiente, cuyo plan nuevo no sale vacío, y un
    // `param.set`, cuyo plan nuevo sí), la vuelta del cambio rehace el plan una vez y las 100 siguientes crecen lo
    // mismo que la referencia: sin bucle. Al volver, un solo recall aplicado y nada más.
    Ws271Rig e(std::make_shared<testing::FaultPlan>());
    addSnapshot(e, ws275Third());
    startPendAndLose(e);
    const auto findsIn = [&](int ticks)
    {
        const int before = e.plan->findCalls.load();
        for (int i = 0; i < ticks; ++i)
            e.rig.tick();
        return e.plan->findCalls.load() - before;
    };
    const int reference = findsIn(100);
    REQUIRE(e.rig.apply(SnapshotRecall{SnapshotId{3}}).ok());
    const int rebuildRecall = findsIn(1);
    const int afterRecall = findsIn(100);
    REQUIRE(e.rig.apply(ParamSet{PluginId{1}, ParamId{1}, kWs274Set}).ok());
    const int rebuildSet = findsIn(1);
    const int afterSet = findsIn(100);
    // Una sola reconstrucción por cambio: la diferencia de un plugin de un parámetro es una llamada a find, en la
    // vuelta del cambio (WS-275 ronda 2, C2 de la QA).
    CHECK(rebuildRecall == 1);
    CHECK(rebuildSet == 1);
    CHECK(afterRecall == reference);
    CHECK(afterSet == reference);
    WARN("WS-275 (pérdida larga): llamadas a find en 100 vueltas sin cambios = "
         << reference << "; en la vuelta del recall = " << rebuildRecall << " y en las 100 siguientes = " << afterRecall
         << "; en la vuelta del param.set = " << rebuildSet << " y en las 100 siguientes = " << afterSet);
    const auto applied = e.rig.graphImpl().recallsApplied();
    e.cycle();
    CHECK(e.rig.graphImpl().recallsApplied() == applied + 1);
    e.cycle(20);
    CHECK(e.rig.graphImpl().recallsApplied() == applied + 1);
    CHECK(pluginValueOf(e) == kWs274Set);
    CHECK(e.modelValue() == kWs274Set);
}

TEST_CASE("ws275 two recalls in one pump with the audio running apply both on the next block", "[ws275][audio]")
{
    // CA-a-7 (sin pérdida): sn1 y sn5 seguidos, en el mismo bloque. sn5 sustituye a sn1; el pump siguiente rehace el
    // plan con la diferencia de pl1, así que el bloque siguiente ya deja pl1 en 0,8 (antes, tras otro pump más).
    Ws271Rig e(std::make_shared<testing::FaultPlan>());
    addSnapshot(e, ws275ChannelTwo());
    REQUIRE(e.start());
    e.cycle();
    REQUIRE(e.rig.apply(SnapshotRecall{SnapshotId{1}}).ok());
    REQUIRE(e.rig.apply(SnapshotRecall{SnapshotId{5}}).ok());
    e.rig.tick();
    e.rig.render(1);
    CHECK(pluginValueOf(e) == kWs271Recall);
    WARN("WS-275 (dos recalls en un bloque, audio en marcha): tras un pump y un bloque, pl1 = " << pluginValueOf(e));
    const float ch2 = outputGain(e, 2);
    INFO("ganancia de salida de ch2 = " << ch2);
    CHECK(std::fabs(ch2 - kWs275Minus3) < 0.01f);
}

TEST_CASE("ws275 reopen by the host applies the model values on the first block", "[ws275][audio]")
{
    // CA-a-8 (el camino de AudioHost): sn1 pendiente, otra apertura (el grafo suelto) y un `param.set` con el audio
    // parado. En el pump que termina la apertura el grafo vuelve a estar preparado y el modo (b) sustituye el plan
    // pendiente: el primer bloque ya deja 0,5.
    auto plan = std::make_shared<testing::FaultPlan>();
    plan->echoRecall = true;
    Ws271Rig e(plan);
    startWithThirdSnapshot(e);
    const auto answer = pendRecallAndStop(e);
    REQUIRE(e.rig.apply(ParamSet{PluginId{1}, ParamId{1}, kWs274Set}).ok());
    REQUIRE(e.rig.pumpUntil([&] { return answer->has_value(); }));
    REQUIRE(e.rig.graphImpl().rendering());
    e.rig.render(1);
    CHECK(pluginValueOf(e) == kWs274Set);
    WARN("WS-275 (apertura de AudioHost con param.set 0,5 parado): tras el PRIMER bloque, pl1 = " << pluginValueOf(e));
    returnAndCheck(e, kWs274Set, "WS-275, apertura de AudioHost", true);
}

// --- WS-275 ronda 2 (H1 de la revisión): la guarda del eco de WS-274 con el plan viejo ya tomado por el audio --------

TEST_CASE("ws275 recall echo taken by the audio before any pump is not adopted", "[ws275][audio]")
{
    // El audio toma el plan pendiente ANTES de que ningún pump lo sustituya (modo b): con un driver real, el primer
    // callback de una apertura que llega antes de notePrepareChanges, o la carrera de un bloque con el audio en marcha.
    // Sin ningún tick() entre el cambio y el bloque. El eco del plan viejo (0,8) se lee antes del pump
    // (flushParamUpdates explícito, como hace EngineImpl) y no entra en el modelo: el cambio del usuario (0,5) no se
    // pierde (D-4 de WS-274).
    Ws271Rig e(std::make_shared<testing::FaultPlan>());
    startPendAndLose(e); // sn1 pendiente, con eco de recall
    REQUIRE(e.rig.apply(ParamSet{PluginId{1}, ParamId{1}, kWs274Set}).ok());
    e.rig.render(1); // sin ningún pump: el audio toma el plan viejo
    REQUIRE(pluginValueOf(e) == kWs271Recall);
    e.rig.host->flushParamUpdates(e.rig.session); // su eco, leído antes del pump
    CHECK(e.modelValue() == kWs274Set);
    WARN("WS-275 r2 (carrera: el audio toma el plan viejo antes del pump): tras leer su eco, modelo = "
         << e.modelValue() << " (el plugin, " << pluginValueOf(e) << " hasta el reenvío)");
    returnAndCheck(e, kWs274Set, "WS-275 r2, eco del plan viejo antes del pump", true);
}

TEST_CASE("ws275 recall echo taken by the audio before any pump does not flicker the model", "[ws275][audio]")
{
    // Como el anterior, en el orden normal del pump: el reenvío lee antes las actualizaciones (D-5 de WS-274) y
    // descarta el eco viejo, así que el `maintain` del mismo pump no lo lleva al modelo. Tras cada vuelta, el modelo
    // vale 0,5.
    Ws271Rig e(std::make_shared<testing::FaultPlan>());
    startPendAndLose(e);
    REQUIRE(e.rig.apply(ParamSet{PluginId{1}, ParamId{1}, kWs274Set}).ok());
    e.rig.render(1); // sin ningún pump: el audio toma el plan viejo y deja su eco
    REQUIRE(pluginValueOf(e) == kWs271Recall);
    returnAndCheck(e, kWs274Set, "WS-275 r2, eco del plan viejo en el orden normal", true);
}

// =====================================================================================================================
// WS-271 (b): tests de lo que el motor ya hace (WS-271, parte b). Ningún cambio de producción.
// =====================================================================================================================

TEST_CASE("ws271 noState and slowState carry nodeId and name the plugin", "[ws271][audio]")
{
    // T-b5 (puntos 14 y 15). `plugin.noState`: el plugin no entregó su estado (getState() lanza) y el motor conserva el
    // último conocido; sale una vez por instancia hasta que vuelva a entregarlo. `plugin.slowState`: getState() tarda
    // más de kSlowStateCallWarnMs en main. Los dos con `nodeId` y el nombre del plugin, sin `plN`.
    auto plan = std::make_shared<testing::FaultPlan>();
    FaultyHost e(faultyHostSession(), plan);
    REQUIRE(e.pumpUntil([&] { return e.host->instanceStatus(PluginId{1}) == InstanceStatus::Ready; }));
    e.notices.clear();

    // noState: lanza. Varios guardados seguidos, un solo aviso.
    plan->getState = -1;
    for (int i = 0; i < 3; ++i)
    {
        const auto captured = e.host->captureAllStates(e.session);
        REQUIRE(captured.failed.size() == 1);
        CHECK(captured.failed.front() == PluginId{1});
        e.pump();
    }
    auto lost = e.noticesOf("plugin.noState");
    REQUIRE(lost.size() == 1);
    CHECK(lost.front().level == NoticeLevel::Warning);
    CHECK(lost.front().nodeId == PluginId{1});
    CHECK_FALSE(lost.front().channelId.isValid());
    CHECK(lost.front().message == "Faulty no entregó su estado: se conserva el último conocido.");
    CHECK_FALSE(hasInternalId(lost.front().message));
    CHECK(e.noticesOf("plugin.slowState").empty());
    showNotice(lost.front());

    // Vuelve a entregarlo: sin aviso; si vuelve a fallar, avisa otra vez.
    plan->getState = 0;
    CHECK(e.host->captureAllStates(e.session).failed.empty());
    e.pump();
    CHECK(e.noticesOf("plugin.noState").size() == 1);
    plan->getState = -1;
    e.host->captureAllStates(e.session);
    e.pump();
    CHECK(e.noticesOf("plugin.noState").size() == 2);

    // slowState: getState() tarda 30 ms (umbral: 5 ms). Entrega su estado: ningún noState nuevo.
    plan->getState = 0;
    plan->getStateDelayMs = 30;
    CHECK(e.host->captureAllStates(e.session).failed.empty());
    e.pump();
    const auto slow = e.noticesOf("plugin.slowState");
    REQUIRE(slow.size() == 1);
    CHECK(slow.front().level == NoticeLevel::Warning);
    CHECK(slow.front().nodeId == PluginId{1});
    CHECK_FALSE(slow.front().channelId.isValid());
    CHECK(std::regex_match(slow.front().message, std::regex(R"(Faulty tardó [0-9]+ ms en entregar su estado\.)")));
    const auto ms = std::stoi(slow.front().message.substr(std::string("Faulty tardó ").size()));
    CHECK(ms >= 30);
    CHECK_FALSE(hasInternalId(slow.front().message));
    CHECK(e.noticesOf("plugin.noState").size() == 2);
    showNotice(slow.front());
}

// --- Dispositivo perdido con reintento: los solos siguen (hallazgo del cierre de a1; WS-271 §2 R1, nota del punto 24)
// ---

namespace
{
/// AudioEngine que delega en el simulado y, cuando el test lo pide, informa `DeviceLost` (como JuceAudioEngine mientras
/// reintenta abrir el dispositivo perdido). El simulado no pierde el dispositivo por sí solo. Sólo cambia el estado
/// publicado: el stream, el grafo y el renderer siguen igual, como en la pérdida real (handleDeviceLost() no suelta el
/// renderer). @thread main
class LossyEngine final : public AudioEngine
{
public:
    explicit LossyEngine(std::unique_ptr<AudioEngine> inner) : inner_(std::move(inner))
    {
    }

    /// Pasa a perdido (o vuelve) y avisa al listener, como el driver al cambiar el estado.
    void setLost(bool lost)
    {
        lost_ = lost;
        if (listener_ != nullptr)
            listener_->audioEngineStatusChanged(status());
    }

    std::vector<std::string> listBackends() override
    {
        return inner_->listBackends();
    }
    std::vector<AudioDeviceInfo> listDevices(std::string_view backend) override
    {
        return inner_->listDevices(backend);
    }
    AudioBackendDevices listDeviceNames(std::string_view backend) override
    {
        return inner_->listDeviceNames(backend);
    }
    AudioDeviceDescription describeDevice(const AudioDeviceSetup& setup) override
    {
        return inner_->describeDevice(setup);
    }
    ProbeId probeAsync(const AudioDeviceSetup& setup, DeviceProbeCallback callback) override
    {
        return inner_->probeAsync(setup, std::move(callback));
    }
    bool cancelProbe(ProbeId id) override
    {
        return inner_->cancelProbe(id);
    }
    std::size_t pumpProbes() override
    {
        return inner_->pumpProbes();
    }
    OpenResult open(const AudioDeviceSetup& setup) override
    {
        return inner_->open(setup);
    }
    void close() override
    {
        inner_->close();
    }
    void setRenderer(AudioRenderer* renderer) override
    {
        inner_->setRenderer(renderer);
    }
    AudioEngineStatus status() const override
    {
        auto status = inner_->status();
        if (lost_)
        {
            status.state = EngineState::DeviceLost;
            status.lastError = "ws271 el dispositivo se perdió";
        }
        return status;
    }
    void resetCounters() override
    {
        inner_->resetCounters();
    }
    std::size_t takeXrunCuts(std::vector<XrunCut>& out) override
    {
        return inner_->takeXrunCuts(out);
    }
    void setListener(AudioEngineListener* listener) override
    {
        listener_ = listener;
        inner_->setListener(listener);
    }
    MeterSource& physicalMeters() override
    {
        return inner_->physicalMeters();
    }
    bool hasControlPanel() const override
    {
        return inner_->hasControlPanel();
    }
    void showControlPanel() override
    {
        inner_->showControlPanel();
    }

private:
    std::unique_ptr<AudioEngine> inner_;
    AudioEngineListener* listener_ = nullptr;
    bool lost_ = false;
};

/// AudioHost directo con ch1 (1 -> 1) y ch2 (2 -> 2), 4 salidas simuladas y la escucha designada en 3-4, disponible. El
/// test hace de EngineImpl: guarda las causas de `soloCleared` (y vacía los solos al recibirlas, como él). @thread main
struct LossHost
{
    LossHost()
    {
        session.id = "ws271-lost";
        session.name = "WS-271 b";
        session.audio.sampleRate = 48000.0;
        session.audio.bufferSize = 64;
        session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
        session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
        for (std::uint32_t id = 1; id <= 2; ++id)
        {
            ChannelModel channel;
            channel.id = ChannelId{id};
            channel.name = "Canal " + std::to_string(id);
            channel.color = "#E0A030";
            channel.in = {static_cast<int>(id)};
            channel.out = {static_cast<int>(id)};
            session.channels.push_back(channel);
        }
        session.nextId = {3, 1, 1, 1};
        AudioHostOptions options;
        options.foregroundGuardian = false;
        options.engineFactory = [this]
        {
            audio_detail::SimulatedAudioOptions simulated;
            simulated.inputs = 2;
            simulated.outputs = 4;
            simulated.realtime = false;
            auto lossy = std::make_unique<LossyEngine>(std::make_unique<audio_detail::SimulatedAudioEngine>(simulated));
            engine = lossy.get();
            return lossy;
        };
        options.formatsFactory = [] { return std::vector<std::unique_ptr<PluginFormat>>{}; };
        host = std::make_unique<AudioHost>(std::move(options), catalog);
        ListenConfig listen;
        listen.outputs = {3, 4};
        host->setListen(listen);
        host->begin(session);
    }

    ~LossHost()
    {
        host.reset();
    }

    void pump()
    {
        auto result = host->pump(session, soloed);
        for (auto& notice : result.notices)
            notices.push_back(std::move(notice));
        if (result.soloCleared)
        {
            clearedCauses.push_back(*result.soloCleared);
            soloed.clear(); // como EngineImpl::pumpAudio
        }
    }

    bool pumpUntil(const std::function<bool()>& done, std::chrono::milliseconds timeout = std::chrono::seconds(10))
    {
        const auto deadline = Clock::now() + timeout;
        while (true)
        {
            pump();
            if (done())
                return true;
            if (Clock::now() >= deadline)
                return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    [[nodiscard]] std::size_t count(const std::string& code) const
    {
        return static_cast<std::size_t>(
            std::count_if(notices.begin(), notices.end(), [&](const Notice& n) { return n.code == code; }));
    }

    audio_detail::ScopedJuceRuntime juce; ///< primero: el hilo del test es el de mensajes de JUCE
    testing::FaultyCatalog catalog{std::make_shared<testing::FaultPlan>()};
    SessionModel session;
    std::vector<ChannelId> soloed;
    std::vector<Notice> notices;
    std::vector<std::string> clearedCauses; ///< `soloCleared` recibidos
    LossyEngine* engine = nullptr;          ///< prestado: lo posee el host
    std::unique_ptr<AudioHost> host;
};
} // namespace

TEST_CASE("ws271 device lost with retry does not clear the solos", "[ws271][audio][listen]")
{
    // Cierre de a1 y WS-271 §2 R1 (nota del punto 24). Una pérdida del dispositivo con reintento automático no cambia
    // el dispositivo con el que se juzga la escucha (AudioHost sólo avisa `audio.deviceLost`; la fase sigue `Open`):
    // los solos siguen puestos y suenan por la escucha, y no sale `soloCleared` ni al perderse ni al volver.
    // `deviceChanged` queda para cuando cambia el dispositivo, no se pudo abrir o abre sin esas salidas.
    LossHost e;
    REQUIRE(e.pumpUntil(
        [&]
        {
            return e.host->runtime().status.state == EngineState::Running &&
                   e.host->listenStatus().state == ListenState::Ok;
        }));
    e.soloed = {ChannelId{1}};
    for (int i = 0; i < 5; ++i)
        e.pump();
    REQUIRE(e.engine != nullptr);
    REQUIRE(e.host->soloRouting() == SoloRouting::Listen);
    REQUIRE(e.clearedCauses.empty());
    e.notices.clear();

    // La pérdida: el estado del dispositivo pasa a DeviceLost y el listener avisa.
    e.engine->setLost(true);
    REQUIRE(e.pumpUntil([&] { return e.count("audio.deviceLost") > 0; }));
    for (int i = 0; i < 30; ++i) // el motor reintenta durante un rato
    {
        e.pump();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const auto lost =
        std::find_if(e.notices.begin(), e.notices.end(), [](const Notice& n) { return n.code == "audio.deviceLost"; });
    REQUIRE(lost != e.notices.end());
    CHECK(lost->level == NoticeLevel::Warning);
    CHECK(lost->message == "Se perdió el dispositivo de audio: ws271 el dispositivo se perdió. El motor lo reintenta.");
    CHECK(lost->args ==
          R"({"reason":"ws271 el dispositivo se perdió"})"); // WS-334 (3a): el texto de un test, sin forma propia
    CHECK(e.count("audio.deviceLost") == 1);
    CHECK(e.clearedCauses.empty());
    CHECK(e.soloed == std::vector<ChannelId>{ChannelId{1}});
    CHECK(e.host->soloRouting() == SoloRouting::Listen);
    CHECK(e.host->listenStatus().state == ListenState::Ok);
    WARN("pérdida: audio.deviceLost = " << e.count("audio.deviceLost") << ", soloCleared recibidos = "
                                        << e.clearedCauses.size() << ", solos = " << e.soloed.size()
                                        << ", destino de los solos = " << toString(e.host->soloRouting()));

    // La vuelta: el motor reabrió.
    e.engine->setLost(false);
    REQUIRE(e.pumpUntil([&] { return e.count("audio.deviceRestored") > 0; }));
    for (int i = 0; i < 30; ++i)
    {
        e.pump();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(e.count("audio.deviceRestored") == 1);
    CHECK(e.clearedCauses.empty());
    CHECK(e.soloed == std::vector<ChannelId>{ChannelId{1}});
    CHECK(e.host->soloRouting() == SoloRouting::Listen);
    WARN("vuelta: audio.deviceRestored = " << e.count("audio.deviceRestored") << ", soloCleared recibidos = "
                                           << e.clearedCauses.size() << ", solos = " << e.soloed.size()
                                           << ", destino de los solos = " << toString(e.host->soloRouting()));
}
