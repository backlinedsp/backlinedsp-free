// WS-196: la app (AppShell) con un canal cuyo patch apunta a una entrada o salida que el dispositivo no tiene, sobre el
// motor simulado (MockEngine) y sobre el motor REAL en proceso con audio simulado de 2 entradas y 2 salidas (como la
// Volt 2 del dueño). Las dos acciones del informe: añadir el tercer canal (la beta.12 le daba in [3] / out [3]) y tocar
// el canal 3 en Rack, Cadena, Canales, Directo y Dispositivo; además re-patchearlo y quitarlo. Ninguna puede lanzar.
// Sin ventanas en el escritorio (pintado fuera de pantalla con createComponentSnapshot), sin entrada simulada del
// sistema y sin dispositivos reales. Con WS_196_OUT=<carpeta> guarda PNG `08-NN-*.png`; el recorrido se registra con
// líneas [08] en la salida. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "AlertsProbe.h"
#include "Ws060aSupport.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/rack/ChannelsLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"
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

std::string envOr(const char* name)
{
    return juce::SystemStats::getEnvironmentVariable(name, {}).toStdString();
}

/// Pinta la ventana entera fuera de pantalla (recorre el paint de cada vista) y, con WS_196_OUT, la guarda.
void paintShell(AppShell& shell, const std::string& name)
{
    const auto image = shell.createComponentSnapshot(shell.getLocalBounds(), true, 1.0f);
    REQUIRE(image.isValid());
    const auto dir = envOr("WS_196_OUT");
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

void logState(const RackState& st, const std::string& title)
{
    std::cout << "[08] --- " << title << " ---\n";
    std::cout << "[08]   dispositivo: " << st.io.deviceName << " | " << st.io.inputNames.size() << " entradas, "
              << st.io.outputNames.size() << " salidas\n";
    const auto rows = channelsRows(st);
    for (std::size_t i = 0; i < st.channels.size(); ++i)
    {
        const auto& c = st.channels[i];
        std::cout << "[08]   " << toString(c.id) << " \"" << c.name << "\": in [" << portsText(c.in) << "] out ["
                  << portsText(c.out) << "] | fila de Canales: «" << rows[i].patchText << "» | cabecera del Rack: «"
                  << stripOriginCaption(c, devicePortCount(st, true), devicePortCount(st, false)) << "»\n";
    }
}

/// El último motivo que salió en la línea de la franja de modos (WS-253 a: lo que antes era el último aviso flotante).
std::string lastNotice(AppShell& shell)
{
    const auto items = alertsprobe::rackNotices(shell.rack()).queue().items();
    return items.empty() ? std::string() : items.back().text;
}

/// La última confirmación descartada («Canal añadido»: ya no se muestra, pero deja rastro para las pruebas).
std::string lastConfirmed(AppShell& shell)
{
    return alertsprobe::rackNotices(shell.rack()).lastConfirmed();
}

/// Dispositivo de la Volt 2 en «Windows Audio» tal como lo describe el motor (2 entradas, 2 salidas).
AudioDeviceDescription volt2()
{
    AudioDeviceDescription d;
    d.backend = "Windows Audio";
    d.inputDevice = "INPUT 1/2 (Volt 2)";
    d.outputDevice = "MONITOR L/R (Volt 2)";
    d.inputNames = {"INPUT 1", "INPUT 2"};
    d.outputNames = {"MONITOR L", "MONITOR R"};
    d.sampleRates = {48000.0};
    d.bufferSizes = {480};
    d.defaultSampleRate = 48000.0;
    d.defaultBufferSize = 480;
    return d;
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

/// La sesión del dueño antes de añadir el tercer canal: ch1 in [] out [1], ch2 in [] out [2].
SessionModel ownerTwoChannels()
{
    SessionModel s;
    s.id = "ws196";
    s.name = "Sin t\xC3\xADtulo";
    s.channels = {channelModel(1, {}, {1}), channelModel(2, {}, {2})};
    s.nextId.ch = 3;
    return s;
}

AppShellOptions shellOptions()
{
    AppShellOptions o;
    o.animate = false;
    o.autoRefresh = false;
    return o;
}

/// Toca el canal `ch` en todas las vistas, pintando cada una. Ninguna acción puede lanzar.
template <typename Pump> void touchEverywhere(AppShell& shell, ChannelId ch, const std::string& tag, Pump pump)
{
    const auto png = [&](const char* view) { return tag.empty() ? std::string() : tag + "-" + view + ".png"; };
    auto& rack = shell.rack();
    // Canales: seleccionarlo (la ficha construye los menús de patch)
    REQUIRE_NOTHROW(rack.showMode(Mode::Channels));
    REQUIRE(rack.channelsVisible());
    auto& cv = *rack.channelsView();
    REQUIRE_NOTHROW(cv.selectChannel(ch));
    pump();
    CHECK(cv.selected() == ch);
    REQUIRE_NOTHROW(paintShell(shell, png("canales")));
    // Rack: la tira del canal y su menú «⋯»
    REQUIRE_NOTHROW(rack.showMode(Mode::Rack));
    REQUIRE_NOTHROW(rack.revealChannel(ch));
    pump();
    REQUIRE_NOTHROW(paintShell(shell, png("rack")));
    REQUIRE_NOTHROW(rack.openChannelMenu(ch));
    REQUIRE_NOTHROW(paintShell(shell, {}));
    rack.closeChannelMenu();
    // Cadena del canal
    REQUIRE_NOTHROW(rack.showChain(true, ch));
    pump();
    REQUIRE_NOTHROW(paintShell(shell, png("cadena")));
    REQUIRE_NOTHROW(rack.showChain(false));
    // Canales > Dispositivo (matriz de patch)
    REQUIRE_NOTHROW(rack.showChannels(true, ChannelsTab::Device));
    pump();
    REQUIRE_NOTHROW(paintShell(shell, png("dispositivo")));
    REQUIRE_NOTHROW(rack.showChannels(true, ChannelsTab::Channels));
}
} // namespace

// ---- Motor simulado (MockEngine) ------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws196 shell: adding a third channel on a 2x2 device and touching it does not throw",
                 "[ws196][shell]")
{
    MockEngine mock(ownerTwoChannels(), kFreeEditionLimits);
    REQUIRE(mock.selectAudioDevices(volt2()) == CommandResult::Ok);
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
    // La acción del dueño: «+ Canal» con dos canales en un dispositivo de 2 entradas y 2 salidas.
    REQUIRE_NOTHROW(cv.addChannelButton().onClick());
    pump();
    REQUIRE(mock.state().channels.size() == 3);
    const auto ch3 = mock.state().channels[2].id;
    CHECK(cv.selected() == ch3); // la ficha elige el canal nuevo (es lo que construía el menú de patch roto)
    // WS-196: nace con la entrada libre que existe (la 1: ch1 y ch2 no tienen entrada) y la salida de los demás.
    CHECK(mock.state().channels[2].in == std::vector<int>{1});
    CHECK(mock.state().channels[2].out == std::vector<int>{1});
    CHECK(lastConfirmed(shell) == "Canal a\xC3\xB1"
                                  "adido"); // confirmación: no se muestra (WS-253 a)
    CHECK_FALSE(shell.rack().reasonLine().active());
    touchEverywhere(shell, ch3, {}, pump);
    // Dos canales más: el cuarto toma la entrada 2 y el quinto nace sin entrada, con aviso (nunca «Ent 3»).
    shell.rack().showMode(Mode::Channels);
    REQUIRE_NOTHROW(cv.addChannelButton().onClick());
    pump();
    REQUIRE(mock.state().channels.size() == 4);
    CHECK(mock.state().channels[3].in == std::vector<int>{2});
    REQUIRE_NOTHROW(cv.addChannelButton().onClick());
    pump();
    REQUIRE(mock.state().channels.size() == 5);
    CHECK(mock.state().channels[4].in.empty());
    CHECK(lastNotice(shell) == "Canal creado sin entrada: el dispositivo no tiene m\xC3\xA1s");
    for (const auto& c : mock.state().channels)
    {
        INFO(c.name);
        CHECK(missingPorts(c.in, 2).empty());
        CHECK(missingPorts(c.out, 2).empty());
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws196 shell: a session on ports the device does not have shows them as not available and can be "
                 "repatched and removed",
                 "[ws196][shell]")
{
    // La sesión del dueño (ch3 en la entrada y la salida 3) y dos canales más; ch5 también en puertos que no existen
    // (WS-197: ya no hay canales fijos; se quitan el tercero y el quinto).
    auto session = ownerTwoChannels();
    session.channels.push_back(channelModel(3, {3}, {3}));
    session.channels.push_back(channelModel(4, {}, {1}));
    session.channels.push_back(channelModel(5, {4}, {4}));
    session.nextId.ch = 6;
    MockEngine mock(session, kFreeEditionLimits);
    mock.simulateDevicePorts(2, 2); // como el motor real: el patch no se recorta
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
    const auto ch3 = ChannelId{3};
    touchEverywhere(shell, ch3, {}, pump);

    // Canales: la fila y los dos selectores lo dicen
    shell.rack().showMode(Mode::Channels);
    auto& cv = *shell.rack().channelsView();
    cv.selectChannel(ch3);
    pump();
    REQUIRE(cv.rowView(2) != nullptr);
    CHECK(cv.rowView(2)->row().patchText == "Ent 3 (no disponible) \xC2\xB7 Sal 3 (no disponible)");
    CHECK(cv.inputSelect().text() == juce::String::fromUTF8("Ent 3 \xC2\xB7 no disponible"));
    CHECK(cv.outputSelect().text() == juce::String::fromUTF8("Sal 3 \xC2\xB7 no disponible"));
    REQUIRE(cv.inputOptions().size() == 5);
    CHECK(cv.inputOptions()[1].current);
    CHECK(cv.inputOptions()[1].menuText == "Ent 3 \xC2\xB7 no disponible");

    // Re-patchear desde el menú: la opción «Ent 2» deja el canal en la entrada 2 y el rótulo desaparece
    REQUIRE(cv.choosePatchOption(true, 3));
    pump();
    CHECK(mock.state().channels[2].in == std::vector<int>{2});
    CHECK(cv.inputSelect().text() == "Ent 2");

    // Al volver un dispositivo con más canales, la salida 3 vuelve a existir sin tocar nada
    mock.simulateDevicePorts(4, 4);
    pump();
    CHECK(cv.outputSelect().text() == "Sal 3");
    CHECK(cv.rowView(2)->row().patchText == "Ent 2 \xC2\xB7 Sal 3");
    mock.simulateDevicePorts(2, 2);
    pump();
    CHECK(cv.outputSelect().text() == juce::String::fromUTF8("Sal 3 \xC2\xB7 no disponible"));

    // WS-197: quitar ch3, en puertos que el dispositivo no tiene, funciona como con cualquier canal (con confirmacion
    // si lleva plugins, envios o keys).
    REQUIRE_NOTHROW(cv.requestRemove());
    if (cv.confirmOpen())
        CHECK(cv.confirmRemove(true));
    pump();
    CHECK(mock.state().channels.size() == 4);
    for (const auto& c : mock.state().channels)
        CHECK(c.id != ch3);
    // Quitar ch5, también en puertos que no existen: con confirmación, como cualquier otro.
    REQUIRE_NOTHROW(cv.selectChannel(ChannelId{5}));
    pump();
    CHECK(cv.inputSelect().text() == juce::String::fromUTF8("Ent 4 \xC2\xB7 no disponible"));
    REQUIRE_NOTHROW(cv.requestRemove());
    REQUIRE(cv.confirmOpen());
    REQUIRE_NOTHROW(paintShell(shell, {}));
    CHECK(cv.confirmRemove(true));
    pump();
    CHECK(mock.state().channels.size() == 3);
    REQUIRE_NOTHROW(paintShell(shell, {}));
}

TEST_CASE_METHOD(JuceFixture, "ws196 capture: the channel on a missing input in Rack and Canales, normal and touch",
                 "[ws196][shell][capture]")
{
    // Capturas fuera de pantalla (con WS_196_OUT): «Clásico oscuro», Normal 1366x768 y Táctil 1280x800.
    for (const auto density : {Density::Normal, Density::Touch})
    {
        auto session = ownerTwoChannels();
        session.channels.push_back(channelModel(3, {3}, {3}));
        session.channels[0].color = "#E0A030";
        session.channels[1].color = "#30A0E0";
        session.channels[2].color = "#60C060";
        session.nextId.ch = 4;
        MockEngine mock(session, kFreeEditionLimits);
        mock.simulateDevicePorts(2, 2);
        auto options = shellOptions();
        options.density = density;
        options.theme = ThemeMode::Dark;
        AppShell shell(mock, options);
        const bool touch = density == Density::Touch;
        shell.setSize(touch ? 1280 : 1366, touch ? 800 : 768);
        shell.setTextFocusProbe([] { return false; });
        juce::uint32 now = 1000;
        shell.refresh(now);
        const std::string tag = touch ? "tactil" : "normal";
        shell.rack().showMode(Mode::Rack);
        shell.rack().revealChannel(ChannelId{3});
        shell.refresh(now += 100);
        REQUIRE_NOTHROW(paintShell(shell, "05-rack-entrada-no-disponible-" + tag + "-oscuro.png"));
        shell.rack().showMode(Mode::Channels);
        shell.rack().channelsView()->selectChannel(ChannelId{3});
        shell.refresh(now += 100);
        REQUIRE_NOTHROW(paintShell(shell, "05-canales-entrada-no-disponible-" + tag + "-oscuro.png"));
        // El menú de entradas desplegado, dibujado con PatchMenuPreview (no abre ningún PopupMenu ni ventana)
        auto& cv = *shell.rack().channelsView();
        auto preview = cv.patchMenuPreview(true, shell.getHeight() - 16);
        REQUIRE(preview != nullptr);
        const auto topLeft = shell.getLocalPoint(&cv.inputSelect(), juce::Point<int>(0, 0));
        preview->setTopLeftPosition(std::min(topLeft.getX(), shell.getWidth() - preview->getWidth() - 8),
                                    std::min(topLeft.getY(), shell.getHeight() - preview->getHeight() - 8));
        shell.addAndMakeVisible(*preview);
        REQUIRE_NOTHROW(paintShell(shell, "05-canales-menu-entrada-" + tag + "-oscuro.png"));
        shell.removeChildComponent(preview.get());
    }
}

// ---- Motor real en proceso, audio simulado 2x2 -------------------------------------------------------------------

namespace
{
audio_detail::SimulatedAudioOptions volt2Simulated()
{
    audio_detail::SimulatedAudioOptions sim;
    sim.inputs = 2;
    sim.outputs = 2;
    return sim;
}

/// Sesión del dueño en el motor real: dos canales, o los tres del autoguardado (ch3 in [3] / out [3]).
std::function<void(SessionModel&)> ownerSession(bool withThird)
{
    return [withThird](SessionModel& s)
    {
        s.channels = {channelModel(1, {}, {1}), channelModel(2, {}, {2})};
        if (withThird)
            s.channels.push_back(channelModel(3, {3}, {3}));
        s.channels[0].color = "#E0A030";
        s.channels[1].color = "#30A0E0";
        if (withThird)
            s.channels[2].color = "#60C060";
        s.plugins.clear();
        s.snapshots.clear();
        s.nextId = {withThird ? 4u : 3u, 1, 1, 1};
    };
}
} // namespace

TEST_CASE("ws196 real: the owner session with ch3 on input 3 of a 2x2 device can be touched in every view",
          "[ws196][realengine]")
{
    SimRig rig({}, ownerSession(true), volt2Simulated());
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
    const auto& st = rig.source.state();
    REQUIRE(st.channels.size() == 3);
    const auto ch3 = st.channels[2].id;
    REQUIRE(st.channels[2].in == std::vector<int>{3});
    REQUIRE(st.channels[2].out == std::vector<int>{3});
    logState(st, "1. motor real 2x2 con la sesion del duenio (ch3 in [3] / out [3])");
    touchEverywhere(shell, ch3, "08-01-ch3-sin-puertos", pump);
    std::cout << "[08] 2. ch3 seleccionado y pintado en Canales, Rack (y su menu), Cadena, Directo y Dispositivo: "
                 "la interfaz sigue viva\n";

    // Lo que se ve en Canales con el motor real: la fila y los selectores rotulan lo que el dispositivo no tiene.
    auto& cv = *shell.rack().channelsView();
    REQUIRE_NOTHROW(cv.selectChannel(ch3));
    pump();
    REQUIRE(cv.rowView(2) != nullptr);
    CHECK(cv.rowView(2)->row().patchText == "Ent 3 (no disponible) \xC2\xB7 Sal 3 (no disponible)");
    CHECK(cv.inputSelect().text() == juce::String::fromUTF8("Ent 3 \xC2\xB7 no disponible"));
    CHECK(cv.outputSelect().text() == juce::String::fromUTF8("Sal 3 \xC2\xB7 no disponible"));
    std::cout << "[08]   selectores de la ficha: «" << cv.inputSelect().text().toStdString() << "» / «"
              << cv.outputSelect().text().toStdString() << "»\n";

    // Re-patchearlo a puertos que existen y volver a quitarle la entrada: el motor lo aplica.
    REQUIRE_NOTHROW(cv.setPatch(true, {1}));
    REQUIRE(rig.waitFor(
        [&]
        {
            return rig.source.state().channels.size() == 3 && rig.source.state().channels[2].in == std::vector<int>{1};
        }));
    REQUIRE_NOTHROW(cv.setPatch(false, {1, 2}));
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels[2].out == std::vector<int>{1, 2}; }));
    pump();
    logState(rig.source.state(), "3. ch3 re-patcheado desde Canales a Ent 1 y Sal 1-2");
    REQUIRE_NOTHROW(paintShell(shell, "08-02-ch3-repatcheado-canales.png"));

    // WS-197: ch3 se quita como cualquier otro canal (al final, tras los pasos 5 y 6).

    // Dos canales más desde «+ Canal»: el cuarto toma la entrada libre (la 2) y el quinto nace sin entrada, con aviso.
    REQUIRE_NOTHROW(cv.addChannelButton().onClick());
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == 4; }));
    REQUIRE_NOTHROW(pump());
    REQUIRE_NOTHROW(cv.addChannelButton().onClick());
    const auto noInput = lastNotice(shell);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == 5; }));
    REQUIRE_NOTHROW(pump());
    CHECK(rig.source.state().channels[3].in == std::vector<int>{2});
    CHECK(rig.source.state().channels[4].in.empty());
    CHECK(noInput == "Canal creado sin entrada: el dispositivo no tiene m\xC3\xA1s");
    logState(rig.source.state(),
             "5. + Canal dos veces: ch4 en la entrada libre, ch5 sin entrada (aviso: «" + noInput + "»)");
    REQUIRE_NOTHROW(paintShell(shell, "08-03-quinto-canal-sin-entrada-canales.png"));

    // ch5 pasa a puertos que no existen (como una sesión de otra interfaz: orden directa al motor) y se quita.
    const auto ch5 = rig.source.state().channels[4].id;
    ChannelSet missing;
    missing.channelId = ch5;
    missing.in = std::vector<int>{3};
    missing.out = std::vector<int>{3};
    (void)rig.rawState(); // conecta el cliente de pruebas
    (void)rig.client.sendCommand(missing);
    REQUIRE(rig.waitFor(
        [&]
        {
            return rig.source.state().channels.size() == 5 && rig.source.state().channels[4].in == std::vector<int>{3};
        }));
    REQUIRE_NOTHROW(pump());
    REQUIRE_NOTHROW(cv.selectChannel(ch5));
    REQUIRE_NOTHROW(pump());
    CHECK(cv.inputSelect().text() == juce::String::fromUTF8("Ent 3 \xC2\xB7 no disponible"));
    REQUIRE_NOTHROW(cv.requestRemove());
    REQUIRE(cv.confirmOpen());
    CHECK(cv.confirmRemove(true));
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == 4; }));
    REQUIRE_NOTHROW(pump());
    logState(rig.source.state(), "6. ch5 (in [3] / out [3]) quitado desde Canales con confirmacion");
    REQUIRE_NOTHROW(paintShell(shell, "08-04-ch5-quitado-canales.png"));

    // WS-197: ch3 (el canal del dueno) tambien se quita; ya no es un canal fijo.
    const auto ch3Id = rig.source.state().channels[2].id;
    REQUIRE_NOTHROW(cv.selectChannel(ch3Id));
    REQUIRE_NOTHROW(pump());
    REQUIRE_NOTHROW(cv.requestRemove());
    if (cv.confirmOpen())
        CHECK(cv.confirmRemove(true));
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == 3; }));
    REQUIRE_NOTHROW(pump());
    logState(rig.source.state(), "6b. ch3 quitado desde Canales (WS-197: ya no hay canales fijos)");
    REQUIRE_NOTHROW(paintShell(shell, "08-04b-ch3-quitado-canales.png"));
}

TEST_CASE("ws196 real: adding a third channel on a 2x2 device from Canales does not throw", "[ws196][realengine]")
{
    SimRig rig({}, ownerSession(false), volt2Simulated());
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
    logState(rig.source.state(), "7. motor real 2x2 con los dos canales del duenio, antes de + Canal");
    shell.rack().showMode(Mode::Channels);
    auto& cv = *shell.rack().channelsView();
    REQUIRE_NOTHROW(cv.addChannelButton().onClick());
    // El canal llega con el delta del motor y la ficha lo elige: aquí se cerraba la beta.12.
    REQUIRE_NOTHROW(rig.waitFor([&] { return rig.source.state().channels.size() == 3; }));
    REQUIRE(rig.source.state().channels.size() == 3);
    REQUIRE_NOTHROW(pump());
    const auto ch3 = rig.source.state().channels[2].id;
    CHECK(cv.selected() == ch3);
    // WS-196: el motor recibe la entrada libre que existe (la 1) y la salida de los demás, no in [3] / out [3].
    CHECK(rig.source.state().channels[2].in == std::vector<int>{1});
    CHECK(rig.source.state().channels[2].out == std::vector<int>{1});
    CHECK(rig.rawState()["channels"][toString(ch3)]["in"].dump() == "[1]");
    logState(rig.source.state(), "8. + Canal en Canales: el motor crea el tercer canal");
    REQUIRE_NOTHROW(paintShell(shell, "08-05-tercer-canal-anadido-canales.png"));
    touchEverywhere(shell, ch3, "08-06-tercer-canal", pump);
}
