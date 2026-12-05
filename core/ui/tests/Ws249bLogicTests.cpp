// WS-249 (b): lógica pura de las sesiones en la interfaz y de la barra de menús. Sin JUCE, sin ventanas, sin motor.
// Nombres de caso sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/rack/KeyMap.h"
#include "backlinedsp/ui/rack/PaletteLogic.h"
#include "backlinedsp/ui/rack/RackState.h"
#include "backlinedsp/ui/rack/SessionLogic.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"
#include "backlinedsp/ui/rack/ShowModePolicy.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
RackState baseState()
{
    RackState s;
    s.showName = "Gira otono";
    s.sessionPath = "C:/Users/x/Documents/BacklineDSP/Gira otono.backline";
    s.connection = ConnectionStatus::Connected;
    return s;
}

const MenuSpec& menu(const std::vector<MenuSpec>& menus, const std::string& title)
{
    const auto it = std::find_if(menus.begin(), menus.end(), [&](const MenuSpec& m) { return m.title == title; });
    REQUIRE(it != menus.end());
    return *it;
}

const MenuItem* find(const std::vector<MenuItem>& items, MenuCommand command)
{
    for (const auto& item : items)
        if (item.command == command)
            return &item;
    return nullptr;
}

const MenuItem* findLabel(const std::vector<MenuItem>& items, const std::string& label)
{
    for (const auto& item : items)
        if (item.label == label)
            return &item;
    return nullptr;
}

std::vector<MenuSpec> menusOf(const RackState& s, bool connected = true, const MenuExtras& extras = {})
{
    return buildMenus(s, connected, KeyMap::defaults(), extras);
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------
// Rotulos
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE("ws249b label: the name carries the dot only with unsaved changes", "[ws249b][label]")
{
    CHECK(sessionLabel("Gira", false) == "Gira");
    CHECK(sessionLabel("Gira", true) == "Gira \xE2\x97\x8F");
    CHECK(sessionLabel("", false) == "Sin t\xC3\xADtulo");
    CHECK(sessionLabel("", true) == "Sin t\xC3\xADtulo \xE2\x97\x8F");
}

TEST_CASE("ws249b label: the window title is name, dot and product", "[ws249b][label]")
{
    CHECK(sessionWindowTitle("Gira", true, "BacklineDSP Free") == "Gira \xE2\x97\x8F \xE2\x80\x94 BacklineDSP Free");
    CHECK(sessionWindowTitle("Gira", false, "BacklineDSP Free") == "Gira \xE2\x80\x94 BacklineDSP Free");
    CHECK(sessionWindowTitle("Gira", false, "") == "Gira \xE2\x80\x94 BacklineDSP");
}

TEST_CASE("ws249b paths: session files, stems and the extension of Save As", "[ws249b][paths]")
{
    CHECK(isSessionFilePath("C:/a/b.backline"));
    CHECK(isSessionFilePath("C:\\a\\b.WSTAGE"));
    CHECK_FALSE(isSessionFilePath("C:/a/b.txt"));
    CHECK_FALSE(isSessionFilePath("backline"));
    CHECK(sessionFileStem("C:/a/Gira oto\xC3\xB1o.backline") == "Gira oto\xC3\xB1o");
    CHECK(sessionFileStem("C:\\a\\Gira.wstage") == "Gira");
    CHECK(sessionFileStem("Gira.backline") == "Gira");

    CHECK(normalizeSessionSavePath("") == "");
    CHECK(normalizeSessionSavePath("C:\\a\\Gira.backline") == "C:/a/Gira.backline");
    CHECK(normalizeSessionSavePath("C:/a/Gira") == "C:/a/Gira.backline");
    CHECK(normalizeSessionSavePath("C:/a/Gira.wstage") == "C:/a/Gira.backline"); // las de Workstage sólo se importan
    CHECK(normalizeSessionSavePath("C:/a/Gira.v2") == "C:/a/Gira.v2.backline");
    CHECK(normalizeSessionSavePath("C:/a/Gira.BACKLINE") == "C:/a/Gira.BACKLINE");
}

// ---------------------------------------------------------------------------------------------------------------
// Pedir una accion de sesion
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE("ws249b plan: new and open run when clean, ask when dirty, and never run with SHOW", "[ws249b][plan]")
{
    auto state = baseState();
    const SessionRequest newReq{SessionRequestKind::New, {}};
    const SessionRequest openPath{SessionRequestKind::OpenPath, "C:/a/b.backline"};
    const SessionRequest open{SessionRequestKind::Open, {}};

    auto ctx = sessionContextOf(state, true);
    CHECK(planSessionRequest(newReq, ctx).step == SessionStep::Run);
    CHECK(planSessionRequest(openPath, ctx).step == SessionStep::Run);
    CHECK(planSessionRequest(open, ctx).step == SessionStep::Run);

    state.sessionDirty = true;
    ctx = sessionContextOf(state, true);
    const auto ask = planSessionRequest(newReq, ctx);
    REQUIRE(ask.step == SessionStep::Confirm);
    CHECK(ask.view.confirm);
    CHECK(planSessionRequest(openPath, ctx).step == SessionStep::Confirm);
    // «Abrir…» elige primero el archivo; la pregunta llega con la ruta (OpenPath).
    CHECK(planSessionRequest(open, ctx).step == SessionStep::Run);

    state.showMode = true;
    ctx = sessionContextOf(state, true);
    for (const auto& request : {newReq, openPath, open})
    {
        const auto plan = planSessionRequest(request, ctx);
        CHECK(plan.step == SessionStep::Blocked);
        CHECK_FALSE(plan.reason.empty());
    }
    // Guardar y Guardar como no se bloquean con SHOW.
    CHECK(planSessionRequest({SessionRequestKind::Save, {}}, ctx).step == SessionStep::Run);
    CHECK(planSessionRequest({SessionRequestKind::SaveAs, {}}, ctx).step == SessionStep::Run);
}

TEST_CASE("ws249b plan: without a link nothing proceeds", "[ws249b][plan]")
{
    const auto ctx = sessionContextOf(baseState(), false);
    for (const auto kind : {SessionRequestKind::New, SessionRequestKind::Open, SessionRequestKind::OpenPath,
                            SessionRequestKind::Save, SessionRequestKind::SaveAs, SessionRequestKind::Revert})
        CHECK(planSessionRequest({kind, "x.backline"}, ctx).step == SessionStep::Blocked);
}

TEST_CASE("ws249b plan: reverting needs a recovered session, always asks, and is blocked in SHOW", "[ws249b][plan]")
{
    auto state = baseState();
    auto ctx = sessionContextOf(state, true);
    CHECK(planSessionRequest({SessionRequestKind::Revert, {}}, ctx).step == SessionStep::Blocked);

    state.sessionRecovered = true;
    state.sessionRecoveredOriginal = state.sessionPath;
    ctx = sessionContextOf(state, true);
    const auto ask = planSessionRequest({SessionRequestKind::Revert, {}}, ctx);
    REQUIRE(ask.step == SessionStep::Confirm);
    REQUIRE(ask.view.choices.size() == 2);
    CHECK(ask.view.choices[0].label == "Volver a la versi\xC3\xB3n guardada");
    CHECK(ask.view.choices[1].action == CloseAction::Cancel);
    CHECK(ask.view.focus == 1); // la opción segura

    state.showMode = true;
    ctx = sessionContextOf(state, true);
    CHECK(planSessionRequest({SessionRequestKind::Revert, {}}, ctx).step == SessionStep::Blocked);
}

TEST_CASE("ws249b plan: the unsaved changes panel names the session and offers Save, Don't save and Cancel",
          "[ws249b][plan]")
{
    auto state = baseState();
    state.sessionDirty = true;
    auto view = describeUnsavedForSession(sessionContextOf(state, true), SessionRequestKind::OpenPath);
    CHECK(view.title == "\xC2\xBF"
                        "Guardar los cambios de \xC2\xAB"
                        "Gira otono\xC2\xBB antes de abrir otra sesi\xC3\xB3n?");
    REQUIRE(view.choices.size() == 3);
    CHECK(view.choices[0].action == CloseAction::SaveAndQuit);
    CHECK(view.choices[0].label == "Guardar");
    CHECK(view.choices[1].action == CloseAction::DiscardAndQuit);
    CHECK(view.choices[1].label == "No guardar");
    CHECK(view.choices[2].action == CloseAction::Cancel);
    CHECK(view.title.find("antes de abrir otra sesi") != std::string::npos);

    view = describeUnsavedForSession(sessionContextOf(state, true), SessionRequestKind::New);
    CHECK(view.title.find("antes de crear una sesi\xC3\xB3n nueva") != std::string::npos);

    state.sessionPath.clear();
    view = describeUnsavedForSession(sessionContextOf(state, true), SessionRequestKind::New);
    CHECK(view.detail.find("pedir\xC3\xA1 el nombre y la carpeta") != std::string::npos);
}

TEST_CASE("ws249b texts: failures name the file and the engine's reason, and nothing confirms success",
          "[ws249b][texts]")
{
    CHECK(textOpenFailed("C:/a/Gira.backline", "archivo da\xC3\xB1"
                                               "ado.") == "No se pudo abrir \xC2\xAB"
                                                          "Gira\xC2\xBB: archivo da\xC3\xB1"
                                                          "ado.");
    CHECK(textOpenFailed("C:/a/Gira.backline", "").find("el archivo no se pudo leer") != std::string::npos);
    CHECK(textSaveFailed("Gira", "disco lleno").find("disco lleno.") != std::string::npos);
    CHECK(textExternalOpenBlockedByShow("C:/a/Gira.backline").find("modo SHOW") != std::string::npos);
    CHECK(textExternalOpenNotSession("C:/a/foto.png").find("no es una sesi\xC3\xB3n") != std::string::npos);
}

TEST_CASE("ws249b recovery: the notice says what was recovered and when, and offers to go back", "[ws249b][recovery]")
{
    auto state = baseState();
    state.sessionRecovered = true;
    state.sessionRecoveredOriginal = state.sessionPath;
    state.sessionRecoveredAtMs = 1;
    auto notice = describeRecovery(state, "21:42");
    CHECK(notice.text == "Se han recuperado los cambios sin guardar de \xC2\xAB"
                         "Gira otono\xC2\xBB (de las 21:42).");
    CHECK(notice.action == "Volver a la versi\xC3\xB3n guardada");
    CHECK(notice.actionEnabled);

    state.showMode = true; // con SHOW el botón sale atenuado y el texto lo explica
    notice = describeRecovery(state, "21:42");
    CHECK_FALSE(notice.actionEnabled);
    CHECK(notice.text.find("Sal del modo SHOW") != std::string::npos);

    state.showMode = false;
    state.sessionRecoveredOriginal.clear(); // nunca se guardó: el botón descarta lo recuperado
    notice = describeRecovery(state, "");
    CHECK(notice.action == "Descartar lo recuperado");
    CHECK(notice.text.find("de las") == std::string::npos);
}

// ---------------------------------------------------------------------------------------------------------------
// Menus
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE("ws249b menus: four menus with the approved contents", "[ws249b][menus]")
{
    const auto menus = menusOf(baseState());
    REQUIRE(menus.size() == 4);
    CHECK(menus[0].title == "Archivo");
    CHECK(menus[1].title == "Ver");
    CHECK(menus[2].title == "Audio");
    CHECK(menus[3].title == "Ayuda");

    const auto& file = menu(menus, "Archivo").items;
    std::vector<std::string> labels;
    for (const auto& item : file)
        if (!item.separator)
            labels.push_back(item.label);
    CHECK(labels == std::vector<std::string>{"Nueva sesi\xC3\xB3n", "Abrir\xE2\x80\xA6", "Abrir reciente", "Guardar",
                                             "Guardar como\xE2\x80\xA6", "Mostrar en el explorador",
                                             "Ajustes\xE2\x80\xA6", "Salir"});
    CHECK(find(file, MenuCommand::NewSession)->shortcut == "Ctrl+N");
    CHECK(find(file, MenuCommand::OpenSession)->shortcut == "Ctrl+O");
    CHECK(find(file, MenuCommand::SaveSession)->shortcut == "Ctrl+S");
    CHECK(find(file, MenuCommand::SaveSessionAs)->shortcut == "Ctrl+May\xC3\xBAs+S");
    CHECK(find(file, MenuCommand::Quit)->shortcut == "Alt+F4");

    const auto& view = menu(menus, "Ver").items;
    CHECK(findLabel(view, "Rack") != nullptr);
    CHECK(findLabel(view, "Cadena") != nullptr);
    CHECK(findLabel(view, "Cues") != nullptr);
    CHECK(findLabel(view, "Canales") != nullptr);
    CHECK(findLabel(view, "Mapping") != nullptr);
    CHECK(findLabel(view, "Biblioteca de plugins") != nullptr);
    CHECK(findLabel(view, "Paleta de \xC3\xB3rdenes") != nullptr);
    CHECK(findLabel(view, "Avisos de carga\xE2\x80\xA6") != nullptr);
    CHECK(find(view, MenuCommand::ShowRack)->shortcut == "1");
    CHECK(find(view, MenuCommand::OpenPalette)->shortcut == "Ctrl+K");

    const auto& audio = menu(menus, "Audio").items;
    CHECK(find(audio, MenuCommand::ShowDevice) != nullptr);
    CHECK(find(audio, MenuCommand::PanicToggle)->label == "Activar p\xC3\xA1nico");
    CHECK(find(audio, MenuCommand::EnableShowMode) != nullptr);
    CHECK(find(audio, MenuCommand::PairTablet) != nullptr);
    CHECK(find(audio, MenuCommand::RestartEngine) != nullptr);

    const auto& help = menu(menus, "Ayuda").items;
    CHECK(find(help, MenuCommand::HelpMode) != nullptr);
    CHECK(find(help, MenuCommand::SaveDiagnostics) != nullptr);
    CHECK(find(help, MenuCommand::OpenNotices) != nullptr);
    CHECK(find(help, MenuCommand::ShowVersions) != nullptr);
}

TEST_CASE("ws249b menus: SHOW dims new, open and recent with their reason and keeps save available", "[ws249b][menus]")
{
    auto state = baseState();
    state.showMode = true;
    state.recentSessions = {{"C:/a/Uno.backline", "Uno", true}};
    const auto menus = menusOf(state);
    const auto& file = menu(menus, "Archivo").items;
    for (const auto command : {MenuCommand::NewSession, MenuCommand::OpenSession})
    {
        const auto* item = find(file, command);
        REQUIRE(item != nullptr);
        CHECK_FALSE(item->enabled);
        CHECK(item->shortcut == menuShowReason()); // la explicación va en la propia entrada, no en un aviso
    }
    const auto* recent = findLabel(file, "Abrir reciente");
    REQUIRE(recent != nullptr);
    CHECK_FALSE(recent->enabled);
    CHECK(recent->shortcut == menuShowReason());
    CHECK(recent->children.empty());
    CHECK(find(file, MenuCommand::SaveSession)->enabled);
    CHECK(find(file, MenuCommand::SaveSessionAs)->enabled);
    CHECK(find(file, MenuCommand::OpenSettings)->enabled); // Ajustes vale con SHOW (sólo lectura)
    CHECK_FALSE(find(menu(menus, "Ver").items, MenuCommand::ShowPlugins)->enabled);
    CHECK(find(menu(menus, "Ver").items, MenuCommand::ShowPlugins)->shortcut == menuShowReason());
    const auto* show = find(menu(menus, "Audio").items, MenuCommand::EnableShowMode);
    CHECK(show->checked);
    CHECK_FALSE(show->enabled);
    CHECK(find(menu(menus, "Audio").items, MenuCommand::PanicToggle)->enabled); // el pánico nunca se bloquea
}

TEST_CASE("ws249b menus: recent sessions list, dim the missing one and offer to clear", "[ws249b][menus]")
{
    auto state = baseState();
    state.recentSessions = {{"C:/a/Gira otono.backline", "Gira otono", true},
                            {"C:/a/Bar La Ruta.backline", "Bar La Ruta", true},
                            {"C:/a/Boda Marta.backline", "Boda Marta", false}};
    const auto allMenus = menusOf(state);
    const auto& file = menu(allMenus, "Archivo").items;
    const auto* recent = findLabel(file, "Abrir reciente");
    REQUIRE(recent != nullptr);
    REQUIRE(recent->enabled);
    REQUIRE(recent->children.size() == 5); // tres sesiones, una raya y «Vaciar la lista»
    CHECK(recent->children[0].command == MenuCommand::OpenRecent);
    CHECK(recent->children[0].argument == "C:/a/Gira otono.backline");
    CHECK(recent->children[0].enabled);
    CHECK_FALSE(recent->children[2].enabled);
    CHECK(recent->children[2].shortcut == "no se encuentra");
    CHECK(recent->children[3].separator);
    CHECK(recent->children[4].command == MenuCommand::ClearRecent);

    state.recentSessions.clear();
    const auto emptyMenus = menusOf(state);
    const auto* none = findLabel(menu(emptyMenus, "Archivo").items, "Abrir reciente");
    REQUIRE(none != nullptr);
    REQUIRE(none->children.size() == 1);
    CHECK_FALSE(none->children[0].enabled);
}

TEST_CASE("ws249b menus: reveal needs a saved file and everything dims without a link", "[ws249b][menus]")
{
    auto state = baseState();
    state.sessionPath.clear();
    const auto unsavedMenus = menusOf(state);
    const auto* reveal = find(menu(unsavedMenus, "Archivo").items, MenuCommand::RevealSession);
    REQUIRE(reveal != nullptr);
    CHECK_FALSE(reveal->enabled);
    CHECK(reveal->shortcut == "a\xC3\xBAn sin guardar");

    const auto menus = menusOf(baseState(), false);
    for (const auto command : {MenuCommand::NewSession, MenuCommand::SaveSession, MenuCommand::OpenSettings})
        CHECK_FALSE(find(menu(menus, "Archivo").items, command)->enabled);
    CHECK(find(menu(menus, "Archivo").items, MenuCommand::Quit)->enabled); // salir siempre se puede
    CHECK_FALSE(find(menu(menus, "Audio").items, MenuCommand::PanicToggle)->enabled);
}

TEST_CASE("ws249b menus: panic, restart and notices follow the state", "[ws249b][menus]")
{
    auto state = baseState();
    state.panic.on = true;
    CHECK(find(menu(menusOf(state), "Audio").items, MenuCommand::PanicToggle)->label == "Desactivar p\xC3\xA1nico");

    MenuExtras extras;
    extras.restartBlocked = true;
    extras.restartBlockedShortReason = "motor independiente";
    const auto blockedMenus = menusOf(baseState(), true, extras);
    auto restart = find(menu(blockedMenus, "Audio").items, MenuCommand::RestartEngine);
    REQUIRE(restart != nullptr);
    CHECK_FALSE(restart->enabled);
    CHECK(restart->shortcut == "motor independiente");

    state = baseState();
    state.showMode = true;
    const auto showMenus = menusOf(state, true, extras);
    restart = find(menu(showMenus, "Audio").items, MenuCommand::RestartEngine);
    REQUIRE(restart != nullptr);
    CHECK(restart->shortcut == menuShowReason());

    extras = {};
    extras.noticesAvailable = false;
    extras.loadNotices = false;
    const auto menus = menusOf(baseState(), true, extras);
    CHECK_FALSE(find(menu(menus, "Ayuda").items, MenuCommand::OpenNotices)->enabled);
    CHECK_FALSE(find(menu(menus, "Ver").items, MenuCommand::OpenLoadNotices)->enabled);
}

TEST_CASE("ws249b menus: Alt mnemonics map to the four menus", "[ws249b][menus]")
{
    CHECK(menuIndexForMnemonic('A') == 0);
    CHECK(menuIndexForMnemonic('V') == 1);
    CHECK(menuIndexForMnemonic('D') == 2);
    CHECK(menuIndexForMnemonic('Y') == 3);
    CHECK(menuIndexForMnemonic('K') == -1);
    CHECK(menuShortcutLabel(KeyChord{letterKey('S'), true, true, false}, true) == "Cmd+May\xC3\xBAs+S");
    CHECK(menuShortcutLabel(KeyChord{}, false).empty());
}

// ---------------------------------------------------------------------------------------------------------------
// Teclas
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE("ws249b keys: Ctrl+N, Ctrl+O and Ctrl+Shift+S are reserved and resolve to the session actions",
          "[ws249b][keys]")
{
    CHECK(isReservedChord(KeyChord{letterKey('N'), true, false, false}));
    CHECK(isReservedChord(KeyChord{letterKey('O'), true, false, false}));
    CHECK(isReservedChord(KeyChord{letterKey('S'), true, true, false}));
    CHECK_FALSE(isReservedChord(KeyChord{letterKey('N'), false, false, false}));
    CHECK_FALSE(isReservedChord(KeyChord{letterKey('N'), true, true, false}));
    CHECK_FALSE(isReservedChord(KeyChord{letterKey('O'), true, false, true}));

    const auto keys = KeyMap::defaults();
    KeyContext ctx;
    auto r = keys.resolve(KeyChord{letterKey('N'), true, false, false}, ctx);
    CHECK(r.action == KeyAction::NewSession);
    CHECK(r.run());
    r = keys.resolve(KeyChord{letterKey('O'), true, false, false}, ctx);
    CHECK(r.action == KeyAction::OpenSession);
    r = keys.resolve(KeyChord{letterKey('S'), true, true, false}, ctx);
    CHECK(r.action == KeyAction::SaveSessionAs);
    CHECK(r.run());
    r = keys.resolve(KeyChord{letterKey('S'), true, false, false}, ctx);
    CHECK(r.action == KeyAction::SaveSession);
}

TEST_CASE("ws249b keys: with SHOW new and open are blocked and save-as is not", "[ws249b][keys]")
{
    const auto keys = KeyMap::defaults();
    KeyContext ctx;
    ctx.showMode = true;
    auto r = keys.resolve(KeyChord{letterKey('N'), true, false, false}, ctx);
    CHECK(r.action == KeyAction::NewSession);
    CHECK(r.blocked == KeyBlock::ShowMode);
    CHECK_FALSE(r.run());
    r = keys.resolve(KeyChord{letterKey('O'), true, false, false}, ctx);
    CHECK(r.blocked == KeyBlock::ShowMode);
    r = keys.resolve(KeyChord{letterKey('S'), true, true, false}, ctx);
    CHECK(r.run());
    ctx.showMode = false;
    ctx.connected = false;
    r = keys.resolve(KeyChord{letterKey('N'), true, false, false}, ctx);
    CHECK(r.blocked == KeyBlock::Disconnected);
}

TEST_CASE("ws249b keys: a cue that had one of the new reserved keys loses it and the warning says which",
          "[ws249b][keys]")
{
    auto keys = KeyMap::defaults();
    keys.setSnapshotKeys(
        {{SnapshotId{1}, "Intro", "ctrl+n"}, {SnapshotId{2}, "Final", "ctrl+shift+s"}, {SnapshotId{3}, "Coro", "F3"}});
    REQUIRE(keys.rejected().size() == 2);
    CHECK(keys.rejected()[0].reserved);
    CHECK(keys.hasReservedRejection());
    const auto warning = keys.warningText();
    CHECK(warning.find("ctrl+n") != std::string::npos);
    CHECK(warning.find("Intro") != std::string::npos);
    CHECK(warning.find("Final") != std::string::npos);
    CHECK(keys.chordOf(SnapshotId{3}).has_value());
    // La tecla reservada ya no dispara el cue: sigue siendo Nueva sesión.
    KeyContext ctx;
    CHECK(keys.resolve(KeyChord{letterKey('N'), true, false, false}, ctx).action == KeyAction::NewSession);

    keys.setSnapshotKeys({{SnapshotId{3}, "Coro", "F3"}});
    CHECK_FALSE(keys.hasReservedRejection());
    CHECK(keys.warningText().empty());
}

// ---------------------------------------------------------------------------------------------------------------
// SHOW y paleta
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE("ws249b show policy: new, open and revert are locked with SHOW and not without", "[ws249b][show]")
{
    for (const auto command : {RackCommand::NewSession, RackCommand::OpenSession, RackCommand::RevertSession})
    {
        CHECK(isLockedByShowMode(command));
        CHECK_FALSE(ShowModePolicy{true}.isAllowed(command));
        CHECK(ShowModePolicy{false}.isAllowed(command));
    }
}

TEST_CASE("ws249b palette: the session commands appear, and SHOW drops new, open, recent and revert",
          "[ws249b][palette]")
{
    auto state = baseState();
    state.recentSessions = {{"C:/a/Uno.backline", "Uno", true}, {"C:/a/Dos.backline", "Dos", false}};
    state.sessionRecovered = true;
    const auto keys = KeyMap::defaults();
    const auto has = [](const std::vector<PaletteCommand>& list, PaletteAction a)
    { return std::any_of(list.begin(), list.end(), [&](const PaletteCommand& c) { return c.action == a; }); };

    auto list = buildPaletteCommands(state, true, keys);
    CHECK(has(list, PaletteAction::NewSession));
    CHECK(has(list, PaletteAction::OpenSession));
    CHECK(has(list, PaletteAction::SaveSessionAs));
    CHECK(has(list, PaletteAction::RevertSession));
    const auto recent = std::count_if(list.begin(), list.end(), [](const PaletteCommand& c)
                                      { return c.action == PaletteAction::OpenRecentSession; });
    CHECK(recent == 1); // la que no se encuentra no se ofrece
    const auto it = std::find_if(list.begin(), list.end(),
                                 [](const PaletteCommand& c) { return c.action == PaletteAction::OpenRecentSession; });
    CHECK(it->path == "C:/a/Uno.backline");
    CHECK(it->title == "Abrir reciente: Uno");
    const auto newIt = std::find_if(list.begin(), list.end(),
                                    [](const PaletteCommand& c) { return c.action == PaletteAction::NewSession; });
    CHECK(newIt->hint == "Ctrl+N");

    state.sessionRecovered = false;
    CHECK_FALSE(has(buildPaletteCommands(state, true, keys), PaletteAction::RevertSession));

    state.showMode = true;
    state.sessionRecovered = true;
    list = buildPaletteCommands(state, true, keys);
    CHECK_FALSE(has(list, PaletteAction::NewSession));
    CHECK_FALSE(has(list, PaletteAction::OpenSession));
    CHECK_FALSE(has(list, PaletteAction::OpenRecentSession));
    CHECK_FALSE(has(list, PaletteAction::RevertSession));
    CHECK(has(list, PaletteAction::SaveSessionAs)); // Guardar como vale con SHOW
}

// ---------------------------------------------------------------------------------------------------------------
// Ronda 2 (corrección de la QA): fechas de los recientes, atajos en español, aviso de recuperación conservada
// ---------------------------------------------------------------------------------------------------------------

namespace
{
constexpr std::int64_t kNow = 1795514400; // 2026-11-24T10:00:00Z
}

TEST_CASE("ws249b recent dates: today, yesterday, N days ago and a short date after a week", "[ws249b][recent][date]")
{
    const DateClock utc{kNow, 0};
    CHECK(recentSessionAgeLabel("2026-11-24T08:15:00Z", utc) == "hoy");
    CHECK(recentSessionAgeLabel("2026-11-24T00:00:00Z", utc) == "hoy");
    CHECK(recentSessionAgeLabel("2026-11-23T23:59:59Z", utc) == "ayer");
    CHECK(recentSessionAgeLabel("2026-11-22T12:00:00Z", utc) == "hace 2 días");
    CHECK(recentSessionAgeLabel("2026-11-18T12:00:00Z", utc) == "hace 6 días");
    CHECK(recentSessionAgeLabel("2026-11-17T12:00:00Z", utc) == "17 nov"); // 7 días: fecha corta
    CHECK(recentSessionAgeLabel("2026-11-12T09:00:00Z", utc) == "12 nov");
    CHECK(recentSessionAgeLabel("2026-01-05T09:00:00Z", utc) == "5 ene");
    CHECK(recentSessionAgeLabel("2025-12-31T09:00:00Z", utc) == "31 dic 2025"); // otro año: con el año
}

TEST_CASE("ws249b recent dates: the day is the local one, so the day change moves today to yesterday",
          "[ws249b][recent][date]")
{
    // 23:30 UTC del 24: en España (UTC+1) ya es el 25 a las 00:30.
    const std::int64_t lateNight = 1795563000;
    const DateClock utc{lateNight, 0};
    const DateClock madrid{lateNight, 3600};
    CHECK(recentSessionAgeLabel("2026-11-24T10:00:00Z", utc) == "hoy");
    CHECK(recentSessionAgeLabel("2026-11-24T10:00:00Z", madrid) == "ayer"); // el día local ya cambió
    // Un minuto antes y después de la medianoche local.
    const DateClock beforeMidnight{1795563000 - 1800 - 1, 3600}; // 22:59:59 UTC = 23:59:59 local del 24
    CHECK(recentSessionAgeLabel("2026-11-24T10:00:00Z", beforeMidnight) == "hoy");
    const DateClock afterMidnight{1795563000 - 1800, 3600}; // 23:00:00 UTC = 00:00:00 local del 25
    CHECK(recentSessionAgeLabel("2026-11-24T10:00:00Z", afterMidnight) == "ayer");
    // Un huso hacia atrás (UTC-5): las 03:00 UTC del 24 aún son el 23 por la noche.
    const DateClock newYork{kNow - 7 * 3600, -5 * 3600}; // 03:00 UTC del 24 = 22:00 local del 23; lo usado a las 10:00
                                                         // UTC del 23 fue a las 05:00 del 23 local
    CHECK(recentSessionAgeLabel("2026-11-23T10:00:00Z", newYork) == "hoy");
}

TEST_CASE("ws249b recent dates: an empty, unreadable or future date, or no clock, paints nothing or today",
          "[ws249b][recent][date]")
{
    const DateClock utc{kNow, 0};
    CHECK(recentSessionAgeLabel("", utc).empty()); // sin fecha: no se inventa
    CHECK(recentSessionAgeLabel("ayer", utc).empty());
    CHECK(recentSessionAgeLabel("2026-13-40T99:00:00Z", utc).empty());
    CHECK(recentSessionAgeLabel("2026-11-24", utc).empty());
    CHECK(recentSessionAgeLabel("2026-11-24T10:00:00Z", DateClock{}).empty()); // reloj sin ajustar
    CHECK(recentSessionAgeLabel("2026-12-25T10:00:00Z", utc) == "hoy");        // futura (reloj desajustado)
}

TEST_CASE("ws249b recent dates: the Open recent submenu shows the age, and nothing without a date",
          "[ws249b][recent][date][menu]")
{
    RackState state = baseState();
    state.recentSessions = {{"C:/a/Uno.backline", "Uno", true, "2026-11-24T08:00:00Z"},
                            {"C:/a/Dos.backline", "Dos", true, "2026-11-23T08:00:00Z"},
                            {"C:/a/Tres.backline", "Tres", true, "2026-11-12T08:00:00Z"},
                            {"C:/a/Vieja.backline", "Vieja", true, ""},
                            {"C:/a/Falta.backline", "Falta", false, "2026-11-24T08:00:00Z"}};
    const KeyMap keys = KeyMap::defaults();
    MenuExtras extras;
    extras.clock = DateClock{kNow, 0};
    const auto menus = buildMenus(state, true, keys, extras);
    // «Abrir reciente» es la entrada con hijos.
    const MenuItem* sub = nullptr;
    for (const auto& item : menu(menus, "Archivo").items)
        if (!item.children.empty())
            sub = &item;
    REQUIRE(sub != nullptr);
    REQUIRE(sub->children.size() >= 5);
    CHECK(sub->children[0].shortcut == "hoy");
    CHECK(sub->children[1].shortcut == "ayer");
    CHECK(sub->children[2].shortcut == "12 nov");
    CHECK(sub->children[3].shortcut.empty());              // `usedAt` vacío: no se pinta nada
    CHECK(sub->children[4].shortcut == "no se encuentra"); // lo que falta manda sobre la fecha
    CHECK_FALSE(sub->children[4].enabled);

    // Sin reloj válido tampoco se pinta ninguna fecha.
    const auto noClock = buildMenus(state, true, keys, MenuExtras{});
    for (const auto& item : menu(noClock, "Archivo").items)
        if (!item.children.empty())
            CHECK(item.children[0].shortcut.empty());
}

TEST_CASE("ws249b shortcuts: the menus and the palette show the keys in Spanish", "[ws249b][keys][menu]")
{
    const KeyMap keys = KeyMap::defaults();
    CHECK(menuShortcutLabel(KeyChord{Key::Space, true, false, false}, false) == "Ctrl+Espacio");
    CHECK(menuShortcutLabel(KeyChord{Key::Space, true, false, false}, true) == "Cmd+Espacio");
    CHECK(menuShortcutLabel(KeyChord{letterKey('S'), true, true, false}, false) == "Ctrl+May\xC3\xBAs+S");
    CHECK(menuShortcutLabel(KeyChord{letterKey('S'), true, true, false}, true) == "Cmd+May\xC3\xBAs+S");
    CHECK(menuShortcutLabel(KeyChord{Key::Delete, false, false, false}, false) == "Supr");
    CHECK(menuShortcutLabel(KeyChord{Key::Enter, false, true, false}, false) == "May\xC3\xBAs+Intro");
    CHECK(menuShortcutLabel(KeyChord{Key::Escape, false, false, false}, false) == "Esc");
    CHECK(menuShortcutLabel(KeyChord{Key::Left, false, false, true}, false) == "Alt+Izquierda");
    CHECK(menuShortcutLabel(KeyChord{Key::Left, false, false, true}, true) == "Opci\xC3\xB3n+Izquierda");
    CHECK(menuShortcutLabel(KeyChord{Key::PageUp, false, false, false}, false) == "RePág");
    CHECK(menuShortcutLabel(KeyChord{Key::PageDown, false, false, false}, false) == "AvPág");
    CHECK(menuShortcutLabel(KeyChord{functionKey(5), false, true, false}, false) == "May\xC3\xBAs+F5");
    CHECK(menuShortcutLabel(KeyChord{}, false).empty());

    // El menú Audio dice «Ctrl+Espacio» y ninguna entrada de ningún menú lleva palabras en inglés.
    const auto menus = buildMenus(baseState(), true, keys, MenuExtras{});
    const auto* panic = find(menu(menus, "Audio").items, MenuCommand::PanicToggle);
    REQUIRE(panic != nullptr);
    CHECK(panic->shortcut == "Ctrl+Espacio");
    for (const auto& m : menus)
        for (const auto& item : m.items)
        {
            CHECK(item.shortcut.find("Space") == std::string::npos);
            CHECK(item.shortcut.find("Shift") == std::string::npos);
            CHECK(item.shortcut.find("Delete") == std::string::npos);
            CHECK(item.shortcut.find("Option") == std::string::npos);
        }
}

TEST_CASE("ws249b recovery kept: the notice text is plain and says what happens next", "[ws249b][recovery]")
{
    const auto text = textRecoveryKept();
    CHECK(text.find("No se pudo apartar un autoguardado de la sesi\xC3\xB3n anterior") == 0);
    CHECK(text.find("se conserva en la carpeta de datos") != std::string::npos);
    CHECK(text.find("copia recuperada") ==
          std::string::npos);                          // vale también para el autoguardado de la sesión abandonada
    CHECK(text.find("session.") == std::string::npos); // nada de códigos del motor
}

TEST_CASE("ws249b settings: paths are shown with the platform separator", "[ws249b][settings][path]")
{
    CHECK(nativePathText("C:/Users/x/Gira.backline", '\\') == "C:\\Users\\x\\Gira.backline");
    CHECK(nativePathText("C:\\Users/x\\Gira.backline", '\\') == "C:\\Users\\x\\Gira.backline");
    CHECK(nativePathText("/Users/x/Gira.backline", '/') == "/Users/x/Gira.backline");
    CHECK(nativePathText("C:\\Users\\x", '/') == "C:/Users/x");
    CHECK(nativePathText("", '\\').empty());
}
