// WS-078: arrastrar un plugin de la biblioteca a una tira contra el motor real en proceso (ProtocolRackSource, carpeta
// de datos y puertos propios, escáner con el hijo de prueba que describe archivos sintéticos, audio simulado). Cubre
// que añadir por arrastre llega al motor y el estado cambia, que reemplazar pasa por la confirmación y que SHOW lo
// impide. El arrastre va por la API de destino de JUCE (itemDragMove / itemDropped con SourceDetails construidos en
// código), nunca por entrada del sistema. Sin ventanas reales ni dispositivos. Nombres de TEST_CASE sólo ASCII.

#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "plugins/ScannerInternal.h"

#include <catch2/catch_test_macros.hpp>
#include <optional>

#include <algorithm>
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

/// Motor real con tres archivos a.vst3, b.vst3 y c.vst3 para el escáner de mentira, la fuente conectada y un Rack
/// enlazado a la biblioteca del propio motor, con el cajón abierto.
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
                         "ws078-plugins"); // WS-366: única por proceso y por rig (ScratchDir), no derivada del puerto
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

    /// Abre el cajón y espera a que enseñe el catálogo escaneado.
    PluginLibraryView& openDrawer()
    {
        rack->showPlugins(true);
        REQUIRE(rack->pluginsView() != nullptr);
        rack->pluginsView()->refresh();
        REQUIRE(rack->pluginsView()->rowCount() >= 3);
        return *rack->pluginsView();
    }

    std::size_t slotsOf(std::uint32_t channel) const
    {
        for (const auto& c : source.state().channels)
            if (c.id == ChannelId{channel})
                return c.slots.size();
        return 0;
    }

    /// WS-307: cuántas respuestas de `plugin.load` han llegado.
    std::size_t loadOutcomes() const
    {
        return static_cast<std::size_t>(std::count_if(outcomes.begin(), outcomes.end(),
                                                      [](const CommandOutcome& o) { return o.type == "plugin.load"; }));
    }

    /// WS-307: todos los resultados recibidos (tipo, código, mensaje, id de petición), para diagnosticar un fallo.
    std::string describeOutcomes() const
    {
        std::string text;
        for (std::size_t i = 0; i < outcomes.size(); ++i)
            text += "[" + std::to_string(i) + "] type=" + outcomes[i].type +
                    " req=" + std::to_string(outcomes[i].requestId) +
                    " result=" + std::to_string(static_cast<int>(outcomes[i].result)) + " code='" +
                    outcomes[i].errorCode + "' msg='" + outcomes[i].message + "'\n";
        return text;
    }

    std::optional<backlinedsp::testing::ScratchDir> arena;
    fs::path pluginDir;
    TestEngine engine;
    ProtocolRackSource source;
    std::unique_ptr<RackView> rack;
    double clock = 0.0;
    std::vector<CommandOutcome> outcomes;
};

juce::DragAndDropTarget::SourceDetails fromLibrary(PluginLibraryView& library, int row, juce::Point<int> where)
{
    return {library.dragDescriptionFor(row), nullptr, where};
}
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws078 real: dropping a library plugin on a strip adds it in the engine and the state changes",
                 "[ws078][real][drag]")
{
    Rig rig;
    REQUIRE(rig.scanToEnd());
    auto& library = rig.openDrawer();
    CHECK(rig.rack->rackVisible()); // el cajón no tapa las tiras
    const auto before = rig.slotsOf(2);
    const auto name = library.rowPlugin(1)->ref.name;

    auto& zone = rig.rack->column(1)->cards();
    const auto details = fromLibrary(library, 1, {10, 100000}); // al final de la cadena del canal 2
    zone.itemDragMove(details);
    CHECK(zone.dropPreviewDecision().valid);
    CHECK(zone.dropPreviewDecision().action == DropAction::Add);
    zone.itemDropped(details);

    REQUIRE(rig.waitFor([&] { return rig.slotsOf(2) == before + 1; }));
    for (const auto& c : rig.source.state().channels)
        if (c.id == ChannelId{2})
        {
            CHECK(c.slots.back().label == name); // el motor lo cargó al final, con el nombre del catálogo
            CHECK(c.slots.back().uid == library.rowPlugin(1)->ref.uid);
        }
    // WS-307: `outcomes` mezcla respuestas de órdenes y avisos del motor (`notice`), y la respuesta de `plugin.load`
    // puede llegar después del delta que ya enseña el slot. Se espera a la respuesta de ESA orden y se comprueba ella,
    // no la última de la lista; si falla, se vuelcan todos los resultados.
    const auto loadAnswered = rig.waitFor([&] { return rig.loadOutcomes() >= 1; }, 15000ms);
    // CAPTURE copia el texto en este punto (ya con lo recibido durante la espera), antes del REQUIRE.
    CAPTURE(rig.describeOutcomes());
    INFO("se esperaba la respuesta de plugin.load durante 15000 ms (las respuestas de plugin.load recibidas: "
         << rig.loadOutcomes() << ")");
    REQUIRE(loadAnswered);
    for (const auto& outcome : rig.outcomes)
        if (outcome.type == "plugin.load")
            CHECK(outcome.errorCode.empty());
    CHECK_FALSE(rig.rack->hasUndo()); // añadir desde la biblioteca no se deshace
}

TEST_CASE_METHOD(JuceFixture, "ws078 real: dropping in a gap of a strip with plugins inserts at that position",
                 "[ws078][real][drag]")
{
    Rig rig;
    REQUIRE(rig.scanToEnd());
    auto& library = rig.openDrawer();
    auto& zone = rig.rack->column(0)->cards();
    const auto spans = zone.cardSpans();
    REQUIRE(spans.size() >= 2);
    const auto before = rig.slotsOf(1);
    const auto uid = library.rowPlugin(2)->ref.uid;

    zone.itemDropped(fromLibrary(library, 2, {10, spans[0].bottom})); // hueco 1, entre la primera y la segunda
    REQUIRE(rig.waitFor([&] { return rig.slotsOf(1) == before + 1; }));
    for (const auto& c : rig.source.state().channels)
        if (c.id == ChannelId{1})
        {
            REQUIRE(c.slots.size() >= 2);
            CHECK(c.slots[1].uid == uid);
        }
}

TEST_CASE_METHOD(JuceFixture, "ws078 real: dropping onto a card replaces it only after the inline confirmation",
                 "[ws078][real][drag][replace]")
{
    Rig rig;
    REQUIRE(rig.scanToEnd());
    auto& library = rig.openDrawer();
    auto& zone = rig.rack->column(0)->cards();
    const auto spans = zone.cardSpans();
    REQUIRE_FALSE(spans.empty());
    const auto before = rig.slotsOf(1);
    const auto victim = zone.slots()[static_cast<std::size_t>(spans[0].slotIndex)].uid;
    // Un plugin del catálogo que no sea el que se sustituye.
    int row = -1;
    for (int i = 0; i < library.rowCount(); ++i)
        if (library.rowPlugin(i)->ref.uid != victim)
        {
            row = i;
            break;
        }
    REQUIRE(row >= 0);
    const auto uid = library.rowPlugin(row)->ref.uid;

    zone.itemDropped(fromLibrary(library, row, {10, (spans[0].top + spans[0].bottom) / 2}));
    REQUIRE(rig.rack->dropPanelOpen());
    rig.waitFor([] { return false; }, 100ms);
    CHECK(rig.slotsOf(1) == before);
    for (const auto& c : rig.source.state().channels)
        if (c.id == ChannelId{1})
            CHECK(c.slots[0].uid == victim); // aún no cambió nada

    REQUIRE(rig.rack->chooseDropEntry("replace"));
    REQUIRE(rig.waitFor(
        [&]
        {
            for (const auto& c : rig.source.state().channels)
                if (c.id == ChannelId{1})
                    return !c.slots.empty() && c.slots[0].uid == uid;
            return false;
        }));
    CHECK(rig.slotsOf(1) == before);
}

TEST_CASE_METHOD(JuceFixture, "ws078 real: SHOW mode refuses the library drop and the engine keeps its chains",
                 "[ws078][real][drag][show]")
{
    Rig rig;
    REQUIRE(rig.scanToEnd());
    auto& library = rig.openDrawer();
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    library.refresh();
    std::string reason;
    rig.rack->column(1)->onDropRejected = [&](const std::string& r) { reason = r; };
    const auto before = rig.slotsOf(2);

    rig.rack->column(1)->cards().itemDropped(fromLibrary(library, 0, {10, 100000}));
    rig.waitFor([] { return false; }, 200ms);
    CHECK(rig.slotsOf(2) == before);
    CHECK(reason.find("SHOW") == 0);
    CHECK_FALSE(rig.rack->dropPanelOpen());
}
