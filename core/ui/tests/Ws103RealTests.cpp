// WS-103: la tecla de disparo editada desde la pantalla de Snapshots llega al estado del motor real (audio simulado,
// en proceso) y el recall por tecla de AppShell funciona con la tecla nueva. Las pulsaciones se construyen en código y
// pasan por los manejadores de la vista y de la shell; nunca se envía entrada al sistema, no hay ventanas ni
// dispositivos. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/KeyBridge.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <random>
#include <thread>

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

SessionModel sessionWithThreeSnapshots()
{
    auto session = routingSession();
    REQUIRE_FALSE(session.snapshots.empty());
    session.snapshots[0].keyTrigger = "F1";
    for (std::uint32_t id = 2; id <= 3; ++id)
    {
        auto extra = session.snapshots[0];
        extra.id = SnapshotId{id};
        extra.name = id == 2 ? "Dos" : "Tres";
        extra.keyTrigger.clear();
        extra.trigger.reset();
        session.snapshots.push_back(extra);
    }
    session.nextId.sn = 4;
    return session;
}

struct Rig
{
    Rig()
        : engine(sessionWithThreeSnapshots(),
                 [&](EngineOptions& o)
                 {
                     o.firstPort = nextPort();
                     o.lastPort = static_cast<std::uint16_t>(o.firstPort + 4);
                     o.limits = EditionLimits::unlimited();
                 })
    {
    }

    template <typename Pred> bool waitFor(Pred done, std::chrono::milliseconds timeout = 10000ms)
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

    const std::string& keyOf(std::size_t index) const
    {
        return source.state().snapshots.at(index).keyTrigger;
    }

    TestEngine engine;
    ProtocolRackSource source;
    double clock = 0.0;
};

AppShellOptions options()
{
    AppShellOptions o;
    o.animate = false;
    o.autoRefresh = false;
    return o;
}

bool connected(Rig& rig)
{
    return rig.source.hasState() && rig.source.state().connection == ConnectionStatus::Connected;
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws103 real engine: a key set from the Snapshots screen reaches the state and recalls",
                 "[ws103][real]")
{
    Rig rig;
    AppShell shell(rig.source, options());
    shell.setSize(1280, 760);
    shell.setTextFocusProbe([] { return false; });
    shell.setInputsProvider([&] { return ShellInputs{rig.source.state().connection, rig.source.hasState(), {}}; });
    rig.source.connect("127.0.0.1", rig.engine.started.port, rig.engine.discovery->token);
    REQUIRE(rig.waitFor([&] { return connected(rig); }));
    shell.refresh(100);
    REQUIRE(rig.source.state().snapshots.size() == 3);

    // Snapshot 3 recibe F7 desde la captura de la pantalla de Snapshots.
    CHECK(shell.rack().runAction("snapshot:select:3").substr(0, 2) == "ok");
    CHECK(shell.rack().runAction("snapshot:keyopen") == "ok");
    CHECK(shell.rack().runAction("snapshot:key:F7") == "ok");
    REQUIRE(rig.waitFor([&] { return rig.keyOf(2) == "F7"; }));
    shell.refresh(200);

    // El recall por tecla de la shell ya usa la tecla nueva...
    REQUIRE(shell.keyPressed(juce::KeyPress(juce::KeyPress::F1Key)));
    REQUIRE(rig.waitFor([&] { return rig.source.state().activeSnapshotIndex == 0; }));
    CHECK(shell.keyPressed(juce::KeyPress(juce::KeyPress::F7Key)));
    CHECK(rig.waitFor([&] { return rig.source.state().activeSnapshotIndex == 2; }));
    CHECK(shell.keyMap().chordOf(rig.source.state().snapshots[2].id) == KeyChord{functionKey(7), false, false, false});

    // ...y una tecla reservada se rechaza sin mandar nada al motor.
    CHECK(shell.rack().runAction("snapshot:select:2").substr(0, 2) == "ok");
    CHECK(shell.rack().runAction("snapshot:keyopen") == "ok");
    CHECK(shell.rack().runAction("snapshot:key:ctrl+K") == "ok");
    rig.waitFor([&] { return false; }, 150ms);
    CHECK(rig.keyOf(1).empty());
    CHECK(shell.rack().runAction("snapshot:key:F8") == "ok");
    CHECK(rig.waitFor([&] { return rig.keyOf(1) == "F8"; }));
}

TEST_CASE_METHOD(JuceFixture, "ws103 real engine: reassigning a key frees the other snapshot and recalls the new one",
                 "[ws103][real]")
{
    Rig rig;
    AppShell shell(rig.source, options());
    shell.setSize(1280, 760);
    shell.setTextFocusProbe([] { return false; });
    shell.setInputsProvider([&] { return ShellInputs{rig.source.state().connection, rig.source.hasState(), {}}; });
    rig.source.connect("127.0.0.1", rig.engine.started.port, rig.engine.discovery->token);
    REQUIRE(rig.waitFor([&] { return connected(rig); }));
    shell.refresh(100);
    REQUIRE(rig.keyOf(0) == "F1");

    // Snapshot 3 pide F1, que ya es del 1: pide confirmación y, al aceptar, el 1 se queda sin tecla.
    CHECK(shell.rack().runAction("snapshot:select:3").substr(0, 2) == "ok");
    CHECK(shell.rack().runAction("snapshot:keyopen") == "ok");
    CHECK(shell.rack().runAction("snapshot:key:F1") == "ok");
    rig.waitFor([&] { return false; }, 150ms);
    CHECK(rig.keyOf(0) == "F1"); // sin confirmar no cambia nada
    CHECK(rig.keyOf(2).empty());
    CHECK(shell.rack().runAction("snapshot:keyyes") == "ok");
    REQUIRE(rig.waitFor([&] { return rig.keyOf(2) == "F1" && rig.keyOf(0).empty(); }));
    shell.refresh(200);

    CHECK(shell.keyPressed(juce::KeyPress(juce::KeyPress::F1Key)));
    CHECK(rig.waitFor([&] { return rig.source.state().activeSnapshotIndex == 2; }));
    CHECK(shell.keyMap().conflicts().empty());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws103 real engine: SHOW blocks the key edit before it reaches the engine and colour works",
                 "[ws103][real][show]")
{
    Rig rig;
    rig.source.connect("127.0.0.1", rig.engine.started.port, rig.engine.discovery->token);
    REQUIRE(rig.waitFor([&] { return connected(rig); }));
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));

    CHECK(rig.source.setSnapshotKeyTrigger(rig.source.state().snapshots[1].id, "F9") == CommandResult::Locked);
    CHECK(rig.source.state().snapshots[1].keyTrigger.empty());

    // El color sigue siendo operativo en SHOW, y 0 lo quita.
    const auto id = rig.source.state().snapshots[1].id;
    const auto colour =
        rig.source.state().snapshots[1].colourArgb == kSnapshotColours[2] ? kSnapshotColours[3] : kSnapshotColours[2];
    REQUIRE(rig.source.setSnapshotColour(id, colour) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().snapshots[1].colourArgb == colour; }));
    REQUIRE(rig.source.setSnapshotColour(id, 0) == CommandResult::Ok);
    CHECK(rig.waitFor([&] { return rig.source.state().snapshots[1].colourArgb == 0; }));

    REQUIRE(rig.source.setShowMode(false) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return !rig.source.state().showMode; }));
    CHECK(rig.source.setSnapshotKeyTrigger(id, "F9") == CommandResult::Ok);
    CHECK(rig.waitFor([&] { return rig.keyOf(1) == "F9"; }));
}
