// WS-059: teclado en la app (atajos de snapshot, recall por keyTrigger, Ctrl/Cmd+K, Esc), paleta de comandos y barra de
// la pantalla del plugin. Las pulsaciones se construyen con juce::KeyPress en código y pasan por AppShell::keyPressed,
// el mismo manejador que recibe una pulsación real que ningún hijo consumió: nunca se envía entrada al sistema, no hay
// ventanas y el foco real no interviene (la sonda de foco de texto se sustituye). Motor simulado y motor real en
// proceso (carpeta de datos y puertos propios). Nombres de caso sólo ASCII (ctest/Windows).

#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/CloseFlow.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "backlinedsp/ui/rack/RackLogic.h"

#include <catch2/catch_test_macros.hpp>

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
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

std::unique_ptr<MockEngine> makeMock()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(MockEngine::loadFile(std::filesystem::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline",
                                 MockScenario::Demo, EditionLimits::unlimited(), engine, error));
    return engine;
}

AppShellOptions options(Density d = Density::Normal, ThemeMode t = ThemeMode::Dark)
{
    AppShellOptions o;
    o.animate = false;
    o.autoRefresh = false;
    o.density = d;
    o.theme = t;
    return o;
}

juce::KeyPress key(Key k, bool primary = false, bool shift = false)
{
    return keyPressFromChord(KeyChord{k, primary, shift, false});
}

bool modalOpen()
{
    return juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0;
}

/// Shell sobre el motor simulado, con el foco de texto bajo control.
struct MockShell
{
    explicit MockShell(Density d = Density::Normal, ThemeMode t = ThemeMode::Dark, int w = 1280, int h = 760)
        : mock(makeMock()), shell(*mock, options(d, t))
    {
        shell.setSize(w, h);
        shell.setTextFocusProbe([this] { return textFocus; });
        shell.refresh(0);
    }
    SnapshotId snapshotId(std::size_t index) const
    {
        return mock->state().snapshots.at(index).id;
    }
    bool press(const juce::KeyPress& k)
    {
        return shell.keyPressed(k);
    }
    std::unique_ptr<MockEngine> mock;
    AppShell shell;
    bool textFocus = false;
};

std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------
// Teclado sobre el motor simulado
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws059 mock: a function key recalls the snapshot that owns it", "[ws059][mock][keys]")
{
    MockShell s;
    REQUIRE(s.mock->state().snapshots.size() >= 3);
    REQUIRE(s.mock->setSnapshotKeyTrigger(s.snapshotId(2), "F2") == CommandResult::Ok);
    REQUIRE(s.mock->setSnapshotKeyTrigger(s.snapshotId(1), "ctrl+1") == CommandResult::Ok);
    s.shell.refresh(10);
    CHECK(s.shell.keyMap().chordOf(s.snapshotId(2)) == KeyChord{functionKey(2), false, false, false});

    CHECK(s.press(juce::KeyPress(juce::KeyPress::F2Key)));
    CHECK(s.mock->state().activeSnapshotIndex == 2);
    CHECK(s.press(key(digitKey(1), true)));
    CHECK(s.mock->state().activeSnapshotIndex == 1);
    CHECK_FALSE(s.press(juce::KeyPress(juce::KeyPress::F7Key))); // nadie la tiene: sigue su camino
    CHECK(s.mock->state().activeSnapshotIndex == 1);
    CHECK_FALSE(modalOpen());
}

TEST_CASE_METHOD(JuceFixture, "ws059 mock: page keys and brackets step the snapshot", "[ws059][mock][keys]")
{
    MockShell s;
    s.mock->recallSnapshot(s.snapshotId(1));
    REQUIRE(s.mock->state().activeSnapshotIndex == 1);
    CHECK(s.press(juce::KeyPress(juce::KeyPress::pageDownKey)));
    CHECK(s.mock->state().activeSnapshotIndex == 2);
    CHECK(s.press(juce::KeyPress(juce::KeyPress::pageUpKey)));
    CHECK(s.mock->state().activeSnapshotIndex == 1);
    CHECK(s.press(juce::KeyPress('[', juce::ModifierKeys(), '[')));
    CHECK(s.mock->state().activeSnapshotIndex == 0);
    CHECK(s.press(juce::KeyPress(']', juce::ModifierKeys(), ']')));
    CHECK(s.mock->state().activeSnapshotIndex == 1);
    // corchete que el teclado pide con AltGr (Ctrl+Alt en Windows)
    CHECK(s.press(juce::KeyPress(
        '[', juce::ModifierKeys(juce::ModifierKeys::ctrlModifier | juce::ModifierKeys::altModifier), '[')));
    CHECK(s.mock->state().activeSnapshotIndex == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws059 mock: digits switch modes, also in SHOW, and do nothing while typing",
                 "[ws059][mock][keys][show]")
{
    MockShell s;
    CHECK(s.press(juce::KeyPress('3')));
    CHECK(s.shell.rack().currentView() == RackView::MainView::Snapshots);
    // WS-114 (c): la 4 es Canales y abre su vista
    CHECK(s.press(juce::KeyPress('4')));
    CHECK(s.shell.rack().currentView() == RackView::MainView::Channels);
    CHECK(s.shell.rack().currentMode() == Mode::Channels);
    CHECK(s.press(juce::KeyPress('2')));
    CHECK(s.shell.rack().currentView() == RackView::MainView::Chain);
    CHECK(s.press(juce::KeyPress('1')));
    CHECK(s.shell.rack().currentView() == RackView::MainView::Rack);

    // foco en un campo de texto: el digito es del campo
    s.textFocus = true;
    CHECK_FALSE(s.press(juce::KeyPress('3')));
    CHECK(s.shell.rack().currentView() == RackView::MainView::Rack);
    s.textFocus = false;

    // SHOW: la navegacion es libre (ADR-0012 decision 5): las teclas de modo valen y el recall sigue
    REQUIRE(s.mock->setShowMode(true) == CommandResult::Ok);
    s.shell.refresh(20);
    CHECK(s.press(juce::KeyPress('3')));
    CHECK(s.shell.rack().currentView() == RackView::MainView::Snapshots);
    CHECK(s.press(juce::KeyPress('1')));
    CHECK(s.shell.rack().currentView() == RackView::MainView::Rack);
    CHECK(s.press(juce::KeyPress(juce::KeyPress::pageDownKey)));
    CHECK(s.mock->state().activeSnapshotIndex >= 0);
}

TEST_CASE_METHOD(JuceFixture, "ws059 mock: keyTrigger recalls in SHOW and a text field does not block function keys",
                 "[ws059][mock][keys][show]")
{
    MockShell s;
    REQUIRE(s.mock->setSnapshotKeyTrigger(s.snapshotId(2), "F3") == CommandResult::Ok);
    REQUIRE(s.mock->setShowMode(true) == CommandResult::Ok);
    s.shell.refresh(10);
    s.textFocus = true;
    CHECK(s.press(juce::KeyPress(juce::KeyPress::F3Key)));
    CHECK(s.mock->state().activeSnapshotIndex == 2);
}

TEST_CASE_METHOD(JuceFixture, "ws059 mock: two snapshots with one key warn once and the first wins",
                 "[ws059][mock][keys]")
{
    MockShell s;
    REQUIRE(s.mock->setSnapshotKeyTrigger(s.snapshotId(1), "F4") == CommandResult::Ok);
    REQUIRE(s.mock->setSnapshotKeyTrigger(s.snapshotId(2), "F4") == CommandResult::Ok);
    s.shell.refresh(10);
    // WS-253 (a): dos cues con la misma tecla es algo que el usuario no provocó ahora: va a la LISTA de avisos
    // (indicador en ámbar), una vez, y no a la línea de motivo.
    CHECK_FALSE(s.shell.noticeVisible());
    const auto* conflict = s.shell.noticeCenter().find("keys.conflict");
    REQUIRE(conflict != nullptr);
    CHECK(conflict->text.find("F4") != std::string::npos);
    CHECK(s.shell.noticeCenter().state().look == AlertsLook::Amber);
    CHECK(s.shell.noticeCenter().size() == 1);
    CHECK(s.shell.keyMap().conflicts().size() == 1);
    CHECK(s.press(juce::KeyPress(juce::KeyPress::F4Key)));
    CHECK(s.mock->state().activeSnapshotIndex == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws059 mock: Ctrl+S asks to save and Esc reaches the close panel", "[ws059][mock][keys]")
{
    MockShell s;
    int saves = 0;
    s.shell.onSaveRequested = [&] { ++saves; };
    CHECK(s.press(key(letterKey('S'), true)));
    CHECK(saves == 1);

    // Sin enlace no hay a quien pedirselo
    ShellInputs inputs{ConnectionStatus::Reconnecting, true, {}};
    s.shell.setInputsProvider([&] { return inputs; });
    s.shell.refresh(5);
    CHECK(s.press(key(letterKey('S'), true)));
    CHECK(saves == 1);
    CHECK(s.shell.noticeVisible());
    inputs.connection = ConnectionStatus::Connected;
    s.shell.refresh(6);

    // Panel de cierre (hallazgo de WS-039 c): Esc = Cancelar por la logica, y mientras esta abierto nada mas actua.
    s.shell.showCloseView(describeClose({true, ConnectionStatus::Connected, true, false, true, "Show"}));
    REQUIRE(s.shell.closePanelVisible());
    CHECK(s.press(juce::KeyPress('3')));
    CHECK(s.shell.rack().currentView() == RackView::MainView::Rack);
    CHECK(s.press(key(letterKey('S'), true)));
    CHECK(saves == 1);
    CHECK(s.press(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK_FALSE(s.shell.closePanelVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws059 mock: without state the shell leaves the keys alone", "[ws059][mock][keys]")
{
    MockShell s;
    ShellInputs inputs{ConnectionStatus::Reconnecting, false, {}};
    s.shell.setInputsProvider([&] { return inputs; });
    s.shell.refresh(5);
    REQUIRE_FALSE(s.shell.rack().isVisible());
    CHECK_FALSE(s.press(juce::KeyPress(juce::KeyPress::pageDownKey)));
    CHECK_FALSE(s.press(key(letterKey('K'), true)));
    CHECK_FALSE(s.shell.paletteVisible());
}

// ---------------------------------------------------------------------------------------------------------------
// Paleta de comandos
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws059 palette: Ctrl+K opens it with every command and it is not modal",
                 "[ws059][palette][widget]")
{
    MockShell s;
    CHECK_FALSE(s.shell.paletteVisible());
    CHECK(s.press(key(letterKey('K'), true)));
    REQUIRE(s.shell.paletteVisible());
    auto& p = s.shell.palette();
    // La paleta rotula los atajos con «Cmd» en macOS y «Ctrl» en el resto (como AppShell::openPalette).
    const bool mac = (juce::SystemStats::getOperatingSystemType() & juce::SystemStats::MacOSX) != 0;
    const auto expected = buildPaletteCommands(s.mock->state(), true, s.shell.keyMap(), mac);
    CHECK(p.results() == expected);
    CHECK(p.selectedIndex() == 0);
    CHECK(p.query().isEmpty());
    CHECK(s.shell.getLocalBounds().contains(p.box()));
    CHECK_FALSE(modalOpen());
    // abierta, se queda con el teclado: un digito no cambia de vista
    CHECK(s.press(juce::KeyPress('3')));
    CHECK(s.shell.rack().currentView() == RackView::MainView::Rack);
    // Ctrl+K otra vez la cierra
    CHECK(s.press(key(letterKey('K'), true)));
    CHECK_FALSE(s.shell.paletteVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws059 palette: typing filters without accents and an empty result is safe",
                 "[ws059][palette][widget]")
{
    MockShell s;
    s.shell.openPalette();
    auto& p = s.shell.palette();
    const auto all = p.results().size();
    p.setQuery("CANCION");
    REQUIRE(p.results().size() >= 1);
    CHECK(p.results().size() < all);
    for (const auto& r : p.results())
        CHECK(r.action == PaletteAction::RecallSnapshot);
    CHECK(p.selectedIndex() == 0);
    p.setQuery("zzzz");
    CHECK(p.results().empty());
    CHECK(p.selectedIndex() == -1);
    CHECK_FALSE(p.runSelected());
    CHECK(p.isOpen());
    p.moveSelection(1); // sin resultados no hace nada
    CHECK(p.selectedIndex() == -1);
    p.setQuery({});
    CHECK(p.results().size() == all);
}

TEST_CASE_METHOD(JuceFixture, "ws059 palette: arrows wrap and keep the chosen row visible", "[ws059][palette][widget]")
{
    MockShell s(Density::Normal, ThemeMode::Dark, 1280, 760);
    s.shell.openPalette();
    auto& p = s.shell.palette();
    const int n = static_cast<int>(p.results().size());
    REQUIRE(n > CommandPalette::maxVisibleRows);
    CHECK(p.handleKey(juce::KeyPress(juce::KeyPress::upKey))); // da la vuelta al principio
    CHECK(p.selectedIndex() == n - 1);
    const auto row = p.rowBounds(n - 1);
    CHECK(p.listBounds().contains(row));
    CHECK(p.handleKey(juce::KeyPress(juce::KeyPress::downKey)));
    CHECK(p.selectedIndex() == 0);
    CHECK(p.listBounds().contains(p.rowBounds(0)));
    CHECK(p.handleKey(juce::KeyPress(juce::KeyPress::pageDownKey)));
    CHECK(p.selectedIndex() == CommandPalette::maxVisibleRows);
    CHECK(p.listBounds().contains(p.rowBounds(p.selectedIndex())));
    CHECK_FALSE(p.handleKey(juce::KeyPress('a')));
}

TEST_CASE_METHOD(JuceFixture, "ws059 palette: Enter runs the chosen recall and Esc closes", "[ws059][palette][widget]")
{
    MockShell s;
    int closed = 0;
    s.shell.openPalette();
    s.shell.palette().onClosed = [&] { ++closed; };
    s.shell.palette().setQuery("recall cierre");
    REQUIRE(s.shell.palette().results().size() == 1);
    CHECK(s.press(juce::KeyPress(juce::KeyPress::returnKey)));
    CHECK_FALSE(s.shell.paletteVisible());
    CHECK(closed == 1);
    CHECK(s.mock->state().activeSnapshotIndex >= 0);
    const auto& active = s.mock->state().snapshots[static_cast<std::size_t>(s.mock->state().activeSnapshotIndex)];
    CHECK(active.name.find("cierre") != std::string::npos);

    s.shell.openPalette();
    CHECK(s.press(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK_FALSE(s.shell.paletteVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws059 palette: a row tap runs the view command", "[ws059][palette][widget]")
{
    MockShell s;
    s.shell.openPalette();
    auto& p = s.shell.palette();
    p.setQuery("cues"); // WS-114 (b): el modo se llama Cues
    REQUIRE(p.results().size() >= 1);
    REQUIRE(p.results()[0].action == PaletteAction::ShowCues);
    CHECK(p.activate(0)); // lo mismo que el toque en la fila
    CHECK(s.shell.rack().currentView() == RackView::MainView::Snapshots);
    CHECK_FALSE(p.isOpen());
    CHECK_FALSE(p.activate(0)); // ya no hay resultados vigentes que elegir fuera de rango
}

TEST_CASE_METHOD(JuceFixture, "ws059 palette: go to channel brings its column into view", "[ws059][palette][widget]")
{
    MockShell s(Density::Normal, ThemeMode::Dark, 700, 760); // estrecho: las columnas desbordan y hay desplazamiento
    s.shell.rack().runAction("view:snapshots");
    s.shell.openPalette();
    auto& p = s.shell.palette();
    const auto channels = s.mock->state().channels;
    REQUIRE(channels.size() >= 4);
    p.setQuery("ir a canal " + juce::String(static_cast<int>(channels.size())));
    REQUIRE(p.results().size() >= 1);
    REQUIRE(p.results()[0].action == PaletteAction::GoToChannel);
    CHECK(p.results()[0].channel == channels.back().id);
    CHECK(p.runSelected());
    CHECK(s.shell.rack().currentView() == RackView::MainView::Rack);
    auto* col = s.shell.rack().column(static_cast<int>(channels.size()) - 1);
    REQUIRE(col != nullptr);
    const auto inView = col->getScreenBounds();
    CHECK(inView.getRight() <= s.shell.rack().getScreenBounds().getRight() + 1);
}

TEST_CASE_METHOD(JuceFixture, "ws059 palette: SHOW hides only what the library drawer and SHOW itself need",
                 "[ws059][palette][widget][show]")
{
    MockShell s;
    REQUIRE(s.mock->setShowMode(true) == CommandResult::Ok);
    s.shell.refresh(10);
    s.shell.openPalette();
    for (const auto& r : s.shell.palette().results())
    {
        CHECK(r.action != PaletteAction::ShowPlugins); // el cajon de la biblioteca no se abre con SHOW
        CHECK(r.action != PaletteAction::EnableShowMode);
    }
    // WS-114 (b), ADR-0012 decision 5: los modos siguen accesibles con SHOW (la Cadena en solo lectura).
    s.shell.palette().setQuery("cadena");
    CHECK_FALSE(s.shell.palette().results().empty());
    s.shell.palette().setQuery("recall");
    CHECK_FALSE(s.shell.palette().results().empty());
}

TEST_CASE_METHOD(JuceFixture, "ws059 palette: no link lists only local commands", "[ws059][palette][widget][link]")
{
    MockShell s;
    ShellInputs inputs{ConnectionStatus::Reconnecting, true, {}};
    s.shell.setInputsProvider([&] { return inputs; });
    s.shell.refresh(5);
    s.shell.openPalette();
    for (const auto& r : s.shell.palette().results())
    {
        CHECK(r.action != PaletteAction::RecallSnapshot);
        CHECK(r.action != PaletteAction::SaveSession);
    }
    s.shell.palette().setQuery("ir a canal");
    CHECK_FALSE(s.shell.palette().results().empty());
}

TEST_CASE_METHOD(JuceFixture, "ws059 palette: touch rows and the bottom bar button meet the touch target",
                 "[ws059][palette][widget][touch]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        MockShell s(d, ThemeMode::Dark, 1280, 800);
        INFO(densityName(d));
        auto& button = s.shell.rack().modeBar().paletteButton();
        CHECK(button.getHeight() >= minTouchTarget(d));
        CHECK(button.getWidth() >= minTouchTarget(d));
        CHECK(button.isVisible());
        // WS-091: la paleta es un boton de icono propio (`palette`), sin texto, con su nombre accesible.
        CHECK(button.text().isEmpty());
        CHECK(button.getTitle() == juce::String::fromUTF8("Paleta de comandos"));
        button.onClick(); // el toque en la barra abre la paleta
        REQUIRE(s.shell.paletteVisible());
        auto& p = s.shell.palette();
        CHECK(p.rowHeight() == minTouchTarget(d));
        CHECK(p.rowBounds(0).getHeight() >= minTouchTarget(d));
        CHECK(p.searchBox().getHeight() >= minTouchTarget(d));
        CHECK(s.shell.getLocalBounds().contains(p.box()));
        button.onClick(); // y otro toque la cierra
        CHECK_FALSE(s.shell.paletteVisible());
    }
}

TEST_CASE_METHOD(JuceFixture, "ws059 palette: it fits a short window and scrolls", "[ws059][palette][widget]")
{
    MockShell s(Density::Touch, ThemeMode::Dark, 1024, 420);
    s.shell.openPalette();
    auto& p = s.shell.palette();
    CHECK(s.shell.getLocalBounds().contains(p.box()));
    p.select(static_cast<int>(p.results().size()) - 1);
    CHECK(p.listBounds().contains(p.rowBounds(p.selectedIndex())));
}

// ---------------------------------------------------------------------------------------------------------------
// Barra de la pantalla del plugin (CA4)
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws059 plugin screen: the bar is 44 px in Normal and 56 px in Touch",
                 "[ws059][plugin][touch]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        auto mock = makeMock();
        PluginScreen screen(*mock);
        screen.setStyle(Theme(ThemeMode::Dark), d);
        screen.setSize(1280, 800);
        screen.showPlugin(PluginId{3});
        INFO(densityName(d));
        // WS-091: la barra mide ctl + 2 barPad (60 en Normal, 72 en Tactil) y los botones siguen midiendo ctl.
        const int expected = d == Density::Touch ? 56 : 44;
        const int bar = d == Density::Touch ? 72 : 60;
        CHECK(PluginScreen::headerHeight(d) == bar);
        CHECK(screen.headerBounds().getHeight() == bar);
        for (auto* c : std::initializer_list<juce::Component*>{&screen.backButton(), &screen.previousButton(),
                                                               &screen.nextButton(), &screen.bypassToggle()})
        {
            CHECK(c->getHeight() == expected);
            CHECK(c->getWidth() >= expected);
            CHECK(screen.headerBounds().contains(c->getBounds()));
        }
        // cambiar de densidad en caliente recoloca la barra
        screen.setStyle(Theme(ThemeMode::Dark), d == Density::Touch ? Density::Normal : Density::Touch);
        CHECK(screen.headerBounds().getHeight() == (d == Density::Touch ? 60 : 72));
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Motor real en proceso
// ---------------------------------------------------------------------------------------------------------------

namespace
{
SessionModel sessionWithKeys()
{
    auto session = routingSession();
    REQUIRE_FALSE(session.snapshots.empty());
    session.snapshots[0].keyTrigger = "F1";
    for (std::uint32_t id = 2; id <= 3; ++id)
    {
        auto extra = session.snapshots[0];
        extra.id = SnapshotId{id};
        extra.name = id == 2 ? "Dos" : "Tres";
        extra.keyTrigger = id == 2 ? "ctrl+2" : "";
        extra.trigger.reset();
        session.snapshots.push_back(extra);
    }
    session.nextId.sn = 4;
    return session;
}

struct KeyRig
{
    KeyRig()
        : engine(sessionWithKeys(),
                 [&](EngineOptions& o)
                 {
                     o.firstPort = nextPort();
                     o.lastPort = static_cast<std::uint16_t>(o.firstPort + 4);
                     o.limits = EditionLimits::unlimited();
                 })
    {
    }

    void connect()
    {
        source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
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

    ShellInputs inputs() const
    {
        return {source.state().connection, source.hasState(), {}};
    }

    TestEngine engine;
    ProtocolRackSource source;
    double clock = 0.0;
};

bool connected(KeyRig& rig)
{
    return rig.source.hasState() && rig.source.state().connection == ConnectionStatus::Connected;
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws059 real engine: keyTrigger from the session reaches the shell and recalls",
                 "[ws059][real]")
{
    KeyRig rig;
    AppShell shell(rig.source, options());
    shell.setSize(1280, 760);
    shell.setTextFocusProbe([] { return false; });
    shell.setInputsProvider([&] { return rig.inputs(); });
    rig.connect();
    REQUIRE(rig.waitFor([&] { return connected(rig); }));
    shell.refresh(100);

    const auto& snaps = rig.source.state().snapshots;
    REQUIRE(snaps.size() == 3);
    CHECK(snaps[0].keyTrigger == "F1");
    CHECK(snaps[1].keyTrigger == "ctrl+2");
    CHECK(shell.keyMap().chordOf(snaps[1].id) == KeyChord{digitKey(2), true, false, false});

    CHECK(shell.keyPressed(key(digitKey(2), true)));
    CHECK(rig.waitFor([&] { return rig.source.state().activeSnapshotIndex == 1; }));
    CHECK(shell.keyPressed(juce::KeyPress(juce::KeyPress::F1Key)));
    CHECK(rig.waitFor([&] { return rig.source.state().activeSnapshotIndex == 0; }));
    CHECK_FALSE(modalOpen());
}

TEST_CASE_METHOD(JuceFixture, "ws059 real engine: page keys step snapshots through the protocol", "[ws059][real]")
{
    KeyRig rig;
    AppShell shell(rig.source, options());
    shell.setSize(1280, 760);
    shell.setTextFocusProbe([] { return false; });
    shell.setInputsProvider([&] { return rig.inputs(); });
    rig.connect();
    REQUIRE(rig.waitFor([&] { return connected(rig); }));
    shell.refresh(100);

    REQUIRE(shell.keyPressed(juce::KeyPress(juce::KeyPress::F1Key)));
    REQUIRE(rig.waitFor([&] { return rig.source.state().activeSnapshotIndex == 0; }));
    CHECK(shell.keyPressed(juce::KeyPress(juce::KeyPress::pageDownKey)));
    CHECK(rig.waitFor([&] { return rig.source.state().activeSnapshotIndex == 1; }));
    CHECK(shell.keyPressed(juce::KeyPress(']', juce::ModifierKeys(), ']')));
    CHECK(rig.waitFor([&] { return rig.source.state().activeSnapshotIndex == 2; }));
    CHECK(shell.keyPressed(juce::KeyPress(juce::KeyPress::pageUpKey)));
    CHECK(rig.waitFor([&] { return rig.source.state().activeSnapshotIndex == 1; }));
}

TEST_CASE_METHOD(JuceFixture, "ws059 real engine: SHOW keeps the recall keys and the mode keys", "[ws059][real][show]")
{
    KeyRig rig;
    AppShell shell(rig.source, options());
    shell.setSize(1280, 760);
    shell.setTextFocusProbe([] { return false; });
    shell.setInputsProvider([&] { return rig.inputs(); });
    rig.connect();
    REQUIRE(rig.waitFor([&] { return connected(rig); }));
    shell.refresh(100);

    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    shell.refresh(110);

    CHECK(shell.keyPressed(juce::KeyPress('3'))); // WS-114 (b): la tecla de Cues vale con SHOW
    CHECK(shell.rack().currentView() == RackView::MainView::Snapshots);
    CHECK(shell.keyPressed(juce::KeyPress('1')));
    CHECK(shell.rack().currentView() == RackView::MainView::Rack);
    CHECK(shell.keyPressed(key(digitKey(2), true)));
    CHECK(rig.waitFor([&] { return rig.source.state().activeSnapshotIndex == 1; }));

    shell.openPalette();
    for (const auto& r : shell.palette().results())
        CHECK(r.action != PaletteAction::ShowPlugins);
    shell.closePalette();
}

TEST_CASE_METHOD(JuceFixture, "ws059 real engine: the palette recalls a snapshot and saves through the shell",
                 "[ws059][real]")
{
    KeyRig rig;
    AppShell shell(rig.source, options());
    shell.setSize(1280, 760);
    shell.setTextFocusProbe([] { return false; });
    shell.setInputsProvider([&] { return rig.inputs(); });
    int saves = 0;
    shell.onSaveRequested = [&] { ++saves; };

    // Antes de conectar no hay estado: ni paleta ni atajos
    shell.refresh(0);
    CHECK_FALSE(shell.keyPressed(key(letterKey('K'), true)));

    rig.connect();
    REQUIRE(rig.waitFor([&] { return connected(rig); }));
    shell.refresh(100);
    REQUIRE(shell.keyPressed(key(letterKey('K'), true)));
    REQUIRE(shell.paletteVisible());
    shell.palette().setQuery("recall tres");
    REQUIRE(shell.palette().results().size() == 1);
    CHECK(shell.palette().runSelected());
    CHECK(rig.waitFor([&] { return rig.source.state().activeSnapshotIndex == 2; }));

    CHECK(shell.keyPressed(key(letterKey('S'), true)));
    CHECK(saves == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws059 real engine: Ctrl+S saves through CloseFlow without quitting",
                 "[ws059][real][save]")
{
    KeyRig rig;
    AppShell shell(rig.source, options());
    shell.setSize(1280, 760);
    shell.setTextFocusProbe([] { return false; });
    shell.setInputsProvider([&] { return rig.inputs(); });
    std::vector<bool> quits;
    const auto docs = std::filesystem::temp_directory_path() / "ws059-docs";
    CloseFlow flow(rig.source, shell, [&](bool save) { quits.push_back(save); }, docs.generic_string());
    rig.source.setOutcomeListener([&](const CommandOutcome& o) { flow.handleOutcome(o); });
    shell.onSaveRequested = [&] { flow.save(); };
    rig.connect();
    REQUIRE(rig.waitFor([&] { return connected(rig); }));
    shell.refresh(100);
    REQUIRE(rig.source.addChannel("Extra") == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().sessionDirty; }));

    CHECK(shell.keyPressed(key(letterKey('S'), true)));
    CHECK(quits.empty()); // guardar no cierra la app
    CHECK(rig.waitFor([&]
                      { return !rig.source.state().sessionDirty; })); // el punto «●» desaparece: esa es la confirmación
    CHECK_FALSE(shell.noticeVisible()); // WS-249 (b): guardar ya no avisa «Sesión guardada.»
    std::error_code ec;
    std::filesystem::remove_all(docs, ec);
}
