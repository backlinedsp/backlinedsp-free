#include "backlinedsp/ui/SoloIndicator.h"

#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/Tr.h"

#include <algorithm>

namespace backlinedsp::ui
{
namespace
{
int iconSideFor(int ctl)
{
    return std::clamp(ctl / 2, 16, 24);
}
} // namespace

SoloIndicator::SoloIndicator()
{
    setWantsKeyboardFocus(true);
    setTitle(ui::tr("app.shell.solo.a11y"));
    help::set(*this, "topbar.solo-pa");
}

void SoloIndicator::setChip(const listen::SoloChip& chip)
{
    if (chip.visible == chip_.visible && chip.onListen == chip_.onListen && chip.text == chip_.text &&
        chip.accessibleName == chip_.accessibleName && chip.channels == chip_.channels)
        return;
    chip_ = chip;
    text_ = juce::String::fromUTF8(chip.text.c_str());
    if (chip.visible)
    {
        setTitle(juce::String::fromUTF8(chip.accessibleName.c_str()));
        help::set(*this, chip.onListen ? "topbar.solo-listen" : "topbar.solo-pa");
    }
    repaint();
}

int SoloIndicator::idealWidth() const
{
    if (!chip_.visible)
        return 0;
    const int pad = metrics().gap + 4;
    const int side = iconSideFor(metrics().ctl);
    const auto strong = font(TypeRole::BodyStrong);
    // WS-253 (ronda 7, C-N1): el indicador no pide más que el rótulo de referencia (el nombre de un canal de unos 10
    // glifos anchos); un nombre más ancho se recorta con «…» (el nombre entero va en el nombre accesible). Así el
    // mínimo de la ventana tiene un peor caso acotado y la letra normal no lo sube.
    const int natural = textWidth(strong, text_) + 2;
    // Rótulo de referencia: el nombre de diez «M» en las dos formas (escucha y PA); pide el más ancho de los dos.
    const std::string wideName(10, 'M');
    const int widest =
        std::max(textWidth(strong, juce::String::fromUTF8(listen::chipText(false, 1, wideName).c_str())),
                 textWidth(strong, juce::String::fromUTF8(listen::chipText(true, 1, wideName).c_str()))) +
        2;
    return std::max(kMinWidth, 2 * pad + side + 4 + std::min(natural, widest));
}

int SoloIndicator::minWidth() const
{
    if (!chip_.visible)
        return 0;
    const int pad = metrics().gap + 4;
    const int side = iconSideFor(metrics().ctl);
    juce::String floorText = text_;
    if (chip_.count == 1 && chip_.channel.size() > static_cast<std::size_t>(kNameFloorChars) + 1)
    {
        // El suelo se mide con «M» (un glifo ancho): el nombre real enseña tantas letras como quepan en ese ancho.
        // El rótulo lo compone la lógica con un nombre de «M» seguidas de «…»; aquí no se busca nada en el texto.
        const auto floorName = std::string(kNameFloorChars, 'M') + "\xe2\x80\xa6";
        floorText = juce::String::fromUTF8(listen::chipText(chip_.onListen, 1, floorName).c_str());
    }
    const int floorW = std::max(kMinWidth, 2 * pad + side + 4 + textWidth(font(TypeRole::BodyStrong), floorText) + 2);
    return std::min(floorW, idealWidth());
}

bool SoloIndicator::textFits() const
{
    return textWidth(font(TypeRole::BodyStrong), text_) + 2 <= textAreaWidth();
}

int SoloIndicator::textAreaWidth() const
{
    const int pad = metrics().gap + 4;
    return std::max(0, getWidth() - 2 * pad - iconSideFor(metrics().ctl) - 4);
}

bool SoloIndicator::contentFits() const
{
    return getWidth() >= minWidth(); // lo recortado con «…» hasta el suelo es lo pactado (ronda 7b)
}

juce::Rectangle<float> SoloIndicator::badgeRect() const
{
    // La zona pulsable es todo el componente (alto de la barra); la insignia visible es más baja y se centra.
    const int h = std::min(getHeight(), lineOf(TypeRole::BodyStrong) + 12);
    return getLocalBounds().withSizeKeepingCentre(getWidth(), h).toFloat();
}

void SoloIndicator::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto badge = badgeRect();
    const float radius = std::min(static_cast<float>(metrics().radiusCard), badge.getHeight() * 0.5f);
    const std::uint32_t fill = chip_.onListen ? t.accent : t.dangerFill;
    const std::uint32_t ink = chip_.onListen ? t.onAccent : t.onDanger;

    g.setColour(colour(fill));
    g.fillRoundedRectangle(badge, radius);
    if (pressed_)
    {
        g.setColour(colour(ink).withAlpha(0.18f));
        g.fillRoundedRectangle(badge, radius);
    }

    const int side = iconSideFor(metrics().ctl);
    const auto f = font(TypeRole::BodyStrong);
    const int tw = std::min(textWidth(f, text_) + 2, textAreaWidth());
    const int total = side + 4 + tw;
    const int x = std::max(0, (getWidth() - total) / 2);
    const auto iconBox =
        juce::Rectangle<float>(static_cast<float>(x), badge.getCentreY() - static_cast<float>(side) * 0.5f,
                               static_cast<float>(side), static_cast<float>(side));
    drawIcon(g, chip_.onListen ? Icon::Headphones : Icon::Warning, iconBox, colour(ink));
    g.setColour(colour(ink));
    g.setFont(f);
    g.drawText(text_, x + side + 4, 0, tw, getHeight(), juce::Justification::centredLeft, true);

    if (hasKeyboardFocus(false))
        paintFocusRing(g, badge, radius);
}

void SoloIndicator::mouseDown(const juce::MouseEvent&)
{
    pressed_ = true;
    repaint();
}

void SoloIndicator::mouseUp(const juce::MouseEvent& e)
{
    const bool fire = pressed_ && getLocalBounds().contains(e.getPosition());
    pressed_ = false;
    repaint();
    if (fire && onClick)
        onClick();
}

bool SoloIndicator::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        if (onClick)
            onClick();
        return true;
    }
    return false;
}

std::unique_ptr<juce::AccessibilityHandler> SoloIndicator::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(
        *this, juce::AccessibilityRole::button,
        juce::AccessibilityActions().addAction(juce::AccessibilityActionType::press,
                                               [this]
                                               {
                                                   if (onClick)
                                                       onClick();
                                               }));
}
} // namespace backlinedsp::ui
