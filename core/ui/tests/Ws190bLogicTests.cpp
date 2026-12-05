// WS-190 (parte b): enchufe de la interfaz (ADR-0015, I1). Lógica pura de la paleta de órdenes con entradas aportadas
// por extensiones: sin ninguna extensión no hay entrada de «Procesos» ni de ninguna otra; las aportadas van en el grupo
// de herramientas (tras «Ajustes», antes de «Avisos de carga») y se encuentran por título y por alias. Sin JUCE ni
// ventanas. Nombres de TEST_CASE sólo ASCII.

#include "backlinedsp/ui/rack/KeyMap.h"
#include "backlinedsp/ui/rack/PaletteLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
PaletteCommand contributed(const char* id, const char* title, const char* alias = "")
{
    PaletteCommand c;
    c.action = PaletteAction::Extension;
    c.title = title;
    c.alias = alias;
    c.extensionId = id;
    return c;
}

std::size_t indexOfTitle(const std::vector<PaletteCommand>& list, const std::string& title)
{
    for (std::size_t i = 0; i < list.size(); ++i)
        if (list[i].title == title)
            return i;
    return list.size();
}
} // namespace

TEST_CASE("ws190b palette logic: without extensions nothing contributed is offered", "[ws190b][palette]")
{
    RackState state;
    for (const bool connected : {false, true})
    {
        const auto list = buildPaletteCommands(state, connected, KeyMap::defaults());
        CHECK(std::none_of(list.begin(), list.end(),
                           [](const PaletteCommand& c) { return c.action == PaletteAction::Extension; }));
        CHECK(indexOfTitle(list, "Procesos del equipo (CPU y memoria)") == list.size());
    }
}

TEST_CASE("ws190b palette logic: contributed entries go after Ajustes and before Avisos de carga, in order",
          "[ws190b][palette]")
{
    RackState state;
    const std::vector<PaletteCommand> extra = {contributed("a.uno", "Primera aportada"),
                                               contributed("a.dos", "Segunda aportada", "alias secreto")};
    const auto list = buildPaletteCommands(state, true, KeyMap::defaults(), false, 0, true, extra);
    const auto settings = indexOfTitle(list, "Ajustes (MIDI, apariencia y datos)");
    const auto first = indexOfTitle(list, "Primera aportada");
    const auto second = indexOfTitle(list, "Segunda aportada");
    const auto notices = indexOfTitle(list, "Avisos de carga…");
    REQUIRE(settings < list.size());
    REQUIRE(notices < list.size());
    CHECK(first == settings + 1);
    CHECK(second == first + 1);
    CHECK(notices == second + 1);
    CHECK(list[first].extensionId == "a.uno");
    // El resto de la lista no cambia: quitar lo aportado deja exactamente la lista de siempre.
    auto without = list;
    without.erase(without.begin() + static_cast<std::ptrdiff_t>(first),
                  without.begin() + static_cast<std::ptrdiff_t>(second) + 1);
    CHECK(without == buildPaletteCommands(state, true, KeyMap::defaults(), false, 0, true));
}

TEST_CASE("ws190b palette logic: a contributed entry is found by title and by its alias, without accents",
          "[ws190b][palette]")
{
    RackState state;
    const auto list = buildPaletteCommands(state, true, KeyMap::defaults(), false, 0, false,
                                           {contributed("a.uno", "Diagnóstico del equipo", "rendimiento monitor")});
    const auto byTitle = filterPaletteCommands(list, "diagnostico");
    REQUIRE_FALSE(byTitle.empty());
    CHECK(byTitle.front().extensionId == "a.uno");
    const auto byAlias = filterPaletteCommands(list, "rendimiento");
    REQUIRE_FALSE(byAlias.empty());
    CHECK(byAlias.front().action == PaletteAction::Extension);
}
