#include "backlinedsp/ui/MappingView.h"

#include "backlinedsp/ui/ConsoleStyle.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/KeyBridge.h"
#include "backlinedsp/ui/MappingPanels.h"

#include <algorithm>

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

/// «acción · objetivo» (o sólo la acción si no hay objetivo): lo que hace una fila, para los nombres accesibles.
juce::String whatOf(const MappingRow& row)
{
    return row.target.empty() ? fromStd(row.actionText)
                              : tr("app.mapping.row.what", {{"action", row.actionText}, {"target", row.target}});
}

int textWidth(const juce::Font& font, const juce::String& text)
{
    return juce::GlyphArrangement::getStringWidthInt(font, text);
}

bool runsOnMac()
{
    return (juce::SystemStats::getOperatingSystemType() & juce::SystemStats::MacOSX) != 0;
}

int lineHeightOf(const DensityMetrics& m)
{
    return m.fontHeight + 6;
}

/// Colores del campo «Filtrar por texto» con los tokens del tema (sin ellos JUCE lo pinta oscuro también en el tema
/// claro).
void styleFilterEditor(juce::TextEditor& e, const Theme& t)
{
    e.setColour(juce::TextEditor::backgroundColourId, t.surface());
    e.setColour(juce::TextEditor::textColourId, t.textPrimary());
    e.setColour(juce::TextEditor::outlineColourId, t.outline());
    e.setColour(juce::TextEditor::focusedOutlineColourId, t.focusRing());
    e.setColour(juce::TextEditor::highlightColourId, t.selection());
    e.setColour(juce::TextEditor::highlightedTextColourId, t.stateText(ControlState::Selected));
    e.setColour(juce::CaretComponent::caretColourId, t.textPrimary());
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// MappingRowView
// ---------------------------------------------------------------------------------------------------------------------
MappingRowView::MappingRowView()
{
    addAndMakeVisible(learn_);
    addAndMakeVisible(remove_);
    addAndMakeVisible(range_);
    help::set(learn_, "mapping.row-learn");
    help::set(remove_, "mapping.row-remove");
    help::set(range_, "mapping.row-range");
    learn_.onClick = [this]
    {
        if (onLearn)
            onLearn(row_);
    };
    remove_.onClick = [this]
    {
        if (onRemove)
            onRemove(row_);
    };
    range_.onClick = [this]
    {
        if (onRange)
            onRange(row_);
    };
}

int MappingRowView::preferredHeight(Density density)
{
    const auto m = metricsFor(density);
    return std::max(m.controlHeight, 2 * lineHeightOf(m)) + m.gap;
}

void MappingRowView::setRow(const MappingRow& row, bool editable, bool keyCapture)
{
    const bool same = row == row_ && editable == editable_ && keyCapture == keyCapture_;
    if (same)
        return;
    row_ = row;
    editable_ = editable;
    keyCapture_ = keyCapture;
    updateTexts();
    resized();
    repaint();
}

void MappingRowView::updateTexts()
{
    const bool busy = row_.learning || row_.capturing;
    const auto what = whatOf(row_);
    const auto whatText = what.toStdString();
    setTitle(tr("app.mapping.row.title", {{"source", row_.sourceText}, {"detail", row_.detail}, {"what", whatText}}));

    const bool isKey = row_.kind == MappingRow::Kind::SnapshotKey;
    juce::String learnText;
    if (isKey)
        learnText = row_.capturing ? tr("app.cues.key.press")
                                   : (row_.assigned ? tr("app.mapping.row.change") : tr("app.mapping.row.assign"));
    else
        learnText = row_.learning ? tr("app.mapping.row.cancel") : tr("app.mapping.row.learn");
    learn_.setText(learnText);
    learn_.setSelected(busy);
    learn_.setTitle(tr("app.mapping.row.labelled", {{"label", learnText.toStdString()}, {"what", whatText}}));
    learn_.setVisible(!row_.readOnly);
    bool learnEnabled = busy || editable_;
    if (isKey && !keyCapture_ && !row_.capturing)
        learnEnabled = false; // sin teclado físico no hay captura (Táctil)
    // Atenuado por alfa, como el resto de la app (SHOW y sin posibilidad se ven igual que en Ajustes o I/O).
    constexpr float kDimmed = 0.5f;
    learn_.setEnabled(learnEnabled);
    learn_.setAlpha(learnEnabled ? 1.0f : kDimmed);

    remove_.setTitle(tr("app.mapping.row.remove.title", {{"what", whatText}}));
    remove_.setVisible(!row_.readOnly);
    const bool removeEnabled = editable_ && row_.assigned && !busy;
    remove_.setEnabled(removeEnabled);
    remove_.setAlpha(removeEnabled ? 1.0f : kDimmed);
    range_.setTitle(tr("app.mapping.row.range.title", {{"what", whatText}}));
    range_.setVisible(row_.hasOptions && row_.assigned && !row_.readOnly);
    const bool rangeEnabled = editable_ && !busy;
    range_.setEnabled(rangeEnabled);
    range_.setAlpha(rangeEnabled ? 1.0f : kDimmed);
}

void MappingRowView::styleChanged()
{
    learn_.setStyle(theme(), density());
    remove_.setStyle(theme(), density());
    range_.setStyle(theme(), density());
    resized();
    repaint();
}

void MappingRowView::resized()
{
    const auto m = metricsFor(density());
    const int pad = m.gap;
    columns_ = planMappingColumns(std::max(0, getWidth() - 2 * pad), m.controlHeight, m.gap);
    const int by = (getHeight() - m.controlHeight) / 2;
    learn_.setBounds(pad + columns_.learnX, by, columns_.learnW, m.controlHeight);
    remove_.setBounds(pad + columns_.removeX, by, columns_.removeW, m.controlHeight);
    range_.setBounds(pad + columns_.rangeX, by, columns_.rangeW, m.controlHeight);
}

void MappingRowView::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto m = metricsFor(density());
    const auto bounds = getLocalBounds().toFloat().reduced(1.0f);
    const float radius = t.cornerRadius();
    const bool busy = row_.learning || row_.capturing;

    g.setColour(busy ? t.surfaceRaised() : (row_.assigned ? t.surface() : t.background()));
    g.fillRoundedRectangle(bounds, radius);
    g.setColour(busy ? t.selection() : t.outline());
    g.drawRoundedRectangle(bounds, radius, busy ? t.emphasisBorder() : t.hairline());

    const int pad = m.gap;
    const int lh = lineHeightOf(m);
    const int textBlock = lh * columns_.textLines;
    const int top = (getHeight() - textBlock) / 2;
    const auto primary = row_.assigned || row_.readOnly ? t.textPrimary() : t.textSecondary();
    const auto warn = t.warnText();
    const auto ok = t.okText();

    const auto draw = [&](const MappingColumns::Span& span, const std::string& text, const juce::Font& font,
                          juce::Colour colour, juce::Justification just = juce::Justification::centredLeft)
    {
        if (span.w <= 0 || text.empty())
            return;
        g.setColour(colour);
        g.setFont(font);
        g.drawFittedText(fromStd(text), pad + span.x, top + span.line * lh, span.w, lh, just, 1, 1.0f);
    };

    draw(columns_.source, row_.sourceText, t.uiFont(density(), true), primary);
    if (row_.learning)
        draw(columns_.detail, i18n::tr("app.mapping.learning"), t.uiFont(density(), true), ok);
    else if (row_.capturing)
        draw(columns_.detail, i18n::tr("app.cues.key.press"), t.uiFont(density(), true), ok);
    else
        // WS-141: el identificador MIDI («CC 7 · canal 1») es mono; «Sin asignar» es una frase.
        if (row_.assigned)
            draw(columns_.detail, row_.detail, t.monoFont(density()), primary);
        else
            draw(columns_.detail, row_.detail, t.uiFont(density()), t.textSecondary());
    draw(columns_.action, row_.actionText, t.uiFont(density()), primary);
    draw(columns_.target, row_.target, t.uiFont(density()), row_.broken ? warn : primary);
    draw(columns_.options, row_.options, t.uiFont(density()), t.textSecondary());
    draw(columns_.value, row_.lastValue, t.monoFont(density()), t.textSecondary(), juce::Justification::centredRight);
    if (row_.readOnly)
    {
        g.setColour(t.textSecondary());
        g.setFont(t.uiFont(density()));
        g.drawFittedText(tr("app.mapping.row.readOnly"), pad + columns_.removeX, top,
                         getWidth() - 2 * pad - columns_.removeX, lh, juce::Justification::centredRight, 1, 1.0f);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// MappingView
// ---------------------------------------------------------------------------------------------------------------------
MappingView::MappingView(IRackSource& source) : source_(source)
{
    setTitle(tr("app.mapping.title"));
    addAndMakeVisible(filterEditor_);
    addAndMakeVisible(allSources_);
    for (int i = 0; i < kMapSourceCount; ++i)
    {
        const auto src = static_cast<MapSource>(i);
        auto chip = std::make_unique<WsButton>(fromStd(mapSourceChip(src)));
        chip->setTitle(tr("app.mapping.filter.bySource", {{"source", mapSourceLabel(src)}}));
        help::set(*chip, "mapping.source-chip");
        chip->onClick = [this, src]
        { setSourceFilter(filter_.source && *filter_.source == src ? std::nullopt : std::optional<MapSource>(src)); };
        addAndMakeVisible(*chip);
        chips_.push_back(std::move(chip));
    }
    addAndMakeVisible(unassigned_);
    addAndMakeVisible(settingsLink_);
    addAndMakeVisible(channelSelect_);
    addAndMakeVisible(sourceSelect_);
    addChildComponent(reassign_);
    addChildComponent(reassignCancel_);
    addAndMakeVisible(addButton_);
    addChildComponent(cancelLearn_);
    addAndMakeVisible(viewport_);

    allSources_.setTitle(tr("app.mapping.filter.allSources.title"));
    help::set(allSources_, "mapping.all-sources");
    help::set(unassigned_, "mapping.unassigned");
    help::set(settingsLink_, "mapping.settings-link");
    help::set(channelSelect_, "mapping.channel-select");
    help::set(sourceSelect_, "mapping.source-select");
    help::set(reassign_, "mapping.reassign");
    help::set(reassignCancel_, "mapping.reassign-cancel");
    help::set(addButton_, "mapping.add");
    help::set(cancelLearn_, "mapping.cancel-learn");
    help::set(filterEditor_, "mapping.filter");
    unassigned_.setText(tr("app.mapping.filter.unassigned"));
    unassigned_.setTitle(tr("app.mapping.filter.unassigned.title"));
    settingsLink_.setText(tr("app.mapping.settingsLink"));
    settingsLink_.setTitle(tr("app.mapping.settingsLink.title"));
    channelSelect_.setTitle(tr("app.mapping.filter.channel.title"));
    sourceSelect_.setTitle(tr("app.mapping.filter.source.title"));
    {
        std::vector<SelectOption> sources;
        sources.push_back({1, i18n::tr("app.mapping.source.all"), false, false, false, 0});
        for (int i = 0; i < kMapSourceCount; ++i)
            sources.push_back({i + 2, mapSourceLabel(static_cast<MapSource>(i)), false, false, false, 0});
        sourceSelect_.setOptions(std::move(sources));
        sourceSelect_.setText(tr("app.mapping.source.selectAll"));
        sourceSelect_.onChoose = [this](int id)
        { setSourceFilter(id <= 1 ? std::nullopt : std::optional<MapSource>(static_cast<MapSource>(id - 2))); };
        channelSelect_.onChoose = [this](int id)
        {
            const auto& channels = source_.state().channels;
            const auto index = static_cast<std::size_t>(id - 2);
            setChannelFilter(id <= 1 || index >= channels.size() ? std::nullopt
                                                                 : std::optional<ChannelId>(channels[index].id));
        };
    }
    addButton_.setText(tr("app.mapping.add"));
    addButton_.setTitle(tr("app.mapping.add.title"));
    cancelLearn_.setText(tr("app.mapping.cancelLearn"));
    reassign_.setText(tr("app.mapping.reassign"));
    reassignCancel_.setText(tr("app.mapping.reassignCancel"));

    filterEditor_.setMultiLine(false);
    filterEditor_.setReturnKeyStartsNewLine(false);
    filterEditor_.setJustification(juce::Justification::centredLeft);
    filterEditor_.setTextToShowWhenEmpty(tr("app.mapping.filter.text"), theme().textSecondary());
    filterEditor_.setTitle(tr("app.mapping.filter.text.title"));
    styleFilterEditor(filterEditor_, theme());
    filterEditor_.onTextChange = [this] { setFilterText(filterEditor_.getText()); };
    filterEditor_.onEscapeKey = [this] { filterEditor_.setText({}, true); };

    allSources_.onClick = [this] { setSourceFilter(std::nullopt); };
    unassigned_.onClick = [this] { setShowUnassigned(!filter_.showUnassigned); };
    settingsLink_.onClick = [this]
    {
        if (onOpenSettings)
            onOpenSettings();
    };
    addButton_.onClick = [this] { openAdd(); };
    cancelLearn_.onClick = [this]
    {
        learn_.cancel();
        report(source_.cancelLearn());
        refresh();
    };
    reassign_.onClick = [this] { confirmKeyReassign(); };
    reassignCancel_.onClick = [this] { cancelKeyReassign(); };

    help::set(content_, "mapping.table");
    viewport_.setViewedComponent(&content_, false);
    viewport_.setScrollBarsShown(true, false);
    viewport_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover);
    refresh();
}

MappingView::~MappingView()
{
    viewport_.setViewedComponent(nullptr, false);
}

MappingRowView* MappingView::rowView(int index)
{
    return index >= 0 && index < rowCount() ? rowViews_[static_cast<std::size_t>(index)].get() : nullptr;
}

MappingRowView* MappingView::rowViewById(const std::string& id)
{
    for (auto& v : rowViews_)
        if (v->row().id == id)
            return v.get();
    return nullptr;
}

juce::String MappingView::lockText() const
{
    return fromStd(mappingLockText(showMode_, linked_));
}

juce::String MappingView::countText() const
{
    return fromStd(mappingCountText(allRows_, shown_));
}

juce::String MappingView::emptyText() const
{
    return shown_.empty() ? fromStd(mappingEmptyText(filter_)) : juce::String();
}

std::string MappingView::paramName(const ParamAddress& address) const
{
    const auto detail = source_.pluginDetail(address.plugin);
    for (const auto& p : detail.params)
        if (p.id == address.param)
            return p.name;
    return {};
}

bool MappingView::keyCaptureAvailable() const noexcept
{
    return density() != Density::Touch; // sin teclado físico no hay nada que capturar
}

void MappingView::styleChanged()
{
    for (auto* b :
         {&allSources_, &unassigned_, &settingsLink_, &reassign_, &reassignCancel_, &addButton_, &cancelLearn_})
        b->setStyle(theme(), density());
    styleOverlays();
    for (auto& c : chips_)
        c->setStyle(theme(), density());
    channelSelect_.setStyle(theme(), density());
    sourceSelect_.setStyle(theme(), density());
    for (auto& r : rowViews_)
        r->setStyle(theme(), density());
    styleFilterEditor(filterEditor_, theme());
    filterEditor_.applyFontToAllText(theme().uiFont(density()));
    filterEditor_.setTextToShowWhenEmpty(tr("app.mapping.filter.text"), theme().textSecondary());
    resized();
    repaint();
}

// ---- Estado
// ----------------------------------------------------------------------------------------------------------

void MappingView::refresh()
{
    const auto& st = source_.state();
    linked_ = st.connection == ConnectionStatus::Connected;
    showMode_ = st.showMode;
    editable_ = mappingEditable(showMode_, linked_);
    activity_.observe(st.control.lastMessage);
    learn_.update(st.control.learnArmed, juce::Time::getMillisecondCounter());
    if (!capturingRow_.empty() && rowViewById(capturingRow_) == nullptr && !conflict_)
        endCapture(); // la fila de la captura desapareció (snapshot borrado, filtro)
    if (filter_.channel)
    {
        const bool exists = std::any_of(st.channels.begin(), st.channels.end(),
                                        [&](const ChannelView& c) { return c.id == *filter_.channel; });
        if (!exists)
            filter_.channel.reset();
    }
    addButton_.setAlpha(editable_ ? 1.0f : 0.5f); // atenuado, pero tocable: avisa del bloqueo
    if (!editable_)
    {
        closeAdd(); // con SHOW (o sin enlace) los paneles de edición se cierran
        closeRange();
    }
    updateChannelSelect();
    rebuildRows(false);
    revealIfNew();
    refreshHeader();
}

void MappingView::tick(juce::uint32 nowMs)
{
    const auto& st = source_.state();
    if (learn_.update(st.control.learnArmed, nowMs))
        refresh();
}

void MappingView::refreshHeader()
{
    const auto before = header_;
    header_ = describeMappingHeader(source_.state(), source_.midiDevices(), linked_, learn_.active());
    const bool lineNow = !keyMessage().isEmpty() || !header_.learnLine.empty() || learn_.active() ||
                         !header_.error.empty() || !lockText().isEmpty();
    const bool lineBefore = !lineArea_.isEmpty();
    if (before != header_ || lineNow != lineBefore)
    {
        resized();
        repaint();
    }
    else
    {
        repaint(statusArea_.getUnion(lineArea_));
        repaint(titleArea_);
    }
}

void MappingView::updateChannelSelect()
{
    // «Canal: Todos ▾» con la misma lista de antes: número, nombre y marca de color; la vigente va marcada.
    const auto& st = source_.state();
    std::vector<SelectOption> options;
    options.push_back({1, i18n::tr("app.mapping.channel.all"), !filter_.channel, false, false, 0});
    auto text = tr("app.mapping.channel.selectAll");
    int number = 0;
    for (const auto& c : st.channels)
    {
        ++number;
        const bool ticked = filter_.channel && *filter_.channel == c.id;
        options.push_back({number + 1, i18n::tr("app.mapping.channel.option", {{"number", number}, {"name", c.name}}),
                           ticked, false, false, c.colourArgb});
        if (ticked)
            text = tr("app.mapping.channel.select", {{"number", number}, {"name", c.name}});
    }
    if (channelSelect_.options() != options || channelSelect_.text() != text)
    {
        channelSelect_.setOptions(std::move(options));
        channelSelect_.setText(text);
        channelSelect_.setSelected(filter_.channel.has_value());
        resized();
    }
}

void MappingView::rebuildRows(bool force)
{
    MappingBuildOptions options;
    options.paramName = [this](const ParamAddress& a) { return paramName(a); };
    options.learningRow = learn_.target();
    options.capturingRow = capturingRow_;
    options.activity = &activity_;
    options.mac = runsOnMac();
    auto all = buildMappingRows(source_.state(), options);
    auto shown = filterMappingRows(all, filter_);
    const bool countChanged = shown.size() != rowViews_.size();
    allRows_ = std::move(all);
    shown_ = std::move(shown);
    if (countChanged || force)
    {
        while (rowViews_.size() > shown_.size())
            rowViews_.pop_back();
        while (rowViews_.size() < shown_.size())
        {
            auto view = std::make_unique<MappingRowView>();
            view->setStyle(theme(), density());
            view->onLearn = [this](const MappingRow& r) { learn(r); };
            view->onRemove = [this](const MappingRow& r) { remove(r); };
            view->onRange = [this](const MappingRow& r) { openRange(r); };
            content_.addAndMakeVisible(*view);
            rowViews_.push_back(std::move(view));
        }
    }
    for (std::size_t i = 0; i < shown_.size(); ++i)
        rowViews_[i]->setRow(shown_[i], editable_, keyCaptureAvailable());
    if (countChanged || force)
    {
        layoutRows();
        repaint();
    }
    updateFilterButtons();
}

void MappingView::updateFilterButtons()
{
    allSources_.setSelected(!filter_.source);
    for (int i = 0; i < kMapSourceCount; ++i)
        chips_[static_cast<std::size_t>(i)]->setSelected(filter_.source && static_cast<int>(*filter_.source) == i);
    unassigned_.setSelected(filter_.showUnassigned);
    updateChannelSelect();
    sourceSelect_.setText(filter_.source
                              ? tr("app.mapping.source.select", {{"source", mapSourceLabel(*filter_.source)}})
                              : tr("app.mapping.source.selectAll"));
    sourceSelect_.setSelected(filter_.source.has_value());
}

// ---- Filtro
// ----------------------------------------------------------------------------------------------------------

void MappingView::setFilterText(const juce::String& text)
{
    if (filterEditor_.getText() != text)
        filterEditor_.setText(text, false);
    const auto value = std::string(text.toRawUTF8());
    if (filter_.text == value)
        return;
    filter_.text = value;
    rebuildRows(false);
    refreshHeader();
}

void MappingView::setSourceFilter(std::optional<MapSource> source)
{
    if (filter_.source == source)
        return;
    filter_.source = source;
    rebuildRows(false);
    refreshHeader();
}

void MappingView::setChannelFilter(std::optional<ChannelId> channel)
{
    if (filter_.channel == channel)
        return;
    filter_.channel = channel;
    rebuildRows(false);
    refreshHeader();
}

void MappingView::setShowUnassigned(bool show)
{
    if (filter_.showUnassigned == show)
        return;
    filter_.showUnassigned = show;
    rebuildRows(false);
    refreshHeader();
}

// ---- Acciones
// ----------------------------------------------------------------------------------------------------------

void MappingView::report(CommandResult result, const juce::String& okText)
{
    if (onResult)
        onResult(result, okText);
}

void MappingView::runOps(const std::vector<MappingOp>& ops, const juce::String& okText)
{
    CommandResult last = CommandResult::NoChange;
    for (const auto& op : ops)
    {
        last = applyMappingOp(source_, op);
        if (last != CommandResult::Ok && last != CommandResult::NoChange)
        {
            report(last);
            return;
        }
    }
    report(last == CommandResult::NoChange ? CommandResult::NoChange : CommandResult::Ok, okText);
}

void MappingView::learn(const MappingRow& row)
{
    if (row.learning)
    {
        learn_.cancel();
        report(source_.cancelLearn());
        refresh();
        return;
    }
    if (row.kind == MappingRow::Kind::SnapshotKey)
    {
        beginKeyCapture(row);
        return;
    }
    if (!editable_)
    {
        report(CommandResult::Locked); // con SHOW (o sin enlace) la tabla no se edita aunque se llame a esto
        return;
    }
    const auto ops = opsToLearn(row);
    if (ops.empty())
        return;
    cancelKeyCapture();
    const auto result = applyMappingOp(source_, ops.front());
    report(result);
    if (result == CommandResult::Ok)
        learn_.start(row.id, juce::Time::getMillisecondCounter());
    refresh();
}

void MappingView::remove(const MappingRow& row)
{
    if (!editable_)
    {
        report(CommandResult::Locked);
        return;
    }
    const auto ops = opsToRemove(row);
    if (ops.empty())
        return;
    runOps(ops, row.kind == MappingRow::Kind::SnapshotKey ? tr("app.cues.status.keyRemoved")
                                                          : tr("app.mapping.status.removed"));
    refresh();
}

// ---- Captura de tecla
// --------------------------------------------------------------------------------------------------

void MappingView::endCapture()
{
    const bool wasActive = !capturingRow_.empty() || conflict_.has_value() || keyReason_.isNotEmpty();
    capturingRow_.clear();
    conflict_.reset();
    keyReason_ = {};
    reassign_.setVisible(false);
    reassignCancel_.setVisible(false);
    setWantsKeyboardFocus(false);
    if (wasActive)
        refresh();
}

void MappingView::beginKeyCapture(const MappingRow& row)
{
    if (row.kind != MappingRow::Kind::SnapshotKey)
        return;
    if (!keyCaptureAvailable())
    {
        if (onStatus)
            onStatus(tr("app.cues.key.noCaptureTouch"), NoticeClass::CommandError);
        return;
    }
    if (!editable_)
    {
        // Pasa por la fuente: es ella quien responde «bloqueado por modo SHOW», como en Cues.
        std::string current;
        for (const auto& sn : source_.state().snapshots)
            if (sn.id == row.snapshot)
                current = sn.keyTrigger;
        report(source_.setSnapshotKeyTrigger(row.snapshot, current));
        return;
    }
    if (learn_.active())
    {
        learn_.cancel();
        report(source_.cancelLearn());
    }
    conflict_.reset();
    keyReason_ = {};
    capturingRow_ = row.id;
    setWantsKeyboardFocus(true);
    grabKeyboardFocus();
    refresh();
}

void MappingView::cancelKeyCapture()
{
    if (capturingRow_.empty() && !conflict_)
        return;
    endCapture();
}

bool MappingView::handleCaptureKey(const KeyChord& chord)
{
    if (capturingRow_.empty())
        return false;
    const auto it =
        std::find_if(allRows_.begin(), allRows_.end(), [&](const MappingRow& r) { return r.id == capturingRow_; });
    if (it == allRows_.end())
    {
        endCapture();
        return true;
    }
    const MappingRow row = *it;
    const auto step = stepKeyCapture(source_.state(), row.snapshot, chord);
    switch (step.kind)
    {
    case KeyCaptureStep::Kind::Cancel:
        endCapture();
        break;
    case KeyCaptureStep::Kind::Clear:
        endCapture();
        runOps(opsToRemove(row), tr("app.cues.status.keyRemoved"));
        refresh();
        break;
    case KeyCaptureStep::Kind::Reject:
        keyReason_ = fromStd(step.reason);
        if (onStatus)
            onStatus(keyReason_, NoticeClass::CommandError);
        refresh();
        refreshHeader();
        break;
    case KeyCaptureStep::Kind::Same:
        endCapture();
        if (onStatus)
            onStatus(tr("app.cues.status.sameKey"), NoticeClass::CommandError);
        break;
    case KeyCaptureStep::Kind::Conflict:
        capturingRow_.clear();
        keyReason_ = {};
        conflict_ = step.assessment;
        conflictChord_ = chord;
        conflictFor_ = row.snapshot;
        reassign_.setVisible(true);
        reassignCancel_.setVisible(true);
        refresh();
        resized();
        break;
    case KeyCaptureStep::Kind::Assign:
    {
        endCapture();
        runOps(opsToSetKey(row, step.assessment.text),
               tr("app.cues.status.keyAssigned", {{"key", snapshotKeyText(step.assessment.text, runsOnMac())}}));
        refresh();
        break;
    }
    }
    return true;
}

void MappingView::confirmKeyReassign()
{
    if (!conflict_)
        return;
    const auto verdict = *conflict_;
    const auto text = formatKeyChord(conflictChord_);
    const auto snapshot = conflictFor_;
    endCapture();
    // Primero se quita al otro: así nunca hay dos snapshots con la misma tecla en la sesión (como en Cues).
    const auto freed = source_.setSnapshotKeyTrigger(verdict.other, "");
    if (freed != CommandResult::Ok && freed != CommandResult::NoChange)
    {
        report(freed);
        return;
    }
    report(source_.setSnapshotKeyTrigger(snapshot, text),
           tr("app.cues.status.keyReassigned",
              {{"key", snapshotKeyText(text, runsOnMac())}, {"name", verdict.otherName}}));
    refresh();
}

void MappingView::cancelKeyReassign()
{
    endCapture();
}

juce::String MappingView::keyMessage() const
{
    if (conflict_)
        return fromStd(keyInUseText(*conflict_));
    if (!capturingRow_.empty())
        return keyReason_.isNotEmpty() ? tr("app.cues.key.captureReason", {{"reason", keyReason_.toStdString()}})
                                       : tr("app.mapping.key.capturing");
    return {};
}

bool MappingView::keyPressed(const juce::KeyPress& key)
{
    if (capturingRow_.empty())
        return false;
    handleCaptureKey(chordFromKeyPress(key)); // en captura todas las teclas son de la captura
    return true;
}

void MappingView::focusLost(FocusChangeType)
{
    if (!capturingRow_.empty() && !hasKeyboardFocus(true))
        cancelKeyCapture();
}

// ---- Añadir asignación y rango (etapa d2)
// ---------------------------------------------------------------------------------

void MappingView::armReveal(juce::uint32 windowMs)
{
    knownBindings_.clear();
    for (const auto& b : source_.state().control.bindings)
        knownBindings_.push_back(b.id);
    revealNew_ = true;
    revealUntilMs_ = juce::Time::getMillisecondCounter() + windowMs;
}

void MappingView::revealIfNew()
{
    if (!revealNew_)
        return;
    const auto now = juce::Time::getMillisecondCounter();
    if (static_cast<std::int32_t>(now - revealUntilMs_) >= 0)
    {
        revealNew_ = false;
        return;
    }
    const int rowH = MappingRowView::preferredHeight(density());
    for (std::size_t i = 0; i < shown_.size(); ++i)
        if (shown_[i].bindingId != 0 &&
            std::find(knownBindings_.begin(), knownBindings_.end(), shown_[i].bindingId) == knownBindings_.end())
        {
            viewport_.setViewPosition(0, std::max(0, static_cast<int>(i) * rowH - rowH));
            revealNew_ = false;
            return;
        }
}

void MappingView::styleOverlays()
{
    if (addPanel_)
        addPanel_->setStyle(theme(), density());
    if (rangePanel_)
        rangePanel_->setStyle(theme(), density());
}

void MappingView::openAdd()
{
    if (!editable_)
    {
        report(CommandResult::Locked);
        return;
    }
    cancelKeyCapture();
    closeRange();
    if (!addPanel_)
    {
        addPanel_ = std::make_unique<MappingAddPanel>(source_);
        addPanel_->setStyle(theme(), density());
        addPanel_->onResult = [this](CommandResult r, const juce::String& okText) { report(r, okText); };
        addPanel_->onClose = [this] { closeAdd(); };
        addPanel_->onLearnStarted = [this]
        {
            learn_.start("+", juce::Time::getMillisecondCounter()); // el binding nuevo aún no tiene fila
            armReveal(35000);
            refresh();
        };
        addPanel_->onAdded = [this] { armReveal(5000); };
        addChildComponent(*addPanel_);
    }
    addPanel_->setBounds(getLocalBounds());
    addPanel_->open(filter_.channel);
}

void MappingView::closeAdd()
{
    if (addPanel_ && addPanel_->isVisible())
    {
        addPanel_->setVisible(false);
        resized();
        repaint();
    }
}

bool MappingView::addOpen() const noexcept
{
    return addPanel_ != nullptr && addPanel_->isVisible();
}

void MappingView::openRange(const MappingRow& row)
{
    if (!editable_)
    {
        report(CommandResult::Locked);
        return;
    }
    if (!row.hasOptions || !row.assigned)
        return;
    closeAdd();
    if (!rangePanel_)
    {
        rangePanel_ = std::make_unique<MappingRangePanel>();
        rangePanel_->setStyle(theme(), density());
        rangePanel_->onCancel = [this] { closeRange(); };
        rangePanel_->onAccept = [this](const MappingRow& r, float min, float max, bool inverted)
        {
            const auto ops = opsToSetRange(r, min, max, inverted);
            closeRange();
            if (ops.empty())
            {
                report(CommandResult::Invalid);
                return;
            }
            runOps(ops, tr("app.mapping.status.rangeChanged"));
            refresh();
        };
        addChildComponent(*rangePanel_);
    }
    rangePanel_->setBounds(getLocalBounds());
    rangePanel_->open(row);
}

void MappingView::closeRange()
{
    if (rangePanel_ && rangePanel_->isVisible())
    {
        rangePanel_->setVisible(false);
        repaint();
    }
}

bool MappingView::rangeOpen() const noexcept
{
    return rangePanel_ != nullptr && rangePanel_->isVisible();
}

// ---- Disposición y pintura
// ---------------------------------------------------------------------------------------------

void MappingView::layoutRows()
{
    const int rowH = MappingRowView::preferredHeight(density());
    const int w = rowsWidth();
    content_.setSize(w, std::max(static_cast<int>(rowViews_.size()) * rowH, viewport_.getMaximumVisibleHeight()));
    for (std::size_t i = 0; i < rowViews_.size(); ++i)
        rowViews_[i]->setBounds(0, static_cast<int>(i) * rowH, w, rowH);
}

int MappingView::rowsWidth() const
{
    return std::max(0, viewport_.getWidth() - viewport_.getScrollBarThickness());
}

juce::String MappingView::indicatorMark() const
{
    return utf8(header_.indicator == MidiIndicator::Ok ? "●  "
                                                       : (header_.indicator == MidiIndicator::Warning ? "▲  " : "○  "));
}

void MappingView::resized()
{
    // WS-144 (H10): la tabla empieza arriba. Fila 1: título, recuento, estado MIDI y último mensaje (en línea si
    // caben), «Añadir asignación» y «Ajustes › MIDI». Fila 2: filtro de texto, fuentes, «Sin asignar» y canales (si no
    // caben juntos, los canales y las fuentes vuelven a su fila). Los huecos entre filas son de medio `gap`.
    const auto m = metricsFor(density());
    const int ctl = m.controlHeight;
    const int lh = lineHeightOf(m);
    const int half = m.gap / 2;
    auto area = getLocalBounds().reduced(m.margin, 0);
    area.removeFromTop(half);
    area.removeFromBottom(half);

    // Fila 1
    auto top = area.removeFromTop(ctl);
    settingsLink_.setBounds(top.removeFromRight(std::max(settingsLink_.idealWidth(), ctl * 3)));
    top.removeFromRight(m.gap);
    addButton_.setBounds(top.removeFromRight(std::max(addButton_.idealWidth(), ctl * 3)));
    top.removeFromRight(m.gap);
    {
        const auto titleFont = theme().uiFontAt(density(), static_cast<float>(m.fontHeight) * 1.3f, true);
        const int titleNeed = textWidth(titleFont, tr("app.mapping.title")) + m.gap +
                              textWidth(theme().uiFont(density()), countText()) + 2 * m.gap;
        const auto deviceText = indicatorMark() + fromStd(header_.device);
        const int statusNeed = textWidth(theme().uiFont(density(), true), deviceText) +
                               textWidth(theme().uiFont(density()), fromStd(header_.lastLine)) + 3 * m.gap;
        statusInline_ = top.getWidth() - titleNeed >= statusNeed;
        if (statusInline_)
        {
            titleArea_ = top.removeFromLeft(titleNeed);
            statusArea_ = top;
        }
        else
        {
            titleArea_ = top;
            statusArea_ = {};
        }
    }
    area.removeFromTop(half);

    // Estado del dispositivo y último mensaje (en su propia línea sólo si no caben en la fila 1)
    if (!statusInline_)
        statusArea_ = area.removeFromTop(lh);
    const bool extraLine = !keyMessage().isEmpty() || !header_.learnLine.empty() || learn_.active() ||
                           !header_.error.empty() || !lockText().isEmpty();
    const bool learning = learn_.active() && !conflict_;
    cancelLearn_.setVisible(learning);
    if (extraLine)
    {
        lineArea_ = area.removeFromTop(std::max(lh, conflict_ || learning ? ctl : lh));
        if (learning)
            cancelLearn_.setBounds(lineArea_.removeFromRight(std::max(cancelLearn_.idealWidth(), ctl * 3)));
        if (conflict_)
        {
            auto buttons = lineArea_;
            reassignCancel_.setBounds(buttons.removeFromRight(std::max(reassignCancel_.idealWidth(), ctl * 2)));
            buttons.removeFromRight(m.gap);
            reassign_.setBounds(buttons.removeFromRight(std::max(reassign_.idealWidth(), ctl * 2)));
        }
        area.removeFromTop(half);
    }
    else
    {
        lineArea_ = {};
    }

    // Fila 2 (siempre una sola): texto, fuentes (chips, o un desplegable «Fuente: …» si no caben), «Sin asignar» y el
    // desplegable «Canal: …». Nunca hay una tercera fila: si falta ancho, se encoge el texto.
    const auto chipW = [&](WsButton& b) { return std::max(ctl, b.idealWidth()); };
    int chipsW = chipW(allSources_) + m.gap + chipW(unassigned_);
    for (auto& c : chips_)
        chipsW += m.gap + chipW(*c);
    const bool hasChannels = !source_.state().channels.empty();
    channelSelect_.setVisible(hasChannels);
    int channelW = 0;
    if (hasChannels)
    {
        // Sondas de ancho: las mismas opciones que el desplegable, con el prefijo «Canal: ».
        channelW = channelSelect_.selectWidthFor(tr("app.mapping.channel.probe"));
        channelW = std::max(channelW, channelSelect_.selectWidthFor(tr("app.mapping.channel.probeAll")));
        int number = 0;
        for (const auto& c : source_.state().channels)
            channelW = std::max(channelW, channelSelect_.selectWidthFor(tr("app.mapping.channel.probeOne",
                                                                           {{"number", ++number}, {"name", c.name}})));
        channelW = std::max(channelW, 5 * ctl);
    }
    int sourceW = sourceSelect_.selectWidthFor(tr("app.mapping.source.selectAll"));
    for (int i = 0; i < kMapSourceCount; ++i)
        sourceW = std::max(sourceW,
                           sourceSelect_.selectWidthFor(tr("app.mapping.source.select",
                                                           {{"source", mapSourceLabel(static_cast<MapSource>(i))}})));
    const int unassignedW = chipW(unassigned_);
    constexpr int kFilterMin = 160;
    const int channelPart = hasChannels ? m.gap + channelW : 0;
    sourceChipsShown_ = kFilterMin + m.gap + chipsW + channelPart <= area.getWidth();
    allSources_.setVisible(sourceChipsShown_);
    for (auto& c : chips_)
        c->setVisible(sourceChipsShown_);
    sourceSelect_.setVisible(!sourceChipsShown_);
    auto row = area.removeFromTop(ctl);
    if (hasChannels)
    {
        channelSelect_.setBounds(row.removeFromRight(std::min(channelW, row.getWidth() / 2)));
        row.removeFromRight(m.gap);
    }
    const int sourcesW = sourceChipsShown_ ? chipsW : sourceW + m.gap + unassignedW;
    const int sourcesTake = std::min(sourcesW, std::max(0, row.getWidth() - 80 - m.gap));
    auto sourcesRow = row.removeFromRight(sourcesTake);
    row.removeFromRight(m.gap);
    filterEditor_.setBounds(row);
    {
        int x = sourcesRow.getX();
        const auto place = [&](WsButton& b, int w)
        {
            b.setBounds(x, sourcesRow.getY(), w, ctl);
            x += w + m.gap;
        };
        if (sourceChipsShown_)
        {
            place(allSources_, chipW(allSources_));
            for (auto& c : chips_)
                place(*c, chipW(*c));
        }
        else
        {
            place(sourceSelect_, sourceW);
        }
        place(unassigned_, unassignedW);
    }
    area.removeFromTop(half);

    // Títulos de las columnas (sólo con ancho para ellas) y la tabla
    // Las filas miden siempre el ancho del área menos la barra de desplazamiento (se reserva aunque no se vea) para que
    // los títulos de las columnas caigan sobre las columnas.
    const int rowPad = m.gap;
    const int rowsW = std::max(0, area.getWidth() - viewport_.getScrollBarThickness());
    headerColumns_ = planMappingColumns(std::max(0, rowsW - 2 * rowPad), ctl, m.gap);
    rowsLeft_ = area.getX() + rowPad;
    columnsArea_ = headerColumns_.wide ? area.removeFromTop(lh - 2) : juce::Rectangle<int>();
    viewport_.setBounds(area);
    emptyArea_ = area;
    layoutRows();
    if (addPanel_)
        addPanel_->setBounds(getLocalBounds());
    if (rangePanel_)
        rangePanel_->setBounds(getLocalBounds());
}

void MappingView::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto m = metricsFor(density());
    g.fillAll(t.background());

    // Título y recuento
    g.setColour(t.textPrimary());
    g.setFont(t.uiFontAt(density(), static_cast<float>(m.fontHeight) * 1.3f, true));
    const auto title = tr("app.mapping.title");
    const int titleW = textWidth(g.getCurrentFont(), title) + m.gap;
    g.drawText(title, titleArea_.withWidth(titleW), juce::Justification::centredLeft);
    g.setColour(t.textSecondary());
    g.setFont(t.uiFont(density()));
    g.drawFittedText(countText(), titleArea_.withTrimmedLeft(titleW + m.gap), juce::Justification::centredLeft, 1);

    // Dispositivo MIDI (izquierda) y último mensaje (derecha)
    const auto indicatorColour = header_.indicator == MidiIndicator::Ok
                                     ? t.okText()
                                     : (header_.indicator == MidiIndicator::Warning ? t.warnText() : t.textSecondary());
    auto status = statusArea_;
    const auto lastText = fromStd(header_.lastLine);
    const auto lastFont = t.uiFont(density()); // WS-141: «Último mensaje: CC 7 · …» es una frase, no un identificador
    const int lastW = std::min(status.getWidth() / 2, textWidth(lastFont, lastText) + m.gap);
    g.setColour(t.textSecondary());
    g.setFont(lastFont);
    g.drawFittedText(lastText, status.removeFromRight(lastW), juce::Justification::centredRight, 1);
    g.setColour(indicatorColour);
    g.setFont(t.uiFont(density(), header_.indicator != MidiIndicator::Idle));
    g.drawFittedText(indicatorMark() + fromStd(header_.device), status, juce::Justification::centredLeft, 1);

    // Línea de aviso: captura de tecla, aprendizaje, bloqueo de SHOW o error del control externo
    if (!lineArea_.isEmpty())
    {
        auto line = lineArea_;
        if (conflict_)
            line.setRight(reassign_.getX() - m.gap);
        else if (cancelLearn_.isVisible())
            line.setRight(cancelLearn_.getX() - m.gap);
        juce::String text;
        juce::Colour colour = t.textSecondary();
        const auto km = keyMessage();
        if (!km.isEmpty())
        {
            text = km;
            colour = conflict_ ? t.warnText() : t.okText();
        }
        else if (!header_.learnLine.empty() || learn_.active())
        {
            text = header_.learnLine.empty() ? tr("app.mapping.learning") : fromStd(header_.learnLine);
            colour = t.okText();
        }
        else if (!lockText().isEmpty())
        {
            text = lockText();
            colour = t.warnText();
        }
        else if (!header_.error.empty())
        {
            text = tr("app.mapping.header.lastError", {{"error", header_.error}});
            colour = t.warnText();
        }
        g.setColour(colour);
        g.setFont(t.uiFont(density(), true));
        g.drawFittedText(text, line, juce::Justification::centredLeft, 2, 1.0f);
    }

    // Títulos de las columnas
    if (!columnsArea_.isEmpty())
    {
        // WS-180 (e): cabeceras de tabla en mayúsculas espaciadas, como la franja de modos.
        g.setColour(t.textSecondary());
        g.setFont(console::headerFont(density()));
        const auto head = [&](const MappingColumns::Span& span, const juce::String& text, juce::Justification j)
        {
            g.drawFittedText(console::headerText(text), rowsLeft_ + span.x + 1, columnsArea_.getY(), span.w,
                             columnsArea_.getHeight(), j, 1, 1.0f);
        };
        head(headerColumns_.source, tr("app.mapping.column.source"), juce::Justification::centredLeft);
        head(headerColumns_.detail, tr("app.mapping.column.detail"), juce::Justification::centredLeft);
        head(headerColumns_.action, tr("app.mapping.column.action"), juce::Justification::centredLeft);
        head(headerColumns_.target, tr("app.mapping.column.target"), juce::Justification::centredLeft);
        head(headerColumns_.options, tr("app.mapping.column.options"), juce::Justification::centredLeft);
        head(headerColumns_.value, tr("app.mapping.column.value"), juce::Justification::centredRight);
    }

    if (shown_.empty())
    {
        g.setColour(t.textSecondary());
        g.setFont(t.uiFont(density()));
        g.drawFittedText(fromStd(mappingEmptyText(filter_)), emptyArea_.reduced(m.margin), juce::Justification::centred,
                         3);
    }
}
} // namespace backlinedsp::ui
