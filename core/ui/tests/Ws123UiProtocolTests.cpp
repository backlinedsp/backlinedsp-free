// WS-123 (parte UI): los avisos del enlace que ProtocolRackSource da a la mitigación «soltar y recuperar» (LinkEvent)
// contra el motor real en el propio proceso: la orden se avisa ANTES de enviarse, su respuesta después y el latido
// llega como `pong` con su hora; `supportsEditorOwner` es true con la conexión local. Sin ventanas ni entrada simulada.
// ASCII en los nombres de los casos (ctest/Windows).

#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/ui/rack/OwnerCouplingLogic.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <random>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;

namespace
{
std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

struct Link
{
    Link()
        : engine(routingSession(),
                 [](EngineOptions& options)
                 {
                     options.firstPort = nextPort();
                     options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
                 })
    {
        source.setOutcomeListener([this](const CommandOutcome& outcome) { outcomes.push_back(outcome); });
        source.setLinkObserver([this](const LinkEvent& event) { events.push_back(event); });
        source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
        REQUIRE(waitFor([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }));
    }
    ~Link()
    {
        source.setLinkObserver({});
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

    int count(LinkEvent::Kind kind, const std::string& type = {}) const
    {
        return static_cast<int>(std::count_if(events.begin(), events.end(), [&](const LinkEvent& e)
                                              { return e.kind == kind && (type.empty() || e.type == type); }));
    }

    TestEngine engine;
    ProtocolRackSource source;
    double clock = 0.0;
    std::vector<CommandOutcome> outcomes;
    std::vector<LinkEvent> events;
};
} // namespace

TEST_CASE("ws123 ui protocol: la orden se avisa antes de enviarse y su respuesta despues", "[ws123][ui][protocol]")
{
    Link link;
    CHECK(link.source.supportsEditorOwner()); // conexion a 127.0.0.1: la local
    const auto before = link.events.size();

    REQUIRE(link.source.copyPlugin(PluginId{1}, ChannelId{2}, 0) == CommandResult::Ok);
    // El aviso salio dentro de la propia llamada, antes de que el motor pueda haber contestado nada
    std::vector<LinkEvent> sending(link.events.begin() + static_cast<std::ptrdiff_t>(before), link.events.end());
    sending.erase(std::remove_if(sending.begin(), sending.end(),
                                 [](const LinkEvent& e) { return e.kind != LinkEvent::Kind::CommandSending; }),
                  sending.end());
    REQUIRE(sending.size() == 1);
    CHECK(sending.front().type == "plugin.copy");
    CHECK(OwnerCoupling::releasesFor(sending.front().type));
    CHECK(sending.front().atMs > 0);
    CHECK(link.count(LinkEvent::Kind::CommandFinished, "plugin.copy") == 0);

    REQUIRE(link.waitFor([&] { return link.count(LinkEvent::Kind::CommandFinished, "plugin.copy") == 1; }));
    // La respuesta llega después del aviso de envío y una sola vez
    const auto sendIndex =
        std::find_if(link.events.begin(), link.events.end(), [](const LinkEvent& e)
                     { return e.kind == LinkEvent::Kind::CommandSending && e.type == "plugin.copy"; });
    const auto doneIndex =
        std::find_if(link.events.begin(), link.events.end(), [](const LinkEvent& e)
                     { return e.kind == LinkEvent::Kind::CommandFinished && e.type == "plugin.copy"; });
    REQUIRE(sendIndex != link.events.end());
    REQUIRE(doneIndex != link.events.end());
    CHECK(sendIndex < doneIndex);
    CHECK(doneIndex->atMs >= sendIndex->atMs);

    // Una orden que el motor rechaza en local (no llega a enviarse) no se avisa
    const auto sent = link.count(LinkEvent::Kind::CommandSending);
    CHECK(link.source.copyPlugin(PluginId{99}, ChannelId{2}, 0) == CommandResult::NotFound);
    CHECK(link.count(LinkEvent::Kind::CommandSending) == sent);
}

TEST_CASE("ws123 ui protocol: el latido llega como pong con su hora y sin busy", "[ws123][ui][protocol]")
{
    Link link;
    REQUIRE(link.waitFor([&] { return link.count(LinkEvent::Kind::Pong) >= 2; }, 8000ms));
    std::int64_t previous = 0;
    for (const auto& e : link.events)
    {
        if (e.kind != LinkEvent::Kind::Pong)
            continue;
        CHECK_FALSE(e.busy); // el motor de la prueba no declara operaciones largas
        CHECK(e.atMs > previous);
        previous = e.atMs;
    }
    // El ritmo es el del ping (333 ms): muy por debajo de lo que haría soltar por silencio con holgura de CI
    std::int64_t last = 0;
    for (const auto& e : link.events)
        if (e.kind == LinkEvent::Kind::Pong)
        {
            if (last != 0)
                CHECK(e.atMs - last < 2000);
            last = e.atMs;
        }
}

TEST_CASE("ws123 ui protocol: sin conexion la fuente no avisa ni admite duenos", "[ws123][ui][protocol]")
{
    ProtocolRackSource source;
    std::vector<LinkEvent> events;
    source.setLinkObserver([&](const LinkEvent& e) { events.push_back(e); });
    CHECK_FALSE(source.supportsEditorOwner());
    CHECK(source.copyPlugin(PluginId{1}, ChannelId{2}, 0) != CommandResult::Ok); // sin motor no se envia nada
    CHECK(events.empty());
    source.setLinkObserver({});
}
