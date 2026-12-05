#include "backlinedsp/ui/ChannelColumn.h"

#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/PanicMenu.h"

#include "backlinedsp/ui/rack/ColumnLayout.h"
#include "backlinedsp/ui/rack/RackGrid.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <algorithm>
#include <cmath>

namespace backlinedsp::ui
{
namespace
{
constexpr int kMenuPin = 300;
constexpr int kMenuUndo = 301; // WS-076

int rnd(double x)
{
    return static_cast<int>(std::floor(x + 0.5));
}

std::int64_t nowMs()
{
    return static_cast<std::int64_t>(juce::Time::getMillisecondCounter());
}

/// Lector de pantalla: botón de dos estados (Narrador, VoiceOver dicen «activado»/«desactivado»).
class ToggleHandler : public juce::AccessibilityHandler
{
public:
    explicit ToggleHandler(StripToggle& toggle)
        : juce::AccessibilityHandler(toggle, juce::AccessibilityRole::toggleButton,
                                     juce::AccessibilityActions().addAction(juce::AccessibilityActionType::press,
                                                                            [&toggle] { toggle.toggle(); })),
          toggle_(toggle)
    {
    }
    juce::AccessibleState getCurrentState() const override
    {
        auto state = juce::AccessibilityHandler::getCurrentState().withCheckable();
        return toggle_.isActive() ? state.withChecked() : state;
    }

private:
    StripToggle& toggle_;
};
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// StripToggle
// ---------------------------------------------------------------------------------------------------------------------
StripToggle::StripToggle(Kind kind, juce::String letter, juce::String accessibleName)
    : kind_(kind), letter_(std::move(letter))
{
    setWantsKeyboardFocus(true);
    setTitle(accessibleName.isEmpty() ? letter_ : accessibleName);
    help::set(*this, kind == Kind::Mute ? "rack.mute" : (kind == Kind::Solo ? "rack.solo" : "rack.bypass-chain"));
}

void StripToggle::setActive(bool active)
{
    if (active_ == active)
        return;
    active_ = active;
    repaint();
    if (auto* handler = getAccessibilityHandler())
        handler->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
}

void StripToggle::toggle()
{
    if (!isEnabled())
        return;
    setActive(!active_);
    if (onToggle)
        onToggle(active_);
}

void StripToggle::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto bounds = getLocalBounds().toFloat();
    const float radius = static_cast<float>(metrics().radiusCard);
    std::uint32_t fill = t.surface3;
    std::uint32_t ink = t.fg;
    if (active_)
    {
        switch (kind_)
        {
        case Kind::Mute:
            fill = t.dangerFill;
            ink = t.onDanger;
            break;
        case Kind::Solo:
            fill = t.accent;
            ink = t.onAccent;
            break;
        case Kind::Bypass:
            fill = t.bypass;
            ink = t.onBypass;
            break;
        }
    }
    const float alpha = isEnabled() ? 1.0f : 0.45f;
    g.setColour(colour(fill).withMultipliedAlpha(alpha));
    g.fillRoundedRectangle(bounds, radius);
    if (active_ && kind_ == Kind::Bypass)
    {
        // WS-180 (c): el bypass del canal lleva el rayado de los plugins en bypass (diagonales a 135°, cada 7 px): el
        // ámbar sólo no lo distingue del solo.
        juce::Graphics::ScopedSaveState state(g);
        juce::Path clip;
        clip.addRoundedRectangle(bounds, radius);
        g.reduceClipRegion(clip);
        g.setColour(colour(ink).withMultipliedAlpha(0.18f * alpha));
        const float h = bounds.getHeight();
        for (float x = -h; x < bounds.getWidth(); x += 7.0f)
            g.drawLine(x, h, x + h, 0.0f, 2.0f);
    }
    if (active_)
    {
        // Encendido: borde grueso con la tinta (la señal no es sólo el color).
        g.setColour(colour(ink).withMultipliedAlpha(0.55f * alpha));
        g.drawRoundedRectangle(bounds.reduced(3.0f), std::max(1.0f, radius - 3.0f), 1.5f);
    }
    else
    {
        g.setColour(colour(t.line).withMultipliedAlpha(alpha));
        g.drawRoundedRectangle(bounds.reduced(0.5f), radius, 1.0f);
    }
    g.setColour(colour(ink).withMultipliedAlpha(alpha));
    g.setFont(consoleFont(ConsoleRole::ChannelName)); // 17 px en la maqueta; aquí 19 (Plex SemiBold)
    g.drawText(letter_, getLocalBounds(), juce::Justification::centred, false);
    if (hasKeyboardFocus(false))
        paintFocusRing(g, bounds, radius);
}

void StripToggle::mouseDown(const juce::MouseEvent& e)
{
    if (!e.mods.isPopupMenu())
        toggle();
}

bool StripToggle::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        toggle();
        return true;
    }
    return false;
}

std::unique_ptr<juce::AccessibilityHandler> StripToggle::createAccessibilityHandler()
{
    return std::make_unique<ToggleHandler>(*this);
}

// ---------------------------------------------------------------------------------------------------------------------
// AddZone
// ---------------------------------------------------------------------------------------------------------------------
AddZone::AddZone()
{
    setWantsKeyboardFocus(true);
    setTitle("Añadir plugin");
    help::set(*this, "rack.add-plugin");
}

void AddZone::setText(const juce::String& text)
{
    if (text_ == text)
        return;
    text_ = text;
    repaint();
}

bool AddZone::contentFits() const
{
    const int icon = std::clamp(metrics().ctl / 2, 16, 24);
    return getWidth() >= 2 * (metrics().gap + 4) + icon + metrics().gap + textWidth(font(TypeRole::Caption), text_);
}

void AddZone::activate()
{
    if (onClick)
        onClick();
}

void AddZone::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto bounds = getLocalBounds().toFloat();
    const float radius = static_cast<float>(metrics().radiusCard);
    juce::Path outline;
    outline.addRoundedRectangle(bounds.reduced(1.0f), radius);
    juce::Path dashed;
    const float dashes[] = {4.0f, 3.0f};
    juce::PathStrokeType(1.0f).createDashedStroke(dashed, outline, dashes, 2);
    g.setColour(colour(t.lineStrong));
    g.fillPath(dashed);

    const int side = std::clamp(metrics().ctl / 2, 16, 24) - 4;
    const auto caption = font(TypeRole::Caption);
    const int tw = std::min(textWidth(caption, text_), getWidth() - 2 * (metrics().gap + 4) - side - metrics().gap);
    const int total = side + metrics().gap + std::max(tw, 0);
    int x = (getWidth() - total) / 2;
    drawIcon(g, Icon::Add,
             {static_cast<float>(x), (static_cast<float>(getHeight()) - static_cast<float>(side)) * 0.5f,
              static_cast<float>(side), static_cast<float>(side)},
             colour(t.fg2));
    x += side + metrics().gap;
    g.setColour(colour(t.fg2));
    g.setFont(caption);
    g.drawText(text_, x, 0, std::max(tw, 0), getHeight(), juce::Justification::centredLeft, true);
    if (hasKeyboardFocus(false))
        paintFocusRing(g, bounds, radius);
}

void AddZone::mouseUp(const juce::MouseEvent& e)
{
    if (getLocalBounds().contains(e.getPosition()) && !e.mods.isPopupMenu())
        activate();
}

bool AddZone::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        activate();
        return true;
    }
    return false;
}

std::unique_ptr<juce::AccessibilityHandler> AddZone::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(
        *this, juce::AccessibilityRole::button,
        juce::AccessibilityActions().addAction(juce::AccessibilityActionType::press, [this] { activate(); }));
}

// ---------------------------------------------------------------------------------------------------------------------
// StripFooterCell (WS-205)
// ---------------------------------------------------------------------------------------------------------------------
StripFooterCell::StripFooterCell()
{
    setWantsKeyboardFocus(true);
}

void StripFooterCell::setText(const juce::String& text, bool warn)
{
    if (text_ == text && warn_ == warn)
        return;
    text_ = text;
    warn_ = warn;
    repaint();
}

int StripFooterCell::idealWidth() const
{
    return textWidth(font(TypeRole::Caption), text_) + 2 * (metrics().gap + 1);
}

bool StripFooterCell::contentFits() const
{
    return getWidth() >= idealWidth();
}

void StripFooterCell::activate()
{
    if (onClick)
        onClick();
}

void StripFooterCell::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto bounds = getLocalBounds().toFloat();
    const float radius = static_cast<float>(metrics().radiusCard);
    g.setColour(colour(t.surface2));
    g.fillRoundedRectangle(bounds, radius);
    g.setColour(colour(t.lineStrong));
    g.drawRoundedRectangle(bounds.reduced(0.5f), radius, 1.0f);
    g.setColour(colour(warn_ ? t.dangerText : t.fg2));
    g.setFont(font(TypeRole::Caption));
    const int pad = metrics().gap + 1;
    g.drawText(text_, pad, 0, std::max(0, getWidth() - 2 * pad), getHeight(), juce::Justification::centredLeft, true);
    if (hasKeyboardFocus(false))
        paintFocusRing(g, bounds, radius);
}

void StripFooterCell::mouseUp(const juce::MouseEvent& e)
{
    if (getLocalBounds().contains(e.getPosition()) && !e.mods.isPopupMenu())
        activate();
}

bool StripFooterCell::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        activate();
        return true;
    }
    return false;
}

std::unique_ptr<juce::AccessibilityHandler> StripFooterCell::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(
        *this, juce::AccessibilityRole::button,
        juce::AccessibilityActions().addAction(juce::AccessibilityActionType::press, [this] { activate(); }));
}

// ---------------------------------------------------------------------------------------------------------------------
// StripNameButton (WS-225 a2)
// ---------------------------------------------------------------------------------------------------------------------
StripNameButton::StripNameButton()
{
    setWantsKeyboardFocus(true);
}

void StripNameButton::activate()
{
    if (onClick)
        onClick();
}

void StripNameButton::mouseDown(const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
        return;
    pressed_ = true;
    repaint();
}

void StripNameButton::mouseUp(const juce::MouseEvent& e)
{
    const bool was = pressed_;
    pressed_ = false;
    repaint();
    // Un gesto que empieza sobre el nombre y se arrastra no abre nada (H3 de QA)
    if (was && !e.mouseWasDraggedSinceMouseDown() && getLocalBounds().contains(e.getPosition()))
        activate();
}

bool StripNameButton::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        activate();
        return true;
    }
    return false;
}

void StripNameButton::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto bounds = getLocalBounds().toFloat();
    if (pressed_) // tinte de acento mientras hay contacto (nada depende del hover)
    {
        g.setColour(colour(t.accent).withAlpha(0.18f));
        g.fillRect(bounds);
    }
    if (hasKeyboardFocus(false))
    {
        g.setColour(colour(t.accent));
        g.drawRect(bounds.reduced(1.0f), 2.0f);
    }
}

std::unique_ptr<juce::AccessibilityHandler> StripNameButton::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(
        *this, juce::AccessibilityRole::button,
        juce::AccessibilityActions().addAction(juce::AccessibilityActionType::press, [this] { activate(); }));
}

// ---------------------------------------------------------------------------------------------------------------------
// ChannelColumn
// ---------------------------------------------------------------------------------------------------------------------
ChannelColumn::ChannelColumn(IRackSource& source) : source_(source), zone_(source)
{
    for (auto* c : std::initializer_list<juce::Component*>{&zone_, &graph_, &menu_, &name_, &inMeter_, &outMeter_,
                                                           &fader_, &mute_, &solo_, &bypass_, &route_, &sends_, &add_})
        addAndMakeVisible(*c);
    graph_.setVisible(false);
    route_.setVisible(false);
    sends_.setVisible(false);
    add_.setVisible(false);

    help::set(*this, "rack.channel-header");
    help::set(zone_, "rack.plugin-zone");
    graph_.setIcon(Icon::Chain);
    graph_.setAccessibleName(ws("Abrir en la vista Cadena"));
    menu_.setIcon(Icon::More);
    menu_.setAccessibleName(ws("Menú del canal"));
    name_.setTitle(ws("Abrir el canal"));
    route_.setTitle(ws("Salida del canal"));
    sends_.setTitle(ws("Envíos del canal"));
    add_.setText(ws("Añadir plugin"));

    inMeter_.setLabel("IN");
    inMeter_.setTitle(ws("Medidor de entrada"));
    outMeter_.setLabel("OUT");
    outMeter_.setTitle(ws("Medidor de salida"));
    fader_.setTitle(ws("Fader del canal"));
    help::set(graph_, "rack.channel-chain");
    help::set(menu_, "rack.channel-menu");
    help::set(name_, "rack.channel-open-panel");
    help::set(route_, "rack.channel-route");
    help::set(sends_, "rack.channel-sends");
    help::set(inMeter_, "rack.meter-in");
    help::set(outMeter_, "rack.meter-out");
    help::set(fader_, "rack.trim");

    menu_.onClick = [this]
    {
        if (onMenu)
            onMenu(view_.id);
    };
    name_.onClick = [this]
    {
        if (onOpenPanel)
            onOpenPanel(view_.id);
    };
    graph_.onClick = [this]
    {
        if (onOpenChain)
            onOpenChain(view_.id);
    };
    sends_.onClick = [this]
    {
        if (onOpenChain)
            onOpenChain(view_.id);
    };
    route_.onClick = [this]
    {
        if (onRouteRequested)
            onRouteRequested(view_.id);
    };
    add_.onClick = [this]
    {
        if (locked())
        {
            if (onStatus)
                onStatus(view_.shape != ChannelShape::Linear && !showMode_
                             ? "Este canal tiene ramas: se edita en la vista Cadena"
                             : describeResult(CommandResult::Locked),
                         NoticeClass::CommandError);
            return;
        }
        const auto& st = source_.state();
        if (!canAddOne(st.limits.pluginInstances, st.usage.pluginInstances.used))
        {
            if (onStatus)
                onStatus(describeResult(CommandResult::LimitReached), NoticeClass::CommandError);
            return;
        }
        if (onAddRequested)
            onAddRequested(view_.id);
    };

    zone_.onOpenScreen = [this](PluginId id)
    {
        if (onOpenScreen)
            onOpenScreen(id);
    };
    zone_.onMenu = [this](PluginId id, juce::Component* target) { showSlotMenu(id, target); };
    zone_.onTouched = [this](PluginId id)
    {
        if (onTouched)
            onTouched(id);
    };
    zone_.onEye = [this](PluginId id)
    {
        if (onEye)
            onEye(id);
    };
    zone_.onDrop = [this](const CardZone::DropRequest& r)
    {
        if (onDrop)
            onDrop(r);
    };
    zone_.onDropRejected = [this](const std::string& reason)
    {
        if (onDropRejected)
            onDropRejected(reason);
    };
    zone_.onDropHint = [this](const std::string& text, bool valid)
    {
        if (onDropHint)
            onDropHint(text, valid);
    };
    zone_.onKeyMove = [this](PluginId id, MoveDir dir)
    {
        if (onKeyMove)
            onKeyMove(id, dir);
    };
    zone_.onOpenChain = [this](ChannelId channel, PluginId first)
    {
        if (onOpenChainAt)
            onOpenChainAt(channel, first);
    };
    zone_.onResult = [this](CommandResult result)
    {
        if (onResult)
            onResult(result);
    };
    zone_.onLayoutChanged = [this] { layoutParts(); };

    fader_.onValueChanged = [this](float db)
    {
        if (onTrim)
            onTrim(view_.id, db);
    };
    mute_.onToggle = [this](bool on)
    {
        if (onMute)
            onMute(view_.id, on);
    };
    solo_.onToggle = [this](bool on)
    {
        if (onSolo)
            onSolo(view_.id, on);
    };
    bypass_.onToggle = [this](bool on)
    {
        (void)on; // WS-220 (b): el toque actúa sobre lo GUARDADO, no sobre lo pintado
        const bool allSaved = !view_.slots.empty() && std::all_of(view_.slots.begin(), view_.slots.end(),
                                                                  [](const SlotView& s) { return s.bypass; });
        if (onChainBypass)
            onChainBypass(view_.id, !allSaved);
    };
}

bool ChannelColumn::locked() const
{
    return showMode_ || view_.shape != ChannelShape::Linear;
}

bool ChannelColumn::containsPlugin(PluginId plugin) const
{
    return std::any_of(view_.slots.begin(), view_.slots.end(), [plugin](const SlotView& s) { return s.id == plugin; });
}

juce::Rectangle<int> ChannelColumn::slotBounds(PluginId plugin) const
{
    auto* card = const_cast<CardZone&>(zone_).cardFor(plugin);
    if (card == nullptr || !card->isVisible())
        return {};
    return card->getBounds().translated(zone_.getX(), zone_.getY());
}

std::unique_ptr<SlotMenuPreview> ChannelColumn::makeMenuPreview(PluginId plugin, int width) const
{
    for (const auto& s : view_.slots)
        if (s.id == plugin)
        {
            auto preview = std::make_unique<SlotMenuPreview>(slotMenuEntries(s.bypass, locked(), s.keyKnown), width);
            preview->setLookAndFeel(&getLookAndFeel());
            return preview;
        }
    return nullptr;
}

int ChannelColumn::minWidth(Density d)
{
    return layoutFor(d, currentTextScale()).stripMinWidth;
}

int ChannelColumn::requiredHeight(Density d, int slotCount, int sendCount)
{
    const auto m = layoutFor(d, currentTextScale());
    int zone = slotCount > 0 ? slotCount * m.cardFull + (slotCount - 1) * m.cardGap : m.cardCompact;
    (void)sendCount; // WS-205: el pie es una sola fila (ruta y envíos); los envíos no suman altura
    zone += stripFooterHeight(m, 1);
    return stripChrome(m) + m.faderMin + zone;
}

int ChannelColumn::requiredHeight() const
{
    return requiredHeight(density(), static_cast<int>(view_.slots.size()), busSendCount(view_));
}

void ChannelColumn::setWindowContext(int clientHeight)
{
    if (clientHeight_ == clientHeight)
        return;
    clientHeight_ = clientHeight;
    layoutParts();
    repaint();
}

void ChannelColumn::setPrefs(const LibraryPrefs* library, UiPrefs* ui)
{
    zone_.setPrefs(library, ui);
    uiPrefs_ = ui;
}

void ChannelColumn::setFloating(const FloatingSet* floating)
{
    zone_.setFloating(floating);
}

void ChannelColumn::setShowThumbnails(bool show)
{
    zone_.setShowThumbnails(show);
}

int ChannelColumn::windowContext() const
{
    return clientHeight_ > 0 ? clientHeight_ : getHeight() + windowChrome(metrics());
}

void ChannelColumn::styleChanged()
{
    zoneKey_ = {};
    layoutParts();
}

void ChannelColumn::setView(const ChannelView& view, int position, bool showMode,
                            std::vector<std::pair<ChannelId, juce::String>> targets)
{
    const bool channelChanged = view.id != view_.id;
    const bool listenChanged = stripListening(view) != stripListening(view_);
    const bool structure = channelChanged || position != position_ || busSendCount(view) != busSendCount(view_) ||
                           view.active != view_.active || view.shape != view_.shape || showMode != showMode_ ||
                           view.slots.size() != view_.slots.size();
    const bool headerChanged = view.name != view_.name || view.colourArgb != view_.colourArgb ||
                               view.active != view_.active || position != position_ || view.shape != view_.shape ||
                               view.shapeReason != view_.shapeReason || view.in != view_.in || view.bus != view_.bus ||
                               view.sendSources != view_.sendSources || view.outSources != view_.outSources ||
                               view.busRole != view_.busRole;
    view_ = view;
    position_ = position;
    showMode_ = showMode;
    targets_ = std::move(targets);

    mute_.setActive(view_.mute);
    solo_.setActive(view_.solo);
    const bool allBypassed = !view_.slots.empty() && std::all_of(view_.slots.begin(), view_.slots.end(),
                                                                 [](const SlotView& s) { return s.shownBypass(); });
    bypass_.setActive(allBypassed); // WS-220 (b): se pinta el efectivo
    fader_.setValueDb(view_.gainDb, false);
    for (auto* c : std::initializer_list<juce::Component*>{&mute_, &solo_, &bypass_, &fader_})
        c->setEnabled(view_.active);

    const bool graph = view_.shape != ChannelShape::Linear;
    // La visibilidad del icono de grafo la decide `layoutParts` (WS-209 a). WS-225 (a2): el nombre es el botón de
    // edición.
    name_.setTitle(ws("Abrir ") + juce::String::fromUTF8(view_.name.c_str()));
    graph_.setAccessibleName(graph ? ws("Abrir en la vista Cadena (") +
                                         juce::String::fromUTF8(view_.shapeReason.c_str()) + ")"
                                   : ws("Abrir en la vista Cadena"));
    refreshFooterText();
    // WS-219 (c, 6A): escuchando la entrada, el nombre accesible de la tira lo dice
    setTitle(ws("Canal ") + juce::String(position_ + 1) + ": " + juce::String::fromUTF8(view_.name.c_str()) +
             ws(stripListenSuffix(view_)));
    zone_.setVisible(view_.active);

    if (channelChanged)
        zone_.setChannel(view_.id);
    if (structure)
        layoutParts();
    if (headerChanged)
        repaint(0, 0, getWidth(), metrics().channelBar + metrics().ctl + metrics().stripPad);
    if (listenChanged)
        repaint();
}

void ChannelColumn::setDevicePorts(int inputs, int outputs)
{
    if (inputs == deviceInputs_ && outputs == deviceOutputs_)
        return;
    deviceInputs_ = inputs;
    deviceOutputs_ = outputs;
    refreshFooterText();
    repaint(0, 0, getWidth(), metrics().channelBar + metrics().ctl + metrics().stripPad);
}

void ChannelColumn::handleChange(const RackChange& change)
{
    zone_.handleChange(change);
}

void ChannelColumn::setMeters(const ChannelMeters& meters)
{
    const auto now = nowMs();
    inMeter_.setLevels(meters.in);
    outMeter_.setLevels(meters.out);
    if (inHold_.update(meters.in.peakDb, now))
    {
        inMeter_.setHoldDb(inHold_.holdDb());
        inMeter_.setClip(inHold_.clip());
    }
    if (outHold_.update(meters.out.peakDb, now))
    {
        outMeter_.setHoldDb(outHold_.holdDb());
        outMeter_.setClip(outHold_.clip());
    }
}

void ChannelColumn::resized()
{
    layoutParts();
}

void ChannelColumn::setRowListZone(int zone)
{
    if (rowZone_ == zone)
        return;
    rowZone_ = zone;
    layoutParts();
}

void ChannelColumn::refreshFooterText()
{
    if (getWidth() <= 0)
        return; // layoutParts lo repite con el ancho real
    const auto& m = metrics();
    const int pad = m.stripPad;
    const int inner = std::max(0, getWidth() - 2 * pad);
    const auto caption = font(TypeRole::Caption);
    const auto& st = source_.state();
    const auto full = stripRoute(st, view_, 64, deviceOutputs_);
    const std::string key = full.out + "|" + full.sends + "|" + std::to_string(inner) + "|" +
                            std::to_string(static_cast<int>(caption.getHeight() * 10.0f)) + "|" +
                            std::to_string(m.ctl) + (view_.active ? "|1" : "|0");
    if (key == footerKey_)
    {
        placeFooter();
        return;
    }
    footerKey_ = key;
    const auto measure = [&](const std::string& text)
    { return textWidth(caption, juce::String::fromUTF8(text.c_str())); };
    const auto layout = footerLayout(st, view_, deviceOutputs_, inner, m.ctl, m.cardGap, m.gap + 1, measure);
    routeW_ = layout.routeW;
    sendsW_ = layout.sendsW;
    const auto outText = juce::String::fromUTF8(layout.out.c_str());
    route_.setText(outText, layout.outMissing);
    // El lector de pantalla y la ayuda dicen el texto entero aunque la celda lo haya acortado.
    route_.setTitle(ws("Salida del canal: ") + juce::String::fromUTF8(layout.outFull.c_str()) +
                    ws(". Toca para elegir otra"));
    sends_.setText(juce::String::fromUTF8(layout.sends.c_str()));
    sends_.setTitle(ws("Envíos del canal: ") + juce::String::fromUTF8(layout.sendsFull.c_str()) +
                    ws(". Toca para editarlos en la Cadena"));
    placeFooter();
}

void ChannelColumn::placeFooter()
{
    const bool active = view_.active;
    const bool hasSends = active && sendsW_ > 0;
    route_.setVisible(active);
    sends_.setVisible(hasSends);
    if (!active || footerY_ < 0)
        return;
    const auto& m = metrics();
    const int pad = m.stripPad;
    route_.setBounds(pad, footerY_, routeW_, m.cardCompact);
    if (hasSends)
        sends_.setBounds(pad + routeW_ + m.cardGap, footerY_, sendsW_, m.cardCompact);
}

void ChannelColumn::layoutParts()
{
    const auto& m = metrics();
    const int w = getWidth();
    if (w <= 0 || getHeight() <= 0)
        return;
    const int pad = m.stripPad;
    const int inner = std::max(0, w - 2 * pad);
    const int hc = windowContext();
    const int faderBase = faderHeight(m, hc);
    const int zoneH = cardZoneHeight(m, hc); // presupuesto `Z` de las tarjetas (WS-143: lo que sobra pasa al fader)
    const int ctl = m.ctl;

    // Cabecera (WS-180 c): el bloque inverso del número ocupa de arriba abajo la cabecera, que mide lo mismo que antes
    // (`channelBar + ctl + stripPad`: el alto reservado a la zona de plugins no cambia). «⋯» y el icono de grafo siguen
    // en su sitio (`channelBar`, `ctl` x `ctl`).
    int y = m.channelBar;
    headerH_ = m.channelBar + ctl + pad;
    const bool touch = density() == Density::Touch;
    const auto numberFont = consoleFont(ConsoleRole::ChannelNumber);
    // Táctil: el bloque se estrecha a lo que deja legible una cifra de dos dígitos, para que el nombre no tenga menos
    // sitio que antes del rediseño (`legacyTitleLeft`).
    const int numW =
        headerNumberWidth(m, touch, textWidth(numberFont, juce::String(position_ + 1)), textWidth(numberFont, "00"));
    badge_ = {0, 0, numW, headerH_ - 1};
    const int titleLeft = headerTitleLeft(m, touch, numW);
    // WS-209 (a): «⋯» siempre; el icono de grafo sólo si el título conserva al menos `ctl` px (`stripHeaderButtons`).
    // WS-225 (a2): ya no hay botón de acceso rápido; el nombre (todo el título) es el botón.
    const auto buttons = stripHeaderButtons(w, pad, ctl, titleLeft, view_.active, view_.shape != ChannelShape::Linear);
    menu_.setBounds(w - pad - ctl, y, ctl, ctl);
    int titleRight = menu_.getX() - 4;
    graph_.setVisible(buttons.graph);
    if (buttons.graph)
    {
        graph_.setBounds(titleRight - ctl, y, ctl, ctl);
        titleRight = graph_.getX() - 4;
    }
    titleArea_ = {titleLeft, 0, std::max(0, titleRight - titleLeft), headerH_ - 1};
    name_.setVisible(view_.active); // un canal inactivo (fuera de la edición) no se edita
    name_.setBounds(titleArea_);
    y += ctl + pad;

    // WS-205: pie fijo de la tira, siempre en un canal activo: UNA fila con la ruta («→ Sal 1-2») a la izquierda y los
    // envíos a buses a la derecha. Sale del presupuesto de las tarjetas (`Z`), no del fader: «+N más» cubre el
    // desbordamiento. `minRowHeight` ya la cuenta.
    const bool active = view_.active;
    const int footerH = stripFooterHeight(m, active ? 1 : 0);

    // Zona de tarjetas. El contexto sólo se reaplica si cambió (reconstruye las tarjetas).
    zoneTop_ = y;
    const std::array<int, 3> key{hc, inner, footerH};
    if (key != zoneKey_)
    {
        zoneKey_ = key;
        zone_.setFooterReserve(footerH);
        zone_.setWindowContext(hc, inner);
    }
    refreshFooterText();
    // «Añadir» en el hueco que dejan las tarjetas. La zona sólo ocupa lo que usan sus tarjetas (el resto de `Z` queda
    // libre para esa fila y el pie, y no se solapa con ellos).
    const auto& sl = zone_.stripLayout();
    zone_.setBounds(pad, y, inner, sl.usedHeight);
    const int rowY = y + sl.usedHeight + (sl.usedHeight > 0 ? m.cardGap : 0);
    const int rest = zoneH - footerH - sl.usedHeight - (sl.usedHeight > 0 ? m.cardGap : 0);
    const bool room = active && sl.hidden == 0;
    const auto& st = source_.state();
    const bool limit = !canAddOne(st.limits.pluginInstances, st.usage.pluginInstances.used);
    const bool showAdd = room && !showMode_ && view_.shape == ChannelShape::Linear && rest >= m.cardCompact;
    add_.setVisible(showAdd);
    if (showAdd)
    {
        add_.setText(limit ? ws("Límite de Free: ") + juce::String(st.limits.pluginInstances) + " plugins"
                           : ws("Añadir plugin"));
        add_.setBounds(pad, rowY, inner, m.cardCompact);
    }
    // WS-143: la zona ocupa sus tarjetas, «Añadir plugin» y el pie; el resto de `Z` es del fader y los medidores (sin
    // hueco muerto entre la lista y los medidores). La altura total de la tira no cambia.
    // Canal inactivo: sólo el aviso «Canal inactivo (límite de Free)» (dos líneas de `caption`, como lo pinta `paint`).
    const int content = active ? zoneContentHeight(m, sl.usedHeight, false, showAdd) + footerH
                               : std::max(2 * lineOf(TypeRole::Caption), m.ctl);
    const bool contentChanged = content != contentH_ || zoneH != zoneBudget_ || faderBase != faderBase_;
    contentH_ = content;
    zoneBudget_ = zoneH;
    faderBase_ = faderBase;
    // Con fila (WS-143): la zona de lista es la de la tira más llena de la fila, no la propia.
    const auto split = splitColumnHeight(zoneH, std::max(content, rowZone_), faderBase);
    zoneHeight_ = split.content;
    if (!active) // la zona está oculta: que sus límites no pisen los medidores que suben
        zone_.setBounds(pad, y, inner, split.content);
    // El pie se ancla al fondo de la zona: todas las tiras de la fila lo tienen a la misma altura.
    footerY_ = active ? std::max(y, y + split.content - footerH) + m.cardGap : -1;
    placeFooter();
    const int faderH = split.fader;
    y += split.content + pad;

    // Medidores y fader.
    const int bandH = m.valueLine + faderH;
    const int mw = std::max(m.meterWidth, std::max(inMeter_.preferredWidth(), outMeter_.preferredWidth()));
    inMeter_.setBounds(pad, y, mw, bandH);
    outMeter_.setBounds(pad + mw + 4, y, mw, bandH);
    const int metersRight = pad + 2 * mw + 4 + m.gap;
    // WS-180 (c): el fader ocupa todo el ancho que dejan los medidores (la lectura de 24 px necesita sitio); él centra
    // el tirador y pinta la escala a su derecha. Toda su superficie es zona de agarre.
    const int minF = fader_.minWidth();
    fader_.setBounds(metersRight, y, std::max(minF, w - pad - metersRight), bandH);
    y += bandH + m.gap;

    // M / S / B.
    const int bgap = buttonGapFor(m, inner); // WS-146: en una tira Táctil estrecha el hueco baja para mantener 56 px
    const int bw = std::max(1, (inner - 2 * bgap) / 3);
    int x = pad;
    for (auto* t : {&mute_, &solo_, &bypass_})
    {
        t->setBounds(x, y, bw, ctl);
        x += bw + bgap;
    }
    repaint();
    if (contentChanged && onContentChanged)
        onContentChanged(); // la fila reparte de nuevo (al final: la llamada puede volver a maquetar esta tira)
}

void ChannelColumn::setPreview(const ColumnPreview& preview)
{
    if (preview == preview_)
        return;
    preview_ = preview;
    repaint();
}

// WS-219 (c, 6A; sustituye a la franja por decisión del proyecto del 2026-11-17): escuchando la entrada, la segunda
// línea de la cabecera dice «ESCUCHANDO ENTRADA» (o «ESCUCHANDO» si no cabe) y la tira lleva un borde de acento por
// dentro.
NameFit ChannelColumn::nameFit() const
{
    const auto token = consoleToken(ConsoleRole::ChannelName, density(), textScale());
    const float maxSize = static_cast<float>(token.emPx);
    const int arrowW = view_.active ? nameArrowWidth() : 0;
    const int available = std::max(0, titleArea_.getWidth() - arrowW);
    const auto name = juce::String::fromUTF8(view_.name.c_str());
    return stripNameFit(available, maxSize, kStripNameMinSize,
                        [&](float size) { return textWidth(nameFontAt(size), name); });
}

juce::Font ChannelColumn::nameFontAt(float emPx) const
{
    const auto token = consoleToken(ConsoleRole::ChannelName, density(), textScale());
    auto f = FontRegistry::instance().fontForEm(emPx, token.strong, token.mono);
    if (token.trackingEm != 0.0f)
        f = f.withExtraKerningFactor(token.trackingEm);
    return f;
}

int ChannelColumn::nameArrowWidth() const
{
    return textWidth(consoleFont(ConsoleRole::ChannelName), ws("\xE2\x80\xBA")) + 6;
}

juce::String ChannelColumn::listenCaptionText() const
{
    if (!stripListening(view_))
        return {};
    const auto font = consoleFont(ConsoleRole::Caption);
    return ws(stripListenText(titleArea_.getWidth(), [&](const std::string& s) { return textWidth(font, ws(s)); }));
}

// WS-081: puntos ámbar de la vista previa del recall, encima de los hijos. Punto con aro claro: se ve sobre cualquier
// fondo y no depende sólo del color (el aro y la forma lo distinguen de un estado).
void ChannelColumn::paintOverChildren(juce::Graphics& g)
{
    if (stripListening(view_)) // borde de acento de 2 px por dentro del rectángulo: no mueve nada ni toca el ratón
    {
        g.setColour(colour(tokens().accent));
        g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(1.0f), static_cast<float>(metrics().radiusStrip),
                               2.0f);
    }
    if (!preview_.any())
        return;
    const auto& t = tokens();
    const float r = static_cast<float>(std::max(5, metrics().ctl / 7));
    const auto dot = [&](juce::Point<int> corner)
    {
        const auto c = corner.toFloat();
        g.setColour(colour(t.onAccent));
        g.fillEllipse(c.x - r - 1.5f, c.y - r - 1.5f, 2 * r + 3.0f, 2 * r + 3.0f);
        g.setColour(colour(t.bypass));
        g.fillEllipse(c.x - r, c.y - r, 2 * r, 2 * r);
    };
    const int ri = static_cast<int>(r);
    for (const auto plugin : preview_.slots)
    {
        auto b = slotBounds(plugin);
        if (b.isEmpty())
        {
            // La tarjeta está en «+N más»: el punto va en esa tarjeta.
            if (auto* more = zone_.moreCard())
                b = more->getBounds().translated(zone_.getX(), zone_.getY());
        }
        if (!b.isEmpty())
            dot({b.getRight() - ri - 3, b.getY() + ri + 3});
    }
    if (preview_.sends)
    {
        const auto b = sends_.isVisible() ? sends_.getBounds() : menu_.getBounds();
        dot({b.getRight() - ri - 3, b.getBottom() - ri - 3});
    }
    if (preview_.trim)
        dot({fader_.getRight() - ri, fader_.getY() + ri});
    if (preview_.mute)
        dot({mute_.getRight() - ri - 3, mute_.getY() + ri + 3});
}

void ChannelColumn::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto& m = metrics();
    const auto bounds = getLocalBounds().toFloat();
    const float radius = static_cast<float>(m.radiusStrip);

    g.setColour(colour(t.surface));
    g.fillRoundedRectangle(bounds, radius);

    // Cabecera «Consola» (WS-180 c): banda `surface2` con filete inferior y, a la izquierda, el número en bloque
    // inverso (fondo del color del canal con tinta #111; sin color, `fg` con tinta `bg`; canal inactivo, `surface3` con
    // `fg3`). Recortada por el borde redondeado de la tira.
    const bool coloured = view_.colourArgb != 0;
    const std::uint32_t blockFill = !view_.active ? t.surface3 : (coloured ? view_.colourArgb : t.fg);
    const std::uint32_t blockInk = !view_.active ? t.fg3 : (coloured ? kFillInk : t.bg);
    {
        juce::Graphics::ScopedSaveState state(g);
        juce::Path clip;
        clip.addRoundedRectangle(bounds, radius);
        g.reduceClipRegion(clip);
        g.setColour(colour(t.surface2));
        g.fillRect(0, 0, getWidth(), headerH_);
        g.setColour(colour(t.line));
        g.fillRect(0, headerH_ - 1, getWidth(), 1);
        g.setColour(colour(blockFill));
        g.fillRect(badge_);
    }
    if (finish().cardBorderPx > 0) // Estudio: sin borde, la capa se distingue por el tono
    {
        const float w = static_cast<float>(finish().cardBorderPx);
        g.setColour(colour(w >= 2.0f ? t.lineStrong : t.line));
        g.drawRoundedRectangle(bounds.reduced(w * 0.5f), radius, w);
    }

    g.setColour(colour(blockInk));
    g.setFont(consoleFont(ConsoleRole::ChannelNumber)); // 24 px mono
    g.drawText(juce::String(position_ + 1), badge_, juce::Justification::centred, false);

    // Nombre (19 px) y, debajo, entrada y tipo (12 px).
    const juce::String name = juce::String::fromUTF8(view_.name.c_str());
    const bool graph = view_.shape != ChannelShape::Linear;
    const juce::String origin =
        graph ? ws("Cadena · ") + juce::String::fromUTF8(view_.shapeReason.c_str())
              : juce::String::fromUTF8(stripOriginCaption(view_, deviceInputs_, deviceOutputs_).c_str()); // WS-196
    const int nameH = lineHeightForEm(consoleToken(ConsoleRole::ChannelName, density(), textScale()).emPx);
    const int captionH = lineHeightForEm(consoleToken(ConsoleRole::Caption, density(), textScale()).emPx);
    auto title = titleArea_;
    g.setColour(colour(t.fg));
    g.setFont(consoleFont(ConsoleRole::ChannelName));
    if (title.getHeight() >= nameH + captionH)
    {
        const int top = title.getY() + (title.getHeight() - nameH - captionH) / 2;
        // WS-225 (a2): el nombre es el botón de edición; lleva una flecha «›» de acento tras el texto (en un canal
        // activo).
        const int arrowW = view_.active ? nameArrowWidth() : 0;
        const int nameW = std::max(0, title.getWidth() - arrowW);
        // Si el nombre no cabe a su tamaño, la letra se reduce paso a paso hasta 13 px antes de cortarlo con «…».
        const auto fit = nameFit();
        const auto nameFont = nameFontAt(fit.size);
        g.setFont(nameFont);
        g.drawText(name, title.getX(), top, nameW, nameH, juce::Justification::centredLeft, true);
        if (view_.active && nameW > 0)
        {
            const int textW = std::min(nameW, textWidth(nameFont, name));
            g.setColour(colour(t.accent));
            g.drawText(ws("\xE2\x80\xBA"), title.getX() + textW + 3, top, arrowW - 3, nameH,
                       juce::Justification::centredLeft, false);
            g.setColour(colour(t.fg));
        }
        const auto listening = listenCaptionText(); // vacío: sin escucha o ni «ESCUCHANDO» cabe (texto normal)
        g.setColour(colour(listening.isEmpty() ? t.fg3 : t.accent));
        g.setFont(consoleFont(ConsoleRole::Caption));
        g.drawText(listening.isEmpty() ? origin : listening, title.getX(), top + nameH, title.getWidth(), captionH,
                   juce::Justification::centredLeft, true);
    }
    else
        g.drawText(name, title, juce::Justification::centredLeft, true);

    if (!view_.active)
    {
        g.setColour(colour(t.fg3));
        g.setFont(consoleFont(ConsoleRole::Caption));
        g.drawFittedText(ws("Canal inactivo (límite de Free)"),
                         {zone_.getX(), zone_.getY(), zone_.getWidth(), std::max(captionH * 2, m.ctl)},
                         juce::Justification::topLeft, 2);
    }
}

// ---- Menú del slot -------------------------------------------------------------------------------------------------
void ChannelColumn::showSlotMenu(PluginId plugin, juce::Component* target)
{
    const auto it =
        std::find_if(view_.slots.begin(), view_.slots.end(), [plugin](const SlotView& s) { return s.id == plugin; });
    if (it == view_.slots.end())
        return;
    const int index = static_cast<int>(it - view_.slots.begin());
    const int count = static_cast<int>(view_.slots.size());
    const bool bypass = it->bypass;
    const bool lock = locked();
    const bool pinned = std::any_of(zone_.slots().begin(), zone_.slots().end(),
                                    [plugin](const SlotView& s) { return s.id == plugin && s.pinned; });

    const auto dim = colour(tokens().fg3);
    juce::PopupMenu menu;
    menu.setLookAndFeel(&getLookAndFeel());
    juce::PopupMenu moveMenu, copyMenu;
    moveMenu.setLookAndFeel(&getLookAndFeel());
    copyMenu.setLookAndFeel(&getLookAndFeel());
    for (std::size_t i = 0; i < targets_.size(); ++i)
    {
        juce::PopupMenu::Item moveItem(targets_[i].second), copyItem(targets_[i].second);
        moveItem.setID(kMenuMoveBase + static_cast<int>(i)).setEnabled(true);
        copyItem.setID(kMenuCopyBase + static_cast<int>(i)).setEnabled(true);
        if (lock)
        {
            moveItem.setColour(dim);
            copyItem.setColour(dim);
        }
        moveMenu.addItem(moveItem);
        copyMenu.addItem(copyItem);
    }
    for (const auto& e : slotMenuEntries(bypass, lock, it->keyKnown))
    {
        if (e.separator)
            menu.addSeparator();
        else if (e.submenu)
            menu.addSubMenu(e.text, e.id == kMenuMoveToChannel ? moveMenu : copyMenu, !targets_.empty());
        else
        {
            const bool movable = (e.id == kMenuUp && index > 0) || (e.id == kMenuDown && index + 1 < count);
            juce::PopupMenu::Item item(e.text);
            item.setID(e.id).setEnabled((e.id != kMenuUp && e.id != kMenuDown) || movable || lock);
            if (e.dimmed)
                item.setColour(dim);
            menu.addItem(item);
        }
    }
    if (uiPrefs_ != nullptr)
    {
        menu.addSeparator();
        menu.addItem(kMenuPin, pinned ? ws("Soltar de la tira") : ws("Fijar en la tira"));
    }

    if (undoText)
        if (const auto text = undoText(); !text.empty())
        {
            menu.addSeparator();
            menu.addItem(kMenuUndo, ws(text.c_str()));
        }

    juce::Component::SafePointer<ChannelColumn> safe(this);
    showMenuPanicSafe(std::move(menu), juce::PopupMenu::Options().withTargetComponent(target).withMinimumWidth(220),
                      [safe, plugin, pinned](int result)
                      {
                          if (safe == nullptr || result == 0)
                              return;
                          if (result == kMenuUndo)
                          {
                              if (safe->onUndo)
                                  safe->onUndo();
                              return;
                          }
                          if (result == kMenuPin)
                          {
                              safe->zone_.setPinned(plugin, !pinned);
                              return;
                          }
                          if (!safe->onChoice)
                              return;
                          SlotChoice c;
                          if (result >= kMenuCopyBase)
                          {
                              c.action = SlotAction::CopyToChannel;
                              c.target = safe->targets_[static_cast<std::size_t>(result - kMenuCopyBase)].first;
                          }
                          else if (result >= kMenuMoveBase)
                          {
                              c.action = SlotAction::MoveToChannel;
                              c.target = safe->targets_[static_cast<std::size_t>(result - kMenuMoveBase)].first;
                          }
                          else
                          {
                              switch (result)
                              {
                              case kMenuOpen:
                                  c.action = SlotAction::Open;
                                  break;
                              case kMenuBypass:
                                  c.action = SlotAction::ToggleBypass;
                                  break;
                              case kMenuUp:
                                  c.action = SlotAction::MoveUp;
                                  break;
                              case kMenuDown:
                                  c.action = SlotAction::MoveDown;
                                  break;
                              case kMenuReplace:
                                  c.action = SlotAction::Replace;
                                  break;
                              case kMenuRemove:
                                  c.action = SlotAction::Remove;
                                  break;
                              case kMenuKeyFrom:
                                  c.action = SlotAction::KeyFrom;
                                  break;
                              default:
                                  return;
                              }
                          }
                          safe->onChoice(plugin, c);
                      });
}

// ---- WS-076: soltar en la tira fuera de las tarjetas = al final de la cadena
// -----------------------------------------
bool ChannelColumn::isInterestedInDragSource(const SourceDetails& details)
{
    return CardZone::isAcceptedDrag(details.description); // WS-078: también las tarjetas de la biblioteca
}

void ChannelColumn::itemDragEnter(const SourceDetails& details)
{
    zone_.dragOverY(details.description, zone_.getHeight() + 100000);
}

void ChannelColumn::itemDragMove(const SourceDetails& details)
{
    zone_.dragOverY(details.description, zone_.getHeight() + 100000);
}

void ChannelColumn::itemDragExit(const SourceDetails&)
{
    zone_.dragExit();
}

void ChannelColumn::itemDropped(const SourceDetails& details)
{
    zone_.dropAtY(details.description, zone_.getHeight() + 100000);
}
} // namespace backlinedsp::ui
