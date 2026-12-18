// WS-210: el botón «Miniaturas» de la Cadena sobre el motor REAL en proceso (ProtocolRackSource, carpeta de datos y
// puertos propios, sesión del fixture con «Comp bajo» en el canal 2). Sin escáner (los plugins de la sesión no se
// cargan, así que el motor no tiene ninguna miniatura): el módulo alto enseña el dibujo de familia y no sale ninguna
// orden de miniatura. Sin ventanas reales, sin editores, sin dispositivos de audio y sin entrada simulada. Nombres de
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

/// Fixture de ADR-0004: el canal 2 pasa a llamarse «Bajo» y lleva «Comp bajo» (pl3); nada se carga de verdad.
SessionModel liveSession()
{
    auto session = routingSession();
    REQUIRE(session.channels.size() >= 5);
    session.channels[1].name = "Bajo";
    PluginModel comp;
    comp.id = PluginId{3};
    comp.label = "Comp bajo";
    comp.ref.format = PluginFormatId::Vst3;
    comp.ref.uid = "ws210-comp-bajo";
    comp.ref.name = "Comp bajo";
    comp.sidechainChannels = 2;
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

    TestEngine engine;
    ProtocolRackSource source;
    std::unique_ptr<RackView> rack;
    double clock = 0.0;
    std::vector<CommandOutcome> outcomes;
};
} // namespace

TEST_CASE_METHOD(
    JuceFixture,
    "ws210 real: with the real engine the tall module shows the family drawing and no thumbnail is asked for",
    "[ws210][ui][real]")
{
    Rig rig;
    const PluginId comp{3};
    rig.rack->showMode(Mode::Chain);
    auto* chain = rig.rack->chainView();
    REQUIRE(chain != nullptr);
    chain->setChannel(ChannelId{2});
    const auto node = makeNodeId(NodeSpace::Plugin, comp.value);
    REQUIRE(rig.waitFor([&] { return chain->state().findNode(node) != nullptr; }));
    CHECK_FALSE(chain->chainThumbnails());
    const int ordersBefore = static_cast<int>(rig.outcomes.size());
    const int heightOff = chain->canvas().contentHeight();
    std::cout
        << "[08] sesion: fixture de ADR-0004 con \"Comp bajo\" (pl3) en el canal 2 \"Bajo\"; ningun plugin cargado de "
           "verdad (sin escaner), asi que el motor no tiene ninguna miniatura\n";

    chain->thumbnailsButton().onClick(); // un toque en «Miniaturas»
    REQUIRE(chain->chainThumbnails());
    (void)rig.waitFor([] { return false; }, 300ms); // deja pasar el temporizador de la vista
    chain->syncThumbnails();
    const auto* box = chain->geometry().find(node);
    REQUIRE(box != nullptr);
    CHECK(box->tall);
    CHECK(chain->canvas().contentHeight() > heightOff);
    CHECK_FALSE(chain->canvas().paintsThumbnail(node));  // sin captura publicada: el dibujo de familia
    CHECK(rig.source.thumbnailPayload(comp) == nullptr); // y no se ha pedido nada que el motor no tenga
    backlinedsp::testing::expectResponseCount(rig, static_cast<std::size_t>(ordersBefore),
                                              0); // ni ninguna otra orden al motor
    const auto identity = nodeParts(*box, false).identity;
    REQUIRE_FALSE(identity.empty());
    const auto picture = chain->canvas().createComponentSnapshot(
        juce::Rectangle<int>(identity.x, identity.y, identity.w, identity.h), true, 1.0f);
    int drawn = 0;
    for (int y = 0; y < picture.getHeight(); ++y)
        for (int x = 0; x < picture.getWidth(); ++x)
            if (picture.getPixelAt(x, y) != picture.getPixelAt(1, 1))
                ++drawn;
    CHECK(drawn > 100); // la caja no está vacía: placa o dibujo con iniciales
    std::cout << "[08] 1. un toque en \"Miniaturas\": modulo alto " << box->rect.h << " px (lienzo " << heightOff
              << " -> " << chain->canvas().contentHeight()
              << " px); miniatura del motor: no; dibujo de familia pintado (" << drawn
              << " px distintos del fondo); payload pedido: "
              << (rig.source.thumbnailPayload(comp) == nullptr ? "ninguno" : "alguno")
              << "; ordenes nuevas al motor: " << rig.outcomes.size() - static_cast<std::size_t>(ordersBefore) << "\n";

    chain->thumbnailsButton().onClick(); // apagar
    CHECK_FALSE(chain->chainThumbnails());
    CHECK(chain->canvas().contentHeight() == heightOff);
    backlinedsp::testing::expectResponseCount(rig, static_cast<std::size_t>(ordersBefore), 0);
    std::cout << "[08] 2. apagado: lienzo " << chain->canvas().contentHeight() << " px, ordenes nuevas "
              << rig.outcomes.size() - static_cast<std::size_t>(ordersBefore) << "\n";
}
