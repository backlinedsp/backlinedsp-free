// WS-114 (c): el modo Canales dentro de AppShell, sobre el motor simulado (MockEngine). Cubre la tecla 4, la paleta
// («Canales» y «Canales > Dispositivo (I/O)»), la salida del Rack, que `view:io` aterrice en Dispositivo, que cambiar
// de modo cierre Ajustes, y que con SHOW todo siga accesible. Sin ventanas reales ni entrada simulada del sistema: las
// pulsaciones se construyen con juce::KeyPress. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/KeyBridge.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

struct Rig
{
    explicit Rig(Density density = Density::Normal, int w = 1280, int h = 760)
    {
        std::string error;
        REQUIRE(
            MockEngine::loadFile(std::filesystem::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline",
                                 MockScenario::Demo, kReferenceLimits, mock, error));
        AppShellOptions o;
        o.density = density;
        o.animate = false;
        o.autoRefresh = false;
        shell = std::make_unique<AppShell>(*mock, o);
        shell->setSize(w, h);
        shell->setTextFocusProbe([] { return false; });
        shell->refresh(now);
    }
    void tick()
    {
        now += 100;
        shell->refresh(now);
    }
    bool digit(int n)
    {
        return shell->keyPressed(keyPressFromChord(KeyChord{digitKey(n), false, false, false}));
    }
    ChannelsView& channels()
    {
        REQUIRE(shell->rack().channelsVisible());
        return *shell->rack().channelsView();
    }
    std::unique_ptr<MockEngine> mock;
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws114c shell: key 4 opens Canales and the same key leaves it only by another mode",
                 "[ws114][ws114c][shell]")
{
    Rig r;
    CHECK(r.digit(4));
    CHECK(r.shell->rack().currentMode() == Mode::Channels);
    CHECK(r.shell->rack().channelsVisible());
    CHECK(r.channels().tab() == ChannelsTab::Channels);
    CHECK(r.digit(4)); // pulsar el modo en el que ya se está no hace nada
    CHECK(r.shell->rack().channelsVisible());
    CHECK(r.digit(1));
    CHECK(r.shell->rack().currentMode() == Mode::Rack);
    CHECK_FALSE(r.shell->rack().channelsVisible());
    CHECK(r.digit(4));
    CHECK(r.digit(3));
    CHECK(r.shell->rack().snapshotsVisible());
    CHECK_FALSE(r.shell->rack().channelsVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws114c shell: the palette has Canales and Canales Dispositivo, also with SHOW",
                 "[ws114][ws114c][shell][palette]")
{
    Rig r;
    r.shell->openPalette();
    r.shell->palette().setQuery("canales");
    bool hasChannels = false;
    bool hasDevice = false;
    for (const auto& c : r.shell->palette().results())
    {
        hasChannels = hasChannels || c.action == PaletteAction::ShowChannels;
        hasDevice = hasDevice || c.action == PaletteAction::ShowIo;
    }
    CHECK(hasChannels);
    CHECK(hasDevice);
    r.shell->palette().setQuery("Canales");
    REQUIRE_FALSE(r.shell->palette().results().empty());
    REQUIRE(r.shell->palette().results()[0].action == PaletteAction::ShowChannels);
    CHECK(r.shell->palette().results()[0].hint == "4");
    CHECK(r.shell->palette().runSelected());
    CHECK(r.shell->rack().channelsVisible());
    CHECK(r.channels().tab() == ChannelsTab::Channels);

    // «I/O» sigue encontrando la antigua pantalla, ahora en Canales > Dispositivo
    r.digit(1);
    r.shell->openPalette();
    r.shell->palette().setQuery("i/o");
    REQUIRE(r.shell->palette().results().size() == 1);
    CHECK(r.shell->palette().results()[0].action == PaletteAction::ShowIo);
    CHECK(r.shell->palette().runSelected());
    CHECK(r.shell->rack().ioVisible());
    CHECK(r.channels().tab() == ChannelsTab::Device);

    // Con SHOW las dos entradas siguen en la paleta y llevan a una vista que se ve entera
    REQUIRE(r.mock->setShowMode(true) == CommandResult::Ok);
    r.tick();
    r.digit(1);
    r.shell->openPalette();
    r.shell->palette().setQuery("canales");
    CHECK(r.shell->palette().results().size() == 2);
    CHECK(r.shell->palette().runSelected());
    CHECK(r.shell->rack().channelsVisible());
    CHECK(r.channels().showLocked());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws114c shell: the output section and view:io land on Dispositivo, and a mode closes Settings",
                 "[ws114][ws114c][shell]")
{
    Rig r;
    CHECK(r.shell->rack().runAction("output") == "ok");
    CHECK(r.shell->rack().ioVisible());
    CHECK(r.shell->rack().currentMode() == Mode::Channels);
    CHECK(r.digit(1));
    CHECK(r.shell->rack().runAction("view:io") == "ok");
    CHECK(r.shell->rack().ioVisible());

    r.shell->openSettings(SettingsSection::Midi);
    REQUIRE(r.shell->settingsVisible());
    r.shell->rack().modeBar().modeButton(Mode::Channels).onClick();
    CHECK_FALSE(r.shell->settingsVisible()); // elegir un modo cierra Ajustes
    CHECK(r.shell->rack().channelsVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws114c shell: Tactil keeps the touch target in the whole mode",
                 "[ws114][ws114c][shell][density]")
{
    Rig r(Density::Touch, 1280, 760);
    REQUIRE(r.digit(4));
    auto& v = r.channels();
    const int minimum = minTouchTarget(Density::Touch);
    CHECK(v.addChannelButton().getHeight() >= minimum);
    CHECK(v.renameButton().getHeight() >= minimum);
    CHECK(v.removeButton().getHeight() >= minimum);
    CHECK(v.rowView(0)->getHeight() >= minimum);
    v.tabButton(ChannelsTab::Device).onClick();
    REQUIRE(v.deviceView() != nullptr);
    CHECK(v.deviceView()->loopbackButton().getHeight() >= minimum);
}
