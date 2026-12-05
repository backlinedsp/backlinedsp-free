#include "backlinedsp/ui/CardZone.h"

#include "backlinedsp/ui/PanicMenu.h"
#include "backlinedsp/ui/rack/KeyParamsLogic.h"
#include "backlinedsp/ui/rack/PluginLibraryState.h"

#include <algorithm>

namespace backlinedsp::ui
{
namespace
{
template <typename T> bool has(const std::vector<T>& list, const T& value)
{
    return std::find(list.begin(), list.end(), value) != list.end();
}
} // namespace

CardZone::CardZone(IRackSource& source) : source_(source), panel_(std::make_unique<MiniPanelView>(source))
{
    setWantsKeyboardFocus(false);
    setOpaque(false);
    panel_->onOpenAll = [this]
    {
        if (open_ && onOpenScreen)
            onOpenScreen(*open_);
    };
    panel_->onTouched = [this]
    {
        if (open_ && onTouched)
            onTouched(*open_);
    };
    panel_->onMore = [this]
    {
        // WS-180 (b): sin el «⋯» de la tarjeta, el «Más» del mini-panel es el botón visible del menú: abre el menú
        // completo de la tira (Quitar, Reemplazar, Mover…) si la tira lo da, y si no el reducido.
        if (!open_)
            return;
        if (onMenu)
            onMenu(*open_, panel_.get());
        else
            showDefaultMenu(*open_, panel_.get());
    };
    addChildComponent(more_);
    addChildComponent(*panel_);
}

CardZone::~CardZone()
{
    stopTimer();
}

std::int64_t CardZone::nowMs()
{
    return static_cast<std::int64_t>(juce::Time::getMillisecondCounter());
}

void CardZone::setChannel(ChannelId channel)
{
    channel_ = channel;
    open_.reset();
    rebuild();
}

void CardZone::setWindowContext(int clientHeight, int cardWidth)
{
    clientHeight_ = clientHeight;
    cardWidth_ = cardWidth;
    rebuild();
}

void CardZone::setFooterReserve(int reserve)
{
    reserve = std::max(reserve, 0);
    if (footerReserve_ == reserve)
        return;
    footerReserve_ = reserve;
    rebuild();
}

int CardZone::cardWidth() const
{
    return std::max(0, cardWidth_);
}

juce::Point<int> CardZone::zoneSize() const
{
    return {cardWidth(), std::max(0, cardZoneHeight(metrics(), clientHeight_) - footerReserve_)};
}

void CardZone::setPrefs(const LibraryPrefs* library, UiPrefs* ui)
{
    libraryPrefs_ = library;
    uiPrefs_ = ui;
    rebuild();
}

void CardZone::setFloating(const FloatingSet* floating)
{
    floating_ = floating;
}

void CardZone::setShowThumbnails(bool show)
{
    if (showThumbnails_ == show)
        return;
    showThumbnails_ = show;
    rebuild();
}

void CardZone::styleChanged()
{
    for (auto& [id, card] : cards_)
        card->setStyle(themeMode(), density(), textScale());
    more_.setStyle(themeMode(), density(), textScale());
    panel_->setStyle(themeMode(), density(), textScale());
    rebuild();
}

void CardZone::refresh()
{
    rebuild();
}

EditorKnowledge CardZone::editorKnowledge(const SlotView& slot)
{
    if (slot.missing || slot.instance != SlotInstance::Ready || !slot.active)
        return {}; // aún sin cargar o sin plugin: no se sabe (y el ojo ya sale atenuado por su estado)
    const auto it = editorCache_.find(slot.id.value);
    if (it != editorCache_.end() && it->second.uid == slot.uid)
        return {true, it->second.hasEditor};
    const auto detail = source_.pluginDetail(slot.id);
    if (!detail.known)
        return {};
    editorCache_[slot.id.value] = {slot.uid, detail.hasEditor};
    return {true, detail.hasEditor};
}

const SlotView* CardZone::slotOf(PluginId plugin) const
{
    const auto it = std::find_if(slots_.begin(), slots_.end(), [&](const SlotView& s) { return s.id == plugin; });
    return it == slots_.end() ? nullptr : &*it;
}

int CardZone::indexOf(PluginId plugin) const
{
    const auto it = std::find_if(slots_.begin(), slots_.end(), [&](const SlotView& s) { return s.id == plugin; });
    return it == slots_.end() ? -1 : static_cast<int>(it - slots_.begin());
}

PluginCardView* CardZone::cardFor(PluginId plugin)
{
    const auto it = cards_.find(plugin.value);
    return it == cards_.end() ? nullptr : it->second.get();
}

StripLayoutInput CardZone::layoutInput(std::optional<int> openIndex) const
{
    static thread_local std::vector<StripItem> items;
    items.clear();
    for (const auto& slot : slots_)
        items.push_back({slot.pinned});
    StripLayoutInput in;
    in.clientHeight = clientHeight_;
    in.reserve = footerReserve_;
    in.cardWidth = cardWidth_;
    in.items = items;
    in.openIndex = openIndex;
    in.showMode = showMode_;
    in.profileParams = 0;
    if (openIndex && *openIndex >= 0 && *openIndex < static_cast<int>(slots_.size()))
    {
        // Sólo cuentan los claves que el motor ya publica (si los parámetros aún no llegaron, no hay panel).
        const auto& slot = slots_[static_cast<std::size_t>(*openIndex)];
        in.profileParams =
            static_cast<int>(miniPanelParams(source_.pluginDetail(slot.id), slot.keyParams, kMaxKeyParams).size());
    }
    return in;
}

void CardZone::rebuild()
{
    if (rebuilding_)
    {
        pendingRebuild_ = true;
        return;
    }
    rebuilding_ = true;
    do
    {
        pendingRebuild_ = false;
        const auto& state = source_.state();
        sessionId_ = state.sessionId;
        showMode_ = state.showMode;
        const ChannelView* channel = nullptr;
        for (const auto& c : state.channels)
            if (c.id == channel_)
                channel = &c;
        ChannelView working;
        if (channel != nullptr)
            working.slots = channel->slots;
        static const LibraryPrefs noLibrary;
        fillChannelKeyParams(working, libraryPrefs_ != nullptr ? *libraryPrefs_ : noLibrary,
                             [this](PluginId id) { return source_.pluginDetail(id).params; });
        slots_ = std::move(working.slots);
        const auto now = nowMs();
        for (auto& slot : slots_)
            slot.pinned = uiPrefs_ != nullptr && uiPrefs_->isPinned(sessionId_, slot.id);
        // Los que ya no están: se olvidan su tarjeta, su imagen y sus contadores.
        for (auto it = cards_.begin(); it != cards_.end();)
        {
            if (slotOf(PluginId{it->first}) == nullptr)
            {
                removeChildComponent(it->second.get());
                cache_.forget(PluginId{it->first});
                requests_.forget(PluginId{it->first});
                sanitize_.forget(PluginId{it->first});
                it = cards_.erase(it);
            }
            else
                ++it;
        }
        if (open_ && slotOf(*open_) == nullptr)
            open_.reset();

        int openIndex = open_ ? indexOf(*open_) : -1;
        layout_ = layoutStrip(metrics(), layoutInput(open_ ? std::optional<int>(openIndex) : std::nullopt));
        if (open_ && layout_.panelParams == 0)
        {
            // La ventana cambió y el panel ya no cabe: se pliega (el toque abre la pantalla de plugin).
            open_.reset();
            openIndex = -1;
            layout_ = layoutStrip(metrics(), layoutInput(std::nullopt));
        }

        // Tarjetas visibles.
        std::vector<int> visibleIndex = layout_.visible;
        for (auto& [id, card] : cards_)
            card->setVisible(false);
        const auto* library = dynamic_cast<const IPluginLibrarySource*>(&source_);
        const std::span<const PluginDescription> catalog = library != nullptr
                                                               ? std::span<const PluginDescription>(library->catalog())
                                                               : std::span<const PluginDescription>();
        for (const int i : visibleIndex)
        {
            const auto& slot = slots_[static_cast<std::size_t>(i)];
            auto& card = cards_[slot.id.value];
            if (!card)
            {
                card = std::make_unique<PluginCardView>(source_);
                card->setStyle(themeMode(), density(), textScale());
                const PluginId id = slot.id;
                PluginCardView* raw = card.get();
                card->onActivate = [this, id] { activateCard(id); };
                card->onOpenScreen = [this, id]
                {
                    if (onOpenScreen)
                        onOpenScreen(id);
                };
                card->onEye = [this, id]
                {
                    if (onEye)
                        onEye(id);
                };
                card->onMenu = [this, id, raw]
                {
                    if (onMenu)
                        onMenu(id, raw);
                    else
                        showDefaultMenu(id, raw);
                };
                card->onDragStart = [this, id, raw](const juce::MouseEvent& e) { beginDrag(id, *raw, e); };
                card->onDragBlocked = [this]
                {
                    if (onResult)
                        onResult(CommandResult::Locked);
                };
                card->onKeyMove = [this, id](MoveDir dir)
                {
                    if (onKeyMove)
                        onKeyMove(id, dir);
                };
                card->onBypassResult = [this](CommandResult result)
                {
                    if (onResult)
                        onResult(result);
                };
                addChildComponent(*card);
            }
            CardContext context;
            context.family = cardFamilyOf(slot, catalog);
            context.position = layout_.hidden > 0 ? i + 1 : 0;
            context.sanitized = sanitize_.update(slot.id, slot.nonFiniteBlocks, now);
            context.open = open_ && *open_ == slot.id;
            context.form = context.open ? CardForm::Full : layout_.form;
            context.showMode = showMode_;
            // Mismo criterio que `activateCard`: si el mini-panel no cabe, el toque en el nombre abre la pantalla y la
            // columna de identidad del módulo es redundante (cede su sitio al ojo). La tarjeta abierta cierra el panel.
            context.nameOpensScreen = !context.open && layoutStrip(metrics(), layoutInput(i)).panelParams < 2;
            context.floating = floating_ != nullptr && floating_->contains(slot.id);
            context.panicHidden = floating_ != nullptr && floating_->panicHidden(slot.id);
            context.panicOver = floating_ != nullptr && floating_->panicOver(slot.id);
            const auto knowledge = editorKnowledge(slot); // WS-155
            context.editorKnown = knowledge.known;
            context.hasEditor = knowledge.hasEditor;
            // WS-210: el módulo del Rack no pinta la miniatura del editor (dibujo de trazo, WS-180 b): ya no se pide ni
            // se decodifica; las miniaturas se ven en la biblioteca, la pantalla de plugin y la Cadena.
            card->setSlot(slot, context);
            card->setDragging(dragged_ && *dragged_ == slot.id);
            card->setVisible(true);
        }
        // Las ocultas siguen contando para el tracker (su contador no se pierde).
        for (std::size_t i = 0; i < slots_.size(); ++i)
            if (!has(visibleIndex, static_cast<int>(i)))
                (void)sanitize_.update(slots_[i].id, slots_[i].nonFiniteBlocks, now);

        // Mini-panel.
        panelVisible_ = open_ && layout_.panelParams >= 2;
        if (panelVisible_)
        {
            const auto& slot = slots_[static_cast<std::size_t>(openIndex)];
            panel_->bind(slot.id, slot.keyParams, layout_.panelParams);
            panel_->setShowMoreButton(!layout_.showMoreButton);
        }
        panel_->setVisible(panelVisible_);

        // «+N más».
        moreVisible_ = layout_.hidden > 0;
        if (moreVisible_)
        {
            MoreSummary summary;
            summary.hidden = layout_.hidden;
            summary.showMode = showMode_;
            double latency = 0.0;
            for (std::size_t i = 0; i < slots_.size(); ++i)
            {
                if (has(visibleIndex, static_cast<int>(i)))
                    continue;
                const auto& slot = slots_[i];
                summary.positions.push_back(static_cast<int>(i) + 1);
                const auto cardState = cardStateOf(slot, sanitize_.active(slot.id, now));
                if (cardState == CardState::Bypass)
                    ++summary.bypassed;
                if (cardState == CardState::Failed)
                    ++summary.failed;
                latency += std::max(0.0, cardLatencyOf(slot));
            }
            summary.latencyMs = latency;
            more_.setSummary(std::move(summary));
            more_.onActivate = [this]
            {
                for (const auto& slot : slots_)
                {
                    const int i = indexOf(slot.id);
                    if (has(layout_.visible, i))
                        continue;
                    // WS-114 (b), enmienda a ADR-0010 decisión 8 (ADR-0012): con SHOW «+N» también abre la Cadena, en
                    // sólo lectura, igual que el botón `chain` de la tira (con SHOW todos los modos son accesibles).
                    if (onOpenChain)
                        onOpenChain(channel_, slot.id);
                    return;
                }
            };
        }
        more_.setVisible(moreVisible_);

        layoutChildren();
        if (sanitize_.anyActive(now))
        {
            if (!isTimerRunning())
                startTimer(500);
        }
        else
            stopTimer();
    } while (pendingRebuild_);
    rebuilding_ = false;
    repaint();
    if (onLayoutChanged)
        onLayoutChanged();
}

void CardZone::layoutChildren()
{
    const auto& m = metrics();
    const int w = cardWidth() > 0 ? cardWidth() : getWidth();
    int y = 0;
    for (const int i : layout_.visible)
    {
        const auto& slot = slots_[static_cast<std::size_t>(i)];
        auto* card = cardFor(slot.id);
        if (card == nullptr)
            continue;
        const bool isOpen = panelVisible_ && open_ && *open_ == slot.id;
        const int h = isOpen || layout_.form == CardForm::Full ? m.cardFull : m.cardCompact;
        card->setBounds(0, y, w, h);
        y += h;
        if (isOpen)
        {
            panel_->setBounds(0, y, w, layout_.panelHeight);
            y += layout_.panelHeight;
        }
        y += m.cardGap;
    }
    if (moreVisible_)
        more_.setBounds(0, y, w, m.cardCompact);
}

void CardZone::resized()
{
    layoutChildren();
}

void CardZone::paint(juce::Graphics&)
{
}

// ---- WS-076: arrastrar y soltar
// --------------------------------------------------------------------------------------

juce::var CardZone::dragDescription(PluginId plugin, ChannelId from)
{
    return juce::var("wsplugin:" + juce::String(static_cast<int>(plugin.value)) + ":" +
                     juce::String(static_cast<int>(from.value)));
}

bool CardZone::parseDragDescription(const juce::var& description, PluginId& plugin, ChannelId& from)
{
    const auto parts = juce::StringArray::fromTokens(description.toString(), ":", "");
    if (parts.size() != 3 || parts[0] != "wsplugin")
        return false;
    plugin = PluginId{static_cast<std::uint32_t>(parts[1].getIntValue())};
    from = ChannelId{static_cast<std::uint32_t>(parts[2].getIntValue())};
    return plugin.isValid();
}

juce::var CardZone::libraryDragDescription(const PluginDescription& plugin)
{
    auto* o = new juce::DynamicObject();
    o->setProperty("kind", "library");
    o->setProperty("format", juce::String(std::string(toString(plugin.ref.format))));
    o->setProperty("uid", juce::String::fromUTF8(plugin.ref.uid.c_str()));
    o->setProperty("name", juce::String::fromUTF8(plugin.ref.name.c_str()));
    o->setProperty("vendor", juce::String::fromUTF8(plugin.ref.vendor.c_str()));
    o->setProperty("version", juce::String::fromUTF8(plugin.ref.version.c_str()));
    o->setProperty("path", juce::String::fromUTF8(plugin.ref.path.c_str()));
    o->setProperty("latency", plugin.latencySamples48k);
    return juce::var(o);
}

bool CardZone::parseLibraryDescription(const juce::var& description, LibraryDragInfo& out)
{
    if (!description.isObject() || description.getProperty("kind", {}).toString() != "library")
        return false;
    const auto format = parsePluginFormat(description.getProperty("format", {}).toString().toStdString());
    const auto uid = description.getProperty("uid", {}).toString().toStdString();
    if (!format || uid.empty())
        return false;
    out.ref.format = *format;
    out.ref.uid = uid;
    out.ref.name = description.getProperty("name", {}).toString().toStdString();
    out.ref.vendor = description.getProperty("vendor", {}).toString().toStdString();
    out.ref.version = description.getProperty("version", {}).toString().toStdString();
    out.ref.path = description.getProperty("path", {}).toString().toStdString();
    out.latencySamples48k = static_cast<int>(description.getProperty("latency", -1));
    return true;
}

bool CardZone::isAcceptedDrag(const juce::var& description)
{
    PluginId plugin;
    ChannelId from;
    LibraryDragInfo info;
    return parseDragDescription(description, plugin, from) || parseLibraryDescription(description, info);
}

DropDecision CardZone::evaluateLibraryDrop(const LibraryDragInfo& info, DropTarget target) const
{
    const auto& st = source_.state();
    DropInput in;
    in.showMode = st.showMode;
    in.fromLibrary = true;
    in.to = channel_;
    in.target = target;
    for (const auto& c : st.channels)
        if (c.id == channel_)
        {
            in.toEditable = c.shape == ChannelShape::Linear;
            in.toActive = c.active;
        }
    in.draggedName = info.ref.name;
    double replacedMs = 0.0;
    if (target.kind == DropKind::Card && target.index >= 0 && target.index < static_cast<int>(slots_.size()))
    {
        const auto& t = slots_[static_cast<std::size_t>(target.index)];
        in.targetPlugin = t.id;
        in.targetName = t.label;
        in.sameRef = !t.uid.empty() && t.uid == info.ref.uid && t.format == std::string(toString(info.ref.format));
        if (t.active && !t.bypass)
            replacedMs = static_cast<double>(t.latencyMs);
    }
    in.pluginsUsed = st.usage.pluginInstances.used;
    in.pluginsMax = st.usage.pluginInstances.max;
    // Presupuesto de latencia (WS-048): la misma cuenta que la vista previa de la biblioteca.
    PluginDescription description;
    description.ref = info.ref;
    description.latencySamples48k = info.latencySamples48k;
    const auto check = checkInsertLatency(st.latencyBudgetMs, channelOwnLatencyMs(source_.chainState(channel_)),
                                          description, replacedMs);
    if (check.exceeds)
    {
        in.budgetExceeded = true;
        in.budgetReason = insertWarningText(check) + ". Usa \xC2\xAB"
                                                     "A\xC3\xB1"
                                                     "adir a\xC2\xBB de la biblioteca para confirmarlo";
    }
    return decideDrop(in);
}

bool CardZone::copyModifierDown() const
{
    if (copyModifier)
        return copyModifier();
    const auto mods = juce::ModifierKeys::currentModifiers;
    return mods.isCtrlDown() || mods.isAltDown() || mods.isCommandDown();
}

std::vector<CardSpan> CardZone::cardSpans() const
{
    std::vector<CardSpan> out;
    for (const int i : layout_.visible)
    {
        const auto it = cards_.find(slots_[static_cast<std::size_t>(i)].id.value);
        if (it == cards_.end() || !it->second->isVisible())
            continue;
        const auto b = it->second->getBounds();
        out.push_back({i, b.getY(), b.getBottom()});
    }
    return out;
}

DropTarget CardZone::targetForY(int y) const
{
    const auto spans = cardSpans();
    return dropTargetForY(y, spans, static_cast<int>(slots_.size()));
}

DropDecision CardZone::evaluateDrop(PluginId plugin, DropTarget target) const
{
    const auto& st = source_.state();
    DropInput in;
    in.showMode = st.showMode;
    in.copyModifier = copyModifierDown();
    in.plugin = plugin;
    in.to = channel_;
    in.target = target;
    const SlotView* dragged = nullptr;
    for (const auto& c : st.channels)
    {
        for (std::size_t i = 0; i < c.slots.size(); ++i)
            if (c.slots[i].id == plugin)
            {
                in.from = c.id;
                in.fromIndex = static_cast<int>(i);
                in.fromEditable = c.shape == ChannelShape::Linear;
                dragged = &c.slots[i];
            }
        if (c.id == channel_)
        {
            in.toEditable = c.shape == ChannelShape::Linear;
            in.toActive = c.active;
        }
    }
    if (dragged == nullptr)
        return {}; // el arrastrado ya no existe
    in.draggedName = dragged->label;
    if (target.kind == DropKind::Card && target.index >= 0 && target.index < static_cast<int>(slots_.size()))
    {
        const auto& t = slots_[static_cast<std::size_t>(target.index)];
        in.targetPlugin = t.id;
        in.targetName = t.label;
        in.sameRef = !dragged->uid.empty() && dragged->uid == t.uid && dragged->format == t.format;
    }
    in.pluginsUsed = st.usage.pluginInstances.used;
    in.pluginsMax = st.usage.pluginInstances.max;
    return decideDrop(in);
}

void CardZone::dragOverY(const juce::var& description, int y)
{
    PluginId plugin;
    ChannelId from;
    LibraryDragInfo library;
    const bool fromLibrary = parseLibraryDescription(description, library);
    if (!fromLibrary && !parseDragDescription(description, plugin, from))
        return;
    const auto target = targetForY(y);
    const auto decision = fromLibrary ? evaluateLibraryDrop(library, target) : evaluateDrop(plugin, target);
    const bool changed = !(target == preview_) || decision.valid != previewDecision_.valid ||
                         decision.hint != previewDecision_.hint || decision.reason != previewDecision_.reason;
    preview_ = target;
    previewDecision_ = decision;
    if (changed)
    {
        repaint();
        if (onDropHint)
            onDropHint(decision.valid ? decision.hint : decision.reason, decision.valid);
    }
}

void CardZone::dragExit()
{
    if (preview_.kind == DropKind::None)
        return;
    preview_ = {};
    previewDecision_ = {};
    repaint();
    if (onDropHint)
        onDropHint({}, true);
}

void CardZone::dropAtY(const juce::var& description, int y)
{
    PluginId plugin;
    ChannelId from;
    LibraryDragInfo library;
    if (parseLibraryDescription(description, library))
    {
        const auto libraryTarget = targetForY(y);
        const auto libraryDecision = evaluateLibraryDrop(library, libraryTarget);
        dragExit();
        if (libraryDecision.noop || libraryDecision.action == DropAction::None)
            return;
        if (!libraryDecision.valid)
        {
            if (onDropRejected)
                onDropRejected(libraryDecision.reason);
            return;
        }
        DropRequest r;
        r.action = libraryDecision.action;
        r.fromLibrary = true;
        r.libraryRef = library.ref;
        r.to = channel_;
        r.gap = libraryDecision.gap;
        r.confirmText = libraryDecision.confirmText;
        if (libraryTarget.kind == DropKind::Card && libraryTarget.index >= 0 &&
            libraryTarget.index < static_cast<int>(slots_.size()))
            r.targetPlugin = slots_[static_cast<std::size_t>(libraryTarget.index)].id;
        if (onDrop)
            onDrop(r);
        return;
    }
    if (!parseDragDescription(description, plugin, from))
        return;
    const auto target = targetForY(y);
    const auto decision = evaluateDrop(plugin, target);
    dragExit();
    if (decision.noop || decision.action == DropAction::None)
        return;
    if (!decision.valid)
    {
        if (onDropRejected)
            onDropRejected(decision.reason);
        return;
    }
    DropRequest r;
    r.action = decision.action;
    r.plugin = plugin;
    r.to = channel_;
    r.gap = decision.gap;
    r.confirmText = decision.confirmText;
    for (const auto& c : source_.state().channels)
        for (std::size_t i = 0; i < c.slots.size(); ++i)
            if (c.slots[i].id == plugin)
            {
                r.from = c.id;
                r.fromIndex = static_cast<int>(i);
            }
    if (target.kind == DropKind::Card && target.index >= 0 && target.index < static_cast<int>(slots_.size()))
        r.targetPlugin = slots_[static_cast<std::size_t>(target.index)].id;
    r.askKind = decision.action == DropAction::Move && density() == Density::Touch && r.from != channel_;
    if (onDrop)
        onDrop(r);
}

void CardZone::setDraggedPlugin(std::optional<PluginId> plugin)
{
    if (dragged_ == plugin)
        return;
    dragged_ = plugin;
    for (auto& [id, card] : cards_)
        card->setDragging(dragged_ && dragged_->value == id);
}

bool CardZone::isInterestedInDragSource(const SourceDetails& details)
{
    return isAcceptedDrag(details.description);
}

void CardZone::itemDragEnter(const SourceDetails& details)
{
    dragOverY(details.description, details.localPosition.y);
}

void CardZone::itemDragMove(const SourceDetails& details)
{
    dragOverY(details.description, details.localPosition.y);
}

void CardZone::itemDragExit(const SourceDetails&)
{
    dragExit();
}

void CardZone::itemDropped(const SourceDetails& details)
{
    dropAtY(details.description, details.localPosition.y);
}

void CardZone::beginDrag(PluginId plugin, PluginCardView& card, const juce::MouseEvent& e)
{
    auto* container = juce::DragAndDropContainer::findParentDragContainerFor(this);
    if (container == nullptr || container->isDragAndDropActive())
        return;
    auto image = card.createComponentSnapshot(card.getLocalBounds(), true, 1.0f);
    image.multiplyAllAlphas(0.75f); // tarjeta semitransparente
    const juce::Point<int> offset = -e.getMouseDownPosition();
    setDraggedPlugin(plugin);
    container->startDragging(dragDescription(plugin, channel_), &card, juce::ScaledImage(image), false, &offset);
}

int CardZone::gapLineY(int gap) const
{
    const int half = metrics().cardGap / 2;
    const auto spans = cardSpans();
    if (spans.empty())
        return 1;
    for (const auto& c : spans)
        if (c.slotIndex == gap)
            return std::max(1, c.top - half);
    if (gap < spans.front().slotIndex)
        return std::max(1, spans.front().top - half);
    if (moreVisible_)
        return std::max(1, more_.getY() - half);
    int bottom = spans.back().bottom;
    if (panelVisible_)
        bottom = std::max(bottom, panel_->getBottom());
    return bottom + half;
}

void CardZone::paintOverChildren(juce::Graphics& g)
{
    if (preview_.kind == DropKind::None)
        return;
    const auto& t = tokens();
    const bool ok = previewDecision_.valid;
    const auto line = colour(ok ? t.accent : t.danger);
    const juce::String label = ok ? ws(previewDecision_.hint.c_str()) : ws("No permitido");
    const auto labelFont = font(TypeRole::Caption);
    const auto drawChip = [&](juce::Point<int> centre)
    {
        if (label.isEmpty())
            return;
        const int w = std::min(getWidth() - 4, textWidth(labelFont, label) + 16);
        const int h = lineOf(TypeRole::Caption) + 6;
        juce::Rectangle<int> chip(w, h);
        chip.setCentre(centre);
        chip = chip.constrainedWithin(getLocalBounds().reduced(2, 0));
        g.setColour(colour(ok ? t.accent : t.dangerFill));
        g.fillRoundedRectangle(chip.toFloat(), 4.0f);
        g.setColour(colour(ok ? t.onAccent : t.onDanger));
        g.setFont(labelFont);
        g.drawText(label, chip, juce::Justification::centred);
    };
    if (preview_.kind == DropKind::Gap)
    {
        const int y = gapLineY(preview_.index);
        g.setColour(line);
        g.fillRect(0, y - 1, getWidth(), 3);
        g.fillEllipse(0.0f, static_cast<float>(y) - 4.0f, 8.0f, 8.0f);
        if (!ok)
        {
            // Rayas sobre la línea: no depende sólo del color.
            g.setColour(colour(t.bg));
            for (int x = 6; x < getWidth(); x += 12)
                g.fillRect(x, y - 1, 4, 3);
        }
        drawChip({getWidth() / 2, y - lineOf(TypeRole::Caption) / 2 - 6});
        return;
    }
    const auto* card = preview_.index >= 0 && preview_.index < static_cast<int>(slots_.size())
                           ? const_cast<CardZone*>(this)->cardFor(slots_[static_cast<std::size_t>(preview_.index)].id)
                           : nullptr;
    if (card == nullptr)
        return;
    const auto b = card->getBounds().toFloat();
    const float radius = static_cast<float>(metrics().radiusCard);
    g.setColour(colour(ok ? t.accentTint : t.dangerFill).withAlpha(0.7f));
    g.fillRoundedRectangle(b, radius);
    g.setColour(line);
    g.drawRoundedRectangle(b.reduced(1.0f), radius, 2.0f);
    drawChip({card->getBounds().getCentreX(), card->getY()}); // etiqueta a caballo del borde superior: el nombre se lee
}

void CardZone::handleChange(const RackChange& change)
{
    // WS-210: una miniatura nueva ya no reconstruye la tira: el módulo del Rack no la pinta (dibujo de trazo) y las
    // peticiones de la Cadena respondían con un cambio que repintaba todas las tiras.
    const bool mine = change.top || change.usage || has(change.channels, channel_) || has(change.chains, channel_);
    if (mine)
    {
        rebuild();
        return;
    }
    if (change.plugins.empty())
        return;
    for (const auto id : change.plugins)
    {
        const auto* slot = slotOf(id);
        if (slot != nullptr && slot->keyParams.empty()) // los parámetros acaban de llegar: ya hay claves
        {
            rebuild();
            return;
        }
    }
    if (panelVisible_)
        panel_->refresh();
}

void CardZone::setOpenPlugin(std::optional<PluginId> plugin)
{
    open_ = plugin;
    rebuild();
}

bool CardZone::closePanel()
{
    if (!open_)
        return false;
    open_.reset();
    rebuild();
    return true;
}

void CardZone::activateCard(PluginId plugin)
{
    const int index = indexOf(plugin);
    if (index < 0)
        return;
    if (open_ && *open_ == plugin)
    {
        closePanel();
        return;
    }
    // ¿Cabe el panel de esta tarjeta? Si no (perfil con menos de 2 claves, o poco alto), el toque abre la pantalla.
    const auto probe = layoutStrip(metrics(), layoutInput(index));
    if (probe.panelParams >= 2)
    {
        open_ = plugin;
        if (onTouched)
            onTouched(plugin);
        rebuild();
    }
    else if (onOpenScreen)
        onOpenScreen(plugin);
}

bool CardZone::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
        return closePanel();
    return false;
}

void CardZone::timerCallback()
{
    rebuild(); // expira un «salida silenciada»
}

void CardZone::showDefaultMenu(PluginId plugin, juce::Component* target)
{
    const auto* slot = slotOf(plugin);
    if (slot == nullptr)
        return;
    juce::PopupMenu menu;
    menu.addItem(1, ws("Abrir pantalla del plugin"));
    menu.addItem(2, slot->bypass ? ws("Quitar bypass") : ws("Activar bypass"));
    if (uiPrefs_ != nullptr)
        menu.addItem(3, slot->pinned ? ws("Soltar de la tira") : ws("Fijar en la tira"));
    const bool pinned = slot->pinned;
    const bool bypass = slot->bypass;
    showMenuPanicSafe(std::move(menu), juce::PopupMenu::Options().withTargetComponent(target).withMinimumWidth(220),
                      [this, plugin, pinned, bypass](int chosen)
                      {
                          if (chosen == 1 && onOpenScreen)
                              onOpenScreen(plugin);
                          else if (chosen == 2)
                          {
                              const auto result = source_.setBypass(plugin, !bypass);
                              if (onResult)
                                  onResult(result);
                          }
                          else if (chosen == 3)
                              setPinned(plugin, !pinned);
                      });
}

bool CardZone::setPinned(PluginId plugin, bool pinned)
{
    if (uiPrefs_ == nullptr || slotOf(plugin) == nullptr)
        return false;
    if (uiPrefs_->persistent())
        uiPrefs_->load(); // otra parte de la app pudo guardar el aspecto desde la última vez: no se pisa
    if (!uiPrefs_->setPinned(sessionId_, plugin, pinned))
        return false;
    uiPrefs_->save();
    rebuild();
    if (onPinsChanged)
        onPinsChanged();
    return true;
}

std::vector<DesignComponent*> CardZone::visibleParts()
{
    std::vector<DesignComponent*> out;
    for (const int i : layout_.visible)
        if (auto* card = cardFor(slots_[static_cast<std::size_t>(i)].id))
            out.push_back(card);
    if (panelVisible_)
        out.push_back(panel_.get());
    if (moreVisible_)
        out.push_back(&more_);
    return out;
}
} // namespace backlinedsp::ui
