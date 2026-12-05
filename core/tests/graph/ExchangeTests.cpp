// WS-011 (a): GraphExchange, adopción en dos bloques (ADR-0005 §5, ADR-0006 §5 y anexo A). Tests T16-T18 del anexo H
// más un test de estrés con dos hilos (ADR-0005, consecuencias) y adoptWhileStopped(). WS-011 (c): fundidos de K
// bloques con N < 64 (anexo I punto 5).

#include "backlinedsp/graph/GraphExchange.h"
#include "graph/AudioGraphImpl.h"
#include "graph/CompiledGraph.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>
#include <vector>

using namespace backlinedsp;

namespace
{
std::unique_ptr<CompiledGraph> makeGraph(int& destroyed)
{
    auto graph = std::make_unique<CompiledGraph>();
    graph->destroyCounter = &destroyed;
    return graph;
}
} // namespace

TEST_CASE("T16 exchange: adoption takes two blocks", "[graph][exchange][T16]")
{
    int destroyedG1 = 0; // un contador por grafo: collectRetired() debe destruir justo G1
    int destroyedG2 = 0;
    auto exchange = createGraphExchange();
    CHECK(exchange->acquire().live == nullptr);
    CHECK(exchange->liveGeneration() == 0);

    auto g1 = makeGraph(destroyedG1);
    CompiledGraph* p1 = g1.get();
    CHECK(exchange->publish(std::move(g1)) == 1);
    GraphFrame frame = exchange->acquire(); // arranque: se adopta en el acto
    CHECK(frame.live == p1);
    CHECK(frame.incoming == nullptr);
    CHECK(frame.firstBlock);
    CHECK(exchange->liveGeneration() == 1);
    frame = exchange->acquire();
    CHECK(frame.live == p1);
    CHECK_FALSE(frame.firstBlock);

    auto g2 = makeGraph(destroyedG2);
    CompiledGraph* p2 = g2.get();
    CHECK(exchange->publish(std::move(g2)) == 2);
    CHECK(p2->generation == 2);
    frame = exchange->acquire(); // bloque k: escenifica
    CHECK(frame.live == p1);
    CHECK(frame.incoming == p2);
    CHECK_FALSE(frame.firstBlock);
    CHECK(exchange->liveGeneration() == 1);
    frame = exchange->acquire(); // bloque k+1: adopta
    CHECK(frame.live == p2);
    CHECK(frame.incoming == nullptr);
    CHECK(frame.firstBlock);
    CHECK(exchange->liveGeneration() == 2);

    CHECK(destroyedG1 == 0); // el audio nunca libera
    CHECK(exchange->collectRetired() == 1);
    CHECK(destroyedG1 == 1); // collectRetired() devuelve (y destruye) G1
    CHECK(destroyedG2 == 0);
    CHECK(exchange->collectRetired() == 0);
    frame = exchange->acquire();
    CHECK(frame.live == p2);
    CHECK_FALSE(frame.firstBlock);
    exchange.reset();
    CHECK(destroyedG1 == 1);
    CHECK(destroyedG2 == 1);
}

TEST_CASE("T16 exchange: with fewer than 64 samples per block each fade takes ceil(64/N) blocks",
          "[graph][exchange][T16]")
{
    // ADR-0006 anexo I punto 5: con N = 32 (K = 2) el fundido de salida dura los bloques k y k+1, la adopción es en k+2
    // y el fundido de entrada dura k+2 y k+3. Ningún grafo publicado entre medias se escenifica antes de acabar.
    CHECK(graph_detail::transitionFadeBlocks(32) == 2);
    CHECK(graph_detail::transitionFadeBlocks(48) == 2);
    CHECK(graph_detail::transitionFadeBlocks(16) == 4);
    CHECK(graph_detail::transitionFadeBlocks(64) == 1);
    CHECK(graph_detail::transitionFadeBlocks(512) == 1);
    CHECK(graph_detail::transitionFadeBlocks(1) == 64);
    CHECK(graph_detail::transitionFadeBlocks(0) == 1);

    for (std::uint32_t k : {2u, 3u})
    {
        INFO("K = " << k);
        int destroyedG1 = 0;
        int destroyed = 0;
        auto exchange = createGraphExchange();
        exchange->setFadeBlocks(k);
        CHECK(exchange->fadeBlocks() == k);
        auto g1 = makeGraph(destroyedG1);
        CompiledGraph* p1 = g1.get();
        exchange->publish(std::move(g1));
        // Arranque: K bloques de fundido de entrada; un grafo publicado mientras tanto espera.
        auto g2 = makeGraph(destroyed);
        CompiledGraph* p2 = g2.get();
        for (std::uint32_t j = 0; j < k; ++j)
        {
            const GraphFrame frame = exchange->acquire();
            CHECK(frame.live == p1);
            CHECK(frame.incoming == nullptr);
            CHECK(frame.firstBlock == (j == 0));
            CHECK(frame.fadingIn);
            CHECK(frame.fadeBlock == j);
            CHECK(frame.fadeBlocks == k);
            if (j == 0)
                exchange->publish(std::move(g2)); // durante el fundido de entrada de G1
        }
        // K bloques de fundido de salida hacia G2: la generación viva sigue en 1.
        for (std::uint32_t j = 0; j < k; ++j)
        {
            const GraphFrame frame = exchange->acquire();
            CHECK(frame.live == p1);
            CHECK(frame.incoming == p2);
            CHECK_FALSE(frame.firstBlock);
            CHECK_FALSE(frame.fadingIn);
            CHECK(frame.fadeBlock == j);
            CHECK(exchange->liveGeneration() == 1);
        }
        // Adopción y K bloques de fundido de entrada de G2; G3 no se escenifica hasta después.
        exchange->publish(makeGraph(destroyed));
        for (std::uint32_t j = 0; j < k; ++j)
        {
            const GraphFrame frame = exchange->acquire();
            CHECK(frame.live == p2);
            CHECK(frame.incoming == nullptr);
            CHECK(frame.firstBlock == (j == 0));
            CHECK(frame.fadingIn);
            CHECK(frame.fadeBlock == j);
            CHECK(exchange->liveGeneration() == 2);
        }
        CHECK(destroyedG1 == 0);
        CHECK(exchange->collectRetired() == 1);
        CHECK(destroyedG1 == 1);
        const GraphFrame staging = exchange->acquire();
        CHECK(staging.live == p2);
        CHECK(staging.incoming != nullptr); // ahora sí: G3
        CHECK(staging.fadeBlock == 0);
        CHECK_FALSE(staging.fadingIn);
    }
}

TEST_CASE("T18 exchange: with K blocks a staged graph is always adopted after its fade", "[graph][exchange][T18]")
{
    // Invariante de T18 con fundidos de 3 bloques y vaciados irregulares de la cola: tras un frame con `incoming` y
    // fadeBlock j viene el j+1 del mismo escenificado o, tras el último, su adopción con firstBlock.
    constexpr std::uint32_t kK = 3;
    int destroyed = 0;
    auto exchange = createGraphExchange(1);
    exchange->setFadeBlocks(kK);
    GraphFrame previous;
    int adoptions = 0;
    for (int block = 0; block < 600; ++block)
    {
        if (block % 4 == 0)
            exchange->publish(makeGraph(destroyed));
        if (block % 11 == 0)
            exchange->collectRetired();
        const GraphFrame frame = exchange->acquire();
        if (previous.incoming != nullptr)
        {
            if (previous.fadeBlock + 1 < kK)
            {
                CHECK(frame.live == previous.live);
                CHECK(frame.incoming == previous.incoming);
                CHECK(frame.fadeBlock == previous.fadeBlock + 1);
            }
            else
            {
                CHECK(frame.live == previous.incoming);
                CHECK(frame.firstBlock);
                ++adoptions;
            }
        }
        if (frame.incoming != nullptr)
            CHECK_FALSE(frame.fadingIn); // nunca se escenifica durante un fundido de entrada
        previous = frame;
    }
    CHECK(adoptions > 20);
}

TEST_CASE("T17 exchange: superseded pending is destroyed by main", "[graph][exchange][T17]")
{
    int destroyed = 0;   // G1 y G3
    int destroyedG2 = 0; // contador propio: el que destruye main al sustituirlo
    auto exchange = createGraphExchange();
    auto g1 = makeGraph(destroyed);
    CompiledGraph* p1 = g1.get();
    exchange->publish(std::move(g1));
    REQUIRE(exchange->acquire().live == p1);

    auto g2 = makeGraph(destroyedG2);
    const CompiledGraph* p2 = g2.get();
    auto g3 = makeGraph(destroyed);
    CompiledGraph* p3 = g3.get();
    CHECK(exchange->publish(std::move(g2)) == 2);
    CHECK(destroyedG2 == 0);
    CHECK(exchange->publish(std::move(g3)) == 3);
    CHECK(destroyedG2 == 1); // main destruyó G2 al recuperarlo del slot, dentro de publish(G3)
    CHECK(destroyed == 0);

    std::vector<GraphFrame> frames;
    for (int block = 0; block < 4; ++block)
        frames.push_back(exchange->acquire());
    for (const GraphFrame& f : frames)
    {
        CHECK(f.live != p2);
        CHECK(f.incoming != p2);
    }
    CHECK(frames[0].live == p1);
    CHECK(frames[0].incoming == p3);
    CHECK(frames[1].live == p3);
    CHECK(frames[1].firstBlock);
    CHECK(exchange->liveGeneration() == 3);
    CHECK(exchange->collectRetired() == 1);
    CHECK(destroyed == 1); // G1, retirado por el audio
    CHECK(destroyedG2 == 1);
}

TEST_CASE("T18 exchange: full retire queue blocks staging", "[graph][exchange][T18]")
{
    int destroyed = 0;
    auto exchange = createGraphExchange(1);
    exchange->publish(makeGraph(destroyed));
    exchange->acquire();
    auto g2 = makeGraph(destroyed);
    CompiledGraph* p2 = g2.get();
    exchange->publish(std::move(g2));
    CHECK(exchange->acquire().incoming == p2);
    CHECK(exchange->acquire().live == p2); // G1 ocupa el único hueco de la cola

    auto g3 = makeGraph(destroyed);
    CompiledGraph* p3 = g3.get();
    exchange->publish(std::move(g3));
    for (int block = 0; block < 5; ++block)
    {
        const GraphFrame frame = exchange->acquire();
        CHECK(frame.live == p2);
        CHECK(frame.incoming == nullptr); // cola llena: no se escenifica
    }
    CHECK(exchange->liveGeneration() == 2);
    CHECK(exchange->collectRetired() == 1);
    GraphFrame frame = exchange->acquire();
    CHECK(frame.live == p2);
    CHECK(frame.incoming == p3);
    frame = exchange->acquire();
    CHECK(frame.live == p3);
    CHECK(frame.firstBlock);

    // Invariante con publicaciones y vaciados irregulares: un frame con `incoming` va seguido de su adopción.
    GraphFrame previous = frame;
    int adoptions = 0;
    for (int block = 0; block < 400; ++block)
    {
        if (block % 3 == 0)
            exchange->publish(makeGraph(destroyed));
        if (block % 7 == 0)
            exchange->collectRetired();
        frame = exchange->acquire();
        if (previous.incoming != nullptr)
        {
            CHECK(frame.live == previous.incoming);
            CHECK(frame.firstBlock);
            ++adoptions;
        }
        CHECK(frame.live != nullptr);
        previous = frame;
    }
    CHECK(adoptions > 20);
}

TEST_CASE("exchange: adoptWhileStopped adopts staged and pending with a first block", "[graph][exchange]")
{
    int destroyed = 0;
    auto exchange = createGraphExchange();
    auto g1 = makeGraph(destroyed);
    CompiledGraph* p1 = g1.get();
    exchange->publish(std::move(g1));
    exchange->adoptWhileStopped();
    CHECK(exchange->liveGeneration() == 1);
    GraphFrame frame = exchange->acquire();
    CHECK(frame.live == p1);
    CHECK(frame.firstBlock); // el primer bloque entra con fundido (ADR-0006 anexo B, prepareToRender)
    CHECK_FALSE(exchange->acquire().firstBlock);

    exchange->publish(makeGraph(destroyed));
    CHECK(exchange->acquire().incoming != nullptr); // G2 escenificado y el callback se para
    auto g3 = makeGraph(destroyed);
    CompiledGraph* p3 = g3.get();
    exchange->publish(std::move(g3));
    exchange->adoptWhileStopped();
    CHECK(destroyed == 2); // G1 y G2, desde main
    CHECK(exchange->liveGeneration() == 3);
    frame = exchange->acquire();
    CHECK(frame.live == p3);
    CHECK(frame.incoming == nullptr);
    CHECK(frame.firstBlock);
}

TEST_CASE("exchange: stress with main publishing and audio acquiring", "[graph][exchange][stress]")
{
    constexpr int kGraphs = 20000;
    int destroyed = 0;
    auto exchange = createGraphExchange(2);
    std::atomic<bool> stop{false};
    std::atomic<bool> ok{true};
    std::atomic<std::uint64_t> adopted{0};

    std::thread audio(
        [&]
        {
            GraphFrame previous;
            std::uint64_t lastGeneration = 0;
            while (!stop.load(std::memory_order_acquire))
            {
                const GraphFrame frame = exchange->acquire();
                if (previous.incoming != nullptr && (frame.live != previous.incoming || !frame.firstBlock))
                    ok = false;
                if (frame.live != nullptr)
                {
                    if (frame.live->generation < lastGeneration)
                        ok = false;
                    if (frame.firstBlock)
                        adopted.fetch_add(1, std::memory_order_relaxed);
                    lastGeneration = frame.live->generation;
                }
                if (frame.incoming != nullptr && frame.incoming->generation <= frame.live->generation)
                    ok = false;
                previous = frame;
            }
        });

    for (int i = 0; i < kGraphs; ++i)
    {
        exchange->publish(makeGraph(destroyed));
        if (i % 16 == 0)
        {
            exchange->collectRetired();
            std::this_thread::yield();
        }
    }
    // Deja que el audio adopte el último y vacía la cola.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (exchange->liveGeneration() != static_cast<std::uint64_t>(kGraphs) &&
           std::chrono::steady_clock::now() < deadline)
    {
        exchange->collectRetired();
        std::this_thread::yield();
    }
    stop.store(true, std::memory_order_release);
    audio.join();
    exchange->collectRetired();
    CHECK(ok.load());
    CHECK(exchange->liveGeneration() == static_cast<std::uint64_t>(kGraphs));
    CHECK(adopted.load() >= 1);
    exchange.reset();
    CHECK(destroyed == kGraphs); // cada grafo publicado se destruye una vez, siempre en main
}
