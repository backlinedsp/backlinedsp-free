// WS-103: validación pura de la tecla de disparo de un snapshot (reservadas, repetidas, formato) y política del modo
// SHOW. Sin JUCE ni ventanas. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/rack/KeyMap.h"
#include "backlinedsp/ui/rack/ShowModePolicy.h"
#include "backlinedsp/ui/rack/SnapshotLogic.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
RackState stateWithKeys(const std::vector<std::string>& keys)
{
    RackState s;
    std::uint32_t id = 1;
    for (const auto& k : keys)
    {
        SnapshotView sv;
        sv.id = SnapshotId{id};
        sv.name = "Cancion " + std::to_string(id);
        sv.keyTrigger = k;
        s.snapshots.push_back(sv);
        ++id;
    }
    return s;
}

KeyChord chordOf(const char* text)
{
    const auto c = parseKeyChord(text);
    REQUIRE(c.has_value());
    return *c;
}
} // namespace

TEST_CASE("ws103 logic: function keys, letters and digits with modifiers are assignable", "[ws103][logic]")
{
    const auto state = stateWithKeys({"", "", ""});
    for (const char* text : {"F1", "F12", "shift+F5", "ctrl+1", "ctrl+alt+9", "A", "ctrl+shift+M", "7", "alt+F5", ","})
    {
        INFO(text);
        const auto verdict = assessSnapshotKey(state, SnapshotId{1}, chordOf(text));
        CHECK(verdict.verdict == KeyVerdict::Ok);
        CHECK(verdict.reason.empty());
        CHECK(parseKeyChord(verdict.text) == parseKeyChord(text)); // lo que se guarda vuelve a leerse igual
    }
}

TEST_CASE("ws103 logic: keys reserved by the app are rejected with a reason", "[ws103][logic]")
{
    const auto state = stateWithKeys({"", ""});
    // 1..6 (modos, WS-114 b), Ctrl+, (Ajustes), PageUp/PageDown y [ ] (anterior/siguiente), paleta, guardar, Esc,
    // pánico, deshacer, navegación.
    for (const char* text :
         {"1",    "2",     "3",         "4",      "5",      "6",          "ctrl+,", "PageUp",       "PageDown",
          "[",    "]",     "ctrl+K",    "ctrl+S", "Escape", "ctrl+Space", "ctrl+Z", "ctrl+shift+Z", "alt+F4",
          "Left", "Right", "Up",        "Down",   "Enter",  "Tab",        "Space",  "Backspace",    "Delete",
          "Home", "End",   "shift+Left"})
    {
        INFO(text);
        const auto verdict = assessSnapshotKey(state, SnapshotId{1}, chordOf(text));
        CHECK(verdict.verdict == KeyVerdict::Reserved);
        CHECK_FALSE(verdict.reason.empty());
        CHECK(verdict.reason.find("reservada") != std::string::npos);
    }
    // Con modificador, 1..6 sí se pueden usar (Ctrl+1 es un disparador habitual).
    CHECK(assessSnapshotKey(state, SnapshotId{1}, chordOf("ctrl+1")).verdict == KeyVerdict::Ok);
    CHECK(assessSnapshotKey(state, SnapshotId{1}, chordOf("shift+5")).verdict == KeyVerdict::Ok);
}

TEST_CASE("ws103 logic: a key used by another snapshot asks to reassign and names it", "[ws103][logic]")
{
    const auto state = stateWithKeys({"F5", "", "ctrl+2"});
    const auto verdict = assessSnapshotKey(state, SnapshotId{2}, chordOf("F5"));
    CHECK(verdict.verdict == KeyVerdict::InUse);
    CHECK(verdict.other == SnapshotId{1});
    CHECK(verdict.otherIndex == 0);
    CHECK(verdict.otherName == "Cancion 1");
    CHECK(keyInUseText(verdict) == "Ya la usa 1 · Cancion 1: ¿reasignar?");

    // Se compara la tecla interpretada, no el texto: "cmd+2" y "Ctrl+2" son la misma.
    const auto alias = assessSnapshotKey(state, SnapshotId{1}, chordOf("cmd+2"));
    CHECK(alias.verdict == KeyVerdict::InUse);
    CHECK(alias.otherIndex == 2);
}

TEST_CASE("ws103 logic: the own key is Same and a text the app cannot read never blocks a valid key", "[ws103][logic]")
{
    const auto state = stateWithKeys({"F5", "esto no es una tecla", ""});
    CHECK(assessSnapshotKey(state, SnapshotId{1}, chordOf("F5")).verdict == KeyVerdict::Same);
    CHECK(assessSnapshotKey(state, SnapshotId{3}, chordOf("F6")).verdict == KeyVerdict::Ok);
    // Una pulsación sin tecla (modificador suelto, tecla fuera del mapa) no se puede usar.
    const auto none = assessSnapshotKey(state, SnapshotId{3}, KeyChord{});
    CHECK(none.verdict == KeyVerdict::Unreadable);
    CHECK_FALSE(none.reason.empty());
    CHECK(none.text.empty());
}

TEST_CASE("ws103 logic: the key label for the button", "[ws103][logic]")
{
    CHECK(snapshotKeyText("") == "Sin tecla");
    CHECK(snapshotKeyText("F5") == "F5");
    CHECK(snapshotKeyText("ctrl+1") == "Ctrl+1");
    CHECK(snapshotKeyText("ctrl+1", true) == "Cmd+1");
    CHECK(snapshotKeyText("shift+F5") == "Shift+F5");
    CHECK(snapshotKeyText("???") == "???"); // ilegible: se muestra tal cual para poder quitarla
}

TEST_CASE("ws103 logic: the SHOW policy locks the key trigger but keeps colour and Program Change", "[ws103][show]")
{
    const ShowModePolicy show{true};
    const ShowModePolicy edit{false};
    CHECK_FALSE(show.isAllowed(RackCommand::SetSnapshotKeyTrigger));
    CHECK(edit.isAllowed(RackCommand::SetSnapshotKeyTrigger));
    CHECK(show.isAllowed(RackCommand::SetSnapshotColour));
    CHECK(show.isAllowed(RackCommand::SetSnapshotTrigger));
}

TEST_CASE("ws103 logic: every default binding the app owns is reserved for snapshots", "[ws103][logic]")
{
    // Si alguien añade una tecla por defecto sin reservarla, un snapshot podría esconderla: esta prueba lo detecta.
    // WS-256: el KeyMap en una variable (con el temporal, el bucle recorría un vector destruido y no comprobaba nada).
    const auto keys = KeyMap::defaults();
    REQUIRE_FALSE(keys.bindings().empty());
    for (const auto& binding : keys.bindings())
    {
        INFO(keyChordLabel(binding.chord));
        CHECK(isReservedForSnapshotKey(binding.chord));
    }
}
