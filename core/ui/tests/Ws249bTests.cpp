// WS-249 (b): sesiones en la interfaz y barra de menús, con la shell fuera del escritorio y el motor simulado. Los
// diálogos del sistema NUNCA se abren: `CloseFlow::Dialogs` se inyecta y el test responde cuando quiere (así se prueba
// también que son asíncronos). Ni ventanas reales, ni entrada simulada del sistema, ni carpeta de datos real.
// Nombres de caso sólo ASCII (ctest/Windows).

#include "AlertsProbe.h"
#include "backlinedsp/ui/AppRoot.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/BacklineDSPLookAndFeel.h"
#include "backlinedsp/ui/CloseFlow.h"
#include "backlinedsp/ui/PanicMenu.h"
#include "backlinedsp/ui/rack/KeyMap.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/PaletteLogic.h"
#include "backlinedsp/ui/rack/SessionLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <optional>

using namespace backlinedsp;
using namespace backlinedsp::ui;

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

juce::KeyPress key(Key k, bool primary = false, bool shift = false, bool alt = false)
{
    return keyPressFromChord(KeyChord{k, primary, shift, alt});
}

const std::string kDocs = "C:/Users/test/Documents";
const std::string kSaved = "C:/Users/test/Documents/BacklineDSP/Gira.backline";

CommandOutcome outcome(const std::string& type, CommandResult result = CommandResult::Ok, const std::string& code = {},
                       const std::string& message = {})
{
    CommandOutcome o;
    o.type = type;
    o.result = result;
    o.errorCode = code;
    o.message = message;
    return o;
}

/// Shell + flujo de sesiones sobre el motor simulado, con los diálogos del sistema inyectados y diferidos.
struct FlowRig
{
    explicit FlowRig(Density d = Density::Normal)
        : mock(makeMock()), shell(*mock, options(d)),
          flow(*mock, shell, [this](bool save) { quits.push_back(save); }, kDocs)
    {
        shell.setSize(1280, 760);
        shell.setTextFocusProbe([] { return false; });
        shell.onCloseAction = [this](CloseAction action) { flow.handle(action); };
        shell.onSaveRequested = [this] { flow.save(); };
        shell.onSessionRequest = [this](const SessionRequest& request) { flow.request(request); };
        CloseFlow::Dialogs dialogs;
        dialogs.chooseOpen = [this](const std::string& startDir, std::function<void(const std::string&)> chosen)
        {
            openStartDirs.push_back(startDir);
            answerOpen = std::move(chosen);
        };
        dialogs.chooseSave = [this](const std::string& suggested, std::function<void(const std::string&)> chosen)
        {
            saveSuggestions.push_back(suggested);
            answerSave = std::move(chosen);
        };
        flow.setDialogs(std::move(dialogs));
        shell.refresh(0);
    }

    void session(bool dirty, const std::string& path, bool readOnly = false)
    {
        mock->setSessionInfo(dirty, path, readOnly);
        shell.refresh(10);
    }

    bool notice(const std::string& key) const
    {
        return shell.noticeCenter().contains(key);
    }

    std::unique_ptr<MockEngine> mock;
    AppShell shell;
    CloseFlow flow;
    std::vector<bool> quits;
    std::vector<std::string> openStartDirs, saveSuggestions;
    std::function<void(const std::string&)> answerOpen, answerSave;
};
} // namespace

// ---------------------------------------------------------------------------------------------------------------
// Guardar
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws249b save: Ctrl+S on a saved session saves in place and announces nothing",
                 "[ws249b][save]")
{
    FlowRig rig;
    rig.session(true, kSaved);
    CHECK(rig.shell.keyPressed(key(letterKey('S'), true)));
    CHECK(rig.mock->saveCount() == 1);
    CHECK(rig.saveSuggestions.empty()); // sin diálogo: ya tiene archivo
    CHECK(rig.flow.handleOutcome(outcome("session.save")));
    CHECK_FALSE(rig.shell.noticeVisible()); // ni «Sesión guardada.» ni nada: lo confirma el punto que desaparece
    CHECK(rig.shell.noticeCenter().size() == 0);
    CHECK_FALSE(rig.shell.closePanelVisible());
    rig.shell.refresh(20);
    CHECK(rig.shell.shownSessionLabel().find("\xE2\x97\x8F") == std::string::npos);
}

TEST_CASE_METHOD(JuceFixture, "ws249b save: the first save asks name and folder, asynchronously", "[ws249b][save]")
{
    FlowRig rig;
    rig.session(true, "");
    rig.flow.save();
    REQUIRE(rig.saveSuggestions.size() == 1);
    CHECK(rig.saveSuggestions[0].rfind(kDocs + "/BacklineDSP/", 0) == 0);
    CHECK(rig.saveSuggestions[0].find(".backline") != std::string::npos);
    CHECK(rig.flow.dialogOpen());
    CHECK(rig.mock->saveCount() == 0); // nada se ha guardado mientras el diálogo sigue abierto
    CHECK(rig.mock->lastSavedAs().empty());

    rig.answerSave("C:/Users/test/Documents/BacklineDSP/Gira otono"); // sin extensión: se le pone `.backline`
    CHECK_FALSE(rig.flow.dialogOpen());
    CHECK(rig.mock->lastSavedAs() == "C:/Users/test/Documents/BacklineDSP/Gira otono.backline");
    CHECK(rig.mock->state().showName == "Gira otono"); // el nombre es el del archivo
    CHECK(rig.mock->state().sessionPath == rig.mock->lastSavedAs());
    CHECK(rig.flow.handleOutcome(outcome("session.save")));
    CHECK(rig.shell.noticeCenter().size() == 0);
    CHECK_FALSE(rig.shell.noticeVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws249b save: cancelling the save dialog neither saves nor changes anything",
                 "[ws249b][save]")
{
    FlowRig rig;
    rig.session(true, "");
    rig.flow.save();
    REQUIRE(rig.answerSave);
    rig.answerSave("");
    CHECK(rig.mock->lastSavedAs().empty());
    CHECK(rig.mock->saveCount() == 0);
    CHECK(rig.mock->state().sessionDirty);
    CHECK_FALSE(rig.flow.dialogOpen());
    CHECK(rig.shell.noticeCenter().size() == 0);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws249b save: Save and quit on a session without a file asks first; cancelling keeps the panel",
                 "[ws249b][save][close]")
{
    FlowRig rig;
    rig.session(true, "");
    rig.shell.requestClose();
    REQUIRE(rig.shell.closePanelVisible());
    REQUIRE(rig.shell.closeButton(0) != nullptr);
    CHECK(rig.shell.closeButton(0)->text() == "Guardar y salir");
    CHECK(rig.shell.closeView().detail.find("nombre y la carpeta") != std::string::npos);

    rig.shell.closeButton(0)->onClick();
    REQUIRE(rig.saveSuggestions.size() == 1);
    CHECK(rig.flow.saving());
    CHECK(rig.quits.empty());

    rig.answerSave(""); // cancelar: no se guarda ni se cierra, y el panel vuelve a la pregunta
    CHECK_FALSE(rig.flow.saving());
    CHECK(rig.quits.empty());
    CHECK(rig.mock->lastSavedAs().empty());
    REQUIRE(rig.shell.closePanelVisible());
    REQUIRE(rig.shell.closeButton(0) != nullptr);
    CHECK(rig.shell.closeButton(0)->text() == "Guardar y salir");

    rig.shell.closeButton(0)->onClick(); // otra vez, y esta vez se elige
    REQUIRE(rig.answerSave);
    rig.answerSave("C:/Users/test/Documents/BacklineDSP/Nueva.backline");
    CHECK(rig.quits.empty()); // todavía falta la respuesta del motor
    CHECK(rig.flow.handleOutcome(outcome("session.save")));
    CHECK(rig.quits == std::vector<bool>{true});
}

TEST_CASE_METHOD(JuceFixture, "ws249b save: a read-only session goes to Save As, by state and by engine error",
                 "[ws249b][save]")
{
    FlowRig rig;
    rig.session(true, kSaved, true);
    rig.flow.save();
    CHECK(rig.mock->saveCount() == 0);
    CHECK(rig.saveSuggestions.size() == 1);
    rig.answerSave("");

    // El estado aún no lo decía, pero el motor responde `session.readOnly`: se ofrece «Guardar como…».
    rig.session(true, kSaved, false);
    rig.flow.save();
    REQUIRE(rig.mock->saveCount() == 1);
    CHECK(rig.saveSuggestions.size() == 1);
    CHECK(rig.flow.handleOutcome(
        outcome("session.save", CommandResult::Invalid, "session.readOnly", "de una versi\xC3\xB3n m\xC3\xA1s nueva")));
    CHECK(rig.saveSuggestions.size() == 2);
    CHECK(rig.shell.noticeCenter().size() == 0); // no es un fallo: es el camino
}

TEST_CASE_METHOD(JuceFixture, "ws249b save: a failure is a persistent notice with the engine's reason, not a toast",
                 "[ws249b][save][notice]")
{
    FlowRig rig;
    rig.session(true, kSaved);
    rig.flow.save();
    CHECK(rig.flow.handleOutcome(outcome("session.save", CommandResult::Invalid, "session.io", "disco lleno")));
    REQUIRE(rig.notice("session.problem"));
    CHECK(rig.shell.noticeCenter().find("session.problem")->text.find("disco lleno") != std::string::npos);
    CHECK_FALSE(rig.shell.noticeVisible()); // no es el aviso flotante de 5 s
    // WS-253 (a): sin «✕» por fila. La entrada se queda en la lista, no se duplica y no se abre sola...
    rig.shell.refresh(100);
    rig.shell.refresh(200);
    CHECK(rig.notice("session.problem"));
    CHECK_FALSE(rig.shell.alertListOpen());
    CHECK(rig.shell.noticeCenter().size() == 1);
    // ...hasta que se abre otra sesión (N5): entonces se va.
    REQUIRE(rig.mock->newSession() == CommandResult::Ok);
    rig.shell.refresh(300);
    rig.shell.refresh(400);
    CHECK_FALSE(rig.notice("session.problem"));
}

// ---------------------------------------------------------------------------------------------------------------
// Nueva y Abrir
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws249b new: a clean session is replaced at once, with no panel and no notice",
                 "[ws249b][new]")
{
    FlowRig rig;
    rig.session(false, kSaved);
    const auto idBefore = rig.mock->state().sessionId;
    rig.flow.request({SessionRequestKind::New, {}});
    CHECK_FALSE(rig.shell.closePanelVisible());
    CHECK(rig.mock->state().sessionId != idBefore);
    CHECK(rig.mock->state().sessionPath.empty());
    CHECK(rig.flow.handleOutcome(outcome("session.new")));
    CHECK(rig.shell.noticeCenter().size() == 0);
    CHECK_FALSE(rig.shell.noticeVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws249b new: unsaved changes ask Save, Don't save or Cancel and each does its part",
                 "[ws249b][new]")
{
    FlowRig rig;
    rig.session(true, kSaved);
    const auto idBefore = rig.mock->state().sessionId;
    rig.flow.request({SessionRequestKind::New, {}});
    REQUIRE(rig.shell.closePanelVisible());
    CHECK(rig.flow.hasPending());
    CHECK(rig.mock->state().sessionId == idBefore); // nada ha cambiado hasta que se elija
    CHECK(rig.shell.closeView().title.find("antes de crear una sesi\xC3\xB3n nueva") != std::string::npos);
    REQUIRE(rig.shell.closeButton(2) != nullptr);
    CHECK(rig.shell.closeButton(0)->text() == "Guardar");
    CHECK(rig.shell.closeButton(1)->text() == "No guardar");
    CHECK(rig.shell.closeButton(2)->text() == "Cancelar");

    // Cancelar: se olvida lo pedido.
    rig.shell.closeButton(2)->onClick();
    CHECK_FALSE(rig.shell.closePanelVisible());
    CHECK_FALSE(rig.flow.hasPending());
    CHECK(rig.mock->state().sessionId == idBefore);

    // Guardar: guarda y después crea la sesión nueva; ni se cierra la app ni sale un aviso.
    rig.flow.request({SessionRequestKind::New, {}});
    rig.shell.closeButton(0)->onClick();
    CHECK(rig.mock->saveCount() == 1);
    CHECK(rig.flow.saving());
    CHECK(rig.mock->state().sessionId == idBefore); // todavía falta la respuesta del guardado
    CHECK(rig.flow.handleOutcome(outcome("session.save")));
    CHECK(rig.mock->state().sessionId != idBefore);
    CHECK(rig.mock->state().sessionPath.empty());
    CHECK(rig.quits.empty());
    CHECK_FALSE(rig.shell.closePanelVisible());
    CHECK(rig.flow.handleOutcome(outcome("session.new")));
    CHECK(rig.shell.noticeCenter().size() == 0);

    // No guardar: crea sin guardar.
    rig.session(true, kSaved);
    const auto id2 = rig.mock->state().sessionId;
    rig.flow.request({SessionRequestKind::New, {}});
    rig.shell.closeButton(1)->onClick();
    CHECK(rig.mock->saveCount() == 1); // sigue siendo la de antes
    CHECK(rig.mock->state().sessionId != id2);
    CHECK(rig.quits.empty());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws249b new: closing the window while a session question is open forgets the pending session action",
                 "[ws249b][new][close]")
{
    FlowRig rig;
    rig.session(true, kSaved);
    const auto idBefore = rig.mock->state().sessionId;
    rig.flow.request({SessionRequestKind::New, {}});
    REQUIRE(rig.flow.hasPending());
    rig.shell.requestClose(); // el usuario pulsa la X: ahora la pregunta es la de cerrar
    CHECK_FALSE(rig.flow.hasPending());
    REQUIRE(rig.shell.closeButton(0) != nullptr);
    CHECK(rig.shell.closeButton(0)->text() == "Guardar y salir");
    rig.shell.closeButton(0)->onClick();
    CHECK(rig.flow.handleOutcome(outcome("session.save")));
    CHECK(rig.quits == std::vector<bool>{true}); // sale; no abre ninguna sesión nueva
    CHECK(rig.mock->state().sessionId == idBefore);
}

TEST_CASE_METHOD(JuceFixture, "ws249b new: if the save before opening fails the panel comes back with the reason",
                 "[ws249b][new]")
{
    FlowRig rig;
    rig.session(true, kSaved);
    const auto idBefore = rig.mock->state().sessionId;
    rig.flow.request({SessionRequestKind::New, {}});
    rig.shell.closeButton(0)->onClick();
    CHECK(rig.flow.handleOutcome(outcome("session.save", CommandResult::Invalid, "session.io", "disco lleno")));
    REQUIRE(rig.shell.closePanelVisible());
    CHECK(rig.shell.closeView().detail == "disco lleno");
    REQUIRE(rig.shell.closeButton(2) != nullptr);
    CHECK(rig.shell.closeButton(0)->text() == "Reintentar");
    CHECK(rig.shell.closeButton(1)->text() == "No guardar"); // no «Salir sin guardar»: no se está saliendo
    CHECK(rig.mock->state().sessionId == idBefore);
    CHECK(rig.quits.empty());
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws249b open: the file dialog is asynchronous, starts in Documents/BacklineDSP and cancelling does nothing",
    "[ws249b][open]")
{
    FlowRig rig;
    rig.session(false, kSaved);
    rig.mock->setExistingSessionFiles({"C:/x/Otra.backline"});
    rig.flow.request({SessionRequestKind::Open, {}});
    REQUIRE(rig.openStartDirs.size() == 1);
    CHECK(rig.openStartDirs[0] == kDocs + "/BacklineDSP");
    CHECK(rig.flow.dialogOpen());
    CHECK(rig.mock->state().sessionPath == kSaved); // el diálogo sigue abierto: nada ha cambiado

    rig.answerOpen(""); // cancelar
    CHECK(rig.mock->state().sessionPath == kSaved);
    CHECK_FALSE(rig.flow.dialogOpen());

    rig.flow.request({SessionRequestKind::Open, {}});
    rig.answerOpen("C:/x/Otra.backline");
    CHECK(rig.mock->state().sessionPath == "C:/x/Otra.backline");
    CHECK(rig.mock->state().showName == "Otra");
    CHECK(rig.flow.handleOutcome(outcome("session.load")));
    CHECK(rig.shell.noticeCenter().size() == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws249b open: with changes the file is chosen first and the question comes with the path",
                 "[ws249b][open]")
{
    FlowRig rig;
    rig.session(true, kSaved);
    rig.mock->setExistingSessionFiles({"C:/x/Otra.backline"});
    rig.flow.request({SessionRequestKind::Open, {}});
    CHECK_FALSE(rig.shell.closePanelVisible()); // primero se elige el archivo
    rig.answerOpen("C:/x/Otra.backline");
    REQUIRE(rig.shell.closePanelVisible());
    CHECK(rig.shell.closeView().title.find("antes de abrir otra sesi\xC3\xB3n") != std::string::npos);
    CHECK(rig.mock->state().sessionPath == kSaved);
    rig.shell.closeButton(1)->onClick(); // No guardar
    CHECK(rig.mock->state().sessionPath == "C:/x/Otra.backline");
    CHECK(rig.quits.empty());
}

TEST_CASE_METHOD(JuceFixture, "ws249b open: a recent session opens directly and a missing file is a persistent failure",
                 "[ws249b][open][notice]")
{
    FlowRig rig;
    rig.session(false, kSaved);
    rig.mock->setExistingSessionFiles({"C:/x/Reciente.backline"});
    rig.shell.runMenuCommand(MenuCommand::OpenRecent, "C:/x/Reciente.backline");
    CHECK(rig.mock->state().sessionPath == "C:/x/Reciente.backline");
    CHECK(rig.flow.handleOutcome(outcome("session.load")));

    rig.shell.runMenuCommand(MenuCommand::OpenRecent, "C:/x/Borrada.backline"); // no existe
    REQUIRE(rig.notice("session.problem"));
    const auto text = rig.shell.noticeCenter().find("session.problem")->text;
    CHECK(text.find("No se pudo abrir \xC2\xAB"
                    "Borrada\xC2\xBB") == 0);
    CHECK(rig.mock->state().sessionPath == "C:/x/Reciente.backline"); // la sesión de antes sigue
    CHECK_FALSE(rig.shell.noticeVisible());

    // Y si el motor la rechaza después, con su motivo, es lo mismo.
    rig.mock->setExistingSessionFiles({"C:/x/Reciente.backline", "C:/x/Mala.backline"});
    rig.shell.runMenuCommand(MenuCommand::OpenRecent, "C:/x/Mala.backline");
    CHECK(rig.flow.handleOutcome(outcome("session.load", CommandResult::Invalid, "session.io",
                                         "archivo da\xC3\xB1"
                                         "ado")));
    CHECK(rig.shell.noticeCenter()
              .find("session.problem")
              ->text.find("archivo da\xC3\xB1"
                          "ado") != std::string::npos);
}

TEST_CASE_METHOD(JuceFixture, "ws249b show: new and open do nothing with their shortcuts and say nothing",
                 "[ws249b][show]")
{
    FlowRig rig;
    rig.session(true, kSaved);
    REQUIRE(rig.mock->setShowMode(true) == CommandResult::Ok);
    rig.shell.refresh(20);
    int requests = 0;
    rig.shell.onSessionRequest = [&](const SessionRequest&) { ++requests; };
    const auto id = rig.mock->state().sessionId;

    CHECK(rig.shell.keyPressed(key(letterKey('N'), true))); // consumida, pero no hace nada
    CHECK(rig.shell.keyPressed(key(letterKey('O'), true)));
    CHECK(requests == 0);
    CHECK_FALSE(rig.shell.noticeVisible()); // el motivo está en la entrada atenuada del menú, no en un aviso
    CHECK(rig.shell.noticeCenter().size() == 0);
    CHECK(rig.mock->state().sessionId == id);

    // Guardar como… sí funciona con SHOW.
    CHECK(rig.shell.keyPressed(key(letterKey('S'), true, true)));
    CHECK(requests == 1);

    // Y el menú lo explica en cada entrada.
    const auto menus = rig.shell.currentMenus();
    const auto& file = menus.at(0).items;
    CHECK_FALSE(file.at(0).enabled);
    CHECK(file.at(0).shortcut == menuShowReason());
}

TEST_CASE_METHOD(JuceFixture, "ws249b keys: Ctrl+N, Ctrl+O and Ctrl+Shift+S reach the session flow", "[ws249b][keys]")
{
    FlowRig rig;
    rig.session(false, kSaved);
    rig.mock->setExistingSessionFiles({});
    CHECK(rig.shell.keyPressed(key(letterKey('O'), true)));
    CHECK(rig.openStartDirs.size() == 1);
    rig.answerOpen("");
    CHECK(rig.shell.keyPressed(key(letterKey('S'), true, true)));
    CHECK(rig.saveSuggestions.size() == 1);
    rig.answerSave("");
    const auto id = rig.mock->state().sessionId;
    CHECK(rig.shell.keyPressed(key(letterKey('N'), true)));
    CHECK(rig.mock->state().sessionId != id);
}

TEST_CASE_METHOD(JuceFixture, "ws249b keys: a cue that had Ctrl+N loses it with one persistent notice that says which",
                 "[ws249b][keys][notice]")
{
    FlowRig rig;
    const auto id = rig.mock->state().snapshots.front().id;
    const auto name = rig.mock->state().snapshots.front().name;
    REQUIRE(rig.mock->setSnapshotKeyTrigger(id, "ctrl+n") == CommandResult::Ok); // una sesión escrita a mano la trae
    rig.shell.refresh(10);
    REQUIRE(rig.notice("keys.reserved"));
    const auto text = rig.shell.noticeCenter().find("keys.reserved")->text;
    CHECK(text.find(name) != std::string::npos);
    CHECK(text.find("ctrl+n") != std::string::npos);
    CHECK(text.find("reservada") != std::string::npos);
    CHECK_FALSE(rig.shell.noticeVisible());                  // no es un aviso flotante de 8 s
    CHECK_FALSE(rig.shell.keyMap().chordOf(id).has_value()); // el cue ya no se dispara con esa tecla

    rig.shell.refresh(20); // un solo aviso: no se repite en cada refresco
    CHECK(rig.shell.noticeCenter().size() == 1);

    // Ctrl+N sigue siendo Nueva sesión, no el cue.
    CHECK(rig.shell.keyMap().resolve(KeyChord{letterKey('N'), true, false, false}, KeyContext{}).action ==
          KeyAction::NewSession);

    // Con otra tecla el aviso se va.
    REQUIRE(rig.mock->setSnapshotKeyTrigger(id, "F6") == CommandResult::Ok);
    rig.shell.refresh(30);
    CHECK_FALSE(rig.notice("keys.reserved"));
    CHECK(rig.shell.keyMap().chordOf(id).has_value());
}

// ---------------------------------------------------------------------------------------------------------------
// Segunda apertura
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws249b external: a double click on a session opens it in the existing window",
                 "[ws249b][external]")
{
    FlowRig rig;
    rig.session(false, kSaved);
    rig.mock->setExistingSessionFiles({"C:/x/Doble.backline"});
    rig.flow.openExternal("C:/x/Doble.backline");
    CHECK(rig.mock->state().sessionPath == "C:/x/Doble.backline");
    CHECK(rig.flow.handleOutcome(outcome("session.load")));
    CHECK(rig.shell.noticeCenter().size() == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws249b external: with unsaved changes the existing window asks first",
                 "[ws249b][external]")
{
    FlowRig rig;
    rig.session(true, kSaved);
    rig.mock->setExistingSessionFiles({"C:/x/Doble.backline"});
    rig.flow.openExternal("C:/x/Doble.backline");
    REQUIRE(rig.shell.closePanelVisible());
    CHECK(rig.mock->state().sessionPath == kSaved);
    rig.shell.closeButton(2)->onClick(); // Cancelar
    CHECK(rig.mock->state().sessionPath == kSaved);
    CHECK_FALSE(rig.flow.hasPending());
}

TEST_CASE_METHOD(JuceFixture, "ws249b external: SHOW rejects the file with a notice and opens nothing",
                 "[ws249b][external][show]")
{
    FlowRig rig;
    rig.session(false, kSaved);
    rig.mock->setExistingSessionFiles({"C:/x/Doble.backline"});
    REQUIRE(rig.mock->setShowMode(true) == CommandResult::Ok);
    rig.shell.refresh(20);
    rig.flow.openExternal("C:/x/Doble.backline");
    CHECK(rig.mock->state().sessionPath == kSaved);
    REQUIRE(rig.notice("session.problem"));
    CHECK(rig.shell.noticeCenter().find("session.problem")->text.find("modo SHOW") != std::string::npos);
}

TEST_CASE_METHOD(JuceFixture, "ws249b external: a file that is not a session is refused", "[ws249b][external]")
{
    FlowRig rig;
    rig.session(false, kSaved);
    rig.flow.openExternal("C:/x/foto.png");
    CHECK(rig.mock->state().sessionPath == kSaved);
    REQUIRE(rig.notice("session.problem"));
    CHECK(rig.shell.noticeCenter().find("session.problem")->text.find("no es una sesi\xC3\xB3n") != std::string::npos);
}

TEST_CASE("ws249b external: the command line of a second instance carries the session path", "[ws249b][external]")
{
    CHECK(externalSessionFromCommandLine("--session=\"C:\\Users\\a b\\Gira.backline\"") ==
          "C:\\Users\\a b\\Gira.backline");
    CHECK(externalSessionFromCommandLine("--session=C:\\x\\Gira.wstage") == "C:\\x\\Gira.wstage");
    CHECK(externalSessionFromCommandLine("\"C:\\Users\\a b\\Gira.backline\"") == "C:\\Users\\a b\\Gira.backline");
    CHECK(externalSessionFromCommandLine("--density=touch").empty());
    CHECK(externalSessionFromCommandLine("").empty());
    CHECK(externalSessionFromCommandLine(juce::String::fromUTF8("--session=\"C:\\Gira o\xC3\xB1o.backline\"")) ==
          "C:\\Gira o\xC3\xB1o.backline");
}

TEST_CASE("ws249b external: only user interfaces are single-instance, the helper roles are not", "[ws249b][external]")
{
    CHECK(isUserInterfaceLaunch(""));
    CHECK(isUserInterfaceLaunch("--session=\"C:\\x.backline\" --density=touch"));
    CHECK(isUserInterfaceLaunch("\"C:\\x.backline\""));
    for (const char* role :
         {"--engine", "--engine --ui-pid=12", // ws198-guard: sin proceso (sólo se analiza una línea de comandos)
          "--headless", "--headless --selftest", "--selftest-app", "--scan-worker --scan-list=x",
          "--list-audio-devices", "--ui-gallery", "--rack-demo", "--version", "--help"})
        CHECK_FALSE(isUserInterfaceLaunch(role));
}

// ---------------------------------------------------------------------------------------------------------------
// Recuperacion
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws249b recovery: the notice stays in the list and its button asks before going back",
                 "[ws249b][recovery][notice]")
{
    FlowRig rig;
    rig.shell.engineClockText = [](std::int64_t) { return std::string("21:42"); };
    rig.session(true, kSaved);
    rig.mock->setExistingSessionFiles({kSaved}); // el archivo guardado al que se vuelve
    rig.mock->simulateRecovered(kSaved, 1000);
    rig.shell.refresh(100);
    REQUIRE(rig.notice("session.recovered"));
    const auto* n = rig.shell.noticeCenter().find("session.recovered");
    CHECK(n->text.find("(de las 21:42)") != std::string::npos);
    CHECK(n->action == "Volver a la versi\xC3\xB3n guardada");
    CHECK(n->actionEnabled);

    // El botón de la fila de la lista (WS-253 a): pregunta antes de descartar. Abre la lista como un toque en el
    // indicador.
    alertsprobe::AlertsProbe alerts(rig.shell);
    CHECK_FALSE(rig.shell.alertListOpen()); // nunca se abre sola
    REQUIRE(alerts.actionOf("session.recovered") != nullptr);
    CHECK(alerts.actionOf("session.recovered")->text() == "Volver a la versi\xC3\xB3n guardada");
    alerts.actionOf("session.recovered")->onClick();
    REQUIRE(rig.shell.closePanelVisible());
    CHECK_FALSE(rig.shell.alertListOpen()); // la pregunta se abre sola encima: la lista no se queda debajo
    CHECK(rig.shell.closeView().title == "\xC2\xBFVolver a la versi\xC3\xB3n guardada?");
    CHECK(rig.mock->state().sessionRecovered); // todavía no
    rig.shell.closeButton(1)->onClick();       // Cancelar
    CHECK(rig.mock->state().sessionRecovered);
    CHECK(rig.notice("session.recovered")); // cancelar no quita la entrada

    alerts.actionOf("session.recovered")->onClick();
    rig.shell.closeButton(0)->onClick(); // «Volver a la versión guardada»
    CHECK_FALSE(rig.mock->state().sessionRecovered);
    CHECK(rig.flow.handleOutcome(outcome("session.revert")));
    rig.shell.refresh(200);
    CHECK_FALSE(rig.notice("session.recovered")); // desaparece al dejar de estar recuperada
}

TEST_CASE_METHOD(JuceFixture,
                 "ws249b recovery: the notice is one entry, it does not repeat per refresh and has no cross",
                 "[ws249b][recovery][notice]")
{
    // WS-253 (a): el «✕» desapareció con la lista (la entrada se queda hasta cambiar de sesión): lo que se conserva del
    // caso anterior es que la entrada no se duplica ni se vuelve a marcar como nueva en cada refresco.
    FlowRig rig;
    rig.session(true, kSaved);
    rig.mock->simulateRecovered(kSaved, 1000);
    rig.shell.refresh(100);
    REQUIRE(rig.notice("session.recovered"));
    alertsprobe::AlertsProbe alerts(rig.shell);
    CHECK(alerts.state().look == AlertsLook::Amber);
    rig.shell.openAlertList();
    CHECK(alerts.state().look == AlertsLook::Off);              // abrirla la marca como vista
    CHECK(rig.shell.alertsList().rowCloseButton(0) == nullptr); // sin «✕» por fila
    rig.shell.closeAlertList();
    rig.shell.refresh(200);
    rig.shell.refresh(300);
    CHECK(rig.notice("session.recovered"));
    CHECK(alerts.count() == 1);                    // no se repite en cada refresco
    CHECK(alerts.state().look == AlertsLook::Off); // y no vuelve a salir como nueva
    CHECK(rig.mock->state().sessionRecovered);     // lo recuperado sigue ahí
}

TEST_CASE_METHOD(JuceFixture, "ws249b recovery: with SHOW the button is dimmed and the text says why",
                 "[ws249b][recovery][notice]")
{
    FlowRig rig;
    rig.session(true, kSaved);
    rig.mock->simulateRecovered(kSaved, 1000);
    REQUIRE(rig.mock->setShowMode(true) == CommandResult::Ok);
    rig.shell.refresh(100);
    const auto* n = rig.shell.noticeCenter().find("session.recovered");
    REQUIRE(n != nullptr);
    CHECK_FALSE(n->actionEnabled);
    CHECK(n->text.find("Sal del modo SHOW") != std::string::npos);
}

TEST_CASE_METHOD(JuceFixture, "ws249b startup: a file that could not be opened is one persistent notice, shown once",
                 "[ws249b][recovery][notice]")
{
    FlowRig rig;
    CommandOutcome failed = outcome("notice", CommandResult::Ok, "session.openFailed",
                                    "No se pudo abrir la sesi\xC3\xB3n \xC2\xAB"
                                    "x.backline\xC2\xBB: da\xC3\xB1"
                                    "ada. BacklineDSP ha empezado con una sesi\xC3\xB3n vac\xC3\xAD"
                                    "a.");
    failed.level = "warning";
    failed.loadId = 3; // llega con identificador de carga: aun así va al aviso persistente, no al resumen de carga
    rig.shell.showOutcome(failed);
    REQUIRE(rig.notice("session.problem"));
    CHECK(rig.shell.noticeCenter().find("session.problem")->text == failed.message);
    CHECK(rig.shell.loadTracker().report().lines.empty());
    CHECK_FALSE(rig.shell.noticeVisible());

    rig.shell.showOutcome(failed); // el motor lo vuelve a entregar al reconectar: no se duplica (una vez por texto)
    CHECK(rig.notice("session.problem"));
    CHECK(rig.shell.noticeCenter().size() == 1);
    CHECK_FALSE(rig.shell.alertListOpen());
}

// WS-334 (2a3): el aviso de arranque lleva `args` (la ruta y el motivo) y se compone al mostrarlo; la identidad («una
// vez por texto») es el `message` del motor, no el texto compuesto. `message` y `args` se eligen distintos a propósito:
// si el aviso se mostrara tal cual, o se deduplicara por el texto compuesto, el test fallaría.
TEST_CASE_METHOD(JuceFixture, "ws334f startup: the open-failed notice composes its args; its identity is the message",
                 "[ws334f][recovery][notice]")
{
    FlowRig rig;
    CommandOutcome failed = outcome("notice", CommandResult::Ok, "session.openFailed", "texto del motor");
    failed.level = "warning";
    failed.loadId = 3;
    failed.args = R"({"path":"x.backline","reason":{"code":"session.fileUnreadable","args":{"form":"open"}}})";
    rig.shell.showOutcome(failed);
    REQUIRE(rig.notice("session.problem"));
    const std::string composed = "No se pudo abrir la sesi\xC3\xB3n \xC2\xAB"
                                 "x.backline\xC2\xBB: No se pudo abrir el archivo de sesi\xC3\xB3n.. BacklineDSP ha "
                                 "empezado con una sesi\xC3\xB3n "
                                 "vac\xC3\xAD"
                                 "a.";
    CHECK(rig.shell.noticeCenter().find("session.problem")->text == composed);

    failed.args = R"({"path":"y.backline","reason":"otro motivo"})"; // el mismo `message`: el motor lo reentrega
    rig.shell.showOutcome(failed);
    CHECK(rig.shell.noticeCenter().size() == 1);
    CHECK(rig.shell.noticeCenter().find("session.problem")->text == composed); // no se vuelve a mostrar

    failed.message = "otro texto del motor"; // otro `message`: otro aviso
    rig.shell.showOutcome(failed);
    CHECK(rig.shell.noticeCenter().find("session.problem")->text ==
          "No se pudo abrir la sesi\xC3\xB3n \xC2\xAB"
          "y.backline\xC2\xBB: otro motivo. BacklineDSP ha empezado con una sesi\xC3\xB3n vac\xC3\xAD"
          "a.");
}

// ---------------------------------------------------------------------------------------------------------------
// Barra de menus
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws249b menubar: visible in Normal above the top bar, hidden in Touch",
                 "[ws249b][menubar]")
{
    FlowRig normal(Density::Normal);
    CHECK(normal.shell.menuBarVisible());
    CHECK(normal.shell.menuBarHeight() >= 24);
    CHECK(normal.shell.menuBar().isVisible());
    CHECK(normal.shell.menuBar().getY() == 0);
    CHECK(normal.shell.menuBar().getWidth() == normal.shell.getWidth());
    CHECK(normal.shell.rack().getY() == normal.shell.menuBarHeight()); // la barra no tapa nada: el Rack empieza debajo

    FlowRig touch(Density::Touch);
    CHECK_FALSE(touch.shell.menuBarVisible());
    CHECK(touch.shell.menuBarHeight() == 0);
    CHECK_FALSE(touch.shell.menuBar().isVisible());
    CHECK(touch.shell.rack().getY() == 0);

    // El cambio de densidad en Ajustes la muestra y la oculta al momento.
    auto appearance = normal.shell.appearance();
    appearance.density = Density::Touch;
    normal.shell.applyAppearance(appearance);
    CHECK_FALSE(normal.shell.menuBar().isVisible());
    CHECK(normal.shell.rack().getY() == 0);
    appearance.density = Density::Normal;
    normal.shell.applyAppearance(appearance);
    CHECK(normal.shell.menuBar().isVisible());
    CHECK(normal.shell.rack().getY() == normal.shell.menuBarHeight());
}

TEST_CASE_METHOD(JuceFixture, "ws249b menubar: the Rack loses exactly the bar's height and nothing overlaps it",
                 "[ws249b][menubar]")
{
    FlowRig rig;
    const int bar = rig.shell.menuBarHeight();
    CHECK(rig.shell.rack().getHeight() == rig.shell.getHeight() - bar);
    CHECK(rig.shell.rack().getBottom() == rig.shell.getHeight());
    CHECK_FALSE(rig.shell.menuBar().getBounds().intersects(rig.shell.rack().getBounds()));
    CHECK(rig.shell.rack().topBar().getY() >= 0);
}

TEST_CASE_METHOD(JuceFixture, "ws249b menubar: with no engine state there is no bar over the start-up panel",
                 "[ws249b][menubar]")
{
    auto mock = makeMock();
    AppShell shell(*mock, options());
    shell.setSize(1280, 760);
    shell.setInputsProvider([] { return ShellInputs{ConnectionStatus::Reconnecting, false, {}}; });
    shell.refresh(1);
    CHECK_FALSE(shell.menuBarVisible());
    CHECK_FALSE(shell.menuBar().isVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws249b menubar: the macOS system bar replaces the in-window one", "[ws249b][menubar]")
{
    FlowRig rig;
#if JUCE_MAC
    rig.shell.useNativeMenuBar(true);
    CHECK_FALSE(rig.shell.menuBarVisible());
    CHECK(rig.shell.rack().getY() == 0);
    rig.shell.useNativeMenuBar(false);
#else
    rig.shell.useNativeMenuBar(true); // no hace nada fuera de macOS
    CHECK(rig.shell.menuBarVisible());
#endif
}

TEST_CASE_METHOD(JuceFixture, "ws249b menubar: Alt+letter picks a menu without touching cue or app keys",
                 "[ws249b][menubar][keys]")
{
    FlowRig rig;
    CHECK(rig.shell.menuForMnemonic(key(letterKey('A'), false, false, true)) == 0);
    CHECK(rig.shell.menuForMnemonic(key(letterKey('V'), false, false, true)) == 1);
    CHECK(rig.shell.menuForMnemonic(key(letterKey('D'), false, false, true)) == 2);
    CHECK(rig.shell.menuForMnemonic(key(letterKey('Y'), false, false, true)) == 3);
    CHECK(rig.shell.menuForMnemonic(key(letterKey('K'), false, false, true)) == -1);
    CHECK(rig.shell.menuForMnemonic(key(letterKey('A'))) == -1);                     // sin Alt: es una letra
    CHECK(rig.shell.menuForMnemonic(key(letterKey('A'), true, false, true)) == -1);  // Ctrl+Alt: no
    CHECK(rig.shell.menuForMnemonic(key(functionKey(4), false, false, true)) == -1); // Alt+F4 sigue siendo del sistema
    FlowRig touch(Density::Touch);
    CHECK(touch.shell.menuForMnemonic(key(letterKey('A'), false, false, true)) == -1); // sin barra, sin menús
}

TEST_CASE_METHOD(JuceFixture, "ws249b menubar: the model builds popups with ids that return their command",
                 "[ws249b][menubar]")
{
    FlowRig rig;
    rig.mock->setRecentSessions({{"C:/x/Uno.backline", "Uno", true}, {"C:/x/Dos.backline", "Dos", false}});
    rig.shell.refresh(5);
    auto& model = rig.shell.menuModel();
    CHECK(model.getMenuBarNames() == juce::StringArray{"Archivo", "Ver", "Audio", "Ayuda"});

    std::vector<std::pair<MenuCommand, std::string>> table;
    const auto menus = rig.shell.currentMenus();
    const auto popup = AppMenuModel::toPopup(menus.at(0).items, table);
    CHECK(popup.getNumItems() > 0);
    // Cada entrada con orden tiene su identificador (posición + 1) y los recientes llevan su ruta.
    const auto recent =
        std::find_if(table.begin(), table.end(), [](const auto& e) { return e.first == MenuCommand::OpenRecent; });
    REQUIRE(recent != table.end());
    CHECK(recent->second == "C:/x/Uno.backline");

    // Elegir una entrada ejecuta su orden (el modelo llama a `runMenuCommand`).
    std::vector<std::pair<MenuCommand, std::string>> chosen;
    model.onCommand = [&](MenuCommand c, const std::string& a) { chosen.emplace_back(c, a); };
    model.getMenuForIndex(0, "Archivo");
    model.menuItemSelected(1, 0); // la primera entrada de Archivo: Nueva sesión
    REQUIRE(chosen.size() == 1);
    CHECK(chosen[0].first == MenuCommand::NewSession);
    model.menuItemSelected(9999, 0); // un id que no existe no hace nada
    CHECK(chosen.size() == 1);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws249b menubar: the bar opens its menus with the LookAndFeel that guards every menu window at birth",
                 "[ws249b][menubar][panic]")
{
    FlowRig rig;
    // `MenuBarComponent::showMenu` le pone al menú el LookAndFeel de la barra (juce_MenuBarComponent.cpp:254-255): es
    // el de la shell, y éste engancha la guarda de PÁNICO en el constructor de cada ventana de menú.
    CHECK(dynamic_cast<BacklineDSPLookAndFeel*>(&rig.shell.menuBar().getLookAndFeel()) != nullptr);
    // Los menús sin LookAndFeel propio (ComboBox aparte, que la interfaz no usa) usan el de por defecto: con una
    // ventana de la interfaz viva lleva la misma guarda.
    CHECK(dynamic_cast<PanicDefaultLookAndFeel*>(&juce::LookAndFeel::getDefaultLookAndFeel()) != nullptr);
    // El atajo de PÁNICO llega a la shell desde la guarda: con un menú abierto activa el pánico (sin ejecutar nada
    // más).
    CHECK_FALSE(rig.mock->state().panic.on);
    CHECK(rig.shell.tryPanicShortcut(key(Key::Space, true)));
    CHECK(rig.mock->state().panic.on);
    CHECK(menuPanicKey(&rig.shell.menuBar(), key(Key::Space, true))); // por donde entra la guarda: sube hasta la shell
    CHECK_FALSE(menuPanicKey(&rig.shell.menuBar(), key(letterKey('N'), true))); // otra tecla: del menú
}

TEST_CASE_METHOD(JuceFixture,
                 "ws249b panic guard: a submenu window is guarded the instant it exists, with no clock advance",
                 "[ws249b][menubar][panic][menu]")
{
    FlowRig rig;
    const auto modals = [] { return juce::Component::getNumCurrentlyModalComponents(); };
    REQUIRE(modals() == 0);
    const int guardsBefore = detail::liveMenuGuards();

    juce::PopupMenu recent;
    recent.addItem(10, "Uno");
    recent.addItem(11, "Dos");
    juce::PopupMenu menu;
    menu.addItem(1, "Nueva sesion");
    menu.addSubMenu("Abrir reciente", recent);

    // Fuera del escritorio: la ventana del menú cuelga de la shell (sin ventana nativa) en lugar de abrirse en
    // pantalla.
    const auto options = juce::PopupMenu::Options()
                             .withTargetComponent(&rig.shell.rack().topBar().panicButton())
                             .withParentComponent(&rig.shell);
    showMenuPanicSafe(menu, options, [](int) {});
    REQUIRE(modals() == 1);
    auto* root = juce::Component::getCurrentlyModalComponent(0);
    REQUIRE(root != nullptr);
    CHECK(detail::guardListenersOn(root) == 1); // la ventana raíz, con guarda desde que existe
    CHECK(detail::guardTargetFor(root) == static_cast<PanicKeyTarget*>(&rig.shell));

    // Abrir el submenú con el teclado de JUCE (↓ ↓ →): llamamos al manejador de teclas del propio menú, nada del
    // sistema.
    REQUIRE(root->keyPressed(juce::KeyPress(juce::KeyPress::downKey)));
    REQUIRE(root->keyPressed(juce::KeyPress(juce::KeyPress::downKey)));
    REQUIRE(root->keyPressed(juce::KeyPress(juce::KeyPress::rightKey)));
    // SIN avanzar el reloj (sin bucle de mensajes, sin temporizador): la ventana del submenú ya existe y ya tiene
    // guarda.
    REQUIRE(modals() == 2);
    auto* sub = juce::Component::getCurrentlyModalComponent(0) == root ? juce::Component::getCurrentlyModalComponent(1)
                                                                       : juce::Component::getCurrentlyModalComponent(0);
    REQUIRE(sub != nullptr);
    REQUIRE(sub != root);
    CHECK(detail::guardListenersOn(sub) == 1);
    CHECK(detail::liveMenuGuards() == guardsBefore + 2);
    CHECK(detail::guardTargetFor(sub) ==
          static_cast<PanicKeyTarget*>(&rig.shell)); // hereda el destino del menú que lo abrió

    // Cerrar todo; JUCE destruye las ventanas y las guardas se van con ellas.
    juce::PopupMenu::dismissAllActiveMenus();
    const auto deadline = juce::Time::getMillisecondCounter() + 1500;
    while (detail::liveMenuGuards() > guardsBefore && juce::Time::getMillisecondCounter() < deadline)
        juce::MessageManager::getInstance()->runDispatchLoopUntil(40);
    CHECK(detail::liveMenuGuards() == guardsBefore);
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws249b panic guard: a menu with no LookAndFeel of its own and no anchor is guarded by the default one",
    "[ws249b][menubar][panic][menu]")
{
    FlowRig rig;
    const int guardsBefore = detail::liveMenuGuards();
    juce::PopupMenu inner;
    inner.addItem(5, "Hijo");
    juce::PopupMenu menu;
    menu.addSubMenu("Padre", inner);
    // Como los menús de la barra o de un ComboBox: sin showMenuPanicSafe (aquí a propósito: es JUCE el que crea la
    // ventana).
    menu.showMenuAsync(juce::PopupMenu::Options().withParentComponent(&rig.shell), [](int) {});
    REQUIRE(juce::Component::getNumCurrentlyModalComponents() == 1);
    auto* root = juce::Component::getCurrentlyModalComponent(0);
    CHECK(detail::guardListenersOn(root) == 1);
    // sin ancla conocida, el destino es la ventana principal viva
    CHECK(detail::guardTargetFor(root) == static_cast<PanicKeyTarget*>(&rig.shell));
    REQUIRE(root->keyPressed(juce::KeyPress(juce::KeyPress::downKey)));
    REQUIRE(root->keyPressed(juce::KeyPress(juce::KeyPress::rightKey)));
    REQUIRE(juce::Component::getNumCurrentlyModalComponents() == 2);
    auto* sub = juce::Component::getCurrentlyModalComponent(0) == root ? juce::Component::getCurrentlyModalComponent(1)
                                                                       : juce::Component::getCurrentlyModalComponent(0);
    CHECK(detail::guardListenersOn(sub) == 1);
    juce::PopupMenu::dismissAllActiveMenus();
    const auto deadline = juce::Time::getMillisecondCounter() + 1500;
    while (detail::liveMenuGuards() > guardsBefore && juce::Time::getMillisecondCounter() < deadline)
        juce::MessageManager::getInstance()->runDispatchLoopUntil(40);
    CHECK(detail::liveMenuGuards() == guardsBefore);
}

TEST_CASE_METHOD(JuceFixture, "ws249b menubar: each existing entry does what its current control does",
                 "[ws249b][menubar]")
{
    FlowRig rig;
    auto& rack = rig.shell.rack();
    rig.shell.runMenuCommand(MenuCommand::ShowChain);
    CHECK(rack.currentMode() == Mode::Chain);
    rig.shell.runMenuCommand(MenuCommand::ShowCues);
    CHECK(rack.currentMode() == Mode::Cues);
    rig.shell.runMenuCommand(MenuCommand::ShowChannels);
    CHECK(rack.currentMode() == Mode::Channels);
    rig.shell.runMenuCommand(MenuCommand::ShowMapping);
    CHECK(rack.currentMode() == Mode::Mapping);
    rig.shell.runMenuCommand(MenuCommand::ShowRack);
    CHECK(rack.currentMode() == Mode::Rack);
    rig.shell.runMenuCommand(MenuCommand::ShowDevice);
    CHECK(rack.currentView() == RackView::MainView::Io);
    rig.shell.runMenuCommand(MenuCommand::ShowRack);

    rig.shell.runMenuCommand(MenuCommand::OpenPalette);
    CHECK(rig.shell.paletteVisible());
    rig.shell.closePalette();

    rig.shell.runMenuCommand(MenuCommand::OpenSettings);
    CHECK(rig.shell.settingsVisible());
    rig.shell.closeSettings();
    rig.shell.runMenuCommand(MenuCommand::ShowVersions);
    CHECK(rig.shell.settingsVisible());
    rig.shell.closeSettings();

    rig.shell.runMenuCommand(MenuCommand::PairTablet);
    CHECK(rig.shell.pairingVisible());
    rig.shell.closePairing();

    rig.shell.runMenuCommand(MenuCommand::PanicToggle);
    CHECK(rig.mock->state().panic.on);
    rig.shell.runMenuCommand(MenuCommand::PanicToggle);
    CHECK_FALSE(rig.mock->state().panic.on);

    rig.shell.runMenuCommand(MenuCommand::EnableShowMode);
    CHECK(rig.mock->state().showMode);
    REQUIRE(rig.mock->setShowMode(false) == CommandResult::Ok);

    rig.shell.runMenuCommand(MenuCommand::HelpMode);
    CHECK(rack.helpMode());
    rig.shell.runMenuCommand(MenuCommand::HelpMode);
    CHECK_FALSE(rack.helpMode());

    std::vector<CloseAction> closes;
    rig.shell.onCloseAction = [&](CloseAction a) { closes.push_back(a); };
    rig.session(false, kSaved);
    rig.shell.runMenuCommand(MenuCommand::Quit);
    CHECK(closes == std::vector<CloseAction>{CloseAction::Quit}); // sin cambios ni SHOW: sale sin preguntar
}

TEST_CASE_METHOD(JuceFixture, "ws249b menubar: Clear recent and Reveal use the hooks and the source",
                 "[ws249b][menubar]")
{
    FlowRig rig;
    rig.session(false, kSaved);
    rig.mock->setRecentSessions({{"C:/x/Uno.backline", "Uno", true}});
    rig.shell.runMenuCommand(MenuCommand::ClearRecent);
    CHECK(rig.mock->state().recentSessions.empty());

    std::vector<std::string> revealed;
    rig.shell.onRevealInExplorer = [&](const std::string& p) { revealed.push_back(p); };
    rig.shell.runMenuCommand(MenuCommand::RevealSession);
    CHECK(revealed == std::vector<std::string>{kSaved});
    rig.session(false, "");
    rig.shell.runMenuCommand(MenuCommand::RevealSession); // sin archivo no hace nada
    CHECK(revealed.size() == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws249b menubar: restart asks for confirmation in the panel and only then restarts",
                 "[ws249b][menubar]")
{
    FlowRig rig;
    rig.session(false, kSaved);
    rig.shell.runMenuCommand(MenuCommand::RestartEngine);
    REQUIRE(rig.shell.closePanelVisible());
    CHECK(rig.shell.closeView().title == "\xC2\xBFReiniciar el motor?");
    CHECK(rig.shell.closeButton(0)->text() == "Reiniciar el motor");
    rig.shell.closeButton(1)->onClick(); // Cancelar
    CHECK_FALSE(rig.shell.closePanelVisible());
    CHECK(rig.quits.empty()); // no pasa por el flujo de cierre
}

TEST_CASE_METHOD(JuceFixture, "ws249b top bar: the name carries the dot while there are unsaved changes",
                 "[ws249b][label]")
{
    FlowRig rig;
    rig.session(false, kSaved);
    CHECK(rig.shell.shownSessionLabel().find("\xE2\x97\x8F") == std::string::npos);
    rig.session(true, kSaved);
    CHECK(rig.shell.shownSessionLabel().find(" \xE2\x97\x8F") != std::string::npos);
    rig.session(false, kSaved);
    CHECK(rig.shell.shownSessionLabel().find("\xE2\x97\x8F") == std::string::npos);
}

TEST_CASE_METHOD(JuceFixture, "ws249b palette: the session commands run through the same flow", "[ws249b][palette]")
{
    FlowRig rig;
    rig.session(false, kSaved);
    rig.shell.openPalette();
    rig.shell.palette().setQuery("guardar sesion como");
    REQUIRE(rig.shell.palette().results().size() == 1);
    CHECK(rig.shell.palette().runSelected());
    CHECK(rig.saveSuggestions.size() == 1);
    rig.answerSave("");

    rig.shell.openPalette();
    rig.shell.palette().setQuery("nueva sesion");
    REQUIRE(rig.shell.palette().results().size() >= 1);
    const auto id = rig.mock->state().sessionId;
    CHECK(rig.shell.palette().runSelected());
    CHECK(rig.mock->state().sessionId != id);
}

TEST_CASE_METHOD(JuceFixture, "ws249b settings: the session path has a Show in explorer button", "[ws249b][settings]")
{
    FlowRig rig;
    rig.session(false, kSaved);
    std::vector<std::string> revealed;
    rig.shell.onRevealInExplorer = [&](const std::string& p) { revealed.push_back(p); };
    rig.shell.openSettings(SettingsSection::Data);
    auto* button = rig.shell.settings().revealSessionButton();
    REQUIRE(button != nullptr);
    CHECK(button->isEnabled());
    CHECK(button->text() == "Mostrar en el explorador");
    button->onClick();
    CHECK(revealed == std::vector<std::string>{kSaved});
    rig.shell.closeSettings();

    rig.session(false, "");
    rig.shell.openSettings(SettingsSection::Data);
    button = rig.shell.settings().revealSessionButton();
    REQUIRE(button != nullptr);
    CHECK_FALSE(button->isEnabled());
}

TEST_CASE_METHOD(JuceFixture, "ws249b confirmations: none of the session actions leaves a floating notice",
                 "[ws249b][notice]")
{
    FlowRig rig;
    rig.session(true, kSaved);
    rig.mock->setExistingSessionFiles({"C:/x/Otra.backline"});
    rig.flow.save();
    rig.flow.handleOutcome(outcome("session.save"));
    rig.flow.request({SessionRequestKind::OpenPath, "C:/x/Otra.backline"});
    rig.flow.handleOutcome(outcome("session.load"));
    rig.flow.request({SessionRequestKind::New, {}});
    rig.flow.handleOutcome(outcome("session.new"));
    rig.shell.refresh(100);
    CHECK_FALSE(rig.shell.noticeVisible());
    CHECK(rig.shell.noticeCenter().size() == 0);
    CHECK(rig.shell.noticeText().isEmpty());
}

// ---------------------------------------------------------------------------------------------------------------
// Ronda 2 (corrección de la QA)
// B2: nunca dos diálogos del sistema a la vez; B3: el panel completo en Nueva, Abrir… y Abrir reciente
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws249b dialogs: Open is open and Ctrl+S on a session without file does nothing",
                 "[ws249b][dialogs]")
{
    FlowRig rig;
    rig.session(true, "");
    rig.flow.request({SessionRequestKind::Open, {}});
    REQUIRE(rig.flow.dialogOpen());
    CHECK(rig.flow.busy());

    CHECK(rig.shell.keyPressed(key(letterKey('S'), true))); // Ctrl+S: se consume, pero no abre un segundo diálogo
    rig.flow.save();
    CHECK(rig.saveSuggestions.empty());
    CHECK(rig.openStartDirs.size() == 1);
    CHECK(rig.flow.dialogOpen()); // sigue siendo el de Abrir: no se ha pisado
    CHECK_FALSE(rig.flow.saving());
    CHECK_FALSE(rig.flow.hasPending());
    CHECK_FALSE(rig.shell.closePanelVisible());

    // El diálogo de Abrir termina y su respuesta sigue valiendo: nada se perdió ni se mezcló.
    rig.mock->setExistingSessionFiles({"C:/x/Otra.backline"});
    REQUIRE(rig.answerOpen);
    rig.answerOpen("C:/x/Otra.backline"); // con cambios: pregunta
    CHECK_FALSE(rig.flow.dialogOpen());
    REQUIRE(rig.shell.closePanelVisible());
    CHECK(rig.flow.hasPending());
    CHECK(rig.saveSuggestions.empty()); // y Ctrl+S de antes no dejó nada en espera
}

TEST_CASE_METHOD(JuceFixture, "ws249b dialogs: Save As is open and Open, New, recents and shortcuts do nothing",
                 "[ws249b][dialogs]")
{
    FlowRig rig;
    rig.session(false, kSaved);
    rig.mock->setExistingSessionFiles({"C:/x/Otra.backline"});
    rig.flow.request({SessionRequestKind::SaveAs, {}});
    REQUIRE(rig.flow.dialogOpen());
    REQUIRE(rig.saveSuggestions.size() == 1);

    const auto idBefore = rig.mock->state().sessionId;
    rig.flow.request({SessionRequestKind::Open, {}});                        // menú
    rig.shell.runMenuCommand(MenuCommand::OpenRecent, "C:/x/Otra.backline"); // reciente
    rig.shell.runMenuCommand(MenuCommand::NewSession);                       // menú
    rig.shell.runMenuCommand(MenuCommand::SaveSessionAs);                    // el mismo, otra vez
    CHECK(rig.shell.keyPressed(key(letterKey('O'), true)));                  // Ctrl+O
    CHECK(rig.shell.keyPressed(key(letterKey('N'), true)));                  // Ctrl+N
    CHECK(rig.shell.keyPressed(key(letterKey('S'), true, true)));            // Ctrl+Mayús+S
    CHECK(rig.openStartDirs.empty());
    CHECK(rig.saveSuggestions.size() == 1);
    CHECK(rig.mock->state().sessionId == idBefore);
    CHECK(rig.mock->state().sessionPath == kSaved);
    CHECK_FALSE(rig.flow.hasPending());
    CHECK_FALSE(rig.shell.closePanelVisible());
    CHECK(rig.shell.noticeCenter().size() == 0); // ni siquiera un aviso: no pasó nada

    rig.answerSave(""); // el diálogo termina: ahora sí se puede abrir otra cosa
    CHECK_FALSE(rig.flow.dialogOpen());
    CHECK_FALSE(rig.flow.busy());
    rig.flow.request({SessionRequestKind::Open, {}});
    CHECK(rig.openStartDirs.size() == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws249b dialogs: the palette cannot open a second dialog either", "[ws249b][dialogs]")
{
    FlowRig rig;
    rig.session(false, kSaved);
    rig.flow.request({SessionRequestKind::Open, {}});
    REQUIRE(rig.flow.dialogOpen());
    rig.shell.runMenuCommand(MenuCommand::SaveSessionAs);
    rig.shell.runMenuCommand(MenuCommand::OpenSession);
    CHECK(rig.openStartDirs.size() == 1);
    CHECK(rig.saveSuggestions.empty());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws249b dialogs: closing the window with a dialog open waits for it, and the close wins afterwards",
                 "[ws249b][dialogs][close]")
{
    SECTION("clean session: the dialog ends and the app closes; the chosen file is not opened")
    {
        FlowRig rig;
        rig.session(false, kSaved);
        rig.mock->setExistingSessionFiles({"C:/x/Otra.backline"});
        rig.flow.request({SessionRequestKind::Open, {}});
        rig.shell.requestClose(); // la X, o el cierre del sistema, con el diálogo abierto
        CHECK(rig.flow.closeDeferred());
        CHECK_FALSE(rig.shell.closePanelVisible()); // no se pregunta nada encima de un diálogo del sistema
        CHECK(rig.quits.empty());
        rig.answerOpen("C:/x/Otra.backline");
        CHECK(rig.mock->state().sessionPath == kSaved); // manda el cierre: no se abre el archivo
        CHECK(rig.quits == std::vector<bool>{true});
        CHECK_FALSE(rig.flow.closeDeferred());
    }
    SECTION("unsaved changes: the dialog ends and the usual close question appears")
    {
        FlowRig rig;
        rig.session(true, kSaved);
        rig.flow.request({SessionRequestKind::Open, {}});
        rig.shell.requestClose();
        CHECK(rig.quits.empty());
        rig.answerOpen(""); // cancelado
        CHECK(rig.quits.empty());
        REQUIRE(rig.shell.closePanelVisible());
        CHECK_FALSE(rig.flow.hasPending());
        REQUIRE(rig.shell.closeButton(0) != nullptr);
        CHECK(rig.shell.closeButton(0)->text() == "Guardar y salir");
        CHECK_FALSE(rig.flow.closeDeferred());
    }
    SECTION("a Save As dialog that was already open still saves where the user chose, then the close goes on")
    {
        FlowRig rig;
        rig.session(true, "");
        rig.flow.save();
        REQUIRE(rig.flow.dialogOpen());
        rig.shell.requestClose();
        CHECK(rig.flow.closeDeferred());
        rig.answerSave("C:/x/Elegida.backline");
        CHECK(rig.mock->lastSavedAs() == "C:/x/Elegida.backline"); // lo que el usuario eligió se respeta
        CHECK(rig.flow.closeDeferred());                           // pero el guardado aún no ha contestado
        CHECK(rig.flow.handleOutcome(outcome("session.save")));
        CHECK_FALSE(rig.flow.closeDeferred());
        CHECK((rig.shell.closePanelVisible() ||
               !rig.quits.empty())); // el cierre sigue su camino habitual (pregunta o sale)
    }
    SECTION("the panel cannot act while a dialog is open")
    {
        FlowRig rig;
        rig.session(true, "");
        rig.shell.requestClose();
        rig.shell.closeButton(0)->onClick(); // Guardar y salir -> Guardar como… (diálogo)
        REQUIRE(rig.flow.dialogOpen());
        rig.flow.handle(CloseAction::DiscardAndQuit); // una orden del panel con el diálogo abierto: no hace nada
        rig.flow.handle(CloseAction::Quit);
        CHECK(rig.quits.empty());
        CHECK(rig.flow.dialogOpen());
    }
}

TEST_CASE_METHOD(JuceFixture, "ws249b dialogs: a second launch with a dialog open waits and opens when it ends",
                 "[ws249b][dialogs][external]")
{
    FlowRig rig;
    rig.session(false, kSaved);
    rig.mock->setExistingSessionFiles({"C:/x/Primera.backline", "C:/x/Segunda.backline"});
    rig.flow.request({SessionRequestKind::SaveAs, {}});
    REQUIRE(rig.flow.dialogOpen());

    rig.flow.openExternal("C:/x/Primera.backline");
    rig.flow.openExternal("C:/x/Segunda.backline"); // la última gana
    CHECK(rig.flow.deferredExternal() == "C:/x/Segunda.backline");
    CHECK(rig.mock->state().sessionPath == kSaved); // nada se abrió debajo del diálogo
    CHECK(rig.openStartDirs.empty());
    CHECK(rig.saveSuggestions.size() == 1);

    rig.answerSave(""); // el diálogo termina
    CHECK(rig.flow.deferredExternal().empty());
    CHECK(rig.mock->state().sessionPath == "C:/x/Segunda.backline");
    CHECK(rig.flow.handleOutcome(outcome("session.load")));
}

TEST_CASE_METHOD(JuceFixture, "ws249b dialogs: a second launch with unsaved changes asks after the dialog, not over it",
                 "[ws249b][dialogs][external]")
{
    FlowRig rig;
    rig.session(true, kSaved);
    rig.mock->setExistingSessionFiles({"C:/x/Doble.backline"});
    rig.flow.request({SessionRequestKind::SaveAs, {}});
    rig.flow.openExternal("C:/x/Doble.backline");
    CHECK_FALSE(rig.shell.closePanelVisible()); // no se pregunta con el diálogo del sistema abierto
    rig.answerSave("");
    REQUIRE(rig.shell.closePanelVisible()); // ahora sí: la pregunta de los cambios
    CHECK(rig.flow.hasPending());
    CHECK(rig.mock->state().sessionPath == kSaved);
}

TEST_CASE_METHOD(JuceFixture, "ws249b dialogs: a second launch while a question is on screen waits for the answer",
                 "[ws249b][dialogs][external]")
{
    FlowRig rig;
    rig.session(true, kSaved);
    rig.mock->setExistingSessionFiles({"C:/x/Doble.backline"});
    rig.flow.request({SessionRequestKind::New, {}});
    REQUIRE(rig.shell.closePanelVisible());
    const auto idBefore = rig.mock->state().sessionId;

    rig.flow.openExternal("C:/x/Doble.backline");
    CHECK(rig.flow.deferredExternal() == "C:/x/Doble.backline");
    CHECK(rig.flow.hasPending()); // lo pendiente (Nueva) no se pisó
    CHECK(rig.shell.closeView().title.find("crear una sesi\xC3\xB3n nueva") != std::string::npos);

    rig.shell.closeButton(1)->onClick(); // No guardar: se crea la nueva y después se atiende el doble clic
    CHECK(rig.mock->state().sessionId != idBefore);
    CHECK(rig.flow.deferredExternal().empty());
    CHECK(rig.mock->state().sessionPath == "C:/x/Doble.backline");
}

TEST_CASE_METHOD(JuceFixture, "ws249b dialogs: a menu order while a question is on screen does not replace it",
                 "[ws249b][dialogs]")
{
    FlowRig rig;
    rig.session(true, kSaved);
    rig.flow.request({SessionRequestKind::New, {}});
    REQUIRE(rig.flow.hasPending());
    rig.flow.request({SessionRequestKind::OpenPath, "C:/x/Otra.backline"});
    rig.flow.request({SessionRequestKind::Open, {}});
    rig.flow.save();
    CHECK(rig.flow.hasPending());
    CHECK(rig.shell.closeView().title.find("crear una sesi\xC3\xB3n nueva") != std::string::npos);
    CHECK(rig.openStartDirs.empty());
    CHECK(rig.mock->saveCount() == 0);
}

// ---------------------------------------------------------------------------------------------------------------
// B3: las nueve combinaciones (Nueva, Abrir…, Abrir reciente) x (Guardar, No guardar, Cancelar) y el encadenado
// ---------------------------------------------------------------------------------------------------------------

namespace
{
enum class Order
{
    New,
    Open,
    Recent
};

const char* nameOf(Order o)
{
    return o == Order::New ? "Nueva" : o == Order::Open ? "Abrir" : "Abrir reciente";
}

constexpr const char* kOther = "C:/x/Otra.backline";

/// Lanza la orden con cambios pendientes y deja el panel de la pregunta en pantalla.
void startOrder(FlowRig& rig, Order order)
{
    rig.mock->setExistingSessionFiles({kOther});
    switch (order)
    {
    case Order::New:
        rig.flow.request({SessionRequestKind::New, {}});
        break;
    case Order::Open:
        rig.flow.request({SessionRequestKind::Open, {}});
        REQUIRE(rig.answerOpen);
        rig.answerOpen(kOther);
        break;
    case Order::Recent:
        rig.shell.runMenuCommand(MenuCommand::OpenRecent, kOther);
        break;
    }
}

/// ¿Ya es la otra sesión (o la nueva)?
bool switched(FlowRig& rig, Order order, const std::string& idBefore)
{
    if (order == Order::New)
        return rig.mock->state().sessionId != idBefore && rig.mock->state().sessionPath.empty();
    return rig.mock->state().sessionPath == kOther;
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws249b unsaved panel: every order shows the three choices", "[ws249b][unsaved]")
{
    for (const auto order : {Order::New, Order::Open, Order::Recent})
    {
        INFO(nameOf(order));
        FlowRig rig;
        rig.session(true, kSaved);
        startOrder(rig, order);
        REQUIRE(rig.shell.closePanelVisible());
        CHECK(rig.flow.hasPending());
        CHECK(rig.shell.closeView().title.find("\xC2\xBFGuardar los cambios de ") == 0);
        CHECK(rig.shell.closeView().title.find(" antes de ") != std::string::npos);
        REQUIRE(rig.shell.closeButton(2) != nullptr);
        CHECK(rig.shell.closeButton(0)->text() == "Guardar");
        CHECK(rig.shell.closeButton(1)->text() == "No guardar");
        CHECK(rig.shell.closeButton(2)->text() == "Cancelar");
        CHECK(rig.shell.closeButton(0)->isEnabled());
    }
}

TEST_CASE_METHOD(JuceFixture, "ws249b unsaved panel: Save, Don't save and Cancel for each of the three orders",
                 "[ws249b][unsaved]")
{
    for (const auto order : {Order::New, Order::Open, Order::Recent})
    {
        INFO(nameOf(order));
        // Guardar: guarda y después cambia de sesión; no cierra la aplicación; no avisa.
        {
            FlowRig rig;
            rig.session(true, kSaved);
            const auto idBefore = rig.mock->state().sessionId;
            startOrder(rig, order);
            rig.shell.closeButton(0)->onClick();
            CHECK(rig.mock->saveCount() == 1);
            CHECK(rig.flow.saving());
            CHECK_FALSE(switched(rig, order, idBefore)); // aún falta la respuesta del guardado
            CHECK(rig.flow.handleOutcome(outcome("session.save")));
            CHECK(switched(rig, order, idBefore));
            CHECK_FALSE(rig.mock->state().sessionDirty); // lo guardado ya no tiene cambios pendientes (condición 4 QA)
            CHECK_FALSE(rig.flow.saving());
            CHECK_FALSE(rig.flow.hasPending());
            CHECK_FALSE(rig.shell.closePanelVisible());
            CHECK(rig.quits.empty());
            CHECK(rig.shell.noticeCenter().size() == 0);
        }
        // No guardar: cambia de sesión sin guardar y sin cerrar.
        {
            FlowRig rig;
            rig.session(true, kSaved);
            const auto idBefore = rig.mock->state().sessionId;
            startOrder(rig, order);
            rig.shell.closeButton(1)->onClick();
            CHECK(rig.mock->saveCount() == 0);
            CHECK(switched(rig, order, idBefore));
            CHECK_FALSE(rig.mock->state().sessionDirty); // la sesión nueva o abierta llega limpia (condición 4 QA)
            CHECK_FALSE(rig.shell.closePanelVisible());
            CHECK_FALSE(rig.flow.hasPending());
            CHECK(rig.quits.empty());
        }
        // Cancelar: no pasa nada, ni se guarda ni se cambia, y se olvida lo pedido.
        {
            FlowRig rig;
            rig.session(true, kSaved);
            const auto idBefore = rig.mock->state().sessionId;
            startOrder(rig, order);
            rig.shell.closeButton(2)->onClick();
            CHECK(rig.mock->saveCount() == 0);
            CHECK_FALSE(switched(rig, order, idBefore));
            CHECK(rig.mock->state().sessionPath == kSaved);
            CHECK(rig.mock->state().sessionId == idBefore);
            CHECK(rig.mock->state().sessionDirty); // Cancelar: los cambios siguen pendientes (condición 4 QA)
            CHECK_FALSE(rig.shell.closePanelVisible());
            CHECK_FALSE(rig.flow.hasPending());
            CHECK_FALSE(rig.flow.busy());
            CHECK(rig.quits.empty());
        }
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws249b unsaved panel: Save on a session without a file chains Save As; cancelling loses nothing",
                 "[ws249b][unsaved]")
{
    for (const auto order : {Order::New, Order::Open, Order::Recent})
    {
        INFO(nameOf(order));
        FlowRig rig;
        rig.session(true, "");
        const auto idBefore = rig.mock->state().sessionId;
        startOrder(rig, order);
        REQUIRE(rig.shell.closePanelVisible());
        CHECK(rig.shell.closeView().detail.find("nombre y la carpeta") != std::string::npos);

        rig.shell.closeButton(0)->onClick(); // Guardar -> «Guardar como…»
        REQUIRE(rig.saveSuggestions.size() == 1);
        CHECK(rig.flow.dialogOpen());
        CHECK(rig.mock->saveCount() == 0);
        CHECK_FALSE(switched(rig, order, idBefore));

        rig.answerSave(""); // cancelar el «Guardar como…»: no se guarda, no se abre la otra y la pregunta vuelve
        CHECK_FALSE(rig.flow.dialogOpen());
        CHECK_FALSE(rig.flow.saving());
        CHECK(rig.mock->lastSavedAs().empty());
        CHECK(rig.mock->saveCount() == 0);
        CHECK_FALSE(switched(rig, order, idBefore));
        CHECK(rig.mock->state().sessionDirty); // los cambios siguen ahí
        REQUIRE(rig.shell.closePanelVisible());
        CHECK(rig.flow.hasPending());
        REQUIRE(rig.shell.closeButton(2) != nullptr);
        CHECK(rig.shell.closeButton(0)->text() == "Guardar");

        // Ahora sí: se elige carpeta y nombre; se guarda y se sigue con lo pedido.
        rig.shell.closeButton(0)->onClick();
        REQUIRE(rig.saveSuggestions.size() == 2);
        rig.answerSave("C:/x/Guardada.backline");
        CHECK(rig.mock->lastSavedAs() == "C:/x/Guardada.backline");
        CHECK_FALSE(switched(rig, order, idBefore)); // falta la respuesta del guardado
        CHECK(rig.flow.handleOutcome(outcome("session.save")));
        CHECK(switched(rig, order, idBefore));
        CHECK_FALSE(rig.mock->state().sessionDirty);
        CHECK(rig.quits.empty());
        CHECK_FALSE(rig.shell.closePanelVisible());
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws249b unsaved panel: after cancelling Save As the user can still say Don't save or Cancel",
                 "[ws249b][unsaved]")
{
    FlowRig rig;
    rig.session(true, "");
    startOrder(rig, Order::Recent);
    rig.shell.closeButton(0)->onClick();
    rig.answerSave("");
    REQUIRE(rig.shell.closePanelVisible());
    rig.shell.closeButton(1)->onClick(); // No guardar
    CHECK(rig.mock->state().sessionPath == kOther);
    CHECK(rig.mock->saveCount() == 0);
    CHECK_FALSE(rig.mock->state().sessionDirty); // «No guardar» tras cancelar «Guardar como…»

    FlowRig other;
    other.session(true, "");
    startOrder(other, Order::Open);
    other.shell.closeButton(0)->onClick();
    other.answerSave("");
    other.shell.closeButton(2)->onClick(); // Cancelar
    CHECK(other.mock->state().sessionPath.empty());
    CHECK(other.mock->state().sessionDirty); // «Cancelar»: los cambios siguen ahí
    CHECK_FALSE(other.flow.busy());
}

TEST_CASE_METHOD(JuceFixture, "ws249b unsaved panel: a second launch with changes shows the same three choices",
                 "[ws249b][unsaved][external]")
{
    for (const auto choice : {0, 1, 2})
    {
        INFO("choice " << choice);
        FlowRig rig;
        rig.session(true, kSaved);
        rig.mock->setExistingSessionFiles({kOther});
        rig.flow.openExternal(kOther);
        REQUIRE(rig.shell.closePanelVisible());
        CHECK(rig.shell.closeButton(0)->text() == "Guardar");
        CHECK(rig.shell.closeButton(1)->text() == "No guardar");
        CHECK(rig.shell.closeButton(2)->text() == "Cancelar");
        rig.shell.closeButton(static_cast<std::size_t>(choice))->onClick();
        if (choice == 0)
        {
            CHECK(rig.mock->saveCount() == 1);
            CHECK(rig.mock->state().sessionPath == kSaved);
            CHECK(rig.flow.handleOutcome(outcome("session.save")));
        }
        CHECK(rig.mock->state().sessionPath == (choice == 2 ? std::string(kSaved) : std::string(kOther)));
        CHECK(rig.mock->state().sessionDirty == (choice == 2)); // sólo «Cancelar» conserva los cambios
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Fechas de los recientes, aviso de recuperación conservada, un menú = una tabla
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws249b recent dates: the shell paints today, yesterday and a date next to each recent",
                 "[ws249b][recent][date]")
{
    FlowRig rig;
    rig.shell.setDateClock([] { return DateClock{1795514400, 0}; }); // 2026-11-24 10:00 UTC
    rig.mock->setExistingSessionFiles(
        {"C:/x/Uno.backline", "C:/x/Dos.backline", "C:/x/Tres.backline", "C:/x/Cuatro.backline"});
    rig.mock->setRecentSessions({{"C:/x/Uno.backline", "Uno", true, "2026-11-24T09:00:00Z"},
                                 {"C:/x/Dos.backline", "Dos", true, "2026-11-23T09:00:00Z"},
                                 {"C:/x/Tres.backline", "Tres", true, "2026-11-12T09:00:00Z"},
                                 {"C:/x/Cuatro.backline", "Cuatro", true, ""}});
    rig.shell.refresh(5);
    const auto menus = rig.shell.currentMenus();
    const MenuItem* sub = nullptr;
    for (const auto& item : menus.at(0).items)
        if (!item.children.empty())
            sub = &item;
    REQUIRE(sub != nullptr);
    REQUIRE(sub->children.size() >= 4);
    CHECK(sub->children[0].shortcut == "hoy");
    CHECK(sub->children[1].shortcut == "ayer");
    CHECK(sub->children[2].shortcut == "12 nov");
    CHECK(sub->children[3].shortcut.empty());

    // El día cambia: el mismo reciente, un día después, pasa de «hoy» a «ayer».
    rig.shell.setDateClock([] { return DateClock{1795514400 + 86400, 0}; });
    const auto next = rig.shell.currentMenus();
    for (const auto& item : next.at(0).items)
        if (!item.children.empty())
            CHECK(item.children[0].shortcut == "ayer");

    // Y el popup real lleva esa fecha en la columna del atajo.
    std::vector<std::pair<MenuCommand, std::string>> table;
    const auto popup = AppMenuModel::toPopup(sub->children, table);
    CHECK(popup.getNumItems() >= 4);
}

TEST_CASE_METHOD(JuceFixture, "ws249b recovery kept: the engine warning is one persistent notice with plain text",
                 "[ws249b][recovery][notice]")
{
    FlowRig rig;
    CommandOutcome warning;
    warning.type = "notice";
    warning.level = "warning";
    warning.errorCode = "session.recoveryKept";
    warning.message = "No se pudo apartar el autoguardado recuperado: se conserva en su carpeta.";
    rig.shell.showOutcome(warning);
    REQUIRE(rig.notice("session.recoveryKept"));
    const auto* notice = rig.shell.noticeCenter().find("session.recoveryKept");
    REQUIRE(notice != nullptr);
    CHECK(notice->text == textRecoveryKept()); // el texto llano, no el del motor
    CHECK_FALSE(rig.shell.noticeVisible());    // no es el aviso flotante de 5 s
    CHECK(rig.shell.noticeCenter().size() == 1);

    // Si el motor lo repite no se acumula, y no pisa un fallo de sesión que siga a la vista.
    rig.flow.save();
    rig.shell.showSessionProblem("No se pudo guardar \xC2\xABX\xC2\xBB: disco lleno.");
    rig.shell.showOutcome(warning);
    CHECK(rig.notice("session.problem"));
    CHECK(rig.notice("session.recoveryKept"));
    CHECK(rig.shell.noticeCenter().size() == 2);

    // WS-253 (a): sin «✕». Al abrir otra sesión se va el fallo de la sesión, pero NO este suceso: habla del
    // autoguardado de la sesión anterior y llega justo con la sesión nueva (si se vaciara con ella, se perdería el
    // aviso).
    REQUIRE(rig.mock->newSession() == CommandResult::Ok);
    rig.shell.refresh(300);
    rig.shell.refresh(400);
    CHECK(rig.notice("session.recoveryKept"));
    CHECK_FALSE(rig.notice("session.problem"));
}

TEST_CASE_METHOD(JuceFixture, "ws249b menubar: each menu has its own table, so opening another does not break a choice",
                 "[ws249b][menubar]")
{
    FlowRig rig;
    auto& model = rig.shell.menuModel();
    std::vector<std::pair<MenuCommand, std::string>> chosen;
    model.onCommand = [&](MenuCommand c, const std::string& a) { chosen.emplace_back(c, a); };

    // La barra del sistema (macOS) puede construir todos los menús antes de que se elija una entrada.
    for (int i = 0; i < 4; ++i)
        model.getMenuForIndex(i, model.getMenuBarNames()[i]);
    model.menuItemSelected(1, 0); // Archivo: Nueva sesión
    model.menuItemSelected(1, 1); // Ver: Rack
    model.menuItemSelected(1, 2); // Audio: Dispositivo…
    model.menuItemSelected(1, 3); // Ayuda: Ayuda en pantalla
    REQUIRE(chosen.size() == 4);
    CHECK(chosen[0].first == MenuCommand::NewSession);
    CHECK(chosen[1].first == MenuCommand::ShowRack);
    CHECK(chosen[2].first == MenuCommand::ShowDevice);
    CHECK(chosen[3].first == MenuCommand::HelpMode);
    model.menuItemSelected(1, 4); // un menú que no existe no hace nada
    model.menuItemSelected(1, -1);
    CHECK(chosen.size() == 4);
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws249b dialogs: Restart the engine does not cover a session question or a dialog, and nothing stays stuck",
    "[ws249b][dialogs]")
{
    FlowRig rig;
    rig.session(true, kSaved);
    rig.flow.request({SessionRequestKind::New, {}});
    REQUIRE(rig.flow.hasPending());
    rig.shell.runMenuCommand(MenuCommand::RestartEngine); // con la pregunta en pantalla: no hace nada
    CHECK(rig.flow.hasPending());
    CHECK(rig.shell.closeView().title.find("crear una sesi\xC3\xB3n nueva") != std::string::npos);
    rig.shell.closeButton(2)->onClick(); // Cancelar
    CHECK_FALSE(rig.flow.busy());

    rig.session(false, kSaved);
    rig.flow.request({SessionRequestKind::SaveAs, {}});
    REQUIRE(rig.flow.dialogOpen());
    rig.shell.runMenuCommand(MenuCommand::RestartEngine); // con un diálogo abierto: tampoco
    CHECK_FALSE(rig.shell.closePanelVisible());
    rig.answerSave("");
    CHECK_FALSE(rig.flow.busy());

    // Libre otra vez: el panel de reinicio sale, se cancela y el flujo de sesiones sigue sin quedarse bloqueado.
    rig.session(false, kSaved);
    rig.shell.runMenuCommand(MenuCommand::RestartEngine);
    if (rig.shell.closePanelVisible())
    {
        rig.shell.closeButton(1)->onClick(); // Cancelar
        CHECK_FALSE(rig.flow.busy());
    }
    rig.flow.request({SessionRequestKind::Open, {}});
    CHECK(rig.flow.dialogOpen());
}

// ---------------------------------------------------------------------------------------------------------------
// Ronda 3 (ui-dev): B2-bis, los selectores de Ajustes pasan por la misma guarda; entradas atenuadas; recoveryKept
// ---------------------------------------------------------------------------------------------------------------

namespace
{
/// Los dos selectores de Ajustes inyectados y diferidos: «Añadir carpeta…» y «Importar .RfxChain…» (nunca se abre un
/// diálogo real).
struct SettingsPickers
{
    explicit SettingsPickers(FlowRig& rig)
    {
        rig.shell.settings().onPickFolder = [this](std::function<void(const std::string&)> done)
        {
            ++folderCalls;
            answerFolder = std::move(done);
        };
        rig.shell.settings().onPickRfxFile = [this](std::function<void(const std::string&)> done)
        {
            ++rfxCalls;
            answerRfx = std::move(done);
        };
    }
    int folderCalls = 0, rfxCalls = 0;
    std::function<void(const std::string&)> answerFolder, answerRfx;
};

const MenuItem* findItem(const std::vector<MenuItem>& items, const std::string& label)
{
    for (const auto& item : items)
        if (item.label == label)
            return &item;
    return nullptr;
}
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws249b settings dialogs: with a Settings picker open no session dialog opens and the close waits",
                 "[ws249b][dialogs][settings]")
{
    FlowRig rig;
    SettingsPickers pickers(rig);
    rig.session(true, kSaved);
    rig.mock->setExistingSessionFiles({"C:/x/Otra.backline"});

    rig.shell.settings().pickFolder();
    REQUIRE(pickers.folderCalls == 1);
    CHECK(rig.shell.dialogGate()->open());
    CHECK(rig.flow.dialogOpen());
    CHECK(rig.flow.busy());

    // ni un segundo selector de Ajustes (ninguno de los dos) ...
    rig.shell.settings().pickFolder();
    rig.shell.settings().pickRfxFile();
    CHECK(pickers.folderCalls == 1);
    CHECK(pickers.rfxCalls == 0);
    // ... ni un «Abrir…» ni un «Guardar como…» del sistema, ni por menú, ni por atajo, ni por paleta
    rig.flow.request({SessionRequestKind::Open, {}});
    rig.flow.request({SessionRequestKind::SaveAs, {}});
    rig.flow.request({SessionRequestKind::New, {}});
    rig.shell.runMenuCommand(MenuCommand::OpenRecent, "C:/x/Otra.backline");
    CHECK(rig.shell.keyPressed(key(letterKey('O'), true)));
    CHECK(rig.shell.keyPressed(key(letterKey('S'), true, true)));
    CHECK(rig.shell.keyPressed(key(letterKey('S'), true))); // Ctrl+S tampoco guarda
    rig.flow.save();
    CHECK(rig.openStartDirs.empty());
    CHECK(rig.saveSuggestions.empty());
    CHECK(rig.mock->saveCount() == 0);
    CHECK_FALSE(rig.flow.hasPending());
    CHECK_FALSE(rig.shell.closePanelVisible());
    CHECK(rig.shell.noticeCenter().size() == 0); // ignorar no avisa de nada (WS-253)

    // Cerrar la ventana espera al selector (no se pregunta nada encima de un diálogo del sistema)
    rig.shell.requestClose();
    CHECK(rig.flow.closeDeferred());
    CHECK_FALSE(rig.shell.closePanelVisible());
    CHECK(rig.quits.empty());
    pickers.answerFolder(""); // cancelado: la guarda se suelta y el cierre sigue su camino (hay cambios: pregunta)
    CHECK_FALSE(rig.shell.dialogGate()->open());
    CHECK_FALSE(rig.flow.closeDeferred());
    REQUIRE(rig.shell.closePanelVisible());
    CHECK(rig.shell.closeButton(0)->text() == "Guardar y salir");
    CHECK(rig.quits.empty());
}

TEST_CASE_METHOD(JuceFixture, "ws249b settings dialogs: a clean session closes as soon as the Settings picker ends",
                 "[ws249b][dialogs][settings][close]")
{
    FlowRig rig;
    SettingsPickers pickers(rig);
    rig.session(false, kSaved);
    rig.shell.settings().pickRfxFile();
    REQUIRE(pickers.rfxCalls == 1);
    rig.shell.requestClose();
    CHECK(rig.quits.empty());
    pickers.answerRfx(""); // sin archivo elegido
    CHECK(rig.quits == std::vector<bool>{true});
    CHECK_FALSE(rig.flow.closeDeferred());
}

TEST_CASE_METHOD(JuceFixture, "ws249b settings dialogs: with a session dialog open the Settings pickers do nothing",
                 "[ws249b][dialogs][settings]")
{
    FlowRig rig;
    SettingsPickers pickers(rig);
    rig.session(false, kSaved);
    rig.flow.request({SessionRequestKind::Open, {}});
    REQUIRE(rig.flow.dialogOpen());
    rig.shell.settings().pickFolder();
    rig.shell.settings().pickRfxFile();
    CHECK(pickers.folderCalls == 0);
    CHECK(pickers.rfxCalls == 0);
    rig.answerOpen(""); // el de sesión termina: ahora Ajustes sí puede abrir el suyo
    CHECK_FALSE(rig.shell.dialogGate()->open());
    rig.shell.settings().pickFolder();
    CHECK(pickers.folderCalls == 1);
    CHECK(rig.shell.dialogGate()->open());
    pickers.answerFolder("");
    CHECK_FALSE(rig.shell.dialogGate()->open());
    // y con un «Guardar como…» abierto, igual
    rig.flow.request({SessionRequestKind::SaveAs, {}});
    REQUIRE(rig.flow.dialogOpen());
    rig.shell.settings().pickRfxFile();
    CHECK(pickers.rfxCalls == 0);
    rig.answerSave("");
    CHECK_FALSE(rig.flow.busy());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws249b settings dialogs: a second launch waits for a Settings picker and opens afterwards",
                 "[ws249b][dialogs][settings][external]")
{
    FlowRig rig;
    SettingsPickers pickers(rig);
    rig.session(false, kSaved);
    rig.mock->setExistingSessionFiles({kOther});
    rig.shell.settings().pickFolder();
    rig.flow.openExternal(kOther);
    CHECK(rig.mock->state().sessionPath == kSaved);
    CHECK(rig.flow.deferredExternal() == kOther);
    pickers.answerFolder("");
    CHECK(rig.mock->state().sessionPath == kOther);
    CHECK(rig.flow.deferredExternal().empty());
}

TEST_CASE_METHOD(JuceFixture, "ws249b busy menus: commands the flow would ignore are dimmed, not active and inert",
                 "[ws249b][dialogs][menubar]")
{
    FlowRig rig;
    SettingsPickers pickers(rig);
    rig.session(true, kSaved);
    rig.mock->setExistingSessionFiles({kOther});
    rig.mock->setRecentSessions({{kOther, "Otra", true, ""}});
    rig.shell.refresh(20);
    const std::string report = "Informe de diagn\xC3\xB3stico\xE2\x80\xA6";
    const auto check = [&](const std::string& reason, bool busy)
    {
        const auto menus = rig.shell.currentMenus();
        const auto& file = menus.at(0).items;
        for (const char* label :
             {"Nueva sesi\xC3\xB3n", "Abrir\xE2\x80\xA6", "Abrir reciente", "Guardar", "Guardar como\xE2\x80\xA6"})
        {
            INFO(label);
            const auto* item = findItem(file, label);
            REQUIRE(item != nullptr);
            CHECK(item->enabled == !busy);
            if (busy)
                CHECK(item->shortcut == reason);
        }
        // lo que no abre nada de sesión sigue activo
        CHECK(findItem(file, "Ajustes\xE2\x80\xA6")->enabled);
        CHECK(findItem(file, "Salir")->enabled);
    };
    check({}, false);

    // 1) un selector de Ajustes abierto
    rig.shell.settings().pickFolder();
    check("di\xC3\xA1logo abierto", true);
    CHECK_FALSE(findItem(rig.shell.currentMenus().at(3).items, report)->enabled); // abriría otro diálogo
    pickers.answerFolder("");
    check({}, false);
    CHECK(findItem(rig.shell.currentMenus().at(3).items, report)->enabled);

    // 2) un diálogo de sesión abierto
    rig.flow.request({SessionRequestKind::Open, {}});
    check("di\xC3\xA1logo abierto", true);
    rig.answerOpen("");
    check({}, false);

    // 3) la pregunta «¿Guardar los cambios?» en pantalla: atenuadas por «en curso»; Informe sigue activo (no hay
    // diálogo)
    rig.flow.request({SessionRequestKind::New, {}});
    REQUIRE(rig.shell.closePanelVisible());
    check("en curso", true);
    CHECK(findItem(rig.shell.currentMenus().at(3).items, report)->enabled);
    rig.shell.closeButton(2)->onClick(); // Cancelar
    check({}, false);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws249b busy menus: the palette does not offer the session commands that would be ignored",
                 "[ws249b][dialogs][palette]")
{
    FlowRig rig;
    rig.session(true, kSaved);
    rig.mock->setExistingSessionFiles({kOther});
    rig.mock->setRecentSessions({{kOther, "Otra", true, ""}});
    rig.mock->simulateRecovered(kSaved, 1000);
    rig.shell.refresh(20);
    const auto has = [](const std::vector<PaletteCommand>& commands, PaletteAction action)
    {
        return std::any_of(commands.begin(), commands.end(),
                           [&](const PaletteCommand& c) { return c.action == action; });
    };
    const KeyMap keys = KeyMap::defaults();
    const auto idle = buildPaletteCommands(rig.mock->state(), true, keys, false, 0, false, {}, false);
    const auto busy = buildPaletteCommands(rig.mock->state(), true, keys, false, 0, false, {}, true);
    for (const auto action :
         {PaletteAction::SaveSession, PaletteAction::SaveSessionAs, PaletteAction::NewSession,
          PaletteAction::OpenSession, PaletteAction::OpenRecentSession, PaletteAction::RevertSession})
    {
        CHECK(has(idle, action));
        CHECK_FALSE(has(busy, action));
    }
    CHECK(has(busy, PaletteAction::OpenSettings)); // lo demás sigue
    // y la shell abre la paleta con ese filtro cuando hay un diálogo abierto
    rig.flow.request({SessionRequestKind::SaveAs, {}});
    REQUIRE(rig.flow.dialogOpen());
    rig.shell.openPalette();
    CHECK(rig.shell.paletteVisible());
    rig.shell.closePalette();
    rig.answerSave("");
}

TEST_CASE_METHOD(JuceFixture,
                 "ws249b recovery kept: after it the session is not recovered and Revert is offered nowhere",
                 "[ws249b][recovery][notice]")
{
    FlowRig rig;
    rig.session(true, kSaved);
    rig.mock->setExistingSessionFiles({kSaved});
    rig.mock->simulateRecovered(kSaved, 1000);
    rig.shell.refresh(100);
    REQUIRE(rig.notice("session.recovered"));

    // El motor abre otra sesión, no puede apartar el autoguardado y publica `recovered: null` (ronda 4 de motor)
    REQUIRE(rig.mock->newSession() == CommandResult::Ok);
    CommandOutcome warning;
    warning.type = "notice";
    warning.level = "warning";
    warning.errorCode = "session.recoveryKept";
    warning.message = "No se pudo apartar un autoguardado de la sesion anterior.";
    rig.shell.showOutcome(warning);
    rig.shell.refresh(200);
    CHECK_FALSE(rig.mock->state().sessionRecovered);
    CHECK_FALSE(rig.notice("session.recovered")); // «Volver a la versión guardada» no se ofrece en el aviso
    REQUIRE(rig.notice("session.recoveryKept"));
    const auto* kept = rig.shell.noticeCenter().find("session.recoveryKept");
    CHECK(kept->action.empty());
    CHECK(kept->text == textRecoveryKept());
    // ni en la paleta
    const KeyMap keys = KeyMap::defaults();
    const auto commands = buildPaletteCommands(rig.mock->state(), true, keys);
    CHECK(std::none_of(commands.begin(), commands.end(),
                       [](const PaletteCommand& c) { return c.action == PaletteAction::RevertSession; }));
    // ni el menú tiene entrada para ello
    const auto menus = rig.shell.currentMenus(); // WS-256: en una variable (el vector temporal moría antes del bucle)
    REQUIRE_FALSE(menus.empty());
    REQUIRE_FALSE(menus.at(0).items.empty());
    for (const auto& item : menus.at(0).items)
        CHECK(item.label.find("Volver a la versi") == std::string::npos);
}

// ---------------------------------------------------------------------------------------------------------------
// WS-276: la barra del sistema de macOS es una foto de los menús que sólo se rehace con `menuItemsChanged()`
// ---------------------------------------------------------------------------------------------------------------

namespace
{
/// Imita la barra nativa de macOS: guarda los cuatro menús al crearse y cada vez que el modelo avisa de un cambio
/// (`menuBarItemsChanged`), y nunca los vuelve a preguntar por su cuenta.
struct SnapshotBar final : juce::MenuBarModel::Listener
{
    explicit SnapshotBar(AppMenuModel& m) : model(m)
    {
        model.addListener(this);
        take();
    }
    ~SnapshotBar() override
    {
        model.removeListener(this);
    }
    void menuBarItemsChanged(juce::MenuBarModel*) override
    {
        ++notices;
        take();
    }
    void menuCommandInvoked(juce::MenuBarModel*, const juce::ApplicationCommandTarget::InvocationInfo&) override
    {
    }

    void take()
    {
        menus.clear();
        for (int i = 0; i < 4; ++i)
            menus.push_back(model.getMenuForIndex(i, model.getMenuBarNames()[i]));
    }

    /// Si la entrada con ese texto existe y está activa (`-1` = no existe).
    int enabled(const juce::String& prefix, bool exact = false) const
    {
        for (const auto& menu : menus)
        {
            juce::PopupMenu::MenuItemIterator it(menu, true);
            while (it.next())
            {
                const auto& text = it.getItem().text;
                if (exact ? text == prefix : text.startsWith(prefix))
                    return it.getItem().isEnabled ? 1 : 0;
            }
        }
        return -1;
    }

    AppMenuModel& model;
    std::vector<juce::PopupMenu> menus;
    int notices = 0;
};

void pumpMessages()
{
    juce::MessageManager::getInstance()->runDispatchLoopUntil(30);
}
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws276 a menu bar that snapshots on change sees the commands enabled once the engine connects",
                 "[ws276][menubar]")
{
    FlowRig rig;
    bool linked = false;
    rig.shell.setInputsProvider(
        [&linked]
        { return ShellInputs{linked ? ConnectionStatus::Connected : ConnectionStatus::Reconnecting, linked, {}}; });
    rig.shell.refresh(10);
    pumpMessages();

    SnapshotBar bar(rig.shell.menuModel()); // la foto de arranque: sin enlace con el motor
    CHECK(bar.enabled("Guardar", true) == 0);
    CHECK(bar.enabled(juce::String::fromUTF8("Dispositivo")) == 0);
    CHECK(bar.enabled(juce::String::fromUTF8("Activar p")) == 0);

    linked = true; // el motor conecta
    rig.shell.refresh(110);
    pumpMessages();

    CHECK(bar.enabled("Guardar", true) == 1);
    CHECK(bar.enabled(juce::String::fromUTF8("Dispositivo")) == 1);
    CHECK(bar.enabled(juce::String::fromUTF8("Activar p")) == 1);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws276 a menu bar that snapshots on change dims the commands again when the engine disconnects",
                 "[ws276][menubar]")
{
    FlowRig rig;
    bool linked = true;
    rig.shell.setInputsProvider(
        [&linked]
        { return ShellInputs{linked ? ConnectionStatus::Connected : ConnectionStatus::Reconnecting, linked, {}}; });
    rig.shell.refresh(10);
    pumpMessages();

    SnapshotBar bar(rig.shell.menuModel()); // la foto de arranque: con el motor conectado
    CHECK(bar.enabled("Guardar", true) == 1);
    CHECK(bar.enabled(juce::String::fromUTF8("Dispositivo")) == 1);
    CHECK(bar.enabled(juce::String::fromUTF8("Activar p")) == 1);

    linked = false; // el motor se desconecta
    rig.shell.refresh(110);
    pumpMessages();

    CHECK(bar.enabled("Guardar", true) == 0);
    CHECK(bar.enabled(juce::String::fromUTF8("Dispositivo")) == 0);
    CHECK(bar.enabled(juce::String::fromUTF8("Activar p")) == 0);

    linked = true; // y vuelve a conectar: las tres se activan otra vez
    rig.shell.refresh(210);
    pumpMessages();

    CHECK(bar.enabled("Guardar", true) == 1);
    CHECK(bar.enabled(juce::String::fromUTF8("Dispositivo")) == 1);
    CHECK(bar.enabled(juce::String::fromUTF8("Activar p")) == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws276 menus are republished only when they change", "[ws276][menubar]")
{
    FlowRig rig;
    rig.shell.refresh(10);
    pumpMessages();
    SnapshotBar bar(rig.shell.menuModel());
    pumpMessages();
    const int before = bar.notices;

    for (int i = 0; i < 20; ++i)
        rig.shell.refresh(static_cast<juce::uint32>(200 + i * 100)); // nada cambia
    pumpMessages();
    CHECK(bar.notices == before);
    CHECK(bar.enabled("Nueva", false) == 1);

    rig.mock->setShowMode(true); // con SHOW: «Nueva sesión» se atenúa y los menús se publican una vez
    rig.shell.refresh(3000);
    pumpMessages();
    CHECK(bar.notices == before + 1);
    CHECK(bar.enabled("Nueva", false) == 0);

    rig.shell.refresh(3100); // sigue igual: sin más avisos
    pumpMessages();
    CHECK(bar.notices == before + 1);
}

namespace
{
/// La entrada con ese texto exacto de un menú (copia: lleva su acción).
std::optional<juce::PopupMenu::Item> popupItem(const juce::PopupMenu& menu, const juce::String& text)
{
    juce::PopupMenu::MenuItemIterator it(menu, true);
    while (it.next())
        if (it.getItem().text == text)
            return it.getItem();
    return std::nullopt;
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws276 a native menu entry runs its own command even after the menus were rebuilt",
                 "[ws276][menubar]")
{
    FlowRig rig;
    auto& model = rig.shell.menuModel();
    std::vector<std::pair<MenuCommand, std::string>> chosen;
    model.onCommand = [&](MenuCommand c, const std::string& a) { chosen.emplace_back(c, a); };
    model.setNative(true);

    const auto file = model.getMenuForIndex(0, "Archivo");
    const auto save = popupItem(file, "Guardar");
    REQUIRE(save.has_value());
    REQUIRE(save->action != nullptr);
    const int oldId = save->itemID;

    // La estructura cambia entre que se abre el menú y se elige la entrada: los recientes aparecen antes de «Guardar».
    rig.mock->setRecentSessions({{"C:/x/Uno.backline", "Uno", true}, {"C:/x/Dos.backline", "Dos", false}});
    rig.shell.refresh(50);
    for (int i = 0; i < 4; ++i)
        model.getMenuForIndex(i, model.getMenuBarNames()[i]);

    // Por identificador la elección caería en otra orden de la tabla nueva; la acción pegada a la entrada no.
    model.menuItemSelected(oldId, 0);
    REQUIRE(chosen.size() == 1);
    CHECK(chosen[0].first != MenuCommand::SaveSession);
    chosen.clear();

    save->action();
    REQUIRE(chosen.size() == 1);
    CHECK(chosen[0].first == MenuCommand::SaveSession);
}

TEST_CASE_METHOD(JuceFixture, "ws276 a native menu action after the model is gone does nothing", "[ws276][menubar]")
{
    FlowRig rig;
    bool called = false;
    auto model = std::make_unique<AppMenuModel>();
    model->provider = [&rig] { return rig.shell.currentMenus(); };
    model->onCommand = [&called](MenuCommand, const std::string&) { called = true; };
    model->setNative(true);

    const auto file = model->getMenuForIndex(0, "Archivo");
    const auto save = popupItem(file, "Guardar");
    REQUIRE(save.has_value());
    REQUIRE(save->action != nullptr);
    model.reset();
    save->action(); // sin modelo: no llama a nada ni rompe
    CHECK_FALSE(called);
}

TEST_CASE_METHOD(JuceFixture, "ws276 without native mode the entries carry no action, as on Windows",
                 "[ws276][menubar]")
{
    FlowRig rig;
    auto& model = rig.shell.menuModel();
    for (int i = 0; i < 4; ++i)
    {
        juce::PopupMenu::MenuItemIterator it(model.getMenuForIndex(i, model.getMenuBarNames()[i]), true);
        while (it.next())
            CHECK(it.getItem().action == nullptr);
    }
    std::vector<std::pair<MenuCommand, std::string>> table;
    const auto menus = rig.shell.currentMenus();
    const auto popup = AppMenuModel::toPopup(menus.at(0).items, table); // la firma antigua sigue valiendo
    juce::PopupMenu::MenuItemIterator it(popup, true);
    while (it.next())
        CHECK(it.getItem().action == nullptr);
}
