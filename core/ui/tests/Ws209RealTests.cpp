// WS-209 (a): el boton de acceso rapido a la pantalla de plugin sobre el motor REAL en proceso (ProtocolRackSource,
// carpeta de datos y puertos propios, sesion del fixture con «Comp bajo» en el canal 2). Los plugins de la sesion no se
// cargan (sin escaner, ningun .vst3), asi que no hay editores: la pantalla se abre con la apertura automatica
// desactivada y no sale ninguna orden `editor.*` ni `scanner.*`. Sin ventanas reales, sin dispositivos de audio y sin
// entrada simulada. Nombres de caso solo ASCII (ctest/Windows). Lo que se cuenta sale por «[08]» para la evidencia.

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
    "ws209a real: with the real engine the button opens the last touched plugin and an empty channel opens the empty "
    "screen from which a plugin is added",
    "[ws209][ws209a][ui][real]")
{
    Rig rig;
    const ChannelId bajo{2};
    const auto& st = rig.source.state();
    REQUIRE(st.channels[1].slots.size() == 2);
    const PluginId first = st.channels[1].slots[0].id;
    const PluginId second = st.channels[1].slots[1].id;
    ChannelId empty;
    for (const auto& c : st.channels)
        if (!c.bus && c.active && c.slots.empty())
            empty = c.id;
    REQUIRE(empty.isValid());
    rig.pump();
    rig.rack->showMode(Mode::Rack);
    auto* col = rig.column(bajo);
    REQUIRE(col != nullptr);
    REQUIRE(col->nameButton().isVisible());

    const int ordersBefore = static_cast<int>(rig.outcomes.size());
    std::cout << "[08] real: canal 2 con " << first.value << " y " << second.value << "; canal vacio " << empty.value
              << "\n";

    // 1. Sin tocar nada: el primero.
    col->nameButton().onClick();
    rig.pump();
    REQUIRE(rig.rack->pluginScreenVisible());
    CHECK(rig.rack->pluginScreen()->plugin() == first);
    std::cout << "[08] real: boton sin tocar nada -> abre pl" << rig.rack->pluginScreen()->plugin().value << "\n";

    // 2. En la pantalla, a ▶ (el segundo); Atras; el boton reabre el segundo.
    REQUIRE(rig.rack->pluginScreen()->goNext());
    CHECK(rig.rack->pluginScreen()->plugin() == second);
    CHECK(rig.rack->closeLayer());
    CHECK_FALSE(rig.rack->pluginScreenVisible());
    col->nameButton().onClick();
    rig.pump();
    REQUIRE(rig.rack->pluginScreenVisible());
    CHECK(rig.rack->pluginScreen()->plugin() == second);
    std::cout << "[08] real: tras tocar pl" << second.value << " el boton abre pl"
              << rig.rack->pluginScreen()->plugin().value << "\n";
    CHECK(rig.rack->closeLayer());

    // 3. WS-226: canal vacio: su pantalla en estado vacio; "+ Anadir plugin" abre la biblioteca real para ese canal y
    // cancelar vuelve al estado vacio.
    auto* emptyCol = rig.column(empty);
    REQUIRE(emptyCol != nullptr);
    REQUIRE(emptyCol->nameButton().isVisible());
    emptyCol->nameButton().onClick();
    rig.pump();
    REQUIRE(rig.rack->pluginScreenVisible());
    REQUIRE(rig.rack->pluginScreen()->emptyMode());
    CHECK(rig.rack->pluginScreen()->emptyChannel() == empty);
    CHECK_FALSE(rig.rack->pluginsVisible());
    rig.rack->pluginScreen()->addFirstButton().onClick();
    rig.pump();
    REQUIRE(rig.rack->pluginsVisible());
    REQUIRE(rig.rack->pluginsView()->pickTarget().has_value());
    CHECK(rig.rack->pluginsView()->pickTarget()->channel == empty);
    std::cout << "[08] real: canal vacio -> pantalla vacia y biblioteca abierta para el canal " << empty.value << "\n";
    rig.rack->pluginsView()->onClose();
    REQUIRE(rig.rack->pluginScreenVisible());
    CHECK(rig.rack->pluginScreen()->emptyMode());

    // 4. WS-226: anadir un plugin desde el estado vacio (el motor real lo anade al canal) abre su pantalla ahi mismo.
    rig.rack->pluginScreen()->addFirstButton().onClick();
    rig.pump();
    REQUIRE(rig.rack->pluginsVisible());
    PluginRef ref;
    ref.format = PluginFormatId::Vst3;
    ref.uid = "ws226-added";
    ref.name = "Anadido";
    REQUIRE(rig.source.addPlugin(empty, ref, 0) == CommandResult::Ok);
    const auto slotsOf = [&]
    {
        for (const auto& c : rig.source.state().channels)
            if (c.id == empty)
                return c.slots.size();
        return std::size_t{0};
    };
    REQUIRE(rig.waitFor([&] { return slotsOf() == 1; }));
    rig.rack->pluginsView()->onPicked();
    rig.pump();
    REQUIRE(rig.rack->pluginScreenVisible());
    CHECK_FALSE(rig.rack->pluginScreen()->emptyMode());
    CHECK(rig.rack->pluginScreen()->state().channel == empty);
    std::cout << "[08] real: plugin anadido desde el estado vacio -> pantalla de pl"
              << rig.rack->pluginScreen()->plugin().value << " en el canal " << empty.value << "\n";

    // Ninguna ventana ni escaner: ninguna orden editor.* ni scanner.* en todo el guion.
    CHECK(rig.ordersOfPrefix("editor.") == 0);
    CHECK(rig.ordersOfPrefix("scanner.") == 0);
    std::cout << "[08] real: ordenes nuevas del guion = " << static_cast<int>(rig.outcomes.size()) - ordersBefore
              << " (editor.* = " << rig.ordersOfPrefix("editor.") << ", scanner.* = " << rig.ordersOfPrefix("scanner.")
              << ")\n";
}

TEST_CASE_METHOD(JuceFixture, "ws209a real: with SHOW on the real engine the button still opens the screen",
                 "[ws209][ws209a][ui][real][show]")
{
    Rig rig;
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    rig.rack->showMode(Mode::Rack);
    auto* col = rig.column(ChannelId{2});
    REQUIRE(col != nullptr);
    col->nameButton().onClick();
    rig.pump();
    REQUIRE(rig.rack->pluginScreenVisible());
    CHECK(rig.rack->pluginScreen()->plugin() == rig.source.state().channels[1].slots[0].id);
    CHECK(rig.ordersOfPrefix("editor.") == 0);
    std::cout << "[08] real: con SHOW el boton abre la pantalla de pl" << rig.rack->pluginScreen()->plugin().value
              << "\n";
}
