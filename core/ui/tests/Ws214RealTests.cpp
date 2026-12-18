// WS-214 (antes WS-211 c): ganancia de entrada de la cadena sobre el motor REAL en proceso (ProtocolRackSource, carpeta
// de datos y puertos propios, audio SIMULADO: nunca un dispositivo real). Los plugins de la sesion no se cargan (sin
// escaner, ningun .vst3): la pantalla se abre con la apertura automatica desactivada y no sale ninguna orden
// `editor.*` ni `scanner.*`. Se cuentan las ordenes `channel.set` que mandan la franja y la fila de la Cadena, desde la
// pantalla de plugin y desde la Cadena, con y sin SHOW, y que los medidores de etapa se piden al abrir la pantalla y se
// sueltan al cerrarla (el motor los mide sólo bajo demanda). Sin ventanas reales y sin entrada simulada. Nombres de
// caso solo ASCII (ctest/Windows). Lo que se cuenta sale por «[08]» para la evidencia.

#include "OutcomeSupport.h"
#include "SliderTestSupport.h"
#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iostream>
#include <nlohmann/json.hpp>
#include <random>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

/// Fixture de ADR-0004 con «Bajo» (canal 2) y dos plugins que no se cargan, sobre el dispositivo SIMULADO.
SessionModel liveSession()
{
    auto session = routingSession();
    REQUIRE(session.channels.size() >= 5);
    session.channels[1].name = "Bajo";
    for (const auto& [id, label] : {std::pair<std::uint32_t, const char*>{3, "Comp bajo"}, {4, "EQ bajo"}})
    {
        PluginModel p;
        p.id = PluginId{id};
        p.label = label;
        p.ref.format = PluginFormatId::Vst3;
        p.ref.uid = std::string("ws214-") + std::to_string(id);
        p.ref.name = label;
        session.plugins.push_back(p);
        session.channels[1].chain.push_back(p.id);
    }
    session.nextId.pl = std::max(session.nextId.pl, 5u);
    session.audio.sampleRate = 48000.0;
    session.audio.bufferSize = 64;
    session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
    session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
    return session;
}

struct Rig
{
    Rig()
        : engine(liveSession(),
                 [&](EngineOptions& options)
                 {
                     options.firstPort = nextPort();
                     options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
                     options.autosave = false;
                     options.audio = EngineAudioMode::Device; // el motor real con el dispositivo SIMULADO
                     options.audioEngineFactory = [] { return std::make_unique<audio_detail::SimulatedAudioEngine>(); };
                 })
    {
        source.setOutcomeListener([this](const CommandOutcome& outcome) { outcomes.push_back(outcome); });
        source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
        REQUIRE(waitFor([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }));
        rack = std::make_unique<RackView>(source, RackViewOptions{Density::Normal, ThemeMode::Dark, false});
        rack->setPluginLibrary(&source, {}); // la biblioteca real del motor, solo en memoria
        rack->onPluginScreenCreated = [](PluginScreen& s)
        {
            s.setForegroundRequests(false);
            s.setDisplayOverride(0);
            s.setAutoOpenAllowed(false);
        };
        rack->setSize(1366, 768);
    }

    ~Rig()
    {
        rack.reset();
        source.disconnect();
    }

    template <typename Pred> bool waitFor(Pred done, std::chrono::milliseconds timeout = 15000ms)
    {
        return backlinedsp::testing::waitUntil(
                   done,
                   [&]
                   {
                       clock += 0.01;
                       source.update(clock);
                   },
                   timeout)
            .ok;
    }
    void pump()
    {
        waitFor([] { return false; }, 150ms);
    }
    int ordersOfPrefix(const std::string& prefix) const
    {
        return static_cast<int>(std::count_if(outcomes.begin(), outcomes.end(),
                                              [&](const CommandOutcome& o) { return o.type.rfind(prefix, 0) == 0; }));
    }
    const ChannelView& channel(std::uint32_t id) const
    {
        for (const auto& c : source.state().channels)
            if (c.id.value == id)
                return c;
        FAIL("canal inexistente");
        return source.state().channels.front();
    }

    TestEngine engine;
    ProtocolRackSource source;
    std::unique_ptr<RackView> rack;
    double clock = 0.0;
    std::vector<CommandOutcome> outcomes;
};
} // namespace

TEST_CASE_METHOD(
    JuceFixture,
    "ws214 real: the strip and the Chain row send one channel.set per gesture to the real engine, also with "
    "SHOW",
    "[ws214][ui][real]")
{
    Rig rig;
    rig.pump();
    const ChannelId bajo{2};
    const auto& st = rig.source.state();
    REQUIRE(st.channels[1].slots.size() == 2);
    // El motor publica las claves: hay franja de entrada
    REQUIRE(rig.channel(2).stageGainsKnown);
    CHECK(rig.channel(2).inputGainDb == 0.0f);

    rig.rack->showPluginScreen(true, st.channels[1].slots[0].id);
    REQUIRE(rig.rack->pluginScreenVisible());
    auto* screen = rig.rack->pluginScreen();
    auto& strip = screen->inputStrip();
    REQUIRE(strip.channel() == bajo);
    REQUIRE(screen->inputStripShown());
    std::cout << "[08] real: pantalla de pl" << st.channels[1].slots[0].id.value
              << " abierta; franja «ENTRADA» del canal " << bajo.value << " (" << st.channels[1].name << ") de "
              << screen->inputStripBounds().getWidth() << " x " << screen->inputStripBounds().getHeight()
              << " px; hueco del editor " << screen->bodyBounds().getWidth() << " px\n";

    // 1. +6 dB de entrada tecleados en la franja: una orden channel.set, el motor la aplica y el fader lo enseña
    int before = rig.ordersOfPrefix("channel.set");
    strip.captionButton().onClick();
    REQUIRE(strip.editing());
    strip.field().setText("+6", false);
    REQUIRE(strip.commitText());
    REQUIRE(rig.waitFor([&] { return rig.channel(2).inputGainDb == 6.0f; }));
    REQUIRE(rig.waitFor(
        [&] { return rig.ordersOfPrefix("channel.set") == before + 1; })); // WS-270 r2: la respuesta, no sólo el estado
    rig.pump();
    CHECK(rig.ordersOfPrefix("channel.set") == before + 1);
    CHECK(strip.fader().valueText() == "+6,0 dB");
    std::cout << "[08] real: franja, entrada +6 dB tecleada -> motor " << rig.channel(2).inputGainDb << " dB, fader «"
              << strip.fader().valueText() << "», ordenes channel.set +" << rig.ordersOfPrefix("channel.set") - before
              << "\n";

    // 2. Arrastre en el fader: una orden por décima distinta, ninguna al soltar
    before = rig.ordersOfPrefix("channel.set");
    strip.fader().setValueDb(-3.0f, true);
    strip.fader().setValueDb(-3.04f, true); // la misma décima
    strip.fader().setValueDb(-7.5f, true);
    strip.fader().onGesture(false);
    REQUIRE(rig.waitFor([&] { return rig.channel(2).inputGainDb == -7.5f; }));
    REQUIRE(rig.waitFor(
        [&] { return rig.ordersOfPrefix("channel.set") == before + 2; })); // WS-270 r2: la respuesta, no sólo el estado
    rig.pump();
    CHECK(rig.ordersOfPrefix("channel.set") == before + 2);
    CHECK(rig.channel(2).gainDb == st.channels[1].gainDb); // el fader del canal no se toca
    std::cout << "[08] real: franja, arrastre a -3,0 y -7,5 dB -> motor " << rig.channel(2).inputGainDb
              << " dB, ordenes channel.set +" << rig.ordersOfPrefix("channel.set") - before << " (una por décima)\n";

    // 3. Teclear 0: una orden
    before = rig.ordersOfPrefix("channel.set");
    strip.captionButton().onClick();
    strip.field().setText("0", false);
    REQUIRE(strip.commitText());
    REQUIRE(rig.waitFor([&] { return rig.channel(2).inputGainDb == 0.0f; }));
    REQUIRE(rig.waitFor(
        [&] { return rig.ordersOfPrefix("channel.set") == before + 1; })); // WS-270 r2: la respuesta, no sólo el estado
    rig.pump();
    CHECK(rig.ordersOfPrefix("channel.set") == before + 1);
    std::cout << "[08] real: franja, teclear 0 -> motor " << rig.channel(2).inputGainDb << " dB, ordenes channel.set +"
              << rig.ordersOfPrefix("channel.set") - before << "\n";

    // 4. Desde la Cadena: la fila «Ganancia de entrada» lee el mismo valor y manda la misma orden
    rig.rack->showPluginScreen(false);
    rig.rack->showMode(Mode::Chain);
    auto* chain = rig.rack->chainView();
    REQUIRE(chain != nullptr);
    chain->setChannel(bajo);
    auto& col = chain->column();
    REQUIRE(col.gainRowShown());
    CHECK(chain->canvas().routeCellFor(makeNodeId(NodeSpace::ChannelPre, 2)) != nullptr);
    before = rig.ordersOfPrefix("channel.set");
    col.gainValueButton().onClick();
    REQUIRE(chain->levelEntry().isOpen());
    CHECK(chain->selectedNode() == NodeId{}); // abrir el panel de texto no selecciona nada
    chain->levelEntry().setName("-3,5");
    REQUIRE(chain->levelEntry().submit());
    REQUIRE(rig.waitFor([&] { return rig.channel(2).inputGainDb == -3.5f; }));
    REQUIRE(rig.waitFor(
        [&] { return rig.ordersOfPrefix("channel.set") == before + 1; })); // WS-270 r2: la respuesta, no sólo el estado
    rig.pump();
    CHECK(rig.ordersOfPrefix("channel.set") == before + 1);
    chain->refresh();
    CHECK(chain->canvas().inputGainLineShown());
    CHECK(col.gainValueButton().text().toStdString() == formatStageGainUnit(-3.5f));
    std::cout << "[08] real: Cadena del canal 2, fila «Ganancia de entrada» tecleada a -3,5 dB -> motor "
              << rig.channel(2).inputGainDb << " dB (1 orden); línea de la Entrada visible\n";

    // 5. Con SHOW sigue viva: sólo channel.set, ningún comando de routing ni de plugins
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    // WS-270: el motor publica el estado (showMode) ANTES de contestar `show.set`; sin esperar su respuesta, llega
    // después de tomar la cuenta y se cuenta como una orden más (2 == 1).
    REQUIRE(rig.waitFor(
        [&]
        {
            return std::any_of(rig.outcomes.begin(), rig.outcomes.end(),
                               [](const CommandOutcome& o) { return o.type == "show.set"; });
        }));
    chain->refresh();
    const int totalBefore = static_cast<int>(rig.outcomes.size());
    before = rig.ordersOfPrefix("channel.set");
    auto& sl = col.gainSlider();
    dragSliderToX(sl, sl.xForDb(0.0f));
    REQUIRE(rig.waitFor([&] { return rig.channel(2).inputGainDb == 0.0f; }));
    REQUIRE(rig.waitFor(
        [&] { return rig.ordersOfPrefix("channel.set") == before + 1; })); // WS-270 r2: la respuesta, no sólo el estado
    rig.pump();
    CHECK(rig.ordersOfPrefix("channel.set") == before + 1);
    backlinedsp::testing::expectResponseCount(rig, static_cast<std::size_t>(totalBefore), 1); // ninguna otra orden
    CHECK(rig.ordersOfPrefix("routing.") == 0);
    CHECK(rig.ordersOfPrefix("plugin.") == 0);
    std::cout
        << "[08] real: con SHOW la entrada vuelve a 0 dB desde la fila de la Cadena (1 orden channel.set, ninguna "
           "de routing ni de plugins): motor "
        << rig.channel(2).inputGainDb << " dB\n";

    // 6. (WS-215) La ganancia de salida heredada ya no tiene aviso en la columna: el motor la ignora y avisa al cargar
    // la sesión (ver «ws215 real: ...»).

    // Ninguna ventana ni escaner en todo el guion
    CHECK(rig.ordersOfPrefix("editor.") == 0);
    CHECK(rig.ordersOfPrefix("scanner.") == 0);
    std::cout << "[08] real: editor.* = " << rig.ordersOfPrefix("editor.")
              << ", scanner.* = " << rig.ordersOfPrefix("scanner.") << "\n";
}

TEST_CASE_METHOD(JuceFixture,
                 "ws215 real: a beta17 session with an output gain warns on load and the chain column shows nothing",
                 "[ws215][ws214][ui][real]")
{
    // WS-215 sustituye al paso 6 del guion de arriba (el aviso de la columna con «Poner a 0 dB»): con la interfaz
    // conectada al motor real, se carga una sesión de la beta.17 con −4 dB de salida de la cadena en «Bajo». El motor
    // no la aplica y avisa (`session.chainOutGainRetired`); la fuente reenvía el aviso como un CommandOutcome «notice»
    // (el que la aplicación enseña con el aviso flotante de siempre); la columna de la Cadena de ese canal no enseña
    // nada de la ganancia de salida. Con BACKLINEDSP_WS215_CAPTURE_DIR guarda la captura offscreen de la Cadena de
    // «Bajo».
    Rig rig;
    rig.pump();
    REQUIRE(rig.channel(2).stageGainsKnown);
    auto doc = nlohmann::ordered_json::parse(serializeSession(liveSession()));
    doc["channels"][1]["chainOutGainDb"] = -4.0;
    const auto file = rig.engine.dataDir.path / "beta17-bajo.wstage";
    {
        std::ofstream out(file, std::ios::binary);
        out << doc.dump(2);
    }
    rig.outcomes.clear();
    REQUIRE(rig.engine.call(SessionLoad{file.generic_string()}).ok);
    const auto noticed = [&]
    {
        return std::any_of(rig.outcomes.begin(), rig.outcomes.end(), [](const CommandOutcome& o)
                           { return o.type == "notice" && o.errorCode == "session.chainOutGainRetired"; });
    };
    REQUIRE(rig.waitFor(noticed));
    rig.pump();
    // Los avisos que llegan (ronda 5, O-b7; medidos en esta ronda): el de la ganancia retirada (loadId de la carga) y
    // un `plugin.notInCatalog` por cada plugin de la sesión (EQ voz, Dinámica voz, Comp bajo, EQ bajo: el catálogo de
    // esta prueba está vacío), CORRECTOS: el motor los monta en seco y lo dice. Ningún otro código; la cuenta de
    // `plugin.notInCatalog` no se fija (llegan por el hilo de carga).
    for (const auto& o : rig.outcomes)
        if (o.type == "notice")
        {
            INFO(o.errorCode << ": " << o.message);
            CHECK((o.errorCode == "session.chainOutGainRetired" || o.errorCode == "plugin.notInCatalog"));
            if (o.errorCode == "plugin.notInCatalog")
                CHECK(o.message.find("Suena en seco") != std::string::npos);
        }
    // WS-253 (b): la fuente ya reenvía más avisos del motor (p. ej. `plugin.notInCatalog` de esta sesión sin catálogo):
    // se cuenta sólo el de la ganancia de salida retirada.
    const auto retired = [](const CommandOutcome& o)
    { return o.type == "notice" && o.errorCode == "session.chainOutGainRetired"; };
    const auto notice = std::find_if(rig.outcomes.begin(), rig.outcomes.end(), retired);
    REQUIRE(notice != rig.outcomes.end());
    CHECK(notice->message == "Bajo: la ganancia de salida de la cadena (\xE2\x88\x92"
                             "4,0 dB) ya no existe y no se aplica. Ajusta el fader si hace falta; al guardar la "
                             "sesión, este aviso desaparece.");
    CHECK(std::count_if(rig.outcomes.begin(), rig.outcomes.end(), retired) == 1); // un solo aviso (sólo «Bajo»)
    std::cout << "[08] real: sesión de la beta.17 cargada; aviso a la interfaz «" << notice->message << "»\n";

    // El estado ya no trae la clave y la ganancia de entrada sigue publicada (los mandos de entrada siguen ahí).
    REQUIRE(rig.channel(2).stageGainsKnown);
    CHECK(rig.channel(2).gainDb == 0.0f); // no se pliega en el fader

    rig.rack->showMode(Mode::Chain);
    auto* chain = rig.rack->chainView();
    REQUIRE(chain != nullptr);
    chain->setChannel(ChannelId{2});
    chain->refresh();
    auto& col = chain->column();
    REQUIRE(col.gainRowShown());
    std::vector<juce::Component*> all;
    std::function<void(juce::Component&)> collect = [&](juce::Component& c)
    {
        for (auto* child : c.getChildren())
        {
            all.push_back(child);
            collect(*child);
        }
    };
    collect(col);
    for (auto* c : all)
    {
        INFO(c->getTitle().toStdString());
        CHECK_FALSE(c->getTitle().containsIgnoreCase("salida de la cadena"));
        CHECK_FALSE(c->getTitle().containsIgnoreCase("Poner a 0"));
    }
    std::cout << "[08] real: Cadena de «Bajo»: fila «Ganancia de entrada» visible, ningún aviso ni mando de la "
                 "ganancia de salida ("
              << all.size() << " componentes revisados)\n";

    std::string dir; // BACKLINEDSP_WS215_CAPTURE_DIR, sin getenv (MSVC lo marca como inseguro)
#if defined(_MSC_VER)
    {
        char* value = nullptr;
        std::size_t length = 0;
        if (_dupenv_s(&value, &length, "BACKLINEDSP_WS215_CAPTURE_DIR") == 0 && value != nullptr)
            dir = value;
        std::free(value);
    }
#else
    if (const char* value = std::getenv("BACKLINEDSP_WS215_CAPTURE_DIR"))
        dir = value;
#endif
    if (!dir.empty())
    {
        const auto image = rig.rack->createComponentSnapshot(rig.rack->getLocalBounds(), true, 1.0f);
        const juce::File png =
            juce::File(juce::String::fromUTF8(dir.c_str())).getChildFile("05-cadena-bajo-beta17.png");
        png.getParentDirectory().createDirectory();
        png.deleteFile();
        if (auto stream = png.createOutputStream())
        {
            juce::PNGImageFormat format;
            format.writeImageToStream(image, *stream);
        }
        const auto colImage = col.createComponentSnapshot(col.getLocalBounds(), true, 1.0f);
        const juce::File colPng = png.getSiblingFile("05-columna-bajo-beta17.png");
        colPng.deleteFile();
        if (auto stream = colPng.createOutputStream())
        {
            juce::PNGImageFormat format;
            format.writeImageToStream(colImage, *stream);
        }
        std::cout << "[08] real: capturas offscreen en " << png.getFullPathName() << " y " << colPng.getFullPathName()
                  << "\n";
    }
    CHECK(rig.ordersOfPrefix("editor.") == 0);
    CHECK(rig.ordersOfPrefix("scanner.") == 0);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws214 real: the stage meters are requested when the strip appears and released when it goes away",
                 "[ws214][ui][real][meters]")
{
    Rig rig;
    rig.pump();
    const ChannelId bajo{2};
    CHECK(rig.source.stageMeterSubscriptions() == 0);
    // Sin la pantalla no hay medidores de etapa: el cuadro del motor no los trae
    rig.pump();
    CHECK_FALSE(rig.source.meters(bajo).inAfterGain);

    rig.rack->showPluginScreen(true, rig.source.state().channels[1].slots[0].id);
    REQUIRE(rig.rack->pluginScreenVisible());
    auto* screen = rig.rack->pluginScreen();
    screen->updateMeters();
    CHECK(screen->inputStripShown());
    CHECK(rig.source.stageMetersWanted());
    CHECK(rig.source.stageMeterSubscriptions() == 1);
    // El motor (medidores bajo demanda, audio simulado) empieza a medir y los trae por su nombre
    const bool arrived = rig.waitFor(
        [&]
        {
            screen->updateMeters();
            return rig.source.meters(bajo).inAfterGain;
        });
    REQUIRE(arrived);
    const auto m = rig.source.meters(bajo);
    std::cout << "[08] real: franja a la vista -> suscripciones " << rig.source.stageMeterSubscriptions()
              << ", `channelIn` llega (entrada tras la ganancia " << m.in.peakDb << " dB)\n";
    CHECK(screen->inputStrip().feedCount() > 0);

    // El medidor de entrada mide TRAS la ganancia de entrada: +6 dB sube la lectura unos 6 dB
    const float before = m.in.peakDb;
    REQUIRE(rig.source.setInputGainDb(bajo, 6.0f) == CommandResult::Ok);
    REQUIRE(rig.waitFor(
        [&]
        {
            screen->updateMeters();
            return rig.source.meters(bajo).in.peakDb > before + 4.0f;
        }));
    const auto raised = rig.source.meters(bajo);
    CHECK(raised.in.peakDb == Catch::Approx(before + 6.0f).margin(1.5));
    CHECK(screen->inputStrip().fader().valueText() == "+6,0 dB");
    std::cout << "[08] real: +6 dB de entrada -> el medidor de la franja pasa de " << before << " a "
              << raised.in.peakDb << " dB\n";

    // Plegar la cadena pliega la franja con ella: se sueltan
    screen->setSideCollapsed(true);
    screen->updateMeters();
    CHECK_FALSE(rig.source.stageMetersWanted());
    CHECK(rig.source.stageMeterReleases() == 1);
    screen->setSideCollapsed(false);
    screen->updateMeters();
    CHECK(rig.source.stageMetersWanted());
    CHECK(rig.source.stageMeterSubscriptions() == 2);

    // Cerrar la pantalla: se sueltan y el cuadro vuelve a ser el clásico («sin dato»)
    rig.rack->showPluginScreen(false);
    CHECK_FALSE(rig.source.stageMetersWanted());
    CHECK(rig.source.stageMeterReleases() == 2);
    REQUIRE(rig.waitFor([&] { return !rig.source.meters(bajo).inAfterGain; }));
    std::cout << "[08] real: pantalla cerrada -> bajas " << rig.source.stageMeterReleases()
              << ", medidores de etapa sin dato (inAfterGain=" << rig.source.meters(bajo).inAfterGain << ")\n";
    CHECK(rig.ordersOfPrefix("scanner.") == 0);
}
