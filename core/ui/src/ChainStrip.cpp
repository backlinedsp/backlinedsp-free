#include "backlinedsp/ui/ChainStrip.h"

#include "backlinedsp/ui/DesignText.h"
#include "backlinedsp/ui/PanicMenu.h"
#include "backlinedsp/ui/Tr.h"

#include <algorithm>

namespace backlinedsp::ui
{
namespace
{
juce::String latencyText(float ms)
{
    return juce::String::fromUTF8(formatMsValueText(static_cast<double>(ms)).c_str()); // WS-140
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// SlotComponent
// ---------------------------------------------------------------------------------------------------------------------
SlotComponent::SlotComponent()
{
    more_.setText(juce::String::fromUTF8("\xe2\x8b\xaf"));
    more_.setTitle(tr("app.chain.slot.more"));
    addAndMakeVisible(bypass_);
    addAndMakeVisible(more_);
    setWantsKeyboardFocus(true);

    bypass_.onToggle = [this](bool on)
    {
        if (onBypass)
            onBypass(view_.id, !view_.bypass); // WS-220 (b): sobre el guardado, no sobre lo pintado (`on`)
    };
    more_.onClick = [this]
    {
        if (onMenuRequested)
            onMenuRequested(*this);
    };
}

void SlotComponent::styleChanged()
{
    bypass_.setStyle(theme(), density());
    more_.setStyle(theme(), density());
    resized();
}

void SlotComponent::setView(const SlotView& view, int index, int count)
{
    const bool same = view == view_ && index == index_ && count == count_;
    view_ = view;
    index_ = index;
    count_ = count;
    if (same)
        return;
    bypass_.setActive(view_.shownBypass()); // WS-220 (b): se pinta el efectivo
    const juce::String name = juce::String::fromUTF8(view_.label.c_str());
    bypass_.setTitle(tr("app.chain.slot.bypassOf", {{"name", name.toStdString()}}));
    setTitle(tr("app.chain.slot.title", {{"n", std::to_string(index_ + 1)}, {"name", name.toStdString()}}));
    const std::string latency = latencyText(view_.latencyMs).toStdString();
    // Frases completas (X5): una plantilla por combinación de «bypass activo» y «fuera del límite».
    const bool shownBypass = view_.shownBypass();
    const char* descKey = shownBypass ? (view_.active ? "app.chain.slot.desc.bypass" : "app.chain.slot.desc.bypassOut")
                                      : (view_.active ? nullptr : "app.chain.slot.desc.out");
    setDescription(descKey != nullptr ? tr(descKey, {{"latency", latency}}) : latencyText(view_.latencyMs));
    repaint();
}

void SlotComponent::resized()
{
    const int h = getHeight();
    const int btn = std::min(h, getWidth() / 3);
    bypass_.setBounds(0, 0, btn, h);
    more_.setBounds(getWidth() - btn, 0, btn, h);
}

void SlotComponent::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto bounds = getLocalBounds().toFloat().reduced(1.0f);
    const float radius = static_cast<float>(spacing::cornerRadius);

    g.setColour(view_.active ? t.surface() : t.stateFill(ControlState::Disabled));
    g.fillRoundedRectangle(bounds, radius);
    g.setColour(t.outline());
    g.drawRoundedRectangle(bounds, radius, 1.0f);
    if (hasKeyboardFocus(false)) // WS-141: foco = anillo azul
        t.paintFocusRing(g, bounds, radius);

    const int bw = bypass_.getWidth();
    const auto text =
        getLocalBounds().withTrimmedLeft(bw + spacing::xs).withTrimmedRight(more_.getWidth() + spacing::xs);
    const bool twoLines = getHeight() >= 40;
    const int lineH = twoLines ? getHeight() / 2 : getHeight();

    g.setColour(view_.active ? t.textPrimary() : t.textSecondary());
    g.setFont(t.uiFont(density(), view_.active && !view_.shownBypass()));
    g.drawFittedText(juce::String::fromUTF8(view_.label.c_str()), text.withHeight(lineH),
                     juce::Justification::centredLeft, 1);

    if (twoLines)
    {
        // Segunda línea: estado en texto (no sólo color) + formato + latencia.
        juce::String detail;
        if (!view_.active)
            detail = tr("app.chain.slot.outOfLimit");
        else if (view_.shownBypass())
            detail = tr("app.chain.slot.bypassLabel");
        else
            detail = juce::String(view_.format);
        if (view_.active && !view_.shownBypass())
            detail = tr("app.chain.slot.formatLatency",
                        {{"format", view_.format}, {"latency", latencyText(view_.latencyMs).toStdString()}});
        auto detailArea = text.withTrimmedTop(lineH);
        if (!view_.scBadge.empty())
        {
            // WS-044: insignia "SC <- chN" (con flecha) del plugin que recibe una key; en color de selección y negrita.
            const auto badge = juce::String::fromUTF8(view_.scBadge.c_str());
            const auto font = t.uiFont(density(), true);
            const int bw2 = juce::jmin(juce::GlyphArrangement::getStringWidthInt(font, badge) + spacing::s,
                                       detailArea.getWidth() * 2 / 3);
            g.setColour(t.selection());
            g.setFont(font);
            g.drawFittedText(badge, detailArea.removeFromLeft(bw2), juce::Justification::centredLeft, 1);
        }
        g.setColour(t.textSecondary());
        g.setFont(t.uiFont(density())); // WS-141: formato y latencia en una frase
        g.drawFittedText(detail, detailArea, juce::Justification::centredLeft, 1);
    }
}

void SlotComponent::mouseDown(const juce::MouseEvent& e)
{
    gestureConsumed_ = false;
    if (e.mods.isPopupMenu()) // clic derecho: atajo, nunca la única vía
    {
        gestureConsumed_ = true;
        if (onMenuRequested)
            onMenuRequested(*this);
        return;
    }
    pressed_ = true;
    startTimer(longPressMs);
}

void SlotComponent::mouseDrag(const juce::MouseEvent& e)
{
    if (!pressed_ || gestureConsumed_ || e.getDistanceFromDragStart() < dragThresholdPx)
        return;
    gestureConsumed_ = true;
    stopTimer();
    if (onDragStarted)
        onDragStarted(*this, e);
}

void SlotComponent::mouseUp(const juce::MouseEvent& e)
{
    stopTimer();
    const bool tap = pressed_ && !gestureConsumed_ && getLocalBounds().contains(e.getPosition());
    pressed_ = false;
    if (tap && onOpen)
        onOpen(view_.id);
}

bool SlotComponent::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        if (onOpen)
            onOpen(view_.id);
        return true;
    }
    if (key == juce::KeyPress::F10Key && key.getModifiers().isShiftDown()) // tecla de menú contextual de escritorio
    {
        if (onMenuRequested)
            onMenuRequested(*this);
        return true;
    }
    return false;
}

void SlotComponent::timerCallback()
{
    stopTimer();
    if (!pressed_ || gestureConsumed_)
        return;
    gestureConsumed_ = true; // pulsación larga -> menú
    if (onMenuRequested)
        onMenuRequested(*this);
}

std::unique_ptr<juce::AccessibilityHandler> SlotComponent::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(*this, juce::AccessibilityRole::button,
                                                        juce::AccessibilityActions()
                                                            .addAction(juce::AccessibilityActionType::press,
                                                                       [this]
                                                                       {
                                                                           if (onOpen)
                                                                               onOpen(view_.id);
                                                                       })
                                                            .addAction(juce::AccessibilityActionType::showMenu,
                                                                       [this]
                                                                       {
                                                                           if (onMenuRequested)
                                                                               onMenuRequested(*this);
                                                                       }));
}

// ---------------------------------------------------------------------------------------------------------------------
// ChainStrip
// ---------------------------------------------------------------------------------------------------------------------
ChainStrip::ChainStrip()
{
    add_.setText("(+)");
    add_.setTitle(tr("app.rack.strip.addPlugin"));
    addAndMakeVisible(add_);
    add_.onClick = [this]
    {
        if (locked_)
        {
            if (onStatus)
                onStatus(lockMessage(), NoticeClass::CommandError);
            return;
        }
        if (onAddRequested)
            onAddRequested();
    };
    setTitle(tr("app.chain.strip.title"));
}

void ChainStrip::styleChanged()
{
    add_.setStyle(theme(), density());
    for (auto& s : slotComponents_)
        s->setStyle(theme(), density());
    resized();
}

int ChainStrip::preferredHeight() const
{
    return chainHeight(static_cast<int>(slots_.size()), rowHeight(), metricsFor(density()).gap,
                       static_cast<int>(sends_.size()));
}

std::string ChainStrip::lockMessage() const
{
    return lockReason_.empty() ? describeResult(CommandResult::Locked) : lockReason_;
}

void ChainStrip::setSends(const std::vector<SendLine>& sends)
{
    if (sends == sends_)
        return;
    sends_ = sends;
    resized();
    repaint();
}

void ChainStrip::paint(juce::Graphics& g)
{
    // Filas de envío (WS-044): "-> Bus FX" o "-> SC Comp (ch3)", con la toma a la derecha. Sólo lectura.
    const auto& t = theme();
    const int pitch = rowPitch();
    for (std::size_t i = 0; i < sends_.size(); ++i)
    {
        const juce::Rectangle<int> r(0, (static_cast<int>(slots_.size()) + 1 + static_cast<int>(i)) * pitch, getWidth(),
                                     rowHeight());
        const auto b = r.toFloat().reduced(1.0f);
        g.setColour(t.surfaceRaised());
        g.fillRoundedRectangle(b, static_cast<float>(spacing::cornerRadius));
        g.setColour(t.outline());
        g.drawRoundedRectangle(b, static_cast<float>(spacing::cornerRadius), 1.0f);
        auto inner = r.reduced(spacing::s, 0);
        const auto tap = tr(sends_[i].pre ? "app.chain.send.pre" : "app.chain.send.post");
        g.setColour(t.textSecondary());
        g.setFont(t.uiFont(density())); // WS-141: «pre»/«post» es una palabra
        g.drawFittedText(
            tap,
            inner.removeFromRight(juce::GlyphArrangement::getStringWidthInt(t.uiFont(density()), tap) + spacing::s),
            juce::Justification::centredRight, 1);
        g.setColour(t.textPrimary());
        g.setFont(t.uiFont(density()));
        g.drawFittedText(juce::String::fromUTF8(sends_[i].text.c_str()), inner, juce::Justification::centredLeft, 1);
    }
}

void ChainStrip::mouseUp(const juce::MouseEvent& e)
{
    const int pitch = rowPitch();
    const int first = (static_cast<int>(slots_.size()) + 1) * pitch;
    if (!sends_.empty() && e.getPosition().y >= first && getLocalBounds().contains(e.getPosition()) && onSendTapped)
        onSendTapped();
}

void ChainStrip::setTargets(std::vector<std::pair<ChannelId, juce::String>> targets)
{
    targets_ = std::move(targets);
}

void ChainStrip::setLocked(bool locked, const std::string& reason)
{
    locked_ = locked;
    lockReason_ = reason;
    add_.setAlpha(locked ? 0.45f : 1.0f); // atenuado; al tocarlo explica el bloqueo
}

juce::Rectangle<int> ChainStrip::slotBounds(PluginId plugin) const
{
    for (std::size_t i = 0; i < slots_.size(); ++i)
        if (slots_[i].id == plugin)
            return {0, static_cast<int>(i) * rowPitch(), getWidth(), rowHeight()};
    return {};
}

std::unique_ptr<SlotMenuPreview> ChainStrip::makeMenuPreview(PluginId plugin, int width) const
{
    for (const auto& s : slots_)
        if (s.id == plugin)
        {
            auto p = std::make_unique<SlotMenuPreview>(slotMenuEntries(s.bypass, locked_), width);
            p->setLookAndFeel(&getLookAndFeel());
            return p;
        }
    return nullptr;
}

std::vector<SlotMenuEntry> slotMenuEntries(bool bypass, bool locked, bool admitsKey)
{
    std::vector<SlotMenuEntry> e;
    const auto lock = [&](const char* key)
    {
        const auto text = tr(key);
        return locked ? tr("app.chain.menu.locked", {{"text", text.toStdString()}}) : text;
    };
    e.push_back({kMenuOpen, tr("app.chain.menu.open")});
    e.push_back({kMenuBypass, tr(bypass ? "app.chain.menu.unbypass" : "app.chain.bypass")});
    e.push_back({0, {}, true});
    e.push_back({kMenuUp, lock("app.chain.menu.moveUp"), false, false, locked});
    e.push_back({kMenuDown, lock("app.chain.menu.moveDown"), false, false, locked});
    e.push_back({kMenuMoveToChannel, lock("app.chain.menu.moveToChannel"), false, true, locked});
    e.push_back({kMenuCopyToChannel, lock("app.chain.menu.copyToChannel"), false, true, locked});
    e.push_back({kMenuReplace, lock("app.rack.drag.replace"), false, false, locked});
    if (admitsKey)
        e.push_back({kMenuKeyFrom, lock("app.chain.menu.keyFrom"), false, false, locked});
    e.push_back({0, {}, true});
    e.push_back({kMenuRemove, lock("app.chain.menu.remove"), false, false, locked});
    return e;
}

SlotMenuPreview::SlotMenuPreview(std::vector<SlotMenuEntry> entries, int width) : entries_(std::move(entries))
{
    setInterceptsMouseClicks(false, false);
    int total = 8;
    for (const auto& e : entries_)
    {
        int w = width, h = 0;
        getLookAndFeel().getIdealPopupMenuItemSize(e.text, e.separator, -1, w, h);
        heights_.push_back(h);
        total += h;
    }
    setSize(width, total);
}

void SlotMenuPreview::paint(juce::Graphics& g)
{
    auto& laf = getLookAndFeel();
    laf.drawPopupMenuBackground(g, getWidth(), getHeight());
    const auto dim = laf.findColour(juce::PopupMenu::textColourId)
                         .interpolatedWith(laf.findColour(juce::PopupMenu::backgroundColourId), 0.45f);
    int y = 4;
    for (std::size_t i = 0; i < entries_.size(); ++i)
    {
        const auto& e = entries_[i];
        const juce::Rectangle<int> area(0, y, getWidth(), heights_[i]);
        laf.drawPopupMenuItem(g, area, e.separator, true, false, false, e.submenu, e.text, {}, nullptr,
                              e.dimmed ? &dim : nullptr);
        y += heights_[i];
    }
}

void ChainStrip::setSlots(ChannelId channel, const std::vector<SlotView>& slots, bool channelActive)
{
    channel_ = channel;
    channelActive_ = channelActive;
    const bool sizeChanged = slots.size() != slots_.size();
    slots_ = slots;

    while (slotComponents_.size() > slots_.size())
        slotComponents_.pop_back();
    while (slotComponents_.size() < slots_.size())
    {
        auto s = std::make_unique<SlotComponent>();
        s->setStyle(theme(), density());
        s->onBypass = [this](PluginId id, bool on)
        {
            if (onBypass)
                onBypass(id, on);
        };
        s->onMenuRequested = [this](SlotComponent& c) { showMenu(c); };
        s->onDragStarted = [this](SlotComponent& c, const juce::MouseEvent& e) { beginDrag(c, e); };
        s->onOpen = [this](PluginId id)
        {
            if (onStatus)
                onStatus(i18n::tr("app.chain.slot.openPending", {{"id", toString(id)}}), NoticeClass::CommandError);
        };
        addAndMakeVisible(*s);
        slotComponents_.push_back(std::move(s));
    }
    for (std::size_t i = 0; i < slots_.size(); ++i)
        slotComponents_[i]->setView(slots_[i], static_cast<int>(i), static_cast<int>(slots_.size()));
    if (sizeChanged)
        resized();
}

void ChainStrip::resized()
{
    const int pitch = rowPitch();
    const int h = rowHeight();
    for (std::size_t i = 0; i < slotComponents_.size(); ++i)
        slotComponents_[i]->setBounds(0, static_cast<int>(i) * pitch, getWidth(), h);
    add_.setBounds(0, static_cast<int>(slotComponents_.size()) * pitch, getWidth(), h);
}

void ChainStrip::showMenu(SlotComponent& slot)
{
    const auto id = slot.view().id;
    const int index = slot.index();
    const int count = static_cast<int>(slots_.size());
    const bool bypass = slot.view().bypass;

    const auto dimColour = theme().textSecondary().withAlpha(0.8f);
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
        if (locked_)
        {
            moveItem.setColour(dimColour);
            copyItem.setColour(dimColour);
        }
        moveMenu.addItem(moveItem);
        copyMenu.addItem(copyItem);
    }
    for (const auto& e : slotMenuEntries(bypass, locked_))
    {
        if (e.separator)
            menu.addSeparator();
        else if (e.submenu)
            menu.addSubMenu(e.text, e.id == kMenuMoveToChannel ? moveMenu : copyMenu, !targets_.empty());
        else
        {
            const bool movable = (e.id == kMenuUp && index > 0) || (e.id == kMenuDown && index + 1 < count);
            juce::PopupMenu::Item item(e.text);
            // Mover arriba/abajo sin destino siguen sin poder usarse; el resto del bloqueo se explica al tocar.
            item.setID(e.id).setEnabled((e.id != kMenuUp && e.id != kMenuDown) || movable || locked_);
            if (e.dimmed)
                item.setColour(dimColour);
            menu.addItem(item);
        }
    }

    juce::Component::SafePointer<ChainStrip> safe(this);
    showMenuPanicSafe(std::move(menu), juce::PopupMenu::Options().withTargetComponent(slot).withMinimumWidth(220),
                      [safe, id, this](int result)
                      {
                          if (safe == nullptr || result == 0 || !onChoice)
                              return;
                          SlotChoice c;
                          if (result >= kMenuCopyBase)
                          {
                              c.action = SlotAction::CopyToChannel;
                              c.target = targets_[static_cast<std::size_t>(result - kMenuCopyBase)].first;
                          }
                          else if (result >= kMenuMoveBase)
                          {
                              c.action = SlotAction::MoveToChannel;
                              c.target = targets_[static_cast<std::size_t>(result - kMenuMoveBase)].first;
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
                              default:
                                  return;
                              }
                          }
                          onChoice(id, c);
                      });
}

juce::var ChainStrip::dragDescription(PluginId plugin, ChannelId from)
{
    return juce::var("slot:" + juce::String(static_cast<int>(plugin.value)) + ":" +
                     juce::String(static_cast<int>(from.value)));
}

bool ChainStrip::parseDescription(const SourceDetails& details, PluginId& plugin, ChannelId& from) const
{
    const auto parts = juce::StringArray::fromTokens(details.description.toString(), ":", "");
    if (parts.size() != 3 || parts[0] != "slot")
        return false;
    plugin = PluginId{static_cast<std::uint32_t>(parts[1].getIntValue())};
    from = ChannelId{static_cast<std::uint32_t>(parts[2].getIntValue())};
    return plugin.isValid();
}

void ChainStrip::beginDrag(SlotComponent& slot, const juce::MouseEvent&)
{
    if (locked_)
    {
        if (onStatus)
            onStatus(lockMessage(), NoticeClass::CommandError);
        return;
    }
    if (auto* container = juce::DragAndDropContainer::findParentDragContainerFor(this))
        container->startDragging(dragDescription(slot.view().id, channel_), &slot);
}

bool ChainStrip::isInterestedInDragSource(const SourceDetails& details)
{
    PluginId p;
    ChannelId c;
    return !locked_ && parseDescription(details, p, c);
}

void ChainStrip::itemDragEnter(const SourceDetails& details)
{
    itemDragMove(details);
}

void ChainStrip::itemDragMove(const SourceDetails& details)
{
    const int gap = gapIndexForY(details.localPosition.y, rowPitch(), static_cast<int>(slots_.size()));
    if (gap != dropGap_)
    {
        dropGap_ = gap;
        repaint();
    }
}

void ChainStrip::itemDragExit(const SourceDetails&)
{
    dropGap_ = -1;
    repaint();
}

void ChainStrip::itemDropped(const SourceDetails& details)
{
    PluginId plugin;
    ChannelId from;
    const int gap = gapIndexForY(details.localPosition.y, rowPitch(), static_cast<int>(slots_.size()));
    dropGap_ = -1;
    repaint();
    if (!parseDescription(details, plugin, from) || !onDrop)
        return;
    // Ctrl (Windows/Linux) o Cmd (macOS) al soltar = copiar; el menú ofrece también "Copiar al canal".
    onDrop(plugin, from, gap, juce::ModifierKeys::currentModifiers.isCommandDown());
}

void ChainStrip::paintOverChildren(juce::Graphics& g)
{
    if (dropGap_ < 0)
        return;
    // Línea de inserción: color de selección, 3 px, con un círculo en el extremo (no sólo color).
    const int y = dropGap_ * rowPitch() - metricsFor(density()).gap / 2;
    g.setColour(theme().selection());
    g.fillRect(0, y - 1, getWidth(), 3);
    g.fillEllipse(0.0f, static_cast<float>(y) - 4.0f, 8.0f, 8.0f);
}
} // namespace backlinedsp::ui
