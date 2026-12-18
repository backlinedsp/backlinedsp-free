#include "backlinedsp/ui/AppMenu.h"

#include "backlinedsp/ui/Tr.h"

namespace backlinedsp::ui
{
namespace
{
juce::String utf8(const std::string& text)
{
    return juce::String::fromUTF8(text.c_str(), static_cast<int>(text.size()));
}
} // namespace

juce::StringArray AppMenuModel::getMenuBarNames()
{
    // Los títulos no cambian: no hace falta construir los menús para conocerlos.
    return {tr("app.shell.menu.file"), tr("app.shell.menu.view"), tr("app.shell.menu.audio"),
            tr("app.shell.menu.help")};
}

juce::PopupMenu AppMenuModel::getMenuForIndex(int topLevelMenuIndex, const juce::String&)
{
    if (!provider || topLevelMenuIndex < 0 || topLevelMenuIndex >= static_cast<int>(tables_.size()))
        return {};
    const auto menus = provider();
    if (topLevelMenuIndex >= static_cast<int>(menus.size()))
        return {};
    auto& table = tables_[static_cast<std::size_t>(topLevelMenuIndex)];
    table.clear();
    ActionFactory makeAction;
    if (native_)
    {
        makeAction = [weak = juce::WeakReference<AppMenuModel>(this)](MenuCommand command, const std::string& argument)
        {
            return std::function<void()>(
                [weak, command, argument]
                {
                    if (auto* model = weak.get(); model != nullptr && model->onCommand && command != MenuCommand::None)
                        model->onCommand(command, argument);
                });
        };
    }
    return toPopup(menus[static_cast<std::size_t>(topLevelMenuIndex)].items, table, makeAction);
}

void AppMenuModel::publishIfChanged()
{
    if (!provider)
        return;
    auto menus = provider();
    if (menus == published_)
        return;
    published_ = std::move(menus);
    menuItemsChanged();
}

void AppMenuModel::menuItemSelected(int menuItemID, int topLevelMenuIndex)
{
    if (topLevelMenuIndex < 0 || topLevelMenuIndex >= static_cast<int>(tables_.size()))
        return;
    const auto& table = tables_[static_cast<std::size_t>(topLevelMenuIndex)];
    if (menuItemID < 1 || menuItemID > static_cast<int>(table.size()))
        return;
    const auto [command, argument] = table[static_cast<std::size_t>(menuItemID - 1)];
    if (onCommand && command != MenuCommand::None)
        onCommand(command, argument);
}

juce::PopupMenu AppMenuModel::toPopup(const std::vector<MenuItem>& items,
                                      std::vector<std::pair<MenuCommand, std::string>>& table,
                                      const ActionFactory& makeAction)
{
    juce::PopupMenu menu;
    for (const auto& item : items)
    {
        if (item.separator)
        {
            menu.addSeparator();
            continue;
        }
        if (!item.children.empty())
        {
            auto sub = toPopup(item.children, table, makeAction);
            menu.addSubMenu(utf8(item.label), sub, item.enabled);
            continue;
        }
        table.emplace_back(item.command, item.argument);
        juce::PopupMenu::Item entry(utf8(item.label));
        entry.setID(static_cast<int>(table.size()));
        entry.setEnabled(item.enabled);
        entry.setTicked(item.checked);
        if (item.dimmed) // elegible pero atenuada (extensión bloqueada): el color de texto del menú a media opacidad
            entry.colour = juce::LookAndFeel::getDefaultLookAndFeel()
                               .findColour(juce::PopupMenu::textColourId)
                               .withMultipliedAlpha(0.5f);
        if (!item.shortcut.empty())
            entry.shortcutKeyDescription = utf8(item.shortcut);
        if (makeAction && item.command != MenuCommand::None)
            entry.action = makeAction(item.command, item.argument);
        menu.addItem(std::move(entry));
    }
    return menu;
}
} // namespace backlinedsp::ui
