#pragma once

// WS-144: ayudas de prueba para el menú de patch de la ficha de Canales. Ninguna abre ventanas ni envía entrada: el
// `menuRunner` del SelectButton recibe el `PopupMenu` ya construido y devuelve el id elegido sin mostrarlo.

#include "backlinedsp/ui/ChannelsView.h"

#include <string>
#include <vector>

namespace backlinedsp::ui::ws144
{
/// Una línea del menú tal como la ve el usuario.
struct MenuLine
{
    int id = 0;
    juce::String text;
    bool ticked = false;
    bool enabled = true;
};

inline std::vector<MenuLine> linesOf(const juce::PopupMenu& menu)
{
    std::vector<MenuLine> lines;
    juce::PopupMenu::MenuItemIterator it(menu);
    while (it.next())
    {
        const auto& item = it.getItem();
        if (item.isSeparator || item.isSectionHeader)
            continue;
        lines.push_back({item.itemID, item.text, item.isTicked, item.isEnabled});
    }
    return lines;
}

/// Pulsa el selector y elige la primera línea cuyo texto empieza por `prefix`. Devuelve el texto de la línea elegida, o
/// vacío si el menú no se abrió o no hay línea así. `seen` recibe todas las líneas.
inline juce::String pickFromMenu(SelectButton& select, const juce::String& prefix,
                                 std::vector<MenuLine>* seen = nullptr)
{
    juce::String chosen;
    select.menuRunner = [&](juce::PopupMenu menu, std::function<void(int)> done)
    {
        const auto lines = linesOf(menu);
        if (seen != nullptr)
            *seen = lines;
        for (const auto& line : lines)
            if (line.text.startsWith(prefix))
            {
                chosen = line.text;
                done(line.id);
                return;
            }
        done(0);
    };
    select.onClick();
    select.menuRunner = nullptr;
    return chosen;
}

/// Lo mismo sin elegir nada: sólo lee las líneas del menú (o queda vacío si no se abre).
inline std::vector<MenuLine> readMenu(SelectButton& select)
{
    std::vector<MenuLine> lines;
    select.menuRunner = [&](juce::PopupMenu menu, std::function<void(int)> done)
    {
        lines = linesOf(menu);
        done(0);
    };
    select.onClick();
    select.menuRunner = nullptr;
    return lines;
}

inline juce::String pickFromMenu(ChannelsView& view, bool input, const juce::String& prefix,
                                 std::vector<MenuLine>* seen = nullptr)
{
    return pickFromMenu(input ? view.inputSelect() : view.outputSelect(), prefix, seen);
}

inline std::vector<MenuLine> readMenu(ChannelsView& view, bool input)
{
    return readMenu(input ? view.inputSelect() : view.outputSelect());
}
} // namespace backlinedsp::ui::ws144
