#include "backlinedsp/ui/ChainOutputColumn.h"
#include "backlinedsp/ui/DesignText.h"

#include "backlinedsp/ui/rack/FaderGestureLogic.h"
#include "backlinedsp/ui/rack/StageGainLogic.h"

#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/LayoutMetrics.h"
#include "backlinedsp/ui/Tr.h"

#include <algorithm>
#include <cmath>

namespace backlinedsp::ui
{
namespace
{
constexpr float kDim = 0.45f; ///< atenuado (mismo valor que el resto de la Cadena)

juce::String text(const std::string& s)
{
    return ws(s);
}

/// «−12,0 dB» / «−∞ dB»: el texto del valor de un fader (el mismo de todas las vistas).
juce::String levelText(float db)
{
    return ws(gainText(db));
}

void styleButton(IconButton& b, ThemeMode mode, Density density, TextScale scale)
{
    b.setStyle(mode, density, scale);
}

void setAlphaIf(juce::Component& c, float alpha)
{
    if (std::abs(c.getAlpha() - alpha) > 0.001f)
        c.setAlpha(alpha);
}

void setTextIf(IconButton& b, const juce::String& t)
{
    if (b.text() != t)
        b.setText(t);
}

/// Radio de las esquinas del tema (2 px en los Clásicos, el de la densidad en los demás).
float themedRadius(const Theme& theme, Density density)
{
    return static_cast<float>(layoutForTheme(theme.mode(), density, currentTextScale()).radiusCard);
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// LevelSlider
// ---------------------------------------------------------------------------------------------------------------------
LevelSlider::LevelSlider()
{
    setWantsKeyboardFocus(true);
}

int LevelSlider::thumbWidth() const
{
    return std::max(20, metrics().ctl / 2);
}

juce::Rectangle<float> LevelSlider::trackBounds() const
{
    const float half = static_cast<float>(thumbWidth()) * 0.5f;
    const float h = metrics().ctl >= 56 ? 10.0f : 8.0f;
    return {half, (static_cast<float>(getHeight()) - h) * 0.5f,
            std::max(1.0f, static_cast<float>(getWidth()) - 2.0f * half), h};
}

float LevelSlider::clampToRange(float db) const noexcept
{
    if (!(db == db))
        return minDb_;
    return db < minDb_ ? minDb_ : (db > maxDb_ ? maxDb_ : db);
}

float LevelSlider::fractionOf(float db) const noexcept
{
    return (clampToRange(db) - minDb_) / (maxDb_ - minDb_);
}

void LevelSlider::setRange(float minDb, float maxDb)
{
    if (!(minDb < maxDb) || (minDb == minDb_ && maxDb == maxDb_))
        return;
    minDb_ = minDb;
    maxDb_ = maxDb;
    valueDb_ = clampToRange(valueDb_);
    repaint();
}

float LevelSlider::xForDb(float db) const
{
    const auto track = trackBounds();
    return track.getX() + fractionOf(db) * track.getWidth();
}

float LevelSlider::dbForX(float x) const
{
    const auto track = trackBounds();
    const float f = (x - track.getX()) / track.getWidth();
    const float c = !(f == f) ? 0.0f : (f < 0.0f ? 0.0f : (f > 1.0f ? 1.0f : f));
    return minDb_ + c * (maxDb_ - minDb_);
}

void LevelSlider::setValueDb(float db)
{
    const float c = clampToRange(db);
    if (dragging_ || c == valueDb_)
        return;
    valueDb_ = c;
    repaint();
    if (auto* handler = getAccessibilityHandler())
        handler->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
}

void LevelSlider::setBlocked(bool blocked)
{
    if (blocked_ == blocked)
        return;
    blocked_ = blocked;
    if (blocked)
        cancelDrag(); // bloqueado no se mueve: un arrastre abierto se corta como con Esc
    repaint();
}

void LevelSlider::apply(float db, bool release)
{
    const float c = clampToRange(db);
    const bool changed = c != valueDb_;
    valueDb_ = c;
    if (changed)
    {
        repaint();
        if (auto* handler = getAccessibilityHandler())
            handler->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
        if (onChange)
            onChange(valueDb_);
    }
    if (release && onRelease)
        onRelease(valueDb_);
}

void LevelSlider::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto track = trackBounds();
    const float radius = track.getHeight() * 0.5f;
    g.setColour(colour(t.surface3));
    g.fillRoundedRectangle(track, radius);
    const float thumbX = xForDb(valueDb_);
    g.setColour(colour(operableFill(dragging_)));
    g.fillRoundedRectangle(track.withRight(std::max(track.getX() + 1.0f, thumbX)), radius);
    // Marca de 0 dB
    const float zeroX = std::floor(xForDb(0.0f)) + 0.5f;
    g.setColour(colour(t.fg3));
    g.drawLine(zeroX, track.getY() - 4.0f, zeroX, track.getBottom() + 4.0f, 1.0f);
    // Tirador: toda la altura menos un hueco
    const float thumbH = static_cast<float>(std::max(getHeight() - 8, 12));
    const juce::Rectangle<float> thumb(thumbX - static_cast<float>(thumbWidth()) * 0.5f,
                                       (static_cast<float>(getHeight()) - thumbH) * 0.5f,
                                       static_cast<float>(thumbWidth()), thumbH);
    g.setColour(colour(dragging_ ? t.surface3 : t.surface2));
    g.fillRoundedRectangle(thumb, 4.0f);
    g.setColour(colour(controlBorder()));
    g.drawRoundedRectangle(thumb.reduced(0.5f), 4.0f, 1.0f);
    g.setColour(colour(t.fg));
    g.drawLine(thumb.getCentreX(), thumb.getY() + 7.0f, thumb.getCentreX(), thumb.getBottom() - 7.0f, 2.0f);
    if (hasKeyboardFocus(false))
        paintFocusRing(g, thumb.expanded(1.0f), 4.0f);
}

juce::MouseEvent LevelSlider::syntheticEvent(float x) const
{
    const auto source = juce::Desktop::getInstance().getMainMouseSource();
    const juce::Point<float> p(x, static_cast<float>(getHeight()) * 0.5f);
    const auto now = juce::Time::getCurrentTime();
    return juce::MouseEvent(source, p, juce::ModifierKeys(), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                            const_cast<LevelSlider*>(this), const_cast<LevelSlider*>(this), now, p, now, 1, false);
}

bool LevelSlider::admits(const juce::MouseEvent& e)
{
    switch (grip_.admit(e))
    {
    case FaderGrip::Admit::Rejected:
        return false;
    case FaderGrip::Admit::Accepted:
        return true;
    case FaderGrip::Admit::AcceptedAfterLostRelease:
        // El dueño ya no está pulsado aunque su `mouseUp` no llegara: el gesto se descarta (sin crear ni mandar
        // nada más) y el evento nuevo se atiende con normalidad. El control nunca queda bloqueado.
        dragging_ = false;
        repaint();
        return true;
    }
    return true;
}

void LevelSlider::handleDown(const juce::MouseEvent& e)
{
    if (blocked_)
    {
        if (onBlockedTap)
            onBlockedTap();
        return;
    }
    if (!admits(e))
        return; // otro puntero con un agarre ajeno abierto: ni lo reinicia ni lo corta
    grabKeyboardFocus();
    dragging_ = false;
    grip_.release();
    if (!grip_.grab(e, static_cast<float>(thumbWidth()), static_cast<float>(metrics().ctl)).inZone)
        return; // WS-277: un clic o toque en el carril sólo da el foco: ni valor, ni orden
    dragging_ = true;
    dragStartDb_ = valueDb_;
    repaint(); // el mando se agarra donde está: no cambia el valor
}

void LevelSlider::handleDrag(const juce::MouseEvent& e)
{
    // La segunda comprobación no es redundante: `admits` puede soltar un agarre perdido y poner `dragging_` a falso.
    if (!dragging_ || !admits(e) || !dragging_)
        return;
    const auto d = grip_.drag(e);
    if (!d.moved)
        return; // puntero quieto (p. ej. tras un cambio de geometría o un desplazamiento): no se emite nada
    apply(dbForX(d.target), false);
}

void LevelSlider::cancelDrag()
{
    if (!dragging_)
        return;
    // Cancela el gesto (Esc o bloqueo): el nivel vuelve al del principio. En una fila sin envío no se mandó nada; en
    // una con envío el motor ya recibió los valores intermedios y se le manda el original (una orden). No «suelta».
    dragging_ = false;
    grip_.release();
    const bool changed = valueDb_ != dragStartDb_;
    valueDb_ = dragStartDb_;
    repaint();
    if (changed && onChange)
        onChange(valueDb_);
}

void LevelSlider::finishDrag()
{
    if (!dragging_)
        return;
    dragging_ = false;
    grip_.release();
    repaint();
    // Un toque sobre el mando (sin cambiar el valor) no «suelta» nada: una fila sin envío no se crea (D3 de WS-277).
    if (valueDb_ != dragStartDb_ && onRelease)
        onRelease(valueDb_);
}

void LevelSlider::handleUp(const juce::MouseEvent& e)
{
    if (!dragging_ || !admits(e) || !dragging_)
        return; // soltar otro puntero no corta el arrastre
    const auto d = grip_.drag(e);
    if (d.moved)
        apply(dbForX(d.target), false);
    finishDrag();
}

void LevelSlider::pressAt(float x)
{
    handleDown(syntheticEvent(x));
}

void LevelSlider::dragAt(float x)
{
    handleDrag(syntheticEvent(x));
}

void LevelSlider::releaseAt(float x)
{
    handleUp(syntheticEvent(x));
}

void LevelSlider::mouseDown(const juce::MouseEvent& e)
{
    handleDown(e);
}

void LevelSlider::mouseDrag(const juce::MouseEvent& e)
{
    handleDrag(e);
}

void LevelSlider::mouseUp(const juce::MouseEvent& e)
{
    handleUp(e);
}

void LevelSlider::mouseEnter(const juce::MouseEvent&)
{
    grip_.mouseEnter();
}

void LevelSlider::mouseExit(const juce::MouseEvent&)
{
    grip_.mouseExit();
}

void LevelSlider::moved()
{
    grip_.geometryChanged();
}

void LevelSlider::resized()
{
    grip_.geometryChanged();
}

void LevelSlider::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    // Bloqueado o sin entrada de valor (una fila sin envío no crea uno a −59 dB con la rueda): el evento sube al padre.
    if (blocked_ || !keyboardEnabled_)
    {
        Component::mouseWheelMove(e, wheel);
        return;
    }
    if (grip_.held())
        return; // durante un arrastre la rueda no se reenvía ni mueve nada
    const auto outcome = grip_.wheel(e, wheel, fader::kWheelNotchDb, fader::kWheelFineDb);
    if (outcome.kind == FaderGrip::WheelKind::PassToParent)
        Component::mouseWheelMove(e, wheel); // sube al padre: la Cadena sigue desplazándose
    else if (outcome.kind == FaderGrip::WheelKind::Step)
        apply(valueDb_ + outcome.stepDb, false); // rueda arriba = más nivel; en el tope no hay orden
}

void LevelSlider::visibilityChanged()
{
    if (!isVisible())
        finishDrag();
}

void LevelSlider::parentHierarchyChanged()
{
    if (getParentComponent() == nullptr)
        finishDrag();
}

void LevelSlider::enablementChanged()
{
    if (!isEnabled())
        finishDrag();
}

bool LevelSlider::keyPressed(const juce::KeyPress& key)
{
    if (blocked_)
        return false;
    if (key == juce::KeyPress::escapeKey && dragging_)
    {
        cancelDrag();
        return true;
    }
    if (!keyboardEnabled_)
        return false;
    const float step = key.getModifiers().isShiftDown() ? 0.1f : 1.0f;
    if (key.getKeyCode() == juce::KeyPress::rightKey)
        apply(valueDb_ + step, true);
    else if (key.getKeyCode() == juce::KeyPress::leftKey)
        apply(valueDb_ - step, true);
    else
        return false;
    return true;
}

void LevelSlider::setKeyboardEnabled(bool enabled)
{
    keyboardEnabled_ = enabled;
}

namespace
{
class SliderValueInterface final : public juce::AccessibilityValueInterface
{
public:
    explicit SliderValueInterface(LevelSlider& slider) : slider_(slider)
    {
    }
    bool isReadOnly() const override
    {
        return slider_.blocked();
    }
    double getCurrentValue() const override
    {
        return static_cast<double>(slider_.valueDb());
    }
    void setValue(double newValue) override
    {
        if (slider_.blocked())
            return;
        const float db = static_cast<float>(newValue);
        slider_.setValueDb(db);
        if (slider_.onChange)
            slider_.onChange(slider_.valueDb());
        if (slider_.onRelease)
            slider_.onRelease(slider_.valueDb());
    }
    juce::String getCurrentValueAsString() const override
    {
        return juce::String::fromUTF8(formatDb(slider_.valueDb()).c_str());
    }
    void setValueAsString(const juce::String& newValue) override
    {
        if (const auto parsed = parseNumberText(newValue.toRawUTF8())) // WS-297: coma o punto
            setValue(*parsed);
    }
    AccessibleValueRange getRange() const override
    {
        return {{static_cast<double>(slider_.minDb()), static_cast<double>(slider_.maxDb())}, 0.1};
    }

private:
    LevelSlider& slider_;
};
} // namespace

std::unique_ptr<juce::AccessibilityHandler> LevelSlider::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(
        *this, juce::AccessibilityRole::slider, juce::AccessibilityActions{},
        juce::AccessibilityHandler::Interfaces{std::make_unique<SliderValueInterface>(*this)});
}

// ---------------------------------------------------------------------------------------------------------------------
// RowView: una fila de envío
// ---------------------------------------------------------------------------------------------------------------------
ChainOutputColumn::RowView::RowView()
{
    for (juce::Component* c :
         std::initializer_list<juce::Component*>{&pre, &mute, &more, &open, &remove, &value, &fader})
        addAndMakeVisible(*c);
    pre.setNoIcon(true);
    mute.setNoIcon(true);
    mute.setText(tr("app.rack.mark.mute"));
    mute.setTone(ButtonTone::Danger);
    open.setIcon(Icon::ChevronRight);
    more.setIcon(Icon::More); // WS-166 (b)
    remove.setIcon(Icon::Remove);
    value.setNoIcon(true);
    help::set(pre, "chain.col-send-tap");
    help::set(mute, "chain.col-send-mute");
    help::set(open, "chain.col-send-open");
    help::set(more, "chain.col-send-more");
    help::set(remove, "chain.col-send-remove");
    help::set(value, "chain.col-send-value");
    help::set(fader, "chain.col-send-fader");
    remove.setVisible(false);
    more.setVisible(false);
}

int ChainOutputColumn::RowView::heightFor(Density density)
{
    const auto m = metricsFor(density);
    // Tres líneas de controles (nombre, valor y quitar / fader a todo el ancho / Post-Pre, M, ⋯ y →) y, bajo el nombre,
    // la línea de la toma (WS-166 b).
    return 3 * m.controlHeight + 8 + m.fontHeight + 6;
}

void ChainOutputColumn::RowView::setStyle(const Theme& theme, ThemeMode mode, Density density, TextScale scale)
{
    theme_ = theme;
    density_ = density;
    for (auto* b : {&pre, &mute, &more, &open, &remove, &value})
        styleButton(*b, mode, density, scale);
    fader.setStyle(mode, density, scale);
    resized();
    repaint();
}

void ChainOutputColumn::RowView::resized()
{
    const auto m = metricsFor(density_);
    const int ctl = m.controlHeight;
    auto r = getLocalBounds().reduced(0, 4);
    // Línea 1: nombre, valor tecleable y quitar. Línea 2: el fader con todo el ancho libre de la fila (el recorrido no
    // se come ni el valor ni la papelera). Línea 3: Post/Pre, M y «→».
    auto line1 = r.removeFromTop(ctl);
    tapArea_ = r.removeFromTop(m.fontHeight + 6); // WS-166 (b): «Toma: …»
    auto line3 = r.removeFromBottom(ctl);
    fader.setBounds(r);
    remove.setBounds(line1.removeFromRight(ctl));
    line1.removeFromRight(m.gap / 2);
    const int valueW = std::max(2 * ctl, value.idealWidth());
    value.setBounds(line1.removeFromRight(valueW));
    line1.removeFromRight(m.gap / 2);
    nameArea_ = line1;
    open.setBounds(line3.removeFromRight(ctl));
    line3.removeFromRight(m.gap / 2);
    more.setBounds(line3.removeFromRight(ctl));
    line3.removeFromRight(m.gap / 2);
    mute.setBounds(line3.removeFromRight(ctl));
    line3.removeFromRight(m.gap / 2);
    pre.setBounds(line3.removeFromRight(std::max(ctl + ctl / 2, pre.idealWidth())));
}

void ChainOutputColumn::RowView::refreshTexts()
{
    const bool exists = row_.exists();
    const bool fromSide = side_ == Side::FromChannel;
    const juce::String name = text(fromSide ? row_.fromName : row_.busName);
    setTextIf(pre, exists && row_.pre ? tr("app.chain.sendRow.pre") : tr("app.chain.sendRow.post"));
    pre.setToggled(exists && row_.pre);
    mute.setToggled(exists && row_.mute);
    remove.setVisible(exists);
    more.setVisible(exists); // la toma es del envío: sin envío no hay nada que elegir
    const float shown = exists ? row_.gainDb : (pending_ ? pendingDb_ : kMinDb);
    fader.setValueDb(shown);
    setTextIf(value, levelText(shown));
    fader.setBlocked(row_.locked);
    fader.setKeyboardEnabled(exists); // las flechas no crean un envío: se crea soltando el fader o tecleando
    // Con SHOW: fader y M de los envíos que existen siguen vivos (mezcla); Post/Pre, quitar y las filas que aún no
    // existen se ven atenuados, y el motivo se dice sin pulsar (descripción accesible) y al tocar.
    const float lockedAlpha = row_.locked ? kDim : 1.0f;
    setAlphaIf(fader, lockedAlpha);
    setAlphaIf(value, lockedAlpha);
    setAlphaIf(mute, exists ? 1.0f : kDim);
    setAlphaIf(pre, exists && !showMode_ ? 1.0f : kDim);
    setAlphaIf(remove, showMode_ ? kDim : 1.0f);
    const juce::String reason = text(row_.lockedReason);
    fader.setDescription(reason);
    value.setDescription(reason);
    pre.setDescription(showMode_ && exists ? text(routingShowReason()) : juce::String());
    remove.setDescription(showMode_ ? text(routingShowReason()) : juce::String());
    mute.setDescription(exists ? juce::String() : text(sendNeedsFaderNotice()));
    // Cada nombre accesible es una frase completa por sentido del envío («de» el canal o «a» el bus).
    const std::string who = name.toStdString();
    const auto named = [&](const char* from, const char* to) { return tr(fromSide ? from : to, {{"name", who}}); };
    fader.setTitle(named("app.chain.sendRow.level.from", "app.chain.sendRow.level.to"));
    value.setAccessibleName(named("app.chain.sendRow.value.from", "app.chain.sendRow.value.to"));
    pre.setAccessibleName(named("app.chain.sendRow.tapName.from", "app.chain.sendRow.tapName.to"));
    mute.setAccessibleName(named("app.chain.sendRow.mute.from", "app.chain.sendRow.mute.to"));
    more.setAccessibleName(tr(fromSide ? "app.chain.sendRow.more.from" : "app.chain.sendRow.more.to",
                              {{"name", who}, {"tap", row_.tapText}}));
    more.setDescription(showMode_ && exists ? text(sendTapShowReason()) : juce::String());
    open.setAccessibleName(tr("app.chain.sendRow.open", {{"name", who}}));
    remove.setAccessibleName(named("app.chain.sendRow.remove.from", "app.chain.sendRow.remove.to"));
    setTitle(named("app.chain.sendRow.title.from", "app.chain.sendRow.title.to"));
    repaint();
}

void ChainOutputColumn::RowView::setSide(Side side)
{
    if (side == side_)
        return;
    side_ = side;
    help::set(open, side == Side::FromChannel ? "chain.recv-send-open" : "chain.col-send-open");
    refreshTexts();
}

void ChainOutputColumn::RowView::update(const SendRow& row, bool showMode, bool force)
{
    if (pending_ && juce::Time::getMillisecondCounter() - pendingSince_ > kPendingMs)
    {
        pending_ = false; // el motor no confirmó el envío: la fila vuelve a lo que dice el estado
        force = true;
    }
    if (!force && row == row_ && showMode == showMode_)
        return;
    row_ = row;
    showMode_ = showMode;
    if (row_.exists() || row_.locked)
        pending_ = false; // el motor ya lo creó (o ya no se puede): deja de valer el nivel soltado
    refreshTexts();
}

void ChainOutputColumn::RowView::setPendingDb(float db)
{
    pending_ = !row_.exists();
    pendingDb_ = clampDb(db);
    pendingSince_ = juce::Time::getMillisecondCounter();
    refreshTexts();
}

void ChainOutputColumn::RowView::refreshView()
{
    refreshTexts();
}

bool ChainOutputColumn::RowView::expirePending()
{
    if (!pending_ || juce::Time::getMillisecondCounter() - pendingSince_ <= kPendingMs)
        return false;
    pending_ = false;
    refreshTexts();
    return true;
}

void ChainOutputColumn::RowView::clearPending()
{
    if (!pending_)
        return;
    pending_ = false;
    refreshTexts();
}

void ChainOutputColumn::RowView::paint(juce::Graphics& g)
{
    const auto tk = tokensFor(theme_.mode());
    g.setColour(juce::Colour(static_cast<juce::uint32>(tk.line)));
    g.fillRect(0, getHeight() - 1, getWidth(), 1);
    const bool dim = !row_.exists();
    g.setColour(theme_.textPrimary().withMultipliedAlpha(dim ? 0.7f : 1.0f));
    g.setFont(theme_.uiFont(density_, row_.exists()));
    g.drawText(text(side_ == Side::FromChannel ? row_.fromName : row_.busName), nameArea_,
               juce::Justification::centredLeft, true);
    // WS-166 (b): de dónde sale el envío (la toma publicada por el motor).
    if (row_.exists() && !row_.tapText.empty())
    {
        g.setColour(theme_.textSecondary());
        g.setFont(theme_.uiFont(density_));
        g.drawText(tr("app.chain.sendRow.tap", {{"tap", row_.tapText}}), tapArea_, juce::Justification::centredLeft,
                   true);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// KeyRowView
// ---------------------------------------------------------------------------------------------------------------------
ChainOutputColumn::KeyRowView::KeyRowView()
{
    addAndMakeVisible(remove);
    remove.setNoIcon(true);
    remove.setText(tr("app.chain.menu.remove"));
    help::set(remove, "chain.col-key-remove");
}

int ChainOutputColumn::KeyRowView::heightFor(Density density)
{
    const auto m = metricsFor(density);
    return m.controlHeight + m.gap + 4;
}

void ChainOutputColumn::KeyRowView::setStyle(const Theme& theme, ThemeMode mode, Density density, TextScale scale)
{
    theme_ = theme;
    density_ = density;
    styleButton(remove, mode, density, scale);
    resized();
    repaint();
}

void ChainOutputColumn::KeyRowView::resized()
{
    const auto m = metricsFor(density_);
    auto r = getLocalBounds().reduced(0, 2);
    remove.setBounds(r.removeFromRight(std::max(remove.idealWidth(), m.controlHeight + m.controlHeight / 2)));
    r.removeFromRight(m.gap / 2);
    textArea_ = r;
}

void ChainOutputColumn::KeyRowView::update(const KeyRow& row, bool showMode)
{
    row_ = row;
    setAlphaIf(remove, showMode ? kDim : 1.0f);
    remove.setDescription(showMode ? text(routingShowReason()) : juce::String());
    remove.setAccessibleName(tr("app.chain.keyRow.remove", {{"text", row.text}}));
    setTitle(text(row.text));
    repaint();
}

void ChainOutputColumn::KeyRowView::paint(juce::Graphics& g)
{
    g.setColour(theme_.textPrimary());
    g.setFont(theme_.uiFont(density_));
    g.drawFittedText(text(row_.text), textArea_, juce::Justification::centredLeft, 2);
}

// ---------------------------------------------------------------------------------------------------------------------
// ChainOutputColumn
// ---------------------------------------------------------------------------------------------------------------------
void ChainOutputColumn::Content::paint(juce::Graphics& g)
{
    if (owner == nullptr || keysCaption.isEmpty())
        return;
    const auto& t = owner->theme();
    g.setColour(t.textSecondary());
    g.setFont(t.uiFont(owner->density(), true));
    g.drawText(tr("app.chain.column.keysCaption"), keysCaption, juce::Justification::centredLeft, true);
}

ChainOutputColumn::ChainOutputColumn()
{
    setTitle(tr("app.chain.column.title"));
    addAndMakeVisible(route_);
    addAndMakeVisible(fader_);
    addAndMakeVisible(faderValue_);
    addChildComponent(gain_);
    addChildComponent(gainValue_);
    addAndMakeVisible(viewport_);
    content_.addAndMakeVisible(addEffectBus_);
    viewport_.setViewedComponent(&content_, false);
    viewport_.setScrollBarsShown(true, false);
    viewport_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover);
    content_.owner = this;

    route_.setAccessibleName(tr("app.chain.column.route"));
    route_.onClick = [this]
    {
        if (onRoute)
            onRoute();
    };
    fader_.setTitle(tr("app.rack.strip.fader"));
    faderValue_.setNoIcon(true);
    faderValue_.setAccessibleName(tr("app.chain.column.faderValue"));
    faderValue_.onClick = [this]
    {
        if (onFaderValue)
            onFaderValue();
    };
    fader_.onChange = [this](float db)
    {
        setTextIf(faderValue_, levelText(db));
        if (onFaderChange)
            onFaderChange(db);
    };
    // WS-214: la ganancia de entrada (el mismo deslizador y el mismo valor tecleable que la fila «Fader»)
    gain_.setRange(kStageMinDb, kStageMaxDb);
    gain_.setTitle(tr("app.chain.column.gain"));
    gainValue_.setNoIcon(true);
    gainValue_.setAccessibleName(tr("app.chain.column.gainValue"));
    gainValue_.onClick = [this]
    {
        if (onGainValue)
            onGainValue();
    };
    gain_.onChange = [this](float db)
    {
        setTextIf(gainValue_, ws(formatStageGainUnit(db)));
        if (onGainChange)
            onGainChange(db);
    };
    help::set(gain_, "chain.col-gain");
    help::set(gainValue_, "chain.col-gain-value");
    addEffectBus_.setNoIcon(true);
    addEffectBus_.setText(ws(effectBusButtonText()));
    addEffectBus_.setAccessibleName(tr("app.chain.column.addEffectBus"));
    addEffectBus_.onClick = [this]
    {
        if (onAddEffectBus)
            onAddEffectBus();
    };
    help::set(addEffectBus_, "chain.add-effect-bus");
    help::set(route_, "chain.col-route");
    help::set(fader_, "chain.col-fader");
    help::set(faderValue_, "chain.col-fader-value");
    help::set(*this, "chain.column");
    setVisible(false);
}

ChainOutputColumn::~ChainOutputColumn()
{
    viewport_.setViewedComponent(nullptr, false);
}

void ChainOutputColumn::applyChildStyle()
{
    const auto mode = theme().mode();
    const auto scale = currentTextScale();
    route_.setStyle(mode, density(), scale);
    fader_.setStyle(mode, density(), scale);
    faderValue_.setStyle(mode, density(), scale);
    gain_.setStyle(mode, density(), scale);
    gainValue_.setStyle(mode, density(), scale);
    addEffectBus_.setStyle(mode, density(), scale);
    for (auto& r : rows_)
        r->setStyle(theme(), mode, density(), scale);
    for (auto& k : keys_)
        k->setStyle(theme(), mode, density(), scale);
}

void ChainOutputColumn::styleChanged()
{
    applyChildStyle();
    resized();
    repaint();
}

ChainOutputColumn::RowView* ChainOutputColumn::rowFor(ChannelId bus)
{
    for (auto& r : rows_)
        if (r->key() == bus)
            return r.get();
    return nullptr;
}

void ChainOutputColumn::markPending(ChannelId bus, float db)
{
    if (auto* row = rowFor(bus))
        row->setPendingDb(db);
}

bool ChainOutputColumn::isPending(ChannelId bus)
{
    const auto* row = rowFor(bus);
    return row != nullptr && row->pending();
}

int ChainOutputColumn::expirePending()
{
    int n = 0;
    for (auto& row : rows_)
        n += row->expirePending() ? 1 : 0;
    return n;
}

void ChainOutputColumn::clearPending(ChannelId bus)
{
    if (auto* row = rowFor(bus))
        row->clearPending();
}

void ChainOutputColumn::focusInputGain()
{
    if (!gain_.isVisible())
        return;
    ++gainFocusRequests_;
    gain_.grabKeyboardFocus();
}

void ChainOutputColumn::scrollToEnd()
{
    const int maxY = std::max(0, content_.getHeight() - viewport_.getMaximumVisibleHeight());
    viewport_.setViewPosition(0, maxY);
}

ChainOutputColumn::KeyRowView* ChainOutputColumn::keyFor(NodeId send)
{
    for (auto& k : keys_)
        if (k->data().send == send)
            return k.get();
    return nullptr;
}

void ChainOutputColumn::bindRow(RowView& row, ChannelId key, SendRowCallbacks& cb)
{
    auto* raw = &row;
    auto* callbacks = &cb;
    row.fader.onChange = [callbacks, key, raw](float db)
    {
        setTextIf(raw->value, levelText(db)); // el valor sigue al dedo
        if (callbacks->onSendLevel)
            callbacks->onSendLevel(key, db, false);
    };
    row.fader.onRelease = [callbacks, key, raw](float db)
    {
        // Una fila con envío ya mandó su nivel mientras se movía el fader: soltar no repite la orden. Una fila sin
        // envío: el envío lo crea quien recibe el aviso (`ChainView::applySendLevel`, que la marca pendiente). Si
        // ya hay una creación en camino no se manda otra: el fader vuelve al nivel pedido y el nuevo se ignora.
        if (raw->data().exists())
            return;
        if (raw->pending())
        {
            raw->refreshView();
            return;
        }
        if (callbacks->onSendLevel)
            callbacks->onSendLevel(key, db, true);
    };
    row.fader.onBlockedTap = [callbacks, key]
    {
        if (callbacks->onSendBlocked)
            callbacks->onSendBlocked(key);
    };
    row.value.onClick = [callbacks, key]
    {
        if (callbacks->onSendValue)
            callbacks->onSendValue(key);
    };
    row.mute.onClick = [callbacks, key]
    {
        if (callbacks->onSendMute)
            callbacks->onSendMute(key);
    };
    row.pre.onClick = [callbacks, key]
    {
        if (callbacks->onSendPre)
            callbacks->onSendPre(key);
    };
    row.open.onClick = [callbacks, key]
    {
        if (callbacks->onSendOpen)
            callbacks->onSendOpen(key);
    };
    row.more.onClick = [callbacks, key]
    {
        if (callbacks->onSendTap)
            callbacks->onSendTap(key);
    };
    row.remove.onClick = [callbacks, key]
    {
        if (callbacks->onSendRemove)
            callbacks->onSendRemove(key);
    };
}

void ChainOutputColumn::rebuild()
{
    ++rebuilds_;
    rows_.clear();
    keys_.clear();
    content_.removeAllChildren();
    content_.addAndMakeVisible(addEffectBus_); // `removeAllChildren` lo quitó
    for (const auto& data : data_.rows)
    {
        auto row = std::make_unique<RowView>();
        bindRow(*row, data.bus, *this);
        content_.addAndMakeVisible(*row);
        rows_.push_back(std::move(row));
    }
    for (const auto& data : data_.keys)
    {
        auto key = std::make_unique<KeyRowView>();
        const NodeId send = data.send;
        key->remove.onClick = [this, send]
        {
            if (onKeyRemove)
                onKeyRemove(send);
        };
        content_.addAndMakeVisible(*key);
        keys_.push_back(std::move(key));
    }
    applyChildStyle();
}

void ChainOutputColumn::setData(const OutputColumnData& data)
{
    bool structural = rows_.size() != data.rows.size() || keys_.size() != data.keys.size();
    for (std::size_t i = 0; !structural && i < rows_.size(); ++i)
        structural = rows_[i]->data().bus != data.rows[i].bus;
    for (std::size_t i = 0; !structural && i < keys_.size(); ++i)
        structural = keys_[i]->data().send != data.keys[i].send;
    const bool validChanged = data_.valid != data.valid || data_.paDetail.isEmpty() != data.paDetail.isEmpty() ||
                              data_.gainKnown != data.gainKnown;
    data_ = data;
    // WS-308 (X5): «Va a: Sal 1-2» y, si no cabe, sólo «Sal 1-2» (el dato), en vez de cortar la frase por palabras.
    if (data.routeValue.isNotEmpty() && data.routeValue != data.route)
        route_.setPortForms({data.route, data.routeValue});
    else
        route_.setPort(data.route);
    route_.setLocked(data.showMode);
    fader_.setValueDb(data.faderDb);
    setTextIf(faderValue_, levelText(fader_.dragging() ? fader_.valueDb() : data.faderDb));
    gain_.setValueDb(data.inputGainDb);
    setTextIf(gainValue_, ws(formatStageGainUnit(gain_.dragging() ? gain_.valueDb() : data.inputGainDb)));
    if (structural)
        rebuild();
    for (std::size_t i = 0; i < rows_.size(); ++i)
        rows_[i]->update(data.rows[i], data.showMode, structural);
    for (std::size_t i = 0; i < keys_.size(); ++i)
        keys_[i]->update(data.keys[i], data.showMode);
    if (structural || validChanged)
        resized();
    else
        layoutContent(); // «+ Bus de efecto» se atenúa con SHOW
    repaint(headerArea_.getUnion(paArea_).getUnion(paDetailArea_));
}

void ChainOutputColumn::paint(juce::Graphics& g)
{
    const auto& t = theme();
    g.fillAll(t.surface());
    g.setColour(t.outline());
    g.fillRect(0, 0, 1, getHeight());
    g.setColour(t.textSecondary());
    g.setFont(t.uiFont(density(), true));
    g.drawText(tr("app.chain.column.caption"), headerArea_, juce::Justification::centredLeft, true);
    g.setFont(t.uiFont(density()));
    g.drawFittedText(data_.pa, paArea_, juce::Justification::centredLeft, 1);
    if (!paDetailArea_.isEmpty()) // WS-166 (a): «Voz 5,5 ms + Batería 1,3 ms = 6,8 ms»
    {
        g.setColour(t.textSecondary());
        g.drawFittedText(data_.paDetail, paDetailArea_, juce::Justification::centredLeft, 1);
    }
    g.setColour(t.textPrimary());
    g.setFont(t.uiFont(density(), true));
    g.drawText(tr("app.rack.fader"), faderLabelArea_, juce::Justification::centredLeft, true);
    if (!gainCaptionArea_.isEmpty())
    {
        g.setColour(t.textPrimary());
        g.setFont(t.uiFont(density(), true));
        g.drawText(tr("app.chain.column.gainLabel"), gainCaptionArea_, juce::Justification::centredLeft, true);
    }
    if (!sendsCaption_.isEmpty())
    {
        g.setColour(t.textSecondary());
        g.setFont(t.uiFont(density(), true));
        g.drawText(tr("app.chain.column.busSends"), sendsCaption_, juce::Justification::centredLeft, true);
    }
}

void ChainOutputColumn::resized()
{
    const auto m = metricsFor(density());
    const int ctl = m.controlHeight;
    const int pad = m.gap + 2;
    auto r = getLocalBounds().reduced(pad, pad);
    headerArea_ = r.removeFromTop(m.fontHeight + 4);
    r.removeFromTop(m.gap / 2);
    route_.setBounds(r.removeFromTop(ctl));
    paArea_ = r.removeFromTop(m.fontHeight + 8);
    paDetailArea_ = data_.paDetail.isEmpty() ? juce::Rectangle<int>() : r.removeFromTop(m.fontHeight + 8);
    r.removeFromTop(m.gap / 2);
    // WS-214: la fila «Ganancia de entrada» (rótulo encima, deslizador y valor como la fila «Fader») va encima de la
    // del fader
    gainCaptionArea_ = {};
    const bool gainRow = data_.gainKnown;
    gain_.setVisible(gainRow);
    gainValue_.setVisible(gainRow);
    if (gainRow)
    {
        gainCaptionArea_ = r.removeFromTop(m.fontHeight + 4);
        auto gainRowArea = r.removeFromTop(ctl);
        const int gainValueW = std::max(2 * ctl, gainValue_.idealWidth());
        gainValue_.setBounds(gainRowArea.removeFromRight(gainValueW));
        gainRowArea.removeFromRight(m.gap / 2);
        gain_.setBounds(gainRowArea);
        r.removeFromTop(m.gap / 2);
    }
    auto faderRow = r.removeFromTop(ctl);
    faderLabelArea_ = faderRow.removeFromLeft(std::max(48, 3 * m.fontHeight));
    const int valueW = std::max(2 * ctl, faderValue_.idealWidth());
    faderValue_.setBounds(faderRow.removeFromRight(valueW));
    faderRow.removeFromRight(m.gap / 2);
    fader_.setBounds(faderRow);
    r.removeFromTop(m.gap);
    sendsCaption_ = r.removeFromTop(m.fontHeight + 6); // WS-163 (c): siempre hay «+ Bus de efecto» en la lista
    viewport_.setBounds(r);
    viewport_.setScrollBarThickness(density() == Density::Touch ? 20 : 14);
    layoutContent();
}

void ChainOutputColumn::layoutContent()
{
    // 8 px de respiro entre los controles y la barra de desplazamiento de la lista.
    const int width = std::max(1, viewport_.getMaximumVisibleWidth() - 8);
    const auto m = metricsFor(density());
    const int ctl = m.controlHeight;
    int y = 0;
    const int rowH = RowView::heightFor(density());
    for (auto& row : rows_)
    {
        row->setBounds(0, y, width, rowH);
        y += rowH;
    }
    y += m.gap / 2;
    addEffectBus_.setBounds(0, y, width, ctl);
    addEffectBus_.setAlpha(data_.showMode ? kDim : 1.0f);
    addEffectBus_.setDescription(data_.showMode ? text(effectBusShowReason()) : juce::String());
    y += ctl;
    content_.keysCaption = {};
    if (!keys_.empty())
    {
        y += m.gap;
        content_.keysCaption = {0, y, width, m.fontHeight + 6};
        y += m.fontHeight + 6;
        const int keyH = KeyRowView::heightFor(density());
        for (auto& key : keys_)
        {
            key->setBounds(0, y, width, keyH);
            y += keyH;
        }
    }
    content_.setSize(width + 8, std::max(y, 1));
    content_.repaint();
}

// ---------------------------------------------------------------------------------------------------------------------
// ChainReceivesPanel (WS-163 c)
// ---------------------------------------------------------------------------------------------------------------------
ChainReceivesPanel::ChainReceivesPanel()
{
    setTitle(tr("app.chain.receives.name"));
    setWantsKeyboardFocus(true);
    addAndMakeVisible(viewport_);
    viewport_.setViewedComponent(&content_, false);
    viewport_.setScrollBarsShown(true, false);
    viewport_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover);
    addAndMakeVisible(close_);
    help::set(close_, "chain.receives-close");
    help::set(*this, "chain.receives");
    close_.onClick = [this] { close(); };
    setVisible(false);
}

ChainReceivesPanel::~ChainReceivesPanel()
{
    viewport_.setViewedComponent(nullptr, false);
}

void ChainReceivesPanel::applyChildStyle()
{
    close_.setStyle(theme(), density());
    const auto mode = theme().mode();
    const auto scale = currentTextScale();
    for (auto& r : rows_)
        r->setStyle(theme(), mode, density(), scale);
}

void ChainReceivesPanel::styleChanged()
{
    applyChildStyle();
    resized();
    repaint();
}

ChainOutputColumn::RowView* ChainReceivesPanel::rowFor(ChannelId from)
{
    for (auto& r : rows_)
        if (r->key() == from)
            return r.get();
    return nullptr;
}

void ChainReceivesPanel::markPending(ChannelId from, float db)
{
    if (auto* row = rowFor(from))
        row->setPendingDb(db);
}

bool ChainReceivesPanel::isPending(ChannelId from)
{
    const auto* row = rowFor(from);
    return row != nullptr && row->pending();
}

void ChainReceivesPanel::clearPending(ChannelId from)
{
    if (auto* row = rowFor(from))
        row->clearPending();
}

int ChainReceivesPanel::expirePending()
{
    int n = 0;
    for (auto& row : rows_)
        n += row->expirePending() ? 1 : 0;
    return n;
}

void ChainReceivesPanel::rebuild()
{
    ++rebuilds_;
    rows_.clear();
    content_.removeAllChildren();
    for (const auto& data : data_.rows)
    {
        auto row = std::make_unique<ChainOutputColumn::RowView>();
        row->setSide(ChainOutputColumn::RowView::Side::FromChannel);
        ChainOutputColumn::bindRow(*row, data.from, *this);
        content_.addAndMakeVisible(*row);
        rows_.push_back(std::move(row));
    }
    applyChildStyle();
}

void ChainReceivesPanel::setData(const ReceivesData& data)
{
    bool structural = rows_.size() != data.rows.size();
    for (std::size_t i = 0; !structural && i < rows_.size(); ++i)
        structural = rows_[i]->data().from != data.rows[i].from;
    const bool membersChanged = data_.members != data.members;
    const bool titleChanged = data_.title != data.title || data_.busName != data.busName;
    data_ = data;
    if (structural)
        rebuild();
    for (std::size_t i = 0; i < rows_.size(); ++i)
        rows_[i]->update(data.rows[i], data.showMode, structural);
    if (structural || membersChanged)
        resized();
    else if (titleChanged)
        repaint(titleArea_);
}

void ChainReceivesPanel::open(const ReceivesData& data)
{
    setData(data);
    setVisible(true);
    resized();
    toFront(false);
    grabKeyboardFocus();
}

void ChainReceivesPanel::close()
{
    if (!isVisible())
        return;
    setVisible(false);
    if (onClose)
        onClose();
}

void ChainReceivesPanel::resized()
{
    const auto m = metricsFor(density());
    const int ctl = m.controlHeight;
    const int pad = m.margin / 2 + 2;
    const int rowH = ChainOutputColumn::RowView::heightFor(density());
    const int boxW = std::min(getWidth() - 2 * m.margin, chainSideWidth(density()) + 2 * pad + 20);
    const int chrome = ctl + 3 * m.gap + ctl + 2 * pad; // título + huecos + Cerrar + márgenes
    const int rowsH = std::max(1, static_cast<int>(rows_.size())) * rowH;
    // WS-166 (a): en un grupo, «Salen por aquí: …» entre el título y las filas (hasta tres líneas de texto).
    const int membersH = data_.members.isEmpty() ? 0 : 3 * m.fontHeight + m.gap;
    const int maxH = std::max(getHeight() - 2 * m.margin, 3 * ctl);
    const int boxH = std::min(rowsH + membersH + chrome, maxH);
    const int x = std::max(m.margin, (getWidth() - boxW) / 2);
    const int y = std::max(m.margin, std::min(getHeight() / 6, getHeight() - boxH - m.margin));
    box_ = {x, y, boxW, boxH};
    auto area = box_.reduced(pad);
    titleArea_ = area.removeFromTop(ctl);
    area.removeFromTop(m.gap);
    membersArea_ = membersH > 0 ? area.removeFromTop(3 * m.fontHeight) : juce::Rectangle<int>();
    if (membersH > 0)
        area.removeFromTop(m.gap);
    close_.setBounds(area.removeFromBottom(ctl));
    area.removeFromBottom(m.gap);
    viewport_.setBounds(area);
    viewport_.setScrollBarThickness(density() == Density::Touch ? 20 : 14);
    layoutContent();
}

void ChainReceivesPanel::layoutContent()
{
    const int width = std::max(1, viewport_.getMaximumVisibleWidth() - 8); // respiro ante la barra de desplazamiento
    const int rowH = ChainOutputColumn::RowView::heightFor(density());
    int y = 0;
    for (auto& row : rows_)
    {
        row->setBounds(0, y, width, rowH);
        y += rowH;
    }
    content_.setSize(width + 8, std::max(y, 1));
}

void ChainReceivesPanel::paint(juce::Graphics& g)
{
    const auto& t = theme();
    g.fillAll(t.background().withAlpha(0.62f));
    const float radius = themedRadius(theme(), density());
    g.setColour(t.surface());
    g.fillRoundedRectangle(box_.toFloat(), radius);
    g.setColour(t.selection());
    g.drawRoundedRectangle(box_.toFloat(), radius, 2.0f);
    g.setColour(t.textPrimary());
    g.setFont(t.uiFont(density(), true));
    g.drawFittedText(
        tr("app.chain.receives.heading", {{"title", data_.title.toStdString()}, {"bus", data_.busName.toStdString()}}),
        titleArea_, juce::Justification::centredLeft, 1);
    if (!membersArea_.isEmpty())
    {
        g.setColour(t.textSecondary());
        g.setFont(t.uiFont(density()));
        g.drawFittedText(data_.members, membersArea_, juce::Justification::topLeft, 3);
    }
    if (rows_.empty())
    {
        g.setColour(t.textSecondary());
        g.setFont(t.uiFont(density()));
        g.drawFittedText(
            tr(data_.members.isEmpty() ? "app.chain.receives.nobodyCan" : "app.chain.receives.nobodySends"),
            viewport_.getBounds(), juce::Justification::centred, 2);
    }
}

void ChainReceivesPanel::mouseUp(const juce::MouseEvent& e)
{
    if (!box_.contains(e.getPosition()))
        close();
}

bool ChainReceivesPanel::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        close();
        return true;
    }
    return false;
}
} // namespace backlinedsp::ui
