// WS-037 (b): `state.network` y `network.set` vistos desde la UI. La proyección se prueba sin red; ProtocolRackSource,
// contra el motor real en el propio proceso (puertos y carpeta de datos propios, sin ventanas ni dispositivos de
// audio). Abrir la LAN de verdad (0.0.0.0) sólo con WS_LAN_TESTS=1: puede avisar el cortafuegos del sistema. ASCII en
// los nombres de los casos (ctest/Windows).

#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "backlinedsp/ui/rack/StateProjection.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <random>
#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;
using json = nlohmann::json;

namespace
{
std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

json documentWith(const json& network)
{
    json doc = json::parse(R"({"engine": {"audio": {"state": "running"}, "showLocked": false}, "channelOrder": [],
                              "channels": {}, "plugins": {}, "snapshotOrder": [], "snapshots": {}, "scanner": {}})");
    if (!network.is_null())
        doc["network"] = network;
    return doc;
}

ProjectedState project(const json& doc)
{
    StateMirror mirror;
    REQUIRE(mirror.applyFull(StateFull{1, doc.dump()}));
    return mirror.project(kReferenceLimits);
}

bool lanTestsEnabled()
{
    const char* value = std::getenv("WS_LAN_TESTS");
    return value != nullptr && std::string(value) == "1";
}

struct Rig
{
    Rig()
        : engine(routingSession(),
                 [](EngineOptions& options)
                 {
                     options.firstPort = nextPort();
                     options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
                 })
    {
        source.setOutcomeListener([this](const CommandOutcome& outcome) { outcomes.push_back(outcome); });
        source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
        REQUIRE(waitFor([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }));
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

    const CommandOutcome* outcomeOf(const std::string& type) const
    {
        for (auto it = outcomes.rbegin(); it != outcomes.rend(); ++it)
            if (it->type == type)
                return &*it;
        return nullptr;
    }

    TestEngine engine;
    ProtocolRackSource source;
    std::vector<CommandOutcome> outcomes;
    double clock = 0.0;
};
} // namespace

TEST_CASE("ws037b projection: network comes from the document and a bad one degrades to a closed LAN",
          "[ws037b][projection]")
{
    auto p =
        project(documentWith(json::parse(R"({"lan": true, "port": 9470, "addresses": ["192.168.1.20", "10.0.0.5"]})")));
    CHECK(p.network.lan);
    CHECK(p.network.port == 9470);
    CHECK(p.network.addresses == std::vector<std::string>{"192.168.1.20", "10.0.0.5"});

    p = project(documentWith(nullptr)); // un motor sin `network` (anterior a WS-037)
    CHECK_FALSE(p.network.lan);
    CHECK(p.network.port == 0);
    CHECK(p.network.addresses.empty());

    p = project(
        documentWith(json::parse(R"({"lan": "si", "port": 99999, "addresses": ["1.2.3.4", 7, null, {"a": 1}]})")));
    CHECK_FALSE(p.network.lan);
    CHECK(p.network.port == 0); // fuera de rango
    CHECK(p.network.addresses == std::vector<std::string>{"1.2.3.4"});

    p = project(documentWith(json::parse(R"("raro")")));
    CHECK_FALSE(p.network.lan);
}

TEST_CASE("ws037b projection: a network delta changes the projected state and counts as relevant",
          "[ws037b][projection]")
{
    StateMirror mirror;
    REQUIRE(mirror.applyFull(
        StateFull{1, documentWith(json::parse(R"({"lan": false, "port": 9470, "addresses": []})")).dump()}));
    Delta delta;
    delta.revision = 2;
    delta.ops = {{DeltaOpKind::Replace, "/network/lan", "true"},
                 {DeltaOpKind::Replace, "/network/addresses", R"(["192.168.1.20"])"}};
    const auto outcome = mirror.applyDelta(delta);
    CHECK(outcome.kind == DeltaApplied::Kind::Applied);
    CHECK(outcome.relevant); // la fuente vuelve a proyectar y el panel ve la LAN abierta
    const auto p = mirror.project(kReferenceLimits);
    CHECK(p.network.lan);
    CHECK(p.network.addresses == std::vector<std::string>{"192.168.1.20"});
}

TEST_CASE("ws037b source: the real engine publishes its port and a closed LAN", "[ws037b][source]")
{
    Rig rig;
    const auto& network = rig.source.state().network;
    CHECK_FALSE(network.lan);
    CHECK(network.port == rig.engine.started.port);
    for (const auto& address : network.addresses)
    {
        INFO(address);
        CHECK(address.rfind("127.", 0) != 0);
        CHECK(address.rfind("169.254.", 0) != 0);
    }
}

TEST_CASE("ws037b source: setLan(false) is accepted and changes nothing, not even the link", "[ws037b][source]")
{
    Rig rig;
    const auto before = rig.source.state().network;
    CHECK(rig.source.setLan(false) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.outcomeOf("network.set") != nullptr; }));
    CHECK(rig.outcomeOf("network.set")->result == CommandResult::Ok);
    rig.waitFor([] { return false; }, 400ms);
    CHECK(rig.source.state().network == before);
    CHECK(rig.source.state().connection == ConnectionStatus::Connected);
}

TEST_CASE("ws037b source: setLan without a link is refused locally", "[ws037b][source]")
{
    ProtocolRackSource source; // nunca conectó
    CHECK(source.setLan(true) == CommandResult::Invalid);
}

TEST_CASE("ws037b source: setLan(true) opens the LAN, the source reconnects by itself and the state shows it",
          "[ws037b][source][lan]")
{
    if (!lanTestsEnabled())
        SKIP("abre el puerto en 0.0.0.0: sólo con WS_LAN_TESTS=1");
    Rig rig;
    CHECK(rig.source.setLan(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor(
        [&] { return rig.source.state().network.lan && rig.source.state().connection == ConnectionStatus::Connected; },
        20000ms));
    CHECK(rig.source.state().network.port == rig.engine.started.port);
    CHECK(rig.source.setLan(false) == CommandResult::Ok);
    REQUIRE(rig.waitFor(
        [&] { return !rig.source.state().network.lan && rig.source.state().connection == ConnectionStatus::Connected; },
        20000ms));
}
