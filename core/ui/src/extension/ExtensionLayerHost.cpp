// WS-353 (c, pieza de core/ui): contenedor genérico de las capas aportadas por extensiones. Ver la cabecera.
#include "backlinedsp/ui/extension/ExtensionLayerHost.h"

#include "backlinedsp/i18n/I18n.h"

#include <algorithm>
#include <cmath>

namespace backlinedsp::ui::ext
{
namespace
{
juce::TextLayout makeLayout(const juce::String& text, const juce::Font& font, juce::Colour colour, float width)
{
    juce::AttributedString s;
    s.setWordWrap(juce::AttributedString::byWord);
    s.append(text, font, colour);
    juce::TextLayout layout;
    layout.createLayout(s, width);
    return layout;
}
} // namespace

ExtensionLayerHost::ExtensionLayerHost()
{
    setWantsKeyboardFocus(true);
    close_.setText(ws(i18n::tr("app.settings.close")));
    close_.setIcon(Icon::Close);
    close_.setAccessibleName(ws(i18n::tr("app.settings.close")));
    close_.onClick = [this]
    {
        if (const auto callback = onCloseRequested)
            callback();
    };
    lockButton_.setNoIcon(true);
    lockButton_.onClick = [this]
    {
        // Copias: la acción puede cerrar la capa o cambiar `lock_` y `onLockAction` mientras se ejecuta.
        const auto action = onLockAction;
        const auto actionId = lock_.actionId;
        if (action)
            action(actionId);
    };
    viewport_.setScrollBarsShown(true, false);
    viewport_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover);
    addAndMakeVisible(viewport_);
    addAndMakeVisible(close_);
    addChildComponent(lockButton_);
    addChildComponent(titleZone_);
    setVisible(false);
}

ExtensionLayerHost::~ExtensionLayerHost()
{
    close(); // avisa `shownChanged(false)` a la vista mostrada
    viewport_.setViewedComponent(nullptr, false);
    retired_.clear(); // lo diferido ya no hace falta: el testigo `life_` caduca con el contenedor
}

void ExtensionLayerHost::retire(std::unique_ptr<ExtensionView> view)
{
    if (!view)
        return;
    view->requestLayout = nullptr;
    view->setVisible(false);
    retired_.push_back(std::move(view));
    std::weak_ptr<int> alive = life_;
    juce::MessageManager::callAsync(
        [this, alive]
        {
            if (alive.lock())
                retired_.clear();
        });
}

bool ExtensionLayerHost::open(const Resolved<LayerContribution>& layer, ExtensionContext& context)
{
    close();
    layerId_ = layer.contribution.id;
    title_ = ws(layer.contribution.title);
    create_ = layer.contribution.create;
    readOnlyWhenLocked_ = layer.contribution.readOnlyWhenLocked;
    readOnlyInShow_ = layer.contribution.readOnlyInShow;
    // «?» de la cabecera: la ayuda de la contribución, si tiene y está registrada.
    if (!layer.contribution.helpId.empty() && help::find(layer.contribution.helpId) != nullptr)
    {
        help::set(titleZone_, layer.contribution.helpId);
        titleZone_.setVisible(true);
    }
    else
        titleZone_.setVisible(false);
    open_ = true;
    applyLock(layer, context);
    if (!lockShown_ && !view_)
    {
        open_ = false; // no hay vista que enseñar
        layerId_.clear();
        return false;
    }
    close_.setAccessibleName(ws(i18n::tr("app.settings.close")));
    setVisible(true);
    relayout();
    return true;
}

void ExtensionLayerHost::applyLock(const Resolved<LayerContribution>& layer, ExtensionContext& context)
{
    const bool locked = layer.availability == Availability::Locked;
    lock_ = layer.lock;
    lockShown_ = locked && !layer.contribution.readOnlyWhenLocked;
    if (lockShown_)
    {
        if (view_)
        {
            view_->shownChanged(false);
            viewport_.setViewedComponent(nullptr, false);
            retire(std::move(view_));
        }
        lockButton_.setText(ws(lock_.actionLabel));
        lockButton_.setAccessibleName(ws(lock_.actionLabel));
        lockButton_.setVisible(!lock_.actionLabel.empty());
        viewport_.setVisible(false);
        return;
    }
    lockButton_.setVisible(false);
    viewport_.setVisible(true);
    if (view_ || !create_)
        return;
    view_ = create_(context);
    if (!view_)
        return;
    view_->setStyle(themeMode(), density(), textScale());
    view_->requestLayout = [this]
    {
        if (!inLayout_)
            layoutBody();
    };
    viewport_.setViewedComponent(view_.get(), false);
    layoutBody();
    view_->shownChanged(true);
}

void ExtensionLayerHost::setAvailability(const Resolved<LayerContribution>& layer, ExtensionContext& context)
{
    if (!open_)
        return;
    const bool wasLock = lockShown_;
    const auto previousLock = lock_;
    applyLock(layer, context);
    if (wasLock != lockShown_ || previousLock != lock_)
    {
        relayout();
        repaint();
    }
}

void ExtensionLayerHost::close()
{
    if (!open_)
        return;
    open_ = false;
    if (view_)
    {
        view_->shownChanged(false);
        viewport_.setViewedComponent(nullptr, false);
        retire(std::move(view_));
    }
    lockShown_ = false;
    layerId_.clear();
    create_ = nullptr;
    setVisible(false);
}

void ExtensionLayerHost::handleChange(const RackChange& change)
{
    if (open_ && view_)
        view_->handleChange(change);
}

void ExtensionLayerHost::tick(std::int64_t nowMs)
{
    if (!open_ || !view_ || nowMs - lastTickMs_ < 1000)
        return;
    lastTickMs_ = nowMs;
    view_->tick(nowMs);
}

void ExtensionLayerHost::styleChanged()
{
    close_.setStyle(themeMode(), density(), textScale());
    lockButton_.setStyle(themeMode(), density(), textScale());
    if (view_)
        view_->setStyle(themeMode(), density(), textScale());
    viewport_.setScrollBarThickness(density() == Density::Touch ? 28 : 16);
    relayout();
    repaint();
}

void ExtensionLayerHost::resized()
{
    relayout();
}

void ExtensionLayerHost::relayout()
{
    const auto& m = metrics();
    auto area = getLocalBounds();
    header_ = area.removeFromTop(m.ctl + m.gap);
    body_ = area;
    auto bar = header_.reduced(m.margin, m.gap / 2);
    close_.setBounds(bar.removeFromRight(std::max(close_.idealWidth(), m.ctl)));
    titleZone_.setBounds(header_.withTrimmedRight(close_.getWidth() + 2 * m.margin));
    titleZone_.toBack();
    layoutBody();
}

void ExtensionLayerHost::layoutBody()
{
    if (inLayout_)
        return;
    inLayout_ = true;
    const auto& m = metrics();
    viewport_.setBounds(body_);
    viewport_.setScrollBarThickness(density() == Density::Touch ? 28 : 16);
    if (lockShown_)
    {
        const int cardX = m.margin + m.gap;
        const int cardW = std::max(60, getWidth() - 2 * (m.margin + m.gap));
        lockTitleLayout_ = makeLayout(ws(lock_.title), font(TypeRole::BodyStrong), colour(tokens().fg), float(cardW));
        lockReasonLayout_ = makeLayout(ws(lock_.reason), font(TypeRole::Body), colour(tokens().fg2), float(cardW));
        int y = body_.getY() + m.margin + m.gap;
        y += static_cast<int>(std::ceil(lockTitleLayout_.getHeight())) + m.gap / 2;
        y += static_cast<int>(std::ceil(lockReasonLayout_.getHeight())) + m.gap / 2;
        int cardBottom = y + m.gap / 2;
        if (lockButton_.isVisible() || !lock_.actionLabel.empty())
        {
            lockButton_.setBounds(cardX, y, std::max(lockButton_.idealWidth(), m.ctl), m.ctl);
            cardBottom = y + m.ctl + m.gap;
        }
        lockCard_ = {m.margin, body_.getY() + m.margin, getWidth() - 2 * m.margin,
                     cardBottom - (body_.getY() + m.margin)};
    }
    else if (view_)
    {
        const int w = std::max(0, body_.getWidth() - viewport_.getScrollBarThickness());
        const int h = view_->layoutFor(w);
        view_->setBounds(0, 0, w, std::max(h, viewport_.getMaximumVisibleHeight()));
    }
    inLayout_ = false;
}

void ExtensionLayerHost::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    g.fillAll(colour(t.bg));
    g.setColour(colour(t.line));
    g.fillRect(header_.getX(), header_.getBottom() - 1, header_.getWidth(), 1);
    g.setColour(colour(t.fg));
    g.setFont(font(TypeRole::Heading));
    g.drawFittedText(
        title_, header_.withTrimmedLeft(metrics().margin).withTrimmedRight(close_.getWidth() + 2 * metrics().margin),
        juce::Justification::centredLeft, 1);
    if (lockShown_)
    {
        const auto& m = metrics();
        g.setColour(colour(t.surface2));
        g.fillRoundedRectangle(lockCard_.toFloat(), float(m.radiusCard));
        g.setColour(colour(t.line));
        g.drawRoundedRectangle(lockCard_.toFloat().reduced(0.5f), float(m.radiusCard), 1.0f);
        const int x = m.margin + m.gap;
        int y = lockCard_.getY() + m.gap;
        lockTitleLayout_.draw(
            g, juce::Rectangle<float>(float(x), float(y), lockTitleLayout_.getWidth(), lockTitleLayout_.getHeight()));
        y += static_cast<int>(std::ceil(lockTitleLayout_.getHeight())) + m.gap / 2;
        lockReasonLayout_.draw(
            g, juce::Rectangle<float>(float(x), float(y), lockReasonLayout_.getWidth(), lockReasonLayout_.getHeight()));
    }
}

bool ExtensionLayerHost::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        if (onCloseRequested)
            onCloseRequested();
        return true;
    }
    return false;
}
} // namespace backlinedsp::ui::ext
