// WS-344: selector de idioma en Ajustes (apartado «Idioma», confirmación dentro del panel, reinicio de la interfaz). El
// reinicio NO pasa por el aviso de cambios sin guardar ni por `CloseFlow` (el motor conserva la sesión): sólo se
// rechaza con el MODO SHOW activo o con un guardado, «Abrir» o «Nuevo» en curso (WS-345 b). Sin ventanas reales, sin
// lanzar la aplicación ni el motor: el reinicio se prueba por lógica (los ganchos de `UiRestart`, la orden emitida, los
// argumentos del relanzamiento). Nombres de TEST_CASE sólo ASCII.
// Hay UN solo test de idioma (la confirmación bilingüe sale igual con la interfaz en es y en en).

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/CloseFlow.h"
#include "backlinedsp/ui/EngineProcess.h"
#include "backlinedsp/ui/UiRestart.h"
#include "backlinedsp/ui/rack/LanguageLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"

#include <catch2/catch_test_macros.hpp>

#include "TestTmp.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;
namespace fs = std::filesystem;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

/// La biblioteca de textos vuelve a «es» antes y después de cada caso.
struct SpanishGuard
{
    SpanishGuard()
    {
        i18n::resetForTests();
    }
    ~SpanishGuard()
    {
        i18n::resetForTests();
    }
};

std::unique_ptr<MockEngine> makeMock()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(MockEngine::loadFile(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline",
                                 MockScenario::Demo, kReferenceLimits, engine, error));
    return engine;
}

AppShellOptions options(Density density)
{
    AppShellOptions o;
    o.density = density;
    o.animate = false;
    o.autoRefresh = false;
    return o;
}

const std::string kDocs = "C:/Users/test/Documents";

/// Shell + Ajustes sobre el motor simulado.
struct SettingsRig
{
    explicit SettingsRig(Density density = Density::Normal) : mock(makeMock()), shell(*mock, options(density))
    {
        shell.setSize(density == Density::Touch ? 1024 : 1280, density == Density::Touch ? 768 : 760);
        shell.settings().onLanguage = [this](const std::string& code) { confirmed.push_back(code); };
        shell.refresh(now);
        shell.openSettings(SettingsSection::Language);
        refresh();
    }

    void refresh()
    {
        now += 100;
        shell.refresh(now);
        shell.settings().refresh(now);
    }

    SettingsView& settings()
    {
        return shell.settings();
    }

    std::unique_ptr<MockEngine> mock;
    AppShell shell;
    std::vector<std::string> confirmed;
    juce::uint32 now = 1000;
};

/// El reinicio con el MISMO cableado que `AppRoot` (`makeUiRestartHooks` + `wireLanguageRestart`) y el guardado real de
/// `UiPrefs` en una carpeta temporal. Lo único que se sustituye es el lanzamiento (no se lanza nada) y la salida final.
struct RestartRig
{
    explicit RestartRig(const std::string& prefsName = "ws344-prefs")
        : prefsDir(prefsName), mock(makeMock()), shell(*mock, options(Density::Normal))
    {
        shell.setSize(1280, 760);
        UiRestartEnv env;
        env.uiPrefsDir = prefsDir.path();
        env.executable = prefsDir.path() / "backlinedsp-free.exe";
        env.showMode = [this] { return mock->state().showMode; };
        env.busy = [this] { return busyProbe && busyProbe(); };
        env.problem = [this](UiRestart::Failure why) { problems.push_back(why); };
        env.quit = [this] { ++quits; };
        env.launcherForTests = [this](const std::vector<std::string>& args, std::string&)
        {
            launched.push_back(args);
            return launchOk;
        };
        restart.setHooks(makeUiRestartHooks(std::move(env)));
        wireLanguageRestart(shell, restart);
        shell.refresh(0);
    }

    std::optional<std::string> savedLanguage() const
    {
        UiPrefs prefs(prefsDir.path());
        prefs.load();
        return prefs.language;
    }

    backlinedsp::testing::ScratchDir prefsDir;
    std::unique_ptr<MockEngine> mock;
    AppShell shell;
    UiRestart restart;
    std::vector<std::vector<std::string>> launched;
    std::vector<UiRestart::Failure> problems;
    bool launchOk = true;
    int quits = 0;
    std::function<bool()> busyProbe; ///< WS-345 (b): lo que en `AppRoot` es `CloseFlow::busy()` o un diálogo abierto
};
} // namespace

// ---------------------------------------------------------------------------------------------------------------
// Lógica pura
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE("ws344 logic: the options list Espanol then English, each in its own language, the active one marked",
          "[ws344][logic]")
{
    SpanishGuard guard;
    const auto options = languageOptions("es");
    REQUIRE(options.size() >= 2);
    CHECK(options[0].code == "es");
    CHECK(options[0].name == "Español");
    CHECK(options[0].active);
    CHECK(options[1].code == "en");
    CHECK(options[1].name == "English"); // «English» a secas (decisión del proyecto)
    CHECK_FALSE(options[1].active);
    CHECK(languageOptions("en")[1].active);
    for (const auto& option : options)
        CHECK(option.code != "qps-ploc"); // el pseudo-idioma de pruebas no se ofrece
}

TEST_CASE("ws344 logic: choosing another language only leaves it pending until confirmed", "[ws344][logic]")
{
    LanguageChoice choice;
    CHECK_FALSE(choice.pending().has_value());
    CHECK_FALSE(choice.choose("es", "es")); // el que ya está en uso no pide nada
    CHECK(choice.choose("es", "en"));
    REQUIRE(choice.pending().has_value());
    CHECK(*choice.pending() == "en");
    choice.cancel(); // Cancelar: todo como estaba
    CHECK_FALSE(choice.pending().has_value());
    CHECK_FALSE(choice.confirm().has_value());

    CHECK(choice.choose("es", "en"));
    CHECK_FALSE(choice.choose("es", "es")); // volver al activo descarta lo pendiente
    CHECK_FALSE(choice.pending().has_value());

    CHECK(choice.choose("es", "en"));
    const auto code = choice.confirm();
    REQUIRE(code.has_value());
    CHECK(*code == "en");
    CHECK_FALSE(choice.pending().has_value()); // confirmar vacía lo pendiente
}

TEST_CASE("ws344 logic: the confirmation is bilingual and reads the same with the interface in es or en",
          "[ws344][logic][language]")
{
    SpanishGuard guard;
    const auto inSpanish = describeLanguageConfirm("English");
    CHECK(inSpanish.text ==
          "Para cambiar a English, BacklineDSP se reinicia. / BacklineDSP restarts to switch to English.");
    CHECK(inSpanish.confirmLabel == "Confirmar / Confirm");
    CHECK(inSpanish.cancelLabel == "Cancelar / Cancel");
    REQUIRE(i18n::setLanguage("en"));
    CHECK(describeLanguageConfirm("English") == inSpanish);
}

TEST_CASE("ws344 restart: the arguments never carry --lang and the previous pid reads back", "[ws344][restart]")
{
    const auto args = uiRestartArguments(4242, "language");
    REQUIRE(args.size() == 2);
    CHECK(args[0] == "--wait-pid=4242");
    CHECK(args[1] == "--settings=language");
    for (const auto& arg : args)
        CHECK(arg.rfind("--lang", 0) != 0); // mandaría sobre el idioma recién guardado
    CHECK(waitPidFromArguments(args) == std::optional<std::int64_t>(4242));
    CHECK_FALSE(waitPidFromArguments(std::vector<std::string>{"--density=touch"}).has_value());
    CHECK_FALSE(waitPidFromArguments(std::vector<std::string>{"--wait-pid=abc"}).has_value());
    CHECK_FALSE(waitPidFromArguments(std::vector<std::string>{"--wait-pid=-5"}).has_value());
    CHECK_FALSE(waitPidFromArguments(std::vector<std::string>{"--wait-pid="}).has_value());
    CHECK(settingsSectionFromName("language") == std::optional<SettingsSection>(SettingsSection::Language));
    CHECK_FALSE(settingsSectionFromName("nada").has_value());
}

TEST_CASE("ws344 restart: waiting for a process that is gone returns at once and one that lives times out",
          "[ws344][restart]")
{
    using namespace std::chrono_literals;
    CHECK(waitForProcessExit(0, 50ms));
    CHECK(waitForProcessExit(2147480000, 50ms));                // un pid que no existe
    CHECK_FALSE(waitForProcessExit(currentProcessId(), 100ms)); // este mismo proceso sigue vivo: vence el plazo
}

// ---------------------------------------------------------------------------------------------------------------
// El reinicio: «Confirmar» no pasa por el aviso de cambios sin guardar
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws344 restart: confirming saves the language, launches the new interface and only then quits",
                 "[ws344][restart]")
{
    RestartRig rig;
    rig.shell.onLanguageChosen("en");
    CHECK(rig.savedLanguage() == std::optional<std::string>("en"));
    REQUIRE(rig.launched.size() == 1);
    CHECK(rig.launched[0] == uiRestartArguments(currentProcessId(), "language"));
    CHECK(rig.quits == 1);
    CHECK(rig.restart.restarting()); // al salir NO se pide engine.shutdown
    CHECK(rig.problems.empty());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws344 restart: unsaved changes do not stop it and no panel is shown (the engine keeps the session)",
                 "[ws344][restart]")
{
    RestartRig rig;
    rig.mock->setSessionInfo(true, "C:/Users/test/Documents/BacklineDSP/Gira.backline", false);
    rig.shell.refresh(10);
    rig.shell.onLanguageChosen("en");
    CHECK_FALSE(rig.shell.closePanelVisible()); // ni «¿Guardar antes de salir?» ni «Salir sin guardar»
    CHECK(rig.launched.size() == 1);
    CHECK(rig.quits == 1);
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws344 restart: if the new interface cannot be launched the language is restored and the app stays open",
    "[ws344][restart]")
{
    RestartRig rig;
    {
        UiPrefs prefs(rig.prefsDir.path());
        prefs.language = "es";
        REQUIRE(prefs.save());
    }
    rig.launchOk = false;
    rig.shell.onLanguageChosen("en");
    CHECK(rig.quits == 0);
    CHECK(rig.savedLanguage() == std::optional<std::string>("es")); // vuelve a como estaba
    CHECK(rig.problems == std::vector<UiRestart::Failure>{UiRestart::Failure::Launch});
    CHECK_FALSE(rig.restart.restarting());
    CHECK_FALSE(rig.shell.closePanelVisible()); // ningún panel atascado

    rig.launchOk = true; // y se puede volver a intentar
    rig.shell.onLanguageChosen("en");
    CHECK(rig.quits == 1);
    CHECK(rig.savedLanguage() == std::optional<std::string>("en"));
}

TEST_CASE_METHOD(JuceFixture, "ws344 restart: with no preference saved before, a failed launch leaves none",
                 "[ws344][restart]")
{
    RestartRig rig;
    rig.launchOk = false;
    rig.shell.onLanguageChosen("en");
    CHECK_FALSE(rig.savedLanguage().has_value());
}

TEST_CASE_METHOD(JuceFixture, "ws344 restart: if the language cannot be saved nothing is launched", "[ws344][restart]")
{
    RestartRig rig("ws344-prefs-ro");
    // La «carpeta» de preferencias es un archivo: no se puede escribir dentro.
    const auto blocked = rig.prefsDir.path() / "no-es-carpeta";
    std::ofstream(blocked) << "x";
    UiRestartEnv env;
    env.uiPrefsDir = blocked;
    env.problem = [&](UiRestart::Failure why) { rig.problems.push_back(why); };
    env.quit = [&] { ++rig.quits; };
    env.launcherForTests = [&](const std::vector<std::string>& args, std::string&)
    {
        rig.launched.push_back(args);
        return true;
    };
    rig.restart.setHooks(makeUiRestartHooks(std::move(env)));
    rig.shell.onLanguageChosen("en");
    CHECK(rig.launched.empty());
    CHECK(rig.quits == 0);
    CHECK(rig.problems == std::vector<UiRestart::Failure>{UiRestart::Failure::Save});
}

TEST_CASE_METHOD(JuceFixture,
                 "ws344 restart: SHOW mode turned on after choosing blocks the restart at the moment of the click",
                 "[ws344][restart][show]")
{
    RestartRig rig;
    REQUIRE(rig.mock->setShowMode(true) == CommandResult::Ok);
    rig.shell.refresh(10);
    rig.shell.onLanguageChosen("en"); // una confirmación que ya estaba pendiente cuando se activó el SHOW
    CHECK(rig.launched.empty());
    CHECK(rig.quits == 0);
    CHECK_FALSE(rig.savedLanguage().has_value());
    CHECK(rig.problems == std::vector<UiRestart::Failure>{UiRestart::Failure::Show});
}

TEST_CASE_METHOD(JuceFixture,
                 "ws344 restart: a session dialog or a save in progress blocks the restart with its own notice",
                 "[ws344][restart][busy]")
{
    SpanishGuard guard;
    RestartRig rig;
    // El mismo `CloseFlow` que usa `AppRoot` con un diálogo de «Guardar como…» abierto (diferido): está ocupado.
    int quitsOfFlow = 0;
    CloseFlow flow(*rig.mock, rig.shell, [&](bool) { ++quitsOfFlow; }, kDocs);
    std::function<void(const std::string&)> answer;
    CloseFlow::Dialogs dialogs;
    dialogs.chooseSave = [&](const std::string&, std::function<void(const std::string&)> chosen)
    { answer = std::move(chosen); };
    flow.setDialogs(std::move(dialogs));
    rig.busyProbe = [&] { return flow.busy(); };
    rig.mock->setSessionInfo(false, "C:/Users/test/Documents/BacklineDSP/Gira.backline", false);
    rig.shell.refresh(10);
    flow.request({SessionRequestKind::SaveAs, {}});
    REQUIRE(flow.busy());

    rig.shell.onLanguageChosen("en");
    CHECK(rig.launched.empty());
    CHECK(rig.quits == 0);
    CHECK_FALSE(rig.savedLanguage().has_value()); // el idioma no se toca
    CHECK(rig.problems == std::vector<UiRestart::Failure>{UiRestart::Failure::Busy});
    CHECK_FALSE(rig.restart.restarting());

    // El diálogo se cancela: el flujo queda libre y una nueva confirmación sí reinicia.
    REQUIRE(answer);
    answer("");
    REQUIRE_FALSE(flow.busy());
    rig.shell.onLanguageChosen("en");
    CHECK(rig.quits == 1);
    CHECK(rig.savedLanguage() == std::optional<std::string>("en"));
    CHECK(rig.problems.size() == 1); // el rechazo anterior fue el único aviso

    // El aviso de `AppRoot` es de este motivo y no el del MODO SHOW.
    CHECK(i18n::tr("app.shell.language.blockedBusy") == "No se puede cambiar de idioma mientras se guarda, se abre o "
                                                        "se crea una sesión. Inténtalo de nuevo al terminar.");
    CHECK(i18n::tr("app.shell.language.blockedBusy") != i18n::tr("app.shell.language.blockedShow"));
}

TEST_CASE_METHOD(JuceFixture,
                 "ws344 restart: a save or an Open already sent and not answered blocks the restart until it answers",
                 "[ws344][restart][busy]")
{
    SpanishGuard guard;
    RestartRig rig;
    CloseFlow flow(*rig.mock, rig.shell, [](bool) {}, kDocs);
    rig.busyProbe = [&] { return flow.blocksRestart(); }; // el mismo predicado que `AppRoot`
    rig.mock->setSessionInfo(false, "C:/Users/test/Documents/BacklineDSP/Gira.backline", false);
    rig.mock->setExistingSessionFiles({"C:/x/Otra.backline"});
    rig.shell.refresh(10);
    const auto answer = [&](const char* type)
    {
        CommandOutcome o;
        o.type = type;
        o.result = CommandResult::Ok;
        flow.handleOutcome(o);
    };

    // Un guardado en sitio enviado y sin respuesta (sin diálogo, sin panel): `busy()` no lo ve, `commandInFlight()` sí.
    flow.save();
    REQUIRE(rig.mock->saveCount() == 1);
    CHECK_FALSE(flow.busy());
    CHECK(flow.commandInFlight());
    rig.shell.onLanguageChosen("en");
    CHECK(rig.problems == std::vector<UiRestart::Failure>{UiRestart::Failure::Busy});
    CHECK(rig.quits == 0);
    CHECK_FALSE(rig.savedLanguage().has_value());
    answer("session.save"); // llega la respuesta: ya no hay nada en curso
    CHECK_FALSE(flow.commandInFlight());

    // Un Abrir con ruta enviado y sin respuesta.
    flow.request({SessionRequestKind::OpenPath, "C:/x/Otra.backline"});
    CHECK(flow.commandInFlight());
    rig.shell.onLanguageChosen("en");
    CHECK(rig.problems.size() == 2);
    CHECK(rig.problems.back() == UiRestart::Failure::Busy);
    CHECK(rig.quits == 0);
    // Pasado el tope (una respuesta perdida no bloquea el idioma para siempre) el reinicio vuelve a ser posible.
    flow.setInFlightLimit(std::chrono::milliseconds(0));
    CHECK_FALSE(flow.commandInFlight());
    flow.setInFlightLimit(std::chrono::seconds(30));
    CHECK(flow.commandInFlight());
    answer("session.load");
    CHECK_FALSE(flow.commandInFlight());
    rig.shell.onLanguageChosen("en");
    CHECK(rig.quits == 1);
    CHECK(rig.savedLanguage() == std::optional<std::string>("en"));
    CHECK(rig.problems.size() == 2);
}

TEST_CASE("ws344 restart: the executable path with n-tilde or non-ANSI letters resolves in UTF-8 and never throws",
          "[ws344][restart]")
{
    backlinedsp::testing::ScratchDir tmp("ws344-rutas");
    for (const auto& name :
         {fs::path(u8"carpeta \u00f1 Jos\u00e9"), fs::path(u8"\u043a\u0430\u0442\u0430\u043b\u043e\u0433")})
    {
        const auto dir = tmp.path() / name;
        fs::create_directories(dir);
        const auto exe = dir / u8"backlinedsp-free.exe";
        const auto utf8Dir = name.u8string();
        const std::string needle(reinterpret_cast<const char*>(utf8Dir.data()), utf8Dir.size());

        std::string error;
        juce::File missing;
        CHECK_FALSE(resolveInterfaceExecutable(exe, missing, error)); // todavía no existe
        CHECK(error.find(needle) != std::string::npos);               // el error nombra la ruta exacta
        CHECK_NOTHROW(launchInterface(exe, {"--wait-pid=1"}, error)); // y no lanza ni arranca nada

        std::ofstream(exe, std::ios::binary) << "no es un ejecutable";
        juce::File found;
        error.clear();
        CHECK(resolveInterfaceExecutable(exe, found, error));
        CHECK(found.existsAsFile());
        CHECK(found.getFileName() == "backlinedsp-free.exe");
        CHECK(found.getFullPathName().toStdString().find(needle) != std::string::npos);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// El apartado en Ajustes
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws344 widget: Language sits under Appearance and offers Espanol and English",
                 "[ws344][widget]")
{
    SpanishGuard guard;
    SettingsRig rig;
    auto& settings = rig.settings();
    auto* appearance = settings.sectionButton(SettingsSection::Appearance);
    auto* language = settings.sectionButton(SettingsSection::Language);
    auto* plugins = settings.sectionButton(SettingsSection::Plugins);
    REQUIRE(appearance != nullptr);
    REQUIRE(language != nullptr);
    REQUIRE(plugins != nullptr);
    CHECK(language->text() == "Idioma");
    CHECK(appearance->getY() < language->getY()); // debajo de «Apariencia»
    CHECK(language->getY() < plugins->getY());
    CHECK(settings.section() == SettingsSection::Language);

    auto* es = settings.languageButton("es");
    auto* en = settings.languageButton("en");
    REQUIRE(es != nullptr);
    REQUIRE(en != nullptr);
    CHECK(es->text() == "Español");
    CHECK(en->text() == "English");
    CHECK(es->isSelected()); // el activo, resaltado
    CHECK_FALSE(en->isSelected());
    CHECK(settings.languageConfirmButton() == nullptr); // sin elegir nada no hay confirmación
    CHECK(rig.confirmed.empty());
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws344 widget: choosing English shows the confirmation inside the panel and Cancel leaves it as it was",
    "[ws344][widget]")
{
    SpanishGuard guard;
    SettingsRig rig;
    auto& settings = rig.settings();
    settings.languageButton("en")->onClick();
    rig.refresh();
    REQUIRE(settings.pendingLanguage().has_value());
    CHECK(*settings.pendingLanguage() == "en");
    REQUIRE(settings.languageConfirmButton() != nullptr);
    REQUIRE(settings.languageCancelButton() != nullptr);
    CHECK(settings.languageConfirmButton()->text() == "Confirmar / Confirm");
    CHECK(settings.languageCancelButton()->text() == "Cancelar / Cancel");
    CHECK(rig.confirmed.empty()); // elegir no cambia nada
    bool found = false;
    for (const auto& text : settings.contentTexts())
        found = found ||
                text == "Para cambiar a English, BacklineDSP se reinicia. / BacklineDSP restarts to switch to English.";
    CHECK(found); // la frase está en el contenido del panel, no en una ventana flotante
    CHECK(settings.languageButton("en")->isSelected()); // resaltado el idioma ELEGIDO mientras sale la confirmación
    CHECK_FALSE(settings.languageButton("es")->isSelected());

    settings.languageCancelButton()->onClick();
    rig.refresh();
    CHECK_FALSE(settings.pendingLanguage().has_value());
    CHECK(settings.languageConfirmButton() == nullptr);
    CHECK(rig.confirmed.empty());
    CHECK(settings.languageButton("es")->isSelected()); // Cancelar devuelve el resaltado al idioma actual
    CHECK_FALSE(settings.languageButton("en")->isSelected());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws344 widget: Confirm reports the language once and leaving the section drops a pending choice",
                 "[ws344][widget]")
{
    SpanishGuard guard;
    SettingsRig rig;
    auto& settings = rig.settings();
    settings.languageButton("en")->onClick();
    rig.refresh();
    settings.setSection(SettingsSection::Appearance); // la confirmación no sobrevive a un cambio de sección
    CHECK_FALSE(settings.pendingLanguage().has_value());
    settings.setSection(SettingsSection::Language);
    rig.refresh();
    CHECK(settings.languageConfirmButton() == nullptr);

    settings.languageButton("en")->onClick();
    rig.refresh();
    REQUIRE(settings.languageConfirmButton() != nullptr);
    settings.languageConfirmButton()->onClick();
    REQUIRE(rig.confirmed.size() == 1);
    CHECK(rig.confirmed[0] == "en");
    CHECK_FALSE(settings.pendingLanguage().has_value()); // no se repite
    rig.refresh();
    CHECK(settings.languageConfirmButton() == nullptr);
}

TEST_CASE_METHOD(JuceFixture, "ws344 widget: with SHOW mode on the row is dimmed and nothing can be chosen",
                 "[ws344][widget][show]")
{
    SpanishGuard guard;
    SettingsRig rig;
    REQUIRE(rig.mock->setShowMode(true) == CommandResult::Ok);
    rig.refresh();
    auto& settings = rig.settings();
    REQUIRE(settings.languageButton("en") != nullptr);
    CHECK_FALSE(settings.editable());
    CHECK_FALSE(settings.languageButton("en")->isEnabled());
    CHECK_FALSE(settings.languageButton("es")->isEnabled());
    CHECK(settings.languageButton("es")->isSelected()); // el activo sigue legible
    CHECK_FALSE(settingsLockText(true).empty());        // el motivo, como en el resto de Ajustes
    settings.languageButton("en")->onClick();
    rig.refresh();
    CHECK_FALSE(settings.pendingLanguage().has_value());
}

TEST_CASE_METHOD(JuceFixture, "ws344 widget: SHOW mode turned on while the confirmation is pending disables Confirm",
                 "[ws344][widget][show]")
{
    SpanishGuard guard;
    SettingsRig rig;
    auto& settings = rig.settings();
    settings.languageButton("en")->onClick();
    rig.refresh();
    REQUIRE(settings.languageConfirmButton() != nullptr);
    REQUIRE(rig.mock->setShowMode(true) == CommandResult::Ok);
    rig.refresh();
    REQUIRE(settings.languageConfirmButton() != nullptr);
    CHECK_FALSE(settings.languageConfirmButton()->isEnabled());
    settings.languageConfirmButton()->onClick();
    CHECK(rig.confirmed.empty()); // no se llama a onLanguage
}

TEST_CASE_METHOD(JuceFixture, "ws344 widget: every button of the section is a touch target in Normal and Tactil",
                 "[ws344][widget][touch]")
{
    SpanishGuard guard;
    for (const auto density : {Density::Normal, Density::Touch})
    {
        SettingsRig rig(density);
        rig.settings().languageButton("en")->onClick();
        rig.refresh();
        const int minimum = density == Density::Touch ? 56 : 44;
        for (auto* button : {rig.settings().languageButton("es"), rig.settings().languageButton("en"),
                             rig.settings().languageConfirmButton(), rig.settings().languageCancelButton()})
        {
            REQUIRE(button != nullptr);
            CHECK(button->getHeight() >= minimum);
            CHECK(button->getWidth() >= minimum);
        }
    }
}
