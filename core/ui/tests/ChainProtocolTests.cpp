// WS-044 (b): la vista Cadena sobre el motor real en proceso (ProtocolRackSource, createEngine con carpeta de datos
// temporal y puertos propios, patron de WS-039). Cubre el ChainState que sale del documento de estado, la forma que
// publica el motor, el control pre/post del envio, la latencia por ruta que aun no se publica y los ids de sesion en
// los textos. Sin ventanas, sin dispositivos de audio ni entrada simulada. ASCII en los nombres de los casos
// (ctest/Windows).

#include "OutcomeSupport.h"
#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <random>
#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;

namespace
{
std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

struct Rig
{
    Rig()
        : engine(routingSession(),
                 [&](EngineOptions& options)
                 {
                     options.firstPort = nextPort();
                     options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
                     options.autosave = false;
                 })
    {
        source.setOutcomeListener([this](const CommandOutcome& outcome) { outcomes.push_back(outcome); });
        source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
        REQUIRE(waitFor([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }));
    }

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

    ChainState chain(std::uint32_t channel) const
    {
        return source.chainState(ChannelId{channel});
    }

    /// `shape` tal como lo publica el motor en el documento de estado.
    std::string publishedShape(const std::string& channel)
    {
        return engine.state()["channels"][channel]["shape"].get<std::string>();
    }

    TestEngine engine;
    ProtocolRackSource source;
    double clock = 0.0;
    std::vector<CommandOutcome> outcomes;
};

const char* shapeName(ChannelShape shape)
{
    switch (shape)
    {
    case ChannelShape::Linear:
        return "linear";
    case ChannelShape::HostNodes:
        return "hostNodes";
    case ChannelShape::SidechainRouting:
        return "sidechainRouting";
    case ChannelShape::Parallel:
        return "parallel";
    case ChannelShape::NotAChain:
        return "notAChain";
    }
    return "";
}

std::size_t pluginNodes(const ChainState& st)
{
    return static_cast<std::size_t>(std::count_if(st.nodes.begin(), st.nodes.end(), [](const ChainNodeView& n)
                                                  { return n.kind == ChainNodeKind::Plugin; }));
}
} // namespace

TEST_CASE("ws044b real: the chain of a linear channel comes from the state document", "[ws044b][real]")
{
    Rig rig;
    const auto st = rig.chain(1);
    REQUIRE(st.valid);
    CHECK(st.channel == ChannelId{1});
    CHECK(st.shape == ChannelShape::Linear);
    CHECK_FALSE(st.freeForm);
    CHECK(pluginNodes(st) == 2);
    CHECK(st.nodes.front().kind == ChainNodeKind::Input);
    CHECK(st.nodes.back().kind == ChainNodeKind::Output);
    CHECK(chainTitle(st).rfind("1 ", 0) == 0);
    CHECK_FALSE(rig.chain(77).valid);
    CHECK(rig.publishedShape("ch1") == shapeName(st.shape));
}

TEST_CASE("ws044b real: the shape the engine publishes matches the chain after every edit", "[ws044b][real]")
{
    Rig rig;
    const auto sameShape = [&](std::uint32_t id, ChannelShape expected)
    {
        return rig.waitFor(
            [&]
            {
                return rig.chain(id).shape == expected &&
                       rig.publishedShape("ch" + std::to_string(id)) == shapeName(expected);
            });
    };

    REQUIRE(rig.source.connect(ChannelId{1}, {EndpointKind::In, 0}, {EndpointKind::Plugin, 2}, InputPort::Main) ==
            CommandResult::Ok);
    REQUIRE(sameShape(1, ChannelShape::Parallel));
    CHECK(rig.chain(1).freeForm);
    CHECK_FALSE(rig.chain(1).canReturnToLinear);

    REQUIRE(rig.source.addSumNode(ChannelId{3}) == CommandResult::Ok);
    REQUIRE(sameShape(3, ChannelShape::HostNodes));
}

TEST_CASE("ws044b real: a key wired by routing is published as sidechainRouting", "[ws044b][real]")
{
    Rig rig;
    REQUIRE(rig.source.connect(ChannelId{1}, {EndpointKind::OtherIn, 2}, {EndpointKind::Plugin, 2},
                               InputPort::Sidechain) == CommandResult::Ok);
    // WS-106: se espera a lo mismo que se comprueba (la proyeccion de la fuente), no al documento del motor: la fuente
    // va por detras del motor un viaje de red y, bajo carga, el motor ya publicaba la forma cuando la fuente aun no.
    REQUIRE(rig.waitFor(
        [&]
        {
            return rig.chain(1).shape == ChannelShape::SidechainRouting &&
                   rig.chain(1).shapeReason == "una key de otro canal";
        }));
    CHECK(rig.chain(1).shape == ChannelShape::SidechainRouting);
    CHECK(rig.publishedShape("ch1") == shapeName(rig.chain(1).shape));
    CHECK(rig.chain(1).shapeReason == "una key de otro canal");
    // La fuente de la key se dibuja como nodo externo con el id del canal (ch2) y el plugin lleva la insignia.
    const auto st = rig.chain(1);
    const auto external = std::find_if(st.nodes.begin(), st.nodes.end(),
                                       [](const ChainNodeView& n) { return n.kind == ChainNodeKind::External; });
    REQUIRE(external != st.nodes.end());
    CHECK(external->label == "Entrada de 2 Voz 2");
    const auto target =
        std::find_if(st.nodes.begin(), st.nodes.end(), [](const ChainNodeView& n) { return n.plugin == PluginId{2}; });
    REQUIRE(target != st.nodes.end());
    CHECK(target->badge == "KEY \xE2\x86\x90 2 Voz 2");
}

TEST_CASE("ws044b real: back to chain is accepted when the shape allows it and refused otherwise", "[ws044b][real]")
{
    Rig rig;
    // Un cable extra y luego se quita: el canal queda con routing explicito pero con forma de cadena.
    REQUIRE(rig.source.connect(ChannelId{1}, {EndpointKind::In, 0}, {EndpointKind::Plugin, 2}, InputPort::Main) ==
            CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.chain(1).shape == ChannelShape::Parallel; }));
    CHECK(rig.source.toLinear(ChannelId{1}) == CommandResult::Invalid); // no se manda al motor: ya se ve que no
    REQUIRE(rig.source.disconnect(ChannelId{1}, {EndpointKind::In, 0}, {EndpointKind::Plugin, 2}, InputPort::Main) ==
            CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.chain(1).shape == ChannelShape::Linear && rig.chain(1).freeForm; }));
    CHECK(rig.chain(1).canReturnToLinear);

    REQUIRE(rig.source.toLinear(ChannelId{1}) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return !rig.chain(1).freeForm; }));
    CHECK(rig.chain(1).shape == ChannelShape::Linear);
    CHECK(rig.publishedShape("ch1") == "linear");
    CHECK(rig.engine.state()["channels"]["ch1"]["routing"].empty());
    CHECK(rig.source.toLinear(ChannelId{1}) == CommandResult::NoChange);
}

TEST_CASE("ws044b real: setSendPre moves the send tap in the engine, and SHOW blocks it", "[ws044b][real]")
{
    Rig rig;
    REQUIRE(rig.source.addSend(ChannelId{1}, SendTarget::toBus(ChannelId{5}), false) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return !rig.chain(1).sends.empty(); }));
    const auto id = rig.chain(1).sends.front().id;
    CHECK_FALSE(rig.chain(1).sends.front().pre);

    CHECK(rig.source.setSendPre(ChannelId{1}, id, false) == CommandResult::NoChange);
    REQUIRE(rig.source.setSendPre(ChannelId{1}, id, true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.chain(1).sends.front().pre; }));
    CHECK(rig.engine.state()["channels"]["ch1"]["sends"][0]["pre"].get<bool>());
    // El canal sigue siendo una cadena: un envio no cambia su forma.
    CHECK(rig.chain(1).shape == ChannelShape::Linear);
    // El cable de toma del envio sale ahora del nodo Pre.
    bool fromPre = false;
    for (const auto& e : rig.chain(1).edges)
        if (e.to == id && e.from == makeNodeId(NodeSpace::ChannelPre, 1))
            fromPre = true;
    CHECK(fromPre);

    REQUIRE(rig.source.setSendPre(ChannelId{1}, id, false) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return !rig.chain(1).sends.front().pre; }));

    CHECK(rig.source.setSendPre(ChannelId{9}, id, true) == CommandResult::NotFound);
    CHECK(rig.source.setSendPre(ChannelId{1}, makeNodeId(NodeSpace::Host, 99), true) == CommandResult::NotFound);

    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    CHECK(rig.source.setSendPre(ChannelId{1}, id, true) == CommandResult::Locked);
    // El nivel del envio es un control continuo: sigue operativo en SHOW.
    CHECK(rig.source.setSendLevel(ChannelId{1}, id, -6.0f, false) == CommandResult::Ok);
}

TEST_CASE("ws044b real: the engine does not publish per-route latency, so the view hides it", "[ws044b][real]")
{
    Rig rig;
    const auto st = rig.chain(1);
    CHECK_FALSE(st.pathLatencyKnown);
    for (const auto& n : st.nodes)
        CHECK(n.pathLatencyMs == 0.0f);
    for (const auto& e : st.edges)
    {
        CHECK(e.latencyMs == 0.0f);
        CHECK(e.pdcDelayMs == 0.0f);
    }
    const auto text = routeLatencyText(st, NodeId{});
    CHECK(text.find("(estimada)") == std::string::npos);
    CHECK((text.find("(motor)") != std::string::npos || text.find("sin dato del motor") != std::string::npos));
    CHECK(routeLatencyText(st, makeNodeId(NodeSpace::ChannelPre, 1)) == "Latencia por ruta: sin dato del motor");
}

TEST_CASE("ws044b real: texts name channels by Rack position, not by session id", "[ws044b][real][ws200]")
{
    Rig rig;
    REQUIRE(rig.source.removeChannel(ChannelId{2}) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == 4; }));
    const auto st = rig.chain(3);
    REQUIRE(st.valid);
    CHECK(st.position == 2); // era el tercero y ahora es el segundo del Rack
    CHECK(chainDiagnosticTitle(st).rfind("ch3 ", 0) == 0);
    CHECK(chainTitle(st).rfind("2 ", 0) == 0);

    // WS-200: el envio a una key nombra el canal dueno por su posicion en el Rack («2 Nombre»), no por su id (ch3).
    REQUIRE(rig.source.movePlugin(PluginId{2}, ChannelId{3}, 0) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.chain(3).findNode(makeNodeId(NodeSpace::Plugin, 2)) != nullptr; }));
    REQUIRE(rig.source.addSend(ChannelId{1}, SendTarget::toSidechain(PluginId{2}), true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return !rig.chain(1).sends.empty(); }));
    const std::string dest = rig.chain(1).sends.front().destination;
    CHECK(dest.rfind("Key de ", 0) == 0);
    CHECK(dest.find(" · 2 ") != std::string::npos);
    CHECK(dest.find("ch3") == std::string::npos);
    CHECK(dest.find(" · 3 ") == std::string::npos);
}

TEST_CASE("ws044b real: a cycle the engine refuses leaves the chain untouched and says why", "[ws044b][real]")
{
    Rig rig;
    const auto before = rig.chain(1);
    REQUIRE(rig.source.connect(ChannelId{1}, {EndpointKind::Plugin, 2}, {EndpointKind::Plugin, 1}, InputPort::Main) ==
            CommandResult::Ok);
    // WS-316: la respuesta de SU orden (`routing.connect`), no «la primera» ni «la última» de la lista.
    const bool answered =
        rig.waitFor([&] { return backlinedsp::testing::findOutcome(rig.outcomes, "routing.connect") != nullptr; });
    CAPTURE(backlinedsp::testing::describeOutcomes(rig.outcomes));
    REQUIRE(answered);
    const auto answer = *backlinedsp::testing::findOutcome(rig.outcomes, "routing.connect");
    CHECK(answer.result == CommandResult::Invalid);
    CHECK(answer.errorCode == "routing.cycle");
    CHECK(rig.chain(1) == before);
}
