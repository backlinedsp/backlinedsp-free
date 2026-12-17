#include "backlinedsp/ui/TextEntryPanel.h"

#include "backlinedsp/ui/HelpTexts.h"

#include <algorithm>
#include <cmath>

namespace backlinedsp::ui
{
TextEntryPanel::TextEntryPanel()
{
    setTitle(ui::tr("app.shell.entry.title"));
    setWantsKeyboardFocus(true);
    for (auto* c : std::initializer_list<juce::Component*>{&name_, &description_, &confirm_, &cancel_})
        addAndMakeVisible(*c);
    for (auto* e : {&name_, &description_})
    {
        e->setMultiLine(false);
        e->setReturnKeyStartsNewLine(false);
        e->setScrollbarsShown(false);
        e->setSelectAllWhenFocused(true);
    }
    name_.setTitle(ui::tr("app.shell.entry.name"));
    description_.setTitle(ui::tr("app.shell.entry.description"));
    help::set(name_, "entry.name");
    help::set(description_, "entry.description");
    help::set(confirm_, "entry.confirm");
    help::set(cancel_, "entry.cancel");
    name_.onReturnKey = [this] { submit(); };
    description_.onReturnKey = [this] { submit(); };
    name_.onEscapeKey = [this] { cancel(); };
    description_.onEscapeKey = [this] { cancel(); };
    name_.onTextChange = [this]
    {
        if (error_.isNotEmpty())
            setError({});
    };
    confirm_.onClick = [this] { submit(); };
    cancel_.onClick = [this] { cancel(); };
    setVisible(false);
}

void TextEntryPanel::styleEditor(juce::TextEditor& e)
{
    const auto& t = theme();
    const auto d = density();
    e.setFont(t.uiFont(d));
    e.setColour(juce::TextEditor::backgroundColourId, t.background());
    e.setColour(juce::TextEditor::textColourId, t.textPrimary());
    e.setColour(juce::TextEditor::highlightColourId, t.selection());
    e.setColour(juce::TextEditor::highlightedTextColourId, t.stateText(ControlState::Selected));
    e.setColour(juce::TextEditor::outlineColourId, t.outline());
    e.setColour(juce::TextEditor::focusedOutlineColourId, t.focusRing());
    e.setColour(juce::CaretComponent::caretColourId, t.textPrimary());
    e.setIndents(spacing::m, (controlHeight(d) - static_cast<int>(t.uiFont(d).getHeight())) / 2);
    e.applyFontToAllText(t.uiFont(d));
}

void TextEntryPanel::styleChanged()
{
    confirm_.setStyle(theme(), density());
    cancel_.setStyle(theme(), density());
    styleEditor(name_);
    styleEditor(description_);
    resized();
    repaint();
}

juce::TextLayout TextEntryPanel::wrapped(const juce::String& text, juce::Colour colour, int width) const
{
    juce::AttributedString attributed;
    attributed.setWordWrap(juce::AttributedString::byWord);
    attributed.setJustification(juce::Justification::topLeft);
    attributed.append(text, theme().uiFont(density()), colour);
    juce::TextLayout layout;
    layout.createLayout(attributed, static_cast<float>(std::max(width, 1)));
    return layout;
}

void TextEntryPanel::open(const Config& config)
{
    config_ = config;
    error_ = {};
    confirm_.setText(config.confirmText);
    name_.setText(config.initialName, false);
    description_.setText(config.initialDescription, false);
    description_.setVisible(config.withDescription);
    setVisible(true);
    toFront(false);
    resized();
    repaint();
    if (isShowing())
        name_.grabKeyboardFocus();
}

void TextEntryPanel::close()
{
    setVisible(false);
    error_ = {};
}

void TextEntryPanel::setError(const juce::String& text)
{
    if (error_ == text)
        return;
    error_ = text;
    resized();
    repaint();
}

void TextEntryPanel::setName(const juce::String& text)
{
    name_.setText(text, true);
}

void TextEntryPanel::setDescription(const juce::String& text)
{
    description_.setText(text, true);
}

bool TextEntryPanel::submit()
{
    if (!isVisible())
        return false;
    const auto reason = onSubmit ? onSubmit(name_.getText(), description_.getText()) : juce::String();
    if (reason.isNotEmpty())
    {
        setError(reason);
        return false;
    }
    close();
    return true;
}

void TextEntryPanel::cancel()
{
    if (!isVisible())
        return;
    close();
    if (onCancel)
        onCancel();
}

void TextEntryPanel::resized()
{
    const auto m = metricsFor(density());
    const int ctl = m.controlHeight;
    const int pad = m.margin / 2 + 2;
    const int fh = m.fontHeight;
    const int boxW = std::min(getWidth() - 2 * m.margin, std::max(ctl * 9, 320));
    const int innerW = std::max(boxW - 2 * pad, 1);

    const int summaryH =
        config_.summary.isEmpty()
            ? 0
            : static_cast<int>(std::ceil(wrapped(config_.summary, theme().textSecondary(), innerW).getHeight()));
    const int errorH =
        error_.isEmpty() ? 0 : static_cast<int>(std::ceil(wrapped(error_, theme().textPrimary(), innerW).getHeight()));
    const int captionH = fh + 6;
    int h = pad + ctl + m.gap; // título
    if (summaryH > 0)
        h += summaryH + m.gap;
    h += captionH + ctl + m.gap; // nombre
    if (config_.withDescription)
        h += captionH + ctl + m.gap;
    if (errorH > 0)
        h += errorH + m.gap;
    h += ctl + pad; // botones
    const int boxH = std::min(h, std::max(getHeight() - 2 * m.margin, 4 * ctl));
    box_ = {(getWidth() - boxW) / 2, std::max(m.margin, (getHeight() - boxH) / 3), boxW, boxH};

    auto area = box_.reduced(pad, pad);
    titleArea_ = area.removeFromTop(ctl);
    area.removeFromTop(m.gap);
    summaryArea_ = {};
    if (summaryH > 0)
    {
        summaryArea_ = area.removeFromTop(summaryH);
        area.removeFromTop(m.gap);
    }
    nameCaption_ = area.removeFromTop(captionH);
    name_.setBounds(area.removeFromTop(ctl));
    area.removeFromTop(m.gap);
    descCaption_ = {};
    if (config_.withDescription)
    {
        descCaption_ = area.removeFromTop(captionH);
        description_.setBounds(area.removeFromTop(ctl));
        area.removeFromTop(m.gap);
    }
    else
        description_.setBounds({});
    errorArea_ = {};
    if (errorH > 0)
    {
        errorArea_ = area.removeFromTop(errorH);
        area.removeFromTop(m.gap);
    }
    auto buttons = area.removeFromBottom(ctl);
    const int half = (buttons.getWidth() - m.gap) / 2;
    confirm_.setBounds(buttons.removeFromLeft(half));
    buttons.removeFromLeft(m.gap);
    cancel_.setBounds(buttons);
}

void TextEntryPanel::paint(juce::Graphics& g)
{
    const auto& t = theme();
    g.fillAll(t.background().withAlpha(0.62f));
    const float radius = theme().cornerRadius();
    g.setColour(t.surface());
    g.fillRoundedRectangle(box_.toFloat(), radius);
    g.setColour(t.selection());
    g.drawRoundedRectangle(box_.toFloat(), radius, 2.0f);
    g.setColour(t.textPrimary());
    g.setFont(t.uiFont(density(), true));
    g.drawFittedText(config_.title, titleArea_, juce::Justification::centredLeft, 1);
    if (!summaryArea_.isEmpty())
        wrapped(config_.summary, t.textSecondary(), summaryArea_.getWidth()).draw(g, summaryArea_.toFloat());
    g.setColour(t.textSecondary());
    g.setFont(t.uiFont(density()));
    g.drawFittedText(config_.nameLabel, nameCaption_, juce::Justification::bottomLeft, 1);
    if (!descCaption_.isEmpty())
        g.drawFittedText(config_.descriptionLabel, descCaption_, juce::Justification::bottomLeft, 1);
    if (!errorArea_.isEmpty())
    {
        // El error lleva un marcador de texto además del color.
        wrapped(juce::String::fromUTF8("▲ ") + error_, t.warnText(), errorArea_.getWidth())
            .draw(g, errorArea_.toFloat());
    }
}

void TextEntryPanel::mouseUp(const juce::MouseEvent& e)
{
    if (!box_.contains(e.getPosition()))
        cancel();
}

bool TextEntryPanel::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        cancel();
        return true;
    }
    if (key == juce::KeyPress::returnKey)
        return submit();
    return false;
}
} // namespace backlinedsp::ui
