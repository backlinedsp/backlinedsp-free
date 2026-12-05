// Tests de la bandeja MIDI del hilo *midi* (WS-018): cola llena sin bloquear ni asignar, contador de descartes y orden.

#include "../plugins/AllocationCounter.h"
#include "backlinedsp/control/MidiInput.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <thread>

using namespace backlinedsp;

TEST_CASE("inbox: full queue drops, counts and never allocates", "[control][midi][queue]")
{
    MidiInbox inbox(8);
    REQUIRE(inbox.capacity() == 8);

    std::uint64_t pushed = 0;
    std::uint64_t allocations = 0;
    const auto start = std::chrono::steady_clock::now();
    {
        test::ScopedAllocationCounter counter;
        for (int i = 0; i < 100; ++i)
            if (inbox.push({MidiKind::ControlChange, 1, 7, static_cast<std::uint8_t>(i & 127)}))
                ++pushed;
        allocations = counter.allocations();
    }
    const auto elapsed = std::chrono::steady_clock::now() - start;

    CHECK(pushed == 8);
    CHECK(inbox.dropped() == 92);
    CHECK(allocations == 0);
    CHECK(elapsed < std::chrono::milliseconds(500)); // push nunca espera

    // Lo que cupo se entrega en orden y la cola vuelve a aceptar mensajes.
    int expected = 0;
    const auto drained = inbox.drain([&](const MidiMessage& message) { CHECK(message.value == expected++); });
    CHECK(drained == 8);
    CHECK(inbox.push({MidiKind::ProgramChange, 1, 0, 0}));
    CHECK(inbox.dropped() == 92);
}

TEST_CASE("inbox: drain honours maxMessages", "[control][midi][queue]")
{
    MidiInbox inbox(16);
    for (int i = 0; i < 10; ++i)
        inbox.push({MidiKind::Note, 1, 36, 100});
    CHECK(inbox.drain([](const MidiMessage&) {}, 4) == 4);
    CHECK(inbox.drain([](const MidiMessage&) {}) == 6);
    CHECK(inbox.drain([](const MidiMessage&) {}) == 0);
}

TEST_CASE("inbox: a producer thread and the consumer keep order", "[control][midi][queue]")
{
    MidiInbox inbox(64);
    constexpr int total = 5000;
    std::thread producer(
        [&]
        {
            for (int i = 0; i < total; ++i)
                while (!inbox.push({MidiKind::ControlChange, 1, static_cast<std::uint8_t>(i & 127), 0}))
                    std::this_thread::yield();
        });
    int received = 0;
    bool ordered = true;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (received < total && std::chrono::steady_clock::now() < deadline)
        inbox.drain(
            [&](const MidiMessage& message)
            {
                ordered = ordered && message.number == (received & 127);
                ++received;
            });
    producer.join();
    CHECK(received == total);
    CHECK(ordered);
}
