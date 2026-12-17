#include "backlinedsp/ui/MiniPanel.h"
#include "backlinedsp/ui/DesignText.h"

#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/Tr.h"

#include <algorithm>
#include <cmath>

namespace backlinedsp::ui
{
namespace
{
constexpr int kStripeHeight = 4;
} // namespace

void ParamBar::setParam(ParamModel param)
{
    help::set(*this, "rack.param");
    param_ = std::move(param);
    param_.norm = std::clamp(param_.norm, 0.0f, 1.0f);
    setEnabled(param_.available);
    setTitle(ws(param_.name + ", " + (param_.available ? param_.valueText : std::string("\xe2\x80\x94"))));
    repaint();
}

// La unidad se oculta si no cabe el nombre: «−18,0 dB» pasa a «−18,0».
juce::String ParamBar::valueFor(TypeRole role) const
{
    const auto valueFont = font(role);
    juce::String value = param_.available ? ws(param_.valueText) : ws("\xe2\x80\x94");
    const int pad = 8;
    const int nameNeed = textWidth(font(TypeRole::Caption), ws(param_.name));
    const int room = getWidth() - 3 * pad - textWidth(valueFont, value);
    const int lastSpace = value.lastIndexOfChar(' ');
    if (param_.available && room < nameNeed && lastSpace > 0)
        value = value.substring(0, lastSpace);
    return value;
}

int ParamBar::valueBudget() const
{
    return std::max(0, getWidth() - 2 * 8) * 3 / 5;
}

// La barra siempre usa `valueSmall` (WS-227: se retiró la barra «en vivo» de la vista Directo).
ParamBar::Shown ParamBar::shown() const
{
    return {valueFor(TypeRole::ValueSmall), TypeRole::ValueSmall};
}

bool ParamBar::valueFits() const
{
    const auto sh = shown();
    return textWidth(font(sh.role), sh.text) <= valueBudget();
}

void ParamBar::change(float norm)
{
    norm = std::clamp(norm, 0.0f, 1.0f);
    if (norm == param_.norm)
        return;
    param_.norm = norm;
    repaint();
    if (onNormChanged)
        onNormChanged(norm);
}

void ParamBar::advanceDiscrete()
{
    if (param_.kind == ParamKind::Toggle)
        change(param_.norm >= 0.5f ? 0.0f : 1.0f);
    else if (param_.kind == ParamKind::Choice)
    {
        const float step = stepNorm();
        const int index = static_cast<int>(std::lround(param_.norm / step));
        change(static_cast<float>((index + 1) % std::max(param_.choiceCount, 1)) * step);
    }
}

float ParamBar::stepNorm() const
{
    if (param_.kind == ParamKind::Choice)
        return 1.0f / static_cast<float>(std::max(param_.choiceCount - 1, 1));
    return 1.0f;
}

void ParamBar::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto bounds = getLocalBounds().toFloat();
    const float radius = static_cast<float>(metrics().radiusCard);
    const float alpha = param_.available ? 1.0f : 0.5f;

    g.setColour(colour(t.surface3).withMultipliedAlpha(alpha));
    g.fillRoundedRectangle(bounds, radius);

    // Franja de 4 px `accent` en el borde inferior; nunca bajo el texto.
    if (param_.available)
    {
        juce::Graphics::ScopedSaveState state(g);
        juce::Path clip;
        clip.addRoundedRectangle(bounds, radius);
        g.reduceClipRegion(clip);
        const float w = bounds.getWidth();
        const float y = bounds.getBottom() - static_cast<float>(kStripeHeight);
        g.setColour(colour(operableFill(dragging_)));
        if (param_.bipolar)
        {
            const float c = w * 0.5f;
            const float x = w * param_.norm;
            g.fillRect(std::min(c, x), y, std::abs(x - c), static_cast<float>(kStripeHeight));
        }
        else
            g.fillRect(0.0f, y, w * param_.norm, static_cast<float>(kStripeHeight));
    }

    const int pad = 8;
    const auto sh = shown();
    const auto valueFont = font(sh.role);
    const juce::String& value = sh.text;
    const int valueW = std::min(textWidth(valueFont, value), valueBudget());
    const int textH = getHeight() - kStripeHeight;
    g.setColour(colour(t.fg).withMultipliedAlpha(alpha));
    g.setFont(valueFont);
    g.drawText(value, getWidth() - pad - valueW, 0, valueW, textH, juce::Justification::centredRight, true);
    g.setColour(colour(t.fg2).withMultipliedAlpha(alpha));
    g.setFont(font(TypeRole::Caption));
    g.drawText(ws(param_.name), pad, 0, std::max(0, getWidth() - 3 * pad - valueW), textH,
               juce::Justification::centredLeft, true);

    if (dragging_ || hasKeyboardFocus(false))
        paintFocusRing(g, bounds, radius);
}

void ParamBar::mouseDown(const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    if (!param_.available)
        return;
    dragging_ = param_.kind == ParamKind::Continuous;
    moved_ = false;
    lastX_ = e.position.x;
    if (dragging_ && onGesture)
        onGesture(true);
    repaint();
}

void ParamBar::mouseDrag(const juce::MouseEvent& e)
{
    if (!dragging_ || getWidth() <= 0)
        return;
    float dx = e.position.x - lastX_;
    lastX_ = e.position.x;
    if (dx != 0.0f)
        moved_ = true;
    const float scale = e.mods.isShiftDown() ? 0.1f : 1.0f;
    change(param_.norm + dx / static_cast<float>(getWidth()) * scale);
}

void ParamBar::mouseUp(const juce::MouseEvent& e)
{
    if (!param_.available)
        return;
    const bool wasDragging = dragging_;
    dragging_ = false;
    if (wasDragging && onGesture)
        onGesture(false);
    repaint();
    if (!wasDragging && getLocalBounds().contains(e.getPosition()))
    {
        advanceDiscrete();
    }
}

void ParamBar::mouseDoubleClick(const juce::MouseEvent&)
{
    if (param_.available && param_.kind == ParamKind::Continuous)
        change(param_.defaultNorm);
}

bool ParamBar::keyPressed(const juce::KeyPress& key)
{
    if (!param_.available)
        return false;
    if (param_.kind != ParamKind::Continuous)
    {
        // Booleano y lista: Intro o Espacio alternan o avanzan, como el toque.
        if (key != juce::KeyPress::returnKey && key != juce::KeyPress::spaceKey)
            return false;
        advanceDiscrete();
        return true;
    }
    const float step = key.getModifiers().isShiftDown() ? 0.001f : 0.01f;
    if (key.getKeyCode() == juce::KeyPress::leftKey)
        change(param_.norm - step);
    else if (key.getKeyCode() == juce::KeyPress::rightKey)
        change(param_.norm + step);
    else
        return false;
    return true;
}

namespace
{
class ParamValue final : public juce::AccessibilityValueInterface
{
public:
    explicit ParamValue(ParamBar& b) : bar_(b)
    {
    }
    bool isReadOnly() const override
    {
        return !bar_.param().available;
    }
    double getCurrentValue() const override
    {
        return static_cast<double>(bar_.param().norm);
    }
    void setValue(double v) override
    {
        if (bar_.onNormChanged && bar_.param().available)
            bar_.onNormChanged(static_cast<float>(std::clamp(v, 0.0, 1.0)));
    }
    juce::String getCurrentValueAsString() const override
    {
        return ws(bar_.param().valueText);
    }
    void setValueAsString(const juce::String& text) override
    {
        if (const auto parsed = parseNumberText(text.toRawUTF8())) // WS-297: coma o punto
            setValue(*parsed);
    }
    AccessibleValueRange getRange() const override
    {
        return {{0.0, 1.0}, 0.01};
    }

private:
    ParamBar& bar_;
};
} // namespace

std::unique_ptr<juce::AccessibilityHandler> ParamBar::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(
        *this, juce::AccessibilityRole::slider, juce::AccessibilityActions{},
        juce::AccessibilityHandler::Interfaces{std::make_unique<ParamValue>(*this)});
}

// --- MiniPanel ---

MiniPanel::MiniPanel()
{
    more_.setIcon(Icon::More);
    more_.setText(tr("app.plugin.mini.more"));
    more_.setAccessibleName(tr("app.plugin.mini.more.a11y"));
    more_.onClick = [this]
    {
        if (onMore)
            onMore();
    };
    openAll_.setIcon(Icon::ChevronRight);
    openAll_.setIconTrailing(true);
    help::set(more_, "rack.mini-more");
    help::set(openAll_, "rack.mini-open-all");
    openAll_.setText(tr("app.plugin.mini.openAll"));
    openAll_.setAccessibleName(tr("app.plugin.mini.openAll.a11y"));
    openAll_.onClick = [this]
    {
        if (onOpenAll)
            onOpenAll();
    };
    addAndMakeVisible(more_);
    addAndMakeVisible(openAll_);
}

int MiniPanel::columnsFor(int width, const LayoutMetrics& m) noexcept
{
    return width - 2 * m.stripPad >= 2 * m.paramMin + m.gap ? 2 : 1;
}

int MiniPanel::heightFor(int params, int columns, const LayoutMetrics& m) noexcept
{
    params = std::clamp(params, minParams, maxParams);
    columns = std::clamp(columns, 1, 2);
    const int rows = (params + columns - 1) / columns + 1; // + la fila de acciones
    return 1 + m.stripPad + rows * m.ctl + (rows - 1) * m.cardGap + m.stripPad;
}

int MiniPanel::preferredHeight() const
{
    return heightFor(paramCount(), columnsFor(getWidth(), metrics()), metrics());
}

void MiniPanel::setParams(std::vector<ParamModel> params)
{
    if (params.size() > static_cast<std::size_t>(maxParams))
        params.resize(static_cast<std::size_t>(maxParams));
    bars_.clear();
    removeAllChildren();
    addAndMakeVisible(more_);
    addAndMakeVisible(openAll_);
    for (std::size_t i = 0; i < params.size(); ++i)
    {
        auto bar = std::make_unique<ParamBar>();
        bar->setStyle(themeMode(), density(), textScale());
        bar->setParam(std::move(params[i]));
        const int index = static_cast<int>(i);
        bar->onNormChanged = [this, index](float n)
        {
            if (onParamChanged)
                onParamChanged(index, n);
        };
        bar->onGesture = [this, index](bool begin)
        {
            if (onParamGesture)
                onParamGesture(index, begin);
        };
        addAndMakeVisible(*bar);
        bars_.push_back(std::move(bar));
    }
    resized();
    repaint();
}

void MiniPanel::setShowMoreButton(bool show)
{
    showMore_ = show;
    resized();
}

void MiniPanel::styleChanged()
{
    resized();
    repaint();
}

void MiniPanel::resized()
{
    const auto& m = metrics();
    const int columns = columnsFor(getWidth(), m);
    const int innerX = m.stripPad;
    const int innerW = std::max(0, getWidth() - 2 * m.stripPad);
    const int colW = (innerW - (columns - 1) * m.cardGap) / columns;
    int y = 1 + m.stripPad;
    for (std::size_t i = 0; i < bars_.size(); ++i)
    {
        const int col = static_cast<int>(i) % columns;
        const int row = static_cast<int>(i) / columns;
        bars_[i]->setBounds(innerX + col * (colW + m.cardGap), y + row * (m.ctl + m.cardGap), colW, m.ctl);
    }
    const int rows = (static_cast<int>(bars_.size()) + columns - 1) / columns;
    const int actionsY = y + rows * (m.ctl + m.cardGap);
    // Fila de acciones: «⋯ Más» (si la cabecera no muestra «⋯») y «Abrir todo ›». Si no caben juntos, «Más» pierde su
    // texto y, si aún no, «Abrir todo» pasa a «Abrir».
    more_.setVisible(showMore_);
    more_.setText(tr("app.plugin.mini.more"));
    openAll_.setText(tr("app.plugin.mini.openAll"));
    int moreW = showMore_ ? more_.idealWidth() : 0;
    int openW = openAll_.idealWidth();
    if (showMore_ && moreW + m.cardGap + openW > innerW)
    {
        more_.setText({});
        moreW = more_.idealWidth();
    }
    if (showMore_ && moreW + m.cardGap + openW > innerW)
    {
        openAll_.setText(tr("app.plugin.mini.open"));
        openW = openAll_.idealWidth();
    }
    openW = std::min(openW, std::max(m.ctl, innerW - (showMore_ ? moreW + m.cardGap : 0)));
    if (showMore_)
        more_.setBounds(innerX, actionsY, moreW, m.ctl);
    openAll_.setBounds(innerX + innerW - openW, actionsY, openW, m.ctl);
}

void MiniPanel::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    g.fillAll(colour(t.surface));
    g.setColour(colour(t.line));
    g.fillRect(0, 0, getWidth(), 1);
}
} // namespace backlinedsp::ui
