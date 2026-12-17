// WS-269 (d2e): la Free no tiene la sección Ajustes › Licencia: Ajustes sigue con sus cinco secciones de siempre, sin
// botón ni vista aportados, en Normal y Táctil. Sin ventanas de escritorio, sobre la fuente simulada. Nombres de
// TEST_CASE sólo ASCII.

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws269e free has the five settings sections and no license section",
                 "[ws269e][free][settings]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        std::unique_ptr<MockEngine> engine;
        std::string error;
        REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine,
                                     error));
        AppShellOptions options;
        options.density = density;
        options.animate = false;
        options.autoRefresh = false;
        AppShell shell(*engine, options); // la Free no registra ninguna extensión
        shell.setSize(1366, 900);
        shell.setTextFocusProbe([] { return false; });
        shell.setVisible(true);
        shell.refresh(1000);
        shell.openSettings(SettingsSection::Data);
        shell.refresh(1100);
        auto& settings = shell.settings();
        REQUIRE(shell.settingsVisible());
        for (const auto section : {SettingsSection::Midi, SettingsSection::Tablet, SettingsSection::Appearance,
                                   SettingsSection::Plugins, SettingsSection::Data})
            CHECK(settings.sectionButton(section) != nullptr);
        CHECK(settings.extensionSectionButton("test.license") == nullptr);
        CHECK(settings.extensionSection().empty());
        CHECK(settings.extensionView() == nullptr);
        // Un id aportado que no existe abre Ajustes como siempre.
        shell.closeSettings();
        shell.openSettings(std::string_view("test.license"));
        CHECK(shell.settingsVisible());
        CHECK(settings.extensionSection().empty());
        // Ningún botón de sección se llama «Licencia» (los de «Datos y sesión» hablan de las licencias de terceros).
        for (auto* button : settings.allButtons())
            CHECK(button->text() != juce::String::fromUTF8("Licencia"));
    }
}
