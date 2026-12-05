// WS-219 b2 (ADR-0018): lógica de las retenciones de «Escuchar entrada» (InputListenHolds), con el reloj inyectado: dos
// clientes sobre un canal, caducidad a los 2 000 ms, renovación cada 500 ms durante 10 s, parón de main con las
// renovaciones en cola, suelta de un cliente o de un canal. Sin audio ni red. ASCII en los nombres de TEST_CASE
// (ctest).

#include "backlinedsp/protocol/Protocol.h"
#include "engine/InputListenHolds.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <vector>

using namespace backlinedsp;

namespace
{
constexpr std::uint64_t kLease = kInputListenLeaseMs;
const ChannelId kCh1{1};
const ChannelId kCh2{2};
} // namespace

TEST_CASE("ws219b2 holds: a channel listens while any client holds it and each client releases only its own",
          "[ws219b2][holds]")
{
    InputListenHolds holds;
    CHECK_FALSE(holds.listening(kCh1));
    holds.hold(kCh1, 10, 0, kLease); // A
    holds.hold(kCh1, 11, 0, kLease); // B
    CHECK(holds.listening(kCh1));
    CHECK(holds.size() == 2);

    holds.release(kCh1, 10); // A suelta: B la sigue manteniendo
    CHECK(holds.listening(kCh1));
    holds.release(kCh1, 10); // soltar de nuevo, o soltar sin tenerla, no cambia nada
    holds.release(kCh1, 99);
    CHECK(holds.listening(kCh1));
    CHECK(holds.size() == 1);

    holds.release(kCh1, 11);
    CHECK_FALSE(holds.listening(kCh1));
    CHECK(holds.size() == 0);
}

TEST_CASE("ws219b2 holds: taking the same hold again renews it and does not add one", "[ws219b2][holds]")
{
    InputListenHolds holds;
    holds.hold(kCh1, 10, 0, kLease);
    holds.hold(kCh1, 10, 1500, kLease);
    CHECK(holds.size() == 1);
    CHECK(holds.expire(2000).empty()); // la primera caducaba aqui; la renovada llega a 3 500
    CHECK(holds.listening(kCh1));
    CHECK(holds.expire(3499).empty());
    CHECK(holds.expire(3500).size() == 1);
}

TEST_CASE("ws219b2 holds: an unrenewed hold expires at 2000 ms and says whether the channel stopped",
          "[ws219b2][holds][expiry]")
{
    InputListenHolds holds;
    holds.hold(kCh1, 10, 100, kLease);
    CHECK(holds.expire(2099).empty());
    CHECK(holds.listening(kCh1));
    const auto lost = holds.expire(2100);
    REQUIRE(lost.size() == 1);
    CHECK(lost[0].channel == kCh1);
    CHECK(lost[0].client == 10);
    CHECK(lost[0].channelStopped);
    CHECK_FALSE(holds.listening(kCh1));
    CHECK(holds.expire(99999).empty()); // ya no queda nada que caducar

    // Con otro cliente que la mantiene, el canal sigue escuchando: la caducidad de A no lo calla.
    holds.hold(kCh1, 10, 0, kLease);
    holds.hold(kCh1, 11, 1000, kLease);
    const auto partial = holds.expire(2000);
    REQUIRE(partial.size() == 1);
    CHECK(partial[0].client == 10);
    CHECK_FALSE(partial[0].channelStopped);
    CHECK(holds.listening(kCh1));
    const auto last = holds.expire(3000);
    REQUIRE(last.size() == 1);
    CHECK(last[0].channelStopped);
}

TEST_CASE("ws219b2 holds: two holds of the same channel that expire together both report the channel stopped",
          "[ws219b2][holds][expiry]")
{
    InputListenHolds holds;
    holds.hold(kCh1, 10, 0, kLease);
    holds.hold(kCh1, 11, 0, kLease);
    const auto lost = holds.expire(2000);
    REQUIRE(lost.size() == 2);
    CHECK(lost[0].channelStopped);
    CHECK(lost[1].channelStopped);
    CHECK(holds.size() == 0);
}

TEST_CASE("ws219b2 holds: renewing every 500 ms keeps it for 10 s and stopping lets it expire 2 s later",
          "[ws219b2][holds][expiry]")
{
    InputListenHolds holds;
    holds.hold(kCh1, 10, 0, kLease);
    std::uint64_t now = 0;
    for (; now <= 10000; now += kInputListenRenewMs)
    {
        holds.hold(kCh1, 10, now, kLease);
        CHECK(holds.expire(now).empty());
        CHECK(holds.expire(now + kInputListenRenewMs - 1).empty()); // entre dos renovaciones nunca vence
    }
    CHECK(holds.listening(kCh1));
    const std::uint64_t lastRenewal = now - kInputListenRenewMs;
    CHECK(holds.expire(lastRenewal + kLease - 1).empty());
    CHECK(holds.expire(lastRenewal + kLease).size() == 1);
}

TEST_CASE("ws219b2 holds: a main stall with the renewals queued does not drop the hold", "[ws219b2][holds][expiry]")
{
    // El motor despacha primero las ordenes de la vuelta y caduca despues (EngineImpl::pump): tras un parón de 2,5 s
    // las renovaciones en cola llegan antes que la caducidad, con la hora de ahora.
    InputListenHolds holds;
    holds.hold(kCh1, 10, 0, kLease);
    holds.hold(kCh1, 10, 500, kLease);
    const std::uint64_t afterStall = 3000;    // main no corrió entre 500 y 3 000
    holds.hold(kCh1, 10, afterStall, kLease); // renovación en cola, despachada primero
    CHECK(holds.expire(afterStall).empty());
    CHECK(holds.listening(kCh1));

    // Sin renovación en cola, el mismo parón sí la suelta (la interfaz estaba colgada).
    InputListenHolds hung;
    hung.hold(kCh1, 10, 0, kLease);
    CHECK(hung.expire(afterStall).size() == 1);
}

TEST_CASE("ws219b2 holds: dropping a client, a channel or everything", "[ws219b2][holds]")
{
    InputListenHolds holds;
    holds.hold(kCh1, 10, 0, kLease);
    holds.hold(kCh2, 10, 0, kLease);
    holds.hold(kCh2, 11, 0, kLease);

    holds.dropClient(10); // cae A: pierde las dos; B mantiene ch2
    CHECK_FALSE(holds.listening(kCh1));
    CHECK(holds.listening(kCh2));
    CHECK(holds.channels() == std::vector<ChannelId>{kCh2});

    holds.dropChannel(kCh2); // channel.remove
    CHECK(holds.size() == 0);

    holds.hold(kCh1, 10, 0, kLease);
    holds.hold(kCh2, 11, 0, kLease);
    CHECK(holds.channels() == std::vector<ChannelId>{kCh1, kCh2}); // ordenados, sin repetir
    holds.hold(kCh1, 12, 0, kLease);
    CHECK(holds.channels().size() == 2);
    holds.clear(); // session.new / session.load
    CHECK(holds.size() == 0);
    CHECK(holds.channels().empty());
}
