// WS-227: la franja de modos sin Directo, con widgets JUCE sin ventana (nada en el escritorio) sobre MockEngine. Cinco
// botones con objetivo táctil, todos dentro de la franja y sin solaparse, ninguna acción de la vista lleva a Directo y
// una preferencia antigua que lo recordase arranca en el Rack. Nombres de TEST_CASE sólo ASCII.

#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/LayoutMetrics.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <memory>
#include <random>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

std::unique_ptr<MockEngine> demoEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    const bool ok =
        MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error);
    INFO(error);
    REQUIRE(ok);
    return engine;
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws227 widget: the strip has five buttons, inside it, apart and touch sized",
                 "[ws227][widget][modebar]")
{
    auto engine = demoEngine();
    for (const auto d : {Density::Normal, Density::Touch})
        for (const int width : {1366, 1920})
        {
            RackViewOptions options;
            options.density = d;
            options.animate = false;
            RackView rack(*engine, options);
            rack.setPluginLibrary(engine.get());
            rack.setSize(width, 768);
            auto& bar = rack.modeBar();
            INFO("densidad " << static_cast<int>(d) << " ancho " << width);
            CHECK(kModes.size() == 5);
            std::vector<juce::Rectangle<int>> boxes;
            for (const auto mode : kModes)
            {
                auto& b = bar.modeButton(mode);
                INFO(modeLabel(mode));
                CHECK(b.isVisible());
                CHECK(bar.getLocalBounds().contains(b.getBounds()));
                CHECK(b.getHeight() >= minTouchTarget(d));
                CHECK(b.getWidth() >= minTouchTarget(d));
                for (const auto& other : boxes)
                    CHECK_FALSE(other.intersects(b.getBounds()));
                boxes.push_back(b.getBounds());
            }
            // Un solo modo resaltado y es el Rack al arrancar.
            int toggled = 0;
            for (const auto mode : kModes)
                toggled += bar.modeButton(mode).isToggled() ? 1 : 0;
            CHECK(toggled == 1);
            CHECK(bar.modeButton(Mode::Rack).isToggled());
        }
}

TEST_CASE_METHOD(JuceFixture, "ws227 widget: no action reaches Directo and the view stays where it was",
                 "[ws227][widget][actions]")
{
    auto engine = demoEngine();
    RackViewOptions options;
    options.animate = false;
    RackView rack(*engine, options);
    rack.setPluginLibrary(engine.get());
    rack.setSize(1366, 768);
    CHECK(rack.runAction("mode:live") == "modo desconocido");
    CHECK(rack.currentMode() == Mode::Rack);
    // `view:*` desconocido (como `view:live`, que ya no existe) cae al Rack sin error, igual que cualquier otro nombre.
    CHECK(rack.runAction("mode:chain") == "ok");
    CHECK(rack.runAction("view:live") == "ok");
    CHECK(rack.currentMode() == Mode::Rack);
    CHECK(rack.runAction("mode:mapping") == "ok"); // lo demas sigue vivo
    CHECK(rack.currentMode() == Mode::Mapping);
    CHECK(rack.runAction("mode:rack") == "ok");
    CHECK(rack.currentMode() == Mode::Rack);
}

TEST_CASE_METHOD(JuceFixture, "ws227 widget: an old ui-prefs.json with Directo as last mode starts on the Rack",
                 "[ws227][widget][prefs]")
{
    const auto dir = std::filesystem::temp_directory_path() / ("ws227-view-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(dir);
    {
        std::ofstream out(dir / "ui-prefs.json", std::ios::trunc);
        out << R"({"lastMode":"live","mode":"live","view":"live","startMode":"live","compactModeBar":false})";
    }
    auto engine = demoEngine();
    RackViewOptions options;
    options.animate = false;
    RackView rack(*engine, options);
    rack.setUiPrefsDirectory(dir);
    rack.setPluginLibrary(engine.get());
    rack.setSize(1366, 768);
    CHECK(rack.currentMode() == Mode::Rack);
    CHECK(rack.modeBar().modeButton(Mode::Rack).isToggled());
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST_CASE_METHOD(JuceFixture, "ws227 widget: help: no help text mentions the Directo view or the key 6 of the strip",
                 "[ws227][widget][help]")
{
    CHECK(help::find("mode.live") == nullptr);
    CHECK(help::find("live.more") == nullptr);
    for (const auto& entry : help::entries())
    {
        INFO(std::string(entry.id));
        CHECK_FALSE(std::string(entry.id).rfind("live.", 0) == 0);
        CHECK(std::string(entry.text).find("Directo") == std::string::npos);
        CHECK(std::string(entry.text).find("Tecla 6") == std::string::npos);
    }
    // Las cinco ayudas de la franja siguen ahi, con su tecla.
    for (const auto mode : kModes)
    {
        const auto* entry = help::find(std::string("mode.") + modeKey(mode));
        INFO(modeKey(mode));
        REQUIRE(entry != nullptr);
    }
}
