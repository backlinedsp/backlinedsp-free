// WS-166 (b): avisos y toma del envío sobre el motor REAL en proceso (SimRig: EngineOptions con carpeta de datos y
// puertos propios, audio simulado de 2 entradas y 2 salidas como la Volt 2, ProtocolRackSource conectado) y la app
// completa (AppShell) pintada fuera de pantalla. Recorre (1) quitar un grupo con dos canales: la Cadena/Rack avisa de
// quién sale por él, tras confirmar el motor (WS-164, D8) pasa los dos canales a la salida física del grupo y siguen
// sonando; (2) la toma de un envío: «⋯» -> «Toma» manda UNA orden `send.set {from}` cada vez y el estado publicado la
// refleja (se LEE el campo `from`, también en la toma clásica: trim <-> pre); (3) con SHOW la toma está bloqueada y el
// motor responde `show.locked`. Los plugins de la sesión no se cargan (sin escáner, ningún .vst3). Sin ventanas reales,
// sin dispositivos de audio y sin entrada simulada. Con WS_166B_OUT=<carpeta> guarda PNG; lo que se cuenta sale por
// «[08]» para la evidencia. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "OutcomeSupport.h"
#include "Ws060aSupport.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/RemoveLogic.h"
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
    const auto dir = juce::SystemStats::getEnvironmentVariable("WS_166B_OUT", {}).toStdString();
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

/// Sesión del grupo: 1 «Bombo» (entrada 1) y 2 «Caja» (entrada 2) salen por 1-2; 3 «Reverb» es un bus de efecto.
void drumSession(SessionModel& s)
{
    s.channels = {channelModel(1, "Bombo", {1}, {1, 2}, false), channelModel(2, "Caja", {2}, {1, 2}, false),
                  channelModel(3, "Reverb", {}, {1, 2}, true)};
    s.channels[0].color = "#E0A030";
    s.channels[1].color = "#30A0E0";
    s.plugins.clear();
    s.snapshots.clear();
    s.nextId = {4u, 1, 1, 1};
}

/// Sesión de la toma: 1 «Voz» (entrada 1, «EQ voz» sin cargar) y 2 «Reverb» (bus de efecto).
void tapSession(SessionModel& s)
{
    s.channels = {channelModel(1, "Voz", {1}, {1, 2}, false), channelModel(2, "Reverb", {}, {1, 2}, true)};
    s.channels[0].color = "#E0A030";
    PluginModel eq;
    eq.id = PluginId{1};
    eq.label = "EQ voz";
    eq.ref.format = PluginFormatId::Vst3;
    eq.ref.uid = "ws166b-eq-voz";
    eq.ref.name = "EQ voz";
    s.plugins = {eq};
    s.channels[0].chain = {PluginId{1}};
    s.snapshots.clear();
    s.nextId = {3u, 2, 1, 1};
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

const SendLine* sendOf(const SimRig& rig, std::uint32_t channel)
{
    for (const auto& c : rig.source.state().channels)
        if (c.id == ChannelId{channel} && !c.sends.empty())
            return &c.sends.front();
    return nullptr;
}

std::vector<std::string> ids(const std::vector<ChoiceEntry>& entries)
{
    std::vector<std::string> out;
    for (const auto& e : entries)
        if (!e.separator)
            out.push_back(e.id);
    return out;
}

struct Shell
{
    explicit Shell(SimRig& rig_) : rig(rig_), shell(rig_.source, shellOptions())
    {
        shell.setSize(1366, 768);
        shell.setTextFocusProbe([] { return false; });
        pump();
    }
    void pump()
    {
        rig.waitFor([] { return false; }, std::chrono::milliseconds(150));
        now += 100;
        shell.refresh(now);
    }
    SimRig& rig;
    AppShell shell;
    juce::uint32 now = 1000;
};
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws166b real: removing a group warns who goes out through it and Bombo and Caja keep sounding through "
                 "the physical outputs",
                 "[ws166b][ui][real][remove]")
{
    SimRig rig({}, drumSession, volt2Simulated());
    REQUIRE(rig.waitFor([&] { return rig.running() && rig.source.state().io.outputNames.size() == 2; }));
    Shell s(rig);
    auto& rack = s.shell.rack();
    rack.showMode(Mode::Rack);
    s.pump();
    // «Batería» con Bombo y Caja dentro: dos órdenes (`channel.addBus {outFrom}` y `channel.set {outBus}`).
    REQUIRE(rig.source.addGroupFrom(ChannelId{1}, "Bater\xC3\xAD"
                                                  "a") == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == 4; }));
    const auto group = rig.source.state().channels[3].id;
    REQUIRE(rig.source.setChannelOutBus(ChannelId{2}, group) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels[1].outBus == group; }));
    s.pump();
    CHECK(rig.source.state().channels[0].out.empty());
    CHECK(rig.source.state().channels[1].out.empty());
    CHECK(rig.source.state().channels[3].out == std::vector<int>{1, 2});
    REQUIRE(rig.waitFor([&] { return !rig.source.outputMeters().empty() && outPeak(rig) > -50.0f; }));
    std::cout << "[08] antes: Bombo.outBus=" << toString(rig.source.state().channels[0].outBus)
              << " Caja.outBus=" << toString(rig.source.state().channels[1].outBus)
              << " (sin salida fisica propia), el grupo "
              << "sale por Sal 1-2; nivel en la salida (pico) " << outPeak(rig) << " dB\n";
    paintShell(s.shell, "08-b1-grupo-con-dos-canales.png");

    // Quitar el grupo desde el menú «⋯» de su tira: avisa de quién sale por él y a dónde pasarán.
    // WS-270: la respuesta de la última orden (setChannelOutBus) puede llegar después del estado; se espera antes de
    // contar.
    REQUIRE(rig.waitFor(
        [&]
        {
            return std::any_of(rig.outcomes.begin(), rig.outcomes.end(),
                               [](const CommandOutcome& o) { return o.type == "channel.set"; });
        }));
    const int ordersBefore = static_cast<int>(rig.outcomes.size());
    rack.openChannelMenu(group);
    REQUIRE(rack.channelMenuOpen());
    REQUIRE(rack.chooseChannelMenuEntry("remove-channel"));
    REQUIRE(rack.channelMenuOpen()); // pide confirmación
    const auto message = rack.channelMenuPanel()->message().toStdString();
    CHECK(message == "Salen por \xC3\xA9l: 1 Bombo, 2 Caja; pasar\xC3\xA1n a Sal 1-2.");
    std::cout << "[08] aviso al quitar el grupo: \"" << message << "\"\n";
    paintShell(s.shell, "08-b2-aviso-al-quitar-el-grupo.png");
    REQUIRE(rack.chooseChannelMenuEntry("remove-confirm"));
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == 3; }));
    REQUIRE(
        rig.waitFor([&] { return countOf(rig, "channel.remove") == 1; })); // WS-270 r2: la respuesta, no sólo el estado
    s.pump();
    CHECK(countOf(rig, "channel.remove") == 1);
    backlinedsp::testing::expectResponseCount(rig, static_cast<std::size_t>(ordersBefore), 1); // UNA orden
    for (const auto& o : rig.outcomes)
        CHECK(o.errorCode.empty());
    // El motor (WS-164, D8) pasa los dos canales a la salida física del grupo: ya no hay un `outBus` huérfano.
    for (std::size_t i : {0u, 1u})
    {
        CHECK_FALSE(rig.source.state().channels[i].outBus.isValid());
        CHECK(rig.source.state().channels[i].out == std::vector<int>{1, 2});
        CHECK(rack.column(static_cast<int>(i))->routeRow().text().toStdString() == kArrow + " Sal 1-2");
    }
    REQUIRE(rig.waitFor([&] { return outPeak(rig) > -50.0f; }));
    std::cout
        << "[08] despues de quitar el grupo (1 orden channel.remove): Bombo.out=[1,2] Caja.out=[1,2], sin outBus; "
           "nivel en la salida (pico) "
        << outPeak(rig) << " dB: siguen sonando por la salida fisica del grupo\n";
    paintShell(s.shell, "08-b3-canales-por-la-salida-fisica.png");
}

TEST_CASE_METHOD(JuceFixture,
                 "ws166b real: the tap of a send changes with one send.set order each time and the published state "
                 "says where it comes from",
                 "[ws166b][ui][real][tap]")
{
    SimRig rig({}, tapSession, volt2Simulated());
    REQUIRE(rig.waitFor([&] { return rig.running() && rig.source.state().io.outputNames.size() == 2; }));
    Shell s(rig);
    auto& rack = s.shell.rack();
    rack.showMode(Mode::Chain);
    auto* chain = rack.chainView();
    REQUIRE(chain != nullptr);
    chain->setChannel(ChannelId{1});
    s.pump();
    REQUIRE(rig.source.addSend(ChannelId{1}, SendTarget::toBus(ChannelId{2}), false, -6.0f, false) ==
            CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return sendOf(rig, 1) != nullptr; }));
    s.pump();
    // La interfaz LEE el `from` publicado: la toma clásica post-fader llega como «trim».
    REQUIRE(sendOf(rig, 1)->tap.kind == SendTap::Kind::Trim);
    auto* row = chain->column().rowFor(ChannelId{2});
    REQUIRE(row != nullptr);
    CHECK(row->data().tapText == "Final del canal");
    std::cout << "[08] envio Voz -> Reverb (post, -6 dB): toma publicada trim, la fila dice \"" << row->data().tapText
              << "\"\n";
    paintShell(s.shell, "08-b4-envio-toma-clasica.png");

    REQUIRE(rig.waitFor([&] { return countOf(rig, "send.add") == 1; })); // WS-270 r2: la respuesta, no sólo el estado
    const int ordersBefore = static_cast<int>(rig.outcomes.size());
    // 1) «⋯» -> «Después de EQ voz» (por el mismo camino de la fuente: el plugin de la sesión no está cargado, así que
    // la interfaz lo ofrece atenuado y la orden se manda a la fuente).
    row->more.onClick();
    REQUIRE(chain->overlayOpen());
    CHECK(ids(chain->overlayEntries()) == std::vector<std::string>{"tap:out", "tap:pl:1", "tap:in"});
    paintShell(s.shell, "08-b5-menu-toma-abierto.png");
    chain->choicePanel().onCancel();
    SendTap afterEq;
    afterEq.kind = SendTap::Kind::Plugin;
    afterEq.plugin = PluginId{1};
    REQUIRE(rig.source.setSendTap(ChannelId{1}, sendOf(rig, 1)->id, afterEq) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return sendOf(rig, 1)->tap.kind == SendTap::Kind::Plugin; }));
    REQUIRE(rig.waitFor([&] { return countOf(rig, "send.set") == 1; })); // WS-270 r2: la respuesta, no sólo el estado
    s.pump();
    CHECK(sendOf(rig, 1)->tap == afterEq);
    CHECK(sendOf(rig, 1)->gainDb == -6.0f); // el nivel no se toca
    CHECK(countOf(rig, "send.set") == 1);
    chain->refresh();
    row = chain->column().rowFor(ChannelId{2});
    CHECK(row->data().tapText == "Despu\xC3\xA9s de \xC2\xAB"
                                 "EQ voz\xC2\xBB");
    std::cout << "[08] 1 orden send.set {from: pl1}: el estado publica la toma Plugin pl1 y la fila dice \""
              << row->data().tapText << "\"\n";
    paintShell(s.shell, "08-b6-toma-despues-de-eq.png");

    // 2) «⋯» -> «Entrada (seca)»: por la propia interfaz, una orden.
    row->more.onClick();
    REQUIRE(chain->overlayOpen());
    REQUIRE(chain->chooseEntry("tap:in"));
    REQUIRE(rig.waitFor([&] { return sendOf(rig, 1)->tap.kind == SendTap::Kind::Input; }));
    REQUIRE(rig.waitFor([&] { return countOf(rig, "send.set") == 2; })); // WS-270 r2: la respuesta, no sólo el estado
    s.pump();
    CHECK(countOf(rig, "send.set") == 2);
    backlinedsp::testing::expectResponseCount(rig, static_cast<std::size_t>(ordersBefore), 2); // ninguna otra orden
    CHECK(chain->column().rowFor(ChannelId{2})->data().tapText == "Entrada (seca)");
    std::cout << "[08] 1 orden send.set {from: in}: toma Input, la fila dice \"Entrada (seca)\"; "
              << (rig.outcomes.size() - static_cast<std::size_t>(ordersBefore)) << " ordenes en total\n";
    paintShell(s.shell, "08-b7-toma-entrada-seca.png");
    // El lienzo dice de dónde sale: la Entrada lleva la marca «→ Reverb».
    REQUIRE(chain->canvas().tapMarkers().size() == 1);
    const auto* marked = chain->state().findNode(chain->canvas().tapMarkers().front().node);
    REQUIRE(marked != nullptr);
    CHECK(marked->kind == ChainNodeKind::Input);
    CHECK(chain->canvas().tapMarkers().front().text == kArrow + " Reverb");

    // 3) Elegir la vigente no manda nada; la clásica vuelve a la que diga `pre` y se LEE como trim.
    chain->column().rowFor(ChannelId{2})->more.onClick();
    REQUIRE(chain->chooseEntry("tap:in"));
    CHECK(countOf(rig, "send.set") == 2);
    chain->column().rowFor(ChannelId{2})->more.onClick();
    REQUIRE(chain->chooseEntry("tap:out"));
    REQUIRE(rig.waitFor([&] { return sendOf(rig, 1)->tap.kind == SendTap::Kind::Trim; }));
    s.pump();
    CHECK(countOf(rig, "send.set") == 3);
    // 4) En una toma clásica, Post/Pre cambia también la toma publicada (trim <-> pre): se lee, no se deduce.
    REQUIRE(rig.source.setSendPre(ChannelId{1}, sendOf(rig, 1)->id, true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return sendOf(rig, 1)->tap.kind == SendTap::Kind::Pre; }));
    s.pump();
    chain->refresh();
    CHECK(chain->column().rowFor(ChannelId{2})->data().tapText == "Final del canal, antes del fader");
    std::cout << "[08] toma clasica con Pre: el estado publica from=pre y la fila dice \""
              << chain->column().rowFor(ChannelId{2})->data().tapText << "\"\n";
    for (const auto& o : rig.outcomes)
        CHECK(o.errorCode.empty());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws166b real: with SHOW the tap is locked with its reason, the engine answers show.locked and the "
                 "level stays alive",
                 "[ws166b][ui][real][tap][show]")
{
    SimRig rig({}, tapSession, volt2Simulated());
    REQUIRE(rig.waitFor([&] { return rig.running() && rig.source.state().io.outputNames.size() == 2; }));
    Shell s(rig);
    auto& rack = s.shell.rack();
    rack.showMode(Mode::Chain);
    auto* chain = rack.chainView();
    REQUIRE(chain != nullptr);
    chain->setChannel(ChannelId{1});
    REQUIRE(rig.source.addSend(ChannelId{1}, SendTarget::toBus(ChannelId{2}), false, -6.0f, false) ==
            CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return sendOf(rig, 1) != nullptr; }));
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    s.pump();
    chain->refresh();
    auto* row = chain->column().rowFor(ChannelId{2});
    REQUIRE(row != nullptr);
    row->more.onClick();
    REQUIRE(chain->overlayOpen());
    for (const auto& e : chain->overlayEntries())
        CHECK(e.dimmed);
    CHECK(chain->choicePanel().message().toStdString() == routingShowReason());
    paintShell(s.shell, "08-b8-toma-con-show.png");
    REQUIRE(rig.waitFor([&] { return countOf(rig, "show.set") >= 1; })); // WS-270 r2: la respuesta, no sólo el estado
    const int orders = static_cast<int>(rig.outcomes.size());
    REQUIRE(chain->chooseEntry("tap:in"));
    (void)rig.waitFor([] { return false; }, std::chrono::milliseconds(150));
    backlinedsp::testing::expectResponseCount(rig, static_cast<std::size_t>(orders), 0); // la orden ni siquiera sale
    CHECK(sendOf(rig, 1)->tap.kind == SendTap::Kind::Trim);
    // Y el motor, si se le pidiera, contesta bloqueado.
    SendTap dry;
    dry.kind = SendTap::Kind::Input;
    CHECK(rig.source.setSendTap(ChannelId{1}, sendOf(rig, 1)->id, dry) == CommandResult::Locked);
    // El nivel y el mute siguen vivos.
    REQUIRE(rig.source.setSendLevel(ChannelId{1}, sendOf(rig, 1)->id, -12.0f, false) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return sendOf(rig, 1)->gainDb == -12.0f; }));
    std::cout << "[08] SHOW: menu Toma atenuado con \"" << routingShowReason()
              << "\", 0 ordenes al motor, setSendTap responde Locked; el nivel del envio sigue vivo (-12 dB)\n";
}
