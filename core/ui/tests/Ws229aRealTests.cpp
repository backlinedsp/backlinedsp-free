// WS-229 (a): la biblioteca como lateral dentro de la pantalla de plugin sobre el motor REAL en proceso
// (ProtocolRackSource, carpeta de datos y puertos propios, sesion del fixture). Sin escaner ni .vst3 (la biblioteca
// real del motor, vacia), sin editores, sin ventanas reales, sin dispositivos de audio y sin entrada simulada. Nombres
// de caso solo ASCII. Lo que se cuenta sale por «[08]» para la evidencia.

#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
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

TEST_CASE_METHOD(
    JuceFixture,
    "ws229 real: from the screen of a plugin and of an empty channel the real library opens as a side drawer and adds",
    "[ws229][ws229a][ui][real]")
{
    Rig rig;
    const ChannelId bajo{2};
    const auto& st = rig.source.state();
    REQUIRE(st.channels[1].slots.size() == 2);
    const PluginId first = st.channels[1].slots[0].id;
    ChannelId empty;
    for (const auto& c : st.channels)
        if (!c.bus && c.active && c.slots.empty())
            empty = c.id;
    REQUIRE(empty.isValid());
    rig.pump();
    rig.rack->showMode(Mode::Rack);
    auto* col = rig.column(bajo);
    REQUIRE(col != nullptr);
    col->nameButton().onClick();
    rig.pump();
    REQUIRE(rig.rack->pluginScreenVisible());
    auto* screen = rig.rack->pluginScreen();
    CHECK(screen->plugin() == first);
    const int ordersBefore = static_cast<int>(rig.outcomes.size());

    // 1. «+ Plugin» de la columna de la cadena: la biblioteca REAL como lateral, la pantalla sigue ahi
    screen->chainColumn().addButton().onClick();
    rig.pump();
    REQUIRE(rig.rack->pluginsVisible());
    REQUIRE(rig.rack->librarySideOpen());
    CHECK(rig.rack->pluginScreenVisible());
    CHECK(rig.rack->pluginScreen() == screen);
    REQUIRE(rig.rack->pluginsView()->pickTarget().has_value());
    CHECK(rig.rack->pluginsView()->pickTarget()->channel == bajo);
    CHECK(rig.rack->pluginsView()->pickTarget()->gap == 1);
    std::cout << "[08] real: + Plugin en la pantalla de pl" << first.value << " -> lateral abierto para el canal "
              << bajo.value << " (hueco " << rig.rack->pluginsView()->pickTarget()->gap
              << "), pantalla abierta: " << (rig.rack->pluginScreenVisible() ? "si" : "no") << "\n";
    // 2. cancelar con la X: no se anade nada y la pantalla sigue en su plugin
    rig.rack->pluginsView()->onClose();
    rig.pump();
    CHECK_FALSE(rig.rack->librarySideOpen());
    REQUIRE(rig.rack->pluginScreenVisible());
    CHECK(rig.rack->pluginScreen()->plugin() == first);
    CHECK(rig.source.state().channels[1].slots.size() == 2);
    std::cout << "[08] real: cancelar -> sin plugins nuevos (canal 2 sigue con "
              << rig.source.state().channels[1].slots.size() << "), pantalla abierta en pl"
              << rig.rack->pluginScreen()->plugin().value << "\n";

    // 3. abrir otra vez, elegir (el motor real anade al canal) y se abre la caratula del plugin nuevo
    rig.rack->pluginScreen()->chainColumn().addButton().onClick();
    rig.pump();
    REQUIRE(rig.rack->librarySideOpen());
    PluginRef ref;
    ref.format = PluginFormatId::Vst3;
    ref.uid = "ws229-added";
    ref.name = "Anadido";
    REQUIRE(rig.source.addPlugin(bajo, ref, 2) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels[1].slots.size() == 3; }));
    rig.rack->pluginsView()->onPicked();
    rig.pump();
    CHECK_FALSE(rig.rack->librarySideOpen());
    REQUIRE(rig.rack->pluginScreenVisible());
    CHECK(rig.rack->pluginScreen() == screen); // la misma pantalla, nunca se cerro
    CHECK(rig.rack->pluginScreen()->state().label == "Anadido");
    std::cout << "[08] real: elegir -> el canal 2 tiene " << rig.source.state().channels[1].slots.size()
              << " plugins y la pantalla muestra '" << rig.rack->pluginScreen()->state().label.c_str() << "'\n";

    // 4. canal vacio: «+ Anadir plugin» abre el lateral dentro de la pantalla vacia
    REQUIRE(rig.rack->pluginScreen()->switchToChannel(empty));
    rig.pump();
    REQUIRE(rig.rack->pluginScreen()->emptyMode());
    rig.rack->pluginScreen()->addFirstButton().onClick();
    rig.pump();
    REQUIRE(rig.rack->librarySideOpen());
    CHECK(rig.rack->pluginScreenVisible());
    CHECK(rig.rack->pluginScreen()->emptyMode());
    CHECK(rig.rack->pluginsView()->pickTarget()->channel == empty);
    std::cout << "[08] real: canal vacio " << empty.value << " -> lateral dentro de la pantalla vacia\n";
    // Volver con el lateral abierto lo cierra
    rig.rack->pluginScreen()->close();
    rig.pump();
    CHECK_FALSE(rig.rack->librarySideOpen());
    CHECK_FALSE(rig.rack->pluginsVisible());
    std::cout << "[08] real: Volver con el lateral abierto -> lateral cerrado y vuelta al Rack\n";

    CHECK(rig.ordersOfPrefix("editor.") == 0);
    CHECK(rig.ordersOfPrefix("scanner.") == 0);
    std::cout << "[08] real: ordenes nuevas del guion = " << static_cast<int>(rig.outcomes.size()) - ordersBefore
              << " (editor.* = " << rig.ordersOfPrefix("editor.") << ", scanner.* = " << rig.ordersOfPrefix("scanner.")
              << ")\n";
}
