// WS-197: cualquier canal se puede quitar, también el último. La app (AppShell) sobre el motor simulado (MockEngine) y
// sobre el motor REAL en proceso con audio simulado: se quitan uno a uno los canales (el 1 incluido) hasta que no queda
// ninguno y se recorren Rack, Cadena, Canales, Directo y Dispositivo sin que nada lance. Sin ventanas en el escritorio
// (pintado fuera de pantalla con createComponentSnapshot), sin entrada simulada y sin dispositivos reales. Con
// WS_197_OUT=<carpeta> guarda PNG `NN-*.png`. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "Ws060aSupport.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <iostream>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws060a;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

void paintShell(AppShell& shell, const std::string& name)
{
    const auto image = shell.createComponentSnapshot(shell.getLocalBounds(), true, 1.0f);
    REQUIRE(image.isValid());
    const auto dir = juce::SystemStats::getEnvironmentVariable("WS_197_OUT", {}).toStdString();
    if (dir.empty() || name.empty())
        return;
    const juce::File file = juce::File(juce::String(dir)).getChildFile(juce::String(name));
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto stream = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        png.writeImageToStream(image, *stream);
    }
    std::cout << "[08] guardado " << file.getFullPathName() << "\n";
}

ChannelModel channelModel(std::uint32_t id, std::vector<int> in, std::vector<int> out)
{
    ChannelModel c;
    c.id = ChannelId{id};
    c.name = "Canal " + std::to_string(id);
    c.in = std::move(in);
    c.out = std::move(out);
    return c;
}

SessionModel threeChannels()
{
    SessionModel s;
    s.id = "ws197";
    s.name = "Sin t\xC3\xADtulo";
    s.channels = {channelModel(1, {1}, {1}), channelModel(2, {2}, {2}), channelModel(3, {3}, {3})};
    s.nextId.ch = 4;
    return s;
}

AppShellOptions shellOptions()
{
    AppShellOptions o;
    o.animate = false;
    o.autoRefresh = false;
    return o;
}

/// Recorre todas las vistas con la sesión tal como está (sin ningún canal seleccionable): nada puede lanzar.
template <typename Pump> void touchEveryView(AppShell& shell, Pump pump, const std::string& tag)
{
    const auto png = [&](const char* view) { return tag.empty() ? std::string() : tag + "-" + view + ".png"; };
    auto& rack = shell.rack();
    REQUIRE_NOTHROW(rack.showMode(Mode::Channels));
    pump();
    REQUIRE(rack.channelsVisible());
    REQUIRE_NOTHROW(paintShell(shell, png("canales")));
    REQUIRE_NOTHROW(rack.showMode(Mode::Rack));
    pump();
    REQUIRE_NOTHROW(paintShell(shell, png("rack")));
    REQUIRE_NOTHROW(rack.showChain(true));
    pump();
    REQUIRE_NOTHROW(paintShell(shell, png("cadena")));
    REQUIRE_NOTHROW(rack.showChain(false));
    REQUIRE_NOTHROW(rack.showChannels(true, ChannelsTab::Device));
    pump();
    REQUIRE_NOTHROW(paintShell(shell, png("dispositivo")));
    REQUIRE_NOTHROW(rack.showChannels(true, ChannelsTab::Channels));
    pump();
}

/// Quita el canal seleccionado en Canales como lo haría el botón: con confirmación si hay algo que avisar.
void removeSelected(ChannelsView& cv)
{
    REQUIRE_NOTHROW(cv.requestRemove());
    if (cv.confirmOpen())
        CHECK(cv.confirmRemove(true));
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws197 shell: every channel including the first and the last can be removed from Canales",
                 "[ws197][shell]")
{
    MockEngine mock(threeChannels(), EditionLimits::unlimited());
    AppShell shell(mock, shellOptions());
    shell.setSize(1366, 768);
    shell.setTextFocusProbe([] { return false; });
    juce::uint32 now = 1000;
    const auto pump = [&]
    {
        now += 100;
        shell.refresh(now);
    };
    pump();
    shell.rack().showMode(Mode::Channels);
    auto& cv = *shell.rack().channelsView();
    REQUIRE(mock.state().channels.size() == 3);

    // El primero (el que antes era fijo)
    cv.selectChannel(ChannelId{1});
    pump();
    CHECK(cv.removeButton().getAlpha() == 1.0f);
    removeSelected(cv);
    pump();
    REQUIRE(mock.state().channels.size() == 2);
    CHECK(mock.state().channels[0].id == ChannelId{2});
    CHECK(cv.rowCount() == 2);
    REQUIRE_NOTHROW(touchEveryView(shell, pump, {}));

    // El del medio y, al final, el último: el rack queda sin canales.
    shell.rack().showMode(Mode::Channels);
    cv.selectChannel(ChannelId{3});
    pump();
    removeSelected(cv);
    pump();
    REQUIRE(mock.state().channels.size() == 1);
    cv.selectChannel(ChannelId{2});
    pump();
    removeSelected(cv);
    pump();
    CHECK(mock.state().channels.empty());
    CHECK(cv.rowCount() == 0);
    CHECK_FALSE(cv.selected().isValid());
    REQUIRE_NOTHROW(touchEveryView(shell, pump, "01-mock-sin-canales"));

    // Y la sesion vacia admite un canal nuevo (estado sano).
    shell.rack().showMode(Mode::Channels);
    REQUIRE_NOTHROW(cv.addChannelButton().onClick());
    pump();
    CHECK(mock.state().channels.size() == 1);
    REQUIRE_NOTHROW(touchEveryView(shell, pump, {}));
}

TEST_CASE_METHOD(JuceFixture, "ws197 shell: removing the last channel leaves Rack and Canales in the empty state",
                 "[ws197][shell][capture]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        MockEngine mock(threeChannels(), EditionLimits::unlimited());
        auto options = shellOptions();
        options.density = density;
        options.theme = ThemeMode::Dark;
        AppShell shell(mock, options);
        const bool touch = density == Density::Touch;
        shell.setSize(touch ? 1280 : 1366, touch ? 800 : 768);
        shell.setTextFocusProbe([] { return false; });
        juce::uint32 now = 1000;
        const auto pump = [&]
        {
            now += 100;
            shell.refresh(now);
        };
        pump();
        shell.rack().showMode(Mode::Channels);
        auto& cv = *shell.rack().channelsView();
        for (const std::uint32_t n : {1u, 2u, 3u})
        {
            cv.selectChannel(ChannelId{n});
            pump();
            removeSelected(cv);
            pump();
        }
        REQUIRE(mock.state().channels.empty());
        const std::string tag = touch ? "tactil" : "normal";
        REQUIRE_NOTHROW(shell.rack().showMode(Mode::Channels));
        pump();
        REQUIRE_NOTHROW(paintShell(shell, "02-canales-sin-canales-" + tag + "-oscuro.png"));
        REQUIRE_NOTHROW(shell.rack().showMode(Mode::Rack));
        pump();
        REQUIRE_NOTHROW(paintShell(shell, "02-rack-sin-canales-" + tag + "-oscuro.png"));
    }
}

TEST_CASE("ws197 real: the engine removes channel 1, a channel on ports the device lacks, and the last one",
          "[ws197][realengine]")
{
    audio_detail::SimulatedAudioOptions sim;
    sim.inputs = 2;
    sim.outputs = 2;
    SimRig rig(
        {},
        [](SessionModel& s)
        {
            s = [&]
            {
                auto base = s;
                base.channels = threeChannels().channels; // ch3 en in [3] / out [3] sobre un dispositivo 2x2
                base.plugins.clear();
                base.snapshots.clear();
                base.nextId = {4u, 1, 1, 1};
                return base;
            }();
        },
        sim);
    REQUIRE(rig.waitFor([&] { return rig.running() && rig.source.state().io.inputNames.size() == 2; }));
    AppShell shell(rig.source, shellOptions());
    shell.setSize(1366, 768);
    shell.setTextFocusProbe([] { return false; });
    juce::uint32 now = 1000;
    const auto pump = [&]
    {
        rig.waitFor([] { return false; }, std::chrono::milliseconds(150));
        now += 100;
        shell.refresh(now);
    };
    pump();
    REQUIRE(rig.source.state().channels.size() == 3);
    shell.rack().showMode(Mode::Channels);
    auto& cv = *shell.rack().channelsView();

    // CA3: ch3 (in [3] / out [3] en 2x2)
    cv.selectChannel(ChannelId{3});
    pump();
    removeSelected(cv);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == 2; }));
    pump();
    // El canal 1 (antes fijo)
    cv.selectChannel(ChannelId{1});
    pump();
    removeSelected(cv);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == 1; }));
    pump();
    // El ultimo
    cv.selectChannel(ChannelId{2});
    pump();
    removeSelected(cv);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.empty(); }));
    pump();
    CHECK(rig.source.state().io.engine == EngineState::Running);
    CHECK(rig.rawState()["channels"].empty());
    REQUIRE_NOTHROW(touchEveryView(shell, pump, "03-real-sin-canales"));

    // El motor sigue procesando audio y admite un canal nuevo.
    const auto blocks = rig.sim.load()->blocksProcessed();
    CHECK(rig.waitFor([&] { return rig.sim.load()->blocksProcessed() >= blocks + 16; }));
    shell.rack().showMode(Mode::Channels);
    REQUIRE_NOTHROW(cv.addChannelButton().onClick());
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == 1; }));
    pump();
    REQUIRE_NOTHROW(touchEveryView(shell, pump, {}));
}
