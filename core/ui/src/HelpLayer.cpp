#include "backlinedsp/ui/HelpLayer.h"

#include "backlinedsp/ui/rack/LayerAvoidLogic.h"

#include <algorithm>
#include <cmath>

namespace backlinedsp::ui
{
namespace
{
IRect toIRect(const juce::Rectangle<int>& r) noexcept
{
    return {r.getX(), r.getY(), r.getWidth(), r.getHeight()};
}

juce::Rectangle<int> fromIRect(const IRect& r) noexcept
{
    return {r.x, r.y, r.w, r.h};
}

/// La parte de `c` que se ve de verdad en `root`: su rectángulo recortado por todos sus ancestros (un contenido de
/// Viewport mide más que su ventana).
juce::Rectangle<int> visibleIn(juce::Component& root, juce::Component& c)
{
    auto r = c.getLocalBounds(); // en las coordenadas de `p`, que va subiendo hasta `root`
    const juce::Component* p = &c;
    while (p != &root && p->getParentComponent() != nullptr)
    {
        auto* parent = p->getParentComponent();
        r = (r + p->getPosition()).getIntersection(parent->getLocalBounds());
        p = parent;
    }
    return p == &root ? r : juce::Rectangle<int>(); // vacío si no cuelga de `root`
}

constexpr const char* kModeHint = "Modo ayuda: toca un control para ver qué hace. Toca «?» o pulsa Esc para salir.";

juce::TextLayout layoutText(const juce::String& text, const juce::Font& font, juce::Colour colour, float maxWidth)
{
    juce::AttributedString s;
    s.setJustification(juce::Justification::topLeft);
    s.setWordWrap(juce::AttributedString::byWord);
    s.append(text, font, colour);
    juce::TextLayout layout;
    layout.createLayout(s, maxWidth);
    return layout;
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// HelpButton
// ---------------------------------------------------------------------------------------------------------------------
void HelpButton::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto bounds = getLocalBounds().toFloat();
    const float radius = static_cast<float>(metrics().radiusCard);
    const bool on = isToggled();
    g.setColour(colour(on ? t.accent : t.surface3));
    g.fillRoundedRectangle(bounds, radius);
    if (!on)
    {
        const float w = static_cast<float>(std::max(1, finish().controlBorderPx));
        g.setColour(colour(controlBorder()));
        g.drawRoundedRectangle(bounds.reduced(w * 0.5f), radius, w);
        paintRelief(g, bounds, radius);
    }
    g.setColour(colour(on ? t.onAccent : t.fg));
    g.setFont(font(TypeRole::Heading));
    g.drawText("?", getLocalBounds(), juce::Justification::centred, false);
    if (hasKeyboardFocus(false))
        paintFocusRing(g, bounds, radius);
}

// ---------------------------------------------------------------------------------------------------------------------
// HelpLayer
// ---------------------------------------------------------------------------------------------------------------------
HelpLayer::HelpLayer(juce::Component& root) : root_(root)
{
    setInterceptsMouseClicks(false, false);
    setWantsKeyboardFocus(false);
    setTitle("Ayuda");
    root_.addChildComponent(*this);
}

HelpLayer::~HelpLayer() = default;

void HelpLayer::styleChanged()
{
    if (bubbleVisible() && owner_ != nullptr)
        layoutBubble(*owner_);
    applyBounds();
    repaint();
}

bool HelpLayer::isHelpButton(const juce::Component* c) const
{
    return button_ != nullptr && c != nullptr && (c == button_ || button_->isParentOf(c));
}

bool HelpLayer::overHelpButton(juce::Point<int> p) const
{
    if (button_ == nullptr || !button_->isVisible() || button_->getParentComponent() == nullptr)
        return false;
    return root_.getLocalArea(button_->getParentComponent(), button_->getBounds()).contains(p);
}

bool HelpLayer::helpButtonReachable() const
{
    if (button_ == nullptr)
        return true; // sin botón (pruebas sueltas) se sale sólo con Esc
    for (const juce::Component* c = button_; c != nullptr; c = c->getParentComponent())
    {
        if (!c->isVisible())
            return false;
        if (c == &root_)
            return true;
    }
    return false; // no cuelga de `root`
}

bool HelpLayer::keyPressed(const juce::KeyPress& key)
{
    if (suppressed_ || !mode_)
        return false;
    return key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey || key == juce::KeyPress::tabKey;
}

juce::Component* HelpLayer::probe(juce::Point<int> p)
{
    probing_ = true;
    auto* c = root_.getComponentAt(p);
    probing_ = false;
    return c;
}

bool HelpLayer::hitTest(int x, int y)
{
    if (suppressed_ || !mode_ || probing_ || !helpButtonReachable())
        return false;
    if (passThrough_ != nullptr && passThrough_->isVisible() &&
        root_.getLocalArea(passThrough_->getParentComponent(), passThrough_->getBounds()).contains(x, y))
        return false; // PÁNICO: el toque llega al botón
    return true;
}

void HelpLayer::setMode(bool on)
{
    if (mode_ == on)
        return;
    mode_ = on;
    hide();
    if (button_ != nullptr)
        button_->setToggled(on);
    setInterceptsMouseClicks(on, false);
    setWantsKeyboardFocus(on && !suppressed_); // WS-160 (H6): el teclado también queda en la capa
    applyBounds();
    if (on && !suppressed_ && isShowing())
        grabKeyboardFocus();
    repaint();
    if (onModeChanged)
        onModeChanged(on);
}

void HelpLayer::hide()
{
    if (bubbleText_.isEmpty() && owner_ == nullptr)
        return;
    bubbleText_.clear();
    bubbleRect_ = {};
    anchorLocal_ = {};
    avoidLocal_ = {};
    owner_ = nullptr;
    applyBounds();
    repaint();
}

void HelpLayer::showFor(juce::Component* target, std::optional<juce::Point<int>> rootPoint)
{
    if (suppressed_)
        return;
    auto* owner = help::ownerOf(target);
    if (owner == nullptr)
    {
        hide();
        return;
    }
    auto text = help::textFor(owner);
    juce::Rectangle<int> anchor;
    juce::Rectangle<int> avoidLocal;
    if (rootPoint.has_value())
        if (const auto* provider = dynamic_cast<const help::PointHelpProvider*>(owner))
            if (auto pointHelp = provider->helpAt(owner->getLocalPoint(&root_, *rootPoint)); pointHelp.has_value())
            {
                text = pointHelp->text;
                anchor = pointHelp->anchor;
                avoidLocal = pointHelp->avoid;
            }
    if (text.isEmpty())
    {
        hide();
        return;
    }
    if (owner == owner_.getComponent() && text == bubbleText_ && anchor == anchorLocal_ && avoidLocal == avoidLocal_ &&
        !bubbleRect_.isEmpty())
        return;
    bubbleText_ = text;
    anchorLocal_ = anchor;
    avoidLocal_ = avoidLocal;
    owner_ = owner;
    layoutBubble(*owner);
    applyBounds();
    repaint();
}

void HelpLayer::layoutBubble(juce::Component& owner)
{
    const int pad = metrics().gap + 2;
    const auto f = font(TypeRole::Body);
    const float em = f.getHeight();
    const int maxW = std::max(120, std::min(root_.getWidth() - 2 * pad, static_cast<int>(std::lround(em * 24.0f))));
    const auto layout = layoutText(bubbleText_, f, colour(tokens().fg), static_cast<float>(maxW - 2 * pad));
    const int w = std::min(maxW, static_cast<int>(std::ceil(layout.getWidth())) + 2 * pad);
    const int h = static_cast<int>(std::ceil(layout.getHeight())) + 2 * pad;

    auto anchor = visibleIn(root_, owner);
    if (!anchorLocal_.isEmpty())
    {
        const auto pointed = root_.getLocalArea(&owner, anchorLocal_).getIntersection(anchor);
        if (!pointed.isEmpty())
            anchor = pointed;
    }
    if (anchor.isEmpty())
        anchor = root_.getLocalArea(&owner, owner.getLocalBounds());
    std::vector<IRect> avoid;
    if (gapProvider_)
        if (const auto gap = gapProvider_(); gap.has_value() && !gap->isEmpty())
            avoid.push_back(toIRect(*gap));
    if (!avoidLocal_.isEmpty())
        if (const auto extra = root_.getLocalArea(&owner, avoidLocal_); !extra.isEmpty())
            avoid.push_back(toIRect(extra));
    bubbleRect_ = fromIRect(placeHelpBubble(toIRect(anchor), w, h, toIRect(root_.getLocalBounds()), avoid, 6));
}

juce::Rectangle<int> HelpLayer::modeHintRect() const
{
    const int pad = metrics().gap + 2;
    const auto f = font(TypeRole::BodyStrong);
    const auto text = juce::String::fromUTF8(kModeHint);
    const int maxW = std::max(160, root_.getWidth() - 4 * pad);
    const auto layout = layoutText(text, f, juce::Colour(), static_cast<float>(maxW - 2 * pad)) /* sólo mide */;
    const int w = std::min(maxW, static_cast<int>(std::ceil(layout.getWidth())) + 2 * pad);
    const int h = static_cast<int>(std::ceil(layout.getHeight())) + pad;
    juce::Rectangle<int> r((root_.getWidth() - w) / 2, root_.getHeight() - h - 2 * pad, w, h);
    if (gapProvider_)
        if (const auto gap = gapProvider_(); gap.has_value() && !gap->isEmpty())
            r = fromIRect(keepOutOf(toIRect(r), toIRect(*gap), 6, 0));
    return r;
}

void HelpLayer::applyBounds()
{
    const bool wantsVisible = !suppressed_ && (mode_ || bubbleVisible());
    if (suppressed_)
    {
        setVisible(false);
        return;
    }
    if (mode_)
        setBounds(root_.getLocalBounds());
    else if (bubbleVisible())
        setBounds(bubbleRect_);
    setVisible(wantsVisible);
    if (wantsVisible && root_.getNumChildComponents() > 0 &&
        root_.getChildComponent(root_.getNumChildComponents() - 1) != this)
        toFront(false);
}

void HelpLayer::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto origin = getPosition();
    const int pad = metrics().gap + 2;
    const float radius = static_cast<float>(metrics().radiusCard);

    if (mode_ && !bubbleVisible()) // el aviso se ve hasta el primer toque; luego manda la ayuda del control
    {
        const auto r = modeHintRect().translated(-origin.x, -origin.y).toFloat();
        const auto text = juce::String::fromUTF8(kModeHint);
        g.setColour(colour(t.accent));
        g.fillRoundedRectangle(r, radius);
        g.setColour(colour(t.onAccent));
        g.setFont(font(TypeRole::BodyStrong));
        g.drawFittedText(text, r.toNearestInt().reduced(pad, pad / 2), juce::Justification::centred, 3);
    }
    if (bubbleVisible() && !bubbleRect_.isEmpty())
    {
        const auto r = bubbleRect_.translated(-origin.x, -origin.y);
        const auto rf = r.toFloat();
        g.setColour(colour(t.surface3));
        g.fillRoundedRectangle(rf, radius);
        g.setColour(colour(t.lineStrong));
        g.drawRoundedRectangle(rf.reduced(0.5f), radius, 1.0f);
        const auto layout =
            layoutText(bubbleText_, font(TypeRole::Body), colour(t.fg), static_cast<float>(r.getWidth() - 2 * pad));
        layout.draw(g, r.reduced(pad).toFloat());
    }
}

void HelpLayer::mouseDown(const juce::MouseEvent& e)
{
    // Sólo llega aquí en modo ayuda (fuera de él la capa no recoge el ratón): no se ejecuta la acción del control.
    const auto p = root_.getLocalPoint(this, e.getPosition());
    auto* c = probe(p);
    if (isHelpButton(c) || overHelpButton(p))
    {
        if (onHelpButtonTapped)
            onHelpButtonTapped();
        else
            setMode(false);
        return;
    }
    showFor(c, p);
}

void HelpLayer::mouseDrag(const juce::MouseEvent& e)
{
    const auto p = root_.getLocalPoint(this, e.getPosition());
    showFor(probe(p), p);
}

void HelpLayer::mouseMove(const juce::MouseEvent& e)
{
    if (!e.source.isMouse())
        return;
    const auto p = root_.getLocalPoint(this, e.getPosition());
    showFor(probe(p), p);
}

void HelpLayer::mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&)
{
}
} // namespace backlinedsp::ui
