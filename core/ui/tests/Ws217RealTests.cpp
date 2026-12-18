// WS-217 sobre el motor REAL en proceso (ProtocolRackSource, carpeta de datos y puertos propios, sin dispositivo de
// audio): «Quitar envío» de un nodo Send propio (D1) y «Quitar unión» de una unión con una entrada (D2) desde el menú
// de la Cadena. Sin ventanas reales y sin entrada simulada. Lo que se cuenta sale por «[08]» para la evidencia. Nombres
// de caso sólo ASCII (ctest/Windows).

#include "OutcomeSupport.h"
#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <iostream>
#include <random>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

constexpr Endpoint kIn{EndpointKind::In, 0};
constexpr Endpoint kPre{EndpointKind::Pre, 0};
constexpr Endpoint pl(std::uint32_t n)
{
    return {EndpointKind::Plugin, n};
}
constexpr Endpoint nd(std::uint32_t n)
{
    return {EndpointKind::Node, n};
}

/// ch1: in -> pl1 -> nd9 (unión, una entrada) -> pl2 -> pre. ch2: in -> nd8 (Send propio heredado) -> pre.
SessionModel legacySession()
{
    auto session = routingSession();
    auto& voice = session.channels[0];
    voice.nodes = {{makeNodeId(NodeSpace::Host, 9), HostNodeKind::Sum}};
    voice.routing = {{kIn, pl(1), InputPort::Main},
                     {pl(1), nd(9), InputPort::Main},
                     {nd(9), pl(2), InputPort::Main},
                     {pl(2), kPre, InputPort::Main}};
    auto& bass = session.channels[1];
    bass.nodes = {{makeNodeId(NodeSpace::Host, 8), HostNodeKind::Send}};
    bass.routing = {{kIn, nd(8), InputPort::Main}, {nd(8), kPre, InputPort::Main}};
    session.nextId.nd = 10;
    return session;
}

struct Rig
{
    Rig()
        : engine(legacySession(),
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
        rack = std::make_unique<RackView>(source, RackViewOptions{Density::Normal, ThemeMode::Dark, false});
        rack->setSize(1280, 760);
    }

    ~Rig()
    {
        rack.reset();
        source.disconnect();
    }

    template <typename Pred> bool waitFor(Pred done, std::chrono::milliseconds timeout = 15000ms)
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

    int count(const std::string& type) const
    {
        return static_cast<int>(
            std::count_if(outcomes.begin(), outcomes.end(), [&](const CommandOutcome& o) { return o.type == type; }));
    }

    TestEngine engine;
    ProtocolRackSource source;
    std::unique_ptr<RackView> rack;
    double clock = 0.0;
    std::vector<CommandOutcome> outcomes;
};

bool hasEdge(const ChainState& st, NodeId from, NodeId to)
{
    return std::any_of(st.edges.begin(), st.edges.end(),
                       [&](const ChainEdgeView& e) { return e.from == from && e.to == to; });
}

bool touches(const ChainState& st, NodeId node)
{
    return std::any_of(st.edges.begin(), st.edges.end(),
                       [&](const ChainEdgeView& e) { return e.from == node || e.to == node; });
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws217 real: Quitar envio on an own Send node removes it and keeps the channel connected",
                 "[ws217][ui][real]")
{
    Rig rig;
    REQUIRE(rig.rack->runAction("view:chain:ch2") == "ok");
    auto* chain = rig.rack->chainView();
    REQUIRE(chain != nullptr);
    const auto send = makeNodeId(NodeSpace::Host, 8);
    REQUIRE(chain->state().findNode(send) != nullptr);
    REQUIRE(chain->state().findNode(send)->kind == ChainNodeKind::Send);
    std::cout << "[08] 1. canal con nodo Send propio: " << chain->state().nodes.size() << " nodos, "
              << chain->state().edges.size() << " cables\n";

    const auto outcomesMark = rig.outcomes.size();
    chain->openMenu(send);
    REQUIRE(chain->overlayOpen());
    REQUIRE(chain->chooseEntry("remove-send"));
    REQUIRE(rig.waitFor([&] { return chain->state().findNode(send) == nullptr; }));
    // WS-270 r2: el nodo desaparece en el estado antes de que llegue la respuesta de la orden: se espera la respuesta.
    REQUIRE(rig.waitFor([&] { return rig.count("routing.removeNode") == 1; }));

    // La orden que corresponde a un nodo propio es routing.removeNode; ninguna send.remove sin destino.
    CHECK(rig.count("routing.removeNode") == 1);
    CHECK(rig.count("send.remove") == 0);
    // WS-316: la respuesta de SU orden, no la última de la lista (puede ser un aviso del motor).
    (void)backlinedsp::testing::expectAnswer(rig, "routing.removeNode", outcomesMark);
    const auto& st = chain->state();
    CHECK_FALSE(touches(st, send)); // ningún cable colgando
    CHECK(hasEdge(st, makeNodeId(NodeSpace::ChannelInput, 2), makeNodeId(NodeSpace::ChannelPre, 2))); // la señal sigue
    std::cout << "[08] 2. nodo Send quitado con 1 routing.removeNode: " << st.nodes.size() << " nodos, "
              << st.edges.size() << " cables, entrada -> fin conectados\n";
}

TEST_CASE_METHOD(JuceFixture, "ws217 real: Quitar union with one input keeps the signal path", "[ws217][ui][real]")
{
    Rig rig;
    REQUIRE(rig.rack->runAction("view:chain:ch1") == "ok");
    auto* chain = rig.rack->chainView();
    REQUIRE(chain != nullptr);
    const auto join = makeNodeId(NodeSpace::Host, 9);
    const auto pl1 = makeNodeId(NodeSpace::Plugin, 1);
    const auto pl2 = makeNodeId(NodeSpace::Plugin, 2);
    REQUIRE(chain->state().findNode(join) != nullptr);
    CHECK(hasEdge(chain->state(), pl1, join));
    CHECK(hasEdge(chain->state(), join, pl2));

    const auto outcomesMark = rig.outcomes.size();
    chain->openMenu(join);
    REQUIRE(chain->chooseEntry("remove-sum"));
    REQUIRE(rig.waitFor([&] { return chain->state().findNode(join) == nullptr; }));
    REQUIRE(rig.waitFor([&] { return rig.count("routing.removeNode") == 1; })); // WS-270 r2: espera la respuesta
    CHECK(rig.count("routing.removeNode") == 1);
    (void)backlinedsp::testing::expectAnswer(rig, "routing.removeNode",
                                             outcomesMark); // WS-316: la respuesta de SU orden
    const auto& st = chain->state();
    CHECK(hasEdge(st, pl1, pl2)); // antes de la correccion: la senal quedaba cortada entre pl1 y pl2
    std::cout << "[08] 3. union de una entrada quitada: pl1 -> pl2 conectados, " << st.edges.size() << " cables\n";
}
