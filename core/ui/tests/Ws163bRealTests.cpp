// WS-163 (b): la columna «Salida y envíos» sobre el motor REAL en proceso (SimRig: EngineOptions con carpeta de datos
// temporal y puerto propio, audio simulado de 2 entradas y 2 salidas como la Volt 2, ProtocolRackSource conectado) y la
// app completa (AppShell) pintada fuera de pantalla. Cuenta las órdenes que salen: soltar el fader de una fila sin
// envío manda exactamente UNA `send.add` con ese nivel (y ninguna mientras se arrastra, ni al pasar por 0 dB); mover el
// fader de un envío que existe manda `send.set`; M, Post/Pre y quitar, una orden cada uno; «Va a», una `channel.set`;
// SHOW no manda nada de routing. Sin ventanas reales, sin dispositivos de audio y sin entrada simulada. Con
// WS_163_OUT=<carpeta> guarda PNG; lo que se cuenta sale por «[08]» para la evidencia. Nombres de TEST_CASE sólo ASCII
// (ctest/Windows).

#include "OutcomeSupport.h"
#include "SliderTestSupport.h"
#include "Ws060aSupport.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/ChainOutputColumn.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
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

/// Sesión: 1 «Voz» (Ent 1), 2 «Bajo» (Ent 2), 3 «Reverb» y 4 «Delay» (buses). Sin plugins: no hay nada que cargar.
void liveSession(SessionModel& s)
{
    s.channels = {channelModel(1, "Voz", {1}, {1, 2}, false), channelModel(2, "Bajo", {2}, {1, 2}, false),
                  channelModel(3, "Reverb", {}, {1, 2}, true), channelModel(4, "Delay", {}, {1, 2}, true)};
    s.plugins.clear();
    s.snapshots.clear();
    s.nextId = {5u, 1u, 1, 1};
}

int count(const SimRig& rig, const char* type, std::size_t from = 0)
{
    return static_cast<int>(std::count_if(rig.outcomes.begin() + static_cast<std::ptrdiff_t>(from), rig.outcomes.end(),
                                          [type](const CommandOutcome& o) { return o.type == type; }));
}

const SendLine* sendTo(const SimRig& rig, std::size_t channelIndex, std::uint32_t bus)
{
    for (const auto& s : rig.source.state().channels[channelIndex].sends)
        if (s.toBus == ChannelId{bus})
            return &s;
    return nullptr;
}

bool near(float a, float b, float tol = 0.06f)
{
    return std::abs(a - b) <= tol;
}
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws163b real: a send is created from its row with one send.add at the released level and changed with "
                 "send.set, mute, pre and remove, one order each",
                 "[ws163b][ui][real]")
{
    SimRig rig({}, liveSession, volt2Simulated());
    REQUIRE(rig.waitFor([&] { return rig.running() && rig.source.state().io.inputNames.size() == 2; }));
    REQUIRE(rig.source.state().channels.size() == 4);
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
    std::cout
        << "[08] arnes: motor real en proceso (SimRig: createEngine con carpeta de datos temporal y puerto propio, "
           "audio simulado), dispositivo simulado "
        << rig.source.state().io.inputNames.size() << "x" << rig.source.state().io.outputNames.size()
        << ", ProtocolRackSource + AppShell 1366x768 Normal pintado fuera de pantalla\n";
    std::cout << "[08] sesion: 1 Voz, 2 Bajo, 3 Reverb (bus), 4 Delay (bus); sin plugins\n";
    auto& rack = shell.rack();
    rack.showMode(Mode::Chain);
    pump();
    auto* chain = rack.chainView();
    REQUIRE(chain != nullptr);
    chain->setChannel(ChannelId{1});
    pump();
    auto& column = chain->column();
    REQUIRE(column.isVisible());
    REQUIRE(column.rowCount() == 2);
    auto* reverb = column.rowFor(ChannelId{3});
    auto* delay = column.rowFor(ChannelId{4});
    REQUIRE(reverb != nullptr);
    REQUIRE(delay != nullptr);
    std::cout << "[08] 1. canal 1 \"Voz\" en la Cadena: columna con \"" << column.routeCell().port().toStdString()
              << "\", \"" << column.data().pa.toStdString() << "\", fader " << gainText(column.faderSlider().valueDb())
              << " y " << column.rowCount() << " filas: \"" << reverb->data().busName << "\" y \""
              << delay->data().busName << "\"; ambas a -inf y sin envio en el motor ("
              << rig.source.state().channels[0].sends.size() << " envios)\n";
    CHECK(rig.source.state().channels[0].sends.empty());
    CHECK_FALSE(reverb->data().exists());
    paintShell(shell, "08-01-columna-motor-real.png");

    // 1) Soltar el fader de «3 Reverb» a -12 dB: UNA send.add con ese nivel; mientras se arrastra, ninguna.
    const std::size_t base = rig.outcomes.size();
    auto& slider = reverb->fader;
    pressThumb(slider);
    for (const float db : {-30.0f, -10.0f, 0.0f, 3.0f, -3.0f, -12.0f}) // pasa por 0 dB y por encima
    {
        slider.dragAt(slider.xForDb(db));
        pump();
        backlinedsp::testing::expectResponseCount(rig, base, 0); // ninguna orden mientras se arrastra
        CHECK(rig.source.state().channels[0].sends.empty());     // y el motor no tiene ningún envío intermedio
    }
    slider.releaseAt(slider.xForDb(-12.0f));
    REQUIRE(rig.waitFor([&] { return sendTo(rig, 0, 3) != nullptr; }));
    // WS-316: la respuesta de SU orden (`send.add`), no un resultado cualquiera ni la última de la lista.
    (void)backlinedsp::testing::expectAnswer(rig, "send.add", base);
    pump();
    const auto* created = sendTo(rig, 0, 3);
    REQUIRE(created != nullptr);
    CHECK(count(rig, "send.add", base) == 1);
    CHECK(count(rig, "send.set", base) == 0);
    backlinedsp::testing::expectResponseCount(rig, base, 1); // y ninguna otra orden de ningún tipo
    CHECK(near(created->gainDb, -12.0f));
    CHECK_FALSE(created->pre);
    CHECK_FALSE(created->mute);
    std::cout << "[08] 2. fader de \"3 Reverb\": pulsar a -40, arrastrar por -30, -10, 0, +3, -3 y soltar a -12 dB: "
              << "ordenes nuevas " << (rig.outcomes.size() - base)
              << " (send.add), envios del canal 1 en el motor: " << rig.source.state().channels[0].sends.size()
              << ", nivel " << gainText(created->gainDb) << ", " << (created->pre ? "pre" : "post") << "-fader, mute "
              << (created->mute ? "si" : "no") << "; la fila dice " << reverb->value.text().toStdString() << "\n";
    CHECK(reverb->data().exists());
    paintShell(shell, "08-02-envio-creado-motor-real.png");

    // 2) Mover el fader de un envío que existe: send.set, no otro send.add.
    const std::size_t afterAdd = rig.outcomes.size();
    reverb = column.rowFor(ChannelId{3});
    REQUIRE(reverb != nullptr);
    auto& sendFader =
        reverb->fader; // WS-316: del `reverb` recién pedido, no la referencia tomada antes de crear el envío
    dragSliderToX(sendFader, sendFader.xForDb(-5.0f));
    const bool gainApplied = rig.waitFor([&] { return near(sendTo(rig, 0, 3)->gainDb, -5.0f); });
    // WS-316: diagnóstico si el nivel no llega (qué nivel tiene el envío y el fader, y qué respondió el motor).
    CAPTURE(sendTo(rig, 0, 3)->gainDb, sendFader.valueDb(), column.rebuilds(),
            backlinedsp::testing::describeOutcomes(rig.outcomes));
    REQUIRE(gainApplied);
    (void)backlinedsp::testing::expectAnswer(rig, "send.set", afterAdd); // WS-316: la respuesta de su orden
    pump();
    CHECK(count(rig, "send.add", afterAdd) == 0);
    CHECK(count(rig, "send.set", afterAdd) == 1); // una sola orden por el gesto (soltar no la repite)
    CHECK(rig.source.state().channels[0].sends.size() == 1);
    std::cout << "[08] 3. mover el fader de \"3 Reverb\" a -5 dB: send.set x" << count(rig, "send.set", afterAdd)
              << ", send.add x" << count(rig, "send.add", afterAdd) << ", nivel en el motor "
              << gainText(sendTo(rig, 0, 3)->gainDb) << "\n";

    // 3) M, Post/Pre y quitar: una orden cada uno.
    const std::size_t beforeMute = rig.outcomes.size();
    reverb->mute.onClick();
    REQUIRE(rig.waitFor([&] { return sendTo(rig, 0, 3)->mute; }));
    (void)backlinedsp::testing::expectAnswer(rig, "send.set", beforeMute); // WS-316: la respuesta de su orden
    pump();
    backlinedsp::testing::expectResponseCount(rig, beforeMute, 1);
    CHECK(near(sendTo(rig, 0, 3)->gainDb, -5.0f)); // el mute no toca el nivel
    reverb->mute.onClick();
    REQUIRE(rig.waitFor([&] { return !sendTo(rig, 0, 3)->mute; }));
    (void)backlinedsp::testing::expectAnswer(rig, "send.set", beforeMute,
                                             2); // WS-316: la segunda respuesta de send.set
    pump();
    const std::size_t beforePre = rig.outcomes.size();
    CHECK(reverb->pre.text() == "Post");
    reverb->pre.onClick();
    REQUIRE(rig.waitFor([&] { return sendTo(rig, 0, 3)->pre; }));
    (void)backlinedsp::testing::expectAnswer(rig, "send.set", beforePre); // WS-316: la respuesta de su orden
    pump();
    backlinedsp::testing::expectResponseCount(rig, beforePre, 1);
    CHECK(column.rowFor(ChannelId{3})->pre.text() == "Pre");
    reverb->pre.onClick();
    REQUIRE(rig.waitFor([&] { return !sendTo(rig, 0, 3)->pre; }));
    (void)backlinedsp::testing::expectAnswer(rig, "send.set", beforePre, 2); // WS-316: la segunda respuesta de send.set
    pump();
    std::cout << "[08] 4. M: 1 orden (send.set) y mute en el motor; otra para quitarlo; Post/Pre: 1 orden (send.set) y "
                 "el boton pasa a \"Pre\"; otra para volver a \"Post\"\n";
    const std::size_t beforeRemove = rig.outcomes.size();
    reverb->remove.onClick();
    REQUIRE(rig.waitFor([&] { return sendTo(rig, 0, 3) == nullptr; }));
    (void)backlinedsp::testing::expectAnswer(rig, "send.remove", beforeRemove); // WS-316: la respuesta de su orden
    pump();
    backlinedsp::testing::expectResponseCount(rig, beforeRemove, 1);
    CHECK_FALSE(column.rowFor(ChannelId{3})->data().exists());
    CHECK(column.rowFor(ChannelId{3})->fader.valueDb() == kMinDb);
    std::cout << "[08] 5. quitar: 1 orden (send.remove); la fila vuelve a -inf ("
              << column.rowFor(ChannelId{3})->value.text().toStdString() << ") y el motor no tiene envios\n";

    // 4) Teclear el valor de la fila «4 Delay»: aceptar crea el envío con ese nivel (una orden).
    const std::size_t beforeTyped = rig.outcomes.size();
    chain->openLevelEntry(ChannelId{4});
    REQUIRE(chain->levelEntry().isOpen());
    chain->levelEntry().setName("-9,5");
    REQUIRE(chain->levelEntry().submit());
    REQUIRE(rig.waitFor([&] { return sendTo(rig, 0, 4) != nullptr; }));
    (void)backlinedsp::testing::expectAnswer(rig, "send.add", beforeTyped); // WS-316: la respuesta de su orden
    pump();
    backlinedsp::testing::expectResponseCount(rig, beforeTyped, 1);
    CHECK(near(sendTo(rig, 0, 4)->gainDb, -9.5f));
    std::cout << "[08] 6. teclear \"-9,5\" en la fila \"4 Delay\": 1 orden (send.add), nivel en el motor "
              << gainText(sendTo(rig, 0, 4)->gainDb) << "\n";

    // 5) El fader del canal es el del Rack: setTrimDb por el mismo comando.
    const std::size_t beforeFader = rig.outcomes.size();
    dragSliderToX(column.faderSlider(), column.faderSlider().xForDb(-6.0f));
    REQUIRE(rig.waitFor([&] { return near(rig.source.state().channels[0].gainDb, -6.0f); }));
    // WS-316: la respuesta del fader es un `channel.set` (setTrimDb); se espera a ESA, no a un resultado cualquiera.
    (void)backlinedsp::testing::expectAnswer(rig, "channel.set", beforeFader);
    pump();
    CHECK(rig.outcomes.size() > beforeFader);
    CHECK(near(rig.source.state().channels[0].gainDb, -6.0f));
    CHECK(near(column.faderSlider().valueDb(), -6.0f));
    std::cout << "[08] 7. fader del canal a -6 dB: ordenes nuevas " << (rig.outcomes.size() - beforeFader)
              << ", canal 1 gainDb en el motor " << gainText(rig.source.state().channels[0].gainDb)
              << ", la columna dice " << column.faderValueButton().text().toStdString() << "\n";

    // 6) «Va a»: una orden channel.set; la vigente no manda nada.
    const std::size_t beforeRoute = rig.outcomes.size();
    column.routeCell().onClick();
    REQUIRE(chain->overlayOpen());
    std::string current, other;
    std::vector<int> otherPorts;
    for (const auto& e : routeEntries(rig.source.state(), ChannelId{1}, false))
    {
        if (e.current)
            current = e.id;
        else if (other.empty() && e.ports.size() == 1)
        {
            other = e.id;
            otherPorts = e.ports;
        }
    }
    REQUIRE_FALSE(current.empty());
    REQUIRE_FALSE(other.empty());
    REQUIRE(chain->chooseEntry(current));
    (void)rig.waitFor([] { return false; }, std::chrono::milliseconds(150));
    backlinedsp::testing::expectResponseCount(rig, beforeRoute, 0); // la vigente no manda nada
    column.routeCell().onClick();
    REQUIRE(chain->chooseEntry(other));
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels[0].out == otherPorts; }));
    (void)backlinedsp::testing::expectAnswer(rig, "channel.set", beforeRoute); // WS-316: la respuesta de su orden
    pump();
    backlinedsp::testing::expectResponseCount(rig, beforeRoute, 1);
    CHECK(column.routeCell().port().toStdString() == "Va a: Sal " + std::to_string(otherPorts.front()));
    std::cout << "[08] 8. \"Va a\": la vigente 0 ordenes; otra salida: 1 orden (channel.set), la columna dice \""
              << column.routeCell().port().toStdString() << "\"\n";
    paintShell(shell, "08-03-columna-completa-motor-real.png");
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws163b real: with SHOW the sends that exist keep their fader and M, and nothing of routing leaves for "
    "the engine",
    "[ws163b][ui][real][show]")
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
    // Un envío creado antes del SHOW, desde el motor (como dejaría la sesión).
    REQUIRE(rig.source.addSend(ChannelId{1}, SendTarget::toBus(ChannelId{3}), false, -10.0f, false) ==
            CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return sendTo(rig, 0, 3) != nullptr; }));
    auto& rack = shell.rack();
    rack.showMode(Mode::Chain);
    pump();
    auto* chain = rack.chainView();
    REQUIRE(chain != nullptr);
    chain->setChannel(ChannelId{1});
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    pump();
    auto& column = chain->column();
    REQUIRE(column.isVisible());
    auto* live = column.rowFor(ChannelId{3});
    auto* blocked = column.rowFor(ChannelId{4});
    REQUIRE(live != nullptr);
    REQUIRE(blocked != nullptr);
    CHECK(live->data().exists());
    CHECK(blocked->data().locked);
    CHECK(blocked->data().lockedReason == sendMissingShowReason());
    CHECK(blocked->fader.getAlpha() < 1.0f);
    CHECK(live->pre.getAlpha() < 1.0f);
    CHECK(live->remove.getAlpha() < 1.0f);
    CHECK(column.routeCell().locked());
    paintShell(shell, "08-04-columna-show-motor-real.png");

    // Lo estructural: ninguna orden sale.
    REQUIRE(rig.waitFor([&] { return count(rig, "show.set") >= 1; })); // WS-270 r2: la respuesta de show.set
    const std::size_t base = rig.outcomes.size();
    live->pre.onClick();
    live->remove.onClick();
    dragSliderToX(blocked->fader, blocked->fader.xForDb(-10.0f));
    column.routeCell().onClick();
    REQUIRE(chain->overlayOpen());
    REQUIRE_FALSE(chain->overlayEntries().empty());
    for (const auto& e : chain->overlayEntries())
        if (!e.separator) // WS-166 (a): la línea entre las salidas y los grupos no es una opción
            CHECK(e.dimmed);
    chain->closeOverlay();
    (void)rig.waitFor([] { return false; }, std::chrono::milliseconds(200));
    backlinedsp::testing::expectResponseCount(rig, base, 0);
    CHECK(rig.source.state().channels[0].sends.size() == 1);
    CHECK_FALSE(sendTo(rig, 0, 3)->pre);
    // El nivel y el mute siguen: una orden send.set cada uno.
    dragSliderToX(live->fader, live->fader.xForDb(-4.0f));
    REQUIRE(rig.waitFor([&] { return near(sendTo(rig, 0, 3)->gainDb, -4.0f); }));
    live->mute.onClick();
    REQUIRE(rig.waitFor([&] { return sendTo(rig, 0, 3)->mute; }));
    REQUIRE(rig.waitFor([&] { return count(rig, "send.set", base) >= 2; })); // WS-270 r2
    pump();
    CHECK(count(rig, "send.set", base) >= 2);
    CHECK(count(rig, "send.add", base) == 0);
    CHECK(count(rig, "send.remove", base) == 0);
    // Y el motor, si se le pidiera, también contesta bloqueado.
    CHECK(rig.source.addSend(ChannelId{1}, SendTarget::toBus(ChannelId{4}), false, -10.0f, false) ==
          CommandResult::Locked);
    std::cout << "[08] SHOW: fila existente con fader y M vivos (2 ordenes send.set), Post/Pre, quitar, \"Va a\" y la "
                 "fila sin envio atenuados con su motivo (\""
              << sendMissingShowReason() << "\"): 0 ordenes de routing\n";
}

namespace
{
/// Un AppShell sobre el motor real con la Cadena del canal 1 abierta; `pump` deja correr motor, fuente y vista.
struct RealChain
{
    explicit RealChain(SimRig& r) : rig(r), shell(r.source, shellOptions())
    {
        REQUIRE(rig.waitFor([&] { return rig.running() && rig.source.state().io.inputNames.size() == 2; }));
        shell.setSize(1366, 768);
        shell.setTextFocusProbe([] { return false; });
        pump();
        shell.rack().showMode(Mode::Chain);
        pump();
        chain = shell.rack().chainView();
        REQUIRE(chain != nullptr);
        chain->setChannel(ChannelId{1});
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
    ChainView* chain = nullptr;
    juce::uint32 now = 1000;
};

int sendsTo(const SimRig& rig, std::uint32_t bus)
{
    int n = 0;
    for (const auto& s : rig.source.state().channels[0].sends)
        n += s.toBus == ChannelId{bus} ? 1 : 0;
    return n;
}
} // namespace

TEST_CASE_METHOD(
    JuceFixture,
    "ws163b real: two releases in a row on the same row send exactly one send.add and leave one send to that bus",
    "[ws163b][ui][real]")
{
    SimRig rig({}, liveSession, volt2Simulated());
    RealChain real(rig);
    auto* row = real.chain->column().rowFor(ChannelId{3});
    REQUIRE(row != nullptr);
    const std::size_t base = rig.outcomes.size();
    dragSliderToX(row->fader, row->fader.xForDb(-12.0f));
    // El delta del motor aun no ha llegado (no se ha bombeado la fuente): la fila esta pendiente y no admite otra
    // creacion.
    CHECK(real.chain->column().isPending(ChannelId{3}));
    dragSliderToX(row->fader, row->fader.xForDb(-4.0f));
    REQUIRE(rig.waitFor([&] { return sendsTo(rig, 3) >= 1; }));
    REQUIRE(rig.waitFor([&] { return count(rig, "send.add", base) == 1; })); // WS-270 r2
    real.pump();
    real.pump();
    CHECK(count(rig, "send.add", base) == 1);
    CHECK(count(rig, "send.set", base) == 0);
    CHECK(sendsTo(rig, 3) == 1);
    CHECK(near(sendTo(rig, 0, 3)->gainDb, -12.0f)); // el primero manda: el segundo nivel se ignora
    CHECK_FALSE(real.chain->column().isPending(ChannelId{3}));
    std::cout << "[08] 9. dos soltados seguidos sobre \"3 Reverb\" (-12 y -4 dB) sin esperar al motor: send.add x"
              << count(rig, "send.add", base) << ", envios a ese bus en el estado " << sendsTo(rig, 3) << ", nivel "
              << gainText(sendTo(rig, 0, 3)->gainDb) << " (el segundo se ignora)\n";
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163b real: a creation that never shows up leaves the row at -inf after the grace period",
                 "[ws163b][ui][real]")
{
    SimRig rig({}, liveSession, volt2Simulated());
    RealChain real(rig);
    auto* row = real.chain->column().rowFor(ChannelId{4});
    REQUIRE(row != nullptr);
    // La orden sale hacia la fuente pero el motor no llega a procesarla (no se bombea): el envio no aparece.
    dragSliderToX(row->fader, row->fader.xForDb(-9.0f));
    CHECK(row->pending());
    CHECK(near(row->fader.valueDb(), -9.0f));
    juce::Thread::sleep(static_cast<int>(ChainOutputColumn::RowView::kPendingMs) + 200);
    real.chain->expirePendingSends(); // lo que hace el temporizador de la Cadena
    CHECK_FALSE(row->pending());
    CHECK(row->fader.valueDb() == kMinDb);
    CHECK(sendsTo(rig, 4) == 0);
    std::cout << "[08] 10. una creacion que no llega: tras " << ChainOutputColumn::RowView::kPendingMs
              << " ms la fila \"4 Delay\" vuelve a -inf y deja de estar pendiente (sin aviso propio)\n";
}

TEST_CASE_METHOD(JuceFixture, "ws163b real: the fader of the column follows the one changed from outside the Chain",
                 "[ws163b][ui][real]")
{
    SimRig rig({}, liveSession, volt2Simulated());
    RealChain real(rig);
    REQUIRE(rig.source.setTrimDb(ChannelId{1}, -8.0f) == CommandResult::Ok); // lo que haria el Rack o el remoto
    REQUIRE(rig.waitFor([&] { return near(real.chain->column().faderSlider().valueDb(), -8.0f); }));
    CHECK(real.chain->column().faderValueButton().text() == juce::String::fromUTF8(gainText(-8.0f).c_str()));
    std::cout << "[08] 11. el fader del canal cambiado fuera de la Cadena (-8 dB) lo sigue la columna: "
              << real.chain->column().faderValueButton().text().toStdString() << "\n";
}
