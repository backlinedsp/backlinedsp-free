// WS-044 (b): la vista Cadena y su integracion en el Rack sobre el motor real en proceso (ProtocolRackSource, carpeta
// de datos y puertos propios, escaner con el hijo de prueba backlinedsp-scan-fake-worker que describe archivos
// sinteticos y no carga plugins). Cubre "+ Plugin" por la biblioteca real, "Abrir", el control pre/post y "Ajustar a
// pantalla". Sin ventanas reales, sin dispositivos de audio ni entrada simulada. Nombres de caso solo ASCII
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

/// Motor real con tres archivos a.vst3, b.vst3 y c.vst3 para el escaner de mentira, la fuente conectada y un Rack
/// enlazado a la biblioteca del propio motor.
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
                         "ws044b-plugins"); // WS-366: única por proceso y por rig (ScratchDir), no derivada del puerto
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
        const auto started = source.startScan(false);
        INFO("startScan = " << static_cast<int>(started));
        if (started != CommandResult::Ok)
            return false;
        return waitFor(
            [&]
            {
                return source.scanner().lastSummary.has_value() && !source.scanner().running &&
                       !source.catalog().empty();
            });
    }

    std::optional<backlinedsp::testing::ScratchDir> arena;
    fs::path pluginDir;
    TestEngine engine;
    ProtocolRackSource source;
    std::unique_ptr<RackView> rack;
    double clock = 0.0;
    std::vector<CommandOutcome> outcomes;
};

std::size_t pluginNodes(const ChainState& st)
{
    return static_cast<std::size_t>(std::count_if(st.nodes.begin(), st.nodes.end(), [](const ChainNodeView& n)
                                                  { return n.kind == ChainNodeKind::Plugin; }));
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws044b ui real: + Plugin on a graph loads from the real library and comes back selected",
                 "[ws044b][ui][real]")
{
    Rig rig;
    REQUIRE(rig.scanToEnd());

    // ch1 en forma de grafo: un cable en paralelo.
    REQUIRE(rig.source.connect(ChannelId{1}, {EndpointKind::In, 0}, {EndpointKind::Plugin, 2}, InputPort::Main) ==
            CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.chainState(ChannelId{1}).shape == ChannelShape::Parallel; }));
    REQUIRE(rig.rack->runAction("view:chain:ch1") == "ok");
    auto* chain = rig.rack->chainView();
    REQUIRE(chain != nullptr);
    CHECK(chain->state().shape == ChannelShape::Parallel);
    const auto plugins = pluginNodes(chain->state());
    const auto edges = chain->state().edges.size();

    chain->addPluginButton().onClick();
    REQUIRE(rig.rack->pluginsVisible());
    CHECK_FALSE(rig.rack->chainVisible());
    REQUIRE(rig.rack->pluginsView()->pickTarget().has_value());
    CHECK(rig.rack->pluginsView()->pickTarget()->channel == ChannelId{1});
    CHECK(rig.rack->pluginsView()->pickTarget()->gap == 2);

    REQUIRE(rig.rack->runAction("plugins:select:1") == "ok");
    REQUIRE(rig.rack->runAction("plugins:pick") == "ok");
    CHECK_FALSE(rig.rack->pluginsVisible());
    REQUIRE(rig.rack->chainVisible()); // vuelve a la Cadena

    // El delta del motor llega despues: el plugin nuevo aparece y queda seleccionado. WS-202: ya no queda suelto; el
    // motor lo conecta antes del fader (pl2 -> nuevo -> pre en lugar de pl2 -> pre), asi que hay un cable mas.
    REQUIRE(rig.waitFor([&] { return pluginNodes(chain->state()) == plugins + 1; }));
    CHECK(chain->state().shape == ChannelShape::Parallel); // en un grafo no se reordena nada
    CHECK(chain->state().edges.size() == edges + 1);
    const auto selected = chain->selectedNode();
    REQUIRE(chain->state().findNode(selected) != nullptr);
    CHECK(chain->state().findNode(selected)->kind == ChainNodeKind::Plugin);
    CHECK_FALSE(chain->awaitingNewPlugin());
    const auto pre = makeNodeId(NodeSpace::ChannelPre, 1);
    const auto& edgeList = chain->state().edges;
    CHECK(std::any_of(edgeList.begin(), edgeList.end(),
                      [&](const ChainEdgeView& e) { return e.from == selected && e.to == pre; }));

    // Y se le puede dar otra entrada con dos toques como a cualquier nodo: entrada -> plugin nuevo.
    const auto outcomesBefore = rig.outcomes.size();
    chain->tapOutPort(makeNodeId(NodeSpace::ChannelInput, 1));
    chain->tapInPort(selected, InputPort::Main);
    REQUIRE(rig.waitFor([&] { return chain->state().edges.size() == edges + 2; }));
    // WS-316: la respuesta de SU orden (`routing.connect`), no la última de la lista (puede ser un aviso del motor).
    (void)backlinedsp::testing::expectAnswer(rig, "routing.connect", outcomesBefore);
}

TEST_CASE_METHOD(JuceFixture, "ws044b ui real: closing the library without a pick leaves the chain as it was",
                 "[ws044b][ui][real]")
{
    Rig rig;
    REQUIRE(rig.scanToEnd());
    REQUIRE(rig.rack->runAction("view:chain:ch1") == "ok");
    auto* chain = rig.rack->chainView();
    const auto plugins = pluginNodes(chain->state());
    chain->addPluginButton().onClick();
    REQUIRE(rig.rack->pluginsVisible());
    rig.rack->pluginsView()->onClose();
    CHECK(rig.rack->chainVisible());
    CHECK_FALSE(chain->awaitingNewPlugin());
    (void)rig.waitFor([] { return false; }, 150ms); // deja pasar los deltas: no debe aparecer nada
    CHECK(pluginNodes(chain->state()) == plugins);
    CHECK(chain->selectedNode().value == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws044b ui real: + Plugin in SHOW mode answers Locked and opens nothing",
                 "[ws044b][ui][real]")
{
    Rig rig;
    REQUIRE(rig.scanToEnd());
    REQUIRE(rig.rack->runAction("view:chain:ch1") == "ok");
    auto* chain = rig.rack->chainView();
    CommandResult last = CommandResult::Ok;
    chain->onResult = [&](CommandResult r, const juce::String&) { last = r; };
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    chain->refresh();
    chain->addPluginButton().onClick();
    CHECK(last == CommandResult::Locked);
    CHECK_FALSE(rig.rack->pluginsVisible());
    CHECK(rig.rack->chainVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws044b ui real: Abrir shows the plugin screen of the real plugin and comes back",
                 "[ws044b][ui][real]")
{
    Rig rig;
    REQUIRE(rig.rack->runAction("view:chain:ch1") == "ok");
    auto* chain = rig.rack->chainView();
    chain->selectNode(makeNodeId(NodeSpace::Plugin, 1));
    REQUIRE(chain->sidePanelVisible());
    REQUIRE(chain->sidePanel().buttonCount() > 0);
    CHECK(chain->sidePanel().button(0)->text() == "Abrir");
    chain->sidePanel().button(0)->onClick();
    REQUIRE(rig.rack->pluginScreenVisible());
    CHECK_FALSE(rig.rack->chainVisible());
    rig.rack->pluginScreen()->onClose();
    CHECK(rig.rack->chainVisible());
    CHECK(chain->selectedNode() == makeNodeId(NodeSpace::Plugin, 1));
}

// WS-163 (b): antes el panel lateral del envío («Pasar a pre-fader»); ahora el botón Post/Pre de su fila en la columna.
TEST_CASE_METHOD(JuceFixture, "ws044b ui real: the send row switches pre and post in the engine", "[ws044b][ui][real]")
{
    Rig rig;
    REQUIRE(rig.source.addSend(ChannelId{1}, SendTarget::toBus(ChannelId{5}), false) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return !rig.source.chainState(ChannelId{1}).sends.empty(); }));
    REQUIRE(rig.rack->runAction("view:chain:ch1") == "ok");
    auto* chain = rig.rack->chainView();
    REQUIRE(chain != nullptr);
    REQUIRE(rig.waitFor(
        [&]
        {
            const auto* r = chain->column().rowFor(ChannelId{5});
            return r != nullptr && r->data().exists();
        }));
    auto* row = chain->column().rowFor(ChannelId{5});
    REQUIRE(row != nullptr);
    CHECK(chain->state().sends.front().destination == "Bus reverb");
    CHECK(row->data().busName.find("Bus reverb") != std::string::npos);

    CHECK(row->pre.text() == "Post");
    row->pre.onClick();
    REQUIRE(rig.waitFor([&] { return rig.source.chainState(ChannelId{1}).sends.front().pre; }));
    REQUIRE(rig.waitFor([&] { return chain->state().sends.front().pre; }));
    CHECK(chain->column().rowFor(ChannelId{5})->pre.text() == "Pre");
    CHECK(rig.engine.state()["channels"]["ch1"]["sends"][0]["pre"].get<bool>());
    chain->column().rowFor(ChannelId{5})->pre.onClick();
    REQUIRE(rig.waitFor([&] { return !chain->state().sends.front().pre; }));
}

TEST_CASE_METHOD(JuceFixture, "ws044b ui real: fit to screen works on the real state and hides unknown latency",
                 "[ws044b][ui][real]")
{
    Rig rig;
    REQUIRE(rig.rack->runAction("view:chain:ch1") == "ok");
    auto* chain = rig.rack->chainView();
    chain->setSize(1600, 900);
    chain->fitButton().onClick();
    INFO("lienzo " << chain->geometry().width << "x" << chain->geometry().height << " zoom " << chain->zoomLevel());
    CHECK(chain->geometry().width <= 1600); // cabe: a 100 % o en vista general
    CHECK(chain->fitButton().getHeight() >= 44);
    CHECK_FALSE(chain->state().pathLatencyKnown);
    CHECK(routeLatencyText(chain->state(), NodeId{}).find("(estimada)") == std::string::npos);
    // WS-142: titulo con la posicion del Rack; el id de sesion sólo en el diagnostico.
    CHECK(chainTitle(chain->state()).rfind("1 ", 0) == 0);
    CHECK(chainDiagnosticTitle(chain->state()).rfind("ch1 ", 0) == 0);
}
