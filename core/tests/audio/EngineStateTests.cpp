// WS-010: máquina de estados del motor de audio (Closed/Starting/Running/DeviceLost/Error).

#include "audio/EngineStateMachine.h"

#include <catch2/catch_test_macros.hpp>

#include <array>

using namespace backlinedsp;
using namespace backlinedsp::audio_detail;

namespace
{
constexpr std::array kStates{EngineState::Closed, EngineState::Starting, EngineState::Running, EngineState::DeviceLost,
                             EngineState::Error};
} // namespace

TEST_CASE("audio: tabla completa de transiciones del motor", "[audio][state]")
{
    // Filas: desde; columnas: hacia (Closed, Starting, Running, DeviceLost, Error).
    constexpr bool expected[5][5] = {
        /* Closed     */ {false, true, false, false, false},
        /* Starting   */ {true, false, true, true, true},
        /* Running    */ {true, true, false, true, false},
        /* DeviceLost */ {true, true, false, false, false},
        /* Error      */ {true, true, false, false, false},
    };
    for (std::size_t from = 0; from < kStates.size(); ++from)
        for (std::size_t to = 0; to < kStates.size(); ++to)
        {
            CAPTURE(toString(kStates[from]), toString(kStates[to]));
            CHECK(EngineStateMachine::isAllowed(kStates[from], kStates[to]) == expected[from][to]);
        }
}

TEST_CASE("audio: recorridos tipicos del motor y transiciones rechazadas", "[audio][state]")
{
    EngineStateMachine machine;
    REQUIRE(machine.state() == EngineState::Closed);

    SECTION("open, perdida del driver, reintento y close")
    {
        CHECK(machine.transitionTo(EngineState::Starting));
        CHECK(machine.transitionTo(EngineState::Running));
        CHECK(machine.transitionTo(EngineState::DeviceLost));
        CHECK(machine.transitionTo(EngineState::Starting));   // reintento
        CHECK(machine.transitionTo(EngineState::DeviceLost)); // reintento fallido
        CHECK(machine.transitionTo(EngineState::Starting));
        CHECK(machine.transitionTo(EngineState::Running));
        CHECK(machine.transitionTo(EngineState::Closed));
        CHECK(machine.state() == EngineState::Closed);
    }

    SECTION("open fallido y nuevo open")
    {
        CHECK(machine.transitionTo(EngineState::Starting));
        CHECK(machine.transitionTo(EngineState::Error));
        CHECK_FALSE(machine.transitionTo(EngineState::Running)); // sin pasar por Starting
        CHECK(machine.state() == EngineState::Error);
        CHECK(machine.transitionTo(EngineState::Starting));
        CHECK(machine.transitionTo(EngineState::Running));
    }

    SECTION("transiciones invalidas no cambian el estado")
    {
        CHECK_FALSE(machine.transitionTo(EngineState::Running));
        CHECK_FALSE(machine.transitionTo(EngineState::Closed)); // auto-transición
        CHECK(machine.state() == EngineState::Closed);
    }

    CHECK(toString(EngineState::DeviceLost) == "device-lost");
    CHECK(toString(EngineState::Running) == "running");
}
