#include "backlinedsp/ui/LibraryCard.h"

#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/rack/PluginLibraryLogic.h"

#include <algorithm>
#include <cmath>

namespace backlinedsp::ui
{
namespace
{
constexpr int kGapToText = 10;
constexpr int kStripeWidth = 3;
} // namespace

void LibraryCard::setModel(LibraryCardModel model)
{
    model_ = std::move(model);
    setTitle(ws(model_.name));
    setDescription(ws(model_.meta));
    repaint();
}

void LibraryCard::setShowMode(bool show)
{
    showMode_ = show;
}

void LibraryCard::setDragging(bool dragging)
{
    if (dragging_ == dragging)
        return;
    dragging_ = dragging;
    repaint();
}

LibraryCard::Layout LibraryCard::layout() const
{
    const auto& m = metrics();
    const int w = getWidth();
    const int h = getHeight();
    const int glyph = m.glyphFull;
    const int pad = (heightFor(m) - glyph) / 2;
    Layout l;
    const int starSide = std::max(m.ctl, 44);
    l.star = {w - pad - starSide, (h - starSide) / 2, starSide, starSide};
    const auto small = font(TypeRole::Caption);
    const int latencyW = std::max(textWidth(small, "00,0 ms"), textWidth(small, tr("app.library.card.exceeds"))) + 4;
    l.latency = {l.star.getX() - kGapToText / 2 - latencyW, 0, latencyW, h};

    const auto place = [&](int boxW, Layout& out)
    {
        out.box = {pad, (h - glyph) / 2, boxW, glyph};
        const int textX = out.box.getRight() + kGapToText;
        out.text = {textX, 0, std::max(0, l.latency.getX() - kGapToText / 2 - textX), h};
    };
    l.thumbnail = false;
    place(glyph, l);
    if (model_.thumbnail.isValid())
    {
        Layout withThumb = l;
        place(m.thumbWidth, withThumb);
        if (withThumb.text.getWidth() >= m.textMin)
        {
            withThumb.thumbnail = true;
            return withThumb;
        }
    }
    return l;
}

void LibraryCard::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto& m = metrics();
    const auto bounds = getLocalBounds().toFloat();
    const float radius = static_cast<float>(m.radiusCard);
    const auto l = layout();

    g.setColour(colour(model_.selected ? t.accentTint : t.surface2));
    g.fillRoundedRectangle(bounds, radius);
    g.setColour(colour(model_.selected ? t.accent : t.line));
    g.drawRoundedRectangle(bounds.reduced(0.5f), radius, model_.selected ? 2.0f : 1.0f);

    // Caja de identidad: miniatura 4:3 recortada al centro o glifo de dos letras con el color de la familia.
    const auto boxF = l.box.toFloat();
    const auto family = colour(familyColour(themeMode(), model_.family));
    if (l.thumbnail)
    {
        juce::Graphics::ScopedSaveState state(g);
        juce::Path clip;
        clip.addRoundedRectangle(boxF, radius);
        g.reduceClipRegion(clip);
        g.setColour(colour(t.surface3));
        g.fillRect(l.box);
        const auto& img = model_.thumbnail;
        const float boxAspect = static_cast<float>(l.box.getWidth()) / static_cast<float>(l.box.getHeight());
        const float imgAspect = static_cast<float>(img.getWidth()) / static_cast<float>(img.getHeight());
        int sw = img.getWidth(), sh = img.getHeight(), sx = 0, sy = 0;
        if (imgAspect > boxAspect)
        {
            sw = static_cast<int>(std::lround(static_cast<float>(sh) * boxAspect));
            sx = (img.getWidth() - sw) / 2;
        }
        else
        {
            sh = static_cast<int>(std::lround(static_cast<float>(sw) / boxAspect));
            sy = (img.getHeight() - sh) / 2;
        }
        g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
        g.drawImage(img, l.box.getX(), l.box.getY(), l.box.getWidth(), l.box.getHeight(), sx, sy, sw, sh);
        g.setColour(family);
        g.fillRect(l.box.getX(), l.box.getY(), kStripeWidth, l.box.getHeight());
    }
    else
    {
        g.setColour(family);
        g.fillRoundedRectangle(boxF, radius);
        if (themeMode() == ThemeMode::Light)
        {
            g.setColour(colour(t.lineStrong));
            g.drawRoundedRectangle(boxF.reduced(0.5f), radius, 1.0f);
        }
        const int side = std::min(l.box.getWidth(), l.box.getHeight());
        const float em = std::max(11.0f, std::floor(0.3f * static_cast<float>(side) + 0.5f));
        g.setColour(colour(kFillInk));
        g.setFont(FontRegistry::instance().fontForEm(em, true, false));
        g.drawText(ws(glyphText(model_.name, model_.vendor)), l.box, juce::Justification::centred, false);
    }

    // Nombre y meta («fabricante · familia», con el formato si cabe).
    const auto strong = font(TypeRole::BodyStrong);
    const auto small = font(TypeRole::Caption);
    const int lineName = lineOf(TypeRole::BodyStrong);
    const int lineMeta = lineOf(TypeRole::Caption);
    const int top = (getHeight() - lineName - lineMeta) / 2;
    g.setColour(colour(t.fg));
    g.setFont(strong);
    g.drawText(ws(model_.name), l.text.getX(), top, l.text.getWidth(), lineName, juce::Justification::centredLeft,
               true);
    auto meta = ws(model_.meta);
    if (!model_.format.empty())
    {
        const auto withFormat = meta + ws(" \xC2\xB7 ") + ws(model_.format);
        if (textWidth(small, withFormat) <= l.text.getWidth())
            meta = withFormat;
    }
    g.setColour(colour(t.fg2));
    g.setFont(small);
    g.drawText(meta, l.text.getX(), top + lineName, l.text.getWidth(), lineMeta, juce::Justification::centredLeft,
               true);

    // Latencia a la derecha: «?» si no se midió; con «excede» (texto y `accentText`) si ella sola pasa del presupuesto.
    const juce::String latency = model_.latencyMs < 0.0 ? juce::String("?") : ws(formatMs(model_.latencyMs));
    const int latTop = model_.exceeds ? (getHeight() - 2 * lineMeta) / 2 : (getHeight() - lineMeta) / 2;
    g.setFont(small);
    g.setColour(colour(model_.exceeds ? t.accentText : t.fg2));
    g.drawText(latency, l.latency.getX(), latTop, l.latency.getWidth(), lineMeta, juce::Justification::centredRight,
               false);
    if (model_.exceeds)
        g.drawText(tr("app.library.card.exceeds"), l.latency.getX(), latTop + lineMeta, l.latency.getWidth(), lineMeta,
                   juce::Justification::centredRight, false);

    // Estrella: relleno = favorito, contorno = no (no se codifica sólo por color).
    const float side = static_cast<float>(std::min(l.star.getWidth(), l.star.getHeight())) * 0.5f;
    drawIcon(g, model_.favorite ? Icon::StarFilled : Icon::Star, l.star.toFloat().withSizeKeepingCentre(side, side),
             colour(model_.favorite ? t.accent : t.fg2));

    if (hasKeyboardFocus(false))
        paintFocusRing(g, bounds, radius);
}

void LibraryCard::paintOverChildren(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto bounds = getLocalBounds().toFloat();
    const float radius = static_cast<float>(metrics().radiusCard);
    if (dragging_)
    {
        g.setColour(colour(t.surface));
        g.fillRoundedRectangle(bounds, radius);
        juce::Path outline;
        outline.addRoundedRectangle(bounds.reduced(1.0f), radius);
        juce::Path dashed;
        const float dashes[] = {6.0f, 4.0f};
        juce::PathStrokeType(1.5f).createDashedStroke(dashed, outline, dashes, 2);
        g.setColour(colour(t.lineStrong));
        g.fillPath(dashed);
    }
    else if (armed_)
    {
        g.setColour(colour(t.accent));
        g.drawRoundedRectangle(bounds.reduced(1.0f), radius, 2.0f);
    }
}

void LibraryCard::mouseDown(const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    pressed_ = true;
    dragStarted_ = false;
    armed_ = false;
    onStar_ = layout().star.contains(e.getPosition());
    touchLike_ = e.source.isTouch() || density() == Density::Touch;
    if (touchLike_ && !onStar_)
        startTimer(kArmMs);
}

void LibraryCard::timerCallback()
{
    stopTimer();
    if (!pressed_ || dragStarted_)
        return;
    armed_ = true; // «vibración» visual: el borde se marca y el siguiente movimiento ya es arrastre
    repaint();
}

void LibraryCard::mouseDrag(const juce::MouseEvent& e)
{
    if (!pressed_ || dragStarted_ || onStar_)
        return;
    if (e.getDistanceFromDragStart() < kDragThreshold)
        return;
    if (touchLike_ && !armed_)
    {
        // Se movió antes de los 300 ms: es desplazar la lista, ni arrastre ni toque.
        pressed_ = false;
        stopTimer();
        return;
    }
    stopTimer();
    pressed_ = false;
    dragStarted_ = true;
    if (showMode_)
    {
        if (onDragBlocked)
            onDragBlocked();
        return;
    }
    if (onDragStart)
        onDragStart(e);
}

void LibraryCard::mouseUp(const juce::MouseEvent& e)
{
    stopTimer();
    const bool fire = pressed_ && !dragStarted_ && getLocalBounds().contains(e.getPosition());
    const bool star = onStar_;
    pressed_ = false;
    dragStarted_ = false;
    if (armed_)
    {
        armed_ = false;
        repaint();
    }
    if (!fire)
        return;
    if (star)
    {
        if (onToggleFavorite)
            onToggleFavorite();
    }
    else if (onSelect)
        onSelect();
}

bool LibraryCard::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        if (onSelect)
            onSelect();
        return true;
    }
    return false;
}

std::unique_ptr<juce::AccessibilityHandler> LibraryCard::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(
        *this, juce::AccessibilityRole::button,
        juce::AccessibilityActions().addAction(juce::AccessibilityActionType::press,
                                               [this]
                                               {
                                                   if (onSelect)
                                                       onSelect();
                                               }));
}
} // namespace backlinedsp::ui
