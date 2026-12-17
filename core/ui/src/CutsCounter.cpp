#include "backlinedsp/ui/CutsCounter.h"

#include "backlinedsp/ui/IconData.h"
#include "backlinedsp/ui/Icons.h"

#include <algorithm>

namespace backlinedsp::ui
{
namespace
{
int iconSideFor(int ctl)
{
    return std::clamp(ctl / 2, 16, 24);
}

constexpr int kIconGap = 4;  ///< entre un icono y su texto
constexpr int kPartGap = 8;  ///< entre las dos partes en «7 · 3»
constexpr int kSepGapPx = 2; ///< holgura alrededor del « · »
constexpr const char* kSeparator = " \xc2\xb7 ";

/// WS-253 (ronda 6, N11): el icono de los AVISOS, una campana. Su forma no se parece a ninguno de los del contador de
/// cortes (triángulo de aviso, comprobación): en el rótulo corto «7 · 3» cada parte lleva el suyo y no se distinguen
/// sólo por el color. Es un trazo de la rejilla de 24 px de los iconos del sistema (no se añade a `Icon`: el remoto web
/// comparte esa tabla). Lo usa también cualquier otro sitio que hable de «Avisos» con un icono.
void drawAlertsBell(juce::Graphics& g, juce::Rectangle<float> bounds, juce::Colour colour)
{
    static const juce::Path path = juce::Drawable::parseSVGPath(
        "M5.5 17.5h13c-1.5-1.3-2-2.6-2-4.5V10a4.5 4.5 0 0 0-9 0v3c0 1.9-0.5 3.2-2 4.5ZM10 20.5a2.2 2.2 0 0 0 4 0");
    const float side = std::min(bounds.getWidth(), bounds.getHeight());
    if (side <= 0.0f)
        return;
    const auto transform = juce::AffineTransform::scale(side / kIconGrid)
                               .translated(bounds.getCentreX() - side * 0.5f, bounds.getCentreY() - side * 0.5f);
    g.setColour(colour);
    g.strokePath(path, juce::PathStrokeType(kIconStroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded),
                 transform);
}
} // namespace

CutsCounter::CutsCounter()
{
    setWantsKeyboardFocus(true);
    text_ = juce::String::fromUTF8(cuts::counterText(0).c_str());
    setTitle(juce::String::fromUTF8(cuts::counterAccessibleName(CutsSummary{}, false).c_str()));
}

void CutsCounter::setSummary(const CutsSummary& summary, std::int64_t nowWallMs)
{
    summary_ = summary;
    nowMs_ = nowWallMs;
    refresh();
}

void CutsCounter::tick(std::int64_t nowWallMs)
{
    nowMs_ = nowWallMs;
    refresh();
}

void CutsCounter::setOpen(bool open)
{
    if (open_ == open)
        return;
    open_ = open;
    updateTitle();
    repaint();
}

void CutsCounter::updateTitle()
{
    const auto name = juce::String::fromUTF8(indicator::accessibleName(cutsVisible_, summary_, alerts_, open_).c_str());
    if (getTitle() != name)
        setTitle(name);
}

void CutsCounter::refresh()
{
    const auto look = cuts::counterLook(summary_, nowMs_);
    const auto text = juce::String::fromUTF8(cuts::counterText(summary_.total).c_str());
    updateTitle();
    if (look == look_ && text == text_)
        return;
    look_ = look;
    text_ = text;
    repaint();
}

void CutsCounter::setAlerts(const AlertsState& alerts)
{
    if (alerts == alerts_)
        return;
    alerts_ = alerts;
    updateTitle();
    repaint();
}

void CutsCounter::setCutsVisible(bool visible)
{
    if (cutsVisible_ == visible)
        return;
    cutsVisible_ = visible;
    updateTitle();
    repaint();
}

void CutsCounter::setLevel(IndicatorLevel level)
{
    if (level_ == level)
        return;
    level_ = level;
    repaint();
}

indicator::Label CutsCounter::label() const
{
    return indicator::labelFor(cutsVisible_, summary_.total, alerts_, level_);
}

bool CutsCounter::filled() const noexcept
{
    return (cutsVisible_ && look_ == cuts::CounterLook::Recent) || alerts_.look == AlertsLook::Red;
}

/// Ancho del contenido (sin relleno) en un nivel. `reserve`: la parte de avisos mide como su texto más ancho posible.
int CutsCounter::needFor(IndicatorLevel level, bool reserve) const
{
    const int side = iconSideFor(metrics().ctl);
    const auto strong = font(TypeRole::BodyStrong);
    const auto label = indicator::labelFor(cutsVisible_, summary_.total, alerts_, level);
    const auto width = [&](const std::string& text)
    { return textWidth(strong, juce::String::fromUTF8(text.c_str())) + 2; };
    // Con `reserve` los DOS números reservan sitio para dos cifras («99 cortes», «99 avisos»): el ancho no baila de 0 a
    // 99 cortes ni de 1 a 99 avisos (a partir de ahí, sí: es raro y el número ya dice que algo va mal).
    const auto cutsShown = [&]() -> std::string
    {
        if (reserve && !label.cuts.empty() && summary_.total < 100)
            return level == IndicatorLevel::Full ? cuts::counterText(99) : std::string("99");
        return label.cuts;
    }();
    switch (level)
    {
    case IndicatorLevel::Full:
    {
        int w = side + kIconGap;
        if (!label.cuts.empty())
            w += width(cutsShown);
        if (!label.alerts.empty())
        {
            if (!label.cuts.empty())
                w += width(kSeparator) + 2 * kSepGapPx;
            w += width(reserve && label.hasAlerts ? indicator::alertsReserve(level) : label.alerts);
        }
        return w;
    }
    case IndicatorLevel::Short:
    {
        int w = 0;
        int parts = 0;
        if (!label.cuts.empty())
        {
            w += side + 3 + width(cutsShown);
            ++parts;
        }
        if (label.hasAlerts)
        {
            w += side + 3 + width(reserve ? indicator::alertsReserve(level) : label.alerts);
            ++parts;
        }
        return parts == 0 ? side : w + (parts - 1) * kPartGap;
    }
    case IndicatorLevel::Badge:
        return side;
    }
    return side;
}

/// Ancho de la caja de la insignia (número de cortes o de avisos) del nivel `Badge`.
int CutsCounter::badgeBoxWidth() const
{
    const auto label = indicator::labelFor(cutsVisible_, summary_.total, alerts_, IndicatorLevel::Badge);
    if (label.badge.empty())
        return 0;
    const int bh = lineOf(TypeRole::Caption) + 2;
    return std::max(bh, textWidth(font(TypeRole::Caption), juce::String::fromUTF8(label.badge.c_str())) + 8);
}

int CutsCounter::widthFor(IndicatorLevel level) const
{
    const int ctl = metrics().ctl;
    // WS-253 (ronda 7, O-N1): el icono con insignia crece lo justo cuando el número es de tres cifras o «999+» (la caja
    // del número roza el icono, no lo tapa ni se sale); hasta dos cifras es el ancho de siempre.
    if (level == IndicatorLevel::Badge)
    {
        const auto label = indicator::labelFor(cutsVisible_, summary_.total, alerts_, IndicatorLevel::Badge);
        const int grown = label.badge.size() > 2 ? iconSideFor(ctl) + badgeBoxWidth() - 4 : 0; // 3 o más caracteres
        return std::max({ctl, 2 * metrics().gap + needFor(level, true), grown});
    }
    if (level == IndicatorLevel::Full)
        return std::max(kMinWidth, 2 * (metrics().gap + 4) + needFor(level, true));
    return std::max(ctl, 2 * metrics().gap + needFor(level, true));
}

int CutsCounter::idealWidth() const
{
    return widthFor(IndicatorLevel::Full);
}

bool CutsCounter::contentFits() const
{
    const int pad = level_ == IndicatorLevel::Full ? metrics().gap + 4 : metrics().gap;
    return level_ == IndicatorLevel::Badge ? getWidth() >= widthFor(IndicatorLevel::Badge)
                                           : needFor(level_, false) <= getWidth() - 2 * pad;
}

juce::Rectangle<float> CutsCounter::badgeRect() const
{
    // La zona pulsable es todo el componente (alto de la barra); la insignia visible es más baja y se centra.
    const int h = std::min(getHeight(), lineOf(TypeRole::BodyStrong) + 12);
    return getLocalBounds().withSizeKeepingCentre(getWidth(), h).toFloat();
}

void CutsCounter::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto badge = badgeRect();
    const float radius = std::min(static_cast<float>(metrics().radiusCard), badge.getHeight() * 0.5f);
    const bool filledNow = filled();
    const bool cutsOld = cutsVisible_ && look_ == cuts::CounterLook::Old;

    if (filledNow)
    {
        g.setColour(colour(t.dangerFill));
        g.fillRoundedRectangle(badge, radius);
    }
    else if (pressed_ || open_)
    {
        g.setColour(colour(t.surface2));
        g.fillRoundedRectangle(badge, radius);
    }

    if (!filledNow) // WS-180 (a): caja con borde de 1 px, como el contador «CORTES» de la dirección A
    {
        g.setColour(colour(cutsOld ? t.dangerText : t.line));
        g.drawRoundedRectangle(badge.reduced(0.5f), radius, 1.0f);
    }

    // Tintas: sobre el relleno rojo todo va en `onDanger`; si no, cada parte la suya (cortes: calma / antiguos; avisos:
    // ámbar).
    std::uint32_t cutsInk = t.onDanger;
    if (!filledNow)
        cutsInk = look_ == cuts::CounterLook::Old ? t.dangerText : t.fg3;
    const bool anyAlerts = alerts_.look != AlertsLook::Off && alerts_.count > 0;
    const std::uint32_t alertsInk = filledNow ? t.onDanger : (anyAlerts ? t.bypassText : t.fg3);
    const bool cutsWorry = cutsVisible_ && look_ != cuts::CounterLook::Zero;
    const std::uint32_t cutsIconInk = filledNow ? t.onDanger : (cutsWorry ? cutsInk : t.okText);

    // El icono del peor estado (Full e icono con insignia): fallo vigente, cortes, avisos, calma o nada que contar.
    Icon worstIcon = Icon::Info; // sólo se usa con `idleBell == false`
    bool idleBell = true;        // WS-258 (D1): nada que contar -> la campana gris (antes, la «i»)
    std::uint32_t worstInk = t.fg3;
    if (alerts_.look == AlertsLook::Red)
    {
        worstIcon = Icon::Error;
        idleBell = false;
        worstInk = filledNow ? t.onDanger : t.dangerText;
    }
    else if (cutsWorry)
    {
        worstIcon = Icon::Warning;
        idleBell = false;
        worstInk = cutsIconInk;
    }
    else if (anyAlerts)
    {
        worstIcon = Icon::Warning;
        idleBell = false;
        worstInk = alertsInk;
    }
    else if (cutsVisible_)
    {
        worstIcon = Icon::Check;
        idleBell = false;
        worstInk = cutsIconInk;
    }

    idleIcon_ = IdleIcon::None;
    const int side = iconSideFor(metrics().ctl);
    const auto label = indicator::labelFor(cutsVisible_, summary_.total, alerts_, level_);
    const bool strongText = filledNow || anyAlerts || look_ != cuts::CounterLook::Zero;
    const auto f = font(strongText ? TypeRole::BodyStrong : TypeRole::Body);
    const auto drawIconAt = [&](Icon icon, int x, std::uint32_t ink)
    {
        drawIcon(g, icon,
                 juce::Rectangle<float>(static_cast<float>(x), badge.getCentreY() - static_cast<float>(side) * 0.5f,
                                        static_cast<float>(side), static_cast<float>(side)),
                 colour(ink));
    };
    // Una forma de `indicator::Glyph` (N11, N12): la campana es propia, las demás son iconos del sistema.
    const auto drawGlyphAt = [&](indicator::Glyph glyph, int x, std::uint32_t ink)
    {
        if (glyph == indicator::Glyph::Bell)
            drawAlertsBell(g,
                           juce::Rectangle<float>(static_cast<float>(x),
                                                  badge.getCentreY() - static_cast<float>(side) * 0.5f,
                                                  static_cast<float>(side), static_cast<float>(side)),
                           colour(ink));
        else
            drawIconAt(glyph == indicator::Glyph::Warning ? Icon::Warning : Icon::Check, x, ink);
    };
    // Dibuja el texto en `x` y devuelve su ancho.
    const auto drawTextAt = [&](const std::string& text, int x, std::uint32_t ink) -> int
    {
        const auto str = juce::String::fromUTF8(text.c_str());
        const int w = textWidth(f, str) + 2;
        g.setColour(colour(ink));
        g.setFont(f);
        g.drawText(str, x, 0, w, getHeight(), juce::Justification::centredLeft, false);
        return w;
    };

    if (level_ == IndicatorLevel::Full)
    {
        // Un icono (el del peor estado) y «7 cortes · 3 avisos»: cada parte en su tinta.
        int x = std::max(0, (getWidth() - needFor(level_, false)) / 2);
        if (idleBell)
        {
            idleIcon_ = IdleIcon::Bell;
            drawGlyphAt(indicator::idleGlyph(), x, worstInk);
        }
        else
            drawIconAt(worstIcon, x, worstInk);
        x += side + kIconGap;
        if (!label.cuts.empty())
            x += drawTextAt(label.cuts, x, cutsInk);
        if (!label.alerts.empty())
        {
            if (!label.cuts.empty())
            {
                x += kSepGapPx;
                x += drawTextAt(kSeparator, x, filledNow ? t.onDanger : t.fg3) + kSepGapPx;
            }
            drawTextAt(label.alerts, x, alertsInk);
        }
    }
    else if (level_ == IndicatorLevel::Short)
    {
        // «7 · 3»: un icono y un número por parte.
        int x = std::max(0, (getWidth() - needFor(level_, false)) / 2);
        if (label.cuts.empty() && !label.hasAlerts)
        {
            idleIcon_ = IdleIcon::Bell;
            drawGlyphAt(indicator::idleGlyph(), x, t.fg3);
        }
        if (!label.cuts.empty())
        {
            drawGlyphAt(indicator::cutsGlyph(cutsWorry), x, cutsIconInk);
            x += side + 3;
            x += drawTextAt(label.cuts, x, cutsInk) + kPartGap;
        }
        if (label.hasAlerts)
        {
            // N11: los avisos llevan su propio icono (la campana), distinto en FORMA del de los cortes.
            drawGlyphAt(indicator::alertsGlyph(), x, alertsInk);
            drawTextAt(label.alerts, x + side + 3, alertsInk);
        }
    }
    else
    {
        // N12: icono con insignia. La insignia enseña el número de CORTES con el icono de los cortes; los avisos se
        // marcan con un punto sin número (forma) y con el color (ámbar, o el relleno rojo de todo el indicador). Sin
        // cortes que contar pero con avisos, la insignia es la cuenta de avisos y el icono la campana.
        const int boxW = badgeBoxWidth();
        const int boxX = std::max(0, getWidth() - boxW - 1);
        int iconX = std::max(1, (getWidth() - side) / 2 - (label.badge.empty() ? 0 : 4));
        if (boxW > 0)
            iconX = std::max(1, std::min(iconX, boxX + 6 - side)); // la caja del número roza el icono, no lo tapa
        const juce::Rectangle<float> iconBox(static_cast<float>(iconX),
                                             badge.getCentreY() - static_cast<float>(side) * 0.5f,
                                             static_cast<float>(side), static_cast<float>(side));
        if (label.badgeOf == indicator::BadgeOf::Alerts)
            drawGlyphAt(indicator::badgeGlyph(label.badgeOf, cutsWorry), iconX, filledNow ? t.onDanger : t.bypassText);
        else if (label.badgeOf == indicator::BadgeOf::Cuts)
            drawGlyphAt(indicator::badgeGlyph(label.badgeOf, cutsWorry), iconX,
                        filledNow ? t.onDanger : (label.alertsMark ? t.bypassText : cutsIconInk));
        else
        {
            if (idleBell)
            {
                idleIcon_ = IdleIcon::Bell;
                drawGlyphAt(indicator::idleGlyph(), iconX, worstInk);
            }
            else
                drawIconAt(worstIcon, iconX, worstInk);
        }
        if (label.alertsMark)
        {
            const float d = std::max(6.0f, static_cast<float>(side) * 0.34f);
            const juce::Rectangle<float> ring(iconBox.getRight() - d * 0.75f, iconBox.getBottom() - d * 0.75f, d, d);
            g.setColour(colour(filledNow ? t.dangerFill : t.surface));
            g.fillEllipse(ring.expanded(1.5f));
            g.setColour(colour(filledNow ? t.onDanger : t.bypassText));
            g.fillEllipse(ring);
        }
        if (!label.badge.empty())
        {
            const auto cap = font(TypeRole::Caption);
            const auto str = juce::String::fromUTF8(label.badge.c_str());
            const int bh = lineOf(TypeRole::Caption) + 2;
            const int bw = boxW;
            // En la esquina de arriba a la derecha, rozando el icono (que se corre un poco a la izquierda): no lo tapa.
            const int bx = boxX;
            const juce::Rectangle<int> box(bx, std::max(0, static_cast<int>(badge.getY()) - 2), bw, bh);
            g.setColour(colour(t.fg));
            g.fillRoundedRectangle(box.toFloat(), static_cast<float>(bh) * 0.5f);
            g.setColour(colour(t.bg));
            g.setFont(cap);
            g.drawText(str, box, juce::Justification::centred, false);
        }
    }

    if (hasKeyboardFocus(false))
        paintFocusRing(g, badge, radius);
}

void CutsCounter::mouseDown(const juce::MouseEvent&)
{
    pressed_ = true;
    repaint();
}

void CutsCounter::mouseUp(const juce::MouseEvent& e)
{
    const bool fire = pressed_ && getLocalBounds().contains(e.getPosition());
    pressed_ = false;
    repaint();
    if (fire && onClick)
        onClick();
}

bool CutsCounter::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        if (onClick)
            onClick();
        return true;
    }
    return false;
}

std::unique_ptr<juce::AccessibilityHandler> CutsCounter::createAccessibilityHandler()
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
