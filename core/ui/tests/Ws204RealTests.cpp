// WS-204: la key se elige en el plugin que la recibe, sobre el motor REAL en proceso (ProtocolRackSource, carpeta de
// datos y puertos propios, sesión del fixture con «Comp bajo» en el canal 2 y el canal 3 llamado «Bombo»). Recorre el
// caso c de WS-184: CADENA, ›, celda «KEY» de «Comp bajo», «3 Bombo» (cuatro toques), cuenta las órdenes que salen al
// motor
// (`send.add` / `send.remove`, ninguna de routing), cambia de origen, quita la key y comprueba SHOW. Sin escáner (los
// plugins de la sesión no se cargan), sin ventanas reales, sin dispositivos de audio y sin entrada simulada. Nombres de
// caso sólo ASCII (ctest/Windows). Lo que se cuenta sale por «[08]» para la evidencia.

#include "OutcomeSupport.h"
#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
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

/// Fixture de ADR-0004 (ch1 «Voz principal» con pl1 y pl2, ch2, ch3, ch4, bus ch5): el canal 2 pasa a llamarse «Bajo» y
/// lleva «Comp bajo» (pl3); el canal 3 pasa a llamarse «Bombo». Nada más cambia.
SessionModel liveSession()
{
    auto session = routingSession();
    REQUIRE(session.channels.size() >= 5);
    session.channels[1].name = "Bajo";
    session.channels[2].name = "Bombo";
    PluginModel comp;
    comp.id = PluginId{3};
    comp.label = "Comp bajo";
    comp.ref.format = PluginFormatId::Vst3;
    comp.ref.uid = "ws204-comp-bajo";
    comp.ref.name = "Comp bajo";
    comp.sidechainChannels = 2; // WS-204: la celda sólo sale si se sabe que hay bus de key
    session.plugins.push_back(comp);
    session.channels[1].chain = {PluginId{3}};
    session.nextId.pl = std::max(session.nextId.pl, 4u);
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
        rack->setSize(1280, 760);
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

    int count(const std::string& type) const
    {
        return static_cast<int>(
            std::count_if(outcomes.begin(), outcomes.end(), [&](const CommandOutcome& o) { return o.type == type; }));
    }
    int routingOrders() const
    {
        return static_cast<int>(std::count_if(outcomes.begin(), outcomes.end(), [](const CommandOutcome& o)
                                              { return o.type.rfind("routing.", 0) == 0; }));
    }
    /// Envíos de la sesión del motor cuyo destino es la key de `target`: canal que los manda y envío.
    std::vector<std::pair<std::uint32_t, SendLine>> keySends(PluginId target) const
    {
        std::vector<std::pair<std::uint32_t, SendLine>> out;
        for (const auto& c : source.state().channels)
            for (const auto& s : c.sends)
                if (s.toSidechain == target)
                    out.emplace_back(c.id.value, s);
        return out;
    }
    std::string cellText(ChainView& chain, PluginId plugin) const
    {
        auto* cell = chain.canvas().keyCellFor(makeNodeId(NodeSpace::Plugin, plugin.value));
        return cell != nullptr ? cell->displayText().toStdString() : std::string("<sin celda>");
    }

    TestEngine engine;
    ProtocolRackSource source;
    std::unique_ptr<RackView> rack;
    double clock = 0.0;
    std::vector<CommandOutcome> outcomes;
};
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws204 real: case c in four taps, the key is one send order and changing the source leaves one send",
                 "[ws204][ui][real]")
{
    Rig rig;
    const PluginId comp{3};
    REQUIRE(rig.source.state().channels.size() >= 5);
    REQUIRE(rig.source.state().channels[1].name == "Bajo");
    REQUIRE(rig.source.state().channels[2].name == "Bombo");
    std::cout << "[08] sesion: fixture de ADR-0004 (canales 1 «Voz principal», 2 «Bajo», 3 «Bombo», 4 «Bus FX» y 5 "
                 "«Bus reverb») con \"Comp bajo\" "
                 "(pl3) en el canal 2; ningun plugin cargado de verdad (sin escaner)\n";

    // Toque 1: CADENA (abre el primer canal).
    int taps = 1;
    rig.rack->showMode(Mode::Chain);
    auto* chain = rig.rack->chainView();
    REQUIRE(chain != nullptr);
    REQUIRE(rig.rack->chainVisible());
    CHECK(chain->channel() == ChannelId{1});
    // Toque 2: ›
    ++taps;
    chain->stepChannel(+1);
    REQUIRE(chain->channel() == ChannelId{2});
    REQUIRE(rig.waitFor([&] { return rig.cellText(*chain, comp) == "KEY"; }));
    std::cout << "[08] 1. CADENA y ›: canal 2 \"Bajo\", celda del Comp bajo = \"" << rig.cellText(*chain, comp)
              << "\"\n";

    const int adds = rig.count("send.add");
    const int removes = rig.count("send.remove");
    const int routing = rig.routingOrders();
    const int outcomesBefore = static_cast<int>(rig.outcomes.size());

    // Toque 3: la celda «KEY» de «Comp bajo».
    ++taps;
    auto* cell = chain->canvas().keyCellFor(makeNodeId(NodeSpace::Plugin, comp.value));
    REQUIRE(cell != nullptr);
    cell->onClick();
    REQUIRE(chain->overlayOpen());
    REQUIRE(chain->overlayEntries().size() == 5); // «—» y los otros 4 canales
    std::string listed;
    for (const auto& e : chain->overlayEntries())
        listed += (listed.empty() ? "" : " | ") + e.text;
    std::cout << "[08] 2. lista \"Key desde: Comp bajo\": " << listed << "\n";
    REQUIRE(chain->overlayEntries()[2].text == "3 Bombo");

    // Toque 4: «3 Bombo».
    ++taps;
    REQUIRE(chain->chooseEntry("key:3"));
    REQUIRE(rig.waitFor([&] { return rig.keySends(comp).size() == 1; }));
    REQUIRE(rig.waitFor([&] { return rig.cellText(*chain, comp) == "KEY \xE2\x86\x90 3 Bombo"; }));
    // WS-222: el motor emite el delta de estado ANTES que el `result` de la orden (docs/protocol.md §5), así que el
    // test puede ver el estado y la celda antes de que llegue la respuesta. Se espera a la respuesta (lo MISMO que se
    // cuenta abajo) antes de contarla.
    REQUIRE(rig.waitFor([&] { return rig.count("send.add") == adds + 1; }));
    CHECK(taps == 4);

    const auto sends = rig.keySends(comp);
    REQUIRE(sends.size() == 1);
    CHECK(sends.front().first == 3); // el envío es del Bombo
    CHECK(sends.front().second.pre);
    CHECK(sends.front().second.gainDb == 0.0f);
    CHECK_FALSE(sends.front().second.mute);
    CHECK(rig.count("send.add") == adds + 1);
    CHECK(rig.count("send.remove") == removes);
    CHECK(rig.routingOrders() == routing); // ninguna orden de routing
    // WS-316: la respuesta de SU orden, no la última de la lista (después puede llegar un aviso del motor).
    (void)backlinedsp::testing::expectAnswer(rig, "send.add", static_cast<std::size_t>(outcomesBefore));
    backlinedsp::testing::expectResponseCount(rig, static_cast<std::size_t>(outcomesBefore),
                                              1); // y ninguna otra orden de ningún tipo
    std::cout << "[08] 3. " << taps << " toques; ordenes nuevas al motor: " << (rig.outcomes.size() - outcomesBefore)
              << " (send.add); envio del canal " << sends.front().first << " pre=" << sends.front().second.pre
              << " nivel=" << sends.front().second.gainDb << " dB; celda = \"" << rig.cellText(*chain, comp) << "\"\n";

    // Cambiar de origen: «4 ...» (el otro canal con id 4 de la sesión): quita el anterior y añade uno nuevo, un solo
    // envío.
    const auto fourth = rig.source.state().channels[3];
    cell = chain->canvas().keyCellFor(makeNodeId(NodeSpace::Plugin, comp.value));
    REQUIRE(cell != nullptr);
    cell->onClick();
    REQUIRE(chain->overlayOpen());
    const int addsBefore = rig.count("send.add");
    const int removesBefore = rig.count("send.remove");
    REQUIRE(chain->chooseEntry("key:" + std::to_string(fourth.id.value)));
    REQUIRE(rig.waitFor(
        [&] { return rig.keySends(comp).size() == 1 && rig.keySends(comp).front().first == fourth.id.value; }));
    REQUIRE(rig.waitFor(
        [&] { return rig.count("send.add") == addsBefore + 1 && rig.count("send.remove") == removesBefore + 1; }));
    CHECK(rig.count("send.add") == addsBefore + 1);
    CHECK(rig.count("send.remove") == removesBefore + 1);
    CHECK(rig.routingOrders() == routing);
    std::cout << "[08] 4. cambio de origen a \"" << fourth.name
              << "\": +1 send.add y +1 send.remove; envios a la key: " << rig.keySends(comp).size() << "\n";

    // «—»: la quita con una orden.
    cell = chain->canvas().keyCellFor(makeNodeId(NodeSpace::Plugin, comp.value));
    REQUIRE(cell != nullptr);
    cell->onClick();
    REQUIRE(chain->overlayOpen());
    const int removesBeforeNone = rig.count("send.remove");
    REQUIRE(chain->chooseEntry(kKeyNoneId));
    REQUIRE(rig.waitFor([&] { return rig.keySends(comp).empty(); }));
    REQUIRE(rig.waitFor([&] { return rig.cellText(*chain, comp) == "KEY"; }));
    REQUIRE(rig.waitFor([&] { return rig.count("send.remove") == removesBeforeNone + 1; }));
    CHECK(rig.count("send.remove") == removesBeforeNone + 1);
    std::cout << "[08] 5. «—»: 1 send.remove, la celda vuelve a \"KEY\"\n";
}

TEST_CASE_METHOD(JuceFixture, "ws204 real: with SHOW the list is dimmed and no order leaves for the engine",
                 "[ws204][ui][real][show]")
{
    Rig rig;
    const PluginId comp{3};
    rig.rack->showMode(Mode::Chain);
    auto* chain = rig.rack->chainView();
    REQUIRE(chain != nullptr);
    chain->setChannel(ChannelId{2});
    const int showSetBefore = rig.count("show.set");
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    // WS-222: la respuesta a `show.set` llega después del estado; si cayera dentro de la ventana de 150 ms de abajo
    // contaría como «orden que sale». Se espera a LA de `show.set` antes de tomar la cuenta de referencia.
    REQUIRE(rig.waitFor([&] { return rig.count("show.set") == showSetBefore + 1; }));
    chain->refresh();
    auto* cell = chain->canvas().keyCellFor(makeNodeId(NodeSpace::Plugin, comp.value));
    REQUIRE(cell != nullptr);
    cell->onClick();
    REQUIRE(chain->overlayOpen());
    REQUIRE(chain->overlayEntries().size() == 5);
    for (const auto& e : chain->overlayEntries())
        CHECK(e.dimmed);
    const int orders = static_cast<int>(rig.outcomes.size());
    REQUIRE(chain->chooseEntry("key:3"));
    (void)rig.waitFor([] { return false; }, 150ms);
    backlinedsp::testing::expectResponseCount(rig, static_cast<std::size_t>(orders), 0); // la orden ni siquiera sale
    CHECK(rig.keySends(comp).empty());
    // Y el motor, si se le pidiera, también contesta bloqueado.
    CHECK(rig.source.addSend(ChannelId{3}, SendTarget::toSidechain(comp), true, 0.0f, false) == CommandResult::Locked);
}
