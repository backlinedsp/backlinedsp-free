#include "backlinedsp/ui/ListenLevelBar.h"
#include "backlinedsp/ui/DesignText.h"
#include "backlinedsp/ui/Tr.h"

#include "backlinedsp/ui/rack/ListenLogic.h"

#include <algorithm>
#include <cmath>

namespace backlinedsp::ui
{
namespace
{
float quantise(float db)
{
    const float clamped = std::clamp(db, ListenLevelBar::kMinLevelDb, ListenLevelBar::kMaxLevelDb);
    return std::round(clamped / ListenLevelBar::kStepDb) * ListenLevelBar::kStepDb;
}

juce::String utf8(const std::string& s)
{
    return juce::String::fromUTF8(s.c_str());
}

constexpr int kThumbWidth = 18;
} // namespace

ListenLevelBar::ListenLevelBar()
{
    setWantsKeyboardFocus(true);
    setTitle(tr("app.plugin.listen.levelBar"));
}

float ListenLevelBar::fractionOf(float db) noexcept
{
    return (std::clamp(db, kMinLevelDb, kMaxLevelDb) - kMinLevelDb) / (kMaxLevelDb - kMinLevelDb);
}

float ListenLevelBar::dbOf(float fraction) noexcept
{
    const float f = std::clamp(fraction, 0.0f, 1.0f);
    return kMinLevelDb + f * (kMaxLevelDb - kMinLevelDb);
}

void ListenLevelBar::setValueDb(float db)
{
    if (dragging_)
        return;
    const float next = std::clamp(db, kMinLevelDb, kMaxLevelDb);
    if (next == valueDb_)
        return;
    valueDb_ = next;
    repaint();
}

void ListenLevelBar::setMeter(const std::optional<MeterLevels>& levels)
{
    meter_ = levels;
    const auto area = meterArea();
    const int w = std::max(area.getWidth() - 2, 1);
    const int rmsPx = levels ? static_cast<int>(std::lround(dbToFraction(levels->rmsDb) * static_cast<float>(w))) : -1;
    const int peakPx =
        levels ? static_cast<int>(std::lround(dbToFraction(levels->peakDb) * static_cast<float>(w))) : -1;
    if (rmsPx == lastRmsPx_ && peakPx == lastPeakPx_)
        return; // nada cambia a nivel de pixel: sólo se repinta la franja del medidor cuando se mueve
    lastRmsPx_ = rmsPx;
    lastPeakPx_ = peakPx;
    repaint(area);
}

void ListenLevelBar::setActive(bool active)
{
    if (active_ == active)
        return;
    active_ = active;
    setAlpha(active ? 1.0f : 0.5f);
    repaint();
}

int ListenLevelBar::idealHeight() const
{
    const auto m = metricsFor(density());
    return m.controlHeight + m.gap / 2 + std::max(8, m.gap);
}

int ListenLevelBar::valueTextWidth() const
{
    return juce::GlyphArrangement::getStringWidthInt(theme().monoFont(density()), utf8(listen::levelText(-40.0f))) +
           metricsFor(density()).gap;
}

juce::Rectangle<int> ListenLevelBar::sliderArea() const
{
    const auto m = metricsFor(density());
    return {0, 0, getWidth(), std::min(m.controlHeight, getHeight())};
}

juce::Rectangle<int> ListenLevelBar::trackArea() const
{
    auto area = sliderArea();
    area.removeFromRight(valueTextWidth());
    return area.reduced(kThumbWidth / 2, 0);
}

juce::Rectangle<int> ListenLevelBar::meterArea() const
{
    const auto m = metricsFor(density());
    const int h = std::max(8, m.gap);
    auto area = trackArea();
    return area.withY(sliderArea().getBottom() + m.gap / 2).withHeight(h);
}

void ListenLevelBar::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto& p = t.palette();
    const auto slider = sliderArea();
    const auto track = trackArea();
    const float radius = t.cornerRadius();

    // Pista: pozo y tramo relleno hasta el tirador.
    const auto trackBar = track.withSizeKeepingCentre(track.getWidth(), 6).toFloat();
    g.setColour(t.surfaceRaised());
    g.fillRoundedRectangle(trackBar, 3.0f);
    g.setColour(t.outline());
    g.drawRoundedRectangle(trackBar, 3.0f, t.hairline());
    const float thumbX = static_cast<float>(track.getX()) + fractionOf(valueDb_) * static_cast<float>(track.getWidth());
    g.setColour(t.selection());
    g.fillRoundedRectangle(trackBar.withRight(thumbX), 3.0f);
    // Marca del 0 dB (un dedo de la pista, para saber dónde se pasa de la ganancia unidad).
    const float zeroX = static_cast<float>(track.getX()) + fractionOf(0.0f) * static_cast<float>(track.getWidth());
    g.setColour(t.textSecondary());
    g.fillRect(zeroX - 0.5f, trackBar.getY() - 4.0f, 1.0f, trackBar.getHeight() + 8.0f);

    // Tirador: rectángulo con la altura de la zona táctil menos un margen.
    const auto thumb =
        juce::Rectangle<float>(thumbX - static_cast<float>(kThumbWidth) / 2.0f, static_cast<float>(slider.getY() + 6),
                               static_cast<float>(kThumbWidth), static_cast<float>(slider.getHeight() - 12));
    g.setColour(t.selection());
    g.fillRoundedRectangle(thumb, radius);
    g.setColour(t.stateText(ControlState::Selected));
    g.fillRect(thumb.getCentreX() - 1.0f, thumb.getY() + 5.0f, 2.0f, thumb.getHeight() - 10.0f);
    if (hasKeyboardFocus(false))
        t.paintFocusRing(g, thumb.expanded(2.0f), radius);

    // Valor.
    g.setColour(t.textPrimary());
    g.setFont(t.monoFont(density()));
    auto valueArea = slider;
    g.drawFittedText(utf8(listen::levelText(valueDb_)), valueArea.removeFromRight(valueTextWidth()),
                     juce::Justification::centredRight, 1);

    // Medidor del bus de escucha (franja fina bajo la pista).
    const auto meter = meterArea();
    g.setColour(Theme::colour(p.meterBackground));
    g.fillRect(meter);
    if (meter_)
    {
        const auto inner = meter.reduced(1);
        const int rmsPx =
            static_cast<int>(std::lround(dbToFraction(meter_->rmsDb) * static_cast<float>(inner.getWidth())));
        const int peakPx =
            static_cast<int>(std::lround(dbToFraction(meter_->peakDb) * static_cast<float>(inner.getWidth())));
        const int amberPx =
            static_cast<int>(std::lround(dbToFraction(kAmberFromDb) * static_cast<float>(inner.getWidth())));
        const int redPx =
            static_cast<int>(std::lround(dbToFraction(kRedFromDb) * static_cast<float>(inner.getWidth())));
        const auto band = [&](int from, int to, std::uint32_t colour)
        {
            const int right = std::min(to, rmsPx);
            if (right <= from)
                return;
            g.setColour(Theme::colour(colour));
            g.fillRect(inner.getX() + from, inner.getY(), right - from, inner.getHeight());
        };
        band(0, amberPx, p.meterGreen);
        band(amberPx, redPx, p.meterAmber);
        band(redPx, inner.getWidth(), p.meterRed);
        if (peakPx > 0)
        {
            const auto zone = zoneForDb(meter_->peakDb);
            g.setColour(Theme::colour(zone == MeterZone::Red     ? p.meterRed
                                      : zone == MeterZone::Amber ? p.meterAmber
                                                                 : p.meterGreen));
            g.fillRect(inner.getX() + std::min(peakPx, inner.getWidth() - 2), inner.getY(), 2, inner.getHeight());
        }
    }
}

float ListenLevelBar::thumbCentreX() const
{
    const auto track = trackArea();
    return static_cast<float>(track.getX()) + fractionOf(valueDb_) * static_cast<float>(track.getWidth());
}

void ListenLevelBar::setFromX(float x)
{
    const auto track = trackArea();
    if (track.getWidth() <= 0)
        return;
    const float fraction = (x - static_cast<float>(track.getX())) / static_cast<float>(track.getWidth());
    commit(dbOf(fraction));
}

void ListenLevelBar::commit(float db)
{
    const float next = quantise(db);
    if (next == valueDb_)
        return;
    valueDb_ = next;
    repaint();
    if (onValueChanged)
        onValueChanged(next);
}

bool ListenLevelBar::admits(const juce::MouseEvent& e)
{
    switch (grip_.admit(e))
    {
    case FaderGrip::Admit::Rejected:
        return false;
    case FaderGrip::Admit::Accepted:
        return true;
    case FaderGrip::Admit::AcceptedAfterLostRelease:
        dragging_ = false; // el dueño ya no estaba pulsado: se libera y el evento nuevo se atiende
        repaint();
        return true;
    }
    return true;
}

void ListenLevelBar::mouseDown(const juce::MouseEvent& e)
{
    if (!active_ || e.mods.isPopupMenu())
        return;
    if (!admits(e))
        return; // otro puntero con un agarre ajeno abierto: ni lo reinicia ni lo corta
    dragging_ = false;
    grip_.release();
    const float ctl = static_cast<float>(metricsFor(density()).controlHeight);
    if (!grip_.grab(e, static_cast<float>(kThumbWidth), ctl).inZone)
        return;       // WS-277: un clic o toque en la pista no cambia el nivel
    dragging_ = true; // el mando se agarra donde está: no cambia el valor
}

void ListenLevelBar::mouseDrag(const juce::MouseEvent& e)
{
    // La segunda comprobación no es redundante: `admits` puede soltar un agarre perdido y poner `dragging_` a falso.
    if (!dragging_ || !admits(e) || !dragging_)
        return;
    const auto d = grip_.drag(e);
    if (!d.moved)
        return; // puntero quieto (p. ej. tras un cambio de geometría o un desplazamiento): no se emite nada
    setFromX(d.target);
}

void ListenLevelBar::mouseUp(const juce::MouseEvent& e)
{
    if (!dragging_ || !admits(e) || !dragging_)
        return; // soltar otro puntero no corta el arrastre
    dragging_ = false;
    grip_.release();
}

void ListenLevelBar::mouseDoubleClick(const juce::MouseEvent& e)
{
    if (!active_ || !admits(e))
        return; // un doble toque de otro puntero no toca el agarre abierto del dueño
    const float ctl = static_cast<float>(metricsFor(density()).controlHeight);
    if (!grip_.inZone(grip_.positionOf(e), static_cast<float>(kThumbWidth), ctl))
        return; // WS-277: el doble toque en la pista no hace nada
    commit(kDefaultDb);
}

void ListenLevelBar::mouseEnter(const juce::MouseEvent&)
{
    grip_.mouseEnter();
}

void ListenLevelBar::mouseExit(const juce::MouseEvent&)
{
    grip_.mouseExit();
}

void ListenLevelBar::moved()
{
    grip_.geometryChanged();
}

void ListenLevelBar::resized()
{
    grip_.geometryChanged();
}

void ListenLevelBar::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (!active_)
    {
        Component::mouseWheelMove(e, wheel); // sin escucha designada no hay nivel que ajustar: sube al padre
        return;
    }
    if (grip_.held())
        return; // durante un arrastre la rueda no se reenvía ni mueve nada
    const auto outcome =
        grip_.wheel(e, wheel, 2.0f * kStepDb, kStepDb, kStepDb); // 1 dB por muesca; con Mayús, el paso fino
    if (outcome.kind == FaderGrip::WheelKind::PassToParent)
        Component::mouseWheelMove(e, wheel);
    else if (outcome.kind == FaderGrip::WheelKind::Step)
        commit(valueDb_ + outcome.stepDb); // rueda arriba = más nivel; en el tope no hay orden
}

void ListenLevelBar::visibilityChanged()
{
    if (!isVisible() && dragging_)
    {
        dragging_ = false;
        grip_.release();
    }
}

void ListenLevelBar::parentHierarchyChanged()
{
    if (getParentComponent() == nullptr && dragging_)
    {
        dragging_ = false;
        grip_.release();
    }
}

void ListenLevelBar::enablementChanged()
{
    if (!isEnabled() && dragging_)
    {
        dragging_ = false;
        grip_.release();
    }
}

bool ListenLevelBar::keyPressed(const juce::KeyPress& key)
{
    if (!active_)
        return false;
    const float step = key.getModifiers().isShiftDown() ? kStepDb : 2.0f * kStepDb; // 1 dB; con Mayús, el paso fino
    const auto code = key.getKeyCode();
    if (code == juce::KeyPress::upKey || code == juce::KeyPress::rightKey)
        commit(valueDb_ + step);
    else if (code == juce::KeyPress::downKey || code == juce::KeyPress::leftKey)
        commit(valueDb_ - step);
    else if (code == juce::KeyPress::homeKey)
        commit(kDefaultDb);
    else
        return false;
    return true;
}

namespace
{
class LevelValueInterface final : public juce::AccessibilityValueInterface
{
public:
    explicit LevelValueInterface(ListenLevelBar& bar) : bar_(bar)
    {
    }
    bool isReadOnly() const override
    {
        return !bar_.active();
    }
    double getCurrentValue() const override
    {
        return static_cast<double>(bar_.valueDb());
    }
    void setValue(double newValue) override
    {
        if (!bar_.active() || !bar_.onValueChanged)
            return;
        bar_.setValueDb(static_cast<float>(newValue));
        bar_.onValueChanged(bar_.valueDb());
    }
    juce::String getCurrentValueAsString() const override
    {
        return juce::String::fromUTF8(listen::levelText(bar_.valueDb()).c_str());
    }
    void setValueAsString(const juce::String& text) override
    {
        if (const auto parsed = parseNumberText(text.toRawUTF8())) // WS-297: coma o punto
            setValue(*parsed);
    }
    AccessibleValueRange getRange() const override
    {
        return {{static_cast<double>(ListenLevelBar::kMinLevelDb), static_cast<double>(ListenLevelBar::kMaxLevelDb)},
                static_cast<double>(ListenLevelBar::kStepDb)};
    }

private:
    ListenLevelBar& bar_;
};
} // namespace

std::unique_ptr<juce::AccessibilityHandler> ListenLevelBar::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(
        *this, juce::AccessibilityRole::slider, juce::AccessibilityActions{},
        juce::AccessibilityHandler::Interfaces{std::make_unique<LevelValueInterface>(*this)});
}
} // namespace backlinedsp::ui
