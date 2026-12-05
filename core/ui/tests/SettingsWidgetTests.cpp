// WS-061: la pantalla Ajustes dentro de AppShell, sobre el motor simulado (MockEngine). Sin ventanas reales, sin
// dispositivos MIDI ni de audio, sin portapapeles del usuario ni entrada simulada: las pulsaciones llaman a los mismos
// manejadores que un toque. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/AppRoot.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <random>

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

struct Rig
{
    std::unique_ptr<MockEngine> mock = makeMock();
    AppShell shell;
    std::vector<std::string> copied;
    int noticesOpened = 0;
    std::vector<Appearance> chosen;
    juce::uint32 now = 1000;

    explicit Rig(Density density = Density::Normal, int w = 1280, int h = 760) : shell(*mock, options(density))
    {
        shell.setSize(w, h);
        shell.settings().onCopy = [this](const std::string& text) { copied.push_back(text); };
        shell.onOpenNotices = [this] { ++noticesOpened; };
        shell.onAppearanceChanged = [this](Appearance a) { chosen.push_back(a); };
        shell.refresh(now);
    }

    void tick()
    {
        now += 100;
        shell.refresh(now);
    }
};

constexpr SettingsSection kAllSections[] = {SettingsSection::Midi, SettingsSection::Tablet, SettingsSection::Appearance,
                                            SettingsSection::Plugins, SettingsSection::Data};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws061 widgets: the bottom bar and the palette open Settings, Esc closes it",
                 "[ws061][widgets]")
{
    Rig rig;
    CHECK_FALSE(rig.shell.settingsVisible());
    rig.shell.rack().modeBar().settingsButton().onClick();
    REQUIRE(rig.shell.settingsVisible());
    // WS-050 (b): Ajustes cubre el resto de la ventana y deja a la vista la barra superior (botón de pánico). WS-114
    // (b): y la franja de modos, que queda a la vista con el icono de Ajustes resaltado.
    // WS-249 (b): la barra de menús (si se ve) queda encima de todo y también a la vista.
    CHECK(rig.shell.settings().getBounds() ==
          rig.shell.getLocalBounds().withTrimmedTop(rig.shell.rack().getY() + rig.shell.rack().modeBar().getBottom()));
    CHECK(rig.shell.rack().modeBar().settingsButton().isToggled());
    for (const auto section : kAllSections)
        CHECK(rig.shell.settings().sectionButton(section) != nullptr);
    CHECK(rig.shell.settings().section() == SettingsSection::Midi);
    CHECK_FALSE(rig.shell.pairingVisible()); // el panel de tablets ya no se abre directo desde la barra

    CHECK(rig.shell.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK_FALSE(rig.shell.settingsVisible());

    rig.shell.openPalette();
    rig.shell.palette().setQuery("ajustes");
    REQUIRE(rig.shell.palette().results().size() == 1);
    CHECK(rig.shell.palette().results()[0].action == PaletteAction::OpenSettings);
    CHECK(rig.shell.palette().runSelected());
    CHECK(rig.shell.settingsVisible());
    CHECK_FALSE(rig.shell.paletteVisible());

    rig.shell.settings().closeButton().onClick();
    CHECK_FALSE(rig.shell.settingsVisible());
    CHECK(rig.shell.rack().runAction("view:settings") == "ok"); // la acción de capturas hace lo mismo
    CHECK(rig.shell.settingsVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws061 widgets: every button of every section meets the touch target of its density",
                 "[ws061][widgets][touch]")
{
    struct Case
    {
        Density density;
        int w, h;
    };
    for (const auto& c :
         {Case{Density::Normal, 1280, 760}, Case{Density::Touch, 1024, 768}, Case{Density::Touch, 820, 600}})
    {
        Rig rig(c.density, c.w, c.h);
        rig.mock->learnSnapshot(rig.mock->state().snapshots[0].id); // un aprendizaje armado no cambia los botones
        rig.shell.openSettings();
        const int minimum = minTouchTarget(c.density);
        for (const auto section : kAllSections)
        {
            rig.shell.settings().setSection(section);
            rig.shell.refresh(rig.now);
            const auto buttons = rig.shell.settings().allButtons();
            REQUIRE(buttons.size() >= 5);
            for (auto* b : buttons)
            {
                INFO("seccion " << static_cast<int>(section) << " boton " << b->text().toStdString());
                CHECK(b->getHeight() >= minimum);
                CHECK(b->getWidth() >= minimum);
            }
            CHECK(rig.shell.settings().contentHeight() > 0);
        }
        // Táctil usa pestañas arriba (nunca una columna lateral de 220 px); Normal ancho usa la columna.
        CHECK(rig.shell.settings().sidebarLayout() == (c.density != Density::Touch));
    }
}

// WS-114 (d): "Aprender" y "Quitar" del Program Change por snapshot pasaron al modo Mapping (Ws114dWidgetTests, mismos
// casos: aprender, cancelar, quitar y SHOW). Ajustes > MIDI conserva sólo el dispositivo y el enlace a Mapping.
TEST_CASE_METHOD(JuceFixture, "ws061 widgets: the MIDI section keeps only the device and links to Mapping",
                 "[ws061][widgets][midi]")
{
    Rig rig;
    rig.shell.openSettings(SettingsSection::Midi);
    auto& settings = rig.shell.settings();
    REQUIRE(settings.openMappingButton() != nullptr);
    CHECK(settings.openMappingButton()->isEnabled());
    // Ya no hay filas de Program Change ni de pánico en Ajustes: los botones de las filas no existen.
    for (auto* b : settings.allButtons())
    {
        INFO(b->text().toStdString());
        CHECK(b->text() != "Aprender");
        CHECK(b->text() != "Quitar");
    }
    CHECK(settings.noDeviceButton() != nullptr);
    CHECK(settings.refreshDevicesButton() != nullptr);

    // El enlace cierra Ajustes y abre el modo Mapping; el disparador de la sesión sigue ahí.
    settings.openMappingButton()->onClick();
    CHECK_FALSE(rig.shell.settingsVisible());
    CHECK(rig.shell.rack().mappingVisible());
    CHECK(rig.shell.rack().currentMode() == Mode::Mapping);
    CHECK(rig.mock->state().snapshots[0].trigger.has_value());
}

TEST_CASE_METHOD(JuceFixture, "ws061 widgets: choosing a device opens the input and the indicator follows",
                 "[ws061][widgets][midi]")
{
    Rig rig;
    rig.shell.openSettings(SettingsSection::Midi);
    auto& settings = rig.shell.settings();
    CHECK(settings.midiView().indicator == MidiIndicator::Idle);
    REQUIRE(settings.deviceButton(1) != nullptr);
    settings.deviceButton(1)->onClick();
    rig.tick();
    CHECK(rig.mock->state().control.midiDevice == rig.mock->midiDevices()[1].id);
    CHECK(settings.midiView().indicator == MidiIndicator::Ok);
    CHECK(settings.midiView().devices[1].active);
    CHECK(settings.deviceButton(1)->isSelected());
    CHECK(settings.midiView().status == "Conectado: " + rig.mock->midiDevices()[1].name);

    settings.noDeviceButton()->onClick();
    rig.tick();
    CHECK(rig.mock->state().control.midiDevice.empty());
    CHECK(settings.midiView().indicator == MidiIndicator::Idle);
    REQUIRE(settings.refreshDevicesButton() != nullptr);
    CHECK(settings.refreshDevicesButton()->isEnabled());
}

TEST_CASE_METHOD(JuceFixture, "ws061 widgets: density and theme change at once and are reported to be saved",
                 "[ws061][widgets][appearance]")
{
    Rig rig;
    rig.shell.openSettings(SettingsSection::Appearance);
    auto& settings = rig.shell.settings();
    REQUIRE(settings.densityButton(Density::Normal) != nullptr);
    CHECK(settings.densityButton(Density::Normal)->isSelected());
    CHECK(settings.themeButton(ThemeMode::Dark)->isSelected());

    settings.densityButton(Density::Touch)->onClick();
    CHECK(rig.shell.appearance().density == Density::Touch);
    CHECK(rig.shell.rack().density() == Density::Touch); // el Rack ya cambió, sin reiniciar
    CHECK(rig.shell.settings().density() == Density::Touch);
    REQUIRE(rig.chosen.size() == 1);
    CHECK(rig.chosen.back() == Appearance{Density::Touch, ThemeMode::Dark});
    rig.tick(); // la pantalla se reconstruye con las medidas nuevas
    CHECK(settings.densityButton(Density::Touch)->isSelected());
    CHECK(settings.densityButton(Density::Touch)->getHeight() >= 56);

    settings.themeButton(ThemeMode::Light)->onClick();
    CHECK(rig.shell.appearance().theme == ThemeMode::Light);
    CHECK(rig.shell.rack().themeMode() == ThemeMode::Light);
    REQUIRE(rig.chosen.size() == 2);
    CHECK(rig.chosen.back() == Appearance{Density::Touch, ThemeMode::Light}); // conserva la densidad ya elegida
    rig.tick();
    CHECK(settings.themeButton(ThemeMode::Light)->isSelected());
    CHECK_FALSE(settings.themeButton(ThemeMode::Dark)->isSelected());

    // Volver atrás también se aplica y se guarda.
    settings.densityButton(Density::Normal)->onClick();
    CHECK(rig.shell.rack().density() == Density::Normal);
    CHECK(rig.chosen.back() == Appearance{Density::Normal, ThemeMode::Light});
}

TEST_CASE_METHOD(JuceFixture, "ws061 widgets: SHOW leaves Settings read only except the device search",
                 "[ws061][widgets][show]")
{
    Rig rig;
    REQUIRE(rig.mock->setShowMode(true) == CommandResult::Ok);
    rig.tick();
    rig.shell.openSettings(SettingsSection::Midi);
    auto& settings = rig.shell.settings();
    CHECK_FALSE(settings.editable());

    // Los botones están atenuados y, aunque se les llame, no cambian nada.
    REQUIRE(settings.deviceButton(0) != nullptr);
    CHECK_FALSE(settings.deviceButton(0)->isEnabled());
    settings.deviceButton(0)->onClick();
    rig.tick();
    CHECK(rig.mock->state().control.midiDevice.empty());
    CHECK_FALSE(rig.mock->state().control.learnArmed);
    CHECK(rig.mock->state().snapshots[0].trigger.has_value()); // el disparador de sn1 sigue ahí
    CHECK(settings.refreshDevicesButton()->isEnabled());
    CHECK(settings.midiView().indicator == MidiIndicator::Idle); // el indicador sigue vivo

    settings.setSection(SettingsSection::Appearance);
    rig.tick();
    CHECK_FALSE(settings.densityButton(Density::Touch)->isEnabled());
    settings.densityButton(Density::Touch)->onClick();
    settings.themeButton(ThemeMode::Light)->onClick();
    CHECK(rig.shell.appearance() == Appearance{Density::Normal, ThemeMode::Dark});
    CHECK(rig.chosen.empty());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws061 widgets: Data copies paths through the injected clipboard and never opens notices alone",
                 "[ws061][widgets][data]")
{
    Rig rig;
    SettingsInfo info;
    info.dataDir = "C:/Users/tecnico/AppData/Local/BacklineDSP";
    info.appVersion = "0.1.0";
    info.engineVersion = "0.1.0";
    rig.shell.setSettingsInfo(info); // sin avisos de terceros a mano
    rig.shell.openSettings(SettingsSection::Data);
    auto& settings = rig.shell.settings();
    REQUIRE(settings.copyDataButton() != nullptr);
    settings.copyDataButton()->onClick();
    REQUIRE(rig.copied.size() == 1);
    // WS-249 (b), N7: la ruta se muestra y se copia con el separador del sistema, no con el «/» del motor.
    CHECK(rig.copied[0] == nativePathText(info.dataDir, static_cast<char>(juce::File::getSeparatorChar())));
    CHECK_FALSE(settings.copySessionButton()->isEnabled()); // la sesión de ejemplo no tiene ruta: nada que copiar

    REQUIRE(settings.noticesButton() != nullptr);
    CHECK_FALSE(settings.noticesButton()->isEnabled()); // no se encontró el archivo
    CHECK(rig.noticesOpened == 0);

    info.noticesPath = "C:/Program Files/BacklineDSP/THIRD_PARTY_NOTICES.md";
    rig.shell.setSettingsInfo(info);
    rig.tick();
    CHECK(rig.noticesOpened == 0); // abrir la sección y recibir la ruta no abre nada
    REQUIRE(settings.noticesButton()->isEnabled());
    settings.noticesButton()->onClick();
    CHECK(rig.noticesOpened == 1); // sólo con el clic
}

TEST_CASE_METHOD(JuceFixture, "ws061 widgets: the Tablet section opens the pairing panel on top and Settings stays",
                 "[ws061][widgets][tablet]")
{
    Rig rig;
    NetworkInfo net;
    net.lan = true;
    net.port = 9470;
    net.addresses = {"192.168.1.20"};
    rig.mock->setNetwork(net);
    rig.shell.openSettings(SettingsSection::Tablet);
    rig.tick();
    auto& settings = rig.shell.settings();
    REQUIRE(settings.pairingButton() != nullptr);
    CHECK(settings.pairingButton()->isEnabled());
    CHECK_FALSE(rig.shell.pairingVisible());

    settings.pairingButton()->onClick();
    CHECK(rig.shell.pairingVisible());
    CHECK(rig.shell.settingsVisible());
    rig.shell.pairing().closeButton().onClick();
    CHECK_FALSE(rig.shell.pairingVisible());
    CHECK(rig.shell.settingsVisible()); // vuelve a Ajustes, donde estaba
}

TEST_CASE_METHOD(JuceFixture, "ws061 widgets: without engine state there is nothing to open", "[ws061][widgets]")
{
    auto mock = makeMock();
    AppShell shell(*mock, options(Density::Normal));
    shell.setSize(1280, 760);
    ShellInputs inputs{ConnectionStatus::Reconnecting, false, {}};
    shell.setInputsProvider([&] { return inputs; });
    shell.refresh(0);
    shell.openSettings();
    CHECK_FALSE(shell.settingsVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws061 widgets: the chosen appearance survives a restart and the command line still wins",
                 "[ws061][widgets][appearance][prefs]")
{
    const auto dir =
        std::filesystem::temp_directory_path() / ("ws061-restart-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(dir);

    {
        // Primer arranque: el usuario elige Táctil + Claro en Ajustes; la app lo guarda como hace AppRoot.
        Rig rig;
        rig.shell.onAppearanceChanged = [&](Appearance chosen)
        {
            UiPrefs saved(dir);
            saved.load();
            saved.density = chosen.density;
            saved.theme = chosen.theme;
            REQUIRE(saved.save());
        };
        rig.shell.openSettings(SettingsSection::Appearance);
        rig.shell.settings().densityButton(Density::Touch)->onClick();
        rig.shell.settings().themeButton(ThemeMode::Light)->onClick();
    }

    // Segundo arranque, sin opciones: vale lo guardado y la shell nace ya con ese aspecto.
    UiPrefs prefs(dir);
    REQUIRE(prefs.load());
    const auto resolved = resolveAppearance({}, prefs);
    CHECK(resolved == Appearance{Density::Touch, ThemeMode::Light});
    {
        auto mock = makeMock();
        auto o = options(resolved.density);
        o.theme = resolved.theme;
        AppShell shell(*mock, o);
        shell.setSize(1024, 768);
        CHECK(shell.appearance() == resolved);
        CHECK(shell.rack().density() == Density::Touch);
        CHECK(shell.rack().themeMode() == ThemeMode::Light);
    }

    // Con --density= en la línea de comandos manda la línea de comandos; el tema sigue siendo el guardado.
    const auto cli = appRootOptionsFromCommandLine("--density=compact", "BacklineDSP Free", "0.1.0");
    CHECK(cli.densityFromCommandLine);
    CHECK_FALSE(cli.themeFromCommandLine);
    AppearanceRequest request;
    if (cli.densityFromCommandLine)
        request.density = cli.density;
    if (cli.themeFromCommandLine)
        request.theme = cli.theme;
    CHECK(resolveAppearance(request, prefs) == Appearance{Density::Compact, ThemeMode::Light});

    const auto none = appRootOptionsFromCommandLine("--session=x.wstage", "BacklineDSP Free", "0.1.0");
    CHECK_FALSE(none.densityFromCommandLine);
    CHECK_FALSE(none.themeFromCommandLine);
    const auto both = appRootOptionsFromCommandLine("--theme=dark --density=touch", "BacklineDSP Free", "0.1.0");
    CHECK(both.themeFromCommandLine); // `--theme=dark` también cuenta como pedido explícito
    CHECK(both.theme == ThemeMode::Dark);
    CHECK(both.density == Density::Touch);

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("ws061 widgets: THIRD_PARTY_NOTICES.md is found next to the app, in Resources or in a parent folder",
          "[ws061][data]")
{
    namespace fs = std::filesystem;
    const auto root = fs::temp_directory_path() / ("ws061-notices-" + std::to_string(std::random_device{}()));
    const auto app = root / "build" / "app" / "Release";
    fs::create_directories(app);
    CHECK(findThirdPartyNotices(app).empty()); // no hay ninguno

    const auto parent = root / "THIRD_PARTY_NOTICES.md";
    std::ofstream(parent) << "# Avisos";
    CHECK(fs::equivalent(findThirdPartyNotices(app), parent)); // carpeta madre (compilación de desarrollo)

    const auto beside = app / "THIRD_PARTY_NOTICES.md";
    std::ofstream(beside) << "# Avisos";
    CHECK(fs::equivalent(findThirdPartyNotices(app), beside)); // junto al ejecutable gana

    std::error_code ec;
    fs::remove_all(root, ec);
}
