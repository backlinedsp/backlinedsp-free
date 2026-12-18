// WS-039 (c): cerrar con confirmacion (logica, panel de la shell y CloseFlow contra el motor real en proceso), barra
// superior en SHOW sin solapamientos, y el boton Plugins de la shell con el catalogo del motor. Ni ventanas reales, ni
// dispositivos de audio, ni entrada simulada. Nombres de caso solo ASCII (ctest/Windows).

#include "TestTmp.h" // WS-250
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/CloseFlow.h"
#include "backlinedsp/ui/rack/AppShellLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/RackLogic.h"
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

std::unique_ptr<MockEngine> makeMock()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(MockEngine::loadFile(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline",
                                 MockScenario::Demo, kReferenceLimits, engine, error));
    return engine;
}

AppShellOptions staticOptions()
{
    AppShellOptions options;
    options.animate = false;
    options.autoRefresh = false;
    return options;
}

bool modalOpen()
{
    return juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0;
}

/// Motor real con tres archivos de plugin sinteticos y la fuente conectada.
struct RealRig
{
    explicit RealRig(const std::function<void(EngineOptions&)>& extra = {})
        : engine(routingSession(),
                 [&](EngineOptions& options)
                 {
                     options.firstPort = nextPort();
                     options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
                     options.autosave = false;
                     arena.emplace(
                         "ws039c-shell"); // WS-366: única por proceso y por rig (ScratchDir), no derivada del puerto
                     scratch = arena->path();
                     fs::create_directories(scratch / "vst3");
                     for (const auto* name : {"a.vst3", "b.vst3", "c.vst3"})
                         std::ofstream(scratch / "vst3" / name, std::ios::binary) << "plugin " << name;
                     const auto dir = scratch / "vst3";
                     options.scannerFactory = [dir](PluginCatalog& catalog)
                     {
                         scan_detail::ScannerOptions scanner;
                         scanner.workerExecutable = fs::path(WS_FAKE_WORKER_EXE);
                         scanner.formats = {{PluginFormatId::Vst3, {dir}}};
                         return scan_detail::createScannerWith(catalog, std::move(scanner));
                     };
                     if (extra)
                         extra(options);
                 })
    {
        source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
        REQUIRE(waitFor([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }));
    }

    ~RealRig()
    {
        source.disconnect();
        std::error_code ignored;
        fs::remove_all(scratch, ignored);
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

    ShellInputs inputs() const
    {
        return {source.state().connection, source.hasState(), {}};
    }

    /// Edita algo para que la sesion quede sucia.
    void makeDirty()
    {
        REQUIRE(source.setMute(ChannelId{2}, true) == CommandResult::Ok);
        REQUIRE(waitFor([&] { return source.state().sessionDirty; }));
    }

    std::optional<backlinedsp::testing::ScratchDir> arena;
    fs::path scratch;
    TestEngine engine;
    ProtocolRackSource source;
    double clock = 0.0;
};

CloseInputs dirtyInputs()
{
    CloseInputs in;
    in.dirty = true;
    in.sessionName = "Bar La Ruta";
    return in;
}

std::vector<CloseAction> actionsOf(const CloseView& view)
{
    std::vector<CloseAction> actions;
    for (const auto& choice : view.choices)
        actions.push_back(choice.action);
    return actions;
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------
// CC1: logica pura del cierre
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE("ws039c close logic: a clean session outside SHOW closes without asking", "[ws039c][close][logic]")
{
    const auto view = describeClose(CloseInputs{});
    CHECK_FALSE(view.confirm);
    CHECK(view.choices.empty());
}

TEST_CASE("ws039c close logic: a dirty session asks to save, discard or cancel", "[ws039c][close][logic]")
{
    const auto view = describeClose(dirtyInputs());
    REQUIRE(view.confirm);
    CHECK(actionsOf(view) ==
          std::vector<CloseAction>{CloseAction::SaveAndQuit, CloseAction::DiscardAndQuit, CloseAction::Cancel});
    CHECK(view.choices[0].label == "Guardar y salir");
    CHECK(view.choices[1].label == "Salir sin guardar");
    CHECK(view.choices[2].label == "Cancelar");
    CHECK(view.focus == 0); // la opcion segura es guardar
    CHECK(view.detail.find("Bar La Ruta") != std::string::npos);
    CHECK(view.detail.find("sin guardar") != std::string::npos);
}

TEST_CASE("ws039c close logic: a session with no file says it will ask for name and folder (WS-249 b)",
          "[ws039c][close][logic]")
{
    auto in = dirtyInputs();
    in.hasPath = false;
    const auto view = describeClose(in);
    CHECK(view.detail.find("nombre y la carpeta") != std::string::npos);
}

TEST_CASE("ws039c close logic: SHOW mode always asks and highlights Cancel", "[ws039c][close][logic]")
{
    CloseInputs clean;
    clean.showMode = true;
    const auto view = describeClose(clean);
    REQUIRE(view.confirm);
    CHECK(view.title == "Modo SHOW activo");
    CHECK(actionsOf(view) == std::vector<CloseAction>{CloseAction::Quit, CloseAction::Cancel});
    CHECK(view.choices[view.focus].action == CloseAction::Cancel);
    CHECK(view.kind == NoticeKind::Error);

    auto dirty = dirtyInputs();
    dirty.showMode = true;
    const auto both = describeClose(dirty);
    REQUIRE(both.confirm);
    CHECK(both.choices.size() == 3);
    CHECK(both.choices[both.focus].action == CloseAction::Cancel);
    CHECK(both.detail.find("audio del show") != std::string::npos);
    CHECK(both.detail.find("sin guardar") != std::string::npos);
}

TEST_CASE("ws039c close logic: with the link down there is nobody to save with", "[ws039c][close][logic]")
{
    auto in = dirtyInputs();
    in.connection = ConnectionStatus::Reconnecting;
    const auto view = describeClose(in);
    REQUIRE(view.confirm);
    CHECK(actionsOf(view) == std::vector<CloseAction>{CloseAction::DiscardAndQuit, CloseAction::Cancel});
    CHECK(view.choices[view.focus].action == CloseAction::Cancel);

    in.connection = ConnectionStatus::Lost;
    CHECK_FALSE(describeClose(in).confirm); // motor perdido: no hay a quien preguntarle

    auto noState = dirtyInputs();
    noState.hasState = false;
    CHECK_FALSE(describeClose(noState).confirm);
}

TEST_CASE("ws039c close logic: the saving and failure panels", "[ws039c][close][logic]")
{
    const auto saving = describeSaving();
    CHECK(saving.confirm);
    CHECK(saving.choices.empty()); // sin botones mientras el motor guarda

    const auto failure = describeSaveFailure("No se pudo guardar la sesion: disco lleno");
    CHECK(failure.kind == NoticeKind::Error);
    CHECK(failure.detail == "No se pudo guardar la sesion: disco lleno");
    CHECK(actionsOf(failure) ==
          std::vector<CloseAction>{CloseAction::SaveAndQuit, CloseAction::DiscardAndQuit, CloseAction::Cancel});
    CHECK(failure.choices[0].label == "Reintentar");
    CHECK(describeSaveFailure("").detail.empty() == false);
}

TEST_CASE("ws039c close logic: the default file for a new session is under Documents/BacklineDSP",
          "[ws039c][close][logic]")
{
    CHECK(defaultSessionFilePath("C:/Users/a/Documents", "Bar La Ruta") ==
          "C:/Users/a/Documents/BacklineDSP/Bar La Ruta.backline");
    CHECK(defaultSessionFilePath("C:/Users/a/Documents/", "Bar La Ruta") ==
          "C:/Users/a/Documents/BacklineDSP/Bar La Ruta.backline");
    CHECK(defaultSessionFilePath("/home/a/Documentos", "a/b:c*d") == "/home/a/Documentos/BacklineDSP/a-b-c-d.backline");
    CHECK(defaultSessionFilePath("/d", "  ..  ") == "/d/BacklineDSP/Sesi\xC3\xB3n.backline");
    CHECK(defaultSessionFilePath("/d", "") == "/d/BacklineDSP/Sesi\xC3\xB3n.backline");
}

// ---------------------------------------------------------------------------------------------------------------
// CC1: el panel de la shell
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws039c shell: closing a clean session quits at once with no panel",
                 "[ws039c][close][shell]")
{
    auto mock = makeMock();
    AppShell shell(*mock, staticOptions());
    shell.setSize(1280, 760);
    std::vector<CloseAction> actions;
    shell.onCloseAction = [&](CloseAction a) { actions.push_back(a); };
    shell.requestClose();
    CHECK(actions == std::vector<CloseAction>{CloseAction::Quit});
    CHECK_FALSE(shell.closePanelVisible());
    CHECK_FALSE(modalOpen());
}

TEST_CASE_METHOD(JuceFixture, "ws039c shell: in SHOW mode the close panel asks and Cancel hides it",
                 "[ws039c][close][shell]")
{
    auto mock = makeMock();
    REQUIRE(mock->setShowMode(true) == CommandResult::Ok);
    AppShell shell(*mock, staticOptions());
    shell.setSize(1280, 760);
    std::vector<CloseAction> actions;
    shell.onCloseAction = [&](CloseAction a) { actions.push_back(a); };

    shell.requestClose();
    REQUIRE(shell.closePanelVisible());
    CHECK(actions.empty());
    CHECK(shell.closeView().title == "Modo SHOW activo");
    REQUIRE(shell.closeButton(1) != nullptr);
    CHECK(shell.closeButton(2) == nullptr);
    CHECK(shell.closeButton(1)->text() == "Cancelar");
    CHECK(shell.closeButton(1)->isSelected());
    CHECK_FALSE(modalOpen());

    shell.closeButton(1)->onClick();
    CHECK_FALSE(shell.closePanelVisible());
    CHECK(actions.empty()); // cancelar no avisa a nadie
}

TEST_CASE_METHOD(JuceFixture, "ws039c shell: in SHOW mode Salir reports Quit", "[ws039c][close][shell]")
{
    auto mock = makeMock();
    REQUIRE(mock->setShowMode(true) == CommandResult::Ok);
    AppShell shell(*mock, staticOptions());
    shell.setSize(1280, 760);
    std::vector<CloseAction> actions;
    shell.onCloseAction = [&](CloseAction a) { actions.push_back(a); };
    shell.requestClose();
    REQUIRE(shell.closeButton(0) != nullptr);
    CHECK(shell.closeButton(0)->text() == "Salir");
    shell.closeButton(0)->onClick();
    CHECK(actions == std::vector<CloseAction>{CloseAction::Quit});
}

TEST_CASE_METHOD(JuceFixture, "ws039c shell: the panel sits above the rack and takes its clicks",
                 "[ws039c][close][shell]")
{
    auto mock = makeMock();
    REQUIRE(mock->setShowMode(true) == CommandResult::Ok);
    AppShell shell(*mock, staticOptions());
    shell.setSize(1280, 760);
    shell.setVisible(true); // sin ventana real, pero visible para que getComponentAt() encuentre destinos
    shell.requestClose();
    REQUIRE(shell.closePanelVisible());
    for (const auto& point : {juce::Point<int>(5, 5), juce::Point<int>(640, 300), juce::Point<int>(1270, 750)})
    {
        auto* hit = shell.getComponentAt(point);
        REQUIRE(hit != nullptr);
        CHECK(hit != &shell.rack());
        CHECK_FALSE(shell.rack().isParentOf(hit));
    }
}

TEST_CASE_METHOD(JuceFixture, "ws039c shell: a dirty session on the real engine offers the three choices",
                 "[ws039c][close][shell]")
{
    RealRig rig;
    AppShell shell(rig.source, staticOptions());
    shell.setSize(1280, 760);
    shell.setInputsProvider([&] { return rig.inputs(); });
    rig.makeDirty();
    std::vector<CloseAction> actions;
    shell.onCloseAction = [&](CloseAction a) { actions.push_back(a); };

    shell.requestClose();
    REQUIRE(shell.closePanelVisible());
    REQUIRE(shell.closeButton(2) != nullptr);
    CHECK(shell.closeButton(0)->text() == "Guardar y salir");
    CHECK(shell.closeButton(1)->text() == "Salir sin guardar");
    CHECK(shell.closeButton(2)->text() == "Cancelar");

    // Guardar y salir: avisa y el panel pasa a "Guardando" sin botones.
    shell.closeButton(0)->onClick();
    CHECK(actions == std::vector<CloseAction>{CloseAction::SaveAndQuit});
    CHECK(shell.closePanelVisible());
    CHECK(shell.closeView().choices.empty());
    CHECK(shell.closeButton(0) == nullptr);
    CHECK_FALSE(modalOpen());

    // El fallo devuelve el panel con el motivo y las tres opciones.
    shell.showSaveFailure("El disco esta lleno");
    REQUIRE(shell.closeButton(2) != nullptr);
    CHECK(shell.closeButton(0)->text() == "Reintentar");
    CHECK(shell.closeView().detail == "El disco esta lleno");
}

// ---------------------------------------------------------------------------------------------------------------
// CC1: CloseFlow contra el motor real
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws039c closeflow: save and quit waits for the engine and then quits with save",
                 "[ws039c][close][flow]")
{
    RealRig rig;
    AppShell shell(rig.source, staticOptions());
    shell.setSize(1280, 760);
    std::vector<bool> quits;
    CloseFlow flow(
        rig.source, shell, [&](bool save) { quits.push_back(save); }, (rig.scratch / "docs").generic_string());
    rig.source.setOutcomeListener([&](const CommandOutcome& o) { flow.handleOutcome(o); });
    rig.makeDirty();

    flow.handle(CloseAction::SaveAndQuit);
    CHECK(flow.saving());
    CHECK(quits.empty()); // todavia no: falta la respuesta del motor
    REQUIRE(rig.waitFor([&] { return !quits.empty(); }));
    CHECK(quits == std::vector<bool>{true});
    CHECK_FALSE(flow.saving());
    REQUIRE(rig.waitFor([&] { return !rig.source.state().sessionDirty; })); // el motor la dejo limpia
}

TEST_CASE_METHOD(JuceFixture,
                 "ws039c closeflow: save and quit on a new session asks for a file (WS-249 b) and then saves there",
                 "[ws039c][close][flow]")
{
    RealRig rig([](EngineOptions& options) { options.sessionFile.clear(); });
    AppShell shell(rig.source, staticOptions());
    shell.setSize(1280, 760);
    std::vector<bool> quits;
    const auto docs = rig.scratch / "docs";
    fs::create_directories(docs / "BacklineDSP");
    CloseFlow flow(rig.source, shell, [&](bool save) { quits.push_back(save); }, docs.generic_string());
    // WS-249 (b), S3: el diálogo del sistema es un gancho; el test responde con una ruta, nunca se abre uno real.
    std::string suggested;
    CloseFlow::Dialogs dialogs;
    dialogs.chooseSave = [&](const std::string& proposal, std::function<void(const std::string&)> chosen)
    {
        suggested = proposal;
        chosen((docs / "BacklineDSP" / "Mi show.backline").generic_string());
    };
    flow.setDialogs(std::move(dialogs));
    rig.source.setOutcomeListener([&](const CommandOutcome& o) { flow.handleOutcome(o); });
    REQUIRE(rig.source.state().sessionPath.empty());
    REQUIRE(rig.source.addChannel("Voz") == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().sessionDirty; }));

    flow.handle(CloseAction::SaveAndQuit);
    REQUIRE(rig.waitFor([&] { return !quits.empty() || shell.closePanelVisible(); }));
    REQUIRE(rig.waitFor([&] { return !quits.empty(); }));
    CHECK(quits == std::vector<bool>{true});
    CHECK(suggested.find("BacklineDSP/") != std::string::npos); // propone Documentos/BacklineDSP/<nombre>.backline
    const std::string untitledFile =
        "Sin t\xC3\xADtulo.backline"; // WS-347: el nombre del idioma, no el literal del motor
    CHECK((suggested.size() >= untitledFile.size() &&
           suggested.compare(suggested.size() - untitledFile.size(), untitledFile.size(), untitledFile) == 0));
    CHECK(fs::exists(docs / "BacklineDSP" / "Mi show.backline"));
    CHECK(rig.source.state().sessionPath.find("Mi show.backline") != std::string::npos);
    CHECK(rig.source.state().showName == "Mi show"); // el nombre es el del archivo
}

TEST_CASE_METHOD(JuceFixture, "ws039c closeflow: quit without saving asks the app to skip the save",
                 "[ws039c][close][flow]")
{
    RealRig rig;
    AppShell shell(rig.source, staticOptions());
    std::vector<bool> quits;
    CloseFlow flow(
        rig.source, shell, [&](bool save) { quits.push_back(save); }, (rig.scratch / "docs").generic_string());
    std::vector<CommandOutcome> outcomes;
    rig.source.setOutcomeListener([&](const CommandOutcome& o) { outcomes.push_back(o); });
    rig.makeDirty();
    flow.handle(CloseAction::DiscardAndQuit);
    CHECK(quits == std::vector<bool>{false});
    CHECK(std::none_of(outcomes.begin(), outcomes.end(),
                       [](const CommandOutcome& o) { return o.type == "session.save"; }));
}

TEST_CASE_METHOD(JuceFixture, "ws039c closeflow: a plain quit keeps the engine save and Cancel does nothing",
                 "[ws039c][close][flow]")
{
    auto mock = makeMock();
    ProtocolRackSource source; // sin motor: estas dos opciones no lo necesitan
    AppShell shell(*mock, staticOptions());
    std::vector<bool> quits;
    CloseFlow flow(source, shell, [&](bool save) { quits.push_back(save); }, {});
    flow.handle(CloseAction::Cancel);
    CHECK(quits.empty());
    flow.handle(CloseAction::Quit);
    CHECK(quits == std::vector<bool>{true});
}

TEST_CASE_METHOD(JuceFixture, "ws039c closeflow: with no link the save fails on screen and nothing quits",
                 "[ws039c][close][flow]")
{
    auto mock = makeMock();
    ProtocolRackSource lonely;
    AppShell shell(*mock, staticOptions());
    shell.setSize(1280, 760);
    std::vector<bool> quits;
    const backlinedsp::testing::ScratchDir scratchDocs(
        "ws039c-nolink"); // WS-250: dentro de build/, no en la carpeta del sistema
    const auto docs = juce::File(juce::String::fromUTF8(scratchDocs.path().string().c_str())).getChildFile("docs");
    CloseFlow flow(lonely, shell, [&](bool save) { quits.push_back(save); }, docs.getFullPathName().toStdString());
    flow.handle(CloseAction::SaveAndQuit);
    CHECK(quits.empty());
    CHECK_FALSE(flow.saving());
    REQUIRE(shell.closePanelVisible());
    CHECK(shell.closeView().title == "No se pudo guardar la sesi\xC3\xB3n");
    CHECK(shell.closeButton(0)->text() == "Reintentar");
    docs.deleteRecursively();
}

TEST_CASE_METHOD(JuceFixture, "ws039c closeflow: a failed save reply brings the panel back with the engine text",
                 "[ws039c][close][flow]")
{
    RealRig rig;
    AppShell shell(rig.source, staticOptions());
    shell.setSize(1280, 760);
    std::vector<bool> quits;
    CloseFlow flow(
        rig.source, shell, [&](bool save) { quits.push_back(save); }, (rig.scratch / "docs").generic_string());
    shell.onCloseAction = [&](CloseAction action) { flow.handle(action); };
    rig.makeDirty();
    flow.handle(CloseAction::SaveAndQuit);
    REQUIRE(flow.saving());

    // Una respuesta ajena nunca la consume el cierre.
    CommandOutcome unrelated;
    unrelated.type = "channel.set";
    CHECK_FALSE(flow.handleOutcome(unrelated));
    CHECK(flow.saving());

    // La del guardado, con error: el panel vuelve con el texto del motor y no se sale.
    CommandOutcome failed;
    failed.type = "session.save";
    failed.result = CommandResult::Invalid;
    failed.errorCode = "session.io";
    failed.message = "No se pudo guardar la sesion: disco lleno";
    CHECK(flow.handleOutcome(failed));
    CHECK(quits.empty());
    CHECK_FALSE(flow.saving());
    REQUIRE(shell.closePanelVisible());
    CHECK(shell.closeView().detail == "No se pudo guardar la sesion: disco lleno");
    CHECK(shell.closeButton(0)->text() == "Reintentar");

    // Reintentar vuelve a pedir el guardado.
    shell.closeButton(0)->onClick();
    CHECK(flow.saving());
}

// ---------------------------------------------------------------------------------------------------------------
// CC2: barra superior en SHOW
// ---------------------------------------------------------------------------------------------------------------

namespace
{
bool overlap(const juce::Rectangle<int>& a, const juce::Rectangle<int>& b)
{
    return !a.isEmpty() && !b.isEmpty() && a.intersects(b);
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws039c topbar: in SHOW mode brand, name and badge never overlap at any size",
                 "[ws039c][topbar][widget]")
{
    auto mock = makeMock();
    REQUIRE(mock->setShowMode(true) == CommandResult::Ok);
    for (const auto density : {Density::Compact, Density::Normal, Density::Touch})
        for (int width = 640; width <= 1920; width += 64)
        {
            RackTopBar bar;
            bar.setStyle(Theme(ThemeMode::Dark), density);
            bar.setSize(width, RackTopBar::preferredHeight(density));
            bar.setState(mock->state());
            const auto& g = bar.titleGeometry();
            INFO("density=" << densityName(density) << " width=" << width);
            // La insignia nunca desaparece mientras la zona de titulo tenga algo de sitio (a 640 px en Tactil las
            // demas piezas de la barra ya ocupan todo el ancho; ninguna ventana real baja de ahi).
            if (bar.titleArea().getWidth() >= 48)
                CHECK_FALSE(g.badge.isEmpty());
            CHECK_FALSE(overlap(g.brand, g.name));
            CHECK_FALSE(overlap(g.name, g.badge));
            CHECK_FALSE(overlap(g.brand, g.badge));
            for (const auto& r : {g.brand, g.name, g.badge})
                CHECK((r.isEmpty() || bar.titleArea().contains(r)));
        }
}

TEST_CASE_METHOD(JuceFixture, "ws039c topbar: Tactil at 1024 px keeps the SHOW badge instead of squeezing the name",
                 "[ws039c][topbar][widget]")
{
    auto mock = makeMock();
    REQUIRE(mock->setShowMode(true) == CommandResult::Ok);
    RackTopBar bar;
    bar.setStyle(Theme(ThemeMode::Dark), Density::Touch);
    bar.setSize(1024, RackTopBar::preferredHeight(Density::Touch));
    bar.setState(mock->state());
    const auto& g = bar.titleGeometry();
    CHECK_FALSE(g.badge.isEmpty());
    // O el nombre se lee entero con su minimo, o no se dibuja: nunca queda apretado contra la insignia.
    CHECK((g.name.isEmpty() || g.name.getWidth() >= 7 * metricsFor(Density::Touch).fontHeight));
}

TEST_CASE_METHOD(JuceFixture, "ws039c topbar: a wide bar shows the full badge text and the whole name",
                 "[ws039c][topbar][widget]")
{
    auto mock = makeMock();
    REQUIRE(mock->setShowMode(true) == CommandResult::Ok);
    RackTopBar bar;
    bar.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    bar.setSize(1920, RackTopBar::preferredHeight(Density::Normal));
    bar.setState(mock->state());
    CHECK(bar.titleGeometry().badgeText == BadgeText::Full);
    CHECK_FALSE(bar.titleGeometry().name.isEmpty());
    CHECK_FALSE(bar.titleGeometry().brand.isEmpty());
}

TEST_CASE_METHOD(JuceFixture, "ws039c topbar: outside SHOW mode there is no badge", "[ws039c][topbar][widget]")
{
    auto mock = makeMock();
    RackTopBar bar;
    bar.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    bar.setSize(1280, RackTopBar::preferredHeight(Density::Normal));
    bar.setState(mock->state());
    CHECK(bar.titleGeometry().badge.isEmpty());
    CHECK_FALSE(bar.titleGeometry().name.isEmpty());
}

// ---------------------------------------------------------------------------------------------------------------
// CC3/CC4: la biblioteca en la shell y los huecos
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws039c shell: the Plugins button shows the catalog of the real engine",
                 "[ws039c][library][shell]")
{
    RealRig rig;
    AppShell shell(rig.source, staticOptions());
    shell.setSize(1280, 760);
    shell.setInputsProvider([&] { return rig.inputs(); });
    shell.rack().setPluginLibrary(&rig.source, rig.scratch / "prefs");

    shell.rack().runAction("view:plugins");
    REQUIRE(shell.rack().pluginsVisible());
    auto* view = shell.rack().pluginsView();
    REQUIRE(view != nullptr);
    CHECK(view->totalPlugins() == 0); // sin escaneo automatico al arrancar: el catalogo empieza vacio

    REQUIRE(rig.source.startScan(false) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return view->totalPlugins() == 3; }));
    CHECK(view->rowCount() == 3);
    REQUIRE(view->rowPlugin(0) != nullptr);
    CHECK(view->rowPlugin(0)->ref.vendor == "FakeVendor");
    CHECK_FALSE(modalOpen());
}

TEST_CASE_METHOD(JuceFixture, "ws039c mock: removeChannel takes the channel, its plugins and what points at it",
                 "[ws039c][channel]")
{
    auto mock = makeMock();
    const auto channels = mock->state().channels.size();
    const auto first = mock->state().channels.front().id;
    CHECK(mock->removeChannel(ChannelId{99}) == CommandResult::NotFound);
    CHECK(mock->removeChannel(first) == CommandResult::Ok);
    CHECK(mock->state().channels.size() == channels - 1);
    for (const auto& c : mock->state().channels)
        CHECK(c.id != first);
    REQUIRE(mock->setShowMode(true) == CommandResult::Ok);
    CHECK(mock->removeChannel(mock->state().channels.front().id) == CommandResult::Locked);
}

TEST_CASE("ws039c unsupported: the UI text for a gap is Aun no disponible", "[ws039c][channel]")
{
    CHECK(describeResult(CommandResult::Unsupported) == "A\xC3\xBAn no disponible");
    const auto notice = noticeForOutcome(CommandResult::Unsupported, "");
    REQUIRE(notice.has_value());
    CHECK(notice->text == "A\xC3\xBAn no disponible");
    CHECK(notice->kind == NoticeKind::Warning); // un hueco no es un fallo: la accion simplemente no existe todavia
}
