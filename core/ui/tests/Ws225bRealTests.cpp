// WS-225 (b): vista general de medidores sobre el motor REAL en proceso (ProtocolRackSource, carpeta de datos y puertos
// propios, audio SIMULADO con una señal de entrada que satura sólo el canal 7: nunca un dispositivo real; ningún plugin
// se carga ni se escanea). Con el banco «1–6» a la vista, el canal 7 (banco «7–12», no visible) satura y su pico queda
// retenido; «Todos» lo enseña; tocar su ficha salta a su banco con la tira resaltada; con la señal ya apagada, «Borrar
// picos» apaga la luz y no vuelve. Sin ventanas reales y sin entrada simulada del SO (se usa la API de los widgets).
// Nombres de caso sólo ASCII; lo que se cuenta sale por «[08]».

#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <iostream>
#include <memory>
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

constexpr std::uint32_t kGroup = 14;

SessionModel liveSession()
{
    auto session = routingSession();
    session.channels.clear();
    session.plugins.clear();
    for (std::uint32_t i = 1; i <= 13; ++i)
    {
        ChannelModel c;
        c.id = ChannelId{i};
        c.name = "Canal " + std::to_string(i);
        c.in = {static_cast<int>((i - 1) % 8 + 1)}; // el dispositivo simulado tiene 8 entradas
        c.out = {1, 2};
        if (i == 3 || i == 4 || i == 5 || i == 9)
            c.outBus = ChannelId{kGroup};
        session.channels.push_back(c);
    }
    ChannelModel group;
    group.id = ChannelId{kGroup};
    group.name = "Bater\xC3\xAD"
                 "a";
    group.kind = ChannelKind::Bus;
    group.busRole = BusRole::Group;
    group.busWidth = 2;
    group.out = {1, 2};
    session.channels.push_back(group);
    session.nextId.ch = 15;
    session.nextId.pl = 1;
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
                     options.audio = EngineAudioMode::Device;
                     auto flag = loud;
                     options.audioEngineFactory = [flag]
                     {
                         audio_detail::SimulatedAudioOptions simulated;
                         // La entrada física 7 lleva una senoide de 1,3 (por encima de 0 dBFS) mientras `loud`; el
                         // resto, una senoide suave de -30 dBFS.
                         simulated.input = [flag](int channel, std::int64_t sample)
                         {
                             const float phase = static_cast<float>(sample) * 0.0143f;
                             const float amplitude = (channel == 7 && flag->load()) ? 1.3f : 0.03f;
                             return amplitude * std::sin(phase * static_cast<float>(channel));
                         };
                         return std::make_unique<audio_detail::SimulatedAudioEngine>(simulated);
                     };
                 })
    {
        source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
        REQUIRE(waitFor([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }));
        rack = std::make_unique<RackView>(source, RackViewOptions{Density::Normal, ThemeMode::Dark, false});
        rack->setSize(1366, 768);
        rack->setVisible(true);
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
                       if (rack)
                           rack->updatePeakHolds(); // lo que hace el temporizador del Rack a 30 Hz
                       juce::MessageManager::getInstance()->runDispatchLoopUntil(2);
                   },
                   timeout)
            .ok;
    }
    void tap(juce::Component& c)
    {
        const auto centre = c.getLocalBounds().getCentre().toFloat();
        const auto now = juce::Time::getCurrentTime();
        const auto event = [&]
        {
            return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), centre, juce::ModifierKeys(),
                                    0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now, centre, now, 1, false);
        };
        c.mouseDown(event());
        c.mouseUp(event());
    }
    std::shared_ptr<std::atomic<bool>> loud = std::make_shared<std::atomic<bool>>(true);
    TestEngine engine;
    ProtocolRackSource source;
    std::unique_ptr<RackView> rack;
    double clock = 0.0;
};
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws225b real: a retained peak of a channel in a hidden bank, the jump from its tile and Borrar picos",
                 "[ws225b][ui][real]")
{
    Rig rig;
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == 14; }));
    auto& rack = *rig.rack;
    REQUIRE(rack.bankBarShown());
    CHECK(rack.selectedBankId() == "num:1"); // el canal 7 está en «7-12»: no se ve
    // 1. El canal 7 satura con el banco 1 a la vista: la retención cuenta con la vista general cerrada.
    REQUIRE(rig.waitFor([&] { return rack.peakHolds().held(ChannelId{7}); }));
    CHECK(rack.peakHolds().count(rig.source.state().channels) == 1); // sólo el 7
    CHECK(rack.bankBar().button("all")->activity() == BankActivity::Clip);
    std::cout
        << "[08] real: banco " << rack.selectedBankId()
        << " a la vista; el canal 7 (banco num:2, oculto) satura -> pico retenido; el punto de \"Todos\" en rojo\n";
    // 2. «Todos»: la vista general enseña la luz del canal 7 y la cabecera lo cuenta.
    rig.tap(*rack.bankBar().button("all"));
    REQUIRE(rack.overviewMode());
    auto* tile = rack.overview().tileView(ChannelId{7});
    REQUIRE(tile != nullptr);
    CHECK(tile->data().held);
    CHECK(rack.overview().heading().toStdString().find("1 satur") != std::string::npos);
    std::cout << "[08] real: vista general con " << rack.overview().tileCount() << " fichas; cabecera \""
              << rack.overview().heading().toStdString() << "\"; ficha 7: \"" << tile->getTitle().toStdString()
              << "\"\n";
    // 3. Tocar la ficha del 7: salta a «7-12» con su tira resaltada.
    rig.tap(*tile);
    CHECK(rack.selectedBankId() == "num:2");
    CHECK(rack.highlightedChannel().value == 7);
    CHECK(rack.highlightFrame().isVisible());
    std::cout << "[08] real: toque en la ficha 7 -> banco " << rack.selectedBankId() << ", tira resaltada (marco "
              << rack.highlightFrame().getWidth() << " x " << rack.highlightFrame().getHeight() << " px)\n";
    // 4. La señal se apaga; la luz sigue retenida; «Borrar picos» la apaga y no vuelve.
    rig.loud->store(false);
    rig.waitFor([] { return false; }, 700ms);
    CHECK(rack.peakHolds().held(ChannelId{7}));
    rig.tap(*rack.bankBar().button("all"));
    REQUIRE(rack.overviewMode());
    CHECK(rack.overview().tileView(ChannelId{7})->data().held);
    rig.tap(rack.overview().clearButton());
    CHECK(rack.peakHolds().empty());
    rig.waitFor([] { return false; }, 700ms);
    CHECK(rack.peakHolds().empty());
    CHECK_FALSE(rack.overview().tileView(ChannelId{7})->data().held);
    std::cout
        << "[08] real: senal apagada, la luz sigue; \"Borrar picos\" -> 0 retenidos y siguen 0 tras 700 ms; cabecera \""
        << rack.overview().heading().toStdString() << "\"\n";
    // 5. Con SHOW también.
    rig.source.setShowMode(true);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    rig.tap(rack.overview().clearButton());
    std::cout << "[08] real: con SHOW, \"Borrar picos\" funciona\n";
}
