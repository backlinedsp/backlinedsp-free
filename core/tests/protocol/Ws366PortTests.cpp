// Tests de WS-366: cada proceso de test reclama una ventana de puertos en exclusiva (`testPortWindowBase`), así que dos
// procesos en paralelo no comparten puertos. Nombres de TEST_CASE en ASCII.

#include "ProtocolTestSupport.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdio>
#include <set>
#include <thread>

using namespace backlinedsp::testing;

TEST_CASE("ws366 test ports stay inside this process window and do not repeat in a cycle", "[ws366][protocol]")
{
    const int base = testPortWindowBase();
    CHECK(base >= 31000);
    CHECK(base + 500 <= 49000);
    CHECK((base - 31000) % 500 == 0);
    CHECK(testPortWindowBase() == base); // estable durante el proceso

    std::set<int> seen;
    for (int i = 0; i < 50; ++i)
    {
        const int port = testPort();
        CHECK(port >= base);
        CHECK(port + 10 <= base + 500); // cabe el rango de 10 puertos
        CHECK((port - base) % 10 == 0);
        seen.insert(port);
    }
    CHECK(seen.size() == 50); // 50 rangos distintos antes de dar la vuelta
}

TEST_CASE("ws366 the window of this process is really locked against a second claim", "[ws366][protocol]")
{
    // Sin procesos hijos: si el bloqueo no se tomara (o se soltara), un segundo proceso recibiría la misma ventana y
    // este intento de volver a bloquearla tendría éxito.
    CHECK(testPortWindowIsExclusive());
}

// Oculto: lo usa la demostración (`[.][ws366hold]`) para lanzar muchos procesos a la vez y ver que cada uno tiene su
// ventana.
TEST_CASE("ws366 hold the window for a few seconds", "[.][ws366hold]")
{
    std::printf("WS366 base=%d\n", static_cast<int>(testPortWindowBase()));
    std::fflush(stdout);
    std::this_thread::sleep_for(std::chrono::seconds(4));
    CHECK(true);
}
