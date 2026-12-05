// WS-059: mapa de teclas, intérprete de keyTrigger y lógica de la paleta de comandos. Todo puro (sin JUCE ni ventanas).
// Nombres de caso sólo ASCII (ctest en Windows).

#include "backlinedsp/ui/rack/KeyMap.h"
#include "backlinedsp/ui/rack/PaletteLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
KeyChord plain(Key k)
{
    return KeyChord{k, false, false, false};
}
KeyChord primary(Key k)
{
    return KeyChord{k, true, false, false};
}

KeyMap withKeys(std::vector<SnapshotKey> keys)
{
    auto map = KeyMap::defaults();
    map.setSnapshotKeys(keys);
    return map;
}

RackState sampleState()
{
    RackState s;
    for (std::uint32_t i = 1; i <= 3; ++i)
    {
        ChannelView c;
        c.id = ChannelId{i};
        c.name = i == 1 ? "Voz principal" : (i == 2 ? "Guitarra" : "Bajo");
        s.channels.push_back(c);
    }
    SnapshotView a, b;
    a.id = SnapshotId{1};
    a.name = "Canci\xC3\xB3n 1";
    b.id = SnapshotId{2};
    b.name = "Cierre";
    s.snapshots = {a, b};
    return s;
}

bool has(const std::vector<PaletteCommand>& list, PaletteAction action)
{
    return std::any_of(list.begin(), list.end(), [&](const PaletteCommand& c) { return c.action == action; });
}
} // namespace

// ---- Intérprete
// ---------------------------------------------------------------------------------------------------------

TEST_CASE("ws059 keys: parser reads function keys, modifiers and names", "[ws059][keys]")
{
    CHECK(parseKeyChord("F1") == plain(functionKey(1)));
    CHECK(parseKeyChord("f12") == plain(functionKey(12)));
    CHECK(parseKeyChord("ctrl+1") == primary(digitKey(1)));
    CHECK(parseKeyChord("Shift+F5") == KeyChord{functionKey(5), false, true, false});
    CHECK(parseKeyChord("  Ctrl + Alt + Shift + z ") == KeyChord{letterKey('Z'), true, true, true});
    CHECK(parseKeyChord("cmd+k") == primary(letterKey('K')));
    CHECK(parseKeyChord("meta+K") == primary(letterKey('K')));
    CHECK(parseKeyChord("PageUp") == plain(Key::PageUp));
    CHECK(parseKeyChord("[") == plain(Key::LeftBracket));
    CHECK(parseKeyChord("esc") == plain(Key::Escape));
}

TEST_CASE("ws059 keys: parser rejects what it does not understand", "[ws059][keys]")
{
    for (const char* bad : {"", "   ", "ctrl+", "+F1", "F13", "F0", "ctrl+ctrl+1", "a+b", "zz", "ctrl", "shift+alt",
                            "ctrl+cmd+1", "ctrl++F1"})
    {
        INFO(bad);
        CHECK_FALSE(parseKeyChord(bad).has_value());
    }
}

TEST_CASE("ws059 keys: canonical text round-trips and labels follow the platform", "[ws059][keys]")
{
    for (const char* text : {"F1", "ctrl+1", "ctrl+alt+shift+Z", "PageDown", "[", "shift+F5", "Escape"})
    {
        INFO(text);
        const auto chord = parseKeyChord(text);
        REQUIRE(chord.has_value());
        CHECK(formatKeyChord(*chord) == text);
        CHECK(parseKeyChord(formatKeyChord(*chord)) == chord);
    }
    CHECK(formatKeyChord(KeyChord{}).empty());
    CHECK(keyChordLabel(primary(letterKey('K'))) == "Ctrl+K");
    CHECK(keyChordLabel(primary(letterKey('K')), true) == "Cmd+K");
}

// ---- Teclas por defecto
// -------------------------------------------------------------------------------------------------

TEST_CASE("ws059 keys: default map", "[ws059][keys]")
{
    const auto map = KeyMap::defaults();
    const KeyContext ctx;
    CHECK(map.resolve(plain(Key::PageUp), ctx).action == KeyAction::SnapshotPrevious);
    CHECK(map.resolve(plain(Key::LeftBracket), ctx).action == KeyAction::SnapshotPrevious);
    CHECK(map.resolve(plain(Key::PageDown), ctx).action == KeyAction::SnapshotNext);
    CHECK(map.resolve(plain(Key::RightBracket), ctx).action == KeyAction::SnapshotNext);
    CHECK(map.resolve(primary(letterKey('K')), ctx).action == KeyAction::OpenPalette);
    CHECK(map.resolve(primary(letterKey('S')), ctx).action == KeyAction::SaveSession);
    CHECK(map.resolve(plain(Key::Escape), ctx).action == KeyAction::Escape);
    CHECK(map.resolve(plain(digitKey(1)), ctx).action == KeyAction::ShowRack);
    CHECK(map.resolve(plain(digitKey(2)), ctx).action == KeyAction::ShowChain);
    CHECK(map.resolve(plain(digitKey(3)), ctx).action == KeyAction::ShowCues);
    // WS-114 (b), ADR-0012 decision 4: 1 a 5 en el orden de la franja de modos (WS-227: se retiro Directo y la 6 ya no
    // hace nada)
    CHECK(map.resolve(plain(digitKey(4)), ctx).action == KeyAction::ShowChannels);
    CHECK(map.resolve(plain(digitKey(5)), ctx).action == KeyAction::ShowMapping);
    CHECK_FALSE(map.resolve(plain(digitKey(6)), ctx).consumed()); // WS-227: la 6 no esta asignada
    CHECK(map.resolve(primary(Key::Comma), ctx).action == KeyAction::OpenSettings);
    // lo que no esta en el mapa no es nuestro
    CHECK_FALSE(map.resolve(plain(digitKey(7)), ctx).consumed());
    CHECK_FALSE(map.resolve(plain(digitKey(0)), ctx).consumed());
    CHECK_FALSE(map.resolve(plain(Key::Comma), ctx).consumed()); // la coma sola no abre Ajustes
    CHECK_FALSE(map.resolve(plain(functionKey(1)), ctx).consumed());
    CHECK_FALSE(map.resolve(plain(letterKey('K')), ctx).consumed());
    CHECK_FALSE(map.resolve(KeyChord{}, ctx).consumed());
    CHECK(map.resolve(plain(Key::PageUp), ctx).run());
}

// ---- keyTrigger de la sesion
// --------------------------------------------------------------------------------------------

TEST_CASE("ws059 keys: snapshot keyTrigger from the session recalls that snapshot", "[ws059][keys]")
{
    const auto map = withKeys({{SnapshotId{1}, "Uno", "F1"},
                               {SnapshotId{2}, "Dos", "ctrl+1"},
                               {SnapshotId{3}, "Tres", "Shift+F5"},
                               {SnapshotId{4}, "Cuatro", ""}});
    const KeyContext ctx;
    auto r = map.resolve(plain(functionKey(1)), ctx);
    CHECK(r.action == KeyAction::RecallSnapshot);
    CHECK(r.snapshot == SnapshotId{1});
    CHECK(r.run());
    CHECK(map.resolve(primary(digitKey(1)), ctx).snapshot == SnapshotId{2});
    CHECK(map.resolve(KeyChord{functionKey(5), false, true, false}, ctx).snapshot == SnapshotId{3});
    CHECK_FALSE(map.resolve(plain(functionKey(5)), ctx).consumed()); // sin shift no es la de "Tres"
    CHECK(map.chordOf(SnapshotId{1}) == plain(functionKey(1)));
    CHECK_FALSE(map.chordOf(SnapshotId{4}).has_value());
    CHECK(map.conflicts().empty());
    CHECK(map.rejected().empty());
    CHECK(map.warningText().empty());
}

TEST_CASE("ws059 keys: two snapshots with the same key resolve by order and warn", "[ws059][keys]")
{
    const auto map =
        withKeys({{SnapshotId{1}, "Uno", "F2"}, {SnapshotId{2}, "Dos", "f2"}, {SnapshotId{3}, "Tres", "F3"}});
    CHECK(map.resolve(plain(functionKey(2)), {}).snapshot == SnapshotId{1});
    REQUIRE(map.conflicts().size() == 1);
    CHECK(map.conflicts()[0].winner == SnapshotId{1});
    CHECK(map.conflicts()[0].ignored == SnapshotId{2});
    CHECK(map.conflicts()[0].chord == plain(functionKey(2)));
    CHECK_FALSE(map.chordOf(SnapshotId{2}).has_value());
    const auto warning = map.warningText();
    CHECK(warning.find("F2") != std::string::npos);
    CHECK(warning.find("Uno") != std::string::npos);
    CHECK(warning.find("Dos") != std::string::npos);
}

TEST_CASE("ws059 keys: unreadable or reserved triggers are rejected with a reason", "[ws059][keys]")
{
    const auto map = withKeys({{SnapshotId{1}, "Uno", "banana"},
                               {SnapshotId{2}, "Dos", "ctrl+k"},
                               {SnapshotId{3}, "Tres", "Esc"},
                               {SnapshotId{4}, "Cuatro", "ctrl+s"},
                               {SnapshotId{5}, "Cinco", "F9"}});
    REQUIRE(map.rejected().size() == 4);
    CHECK_FALSE(map.rejected()[0].reserved);
    CHECK(map.rejected()[1].reserved);
    CHECK(map.rejected()[2].reserved);
    CHECK(map.rejected()[3].reserved);
    // las reservadas siguen siendo de la app
    CHECK(map.resolve(primary(letterKey('K')), {}).action == KeyAction::OpenPalette);
    CHECK(map.resolve(plain(Key::Escape), {}).action == KeyAction::Escape);
    CHECK(map.resolve(plain(functionKey(9)), {}).snapshot == SnapshotId{5});
    CHECK_FALSE(map.warningText().empty());
}

TEST_CASE("ws059 keys: a snapshot key wins over a non reserved default key", "[ws059][keys]")
{
    const auto map = withKeys({{SnapshotId{7}, "Siete", "1"}});
    const auto r = map.resolve(plain(digitKey(1)), {});
    CHECK(r.action == KeyAction::RecallSnapshot);
    CHECK(r.snapshot == SnapshotId{7});
    CHECK(map.resolve(plain(digitKey(2)), {}).action == KeyAction::ShowChain);
}

// ---- Contexto: SHOW, foco en texto, enlace
// -------------------------------------------------------------------------------

TEST_CASE("ws059 keys: SHOW keeps the mode keys (navigation is free) and recall, step, palette and save",
          "[ws059][keys][show][ws114]")
{
    const auto map = withKeys({{SnapshotId{1}, "Uno", "F1"}});
    KeyContext ctx;
    ctx.showMode = true;
    // WS-114 (b), ADR-0012 decision 5: con SHOW todos los modos son accesibles; lo bloqueado es el contenido.
    for (int n = 1; n <= 5; ++n)
    {
        const auto r = map.resolve(plain(digitKey(n)), ctx);
        INFO(n);
        CHECK(r.consumed());
        CHECK(r.blocked == KeyBlock::None);
        CHECK(r.run());
    }
    CHECK(map.resolve(primary(Key::Comma), ctx).run());
    CHECK(map.resolve(plain(functionKey(1)), ctx).run());
    CHECK(map.resolve(plain(Key::PageDown), ctx).run());
    CHECK(map.resolve(plain(Key::LeftBracket), ctx).run());
    CHECK(map.resolve(primary(letterKey('K')), ctx).run());
    CHECK(map.resolve(primary(letterKey('S')), ctx).run());
    ctx.showMode = false;
    CHECK(map.resolve(plain(digitKey(1)), ctx).run());
}

TEST_CASE("ws059 keys: a focused text field keeps the keys that type or edit", "[ws059][keys][focus]")
{
    const auto map =
        withKeys({{SnapshotId{1}, "Uno", "F1"}, {SnapshotId{2}, "Dos", "ctrl+2"}, {SnapshotId{3}, "Tres", "7"}});
    KeyContext ctx;
    ctx.textFocus = true;
    for (const auto k :
         {digitKey(1), digitKey(3), digitKey(7), Key::LeftBracket, Key::RightBracket, Key::PageUp, Key::PageDown})
        CHECK_FALSE(map.resolve(plain(k), ctx).consumed());
    // lo que no escribe sigue valiendo: teclas de funcion, Ctrl/Cmd+letra, Esc
    CHECK(map.resolve(plain(functionKey(1)), ctx).run());
    CHECK(map.resolve(primary(digitKey(2)), ctx).run());
    CHECK(map.resolve(primary(letterKey('K')), ctx).run());
    CHECK(map.resolve(plain(Key::Escape), ctx).action == KeyAction::Escape);
    CHECK(isTextEditingChord(plain(letterKey('A'))));
    CHECK(isTextEditingChord(plain(Key::Backspace)));
    CHECK_FALSE(isTextEditingChord(plain(functionKey(3))));
    CHECK_FALSE(isTextEditingChord(primary(letterKey('A'))));
}

TEST_CASE("ws059 keys: without a link the engine keys say so and local keys still work", "[ws059][keys][link]")
{
    const auto map = withKeys({{SnapshotId{1}, "Uno", "F1"}});
    KeyContext ctx;
    ctx.connected = false;
    CHECK(map.resolve(plain(functionKey(1)), ctx).blocked == KeyBlock::Disconnected);
    CHECK(map.resolve(plain(Key::PageUp), ctx).blocked == KeyBlock::Disconnected);
    CHECK(map.resolve(primary(letterKey('S')), ctx).blocked == KeyBlock::Disconnected);
    CHECK(map.resolve(plain(digitKey(3)), ctx).run());
    CHECK(map.resolve(primary(letterKey('K')), ctx).run());
    ctx.connected = true;
    ctx.hasSnapshots = false;
    CHECK(map.resolve(plain(Key::PageDown), ctx).blocked == KeyBlock::NoSnapshots);
    CHECK(map.resolve(plain(functionKey(1)), ctx).run()); // un disparador concreto no depende de la cuenta
}

// ---- Paleta: busqueda
// ---------------------------------------------------------------------------------------------------

TEST_CASE("ws059 palette: search folds case and accents", "[ws059][palette]")
{
    CHECK(foldSearchText("Canci\xC3\xB3n "
                         "\xC3\x91"
                         "and\xC3\xBA "
                         "\xC3\x9C") == "cancion nandu u");
    CHECK(foldSearchText("Stra\xC3\x9F"
                         "e") == "strasse");
    CHECK(foldSearchText("ABC def 12 I/O") == "abc def 12 i/o");
}

TEST_CASE("ws059 palette: filter needs every word and ranks prefixes first", "[ws059][palette]")
{
    const auto state = sampleState();
    const auto all = buildPaletteCommands(state, true, KeyMap::defaults());
    CHECK(filterPaletteCommands(all, "").size() == all.size());
    CHECK(filterPaletteCommands(all, "   ").size() == all.size());

    const auto accents = filterPaletteCommands(all, "cancion");
    REQUIRE(accents.size() == 1);
    CHECK(accents[0].action == PaletteAction::RecallSnapshot);
    CHECK(accents[0].snapshot == SnapshotId{1});

    const auto words = filterPaletteCommands(all, "recall cierre");
    REQUIRE(words.size() == 1);
    CHECK(words[0].snapshot == SnapshotId{2});

    CHECK(filterPaletteCommands(all, "zzzz").empty());

    const auto snap = filterPaletteCommands(all, "cue");
    REQUIRE(snap.size() >= 2);
    CHECK(snap[0].title.rfind("Cue", 0) == 0); // los que empiezan por la palabra van antes que "Recall cue ..."
    // WS-145: «snap» y «snapshot» siguen encontrando los comandos de cue (alias no visible); el título es el nuevo.
    for (const char* legacy : {"snap", "snapshot"})
    {
        const auto old = filterPaletteCommands(all, legacy);
        REQUIRE(old.size() >= 4);
        CHECK(old[0].title.rfind("Recall cue", 0) == 0);
        for (const auto& c : old)
            CHECK(c.title.find("napshot") == std::string::npos);
    }
    const auto channel = filterPaletteCommands(all, "ir a canal 2");
    REQUIRE(channel.size() == 1);
    CHECK(channel[0].channel == ChannelId{2});
}

// ---- Paleta: que comandos hay
// -------------------------------------------------------------------------------------------

TEST_CASE("ws059 palette: normal state lists views, engine commands, recalls and channels", "[ws059][palette]")
{
    const auto map = withKeys({{SnapshotId{2}, "Cierre", "F4"}});
    const auto list = buildPaletteCommands(sampleState(), true, map);
    for (const auto a : {PaletteAction::ShowRack, PaletteAction::ShowChain, PaletteAction::ShowCues,
                         PaletteAction::ShowPlugins, PaletteAction::ShowIo, PaletteAction::EnableShowMode,
                         PaletteAction::SaveSession, PaletteAction::SnapshotPrevious, PaletteAction::SnapshotNext})
        CHECK(has(list, a));
    CHECK(std::count_if(list.begin(), list.end(),
                        [](const auto& c) { return c.action == PaletteAction::RecallSnapshot; }) == 2);
    CHECK(std::count_if(list.begin(), list.end(),
                        [](const auto& c) { return c.action == PaletteAction::GoToChannel; }) == 3);

    const auto recall =
        std::find_if(list.begin(), list.end(), [](const auto& c) { return c.snapshot == SnapshotId{2}; });
    REQUIRE(recall != list.end());
    CHECK(recall->title == "Recall cue Cierre");
    CHECK(recall->hint == "F4");
    const auto save =
        std::find_if(list.begin(), list.end(), [](const auto& c) { return c.action == PaletteAction::SaveSession; });
    CHECK(save->hint == "Ctrl+S");
    const auto chain =
        std::find_if(list.begin(), list.end(), [](const auto& c) { return c.action == PaletteAction::ShowChain; });
    CHECK(chain->hint == "2");
    const auto macSave = buildPaletteCommands(sampleState(), true, map, true);
    CHECK(std::find_if(macSave.begin(), macSave.end(),
                       [](const auto& c) { return c.action == PaletteAction::SaveSession; })
              ->hint == "Cmd+S");
}

TEST_CASE("ws059 palette: SHOW hides what the policy locks and the view hints", "[ws059][palette][show]")
{
    auto state = sampleState();
    state.showMode = true;
    const auto list = buildPaletteCommands(state, true, KeyMap::defaults());
    CHECK(has(list, PaletteAction::ShowChain)); // WS-114 (b): la navegacion es libre con SHOW (Cadena en solo lectura)
    CHECK(has(list, PaletteAction::ShowIo));
    CHECK_FALSE(has(list, PaletteAction::ShowPlugins)); // el cajon de la biblioteca no se abre con SHOW
    CHECK_FALSE(has(list, PaletteAction::EnableShowMode));
    CHECK(has(list, PaletteAction::ShowRack));
    CHECK(has(list, PaletteAction::ShowCues));
    CHECK(has(list, PaletteAction::RecallSnapshot));
    CHECK(has(list, PaletteAction::SaveSession));
    CHECK(has(list, PaletteAction::GoToChannel));
    const auto rack =
        std::find_if(list.begin(), list.end(), [](const auto& c) { return c.action == PaletteAction::ShowRack; });
    CHECK(rack->hint == "1"); // WS-114 (b): las teclas de modo valen con SHOW
}

TEST_CASE("ws059 palette: without a link only local commands are listed", "[ws059][palette][link]")
{
    const auto list = buildPaletteCommands(sampleState(), false, KeyMap::defaults());
    CHECK_FALSE(has(list, PaletteAction::RecallSnapshot));
    CHECK_FALSE(has(list, PaletteAction::SaveSession));
    CHECK_FALSE(has(list, PaletteAction::SnapshotNext));
    CHECK_FALSE(has(list, PaletteAction::EnableShowMode));
    CHECK(has(list, PaletteAction::ShowRack));
    CHECK(has(list, PaletteAction::ShowCues));
    CHECK(has(list, PaletteAction::GoToChannel));
}
