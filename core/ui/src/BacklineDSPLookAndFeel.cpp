#include "backlinedsp/ui/BacklineDSPLookAndFeel.h"

#include "backlinedsp/ui/PanicMenu.h"

#include <algorithm>

namespace backlinedsp::ui
{
BacklineDSPLookAndFeel::BacklineDSPLookAndFeel()
{
    setStyle(Theme(ThemeMode::Dark), Density::Normal);
}

void BacklineDSPLookAndFeel::setStyle(const Theme& theme, Density density)
{
    theme_ = theme;
    density_ = density;

    using juce::ResizableWindow;
    setColour(ResizableWindow::backgroundColourId, theme.background());
    setColour(juce::DocumentWindow::textColourId, theme.textPrimary());

    setColour(juce::TextButton::buttonColourId, theme.surfaceRaised());
    setColour(juce::TextButton::buttonOnColourId, theme.selection());
    setColour(juce::TextButton::textColourOffId, theme.textPrimary());
    setColour(juce::TextButton::textColourOnId, theme.stateText(ControlState::Selected));

    setColour(juce::Label::textColourId, theme.textPrimary());
    setColour(juce::Label::backgroundColourId, juce::Colours::transparentBlack);

    setColour(juce::PopupMenu::backgroundColourId, theme.surface());
    setColour(juce::PopupMenu::textColourId, theme.textPrimary());
    setColour(juce::PopupMenu::headerTextColourId, theme.textSecondary());
    setColour(juce::PopupMenu::highlightedBackgroundColourId, theme.selection());
    setColour(juce::PopupMenu::highlightedTextColourId, theme.stateText(ControlState::Selected));

    setColour(juce::ScrollBar::thumbColourId, theme.outline());

    // WS-180 (a): campos de texto, etiquetas y avisos con los tokens de la consola (sin tintes azulados de JUCE).
    const auto t = tokensFor(theme.mode());
    const auto c = [](std::uint32_t argb) { return Theme::colour(argb); };
    setColour(juce::TextEditor::backgroundColourId, c(t.surface3));
    setColour(juce::TextEditor::textColourId, c(t.fg));
    setColour(juce::TextEditor::highlightColourId, c(t.accent));
    setColour(juce::TextEditor::highlightedTextColourId, c(t.onAccent));
    setColour(juce::TextEditor::outlineColourId, c(t.line));
    setColour(juce::TextEditor::focusedOutlineColourId, theme.focusRing());
    setColour(juce::TextEditor::shadowColourId, juce::Colours::transparentBlack);
    setColour(juce::CaretComponent::caretColourId, c(t.fg));
    setColour(juce::ToggleButton::textColourId, c(t.fg));
    setColour(juce::ToggleButton::tickColourId, c(t.onAccent));
    setColour(juce::ToggleButton::tickDisabledColourId, c(t.fg3));
}

void BacklineDSPLookAndFeel::preparePopupMenuWindow(juce::Component& newWindow)
{
    detail::guardNewMenuWindow(newWindow);
}

float BacklineDSPLookAndFeel::radius() const noexcept
{
    return static_cast<float>(std::max(1, finishFor(theme_.mode()).radiusCard));
}

void BacklineDSPLookAndFeel::drawButtonBackground(juce::Graphics& g, juce::Button& button,
                                                  const juce::Colour& background, bool highlighted, bool down)
{
    const auto t = tokensFor(theme_.mode());
    const auto f = finishFor(theme_.mode());
    const auto bounds = button.getLocalBounds().toFloat();
    const float alpha = button.isEnabled() ? 1.0f : 0.45f;
    auto fill = background;
    if (down)
        fill = Theme::colour(t.surface2);
    else if (highlighted)
        fill = fill.interpolatedWith(Theme::colour(t.fg), 0.06f);
    g.setColour(fill.withMultipliedAlpha(alpha));
    g.fillRoundedRectangle(bounds, radius());
    if (!button.getToggleState())
    {
        const float w = static_cast<float>(std::max(1, f.controlBorderPx));
        g.setColour(Theme::colour(f.controlBorderStrong ? t.lineStrong : t.line).withMultipliedAlpha(alpha));
        g.drawRoundedRectangle(bounds.reduced(w * 0.5f), radius(), w);
    }
    if (button.hasKeyboardFocus(true))
        theme_.paintFocusRing(g, bounds, radius());
}

void BacklineDSPLookAndFeel::drawTickBox(juce::Graphics& g, juce::Component&, float x, float y, float w, float h,
                                         bool ticked, bool isEnabled, bool, bool)
{
    const auto t = tokensFor(theme_.mode());
    const juce::Rectangle<float> box(x, y, w, h);
    const float alpha = isEnabled ? 1.0f : 0.45f;
    g.setColour(Theme::colour(ticked ? t.accent : t.surface3).withMultipliedAlpha(alpha));
    g.fillRoundedRectangle(box, radius());
    if (!ticked)
    {
        g.setColour(Theme::colour(t.lineStrong).withMultipliedAlpha(alpha));
        g.drawRoundedRectangle(box.reduced(0.5f), radius(), 1.0f);
        return;
    }
    juce::Path tick;
    tick.startNewSubPath(box.getX() + box.getWidth() * 0.22f, box.getCentreY());
    tick.lineTo(box.getX() + box.getWidth() * 0.43f, box.getY() + box.getHeight() * 0.70f);
    tick.lineTo(box.getX() + box.getWidth() * 0.78f, box.getY() + box.getHeight() * 0.30f);
    g.setColour(Theme::colour(t.onAccent).withMultipliedAlpha(alpha));
    g.strokePath(tick, juce::PathStrokeType(2.0f));
}

void BacklineDSPLookAndFeel::fillTextEditorBackground(juce::Graphics& g, int width, int height,
                                                      juce::TextEditor& editor)
{
    g.setColour(editor.findColour(juce::TextEditor::backgroundColourId));
    g.fillRoundedRectangle(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), radius());
}

void BacklineDSPLookAndFeel::drawTextEditorOutline(juce::Graphics& g, int width, int height, juce::TextEditor& editor)
{
    if (!editor.isEnabled())
        return;
    const juce::Rectangle<float> r(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height));
    if (editor.hasKeyboardFocus(true) && !editor.isReadOnly())
    {
        theme_.paintFocusRing(g, r, radius());
        return;
    }
    g.setColour(editor.findColour(juce::TextEditor::outlineColourId));
    g.drawRoundedRectangle(r.reduced(0.5f), radius(), 1.0f);
}

void BacklineDSPLookAndFeel::drawPopupMenuBackground(juce::Graphics& g, int width, int height)
{
    // Sin las rayas azuladas ni el degradado de la base: superficie lisa y borde de 1 px.
    const auto t = tokensFor(theme_.mode());
    g.fillAll(Theme::colour(t.surface));
    g.setColour(Theme::colour(t.lineStrong));
    g.drawRect(0, 0, width, height, 1);
}

void BacklineDSPLookAndFeel::drawScrollbar(juce::Graphics& g, juce::ScrollBar&, int x, int y, int width, int height,
                                           bool vertical, int thumbStart, int thumbSize, bool isMouseOver,
                                           bool isMouseDown)
{
    const auto t = tokensFor(theme_.mode());
    const auto thumb = vertical ? juce::Rectangle<int>(x, thumbStart, width, thumbSize)
                                : juce::Rectangle<int>(thumbStart, y, thumbSize, height);
    g.setColour(Theme::colour(isMouseDown || isMouseOver ? t.fg3 : t.lineStrong));
    g.fillRoundedRectangle(thumb.reduced(2).toFloat(), 1.0f);
}

int BacklineDSPLookAndFeel::getDefaultScrollbarWidth()
{
    return 12;
}

void BacklineDSPLookAndFeel::drawTooltip(juce::Graphics& g, const juce::String& text, int width, int height)
{
    const auto t = tokensFor(theme_.mode());
    g.fillAll(Theme::colour(t.surface3));
    g.setColour(Theme::colour(t.lineStrong));
    g.drawRect(0, 0, width, height, 1);
    g.setColour(Theme::colour(t.fg));
    g.setFont(theme_.uiFont(density_));
    g.drawFittedText(text, 8, 4, width - 16, height - 8, juce::Justification::centredLeft, 3);
}

juce::Font BacklineDSPLookAndFeel::getPopupMenuFont()
{
    return theme_.uiFont(density_);
}

juce::Font BacklineDSPLookAndFeel::getTextButtonFont(juce::TextButton&, int)
{
    return theme_.uiFont(density_);
}

juce::Font BacklineDSPLookAndFeel::getMenuBarFont(juce::MenuBarComponent&, int, const juce::String&)
{
    return theme_.uiFont(density_);
}

void BacklineDSPLookAndFeel::drawMenuBarBackground(juce::Graphics& g, int width, int height, bool,
                                                   juce::MenuBarComponent&)
{
    const auto t = tokensFor(theme_.mode());
    g.fillAll(Theme::colour(t.surface));
    g.setColour(Theme::colour(t.lineStrong));
    g.fillRect(0, height - 1, width, 1);
}

void BacklineDSPLookAndFeel::drawMenuBarItem(juce::Graphics& g, int width, int height, int itemIndex,
                                             const juce::String& itemText, bool isMouseOverItem, bool isMenuOpen, bool,
                                             juce::MenuBarComponent& menuBar)
{
    const bool highlighted = isMenuOpen || isMouseOverItem;
    if (highlighted)
    {
        g.setColour(theme_.selection());
        g.fillRect(0, 0, width, height - 1);
    }
    g.setColour(highlighted ? theme_.stateText(ControlState::Selected) : theme_.textPrimary());
    g.setFont(getMenuBarFont(menuBar, itemIndex, itemText));
    g.drawFittedText(itemText, 0, 0, width, height - 1, juce::Justification::centred, 1);
}

void BacklineDSPLookAndFeel::getIdealPopupMenuItemSize(const juce::String& text, bool isSeparator,
                                                       int standardMenuItemHeight, int& idealWidth, int& idealHeight)
{
    LookAndFeel_V4::getIdealPopupMenuItemSize(text, isSeparator, standardMenuItemHeight, idealWidth, idealHeight);
    if (!isSeparator)
        idealHeight = std::max(idealHeight, controlHeight(density_)); // filas tocables con el dedo
}
} // namespace backlinedsp::ui
