// Tests de control externo (WS-018): texto de MidiSource, interpretacion de bytes MIDI e ids de binding. Sin hardware.

#include "backlinedsp/control/ControlMap.h"
#include "backlinedsp/control/MidiMessage.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp;

TEST_CASE("MidiSource toString and parse round trip", "[control][midi]")
{
    const MidiSource samples[] = {{MidiSourceKind::ProgramChange, 1, 5, {}},
                                  {MidiSourceKind::ProgramChange, 16, 127, 129},
                                  {MidiSourceKind::Note, 10, 36, {}},
                                  {MidiSourceKind::ControlChange, 0, 7, {}},
                                  {MidiSourceKind::ProgramChange, 0, 0, 16383}};
    for (const auto& source : samples)
    {
        const auto text = toString(source);
        const auto parsed = parseMidiSource(text);
        INFO(text);
        REQUIRE(parsed.has_value());
        CHECK(*parsed == source);
    }
    CHECK(toString(samples[0]) == "pc:1:5");
    CHECK(toString(samples[1]) == "pc:16:127:b129");
    CHECK(toString(samples[3]) == "cc:*:7");
}

TEST_CASE("MidiSource parse rejects invalid text", "[control][midi]")
{
    for (const char* text : {"", "pc", "pc:1", "xx:1:5", "pc:0:5", "pc:17:5", "pc:1:128", "pc:1:-1", "pc:1:5:129",
                             "cc:1:5:b3", "pc:1:5:b16384", "pc:1:5:b", "pc:1:5:b1:2", "pc:1x:5", "pc: 1:5", "note:*:"})
    {
        INFO(text);
        CHECK_FALSE(parseMidiSource(text).has_value());
    }
}

TEST_CASE("binding ids use the bd prefix", "[control]")
{
    CHECK(bindingIdToString(3) == "bd3");
    CHECK(parseBindingId("bd12") == 12u);
    CHECK_FALSE(parseBindingId("bd0").has_value());
    CHECK_FALSE(parseBindingId("bd").has_value());
    CHECK_FALSE(parseBindingId("pl3").has_value());
    CHECK_FALSE(parseBindingId("bd3x").has_value());
}

TEST_CASE("parseMidiBytes interprets PC, Note On, Note Off and CC only", "[control][midi]")
{
    const std::uint8_t pc[] = {0xC2, 0x05};
    const auto pcMessage = parseMidiBytes(pc, sizeof(pc));
    REQUIRE(pcMessage.has_value());
    CHECK(pcMessage->kind == MidiKind::ProgramChange);
    CHECK(pcMessage->channel == 3);
    CHECK(pcMessage->number == 5);

    const std::uint8_t noteOn[] = {0x90, 36, 100};
    const auto note = parseMidiBytes(noteOn, sizeof(noteOn));
    REQUIRE(note.has_value());
    CHECK(note->kind == MidiKind::Note);
    CHECK(note->channel == 1);
    CHECK(note->value == 100);

    const std::uint8_t cc[] = {0xBF, 7, 64};
    const auto control = parseMidiBytes(cc, sizeof(cc));
    REQUIRE(control.has_value());
    CHECK(control->kind == MidiKind::ControlChange);
    CHECK(control->channel == 16);
    CHECK(control->number == 7);
    CHECK(control->value == 64);

    const std::uint8_t noteOnZero[] = {0x90, 36, 0};
    const std::uint8_t noteOff[] = {0x80, 36, 64};
    const std::uint8_t pitchBend[] = {0xE0, 0, 64};
    const std::uint8_t clock[] = {0xF8};
    const std::uint8_t truncatedCc[] = {0xB0, 7};
    // WS-050: Note Off y Note On con velocidad 0 llegan como NoteOff (sólo los usa el pánico momentáneo).
    const auto zero = parseMidiBytes(noteOnZero, sizeof(noteOnZero));
    REQUIRE(zero.has_value());
    CHECK(zero->kind == MidiKind::NoteOff);
    CHECK(zero->number == 36);
    const auto off = parseMidiBytes(noteOff, sizeof(noteOff));
    REQUIRE(off.has_value());
    CHECK(off->kind == MidiKind::NoteOff);
    CHECK(off->value == 64);
    CHECK_FALSE(parseMidiBytes(pitchBend, sizeof(pitchBend)).has_value());
    CHECK_FALSE(parseMidiBytes(clock, sizeof(clock)).has_value());
    CHECK_FALSE(parseMidiBytes(truncatedCc, sizeof(truncatedCc)).has_value());
    CHECK_FALSE(parseMidiBytes(nullptr, 0).has_value());
}
