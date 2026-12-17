#include "backlinedsp/ui/PanelSideColumns.h"

#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/PluginCard.h"
#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/rack/CardLogic.h"
#include "backlinedsp/ui/rack/ModuleLogic.h"
#include "backlinedsp/ui/rack/ThumbnailLogic.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace backlinedsp::ui
{
namespace
{
constexpr float kBusDimAlpha = 0.4f;

std::int64_t nowMs()
{
    return static_cast<std::int64_t>(juce::Time::getMillisecondCounter());
}

juce::Rectangle<int> toJuce(const PanelRect& r)
{
    return {r.x, r.y, r.w, r.h};
}
} // namespace

PanelChannelColumn::PanelChannelColumn()
{
    for (auto* c : std::initializer_list<juce::Component*>{&inMeter_, &outMeter_, &fader_, &mute_, &fold_})
        addAndMakeVisible(*c);
    fold_.setIcon(Icon::ChevronRight);
    fold_.setAccessibleName(tr("app.plugin.side.channel.fold"));
    help::set(fold_, "panel.channel-fold");
    fold_.onClick = [this]
    {
        if (onToggleFold)
            onToggleFold();
    };
    setTitle(tr("app.plugin.side.channel.title"));
    inMeter_.setTitle(tr("app.plugin.side.channel.inMeter"));
    outMeter_.setTitle(tr("app.plugin.side.channel.outMeter"));
    fader_.setTitle(tr("app.plugin.side.channel.fader"));
    mute_.setTitle(tr("app.plugin.side.channel.mute"));
    help::set(*this, "panel.channel-column");
    help::set(inMeter_, "panel.channel-meters");
    help::set(outMeter_, "panel.channel-meters");
    help::set(fader_, "panel.channel-fader");
    help::set(mute_, "panel.channel-mute");

    fader_.onValueChanged = [this](float db)
    {
        if (onTrim && channel_.isValid())
            onTrim(channel_, db);
    };
    mute_.onToggle = [this](bool on)
    {
        if (onMute && channel_.isValid())
            onMute(channel_, on);
    };
    clearChannel();
}

void PanelChannelColumn::setChannel(const ChannelView& view)
{
    const bool changed = !(view.id == channel_);
    channel_ = view.id;
    bus_ = view.bus;
    if (changed)
    {
        inHold_.reset();
        outHold_.reset();
        inMeter_.setLevels({});
        outMeter_.setLevels({});
        inMeter_.setHoldDb(kMinDb);
        outMeter_.setHoldDb(kMinDb);
        inMeter_.setClip(false);
        outMeter_.setClip(false);
    }
    fader_.setValueDb(view.gainDb, false);
    mute_.setActive(view.mute);
    const auto name = juce::String::fromUTF8(view.name.c_str());
    const auto channelName = name.toStdString();
    fader_.setTitle(tr("app.plugin.side.channel.fader.named", {{"name", channelName}}));
    mute_.setTitle(tr("app.plugin.side.channel.mute.named", {{"name", channelName}}));
    inMeter_.setTitle(bus_ ? tr("app.plugin.side.channel.inMeter.bus")
                           : tr("app.plugin.side.channel.inMeter.named", {{"name", channelName}}));
    outMeter_.setTitle(tr("app.plugin.side.channel.outMeter.named", {{"name", channelName}}));
    for (auto* c : std::initializer_list<juce::Component*>{&mute_, &fader_})
        c->setEnabled(view.active);
    if (changed)
        busInLive_ = false;
    inMeter_.setAlpha(bus_ && !busInLive_ ? kBusDimAlpha : 1.0f);
    // WS-214: con las claves publicadas el medidor de entrada vive en la franja de entrada, no aquí
    setInputMeterShown(!view.stageGainsKnown);
    repaint();
}

void PanelChannelColumn::clearChannel()
{
    channel_ = ChannelId{};
    bus_ = false;
    busInLive_ = false;
    inMeter_.setAlpha(kBusDimAlpha);
    for (auto* c : std::initializer_list<juce::Component*>{&mute_, &fader_})
        c->setEnabled(false);
    repaint();
}

void PanelChannelColumn::setMeters(const ChannelMeters& meters)
{
    if (!channel_.isValid())
        return;
    ++feeds_;
    const auto now = nowMs();
    // WS-211 (c): con `channelIn` el medidor de entrada mide tras la ganancia (también el de un bus, que antes no
    // tenía)
    if (busInLive_ != (bus_ && meters.inAfterGain))
    {
        busInLive_ = bus_ && meters.inAfterGain;
        inMeter_.setAlpha(bus_ && !busInLive_ ? kBusDimAlpha : 1.0f);
        repaint();
    }
    if (!bus_ || busInLive_)
    {
        inMeter_.setLevels(meters.in);
        if (inHold_.update(meters.in.peakDb, now))
        {
            inMeter_.setHoldDb(inHold_.holdDb());
            inMeter_.setClip(inHold_.clip());
        }
    }
    outMeter_.setLevels(meters.out);
    if (outHold_.update(meters.out.peakDb, now))
    {
        outMeter_.setHoldDb(outHold_.holdDb());
        outMeter_.setClip(outHold_.clip());
    }
}

void PanelChannelColumn::setInputMeterShown(bool shown)
{
    if (inputMeter_ == shown)
        return;
    inputMeter_ = shown;
    resized();
    repaint();
}

void PanelChannelColumn::setGrowthPx(int extra)
{
    extra = std::max(0, extra);
    if (growth_ == extra)
        return;
    growth_ = extra;
    resized();
    repaint();
}

void PanelChannelColumn::setCollapsed(bool collapsed)
{
    if (collapsed_ == collapsed)
        return;
    collapsed_ = collapsed;
    fold_.setIcon(collapsed_ ? Icon::ChevronLeft : Icon::ChevronRight);
    fold_.setAccessibleName(collapsed_ ? tr("app.plugin.side.channel.unfold") : tr("app.plugin.side.channel.fold"));
    resized();
    repaint();
}

void PanelChannelColumn::setAutoFolded(bool autoFolded)
{
    if (autoFolded_ == autoFolded)
        return;
    autoFolded_ = autoFolded;
    help::set(fold_, autoFolded_ ? "panel.channel-fold-auto" : "panel.channel-fold");
    repaint();
}

void PanelChannelColumn::resized()
{
    const auto& m = metrics();
    if (collapsed_)
    {
        plan_ = planPanelChannelRail(getWidth(), getHeight(), m.ctl, m.gap, m.meterWidth);
        inMeter_.setVisible(false);
        fader_.setVisible(false);
        outMeter_.setVisible(!plan_.meterOut.empty());
        outMeter_.setBounds(toJuce(plan_.meterOut));
    }
    else
    {
        // WS-214: con la franja de entrada, el rótulo «SALIDA» bajo el botón de plegar (la franja lleva «ENTRADA»
        // arriba)
        plan_ = planPanelChannelColumn(getWidth(), getHeight(), m.ctl, m.gap, m.meterWidth, m.faderMin, m.valueLine,
                                       true, inputMeter_, inputMeter_ ? 0 : captionLabelHeight(), growth_);
        inMeter_.setVisible(inputMeter_);
        fader_.setVisible(true);
        inMeter_.setBounds(toJuce(plan_.meterIn));
        fader_.setBounds(toJuce(plan_.fader));
        outMeter_.setVisible(true);
        outMeter_.setBounds(toJuce(plan_.meterOut));
    }
    fold_.setBounds(toJuce(plan_.fold));
    mute_.setBounds(toJuce(plan_.mute));
}

void PanelChannelColumn::styleChanged()
{
    resized();
    repaint();
}

void PanelChannelColumn::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto area = getLocalBounds().toFloat();
    const float radius = static_cast<float>(metrics().radiusCard);
    g.setColour(colour(t.surface));
    g.fillRoundedRectangle(area, radius);
    g.setColour(colour(t.line));
    g.drawRoundedRectangle(area.reduced(0.5f), radius, 1.0f);
    if (!collapsed_ && !plan_.label.empty())
    {
        g.setColour(colour(t.fg2));
        g.setFont(consoleFont(ConsoleRole::Caption));
        g.drawFittedText(tr("app.plugin.side.channel.caption"), toJuce(plan_.label), juce::Justification::centred, 1,
                         0.6f);
    }
}

// Un bus no tiene entrada física: su medidor de entrada va atenuado y con «—» encima (la forma no depende sólo del
// color: el guion lo dice aunque el atenuado pase desapercibido).
void PanelChannelColumn::paintOverChildren(juce::Graphics& g)
{
    const auto& t = tokens();
    if (collapsed_ && autoFolded_)
    {
        // punto `accent`: plegada sola (no a mano)
        const float d = 8.0f;
        const auto b = fold_.getBounds().toFloat();
        g.setColour(colour(t.accent));
        g.fillEllipse(b.getRight() - d - 4.0f, b.getY() + 4.0f, d, d);
    }
    if (collapsed_ || !inputMeter_ || !bus_ || busInLive_ || !channel_.isValid() || inMeter_.getBounds().isEmpty())
        return;
    const auto b = inMeter_.getBounds();
    const int w = std::max(b.getWidth(), 16);
    const auto box = juce::Rectangle<int>(0, 0, w, lineOf(TypeRole::BodyStrong)).withCentre(b.getCentre());
    // a pleno color y sin fondo: el pozo atenuado queda entero y el guion se lee encima
    g.setColour(colour(t.fg));
    g.setFont(font(TypeRole::BodyStrong));
    g.drawText(ws("—"), box, juce::Justification::centred, false);
}

// ---------------------------------------------------------------------------------------------------------------------
// PanelInputStrip (WS-214)
// ---------------------------------------------------------------------------------------------------------------------
void StripCaptionButton::setCaption(const juce::String& caption)
{
    caption_ = caption;
    repaint();
}

void StripCaptionButton::setFontScale(float scale)
{
    scale = std::max(1.0f, scale);
    if (scale == fontScale_)
        return;
    fontScale_ = scale;
    repaint();
}

void StripCaptionButton::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto bounds = getLocalBounds().toFloat();
    const float radius = static_cast<float>(metrics().radiusCard);
    g.setColour(colour(isMouseButtonDown() ? t.surface3 : t.surface2));
    g.fillRoundedRectangle(bounds, radius);
    const float w = static_cast<float>(std::max(1, finish().controlBorderPx));
    g.setColour(colour(controlBorder()));
    g.drawRoundedRectangle(bounds.reduced(w * 0.5f), radius, w);
    g.setColour(colour(isEnabled() ? t.fg2 : t.fg3));
    auto f = consoleFont(ConsoleRole::Caption);
    g.setFont(fontScale_ > 1.0f ? f.withHeight(f.getHeight() * fontScale_) : f);
    g.drawFittedText(caption_, getLocalBounds().reduced(2, 2), juce::Justification::centred, 1, 0.6f);
    if (hasKeyboardFocus(false))
        paintFocusRing(g, bounds.reduced(1.0f), radius);
}

PanelInputStrip::PanelInputStrip()
{
    for (auto* c : std::initializer_list<juce::Component*>{&meter_, &fader_, &caption_})
        addAndMakeVisible(*c);
    addChildComponent(listen_);
    addChildComponent(field_);
    listen_.setText(tr("app.plugin.side.input.listen"));
    listen_.setIcon(Icon::Headphones); // WS-219 (c, 5B): el mismo recurso que «Escuchar sin plugin» (barra superior)
    listen_.setPaintHeld(false);
    listen_.setLatching(true);   // WS-229 (c): un toque fija, otro apaga; mantener es momentáneo
    listen_.setAccentTone(true); // WS-219 (c): el mismo tono que el aviso de la tira del Rack
    listen_.setTitle(tr("app.plugin.side.input.listen"));
    help::set(listen_, "panel.input-listen");
    listen_.onPress = [this]
    {
        if (onListen && channel_.isValid())
            onListen(channel_, true);
    };
    listen_.onRelease = [this]
    {
        if (onListen && channel_.isValid())
            onListen(channel_, false);
    };
    fader_.setRange(kStageMinDb, kStageMaxDb);
    fader_.setValueDb(0.0f, false);
    caption_.setCaption(ws(formatStageGainUnit(0.0f)));
    fader_.setValueShown(false); // la cifra va en su botón (arriba), que también la teclea
    setTitle(tr("app.plugin.side.input.title"));
    meter_.setTitle(tr("app.plugin.side.input.meter"));
    fader_.setTitle(tr("app.plugin.side.input.fader"));
    help::set(*this, "panel.input-strip");
    help::set(caption_, "panel.input-strip-value");
    help::set(fader_, "panel.input-strip-fader");
    help::set(meter_, "panel.input-strip-meter");

    field_.setMultiLine(false);
    field_.setReturnKeyStartsNewLine(false);
    field_.setScrollbarsShown(false);
    field_.setSelectAllWhenFocused(true);
    field_.setTitle(tr("app.plugin.side.input.field"));
    field_.onReturnKey = [this] { commitText(); };
    field_.onEscapeKey = [this] { cancelEdit(); };
    field_.onFocusLost = [this]
    {
        // Perder el foco con un texto que vale lo manda; con uno que no vale se descarta (no queda una cifra falsa)
        if (!field_.isVisible())
            return;
        if (!commitText())
            cancelEdit();
    };
    field_.onTextChange = [this]
    {
        if (entryError_)
        {
            entryError_ = false;
            repaint();
        }
    };

    caption_.onClick = [this] { beginEdit(); };
    // La primera pulsación y los arrastres mandan al instante, como cualquier fader. La segunda pulsación de un doble
    // toque manda sólo 0 dB y se traga el resto de su gesto (`BigFader::onSecondPress`).
    fader_.onValueChanged = [this](float db)
    {
        syncValueText();
        emit(db, false);
    };
    fader_.onGesture = [this](bool begin)
    {
        if (!begin)
            emit(fader_.valueDb(), true);
    };
    fader_.onSecondPress = [this]
    {
        cancelEdit();
        fader_.setValueDb(0.0f, false);
        syncValueText();
        emit(0.0f, true);
    };
    clearChannel();
}

void PanelInputStrip::applyListen(const ChannelView& view)
{
    const bool known = view.listenInputKnown;
    const bool lit = known && view.listenInput;
    // WS-219 (c): pulsado por este cliente, relleno de acento; mantenido por otro, sólo contorno e icono de acento
    listen_.setActive(lit && listen_.held());
    listen_.setOutlined(lit && !listen_.held());
    listen_.setEnabled(view.active);
    const auto name = juce::String::fromUTF8(view.name.c_str());
    if (lit && !listen_.held())
        listen_.setTitle(tr("app.plugin.side.input.listen.other"));
    else
        listen_.setTitle(tr("app.plugin.side.input.listen.named", {{"name", name.toStdString()}}));
    if (known != listenKnown_)
    {
        listenKnown_ = known;
        if (!known)
            listen_.release();
        listen_.setVisible(known && channel_.isValid());
        resized();
    }
}

void PanelInputStrip::setChannel(const ChannelView& view)
{
    const bool changed = !(view.id == channel_);
    if (changed)
        listen_.release(); // otro canal: se suelta la del anterior (con el canal anterior todavía en `channel_`)
    channel_ = view.id;
    if (changed)
    {
        hold_.reset();
        meter_.setLevels({});
        meter_.setHoldDb(kMinDb);
        meter_.setClip(false);
        cancelEdit();
        haveSent_ = false;
    }
    const float v = snapStageDb(view.inputGainDb);
    // Mientras se teclea manda el gesto; si no, el valor publicado (también si el motor rechazó la orden)
    if (!editing())
    {
        fader_.setValueDb(v, false);
        lastSent_ = v;
        haveSent_ = true;
        syncValueText();
    }
    const auto name = juce::String::fromUTF8(view.name.c_str());
    fader_.setTitle(
        tr("app.plugin.side.input.fader.named", {{"name", name.toStdString()}, {"value", formatStageGainUnit(v)}}));
    caption_.setAccessibleName(
        tr("app.plugin.side.input.caption.named", {{"value", formatStageGainUnit(v)}, {"name", name.toStdString()}}));
    meter_.setTitle(tr("app.plugin.side.input.meter.named", {{"name", name.toStdString()}}));
    for (auto* c : std::initializer_list<juce::Component*>{&fader_, &caption_})
        c->setEnabled(view.active);
    applyListen(view);
    listen_.setVisible(listenKnown_);
    repaint();
}

void PanelInputStrip::clearChannel()
{
    listen_.release();
    channel_ = ChannelId{};
    listenKnown_ = false;
    listen_.setVisible(false);
    cancelEdit();
    for (auto* c : std::initializer_list<juce::Component*>{&fader_, &caption_})
        c->setEnabled(false);
    repaint();
}

void PanelInputStrip::setMeters(const ChannelMeters& meters)
{
    if (!channel_.isValid())
        return;
    ++feeds_;
    // «Sin dato» (`inAfterGain` falso): el medidor queda en silencio; nunca un nivel inventado
    if (!meters.inAfterGain)
    {
        meter_.setLevels({});
        return;
    }
    meter_.setLevels(meters.in);
    if (hold_.update(meters.in.peakDb, nowMs()))
    {
        meter_.setHoldDb(hold_.holdDb());
        meter_.setClip(hold_.clip());
    }
}

void PanelInputStrip::emit(float db, bool final)
{
    const float v = snapStageDb(db);
    if (!channel_.isValid() || (haveSent_ && v == lastSent_))
        return; // una orden por cada décima distinta: soltar tras arrastrar no repite la última
    lastSent_ = v;
    haveSent_ = true;
    if (onGain)
        onGain(v, final);
}

void PanelInputStrip::beginEdit()
{
    if (!channel_.isValid() || !caption_.isEnabled() || field_.isVisible())
        return;
    entryError_ = false;
    field_.setText(ws(formatStageGain(fader_.valueDb())), false);
    field_.setBounds(toJuce(plan_.value));
    field_.setVisible(true);
    field_.toFront(false);
    field_.grabKeyboardFocus();
    field_.selectAll();
    repaint();
}

bool PanelInputStrip::commitText()
{
    const auto value = parseStageGainText(field_.getText().toStdString());
    if (!value)
    {
        entryError_ = true; // se queda abierto con el borde de aviso; Esc lo cierra
        field_.setTitle(ws(stageGainEntryHelp()));
        repaint();
        return false;
    }
    entryError_ = false;
    field_.setVisible(false);
    fader_.setValueDb(*value, false);
    syncValueText();
    emit(*value, true);
    repaint();
    return true;
}

void PanelInputStrip::cancelEdit()
{
    if (!field_.isVisible() && !entryError_)
        return;
    entryError_ = false;
    field_.setVisible(false);
    field_.setTitle(tr("app.plugin.side.input.field"));
    repaint();
}

void PanelInputStrip::syncValueText()
{
    caption_.setCaption(ws(formatStageGainUnit(fader_.valueDb())));
}

void PanelInputStrip::resized()
{
    const auto& m = metrics();
    plan_ = planPanelInputStrip(getWidth(), getHeight(), m.ctl, m.gap, m.meterWidth, m.faderMin, m.valueLine,
                                captionLabelHeight(), growth_);
    caption_.setBounds(toJuce(plan_.value));
    meter_.setBounds(toJuce(plan_.meter));
    fader_.setBounds(toJuce(plan_.fader));
    listen_.setBounds(toJuce(plan_.listen));
    listen_.setShowText(plan_.listen.w >= listen_.idealWidth()); // sin sitio para el rótulo sólo el glifo
    field_.setBounds(toJuce(plan_.value));
}

void PanelInputStrip::setGrowthPx(int extra)
{
    extra = std::max(0, extra);
    if (growth_ == extra)
        return;
    growth_ = extra;
    caption_.setFontScale(1.0f + 0.005f * static_cast<float>(extra)); // 1,3 con el tamaño grande
    resized();
    repaint();
}

void PanelInputStrip::styleField()
{
    const auto& t = tokens();
    const auto f = consoleFont(ConsoleRole::DbReadout);
    field_.setFont(f);
    field_.setColour(juce::TextEditor::backgroundColourId, colour(t.bg));
    field_.setColour(juce::TextEditor::textColourId, colour(t.fg));
    field_.setColour(juce::TextEditor::highlightColourId, colour(t.accentTint));
    field_.setColour(juce::TextEditor::highlightedTextColourId, colour(t.fg));
    field_.setColour(juce::TextEditor::outlineColourId, colour(t.lineStrong));
    field_.setColour(juce::TextEditor::focusedOutlineColourId, colour(t.accent));
    field_.setColour(juce::CaretComponent::caretColourId, colour(t.fg));
    field_.setJustification(juce::Justification::centred);
    field_.setIndents(2, std::max(0, (metrics().ctl - static_cast<int>(f.getHeight())) / 2));
    field_.applyFontToAllText(f);
}

void PanelInputStrip::styleChanged()
{
    styleField();
    resized();
    repaint();
}

void PanelInputStrip::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto area = getLocalBounds().toFloat();
    const float radius = static_cast<float>(metrics().radiusCard);
    g.setColour(colour(t.surface));
    g.fillRoundedRectangle(area, radius);
    g.setColour(colour(t.line));
    g.drawRoundedRectangle(area.reduced(0.5f), radius, 1.0f);
    g.setColour(colour(t.fg2));
    g.setFont(consoleFont(ConsoleRole::Caption));
    g.drawFittedText(tr("app.plugin.side.input.caption"), toJuce(plan_.label), juce::Justification::centred, 1, 0.6f);
}

void PanelInputStrip::paintOverChildren(juce::Graphics& g)
{
    // El tecleo con un texto que no vale: borde de aviso y marcador de texto (no sólo color)
    if (!entryError_ || !field_.isVisible())
        return;
    const auto& t = tokens();
    const auto b = field_.getBounds().toFloat();
    g.setColour(colour(t.dangerText));
    g.drawRoundedRectangle(b.reduced(1.0f), 3.0f, 2.0f);
    g.setFont(consoleFont(ConsoleRole::Caption));
    g.drawText(ws("▲"), juce::Rectangle<float>(b.getX() + 2.0f, b.getY(), 14.0f, b.getHeight()),
               juce::Justification::centred, false);
}

// ---------------------------------------------------------------------------------------------------------------------
// FaderResizeEdge (WS-219 a)
// ---------------------------------------------------------------------------------------------------------------------
FaderResizeEdge::FaderResizeEdge(Side side) : side_(side)
{
    setWantsKeyboardFocus(true);
    setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
    setTitle(tr("app.plugin.side.faderEdge"));
    help::set(*this, "panel.fader-edge");
}

void FaderResizeEdge::setRange(int minExtra, int maxExtra)
{
    minExtra_ = minExtra;
    maxExtra_ = std::max(minExtra, maxExtra);
}

void FaderResizeEdge::setBorderX(int x)
{
    if (borderX_ == x)
        return;
    borderX_ = x;
    repaint();
}

int FaderResizeEdge::extraFor(const juce::MouseEvent& e) const
{
    const int dx = e.getScreenX() - downScreenX_;
    const int signedDx = side_ == Side::GrowsRight ? dx : -dx;
    return std::clamp(startExtra_ + signedDx, minExtra_, maxExtra_);
}

void FaderResizeEdge::cancelDrag()
{
    if (!dragging_)
        return;
    dragging_ = false;
    repaint();
    if (onCancel)
        onCancel();
}

void FaderResizeEdge::mouseMove(const juce::MouseEvent& e)
{
    if (dragging_ && !e.mods.isAnyMouseButtonDown())
        cancelDrag(); // el mouseUp se perdió: un movimiento sin botón no es parte de un arrastre
}

void FaderResizeEdge::visibilityChanged()
{
    if (!isVisible())
    {
        hover_ = false;
        cancelDrag();
    }
}

void FaderResizeEdge::parentHierarchyChanged()
{
    if (getParentComponent() == nullptr)
        cancelDrag();
}

void FaderResizeEdge::focusGained(FocusChangeType cause)
{
    // El acento por foco es sólo del teclado (Tab): el clic también toma el foco (para ←/→ e Inicio) pero no deja el
    // borde encendido al soltar o al salir el ratón
    keyboardFocus_ = cause == FocusChangeType::focusChangedByTabKey;
    repaint();
}

void FaderResizeEdge::focusLost(FocusChangeType)
{
    keyboardFocus_ = false;
    cancelDrag();
    repaint();
}

void FaderResizeEdge::mouseDown(const juce::MouseEvent& e)
{
    cancelDrag(); // un arrastre aún marcado (mouseUp perdido) se descarta antes de empezar otro
    dragging_ = false;
    downScreenX_ = e.getScreenX();
    startExtra_ = currentExtra ? currentExtra() : minExtra_;
    lastExtra_ = startExtra_;
    grabKeyboardFocus();
}

void FaderResizeEdge::mouseDrag(const juce::MouseEvent& e)
{
    if (!dragging_ && std::abs(e.getScreenX() - downScreenX_) < 2)
        return; // un toque que tiembla no es un arrastre
    dragging_ = true;
    lastExtra_ = extraFor(e);
    if (onDrag)
        onDrag(lastExtra_);
    repaint();
}

void FaderResizeEdge::mouseUp(const juce::MouseEvent&)
{
    const bool wasDragging = dragging_;
    dragging_ = false;
    hover_ = isMouseOver(false); // soltar fuera: el ratón ya no está encima
    repaint();
    if (wasDragging && onRelease)
        onRelease(lastExtra_);
}

void FaderResizeEdge::mouseDoubleClick(const juce::MouseEvent&)
{
    if (onReset)
        onReset();
}

bool FaderResizeEdge::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        const bool was = dragging_;
        cancelDrag();
        return was;
    }
    int step = 0;
    if (key.isKeyCode(juce::KeyPress::leftKey))
        step = side_ == Side::GrowsRight ? -1 : 1;
    else if (key.isKeyCode(juce::KeyPress::rightKey))
        step = side_ == Side::GrowsRight ? 1 : -1;
    else if (key.isKeyCode(juce::KeyPress::homeKey) && onReset)
    {
        onReset();
        return true;
    }
    if (step == 0)
        return false;
    if (onStep)
        onStep(step);
    return true;
}

bool FaderResizeEdge::lit() const
{
    return dragging_ || hover_ || keyboardFocus_;
}

void FaderResizeEdge::mouseEnter(const juce::MouseEvent&)
{
    if (!hover_)
    {
        hover_ = true;
        repaint();
    }
}

void FaderResizeEdge::mouseExit(const juce::MouseEvent&)
{
    if (hover_)
    {
        hover_ = false;
        repaint();
    }
}

void FaderResizeEdge::paint(juce::Graphics& g)
{
    // WS-219 (c, 1B): en reposo, una línea gris fina (color de borde del tema) con tres puntos «⋮» centrados; con el
    // ratón encima, con el foco de teclado y mientras se arrastra, todo pasa al color de acento (y la línea engorda).
    const auto& t = tokens();
    const bool on = lit();
    const float lineW = on ? 3.0f : 1.0f;
    const float cx = static_cast<float>(borderX_) + 0.5f; // centro de la columna de píxeles del límite
    const float h = static_cast<float>(getHeight());
    const auto line = juce::Rectangle<float>(cx - lineW * 0.5f, 0.0f, lineW, h);
    const auto ink = on ? colour(t.accent) : colour(controlBorder());
    g.setColour(ink);
    g.fillRect(line);
    // Los puntos van sobre un fondo que corta la línea, para que se lean como un asa
    const float cy = h * 0.5f;
    const float dotR = 1.75f;
    const float pitch = 7.0f;
    const auto pill = juce::Rectangle<float>(cx - 4.0f, cy - pitch - 5.0f, 8.0f, 2.0f * pitch + 10.0f);
    g.setColour(colour(t.bg));
    g.fillRoundedRectangle(pill, 3.0f);
    g.setColour(on ? colour(t.accent) : colour(t.fg3));
    for (int i = -1; i <= 1; ++i)
        g.fillEllipse(cx - dotR, cy + static_cast<float>(i) * pitch - dotR, 2.0f * dotR, 2.0f * dotR);
    if (keyboardFocus_)
        paintFocusRing(g, pill.expanded(2.0f, 0.0f), 4.0f);
}

std::unique_ptr<juce::AccessibilityHandler> FaderResizeEdge::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(*this, juce::AccessibilityRole::button);
}

// ---------------------------------------------------------------------------------------------------------------------
// PanelChainColumn (WS-209 c)
// ---------------------------------------------------------------------------------------------------------------------
namespace
{
CardState stateOfCard(const SideCard& c)
{
    if (c.inactive)
        return CardState::Inactive;
    if (c.missing)
        return CardState::Failed;
    if (c.shownBypass())
        return CardState::Bypass;
    return CardState::Active;
}
} // namespace

/// Una tarjeta de la columna desplegada.
class PanelChainColumn::Card : public DesignComponent
{
public:
    Card()
    {
        setWantsKeyboardFocus(true);
        addAndMakeVisible(bypass_);
        bypass_.setAccessibleName(tr("app.plugin.side.card.bypass"));
        help::set(*this, "panel.chain-card");
        help::set(bypass_, "panel.chain-card-bypass");
        bypass_.onClick = [this]
        {
            if (onBypass)
                onBypass(model_.plugin, model_.bypassTarget());
        };
    }
    void setModel(const SideCard& model)
    {
        model_ = model;
        const auto state = stateOfCard(model_);
        const auto look = moduleLookFor(state, model_.missing);
        bypass_.setLook(look);
        bypass_.setToggled(state == CardState::Bypass);
        bypass_.setEnabled(look.bypassEnabled);
        auto text = i18n::tr("app.plugin.side.card.a11y", {{"label", model_.label}, {"format", model_.format}});
        if (model_.current)
            text = i18n::tr("app.plugin.side.card.a11y.edit", {{"text", text}});
        if (model_.shownBypass())
            text = i18n::tr("app.plugin.side.card.a11y.bypass", {{"text", text}});
        setTitle(juce::String::fromUTF8(text.c_str()));
        repaint();
    }
    void setThumbnail(juce::Image image)
    {
        if (image.isValid() == thumb_.isValid() && image == thumb_)
            return;
        thumb_ = std::move(image);
        repaint();
    }
    [[nodiscard]] const juce::Image& thumbnail() const noexcept
    {
        return thumb_;
    }
    void setPeak(float db)
    {
        if (std::abs(db - peakDb_) < 0.5f)
            return;
        peakDb_ = db;
        repaint(meterArea());
    }
    [[nodiscard]] float peak() const noexcept
    {
        return peakDb_;
    }
    [[nodiscard]] const SideCard& model() const noexcept
    {
        return model_;
    }
    [[nodiscard]] ModuleBypassCell& bypassCell() noexcept
    {
        return bypass_;
    }
    [[nodiscard]] juce::Rectangle<int> thumbArea() const
    {
        const int ctl = metrics().ctl;
        const int pad = 4;
        return {pad, ctl, getWidth() - 2 * pad, getHeight() - ctl - kMeterH - 2 * pad};
    }
    [[nodiscard]] bool isInteractive() const override
    {
        return true;
    }
    void activate()
    {
        if (onSelect)
            onSelect(model_.plugin);
    }
    std::function<void(PluginId)> onSelect;
    std::function<void(PluginId, bool)> onBypass;

    void resized() override
    {
        bypass_.setBounds(0, 0, metrics().ctl, metrics().ctl);
    }
    void paint(juce::Graphics& g) override
    {
        const auto& t = tokens();
        const auto b = getLocalBounds().toFloat();
        const float radius = static_cast<float>(metrics().radiusCard);
        g.setColour(colour(model_.current ? t.accentTint : t.surface2));
        g.fillRoundedRectangle(b, radius);
        const auto state = stateOfCard(model_);
        const float alpha = state == CardState::Inactive ? 0.5f : 1.0f;
        if (model_.shownBypass())
            paintModuleStripes(g, b, radius, t);
        // nombre
        int right = getWidth() - 6;
        if (model_.floating)
        {
            const float s = 16.0f;
            drawIcon(g, Icon::OpenExternal,
                     {static_cast<float>(right) - s, (static_cast<float>(metrics().ctl) - s) * 0.5f, s, s},
                     colour(t.accentText));
            right -= static_cast<int>(s) + 4;
        }
        const int textX = metrics().ctl + 6;
        const auto nameBox = juce::Rectangle<int>(textX, 0, std::max(0, right - textX), metrics().ctl);
        g.setColour(
            colour(state == CardState::Active || state == CardState::Bypass ? t.fg : t.fg3).withMultipliedAlpha(alpha));
        g.setFont(font(TypeRole::BodyStrong));
        const auto name = fromUtf8(model_.label);
        g.drawText(name, nameBox, juce::Justification::centredLeft, true);
        if (model_.shownBypass())
        {
            const int w = std::min(nameBox.getWidth(), textWidth(font(TypeRole::BodyStrong), name));
            g.setColour(colour(t.fg).withAlpha(0.8f));
            g.fillRect(nameBox.getX(), nameBox.getCentreY(), w, 1);
        }
        // miniatura o dibujo de familia
        const auto thumb = thumbArea();
        g.setColour(colour(t.surface));
        g.fillRoundedRectangle(thumb.toFloat(), 3.0f);
        g.setColour(colour(t.line));
        g.drawRoundedRectangle(thumb.toFloat().reduced(0.5f), 3.0f, 1.0f);
        const float dim = model_.shownBypass() || state != CardState::Active ? 0.5f : 1.0f;
        if (thumb_.isValid())
        {
            g.setOpacity(dim * alpha);
            const auto fitted = juce::RectanglePlacement(juce::RectanglePlacement::centred)
                                    .appliedTo(juce::Rectangle<float>(0.0f, 0.0f, static_cast<float>(thumb_.getWidth()),
                                                                      static_cast<float>(thumb_.getHeight())),
                                               thumb.toFloat().reduced(1.0f));
            g.drawImage(thumb_, fitted);
            g.setOpacity(1.0f);
        }
        else
        {
            juce::Graphics::ScopedSaveState save(g);
            g.reduceClipRegion(thumb);
            paintModuleSketch(g, thumb.reduced(4), moduleSketchFor(model_.family, model_.label), t, controlBorder(),
                              model_.shownBypass() || state != CardState::Active, fromUtf8(model_.glyph));
        }
        const auto caption = captionText();
        if (caption.isNotEmpty())
        {
            g.setColour(colour(state == CardState::Failed ? t.dangerText : t.fg2));
            g.setFont(font(TypeRole::Caption));
            g.drawText(caption, thumb.withTrimmedTop(thumb.getHeight() - lineOf(TypeRole::Caption) - 2).reduced(4, 0),
                       juce::Justification::centredLeft, true);
        }
        // mini-medidor de salida
        const auto m = meterArea();
        g.setColour(colour(t.meterTrack));
        g.fillRect(m);
        const int w = std::clamp(dbToPixels(peakDb_, m.getWidth()), 0, m.getWidth());
        g.setColour(colour(peakDb_ >= kRedFromDb ? t.danger : t.ok).withMultipliedAlpha(dim));
        g.fillRect(m.withWidth(w));
        // borde y barra del plugin que se edita
        g.setColour(colour(model_.current ? t.accent : t.line));
        g.drawRoundedRectangle(b.reduced(0.5f), radius, model_.current ? 1.5f : 1.0f);
        if (model_.current)
        {
            g.setColour(colour(t.accent));
            g.fillRoundedRectangle(juce::Rectangle<float>(0.0f, radius, 3.0f, b.getHeight() - 2.0f * radius), 1.5f);
        }
        if (hasKeyboardFocus(false))
            paintFocusRing(g, b.reduced(1.0f), radius);
    }
    void mouseUp(const juce::MouseEvent& e) override
    {
        if (!e.mouseWasDraggedSinceMouseDown() && !e.mods.isPopupMenu())
            activate();
    }
    bool keyPressed(const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
        {
            activate();
            return true;
        }
        return false;
    }
    [[nodiscard]] juce::String captionText() const
    {
        const auto options = stateCaptionOptions(stateOfCard(model_), model_.missing);
        return options.empty() ? juce::String() : options.front();
    }

protected:
    void styleChanged() override
    {
        resized();
        repaint();
    }
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        return std::make_unique<juce::AccessibilityHandler>(
            *this, juce::AccessibilityRole::button,
            juce::AccessibilityActions().addAction(juce::AccessibilityActionType::press, [this] { activate(); }));
    }

private:
    static constexpr int kMeterH = 4;
    [[nodiscard]] juce::Rectangle<int> meterArea() const
    {
        return {4, getHeight() - kMeterH - 4, getWidth() - 8, kMeterH};
    }
    static juce::String fromUtf8(const std::string& s)
    {
        return juce::String::fromUTF8(s.c_str());
    }
    SideCard model_;
    ModuleBypassCell bypass_;
    juce::Image thumb_;
    float peakDb_ = kMinDb;
};

/// Un botón de la franja plegada: iniciales en el color de su familia.
class PanelChainColumn::RailButton : public DesignComponent
{
public:
    RailButton()
    {
        setWantsKeyboardFocus(true);
        help::set(*this, "panel.chain-rail");
    }
    void setModel(const SideCard& model)
    {
        model_ = model;
        auto text = model_.label;
        if (model_.current)
            text = i18n::tr("app.plugin.side.card.a11y.edit", {{"text", text}});
        if (model_.shownBypass())
            text = i18n::tr("app.plugin.side.card.a11y.bypass", {{"text", text}});
        setTitle(juce::String::fromUTF8(text.c_str()));
        repaint();
    }
    [[nodiscard]] const SideCard& model() const noexcept
    {
        return model_;
    }
    [[nodiscard]] bool isInteractive() const override
    {
        return true;
    }
    void activate()
    {
        if (onSelect)
            onSelect(model_.plugin);
    }
    std::function<void(PluginId)> onSelect;

    void paint(juce::Graphics& g) override
    {
        const auto& t = tokens();
        const auto b = getLocalBounds().toFloat();
        const float radius = static_cast<float>(metrics().radiusCard);
        const float alpha = model_.shownBypass() || model_.inactive ? 0.5f : 1.0f;
        g.setColour(colour(model_.current ? t.accentTint : t.surface3));
        g.fillRoundedRectangle(b, radius);
        const auto box = b.reduced(std::max(4.0f, b.getWidth() * 0.16f));
        g.setColour(colour(familyColour(themeMode(), model_.family)).withMultipliedAlpha(alpha));
        g.fillRoundedRectangle(box, 4.0f);
        g.setColour(colour(kFillInk).withMultipliedAlpha(alpha));
        g.setFont(
            FontRegistry::instance().fontForEm(std::max(10.0f, std::floor(0.34f * b.getWidth() + 0.5f)), true, false));
        g.drawText(juce::String::fromUTF8(model_.glyph.c_str()), box.toNearestInt(), juce::Justification::centred,
                   false);
        if (model_.shownBypass())
        {
            g.setColour(colour(t.fg).withAlpha(0.8f));
            g.drawLine(box.getX(), box.getBottom(), box.getRight(), box.getY(), 1.5f); // tachado
        }
        g.setColour(colour(model_.current ? t.accent : t.line));
        g.drawRoundedRectangle(b.reduced(0.5f), radius, model_.current ? 2.0f : 1.0f);
        if (hasKeyboardFocus(false))
            paintFocusRing(g, b.reduced(1.0f), radius);
    }
    void mouseUp(const juce::MouseEvent& e) override
    {
        if (!e.mouseWasDraggedSinceMouseDown() && !e.mods.isPopupMenu())
            activate();
    }
    bool keyPressed(const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
        {
            activate();
            return true;
        }
        return false;
    }

protected:
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        return std::make_unique<juce::AccessibilityHandler>(
            *this, juce::AccessibilityRole::button,
            juce::AccessibilityActions().addAction(juce::AccessibilityActionType::press, [this] { activate(); }));
    }

private:
    SideCard model_;
};

class PanelChainColumn::Content : public juce::Component
{
public:
    Content()
    {
        setInterceptsMouseClicks(false, true);
    }
};

PanelChainColumn::PanelChainColumn(IRackSource& source) : source_(source), content_(std::make_unique<Content>())
{
    addAndMakeVisible(viewport_);
    addAndMakeVisible(fold_);
    addAndMakeVisible(add_);
    viewport_.setViewedComponent(content_.get(), false);
    viewport_.setScrollBarsShown(true, false);
    viewport_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover);
    viewport_.onScrolled = [this] { updateThumbnails(); };
    setTitle(tr("app.plugin.side.chain.title"));
    help::set(*this, "panel.chain-column");
    help::set(fold_, "panel.chain-fold");
    help::set(add_, "panel.chain-add");
    fold_.setIcon(Icon::ChevronLeft);
    fold_.setAccessibleName(tr("app.plugin.side.chain.fold"));
    add_.setIcon(Icon::Add);
    add_.setText(tr("app.plugin.side.chain.add"));
    add_.setAccessibleName(tr("app.plugin.side.chain.add.a11y"));
    fold_.onClick = [this]
    {
        if (onToggleFold)
            onToggleFold();
    };
    add_.onClick = [this]
    {
        if (onAdd)
            onAdd();
    };
}

PanelChainColumn::~PanelChainColumn()
{
    viewport_.setViewedComponent(nullptr, false);
}

int PanelChainColumn::preferredWidth() const
{
    const auto w = panelSideWidths(metrics().ctl, metrics().gap);
    return collapsed_ ? w.rail : w.expanded;
}

int PanelChainColumn::cardHeight() const
{
    return 3 * metrics().ctl;
}

void PanelChainColumn::setCollapsed(bool collapsed)
{
    if (collapsed_ == collapsed)
        return;
    collapsed_ = collapsed;
    rebuild();
}

void PanelChainColumn::setAutoFolded(bool autoFolded)
{
    if (autoFolded_ == autoFolded)
        return;
    autoFolded_ = autoFolded;
    help::set(fold_, autoFolded_ && collapsed_ ? "panel.chain-fold-auto" : "panel.chain-fold");
    repaint();
}

void PanelChainColumn::setShowThumbnails(bool show)
{
    if (showThumbs_ == show)
        return;
    showThumbs_ = show;
    for (std::size_t i = 0; i < items_.size(); ++i)
        if (auto* card = dynamic_cast<Card*>(items_[i].get()))
            card->setThumbnail({});
    updateThumbnails();
}

void PanelChainColumn::setCards(std::vector<SideCard> cards, bool canAdd)
{
    const bool structure = cards.size() != cards_.size() ||
                           !std::equal(cards.begin(), cards.end(), cards_.begin(),
                                       [](const SideCard& a, const SideCard& b) { return a.plugin == b.plugin; });
    const bool same = !structure && canAdd == canAdd_ &&
                      std::equal(cards.begin(), cards.end(), cards_.begin(),
                                 [](const SideCard& a, const SideCard& b)
                                 {
                                     return a.label == b.label && a.format == b.format && a.current == b.current &&
                                            a.bypass == b.bypass && a.listenBypass == b.listenBypass &&
                                            a.missing == b.missing && a.inactive == b.inactive &&
                                            a.floating == b.floating && a.thumbnail == b.thumbnail;
                                 });
    if (same)
        return;
    cards_ = std::move(cards);
    canAdd_ = canAdd;
    // La lista sólo vuelve a la tarjeta activa cuando cambia el plugin activo (o se rehace): si el usuario la desplazó
    // y llega un refresco (un bypass desde el Rack), no salta.
    PluginId current;
    for (const auto& c : cards_)
        if (c.current)
            current = c.plugin;
    if (!(current == revealedPlugin_))
        pendingReveal_ = true;
    add_.setAlpha(canAdd_ ? 1.0f : 0.45f);
    if (structure)
        rebuild();
    else
    {
        for (std::size_t i = 0; i < items_.size() && i < cards_.size(); ++i)
        {
            if (auto* card = dynamic_cast<Card*>(items_[i].get()))
                card->setModel(cards_[i]);
            else if (auto* rail = dynamic_cast<RailButton*>(items_[i].get()))
                rail->setModel(cards_[i]);
        }
        revealIfPending();
        updateThumbnails();
    }
    repaint();
}

void PanelChainColumn::rebuild()
{
    viewport_.setViewedComponent(nullptr, false);
    items_.clear();
    content_ = std::make_unique<Content>();
    for (const auto& c : cards_)
    {
        if (collapsed_)
        {
            auto b = std::make_unique<RailButton>();
            b->setStyle(themeMode(), density(), textScale());
            b->setModel(c);
            b->onSelect = [this](PluginId id)
            {
                if (onSelect)
                    onSelect(id);
            };
            content_->addAndMakeVisible(*b);
            items_.push_back(std::move(b));
        }
        else
        {
            auto card = std::make_unique<Card>();
            card->setStyle(themeMode(), density(), textScale());
            card->setModel(c);
            card->onSelect = [this](PluginId id)
            {
                if (onSelect)
                    onSelect(id);
            };
            card->onBypass = [this](PluginId id, bool on)
            {
                if (onBypass)
                    onBypass(id, on);
            };
            content_->addAndMakeVisible(*card);
            items_.push_back(std::move(card));
        }
    }
    viewport_.setViewedComponent(content_.get(), false);
    fold_.setIcon(collapsed_ ? Icon::ChevronRight : Icon::ChevronLeft);
    fold_.setAccessibleName(collapsed_ ? tr("app.plugin.side.chain.unfold") : tr("app.plugin.side.chain.fold"));
    add_.setText(collapsed_ ? juce::String() : tr("app.plugin.side.chain.add"));
    pendingReveal_ = true;
    layoutAll();
    updateThumbnails();
    repaint();
}

void PanelChainColumn::layoutAll()
{
    const auto& m = metrics();
    const int ctl = m.ctl;
    const int w = getWidth();
    const int h = getHeight();
    if (w <= 0 || h <= 0)
        return;
    const int pad = 4;
    headerArea_ = {0, 0, w, ctl};
    if (collapsed_)
    {
        fold_.setBounds(pad, pad, w - 2 * pad, ctl);
        headerArea_ = {0, 0, w, ctl + pad};
    }
    else
        fold_.setBounds(w - ctl, 0, ctl, ctl);
    const int addH = ctl;
    const int bottom = h - addH - (collapsed_ ? pad : 0);
    const int top = headerArea_.getBottom() + m.cardGap;
    add_.setBounds(collapsed_ ? juce::Rectangle<int>(pad, h - ctl - pad, w - 2 * pad, ctl)
                              : juce::Rectangle<int>(0, h - ctl, w, ctl));
    viewport_.setBounds(0, top, w, std::max(0, (collapsed_ ? h - ctl - 2 * pad : bottom - m.cardGap) - top));
    const int rows = static_cast<int>(items_.size());
    const int itemH = collapsed_ ? ctl : cardHeight();
    const int gap = collapsed_ ? pad : m.cardGap;
    const int contentH = rows * itemH + std::max(0, rows - 1) * gap;
    const bool scrolls = contentH > viewport_.getHeight();
    const int itemW = w - (collapsed_ ? 2 * pad : 0) - (scrolls ? viewport_.getScrollBarThickness() : 0);
    content_->setSize(w - (scrolls ? viewport_.getScrollBarThickness() : 0), std::max(contentH, 1));
    int y = 0;
    for (auto& it : items_)
    {
        it->setBounds(collapsed_ ? pad : 0, y, itemW, itemH);
        y += itemH + gap;
    }
    revealIfPending();
}

void PanelChainColumn::resized()
{
    layoutAll();
    updateThumbnails();
}

void PanelChainColumn::styleChanged()
{
    for (auto& it : items_)
        if (auto* d = dynamic_cast<DesignComponent*>(it.get()))
            d->setStyle(themeMode(), density(), textScale());
    layoutAll();
    repaint();
}

void PanelChainColumn::revealIfPending()
{
    if (!pendingReveal_ || viewport_.getHeight() <= 0)
        return; // sin tamaño todavía: se queda pendiente
    pendingReveal_ = false;
    int current = -1;
    for (std::size_t i = 0; i < cards_.size(); ++i)
        if (cards_[i].current)
            current = static_cast<int>(i);
    if (current < 0 || current >= static_cast<int>(items_.size()))
        return;
    revealedPlugin_ = cards_[static_cast<std::size_t>(current)].plugin;
    const auto r = items_[static_cast<std::size_t>(current)]->getBounds();
    const auto view = viewport_.getViewArea();
    if (r.getY() < view.getY())
        viewport_.setViewPosition(0, r.getY());
    else if (r.getBottom() > view.getBottom())
        viewport_.setViewPosition(0, r.getBottom() - view.getHeight());
}

juce::Rectangle<int> PanelChainColumn::cardBounds(int index) const
{
    if (index < 0 || index >= static_cast<int>(items_.size()))
        return {};
    return getLocalArea(content_.get(), items_[static_cast<std::size_t>(index)]->getBounds())
        .getIntersection(viewport_.getBounds());
}

juce::Component* PanelChainColumn::cardComponent(int index)
{
    return index >= 0 && index < static_cast<int>(items_.size()) ? items_[static_cast<std::size_t>(index)].get()
                                                                 : nullptr;
}

void PanelChainColumn::tapCard(int index)
{
    if (auto* c = dynamic_cast<Card*>(cardComponent(index)))
        c->activate();
    else if (auto* r = dynamic_cast<RailButton*>(cardComponent(index)))
        r->activate();
}

void PanelChainColumn::tapBypass(int index)
{
    if (auto* c = dynamic_cast<Card*>(cardComponent(index)))
        c->bypassCell().onClick();
}

juce::Image PanelChainColumn::thumbnailOf(int index) const
{
    if (index < 0 || index >= cardCount())
        return {};
    return thumbs_.cached(cards_[static_cast<std::size_t>(index)].plugin);
}

float PanelChainColumn::peakOf(int index) const
{
    if (index < 0 || index >= static_cast<int>(items_.size()))
        return kMinDb;
    if (const auto* card = dynamic_cast<const Card*>(items_[static_cast<std::size_t>(index)].get()))
        return card->peak();
    return kMinDb;
}

juce::String PanelChainColumn::stateCaptionOf(int index) const
{
    if (index < 0 || index >= cardCount())
        return {};
    const auto& c = cards_[static_cast<std::size_t>(index)];
    const auto options = stateCaptionOptions(stateOfCard(c), c.missing);
    return options.empty() ? juce::String() : options.front();
}

void PanelChainColumn::updateThumbnails()
{
    if (collapsed_ || items_.empty())
        return;
    const auto view = viewport_.getViewArea();
    struct Wanted
    {
        PluginId plugin;
        std::uint64_t revision;
        int width;
        std::size_t index;
    };
    std::vector<Wanted> wanted;
    for (std::size_t i = 0; i < items_.size() && i < cards_.size(); ++i)
    {
        auto* card = dynamic_cast<Card*>(items_[i].get());
        if (card == nullptr || !items_[i]->getBounds().intersects(view))
            continue;
        if (!showThumbs_ || !cards_[i].thumbnail.present())
        {
            card->setThumbnail({});
            continue;
        }
        wanted.push_back(
            {cards_[i].plugin, cards_[i].thumbnail.revision, thumbnailRequestWidth(card->thumbArea().getWidth()), i});
    }
    // La fuente puede avisar de forma síncrona (mock) y volver a entrar: se anota antes de pedir y se trabaja con
    // copias.
    for (const auto& w : wanted)
    {
        if (requests_.shouldRequest(w.plugin, cards_[w.index].thumbnail, w.width, true))
        {
            requests_.markRequested(w.plugin, w.revision, w.width);
            if (source_.requestThumbnail(w.plugin, w.width) != CommandResult::Ok)
                requests_.forget(w.plugin);
            else
                ++requestsSent_;
        }
    }
    for (const auto& w : wanted)
        if (w.index < items_.size())
            if (auto* card = dynamic_cast<Card*>(items_[w.index].get()))
                card->setThumbnail(thumbs_.imageFor(w.plugin, source_.thumbnailPayload(w.plugin)));
}

void PanelChainColumn::updateMeters()
{
    if (collapsed_)
        return;
    for (std::size_t i = 0; i < items_.size() && i < cards_.size(); ++i)
        if (auto* card = dynamic_cast<Card*>(items_[i].get()))
        {
            const auto m = source_.pluginMeter(cards_[i].plugin);
            card->setPeak(m ? m->peakDb : kMinDb);
        }
}

void PanelChainColumn::clearThumbnails()
{
    thumbs_.clear();
    requests_.clear();
    for (auto& it : items_)
        if (auto* card = dynamic_cast<Card*>(it.get()))
            card->setThumbnail({});
}

void PanelChainColumn::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto area = getLocalBounds().toFloat();
    const float radius = static_cast<float>(metrics().radiusCard);
    g.setColour(colour(t.surface));
    g.fillRoundedRectangle(area, radius);
    g.setColour(colour(t.line));
    g.drawRoundedRectangle(area.reduced(0.5f), radius, 1.0f);
    if (!collapsed_)
    {
        g.setColour(colour(t.fg2));
        g.setFont(font(TypeRole::Caption));
        const juce::String title = tr("app.plugin.side.chain.header", {{"count", static_cast<int>(cards_.size())}});
        g.drawText(title, headerArea_.withTrimmedLeft(10).withTrimmedRight(metrics().ctl),
                   juce::Justification::centredLeft, true);
    }
}

void PanelChainColumn::paintOverChildren(juce::Graphics& g)
{
    if (collapsed_ && autoFolded_)
    {
        // punto `accent`: plegada sola (no a mano), encima del botón
        const float d = 8.0f;
        const auto b = fold_.getBounds().toFloat();
        g.setColour(colour(tokens().accent));
        g.fillEllipse(b.getRight() - d - 4.0f, b.getY() + 4.0f, d, d);
    }
}
} // namespace backlinedsp::ui
