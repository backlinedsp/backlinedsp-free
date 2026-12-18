// WS-219 (b3): «Escuchar entrada» desde la pantalla de plugin sobre el motor REAL en proceso (ProtocolRackSource,
// carpeta de datos y puertos propios, audio SIMULADO: nunca un dispositivo real; ningún .vst3 se carga ni se escanea).
// Pulsar el botón pone `listenInput` en el estado del motor; mantenerlo más que la caducidad (2 s) lo sigue manteniendo
// porque el temporizador del hilo de mensajes renueva cada 500 ms; soltar lo apaga. Con SHOW también. Sin ventanas
// reales y sin entrada simulada (se usa la API del botón). Nombres de caso sólo ASCII; lo que se cuenta sale por
// «[08]».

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
#include <iostream>
#include <random>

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
        p.ref.uid = std::string("ws219b3-") + std::to_string(id);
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
        rack->setVisible(true); // sin ventana: sólo la marca de visibilidad que mira el temporizador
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
                       juce::MessageManager::getInstance()->runDispatchLoopUntil(2); // el temporizador de renovación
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

TEST_CASE_METHOD(JuceFixture,
                 "ws219b3 real: the button holds the listen on the real engine past its lease and releases it",
                 "[ws219b3][ui][real]")
{
    Rig rig;
    rig.pump();
    const auto& st = rig.source.state();
    REQUIRE(st.channels[1].slots.size() == 2);
    REQUIRE(rig.channel(2).listenInputKnown); // el motor publica la clave
    CHECK_FALSE(rig.channel(2).listenInput);
    rig.rack->showPluginScreen(true, st.channels[1].slots[0].id);
    REQUIRE(rig.rack->pluginScreenVisible());
    auto* screen = rig.rack->pluginScreen();
    auto& strip = screen->inputStrip();
    REQUIRE(strip.listenShown());
    std::cout << "[08] real: pantalla de pl" << st.channels[1].slots[0].id.value << " abierta; boton \""
              << strip.listenButton().text().toStdString() << "\" de " << strip.listenButton().getWidth() << " x "
              << strip.listenButton().getHeight() << " px bajo el fader de entrada del canal 2\n";

    // 1. Pulsar: el estado del motor pasa a listenInput true
    strip.listenButton().press();
    REQUIRE(rig.waitFor([&] { return rig.channel(2).listenInput; }));
    std::cout << "[08] real: pulsar -> channels.ch2.listenInput = true\n";
    // 2. Mantener 2,8 s (mas que la caducidad de 2 s): sigue encendido porque se renueva cada 500 ms
    const auto begin = std::chrono::steady_clock::now();
    rig.waitFor([&] { return false; }, 2800ms);
    const auto held = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin);
    CHECK(rig.channel(2).listenInput);
    CHECK(rig.source.inputListenRenewals() >= 4);
    std::cout << "[08] real: mantenido " << held.count() << " ms (caducidad 2000 ms): sigue true; renovaciones "
              << rig.source.inputListenRenewals() << "\n";
    // 3. Soltar: se apaga y no vuelve a encenderse
    strip.listenButton().release();
    REQUIRE(rig.waitFor([&] { return !rig.channel(2).listenInput; }));
    rig.waitFor([&] { return false; }, 700ms);
    CHECK_FALSE(rig.channel(2).listenInput);
    std::cout << "[08] real: soltar -> listenInput = false (y sigue false 700 ms despues)\n";
    // 4. Con SHOW tambien, y cerrar la pantalla con el boton pulsado lo suelta
    rig.source.setShowMode(true);
    rig.waitFor([&] { return rig.source.state().showMode; });
    strip.listenButton().press();
    REQUIRE(rig.waitFor([&] { return rig.channel(2).listenInput; }));
    std::cout << "[08] real: con SHOW pulsar -> listenInput = true\n";
    screen->close();
    REQUIRE(rig.waitFor([&] { return !rig.channel(2).listenInput; }));
    std::cout << "[08] real: cerrar la pantalla con el boton pulsado -> listenInput = false\n";
}
