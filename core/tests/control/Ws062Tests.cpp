// Tests de WS-062: los comandos control.* bloqueados en modo SHOW y state.control.lastMessage (coalescido a una
// publicación por ventana de 100 ms). MIDI inyectado por la bandeja; sin dispositivos reales. ASCII en los nombres.

#include "../protocol/Ws025Support.h"
#include "audio/JuceRuntime.h"
#include "engine/ShowMode.h"

#include <catch2/catch_test_macros.hpp>

#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace std::chrono_literals;

namespace
{
std::vector<MidiDeviceInfo> twoDevices()
{
    return {{"dev-1", "Mi Controlador"}, {"dev-2", "Launchpad"}};
}

void useFakeDevices(EngineOptions& options)
{
    options.midiDeviceLister = twoDevices;
}

ControlAction muteAction()
{
    ControlAction action;
    action.kind = ControlActionKind::SetMute;
    action.channel = ChannelId{1};
    return action;
}

bool touchesLastMessage(const Delta& delta)
{
    for (const auto& op : delta.ops)
        if (op.path.rfind("/control/lastMessage", 0) == 0)
            return true;
    return false;
}

/// Cuenta durante `window` los deltas que tocan lastMessage.
int countLastMessageDeltas(TestEngine& e, std::chrono::milliseconds window)
{
    int count = 0;
    const auto deadline = std::chrono::steady_clock::now() + window;
    while (std::chrono::steady_clock::now() < deadline)
    {
        const auto message = e.client.receive(50ms);
        if (!message)
            continue;
        if (const auto* delta = std::get_if<Delta>(&*message); delta && touchesLastMessage(*delta))
            ++count;
    }
    return count;
}
} // namespace

TEST_CASE("ws062 show mode policy lists the locked and allowed control commands", "[ws062]")
{
    ControlAction recall;
    const auto source = *parseMidiSource("pc:1:5");
    CHECK(isLockedByShowMode(ControlSetDevice{"x"}));
    CHECK(isLockedByShowMode(ControlSetOsc{}));
    CHECK(isLockedByShowMode(ControlBindingAdd{source, recall, ""}));
    CHECK(isLockedByShowMode(ControlBindingUpdate{}));
    CHECK(isLockedByShowMode(ControlBindingRemove{1}));
    CHECK(isLockedByShowMode(ControlLearnStart{recall, ""}));
    CHECK_FALSE(isLockedByShowMode(ControlDevices{}));
    CHECK_FALSE(isLockedByShowMode(ControlLearnCancel{}));
}

TEST_CASE("ws062 show mode answers show.locked to control commands through the engine", "[ws062]")
{
    audio_detail::ScopedJuceRuntime runtime;
    TestEngine e(routingSession(), useFakeDevices);
    const auto source = *parseMidiSource("cc:1:20");
    REQUIRE(e.call(ControlBindingAdd{source, muteAction(), "Mute"}).ok); // fuera de SHOW todo igual que antes

    REQUIRE(e.call(ShowSet{true}).ok);
    CHECK(errorCodeOf(e.call(ControlSetDevice{"dev-1"})) == "show.locked");
    CHECK(errorCodeOf(e.call(ControlSetOsc{})) == "show.locked");
    CHECK(errorCodeOf(e.call(ControlBindingAdd{source, muteAction(), ""})) == "show.locked");
    ControlBindingUpdate update;
    update.bindingId = 1;
    update.label = "Otro";
    CHECK(errorCodeOf(e.call(update)) == "show.locked");
    CHECK(errorCodeOf(e.call(ControlBindingRemove{1})) == "show.locked");
    CHECK(errorCodeOf(e.call(ControlLearnStart{muteAction(), ""})) == "show.locked");

    auto state = e.state();
    CHECK(state.at("control").at("map").at("midiDevice") == "");
    CHECK(state.at("control").at("map").at("bindingOrder").size() == 1);
    CHECK(state.at("control").at("map").at("bindings").at("bd1").at("label") == "Mute");
    CHECK(state.at("control").at("learn").at("armed") == false);

    // Siguen permitidos: listar dispositivos y cancelar el learn.
    const auto devices = e.call(ControlDevices{});
    REQUIRE(devices.ok);
    CHECK(json::parse(devices.data).at("devices").size() == 2);
    CHECK(e.call(ControlLearnCancel{}).ok);

    // Al salir de SHOW vuelve a funcionar.
    REQUIRE(e.call(ShowSet{false}).ok);
    REQUIRE(e.call(ControlBindingRemove{1}).ok);
}

TEST_CASE("ws062 an armed learn is cancelled when SHOW starts", "[ws062]")
{
    TestEngine e(routingSession());
    REQUIRE(e.call(ControlLearnStart{muteAction(), "Mute"}).ok);
    CHECK(e.state().at("control").at("learn").at("armed") == true);

    std::vector<ServerMessage> seen;
    REQUIRE(e.call(ShowSet{true}, &seen).ok);
    CHECK(e.state().at("control").at("learn").at("armed") == false);
    bool sawDelta = false;
    for (const auto& message : seen)
        if (const auto* delta = std::get_if<Delta>(&message))
            sawDelta = sawDelta || findOp(*delta, "/control/learn/armed") != nullptr;
    if (!sawDelta) // el delta puede llegar justo despues del result
    {
        const auto message = e.client.receive(1s);
        const auto* delta = message ? std::get_if<Delta>(&*message) : nullptr;
        sawDelta = delta != nullptr && findOp(*delta, "/control/learn/armed") != nullptr;
    }
    CHECK(sawDelta);

    // Con el learn cancelado un CC no crea ningun binding.
    REQUIRE(e.inbox->push({MidiKind::ControlChange, 1, 20, 100}));
    std::this_thread::sleep_for(200ms);
    CHECK(e.state().at("control").at("map").at("bindingOrder").empty());
}

TEST_CASE("ws062 lastMessage is null at startup", "[ws062]")
{
    TestEngine e(routingSession());
    const auto state = e.state();
    REQUIRE(state.at("control").contains("lastMessage"));
    CHECK(state.at("control").at("lastMessage").is_null());
}

TEST_CASE("ws062 lastMessage reflects program change control change and note", "[ws062]")
{
    TestEngine e(routingSession());

    REQUIRE(e.inbox->push({MidiKind::ProgramChange, 2, 9, 0}));
    auto delta = e.waitForDelta("midi");
    REQUIRE(delta.has_value());
    REQUIRE(touchesLastMessage(*delta));
    auto last = e.state().at("control").at("lastMessage");
    CHECK(last.at("kind") == "programChange");
    CHECK(last.at("channel") == 2);
    CHECK(last.at("number") == 9);
    CHECK(last.at("value") == 0);
    CHECK(last.at("ageMs").get<int>() >= 0);

    std::this_thread::sleep_for(150ms); // fuera de la ventana anterior
    REQUIRE(e.inbox->push({MidiKind::ControlChange, 3, 7, 127}));
    REQUIRE(e.waitForDelta("midi").has_value());
    last = e.state().at("control").at("lastMessage");
    CHECK(last.at("kind") == "controlChange");
    CHECK(last.at("channel") == 3);
    CHECK(last.at("number") == 7);
    CHECK(last.at("value") == 127);

    std::this_thread::sleep_for(150ms);
    REQUIRE(e.inbox->push({MidiKind::Note, 1, 36, 100}));
    REQUIRE(e.waitForDelta("midi").has_value());
    last = e.state().at("control").at("lastMessage");
    CHECK(last.at("kind") == "note");
    CHECK(last.at("number") == 36);
    CHECK(last.at("value") == 100);
}

TEST_CASE("ws062 lastMessage coalesces a burst into at most two deltas", "[ws062]")
{
    TestEngine e(routingSession());
    for (int i = 0; i < 20; ++i)
    {
        REQUIRE(e.inbox->push({MidiKind::ControlChange, 1, 20, static_cast<std::uint8_t>(i)}));
        std::this_thread::sleep_for(2ms);
    }
    const auto deltas = countLastMessageDeltas(e, 600ms);
    CHECK(deltas >= 1);
    CHECK(deltas <= 2);
    // Gana el ultimo mensaje de la rafaga.
    CHECK(e.state().at("control").at("lastMessage").at("value") == 19);
}

TEST_CASE("ws062 lastMessage also shows messages consumed by the learn", "[ws062]")
{
    TestEngine e(routingSession());
    REQUIRE(e.call(ControlLearnStart{muteAction(), "Mute"}).ok);
    REQUIRE(e.inbox->push({MidiKind::ControlChange, 1, 21, 64}));
    REQUIRE(e.waitForDelta("midi").has_value());
    const auto state = e.state();
    CHECK(state.at("control").at("lastMessage").at("number") == 21);
    CHECK(state.at("control").at("map").at("bindingOrder").size() == 1);
}

TEST_CASE("ws062 unrelated changes do not republish lastMessage", "[ws062]")
{
    TestEngine e(routingSession());
    REQUIRE(e.inbox->push({MidiKind::Note, 1, 40, 90}));
    REQUIRE(e.waitForDelta("midi").has_value());
    std::this_thread::sleep_for(250ms);

    std::vector<ServerMessage> seen;
    REQUIRE(e.call(ChannelSet{ChannelId{1}, std::nullopt, true}, &seen).ok);
    for (const auto& message : seen)
        if (const auto* delta = std::get_if<Delta>(&message))
            CHECK_FALSE(touchesLastMessage(*delta));
}
