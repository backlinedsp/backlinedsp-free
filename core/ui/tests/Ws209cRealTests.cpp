// WS-209 (c): la columna izquierda (la cadena en tarjetas) de la pantalla de plugin sobre el motor REAL en proceso
// (ProtocolRackSource, carpeta de datos y puertos propios, audio simulado, sesion del fixture con «Comp bajo» y «EQ
// bajo» en el canal 2). Los plugins no se cargan (sin escaner, ningun .vst3): la pantalla se abre con la apertura
// automatica desactivada, asi que no sale ninguna orden `editor.*` ni `scanner.*`. Se cuentan las ordenes: cambiar de
// plugin con una tarjeta no manda ninguna, ON/BYP manda `plugin.bypass`, plegar y desplegar no manda ordenes de
// routing. Sin ventanas reales, sin dispositivos de audio y sin entrada simulada. Nombres de caso solo ASCII.
// Lo que se cuenta sale por «[08]» para la evidencia.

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
                 "ws209c real: cards switch plugin without orders, ON/BYP sends plugin.bypass and folding sends none",
                 "[ws209][ws209c][ui][real]")
{
    Rig rig;
    rig.pump();
    rig.rack->showMode(Mode::Rack);
    const ChannelId bajo{2};
    const auto& st = rig.source.state();
    REQUIRE(st.channels[1].slots.size() == 2);
    const PluginId first = st.channels[1].slots[0].id;
    const PluginId second = st.channels[1].slots[1].id;
    rig.rack->showPluginScreen(true, first);
    REQUIRE(rig.rack->pluginScreenVisible());
    auto* screen = rig.rack->pluginScreen();
    auto& col = screen->chainColumn();
    REQUIRE(col.cardCount() == 2);
    CHECK(col.cards()[0].current);
    std::cout << "[08] real: pantalla de pl" << first.value << "; la columna lleva " << col.cardCount()
              << " tarjetas (canal " << bajo.value << ")\n";

    // 1. Tocar la tarjeta del segundo: cambia de plugin, ninguna orden nueva.
    const int base = static_cast<int>(rig.outcomes.size());
    col.tapCard(1);
    rig.pump();
    CHECK(screen->plugin() == second);
    CHECK(col.cards()[1].current);
    backlinedsp::testing::expectResponseCount(rig, static_cast<std::size_t>(base), 0);
    std::cout << "[08] real: tarjeta 2 -> pantalla en pl" << screen->plugin().value << ", ordenes nuevas "
              << static_cast<int>(rig.outcomes.size()) - base << "\n";

    // 2. ON/BYP de la primera tarjeta: una orden plugin.bypass y el motor la acepta.
    int before = rig.ordersOfPrefix("plugin.bypass");
    col.tapBypass(0);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels[1].slots[0].bypass; }));
    REQUIRE(rig.waitFor([&] { return rig.ordersOfPrefix("plugin.bypass") == before + 1; })); // WS-270 r2
    rig.pump();
    CHECK(rig.ordersOfPrefix("plugin.bypass") == before + 1);
    CHECK(col.cards()[0].bypass);
    std::cout << "[08] real: ON/BYP de la tarjeta 1 -> bypass en el motor "
              << (rig.source.state().channels[1].slots[0].bypass ? "si" : "no") << ", ordenes plugin.bypass +"
              << rig.ordersOfPrefix("plugin.bypass") - before << "\n";
    col.tapBypass(0);
    REQUIRE(rig.waitFor([&] { return !rig.source.state().channels[1].slots[0].bypass; }));
    // WS-270: el estado llega antes que la respuesta de la orden; se espera la respuesta antes de tomar la cuenta.
    REQUIRE(rig.waitFor([&] { return rig.ordersOfPrefix("plugin.bypass") == before + 2; }));

    // 3. Plegar y desplegar a mano: sin ordenes (no hay editor abierto) y la preferencia no se escribe (sin carpeta).
    const int total = static_cast<int>(rig.outcomes.size());
    screen->toggleSideFold();
    CHECK(col.collapsed());
    screen->toggleSideFold();
    CHECK_FALSE(col.collapsed());
    // WS-209 (c): la columna del canal también se pliega a mano; sin editor en el hueco (el motor real no carga plugins
    // aquí) la regla automática no pliega nada y no sale ninguna orden
    CHECK_FALSE(screen->foldDecision().leftReason == SideFoldReason::Auto);
    screen->toggleChannelFold();
    CHECK(screen->channelColumn().collapsed());
    screen->toggleChannelFold();
    CHECK_FALSE(screen->channelColumn().collapsed());
    rig.pump();
    backlinedsp::testing::expectResponseCount(rig, static_cast<std::size_t>(total), 0);
    std::cout << "[08] real: plegar y desplegar a mano -> ordenes nuevas "
              << static_cast<int>(rig.outcomes.size()) - total << "\n";

    // 4. Con SHOW: navegar y ON/BYP siguen vivos; «+ Plugin» sólo explica.
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    before = rig.ordersOfPrefix("plugin.bypass");
    col.tapBypass(1);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels[1].slots[1].bypass; }));
    REQUIRE(rig.waitFor([&] { return rig.ordersOfPrefix("plugin.bypass") == before + 1; })); // WS-270
    CHECK(rig.ordersOfPrefix("plugin.bypass") == before + 1);
    const int sendTotal = static_cast<int>(rig.outcomes.size());
    col.addButton().onClick();
    rig.pump();
    CHECK_FALSE(rig.rack->pluginsVisible());
    backlinedsp::testing::expectResponseCount(rig, static_cast<std::size_t>(sendTotal), 0);
    std::cout << "[08] real: con SHOW ON/BYP vivo (+1 plugin.bypass) y «+ Plugin» sin orden ni biblioteca\n";

    CHECK(rig.ordersOfPrefix("editor.") == 0);
    CHECK(rig.ordersOfPrefix("scanner.") == 0);
    CHECK(rig.ordersOfPrefix("routing.") == 0);
    std::cout << "[08] real: editor.* = " << rig.ordersOfPrefix("editor.")
              << ", scanner.* = " << rig.ordersOfPrefix("scanner.")
              << ", routing.* = " << rig.ordersOfPrefix("routing.") << "\n";
}
