#include "backlinedsp/ui/MappingPanels.h"

#include "backlinedsp/ui/ConsoleStyle.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/SnapshotsView.h"
#include "backlinedsp/ui/rack/PluginLibraryLogic.h"

#include <algorithm>
#include <cmath>

namespace backlinedsp::ui
{
namespace
{
juce::String utf8(const char* s)
{
    return juce::String::fromUTF8(s);
}

juce::String fromStd(const std::string& s)
{
    return juce::String::fromUTF8(s.c_str());
}

int textWidth(const juce::Font& font, const juce::String& text)
{
    return juce::GlyphArrangement::getStringWidthInt(font, text);
}

int lineHeightOf(const DensityMetrics& m)
{
    return m.fontHeight + 6;
}

/// El velo y la caja de un panel: el velo es el fondo del tema, medio transparente (nada de colores sueltos).
void paintBox(juce::Graphics& g, const Theme& t, juce::Rectangle<int> box)
{
    g.fillAll(t.background().withAlpha(0.82f));
    const auto bounds = box.toFloat();
    g.setColour(t.surfaceRaised());
    g.fillRoundedRectangle(bounds, t.cornerRadius());
    g.setColour(t.outline());
    g.drawRoundedRectangle(bounds, t.cornerRadius(), t.hairline());
}

constexpr float kMaxPercent = 100.0f;

MidiSourceKind defaultKind(MapAction action)
{
    switch (action)
    {
    case MapAction::RecallSnapshot:
        return MidiSourceKind::ProgramChange;
    case MapAction::Panic:
        return MidiSourceKind::Note;
    default:
        return MidiSourceKind::ControlChange;
    }
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// MappingRangePanel
// ---------------------------------------------------------------------------------------------------------------------
MappingRangePanel::MappingRangePanel()
    : from_(std::make_unique<NumberStepper>(tr("app.mapping.range.from"), 0, 100, true)),
      to_(std::make_unique<NumberStepper>(tr("app.mapping.range.to"), 0, 100, true))
{
    setWantsKeyboardFocus(true);
    setTitle(tr("app.mapping.range.title"));
    from_->setTitle(tr("app.mapping.range.from"));
    to_->setTitle(tr("app.mapping.range.to"));
    help::set(*from_, "mapping.range-from");
    help::set(*to_, "mapping.range-to");
    help::set(invertedToggle_, "mapping.range-inverted");
    help::set(accept_, "mapping.range-accept");
    help::set(cancel_, "mapping.range-cancel");
    invertedToggle_.setText(tr("app.mapping.range.inverted"));
    invertedToggle_.setTitle(tr("app.mapping.range.inverted.title"));
    accept_.setText(tr("app.mapping.range.accept"));
    cancel_.setText(tr("app.mapping.range.cancel"));
    for (auto* c :
         std::initializer_list<juce::Component*>{from_.get(), to_.get(), &invertedToggle_, &accept_, &cancel_})
        addAndMakeVisible(*c);
    from_->onChanged = [this](int) { repaint(summaryArea_); };
    to_->onChanged = [this](int) { repaint(summaryArea_); };
    invertedToggle_.onClick = [this] { setInverted(!inverted_); };
    accept_.onClick = [this]
    {
        if (onAccept)
            onAccept(row_, static_cast<float>(minPercent()) / kMaxPercent,
                     static_cast<float>(maxPercent()) / kMaxPercent, inverted_);
    };
    cancel_.onClick = [this]
    {
        if (onCancel)
            onCancel();
    };
}

MappingRangePanel::~MappingRangePanel() = default;

void MappingRangePanel::open(const MappingRow& row)
{
    row_ = row;
    from_->setValue(static_cast<int>(std::lround(row.control.min * kMaxPercent)));
    to_->setValue(static_cast<int>(std::lround(row.control.max * kMaxPercent)));
    setInverted(row.control.inverted);
    setVisible(true);
    toFront(true);
    resized();
    repaint();
    if (isShowing())
        grabKeyboardFocus();
}

int MappingRangePanel::minPercent() const noexcept
{
    return from_->value();
}

int MappingRangePanel::maxPercent() const noexcept
{
    return to_->value();
}

void MappingRangePanel::setMinPercent(int percent)
{
    from_->setValue(percent);
}

void MappingRangePanel::setMaxPercent(int percent)
{
    to_->setValue(percent);
}

void MappingRangePanel::setInverted(bool inverted)
{
    inverted_ = inverted;
    invertedToggle_.setSelected(inverted);
    repaint(summaryArea_);
}

juce::String MappingRangePanel::summary() const
{
    const bool reversed = minPercent() > maxPercent();
    const char* key =
        inverted_ ? (reversed ? "app.mapping.range.summaryInvertedReversed" : "app.mapping.range.summaryInverted")
                  : (reversed ? "app.mapping.range.summaryReversed" : "app.mapping.range.summary");
    // i18n-keys: app.mapping.range.summary, app.mapping.range.summaryInverted, app.mapping.range.summaryReversed,
    // app.mapping.range.summaryInvertedReversed
    return tr(key, {{"min", minPercent()}, {"max", maxPercent()}});
}

void MappingRangePanel::styleChanged()
{
    from_->setStyle(theme(), density());
    to_->setStyle(theme(), density());
    for (auto* b : {&invertedToggle_, &accept_, &cancel_})
        b->setStyle(theme(), density());
    resized();
    repaint();
}

void MappingRangePanel::resized()
{
    const auto m = metricsFor(density());
    const int ctl = m.controlHeight;
    const int lh = lineHeightOf(m);
    const int pad = m.margin;
    const int idealW = std::max(from_->idealWidth(), to_->idealWidth());
    const int w = std::min(getWidth() - 2 * m.margin, std::max(420, idealW + 2 * pad));
    const int h = pad + lh + m.gap + lh + m.gap + ctl + m.gap + ctl + m.gap + ctl + m.gap + ctl + pad;
    box_ = juce::Rectangle<int>(w, std::min(h, getHeight() - 2 * m.margin)).withCentre(getLocalBounds().getCentre());
    auto area = box_.reduced(pad);
    titleArea_ = area.removeFromTop(lh);
    area.removeFromTop(m.gap);
    summaryArea_ = area.removeFromTop(lh);
    area.removeFromTop(m.gap);
    from_->setBounds(area.removeFromTop(ctl));
    area.removeFromTop(m.gap);
    to_->setBounds(area.removeFromTop(ctl));
    area.removeFromTop(m.gap);
    invertedToggle_.setBounds(area.removeFromTop(ctl).withWidth(std::max(invertedToggle_.idealWidth(), ctl * 3)));
    area.removeFromTop(m.gap);
    auto buttons = area.removeFromTop(ctl);
    const int bw = std::max(ctl * 3, 120);
    cancel_.setBounds(buttons.removeFromRight(bw));
    buttons.removeFromRight(m.gap);
    accept_.setBounds(buttons.removeFromRight(bw));
}

void MappingRangePanel::paint(juce::Graphics& g)
{
    const auto& t = theme();
    paintBox(g, t, box_);
    g.setColour(t.textPrimary());
    g.setFont(t.uiFont(density(), true));
    g.drawFittedText(tr("app.mapping.range.heading", {{"target", row_.target}}), titleArea_,
                     juce::Justification::centredLeft, 1);
    g.setColour(minPercent() > maxPercent() ? t.warnText() : t.textSecondary());
    g.setFont(t.uiFont(density()));
    g.drawFittedText(summary(), summaryArea_, juce::Justification::centredLeft, 1);
}

void MappingRangePanel::mouseUp(const juce::MouseEvent& e)
{
    if (!box_.contains(e.getPosition()) && onCancel)
        onCancel(); // tocar el velo cancela
}

bool MappingRangePanel::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        if (onCancel)
            onCancel();
        return true;
    }
    if (key == juce::KeyPress::returnKey)
    {
        accept_.onClick();
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------------------------------------------------
// ListRowButton (WS-144)
// ---------------------------------------------------------------------------------------------------------------------
void ListRowButton::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto state = isSelected() ? ControlState::Selected : ControlState::Idle;
    auto fill = t.stateFill(state);
    if (isMouseButtonDown())
        fill = fill.brighter(0.25f);
    const auto bounds = getLocalBounds().toFloat().reduced(1.0f);
    const float radius = t.cornerRadius();
    g.setColour(fill);
    g.fillRoundedRectangle(bounds, radius);
    g.setColour(t.outline());
    g.drawRoundedRectangle(bounds, radius, isSelected() ? t.emphasisBorder() : t.hairline());
    if (hasKeyboardFocus(false))
        t.paintFocusRing(g, bounds, radius);
    g.setColour(t.stateText(state));
    g.setFont(t.uiFont(density(), isSelected()));
    g.drawFittedText(text(), getLocalBounds().reduced(metricsFor(density()).gap + 4, 0),
                     juce::Justification::centredLeft, 1);
}

// ---------------------------------------------------------------------------------------------------------------------
// MappingAddPanel
// ---------------------------------------------------------------------------------------------------------------------
MappingAddPanel::MappingAddPanel(IRackSource& source)
    : source_(source), from_(std::make_unique<NumberStepper>(tr("app.mapping.range.from"), 0, 100, true)),
      to_(std::make_unique<NumberStepper>(tr("app.mapping.range.to"), 0, 100, true)),
      midiChannel_(std::make_unique<NumberStepper>(tr("app.mapping.add.midiChannel"), 0, 16, false))
{
    setWantsKeyboardFocus(true);
    setTitle(tr("app.mapping.add"));
    back_.setText(tr("app.mapping.add.back"));
    cancel_.setText(tr("app.mapping.add.cancel"));
    help::set(back_, "mapping.add-back");
    help::set(cancel_, "mapping.add-cancel");
    help::set(search_, "mapping.add-search");
    help::set(*from_, "mapping.range-from");
    help::set(*to_, "mapping.range-to");
    help::set(*midiChannel_, "mapping.add-midi-channel");
    help::set(number_, "mapping.add-number");
    help::set(kindCc_, "mapping.add-kind-cc");
    help::set(kindNote_, "mapping.add-kind-note");
    help::set(kindPc_, "mapping.add-kind-pc");
    help::set(invertedToggle_, "mapping.range-inverted");
    help::set(learnButton_, "mapping.add-learn");
    help::set(addManual_, "mapping.add-manual");
    kindCc_.setText(tr("app.mapping.source.cc"));
    kindNote_.setText(tr("app.mapping.source.note"));
    kindPc_.setText(tr("app.mapping.source.pc"));
    invertedToggle_.setText(tr("app.mapping.range.inverted"));
    learnButton_.setText(tr("app.mapping.add.learn"));
    addManual_.setText(tr("app.mapping.add.manual"));
    kindCc_.setTitle(tr("app.mapping.add.kind.cc.title"));
    kindNote_.setTitle(tr("app.mapping.add.kind.note.title"));
    kindPc_.setTitle(tr("app.mapping.add.kind.pc.title"));
    learnButton_.setTitle(tr("app.mapping.add.learn.title"));
    addManual_.setTitle(tr("app.mapping.add.manual.title"));
    search_.setMultiLine(false);
    search_.setReturnKeyStartsNewLine(false);
    search_.setTextToShowWhenEmpty(tr("app.mapping.add.search"), theme().textSecondary());
    search_.setTitle(tr("app.mapping.add.search"));
    number_.setMultiLine(false);
    number_.setReturnKeyStartsNewLine(false);
    number_.setInputRestrictions(3, "0123456789");
    number_.setJustification(juce::Justification::centredLeft);
    search_.setJustification(juce::Justification::centredLeft);
    number_.setTitle(tr("app.mapping.add.number.title"));

    for (auto* c : std::initializer_list<juce::Component*>{
             &viewport_, &back_, &cancel_, &search_, from_.get(), to_.get(), midiChannel_.get(), &number_, &kindCc_,
             &kindNote_, &kindPc_, &invertedToggle_, &learnButton_, &addManual_})
        addChildComponent(*c);
    back_.setVisible(false);
    cancel_.setVisible(true);
    viewport_.setViewedComponent(&rows_, false);
    viewport_.setScrollBarsShown(true, false);
    viewport_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover);

    back_.onClick = [this] { back(); };
    cancel_.onClick = [this]
    {
        if (onClose)
            onClose();
    };
    search_.onTextChange = [this] { setSearch(search_.getText()); };
    kindCc_.onClick = [this] { setKind(MidiSourceKind::ControlChange); };
    kindNote_.onClick = [this] { setKind(MidiSourceKind::Note); };
    kindPc_.onClick = [this] { setKind(MidiSourceKind::ProgramChange); };
    midiChannel_->onChanged = [this](int v) { setMidiChannel(v); };
    from_->onChanged = [this](int)
    {
        setRange(static_cast<float>(from_->value()) / kMaxPercent, static_cast<float>(to_->value()) / kMaxPercent,
                 draft_.inverted);
    };
    to_->onChanged = [this](int)
    {
        setRange(static_cast<float>(from_->value()) / kMaxPercent, static_cast<float>(to_->value()) / kMaxPercent,
                 draft_.inverted);
    };
    invertedToggle_.onClick = [this] { setRange(draft_.min, draft_.max, !draft_.inverted); };
    number_.onTextChange = [this]
    {
        const auto text = number_.getText();
        draft_.number = text.isEmpty() ? std::nullopt : std::optional<int>(text.getIntValue());
        layoutSource();
        repaint();
    };
    learnButton_.onClick = [this] { learn(); };
    addManual_.onClick = [this] { addManual(); };
}

MappingAddPanel::~MappingAddPanel()
{
    viewport_.setViewedComponent(nullptr, false);
}

void MappingAddPanel::open(std::optional<ChannelId> channel)
{
    draft_ = {};
    preset_ = channel;
    searchText_.clear();
    search_.setText({}, false);
    number_.setText({}, false);
    from_->setValue(0);
    to_->setValue(100);
    midiChannel_->setValue(0);
    setVisible(true);
    toFront(true);
    goTo(Step::Action);
    if (isShowing())
        grabKeyboardFocus();
}

juce::String MappingAddPanel::title() const
{
    switch (step_)
    {
    case Step::Action:
        return tr("app.mapping.add.step.action");
    case Step::Snapshot:
        return tr("app.mapping.add.step.cue");
    case Step::Channel:
        return tr("app.mapping.add.step.channel");
    case Step::Plugin:
        return tr("app.mapping.add.step.plugin");
    case Step::Param:
        return tr("app.mapping.add.step.param");
    case Step::Source:
        return tr("app.mapping.add.step.source");
    }
    return tr("app.mapping.add");
}

juce::String MappingAddPanel::problem() const
{
    return fromStd(draftProblem(draft_, source_.state(), draft_.number.has_value()));
}

WsButton* MappingAddPanel::entryButton(int index)
{
    return index >= 0 && index < static_cast<int>(buttons_.size()) ? buttons_[static_cast<std::size_t>(index)].get()
                                                                   : nullptr;
}

WsButton& MappingAddPanel::kindButton(MidiSourceKind kind) noexcept
{
    switch (kind)
    {
    case MidiSourceKind::ControlChange:
        return kindCc_;
    case MidiSourceKind::Note:
        return kindNote_;
    case MidiSourceKind::ProgramChange:
        break;
    }
    return kindPc_;
}

// ---- Pasos
// ------------------------------------------------------------------------------------------------------------

MappingAddPanel::Step MappingAddPanel::nextAfterChannel() const
{
    return draft_.action == MapAction::Mute ? Step::Source : Step::Plugin;
}

void MappingAddPanel::goTo(Step step)
{
    step_ = step;
    if (step == Step::Source)
    {
        const auto kinds = allowedSourceKinds(draft_.action);
        if (std::find(kinds.begin(), kinds.end(), draft_.kind) == kinds.end())
            draft_.kind = defaultKind(draft_.action);
        if (std::find(kinds.begin(), kinds.end(), draft_.kind) == kinds.end() && !kinds.empty())
            draft_.kind = kinds.front();
    }
    rebuild();
    resized();
    repaint();
}

void MappingAddPanel::chooseAction(MapAction action)
{
    const auto choices = addActionChoices();
    const auto it =
        std::find_if(choices.begin(), choices.end(), [&](const MapActionChoice& c) { return c.action == action; });
    if (it == choices.end() || !it->enabled)
        return; // el fader dice «En la 1.1» y no se envía nada
    draft_.action = action;
    draft_.kind = defaultKind(action); // Recuperar: Program Change; pánico: nota; el resto: CC
    switch (action)
    {
    case MapAction::RecallSnapshot:
        goTo(Step::Snapshot);
        break;
    case MapAction::Param:
    case MapAction::Bypass:
    case MapAction::Mute:
        if (preset_)
        {
            draft_.channel = *preset_;
            goTo(nextAfterChannel());
        }
        else
        {
            goTo(Step::Channel);
        }
        break;
    default:
        goTo(Step::Source);
        break;
    }
}

void MappingAddPanel::chooseSnapshot(SnapshotId snapshot)
{
    draft_.snapshot = snapshot;
    goTo(Step::Source);
}

void MappingAddPanel::chooseChannel(ChannelId channel)
{
    draft_.channel = channel;
    goTo(nextAfterChannel());
}

void MappingAddPanel::choosePlugin(PluginId plugin)
{
    draft_.plugin = plugin;
    searchText_.clear();
    search_.setText({}, false);
    goTo(draft_.action == MapAction::Param ? Step::Param : Step::Source);
}

void MappingAddPanel::chooseParam(ParamId param)
{
    draft_.param = param;
    goTo(Step::Source);
}

void MappingAddPanel::setSearch(const juce::String& text)
{
    if (searchText_ == text)
        return;
    searchText_ = text;
    if (search_.getText() != text)
        search_.setText(text, false);
    if (step_ == Step::Param)
    {
        rebuild();
        resized();
        repaint();
    }
}

void MappingAddPanel::back()
{
    switch (step_)
    {
    case Step::Action:
        break;
    case Step::Snapshot:
    case Step::Channel:
        goTo(Step::Action);
        break;
    case Step::Plugin:
        goTo(Step::Channel);
        break;
    case Step::Param:
        goTo(Step::Plugin);
        break;
    case Step::Source:
        switch (draft_.action)
        {
        case MapAction::RecallSnapshot:
            goTo(Step::Snapshot);
            break;
        case MapAction::Mute:
            goTo(Step::Channel);
            break;
        case MapAction::Bypass:
            goTo(Step::Plugin);
            break;
        case MapAction::Param:
            goTo(Step::Param);
            break;
        default:
            goTo(Step::Action);
            break;
        }
        break;
    }
}

void MappingAddPanel::setKind(MidiSourceKind kind)
{
    const auto kinds = allowedSourceKinds(draft_.action);
    if (std::find(kinds.begin(), kinds.end(), kind) == kinds.end())
        return;
    draft_.kind = kind;
    layoutSource();
    repaint();
}

void MappingAddPanel::setMidiChannel(int channel)
{
    draft_.midiChannel = std::clamp(channel, 0, 16);
    if (midiChannel_->value() != draft_.midiChannel)
        midiChannel_->setValue(draft_.midiChannel);
    layoutSource();
}

void MappingAddPanel::setNumber(int number)
{
    number_.setText(juce::String(number),
                    false); // sin notificación: el borrador se actualiza aquí, sin esperar al bucle
    draft_.number = number;
    layoutSource();
    repaint();
}

void MappingAddPanel::clearNumber()
{
    number_.setText({}, false);
    draft_.number.reset();
    layoutSource();
    repaint();
}

void MappingAddPanel::setRange(float min, float max, bool inverted)
{
    draft_.min = min;
    draft_.max = max;
    draft_.inverted = inverted;
    from_->setValue(static_cast<int>(std::lround(min * kMaxPercent)));
    to_->setValue(static_cast<int>(std::lround(max * kMaxPercent)));
    invertedToggle_.setSelected(inverted);
    repaint(hintArea_.getUnion(problemArea_));
}

void MappingAddPanel::learn()
{
    const auto ops = opsToLearnDraft(draft_, source_.state());
    if (ops.empty())
    {
        if (onResult)
            onResult(CommandResult::Invalid, {});
        return;
    }
    const auto result = applyMappingOp(source_, ops.front());
    if (result != CommandResult::Ok)
    {
        if (onResult)
            onResult(result, {});
        return;
    }
    if (onLearnStarted)
        onLearnStarted();
    if (onResult)
        onResult(CommandResult::Ok, tr("app.mapping.learning"));
    if (onClose)
        onClose();
}

void MappingAddPanel::addManual()
{
    const auto ops = opsToAdd(draft_, source_.state());
    if (ops.empty())
    {
        if (onResult)
            onResult(CommandResult::Invalid, {});
        return;
    }
    const auto result = applyMappingOp(source_, ops.front());
    if (result != CommandResult::Ok)
    {
        if (onResult)
            onResult(result, {});
        return;
    }
    if (onAdded)
        onAdded();
    if (onResult)
        onResult(CommandResult::Ok, tr("app.mapping.status.added"));
    if (onClose)
        onClose();
}

// ---- Lista del paso
// ---------------------------------------------------------------------------------------------------

void MappingAddPanel::rebuild()
{
    entries_.clear();
    const auto& st = source_.state();
    constexpr std::size_t kMaxParamEntries = 300;
    switch (step_)
    {
    case Step::Action:
        for (const auto& c : addActionChoices())
            entries_.push_back({std::to_string(static_cast<int>(c.action)),
                                c.enabled ? c.text
                                          : i18n::tr("app.mapping.add.entry.disabled",
                                                     {{"action", c.text}, {"reason", c.disabledReason}}),
                                c.hint, c.enabled});
        break;
    case Step::Snapshot:
        for (std::size_t i = 0; i < st.snapshots.size(); ++i)
            entries_.push_back(
                {"sn" + std::to_string(st.snapshots[i].id.value),
                 i18n::tr("app.mapping.add.entry.cue", {{"number", i + 1}, {"name", st.snapshots[i].name}}),
                 {},
                 true});
        if (entries_.empty())
            entries_.push_back({"none", i18n::tr("app.mapping.add.empty.cues"), {}, false});
        break;
    case Step::Channel:
    {
        const bool needsPlugins = draft_.action == MapAction::Param || draft_.action == MapAction::Bypass;
        for (std::size_t i = 0; i < st.channels.size(); ++i)
        {
            const bool ok = !needsPlugins || !st.channels[i].slots.empty();
            entries_.push_back(
                {"ch" + std::to_string(st.channels[i].id.value),
                 i18n::tr(ok ? "app.mapping.add.entry.channel" : "app.mapping.add.entry.channelNoPlugins",
                          {{"number", i + 1}, {"name", st.channels[i].name}}),
                 {},
                 ok});
        }
        break;
    }
    case Step::Plugin:
        for (const auto& c : st.channels)
            if (c.id == draft_.channel)
                for (const auto& slot : c.slots)
                    entries_.push_back({"pl" + std::to_string(slot.id.value), slot.label, {}, true});
        if (entries_.empty())
            entries_.push_back({"none", i18n::tr("app.mapping.add.empty.plugins"), {}, false});
        break;
    case Step::Param:
    {
        const auto detail = source_.pluginDetail(draft_.plugin);
        const auto needle = foldText(searchText_.toStdString());
        std::size_t matches = 0;
        for (const auto& p : detail.params)
        {
            if (p.hidden || p.readOnly)
                continue;
            auto name = p.name;
            for (std::size_t pos = name.find('|'); pos != std::string::npos; pos = name.find('|', pos))
                name.replace(pos, 1, " › ");
            if (!needle.empty() && foldText(name).find(needle) == std::string::npos)
                continue;
            ++matches;
            if (entries_.size() < kMaxParamEntries)
                entries_.push_back({"pa" + std::to_string(p.id.value), name, {}, true});
        }
        if (matches > entries_.size())
            entries_.push_back({"more", i18n::tr("app.mapping.add.tooMany", {{"count", matches}}), {}, false});
        if (entries_.empty())
            entries_.push_back(
                {"none",
                 i18n::tr(detail.params.empty() ? "app.mapping.add.empty.noParams" : "app.mapping.add.empty.noMatch"),
                 {},
                 false});
        break;
    }
    case Step::Source:
        break;
    }

    buttons_.clear();
    for (const auto& e : entries_)
    {
        // En el primer paso la frase corta de cada acción va junto al nombre; el texto de la entrada queda limpio.
        auto b = std::make_unique<ListRowButton>(
            step_ == Step::Action && !e.hint.empty()
                ? tr("app.mapping.add.entry.withHint", {{"entry", e.text}, {"hint", e.hint}})
                : fromStd(e.text));
        b->setStyle(theme(), density());
        b->setEnabled(e.enabled);
        b->setAlpha(e.enabled ? 1.0f : 0.5f);
        help::set(*b, step_ == Step::Action ? "mapping.add-action" : "mapping.add-target");
        if (!e.hint.empty())
            b->setTitle(tr("app.mapping.add.entry.titleWithHint", {{"entry", e.text}, {"hint", e.hint}}));
        const auto id = e.id;
        b->onClick = [this, id]
        {
            if (step_ == Step::Action)
            {
                chooseAction(static_cast<MapAction>(std::strtol(id.c_str(), nullptr, 10)));
                return;
            }
            if (id.size() < 3)
                return; // «none» y «more» no son elegibles
            const auto number = static_cast<std::uint32_t>(std::strtoul(id.c_str() + 2, nullptr, 10));
            if (id.rfind("sn", 0) == 0)
                chooseSnapshot(SnapshotId{number});
            else if (id.rfind("ch", 0) == 0)
                chooseChannel(ChannelId{number});
            else if (id.rfind("pl", 0) == 0)
                choosePlugin(PluginId{number});
            else if (id.rfind("pa", 0) == 0)
                chooseParam(ParamId{number});
        };
        rows_.addAndMakeVisible(*b);
        buttons_.push_back(std::move(b));
    }
}

// ---- Disposición y pintura
// -----------------------------------------------------------------------------------------------

void MappingAddPanel::styleChanged()
{
    for (auto* b : {&back_, &cancel_, &kindCc_, &kindNote_, &kindPc_, &invertedToggle_, &learnButton_, &addManual_})
        b->setStyle(theme(), density());
    from_->setStyle(theme(), density());
    to_->setStyle(theme(), density());
    midiChannel_->setStyle(theme(), density());
    for (auto& b : buttons_)
        b->setStyle(theme(), density());
    search_.setTextToShowWhenEmpty(tr("app.mapping.add.search"), theme().textSecondary());
    resized();
    repaint();
}

void MappingAddPanel::layoutSource()
{
    if (step_ != Step::Source)
        return;
    const auto m = metricsFor(density());
    const int ctl = m.controlHeight;
    const int lh = lineHeightOf(m);
    const bool isParam = draft_.action == MapAction::Param;
    const auto inner = box_.reduced(m.margin);

    // Alto que pide el formulario: con la ventana más baja se aprietan los huecos y «Invertido» sube a la fila del
    // rango.
    const int rangeNeeds =
        from_->idealWidth() + to_->idealWidth() + std::max(invertedToggle_.idealWidth(), ctl * 3) + 2 * m.gap;
    const bool canMerge = isParam && inner.getWidth() >= rangeNeeds;
    const auto needed = [&](int gap, bool merge)
    {
        int h = lh + gap + 2 * lh + gap; // título y resumen del borrador
        h += ctl + gap;                  // Atrás y Cancelar
        h += ctl + gap + ctl + gap;      // tipo de mensaje y canal MIDI con número
        if (isParam)
            h += ctl + gap + (merge ? 0 : ctl + gap); // rango (De y A) e «Invertido»
        h += lh + gap + ctl;                          // aviso y botones de acción
        return h;
    };
    int gap = m.gap;
    bool merge = false;
    if (needed(gap, merge) > inner.getHeight() && canMerge)
        merge = true;
    if (needed(gap, merge) > inner.getHeight())
        gap = std::max(2, m.gap / 2);
    if (needed(gap, merge) > inner.getHeight() && canMerge)
        merge = true;

    auto area = inner;
    area.removeFromTop(lh + gap); // título
    hintArea_ = area.removeFromTop(lh * 2);
    area.removeFromTop(gap);
    auto bottom = area.removeFromBottom(ctl); // Atrás / Cancelar
    area.removeFromBottom(gap);

    // Tipo de mensaje
    auto kinds = area.removeFromTop(ctl);
    const auto allowed = allowedSourceKinds(draft_.action);
    for (const auto kind : {MidiSourceKind::ControlChange, MidiSourceKind::Note, MidiSourceKind::ProgramChange})
    {
        auto& b = kindButton(kind);
        const bool ok = std::find(allowed.begin(), allowed.end(), kind) != allowed.end();
        b.setVisible(ok);
        b.setSelected(draft_.kind == kind);
        if (ok)
        {
            const int w = std::max(ctl * 2, b.idealWidth());
            b.setBounds(kinds.removeFromLeft(w));
            kinds.removeFromLeft(gap);
        }
    }
    area.removeFromTop(gap);

    // Canal MIDI y número
    auto channelRow = area.removeFromTop(ctl);
    const int numberW = std::max(ctl * 2, 96);
    number_.setBounds(channelRow.removeFromRight(numberW));
    channelRow.removeFromRight(gap);
    numberLabelArea_ =
        channelRow.removeFromRight(textWidth(theme().uiFont(density()), tr("app.mapping.add.number")) + gap);
    midiChannel_->setBounds(channelRow);
    area.removeFromTop(gap);

    // Rango (sólo parámetros)
    from_->setVisible(isParam);
    to_->setVisible(isParam);
    invertedToggle_.setVisible(isParam);
    if (isParam)
    {
        auto rangeRow = area.removeFromTop(ctl);
        const int invW = std::max(invertedToggle_.idealWidth(), ctl * 3);
        if (merge)
            invertedToggle_.setBounds(rangeRow.removeFromRight(invW));
        if (merge)
            rangeRow.removeFromRight(gap);
        const int half = (rangeRow.getWidth() - gap) / 2;
        from_->setBounds(rangeRow.removeFromLeft(half));
        rangeRow.removeFromLeft(gap);
        to_->setBounds(rangeRow);
        area.removeFromTop(gap);
        if (!merge)
        {
            invertedToggle_.setBounds(area.removeFromTop(ctl).withWidth(invW));
            area.removeFromTop(gap);
        }
    }

    // Aviso de lo que falta
    problemArea_ = area.removeFromTop(lh);
    area.removeFromTop(gap);
    auto actions = area.removeFromTop(ctl);
    const int bw = std::max(ctl * 3, 130);
    addManual_.setBounds(actions.removeFromRight(bw));
    actions.removeFromRight(gap);
    learnButton_.setBounds(actions.removeFromRight(bw));
    const bool canAdd = !opsToAdd(draft_, source_.state()).empty();
    addManual_.setEnabled(canAdd);
    addManual_.setAlpha(canAdd ? 1.0f : 0.5f);
    const bool canLearn = !opsToLearnDraft(draft_, source_.state()).empty();
    learnButton_.setEnabled(canLearn);
    learnButton_.setAlpha(canLearn ? 1.0f : 0.5f);

    // Atrás y Cancelar
    const int sw = std::max(ctl * 3, 120);
    cancel_.setBounds(bottom.removeFromRight(sw));
    bottom.removeFromRight(gap);
    back_.setBounds(bottom.removeFromRight(sw));
}

void MappingAddPanel::resized()
{
    const auto m = metricsFor(density());
    const int ctl = m.controlHeight;
    const int lh = lineHeightOf(m);
    const bool form = step_ == Step::Source;
    // WS-144: los pasos con lista (acción, canal, parámetro…) usan casi todo el alto: ≥ 12 filas de parámetros a 768
    // px.
    const int wanted = form ? ctl * 16 + 200 : ctl * 20;
    const int w = std::min(getWidth() - 2 * m.margin, std::max(wanted, 520));
    const int h = form ? getHeight() - 2 * m.margin : getHeight() - m.gap;
    box_ = juce::Rectangle<int>(std::max(w, 0), std::max(h, 0)).withCentre(getLocalBounds().getCentre());

    back_.setVisible(step_ != Step::Action);
    viewport_.setVisible(!form);
    search_.setVisible(step_ == Step::Param);
    // Los controles del paso «Origen» sólo se ven en él; `layoutSource` afina cuáles (tipos de mensaje y rango).
    for (auto* c :
         std::initializer_list<juce::Component*>{&number_, &kindCc_, &kindNote_, &kindPc_, &learnButton_, &addManual_,
                                                 from_.get(), to_.get(), &invertedToggle_, midiChannel_.get()})
        c->setVisible(form);
    if (form)
    {
        layoutSource();
        return;
    }

    // Fila de arriba: título, búsqueda (parámetros), Atrás y Cancelar. Debajo, lo elegido hasta ahora y la lista.
    auto area = box_.reduced(m.gap);
    auto head = area.removeFromTop(ctl);
    area.removeFromTop(m.gap / 2);
    hintArea_ = area.removeFromTop(lh);
    area.removeFromTop(m.gap / 2);
    problemArea_ = {};
    const int sw = std::max(ctl * 3, 120);
    cancel_.setBounds(head.removeFromRight(sw));
    head.removeFromRight(m.gap);
    if (step_ != Step::Action)
    {
        back_.setBounds(head.removeFromRight(sw));
        head.removeFromRight(m.gap);
    }
    const int titleW =
        std::clamp(textWidth(theme().uiFont(density(), true), title()) + 2 * m.gap, 3 * ctl, head.getWidth());
    titleArea_ = head.removeFromLeft(titleW);
    if (step_ == Step::Param)
        search_.setBounds(head.withTrimmedLeft(0));
    viewport_.setBounds(area);
    // Filas alineadas a la izquierda, a todo el ancho, de un objetivo táctil de alto y separadas por una línea.
    const int rowH = ctl;
    const int pitch = rowH + 1;
    const int contentW = std::max(0, viewport_.getMaximumVisibleWidth());
    rows_.setSize(contentW, std::max(static_cast<int>(buttons_.size()) * pitch, area.getHeight()));
    for (std::size_t i = 0; i < buttons_.size(); ++i)
        buttons_[i]->setBounds(0, static_cast<int>(i) * pitch, contentW, rowH);
}

void MappingAddPanel::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto m = metricsFor(density());
    paintBox(g, t, box_);
    const int lh = lineHeightOf(m);
    auto inner = box_.reduced(m.margin);
    g.setColour(t.textPrimary());
    g.setFont(t.uiFont(density(), true));
    if (step_ == Step::Source)
        g.drawFittedText(title(), inner.removeFromTop(lh), juce::Justification::centredLeft, 1);
    else
        g.drawFittedText(title(), titleArea_, juce::Justification::centredLeft, 1);

    // Lo elegido hasta ahora
    juce::String crumb;
    const auto& st = source_.state();
    if (step_ != Step::Action)
    {
        // Lo elegido hasta ahora: acción, y según ella el cue, el plugin o el canal, y el parámetro. Cada combinación
        // posible tiene su plantilla (la acción de recuperar un cue no lleva plugin ni parámetro y al revés).
        const auto action = mapActionLabel(draft_.action);
        std::optional<std::string> cue;
        std::optional<std::string> target;
        std::optional<std::string> param;
        if (draft_.action == MapAction::RecallSnapshot && draft_.snapshot.isValid())
            cue = snapshotTargetText(st, draft_.snapshot);
        if ((draft_.action == MapAction::Param || draft_.action == MapAction::Bypass) && draft_.plugin.isValid())
            target = pluginTargetText(st, draft_.plugin);
        else if (draft_.channel.isValid() && (draft_.action == MapAction::Mute || draft_.action == MapAction::Param ||
                                              draft_.action == MapAction::Bypass))
            target = channelTargetText(st, draft_.channel);
        if (draft_.action == MapAction::Param && draft_.param)
        {
            std::string name;
            for (const auto& p : source_.pluginDetail(draft_.plugin).params)
                if (p.id == *draft_.param)
                    name = p.name;
            for (std::size_t pos = name.find('|'); pos != std::string::npos; pos = name.find('|', pos))
                name.replace(pos, 1, " › ");
            param = name.empty() ? std::to_string(draft_.param->value) : name;
        }
        if (cue)
            crumb = tr("app.mapping.add.crumb.cue", {{"action", action}, {"cue", *cue}});
        else if (target && param)
            crumb =
                tr("app.mapping.add.crumb.targetParam", {{"action", action}, {"target", *target}, {"param", *param}});
        else if (target)
            crumb = tr("app.mapping.add.crumb.target", {{"action", action}, {"target", *target}});
        else if (param)
            crumb = tr("app.mapping.add.crumb.param", {{"action", action}, {"param", *param}});
        else
            crumb = fromStd(action);
    }
    g.setColour(t.textSecondary());
    g.setFont(t.uiFont(density()));
    if (step_ == Step::Source)
    {
        // Dos líneas independientes (lo elegido y la instrucción): no se reordenan entre sí.
        g.drawFittedText(crumb + "\n" + tr("app.mapping.add.hint"), hintArea_, juce::Justification::topLeft, 2);
        console::drawHeader(g, t, density(), tr("app.mapping.add.number"), numberLabelArea_,
                            juce::Justification::centredRight);
        if (!problemArea_.isEmpty())
        {
            g.setColour(t.warnText());
            g.setFont(t.uiFont(density(), true));
            g.drawFittedText(problem(), problemArea_, juce::Justification::centredLeft, 1);
        }
    }
    else
    {
        g.drawFittedText(crumb, hintArea_, juce::Justification::centredLeft, 1);
    }
}

void MappingAddPanel::mouseUp(const juce::MouseEvent& e)
{
    if (!box_.contains(e.getPosition()) && onClose)
        onClose(); // tocar el velo cancela
}

bool MappingAddPanel::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        if (step_ == Step::Action)
        {
            if (onClose)
                onClose();
        }
        else
        {
            back();
        }
        return true;
    }
    return false;
}
} // namespace backlinedsp::ui
