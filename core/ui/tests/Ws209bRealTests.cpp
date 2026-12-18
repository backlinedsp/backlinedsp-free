// WS-209 (b): la columna derecha del canal en la pantalla de plugin sobre el motor REAL en proceso (ProtocolRackSource,
// carpeta de datos y puertos propios, audio simulado, sesion del fixture con «Comp bajo» en el canal 2). Los plugins de
// la sesion no se cargan (sin escaner, ningun .vst3): la pantalla se abre con la apertura automatica desactivada y no
// sale ninguna orden `editor.*` ni `scanner.*`. Se cuentan las ordenes `channel.set` que manda el fader y el mute de la
// columna, con y sin SHOW. Sin ventanas reales, sin dispositivos de audio y sin entrada simulada. Nombres de caso solo
// ASCII (ctest/Windows). Lo que se cuenta sale por «[08]» para la evidencia.

#include "OutcomeSupport.h"
#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"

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

/// Fixture de ADR-0004: el canal 2 pasa a llamarse «Bajo» y lleva «Comp bajo» (pl3) y «EQ bajo» (pl4); nada se carga de
/// verdad. El canal sin plugins que quede en el fixture sirve para el caso vacio.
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
        p.ref.uid = std::string("ws209-") + std::to_string(id);
        p.ref.name = label;
        session.plugins.push_back(p);
        session.channels[1].chain.push_back(p.id);
    }
    session.nextId.pl = std::max(session.nextId.pl, 5u);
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
    ChannelColumn* column(ChannelId channel) const
    {
        const auto& chs = source.state().channels;
        for (int i = 0; i < static_cast<int>(chs.size()); ++i)
            if (chs[static_cast<std::size_t>(i)].id == channel)
                return rack->column(i);
        return nullptr;
    }

    TestEngine engine;
    ProtocolRackSource source;
    std::unique_ptr<RackView> rack;
    double clock = 0.0;
    std::vector<CommandOutcome> outcomes;
};
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws209b real: the column fader and mute send one channel.set each to the real engine, also with SHOW",
                 "[ws209][ws209b][ui][real]")
{
    Rig rig;
    rig.pump();
    rig.rack->showMode(Mode::Rack);
    const ChannelId bajo{2};
    const auto& st = rig.source.state();
    REQUIRE(st.channels[1].slots.size() == 2);
    const PluginId plugin = st.channels[1].slots[0].id;
    rig.rack->showPluginScreen(true, plugin);
    REQUIRE(rig.rack->pluginScreenVisible());
    auto* screen = rig.rack->pluginScreen();
    auto& col = screen->channelColumn();
    REQUIRE(col.channel() == bajo);
    REQUIRE_FALSE(col.isBus());
    std::cout << "[08] real: pantalla de pl" << plugin.value << " abierta; la columna es del canal " << bajo.value
              << " (" << st.channels[1].name << ")\n";
    const float gain0 = st.channels[1].gainDb;
    CHECK(col.fader().valueDb() == gain0);

    // 1. Fader: una orden, el motor la acepta y la tira del Rack enseña el mismo valor.
    int before = rig.ordersOfPrefix("channel.set");
    col.fader().setValueDb(-6.0f, true);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels[1].gainDb == -6.0f; }));
    REQUIRE(rig.waitFor(
        [&] { return rig.ordersOfPrefix("channel.set") == before + 1; })); // WS-270 r2: la respuesta, no sólo el estado
    rig.pump();
    CHECK(rig.ordersOfPrefix("channel.set") == before + 1);
    CHECK(col.fader().valueDb() == -6.0f);
    REQUIRE(rig.column(bajo) != nullptr);
    CHECK(rig.column(bajo)->fader().valueDb() == -6.0f);
    std::cout << "[08] real: fader de la columna -> -6 dB: motor " << rig.source.state().channels[1].gainDb
              << ", tira del Rack " << rig.column(bajo)->fader().valueDb() << ", ordenes channel.set +"
              << rig.ordersOfPrefix("channel.set") - before << "\n";

    // 2. M: una orden, mute en el canal y en la tira.
    before = rig.ordersOfPrefix("channel.set");
    col.muteToggle().toggle();
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels[1].mute; }));
    REQUIRE(rig.waitFor(
        [&] { return rig.ordersOfPrefix("channel.set") == before + 1; })); // WS-270 r2: la respuesta, no sólo el estado
    rig.pump();
    CHECK(rig.ordersOfPrefix("channel.set") == before + 1);
    CHECK(rig.column(bajo)->muteToggle().isActive());
    CHECK(col.muteToggle().isActive());
    std::cout << "[08] real: M de la columna -> mute del canal " << (rig.source.state().channels[1].mute ? "si" : "no")
              << ", tira del Rack " << (rig.column(bajo)->muteToggle().isActive() ? "si" : "no")
              << ", ordenes channel.set +" << rig.ordersOfPrefix("channel.set") - before << "\n";

    // 3. Con SHOW siguen vivos: sólo channel.set (nivel y mute), ningún comando de routing ni de plugins.
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    // WS-270: el motor publica showMode antes de contestar `show.set`; sin esperarla se cuenta como una orden más.
    REQUIRE(rig.waitFor([&] { return rig.ordersOfPrefix("show.set") >= 1; }));
    const int totalBefore = static_cast<int>(rig.outcomes.size());
    before = rig.ordersOfPrefix("channel.set");
    col.fader().setValueDb(-3.0f, true);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels[1].gainDb == -3.0f; }));
    col.muteToggle().toggle();
    REQUIRE(rig.waitFor([&] { return !rig.source.state().channels[1].mute; }));
    rig.pump();
    CHECK(rig.ordersOfPrefix("channel.set") == before + 2);
    backlinedsp::testing::expectResponseCount(rig, static_cast<std::size_t>(totalBefore), 2); // ninguna otra orden
    CHECK(rig.ordersOfPrefix("routing.") == 0);
    CHECK(rig.ordersOfPrefix("plugin.") == 0);
    CHECK(col.fader().valueDb() == -3.0f);
    CHECK_FALSE(col.muteToggle().isActive());
    std::cout << "[08] real: con SHOW fader -3 dB y M apagado: motor " << rig.source.state().channels[1].gainDb
              << " dB, mute " << (rig.source.state().channels[1].mute ? "si" : "no") << ", ordenes channel.set +"
              << rig.ordersOfPrefix("channel.set") - before << "\n";

    // 4. Medidores: lo que enseña la columna es lo que la fuente publica (entrada = patch, salida =
    // ChannelPost).
    screen->updateMeters();
    const auto meters = rig.source.meters(bajo);
    CHECK(col.inMeter().levels().peakDb == meters.in.peakDb);
    CHECK(col.outMeter().levels().peakDb == meters.out.peakDb);
    std::cout << "[08] real: medidores de la columna = fuente (entrada " << meters.in.peakDb << " dB, salida "
              << meters.out.peakDb << " dB)\n";

    // Ninguna ventana ni escaner: ninguna orden editor.* ni scanner.* en todo el guion.
    CHECK(rig.ordersOfPrefix("editor.") == 0);
    CHECK(rig.ordersOfPrefix("scanner.") == 0);
    std::cout << "[08] real: editor.* = " << rig.ordersOfPrefix("editor.")
              << ", scanner.* = " << rig.ordersOfPrefix("scanner.") << "\n";
}
