// WS-225 (a): bancos de seis faders sobre el motor REAL en proceso (ProtocolRackSource, carpeta de datos y puertos
// propios, audio SIMULADO: nunca un dispositivo real; ningún plugin se carga ni se escanea). 13 canales de entrada y un
// grupo («Bateria», con cuatro canales): se cambia de banco con un toque y se mueve el fader de un canal del segundo
// banco; el motor lo recibe. Sin ventanas reales y sin entrada simulada del SO (se usa la API de los widgets). Nombres
// de caso sólo ASCII; lo que se cuenta sale por «[08]».

#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "audio/SimulatedAudioEngine.h"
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
        c.in = {1};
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
                     options.audioEngineFactory = [] { return std::make_unique<audio_detail::SimulatedAudioEngine>(); };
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
    std::string visible()
    {
        std::string text;
        for (int i = 0; i < rack->columnCount(); ++i)
            if (rack->column(i)->isVisible())
                text += (text.empty() ? "" : ",") + std::to_string(rack->column(i)->channelId().value);
        return text;
    }
    TestEngine engine;
    ProtocolRackSource source;
    std::unique_ptr<RackView> rack;
    double clock = 0.0;
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws225a real: switching banks and moving a fader of the second bank on the real engine",
                 "[ws225a][ui][real]")
{
    Rig rig;
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == 14; }));
    rig.waitFor([] { return false; }, 200ms);
    auto& rack = *rig.rack;
    REQUIRE(rack.bankBarShown());
    std::cout << "[08] real: 14 canales (13 entradas y el grupo ch14), barra de bancos con "
              << rack.bankBar().buttonCount() << " botones; banco a la vista " << rack.selectedBankId()
              << " con las tiras " << rig.visible() << "\n";
    CHECK(rig.visible() == "1,2,3,4,5,6");

    rig.tap(*rack.bankBar().button("num:2"));
    CHECK(rack.selectedBankId() == "num:2");
    CHECK(rig.visible() == "7,8,9,10,11,12");
    std::cout << "[08] real: toque en \"7-12\" -> tiras " << rig.visible() << " de " << rack.grid().stripWidth
              << " px\n";

    ChannelColumn* eight = nullptr;
    for (int i = 0; i < rack.columnCount(); ++i)
        if (rack.column(i)->channelId().value == 8)
            eight = rack.column(i);
    REQUIRE(eight != nullptr);
    REQUIRE(eight->isVisible());
    eight->fader().setValueDb(-6.0f, true);
    const auto gain = [&]
    {
        for (const auto& c : rig.source.state().channels)
            if (c.id.value == 8)
                return c.gainDb;
        return 0.0f;
    };
    REQUIRE(rig.waitFor([&] { return std::abs(gain() + 6.0f) < 0.1f; }));
    std::cout << "[08] real: fader del canal 8 a -6 dB -> el motor publica gainDb = " << gain() << "\n";

    rig.tap(*rack.bankBar().button("grp:14:1"));
    CHECK(rig.visible() == "3,4,5,9,14");
    std::cout << "[08] real: toque en \"Bateria\" -> tiras " << rig.visible() << " (grupo ch14 en la sexta posicion)\n";

    // Con SHOW, cambiar de banco sigue funcionando
    rig.source.setShowMode(true);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    rig.tap(*rack.bankBar().button("num:1"));
    CHECK(rig.visible() == "1,2,3,4,5,6");
    std::cout << "[08] real: con SHOW, toque en \"1-6\" -> tiras " << rig.visible() << "\n";
    rig.tap(*rack.bankBar().button("all"));
    CHECK(rack.overviewMode());
    std::cout << "[08] real: \"Todos\" -> vista general con " << rack.overview().tileCount() << " fichas\n";
}
