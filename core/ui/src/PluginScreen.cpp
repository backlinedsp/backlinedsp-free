#include "backlinedsp/ui/PluginScreen.h"

#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/PanicMenu.h"
#include "backlinedsp/ui/PluginFamily.h"
#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/rack/EditPanelLogic.h"
#include "backlinedsp/ui/rack/LibraryDrawerLogic.h"
#include "backlinedsp/ui/rack/RackLogic.h"

#include <algorithm>
#include <cmath>

namespace backlinedsp::ui
{
namespace
{
juce::String fromStd(const std::string& s)
{
    return juce::String::fromUTF8(s.c_str());
}

constexpr float kDimmedAlpha = 0.45f;

int textWidthOf(const juce::Font& f, const juce::String& s)
{
    return juce::GlyphArrangement::getStringWidthInt(f, s);
}

juce::Font fontOf(const DesignComponent& c, TypeRole role)
{
    return FontRegistry::instance().font(role, c.density(), c.textScale());
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// ParamControl
// ---------------------------------------------------------------------------------------------------------------------
class ParamControl::Editor : public TextField
{
public:
    std::function<void()> onDone;
};

ParamControl::ParamControl()
{
    setWantsKeyboardFocus(true);
    help::set(*this, "plugin.param");
    grip_.onWheelEnd = [this]
    {
        if (!dragging_) // un arrastre abierto (mouseDown dentro de la ventana de la rueda) es dueño de su gesto
            endGesture();
    };
}

ParamControl::~ParamControl()
{
    // Un control destruido en mitad de un arrastre o con la rueda abierta (p. ej. al rehacer la lista) cierra su gesto:
    // el motor nunca se queda con un Begin sin End.
    finishDrag();
}

void ParamControl::setRow(const ParamRow& row, bool force)
{
    ParamRow next = row;
    if (gestureOpen_ &&
        !force) // durante un arrastre manda el valor local: un eco atrasado del motor no debe mover el control
        next.param.value = row_.param.value;
    if (next == row_)
        return;
    const bool nameChanged = next.displayName != row_.displayName;
    row_ = std::move(next);
    if (nameChanged || getTitle().isEmpty())
        setTitle(fromStd(row_.displayName));
    repaint();
    // WS-279: el valor cambió desde fuera con el mando agarrado y aún sin gesto abierto (el puntero no se movió): el
    // agarre se vuelve a medir contra el valor nuevo y el mando no salta.
    if (grip_.held() && !gestureOpen_)
        grip_.geometryChanged();
}

void ParamControl::styleChanged()
{
    resized();
    repaint();
}

void ParamControl::setForm(ParamForm form)
{
    if (form_ == form)
        return;
    form_ = form;
    resized();
    repaint();
}

void ParamControl::setHighlighted(bool highlighted)
{
    if (highlighted_ == highlighted)
        return;
    highlighted_ = highlighted;
    repaint();
}

int ParamControl::preferredHeight() const
{
    return form_ == ParamForm::Card ? cardHeight(metrics()) : metrics().ctl;
}

ParamControl::Parts ParamControl::parts() const
{
    const auto& m = metrics();
    Parts p;
    auto area = getLocalBounds();
    if (form_ == ParamForm::Card)
    {
        // Nombre y estrella (ctl x ctl) arriba, valor grande en el medio y slider ancho abajo.
        area = area.reduced(m.gap, m.gap);
        auto top = area.removeFromTop(m.ctl);
        if (pinEnabled_)
            p.pin = top.removeFromRight(std::min(m.ctl, top.getWidth() / 3));
        p.name = top;
        p.value = area.removeFromTop(m.ctl);
        p.slider = area.removeFromTop(m.ctl);
        return p;
    }
    const int em = typeToken(TypeRole::Body, density(), textScale()).emPx;
    if (pinEnabled_) // WS-074: pin "Clave", un cuadrado del alto de la fila (>= 44 px / 56 px)
        p.pin = area.removeFromLeft(std::min(m.ctl, area.getWidth() / 4));
    const int nameW = std::clamp(static_cast<int>(static_cast<float>(area.getWidth()) * 0.30f), 8 * em, 20 * em);
    const int valueW = std::clamp(static_cast<int>(static_cast<float>(area.getWidth()) * 0.18f), 7 * em, 12 * em);
    p.name = area.removeFromLeft(std::min(nameW, area.getWidth() / 2));
    p.value = area.removeFromRight(std::min(valueW, area.getWidth() / 2));
    p.slider = area.reduced(m.gap, 0);
    return p;
}

juce::Rectangle<int> ParamControl::nameBounds() const
{
    return parts().name;
}

juce::Rectangle<int> ParamControl::sliderBounds() const
{
    return parts().slider;
}

juce::Rectangle<int> ParamControl::valueBounds() const
{
    return parts().value;
}

juce::Rectangle<int> ParamControl::pinBounds() const
{
    return pinEnabled_ ? parts().pin : juce::Rectangle<int>{};
}

std::vector<juce::Rectangle<int>> ParamControl::partBounds() const
{
    const auto p = parts();
    std::vector<juce::Rectangle<int>> out;
    for (const auto& r : {p.pin, p.name, p.slider, p.value})
        if (!r.isEmpty())
            out.push_back(r);
    return out;
}

void ParamControl::setPinEnabled(bool enabled)
{
    if (pinEnabled_ == enabled)
        return;
    pinEnabled_ = enabled;
    resized();
    repaint();
}

void ParamControl::togglePin()
{
    if (pinEnabled_ && onPinToggle)
        onPinToggle(row_.param.id);
}

float ParamControl::thumbWidth() const
{
    return static_cast<float>(metricsFor(density(), textScale()).faderGripWidth / 2);
}

float ParamControl::valueAtPos(float x) const
{
    const auto slider = sliderBounds();
    const float thumb = thumbWidth();
    const float travel = std::max(1.0f, static_cast<float>(slider.getWidth()) - thumb);
    const float v = (x - static_cast<float>(slider.getX()) - thumb * 0.5f) / travel;
    return snapParamValue(row_.param, v);
}

float ParamControl::valueAtX(int x) const
{
    return valueAtPos(static_cast<float>(x));
}

float ParamControl::thumbCentreX() const
{
    const auto slider = sliderBounds();
    const float thumb = thumbWidth();
    const float travel = std::max(1.0f, static_cast<float>(slider.getWidth()) - thumb);
    return static_cast<float>(slider.getX()) + thumb * 0.5f + travel * row_.param.value;
}

bool ParamControl::inGripZone(juce::Point<float> p) const
{
    const auto slider = sliderBounds();
    if (p.y < static_cast<float>(slider.getY()) || p.y > static_cast<float>(slider.getBottom()))
        return false;
    return grip_.inZone(p.x, thumbWidth(), static_cast<float>(metrics().ctl));
}

void ParamControl::emit(float value)
{
    value = snapParamValue(row_.param, value);
    if (value == row_.param.value)
        return;
    row_.param.value = value;
    repaint();
    if (onValue)
        onValue(row_.param.id, value);
}

void ParamControl::beginGesture()
{
    if (row_.param.readOnly || gestureOpen_)
        return;
    gestureOpen_ = true;
    if (onGesture)
        onGesture(row_.param.id, GesturePhase::Begin);
}

void ParamControl::dragTo(float normalized)
{
    if (row_.param.readOnly)
        return;
    emit(normalized);
}

void ParamControl::endGesture()
{
    if (!gestureOpen_)
        return;
    gestureOpen_ = false;
    if (onGesture)
        onGesture(row_.param.id, GesturePhase::End);
}

void ParamControl::tapAt(int x)
{
    if (row_.param.readOnly)
        return;
    beginGesture();
    dragTo(paramIsBoolean(row_.param) ? (row_.param.value >= 0.5f ? 0.0f : 1.0f) : valueAtX(x));
    endGesture();
}

void ParamControl::resetToDefault()
{
    if (row_.param.readOnly)
        return;
    beginGesture();
    dragTo(row_.param.defaultValue);
    endGesture();
}

bool ParamControl::commitText(const juce::String& text)
{
    const auto parsed = parseParamInput(row_.param, text.toStdString());
    if (!parsed)
        return false;
    beginGesture();
    dragTo(*parsed);
    endGesture();
    return true;
}

bool ParamControl::editingText() const noexcept
{
    return editor_ != nullptr && editor_->isVisible();
}

void ParamControl::beginTextEdit()
{
    if (row_.param.readOnly)
        return;
    if (!editor_)
    {
        editor_ = std::make_unique<Editor>();
        editor_->setMultiLine(false);
        editor_->setSelectAllWhenFocused(true);
        editor_->setInputRestrictions(8, "0123456789,.-+ %");
        editor_->setJustification(juce::Justification::centred);
        editor_->setTitle(tr("app.plugin.param.valueOf", {{"name", row_.displayName}}));
        editor_->onReturnKey = [this]
        {
            const auto text = editor_->getText();
            closeTextEdit();
            commitText(text);
        };
        editor_->onEscapeKey = [this] { closeTextEdit(); };
        editor_->onFocusLost = [this] { closeTextEdit(); };
        addChildComponent(*editor_);
    }
    const auto& t = tokens();
    editor_->setColour(juce::TextEditor::backgroundColourId, colour(t.surface3));
    editor_->setColour(juce::TextEditor::textColourId, colour(t.fg));
    editor_->setColour(juce::TextEditor::outlineColourId, colour(t.accent));
    editor_->setColour(juce::TextEditor::focusedOutlineColourId, colour(focusRingColour(themeMode())));
    editor_->applyFontToAllText(font(form_ == ParamForm::Card ? TypeRole::Value : TypeRole::ValueSmall));
    editor_->setText(fromStd(paramInputText(row_.param)), false);
    editor_->setBounds(valueBounds());
    editor_->setVisible(true);
    if (isShowing())
        editor_->grabKeyboardFocus();
    repaint();
}

void ParamControl::closeTextEdit()
{
    if (editor_ && editor_->isVisible())
    {
        editor_->setVisible(false);
        repaint();
    }
}

void ParamControl::resized()
{
    grip_.geometryChanged();
    if (editor_ && editor_->isVisible())
        editor_->setBounds(valueBounds());
}

void ParamControl::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto& lm = metrics();
    const auto dm = metricsFor(density(), textScale());
    const auto p = parts();
    const auto& prm = row_.param;
    const bool readOnly = prm.readOnly;
    const bool card = form_ == ParamForm::Card;
    const float radius = static_cast<float>(lm.radiusCard);
    const bool focus = hasKeyboardFocus(false);

    if (card)
    {
        const auto box = getLocalBounds().toFloat();
        g.setColour(colour(t.surface2));
        g.fillRoundedRectangle(box, radius);
        g.setColour(colour(highlighted_ ? t.accent : t.line));
        g.drawRoundedRectangle(box.reduced(0.5f), radius, 1.0f);
    }

    // Pin "Clave": estrella llena = parámetro clave. El estado se lee por la forma (llena o vacía), no sólo por el
    // color.
    if (pinEnabled_ && !p.pin.isEmpty())
    {
        const auto box = p.pin.toFloat().reduced(static_cast<float>(p.pin.getWidth()) * 0.24f);
        drawIcon(g, row_.key ? Icon::StarFilled : Icon::Star, box, colour(row_.key ? t.accent : t.fg2));
    }

    // Nombre. Con coincidencia de búsqueda, sobre un fondo `accentTint`.
    if (highlighted_)
    {
        g.setColour(colour(t.accentTint));
        g.fillRoundedRectangle(p.name.toFloat().reduced(0.0f, static_cast<float>(lm.gap) * 0.5f),
                               static_cast<float>(lm.radiusCard));
    }
    g.setColour(colour(readOnly ? t.fg2 : t.fg));
    g.setFont(font(card ? TypeRole::BodyStrong : TypeRole::Body));
    g.drawText(fromStd(row_.displayName), p.name.reduced(spacing::xs, 0), juce::Justification::centredLeft, true);

    // Carril. Sólo lectura = barra gris (medidor de salida), sin tirador.
    const auto slider = p.slider;
    const float trackH = static_cast<float>(dm.faderTrackWidth);
    const auto track = juce::Rectangle<float>(static_cast<float>(slider.getX()),
                                              static_cast<float>(slider.getCentreY()) - trackH * 0.5f,
                                              static_cast<float>(slider.getWidth()), trackH);
    const float thumbW = static_cast<float>(dm.faderGripWidth) * 0.5f;
    const float travel = std::max(1.0f, track.getWidth() - thumbW);
    const float thumbX = track.getX() + travel * prm.value;
    g.setColour(colour(card ? t.surface3 : t.surface3));
    g.fillRoundedRectangle(track, trackH * 0.5f);
    if (const int intervals = paramIntervals(prm); intervals > 1 && intervals < 24)
    {
        g.setColour(colour(t.fg3));
        for (int i = 0; i <= intervals; ++i)
        {
            const float x =
                track.getX() + thumbW * 0.5f + travel * static_cast<float>(i) / static_cast<float>(intervals);
            g.fillRect(x - 1.0f, track.getBottom() + 2.0f, 2.0f, 4.0f);
        }
    }
    {
        // Marca del valor por defecto
        const float dx = track.getX() + thumbW * 0.5f + travel * prm.defaultValue;
        g.setColour(colour(t.fg3));
        g.fillRect(dx - 1.0f, track.getY() - 5.0f, 2.0f, 4.0f);
    }

    if (readOnly)
    {
        auto bar = track.withWidth(std::max(0.0f, track.getWidth() * prm.value));
        g.setColour(colour(t.fg3));
        g.fillRoundedRectangle(bar, trackH * 0.5f);
    }
    else
    {
        auto filled = track.withWidth(thumbX - track.getX() + thumbW * 0.5f);
        g.setColour(colour(operableFill(focus)));
        g.fillRoundedRectangle(filled, trackH * 0.5f);

        const auto thumb =
            juce::Rectangle<float>(thumbX, static_cast<float>(slider.getCentreY()) - static_cast<float>(lm.ctl) * 0.36f,
                                   thumbW, static_cast<float>(lm.ctl) * 0.72f);
        g.setColour(colour(t.fg));
        g.fillRoundedRectangle(thumb, radius);
        g.setColour(colour(focus ? focusRingColour(themeMode()) : t.bg));
        g.drawRoundedRectangle(thumb, radius, focus ? 3.0f : 1.5f);
    }

    // Alguien más arrastra este control (el plugin desde su ventana o un cliente remoto): borde de aviso
    if (!prm.gestureSource.empty())
    {
        g.setColour(colour(t.bypass));
        g.drawRoundedRectangle(slider.toFloat().expanded(2.0f), radius, 2.0f);
    }

    // Valor en texto (tocarlo lo edita)
    if (!editingText())
    {
        if (card)
        {
            g.setColour(colour(readOnly ? t.fg2 : t.fg));
            g.setFont(font(TypeRole::Value));
            g.drawText(fromStd(paramValueText(prm)), p.value, juce::Justification::centredLeft, true);
        }
        else
        {
            const auto box = p.value.toFloat().reduced(0.5f);
            g.setColour(colour(readOnly ? t.surface2 : t.surface3));
            g.fillRoundedRectangle(box, radius);
            g.setColour(colour(t.line));
            g.drawRoundedRectangle(box, radius, 1.0f);
            g.setColour(colour(readOnly ? t.fg2 : t.fg));
            g.setFont(font(TypeRole::ValueSmall));
            g.drawText(fromStd(paramValueText(prm)), p.value.reduced(spacing::xs, 0), juce::Justification::centred,
                       true);
        }
    }
    if (focus && !readOnly)
        paintFocusRing(g, getLocalBounds().toFloat(), radius);
}

void ParamControl::mouseDown(const juce::MouseEvent& e)
{
    if (pinEnabled_ && pinBounds().contains(e.getPosition())) // WS-074: también en los de sólo lectura
    {
        togglePin();
        return;
    }
    if (row_.param.readOnly)
        return;
    if (editingText())
        return;
    if (!admits(e))
        return; // otro puntero con un agarre ajeno abierto: ni lo reinicia ni lo corta
    toggleOnUp_ = false;
    dragging_ = false;
    grip_.release();
    if (grip_.closeWheelGesture())
        endGesture(); // una rueda recién usada cierra su gesto antes de empezar el del agarre
    if (valueBounds().contains(e.getPosition()))
    {
        beginTextEdit();
        return;
    }
    if (!isShowing() || !hasKeyboardFocus(false))
        grabKeyboardFocus();
    // WS-279: sólo el mando agarra. Un clic o toque en la pista (o en el nombre) sólo da el foco del teclado: ni valor,
    // ni órdenes al motor, ni doble clic.
    if (!inGripZone(e.position))
        return;
    if (e.getNumberOfClicks() > 1)
    {
        resetToDefault(); // doble clic sobre el mando = valor por defecto
        return;
    }
    if (paramIsBoolean(row_.param))
    {
        // Un interruptor no se arrastra: tocar su mando lo conmuta con un gesto completo (begin, valor, end), sin
        // esperar al `mouseUp`: un `mouseUp` perdido no deja el gesto abierto.
        beginGesture();
        dragTo(row_.param.value >= 0.5f ? 0.0f : 1.0f);
        endGesture();
        return;
    }
    // El mando se agarra donde está: no cambia el valor ni abre el gesto hasta que el puntero se mueva.
    const auto grip = grip_.grab(e, thumbWidth(), static_cast<float>(metrics().ctl));
    dragging_ = grip.inZone;
}

bool ParamControl::admits(const juce::MouseEvent& e)
{
    switch (grip_.admit(e))
    {
    case FaderGrip::Admit::Rejected:
        return false;
    case FaderGrip::Admit::Accepted:
        return true;
    case FaderGrip::Admit::AcceptedAfterLostRelease:
        // El dueño ya no está pulsado aunque su `mouseUp` no llegara: se cierra su gesto y el evento nuevo se atiende
        // con normalidad. El control nunca queda bloqueado.
        dragging_ = false;
        endGesture();
        return true;
    }
    return true;
}

void ParamControl::mouseDrag(const juce::MouseEvent& e)
{
    // La segunda comprobación no es redundante: `admits` puede soltar un agarre perdido y poner `dragging_` a falso.
    if (!dragging_ || !admits(e) || !dragging_)
        return;
    const auto d = grip_.drag(e);
    if (!d.moved)
        return; // puntero quieto (p. ej. tras un cambio de geometría o un desplazamiento): no se emite nada
    beginGesture();
    dragTo(valueAtPos(d.target));
}

void ParamControl::mouseUp(const juce::MouseEvent& e)
{
    if (dragging_)
    {
        if (!admits(e) || !dragging_)
            return; // soltar otro puntero no corta el arrastre
        const auto d = grip_.drag(e);
        if (d.moved)
        {
            beginGesture();
            dragTo(valueAtPos(d.target));
        }
        dragging_ = false;
        grip_.release();
    }
    endGesture();
}

void ParamControl::finishDrag()
{
    dragging_ = false;
    grip_.release();
    grip_.closeWheelGesture();
    endGesture();
}

void ParamControl::mouseEnter(const juce::MouseEvent&)
{
    grip_.mouseEnter();
}

void ParamControl::mouseExit(const juce::MouseEvent&)
{
    grip_.mouseExit();
}

void ParamControl::moved()
{
    grip_.geometryChanged();
}

void ParamControl::visibilityChanged()
{
    if (!isVisible())
        finishDrag();
}

void ParamControl::enablementChanged()
{
    if (!isEnabled())
        finishDrag();
}

void ParamControl::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    // Un medidor de salida o el campo de texto abierto no usan la rueda: el evento sube al padre.
    if (row_.param.readOnly || editingText())
    {
        Component::mouseWheelMove(e, wheel);
        return;
    }
    if (grip_.held())
        return; // durante un arrastre la rueda no se reenvía ni mueve nada
    // Unidades del paso: «% del recorrido» en un continuo (1 por muesca, 0,1 con Mayús) y «pasos» en un discreto (uno
    // por muesca, también con Mayús; la rueda suave acumula y aplica sólo pasos enteros).
    const int intervals = paramIntervals(row_.param);
    const auto outcome =
        intervals > 0 ? grip_.wheel(e, wheel, 1.0f, 1.0f, 1.0f) : grip_.wheel(e, wheel, 1.0f, 0.1f, 0.1f);
    if (outcome.kind == FaderGrip::WheelKind::PassToParent)
    {
        Component::mouseWheelMove(e, wheel); // sube al padre: la lista de parámetros sigue desplazándose
        return;
    }
    if (outcome.kind == FaderGrip::WheelKind::Consumed)
        return; // inercia o rueda suave aún sin un paso: la lista no se desplaza a la vez
    const float delta = intervals > 0 ? outcome.stepDb / static_cast<float>(intervals) : outcome.stepDb / 100.0f;
    const float next = snapParamValue(row_.param, row_.param.value + delta);
    if (next == row_.param.value)
        return; // en el tope: consumido, sin orden ni gesto
    if (!grip_.wheelOpen())
    {
        grip_.openWheelGesture();
        beginGesture();
    }
    dragTo(next);
}

bool ParamControl::keyPressed(const juce::KeyPress& key)
{
    if (pinEnabled_ && key.getModifiers().isCommandDown() == false && key.getTextCharacter() == 'k')
    {
        togglePin(); // WS-074: atajo de teclado del pin "Clave"
        return true;
    }
    if (row_.param.readOnly)
        return false;
    int direction = 0;
    if (key == juce::KeyPress::leftKey || key == juce::KeyPress::downKey)
        direction = -1;
    else if (key == juce::KeyPress::rightKey || key == juce::KeyPress::upKey)
        direction = 1;
    else if (key.isKeyCode(juce::KeyPress::leftKey) || key.isKeyCode(juce::KeyPress::downKey))
        direction = -1;
    else if (key.isKeyCode(juce::KeyPress::rightKey) || key.isKeyCode(juce::KeyPress::upKey))
        direction = 1;
    if (direction != 0)
    {
        beginGesture();
        dragTo(stepParamValue(row_.param, direction, key.getModifiers().isShiftDown()));
        endGesture();
        return true;
    }
    if (key == juce::KeyPress::homeKey)
    {
        resetToDefault();
        return true;
    }
    if (key == juce::KeyPress::returnKey)
    {
        beginTextEdit();
        return true;
    }
    return false;
}

std::unique_ptr<juce::AccessibilityHandler> ParamControl::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(*this, juce::AccessibilityRole::slider);
}

// ---------------------------------------------------------------------------------------------------------------------
// SectionHeader
// ---------------------------------------------------------------------------------------------------------------------
void SectionHeader::setLabel(const juce::String& label)
{
    if (label_ == label)
        return;
    label_ = label;
    setTitle(label_);
    repaint();
}

void SectionHeader::setInfo(const juce::String& info)
{
    if (info_ == info)
        return;
    info_ = info;
    repaint();
}

void SectionHeader::setKey(bool key)
{
    key_ = key;
    help::set(*this, key ? "plugin.section-key" : "plugin.section-group");
    setWantsKeyboardFocus(!key);
    repaint();
}

void SectionHeader::setOpen(bool open)
{
    if (open_ == open)
        return;
    open_ = open;
    repaint();
    if (auto* handler = getAccessibilityHandler())
        handler->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
}

void SectionHeader::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto& m = metrics();
    const auto bounds = getLocalBounds().toFloat();
    const float radius = static_cast<float>(m.radiusCard);
    const int side = std::clamp(m.ctl / 2, 16, 24);
    auto area = getLocalBounds().reduced(m.gap, 0);
    const auto iconBox = [&](juce::Rectangle<int>& a)
    {
        auto r = a.removeFromLeft(side);
        a.removeFromLeft(m.gap);
        return juce::Rectangle<float>(static_cast<float>(r.getX()),
                                      (static_cast<float>(getHeight()) - static_cast<float>(side)) * 0.5f,
                                      static_cast<float>(side), static_cast<float>(side));
    };
    if (key_)
    {
        drawIcon(g, Icon::StarFilled, iconBox(area), colour(t.accent));
    }
    else
    {
        g.setColour(colour(t.surface2));
        g.fillRoundedRectangle(bounds, radius);
        g.setColour(colour(t.line));
        g.drawRoundedRectangle(bounds.reduced(0.5f), radius, 1.0f);
        drawIcon(g, open_ ? Icon::ChevronDown : Icon::ChevronRight, iconBox(area), colour(t.fg2));
    }
    const auto infoFont = font(TypeRole::Caption);
    const int infoW = info_.isEmpty() ? 0 : std::min(textWidthOf(infoFont, info_) + m.gap, area.getWidth() / 2);
    auto infoArea = area.removeFromRight(infoW);
    g.setColour(colour(t.fg));
    g.setFont(font(key_ ? TypeRole::Heading : TypeRole::BodyStrong));
    g.drawText(label_, area, juce::Justification::centredLeft, true);
    if (infoW > 0)
    {
        g.setColour(colour(t.fg2));
        g.setFont(infoFont);
        g.drawText(info_, infoArea, juce::Justification::centredRight, true);
    }
    if (!key_ && hasKeyboardFocus(false))
        paintFocusRing(g, bounds, radius);
}

void SectionHeader::mouseDown(const juce::MouseEvent&)
{
    if (!key_ && onToggle)
        onToggle();
}

bool SectionHeader::keyPressed(const juce::KeyPress& key)
{
    if (!key_ && (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey))
    {
        if (onToggle)
            onToggle();
        return true;
    }
    return false;
}

std::unique_ptr<juce::AccessibilityHandler> SectionHeader::createAccessibilityHandler()
{
    if (key_)
        return std::make_unique<juce::AccessibilityHandler>(*this, juce::AccessibilityRole::staticText);
    return std::make_unique<juce::AccessibilityHandler>(
        *this, juce::AccessibilityRole::button,
        juce::AccessibilityActions().addAction(juce::AccessibilityActionType::press,
                                               [this]
                                               {
                                                   if (onToggle)
                                                       onToggle();
                                               }));
}

// ---------------------------------------------------------------------------------------------------------------------
// LetterButton
// ---------------------------------------------------------------------------------------------------------------------
void LetterButton::setText(const juce::String& text)
{
    text_ = text;
    repaint();
}

void LetterButton::setToggled(bool toggled)
{
    if (toggled_ == toggled)
        return;
    toggled_ = toggled;
    repaint();
    if (auto* handler = getAccessibilityHandler())
        handler->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
}

int LetterButton::idealWidth() const
{
    return std::max(metrics().ctl, 2 * (metrics().gap + 4) + textWidthOf(font(TypeRole::BodyStrong), text_));
}

void LetterButton::paint(juce::Graphics& g)
{
    if (!isEnabled())
        g.beginTransparencyLayer(0.45f); // WS-226: inactivo = atenuado
    const auto& t = tokens();
    const auto bounds = getLocalBounds().toFloat();
    const float radius = static_cast<float>(metrics().radiusCard);
    std::uint32_t fill = toggled_ ? t.accent : (pressed_ ? t.surface2 : t.surface3);
    g.setColour(colour(fill));
    g.fillRoundedRectangle(bounds, radius);
    if (!toggled_)
    {
        g.setColour(colour(t.line));
        g.drawRoundedRectangle(bounds.reduced(0.5f), radius, 1.0f);
    }
    g.setColour(colour(toggled_ ? t.onAccent : t.fg));
    g.setFont(font(TypeRole::BodyStrong));
    g.drawText(text_, getLocalBounds(), juce::Justification::centred, true);
    if (hasKeyboardFocus(false))
        paintFocusRing(g, bounds, radius);
    if (!isEnabled())
        g.endTransparencyLayer();
}

void LetterButton::mouseDown(const juce::MouseEvent&)
{
    if (!isEnabled())
        return;
    pressed_ = true;
    repaint();
}

void LetterButton::mouseUp(const juce::MouseEvent& e)
{
    const bool fire = isEnabled() && pressed_ && getLocalBounds().contains(e.getPosition());
    pressed_ = false;
    repaint();
    if (fire && onClick)
        onClick();
}

bool LetterButton::keyPressed(const juce::KeyPress& key)
{
    if (!isEnabled())
        return false;
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        if (onClick)
            onClick();
        return true;
    }
    return false;
}

std::unique_ptr<juce::AccessibilityHandler> LetterButton::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(
        *this, juce::AccessibilityRole::toggleButton,
        juce::AccessibilityActions().addAction(juce::AccessibilityActionType::press,
                                               [this]
                                               {
                                                   if (onClick)
                                                       onClick();
                                               }));
}

// ---------------------------------------------------------------------------------------------------------------------
// ParamList
// ---------------------------------------------------------------------------------------------------------------------
ParamList::ParamList() = default;
ParamList::~ParamList() = default;

ParamControl* ParamList::control(int index)
{
    return index >= 0 && index < controlCount() ? controls_[static_cast<std::size_t>(index)].get() : nullptr;
}

ParamControl* ParamList::controlFor(ParamId id)
{
    for (auto& c : controls_)
        if (c->row().param.id == id)
            return c.get();
    return nullptr;
}

void ParamList::setOpenState(GroupOpenState* state)
{
    open_ = state;
    layoutRows();
}

void ParamList::setKeyInfo(const juce::String& info)
{
    if (keyInfo_ == info)
        return;
    keyInfo_ = info;
    for (std::size_t i = 0; i < sections_.size() && i < headers_.size(); ++i)
        if (sections_[i].kind == Section::Kind::Key && headers_[i])
            headers_[i]->setInfo(keyInfo_);
}

void ParamList::setState(const PluginScreenState& state, bool force)
{
    // Secciones: Clave (si hay), grupos plegables o, si todo es un solo grupo sin nombre, filas sin cabecera.
    std::vector<Section> sections;
    const bool plain = state.groups.size() == 1 && state.groups[0].name.empty() && !state.groups[0].key;
    bool hasKey = false;
    for (const auto& g : state.groups)
        hasKey = hasKey || g.key;
    int groupIndex = 0;
    for (const auto& g : state.groups)
    {
        Section s;
        s.name = g.name;
        s.first = g.first;
        s.count = g.count;
        s.kind = g.key ? Section::Kind::Key : (plain ? Section::Kind::Plain : Section::Kind::Group);
        s.label = g.key ? tr("app.plugin.section.key")
                        : (g.name.empty() ? tr("app.plugin.section.general") : fromStd(g.name));
        if (s.kind == Section::Kind::Group)
            s.defaultOpen = !hasKey && groupIndex == 0;
        if (s.kind == Section::Kind::Group)
            ++groupIndex;
        sections.push_back(std::move(s));
    }
    const auto formOf = [&](std::size_t paramIndex)
    {
        for (const auto& s : sections)
            if (static_cast<int>(paramIndex) >= s.first && static_cast<int>(paramIndex) < s.first + s.count)
                return s.kind == Section::Kind::Key ? ParamForm::Card : ParamForm::Row;
        return ParamForm::Row;
    };

    bool same = controls_.size() == state.params.size();
    for (std::size_t i = 0; same && i < controls_.size(); ++i)
        same = controls_[i]->row().param.id == state.params[i].param.id && controls_[i]->form() == formOf(i);

    bool sectionsSame = sections.size() == sections_.size();
    for (std::size_t i = 0; sectionsSame && i < sections.size(); ++i)
        sectionsSame = sections[i].kind == sections_[i].kind && sections[i].name == sections_[i].name &&
                       sections[i].first == sections_[i].first && sections[i].count == sections_[i].count;

    if (!same)
    {
        removeAllChildren();
        headers_.clear();
        controls_.clear();
        sectionsSame = false;
        for (std::size_t i = 0; i < state.params.size(); ++i)
        {
            auto c = std::make_unique<ParamControl>();
            c->setStyle(themeMode(), density(), textScale());
            c->setForm(formOf(i));
            c->onValue = [this](ParamId id, float v)
            {
                if (onValue)
                    onValue(id, v);
            };
            c->onGesture = [this](ParamId id, GesturePhase phase)
            {
                if (onGesture)
                    onGesture(id, phase);
            };
            c->onPinToggle = [this](ParamId id)
            {
                if (onPinToggle)
                    onPinToggle(id);
            };
            c->setPinEnabled(pinEnabled_);
            c->setRow(state.params[i]);
            addAndMakeVisible(*c);
            controls_.push_back(std::move(c));
        }
    }
    else
        for (std::size_t i = 0; i < controls_.size(); ++i)
        {
            controls_[i]->setPinEnabled(pinEnabled_);
            controls_[i]->setRow(state.params[i], force);
        }

    if (!sectionsSame || headers_.size() != sections.size())
    {
        sections_ = std::move(sections);
        headers_.clear();
        for (std::size_t i = 0; i < sections_.size(); ++i)
        {
            if (sections_[i].kind == Section::Kind::Plain)
            {
                headers_.push_back(nullptr);
                continue;
            }
            auto h = std::make_unique<SectionHeader>();
            h->setStyle(themeMode(), density(), textScale());
            h->setKey(sections_[i].kind == Section::Kind::Key);
            h->setLabel(sections_[i].label);
            h->onToggle = [this, i] { toggleSection(static_cast<int>(i)); };
            addAndMakeVisible(*h);
            headers_.push_back(std::move(h));
        }
    }
    else
        sections_ = std::move(sections);
    for (std::size_t i = 0; i < sections_.size() && i < headers_.size(); ++i)
        if (sections_[i].kind == Section::Kind::Key && headers_[i])
            headers_[i]->setInfo(keyInfo_);
    layoutRows();
    repaint();
}

void ParamList::setPinEnabled(bool enabled)
{
    pinEnabled_ = enabled;
    for (auto& c : controls_)
        c->setPinEnabled(enabled);
}

bool ParamList::matches(int controlIndex) const
{
    return filter_.empty() || paramMatches(controls_[static_cast<std::size_t>(controlIndex)]->row(), filter_);
}

int ParamList::sectionMatches(const Section& s) const
{
    int n = 0;
    for (int i = s.first; i < s.first + s.count && i < controlCount(); ++i)
        if (matches(i))
            ++n;
    return n;
}

bool ParamList::sectionOpen(const Section& s) const
{
    if (s.kind != Section::Kind::Group)
        return true;
    if (!filter_.empty())
        return true; // buscar despliega los grupos con coincidencias
    return open_ != nullptr ? open_->isOpen(s.name, s.defaultOpen) : ownOpen_.isOpen(s.name, s.defaultOpen);
}

void ParamList::setFilter(const std::string& normalizedQuery)
{
    if (filter_ == normalizedQuery)
        return;
    filter_ = normalizedQuery;
    layoutRows();
    repaint();
    if (onSectionsChanged)
        onSectionsChanged();
}

int ParamList::matchCount() const noexcept
{
    int n = 0;
    for (int i = 0; i < controlCount(); ++i)
        if (matches(i))
            ++n;
    return n;
}

int ParamList::visibleControlCount() const noexcept
{
    int n = 0;
    for (const auto& c : controls_)
        if (c->isVisible())
            ++n;
    return n;
}

bool ParamList::sectionIsKey(int index) const
{
    return index >= 0 && index < sectionCount() &&
           sections_[static_cast<std::size_t>(index)].kind == Section::Kind::Key;
}

bool ParamList::sectionIsOpen(int index) const
{
    return index >= 0 && index < sectionCount() && sectionOpen(sections_[static_cast<std::size_t>(index)]);
}

juce::String ParamList::sectionLabel(int index) const
{
    return index >= 0 && index < sectionCount() ? sections_[static_cast<std::size_t>(index)].label : juce::String();
}

SectionHeader* ParamList::sectionHeader(int index)
{
    return index >= 0 && index < static_cast<int>(headers_.size()) ? headers_[static_cast<std::size_t>(index)].get()
                                                                   : nullptr;
}

bool ParamList::toggleSection(int index)
{
    if (index < 0 || index >= sectionCount())
        return false;
    const auto& s = sections_[static_cast<std::size_t>(index)];
    if (s.kind != Section::Kind::Group)
        return false;
    (open_ != nullptr ? *open_ : ownOpen_).toggle(s.name, s.defaultOpen);
    layoutRows();
    repaint();
    if (onSectionsChanged)
        onSectionsChanged();
    return true;
}

bool ParamList::hasGroups() const
{
    for (const auto& s : sections_)
        if (s.kind == Section::Kind::Group)
            return true;
    return false;
}

bool ParamList::allOpen() const
{
    bool any = false;
    for (const auto& s : sections_)
        if (s.kind == Section::Kind::Group)
        {
            any = true;
            if (!(open_ != nullptr ? open_->isOpen(s.name, s.defaultOpen) : ownOpen_.isOpen(s.name, s.defaultOpen)))
                return false;
        }
    return any;
}

void ParamList::setAllOpen(bool open)
{
    std::vector<std::string> names;
    for (const auto& s : sections_)
        if (s.kind == Section::Kind::Group)
            names.push_back(s.name);
    (open_ != nullptr ? *open_ : ownOpen_).setAll(names, open);
    layoutRows();
    repaint();
    if (onSectionsChanged)
        onSectionsChanged();
}

void ParamList::relayout()
{
    layoutRows();
    repaint();
}

ParamList::Layout ParamList::computeLayout(int width) const
{
    const auto& m = metrics();
    Layout out;
    out.header.assign(sections_.size(), {});
    out.panel.assign(sections_.size(), {});
    out.control.assign(controls_.size(), {});
    out.shown.assign(controls_.size(), false);
    const bool filtering = !filter_.empty();
    const int cardH = ParamControl::cardHeight(m);
    int y = m.gap;
    int shownTotal = 0;
    for (std::size_t si = 0; si < sections_.size(); ++si)
    {
        const auto& s = sections_[si];
        const bool visibleSection = !filtering || sectionMatches(s) > 0;
        const int last = std::min(s.first + s.count, controlCount());
        if (!visibleSection)
        {
            for (int i = s.first; i < last; ++i)
                out.control[static_cast<std::size_t>(i)] = {m.gap, y, std::max(1, width - 2 * m.gap), m.ctl};
            continue;
        }
        if (s.kind == Section::Kind::Key)
        {
            out.header[si] = {0, y, width, m.ctl};
            y += m.ctl + m.gap;
            std::vector<int> shown;
            for (int i = s.first; i < last; ++i)
                if (matches(i))
                    shown.push_back(i);
                else
                    out.control[static_cast<std::size_t>(i)] = {0, y, std::max(1, width), cardH};
            const auto grid = keyGrid(width, static_cast<int>(shown.size()), m);
            out.keyColumns = grid.columns;
            for (std::size_t k = 0; k < shown.size(); ++k)
            {
                const int col = static_cast<int>(k) % grid.columns;
                const int row = static_cast<int>(k) / grid.columns;
                // la última columna absorbe el redondeo del reparto
                const int x = col * (grid.cardWidth + m.gap);
                const int w = col == grid.columns - 1 ? width - x : grid.cardWidth;
                out.control[static_cast<std::size_t>(shown[k])] = {x, y + row * (cardH + m.gap), w, cardH};
                out.shown[static_cast<std::size_t>(shown[k])] = true;
                ++shownTotal;
            }
            y += grid.rows * (cardH + m.gap);
        }
        else if (s.kind == Section::Kind::Plain)
        {
            for (int i = s.first; i < last; ++i)
            {
                if (!matches(i))
                {
                    out.control[static_cast<std::size_t>(i)] = {0, y, width, m.ctl};
                    continue;
                }
                out.control[static_cast<std::size_t>(i)] = {0, y, width, m.ctl};
                out.shown[static_cast<std::size_t>(i)] = true;
                ++shownTotal;
                y += m.ctl + m.gap;
            }
        }
        else
        {
            out.header[si] = {0, y, width, m.ctl};
            y += m.ctl;
            const int rowW = std::max(1, width - 2 * m.gap);
            if (sectionOpen(s))
            {
                const int panelTop = y + m.gap / 2;
                int ry = panelTop + m.gap;
                for (int i = s.first; i < last; ++i)
                {
                    if (!matches(i))
                    {
                        out.control[static_cast<std::size_t>(i)] = {m.gap, ry, rowW, m.ctl};
                        continue;
                    }
                    out.control[static_cast<std::size_t>(i)] = {m.gap, ry, rowW, m.ctl};
                    out.shown[static_cast<std::size_t>(i)] = true;
                    ++shownTotal;
                    ry += m.ctl + m.gap;
                }
                out.panel[si] = {0, panelTop, width, ry - panelTop};
                y = ry;
            }
            else
                for (int i = s.first; i < last; ++i)
                    out.control[static_cast<std::size_t>(i)] = {m.gap, y, rowW, m.ctl};
            y += m.gap;
        }
    }
    if (filtering && shownTotal == 0)
        y += 3 * m.ctl; // sitio para el aviso «Ningún parámetro coincide»
    out.height = y;
    return out;
}

int ParamList::idealHeight(int width) const
{
    return computeLayout(width).height;
}

void ParamList::layoutRows()
{
    const auto layout = computeLayout(getWidth());
    keyColumns_ = layout.keyColumns;
    panels_ = layout.panel;
    const bool filtering = !filter_.empty();
    for (std::size_t i = 0; i < controls_.size(); ++i)
    {
        controls_[i]->setBounds(layout.control[i]);
        controls_[i]->setVisible(layout.shown[i]);
        controls_[i]->setHighlighted(filtering && layout.shown[i]);
    }
    for (std::size_t si = 0; si < headers_.size() && si < sections_.size(); ++si)
    {
        auto* h = headers_[si].get();
        if (h == nullptr)
            continue;
        h->setVisible(!layout.header[si].isEmpty());
        h->setBounds(layout.header[si]);
        if (sections_[si].kind == Section::Kind::Group)
        {
            h->setOpen(sectionOpen(sections_[si]));
            const int total = sections_[si].count;
            const int shown = filtering ? sectionMatches(sections_[si]) : total;
            h->setInfo(filtering && shown != total
                           ? tr("app.plugin.list.info.filtered", {{"shown", shown}, {"total", total}})
                           : tr("app.plugin.list.info.count", {{"count", total}}));
        }
    }
}

void ParamList::resized()
{
    layoutRows();
}

void ParamList::styleChanged()
{
    for (auto& c : controls_)
        c->setStyle(themeMode(), density(), textScale());
    for (auto& h : headers_)
        if (h)
            h->setStyle(themeMode(), density(), textScale());
    layoutRows();
    repaint();
}

void ParamList::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    g.fillAll(colour(t.bg));
    const float radius = static_cast<float>(metrics().radiusCard);
    for (const auto& r : panels_)
    {
        if (r.isEmpty())
            continue;
        g.setColour(colour(t.surface));
        g.fillRoundedRectangle(r.toFloat(), radius);
        g.setColour(colour(t.line));
        g.drawRoundedRectangle(r.toFloat().reduced(0.5f), radius, 1.0f);
    }
    if (!filter_.empty() && visibleControlCount() == 0)
    {
        g.setColour(colour(t.fg2));
        g.setFont(font(TypeRole::Body));
        g.drawFittedText(tr("app.plugin.list.noMatch"),
                         getLocalBounds().withTrimmedTop(metrics().gap).withHeight(3 * metrics().ctl),
                         juce::Justification::centred, 2);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// PluginScreen
// ---------------------------------------------------------------------------------------------------------------------
// WS-092: ganchos de seguimiento del editor incrustado. Vigila el movimiento y el tamaño de la pantalla y de todos sus
// padres hasta la ventana de nivel superior (ComponentMovementWatcher), los cambios de foco (la app pasa a primer plano
// y el sistema la sube sobre el editor) y lleva dos temporizadores: uno de 16 ms que coalesce los envíos de
// `editor.show` (como mucho uno por fotograma y uno final al soltar) y otro de 250 ms mientras haya editor que vigilar
// (minimizar, orden Z, `editor.open` sin respuesta).
class PluginScreen::SyncHooks final : public juce::ComponentMovementWatcher, private juce::FocusChangeListener
{
public:
    explicit SyncHooks(PluginScreen& owner) : juce::ComponentMovementWatcher(&owner), owner_(owner)
    {
        follow_.owner = &owner;
        watch_.owner = &owner;
        juce::Desktop::getInstance().addFocusChangeListener(this);
    }
    ~SyncHooks() override
    {
        juce::Desktop::getInstance().removeFocusChangeListener(this);
    }

    void startFollow()
    {
        if (!follow_.isTimerRunning())
            follow_.startTimer(kFollowIntervalMs);
    }
    void setWatching(bool on)
    {
        if (on && !watch_.isTimerRunning())
            watch_.startTimer(kWatchIntervalMs);
        else if (!on && watch_.isTimerRunning())
            watch_.stopTimer();
    }
    void stopAll()
    {
        follow_.stopTimer();
        watch_.stopTimer();
    }
    [[nodiscard]] bool isWatching() const
    {
        return watch_.isTimerRunning();
    }

    static constexpr int kFollowIntervalMs = 16;
    static constexpr int kWatchIntervalMs = 250;

private:
    struct FollowTimer final : juce::Timer
    {
        PluginScreen* owner = nullptr;
        void timerCallback() override
        {
            if (owner->followDirty_)
                owner->flushFollow();
            else
                stopTimer(); // sin cambios desde el último envío: el envío final ya salió
        }
    };
    struct WatchTimer final : juce::Timer
    {
        PluginScreen* owner = nullptr;
        void timerCallback() override
        {
            owner->pollWindow();
        }
    };

    // ComponentMovementWatcher sólo avisa de movimientos RELATIVOS a la ventana de nivel superior; mover la propia
    // ventana de la app por el escritorio no lo es. Se escucha también el aviso de cada antecesor, la ventana incluida.
    void componentMovedOrResized(juce::Component& c, bool wasMoved, bool wasResized) override
    {
        juce::ComponentMovementWatcher::componentMovedOrResized(c, wasMoved, wasResized);
        owner_.scheduleFollow();
    }
    void componentMovedOrResized(bool, bool) override
    {
        owner_.scheduleFollow();
    }
    void componentPeerChanged() override
    {
        owner_.scheduleFollow();
    }
    void componentVisibilityChanged() override
    {
        owner_.onShowingChanged();
    }
    void globalFocusChanged(juce::Component*) override
    {
        owner_.onFocusChanged();
    }

    PluginScreen& owner_;
    FollowTimer follow_;
    WatchTimer watch_;
};

// WS-123: avisos de EditorOwnership (soltar y recuperar, reabrir con dueño).
class PluginScreen::OwnerListener final : public EditorOwnership::Listener
{
public:
    explicit OwnerListener(PluginScreen& owner) : owner_(owner)
    {
    }
    void ownershipChanged() override
    {
        owner_.ownershipChanged();
    }
    bool reopenOwned(PluginId plugin) override
    {
        return owner_.reopenOwned(plugin);
    }

private:
    PluginScreen& owner_;
};

PluginScreen::PluginScreen(IRackSource& source)
    : source_(source), windowSync_(EditorWindowSync::createNative()), chainColumn_(source)
{
    setTitle(tr("app.plugin.screen.title"));
    setWantsKeyboardFocus(true);
    for (auto* c : std::initializer_list<juce::Component*>{
             &back_,          &previous_,    &next_,       &bypass_,    &editor_,       &params_,
             &float_,         &closeAll_,    &more_,       &tabs_,      &viewport_,     &resetKeys_,
             &listen_,        &abA_,         &abB_,        &copyAb_,    &openAll_,      &clearSearch_,
             &search_,        &abChip_,      &bypassChip_, &showChip_,  &noEditorChip_, &dockBack_,
             &channelColumn_, &chainColumn_, &inputStrip_, &stripEdge_, &channelEdge_,  &addFirst_})
        addAndMakeVisible(*c);
    addChildComponent(scrim_); // WS-229 (a): velo transparente del lateral de la biblioteca (último hijo: encima)
    scrim_.onTap = [this] { dismissLibrary(); };
    tabs_.setPluginTabsVisible(
        false); // WS-209 (c): las pestañas pasan a la columna de la cadena; la fila lleva el título
    help::set(back_, "plugin.back");
    help::set(previous_, "plugin.previous");
    help::set(next_, "plugin.next");
    help::set(bypass_, "plugin.bypass");
    help::set(editor_, "plugin.editor");
    help::set(params_, "plugin.params");
    help::set(float_, "plugin.float");
    help::set(closeAll_, "plugin.close-all");
    help::set(more_, "plugin.more");
    help::set(resetKeys_, "plugin.reset-keys");
    help::set(listen_, "plugin.listen");
    help::set(abA_, "plugin.ab-a");
    help::set(abB_, "plugin.ab-b");
    help::set(copyAb_, "plugin.copy-ab");
    help::set(openAll_, "plugin.open-all");
    help::set(clearSearch_, "plugin.clear-search");
    help::set(search_, "plugin.search");
    help::set(dockBack_, "plugin.dock-back");
    help::set(addFirst_, "plugin.add-first"); // WS-226
    addFirst_.onClick = [this] { requestAddAfter(); };
    addFirst_.setVisible(false);
    dockBack_.setVisible(false);
    resetKeys_.setVisible(false);
    resetKeys_.setTitle(tr("app.plugin.resetKeys.title"));
    resetKeys_.onClick = [this] { resetKeyParams(); };
    viewport_.setViewedComponent(&list_, false);
    viewport_.setScrollBarsShown(true, false);
    viewport_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover);

    back_.setIcon(Icon::Back);
    back_.setText(tr("app.plugin.bar.back"));
    previous_.setIcon(Icon::ChevronLeft);
    next_.setIcon(Icon::ChevronRight);
    bypass_.setIcon(Icon::Bypass);
    bypass_.setTone(ButtonTone::Bypass);
    editor_.setIcon(Icon::Editor);
    editor_.setText(tr("app.plugin.bar.editor"));
    params_.setIcon(Icon::GenericUi);
    params_.setText(tr("app.plugin.bar.params"));
    float_.setIcon(Icon::OpenExternal);
    float_.setText(tr("app.plugin.bar.float"));
    closeAll_.setIcon(Icon::Close);
    closeAll_.setText(tr("app.plugin.bar.closeAll"));
    closeAll_.setAccessibleName(tr("app.plugin.bar.closeAll.a11y"));
    closeAll_.setVisible(false);
    more_.setIcon(Icon::More);
    more_.setAccessibleName(tr("app.plugin.bar.more.a11y"));
    more_.setVisible(false);
    more_.onClick = [this] { showMoreMenu(); };
    back_.setAccessibleName(tr("app.plugin.bar.back.a11y"));
    previous_.setAccessibleName(tr("app.plugin.nav.previous"));
    next_.setAccessibleName(tr("app.plugin.nav.next"));
    bypass_.setAccessibleName(tr("app.plugin.bar.bypass"));
    editor_.setAccessibleName(tr("app.plugin.bar.editor.a11y"));
    params_.setAccessibleName(tr("app.plugin.bar.params.a11y"));
    float_.setAccessibleName(tr("app.plugin.bar.float.a11y"));

    back_.onClick = [this] { close(); };
    previous_.onClick = [this] { goPrevious(); };
    next_.onClick = [this] { goNext(); };
    editor_.onClick = [this] { openEditor(true); }; // WS-113: sólo se ve tras un rechazo del motor (reintentar)
    params_.onClick = [this]
    {
        if (paramsSheet_)
            closeParamsSheet();
        else
            openParamsSheet();
    };
    float_.onClick = [this] { floatEditor(true); };
    closeAll_.onClick = [this]
    {
        if (onCloseAllFloating)
            onCloseAllFloating();
    };
    dockBack_.onClick = [this] { dockFloating(); };
    tabs_.onTab = [this](PluginId id) { switchToPlugin(id); };
    tabs_.onChannel = [this](ChannelId id) { switchToChannel(id); };
    tabs_.onAdd = [this] { requestAddAfter(); };
    bypass_.onClick = [this] { toggleBypass(); };

    list_.onValue = [this](ParamId id, float value) { report(source_.setParam({plugin_, id}, value)); };
    list_.onGesture = [this](ParamId id, GesturePhase phase) { report(source_.paramGesture({plugin_, id}, phase)); };
    list_.onPinToggle = [this](ParamId id) { toggleKeyParam(id); };
    list_.onSectionsChanged = [this]
    {
        resized();
        updateTools();
    };

    // WS-079: herramientas de la UI genérica
    listen_.setText(tr("app.plugin.listen.button"));
    listen_.setIcon(Icon::Headphones); // WS-141: icono propio (antes Icon::Live, el glifo del modo Directo)
    listen_.setLatching(true);         // WS-229 (c): un toque fija, otro apaga; mantener es momentáneo
    listen_.setTitle(tr("app.plugin.listen.button.title"));
    listen_.onPress = [this] { beginListening(); };
    listen_.onRelease = [this] { endListening(); };

    abA_.setText("A");
    abB_.setText("B");
    abA_.setTitle(tr("app.plugin.ab.a.title"));
    abB_.setTitle(tr("app.plugin.ab.b.title"));
    abA_.onClick = [this] { switchAb(AbSlot::A); };
    abB_.onClick = [this] { switchAb(AbSlot::B); };
    copyAb_.setIcon(Icon::Copy);
    copyAb_.setText(tr("app.plugin.ab.copy"));
    copyAb_.setAccessibleName(tr("app.plugin.ab.copy.a11y"));
    copyAb_.onClick = [this] { copyAToB(); };
    openAll_.setIcon(Icon::ChevronDown);
    openAll_.setText(tr("app.plugin.list.openAll"));
    openAll_.onClick = [this] { openAllGroups(!list_.allOpen()); };
    clearSearch_.setIcon(Icon::Close);
    clearSearch_.setAccessibleName(tr("app.plugin.search.clear"));
    clearSearch_.onClick = [this] { setSearch({}); };
    clearSearch_.setVisible(false);

    search_.setMultiLine(false);
    search_.setReturnKeyStartsNewLine(false);
    search_.setJustification(juce::Justification::centredLeft);
    search_.setBorder(juce::BorderSize<int>(0, 6, 0, 6));
    search_.setIndents(0, 0);
    search_.setTitle(tr("app.plugin.search.title"));
    search_.setTextToShowWhenEmpty(tr("app.plugin.search.hint"), Theme().textSecondary());
    search_.onTextChange = [this]
    {
        searchNormalized_ = normalizeSearch(search_.getText().toStdString());
        list_.setFilter(searchNormalized_);
        updateTools();
        resized();
    };
    search_.onEscapeKey = [this]
    {
        if (search_.getText().isNotEmpty())
            setSearch({});
        else
            search_.unfocusAllComponents();
    };
    search_.onReturnKey = [this] { search_.unfocusAllComponents(); };

    abChip_.setKind(ChipKind::Neutral);
    bypassChip_.setKind(ChipKind::Bypass);
    showChip_.setKind(ChipKind::Lock);
    showChip_.setText(tr("app.plugin.chip.show"));
    noEditorChip_.setKind(ChipKind::Neutral);
    noEditorChip_.setText(tr("app.plugin.chip.noEditor"));
    for (auto* chip : {&abChip_, &bypassChip_, &showChip_, &noEditorChip_})
        chip->setVisible(false);
    for (auto* c : std::initializer_list<juce::Component*>{&abA_, &abB_, &copyAb_, &openAll_, &clearSearch_, &search_})
        c->setVisible(false);

    // WS-209 (b): fader y mute de la columna son los del canal; mandan las mismas órdenes que la tira del Rack
    channelColumn_.onTrim = [this](ChannelId channel, float db) { report(source_.setTrimDb(channel, db)); };
    channelColumn_.onMute = [this](ChannelId channel, bool on) { report(source_.setMute(channel, on)); };
    // WS-214: la ganancia de entrada de la cadena (franja a la izquierda); viva con SHOW (es mezcla, como el fader)
    inputStrip_.onGain = [this](float db, bool) { applyStrip(db); };
    listenRenew_.onTick = [this]
    {
        // Regla única a prueba de olvidos: en CADA vuelta el botón sigue pulsado, es realmente visible (él y todos sus
        // padres) y la pantalla sigue siendo la del mismo canal; si no, se suelta (un solo `false`) y se para.
        const auto stillValid = [this]
        {
            auto& b = inputStrip_.listenButton();
            if (!b.held() || !b.pressCauseActive() || !(listenChannel_ == state_.channel) ||
                !(inputStrip_.channel() == listenChannel_) || source_.connectionEpoch() != inputEpoch_)
                return false;
            for (const juce::Component* c = &b; c != nullptr; c = c->getParentComponent())
                if (!c->isVisible())
                    return false;
            return true;
        };
        if (inputRenew_)
        {
            if (!stillValid())
            {
                inputRenew_ = false;
                inputStrip_.releaseListen();
            }
            else
            {
                // renovar es repetir `true`; se para sola si cae la conexión o el motor la rechaza
                const auto result =
                    listenChannel_.isValid() ? source_.setInputListen(listenChannel_, true) : CommandResult::Invalid;
                if (result != CommandResult::Ok && result != CommandResult::NoChange)
                {
                    inputRenew_ = false;
                    inputStrip_.releaseListen(); // WS-220 (b): sin conexión la escucha local se suelta y no se reanuda
                }
                else if (source_.inputListenRefused(listenChannel_))
                    inputRenew_ = false;
            }
        }
        if (pluginRenew_)
            renewPluginListen(); // WS-220 (b): «Escuchar sin plugin», con la misma regla y el mismo temporizador
        syncListenTimer();
    };
    inputStrip_.onListen = [this](ChannelId channel, bool on) // WS-219 (b3): momentánea; nada la bloquea (ni SHOW)
    {
        if (on)
        {
            listenChannel_ = channel;
            inputRenew_ = true;
            inputEpoch_ = source_.connectionEpoch();
        }
        else
        {
            inputRenew_ = false;
            listenChannel_ = ChannelId{};
        }
        syncListenTimer(); // kInputListenRenewMs = 500
        // Los anuncios salen del ESTADO publicado (`refreshChannelColumn`), no del gesto
        const auto result = source_.setInputListen(channel, on);
        if (on && result != CommandResult::Ok && result != CommandResult::NoChange)
            report(result);
    };

    chainColumn_.onSelect = [this](PluginId id) { switchToPlugin(id); };
    chainColumn_.onBypass = [this](PluginId id, bool on) { report(source_.setBypass(id, on)); };
    chainColumn_.onAdd = [this] { requestAddAfter(); };
    chainColumn_.onToggleFold = [this] { toggleSideFold(); };
    channelColumn_.onToggleFold = [this] { toggleChannelFold(); };
    wireFaderEdges();

    list_.setOpenState(&openByPlugin_[0]);
    hooks_ = std::make_unique<SyncHooks>(*this); // WS-092
    connectWindowSync();                         // WS-242
}

PluginScreen::~PluginScreen()
{
    hooks_.reset(); // WS-092: antes que nada, para que ningún gancho toque la fuente durante el desmontaje
    if (windowSync_ != nullptr)
        windowSync_->setEventHandler({}); // WS-242: la sincronización puede sobrevivir a la pantalla (pruebas)
    listenRenew_.stopTimer();
    inputStrip_.releaseListen(); // WS-219 (b3): nunca queda una escucha pegada al desmontar
    if (stageMetersWanted_)
        source_.setStageMetersWanted(false); // WS-214: nunca queda la medición de etapa encendida al cerrar
    if (ownership_ != nullptr && ownerListener_ != nullptr)
        ownership_->removeListener(ownerListener_.get()); // WS-123
    listen_.onRelease = nullptr;
    if (hold_.engaged()) // nunca se queda un plugin en bypass (ni en escucha) por haber cerrado la pantalla
    {
        if (listenViaOrder_)
            source_.setPluginListen(listenPlugin_, false); // WS-220 (b): una sola suelta; la sesión no se tocó
        else
            source_.setBypass(plugin_, false);
    }
    viewport_.setViewedComponent(nullptr, false);
}

void PluginScreen::styleChanged()
{
    resetKeys_.setStyle(theme(), density());
    dockBack_.setStyle(theme(), density());
    addFirst_.setStyle(theme(), density()); // WS-226
    const auto mode = theme().mode();
    const auto scale = currentTextScale();
    FontRegistry::instance().ensureLoaded();
    list_.setStyle(mode, density(), scale);
    for (auto* c : std::initializer_list<DesignComponent*>{
             &back_,        &previous_,    &next_,      &bypass_,     &editor_,   &params_,       &float_,
             &closeAll_,    &more_,        &tabs_,      &listen_,     &abA_,      &abB_,          &copyAb_,
             &openAll_,     &clearSearch_, &abChip_,    &bypassChip_, &showChip_, &noEditorChip_, &channelColumn_,
             &chainColumn_, &inputStrip_,  &stripEdge_, &channelEdge_})
        c->setStyle(mode, density(), scale);
    const auto t = tokensFor(mode);
    search_.setColour(juce::TextEditor::backgroundColourId, DesignComponent::colour(t.surface3));
    search_.setColour(juce::TextEditor::textColourId, DesignComponent::colour(t.fg));
    search_.setColour(juce::TextEditor::outlineColourId, DesignComponent::colour(t.line));
    search_.setColour(juce::TextEditor::focusedOutlineColourId, DesignComponent::colour(t.accent));
    search_.setColour(juce::CaretComponent::caretColourId, DesignComponent::colour(t.accent));
    search_.setColour(juce::TextEditor::highlightColourId, DesignComponent::colour(t.accentTint));
    search_.setColour(juce::TextEditor::highlightedTextColourId, DesignComponent::colour(t.fg));
    search_.setFont(FontRegistry::instance().font(TypeRole::Body, density(), scale));
    search_.applyFontToAllText(FontRegistry::instance().font(TypeRole::Body, density(), scale));
    search_.setTextToShowWhenEmpty(tr("app.plugin.search.hint"), DesignComponent::colour(t.fg3));
    resized();
    repaint();
}

void PluginScreen::showPlugin(PluginId plugin, bool userGesture)
{
    dismissLibrary(false); // WS-229 (a): cambiar de plugin o de canal cierra el lateral de la biblioteca
    if (!(plugin_ == plugin))
        dockedByUs_ = false; // WS-235
    suspendedWant_ = false;  // WS-234
    hideInFlight_ = false;
    guardFired_ = false;
    // El plugin anterior nunca se queda en bypass. «Escuchar entrada» es del canal: sigue al cambiar de plugin dentro
    // del mismo canal (WS-229 c); la franja la suelta sola si el canal es otro.
    listenRelease();
    // Cambiar de CANAL suelta la escucha de entrada AQUÍ, antes de vaciar el estado: si la suelta la hiciera
    // `PanelInputStrip::setChannel` dentro de `refresh()`, la orden reentraría en `refresh()` a medio actualizar.
    // (Se decide primero y se suelta DESPUÉS del bucle: la suelta notifica al motor y `state()` puede reasignarse.)
    bool otherChannel = false;
    for (const auto& c : source_.state().channels)
        for (const auto& slot : c.slots)
            if (slot.id == plugin && !(c.id == inputStrip_.channel()))
                otherChannel = true;
    if (otherChannel)
        inputStrip_.releaseListen();
    if (plugin_.isValid() && !(plugin_ == plugin) && showsEditorMarker() &&
        (wantEditor_ || editorPending_)) // WS-234: soltado ya = nada que ocultar
        source_.hideEditor(
            plugin_); // WS-092: el editor del plugin anterior no se queda flotando (nunca `editor.close`)
    releaseEditorState();
    plugin_ = plugin;
    emptyChannel_ = ChannelId{}; // WS-226
    // WS-209 (c): el toque en una columna plegada sola vale sólo para este plugin; al cambiar vuelve a mandar la regla
    overrideLeft_.reset();
    overrideRight_.reset();
    autoBeforeLeft_ = autoBeforeRight_ = false;
    reducedWhileExpanded_ = false;
    paramsSheet_ = false; // WS-113: la hoja «Parámetros» es de un plugin
    hiddenForSheet_ = false;
    floatShown_ = false;
    wantEditor_ = true; // WS-113: el editor es la vista; la lista genérica sólo es respaldo
    autoOpenDone_ = false;
    autoOpenFromUser_ = userGesture;
    status_.clear();
    state_ = {};
    list_.setOpenState(&openByPlugin_[plugin.value]);
    list_.setState(state_); // vacía la lista: no se ven los controles del plugin anterior
    search_.setText({}, false);
    searchNormalized_.clear();
    list_.setFilter({});
    viewport_.setViewPosition(0, 0);
    refresh();
    if (state_.valid)
    {
        if (nav_.open())
            nav_.switchTo(plugin_, state_.channel);
        else
            nav_.enter(origin_, plugin_, state_.channel);
    }
}

// WS-226: entrar en un canal sin plugins. Mismo recorrido que `showPlugin`, sin plugin ni editor.
void PluginScreen::showEmptyChannel(ChannelId channel, bool /*userGesture*/)
{
    suspendedWant_ = false; // WS-234
    dismissLibrary(false);  // WS-229 (a)
    listenRelease(); // WS-229 (c): «Escuchar entrada» sigue si el canal es el mismo; si no, se suelta aquí (no en
                     // refresh)
    if (!(channel == inputStrip_.channel()))
        inputStrip_.releaseListen();
    if (plugin_.isValid() && showsEditorMarker() && (wantEditor_ || editorPending_)) // WS-234
        source_.hideEditor(plugin_); // el editor del plugin anterior no se queda flotando (nunca `editor.close`)
    releaseEditorState();
    plugin_ = PluginId{};
    emptyChannel_ = channel;
    overrideLeft_.reset();
    overrideRight_.reset();
    autoBeforeLeft_ = autoBeforeRight_ = false;
    reducedWhileExpanded_ = false;
    paramsSheet_ = false;
    hiddenForSheet_ = false;
    floatShown_ = false;
    autoOpenDone_ = true;
    status_.clear();
    state_ = {};
    list_.setOpenState(&openByPlugin_[0]);
    list_.setState(state_);
    search_.setText({}, false);
    searchNormalized_.clear();
    list_.setFilter({});
    viewport_.setViewPosition(0, 0);
    refresh();
    if (state_.valid)
    {
        if (nav_.open())
            nav_.switchTo(PluginId{}, state_.channel);
        else
            nav_.enter(origin_, PluginId{}, state_.channel);
    }
}

void PluginScreen::refreshEmpty()
{
    auto next = buildEmptyChannelState(source_.state(), emptyChannel_);
    if (!next.valid)
    {
        // El canal ya tiene plugins (otro cliente, o el que se acaba de añadir): se entra en el primero. Si ya no
        // existe, la pantalla se cierra como cuando un plugin desaparece.
        if (const auto target = pluginForChannelChoice(source_.state(), emptyChannel_, 0))
        {
            showPlugin(*target, true);
            return;
        }
        state_ = std::move(next);
        channelColumn_.clearChannel();
        inputStrip_.clearChannel();
        refreshStageKnown();
        updateStageMeterDemand();
        updateButtons();
        repaint();
        if (onClose)
            onClose();
        return;
    }
    const bool changed = !(state_ == next);
    keyOfPlugin_.reset();
    detailParams_.clear();
    state_ = std::move(next);
    refreshChannelColumn();
    list_.setPinEnabled(false);
    updateTabs();
    if (changed)
    {
        updateButtons();
        resized();
        repaint();
    }
    updateTools();
    if (const auto want = computeFold(bodyBase()); want.left != fold_.left || want.right != fold_.right ||
                                                   want.leftReason != fold_.leftReason ||
                                                   want.rightReason != fold_.rightReason)
        resized();
    updateWatch();
}

void PluginScreen::refresh()
{
    // WS-229 (a): con SHOW (AddPlugin bloqueado) o tras perder la conexión el lateral ya no vale: se cierra y el editor
    // vuelve
    if (libraryOpen_ && (source_.state().showMode || source_.connectionEpoch() != libraryEpoch_))
        dismissLibrary(true);
    if (emptyChannel_.isValid() && !plugin_.isValid())
    {
        refreshEmpty(); // WS-226: canal sin plugins
        return;
    }
    const auto detail = source_.pluginDetail(plugin_);
    auto next = buildPluginScreenState(source_.state(), plugin_, detail);
    keyOfPlugin_.reset();
    detailParams_.clear();
    if (next.valid && !next.missing)
    {
        detailParams_ = detail.params;
        if (const auto format = parsePluginFormat(next.format); format && !next.uid.empty())
            keyOfPlugin_ = PluginKey{*format, next.uid};
        // WS-074: la sección Clave sale del perfil del usuario o de la heurística. Sin biblioteca de preferencias se
        // conserva el orden del plugin (comportamiento de WS-032).
        if (prefs_ != nullptr)
            applyKeyParams(next, keyOfPlugin_ ? KeyParamsProfile::resolve(*prefs_, *keyOfPlugin_, detailParams_)
                                              : chooseKeyParams(detailParams_));
    }
    if (!next.valid && state_.valid && !state_.emptyChannel && state_.channel.isValid())
    {
        // WS-226: quitar el último plugin del canal estando en su pantalla deja la pantalla en estado vacío (no la
        // cierra)
        const auto gone = buildEmptyChannelState(source_.state(), state_.channel);
        if (gone.valid)
        {
            abByPlugin_.erase(plugin_.value);
            openByPlugin_.erase(plugin_.value);
            showEmptyChannel(state_.channel, false);
            return;
        }
    }
    if (!next.valid)
    {
        list_.setOpenState(nullptr);
        abByPlugin_.erase(plugin_.value);
        openByPlugin_.erase(plugin_.value);
        state_ = std::move(next);
        channelColumn_.clearChannel();
        inputStrip_.clearChannel();
        refreshStageKnown();
        updateStageMeterDemand();
        updateButtons();
        repaint();
        if (onClose)
            onClose();
        return;
    }
    const auto strip = [](PluginScreenState s)
    {
        s.params.clear();
        s.groups.clear();
        return s;
    };
    const bool chromeChanged = !(strip(state_) == strip(next)) || state_.valid != next.valid;
    const bool paramsStructure = state_.groups != next.groups || state_.params.size() != next.params.size();
    state_ = std::move(next);
    refreshChannelColumn();
    list_.setPinEnabled(keyPinsAvailable());
    list_.setKeyInfo(tr(keyParamsCustom() ? "app.plugin.keyInfo.custom" : "app.plugin.keyInfo.default",
                        {{"count", static_cast<int>(state_.keyParams.size())}, {"max", kMaxKeyParams}}));
    list_.setState(state_);
    resetKeys_.setVisible(state_.valid && keyPinsAvailable() && keyParamsCustom() && viewport_.isVisible());
    updateTabs();
    if (chromeChanged)
    {
        updateButtons();
        resized();
        repaint();
    }
    else if (paramsStructure)
        resized();
    updateTools();

    // WS-092: estado del editor incrustado
    if (state_.editor == EditorStatus::Visible || !state_.editorError.empty() || !state_.hasEditor)
    {
        if (editorPending_)
        {
            editorPending_ = false;
            updateButtons();
            resized();
            repaint();
        }
    }
    if (!state_.hasEditor)
        wantEditor_ = false;
    if (editorDocked())
    {
        if (state_.editorHandle != 0 && state_.editorHandle != zHandle_)
        {
            zHandle_ = state_.editorHandle;
            syncZOrder();
        }
        if (hasLastPlacement_)
        {
            auto want = editorPlacement();
            want.fullscreen = false;
            if (want.x != lastPlacement_.x || want.y != lastPlacement_.y || want.width != lastPlacement_.width ||
                want.height != lastPlacement_.height || want.display != lastPlacement_.display)
                scheduleFollow();
        }
    }
    // WS-209 (c): sin `editorSize` el motor puede publicar escala < 1 o recorte con todo desplegado (una vez por tipo
    // de plugin y máquina): entonces se pliega la cadena y esa decisión queda fija para este plugin.
    if (!state_.editorSize.known && state_.hasEditor && state_.editor == EditorStatus::Visible && !floatingNow() &&
        !reducedWhileExpanded_ && editorFit() != FitState::Natural && fold_.left == SideFold::Expanded &&
        fold_.right == SideFold::Expanded && !reductionDrivenByHeight())
        reducedWhileExpanded_ = true;
    if (const auto want = computeFold(bodyBase()); want.left != fold_.left || want.right != fold_.right ||
                                                   want.leftReason != fold_.leftReason ||
                                                   want.rightReason != fold_.rightReason)
        resized(); // el hueco definitivo antes de abrir el editor
    tryAutoOpen();
    updateWatch();
}

// WS-209 (b): el fader, el mute y el tipo (bus o entrada) salen del canal del plugin mostrado. Las órdenes de la
// columna van a `setTrimDb` / `setMute`, así que la tira del Rack y la columna de la Cadena enseñan el mismo valor.
void PluginScreen::refreshChannelColumn()
{
    if (faderDragExtra_ >= 0 && !(faderDragChannel_ == state_.channel))
        cancelFaderDrag(); // otro canal: el arrastre ya no tiene sentido
    for (const auto& channelRef : source_.state().channels)
        if (channelRef.id == state_.channel)
        {
            // Copia: `inputStrip_.setChannel` puede soltar una escucha (otro canal) y esa orden notifica al motor, que
            // puede reasignar `state()`; la referencia quedaría colgando (SIGSEGV intermitente, WS-229).
            const ChannelView c = channelRef;
            channelColumn_.setChannel(c);
            inputStrip_.setChannel(c);
            refreshStageKnown();
            updateStageMeterDemand();
            return;
        }
    channelColumn_.clearChannel();
    inputStrip_.clearChannel();
    refreshStageKnown();
    updateStageMeterDemand();
}

void PluginScreen::updateMeters()
{
    updateStageMeterDemand();
    if (!isVisible() || !state_.valid || !channelColumn_.hasChannel())
        return;
    const auto meters = source_.meters(channelColumn_.channel());
    channelColumn_.setMeters(meters);
    if (inputStripShown())
        inputStrip_.setMeters(meters);
    chainColumn_.updateMeters();
}

// WS-214: ¿el motor publica las ganancias de etapa del canal mostrado? Con ellas el medidor de entrada pasa a la franja
// de entrada (a la izquierda) y la columna derecha se estrecha en lo que él ocupaba; si cambia, se recoloca todo.
void PluginScreen::refreshStageKnown()
{
    bool known = false;
    if (state_.valid)
        for (const auto& c : source_.state().channels)
            if (c.id == state_.channel)
                known = stageGainsShown(c);
    if (known == stageKnown_)
        return;
    stageKnown_ = known;
    resized();
}

// WS-214: los medidores de etapa (`channelIn`) sólo se piden mientras esta pantalla está a la vista y la franja de
// entrada está puesta; el motor sólo los mide bajo demanda (≈ 5 % de proceso). Al cerrar la pantalla, al plegar la
// cadena (la franja se pliega con ella) o con un motor que no publica las claves se dan de baja.
void PluginScreen::updateStageMeterDemand()
{
    const bool onScreen = isVisible() && (getPeer() == nullptr || isShowing());
    const bool want = onScreen && state_.valid && inputStrip_.hasChannel() && inputStripShown();
    if (want == stageMetersWanted_)
        return;
    stageMetersWanted_ = want;
    source_.setStageMetersWanted(want);
}

void PluginScreen::applyStrip(float db)
{
    if (!inputStrip_.hasChannel())
        return;
    report(applyStageGain(source_, inputStrip_.channel(), StageGain::Input, db));
}

void PluginScreen::updateButtons()
{
    const bool valid = state_.valid;
    // WS-226: sin plugin (canal vacío) los botones del plugin quedan INACTIVOS (`setEnabled(false)`, que ya los atenúa)
    const bool noPlugin = valid && state_.emptyChannel;
    previous_.setEnabled(!noPlugin);
    next_.setEnabled(!noPlugin);
    previous_.setAlpha(noPlugin || (valid && state_.prev) ? 1.0f : kDimmedAlpha);
    next_.setAlpha(noPlugin || (valid && state_.next) ? 1.0f : kDimmedAlpha);
    if (state_.prev)
        previous_.setAccessibleName(tr("app.plugin.nav.previous.to", {{"channel", state_.prev->channelNumber},
                                                                      {"slot", state_.prev->slotIndex + 1}}));
    else
        previous_.setAccessibleName(tr("app.plugin.nav.previous.none"));
    if (state_.next)
        next_.setAccessibleName(tr("app.plugin.nav.next.to",
                                   {{"channel", state_.next->channelNumber}, {"slot", state_.next->slotIndex + 1}}));
    else
        next_.setAccessibleName(tr("app.plugin.nav.next.none"));
    bypass_.setEnabled(!noPlugin);
    // WS-220 (b): mientras se mantiene «Escuchar sin plugin» el botón se ve como siempre, aunque el bypass guardado no
    // cambie
    const bool bypassShown = valid && (state_.bypass || listenOn());
    bypass_.setToggled(bypassShown);
    // WS-139: sin chip «En bypass» en la fila, el estado va en el nombre accesible y el tooltip del botón
    bypass_.setAccessibleName(tr(bypassShown ? "app.plugin.bypass.on" : "app.plugin.bypass.off"));
    const bool floating = floatingNow();
    floatShown_ = floating;
    // «Editor» sólo para reintentar tras un rechazo del motor; «Parámetros» y «Flotante» cuando hay editor que mostrar.
    wantRetry_ = valid && state_.hasEditor && !state_.editorError.empty() && !editorBodyActive() && !floating;
    editor_.setVisible(wantRetry_ && barPlan_.level < PanelBarLevel::OverflowMenu);
    params_.setVisible(noPlugin || (valid && state_.hasEditor && !state_.missing && !state_.params.empty() &&
                                    state_.editorError.empty()));
    params_.setEnabled(!noPlugin);
    params_.setSelected(paramsSheet_);
    float_.setVisible(noPlugin || (valid && state_.hasEditor && !state_.missing));
    float_.setEnabled(!noPlugin);
    float_.setSelected(floating);
    float_.setText(tr(floating ? "app.plugin.bar.float.on" : "app.plugin.bar.float"));
    dockBack_.setVisible(valid && floating);
    const auto floatCount = floats_ != nullptr ? floats_->count() : std::size_t{0};
    wantCloseAll_ = valid && floatCount > 0;
    closeAll_.setVisible(wantCloseAll_ && barPlan_.level < PanelBarLevel::OverflowMenu);
    closeAll_.setAccessibleName(tr("app.plugin.bar.closeAll.a11y.count", {{"count", static_cast<int>(floatCount)}}));
    viewport_.setVisible(valid && !floating && !editorBodyActive() && !state_.params.empty()); // WS-092/113
    resetKeys_.setVisible(valid && keyPinsAvailable() && keyParamsCustom() && viewport_.isVisible());
    listen_.setVisible(valid && !state_.missing);
    listen_.setEnabled(!noPlugin);
    addFirst_.setVisible(noPlugin);
    addFirst_.setSelected(noPlugin); // el botón principal del estado vacío, en ámbar (relleno de acento)
    addFirst_.setAlpha(noPlugin && state_.showMode ? kDimmedAlpha : 1.0f); // con SHOW: atenuado; el toque da el motivo
    updateIdentityChips();
    updateTools();
}

void PluginScreen::updateIdentityChips()
{
    const bool valid = state_.valid;
    const bool listening = listenOn();
    bypassChip_.setVisible(valid && (state_.bypass || listening));
    // con el bypass guardado y la escucha de otro cliente, el chip sigue diciendo «En bypass»
    bypassChip_.setText(listening && (!state_.bypass || hold_.engaged()) ? tr("app.plugin.chip.listening")
                                                                         : tr("app.plugin.chip.bypass"));
    showChip_.setVisible(valid && state_.showMode);
    noEditorChip_.setVisible(valid && !state_.emptyChannel && !state_.hasEditor && !state_.missing);
}

void PluginScreen::updateTools()
{
    const bool show = state_.valid && viewport_.isVisible();
    for (auto* c : std::initializer_list<juce::Component*>{&copyAb_, &search_})
        c->setVisible(show);
    // WS-113: A/B vive en la barra y vale con el editor (cambia los parámetros del plugin, no la vista)
    const bool noPlugin = state_.valid && state_.emptyChannel; // WS-226: A/B atenuado sin plugin
    const bool abShown = noPlugin || (state_.valid && !state_.missing && !detailParams_.empty());
    wantAb_ = abShown;
    abA_.setEnabled(!noPlugin);
    abB_.setEnabled(!noPlugin);
    copyAb_.setEnabled(!noPlugin);
    abA_.setVisible(abShown && barPlan_.level < PanelBarLevel::AbInMenu); // WS-139: en el menú «…» no se ve el botón
    abB_.setVisible(abShown && barPlan_.level < PanelBarLevel::AbInMenu);
    openAll_.setVisible(show && list_.hasGroups() && searchNormalized_.empty());
    openAll_.setText(tr(list_.allOpen() ? "app.plugin.list.closeAll" : "app.plugin.list.openAll"));
    openAll_.setIcon(list_.allOpen() ? Icon::ChevronUp : Icon::ChevronDown);
    clearSearch_.setVisible(show && search_.getText().isNotEmpty());
    const auto& ab = abState();
    abA_.setToggled(!noPlugin && ab.active() == AbSlot::A); // sin plugin, «A» no se ve seleccionado
    abB_.setToggled(!noPlugin && ab.active() == AbSlot::B);
    abA_.setTitle(tr(ab.active() == AbSlot::A ? "app.plugin.ab.a.now" : "app.plugin.ab.a.switch"));
    abB_.setTitle(tr(ab.active() == AbSlot::B ? "app.plugin.ab.b.now"
                                              : (ab.hasB() ? "app.plugin.ab.b.switch" : "app.plugin.ab.b.create")));
    const int differences = ab.differences(detailParams_);
    abChip_.setVisible(show && ab.hasB());
    updateTabs();
    abChip_.setText(fromStd(abDifferenceText(differences)));
    listen_.setActive(listenOn());
    listen_.setTitle(tr(listenOn() ? "app.plugin.listen.button.title.on" : "app.plugin.listen.button.title"));
    updateIdentityChips();
    const juce::String signature =
        juce::String(show ? 1 : 0) + "|" + juce::String(openAll_.isVisible() ? 1 : 0) + "|" + openAll_.text() + "|" +
        juce::String(clearSearch_.isVisible() ? 1 : 0) + "|" + juce::String(abChip_.isVisible() ? 1 : 0) + "|" +
        abChip_.text() + "|" + bypassChip_.text() + juce::String(bypassChip_.isVisible() ? 1 : 0) +
        juce::String(showChip_.isVisible() ? 1 : 0) + juce::String(noEditorChip_.isVisible() ? 1 : 0) +
        juce::String(abA_.isVisible() ? 1 : 0) + juce::String(params_.isVisible() ? 1 : 0) +
        juce::String(float_.isVisible() ? 1 : 0) + juce::String(editor_.isVisible() ? 1 : 0);
    if (signature != toolsSig_)
    {
        toolsSig_ = signature;
        resized();
    }
}

AbState& PluginScreen::abState()
{
    return abByPlugin_[plugin_.value];
}

const AbState& PluginScreen::abState() const
{
    static const AbState none;
    const auto it = abByPlugin_.find(plugin_.value);
    return it != abByPlugin_.end() ? it->second : none;
}

void PluginScreen::setLibraryPrefs(LibraryPrefs* prefs)
{
    prefs_ = prefs;
    if (plugin_.isValid())
        refresh();
}

bool PluginScreen::keyPinsAvailable() const noexcept
{
    return prefs_ != nullptr && keyOfPlugin_.has_value() && state_.valid && !state_.missing;
}

bool PluginScreen::keyParamsCustom() const
{
    return keyPinsAvailable() && KeyParamsProfile::isCustom(*prefs_, *keyOfPlugin_);
}

bool PluginScreen::toggleKeyParam(ParamId param)
{
    if (!keyPinsAvailable())
        return false;
    const auto result = KeyParamsProfile::toggle(*prefs_, *keyOfPlugin_, detailParams_, param);
    if (!result.changed)
        return false;
    const auto nameOf = [this](ParamId id)
    {
        for (const auto& row : state_.params)
            if (row.param.id == id)
                return fromStd(row.displayName);
        return juce::String(static_cast<int>(id.value));
    };
    // Una frase completa por forma (con o sin la que salió de la lista): el traductor ordena las palabras.
    const auto paramName = nameOf(param).toStdString();
    juce::String text;
    if (result.evicted)
        text = tr(result.pinned ? "app.plugin.key.pinnedEvicted" : "app.plugin.key.unpinnedEvicted",
                  {{"name", paramName}, {"max", kMaxKeyParams}, {"evicted", nameOf(*result.evicted).toStdString()}});
    else
        text = tr(result.pinned ? "app.plugin.key.pinned" : "app.plugin.key.unpinned", {{"name", paramName}});
    refresh();
    resized();
    repaint();
    say(text, NoticeClass::Confirmation);
    return true;
}

bool PluginScreen::resetKeyParams()
{
    if (!keyPinsAvailable() || !KeyParamsProfile::reset(*prefs_, *keyOfPlugin_))
        return false;
    refresh();
    resized();
    repaint();
    say(tr("app.plugin.key.reset"), NoticeClass::Confirmation);
    return true;
}

// ---- WS-079: búsqueda, A/B y escuchar sin plugin
// ---------------------------------------------------------------------
void PluginScreen::setSearch(const juce::String& text)
{
    search_.setText(text, false);
    searchNormalized_ = normalizeSearch(text.toStdString());
    list_.setFilter(searchNormalized_);
    updateTools();
    resized();
}

juce::String PluginScreen::searchText() const
{
    return search_.getText();
}

void PluginScreen::openAllGroups(bool open)
{
    list_.setAllOpen(open);
    updateTools();
    resized();
}

void PluginScreen::sendBlock(const std::vector<ParamChange>& changes)
{
    if (changes.empty())
        return;
    auto worst = CommandResult::Ok;
    const auto note = [&](CommandResult r)
    {
        if (worst == CommandResult::Ok && r != CommandResult::Ok && r != CommandResult::NoChange &&
            r != CommandResult::Unsupported)
            worst = r;
    };
    // Un solo bloque: el motor no mezcla automatización con la mano mientras dura y aplica su rampa.
    for (const auto& c : changes)
        source_.paramGesture({plugin_, c.id}, GesturePhase::Begin);
    for (const auto& c : changes)
        note(source_.setParam({plugin_, c.id}, c.value));
    for (const auto& c : changes)
        source_.paramGesture({plugin_, c.id}, GesturePhase::End);
    if (worst != CommandResult::Ok)
        report(worst);
}

bool PluginScreen::switchAb(AbSlot slot)
{
    if (!state_.valid || state_.missing || detailParams_.empty())
        return false;
    auto& ab = abState();
    if (ab.active() == slot)
        return false;
    const auto changes = ab.switchTo(slot, detailParams_);
    sendBlock(changes);
    refresh();
    return true;
}

bool PluginScreen::copyAToB()
{
    if (!state_.valid || state_.missing || detailParams_.empty())
        return false;
    const auto changes = abState().copyAToB(detailParams_);
    sendBlock(changes);
    refresh();
    say(tr("app.plugin.ab.copied"), NoticeClass::Confirmation);
    return true;
}

AbSlot PluginScreen::abActive() const
{
    return abState().active();
}

bool PluginScreen::abHasB() const
{
    return abState().hasB();
}

int PluginScreen::abDifferences() const
{
    return abState().differences(detailParams_);
}

void PluginScreen::beginListening()
{
    if (!state_.valid || state_.missing)
        return;
    if (state_.emptyChannel) // WS-226: sin plugin no hay nada que comparar (el botón ya está inactivo)
        return;
    if (hold_.press(state_.bypass) != HoldBypass::Action::Engage)
    {
        say(tr("app.plugin.ab.alreadyBypass"), NoticeClass::CommandError);
        return;
    }
    // WS-220 (b): con un motor que publica `listenBypass`, la escucha es una orden momentánea que no edita la sesión
    // (si la interfaz cae, el motor la suelta a los 2 s); si no, como siempre: `plugin.bypass`.
    auto result = CommandResult::Unsupported;
    if (state_.listenBypassKnown)
        result = source_.setPluginListen(plugin_, true);
    listenViaOrder_ = result != CommandResult::Unsupported;
    if (!listenViaOrder_)
        result = source_.setBypass(plugin_, true);
    hold_.confirm(result == CommandResult::Ok || result == CommandResult::NoChange);
    if (!hold_.engaged())
    {
        listenViaOrder_ = false;
        report(result);
        return;
    }
    if (listenViaOrder_)
    {
        listenPlugin_ = plugin_;
        pluginEpoch_ = source_.connectionEpoch();
        pluginRenew_ = true;
        syncListenTimer();
    }
    refresh();
    updateButtons(); // el chip y el botón siguen a `hold_` sin esperar al estado publicado (WS-220 b)
}

void PluginScreen::endListening()
{
    if (hold_.release() != HoldBypass::Action::Release)
        return;
    if (listenViaOrder_)
    {
        pluginRenew_ = false;
        listenViaOrder_ = false;
        source_.setPluginListen(listenPlugin_, false); // una sola suelta; NotFound si el plugin ya no existe
        listenPlugin_ = PluginId{};
        syncListenTimer();
    }
    else
        source_.setBypass(plugin_,
                          false); // si el plugin ya no existe el motor contesta NotFound: no hay nada que deshacer
    refresh();
    updateButtons();
}

// WS-220 (b): un compás del temporizador de renovación para «Escuchar sin plugin». Misma regla que «Escuchar entrada»:
// el botón sigue pulsado (y su causa física), es visible (él y sus padres) y la pantalla sigue en el mismo plugin; si
// no, se suelta (una sola vez).
void PluginScreen::renewPluginListen()
{
    const auto stillValid = [this]
    {
        if (!hold_.engaged() || !listen_.held() || !listen_.pressCauseActive() || !(listenPlugin_ == plugin_) ||
            source_.connectionEpoch() != pluginEpoch_) // otra conexión: la escucha ya caducó en el motor
            return false;
        for (const juce::Component* c = &listen_; c != nullptr; c = c->getParentComponent())
            if (!c->isVisible())
                return false;
        return true;
    };
    if (!stillValid())
    {
        pluginRenew_ = false;
        listenRelease();
        return;
    }
    const auto result = source_.setPluginListen(listenPlugin_, true); // repetir `true` es renovar
    if (result == CommandResult::Ok || result == CommandResult::NoChange)
        return;
    pluginRenew_ = false;
    if (result == CommandResult::Unsupported) // el motor contestó «orden desconocida»: vuelve al camino de siempre
    {
        listenViaOrder_ = false;
        const auto fallback = source_.setBypass(plugin_, true);
        if (fallback != CommandResult::Ok && fallback != CommandResult::NoChange)
            report(fallback);
        return;
    }
    listenRelease(); // sin conexión o sin plugin: la escucha local se suelta (botón y chip apagados) y no se reanuda
}

// WS-220 (b): «Escuchar sin plugin» encendida: la mantiene esta pantalla o, con un motor que publica `listenBypass`,
// cualquier cliente (el estado publicado manda).
bool PluginScreen::listenOn() const
{
    return hold_.engaged() || (state_.valid && state_.listenBypassKnown && state_.listenBypass);
}

void PluginScreen::syncListenTimer()
{
    if (inputRenew_ || pluginRenew_)
    {
        if (!listenRenew_.isTimerRunning())
            listenRenew_.startTimer(500); // kInputListenRenewMs
    }
    else
        listenRenew_.stopTimer();
}

bool PluginScreen::listenPress()
{
    if (!listen_.held())
        listen_.press();
    return hold_.engaged();
}

void PluginScreen::listenRelease()
{
    if (listen_.held())
        listen_.release();
    else
        endListening();
}

void PluginScreen::releaseListening()
{
    inputStrip_
        .releaseListen(); // WS-219 (b3): también «Escuchar entrada» (ocultar, navegar, cambiar de plugin, cerrar)
    listenRelease();
}

bool PluginScreen::navigate(const std::optional<PluginNeighbour>& target)
{
    if (!target)
        return false;
    const bool editorWasOpen = showsEditorMarker() || editorBodyActive();
    if (editorWasOpen)
        source_.hideEditor(plugin_);
    showPlugin(target->plugin,
               true); // WS-092: ◀ ▶ es un gesto; con la preferencia activa abre solo el editor del nuevo
    if (onNavigated)
        onNavigated(plugin_);
    // Con el editor abierto, saltar de slot sigue en modo editor aunque la preferencia esté apagada (el toque de ◀ ▶
    // vale como gesto del usuario).
    if (editorWasOpen && state_.valid && state_.hasEditor && !autoOpenDone_)
        openEditor(true);
    return true;
}

bool PluginScreen::goPrevious()
{
    if (state_.emptyChannel)
        return false; // WS-226: sin plugin no hay slot al que ir (el botón está inactivo)
    if (!navigate(state_.prev))
    {
        say(tr("app.plugin.nav.first"), NoticeClass::CommandError);
        return false;
    }
    return true;
}

bool PluginScreen::goNext()
{
    if (state_.emptyChannel)
        return false;
    if (!navigate(state_.next))
    {
        say(tr("app.plugin.nav.last"), NoticeClass::CommandError);
        return false;
    }
    return true;
}

bool PluginScreen::switchToPlugin(PluginId target)
{
    if (!state_.valid || !target.isValid() || target == plugin_)
        return false;
    PluginNeighbour n;
    n.plugin = target;
    return navigate(n);
}

bool PluginScreen::switchToChannel(ChannelId channel)
{
    if (!state_.valid || channel == state_.channel)
        return false;
    const auto target = pluginForChannelChoice(source_.state(), channel, state_.slotIndex);
    if (!target)
    {
        // WS-226: un canal sin plugins también se abre: estado vacío con «+ Añadir plugin»
        const auto empty = buildEmptyChannelState(source_.state(), channel);
        if (!empty.valid)
            return false;
        showEmptyChannel(channel, true);
        return true;
    }
    return switchToPlugin(*target);
}

void PluginScreen::requestAddAfter()
{
    if (!state_.valid)
        return;
    if (state_.showMode)
    {
        report(CommandResult::Locked);
        return;
    }
    if (onAddAfter)
        onAddAfter();
}

void PluginScreen::openParamsSheet()
{
    if (!state_.valid || !state_.hasEditor || paramsSheet_ || state_.params.empty())
        return;
    paramsSheet_ = true;
    // `editor.hide` (nunca `editor.close`): la ventana conserva su memoria y vuelve al cerrar la hoja
    hiddenForSheet_ = showsEditorMarker() || editorPending_;
    if (hiddenForSheet_)
        report(source_.hideEditor(plugin_));
    editorPending_ = false;
    updateButtons();
    resized();
    repaint();
    updateWatch();
}

void PluginScreen::closeParamsSheet()
{
    if (!paramsSheet_)
        return;
    paramsSheet_ = false;
    const bool restore = hiddenForSheet_;
    hiddenForSheet_ = false;
    updateButtons();
    resized();
    if (restore && !floatingNow())
    {
        autoOpenDone_ = false;
        hasLastPlacement_ = false;
        openEditor(false); // vuelve el editor oculto: `editor.open` sobre la ventana que existe lo muestra
    }
    repaint();
    updateWatch();
}

void PluginScreen::setFloatingEditors(FloatingEditors* floats)
{
    floats_ = floats;
    updateButtons();
    updateTabs();
}

bool PluginScreen::floatingNow() const
{
    return floats_ != nullptr && plugin_.isValid() && floats_->contains(plugin_);
}

void PluginScreen::floatEditor(bool fromTouch)
{
    if (!state_.valid || state_.emptyChannel || floats_ == nullptr)
        return;
    if (!state_.hasEditor)
    {
        say(fromStd(editorUnavailableText(false, {})), NoticeClass::CommandError);
        return;
    }
    if (floatingNow())
    {
        dockFloating(); // «Flotante» con ventana ya flotante la devuelve al hueco
        return;
    }
    const bool wasInSheet = paramsSheet_;
    paramsSheet_ = false;
    hiddenForSheet_ = false;
    releaseEditorState(); // se acaba el seguimiento del hueco
    wantEditor_ = false;
    dockedByUs_ =
        false; // WS-235: pasa a flotante: el editor del hueco ya no es nuestro (si vuelve, `openEditor` lo marca)
    autoOpenDone_ = true;
    (void)wasInSheet;
    const auto result = floats_->open(plugin_, fromTouch);
    if (result == FloatingEditors::OpenResult::Limit || result == FloatingEditors::OpenResult::Rejected)
    {
        // No cambió nada: el editor sigue en el hueco
        wantEditor_ = true;
        autoOpenDone_ = false;
        tryAutoOpen();
    }
    updateButtons();
    updateTabs();
    resized();
    repaint();
    updateWatch();
    if (onFloatChanged)
        onFloatChanged();
}

void PluginScreen::dockFloating()
{
    if (floats_ == nullptr || !floatingNow())
        return;
    hasLastPlacement_ = false;
    zHandle_ = 0;
    wantEditor_ = true;
    autoOpenDone_ = false;
    autoOpenFromUser_ = true;
    // `editor.close` de la ventana con marco; `floatingChanged` abre después el del hueco, sin marco
    floats_->close(plugin_);
    updateButtons();
    updateTabs();
    resized();
    repaint();
    tryAutoOpen();
    if (onFloatChanged)
        onFloatChanged();
}

void PluginScreen::floatingChanged()
{
    const bool nowFloating = floatingNow();
    if (floatShown_ && !nowFloating && state_.valid && state_.hasEditor && isVisible())
    {
        // El usuario cerró la ventana flotante con su marco: el editor vuelve al hueco
        wantEditor_ = true;
        autoOpenDone_ = false;
        hasLastPlacement_ = false;
        zHandle_ = 0;
    }
    updateButtons();
    updateTabs();
    resized();
    repaint();
    tryAutoOpen();
}

bool PluginScreen::showsFallback() const noexcept
{
    return showsParamList() && !paramsSheet_;
}

bool PluginScreen::showsParamList() const noexcept
{
    return state_.valid && viewport_.isVisible() && !floatingNow();
}

FitState PluginScreen::editorFit() const noexcept
{
    if (!state_.valid || !state_.hasEditor || state_.editor == EditorStatus::Closed)
        return FitState::Natural;
    return fitStateOf(state_.editorWindow.scale, state_.editorWindow.clipped);
}

void PluginScreen::updateTabs()
{
    if (!state_.valid)
        return;
    std::vector<PluginId> floating;
    if (floats_ != nullptr)
        floating = floats_->set().ids();
    ChainTabsBar::Model model;
    const auto& rack = source_.state();
    model.tabs = buildPanelTabs(rack, plugin_, floating);
    model.channels = buildChannelChoices(rack, state_.channel);
    // WS-239: el ajuste del editor al hueco ya no se rotula en ningún sitio; la pestaña lleva sólo nombre y formato
    model.activeTitle = state_.emptyChannel ? i18n::tr("app.plugin.tab.noPlugins")
                                            : activeTabTitle(state_.label, state_.format, 1.0, false); // WS-226
    model.canAdd = !state_.showMode;
    tabs_.setModel(std::move(model));
    // WS-139: el título «Canal 2 · Voz 2 · Slot 1/2» ya no ocupa sitio en la fila; queda como nombre accesible/tooltip
    // Cada forma es una plantilla completa: «Canal 2», «Canal 2 · Voz 2», «… · Sin plugins», «… · Slot 1/2»
    juce::String title = state_.channelName.empty() ? tr("app.plugin.channel", {{"n", state_.channelNumber}})
                                                    : tr("app.plugin.title.channelNamed",
                                                         {{"n", state_.channelNumber}, {"name", state_.channelName}});
    title = state_.emptyChannel
                ? tr("app.plugin.title.noPlugins", {{"title", title.toStdString()}})
                : tr("app.plugin.title.slot",
                     {{"title", title.toStdString()}, {"slot", state_.slotIndex + 1}, {"count", state_.slotCount}});
    tabs_.setTitle(title);
    tabs_.setHelpText(title);
    updateChainColumn();
}

void PluginScreen::updateChainColumn()
{
    std::vector<PluginId> floating;
    if (floats_ != nullptr)
        floating = floats_->set().ids();
    chainColumn_.setCards(buildSideCards(source_.state(), plugin_, floating), !state_.showMode);
}

void PluginScreen::setShowThumbnails(bool show)
{
    chainColumn_.setShowThumbnails(show);
}

void PluginScreen::setSideCollapsed(bool collapsed)
{
    if (sideCollapsed_ == collapsed)
        return;
    sideCollapsed_ = collapsed;
    resized();
}

// ---- WS-219 (a): ancho de las columnas de fader -----------------------------------------------------------------
void PluginScreen::setFaderSizes(int normal, int touch)
{
    normal = panelFaderSizeClamp(normal);
    touch = panelFaderSizeClamp(touch);
    if (normal == faderSizeNormal_ && touch == faderSizeTouch_)
        return;
    faderSizeNormal_ = normal;
    faderSizeTouch_ = touch;
    resized();
}

int PluginScreen::faderSize() const noexcept
{
    return density() == Density::Touch ? faderSizeTouch_ : faderSizeNormal_;
}

int PluginScreen::faderExtra() const noexcept
{
    return faderDragExtra_ >= 0 ? faderDragExtra_ : panelFaderExtra(density() == Density::Touch, faderSize());
}

void PluginScreen::setFaderSize(int size)
{
    const bool touch = density() == Density::Touch;
    size = panelFaderSizeClamp(size);
    const bool dragged = faderDragExtra_ >= 0;
    faderDragExtra_ = -1;
    const bool changed = size != faderSize();
    (touch ? faderSizeTouch_ : faderSizeNormal_) = size;
    if (!changed && !dragged)
        return;
    // Un paso, sin animación: se recoloca todo y, con el editor visible, sale UN `editor.show` con el hueco nuevo.
    resized();
    flushFollow();
    if (changed && onFaderSizeChanged)
        onFaderSizeChanged(touch, size);
}

void PluginScreen::cancelFaderDrag()
{
    stripEdge_.cancelDrag();
    channelEdge_.cancelDrag();
    if (faderDragExtra_ < 0)
        return;
    faderDragExtra_ = -1;
    if (inLayout_)
        relayoutPending_ = true; // se cancela dentro de una maquetación: se repite al acabar
    else
        resized();
}

void PluginScreen::wireFaderEdges()
{
    for (auto* edge : {&stripEdge_, &channelEdge_})
    {
        edge->currentExtra = [this] { return faderExtra(); };
        edge->onCancel = [this] { cancelFaderDrag(); };
        edge->onDrag = [this](int extra)
        {
            if (faderDragExtra_ < 0)
                faderDragChannel_ = state_.channel;
            faderDragExtra_ = extra;
            resized();
        };
        edge->onRelease = [this](int extra)
        { setFaderSize(panelFaderSizeNearest(density() == Density::Touch, extra)); };
        edge->onReset = [this] { setFaderSize(kPanelFaderSizeDefault); };
        edge->onStep = [this](int step) { setFaderSize(std::clamp(faderSize() + step, 0, kPanelFaderSizes - 1)); };
    }
}

void PluginScreen::toggleSideFold()
{
    bool saved = false;
    if (fold_.left == SideFold::Collapsed)
    {
        if (fold_.leftReason == SideFoldReason::User && sideCollapsed_)
        {
            sideCollapsed_ = false; // plegada a mano -> desplegada y se guarda
            overrideLeft_.reset();
            saved = true;
        }
        else
            overrideLeft_ = SideFold::Expanded; // plegada sola -> sólo para este plugin (no se guarda)
    }
    else
    {
        sideCollapsed_ = true; // desplegada -> plegada y se guarda
        overrideLeft_.reset();
        saved = true;
    }
    // Un paso, sin animación: se recoloca todo y, con el editor visible, sale UN `editor.show` con el hueco nuevo (no
    // se espera al temporizador de 16 ms).
    resized();
    flushFollow();
    if (saved && onSideCollapsedChanged)
        onSideCollapsedChanged(sideCollapsed_);
}

void PluginScreen::toggleChannelFold()
{
    bool saved = false;
    if (fold_.right == SideFold::Collapsed)
    {
        if (fold_.rightReason == SideFoldReason::User && channelCollapsed_)
        {
            channelCollapsed_ = false;
            overrideRight_.reset();
            saved = true;
        }
        else
            overrideRight_ = SideFold::Expanded;
    }
    else
    {
        channelCollapsed_ = true;
        overrideRight_.reset();
        saved = true;
    }
    resized();
    flushFollow();
    if (saved && onChannelCollapsedChanged)
        onChannelCollapsedChanged(channelCollapsed_);
}

void PluginScreen::setChannelCollapsed(bool collapsed)
{
    if (channelCollapsed_ == collapsed)
        return;
    channelCollapsed_ = collapsed;
    resized();
}

// WS-209 (c): el cuerpo bajo la fila (columnas + hueco), con los márgenes de `resized()`.
juce::Rectangle<int> PluginScreen::bodyBase() const
{
    const auto m = metricsFor(density());
    constexpr int kVPad = 4;
    auto area = getLocalBounds().withTrimmedTop(headerHeight(density())).reduced(m.margin, 0);
    area.removeFromBottom(kVPad);
    return area;
}

// La regla de plegado (`decideSideFold`, pura) con lo que sabe la pantalla ahora. Sin editor en el hueco (lista
// genérica, hoja «Parámetros», ventana flotante, rechazo, sin editor) nunca se pliega sola.
SideFoldDecision PluginScreen::computeFold(juce::Rectangle<int> body) const
{
    const auto lm = layoutFor(density(), currentTextScale());
    SideFoldInput in;
    in.bodyWidth = body.getWidth();
    in.bodyHeight = body.getHeight();
    in.widths = panelSideWidths(lm.ctl, lm.gap, stageKnown_, lm.meterWidth, faderExtra(),
                                panelEdgeGap(density() == Density::Touch, lm.gap));
    in.need = editorNeed(state_.editorSize);
    in.editorInHole = state_.valid && state_.hasEditor && wantEditor_ && !paramsSheet_ && !floatingNow() &&
                      !state_.missing && state_.editorError.empty();
    in.userCollapsedLeft = sideCollapsed_;
    in.userCollapsedRight = channelCollapsed_;
    in.overrideLeft = overrideLeft_;
    in.overrideRight = overrideRight_;
    in.reducedWhileExpanded = reducedWhileExpanded_;
    in.autoBeforeLeft = autoBeforeLeft_;
    in.autoBeforeRight = autoBeforeRight_;
    auto decision = decideSideFold(in);
    if (faderDragExtra_ >= 0)
    {
        // Mientras dura un arrastre del borde el plegado automático no cambia (el borde no puede desaparecer bajo el
        // dedo): se conservan los plegados y sus motivos de antes y sólo se recalculan los anchos; al soltar se decide.
        in.overrideLeft = fold_.left;
        in.overrideRight = fold_.right;
        decision = decideSideFold(in);
        decision.leftReason = fold_.leftReason;
        decision.rightReason = fold_.rightReason;
    }
    return decision;
}

// Aplica la decisión a las dos columnas (plegado, punto de «plegada sola») y anota si fue automática (histéresis).
bool PluginScreen::reductionDrivenByHeight() const
{
    constexpr int kSlackPx = 8;
    return state_.editorWindow.width > 0 && state_.editorWindow.width + kSlackPx < body_.getWidth();
}

void PluginScreen::applyFoldState()
{
    const auto isAuto = [](SideFoldReason r) { return r == SideFoldReason::Auto || r == SideFoldReason::AutoFallback; };
    chainColumn_.setCollapsed(fold_.left == SideFold::Collapsed);
    chainColumn_.setAutoFolded(isAuto(fold_.leftReason));
    channelColumn_.setCollapsed(fold_.right == SideFold::Collapsed);
    channelColumn_.setAutoFolded(isAuto(fold_.rightReason));
    autoBeforeLeft_ = isAuto(fold_.leftReason);
    autoBeforeRight_ = isAuto(fold_.rightReason);
}

void PluginScreen::toggleBypass()
{
    if (!state_.valid || state_.emptyChannel)
        return;
    report(source_.setBypass(plugin_, !state_.bypass));
}

EditorPlacement PluginScreen::editorPlacement() const
{
    EditorPlacement p;
    const auto topLeft = localPointToGlobal(body_.getPosition());
    p.x = topLeft.x;
    p.y = topLeft.y;
    p.width = body_.getWidth();
    p.height = body_.getHeight();
    p.fullscreen = false;
    // WS-092: en el hueco, sin marco (sólo el editor del plugin). La ventana con marco nativo es la flotante (WS-113).
    p.frame = EditorFrame::None;
    const auto& displays = juce::Desktop::getInstance().getDisplays();
    if (displayOverride_ >= 0)
        p.display = displayOverride_;
    else if (!displays.displays.isEmpty())
    {
        const auto centre = topLeft + body_.getCentre() - body_.getPosition();
        const auto* where = displays.getDisplayForPoint(centre.toFloat());
        if (where == nullptr)
            where = displays.getPrimaryDisplay();
        if (where != nullptr)
            p.display = std::max(0, static_cast<int>(where - displays.displays.begin()));
    }
    return p;
}

void PluginScreen::openEditor(bool fromTouch)
{
    if (!state_.valid)
        return;
    if (!state_.hasEditor)
    {
        say(fromStd(editorUnavailableText(false, {})), NoticeClass::CommandError);
        return;
    }
    if (floatingNow())
        return; // WS-113: ya está en su ventana flotante; «Traer al hueco» la cierra y lo abre aquí
    wantEditor_ = true;
    dockedByUs_ = true; // WS-235
    autoOpenDone_ = true;
    const auto focus = ownedFocus(fromTouch && foregroundRequests_); // WS-123: `ownerWindow` con la conexión local
    // WS-123: el dueño sólo se fija al crear la ventana o al mostrarla oculta. Una ventana visible sin la app como
    // dueña (la app se reinició y el motor siguió) se cierra y se reabre con dueño.
    const bool recreate = ownership_ != nullptr && ownership_->enabled() && !ownership_->released() &&
                          state_.editor == EditorStatus::Visible && !ownership_->ownsEditor(state_.editorWindow);
    if (recreate)
        source_.closeEditor(plugin_);
    const auto placement = editorPlacement();
    lastPlacement_ = placement;
    hasLastPlacement_ = true;
    editorPending_ = recreate || state_.editor != EditorStatus::Visible;
    pendingSince_ = juce::Time::getMillisecondCounter();
    const auto result = source_.openEditor(plugin_, placement, focus);
    if (result != CommandResult::Ok && result != CommandResult::NoChange)
        editorPending_ = false;
    report(result);
    if (editorPending_) // el cuerpo ya es el hueco del editor: sin parpadeo de la UI genérica mientras llega el estado
    {
        updateButtons();
        resized();
        repaint();
    }
    updateWatch();
}

void PluginScreen::close()
{
    dismissLibrary(false); // WS-229 (a): «Volver» con el lateral abierto lo cierra
    cancelFaderDrag();
    releaseListening();
    releaseEditor();
    if (onClose)
        onClose();
}

void PluginScreen::dropEditor()
{
    // Sólo el editor del hueco se oculta; una ventana flotante persiste (WS-113) y la hoja «Parámetros» ya lo ocultó.
    if (showsEditorMarker() || editorPending_)
    {
        hideInFlight_ = true; // la defensa no repite una orden cuya respuesta aún no ha llegado (antes de enviarla: el
        hideInFlightMs_ = juce::Time::getMillisecondCounter(); // mock responde dentro de la propia llamada)
        source_.hideEditor(plugin_);
    }
    releaseEditorState();
}

PluginScreen::ViewState PluginScreen::viewState() const noexcept
{
    for (const juce::Component* c = this; c != nullptr; c = c->getParentComponent())
    {
        if (c->getPeer() != nullptr)
            everHadPeer_ = true;
        if (c->getParentComponent() == nullptr && c->getPeer() == nullptr && c != this)
        {
            // WS-235: una raíz sin padre ni ventana nativa sólo se tolera en las pruebas sin ventana. Si la pantalla
            // tuvo ventana alguna vez (producción), esa raíz es «ventana recreándose o aún no añadida»: no se sabe si
            // se ve ni si dejará de verse. En la duda, ninguna orden de editor (ni para mostrar ni para ocultar).
            if (everHadPeer_)
                return ViewState::Unknown;
            break;
        }
        if (!c->isVisible())
            return ViewState::Hidden;
    }
    return ViewState::Seen;
}

bool PluginScreen::userSees() const noexcept
{
    return viewState() == ViewState::Seen;
}

void PluginScreen::parentHierarchyChanged()
{
    (void)userSees(); // anota `everHadPeer_` en cuanto la ventana existe
}

void PluginScreen::suspendEditor()
{
    if (!wantEditor_ && !editorPending_)
        return; // ya soltó su editor (Volver, cambiar de modo): nada que repetir
    const bool wanted = wantEditor_;
    dropEditor();
    suspendedWant_ = wanted;
}

void PluginScreen::resumeAfterShow()
{
    if (!suspendedWant_ || !userSees())
        return;
    suspendedWant_ = false;
    wantEditor_ = true;
    autoOpenDone_ = false;
    autoOpenFromUser_ = false;
    hasLastPlacement_ = false;
    zHandle_ = 0;
    refresh(); // el estado de mientras estuvo oculta puede ser viejo; refresh también intenta la apertura
    tryAutoOpen();
}

void PluginScreen::guardHiddenEditor()
{
    if (!plugin_.isValid())
        return;
    const auto view = viewState();
    if (view == ViewState::Unknown)
        return; // WS-235: ventana recreándose: ni se sabe si se ve; ninguna orden
    const bool seen = view == ViewState::Seen;
    if (seen && !hideInFlight_ && !guardFired_)
        return; // pantalla a la vista y nada pendiente: sin coste
    const auto detail = source_.pluginDetail(plugin_);
    if (!detail.known || detail.editor != EditorStatus::Visible || detail.placement.frame != "none" || floatingNow())
    {
        hideInFlight_ = false; // el motor ya publica otro estado
        guardFired_ = false;
        return;
    }
    if (seen)
    {
        hideInFlight_ = false; // el editor incrustado visible con la pantalla a la vista es lo normal
        return;
    }
    // WS-235: sólo se oculta lo que es nuestro: abierto desde esta pantalla y, si el motor publica la ventana dueña
    // (conexión local), con la app como dueña. Un editor incrustado que abrió otro cliente no se toca.
    const bool ours = dockedByUs_ && (ownership_ == nullptr || !ownership_->enabled() || ownership_->released() ||
                                      ownership_->ownsEditor(detail.placement));
    if (!ours)
        return;
    if (guardFired_ || (hideInFlight_ && juce::Time::getMillisecondCounter() - hideInFlightMs_ < 1500))
        return;
    guardFired_ = true;
    juce::Logger::writeToLog("Editor incrustado visible con la pantalla de plugin oculta (plugin " +
                             juce::String(static_cast<juce::int64>(plugin_.value)) + "): editor.hide");
    source_.hideEditor(plugin_);
}

void PluginScreen::releaseEditor()
{
    dropEditor();
    suspendedWant_ = false;
    paramsSheet_ = false;
    hiddenForSheet_ = false;
    floatShown_ = false;
    nav_.close();
}

// ---- WS-092: editor nativo incrustado ------------------------------------------------------------------------------
void PluginScreen::releaseEditorState()
{
    wantEditor_ = false;
    editorPending_ = false;
    hiddenByWindow_ = false;
    hiddenByCover_ = false;
    followDirty_ = false;
    hasLastPlacement_ = false;
    zHandle_ = 0;
    if (hooks_ != nullptr)
        hooks_->stopAll();
}

bool PluginScreen::editorDocked() const noexcept
{
    return state_.valid && state_.hasEditor && state_.editor == EditorStatus::Visible && !hiddenByWindow_ &&
           !hiddenByCover_ && !paramsSheet_ && !floatingNow();
}

bool PluginScreen::editorBodyActive() const noexcept
{
    if (!state_.valid || !state_.hasEditor || state_.missing || paramsSheet_ || floatingNow())
        return false;
    if (state_.editor == EditorStatus::Visible)
        return true;
    if (!wantEditor_)
        return false;
    if (hiddenByWindow_ || hiddenByCover_)
        return true;
    return editorPending_ && state_.editorError.empty();
}

void PluginScreen::setWindowSync(std::shared_ptr<EditorWindowSync> sync)
{
    if (windowSync_ != nullptr && windowSync_ != sync)
        windowSync_->setEventHandler({}); // WS-242
    windowSync_ = std::move(sync);
    connectWindowSync();
}

void PluginScreen::connectWindowSync()
{
    if (windowSync_ == nullptr)
        return;
    // WS-242: los avisos llegan en el hilo de mensajes, diferidos; la pantalla puede haberse destruido entre medias
    // (el destructor se desapunta, y el SafePointer cubre lo que ya estuviera en cola en la propia sincronización).
    windowSync_->setEventHandler(
        [safe = juce::Component::SafePointer<PluginScreen>(this)](EditorWindowSync::SystemEvent event)
        {
            if (auto* screen = safe.getComponent())
                screen->onSystemWindowEvent(event);
        });
}

void PluginScreen::onSystemWindowEvent(EditorWindowSync::SystemEvent event)
{
    // WS-242 (macOS): el sistema pudo subir la app sobre el editor (activación, clic), minimizarla, ocultarla o dejar
    // el editor en otro Space. Lo mismo que el sondeo de 250 ms, pero ya.
    if (hooks_ == nullptr || !plugin_.isValid())
        return;
    pollWindow();
    if (event != EditorWindowSync::SystemEvent::SpaceChanged || windowSync_ == nullptr || !editorDocked() ||
        state_.editorHandle == 0)
        return;
    void* app = nullptr;
    if (auto* peer = getPeer())
        app = peer->getNativeHandle();
    if (!windowSync_->editorOffActiveSpace(state_.editorHandle, app))
        return;
    // El editor se quedó en otro Space (la app entró en pantalla completa o se movió de Space): se reenvía
    // `editor.show` con el mismo hueco y el motor lo trae al Space activo (EditorWindow.cpp, `bringToActiveSpace`).
    hasLastPlacement_ = false;
    scheduleFollow();
}

bool PluginScreen::syncZOrder()
{
    if (windowSync_ == nullptr || !editorDocked() || state_.editorHandle == 0)
        return false;
    if (editorOwned())
        return false; // WS-123: con dueña publicada el SO coloca la ventana; `placeBelow` queda de respaldo
    void* app = nullptr;
    if (auto* peer = getPeer())
        app = peer->getNativeHandle();
    return windowSync_->placeBelow(state_.editorHandle, app);
}

void PluginScreen::setAutoOpenAllowed(bool allowed)
{
    autoOpenAllowed_ = allowed;
    if (allowed)
        tryAutoOpen();
}

void PluginScreen::tryAutoOpen()
{
    if (!autoOpenAllowed_ || covered_ || !wantEditor_ || autoOpenDone_ || !state_.valid || !state_.hasEditor ||
        state_.missing || paramsSheet_ || floatingNow()) // covered_: una capa de la app lo taparía (WS-114 b)
        return;
    if (getWidth() <= 0 || body_.isEmpty()) // sin tamaño todavía: se reintenta en resized()
        return;
    openEditor(autoOpenFromUser_);
}

void PluginScreen::scheduleFollow()
{
    // WS-234: una pantalla oculta o que ya soltó su editor (`releaseEditor`) no coloca nada: su estado puede ser viejo
    // (la respuesta del `editor.hide` llega con la pantalla ya oculta) y «seguir el hueco» volvería a mostrar,
    // incrustado sobre la vista, un editor que acababa de ocultar (p. ej. al tocar el ojo de OTRO plugin del Rack).
    if (hooks_ == nullptr || !userSees() || !wantEditor_ || !editorDocked())
        return;
    if (hasLastPlacement_)
    {
        auto now = editorPlacement();
        now.fullscreen = false;
        if (now.x == lastPlacement_.x && now.y == lastPlacement_.y && now.width == lastPlacement_.width &&
            now.height == lastPlacement_.height && now.display == lastPlacement_.display)
            return; // el hueco sigue donde se mandó la última vez
    }
    followDirty_ = true;
    hooks_->startFollow();
}

void PluginScreen::flushFollow()
{
    followDirty_ = false;
    if (!userSees() || !wantEditor_ || !editorDocked() || body_.isEmpty()) // WS-234: ver scheduleFollow
        return;
    if (editorOwned() && appMinimised())
        return; // WS-123: con dueño el SO oculta la ventana con la app: ni editor.hide ni editor.show minimizada
    auto placement = editorPlacement();
    placement.fullscreen = false;
    if (hasLastPlacement_ && placement.x == lastPlacement_.x && placement.y == lastPlacement_.y &&
        placement.width == lastPlacement_.width && placement.height == lastPlacement_.height &&
        placement.display == lastPlacement_.display)
        return; // el hueco no se movió: nada que reenviar
    lastPlacement_ = placement;
    hasLastPlacement_ = true;
    source_.showEditorAt(plugin_, placement, ownedFocus()); // nunca pide el primer plano por colocar la ventana
    syncZOrder();
}

void PluginScreen::windowMinimised(bool minimised)
{
    if (!state_.valid)
        return;
    if (minimised)
    {
        if (wantEditor_ && editorDocked())
        {
            if (editorOwned())
                return; // WS-123: con dueño el SO oculta la ventana con la app: sin editor.hide ni estado propio
            source_.hideEditor(plugin_);
            hiddenByWindow_ = true;
            followDirty_ = false;
            updateWatch();
        }
        return;
    }
    if (!hiddenByWindow_)
        return;
    hiddenByWindow_ = false;
    if (wantEditor_ && state_.hasEditor && !paramsSheet_ && !floatingNow() && !hiddenByCover_)
    {
        auto placement = editorPlacement();
        placement.fullscreen = false;
        lastPlacement_ = placement;
        hasLastPlacement_ = true;
        source_.showEditorAt(plugin_, placement, ownedFocus()); // oculta: aquí sí se fija el dueño
        syncZOrder();
    }
    updateButtons();
    resized();
    repaint();
    updateWatch();
}

void PluginScreen::setCovered(bool covered)
{
    appCovered_ = covered;
    applyCover();
}

// WS-229 (a): `covered_` es el estado efectivo: una capa de la app o el lateral de la biblioteca.
void PluginScreen::applyCover()
{
    const bool covered = appCovered_ || libraryOpen_;
    if (covered_ == covered)
        return;
    covered_ = covered;
    if (covered)
    {
        // Sólo el editor del hueco: una ventana flotante persiste (WS-113) y la hoja «Parámetros» ya lo ocultó.
        if (state_.valid && wantEditor_ && editorDocked())
        {
            source_.hideEditor(plugin_); // editor.hide, nunca editor.close: conserva la memoria del editor
            hiddenByCover_ = true;
            followDirty_ = false;
            updateWatch();
        }
        return;
    }
    if (!hiddenByCover_)
    {
        tryAutoOpen(); // el panel entró con la capa abierta: ahora sí se puede abrir el editor
        return;
    }
    hiddenByCover_ = false;
    if (paramsSheet_)
        hiddenForSheet_ = true; // la hoja «Parámetros» se abrió con el editor ya oculto: ella lo devuelve al cerrarse
    if (state_.valid && !hiddenByWindow_ && wantEditor_ && state_.hasEditor && !paramsSheet_ && !floatingNow())
    {
        // El hueco se recalcula: la densidad, el texto o el tema pudieron cambiar con la capa abierta.
        auto placement = editorPlacement();
        placement.fullscreen = false;
        lastPlacement_ = placement;
        hasLastPlacement_ = true;
        source_.showEditorAt(plugin_, placement, ownedFocus()); // oculta: aquí sí se fija el dueño
        syncZOrder();
    }
    updateButtons();
    resized();
    repaint();
    updateWatch();
}

juce::Rectangle<int> PluginScreen::librarySideBounds() const
{
    auto area = getLocalBounds();
    area.removeFromTop(header_.getBottom());
    const int width = libraryDrawerWidth(area.getWidth(), density() == Density::Touch);
    return area.removeFromRight(width);
}

void PluginScreen::setLibraryOpen(bool open, bool restoreEditor)
{
    if (libraryOpen_ == open)
        return;
    libraryOpen_ = open;
    libraryEpoch_ = source_.connectionEpoch();
    scrim_.setVisible(open);
    if (open)
    {
        scrim_.setBounds(getLocalBounds().withTrimmedTop(header_.getBottom()));
        scrim_.toFront(false);
        applyCover();
    }
    else if (restoreEditor)
        applyCover();
    else
    {
        covered_ = appCovered_; // se navega a otro plugin: su editor se abrirá por su cuenta (`tryAutoOpen`)
        hiddenByCover_ = false;
    }
    resized(); // el estado vacío recentra su mensaje y muestra u oculta su botón
    repaint();
}

juce::Rectangle<int> PluginScreen::emptyMessageArea() const
{
    auto area = body_;
    if (libraryOpen_)
        area.setRight(std::min(area.getRight(), librarySideBounds().getX()));
    return area;
}

void PluginScreen::resumeEditor()
{
    if (!state_.valid || !wantEditor_ || !state_.hasEditor || paramsSheet_ || floatingNow() || covered_)
        return;
    autoOpenDone_ = false;
    hasLastPlacement_ = false;
    tryAutoOpen();
}

void PluginScreen::dismissLibrary(bool restoreEditor)
{
    if (!libraryOpen_)
        return;
    setLibraryOpen(false, restoreEditor);
    if (onLibraryDismissed)
        onLibraryDismissed();
}

void PluginScreen::updateWatch()
{
    // WS-123: con la dueña publicada el SO coloca y oculta la ventana: sólo queda el plazo de un `editor.open` sin
    // respuesta. El respaldo de WS-092 (orden Z, minimizar) sigue con `owner == 0`, motor antiguo o ventanas soltadas.
    const bool fallback = (editorDocked() || hiddenByCover_) && !editorOwned();
    if (hooks_ != nullptr)
        hooks_->setWatching(fallback || hiddenByWindow_ || editorPending_);
}

// ---- WS-123: dueño de la ventana del editor ------------------------------------------------------------------------
void PluginScreen::setEditorOwnership(EditorOwnership* ownership)
{
    if (ownership_ != nullptr && ownerListener_ != nullptr)
        ownership_->removeListener(ownerListener_.get());
    ownership_ = ownership;
    if (ownership_ != nullptr)
    {
        if (ownerListener_ == nullptr)
            ownerListener_ = std::make_unique<OwnerListener>(*this);
        ownership_->addListener(ownerListener_.get());
    }
    updateWatch();
}

bool PluginScreen::editorOwned() const
{
    return ownership_ != nullptr && ownership_->coupledFor(state_.editorWindow);
}

bool PluginScreen::watching() const
{
    return hooks_ != nullptr && hooks_->isWatching();
}

EditorFocus PluginScreen::ownedFocus(bool bringToFront) const
{
    EditorFocus focus;
    focus.bringToFront = bringToFront;
    if (ownership_ != nullptr)
        focus.ownerWindow = ownership_->ownerWindowForCommand();
    return focus;
}

bool PluginScreen::appMinimised() const
{
    const auto* peer = getPeer();
    return peer != nullptr && peer->isMinimised();
}

void PluginScreen::ownershipChanged()
{
    // Soltadas (o recuperadas): el respaldo de orden Z vuelve (o se retira). Recién soltado, la app se coloca ya bajo
    // el editor para que no se quede encima de otra aplicación.
    if (ownership_ != nullptr && ownership_->released())
        syncZOrder();
    updateWatch();
}

bool PluginScreen::reopenOwned(PluginId plugin)
{
    // Sólo el editor visible del hueco: uno oculto recibe el dueño en su próximo `editor.show`.
    if (plugin != plugin_ || !wantEditor_ || !editorDocked())
        return false;
    hasLastPlacement_ = false;
    zHandle_ = 0;
    openEditor(false); // una ventana visible sin la app como dueña se cierra y se reabre con dueño
    return true;
}

void PluginScreen::pollWindow()
{
    if (editorPending_ && juce::Time::getMillisecondCounter() - pendingSince_ > 4000)
    {
        editorPending_ = false; // el motor no contestó: se enseña la UI genérica
        updateButtons();
        resized();
        repaint();
    }
    if (auto* peer = getPeer())
    {
        // minimizada u oculta (isShowing mira el estado del par); WS-242: en macOS, también la app oculta (Cmd+H)
        const bool hidden =
            !isShowing() || (windowSync_ != nullptr && windowSync_->appConcealed(peer->getNativeHandle()));
        if (hidden != hiddenByWindow_)
            windowMinimised(hidden);
    }
    if (editorDocked() && juce::Process::isForegroundProcess())
        syncZOrder(); // la app se subió sobre el editor al pasar a primer plano
    updateWatch();
}

void PluginScreen::onShowingChanged()
{
    if (auto* peer = getPeer(); peer != nullptr && (wantEditor_ || hiddenByWindow_))
        windowMinimised(!isShowing() || (windowSync_ != nullptr && windowSync_->appConcealed(peer->getNativeHandle())));
}

void PluginScreen::onFocusChanged()
{
    if (editorDocked() && juce::Process::isForegroundProcess())
        syncZOrder();
}

void PluginScreen::scrollTo(int y)
{
    viewport_.setViewPosition(0, std::max(0, y));
}

void PluginScreen::say(const juce::String& text, NoticeClass cls)
{
    status_ = text;
    if (onStatus)
        onStatus(text, cls);
}

void PluginScreen::report(CommandResult result, const juce::String& okText)
{
    if (onResult)
        onResult(result, okText);
    if (result == CommandResult::Ok || result == CommandResult::NoChange)
    {
        if (result == CommandResult::Ok && okText.isNotEmpty())
            say(okText, NoticeClass::Confirmation);
        return;
    }
    const auto text = describeResult(result);
    if (!text.empty())
        say(fromStd(text), NoticeClass::CommandError);
    // Rechazado: la fuente manda; se vuelve a pintar desde ella para deshacer lo que el control haya movido.
    list_.setState(state_, true);
    refresh();
}

void PluginScreen::visibilityChanged()
{
    if (!isVisible())
    {
        suspendEditor();       // WS-234: oculta a pelo (sin «Volver»): el editor se suelta por el mismo camino
        dismissLibrary(false); // WS-229 (a)
        cancelFaderDrag();
        releaseListening();
        chainColumn_.clearThumbnails(); // WS-209 (c): al cerrar la pantalla la caché de miniaturas se vacía
    }
    updateStageMeterDemand(); // WS-214: al cerrar la pantalla se dan de baja los medidores de etapa
}

// ---- Maquetación -------------------------------------------------------------------------------------------------
void PluginScreen::layoutStrip(juce::Rectangle<int> area)
{
    // WS-139: los chips de estado ya no tienen sitio en la fila (el bypass está en su botón y en el punto de la
    // pestaña, SHOW en la barra superior, «sin editor» en el cuerpo); las pestañas ocupan el tramo que reparte
    // `planPanelBar`.
    for (auto* chip : {&bypassChip_, &showChip_, &noEditorChip_})
        chip->setBounds({});
    chipsArea_ = {};
    tabs_.setBounds(state_.valid ? area : juce::Rectangle<int>{});
}

void PluginScreen::showMoreMenu()
{
    juce::PopupMenu menu;
    constexpr int kCloseAll = 1, kRetry = 2, kA = 3, kB = 4;
    for (const auto item : barPlan_.overflow)
    {
        switch (item)
        {
        case PanelBarItem::CloseAll:
            menu.addItem(kCloseAll, tr("app.plugin.menu.closeAll"));
            break;
        case PanelBarItem::Retry:
            menu.addItem(kRetry, tr("app.plugin.menu.retry"));
            break;
        case PanelBarItem::AbA:
            menu.addItem(kA, tr("app.plugin.ab.menu.a"), true, abA_.isToggled());
            break;
        case PanelBarItem::AbB:
            menu.addItem(kB, tr("app.plugin.ab.menu.b"), true, abB_.isToggled());
            break;
        }
    }
    juce::Component::SafePointer<PluginScreen> self(this);
    showMenuPanicSafe(std::move(menu), juce::PopupMenu::Options().withTargetComponent(&more_).withMinimumWidth(220),
                      [self](int result)
                      {
                          if (self == nullptr)
                              return;
                          switch (result)
                          {
                          case kCloseAll:
                              if (self->onCloseAllFloating)
                                  self->onCloseAllFloating();
                              break;
                          case kRetry:
                              self->openEditor(true);
                              break;
                          case kA:
                              self->switchAb(AbSlot::A);
                              break;
                          case kB:
                              self->switchAb(AbSlot::B);
                              break;
                          default:
                              break;
                          }
                      });
}

void PluginScreen::layoutTools(juce::Rectangle<int> area)
{
    const auto m = metricsFor(density());
    const auto lm = layoutFor(density(), currentTextScale());
    searchIcon_ = {};
    for (auto* c : std::initializer_list<juce::Component*>{&copyAb_, &openAll_, &clearSearch_, &search_, &abChip_})
        c->setBounds({});
    if (area.isEmpty())
        return;
    const int ctl = lm.ctl;
    const int copyW = copyAb_.idealWidth();
    const int chipW = abChip_.isVisible() ? abChip_.idealWidth() : 0;
    const int openW = openAll_.isVisible() ? openAll_.idealWidth() : 0;
    const int resetW = resetKeys_.isVisible() ? std::max(resetKeys_.idealWidth(), 8 * ctl) : 0;
    const int searchMin = 2 * ctl + 6 * ctl;
    const int group1Min = searchMin + (openW > 0 ? m.gap + openW : 0) + (resetW > 0 ? m.gap + resetW : 0);
    const int group2 = copyW + (chipW > 0 ? m.gap + chipW : 0);
    toolsTwoRows_ = group1Min + 2 * m.gap + group2 > area.getWidth();

    auto row1 = area.removeFromTop(ctl);
    juce::Rectangle<int> row2;
    if (toolsTwoRows_)
    {
        area.removeFromTop(m.gap);
        row2 = area.removeFromTop(ctl);
    }
    else
        row2 = row1.removeFromRight(group2); // el grupo A/B va a la derecha de la misma fila
    if (!toolsTwoRows_)
        row1.removeFromRight(2 * m.gap);

    if (resetW > 0)
    {
        resetKeys_.setBounds(row1.removeFromRight(resetW));
        row1.removeFromRight(m.gap);
    }
    if (openW > 0)
    {
        openAll_.setBounds(row1.removeFromRight(openW));
        row1.removeFromRight(m.gap);
    }
    searchIcon_ = row1.removeFromLeft(ctl);
    clearSearch_.setBounds(row1.removeFromRight(ctl));
    search_.setBounds(row1);
    keyStrip_ = keyPinsAvailable() ? tools_ : juce::Rectangle<int>{};

    copyAb_.setBounds(row2.removeFromLeft(copyW));
    if (chipW > 0)
    {
        row2.removeFromLeft(m.gap);
        const auto slot = row2.removeFromLeft(chipW);
        abChip_.setBounds(slot.withSizeKeepingCentre(chipW, abChip_.chipHeight()));
    }
}

void PluginScreen::resized()
{
    if (inLayout_)
    {
        relayoutPending_ = true;
        return;
    }
    inLayout_ = true;
    doLayout();
    inLayout_ = false;
    if (relayoutPending_)
    {
        relayoutPending_ = false;
        resized();
    }
}

void PluginScreen::doLayout()
{
    const auto m = metricsFor(density());
    const auto lm = layoutFor(density(), currentTextScale());
    // WS-139: una sola fila (`ctl + 2·barPad`, como las del Rack) con Volver, canales, pestañas y acciones; debajo, sin
    // más barras, el hueco del editor (con 4 px abajo). El aviso de recorte es un chip dentro de la fila.
    constexpr int kVPad = 4;
    header_ = getLocalBounds().removeFromTop(headerHeight(density()));
    if (libraryOpen_)
        scrim_.setBounds(getLocalBounds().withTrimmedTop(header_.getBottom())); // WS-229 (a)
    auto area = getLocalBounds().withTrimmedTop(header_.getHeight()).reduced(m.margin, 0);
    area.removeFromBottom(kVPad);
    strip_ = {};
    titleArea_ = {};
    // WS-209 (c): la regla de plegado de las dos columnas se evalúa aquí, ANTES de colocarlas y de `tryAutoOpen()`,
    // para que el editor de un plugin nuevo se abra ya en su hueco definitivo.
    const int extra = faderExtra();
    const auto sides = panelSideWidths(lm.ctl, lm.gap, stageKnown_, lm.meterWidth, extra,
                                       panelEdgeGap(density() == Density::Touch, lm.gap));
    fold_ = computeFold(area);
    applyFoldState();
    // WS-219 (c, 4B): la columna derecha desplegada deja `edge` hacia el editor; plegada, el `gap` de siempre
    const int rightGap = fold_.right == SideFold::Expanded ? sides.edge : sides.gap;
    // WS-209 (b): a la derecha, la columna del canal a todo el alto del cuerpo; el hueco pierde `right + gap`
    channelColumnArea_ = {};
    if (state_.valid && area.getWidth() > fold_.rightWidth + rightGap) // sin plugin válido no se reserva sitio
    {
        channelColumnArea_ = area.removeFromRight(fold_.rightWidth);
        area.removeFromRight(rightGap);
    }
    channelColumn_.setGrowthPx(extra);
    inputStrip_.setGrowthPx(extra);
    channelColumn_.setVisible(!channelColumnArea_.isEmpty() && state_.valid);
    channelColumn_.setBounds(channelColumnArea_);
    // WS-209 (c): a la izquierda, la cadena del canal en tarjetas (`5·ctl`) o en franja (`ctl + 8`)
    // WS-214: en el borde izquierdo, la franja de entrada (la ganancia de entrada de la cadena); se pliega con la
    // cadena
    chainColumnArea_ = {};
    inputStripArea_ = {};
    const int leftW = fold_.leftWidth;
    const int stripW = fold_.stripWidth > 0 ? fold_.stripWidth + sides.edge : 0;
    if (state_.valid && area.getWidth() > stripW + leftW + sides.gap + 2 * lm.ctl)
    {
        if (stripW > 0)
        {
            inputStripArea_ = area.removeFromLeft(fold_.stripWidth);
            area.removeFromLeft(sides.edge);
        }
        chainColumnArea_ = area.removeFromLeft(leftW);
        area.removeFromLeft(sides.gap);
    }
    if (inputStripArea_.isEmpty()) // plegar la franja (a mano o sola) con «Escuchar entrada» pulsado: se suelta antes
        inputStrip_.releaseListen();
    inputStrip_.setVisible(!inputStripArea_.isEmpty());
    inputStrip_.setBounds(inputStripArea_);
    chainColumn_.setVisible(!chainColumnArea_.isEmpty());
    chainColumn_.setBounds(chainColumnArea_);
    // WS-219 (a): los bordes de arrastre ocupan SÓLO el hueco `gap` entre la columna y lo que tiene al lado (la cadena
    // o el editor): su zona de agarre no solapa ningún mando de la columna (sólo existen con la columna a la vista y
    // sin plegar)
    {
        const bool touch = density() == Density::Touch;
        const int maxExtra = panelFaderExtra(touch, kPanelFaderSizes - 1);
        stripEdge_.setRange(0, maxExtra);
        channelEdge_.setRange(0, maxExtra);
        const bool stripOn = !inputStripArea_.isEmpty();
        const bool channelOn = !channelColumnArea_.isEmpty() && state_.valid && !channelColumn_.collapsed();
        stripEdge_.setVisible(stripOn);
        channelEdge_.setVisible(channelOn);
        if (stripOn)
        {
            stripEdge_.setBounds(inputStripArea_.getRight(), inputStripArea_.getY(), sides.edge,
                                 inputStripArea_.getHeight());
            stripEdge_.setBorderX(sides.edge / 2);
        }
        if (channelOn)
        {
            channelEdge_.setBounds(channelColumnArea_.getX() - rightGap, channelColumnArea_.getY(), rightGap,
                                   channelColumnArea_.getHeight());
            channelEdge_.setBorderX(rightGap / 2);
        }
    }
    updateStageMeterDemand();
    body_ = area;

    const auto strong = FontRegistry::instance().font(TypeRole::BodyStrong, density(), currentTextScale());
    const int pad = lm.gap + 4;
    const int side = std::clamp(lm.ctl / 2, 16, 24);
    const auto labelled = [&](const juce::String& text)
    { return std::max(lm.ctl, 2 * pad + side + lm.gap + juce::GlyphArrangement::getStringWidthInt(strong, text)); };
    const juce::String floatLabel = tr(floatingNow() ? "app.plugin.bar.float.on" : "app.plugin.bar.float");

    auto bar = header_.reduced(m.margin, lm.barPad);
    PanelBarMeasure pm;
    pm.width = bar.getWidth();
    pm.gap = m.gap;
    pm.ctl = lm.ctl;
    pm.nChannels = static_cast<int>(tabs_.model().channels.size());
    // WS-209 (c): sin pestañas de plugin en la fila; el tramo de `tabs` lleva el selector de canal y el título del
    // activo
    pm.nPlugins = tabs_.pluginTabsVisible() ? static_cast<int>(tabs_.model().tabs.size()) : 0;
    pm.tabsIdealWidth = tabs_.pluginTabsVisible() ? tabs_.tabsIdealWidth() : 0;
    pm.titleW = tabs_.pluginTabsVisible() ? 0 : tabs_.tabsIdealWidth();
    pm.backLabelled = labelled(tr("app.plugin.bar.back"));
    pm.paramsLabelled = labelled(tr("app.plugin.bar.params"));
    pm.floatLabelled = labelled(floatLabel);
    pm.listenLabelled = listen_.idealWidth();
    pm.hasParams = params_.isVisible();
    pm.hasFloat = float_.isVisible();
    pm.hasAb = wantAb_;
    pm.hasListen = listen_.isVisible();
    pm.hasCloseAll = wantCloseAll_;
    pm.hasRetry = wantRetry_;
    barPlan_ = planPanelBar(pm);
    const auto& plan = barPlan_;
    barLabels_ = plan.level < PanelBarLevel::IconsOnly;
    back_.setText(barLabels_ ? tr("app.plugin.bar.back") : juce::String());
    params_.setText(barLabels_ ? tr("app.plugin.bar.params") : juce::String());
    float_.setText(barLabels_ ? floatLabel : juce::String());
    editor_.setText({});
    closeAll_.setText({}); // sólo icono; el recuento va en el nombre accesible

    const auto inBar = [&](Span s)
    { return juce::Rectangle<int>(bar.getX() + s.x, bar.getY(), s.width, bar.getHeight()); };
    const auto put = [&](juce::Component& c, Span s)
    {
        if (s.empty())
            c.setBounds({});
        else
            c.setBounds(inBar(s));
    };
    put(back_, plan.back);
    put(previous_, plan.prev);
    put(next_, plan.next);
    put(bypass_, plan.bypass);
    put(params_, plan.params);
    put(float_, plan.floatBtn);
    put(abA_, plan.abA);
    put(abB_, plan.abB);
    abA_.setVisible(wantAb_ && !plan.abA.empty()); // en el menú «…» no queda un botón invisible a medias
    abB_.setVisible(wantAb_ && !plan.abB.empty());
    closeAll_.setVisible(wantCloseAll_ && !plan.closeAll.empty());
    editor_.setVisible(wantRetry_ && !plan.retry.empty());
    listen_.setShowText(plan.listen.width >= pm.listenLabelled);
    put(listen_, plan.listen);
    put(closeAll_, plan.closeAll);
    put(editor_, plan.retry);
    put(more_, plan.more);
    more_.setVisible(!plan.overflow.empty());
    strip_ = inBar(plan.tabs);
    tabs_.setChannelNames(plan.channelNames);
    layoutStrip(strip_);

    // Marcador de ventana flotante: botón «Traer al hueco» en el centro del cuerpo
    dockBack_.setBounds({});
    if (floatingNow() && !body_.isEmpty())
    {
        const int w = std::max(dockBack_.idealWidth(), 6 * lm.ctl);
        const auto at = body_.withTrimmedTop(body_.getHeight() / 4 + m.controlHeight + 2 * m.controlHeight + m.gap);
        dockBack_.setBounds(at.withSizeKeepingCentre(w, lm.ctl).withY(at.getY()));
    }

    // WS-226: estado vacío: «+ Añadir plugin» en el centro del cuerpo, bajo el mensaje que pinta `paint`
    addFirst_.setBounds({});
    if (emptyMode() && !body_.isEmpty() &&
        !libraryOpen_) // con el lateral abierto el botón grande sobra: la biblioteca ya está abierta
    {
        const int w = std::max(addFirst_.idealWidth(), 6 * lm.ctl);
        const auto at = body_.withTrimmedTop(body_.getHeight() / 4 + m.controlHeight + 2 * m.controlHeight + m.gap);
        addFirst_.setBounds(at.withSizeKeepingCentre(w, lm.ctl).withY(at.getY()));
    }

    banner_ = {};
    noEditorNote_ = {};
    auto listArea = body_;
    if (bannerText().isNotEmpty())
        banner_ = listArea.removeFromTop(m.controlHeight * 2);
    // Herramientas sobre la lista: búsqueda, abrir todo, restablecer claves, copiar A→B
    tools_ = {};
    searchIcon_ = {};
    keyStrip_ = {};
    if (viewport_.isVisible() && state_.valid)
    {
        // Alto de las herramientas según quepan en una o dos filas (layoutTools lo decide con el ancho)
        const int ctl = lm.ctl;
        const int chipW = abChip_.isVisible() ? abChip_.idealWidth() : 0;
        const int openW = openAll_.isVisible() ? openAll_.idealWidth() : 0;
        const int resetW = resetKeys_.isVisible() ? std::max(resetKeys_.idealWidth(), 8 * ctl) : 0;
        const int group1Min = 8 * ctl + (openW > 0 ? m.gap + openW : 0) + (resetW > 0 ? m.gap + resetW : 0);
        const int group2 = copyAb_.idealWidth() + (chipW > 0 ? m.gap + chipW : 0);
        const bool two = group1Min + 2 * m.gap + group2 > listArea.getWidth();
        tools_ = listArea.removeFromTop(two ? 2 * ctl + m.gap : ctl);
        listArea.removeFromTop(m.gap);
        layoutTools(tools_);
    }
    else
        layoutTools({});
    if (viewport_.isVisible() && noEditorNoteText().isNotEmpty())
    {
        const auto caption = FontRegistry::instance().font(TypeRole::Caption, density(), currentTextScale());
        noEditorNote_ = listArea.removeFromTop(static_cast<int>(std::ceil(caption.getHeight())) + 8);
    }
    viewport_.setBounds(listArea);
    // El ancho útil depende de que aparezca la barra vertical: dos pasadas.
    const int bar0 = viewport_.getScrollBarThickness();
    int width = std::max(1, listArea.getWidth());
    int height = list_.idealHeight(width);
    if (height > listArea.getHeight())
    {
        width = std::max(1, listArea.getWidth() - bar0);
        height = list_.idealHeight(width);
    }
    list_.setSize(width, std::max(height, listArea.getHeight()));
    scheduleFollow(); // WS-092: el hueco pudo cambiar
    tryAutoOpen();
}

bool PluginScreen::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        if (libraryOpen_)
            dismissLibrary(); // WS-229 (a): Esc cierra primero el lateral de la biblioteca
        else if (paramsSheet_)
            closeParamsSheet(); // Esc cierra primero la hoja «Parámetros»; el siguiente vuelve al modo de origen
        else
            close();
        return true;
    }
    return false;
}

juce::String PluginScreen::noEditorNoteText() const
{
    if (!state_.valid || state_.emptyChannel || state_.hasEditor || state_.missing)
        return {};
    return tr("app.plugin.noEditorNote");
}

juce::String PluginScreen::bannerText() const
{
    if (!state_.valid || !state_.hasEditor || state_.editor == EditorStatus::Visible || state_.editorError.empty())
        return {};
    return fromStd(editorUnavailableText(true, state_.editorError, state_.editorErrorCode));
}

void PluginScreen::paint(juce::Graphics& g)
{
    const auto mode = theme().mode();
    const auto t = tokensFor(mode);
    const auto d = density();
    const auto scale = currentTextScale();
    const auto m = metricsFor(d);
    const auto lm = layoutFor(d, scale);
    const auto& fonts = FontRegistry::instance();
    const auto col = [](std::uint32_t argb) { return DesignComponent::colour(argb); };
    g.fillAll(col(t.bg));
    // WS-091: barra superior a todo el ancho, `surface` con borde inferior `line`.
    g.setColour(col(t.surface));
    g.fillRect(header_);
    g.setColour(col(t.line));
    g.fillRect(header_.getX(), header_.getBottom() - 1, header_.getWidth(), 1);

    // Icono de la búsqueda
    if (!searchIcon_.isEmpty())
    {
        const float side = static_cast<float>(std::clamp(lm.ctl / 2, 16, 24));
        drawIcon(g, Icon::Search, searchIcon_.toFloat().withSizeKeepingCentre(side, side), col(t.fg2));
    }

    // Sin editor propio: nota discreta de una línea (texto secundario, sin caja)
    if (!noEditorNote_.isEmpty())
    {
        g.setColour(col(t.fg2));
        g.setFont(fonts.font(TypeRole::Caption, d, scale));
        g.drawFittedText(noEditorNoteText(), noEditorNote_.reduced(m.margin, 0), juce::Justification::centredLeft, 1);
    }

    // El motor rechazó abrir el editor: franja de aviso sobre la UI genérica
    if (!banner_.isEmpty())
    {
        g.setColour(col(t.bypass).withAlpha(0.18f));
        g.fillRoundedRectangle(banner_.toFloat(), static_cast<float>(lm.radiusCard));
        g.setColour(col(t.bypass));
        g.drawRoundedRectangle(banner_.toFloat().reduced(0.5f), static_cast<float>(lm.radiusCard), 1.0f);
        g.setColour(col(t.fg));
        g.setFont(fonts.font(TypeRole::Body, d, scale));
        g.drawFittedText(bannerText(), banner_.reduced(m.margin, 2), juce::Justification::centredLeft, 2);
    }

    // Mensajes del cuerpo cuando no hay parámetros que mostrar
    juce::String message, detail;
    if (!state_.valid)
    {
        message = tr("app.plugin.body.gone.message");
        detail = tr("app.plugin.body.gone.detail");
    }
    else if (state_.emptyChannel)
    {
        // WS-226: canal sin plugins
        const auto name = state_.channelName.empty() ? tr("app.plugin.channel", {{"n", state_.channelNumber}})
                                                     : fromStd(state_.channelName);
        message = tr("app.plugin.body.empty.message", {{"name", name.toStdString()}});
        detail = tr("app.plugin.body.empty.detail");
    }
    else if (floatingNow())
    {
        // WS-113: el editor está en su ventana flotante; el hueco lo explica y ofrece traerlo de vuelta
        message = tr("app.plugin.body.floating.message");
        detail = tr("app.plugin.body.floating.detail");
    }
    else if (editorBodyActive())
    {
        // WS-092: el hueco es del editor del plugin; fondo neutro bajo su ventana, sin texto
        g.setColour(col(t.surface));
        g.fillRect(body_);
    }
    else if (state_.missing)
    {
        message = tr("app.plugin.body.missing.message");
        detail = tr("app.plugin.body.missing.detail", {{"name", state_.label}});
    }
    else if (state_.params.empty())
    {
        message = tr("app.plugin.body.noParams.message");
        detail = state_.hasEditor ? tr("app.plugin.body.noParams.detail") : juce::String();
    }
    if (message.isNotEmpty())
    {
        auto area = body_.withTrimmedTop(body_.getHeight() / 4);
        if (state_.emptyChannel)
            area = emptyMessageArea().withTrimmedTop(body_.getHeight() / 4);
        g.setColour(col(t.fg));
        g.setFont(fonts.font(TypeRole::Heading, d, scale));
        g.drawFittedText(message, area.removeFromTop(m.controlHeight), juce::Justification::centred, 1);
        g.setColour(col(t.fg2));
        g.setFont(fonts.font(TypeRole::Body, d, scale));
        g.drawFittedText(detail, area.removeFromTop(2 * m.controlHeight).reduced(m.margin * 2, 0),
                         juce::Justification::centredTop, 3);
    }
}
} // namespace backlinedsp::ui
