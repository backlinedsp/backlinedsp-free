// WS-163 (c): «+ Bus de efecto» y «Recibe de» sobre el motor REAL en proceso (SimRig: EngineOptions con carpeta de
// datos temporal y puerto propio, audio simulado de 2 entradas y 2 salidas como la Volt 2, ProtocolRackSource
// conectado) y la app completa (AppShell) pintada fuera de pantalla. Cuenta las órdenes que salen: el bus con su plugin
// y su envío nacen con UNA `channel.addBus` (sin `plugin.load` ni `send.add` sueltos) y la fila nueva sale a −∞;
// subirla es una `send.set`; el primer envío de cada canal más es una `send.add`; el panel «Recibe de» manda lo mismo
// que la columna, y dos soltados seguidos sobre una fila sin envío mandan UNA `send.add`. El plugin del bus está fuera
// del catálogo (como en WS-161: el escáner real no se ejecuta). Sin ventanas reales, sin dispositivos de audio y sin
// entrada simulada. Con WS_163_OUT=<carpeta> guarda PNG; lo que se cuenta sale por «[08]» para la evidencia. Nombres de
// TEST_CASE sólo ASCII (ctest/Windows).

#include "OutcomeSupport.h"
#include "SliderTestSupport.h"
#include "Ws060aSupport.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/ChainOutputColumn.h"
#include "backlinedsp/ui/PluginLibraryView.h"
#include "backlinedsp/ui/rack/AppShellLogic.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/StripLogic.h"
#include "plugins/ScannerInternal.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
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

ChannelModel channelModel(std::uint32_t id, const char* name, std::vector<int> in)
{
    ChannelModel c;
    c.id = ChannelId{id};
    c.name = name;
    c.in = std::move(in);
    c.out = {1, 2};
    return c;
}

/// Sesión: 1 «Voz» (Ent 1), 2 «Bajo» (Ent 2), 3 «Guitarra» (Ent 1) y 4 «Teclas» (Ent 2). Sin buses ni plugins.
void liveSession(SessionModel& s)
{
    s.channels = {channelModel(1, "Voz", {1}), channelModel(2, "Bajo", {2}), channelModel(3, "Guitarra", {1}),
                  channelModel(4, "Teclas", {2})};
    s.plugins.clear();
    s.snapshots.clear();
    s.nextId = {5u, 1u, 1, 1};
}

int count(const SimRig& rig, const char* type, std::size_t from = 0)
{
    return static_cast<int>(std::count_if(rig.outcomes.begin() + static_cast<std::ptrdiff_t>(from), rig.outcomes.end(),
                                          [type](const CommandOutcome& o) { return o.type == type; }));
}

const SendLine* sendTo(const SimRig& rig, std::uint32_t channel, std::uint32_t bus)
{
    for (const auto& c : rig.source.state().channels)
        if (c.id == ChannelId{channel})
            for (const auto& s : c.sends)
                if (s.toBus == ChannelId{bus})
                    return &s;
    return nullptr;
}

bool near(float a, float b, float tol = 0.06f)
{
    return std::abs(a - b) <= tol;
}

/// Un plugin que no está en el catálogo (como en WS-161: el escáner real no se ejecuta contra las carpetas del equipo).
PluginDescription offCatalogReverb()
{
    PluginDescription d;
    d.ref.format = PluginFormatId::Vst3;
    d.ref.uid = "0F1E2D3C4B5A69788796A5B4C3D2E1F0";
    d.ref.name = "Reverb plate";
    d.category = "Fx|Reverb";
    return d;
}

/// Carpeta temporal con tres archivos .vst3 sinteticos para el escaner de MENTIRA (`WS_FAKE_WORKER_EXE`: describe
/// archivos sinteticos y no carga plugins). Nunca se escanean carpetas reales. Se borra al destruirse.
struct FakeScanFolder
{
    FakeScanFolder()
    {
        static int counter = 0;
        path = std::filesystem::temp_directory_path() / ("ws163c-plugins-" + std::to_string(++counter) + "-" +
                                                         std::to_string(juce::Time::getMillisecondCounter()));
        std::filesystem::create_directories(path);
        for (const auto* name : {"a.vst3", "b.vst3", "c.vst3"})
            std::ofstream(path / name, std::ios::binary) << "plugin " << name;
    }
    ~FakeScanFolder()
    {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
    std::filesystem::path path;
};

std::function<void(EngineOptions&)> fakeScanner(const FakeScanFolder& folder)
{
    const auto dir = folder.path;
    return [dir](EngineOptions& options)
    {
        options.scannerFactory = [dir](PluginCatalog& catalog)
        {
            scan_detail::ScannerOptions scanner;
            scanner.workerExecutable = std::filesystem::path(WS_FAKE_WORKER_EXE);
            scanner.formats = {{PluginFormatId::Vst3, {dir}}};
            return scan_detail::createScannerWith(catalog, std::move(scanner));
        };
    };
}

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

void tap(ChainOutputColumn::RowView& row, float db)
{
    dragSliderToX(row.fader, row.fader.xForDb(db));
}
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws163c real: the guion of case b opens the real library in new bus mode, the bus is created with one "
                 "channel.addBus and no send, and every send is born when its fader is released",
                 "[ws163c][ui][real]")
{
    FakeScanFolder scratch;
    SimRig rig({}, liveSession, volt2Simulated(), fakeScanner(scratch));
    RealChain real(rig);
    auto& rack = real.shell.rack();
    rack.setPluginLibrary(&rig.source, {}); // la biblioteca del propio motor, con el escaner de mentira
    auto& chain = *real.chain;
    REQUIRE(rig.source.state().channels.size() == 4);
    std::cout << "[08] arnes: motor real en proceso (SimRig: createEngine con carpeta de datos temporal y puerto "
                 "propio, audio simulado), dispositivo simulado "
              << rig.source.state().io.inputNames.size() << "x" << rig.source.state().io.outputNames.size()
              << ", ProtocolRackSource + AppShell 1366x768 Normal pintado fuera de pantalla; escaner FALSO "
                 "(backlinedsp-scan-fake-worker) sobre una carpeta temporal con 3 archivos .vst3 sinteticos\n";
    std::cout << "[08] sesion: 1 Voz, 2 Bajo, 3 Guitarra, 4 Teclas; sin buses ni plugins\n";
    REQUIRE(rig.source.startScan(false) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.scanner().lastSummary.has_value() && !rig.source.catalog().empty(); }));
    std::cout << "[08] catalogo del escaner falso: " << rig.source.catalog().size() << " plugins\n";

    // Cada toque es UNA llamada de estas funciones: el contador sube dentro de la propia accion, no aparte.
    int touches = 0;
    const auto tapTab = [&]
    {
        ++touches;
        rack.showMode(Mode::Chain);
    };
    const auto tapButton = [&](IconButton& b)
    {
        ++touches;
        b.onClick();
    };
    // LIMITE: los .vst3 del escaner falso son sinteticos y el motor no puede cargarlos (`channel.addBus` con uno de
    // ellos responde `plugin.loadFailed`, todo o nada), asi que el toque en la tarjeta de un plugin CARGABLE se emula
    // con lo que hace la biblioteca al tocarla (`effectBusRequest` + `addBusWithPlugin`) con un plugin fuera del
    // catalogo (como en WS-161). El camino biblioteca -> «bus nuevo» completo esta cubierto con MockEngine (`ws163c
    // widget: + Bus de efecto, tapping a plugin...`).
    const auto tapCardEmulated = [&]
    {
        ++touches;
        return rig.source.addBusWithPlugin(effectBusRequest(rig.source.state(), ChannelId{1}, offCatalogReverb()));
    };
    const auto tapFader = [&](ChainOutputColumn::RowView& row, float db)
    {
        ++touches;
        tap(row, db);
    };

    // Toque 1: la pestana CADENA (se parte del Rack).
    rack.showMode(Mode::Rack);
    real.pump();
    tapTab();
    real.pump();
    REQUIRE(rack.chainVisible());
    chain.setChannel(ChannelId{1}); // el canal de partida (no es un toque)
    real.pump();
    REQUIRE(chain.column().rowCount() == 0);
    std::cout << "[08] toque 1: CADENA; canal 1 \"Voz\" en la Cadena: " << chain.column().rowCount()
              << " filas de envio y el boton \"" << chain.column().addEffectBusButton().text().toStdString() << "\"\n";
    paintShell(real.shell, "08-01-columna-sin-buses-motor-real.png");

    // Toque 2: «+ Bus de efecto» abre la biblioteca del motor en modo «bus nuevo desde este canal».
    tapButton(chain.column().addEffectBusButton());
    real.pump();
    REQUIRE(rack.pluginsVisible());
    REQUIRE(rack.pluginsView()->pickTarget().has_value());
    CHECK(rack.pluginsView()->pickTarget()->newEffectBus);
    CHECK(rack.pluginsView()->pickTarget()->channel == ChannelId{1});
    REQUIRE(rack.pluginsView()->rowCount() >= 1);
    const auto* plugin = rack.pluginsView()->rowPlugin(0);
    REQUIRE(plugin != nullptr);
    CHECK(plugin->ref.name.empty() == false);
    std::cout << "[08] toque 2: \"+ Bus de efecto\": la biblioteca se abre en modo bus nuevo para el canal 1 con "
              << rack.pluginsView()->rowCount() << " plugins\n";
    paintShell(real.shell, "08-02-biblioteca-bus-nuevo-motor-real.png");

    // La biblioteca del motor (con el catalogo del escaner falso) estuvo abierta en modo bus nuevo: se cierra sin
    // elegir (no crea nada) y se emula el toque 3.
    // WS-270 b1: la orden anterior es `scanner.start`; el escaneo y el catálogo llegan por estado y su respuesta puede
    // llegar después de tomar la base. Se espera la respuesta.
    REQUIRE(rig.waitFor([&] { return rig.outcomeOf("scanner.start") != nullptr; }));
    const std::size_t base = rig.outcomes.size();
    rack.pluginsView()->onClose();
    real.pump();
    backlinedsp::testing::expectResponseCount(rig, base, 0); // cerrar la biblioteca no manda nada
    REQUIRE(rack.chainVisible());
    REQUIRE(tapCardEmulated() == CommandResult::Ok); // toque 3 (emulado): una orden, el bus con su plugin y sin envio
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == 5; }));
    REQUIRE(rig.waitFor(
        [&] { return count(rig, "channel.addBus", base) == 1; })); // WS-270 r2: la respuesta, no sólo el estado
    real.pump();
    real.pump();
    CHECK(count(rig, "channel.addBus", base) == 1);
    CHECK(count(rig, "plugin.load", base) == 0);
    CHECK(count(rig, "send.add", base) == 0);
    // Los avisos del motor que llegan (ronda 5, O-b7; medidos en esta ronda): sólo `plugin.notInCatalog` del plugin del
    // bus nuevo («Reverb plate»), CORRECTO porque el escáner de esta prueba es el falso y no lo conoce: el motor lo
    // monta en seco y lo dice. Ningún otro aviso.
    for (auto it = rig.outcomes.begin() + static_cast<std::ptrdiff_t>(base); it != rig.outcomes.end(); ++it)
        if (it->type == "notice")
        {
            INFO(it->errorCode << ": " << it->message);
            CHECK(it->errorCode == "plugin.notInCatalog");
            CHECK(it->message.find("Reverb plate") != std::string::npos);
        }
    // y ninguna otra orden de ningun tipo (WS-253 b: los avisos del motor que ahora llegan, `notice`, no son órdenes)
    CHECK(std::count_if(rig.outcomes.begin() + static_cast<std::ptrdiff_t>(base), rig.outcomes.end(),
                        [](const CommandOutcome& o) { return o.type != "notice"; }) == 1);
    REQUIRE(rack.chainVisible());
    CHECK_FALSE(rack.pluginsVisible());
    CHECK(chain.channel() == ChannelId{1});
    const auto& bus = rig.source.state().channels.back();
    const ChannelId reverb = bus.id;
    CHECK(bus.bus);
    CHECK(bus.name == "Reverb");
    CHECK(bus.slots.size() == 1);
    CHECK(bus.out == std::vector<int>{1, 2});       // sale por la salida de «Voz»
    CHECK(sendTo(rig, 1, reverb.value) == nullptr); // ADR-0013 decision 2: ningun envio por adelantado
    std::cout << "[08] toque 3 (EMULADO, ver el limite): la tarjeta de un plugin cargable: "
              << (rig.outcomes.size() - base) << " orden (channel.addBus), channel.addBus x"
              << count(rig, "channel.addBus", base) << ", plugin.load x" << count(rig, "plugin.load", base)
              << ", send.add x" << count(rig, "send.add", base) << "; bus \"" << bus.name << "\" con "
              << bus.slots.size() << " plugin, sale por " << bus.out.size()
              << " canales, envios de \"Voz\" al bus: " << rig.source.state().channels[0].sends.size() << "\n";
    auto* first = chain.column().rowFor(reverb);
    REQUIRE(first != nullptr);
    CHECK_FALSE(first->data().exists()); // la fila esta a -inf y el envio no existe
    CHECK(first->fader.valueDb() == kMinDb);
    paintShell(real.shell, "08-03-bus-creado-a-menos-infinito-motor-real.png");

    // Toque 4: la fila «Reverb» a -12: al soltar el fader nace el envio (un send.add con ese nivel).
    const std::size_t afterBus = rig.outcomes.size();
    tapFader(*first, -12.0f);
    REQUIRE(rig.waitFor([&] { return sendTo(rig, 1, reverb.value) != nullptr; }));
    (void)backlinedsp::testing::expectAnswer(rig, "send.add",
                                             afterBus); // WS-316: la respuesta de SU orden, no un resultado cualquiera
    real.pump();
    CHECK(count(rig, "send.add", afterBus) == 1);
    CHECK(count(rig, "send.set", afterBus) == 0);
    backlinedsp::testing::expectResponseCount(rig, afterBus, 1);
    CHECK(near(sendTo(rig, 1, reverb.value)->gainDb, -12.0f));
    CHECK_FALSE(sendTo(rig, 1, reverb.value)->pre);
    CHECK(touches == 4);
    std::cout << "[08] toque 4: la fila del bus a -12 dB: send.add x" << count(rig, "send.add", afterBus)
              << ", send.set x" << count(rig, "send.set", afterBus) << ", nivel en el motor "
              << gainText(sendTo(rig, 1, reverb.value)->gainDb) << "\n";
    std::cout << "[08] canal 1 completo: " << touches << " toques (CADENA, + Bus de efecto, tarjeta, fila del bus)\n";

    // Cada canal mas: › y su fila (se crea al soltar). Son 2 toques por canal.
    for (const std::uint32_t channel : {2u, 3u, 4u})
    {
        INFO(channel);
        const int touchesBefore = touches;
        const std::size_t before = rig.outcomes.size();
        tapButton(chain.nextButton());
        real.pump();
        REQUIRE(chain.channel() == ChannelId{channel});
        auto* row = chain.column().rowFor(reverb);
        REQUIRE(row != nullptr);
        CHECK_FALSE(row->data().exists());
        tapFader(*row, -12.0f);
        REQUIRE(rig.waitFor([&] { return sendTo(rig, channel, reverb.value) != nullptr; }));
        REQUIRE(rig.waitFor(
            [&] { return count(rig, "send.add", before) == 1; })); // WS-270 r2: la respuesta, no sólo el estado
        real.pump();
        CHECK(count(rig, "send.add", before) == 1);
        CHECK(count(rig, "send.set", before) == 0);
        CHECK(near(sendTo(rig, channel, reverb.value)->gainDb, -12.0f));
        CHECK(touches - touchesBefore == 2);
        std::cout << "[08] canal " << channel << ": › y su fila del bus a -12 dB = " << (touches - touchesBefore)
                  << " toques; send.add x" << count(rig, "send.add", before) << ", nivel "
                  << gainText(sendTo(rig, channel, reverb.value)->gainDb) << "\n";
    }
    paintShell(real.shell, "08-04-cuatro-canales-motor-real.png");

    // La Cadena del bus: «RECIBE DE · 4 canales», sin un bloque por envio, y el panel con una fila por canal.
    chain.setChannel(reverb);
    real.pump();
    const auto* input = chain.state().findNode(makeNodeId(NodeSpace::ChannelInput, reverb.value));
    REQUIRE(input != nullptr);
    CHECK(input->label == "RECIBE DE \xC2\xB7 4 canales");
    CHECK(std::none_of(chain.state().nodes.begin(), chain.state().nodes.end(),
                       [](const ChainNodeView& n) { return n.kind == ChainNodeKind::External; }));
    std::cout << "[08] Cadena del bus: bloque \"" << input->label << "\" con \"" << input->badge << "\"\n";
    paintShell(real.shell, "08-05-cadena-del-bus-motor-real.png");
    const auto* box = chain.geometry().find(input->id);
    REQUIRE(box != nullptr);
    chain.tapCanvas(box->rect.x + box->rect.w / 2, box->rect.y + box->rect.h / 2);
    REQUIRE(chain.receives().isOpen());
    CHECK(chain.receives().rowCount() == 4);
    std::cout << "[08] tocar \"RECIBE DE\": el panel abre " << chain.receives().rowCount()
              << " filas (una por canal), todas con envio\n";
    paintShell(real.shell, "08-06-recibe-de-motor-real.png");
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163c real: the rows of Recibe de send the same orders as the column and two releases in a row on a "
                 "row without a send send one send.add",
                 "[ws163c][ui][real]")
{
    SimRig rig({}, liveSession, volt2Simulated());
    RealChain real(rig);
    auto& chain = *real.chain;
    // Un bus de efecto con un envio de «Voz» y otro de «Bajo» (los dos ya existentes); «Guitarra» y «Teclas» sin envio.
    REQUIRE(rig.source.addBusWithPlugin(effectBusRequest(rig.source.state(), ChannelId{1}, offCatalogReverb())) ==
            CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == 5; }));
    real.pump();
    const ChannelId reverb = rig.source.state().channels.back().id;
    REQUIRE(rig.source.addSend(ChannelId{1}, SendTarget::toBus(reverb), false, kNewSendClosedDb, false) ==
            CommandResult::Ok);
    REQUIRE(rig.source.addSend(ChannelId{2}, SendTarget::toBus(reverb), false, -15.0f, false) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return sendTo(rig, 2, reverb.value) != nullptr; }));
    chain.setChannel(reverb);
    real.pump();
    chain.openReceives();
    real.pump();
    REQUIRE(chain.receives().isOpen());
    REQUIRE(chain.receives().rowCount() == 4);
    std::cout << "[08] panel Recibe de del bus \"" << rig.source.state().channels.back().name
              << "\": " << chain.receives().rowCount() << " filas; envios existentes de Voz (cerrado) y Bajo ("
              << gainText(sendTo(rig, 2, reverb.value)->gainDb) << ")\n";

    // Mover el fader de una fila con envio: send.set, ningun send.add.
    const std::size_t base = rig.outcomes.size();
    auto* bajo = chain.receives().rowFor(ChannelId{2});
    REQUIRE(bajo != nullptr);
    CHECK(bajo->data().exists());
    tap(*bajo, -6.0f);
    REQUIRE(rig.waitFor([&] { return near(sendTo(rig, 2, reverb.value)->gainDb, -6.0f); }));
    REQUIRE(
        rig.waitFor([&] { return count(rig, "send.set", base) == 1; })); // WS-270 r2: la respuesta, no sólo el estado
    real.pump();
    CHECK(count(rig, "send.set", base) == 1);
    CHECK(count(rig, "send.add", base) == 0);
    std::cout << "[08] fila de Bajo a -6 dB desde el panel: send.set x" << count(rig, "send.set", base) << ", nivel "
              << gainText(sendTo(rig, 2, reverb.value)->gainDb) << "\n";

    // M y Post/Pre: una orden cada uno.
    const std::size_t beforeMute = rig.outcomes.size();
    chain.receives().rowFor(ChannelId{2})->mute.onClick();
    REQUIRE(rig.waitFor([&] { return sendTo(rig, 2, reverb.value)->mute; }));
    (void)backlinedsp::testing::expectAnswer(rig, "send.set", beforeMute); // WS-316: la respuesta de SU orden
    real.pump();
    backlinedsp::testing::expectResponseCount(rig, beforeMute, 1);
    chain.receives().rowFor(ChannelId{2})->pre.onClick();
    REQUIRE(rig.waitFor([&] { return sendTo(rig, 2, reverb.value)->pre; }));
    (void)backlinedsp::testing::expectAnswer(rig, "send.set", beforeMute,
                                             2); // WS-316: la segunda respuesta de send.set
    real.pump();
    backlinedsp::testing::expectResponseCount(rig, beforeMute, 2);

    // Dos soltados seguidos sobre «Guitarra» (sin envio) sin esperar al motor: UNA send.add y el segundo se ignora.
    const std::size_t beforeCreate = rig.outcomes.size();
    auto* guitar = chain.receives().rowFor(ChannelId{3});
    REQUIRE(guitar != nullptr);
    CHECK_FALSE(guitar->data().exists());
    tap(*guitar, -12.0f);
    CHECK(chain.receives().isPending(ChannelId{3})); // la creacion va en camino: la fila no admite otra
    tap(*guitar, -4.0f);
    REQUIRE(rig.waitFor([&] { return sendTo(rig, 3, reverb.value) != nullptr; }));
    REQUIRE(rig.waitFor(
        [&] { return count(rig, "send.add", beforeCreate) == 1; })); // WS-270 r2: la respuesta, no sólo el estado
    real.pump();
    real.pump();
    CHECK(count(rig, "send.add", beforeCreate) == 1);
    CHECK(count(rig, "send.set", beforeCreate) == 0);
    CHECK(near(sendTo(rig, 3, reverb.value)->gainDb, -12.0f));
    CHECK_FALSE(chain.receives().isPending(ChannelId{3}));
    CHECK(chain.receives().rowFor(ChannelId{3})->data().exists());
    std::cout << "[08] fila de Guitarra sin envio: dos soltados seguidos (-12 y -4 dB): send.add x"
              << count(rig, "send.add", beforeCreate) << ", nivel " << gainText(sendTo(rig, 3, reverb.value)->gainDb)
              << " (el segundo se ignora)\n";

    // Teclear el valor de la fila «Teclas»: aceptar crea el envio con ese nivel (una orden, escrita sobre el panel).
    const std::size_t beforeTyped = rig.outcomes.size();
    chain.openLevelEntry(ChannelId{4}, reverb);
    REQUIRE(chain.levelEntry().isOpen());
    chain.levelEntry().setName("-9,5");
    REQUIRE(chain.levelEntry().submit());
    REQUIRE(rig.waitFor([&] { return sendTo(rig, 4, reverb.value) != nullptr; }));
    REQUIRE(rig.waitFor(
        [&] { return count(rig, "send.add", beforeTyped) == 1; })); // WS-270 r2: la respuesta, no sólo el estado
    real.pump();
    CHECK(count(rig, "send.add", beforeTyped) == 1);
    CHECK(near(sendTo(rig, 4, reverb.value)->gainDb, -9.5f));
    std::cout << "[08] valor tecleado \"-9,5\" en la fila de Teclas: send.add x" << count(rig, "send.add", beforeTyped)
              << ", nivel " << gainText(sendTo(rig, 4, reverb.value)->gainDb) << "\n";
    paintShell(real.shell, "08-06-recibe-de-editado-motor-real.png");
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163c real: with SHOW the effect bus button only says why and the panel keeps the fader and M of "
                 "the sends that exist",
                 "[ws163c][ui][real][show]")
{
    SimRig rig({}, liveSession, volt2Simulated());
    RealChain real(rig);
    auto& chain = *real.chain;
    REQUIRE(rig.source.addBusWithPlugin(effectBusRequest(rig.source.state(), ChannelId{1}, offCatalogReverb())) ==
            CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == 5; }));
    const ChannelId reverb = rig.source.state().channels.back().id;
    REQUIRE(rig.source.addSend(ChannelId{1}, SendTarget::toBus(reverb), false, -10.0f, false) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return sendTo(rig, 1, reverb.value) != nullptr; }));
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    REQUIRE(rig.waitFor([&] { return count(rig, "show.set") >= 1; })); // WS-270 r2: la respuesta, no sólo el estado
    real.pump();

    std::vector<std::string> said;
    chain.onStatus = [&said](const juce::String& t, NoticeClass) { said.push_back(t.toStdString()); };
    int asked = 0;
    chain.onRequestEffectBus = [&asked](ChannelId) { ++asked; };
    const std::size_t base = rig.outcomes.size();
    CHECK(chain.column().addEffectBusButton().getAlpha() < 1.0f);
    chain.column().addEffectBusButton().onClick();
    CHECK(asked == 0);
    REQUIRE(said.size() == 1);
    CHECK(said.back() == effectBusShowReason());

    chain.setChannel(reverb);
    real.pump();
    chain.openReceives();
    REQUIRE(chain.receives().isOpen());
    auto* voz = chain.receives().rowFor(ChannelId{1});
    auto* bajo = chain.receives().rowFor(ChannelId{2});
    REQUIRE(voz != nullptr);
    REQUIRE(bajo != nullptr);
    CHECK(voz->data().exists());
    CHECK(bajo->data().locked);
    CHECK(bajo->data().lockedReason == sendMissingShowReason());
    // Lo estructural no manda nada...
    tap(*bajo, -10.0f);
    voz->pre.onClick();
    voz->remove.onClick();
    (void)rig.waitFor([] { return false; }, std::chrono::milliseconds(200));
    backlinedsp::testing::expectResponseCount(rig, base, 0);
    // ...el nivel y el mute de lo que existe, si.
    tap(*voz, -4.0f);
    REQUIRE(rig.waitFor([&] { return near(sendTo(rig, 1, reverb.value)->gainDb, -4.0f); }));
    voz->mute.onClick();
    REQUIRE(rig.waitFor([&] { return sendTo(rig, 1, reverb.value)->mute; }));
    REQUIRE(
        rig.waitFor([&] { return count(rig, "send.set", base) == 2; })); // WS-270 r2: la respuesta, no sólo el estado
    real.pump();
    CHECK(count(rig, "send.set", base) == 2);
    CHECK(count(rig, "send.add", base) == 0);
    CHECK(count(rig, "send.remove", base) == 0);
    CHECK(count(rig, "channel.addBus", base) == 0);
    std::cout << "[08] SHOW: \"+ Bus de efecto\" atenuado y dice \"" << said.front()
              << "\" (0 peticiones); en el panel Recibe de la fila existente con fader y M vivos (2 send.set), "
                 "Post/Pre, quitar y la fila sin envio sin ordenes de routing\n";
    paintShell(real.shell, "08-07-recibe-de-show-motor-real.png");
}
