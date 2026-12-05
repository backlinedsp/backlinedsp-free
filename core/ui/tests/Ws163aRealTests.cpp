// WS-163 (a): el lienzo de la Consola y la Entrada editable, sobre el motor REAL en proceso (SimRig: EngineOptions con
// carpeta de datos temporal y puerto propios, audio simulado de 2 entradas y 2 salidas como la Volt 2,
// ProtocolRackSource conectado) y la app completa (AppShell) pintada fuera de pantalla. Recorre un canal con dos ramas
// («Bajo», con «Comp bajo» y «EQ bajo» en paralelo; los plugins no se cargan: no hay escáner), lee el ⊕ del fin de
// canal, cambia la Entrada de «Ent 2» a «Ent 1» (una orden `channel.set`), pasa a estéreo con el aviso previo (ninguna
// orden hasta confirmar, después una) y comprueba SHOW. Sin ventanas reales, sin dispositivos de audio y sin entrada
// simulada. Con WS_163_OUT=<carpeta> guarda PNG; lo que se cuenta sale por «[08]» para la evidencia. Nombres de
// TEST_CASE sólo ASCII (ctest/Windows).

#include "Ws060aSupport.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/ChannelsLogic.h"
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

void paintShell(AppShell& shell, const std::string& name)
{
    const auto image = shell.createComponentSnapshot(shell.getLocalBounds(), true, 1.0f);
    REQUIRE(image.isValid());
    const auto dir = juce::SystemStats::getEnvironmentVariable("WS_163_OUT", {}).toStdString();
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

PluginModel pluginModel(std::uint32_t id, const char* label)
{
    PluginModel p;
    p.id = PluginId{id};
    p.label = label;
    p.ref.format = PluginFormatId::Vst3;
    p.ref.uid = std::string("ws163a-") + std::to_string(id);
    p.ref.name = label;
    return p;
}

/// Sesión: 1 «Voz» (Ent 1, lineal, un plugin), 2 «Bajo» (Ent 2) con «Comp bajo» y «EQ bajo» en dos ramas paralelas
/// hacia el fin de canal, 3 «Reverb» (bus). Ningún plugin llega a cargarse (no hay escáner).
void liveSession(SessionModel& s)
{
    s.channels = {channelModel(1, "Voz", {1}, {1, 2}, false), channelModel(2, "Bajo", {2}, {1, 2}, false),
                  channelModel(3, "Reverb", {}, {1, 2}, true)};
    s.channels[0].color = "#E0A030";
    s.channels[1].color = "#30A0E0";
    s.plugins = {pluginModel(1, "EQ voz"), pluginModel(2, "Comp bajo"), pluginModel(3, "EQ bajo")};
    s.channels[0].chain = {PluginId{1}};
    s.channels[1].chain = {PluginId{2}, PluginId{3}};
    const Endpoint in{EndpointKind::In, 0};
    const Endpoint pre{EndpointKind::Pre, 0};
    s.channels[1].routing = {{in, {EndpointKind::Plugin, 2}, InputPort::Main},
                             {in, {EndpointKind::Plugin, 3}, InputPort::Main},
                             {{EndpointKind::Plugin, 2}, pre, InputPort::Main},
                             {{EndpointKind::Plugin, 3}, pre, InputPort::Main}};
    s.snapshots.clear();
    s.nextId = {4u, 4u, 1, 1};
}

int channelSets(const SimRig& rig)
{
    return static_cast<int>(std::count_if(rig.outcomes.begin(), rig.outcomes.end(),
                                          [](const CommandOutcome& o) { return o.type == "channel.set"; }));
}

std::string nodesText(const ChainState& st)
{
    std::string text;
    for (const auto& n : st.nodes)
        text += (text.empty() ? "" : " | ") + n.label;
    return text;
}
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws163a real: a channel with two branches reads as Input, branches and one join dot, and the Input "
                 "is changed with one channel.set order",
                 "[ws163a][ui][real]")
{
    SimRig rig({}, liveSession, volt2Simulated());
    REQUIRE(rig.waitFor([&] { return rig.running() && rig.source.state().io.inputNames.size() == 2; }));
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
    std::cout
        << "[08] arnes: motor real en proceso (SimRig: createEngine con carpeta de datos temporal y puerto propio, "
           "audio simulado), dispositivo simulado "
        << rig.source.state().io.inputNames.size() << "x" << rig.source.state().io.outputNames.size()
        << " (como la Volt 2), ProtocolRackSource + AppShell 1366x768 Normal pintado fuera de pantalla\n";
    std::cout
        << "[08] sesion: 1 Voz (Ent 1, un plugin, lineal), 2 Bajo (Ent 2, \"Comp bajo\" y \"EQ bajo\" en dos ramas "
           "paralelas hacia el fin de canal; ningun plugin cargado: sin escaner), 3 Reverb (bus)\n";

    // CADENA, canal 1: una fila.
    rack.showMode(Mode::Chain);
    pump();
    auto* chain = rack.chainView();
    REQUIRE(chain != nullptr);
    REQUIRE(rack.chainVisible());
    chain->setChannel(ChannelId{1});
    pump();
    REQUIRE(chain->state().valid);
    std::cout << "[08] 1. canal 1 \"Voz\" (lineal): nodos del lienzo = " << nodesText(chain->state()) << "; filas "
              << chain->state().rowCount << ", columnas " << chain->state().columnCount << "\n";
    CHECK(chain->state().rowCount == 1);
    CHECK(chain->state().nodes.size() == 3); // Entrada, EQ voz y el fin de canal
    for (const auto& n : chain->state().nodes)
    {
        CHECK(n.kind != ChainNodeKind::Trim);
        CHECK(n.kind != ChainNodeKind::Output);
        CHECK(n.kind != ChainNodeKind::Send);
    }
    paintShell(shell, "08-01-canal-lineal-motor-real.png");

    // ›: el canal 2 con dos ramas.
    chain->stepChannel(+1);
    pump();
    REQUIRE(chain->channel() == ChannelId{2});
    const auto& st = chain->state();
    std::cout << "[08] 2. canal 2 \"Bajo\" (dos ramas): nodos = " << nodesText(st) << "; filas " << st.rowCount
              << ", columnas " << st.columnCount << "\n";
    const auto* end = st.findNode(makeNodeId(NodeSpace::ChannelPre, 2));
    REQUIRE(end != nullptr);
    CHECK(end->inputs == 2);
    CHECK(hasJoin(*end));
    CHECK(joinCaption(st, *end).rfind("2 ramas", 0) == 0);
    CHECK(st.rowCount == 2);
    std::cout << "[08]    fin de canal \"" << end->label << "\" con puerto \"" << end->badge
              << "\" y el \xE2\x8A\x95 \"" << joinCaption(st, *end) << "\"; linea de estado del nodo = \""
              << nodeStatus(st, *end).text << "\"\n";
    CHECK(nodeStatus(st, *end).text == joinCaption(st, *end));
    paintShell(shell, "08-02-canal-dos-ramas-motor-real.png");

    // La Entrada editable: «Ent 2 ▾».
    auto* cell = chain->canvas().patchCellFor(makeNodeId(NodeSpace::ChannelInput, 2));
    REQUIRE(cell != nullptr);
    CHECK(cell->port() == "Ent 2");
    std::cout << "[08] 3. selector de la Entrada = \"" << cell->port().toStdString() << " \xE2\x96\xBE\" ("
              << cell->getWidth() << "x" << cell->getHeight() << " px)\n";

    const int ordersBefore = static_cast<int>(rig.outcomes.size());
    const int setsBefore = channelSets(rig);
    int taps = 1; // toque 1: el selector
    cell->onClick();
    REQUIRE(chain->overlayOpen());
    std::string listed;
    for (const auto& e : chain->overlayEntries())
        listed += (listed.empty() ? "" : " | ") + e.text;
    std::cout << "[08]    toque 1, lista \"" << chain->choicePanel().title().toStdString() << "\": " << listed << "\n";
    paintShell(shell, "08-03-entrada-lista-motor-real.png");
    const auto optionOf = [&](const std::vector<int>& ports)
    {
        const ChannelView* view = nullptr;
        for (const auto& c : rig.source.state().channels)
            if (c.id == ChannelId{2})
                view = &c;
        REQUIRE(view != nullptr);
        const auto options = patchOptions(rig.source.state(), *view, true);
        for (std::size_t i = 0; i < options.size(); ++i)
            if (options[i].ports == ports)
                return "patch:" + std::to_string(i);
        FAIL("opcion de entrada inexistente");
        return std::string();
    };
    ++taps; // toque 2: «Ent 1»
    REQUIRE(chain->chooseEntry(optionOf({1})));
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels[1].in == std::vector<int>{1}; }));
    REQUIRE(rig.waitFor(
        [&]
        {
            return static_cast<int>(rig.outcomes.size()) >= ordersBefore + 1;
        })); // WS-270 r2: la respuesta, no sólo el estado
    pump();
    CHECK(taps == 2);
    CHECK(channelSets(rig) == setsBefore + 1);
    CHECK(static_cast<int>(rig.outcomes.size()) == ordersBefore + 1); // y ninguna otra orden de ningún tipo
    CHECK(rig.outcomes.back().type == "channel.set");
    CHECK(rig.outcomes.back().errorCode.empty());
    cell = chain->canvas().patchCellFor(makeNodeId(NodeSpace::ChannelInput, 2));
    REQUIRE(cell != nullptr);
    CHECK(cell->port() == "Ent 1");
    std::cout << "[08]    toque 2, \"Ent 1\": " << taps
              << " toques; ordenes nuevas al motor: " << (rig.outcomes.size() - static_cast<std::size_t>(ordersBefore))
              << " (" << rig.outcomes.back().type << " in), canal 2 in [" << rig.source.state().channels[1].in.front()
              << "], el selector dice \"" << cell->port().toStdString() << "\"\n";
    paintShell(shell, "08-04-entrada-ent1-motor-real.png");

    // De mono a estéreo: avisa ANTES de qué plugins se reinician; ninguna orden hasta confirmar.
    const int ordersStereo = static_cast<int>(rig.outcomes.size());
    cell->onClick();
    REQUIRE(chain->overlayOpen());
    REQUIRE(chain->chooseEntry(optionOf({1, 2})));
    REQUIRE(chain->overlayOpen());
    CHECK(chain->choicePanel().message().toStdString() == "Los 2 plugins de Bajo se reiniciar\xC3\xA1n");
    (void)rig.waitFor([] { return false; }, std::chrono::milliseconds(150));
    CHECK(static_cast<int>(rig.outcomes.size()) == ordersStereo); // el aviso no manda nada
    CHECK(rig.source.state().channels[1].in == std::vector<int>{1});
    std::cout << "[08] 4. mono -> estereo: aviso previo \"" << chain->choicePanel().message().toStdString()
              << "\"; ordenes nuevas hasta confirmar: "
              << (rig.outcomes.size() - static_cast<std::size_t>(ordersStereo)) << "\n";
    paintShell(shell, "08-05-aviso-ancho-motor-real.png");
    // Cancelar: sigue igual.
    chain->closeOverlay();
    (void)rig.waitFor([] { return false; }, std::chrono::milliseconds(150));
    CHECK(static_cast<int>(rig.outcomes.size()) == ordersStereo);
    // Confirmar: una orden.
    chain->canvas().patchCellFor(makeNodeId(NodeSpace::ChannelInput, 2))->onClick();
    REQUIRE(chain->chooseEntry(optionOf({1, 2})));
    REQUIRE(chain->overlayOpen());
    REQUIRE(chain->chooseEntry("apply"));
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels[1].in == std::vector<int>{1, 2}; }));
    REQUIRE(rig.waitFor(
        [&]
        {
            return static_cast<int>(rig.outcomes.size()) >= ordersStereo + 1;
        })); // WS-270 r2: la respuesta, no sólo el estado
    pump();
    CHECK(static_cast<int>(rig.outcomes.size()) == ordersStereo + 1);
    CHECK(rig.outcomes.back().type == "channel.set");
    CHECK(chain->canvas().patchCellFor(makeNodeId(NodeSpace::ChannelInput, 2))->port() == "Ent 1-2");
    std::cout << "[08]    cancelar: 0 ordenes; confirmar: 1 orden (" << rig.outcomes.back().type << "), canal 2 in ["
              << rig.source.state().channels[1].in.front() << "," << rig.source.state().channels[1].in.back()
              << "], el selector dice \""
              << chain->canvas().patchCellFor(makeNodeId(NodeSpace::ChannelInput, 2))->port().toStdString() << "\"\n";
    paintShell(shell, "08-06-entrada-estereo-motor-real.png");

    // Un bus no tiene selector.
    chain->setChannel(ChannelId{3});
    pump();
    CHECK(chain->canvas().patchCellFor(makeNodeId(NodeSpace::ChannelInput, 3)) == nullptr);
    std::cout << "[08] 5. canal 3 \"Reverb\" (bus): sin selector de Entrada; nodos = " << nodesText(chain->state())
              << "\n";
}

TEST_CASE_METHOD(JuceFixture, "ws163a real: with SHOW the Input list opens dimmed and no order leaves for the engine",
                 "[ws163a][ui][real][show]")
{
    SimRig rig({}, liveSession, volt2Simulated());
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
    auto& rack = shell.rack();
    rack.showMode(Mode::Chain);
    pump();
    auto* chain = rack.chainView();
    REQUIRE(chain != nullptr);
    chain->setChannel(ChannelId{2});
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    pump();
    auto* cell = chain->canvas().patchCellFor(makeNodeId(NodeSpace::ChannelInput, 2));
    REQUIRE(cell != nullptr);
    CHECK(cell->locked());
    CHECK(cell->port() == "Ent 2"); // con SHOW la entrada se lee
    cell->onClick();
    REQUIRE(chain->overlayOpen());
    CHECK(chain->choicePanel().message().toStdString() == routingShowReason());
    REQUIRE_FALSE(chain->overlayEntries().empty());
    for (const auto& e : chain->overlayEntries())
        CHECK(e.dimmed);
    paintShell(shell, "08-07-entrada-show-motor-real.png");
    REQUIRE(rig.waitFor(
        [&] { return rig.outcomeOf("show.set") != nullptr; })); // WS-270 r2: la respuesta, no sólo el estado
    const int orders = static_cast<int>(rig.outcomes.size());
    REQUIRE(chain->chooseEntry("patch:2"));
    (void)rig.waitFor([] { return false; }, std::chrono::milliseconds(150));
    CHECK(static_cast<int>(rig.outcomes.size()) == orders); // la orden ni siquiera sale
    CHECK(rig.source.state().channels[1].in == std::vector<int>{2});
    // Y el motor, si se le pidiera, también contesta bloqueado.
    CHECK(rig.source.setChannelPatch(ChannelId{2}, true, {1}) == CommandResult::Locked);
    std::cout << "[08] SHOW: lista atenuada con \"" << routingShowReason()
              << "\", 0 ordenes al motor, canal 2 sigue en [" << rig.source.state().channels[1].in.front() << "]\n";
}
