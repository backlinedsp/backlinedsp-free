// WS-203: la rama en paralelo desde el menú del plugin sobre el motor REAL en proceso (ProtocolRackSource, carpeta de
// datos y puertos propios, escáner con el hijo de prueba que describe archivos sintéticos y no carga plugins). Recorre
// el caso a de WS-184 (Comp bajo + otro plugin en paralelo): «⋯» -> «+ Rama en paralelo» -> tarjeta -> «Elegir»,
// comprueba la topología con una sola orden `plugin.load {place}`, quita la rama y comprueba que no queda camino seco,
// y SHOW. Sin ventanas reales, sin dispositivos de audio y sin entrada simulada. Nombres de caso sólo ASCII
// (ctest/Windows).

#include "OutcomeSupport.h"
#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "plugins/ScannerInternal.h"

#include <catch2/catch_test_macros.hpp>
#include <optional>

#include <atomic>
#include <chrono>
#include <fstream>
#include <iostream>
#include <random>
#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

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

struct Rig
{
    Rig()
        : engine(routingSession(),
                 [&](EngineOptions& options)
                 {
                     options.firstPort = nextPort();
                     options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
                     options.autosave = false;
                     arena.emplace(
                         "ws203-plugins"); // WS-366: única por proceso y por rig (ScratchDir), no derivada del puerto
                     pluginDir = arena->path();
                     fs::create_directories(pluginDir);
                     for (const auto* name : {"a.vst3", "b.vst3", "c.vst3"})
                         std::ofstream(pluginDir / name, std::ios::binary) << "plugin " << name;
                     const auto dir = pluginDir;
                     options.scannerFactory = [dir](PluginCatalog& catalog)
                     {
                         scan_detail::ScannerOptions scanner;
                         scanner.workerExecutable = fs::path(WS_FAKE_WORKER_EXE);
                         scanner.formats = {{PluginFormatId::Vst3, {dir}}};
                         return scan_detail::createScannerWith(catalog, std::move(scanner));
                     };
                 })
    {
        source.setOutcomeListener([this](const CommandOutcome& outcome) { outcomes.push_back(outcome); });
        source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
        REQUIRE(waitFor([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }));
        rack = std::make_unique<RackView>(source, RackViewOptions{Density::Normal, ThemeMode::Dark, false});
        rack->setPluginLibrary(&source, {});
        rack->setSize(1280, 760);
    }

    ~Rig()
    {
        rack.reset();
        source.disconnect();
        std::error_code ignored;
        fs::remove_all(pluginDir, ignored);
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

    bool scanToEnd()
    {
        if (source.startScan(false) != CommandResult::Ok)
            return false;
        return waitFor(
            [&]
            {
                return source.scanner().lastSummary.has_value() && !source.scanner().running &&
                       !source.catalog().empty();
            });
    }

    int count(const std::string& type) const
    {
        return static_cast<int>(
            std::count_if(outcomes.begin(), outcomes.end(), [&](const CommandOutcome& o) { return o.type == type; }));
    }
    int routingOrders() const
    {
        return static_cast<int>(std::count_if(outcomes.begin(), outcomes.end(), [](const CommandOutcome& o)
                                              { return o.type.rfind("routing.", 0) == 0; }));
    }

    std::optional<backlinedsp::testing::ScratchDir> arena;
    fs::path pluginDir;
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

const ChainNodeView* firstJoin(const ChainState& st)
{
    for (const auto& n : st.nodes)
        if (n.kind == ChainNodeKind::Sum)
            return &n;
    return nullptr;
}

std::size_t pluginNodes(const ChainState& st)
{
    return static_cast<std::size_t>(std::count_if(st.nodes.begin(), st.nodes.end(), [](const ChainNodeView& n)
                                                  { return n.kind == ChainNodeKind::Plugin; }));
}
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws203 real: parallel branch from the plugin menu is one order, and removing it leaves no dry path",
                 "[ws203][ui][real]")
{
    Rig rig;
    REQUIRE(rig.scanToEnd());
    REQUIRE(rig.rack->runAction("view:chain:ch1") == "ok");
    auto* chain = rig.rack->chainView();
    REQUIRE(chain != nullptr);
    const auto st0 = rig.source.state();
    REQUIRE(st0.channels[0].slots.size() >= 2);
    const auto first = st0.channels[0].slots[0].id;
    const auto second = st0.channels[0].slots[1].id;
    const auto firstNode = makeNodeId(NodeSpace::Plugin, first.value);
    const auto secondNode = makeNodeId(NodeSpace::Plugin, second.value);
    const auto in = makeNodeId(NodeSpace::ChannelInput, 1);
    const auto plugins = pluginNodes(chain->state());
    CHECK(chain->state().shape == ChannelShape::Linear);
    std::cout << "[08] 1. canal lineal: " << plugins << " plugins, " << chain->state().edges.size() << " cables\n";

    const int loadsBefore = rig.count("plugin.load");
    const int routingBefore = rig.routingOrders();
    const auto outcomesMark = rig.outcomes.size();

    // «⋯» del plugin -> «+ Rama en paralelo» -> biblioteca -> tarjeta -> «Elegir»
    chain->openMenu(firstNode);
    REQUIRE(chain->overlayOpen());
    REQUIRE(chain->chooseEntry("parallel-with"));
    REQUIRE(rig.rack->pluginsVisible());
    REQUIRE(rig.rack->pluginsView()->pickTarget().has_value());
    REQUIRE(rig.rack->pluginsView()->pickTarget()->place.has_value());
    CHECK(rig.rack->pluginsView()->pickTarget()->place->kind == PluginPlace::Kind::ParallelWith);
    REQUIRE(rig.rack->runAction("plugins:select:1") == "ok");
    REQUIRE(rig.rack->runAction("plugins:pick") == "ok");
    REQUIRE(rig.rack->chainVisible());
    REQUIRE(rig.waitFor([&] { return pluginNodes(chain->state()) == plugins + 1 && firstJoin(chain->state()); }));

    // Una sola orden plugin.load y ninguna orden de routing (la interfaz ya no encadena routing.connect).
    // WS-222: el motor emite el delta de estado ANTES que el `result` de la orden (docs/protocol.md §5), así que el
    // test ve el nodo nuevo antes de que llegue la respuesta: se espera a ella (lo MISMO que se cuenta) antes de
    // contar.
    REQUIRE(rig.waitFor([&] { return rig.count("plugin.load") == loadsBefore + 1; }));
    CHECK(rig.count("plugin.load") == loadsBefore + 1);
    CHECK(rig.routingOrders() == routingBefore);
    // WS-316: la respuesta de SU orden, no la última de la lista (después puede llegar un aviso del motor).
    (void)backlinedsp::testing::expectAnswer(rig, "plugin.load", outcomesMark);

    // Topología: entrada -> {primero, nuevo} -> unión -> segundo; la unión dice «⊕ 2 ramas».
    const auto& st = chain->state();
    const auto selected = chain->selectedNode();
    REQUIRE(st.findNode(selected) != nullptr);
    CHECK(st.findNode(selected)->kind == ChainNodeKind::Plugin);
    const auto* join = firstJoin(st);
    REQUIRE(join != nullptr);
    CHECK(join->label == "\xE2\x8A\x95 2 ramas");
    CHECK(join->inputs == 2);
    CHECK(hasEdge(st, in, firstNode));
    CHECK(hasEdge(st, in, selected));
    CHECK(hasEdge(st, firstNode, join->id));
    CHECK(hasEdge(st, selected, join->id));
    CHECK(hasEdge(st, join->id, secondNode));
    CHECK_FALSE(hasEdge(st, firstNode, secondNode));
    std::cout << "[08] 2. rama en paralelo: union \"" << join->label << "\", " << pluginNodes(st) << " plugins, "
              << st.edges.size() << " cables; 1 plugin.load y 0 ordenes routing.*\n";

    // La unión con dos ramas no se puede quitar.
    chain->openMenu(join->id);
    REQUIRE(chain->overlayOpen());
    for (const auto& e : chain->overlayEntries())
        CHECK(e.id != "remove-sum");
    chain->closeOverlay();

    // Quitar la rama nueva: la unión se deshace sola y no queda camino seco.
    chain->openMenu(selected);
    REQUIRE(chain->chooseEntry("remove-plugin"));
    REQUIRE(
        rig.waitFor([&] { return pluginNodes(chain->state()) == plugins && firstJoin(chain->state()) == nullptr; }));
    const auto& after = chain->state();
    CHECK(hasEdge(after, in, firstNode));
    CHECK(hasEdge(after, firstNode, secondNode));
    CHECK_FALSE(hasEdge(after, in, secondNode)); // sin camino seco
    CHECK(rig.count("plugin.load") == loadsBefore + 1);
    std::cout << "[08] 3. rama quitada: sin union, " << after.edges.size() << " cables, sin camino seco\n";
}

TEST_CASE_METHOD(JuceFixture, "ws203 real: a plugin added to a channel with branches is never left loose",
                 "[ws203][ui][real]")
{
    Rig rig;
    REQUIRE(rig.scanToEnd());
    REQUIRE(rig.rack->runAction("view:chain:ch1") == "ok");
    auto* chain = rig.rack->chainView();
    const auto first = rig.source.state().channels[0].slots[0].id;
    const auto firstNode = makeNodeId(NodeSpace::Plugin, first.value);
    const auto plugins = pluginNodes(chain->state());
    // Un canal con ramas: «+ Rama en paralelo» y luego «Plugin» sin selección (la ruta del Rack y de la biblioteca).
    chain->openMenu(firstNode);
    REQUIRE(chain->chooseEntry("parallel-with"));
    REQUIRE(rig.rack->runAction("plugins:select:1") == "ok");
    REQUIRE(rig.rack->runAction("plugins:pick") == "ok");
    REQUIRE(rig.waitFor([&] { return pluginNodes(chain->state()) == plugins + 1 && firstJoin(chain->state()); }));
    chain->clearSelection();
    chain->addPluginButton().onClick();
    REQUIRE(rig.rack->pluginsVisible());
    REQUIRE(rig.rack->pluginsView()->pickTarget().has_value());
    CHECK_FALSE(rig.rack->pluginsView()->pickTarget()->place.has_value()); // el motor lo pone antes del fader
    REQUIRE(rig.rack->runAction("plugins:select:1") == "ok");
    REQUIRE(rig.rack->runAction("plugins:pick") == "ok");
    REQUIRE(rig.waitFor([&] { return pluginNodes(chain->state()) == plugins + 2; }));
    const auto& st = chain->state();
    for (const auto& n : st.nodes)
        if (n.kind == ChainNodeKind::Plugin)
        {
            const bool fed = std::any_of(st.edges.begin(), st.edges.end(), [&](const ChainEdgeView& e)
                                         { return e.to == n.id && e.port == InputPort::Main; });
            const bool feeds =
                std::any_of(st.edges.begin(), st.edges.end(), [&](const ChainEdgeView& e) { return e.from == n.id; });
            INFO(n.label);
            CHECK(fed);
            CHECK(feeds);
        }
}

TEST_CASE_METHOD(JuceFixture, "ws203 real: with SHOW the new entries are dimmed and the engine answers locked",
                 "[ws203][ui][real][show]")
{
    Rig rig;
    REQUIRE(rig.scanToEnd());
    REQUIRE(rig.rack->runAction("view:chain:ch1") == "ok");
    auto* chain = rig.rack->chainView();
    const auto first = rig.source.state().channels[0].slots[0].id;
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    chain->refresh();
    chain->openMenu(makeNodeId(NodeSpace::Plugin, first.value));
    REQUIRE(chain->overlayOpen());
    int dimmed = 0;
    for (const auto& e : chain->overlayEntries())
        if (e.id == "parallel-with" || e.id == "plugin-after")
        {
            CHECK(e.dimmed);
            ++dimmed;
        }
    CHECK(dimmed == 2);
    CHECK(chain->chooseEntry("parallel-with"));
    CHECK_FALSE(rig.rack->pluginsVisible());
    const int loads = rig.count("plugin.load");
    const auto ref = rig.source.catalog().front().ref;
    CHECK(rig.source.addPluginPlaced(
              ChannelId{1}, ref, PluginPlace{PluginPlace::Kind::ParallelWith, {EndpointKind::Plugin, first.value}}) ==
          CommandResult::Locked);
    (void)rig.waitFor([] { return false; }, 150ms);
    CHECK(rig.count("plugin.load") == loads); // la orden ni siquiera sale
}
