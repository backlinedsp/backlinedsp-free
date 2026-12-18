// WS-039 (a): ProtocolRackSource contra el motor real en el propio proceso (createEngine con carpeta de datos temporal
// y puertos propios, patron de WS-025) y contra un servidor de mentira para los medidores, que el motor sin audio no
// emite. Sin ventanas, sin dispositivos de audio ni entrada simulada. ASCII en los nombres de los casos
// (ctest/Windows).

#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "backlinedsp/ui/rack/RackLogic.h"
#include "protocol/ProtocolServerImpl.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <random>
#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;

namespace
{
/// Puertos propios (fuera de 9470-9479 y de los de los demas tests): base al azar por proceso, 10 por motor.
std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

/// Motor real + fuente conectada. `client` de TestEngine hace de "otro cliente" (otra UI, el remoto, MIDI...).
struct Fixture
{
    explicit Fixture(const SessionModel& session = routingSession(),
                     const std::function<void(EngineOptions&)>& tweak = {})
        : engine(session,
                 [&](EngineOptions& options)
                 {
                     options.firstPort = nextPort();
                     options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
                     if (tweak)
                         tweak(options);
                 })
    {
        source.setListener([this](const RackChange& change) { changes.push_back(change); });
        source.setOutcomeListener([this](const CommandOutcome& outcome) { outcomes.push_back(outcome); });
        source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
        REQUIRE(waitFor([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }));
    }

    /// Hace de bucle de UI: update() a ~100 Hz hasta que `done()` o pasa el plazo.
    template <typename Pred> bool waitFor(Pred done, std::chrono::milliseconds timeout = 10000ms)
    {
        return backlinedsp::testing::waitUntil(
                   done,
                   [&]
                   {
                       clock += 0.01;
                       source.update(clock);
                   },
                   timeout)
            .ok;
    }

    const CommandOutcome* outcomeOf(const std::string& type) const
    {
        for (auto it = outcomes.rbegin(); it != outcomes.rend(); ++it)
            if (it->type == type)
                return &*it;
        return nullptr;
    }

    /// Espera el resultado del motor para el ultimo comando de `type` enviado desde ahora.
    const CommandOutcome* nextOutcome(const std::string& type, std::size_t alreadySeen)
    {
        const auto count = [&]
        {
            return static_cast<std::size_t>(
                std::count_if(outcomes.begin(), outcomes.end(), [&](const auto& o) { return o.type == type; }));
        };
        if (!waitFor([&] { return count() > alreadySeen; }))
            return nullptr;
        return outcomeOf(type);
    }

    std::size_t seen(const std::string& type) const
    {
        return static_cast<std::size_t>(
            std::count_if(outcomes.begin(), outcomes.end(), [&](const auto& o) { return o.type == type; }));
    }

    const ChannelView& channel(std::uint32_t id) const
    {
        for (const auto& c : source.state().channels)
            if (c.id.value == id)
                return c;
        FAIL("canal inexistente en el estado");
        return source.state().channels.front();
    }

    bool anyChange(const std::function<bool(const RackChange&)>& test) const
    {
        return std::any_of(changes.begin(), changes.end(), test);
    }

    TestEngine engine;
    ProtocolRackSource source;
    double clock = 0.0;
    std::vector<RackChange> changes;
    std::vector<CommandOutcome> outcomes;
};

bool contains(const std::vector<ChannelId>& list, std::uint32_t id)
{
    return std::find(list.begin(), list.end(), ChannelId{id}) != list.end();
}
} // namespace

TEST_CASE("ws039 source: connecting gives the RackState of the example session", "[ws039][source]")
{
    Fixture f;
    const auto& s = f.source.state();
    CHECK(f.source.isConnected());
    CHECK(f.source.product() == "BacklineDSP Test");
    CHECK(f.source.revision() > 0);
    CHECK(s.showName == "ws025"); // WS-249: el nombre del archivo, no el de dentro (Bar La Ruta - viernes)
    REQUIRE(s.channels.size() == 5);
    CHECK(f.channel(1).name == "Voz principal");
    CHECK(f.channel(3).gainDb == -3.0f);
    CHECK(f.channel(4).mute);
    CHECK(f.channel(5).bus);
    REQUIRE(f.channel(1).slots.size() == 2);
    CHECK(f.channel(1).slots[0].id == PluginId{1});
    CHECK(f.channel(1).slots[0].format == "CLAP");
    CHECK(f.channel(1).slots[1].format == "VST3");
    REQUIRE(s.snapshots.size() == 1);
    CHECK(s.snapshots[0].id == SnapshotId{1});
    CHECK(s.activeSnapshotIndex == 0);
    REQUIRE(s.snapshots[0].trigger.has_value());
    CHECK(s.snapshots[0].trigger->program == 0);
    CHECK_FALSE(s.showMode);
    CHECK_FALSE(s.isFreeEdition); // el motor de prueba corre sin limites
    CHECK(s.connection == ConnectionStatus::Connected);
    CHECK(f.source.chainState(ChannelId{1}).valid);
    CHECK_FALSE(f.source.chainState(ChannelId{77}).valid);
    // La primera entrega avisa de todo para que la vista pinte desde cero.
    REQUIRE_FALSE(f.changes.empty());
    CHECK(f.changes.front().top);
    CHECK(f.changes.front().channels.size() == 5);
    CHECK(f.changes.front().snapshots);
}

TEST_CASE("ws039 source: setMute is optimistic only in the result; the state waits for the delta", "[ws039][source]")
{
    Fixture f;
    f.changes.clear();
    REQUIRE(f.source.setMute(ChannelId{2}, true) == CommandResult::Ok);
    CHECK_FALSE(f.channel(2).mute); // sin delta todavia: la UI solo pinta lo confirmado
    REQUIRE(f.waitFor([&] { return f.channel(2).mute; }));
    CHECK(f.anyChange([](const RackChange& c) { return contains(c.channels, 2); }));
    const auto* outcome = f.nextOutcome("channel.set", 0);
    REQUIRE(outcome != nullptr);
    CHECK(outcome->result == CommandResult::Ok);
    CHECK(outcome->errorCode.empty());
    CHECK(f.source.setMute(ChannelId{2}, true) == CommandResult::NoChange);
    CHECK(f.source.setMute(ChannelId{99}, true) == CommandResult::NotFound);
}

TEST_CASE("ws039 source: the outcome never overtakes the state it caused", "[ws039][source]")
{
    Fixture f;
    bool muteSeenInOutcome = false;
    // WS-240: sólo el resultado de channel.set decide; antes cualquier otro resultado o aviso posterior (p. ej. un
    // "notice" del motor) volvía a poner la marca a false y el test esperaba hasta el plazo con el orden bien.
    f.source.setOutcomeListener(
        [&](const CommandOutcome& outcome)
        {
            if (outcome.type == "channel.set")
                muteSeenInOutcome = f.channel(2).mute;
        });
    REQUIRE(f.source.setMute(ChannelId{2}, true) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return muteSeenInOutcome; }));
}

TEST_CASE("ws039 source: trim is clamped to the meter range and sent as dB", "[ws039][source]")
{
    Fixture f;
    REQUIRE(f.source.setTrimDb(ChannelId{3}, -10.0f) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return f.channel(3).gainDb == -10.0f; }));
    REQUIRE(f.source.setTrimDb(ChannelId{3}, 20.0f) == CommandResult::Ok); // pasa de +6: se limita
    REQUIRE(f.waitFor([&] { return f.channel(3).gainDb == 6.0f; }));
    CHECK(f.source.setTrimDb(ChannelId{3}, 6.0f) == CommandResult::NoChange);
}

TEST_CASE("ws039 source: bypass of one plugin and of a whole chain", "[ws039][source]")
{
    Fixture f;
    REQUIRE(f.source.setBypass(PluginId{1}, true) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return f.channel(1).slots[0].bypass; }));
    CHECK_FALSE(f.channel(1).slots[1].bypass);
    REQUIRE(f.source.setChainBypass(ChannelId{1}, true) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return f.channel(1).slots[1].bypass; }));
    CHECK(f.source.setChainBypass(ChannelId{1}, true) == CommandResult::NoChange);
    REQUIRE(f.source.setChainBypass(ChannelId{1}, false) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return !f.channel(1).slots[0].bypass && !f.channel(1).slots[1].bypass; }));
    CHECK(f.source.setBypass(PluginId{99}, true) == CommandResult::NotFound);
    CHECK(f.source.setChainBypass(ChannelId{99}, true) == CommandResult::NotFound);
}

TEST_CASE("ws039 source: save, recall, rename, trigger and delete a snapshot", "[ws039][source]")
{
    Fixture f;
    REQUIRE(f.source.saveSnapshot("") == CommandResult::Ok); // nombre vacio: la fuente pone el por defecto de la UI,
                                                             // "Cue N" (el motor pone "Cue N" si llega sin nombre)
    REQUIRE(f.waitFor([&] { return f.source.state().snapshots.size() == 2; }));
    const auto saved = f.source.state().snapshots[1].id;
    CHECK(f.source.state().snapshots[1].name == "Cue 2");
    CHECK(f.source.state().activeSnapshotIndex == 1);
    const auto* saveOutcome = f.nextOutcome("snapshot.save", 0);
    REQUIRE(saveOutcome != nullptr);
    CHECK(saveOutcome->data.find("snapshotId") != std::string::npos);

    // Se captura con ch2 sin mute; se silencia y el recall lo devuelve.
    REQUIRE(f.source.setMute(ChannelId{2}, true) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return f.channel(2).mute; }));
    REQUIRE(f.source.recallSnapshot(saved) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return !f.channel(2).mute; }));

    REQUIRE(f.source.renameSnapshot(saved, "Cierre") == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return f.source.state().snapshots[1].name == "Cierre"; }));
    CHECK(f.source.renameSnapshot(saved, "Cierre") == CommandResult::NoChange);
    CHECK(f.source.renameSnapshot(saved, "") == CommandResult::Invalid);

    REQUIRE(f.source.setSnapshotTrigger(saved, MidiProgramChange{3, 9}) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return f.source.state().snapshots[1].trigger.has_value(); }));
    CHECK(f.source.state().snapshots[1].trigger->channel == 3);
    CHECK(f.source.setSnapshotTrigger(saved, MidiProgramChange{17, 0}) == CommandResult::Invalid);

    REQUIRE(f.source.updateSnapshot(saved) == CommandResult::Ok);
    REQUIRE(f.source.stepSnapshot(-1) == CommandResult::Ok); // de sn2 (activo) a sn1
    REQUIRE(f.waitFor([&] { return f.source.state().activeSnapshotIndex == 0; }));
    CHECK(f.source.stepSnapshot(-1) == CommandResult::NoChange);

    REQUIRE(f.source.deleteSnapshot(saved) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return f.source.state().snapshots.size() == 1; }));
    CHECK(f.source.recallSnapshot(saved) == CommandResult::NotFound);
    CHECK(f.source.updateSnapshot(SnapshotId{99}) == CommandResult::NotFound);
}

TEST_CASE("ws039 source: show mode locks the commands that change the rack, locally and in the engine",
          "[ws039][source]")
{
    Fixture f;
    REQUIRE(f.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return f.source.state().showMode; }));
    CHECK(f.source.setShowMode(true) == CommandResult::NoChange);

    CHECK(f.source.removePlugin(PluginId{1}) == CommandResult::Locked);
    CHECK(f.source.movePlugin(PluginId{1}, ChannelId{2}, 0) == CommandResult::Locked);
    CHECK(f.source.deleteSnapshot(SnapshotId{1}) == CommandResult::Locked);
    CHECK(f.source.addChannel("Nuevo") == CommandResult::Locked);
    CHECK(f.source.connect(ChannelId{1}, {EndpointKind::In, 0}, {EndpointKind::Plugin, 2}, InputPort::Main) ==
          CommandResult::Locked);
    CHECK(f.source.changeDevice("Otro") == CommandResult::Locked);
    // Siguen operativos: mute, recall y niveles.
    CHECK(f.source.setMute(ChannelId{2}, true) == CommandResult::Ok);
    CHECK(f.source.recallSnapshot(SnapshotId{1}) == CommandResult::Ok);

    REQUIRE(f.source.setShowMode(false) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return !f.source.state().showMode; }));
    CHECK(f.source.removePlugin(PluginId{99}) == CommandResult::NotFound);
}

TEST_CASE("ws039 source: a lock the engine knows before the UI does comes back as Locked in the outcome",
          "[ws039][source]")
{
    Fixture f;
    // Otro cliente activa el modo SHOW; la fuente aun no ha hecho update(), asi que su estado local esta atrasado.
    REQUIRE(f.engine.call(ShowSet{true}).ok);
    REQUIRE(f.source.removePlugin(PluginId{1}) == CommandResult::Ok);
    const auto* outcome = f.nextOutcome("plugin.remove", 0);
    REQUIRE(outcome != nullptr);
    CHECK(outcome->result == CommandResult::Locked);
    CHECK(outcome->errorCode == "show.locked");
    CHECK_FALSE(outcome->message.empty());
    CHECK(f.channel(1).slots.size() == 2); // nada cambio
    REQUIRE(f.waitFor([&] { return f.source.state().showMode; }));
}

TEST_CASE("ws039 source: routing.connect changes the shape and chainState follows", "[ws039][source]")
{
    Fixture f;
    CHECK(f.channel(1).shape == ChannelShape::Linear);
    REQUIRE(f.source.connect(ChannelId{1}, {EndpointKind::In, 0}, {EndpointKind::Plugin, 2}, InputPort::Main) ==
            CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return f.channel(1).shape == ChannelShape::Parallel; }));
    CHECK(f.channel(1).shapeReason == "ramas en paralelo");
    CHECK(f.anyChange([](const RackChange& c) { return contains(c.chains, 1); }));
    const auto chain = f.source.chainState(ChannelId{1});
    CHECK(chain.freeForm);
    CHECK(chain.shape == ChannelShape::Parallel);
    CHECK_FALSE(chain.canReturnToLinear);
    const auto plugins = std::count_if(chain.nodes.begin(), chain.nodes.end(),
                                       [](const ChainNodeView& n) { return n.kind == ChainNodeKind::Plugin; });
    CHECK(plugins == 2);

    // Repetirla: el modelo local ya la tiene.
    CHECK(f.source.connect(ChannelId{1}, {EndpointKind::In, 0}, {EndpointKind::Plugin, 2}, InputPort::Main) ==
          CommandResult::NoChange);
    // Un grafo no vuelve a cadena y no se reordena desde el Rack.
    CHECK(f.source.toLinear(ChannelId{1}) == CommandResult::Invalid);
    CHECK(f.source.movePlugin(PluginId{1}, ChannelId{1}, 2) == CommandResult::Invalid);
    // Extremo inexistente y direccion imposible se detectan sin viaje al motor.
    CHECK(f.source.connect(ChannelId{1}, {EndpointKind::In, 0}, {EndpointKind::Plugin, 9}, InputPort::Main) ==
          CommandResult::NotFound);
    CHECK(f.source.connect(ChannelId{1}, {EndpointKind::Trim, 0}, {EndpointKind::Plugin, 1}, InputPort::Main) ==
          CommandResult::Invalid);
}

TEST_CASE("ws039 source: a cycle is refused by the engine and reported as Invalid with its code", "[ws039][source]")
{
    Fixture f;
    // El Rack no ve el ciclo: pl2 -> pl1 cierra pl1 -> pl2 -> pl1. Lo decide el motor.
    REQUIRE(f.source.connect(ChannelId{1}, {EndpointKind::Plugin, 2}, {EndpointKind::Plugin, 1}, InputPort::Main) ==
            CommandResult::Ok);
    const auto* outcome = f.nextOutcome("routing.connect", 0);
    REQUIRE(outcome != nullptr);
    CHECK(outcome->result == CommandResult::Invalid);
    CHECK(outcome->errorCode == "routing.cycle");
    CHECK(f.channel(1).shape == ChannelShape::Linear);
}

TEST_CASE("ws039 source: buses, sends and levels", "[ws039][source]")
{
    Fixture f;
    REQUIRE(f.source.addBus("Bus X", 2) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return f.source.state().channels.size() == 6; }));
    CHECK(f.channel(6).bus);
    CHECK(f.channel(6).out == std::vector<int>{1, 2});
    CHECK(f.source.addBus("", 2) == CommandResult::Invalid);
    CHECK(f.source.addBus("Mono raro", 3) == CommandResult::Invalid);

    REQUIRE(f.source.addSend(ChannelId{1}, SendTarget::toBus(ChannelId{5}), false) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return !f.channel(1).sends.empty(); }));
    CHECK(f.channel(1).sends[0].text.find("Bus reverb") != std::string::npos);
    const auto node = f.channel(1).sends[0].id;
    CHECK(f.anyChange([](const RackChange& c) { return contains(c.chains, 5); })); // el bus dibuja el envio que recibe

    REQUIRE(f.source.setSendLevel(ChannelId{1}, node, -6.0f, false) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return f.source.chainState(ChannelId{1}).findSend(node)->gainDb == -6.0f; }));
    CHECK(f.source.setSendLevel(ChannelId{1}, node, -6.0f, false) == CommandResult::NoChange);

    REQUIRE(f.source.addSend(ChannelId{2}, SendTarget::toSidechain(PluginId{2}), true) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return !f.channel(2).sends.empty(); }));
    REQUIRE(f.waitFor([&] { return f.channel(1).slots[1].scBadge.size() > 0; })); // "SC <- ch2" en el plugin destino

    REQUIRE(f.source.removeSend(ChannelId{1}, node) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return f.channel(1).sends.empty(); }));
    CHECK(f.source.removeSend(ChannelId{1}, node) == CommandResult::NotFound);
    CHECK(f.source.addSend(ChannelId{1}, SendTarget::toBus(ChannelId{2}), false) ==
          CommandResult::Invalid); // no es bus
    CHECK(f.source.addSend(ChannelId{1}, SendTarget{}, false) == CommandResult::Invalid);

    REQUIRE(f.source.addSumNode(ChannelId{3}) == CommandResult::Ok);
    REQUIRE(f.waitFor(
        [&]
        { return !f.source.chainState(ChannelId{3}).nodes.empty() && f.source.chainState(ChannelId{3}).freeForm; }));
}

TEST_CASE("ws039 source: moving and removing plugins", "[ws039][source]")
{
    Fixture f;
    REQUIRE(f.source.movePlugin(PluginId{1}, ChannelId{1}, 2) == CommandResult::Ok); // al final de la misma cadena
    REQUIRE(f.waitFor([&] { return f.channel(1).slots[0].id == PluginId{2}; }));
    CHECK(f.channel(1).slots[1].id == PluginId{1});
    CHECK(f.source.movePlugin(PluginId{1}, ChannelId{1}, 2) == CommandResult::NoChange);
    CHECK(f.source.movePlugin(PluginId{1}, ChannelId{1}, 7) == CommandResult::Invalid);
    CHECK(f.source.movePlugin(PluginId{1}, ChannelId{99}, 0) == CommandResult::NotFound);

    REQUIRE(f.source.movePlugin(PluginId{2}, ChannelId{2}, 0) == CommandResult::Ok); // a otro canal
    REQUIRE(f.waitFor([&] { return f.channel(2).slots.size() == 1; }));
    CHECK(f.channel(2).slots[0].id == PluginId{2});
    CHECK(f.channel(1).slots.size() == 1);

    REQUIRE(f.source.removePlugin(PluginId{1}) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return f.channel(1).slots.empty(); }));
    CHECK(f.anyChange([](const RackChange& c) { return c.usage; }));
    CHECK(f.source.state().usage.pluginInstances.used == 1);
}

TEST_CASE("ws039 source: a linear channel with explicit routing is made linear before moving a plugin",
          "[ws039][source]")
{
    Fixture f;
    // Pasa ch1 a forma libre con un cable que sigue siendo una cadena (in -> pl1 -> pl2 -> pre ya existe implicito).
    REQUIRE(f.engine.call(RoutingAddNode{ChannelId{1}, HostNodeKind::Sum}).ok);
    REQUIRE(f.engine.call(RoutingRemoveNode{ChannelId{1}, makeNodeId(NodeSpace::Host, 1)}).ok);
    REQUIRE(f.waitFor(
        [&] { return f.source.chainState(ChannelId{1}).freeForm && f.channel(1).shape == ChannelShape::Linear; }));
    REQUIRE(f.source.movePlugin(PluginId{2}, ChannelId{1}, 0) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return f.channel(1).slots[0].id == PluginId{2}; }));
    const auto* toLinear = f.outcomeOf("routing.toLinear");
    REQUIRE(toLinear != nullptr);
    CHECK(toLinear->result == CommandResult::Ok);
}

TEST_CASE("ws039 source: an external client's delta shows up in RackState and RackChange", "[ws039][source]")
{
    Fixture f;
    f.changes.clear();
    ChannelSet set;
    set.channelId = ChannelId{1};
    set.gainDb = -9.0f;
    set.name = "Voz del otro";
    REQUIRE(f.engine.call(set).ok);
    REQUIRE(f.waitFor([&] { return f.channel(1).gainDb == -9.0f; }));
    CHECK(f.channel(1).name == "Voz del otro");
    REQUIRE_FALSE(f.changes.empty());
    CHECK(f.anyChange([](const RackChange& c) { return contains(c.channels, 1) && contains(c.chains, 1); }));
    CHECK_FALSE(f.anyChange([](const RackChange& c) { return contains(c.channels, 2); })); // solo lo que cambio
    CHECK(f.outcomes.empty()); // y la fuente no recibe como suya la respuesta de otro cliente

    f.changes.clear();
    REQUIRE(f.engine.call(PluginRename{PluginId{1}, "EQ nuevo"}).ok);
    REQUIRE(f.waitFor([&] { return f.channel(1).slots[0].label == "EQ nuevo"; }));
    CHECK(f.anyChange([](const RackChange& c) { return contains(c.channels, 1); }));
}

TEST_CASE("ws039 source: channels and patch", "[ws039][source]")
{
    Fixture f;
    REQUIRE(f.source.addChannel("Guitarra") == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return f.source.state().channels.size() == 6; }));
    CHECK(f.channel(6).name == "Guitarra");
    // WS-196: el motor de prueba no abre dispositivo (no publica entradas): el canal nace sin entrada y con la salida
    // principal de los demás, en vez de «la del mismo número» ({6}), que en un 2x2 cerraba la app (beta.12).
    CHECK(f.channel(6).in.empty());
    CHECK(f.channel(6).out == std::vector<int>{1});
    CHECK(f.source.addChannel("") == CommandResult::Invalid);

    REQUIRE(f.source.setPatchInput(ChannelId{2}, 5, true) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return f.channel(2).in.size() == 2; }));
    CHECK(f.channel(2).in.back() == 5);
    CHECK(f.source.setPatchInput(ChannelId{2}, 5, true) == CommandResult::NoChange);
    REQUIRE(f.source.setPatchOutput(ChannelId{2}, 2, false) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return f.channel(2).out.empty(); }));
    CHECK(f.source.setPatchInput(ChannelId{2}, 0, true) == CommandResult::Invalid);
    CHECK(f.source.setPatchInput(ChannelId{99}, 1, true) == CommandResult::NotFound);
}

// Limites de referencia (4/5/1) inyectados; la Free real (sin tope) se prueba en [ws187].
TEST_CASE("ws039 source: Free limits are shown and the channel limit is answered without a round trip",
          "[ws039][source]")
{
    Fixture f(routingSession(), [](EngineOptions& options) { options.limits = kReferenceLimits; });
    const auto& s = f.source.state();
    CHECK(s.isFreeEdition);
    CHECK(s.limits == kReferenceLimits);
    CHECK(s.usage.channels.used == 4);
    CHECK(s.usage.channels.max == 4);
    CHECK(s.usage.pluginInstances.max == 5);
    CHECK(f.channel(1).active);
    CHECK_FALSE(f.channel(5).active); // el quinto canal existe pero esta en gris
    CHECK(freeIndicatorText(s).find("4/4") != std::string::npos);
    CHECK(f.source.addChannel("Sexto") == CommandResult::LimitReached);
    CHECK(f.source.addBus("Bus", 2) == CommandResult::LimitReached);
}

TEST_CASE("ws039 source: device commands reach the engine and its refusal is reported", "[ws039][source]")
{
    Fixture f;
    CHECK(f.source.state().io.engine == EngineState::Closed); // el motor de prueba no abre dispositivos
    CHECK(f.source.audioDevices().empty());
    REQUIRE(f.source.changeDevice("Interfaz X") == CommandResult::Ok);
    const auto* outcome = f.nextOutcome("audio.setDevice", 0);
    REQUIRE(outcome != nullptr);
    // WS-060 (a): sin audio el motor se niega con un fallo real de dispositivo (ya no hay "Pendiente de motor").
    CHECK(outcome->result == CommandResult::Invalid);
    CHECK(outcome->errorCode == "audio.deviceFailed");
    CHECK_FALSE(outcome->message.empty());
    CHECK(outcome->message.find("Pendiente de motor") == std::string::npos);

    AudioDeviceInfo device;
    device.backend = "ASIO";
    device.name = "Volt";
    device.sampleRates = {44100.0, 48000.0};
    device.bufferSizes = {64, 128};
    device.defaultSampleRate = 48000.0;
    device.defaultBufferSize = 64;
    REQUIRE(f.source.selectAudioDevice(device) == CommandResult::Ok);
    REQUIRE(f.nextOutcome("audio.setDevice", 1) != nullptr);
    AudioDeviceInfo empty;
    empty.name = "Sin tasas";
    CHECK(f.source.selectAudioDevice(empty) == CommandResult::Invalid);
    // Sin listas de tasas y buffers del dispositivo activo no hay nada que elegir.
    CHECK(f.source.setSampleRate(96000.0) == CommandResult::Invalid);
    CHECK(f.source.setBufferSize(128) == CommandResult::Invalid);
}

TEST_CASE("ws039 source: methods without a protocol command answer Unsupported (WS-039 c)", "[ws039][source]")
{
    // WS-025 (b) cerro los huecos de solo, copiar, color y xruns y WS-054 (b) el del loopback; queda anadir por
    // etiqueta.
    Fixture f;
    CHECK(f.source.addPlugin(ChannelId{1}, "EQ") == CommandResult::Unsupported);
    // Pero el id inexistente se sigue diciendo antes que el hueco.
    CHECK(f.source.addPlugin(ChannelId{99}, "EQ") == CommandResult::NotFound);
    CHECK(f.source.copyPlugin(PluginId{99}, ChannelId{2}, 0) == CommandResult::NotFound);
    CHECK(f.source.setSnapshotColour(SnapshotId{99}, 0xFFE5534Bu) == CommandResult::NotFound);
    CHECK(f.source.setSolo(ChannelId{99}, true) == CommandResult::NotFound);
    // Y nada de esto llego al motor.
    CHECK(f.outcomes.empty());
}

TEST_CASE("ws025b source: solo, snapshot colour and key, plugin copy and resetXruns reach the engine",
          "[ws025b][source]")
{
    Fixture f;
    // Solo: estado de ejecucion del motor, publicado en channels.<id>.solo.
    REQUIRE(f.source.setSolo(ChannelId{2}, true) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return f.channel(2).solo; }));
    CHECK_FALSE(f.channel(1).solo);
    CHECK(f.source.setSolo(ChannelId{2}, true) == CommandResult::NoChange);
    REQUIRE(f.source.setSolo(ChannelId{2}, false) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return !f.channel(2).solo; }));

    // Color del snapshot: solo la paleta de ocho; el motor lo guarda como #RRGGBB y la fuente lo vuelve a leer.
    REQUIRE(f.source.setSnapshotColour(SnapshotId{1}, 0xFFE5534Bu) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return f.source.state().snapshots.at(0).colourArgb == 0xFFE5534Bu; }));
    CHECK(f.source.setSnapshotColour(SnapshotId{1}, 0xFFE5534Bu) == CommandResult::NoChange);
    CHECK(f.source.setSnapshotColour(SnapshotId{1}, 0x12345678u) == CommandResult::Invalid);

    // Tecla del snapshot.
    REQUIRE(f.source.setSnapshotKeyTrigger(SnapshotId{1}, "F5") == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return f.source.state().snapshots.at(0).keyTrigger == "F5"; }));
    CHECK(f.source.setSnapshotKeyTrigger(SnapshotId{1}, "F5") == CommandResult::NoChange);
    CHECK(f.source.setSnapshotKeyTrigger(SnapshotId{99}, "F5") == CommandResult::NotFound);

    // Copiar pl1 (canal 1) al canal 2: un plugin mas, con su estado.
    const auto before = f.source.state().usage.pluginInstances.used;
    REQUIRE(f.source.copyPlugin(PluginId{1}, ChannelId{2}, 0) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return f.channel(2).slots.size() == 1; }));
    CHECK(f.source.state().usage.pluginInstances.used == before + 1);
    CHECK(f.channel(2).slots[0].id != PluginId{1});

    // Reiniciar xruns: ok aunque el motor aun no tenga audio.
    const auto xruns = f.seen("audio.resetXruns");
    REQUIRE(f.source.resetXruns() == CommandResult::Ok);
    const auto* outcome = f.nextOutcome("audio.resetXruns", xruns);
    REQUIRE(outcome != nullptr);
    CHECK(outcome->result == CommandResult::Ok);
}

TEST_CASE("ws039 source: update never waits for the network", "[ws039][source][perf]")
{
    Fixture f;
    // El motor deja de atender: sus comandos no se contestan y el socket sigue abierto.
    f.engine.pumper.reset();

    using Clock = std::chrono::steady_clock;
    const auto t0 = Clock::now();
    CHECK(f.source.setMute(ChannelId{2}, true) == CommandResult::Ok);
    CHECK(f.source.saveSnapshot("x") == CommandResult::Ok);
    CHECK(f.source.connect(ChannelId{1}, {EndpointKind::In, 0}, {EndpointKind::Plugin, 2}, InputPort::Main) ==
          CommandResult::Ok);
    const auto commandsMs = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    CHECK(commandsMs < 250.0);

    std::vector<double> durations;
    for (int i = 0; i < 300; ++i)
    {
        const auto start = Clock::now();
        f.clock += 0.01;
        f.source.update(f.clock);
        durations.push_back(std::chrono::duration<double, std::milli>(Clock::now() - start).count());
        std::this_thread::sleep_for(1ms);
    }
    std::sort(durations.begin(), durations.end());
    CHECK(durations.back() < 250.0);              // CA3: nunca mas de 250 ms
    CHECK(durations[durations.size() / 2] < 2.0); // y lo normal, bajo 2 ms
    CHECK_FALSE(f.channel(2).mute);               // sin respuesta no hay cambio

    // Al volver el motor se ejecuta lo encolado y llegan las respuestas.
    f.engine.pumper = std::make_unique<PumpThread>([&f] { f.engine.engine->pump(); });
    REQUIRE(
        f.waitFor([&] { return f.channel(2).mute && f.seen("snapshot.save") == 1 && f.seen("routing.connect") == 1; }));
}

TEST_CASE("ws039 source: dropping and restoring the engine goes through reconnecting", "[ws039][source]")
{
    DataDirGuard dataDir;
    auto inbox = std::make_shared<MidiInbox>(256);
    const auto file = dataDir.path / "ws039.wstage";
    REQUIRE(saveSessionFile(file, routingSession(), false).ok);
    const auto firstPort = nextPort();

    std::unique_ptr<Engine> engine;
    std::unique_ptr<PumpThread> pumper;
    const auto startEngine = [&]
    {
        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = file;
        options.firstPort = firstPort;
        options.lastPort = static_cast<std::uint16_t>(firstPort + 4);
        options.recoverAutosave = false;
        options.autosave = false;
        options.midiInbox = inbox;
        options.limits = EditionLimits{};
        engine = createEngine(options);
        REQUIRE(engine->start().ok);
        pumper = std::make_unique<PumpThread>([&engine] { engine->pump(); });
    };
    const auto stopEngine = [&]
    {
        pumper.reset();
        engine->stop();
        engine.reset();
    };

    ProtocolRackSource source;
    std::vector<RackChange> changes;
    source.setListener([&](const RackChange& change) { changes.push_back(change); });
    double clock = 0.0;
    const auto waitFor = [&](auto done)
    {
        const auto deadline = std::chrono::steady_clock::now() + 10s;
        while (std::chrono::steady_clock::now() < deadline)
        {
            clock += 0.01;
            source.update(clock);
            if (done())
                return true;
            std::this_thread::sleep_for(2ms);
        }
        return false;
    };

    // El motor arranca despues que la UI: la fuente espera y conecta sola.
    CHECK(source.state().connection == ConnectionStatus::Reconnecting);
    source.connectToDiscovered();
    std::this_thread::sleep_for(150ms);
    startEngine();
    REQUIRE(waitFor([&] { return source.state().connection == ConnectionStatus::Connected && source.hasState(); }));
    REQUIRE(source.state().channels.size() == 5);
    CHECK(source.setMute(ChannelId{2}, true) == CommandResult::Ok);
    REQUIRE(waitFor([&] { return source.state().channels[1].mute; }));

    // Cae el motor: la vista conserva lo ultimo, avisa y los comandos no se aceptan.
    changes.clear();
    stopEngine();
    REQUIRE(waitFor([&] { return source.state().connection == ConnectionStatus::Reconnecting; }));
    CHECK_FALSE(source.isConnected());
    CHECK(source.state().channels.size() == 5);
    CHECK(std::any_of(changes.begin(), changes.end(), [](const RackChange& c) { return c.top; }));
    CHECK(source.setMute(ChannelId{3}, true) == CommandResult::Invalid);
    CHECK(source.meters(ChannelId{1}).out.peakDb == kMinDb);

    // Vuelve (con otro token): se reconecta, recibe el estado nuevo y los comandos funcionan.
    startEngine();
    REQUIRE(waitFor([&] { return source.state().connection == ConnectionStatus::Connected; }));
    CHECK(source.isConnected());
    CHECK_FALSE(source.state().channels[1].mute); // el motor relanzado cargo la sesion guardada
    CHECK(source.setMute(ChannelId{3}, true) == CommandResult::Ok);
    REQUIRE(waitFor([&] { return source.state().channels[2].mute; }));

    source.disconnect();
    CHECK_FALSE(source.isConnected());
    stopEngine();
}

TEST_CASE("ws039 source: commands in flight when the link drops are failed, not forgotten", "[ws039][source]")
{
    auto f = std::make_unique<Fixture>();
    f->engine.pumper.reset(); // el comando sale pero no se contesta
    REQUIRE(f->source.setMute(ChannelId{2}, true) == CommandResult::Ok);
    std::this_thread::sleep_for(100ms); // que el hilo de red lo envie
    f->engine.engine->stop();           // y el motor cierra el socket
    REQUIRE(f->waitFor([&] { return f->source.state().connection != ConnectionStatus::Connected; }));
    const auto* outcome = f->outcomeOf("channel.set");
    REQUIRE(outcome != nullptr);
    CHECK(outcome->result == CommandResult::Invalid);
    CHECK(outcome->errorCode == "connection.lost");
    CHECK(outcome->message == "Se perdió la conexión con el motor antes de recibir la respuesta");
}

// ---- Medidores: el motor sin audio no los emite, asi que un servidor de mentira los envia
// ------------------------------

namespace
{
constexpr const char* kMeterToken = "tok-meters-0123456789";

class MeterHandler : public CommandHandler
{
public:
    std::variant<Welcome, ErrorInfo> onHello(const ClientInfo&, const Hello&) override
    {
        Welcome welcome;
        welcome.engineVersion = "test";
        welcome.product = "Fake";
        welcome.instanceId = "fake";
        welcome.limits = kReferenceLimits;
        return welcome;
    }
    Pong makePong(std::uint64_t seq) override
    {
        return Pong{seq, 1, 0};
    }
    StateFull makeStateFull() override
    {
        return StateFull{1, R"({"channelOrder":["ch1","ch2"],
            "channels":{"ch1":{"name":"A","kind":"input","in":[1],"out":[1],"gainDb":0.0,"mute":false,"chain":[]},
                        "ch2":{"name":"B","kind":"input","in":[2],"out":[2],"gainDb":0.0,"mute":false,"chain":[]}},
            "plugins":{},"snapshotOrder":[],"snapshots":{},"activeSnapshot":null,
            "engine":{"audio":{"state":"running","sampleRate":48000,"bufferSize":64,"cpuLoad":0.5},"showLocked":false},
            "session":{"name":"Meters"}})"};
    }
    void onCommand(const ClientInfo&, const CommandEnvelope& envelope, ReplyFn reply) override
    {
        Result result;
        result.requestId = envelope.requestId;
        result.ok = true;
        result.revision = 1;
        if (std::holds_alternative<AudioListDevices>(envelope.command))
            result.data = R"({"backends":[{"name":"ASIO","devices":[{"name":"Volt","inputNames":["In 1","In 2"],
                "outputNames":["Out 1"],"sampleRates":[48000],"bufferSizes":[64]}]}]})";
        reply(std::move(result));
    }
    void onDisconnected(const ClientInfo&, bool) override
    {
    }
};
} // namespace

TEST_CASE("ws039 source: meters arrive as dB per channel, with the patched input as the input meter",
          "[ws039][source][meters]")
{
    MeterHandler handler;
    ProtocolServerImpl server;
    ServerConfig config;
    config.firstPort = nextPort();
    config.lastPort = static_cast<std::uint16_t>(config.firstPort + 4);
    config.localToken = kMeterToken;
    config.instanceId = "fake";
    config.engineVersion = "test";
    const auto started = server.start(config, handler);
    REQUIRE(started.ok);

    MetersFrame frame;
    frame.readings = {
        {{MeterPoint::PhysicalInput, 1, 0}, 0.5f, 0.25f},
        {{MeterPoint::PhysicalInput, 2, 0}, 1.0f, 0.5f},
        {{MeterPoint::ChannelPost, 1, 0}, 0.25f, 0.1f},
        {{MeterPoint::ChannelPost, 1, 1}, 0.5f, 0.05f}, // el pico del canal es el mayor de sus lineas
    };
    std::atomic<bool> sending{true};
    auto last = std::chrono::steady_clock::now();
    PumpThread pumper(
        [&]
        {
            server.pump();
            if (sending && std::chrono::steady_clock::now() - last > 10ms)
            {
                last = std::chrono::steady_clock::now();
                ++frame.seq;
                server.sendMeters(frame); // desde el hilo que hace de main, como el motor
            }
        });

    ProtocolRackSource source;
    source.connect("127.0.0.1", started.port, kMeterToken);
    double clock = 0.0;
    const auto waitFor = [&](auto done)
    {
        const auto deadline = std::chrono::steady_clock::now() + 6s;
        while (std::chrono::steady_clock::now() < deadline)
        {
            clock += 0.01;
            source.update(clock);
            if (done())
                return true;
            std::this_thread::sleep_for(2ms);
        }
        return false;
    };
    REQUIRE(waitFor([&] { return source.meters(ChannelId{1}).out.peakDb > kMinDb + 1.0f; }));

    const auto m1 = source.meters(ChannelId{1});
    CHECK(m1.in.peakDb == Catch::Approx(-6.02f).margin(0.05)); // entrada fisica 1
    CHECK(m1.in.rmsDb == Catch::Approx(-12.04f).margin(0.05));
    CHECK(m1.out.peakDb == Catch::Approx(-6.02f).margin(0.05));
    CHECK(m1.out.rmsDb == Catch::Approx(-20.0f).margin(0.1)); // 0.1 de la linea 0
    const auto m2 = source.meters(ChannelId{2});
    REQUIRE(waitFor([&] { return source.meters(ChannelId{2}).in.peakDb > -1.0f; }));
    CHECK(source.meters(ChannelId{2}).in.peakDb ==
          Catch::Approx(0.0f).margin(0.5)); // con la caida de un update // entrada fisica 2
    CHECK(m2.out.peakDb == kMinDb);         // el canal 2 no tiene lectura
    CHECK(source.meters(ChannelId{77}).out.peakDb == kMinDb);
    CHECK(source.cpuPercent() == Catch::Approx(50.0f));

    // Sin mas lecturas el pico cae a 20 dB por segundo (como el mock) y no se queda pegado.
    sending = false;
    std::this_thread::sleep_for(100ms);
    for (int i = 0; i < 30; ++i)
    {
        clock += 0.2;
        source.update(clock);
    }
    CHECK(source.meters(ChannelId{1}).out.peakDb < -30.0f);
    CHECK(source.meters(ChannelId{1}).in.peakDb < -30.0f);

    // La respuesta de audio.listDevices llena las listas de la pantalla I/O cuando el dispositivo coincide.
    REQUIRE(waitFor([&] { return !source.audioDevices().empty(); }));
    CHECK(source.audioDevices()[0].name == "Volt");
    source.disconnect();
    pumper.stop();
    server.stop();
}

// ---- WS-032 (a): pantalla del plugin sobre el motor real
// -------------------------------------------------------------------

TEST_CASE("ws032 source: pluginDetail shows the parameters the engine publishes", "[ws032][source]")
{
    Fixture f;
    const auto detail = f.source.pluginDetail(PluginId{1});
    REQUIRE(detail.known);
    REQUIRE(detail.params.size() == 2);
    CHECK(detail.params[0].name == "Band 1 Frequency");
    CHECK(detail.params[0].value == Catch::Approx(0.4213f));
    CHECK(detail.params[0].text == "180 Hz");
    CHECK(detail.editor == EditorStatus::Closed);
    CHECK_FALSE(f.source.pluginDetail(PluginId{99}).known);
}

TEST_CASE("ws032 source: setParam sends param.set and the value comes back in a delta for that plugin only",
          "[ws032][source]")
{
    Fixture f;
    f.changes.clear();
    const ParamAddress address{PluginId{1}, ParamId{1}};
    REQUIRE(f.source.setParam(address, 0.7f) == CommandResult::Ok);
    CHECK(f.source.pluginDetail(PluginId{1}).params[0].value == Catch::Approx(0.4213f)); // aun no hay delta
    REQUIRE(f.waitFor([&] { return f.source.pluginDetail(PluginId{1}).params[0].value == Catch::Approx(0.7f); }));
    CHECK(f.anyChange([](const RackChange& c)
                      { return std::find(c.plugins.begin(), c.plugins.end(), PluginId{1}) != c.plugins.end(); }));
    CHECK_FALSE(f.anyChange([](const RackChange& c) { return c.top || !c.channels.empty(); }));
    const auto* outcome = f.nextOutcome("param.set", 0);
    REQUIRE(outcome != nullptr);
    CHECK(outcome->result == CommandResult::Ok);
    CHECK(f.source.setParam(address, 0.7f) == CommandResult::NoChange);
}

TEST_CASE("ws032 source: setParam and paramGesture reject unknown targets without a round trip", "[ws032][source]")
{
    Fixture f;
    CHECK(f.source.setParam({PluginId{99}, ParamId{1}}, 0.5f) == CommandResult::NotFound);
    CHECK(f.source.setParam({PluginId{1}, ParamId{99}}, 0.5f) == CommandResult::NotFound);
    CHECK(f.source.setParam({PluginId{1}, ParamId{1}}, std::nanf("")) == CommandResult::Invalid);
    CHECK(f.source.paramGesture({PluginId{99}, ParamId{1}}, GesturePhase::Begin) == CommandResult::NotFound);
    CHECK(f.source.paramGesture({PluginId{1}, ParamId{99}}, GesturePhase::Begin) == CommandResult::NotFound);
    CHECK(f.outcomes.empty());
}

TEST_CASE("ws032 source: param.gesture begin and end reach the engine and show as a gesture in the state",
          "[ws032][source]")
{
    Fixture f;
    const ParamAddress address{PluginId{1}, ParamId{2}};
    REQUIRE(f.source.paramGesture(address, GesturePhase::Begin) == CommandResult::Ok);
    const auto* begin = f.nextOutcome("param.gesture", 0);
    REQUIRE(begin != nullptr);
    CHECK(begin->result == CommandResult::Ok);
    REQUIRE(f.source.paramGesture(address, GesturePhase::End) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return f.seen("param.gesture") == 2; }));
    CHECK(f.outcomeOf("param.gesture")->result == CommandResult::Ok);
}

TEST_CASE(
    "ws032 source: editor.open carries bounds, display, fullscreen and focus, and the engine's refusal is translated",
    "[ws032][source]")
{
    Fixture f;
    EditorPlacement placement;
    placement.x = 1920;
    placement.y = 64;
    placement.width = 1280;
    placement.height = 736;
    placement.display = 1;
    placement.fullscreen = false;
    EditorFocus focus;
    focus.bringToFront = true;
    REQUIRE(f.source.openEditor(PluginId{1}, placement, focus) == CommandResult::Ok);
    const auto* outcome = f.nextOutcome("editor.open", 0);
    REQUIRE(outcome != nullptr);
    // Este rol del motor aun no tiene ventanas (WS-012 las trae al proceso del motor real): contesta plugin.noEditor.
    CHECK(outcome->result == CommandResult::Invalid);
    CHECK(outcome->errorCode == "plugin.noEditor");
    CHECK_FALSE(outcome->message.empty());
    CHECK(f.source.pluginDetail(PluginId{1}).editor == EditorStatus::Closed);
    CHECK(f.source.openEditor(PluginId{99}, placement, focus) == CommandResult::NotFound);
}

TEST_CASE("ws032 source: editor.show, hide and close are sent and refused by the same engine", "[ws032][source]")
{
    Fixture f;
    EditorFocus focus;
    REQUIRE(f.source.showEditor(PluginId{1}, focus) == CommandResult::Ok);
    REQUIRE(f.source.hideEditor(PluginId{1}) == CommandResult::Ok);
    REQUIRE(f.source.closeEditor(PluginId{1}) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return f.seen("editor.show") + f.seen("editor.hide") + f.seen("editor.close") == 3; }));
    CHECK(f.outcomeOf("editor.show")->errorCode == "plugin.noEditor");
    CHECK(f.outcomeOf("editor.hide")->errorCode == "plugin.noEditor");
    CHECK(f.outcomeOf("editor.close")->errorCode == "plugin.noEditor");
    CHECK(f.source.hideEditor(PluginId{99}) == CommandResult::NotFound);
}

TEST_CASE("ws032 source: plugin.replace changes the plugin and keeps its slot; show mode and bad refs are refused",
          "[ws032][source]")
{
    Fixture f;
    PluginRef ref;
    ref.format = PluginFormatId::Vst3;
    ref.uid = "00112233445566778899AABBCCDDEEFF";
    ref.name = "Otro";
    CHECK(f.source.replacePlugin(PluginId{99}, ref) == CommandResult::NotFound);
    CHECK(f.source.replacePlugin(PluginId{1}, PluginRef{}) == CommandResult::Invalid);
    REQUIRE(f.source.replacePlugin(PluginId{1}, ref) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return f.channel(1).slots[0].format == "VST3"; }));
    CHECK(f.channel(1).slots[0].id == PluginId{1});
    CHECK(f.channel(1).slots.size() == 2);
    CHECK(f.source.replacePlugin(PluginId{1}, ref) == CommandResult::NoChange);

    REQUIRE(f.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(f.waitFor([&] { return f.source.state().showMode; }));
    CHECK(f.source.replacePlugin(PluginId{2}, ref) == CommandResult::Locked);
    // Los parametros siguen operativos con el modo SHOW.
    CHECK(f.source.paramGesture({PluginId{2}, ParamId{1}}, GesturePhase::Begin) != CommandResult::Locked);
}

TEST_CASE("ws032b source: el rechazo de editor.open queda en el detalle del plugin y avisa a la pantalla",
          "[ws032b][source]")
{
    Fixture f;
    CHECK(f.source.pluginDetail(PluginId{1}).editorError.empty());
    REQUIRE(f.source.openEditor(PluginId{1}, EditorPlacement{}, EditorFocus{}) == CommandResult::Ok);
    const auto* outcome = f.nextOutcome("editor.open", 0);
    REQUIRE(outcome != nullptr);
    CHECK(outcome->plugin == PluginId{1}); // el resultado dice a que plugin iba
    CHECK(outcome->errorCode == "plugin.noEditor");
    const auto detail = f.source.pluginDetail(PluginId{1});
    CHECK(detail.editorError == outcome->message);
    CHECK_FALSE(detail.editorError.empty());
    CHECK(f.anyChange([](const RackChange& c)
                      { return std::find(c.plugins.begin(), c.plugins.end(), PluginId{1}) != c.plugins.end(); }));
    // Otro plugin no hereda el rechazo.
    CHECK(f.source.pluginDetail(PluginId{2}).editorError.empty());
    // El mismo rechazo repetido no vuelve a avisar a la pantalla.
    const auto changes = f.changes.size();
    REQUIRE(f.source.openEditor(PluginId{1}, EditorPlacement{}, EditorFocus{}) == CommandResult::Ok);
    REQUIRE(f.nextOutcome("editor.open", 1) != nullptr);
    CHECK(f.changes.size() == changes);
}

TEST_CASE("ws032b source: las ordenes que no son de editor no llevan plugin en el resultado", "[ws032b][source]")
{
    Fixture f;
    REQUIRE(f.source.setMute(ChannelId{2}, true) == CommandResult::Ok);
    const auto* outcome = f.nextOutcome("channel.set", 0);
    REQUIRE(outcome != nullptr);
    CHECK(outcome->plugin.value == 0);
}
