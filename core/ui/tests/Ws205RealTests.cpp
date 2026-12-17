// WS-205: la ruta de salida en el pie de la tira y «Va a», sobre el motor REAL en proceso (SimRig: EngineOptions con
// carpeta de datos y puertos propios, audio simulado de 2 entradas y 2 salidas como la Volt 2, ProtocolRackSource
// conectado) y la app completa (AppShell) pintada fuera de pantalla. Recorre el caso e de WS-184: la salida de cada
// canal se lee sin tocar nada y cambiar «2 Bajo DI» de «Sal 1-2» a «Sal 2» cuesta 2 toques y UNA orden `channel.set
// {out}` al motor. Sin escáner, sin ventanas reales, sin dispositivos de audio y sin entrada simulada. Con
// WS_205_OUT=<carpeta> guarda PNG; lo que se cuenta sale por «[08]» para la evidencia. Nombres de TEST_CASE sólo ASCII
// (ctest/Windows).

#include "AlertsProbe.h"
#include "OutcomeSupport.h"
#include "Ws060aSupport.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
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

const std::string kMinus = "\xE2\x88\x92";
const std::string kInf = "\xE2\x88\x9E";
const std::string kDot = "\xC2\xB7";
const std::string kArrow = "\xE2\x86\x92";
const std::string kNorth = "\xE2\x86\x97";

void paintShell(AppShell& shell, const std::string& name)
{
    const auto image = shell.createComponentSnapshot(shell.getLocalBounds(), true, 1.0f);
    REQUIRE(image.isValid());
    const auto dir = juce::SystemStats::getEnvironmentVariable("WS_205_OUT", {}).toStdString();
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

AppShellOptions shellOptions()
{
    AppShellOptions o;
    o.animate = false;
    o.autoRefresh = false;
    return o;
}

audio_detail::SimulatedAudioOptions volt2Simulated()
{
    audio_detail::SimulatedAudioOptions sim;
    sim.inputs = 2;
    sim.outputs = 2;
    return sim;
}

ChannelModel channelModel(std::uint32_t id, const char* name, std::vector<int> in, std::vector<int> out, bool bus)
{
    ChannelModel c;
    c.id = ChannelId{id};
    c.name = name;
    c.in = std::move(in);
    c.out = std::move(out);
    if (bus)
        c.kind = ChannelKind::Bus;
    return c;
}

/// Sesión: 1 «Voz» sale por la 3 (el dispositivo simulado tiene 2 salidas), 2 «Bajo DI» sale por 1-2, 3 «Reverb» y 4
/// «Delay» son buses. Los envíos del 2 se añaden con `send.add` ya con el motor en marcha.
void liveSession(SessionModel& s)
{
    s.channels = {channelModel(1, "Voz", {1}, {3}, false), channelModel(2, "Bajo DI", {2}, {1, 2}, false),
                  channelModel(3, "Reverb", {}, {1, 2}, true), channelModel(4, "Delay", {}, {1, 2}, true)};
    s.channels[0].color = "#E0A030";
    s.channels[1].color = "#30A0E0";
    s.plugins.clear();
    s.snapshots.clear();
    s.nextId = {5u, 1, 1, 1};
}

int channelSets(const SimRig& rig)
{
    return static_cast<int>(std::count_if(rig.outcomes.begin(), rig.outcomes.end(),
                                          [](const CommandOutcome& o) { return o.type == "channel.set"; }));
}
} // namespace

TEST_CASE_METHOD(
    JuceFixture,
    "ws205 real: case e, the output is read without touching anything and Sal 1-2 to Sal 2 is two taps and "
    "one channel.set order",
    "[ws205][ui][real]")
{
    SimRig rig({}, liveSession, volt2Simulated());
    REQUIRE(rig.waitFor([&] { return rig.running() && rig.source.state().io.outputNames.size() == 2; }));
    REQUIRE(rig.source.state().channels.size() == 4);
    // Los envíos del «Bajo DI» a los dos buses (el segundo, cerrado).
    REQUIRE(rig.source.addSend(ChannelId{2}, SendTarget::toBus(ChannelId{3}), false, -12.0f, false) ==
            CommandResult::Ok);
    REQUIRE(rig.source.addSend(ChannelId{2}, SendTarget::toBus(ChannelId{4}), false, kMinDb, false) ==
            CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return busSendCount(rig.source.state().channels[1]) == 2; }));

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
    auto& rack = shell.rack();
    rack.showMode(Mode::Rack);
    pump();
    REQUIRE(rack.rackVisible());
    std::cout
        << "[08] arnes: motor real en proceso (SimRig: createEngine con carpeta de datos temporal y puerto propio, "
           "audio simulado), dispositivo simulado "
        << rig.source.state().io.inputNames.size() << "x" << rig.source.state().io.outputNames.size()
        << " (como la Volt 2), ProtocolRackSource + AppShell 1366x768 Normal pintado fuera de pantalla\n";

    // 0 toques: la salida de cada canal se lee en el Rack.
    const auto& st = rig.source.state();
    std::string reading;
    for (std::size_t i = 0; i < st.channels.size(); ++i)
    {
        const auto& cv = st.channels[i];
        auto* column = rack.column(static_cast<int>(i));
        REQUIRE(column != nullptr);
        REQUIRE(column->routeRow().isVisible());
        reading +=
            "[08]   " + std::to_string(i + 1) + " " + cv.name + ": ruta \"" + column->routeRow().text().toStdString() +
            "\"" +
            (column->sendsRow().isVisible() ? ", envios \"" + column->sendsRow().text().toStdString() + "\"" : "") +
            "\n";
    }
    std::cout << "[08] 0 toques, lo que dice el Rack:\n" << reading;
    CHECK(rack.column(0)->routeRow().text().toStdString() == kArrow + " Sal 3 " + kDot + " no disponible");
    CHECK(rack.column(0)->routeRow().warn());
    CHECK(rack.column(1)->routeRow().text().toStdString() == kArrow + " Sal 1-2");
    REQUIRE(rack.column(1)->sendsRow().isVisible());
    CHECK(rack.column(1)->sendsRow().text().toStdString() ==
          kNorth + " Reverb " + kMinus + "12 " + kDot + " Delay " + kMinus + kInf);
    paintShell(shell, "08-01-rack-ruta-motor-real.png");

    // Dos toques: «Bajo DI» de «Sal 1-2» a «Sal 2».
    const int ordersBefore = static_cast<int>(rig.outcomes.size());
    const int setsBefore = channelSets(rig);
    const int noticesBefore = alertsprobe::rackNotices(rack).count();
    int taps = 0;
    ++taps; // 1: la ruta de la tira
    rack.column(1)->routeRow().onClick();
    REQUIRE(rack.routeMenuOpen());
    std::string listed;
    for (const auto& e : rack.routeMenuPanel()->entries())
        if (!e.separator)
            listed += (listed.empty() ? "" : " | ") + e.text;
    std::cout << "[08] toque 1, lista \"" << rack.routeMenuPanel()->title().toStdString() << "\": " << listed << "\n";
    REQUIRE(rack.routeMenuPanel()->entries().size() ==
            6); // antes de WS-166 (a): 4; ahora con la línea y «+ Nuevo grupo…»
    paintShell(shell, "08-02-va-a-abierto-motor-real.png");
    ++taps; // 2: «Sal 2»
    REQUIRE(rack.chooseRouteMenuEntry("route:2"));
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels[1].out == std::vector<int>{2}; }));
    // WS-316: la respuesta de SU orden (`channel.set`), no un resultado cualquiera ni la última de la lista.
    const auto answer = backlinedsp::testing::expectAnswer(rig, "channel.set", static_cast<std::size_t>(ordersBefore));
    pump();
    CHECK(taps == 2);
    CHECK(channelSets(rig) == setsBefore + 1);
    backlinedsp::testing::expectResponseCount(rig, static_cast<std::size_t>(ordersBefore),
                                              1); // y ninguna otra orden de ningún tipo
    const auto last = answer;
    CHECK(last.type == "channel.set");
    CHECK(last.patchSide == 2);
    CHECK(last.channel == ChannelId{2});
    CHECK(last.errorCode.empty());
    CHECK(rack.column(1)->routeRow().text().toStdString() == kArrow + " Sal 2");
    CHECK(alertsprobe::rackNotices(rack).count() == noticesBefore); // sin aviso redundante: la tira ya lo dice
    std::cout << "[08] toque 2, \"Sal 2\": " << taps
              << " toques; ordenes nuevas al motor: " << (rig.outcomes.size() - static_cast<std::size_t>(ordersBefore))
              << " (" << last.type << " out), canal 2 out [" << rig.source.state().channels[1].out.front()
              << "], la tira dice \"" << rack.column(1)->routeRow().text().toStdString() << "\", avisos nuevos "
              << (alertsprobe::rackNotices(rack).count() - noticesBefore) << "\n";
    paintShell(shell, "08-03-sal-2-motor-real.png");

    // Elegir de nuevo la opción vigente: ninguna orden.
    rack.column(1)->routeRow().onClick();
    REQUIRE(rack.routeMenuOpen());
    const int ordersSame = static_cast<int>(rig.outcomes.size());
    REQUIRE(rack.chooseRouteMenuEntry("route:2"));
    (void)rig.waitFor([] { return false; }, std::chrono::milliseconds(150));
    backlinedsp::testing::expectResponseCount(rig, static_cast<std::size_t>(ordersSame), 0);
    std::cout << "[08] volver a elegir \"Sal 2\": 0 ordenes nuevas\n";

    // Re-patchear el canal sin salida real a una que existe (la ruta deja de estar en rojo).
    rack.column(0)->routeRow().onClick();
    REQUIRE(rack.routeMenuOpen());
    REQUIRE(rack.routeMenuPanel()->entries().size() ==
            7); // el patch vigente (Sal 3) va marcado tras «Sin salida»; antes: 5
    REQUIRE(rack.chooseRouteMenuEntry("route:1"));
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels[0].out == std::vector<int>{1}; }));
    pump();
    CHECK(rack.column(0)->routeRow().text().toStdString() == kArrow + " Sal 1");
    CHECK_FALSE(rack.column(0)->routeRow().warn());
    std::cout << "[08] 1 Voz de \"Sal 3 \xC2\xB7 no disponible\" a \""
              << rack.column(0)->routeRow().text().toStdString() << "\"\n";
}

TEST_CASE_METHOD(JuceFixture, "ws205 real: with SHOW Va a opens dimmed and no order leaves for the engine",
                 "[ws205][ui][real][show]")
{
    SimRig rig({}, liveSession, volt2Simulated());
    REQUIRE(rig.waitFor([&] { return rig.running() && rig.source.state().io.outputNames.size() == 2; }));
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
    auto& rack = shell.rack();
    rack.showMode(Mode::Rack);
    pump();
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    pump();
    CHECK(rack.column(1)->routeRow().text().toStdString() == kArrow + " Sal 1-2"); // con SHOW la ruta se lee
    rack.column(1)->routeRow().onClick();
    REQUIRE(rack.routeMenuOpen());
    REQUIRE(rack.routeMenuPanel()->entries().size() == 6); // antes de WS-166 (a): 4
    for (const auto& e : rack.routeMenuPanel()->entries())
        if (!e.separator)
            CHECK(e.dimmed);
    CHECK(rack.routeMenuPanel()->message().toStdString() == routeShowReason());
    paintShell(shell, "08-04-va-a-show-motor-real.png");
    REQUIRE(rig.waitFor(
        [&] { return rig.outcomeOf("show.set") != nullptr; })); // WS-270 r2: la respuesta, no sólo el estado
    const int orders = static_cast<int>(rig.outcomes.size());
    const int noticesBefore = alertsprobe::rackNotices(rack).count();
    REQUIRE(rack.chooseRouteMenuEntry("route:2"));
    (void)rig.waitFor([] { return false; }, std::chrono::milliseconds(150));
    backlinedsp::testing::expectResponseCount(rig, static_cast<std::size_t>(orders), 0); // la orden ni siquiera sale
    CHECK(rig.source.state().channels[1].out == std::vector<int>{1, 2});
    CHECK(alertsprobe::rackNotices(rack).count() == noticesBefore + 1); // el motivo, una vez
    // Y el motor, si se le pidiera, también contesta bloqueado.
    CHECK(rig.source.setChannelPatch(ChannelId{2}, false, {2}) == CommandResult::Locked);
    std::cout << "[08] SHOW: lista atenuada con \"" << routeShowReason() << "\", 0 ordenes al motor, canal 2 sigue en ["
              << rig.source.state().channels[1].out.front() << "," << rig.source.state().channels[1].out.back()
              << "]\n";
}
