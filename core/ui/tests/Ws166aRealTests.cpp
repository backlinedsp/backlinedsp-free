// WS-166 (a): «Va a» con grupos sobre el motor REAL en proceso (SimRig: EngineOptions con carpeta de datos y puertos
// propios, audio simulado de 2 entradas y 2 salidas como la Volt 2, ProtocolRackSource conectado) y la app completa
// (AppShell) pintada fuera de pantalla. Recorre el caso d de WS-184: «Bombo» y «Caja» salen por «Baterí" "a» en 6
// toques desde el Rack (2 órdenes al motor: `channel.addBus {busRole: "group", outFrom}` y `channel.set {outBus}`), el
// estado publicado lo dice y, con el PÁNICO, siguen saliendo por «Baterí" "a» (estado del motor y nivel en la salida).
// Sin escáner, sin ventanas reales, sin dispositivos de audio y sin entrada simulada. Con WS_166A_OUT=<carpeta> guarda
// PNG; lo que se cuenta sale por «[08]» para la evidencia. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "AlertsProbe.h"
#include "OutcomeSupport.h"
#include "Ws060aSupport.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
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

const std::string kArrow = "\xE2\x86\x92";

void paintShell(AppShell& shell, const std::string& name)
{
    const auto image = shell.createComponentSnapshot(shell.getLocalBounds(), true, 1.0f);
    REQUIRE(image.isValid());
    const auto dir = juce::SystemStats::getEnvironmentVariable("WS_166A_OUT", {}).toStdString();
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

/// Sesión: 1 «Bombo» (entrada 1) y 2 «Caja» (entrada 2) salen por 1-2; 3 «Reverb» es un bus de efecto.
void liveSession(SessionModel& s)
{
    s.channels = {channelModel(1, "Bombo", {1}, {1, 2}, false), channelModel(2, "Caja", {2}, {1, 2}, false),
                  channelModel(3, "Reverb", {}, {1, 2}, true)};
    s.channels[0].color = "#E0A030";
    s.channels[1].color = "#30A0E0";
    s.plugins.clear();
    s.snapshots.clear();
    s.nextId = {4u, 1, 1, 1};
}

int countOf(const SimRig& rig, const std::string& type)
{
    return static_cast<int>(std::count_if(rig.outcomes.begin(), rig.outcomes.end(),
                                          [&type](const CommandOutcome& o) { return o.type == type; }));
}

float outPeak(const SimRig& rig)
{
    float peak = kMinDb;
    for (const auto& l : rig.source.outputMeters())
        peak = std::max(peak, l.peakDb);
    return peak;
}
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws166a real: case d, Bombo and Caja go out through Bateria in six taps and the panic does not "
                 "silence the group",
                 "[ws166a][ui][real]")
{
    SimRig rig({}, liveSession, volt2Simulated());
    REQUIRE(rig.waitFor([&] { return rig.running() && rig.source.state().io.outputNames.size() == 2; }));
    REQUIRE(rig.source.state().channels.size() == 3);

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
    CHECK(rack.column(0)->routeRow().text().toStdString() == kArrow + " Sal 1-2");
    CHECK(rack.column(1)->routeRow().text().toStdString() == kArrow + " Sal 1-2");
    REQUIRE(rig.waitFor([&] { return !rig.source.outputMeters().empty() && outPeak(rig) > -50.0f; }));
    const float before = outPeak(rig);
    std::cout << "[08] antes: Bombo y Caja salen por \"Sal 1-2\"; nivel en la salida (pico) " << before << " dB\n";
    paintShell(shell, "08-01-rack-antes.png");

    const int ordersBefore = static_cast<int>(rig.outcomes.size());
    const int noticesBefore = alertsprobe::rackNotices(rack).count();
    int taps = 0;

    // Bombo: «Va a» (1), «+ Nuevo grupo…» (2), el nombre (3) y «Crear» (4).
    ++taps;
    rack.column(0)->routeRow().onClick();
    REQUIRE(rack.routeMenuOpen());
    std::string listed;
    for (const auto& e : rack.routeMenuPanel()->entries())
        if (!e.separator)
            listed += (listed.empty() ? "" : " | ") + e.text;
    std::cout << "[08] toque " << taps << ", «Va a» de Bombo: " << listed << "\n";
    paintShell(shell, "08-02-va-a-con-grupos-motor-real.png");
    ++taps;
    REQUIRE(rack.chooseRouteMenuEntry("group:new"));
    auto* entry = rack.templateEntryPanel();
    REQUIRE(entry != nullptr);
    REQUIRE(entry->isOpen());
    std::cout << "[08] toque " << taps << ", «+ Nuevo grupo…»: el panel propone \"" << entry->name().toStdString()
              << "\"\n";
    ++taps;
    entry->setName(juce::String::fromUTF8("Bater\xC3\xAD"
                                          "a"));
    paintShell(shell, "08-03-nuevo-grupo-motor-real.png");
    ++taps;
    REQUIRE(entry->submit());
    REQUIRE(rig.waitFor(
        [&] { return rig.source.state().channels.size() == 4 && rig.source.state().channels[0].outBus.isValid(); }));
    REQUIRE(
        rig.waitFor([&] { return countOf(rig, "channel.addBus") == 1; })); // WS-270 r2: la respuesta, no sólo el estado
    pump();
    CHECK(countOf(rig, "channel.addBus") == 1);
    const auto group = rig.source.state().channels[3].id;
    CHECK(rig.source.state().channels[3].name == "Bater\xC3\xAD"
                                                 "a");
    CHECK(rig.source.state().channels[3].busRole == BusRole::Group);
    CHECK(rig.source.state().channels[3].out == std::vector<int>{1, 2}); // el grupo heredó la salida de Bombo
    CHECK(rig.source.state().channels[0].outBus == group);
    CHECK(rig.source.state().channels[0].out.empty());
    CHECK(rack.column(0)->routeRow().text().toStdString() == kArrow + " 4 Bater\xC3\xAD"
                                                                      "a");

    // Caja: «Va a» (5) y «→ 4 Baterí" "a» (6).
    ++taps;
    rack.column(1)->routeRow().onClick();
    REQUIRE(rack.routeMenuOpen());
    ++taps;
    REQUIRE(rack.chooseRouteMenuEntry("group:" + std::to_string(group.value)));
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels[1].outBus == group; }));
    REQUIRE(
        rig.waitFor([&] { return countOf(rig, "channel.set") == 1; })); // WS-270 r2: la respuesta, no sólo el estado
    pump();
    CHECK(taps == 6);
    CHECK(countOf(rig, "channel.set") == 1);
    backlinedsp::testing::expectResponseCount(rig, static_cast<std::size_t>(ordersBefore),
                                              2);                   // y ninguna otra orden de ningún tipo
    CHECK(alertsprobe::rackNotices(rack).count() == noticesBefore); // sin avisos redundantes
    CHECK(rack.column(1)->routeRow().text().toStdString() == kArrow + " 4 Bater\xC3\xAD"
                                                                      "a");
    for (const auto& o : rig.outcomes)
        CHECK(o.errorCode.empty());
    std::cout << "[08] " << taps
              << " toques; ordenes nuevas al motor: " << (rig.outcomes.size() - static_cast<std::size_t>(ordersBefore))
              << " (channel.addBus " << countOf(rig, "channel.addBus") << ", channel.set "
              << countOf(rig, "channel.set")
              << "); el motor publica Bombo.outBus=" << toString(rig.source.state().channels[0].outBus)
              << " Caja.outBus=" << toString(rig.source.state().channels[1].outBus)
              << " Bateria.busRole=group out=[1,2]\n";
    paintShell(shell, "08-04-bombo-y-caja-en-bateria-motor-real.png");

    // Los dos suenan por «Baterí" "a»: nivel en la salida física 1-2 (los canales ya no salen por ellas, sólo el
    // grupo).
    REQUIRE(rig.waitFor([&] { return outPeak(rig) > -50.0f; }));
    const float after = outPeak(rig);
    CHECK(after > -50.0f);
    std::cout << "[08] despues: nivel en la salida (pico) " << after
              << " dB, por el grupo; la Cadena de Bateria recibe a Bombo y Caja\n";

    // PÁNICO: el motor lo publica y la salida a grupo no se calla (ADR-0013 decisión 6).
    REQUIRE(rig.source.setPanic(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().panic.on; }));
    pump();
    CHECK(rig.source.state().channels[0].outBus == group);
    CHECK(rig.source.state().channels[1].outBus == group);
    CHECK(rack.column(0)->routeRow().text().toStdString() == kArrow + " 4 Bater\xC3\xAD"
                                                                      "a");
    (void)rig.waitFor([] { return false; }, std::chrono::milliseconds(400));
    const float panicked = outPeak(rig);
    CHECK(panicked > -50.0f); // el pánico no calla la salida a grupo: Bombo y Caja siguen sonando por Baterí" "a
    std::cout << "[08] PANICO activo (engine.panic.on = true): Bombo.outBus y Caja.outBus siguen en " << toString(group)
              << "; nivel en la salida (pico) " << panicked << " dB\n";
    paintShell(shell, "08-05-panico-bateria-motor-real.png");
    REQUIRE(rig.source.setPanic(false) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return !rig.source.state().panic.on; }));
}

TEST_CASE_METHOD(JuceFixture,
                 "ws166a real: with SHOW Va a and the new group open dimmed and no order leaves for the engine",
                 "[ws166a][ui][real][show]")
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
    rack.column(0)->routeRow().onClick();
    REQUIRE(rack.routeMenuOpen());
    bool sawNew = false;
    for (const auto& e : rack.routeMenuPanel()->entries())
        if (!e.separator)
        {
            CHECK(e.dimmed);
            sawNew = sawNew || e.id == "group:new";
        }
    CHECK(sawNew);
    CHECK(rack.routeMenuPanel()->message().toStdString() == routeShowReason());
    paintShell(shell, "08-06-va-a-show-motor-real.png");
    REQUIRE(rig.waitFor(
        [&] { return rig.outcomeOf("show.set") != nullptr; })); // WS-270 r2: la respuesta, no sólo el estado
    const int orders = static_cast<int>(rig.outcomes.size());
    const int noticesBefore = alertsprobe::rackNotices(rack).count();
    REQUIRE(rack.chooseRouteMenuEntry("group:new"));
    (void)rig.waitFor([] { return false; }, std::chrono::milliseconds(150));
    backlinedsp::testing::expectResponseCount(rig, static_cast<std::size_t>(orders), 0); // la orden ni siquiera sale
    CHECK(rack.templateEntryPanel() == nullptr);
    CHECK(alertsprobe::rackNotices(rack).count() == noticesBefore + 1); // el motivo, una vez
    // Y el motor, si se le pidiera, también contesta bloqueado.
    CHECK(rig.source.addGroupFrom(ChannelId{1}, "X") == CommandResult::Locked);
    CHECK(rig.source.setChannelOutBus(ChannelId{1}, ChannelId{3}) == CommandResult::Locked);
    CHECK(rig.source.state().channels.size() == 3);
    std::cout << "[08] SHOW: lista atenuada con \"" << routeShowReason()
              << "\", 0 ordenes al motor, addGroupFrom y setChannelOutBus responden Locked\n";
}

TEST_CASE_METHOD(JuceFixture, "ws166a real: the engine refuses a loop through groups and the list dims it before",
                 "[ws166a][ui][real][loop]")
{
    SimRig rig({}, liveSession, volt2Simulated());
    REQUIRE(rig.waitFor([&] { return rig.running() && rig.source.state().io.outputNames.size() == 2; }));
    // Dos grupos: Bombo -> G4, y G4 -> G5; G5 no puede salir por G4.
    REQUIRE(rig.source.addGroupFrom(ChannelId{1}, "G4") == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == 4; }));
    REQUIRE(rig.source.addGroupFrom(ChannelId{4}, "G5") == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == 5; }));
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels[3].outBus == ChannelId{5}; }));
    const auto entries = goesToEntries(rig.source.state(), ChannelId{5}, false);
    const auto g4 = std::find_if(entries.begin(), entries.end(), [](const RouteEntry& e) { return e.id == "group:4"; });
    REQUIRE(g4 != entries.end());
    CHECK(g4->dimmed); // G4 ya llega a G5
    // Aun así, si se pidiera, el motor lo rechaza con routing.cycle y nada cambia.
    const auto outcomesBefore = rig.outcomes.size();
    REQUIRE(rig.source.setChannelOutBus(ChannelId{5}, ChannelId{4}) == CommandResult::Ok);
    // WS-270: la respuesta de la orden anterior (el grupo G5) puede llegar tras tomar la cuenta: se espera la del
    // ciclo.
    // WS-316: se busca la respuesta con ese código desde la marca (no `back()`: después puede llegar un aviso).
    const auto cycleAnswer = [&]() -> const CommandOutcome*
    {
        for (std::size_t i = outcomesBefore; i < rig.outcomes.size(); ++i)
            if (rig.outcomes[i].errorCode == "routing.cycle" && rig.outcomes[i].type != "notice")
                return &rig.outcomes[i];
        return nullptr;
    };
    const bool cycleAnswered = rig.waitFor([&] { return cycleAnswer() != nullptr; }, std::chrono::milliseconds(15000));
    CAPTURE(backlinedsp::testing::describeOutcomes(rig.outcomes));
    REQUIRE(cycleAnswered);
    CHECK(cycleAnswer()->errorCode == "routing.cycle");
    CHECK_FALSE(rig.source.state().channels[4].outBus.isValid());
    std::cout << "[08] bucle: la lista atenua \"" << g4->text << "\" (" << g4->reason
              << "); el motor, si se le pide, responde " << cycleAnswer()->errorCode << " y no cambia nada\n";
}

TEST_CASE_METHOD(JuceFixture,
                 "ws166a real: a group name with accents and enye survives the protocol and shows in the rack",
                 "[ws166a][ui][real][qa]")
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
    rack.column(0)->routeRow().onClick();
    REQUIRE(rack.chooseRouteMenuEntry("group:new"));
    auto* entry = rack.templateEntryPanel();
    REQUIRE(entry != nullptr);
    const std::string wanted = "Percusi\xC3\xB3n \xC3\xB1"
                               "and\xC3\xBA";
    entry->setName(juce::String::fromUTF8(wanted.c_str()));
    REQUIRE(entry->submit());
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == 4; }));
    pump();
    CHECK(rig.source.state().channels[3].name == wanted);
    CHECK(rack.column(0)->routeRow().text().toStdString() == kArrow + " 4 " + wanted);
    std::cout << "[08] nombre con acentos y enye por el protocolo: \"" << rig.source.state().channels[3].name << "\"\n";
}
