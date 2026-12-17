#include "backlinedsp/ui/MoreCard.h"

#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/Tr.h"

#include "backlinedsp/ui/rack/PluginLibraryLogic.h"

#include <algorithm>

namespace backlinedsp::ui
{
std::string moreTitleText(int hidden)
{
    return i18n::tr("app.plugin.more.title", {{"count", hidden}});
}

std::string morePositionsText(const std::vector<int>& positions)
{
    std::string out;
    for (std::size_t i = 0; i < positions.size(); ++i)
        out = i == 0 ? std::to_string(positions[i])
                     : i18n::tr("app.plugin.more.positions", {{"head", out}, {"next", positions[i]}});
    return out;
}

void MoreCard::setSummary(MoreSummary summary)
{
    help::set(*this, "rack.more-card");
    summary_ = std::move(summary);
    setTitle(tr("app.plugin.more.a11y",
                {{"title", moreTitleText(summary_.hidden)}, {"destination", destinationText().toStdString()}}));
    repaint();
}

juce::String MoreCard::destinationText() const
{
    return tr("app.plugin.more.destination"); // WS-114 (b): también con SHOW (la Cadena se abre en sólo lectura)
}

std::vector<MoreCard::Segment> MoreCard::detailSegments() const
{
    const auto& t = tokens();
    const auto caption = font(TypeRole::Caption);
    std::vector<Segment> out;
    const auto add = [&](bool hasIcon, Icon icon, std::uint32_t colour, juce::String text)
    {
        Segment s;
        s.hasIcon = hasIcon;
        s.icon = icon;
        s.colour = colour;
        s.text = std::move(text);
        s.width = (hasIcon ? lineOf(TypeRole::Caption) + 2 : 0) + textWidth(caption, s.text);
        out.push_back(std::move(s));
    };
    if (summary_.bypassed > 0)
        add(true, Icon::Bypass, t.bypassText, tr("app.plugin.more.bypassed", {{"count", summary_.bypassed}}));
    if (summary_.failed > 0)
        add(true, Icon::Error, t.dangerText, tr("app.plugin.more.failed", {{"count", summary_.failed}}));
    if (summary_.latencyMs > 0.0)
        add(false, Icon::Info, t.fg2, ws(formatMs(summary_.latencyMs)));
    if (!summary_.positions.empty())
        add(false, Icon::Info, t.fg2, ws(morePositionsText(summary_.positions)));
    return out;
}

int MoreCard::idealWidth() const
{
    const int pad = metrics().stripPad + 4;
    int w = pad + textWidth(font(TypeRole::BodyStrong), ws(moreTitleText(summary_.hidden)));
    for (const auto& s : detailSegments())
        w += 12 + s.width;
    w += 12 + textWidth(font(TypeRole::Caption), destinationText()) + 2 + lineOf(TypeRole::Caption) + pad;
    return w;
}

bool MoreCard::contentFits() const
{
    // Basta con el título, el destino y el chevron; el detalle se recorta por prioridad.
    const int pad = metrics().stripPad + 4;
    const int need = pad + textWidth(font(TypeRole::BodyStrong), ws(moreTitleText(summary_.hidden))) + 12 +
                     textWidth(font(TypeRole::Caption), destinationText()) + 2 + lineOf(TypeRole::Caption) + pad;
    return getWidth() >= need;
}

void MoreCard::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto bounds = getLocalBounds().toFloat();
    const float radius = static_cast<float>(metrics().radiusCard);
    g.setColour(colour(t.surface));
    g.fillRoundedRectangle(bounds, radius);

    // Borde de trazos `lineStrong`.
    juce::Path outline;
    outline.addRoundedRectangle(bounds.reduced(0.5f), radius);
    juce::Path dashed;
    const float dashes[] = {5.0f, 3.0f};
    juce::PathStrokeType(1.0f).createDashedStroke(dashed, outline, dashes, 2);
    g.setColour(colour(t.lineStrong));
    g.fillPath(dashed);

    const int pad = metrics().stripPad + 4;
    const int h = getHeight();
    const int line = lineOf(TypeRole::Caption);
    int x = pad;

    // Derecha: destino y chevron.
    const auto caption = font(TypeRole::Caption);
    const auto dest = destinationText();
    const int destW = textWidth(caption, dest);
    const int right = getWidth() - pad;
    const int chevronX = right - line;
    const int destX = chevronX - 2 - destW;
    drawIcon(g, Icon::ChevronRight,
             {static_cast<float>(chevronX), (static_cast<float>(h) - static_cast<float>(line)) * 0.5f,
              static_cast<float>(line), static_cast<float>(line)},
             colour(t.fg2));
    g.setColour(colour(t.fg2));
    g.setFont(caption);
    g.drawText(dest, destX, 0, destW, h, juce::Justification::centredLeft, false);

    // Título.
    const auto strong = font(TypeRole::BodyStrong);
    const auto title = ws(moreTitleText(summary_.hidden));
    const int titleW = textWidth(strong, title);
    g.setColour(colour(t.fg));
    g.setFont(strong);
    g.drawText(title, x, 0, titleW, h, juce::Justification::centredLeft, false);
    x += titleW;

    // Detalle: entra mientras quepa antes del destino; las últimas partes (posiciones, latencia) son las primeras en
    // caer.
    for (const auto& s : detailSegments())
    {
        const int need = 12 + s.width;
        if (x + need > destX - 12)
            break;
        x += 12;
        if (s.hasIcon)
        {
            drawIcon(g, s.icon,
                     {static_cast<float>(x), (static_cast<float>(h) - static_cast<float>(line)) * 0.5f,
                      static_cast<float>(line), static_cast<float>(line)},
                     colour(s.colour));
            x += line + 2;
        }
        g.setColour(colour(s.hasIcon ? s.colour : t.fg2));
        g.setFont(caption);
        const int tw = s.width - (s.hasIcon ? line + 2 : 0);
        g.drawText(s.text, x, 0, tw, h, juce::Justification::centredLeft, false);
        x += tw;
    }
    if (hasKeyboardFocus(false))
        paintFocusRing(g, bounds, radius);
}

void MoreCard::activate()
{
    if (onActivate)
        onActivate();
}

void MoreCard::mouseUp(const juce::MouseEvent& e)
{
    if (getLocalBounds().contains(e.getPosition()) && !e.mods.isPopupMenu())
        activate();
}

bool MoreCard::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        activate();
        return true;
    }
    return false;
}

std::unique_ptr<juce::AccessibilityHandler> MoreCard::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(
        *this, juce::AccessibilityRole::button,
        juce::AccessibilityActions().addAction(juce::AccessibilityActionType::press, [this] { activate(); }));
}
} // namespace backlinedsp::ui
