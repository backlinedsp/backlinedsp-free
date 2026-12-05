// WS-010: canales audio -> main sin locks (ADR-0005 §4 y consecuencias: colas lock-free con tests de estrés).
// SpscQueue (eventos del callback) y ErrorMailbox (errores del driver).

#include "audio/ErrorMailbox.h"
#include "audio/SpscQueue.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

using namespace backlinedsp::audio_detail;

TEST_CASE("audio: SpscQueue respeta capacidad y orden FIFO", "[audio][queue]")
{
    SpscQueue<int> queue(5);
    REQUIRE(queue.capacity() == 8); // potencia de dos
    int value = 0;
    CHECK_FALSE(queue.tryPop(value));
    for (int i = 0; i < 8; ++i)
        CHECK(queue.tryPush(i));
    CHECK_FALSE(queue.tryPush(99)); // llena: se descarta
    CHECK(queue.sizeApprox() == 8);
    for (int i = 0; i < 8; ++i)
    {
        REQUIRE(queue.tryPop(value));
        CHECK(value == i);
    }
    CHECK_FALSE(queue.tryPop(value));
    // Vuelta completa del índice: sigue funcionando tras vaciarse.
    CHECK(queue.tryPush(42));
    REQUIRE(queue.tryPop(value));
    CHECK(value == 42);
}

TEST_CASE("audio: SpscQueue bajo estres con un productor y un consumidor", "[audio][queue][stress]")
{
    constexpr std::uint64_t kItems = 2'000'000;
    SpscQueue<std::uint64_t> queue(256);
    std::atomic<bool> orderOk{true};
    std::uint64_t received = 0;

    std::thread consumer(
        [&]
        {
            std::uint64_t expected = 0, value = 0;
            while (expected < kItems)
            {
                if (!queue.tryPop(value))
                {
                    std::this_thread::yield();
                    continue;
                }
                if (value != expected)
                    orderOk = false;
                ++expected;
            }
            received = expected;
        });

    std::uint64_t rejected = 0;
    for (std::uint64_t i = 0; i < kItems;)
    {
        if (queue.tryPush(i))
            ++i;
        else
            ++rejected; // llena: el productor reintenta (el audio, en cambio, descarta)
    }
    consumer.join();

    CHECK(orderOk.load());
    CHECK(received == kItems);
    INFO("pushes rechazados por cola llena: " << rejected);
    std::uint64_t leftover = 0;
    CHECK_FALSE(queue.tryPop(leftover));
}

TEST_CASE("audio: ErrorMailbox guarda un mensaje, descarta los siguientes y trunca", "[audio][queue]")
{
    ErrorMailbox mailbox;
    CHECK_FALSE(mailbox.take().has_value());

    mailbox.post("Couldn't start the output device!");
    mailbox.post("segundo error");
    CHECK(mailbox.posted() == 2);
    CHECK(mailbox.dropped() == 1);
    auto first = mailbox.take();
    REQUIRE(first.has_value());
    CHECK(*first == "Couldn't start the output device!");
    CHECK_FALSE(mailbox.take().has_value());

    const std::string longText(1000, 'x');
    mailbox.post(longText.c_str());
    auto truncated = mailbox.take();
    REQUIRE(truncated.has_value());
    CHECK(truncated->size() == ErrorMailbox::kMaxTextBytes);
    mailbox.post(nullptr);
    CHECK(mailbox.take() == std::string());
}

TEST_CASE("audio: ErrorMailbox con varios hilos del driver nunca entrega texto mezclado", "[audio][queue][stress]")
{
    ErrorMailbox mailbox;
    std::atomic<bool> stop{false};
    std::vector<std::thread> producers;
    for (char c : {'a', 'b', 'c', 'd'})
        producers.emplace_back(
            [&mailbox, &stop, c]
            {
                const std::string text(200, c);
                while (!stop.load(std::memory_order_relaxed))
                    mailbox.post(text.c_str());
            });

    // Hasta 2000 mensajes recogidos o 5 s (los hilos productores tardan en arrancar).
    int taken = 0;
    bool uniform = true;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (taken < 2000 && std::chrono::steady_clock::now() < deadline)
        if (auto message = mailbox.take())
        {
            ++taken;
            if (message->size() != 200 || message->find_first_not_of((*message)[0]) != std::string::npos)
                uniform = false;
        }
    stop = true;
    for (auto& t : producers)
        t.join();

    CHECK(uniform);
    CHECK(taken == 2000);
    CHECK(mailbox.posted() >= static_cast<std::uint64_t>(taken));
}
