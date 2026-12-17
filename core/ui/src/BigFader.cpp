#include "backlinedsp/ui/BigFader.h"
#include "backlinedsp/ui/DesignText.h"
#include "backlinedsp/ui/Tr.h"

#include "backlinedsp/ui/MeterScale.h"
#include "backlinedsp/ui/WheelLatch.h"
#include "backlinedsp/ui/rack/ConsoleStripLogic.h"
#include "backlinedsp/ui/rack/FaderGestureLogic.h"

#include <cmath>

namespace backlinedsp::ui
{
BigFader::BigFader()
{
    setWantsKeyboardFocus(true);
    setTitle(tr("app.rack.fader"));
    grip_.onWheelEnd = [this]
    {
        if (onGesture)
            onGesture(false);
    };
}

juce::Rectangle<float> BigFader::trackBounds() const
{
    // WS-180 (c): carril fino (8 px) como en la maqueta; la zona de agarre es todo el componente.
    const float w = 8.0f;
    const float half = static_cast<float>(thumbHeight()) * 0.5f;
    const float top = static_cast<float>(metrics().valueLine) + 4.0f + half;
    // WS-226: sin sitio para la escala junto a un tirador de `ctl` px, el carril se centra si a su derecha caben los
    // rótulos y, si no, se corre a la izquierda para dejarles sitio (el tirador ocupa todo el ancho: no cambia nada
    // más). Ninguna medida del componente cambia.
    float x = (static_cast<float>(getWidth()) - w) * 0.5f;
    if (!scaleFits() && getWidth() > 0)
    {
        const float roomRight = static_cast<float>(getWidth()) - (x + w + kTickLength + 1);
        if (x < static_cast<float>(kZeroTickOut) + 1.0f || roomRight < static_cast<float>(scaleLabelWidth()))
            x = static_cast<float>(kZeroTickOut) + 1.0f;
    }
    return {x, top, w, std::max(1.0f, static_cast<float>(getHeight()) - top - half)};
}

juce::String BigFader::valueText() const
{
    return ws(formatDbText(static_cast<double>(valueDb_), 1, true) + " dB");
}

float BigFader::clampToRange(float db) const noexcept
{
    if (!customRange())
        return clampDb(db);
    if (!(db == db))
        return 0.0f;
    return db < minDb_ ? minDb_ : (db > maxDb_ ? maxDb_ : db);
}

void BigFader::setValueShown(bool shown)
{
    if (valueShown_ == shown)
        return;
    valueShown_ = shown;
    repaint();
}

void BigFader::setRange(float minDb, float maxDb)
{
    if (!(minDb < maxDb) || (minDb == minDb_ && maxDb == maxDb_))
        return;
    minDb_ = minDb;
    maxDb_ = maxDb;
    valueDb_ = clampToRange(valueDb_);
    labelWidth_ = -1;
    repaint();
}

float BigFader::yForDb(float db) const
{
    const auto track = trackBounds();
    if (customRange())
        return track.getY() + (1.0f - (clampToRange(db) - minDb_) / (maxDb_ - minDb_)) * track.getHeight();
    return faderYForDb(track.getY(), track.getHeight(), db);
}

float BigFader::dbForY(float y) const
{
    const auto track = trackBounds();
    if (customRange())
    {
        const float f = 1.0f - (y - track.getY()) / track.getHeight();
        return minDb_ + (f < 0.0f ? 0.0f : (f > 1.0f ? 1.0f : f)) * (maxDb_ - minDb_);
    }
    return faderDbForY(track.getY(), track.getHeight(), y);
}

namespace
{
/// Marcas de la escala de un recorrido propio, de arriba abajo: +máx, +mitad, +6, 0, −6, −mitad, −máx. El mismo número
/// de marcas que la escala de siempre, para que `scaleMarks` conserve su tipo. WS-229 (b): con −24…+12 dB (la ganancia
/// de entrada) la «mitad» coincidiría con +6, así que la escala es +12, +6, 0, −6, −12, −18, −24.
/// ¿Es el recorrido de la ganancia de entrada (`kStageMinDb`…`kStageMaxDb`, MeterScale.h)?
constexpr bool isStageRange(float minDb, float maxDb) noexcept
{
    return minDb == kStageMinDb && maxDb == kStageMaxDb;
}

std::array<float, kFaderMarkCount> customMarksDb(float minDb, float maxDb) noexcept
{
    if (isStageRange(minDb, maxDb))
        return {kStageMaxDb, 6.0f, 0.0f, -6.0f, -12.0f, -18.0f, kStageMinDb};
    const float half = std::round(maxDb * 0.5f);
    return {maxDb, half, 6.0f, 0.0f, -6.0f, -std::round(-minDb * 0.5f), minDb};
}
} // namespace

int BigFader::scaleLabelWidth() const
{
    if (labelWidth_ < 0) // se mide una vez por estilo (densidad, tema y tamaño de texto), no en cada pintado
    {
        const auto f = consoleFont(ConsoleRole::Stat);
        int w = 0;
        const auto marks = customRange() ? customMarksDb(minDb_, maxDb_) : kFaderMarksDb;
        for (const float db : marks)
            w = std::max(w, textWidth(f, juce::String::fromUTF8(faderMarkText(db).c_str())));
        labelWidth_ = w;
    }
    return labelWidth_;
}

std::array<FaderMark, kFaderMarkCount> BigFader::scaleMarks() const
{
    const auto track = trackBounds();
    const int lineH = static_cast<int>(std::ceil(consoleFont(ConsoleRole::Stat).getHeight() * 1.25f));
    if (!customRange())
        return faderScale(track.getY(), track.getHeight(), lineH);
    // Recorrido propio: las mismas reglas (la raya siempre; el rótulo sólo si no pisa a otro más importante), con la
    // prioridad 0, extremos, mitades, ±6
    std::array<FaderMark, kFaderMarkCount> marks{};
    const auto dbs = customMarksDb(minDb_, maxDb_);
    for (std::size_t i = 0; i < marks.size(); ++i)
    {
        marks[i].db = dbs[i];
        marks[i].y = static_cast<int>(std::floor(yForDb(dbs[i]) + 0.5f));
    }
    // WS-229 (b): con -24...+12 (la ganancia de entrada) el 0 es la marca 2 de +12, +6, 0, -6, -12, -18, -24; la
    // prioridad sigue siendo 0, extremos, +6, -12, -6 y -18.
    constexpr std::array<std::size_t, kFaderMarkCount> priority{3, 0, 6, 1, 5, 2, 4};
    constexpr std::array<std::size_t, kFaderMarkCount> priorityInput{2, 0, 6, 1, 4, 3, 5};
    const auto& order = isStageRange(minDb_, maxDb_) ? priorityInput : priority;
    for (const auto idx : order)
    {
        bool free = true;
        for (const auto& other : marks)
            if (other.label && std::abs(other.y - marks[idx].y) < lineH)
                free = false;
        marks[idx].label = free;
    }
    return marks;
}

int BigFader::scaleRoom() const
{
    return 1 + kTickLength + kTickGap + scaleLabelWidth(); // hueco, raya, hueco y rótulo
}

int BigFader::thumbWidth() const
{
    const int w = getWidth();
    const int ctl = metrics().ctl;
    const int maxThumb = 2 * (w / 2 - scaleRoom());
    if (maxThumb >= ctl)
        return std::min(std::max(ctl + 10, 54), maxThumb);
    return std::max(1, w - 2); // la escala no cabe: el tirador ocupa todo el ancho
}

bool BigFader::scaleFits() const
{
    return 2 * (getWidth() / 2 - scaleRoom()) >= metrics().ctl;
}

int BigFader::scaleTickX() const
{
    return getWidth() / 2 + thumbWidth() / 2 + 1;
}

juce::Rectangle<float> BigFader::thumbBounds(float db) const
{
    const float tw = static_cast<float>(thumbWidth());
    const float th = static_cast<float>(thumbHeight());
    return {(static_cast<float>(getWidth()) - tw) * 0.5f, yForDb(db) - th * 0.5f, tw, th};
}

void BigFader::setValueDb(float db, bool notify)
{
    const float c = clampToRange(db);
    if (c == valueDb_)
        return;
    valueDb_ = c;
    repaint();
    if (auto* handler = getAccessibilityHandler())
        handler->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
    if (notify && onValueChanged)
        onValueChanged(valueDb_);
}

void BigFader::commit(float db)
{
    setValueDb(db, true);
}

void BigFader::setFromY(float y)
{
    commit(dbForY(y));
}

void BigFader::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto track = trackBounds();
    const float radius = 1.0f;
    const bool fits = scaleFits();
    const bool console = finish().meterSegmented; // «tira de consola»: tallo neutro; el acento sólo al arrastrar

    // Lectura en dB (24 px, mono, SemiBold): encima del fader, centrada; si no cabe se reduce, nunca se corta.
    if (valueShown_)
    {
        auto f = consoleFont(ConsoleRole::DbReadout);
        const auto text = valueText();
        const int tw = textWidth(f, text);
        if (tw > getWidth() - 2 && tw > 0)
            f = f.withHeight(f.getHeight() * static_cast<float>(getWidth() - 2) / static_cast<float>(tw));
        g.setColour(colour(t.fg));
        g.setFont(f);
        g.drawText(text, 0, 0, getWidth(), metrics().valueLine, juce::Justification::centred, false);
    }

    // Carril: pozo negro con borde fino y el relleno neutro hasta el tirador.
    g.setColour(colour(t.meterTrack));
    g.fillRoundedRectangle(track, radius);
    g.setColour(colour(t.lineStrong));
    g.drawRoundedRectangle(track.reduced(0.5f), radius, 1.0f);
    const float thumbY = yForDb(valueDb_);
    g.setColour(colour(console && !dragging_ ? t.fg2 : operableFill(dragging_)));
    g.fillRect(track.reduced(1.5f, 0.0f).withTop(thumbY).withBottom(track.getBottom() - 1.5f));

    // Escala: una raya por marca justo donde el fader vale ese dB (misma fórmula que el tirador).
    const auto caption = consoleFont(ConsoleRole::Stat);
    const int lineH = static_cast<int>(std::ceil(caption.getHeight() * 1.25f));
    const auto marks = scaleMarks();
    g.setFont(caption);
    for (const auto& mark : marks)
    {
        const bool zero = mark.db == 0.0f;
        g.setColour(colour(zero ? t.fg2 : t.fg3));
        if (fits)
        {
            const int x0 = scaleTickX();
            g.fillRect(x0, mark.y, kTickLength + (zero ? 2 : 0), 1);
            if (zero)
                g.setColour(colour(t.fg)); // WS-226: el 0 dB, con el texto en el color principal
            if (mark.label)
                g.drawText(
                    juce::String::fromUTF8(faderMarkText(mark.db).c_str()),
                    juce::Rectangle<int>(x0 + kTickLength + kTickGap, mark.y - lineH / 2, scaleLabelWidth() + 2, lineH),
                    juce::Justification::centredLeft, false);
        }
        else // sin sitio para rótulos: la raya a los dos lados del carril (el tirador la tapa donde está)
        {
            // El 0 dB se distingue por la forma: raya más larga y de 2 px. El −∞ por su posición (fondo del carril) y
            // su símbolo, justo bajo el carril.
            // WS-226: la raya larga del 0 sale por el lado sin rótulos (izquierda); los rótulos van a la derecha del
            // carril, DEBAJO del tirador (que los tapa donde está).
            const float extL = zero ? static_cast<float>(kZeroTickOut) : static_cast<float>(kTickLength);
            const float extR = static_cast<float>(kTickLength);
            g.fillRect(track.getX() - extL, static_cast<float>(mark.y) - (zero ? 1.0f : 0.0f),
                       track.getWidth() + extL + extR, zero ? 2.0f : 1.0f);
            if (mark.label && !(mark.db <= kMinDb && !customRange()))
            {
                const int labelX = static_cast<int>(std::ceil(track.getRight())) + kTickLength + 1;
                const auto text = juce::String::fromUTF8(faderMarkText(mark.db).c_str());
                auto lf = caption;
                const int room = getWidth() - labelX;
                const int tw = textWidth(lf, text);
                if (tw > room && tw > 0)
                    lf = lf.withHeight(
                        std::max(8.0f, lf.getHeight() * static_cast<float>(room) / static_cast<float>(tw)));
                g.setFont(lf);
                g.setColour(colour(zero ? t.fg : t.fg3));
                g.drawText(text, juce::Rectangle<int>(labelX, mark.y - lineH / 2, std::max(1, room), lineH),
                           juce::Justification::centredLeft, false);
                g.setFont(caption);
            }
        }
    }

    const auto thumb = thumbBounds(valueDb_);
    const float tr = static_cast<float>(metrics().radiusCard);
    g.setColour(colour(dragging_ ? t.surface2 : t.surface3));
    g.fillRoundedRectangle(thumb, tr);
    const float borderW = static_cast<float>(std::max(1, finish().controlBorderPx));
    g.setColour(colour(dragging_ ? t.accent : t.lineStrong));
    g.drawRoundedRectangle(thumb.reduced(borderW * 0.5f), tr, dragging_ ? 2.0f : borderW);
    if (hasKeyboardFocus(false)) // WS-141: foco = anillo azul (el ámbar es «activo»)
        paintFocusRing(g, thumb, tr);
    paintRelief(g, thumb, tr);
    g.setColour(colour(t.fg));
    if (finish().faderGrooves > 1) // Consola (tema antiguo): ranuras en la cabeza del fader
    {
        const float gap = 4.0f;
        const float first = std::round(thumb.getCentreY()) - gap * 0.5f * static_cast<float>(finish().faderGrooves - 1);
        for (int i = 0; i < finish().faderGrooves; ++i)
            g.fillRect(thumb.getX() + 10.0f, first + gap * static_cast<float>(i) - 0.5f, thumb.getWidth() - 20.0f,
                       1.0f);
    }
    else // la raya blanca de la maqueta: 2 px, de 34 px (o lo que quepa) en el centro de la cabeza
    {
        const float lineW = std::min(34.0f, std::max(8.0f, thumb.getWidth() - 20.0f));
        g.fillRect(std::round(thumb.getCentreX() - lineW * 0.5f), std::round(thumb.getCentreY()) - 1.0f, lineW, 2.0f);
    }

    if (!fits)
    {
        // Sin sitio para rotulos el tirador ocupa todo el ancho y puede tapar las marcas: el 0 dB y el -inf se pintan
        // POR ENCIMA del tirador. El 0, con una muesca de 4 x 2 px en cada borde; el -inf, con su simbolo en el alto
        // que el componente reserva bajo el final del carril (el centro del tirador en -60 queda 9 px por encima).
        for (const auto& mark : marks)
        {
            if (mark.db == 0.0f)
            {
                g.setColour(colour(t.fg2));
                g.fillRect(0, mark.y - 1, 4, 2);
                g.fillRect(getWidth() - 4, mark.y - 1, 4, 2);
            }
            else if (mark.db <= kMinDb && !customRange())
            {
                g.setColour(colour(t.fg));
                g.setFont(caption);
                g.drawText(juce::String::fromUTF8(faderMarkText(mark.db).c_str()),
                           juce::Rectangle<int>(0, getHeight() - lineH, getWidth(), lineH),
                           juce::Justification::centred, false);
            }
        }
    }
}

namespace
{
/// Zona de agarre del mando con el valor actual (WS-277): el mando ampliado hasta `ctl`, a lo largo del recorrido.
bool inGripZone(FaderGrip& grip, const BigFader& f, float y)
{
    const auto thumb = f.thumbBounds(f.valueDb());
    return grip.inZone(y, thumb.getHeight(), static_cast<float>(f.metrics().ctl));
}
} // namespace

bool BigFader::admits(const juce::MouseEvent& e)
{
    switch (grip_.admit(e))
    {
    case FaderGrip::Admit::Rejected:
        return false;
    case FaderGrip::Admit::Accepted:
        return true;
    case FaderGrip::Admit::AcceptedAfterLostRelease:
        // El dueño ya no está pulsado aunque su `mouseUp` no llegara: se cierra su gesto una sola vez y el evento
        // nuevo se atiende con normalidad.
        if (dragging_ && onGesture)
            onGesture(false);
        dragging_ = false;
        secondPending_ = false;
        tappingValue_ = false;
        repaint();
        return true;
    }
    return true;
}

void BigFader::mouseDown(const juce::MouseEvent& e)
{
    if (!admits(e))
        return; // otro puntero con un agarre ajeno abierto: ni lo reinicia ni lo corta
    grabKeyboardFocus();
    swallow_ = false;
    secondPending_ = false;
    tappingValue_ = false;
    dragging_ = false;
    grip_.release();
    const auto thumb = thumbBounds(valueDb_);
    const float ctl = static_cast<float>(metrics().ctl);
    if (onSecondPress && e.getNumberOfClicks() >= 2)
    {
        // Sólo la segunda pulsación SOBRE EL MANDO vale 0 dB; en el carril no hace nada (D1 de WS-277).
        swallow_ = true;
        if (grip_.grab(e, thumb.getHeight(), ctl).inZone)
        {
            secondPending_ = true;
            secondDownAt_ = grip_.globalOf(e);
        }
        return;
    }
    if (isValueTapZone(e.position.y))
    {
        onValueTap(); // WS-214: la línea del valor no arrastra: abre el tecleo
        tappingValue_ = true;
        return;
    }
    if (!grip_.grab(e, thumb.getHeight(), ctl).inZone)
        return; // WS-277: un clic o toque en el carril sólo da el foco del teclado: ni valor, ni orden, ni gesto
    dragging_ = true;
    if (onGesture)
        onGesture(true);
    repaint(); // el mando se agarra donde está: no cambia el valor
}

void BigFader::mouseDrag(const juce::MouseEvent& e)
{
    if (!secondPending_ && (tappingValue_ || !dragging_))
        return;
    if (!admits(e))
        return; // el arrastre es del puntero que lo abrió
    const auto d = grip_.drag(e);
    if (secondPending_)
    {
        if (d.pointer.getDistanceFrom(secondDownAt_) <= kDragThresholdPx)
            return;
        secondPending_ = false; // se movió: es un arrastre normal (sin 0 dB)
        dragging_ = true;
        if (onGesture)
            onGesture(true);
        setFromY(d.target);
        repaint();
        return;
    }
    if (!d.moved)
        return; // puntero quieto (p. ej. tras un cambio de geometría): no se recalcula ni se emite nada
    setFromY(d.target);
}

void BigFader::mouseUp(const juce::MouseEvent& e)
{
    if (!admits(e))
        return; // soltar otro puntero no corta el arrastre
    if (secondPending_)
    {
        secondPending_ = false; // soltada sin arrastrar: la única orden, 0 dB
        grip_.release();
        if (onSecondPress)
            onSecondPress();
        return;
    }
    if (tappingValue_)
    {
        tappingValue_ = false;
        return;
    }
    if (dragging_ && onGesture)
        onGesture(false);
    dragging_ = false;
    grip_.release();
    repaint();
}

void BigFader::mouseDoubleClick(const juce::MouseEvent& e)
{
    if (!admits(e))
        return; // un doble toque de otro puntero no toca el agarre abierto del dueño
    if (swallow_)
        return; // ya lo atendió `onSecondPress` (o era una segunda pulsación fuera del mando)
    if (isValueTapZone(e.position.y))
        return; // el doble toque en la línea del valor no se confunde con el de 0 dB del mando
    if (!inGripZone(grip_, *this, e.position.y))
        return; // WS-277: el doble toque en el carril no hace nada
    commit(0.0f);
}

void BigFader::moved()
{
    grip_.geometryChanged();
}

void BigFader::resized()
{
    grip_.geometryChanged();
}

void BigFader::mouseEnter(const juce::MouseEvent&)
{
    grip_.mouseEnter();
}

void BigFader::mouseExit(const juce::MouseEvent&)
{
    grip_.mouseExit();
}

void BigFader::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    const auto outcome = grip_.wheel(e, wheel, fader::kWheelNotchDb, fader::kWheelFineDb);
    if (outcome.kind == FaderGrip::WheelKind::PassToParent)
    {
        Component::mouseWheelMove(e, wheel); // sube al padre: el Rack sigue desplazándose
        return;
    }
    if (outcome.kind == FaderGrip::WheelKind::Consumed)
        return; // inercia o rueda suave aún sin una décima: el Rack no se desplaza a la vez
    const float step = outcome.stepDb;
    if (clampToRange(valueDb_ + step) == valueDb_)
        return; // en el tope: consumido, sin orden ni gesto
    if (!grip_.wheelOpen())
    {
        grip_.openWheelGesture();
        if (onGesture)
            onGesture(true);
    }
    commit(valueDb_ + step);
}

void BigFader::closeOpenGestures()
{
    // Se cierra mientras el dueño sigue vivo (un destructor no puede avisar con seguridad: el dueño guarda el fader
    // como miembro y su `onGesture` podría usar miembros ya destruidos).
    if (grip_.closeWheelGesture() && onGesture)
        onGesture(false);
    if (dragging_)
    {
        dragging_ = false;
        if (onGesture)
            onGesture(false);
        repaint();
    }
    grip_.release();
    secondPending_ = false;
    tappingValue_ = false;
}

void BigFader::visibilityChanged()
{
    if (!isVisible())
        closeOpenGestures();
}

void BigFader::parentHierarchyChanged()
{
    if (getParentComponent() == nullptr)
        closeOpenGestures();
}

void BigFader::enablementChanged()
{
    if (!isEnabled())
        closeOpenGestures();
}

void BigFader::pollWheelGesture()
{
    grip_.pollWheel();
}

bool BigFader::keyPressed(const juce::KeyPress& key)
{
    const float step = key.getModifiers().isShiftDown() ? 0.1f : 1.0f;
    if (key.getKeyCode() == juce::KeyPress::upKey)
        commit(valueDb_ + step);
    else if (key.getKeyCode() == juce::KeyPress::downKey)
        commit(valueDb_ - step);
    else if (key.getKeyCode() == juce::KeyPress::homeKey)
        commit(0.0f);
    else
        return false;
    return true;
}

namespace
{
class BigFaderValue final : public juce::AccessibilityValueInterface
{
public:
    explicit BigFaderValue(BigFader& f) : fader_(f)
    {
    }
    bool isReadOnly() const override
    {
        return false;
    }
    double getCurrentValue() const override
    {
        return static_cast<double>(fader_.valueDb());
    }
    void setValue(double v) override
    {
        fader_.setValueDb(static_cast<float>(v), true);
    }
    juce::String getCurrentValueAsString() const override
    {
        return fader_.valueText();
    }
    void setValueAsString(const juce::String& text) override
    {
        if (const auto parsed = parseNumberText(text.toRawUTF8())) // WS-297: coma o punto
            setValue(*parsed);
    }
    AccessibleValueRange getRange() const override
    {
        return {{static_cast<double>(fader_.minDb()), static_cast<double>(fader_.maxDb())}, 0.1};
    }

private:
    BigFader& fader_;
};
} // namespace

std::unique_ptr<juce::AccessibilityHandler> BigFader::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(
        *this, juce::AccessibilityRole::slider, juce::AccessibilityActions{},
        juce::AccessibilityHandler::Interfaces{std::make_unique<BigFaderValue>(*this)});
}
} // namespace backlinedsp::ui
