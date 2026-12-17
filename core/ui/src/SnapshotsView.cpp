#include "backlinedsp/ui/SnapshotsView.h"

#include "backlinedsp/ui/ConsoleStyle.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/Icons.h"
#include "backlinedsp/ui/KeyBridge.h"
#include "backlinedsp/ui/rack/RackLogic.h"
#include "backlinedsp/ui/rack/SnapshotLogic.h"

#include <algorithm>
#include <iterator>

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

/// WS-141: una palabra es un número si empieza por dígito, «+» o menos tipográfico («+0,0», «−3,0», «64»).
bool isNumericWord(const juce::String& word)
{
    const auto c = word.isEmpty() ? juce::juce_wchar(0) : word[0];
    return (c >= '0' && c <= '9') || c == '+' || c == 0x2212;
}

/// Una línea de texto con los números (y su unidad pegada, «dB») en `mono` y el resto en `ui`, alineada a la izquierda
/// y recortada al área (sin elipsis).
void drawMixedLine(juce::Graphics& g, const juce::String& text, juce::Rectangle<int> area, const juce::Font& ui,
                   const juce::Font& mono)
{
    juce::Graphics::ScopedSaveState state(g);
    g.reduceClipRegion(area);
    juce::StringArray words;
    words.addTokens(text, " ", "");
    const int space = textWidth(ui, " ");
    int x = area.getX();
    bool inNumber = false; // la unidad que sigue a un número («dB», «ms») también va en mono
    for (const auto& word : words)
    {
        if (word.isEmpty())
        {
            x += space;
            continue;
        }
        const bool numeric =
            isNumericWord(word) || (inNumber && (word == "dB" || word == "ms" || word == "Hz" || word == "kHz"));
        inNumber = isNumericWord(word);
        const auto& font = numeric ? mono : ui;
        const int w = textWidth(font, word);
        g.setFont(font);
        g.drawText(word, x, area.getY(), w + 2, area.getHeight(), juce::Justification::centredLeft, false);
        x += w + space;
    }
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// NumberStepper
// ---------------------------------------------------------------------------------------------------------------------
NumberStepper::NumberStepper(juce::String caption, int minimum, int maximum, bool bigSteps)
    : caption_(std::move(caption)), min_(minimum), max_(maximum), value_(minimum)
{
    std::vector<int> deltas;
    if (bigSteps)
        deltas.push_back(-10);
    deltas.push_back(-1);
    deltas.push_back(+1);
    if (bigSteps)
        deltas.push_back(+10);
    for (const int d : deltas)
    {
        const auto text = (d < 0 ? utf8("\xe2\x88\x92") : juce::String("+")) + juce::String(std::abs(d));
        auto b = std::make_unique<WsButton>(text);
        b->setTitle(tr(d < 0 ? "app.cues.stepper.minus" : "app.cues.stepper.plus",
                       {{"caption", caption_.toStdString()}, {"step", std::abs(d)}}));
        help::set(*b, d == -10 ? "stepper.minus10"
                               : (d == -1 ? "stepper.minus1" : (d == 1 ? "stepper.plus1" : "stepper.plus10")));
        b->onClick = [this, d] { step(d); };
        addAndMakeVisible(*b);
        buttons_.push_back(std::move(b));
        deltas_.push_back(d);
    }
    setTitle(caption_);
}

void NumberStepper::setValue(int value)
{
    value = std::clamp(value, min_, max_);
    if (value == value_)
        return;
    value_ = value;
    updateButtons();
    repaint();
}

void NumberStepper::step(int delta)
{
    const int next = stepNumber(value_, delta, min_, max_);
    if (next == value_)
        return;
    value_ = next;
    updateButtons();
    repaint();
    if (onChanged)
        onChanged(value_);
}

void NumberStepper::updateButtons()
{
    for (std::size_t i = 0; i < buttons_.size(); ++i)
    {
        const bool canMove = stepNumber(value_, deltas_[i], min_, max_) != value_;
        buttons_[i]->setAlpha(canMove ? 1.0f : 0.45f);
    }
    setDescription(tr("app.cues.stepper.value", {{"caption", caption_.toStdString()}, {"value", value_}}));
}

int NumberStepper::idealWidth() const
{
    const auto m = metricsFor(density());
    // WS-085: cada botón mide como mínimo lo que su texto escalado necesita ("-10"/"+10" no caben en 44 px a 1,3).
    const auto font = theme().uiFont(density());
    int buttonsWidth = 0;
    for (const auto& b : buttons_)
        buttonsWidth += juce::jmax(m.controlHeight, textWidth(font, b->text()) + 2 * spacing::s);
    return console::headerWidth(density(), caption_) + m.gap + buttonsWidth + 3 * m.fontHeight + 2 * m.gap + 8;
}

void NumberStepper::styleChanged()
{
    for (auto& b : buttons_)
        b->setStyle(theme(), density());
    updateButtons();
    resized();
}

void NumberStepper::resized()
{
    const auto m = metricsFor(density());
    auto area = getLocalBounds();
    captionArea_ = area.removeFromLeft(console::headerWidth(density(), caption_) + m.gap);
    const int half = static_cast<int>(buttons_.size()) / 2;
    const auto font = theme().uiFont(density());
    const auto widthOf = [&](std::size_t i)
    { return juce::jmax(m.controlHeight, textWidth(font, buttons_[i]->text()) + 2 * spacing::s); };
    for (int i = 0; i < half; ++i)
        buttons_[static_cast<std::size_t>(i)]->setBounds(area.removeFromLeft(widthOf(static_cast<std::size_t>(i))));
    valueArea_ = area.removeFromLeft(3 * m.fontHeight + m.gap + 8);
    for (std::size_t i = static_cast<std::size_t>(half); i < buttons_.size(); ++i)
        buttons_[i]->setBounds(area.removeFromLeft(widthOf(i)));
}

void NumberStepper::paint(juce::Graphics& g)
{
    const auto& t = theme();
    console::drawHeader(g, t, density(), caption_, captionArea_);
    g.setColour(t.textPrimary());
    g.setFont(t.monoFont(density()).boldened());
    g.drawFittedText(juce::String(value_), valueArea_, juce::Justification::centred, 1);
}

// ---------------------------------------------------------------------------------------------------------------------
// SwatchButton
// ---------------------------------------------------------------------------------------------------------------------
void SwatchButton::setSwatch(std::uint32_t argb, bool selected, const juce::String& name)
{
    argb_ = argb;
    selected_ = selected;
    setTitle(name);
    setDescription(selected ? tr("app.cues.colour.selected") : juce::String());
    setWantsKeyboardFocus(true);
    repaint();
}

void SwatchButton::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto bounds = getLocalBounds().toFloat().reduced(3.0f);
    g.setColour(Theme::colour(argb_));
    g.fillRoundedRectangle(bounds, t.cornerRadius());
    g.setColour(selected_ || hasKeyboardFocus(false) ? t.textPrimary() : t.outline());
    g.drawRoundedRectangle(bounds, t.cornerRadius(), selected_ ? t.emphasisBorder() : t.hairline());
    if (selected_)
    {
        // Marca de selección: no depende sólo del color ni del borde.
        g.setColour(Theme::colour(kFillInk)); // la tinta del relleno de color, como el bloque del canal
        g.setFont(t.uiFont(density(), true));
        g.drawFittedText(utf8("\xe2\x9c\x93"), getLocalBounds(), juce::Justification::centred, 1);
    }
}

void SwatchButton::mouseDown(const juce::MouseEvent& e)
{
    if (!e.mods.isPopupMenu() && onClick)
        onClick();
}

bool SwatchButton::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        if (onClick)
            onClick();
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------------------------------------------------
// SnapshotRow
// ---------------------------------------------------------------------------------------------------------------------
SnapshotRow::SnapshotRow()
{
    recall_.setText(utf8("\xe2\x96\xb6"));
    addAndMakeVisible(recall_);
    help::set(*this, "cues.row");
    help::set(recall_, "cues.row-recall");
    recall_.onClick = [this]
    {
        if (onRecall)
            onRecall();
    };
    setWantsKeyboardFocus(true);
}

void SnapshotRow::styleChanged()
{
    recall_.setStyle(theme(), density());
    resized();
}

void SnapshotRow::setData(int number, const SnapshotView& view, bool selected, bool active)
{
    if (number == number_ && view == view_ && selected == selected_ && active == active_)
        return;
    number_ = number;
    view_ = view;
    selected_ = selected;
    active_ = active;
    recall_.setTitle(tr("app.cues.row.recall", {{"number", number_}, {"name", view_.name}}));
    setTitle(fromStd(cueLabel(number_, view_.name)));
    const auto trigger = triggerText(view_.trigger);
    if (active_ && selected_)
        setDescription(tr("app.cues.row.descActiveSelected", {{"trigger", trigger}}));
    else if (active_)
        setDescription(tr("app.cues.row.descActive", {{"trigger", trigger}}));
    else if (selected_)
        setDescription(tr("app.cues.row.descSelected", {{"trigger", trigger}}));
    else
        setDescription(fromStd(trigger));
    repaint();
}

void SnapshotRow::resized()
{
    const auto m = metricsFor(density());
    const int h = std::min(getHeight() - 8, m.controlHeight + 4);
    recall_.setBounds(getWidth() - h - 6, (getHeight() - h) / 2, h, h);
}

void SnapshotRow::mouseDown(const juce::MouseEvent& e)
{
    if (!e.mods.isPopupMenu() && onSelect)
        onSelect();
}

bool SnapshotRow::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        if (onSelect)
            onSelect();
        return true;
    }
    return false;
}

void SnapshotRow::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto m = metricsFor(density());
    const auto bounds = getLocalBounds().toFloat().reduced(1.0f);
    const float radius = t.cornerRadius();
    const auto tk = tokensFor(t.mode());

    g.setColour(selected_ ? t.surfaceRaised() : t.surface());
    g.fillRoundedRectangle(bounds, radius);

    // WS-180 (e): el número del cue va en un bloque inverso con el color del snapshot (dato del usuario), como el
    // número de canal de la tira; sin color, el bloque es `fg` con tinta `bg`. El nombre y el número siempre están al
    // lado.
    const bool coloured = view_.colourArgb != 0;
    const int blockW = m.controlHeight;
    {
        juce::Graphics::ScopedSaveState state(g);
        juce::Path clip;
        clip.addRoundedRectangle(bounds, radius);
        g.reduceClipRegion(clip);
        g.setColour(coloured ? Theme::colour(view_.colourArgb) : Theme::colour(tk.fg));
        g.fillRect(
            juce::Rectangle<float>(bounds.getX(), bounds.getY(), static_cast<float>(blockW), bounds.getHeight()));
    }
    g.setColour(selected_ ? t.selection() : (hasKeyboardFocus(false) ? t.textPrimary() : t.outline()));
    g.drawRoundedRectangle(bounds, radius, selected_ ? t.emphasisBorder() : t.hairline());
    g.setColour(Theme::colour(coloured ? kFillInk : tk.bg));
    g.setFont(console::numberFont(density()));
    g.drawFittedText(juce::String(number_), juce::Rectangle<int>(1, 1, blockW, getHeight() - 2),
                     juce::Justification::centred, 1);

    auto area = getLocalBounds().withTrimmedLeft(blockW + m.gap).withTrimmedRight(recall_.getWidth() + 10);
    g.setColour(t.textPrimary());

    const int lineH = area.getHeight() / 2;
    g.setFont(t.uiFont(density(), active_));
    g.drawFittedText(fromStd(view_.name), area.removeFromTop(lineH + 2), juce::Justification::bottomLeft, 1);
    // WS-141: «● ACTIVO» es un estado (fuente de interfaz); el disparador «PC 1:0» es un identificador MIDI (mono).
    g.setColour(t.textSecondary());
    const auto pc = triggerShortText(view_.trigger);
    if (active_)
    {
        const auto activeFont = t.uiFont(density());
        const juce::String mark = pc.empty() ? tr("app.cues.row.active") : tr("app.cues.row.activeThenTrigger");
        const int markW = juce::GlyphArrangement::getStringWidthInt(activeFont, mark);
        g.setFont(activeFont);
        g.drawFittedText(mark, area.removeFromLeft(markW), juce::Justification::topLeft, 1);
    }
    if (!pc.empty())
    {
        g.setFont(t.monoFont(density()));
        g.drawFittedText(fromStd(pc), area, juce::Justification::topLeft, 1);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// SnapshotsView
// ---------------------------------------------------------------------------------------------------------------------
SnapshotsView::SnapshotsView(IRackSource& source) : source_(source)
{
    setTitle(tr("app.cues.title"));
    for (auto* c : std::initializer_list<juce::Component*>{
             &save_,      &viewport_, &rename_,      &renameOk_,      &renameCancel_,   &renameEditor_,
             &prev_,      &next_,     &recall_,      &update_,        &delete_,         &channel_,
             &program_,   &assign_,   &clear_,       &showAllButton_, &triggersToggle_, &noColour_,
             &keyButton_, &keyClear_, &keyReassign_, &keyCancel_})
        addAndMakeVisible(*c);

    help::set(listContent_, "cues.list");
    viewport_.setViewedComponent(&listContent_, false);
    viewport_.setScrollBarsShown(true, false);
    viewport_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover);

    prev_.setTitle(tr("app.cues.prev.title"));
    next_.setTitle(tr("app.cues.next.title"));
    save_.setTitle(tr("app.cues.save.title"));
    help::set(save_, "cues.save");
    help::set(rename_, "cues.rename");
    help::set(renameOk_, "cues.rename-ok");
    help::set(renameCancel_, "cues.rename-cancel");
    help::set(renameEditor_, "cues.rename-editor");
    help::set(prev_, "cues.prev");
    help::set(next_, "cues.next");
    help::set(recall_, "cues.recall");
    help::set(update_, "cues.update");
    help::set(delete_, "cues.delete");
    help::set(channel_, "cues.channel");
    help::set(program_, "cues.program");
    help::set(assign_, "cues.assign");
    help::set(clear_, "cues.clear");
    help::set(showAllButton_, "cues.show-all");
    help::set(triggersToggle_, "cues.triggers");
    help::set(noColour_, "cues.no-colour");
    help::set(keyButton_, "cues.key");
    help::set(keyClear_, "cues.key-clear");
    help::set(keyReassign_, "cues.key-reassign");
    help::set(keyCancel_, "cues.key-cancel");

    renameEditor_.setMultiLine(false);
    renameEditor_.setReturnKeyStartsNewLine(false);
    renameEditor_.setSelectAllWhenFocused(true);
    renameEditor_.setTitle(tr("app.cues.rename.editor"));
    renameEditor_.onReturnKey = [this] { commitRename(renameEditor_.getText()); };
    renameEditor_.onEscapeKey = [this] { cancelRename(); };

    for (int i = 0; i < static_cast<int>(std::size(kSnapshotColours)); ++i)
    {
        auto s = std::make_unique<SwatchButton>();
        help::set(*s, "cues.colour");
        s->onClick = [this, i] { setColourIndex(i); };
        addAndMakeVisible(*s);
        swatches_.push_back(std::move(s));
    }

    // WS-103: tecla de disparo y «Sin color»
    noColour_.onClick = [this] { clearColour(); };
    noColour_.setTitle(tr("app.cues.colour.none.title"));
    keyButton_.onClick = [this]
    {
        if (capturing_)
            cancelKeyCapture();
        else
            beginKeyCapture();
    };
    keyClear_.onClick = [this] { clearKey(); };
    keyClear_.setTitle(tr("app.cues.key.clear.title"));
    keyReassign_.onClick = [this] { confirmKeyReassign(); };
    keyReassign_.setTitle(tr("app.cues.key.reassign.title"));
    keyCancel_.onClick = [this] { cancelKeyReassign(); };

    save_.onClick = [this] { saveNew(); };
    rename_.onClick = [this] { beginRename(); };
    renameOk_.onClick = [this] { commitRename(renameEditor_.getText()); };
    renameCancel_.onClick = [this] { cancelRename(); };
    prev_.onClick = [this] { step(-1); };
    next_.onClick = [this] { step(+1); };
    recall_.onClick = [this] { recallSelected(); };
    showAllButton_.onClick = [this] { setShowAll(!showAll_); };
    triggersToggle_.onClick = [this] { setTriggersOpen(!triggersOpen_); };
    showAllButton_.setVisible(false);
    // WS-081: el concepto de «safe» (proteger canales o plugins del recall) es de Pro; en Free solo se explica.
    recall_.setHelpText(tr("app.cues.recall.help"));
    update_.onClick = [this] { updateSelected(); };
    assign_.onClick = [this] { assignTrigger(); };
    clear_.onClick = [this] { clearTrigger(); };
    channel_.onChanged = [this](int) { repaint(triggerInfoArea_); };
    program_.onChanged = [this](int) { repaint(triggerInfoArea_); };

    delete_.setLook(ConfirmButton::Look::Danger);
    delete_.onConfirmed = [this] { deleteSelected(); };
    delete_.onArmed = [this]
    {
        if (onStatus)
            onStatus(tr("app.cues.delete.hint"), NoticeClass::GestureHint);
    };
    delete_.onBlocked = [this]
    {
        // Pasa por el motor: es él quien responde "bloqueado por modo show".
        if (selectedId_.isValid())
            report(source_.deleteSnapshot(selectedId_));
    };

    refresh();
}

SnapshotsView::~SnapshotsView()
{
    viewport_.setViewedComponent(nullptr, false);
}

const SnapshotView* SnapshotsView::selectedView() const
{
    const int i = selectedIndex();
    return i < 0 ? nullptr : &source_.state().snapshots[static_cast<std::size_t>(i)];
}

int SnapshotsView::selectedIndex() const
{
    return indexOfSnapshot(source_.state(), selectedId_);
}

void SnapshotsView::styleChanged()
{
    for (auto* c : std::initializer_list<WsComponent*>{
             &save_,           &rename_,   &renameOk_,  &renameCancel_, &prev_,        &next_,     &recall_,
             &update_,         &delete_,   &channel_,   &program_,      &assign_,      &clear_,    &showAllButton_,
             &triggersToggle_, &noColour_, &keyButton_, &keyClear_,     &keyReassign_, &keyCancel_})
        c->setStyle(theme(), density());
    for (auto& s : swatches_)
        s->setStyle(theme(), density());
    for (auto& r : rows_)
        r->setStyle(theme(), density());
    const auto& t = theme();
    renameEditor_.setFont(t.uiFont(density()));
    renameEditor_.applyFontToAllText(t.uiFont(density()));
    renameEditor_.setColour(juce::TextEditor::backgroundColourId, t.surfaceRaised());
    renameEditor_.setColour(juce::TextEditor::textColourId, t.textPrimary());
    renameEditor_.setColour(juce::TextEditor::outlineColourId, t.outline());
    renameEditor_.setColour(juce::TextEditor::focusedOutlineColourId, t.focusRing());
    renameEditor_.setColour(juce::CaretComponent::caretColourId, t.textPrimary());
    renameEditor_.setColour(juce::TextEditor::highlightColourId, t.selection());
    renameEditor_.setColour(juce::TextEditor::highlightedTextColourId, t.stateText(ControlState::Selected));
    viewport_.getVerticalScrollBar().setColour(juce::ScrollBar::thumbColourId, t.outline());
    resized();
}

void SnapshotsView::report(CommandResult result, const juce::String& okText)
{
    if (onResult)
        onResult(result, okText);
}

bool SnapshotsView::requireSelection()
{
    if (selectedView() != nullptr)
        return true;
    if (onStatus)
        onStatus(tr("app.cues.status.noSelection"), NoticeClass::CommandError);
    return false;
}

void SnapshotsView::rebuildRows()
{
    const auto& st = source_.state();
    bool sameShape = rows_.size() == st.snapshots.size();
    while (rows_.size() > st.snapshots.size())
        rows_.pop_back();
    while (rows_.size() < st.snapshots.size())
    {
        auto r = std::make_unique<SnapshotRow>();
        r->setStyle(theme(), density());
        listContent_.addAndMakeVisible(*r);
        rows_.push_back(std::move(r));
        sameShape = false;
    }
    for (std::size_t i = 0; i < rows_.size(); ++i)
    {
        const auto& sv = st.snapshots[i];
        rows_[i]->onSelect = [this, id = sv.id] { select(indexOfSnapshot(source_.state(), id)); };
        rows_[i]->onRecall = [this, id = sv.id]
        {
            const int idx = indexOfSnapshot(source_.state(), id);
            if (idx >= 0)
            {
                select(idx);
                recallIndex(idx);
            }
        };
        rows_[i]->setData(static_cast<int>(i) + 1, sv, sv.id == selectedId_,
                          static_cast<int>(i) == st.activeSnapshotIndex);
    }
    if (!sameShape)
        layoutList();
}

void SnapshotsView::layoutList()
{
    const auto m = metricsFor(density());
    const int rowH = SnapshotRow::preferredHeight(density());
    const int w = std::max(viewport_.getMaximumVisibleWidth(), 100);
    const int total = std::max(static_cast<int>(rows_.size()) * (rowH + m.gap), viewport_.getMaximumVisibleHeight());
    listContent_.setSize(w, total);
    for (std::size_t i = 0; i < rows_.size(); ++i)
        rows_[i]->setBounds(0, static_cast<int>(i) * (rowH + m.gap), w, rowH);
}

void SnapshotsView::syncPending(bool force)
{
    if (!force && pendingFor_ == selectedId_)
        return;
    pendingFor_ = selectedId_;
    const auto* sv = selectedView();
    if (sv != nullptr && sv->trigger)
    {
        channel_.setValue(sv->trigger->channel);
        program_.setValue(sv->trigger->program);
    }
    else
    {
        channel_.setValue(1);
        program_.setValue(std::max(selectedIndex(), 0));
    }
}

void SnapshotsView::refresh()
{
    const auto& st = source_.state();
    showMode_ = st.showMode;
    if (indexOfSnapshot(st, selectedId_) < 0)
    {
        selectedId_ = st.activeSnapshotIndex >= 0 ? st.snapshots[static_cast<std::size_t>(st.activeSnapshotIndex)].id
                                                  : (st.snapshots.empty() ? SnapshotId{} : st.snapshots.front().id);
        if (renaming_)
            cancelRename();
        endCapture();
    }
    syncPending(false);
    rebuildRows();

    const auto* sv = selectedView();
    lines_ = sv != nullptr ? snapshotLines(st, *sv) : SnapshotLines{}; // WS-317
    const float on = sv != nullptr ? 1.0f : 0.45f;
    for (auto* c :
         std::initializer_list<juce::Component*>{&rename_, &recall_, &update_, &assign_, &clear_, &channel_, &program_})
        c->setAlpha(on);
    for (std::size_t i = 0; i < swatches_.size(); ++i)
    {
        swatches_[i]->setAlpha(on);
        swatches_[i]->setSwatch(kSnapshotColours[i], sv != nullptr && sv->colourArgb == kSnapshotColours[i],
                                tr("app.cues.colour.name", {{"number", static_cast<int>(i) + 1}}));
    }
    noColour_.setAlpha(on);
    noColour_.setSelected(sv != nullptr && sv->colourArgb == 0);
    if (showMode_ && capturing_)
        endCapture();
    refreshKeyControls();
    prev_.setAlpha(st.activeSnapshotIndex > 0 ? 1.0f : 0.45f);
    next_.setAlpha(st.activeSnapshotIndex >= 0 && st.activeSnapshotIndex + 1 < static_cast<int>(st.snapshots.size())
                       ? 1.0f
                       : 0.45f);
    if (showMode_)
        update_.setAlpha(0.45f); // WS-034: sobrescribir un snapshot en directo está bloqueado; el toque avisa
    delete_.setBlocked(showMode_ || sv == nullptr);
    if (sv == nullptr)
        delete_.setAlpha(0.45f);
    refreshDiff();
    repaint();
}

void SnapshotsView::setTriggersOpen(bool open)
{
    if (!open)
        endCapture(); // WS-103: la captura y el conflicto viven en el bloque de disparadores
    triggersOverride_ = open;
    resized();
    repaint();
}

bool SnapshotsView::selectedIsActive() const
{
    const int i = selectedIndex();
    return i >= 0 && i == source_.state().activeSnapshotIndex;
}

juce::String SnapshotsView::diffHeading() const
{
    if (selectedView() == nullptr)
        return {};
    if (diff_.empty())
        return selectedIsActive() ? tr("app.cues.diff.noChangesActive") : tr("app.cues.diff.noChanges");
    return tr(selectedIsActive() ? "app.cues.diff.headingActive" : "app.cues.diff.headingNext",
              {{"count", diff_.total}});
}

void SnapshotsView::setShowAll(bool showAll)
{
    if (showAll_ == showAll)
        return;
    showAll_ = showAll;
    showAllButton_.setText(showAll_ ? tr("app.cues.showLess") : tr("app.cues.showAll"));
    repaint(diffListArea_);
}

void SnapshotsView::refreshDiff()
{
    diff_ = diffAgainstSnapshot(source_.state(), selectedIndex());
    const bool active = selectedIsActive();
    const auto recallText = fromStd(recallButtonText(diff_.total));
    const auto updateText = active && !diff_.empty() ? tr("app.cues.update.withChanges") : tr("app.cues.update");
    bool hasDetail = false;
    for (const auto& channel : diff_.channels)
        for (const auto& item : channel.items)
            hasDetail = hasDetail || !item.details.empty();
    const bool showButton = hasDetail;
    const bool relayout =
        recallText != recallText_ || updateText != updateText_ || showButton != showAllButton_.isVisible();
    recallText_ = recallText;
    updateText_ = updateText;
    recall_.setText(recallText);
    recall_.setTitle(diff_.empty() ? tr("app.cues.recall.title")
                                   : tr("app.cues.recall.titleChanges", {{"count", diff_.total}}));
    update_.setText(updateText);
    update_.setTitle(active && !diff_.empty() ? tr("app.cues.update.titleChanges") : tr("app.cues.update.title"));
    showAllButton_.setVisible(showButton);
    if (relayout)
        resized();
}

void SnapshotsView::select(int index)
{
    const auto& st = source_.state();
    if (index < 0 || index >= static_cast<int>(st.snapshots.size()))
        return;
    if (renaming_ && st.snapshots[static_cast<std::size_t>(index)].id != selectedId_)
        cancelRename();
    if (st.snapshots[static_cast<std::size_t>(index)].id != selectedId_)
        endCapture(); // WS-103: la captura y el conflicto son del snapshot que se estaba editando
    selectedId_ = st.snapshots[static_cast<std::size_t>(index)].id;
    refresh();
}

void SnapshotsView::saveNew()
{
    const auto r = source_.saveSnapshot("");
    report(r, tr("app.cues.status.saved"));
    if (r == CommandResult::Ok)
        select(static_cast<int>(source_.state().snapshots.size()) - 1);
}

void SnapshotsView::updateSelected()
{
    if (requireSelection())
        report(source_.updateSnapshot(selectedId_), tr("app.cues.status.updated"));
}

void SnapshotsView::recallSelected()
{
    if (requireSelection())
        recallIndex(selectedIndex());
}

void SnapshotsView::recallIndex(int index)
{
    const auto& st = source_.state();
    if (index < 0 || index >= static_cast<int>(st.snapshots.size()))
        return;
    const auto& sv = st.snapshots[static_cast<std::size_t>(index)];
    report(source_.recallSnapshot(sv.id), tr("app.cues.status.recalled", {{"name", sv.name}}));
}

void SnapshotsView::step(int delta)
{
    const auto r = source_.stepSnapshot(delta);
    const auto& st = source_.state();
    report(r, st.activeSnapshotIndex >= 0
                  ? tr("app.cues.status.recalled",
                       {{"name", st.snapshots[static_cast<std::size_t>(st.activeSnapshotIndex)].name}})
                  : juce::String());
    if (r == CommandResult::Ok)
        select(st.activeSnapshotIndex);
}

void SnapshotsView::beginRename()
{
    const auto* sv = selectedView();
    if (sv == nullptr)
    {
        requireSelection();
        return;
    }
    renaming_ = true;
    renameEditor_.setText(fromStd(sv->name), false);
    resized();
    renameEditor_.grabKeyboardFocus();
    repaint();
}

void SnapshotsView::cancelRename()
{
    renaming_ = false;
    resized();
    repaint();
}

void SnapshotsView::commitRename(const juce::String& newName)
{
    const auto name = newName.trim();
    if (name.isEmpty())
    {
        if (onStatus)
            onStatus(tr("app.cues.status.nameEmpty"), NoticeClass::CommandError);
        return;
    }
    if (!requireSelection())
        return;
    renaming_ = false;
    report(source_.renameSnapshot(selectedId_, name.toStdString()), tr("app.cues.status.renamed"));
    resized();
    repaint();
}

void SnapshotsView::setColourIndex(int index)
{
    if (index < 0 || index >= static_cast<int>(std::size(kSnapshotColours)) || !requireSelection())
        return;
    report(source_.setSnapshotColour(selectedId_, kSnapshotColours[index]), tr("app.cues.status.colourChanged"));
}

void SnapshotsView::clearColour()
{
    if (requireSelection())
        report(source_.setSnapshotColour(selectedId_, 0), tr("app.cues.status.colourRemoved"));
}

// ---- WS-103: tecla de disparo

namespace
{
bool runsOnMac()
{
    return (juce::SystemStats::getOperatingSystemType() & juce::SystemStats::MacOSX) != 0;
}
} // namespace

bool SnapshotsView::keyCaptureAvailable() const noexcept
{
    return density() != Density::Touch; // sin teclado físico no hay nada que capturar
}

void SnapshotsView::endCapture()
{
    const bool wasActive = capturing_ || conflict_.has_value() || keyReason_.isNotEmpty();
    capturing_ = false;
    conflict_.reset();
    keyReason_ = {};
    setWantsKeyboardFocus(false);
    if (wasActive)
        refreshKeyControls();
}

void SnapshotsView::beginKeyCapture()
{
    if (!requireSelection())
        return;
    if (!keyCaptureAvailable())
    {
        if (onStatus)
            onStatus(tr("app.cues.key.noCaptureTouch"), NoticeClass::CommandError);
        return;
    }
    if (showMode_)
    {
        // Pasa por el motor: es él quien responde "bloqueado por modo show".
        report(source_.setSnapshotKeyTrigger(selectedId_, selectedView()->keyTrigger));
        return;
    }
    conflict_.reset();
    keyReason_ = {};
    capturing_ = true;
    if (!triggersOpen_)
        setTriggersOpen(true);
    setWantsKeyboardFocus(true);
    grabKeyboardFocus();
    refreshKeyControls();
}

void SnapshotsView::cancelKeyCapture()
{
    endCapture();
    refreshKeyControls();
}

bool SnapshotsView::handleCaptureKey(const KeyChord& chord)
{
    if (!capturing_)
        return false;
    const auto step = stepKeyCapture(source_.state(), selectedId_, chord); // WS-114 (d): la misma regla que en Mapping
    switch (step.kind)
    {
    case KeyCaptureStep::Kind::Cancel:
        cancelKeyCapture();
        break;
    case KeyCaptureStep::Kind::Clear:
        endCapture();
        clearKey();
        break;
    case KeyCaptureStep::Kind::Reject:
        keyReason_ = fromStd(step.reason);
        if (onStatus)
            onStatus(keyReason_, NoticeClass::CommandError);
        refreshKeyControls();
        break;
    case KeyCaptureStep::Kind::Same:
        endCapture();
        if (onStatus)
            onStatus(tr("app.cues.status.sameKey"), NoticeClass::CommandError);
        break;
    case KeyCaptureStep::Kind::Conflict:
        capturing_ = false;
        keyReason_ = {};
        conflict_ = step.assessment;
        conflictChord_ = chord;
        refreshKeyControls();
        break;
    case KeyCaptureStep::Kind::Assign:
        endCapture();
        report(source_.setSnapshotKeyTrigger(selectedId_, step.assessment.text),
               tr("app.cues.status.keyAssigned", {{"key", snapshotKeyText(step.assessment.text, runsOnMac())}}));
        break;
    }
    return true;
}

void SnapshotsView::clearKey()
{
    if (!requireSelection())
        return;
    endCapture();
    report(source_.setSnapshotKeyTrigger(selectedId_, ""), tr("app.cues.status.keyRemoved"));
}

void SnapshotsView::confirmKeyReassign()
{
    if (!conflict_ || !requireSelection())
        return;
    const auto verdict = *conflict_;
    const auto text = formatKeyChord(conflictChord_);
    endCapture();
    // Primero se quita al otro: así nunca hay dos snapshots con la misma tecla en la sesión.
    const auto freed = source_.setSnapshotKeyTrigger(verdict.other, "");
    if (freed != CommandResult::Ok && freed != CommandResult::NoChange)
    {
        report(freed);
        return;
    }
    report(source_.setSnapshotKeyTrigger(selectedId_, text),
           tr("app.cues.status.keyReassigned",
              {{"key", snapshotKeyText(text, runsOnMac())}, {"name", verdict.otherName}}));
}

void SnapshotsView::cancelKeyReassign()
{
    endCapture();
}

juce::String SnapshotsView::keyMessage() const
{
    if (conflict_)
        return fromStd(keyInUseText(*conflict_));
    if (capturing_)
        return keyReason_.isNotEmpty() ? tr("app.cues.key.captureReason", {{"reason", keyReason_.toStdString()}})
                                       : tr("app.cues.key.capturing");
    if (showMode_)
        return tr("app.cues.key.showLocked");
    if (!keyCaptureAvailable())
        return tr("app.cues.key.noKeyboard");
    return {};
}

void SnapshotsView::refreshKeyControls()
{
    const auto* sv = selectedView();
    const bool has = sv != nullptr && !sv->keyTrigger.empty();
    const auto label = sv != nullptr ? fromStd(snapshotKeyText(sv->keyTrigger, runsOnMac())) : juce::String();
    keyButton_.setText(
        capturing_ ? tr("app.cues.key.press")
                   : (has ? tr("app.cues.key.button", {{"key", label.toStdString()}}) : tr("app.cues.key.none")));
    keyButton_.setSelected(capturing_);
    if (keyCaptureAvailable())
        keyButton_.setTitle(has ? tr("app.cues.key.titleSet", {{"key", label.toStdString()}})
                                : tr("app.cues.key.titleNone"));
    else
        keyButton_.setTitle(has ? tr("app.cues.key.titleSetTouch", {{"key", label.toStdString()}})
                                : tr("app.cues.key.titleNoneTouch"));
    keyButton_.setAlpha(sv == nullptr ? 0.45f : ((showMode_ || !keyCaptureAvailable()) ? 0.6f : 1.0f));
    keyClear_.setAlpha(sv == nullptr || showMode_ ? 0.45f : 1.0f);
    const auto sig = keyButton_.text() + "|" + juce::String(has ? 1 : 0) + juce::String(conflict_ ? 1 : 0) +
                     juce::String(capturing_ ? 1 : 0) + "|" + keyMessage();
    if (sig != keyLayoutSig_)
    {
        keyLayoutSig_ = sig;
        resized();
        repaint();
    }
}

bool SnapshotsView::keyPressed(const juce::KeyPress& key)
{
    if (!capturing_)
        return false;
    handleCaptureKey(chordFromKeyPress(key)); // en captura todas las teclas son de la captura
    return true;
}

void SnapshotsView::focusLost(FocusChangeType)
{
    if (capturing_ && !hasKeyboardFocus(true))
        cancelKeyCapture();
}

void SnapshotsView::setPendingChannel(int channel)
{
    channel_.setValue(channel);
    repaint(triggerInfoArea_);
}

void SnapshotsView::setPendingProgram(int program)
{
    program_.setValue(program);
    repaint(triggerInfoArea_);
}

void SnapshotsView::assignTrigger()
{
    if (!requireSelection())
        return;
    const MidiProgramChange pc{channel_.value(), program_.value()};
    const auto dup = duplicateTriggerIndex(source_.state(), selectedId_, pc);
    report(source_.setSnapshotTrigger(selectedId_, pc),
           dup ? tr("app.cues.status.pcAssignedAlso", {{"number", *dup + 1}}) : tr("app.cues.status.pcAssigned"));
}

void SnapshotsView::clearTrigger()
{
    if (requireSelection())
        report(source_.setSnapshotTrigger(selectedId_, std::nullopt), tr("app.cues.status.pcRemoved"));
}

void SnapshotsView::deleteSelected()
{
    const int idx = selectedIndex();
    if (idx < 0)
        return;
    const auto r = source_.deleteSnapshot(selectedId_);
    report(r, tr("app.cues.status.deleted"));
    if (r == CommandResult::Ok)
    {
        selectedId_ = SnapshotId{};
        const auto& st = source_.state();
        const int next = selectionAfterRemoval(idx, static_cast<int>(st.snapshots.size()));
        if (next >= 0)
            select(next);
        else
            refresh();
    }
}

void SnapshotsView::resized()
{
    const auto m = metricsFor(density());
    const int ctl = m.controlHeight;
    auto area = getLocalBounds().reduced(m.margin);

    // ---- Columna izquierda: rótulo, lista, guardar nuevo (WS-139: sin fila «‹ Rack»; la franja de modos navega)
    const int listW = juce::jlimit(280, 460, area.getWidth() * 36 / 100);
    auto listCol = area.removeFromLeft(listW);
    area.removeFromLeft(m.gap * 2);
    listHeaderArea_ = listCol.removeFromTop(m.fontHeight + m.gap);
    listCol.removeFromTop(m.gap);
    save_.setBounds(listCol.removeFromBottom(ctl));
    listCol.removeFromBottom(m.gap);
    viewport_.setBounds(listCol);
    layoutList();

    // ---- Panel de detalle
    panelArea_ = area;
    auto d = area.reduced(m.margin);
    auto titleRow = d.removeFromTop(ctl);
    rename_.setVisible(!renaming_);
    renameOk_.setVisible(renaming_);
    renameCancel_.setVisible(renaming_);
    renameEditor_.setVisible(renaming_);
    noColour_.setVisible(!renaming_); // WS-103
    if (renaming_)
    {
        renameCancel_.setBounds(titleRow.removeFromRight(std::max(renameCancel_.idealWidth(), 100)));
        titleRow.removeFromRight(m.gap);
        renameOk_.setBounds(titleRow.removeFromRight(std::max(renameOk_.idealWidth(), 100)));
        titleRow.removeFromRight(m.gap);
        renameEditor_.setBounds(titleRow);
        titleArea_ = {};
    }
    else
    {
        rename_.setBounds(titleRow.removeFromRight(std::max(rename_.idealWidth(), 130)));
        titleRow.removeFromRight(m.gap);
        noColour_.setBounds(titleRow.removeFromRight(std::max(noColour_.idealWidth(), 110)));
        titleRow.removeFromRight(m.gap);
        titleArea_ = titleRow;
    }
    d.removeFromTop(m.gap);

    auto colourRow = d.removeFromTop(ctl);
    colourLabelArea_ =
        colourRow.removeFromLeft(console::headerWidth(density(), tr("app.cues.colour.heading")) + m.gap * 2);
    for (auto& s : swatches_)
    {
        s->setBounds(colourRow.removeFromLeft(ctl));
        colourRow.removeFromLeft(m.gap / 2);
    }
    d.removeFromTop(m.gap);

    // Botones inferiores: ◀ Recall ▶ Actualizar Borrar. WS-081: con "Recall (12 cambios)" y "Actualizar con estos
    // cambios" no caben en una fila a anchos medios; entonces el paso/recall va en una fila y Actualizar/Borrar en
    // otra.
    const int prevW = ctl + 8;
    const int recallW = std::max(recall_.idealWidth(), 120);
    const int updateW = std::max(update_.idealWidth(), 130);
    const int deleteW = std::max(220, textWidth(theme().uiFont(density()), tr("app.cues.delete")) + 2 * spacing::l);
    const int oneRow = prevW + m.gap + recallW + m.gap + prevW + m.gap * 3 + updateW + m.gap + deleteW;
    const bool oneRowFits = oneRow <= d.getWidth();
    auto bottomRow = d.removeFromBottom(ctl);
    d.removeFromBottom(m.gap);
    auto transport = bottomRow;
    if (!oneRowFits)
    {
        transport = d.removeFromBottom(ctl);
        d.removeFromBottom(m.gap);
    }
    prev_.setBounds(transport.removeFromLeft(prevW));
    transport.removeFromLeft(m.gap);
    recall_.setBounds(transport.removeFromLeft(recallW));
    transport.removeFromLeft(m.gap);
    next_.setBounds(transport.removeFromLeft(prevW));
    auto actions = oneRowFits ? transport : bottomRow;
    if (oneRowFits)
        actions.removeFromLeft(m.gap * 3);
    update_.setBounds(actions.removeFromLeft(updateW));
    actions.removeFromLeft(m.gap);
    delete_.setBounds(actions.removeFromLeft(deleteW));

    // Disparadores. WS-085: con el texto grande los dos selectores no caben en una fila; el de Programa pasa a una
    // fila propia (una fila más) antes que solaparse o recortar sus botones.
    // WS-081: la lista de cambios necesita sitio. Si con los disparadores abiertos le quedan menos de cuatro líneas
    // (Táctil, 1024 px), los disparadores se pliegan solos tras un botón; el usuario puede abrirlos o cerrarlos.
    const int heading = ctl;
    const bool stacked = channel_.idealWidth() + m.gap * 3 + program_.idealWidth() > d.getWidth();
    const int triggerRows = (stacked ? 3 : 2) + 1; // WS-103: + la fila de la tecla de disparo
    const int triggerBlock = heading + triggerRows * ctl + triggerRows * m.gap;
    const int lineH = m.fontHeight + 12;
    const int listMin = std::max(ctl, m.fontHeight + 8) + m.gap / 2 + 4 * lineH;
    const bool autoOpen = d.getHeight() - triggerBlock - m.gap >= listMin;
    triggersOpen_ = triggersOverride_.value_or(autoOpen);
    for (auto* c : std::initializer_list<juce::Component*>{&channel_, &program_, &assign_, &clear_})
        c->setVisible(triggersOpen_);
    const bool conflict = conflict_.has_value();
    keyButton_.setVisible(!conflict); // plegado, queda junto al botón «Disparadores» con su valor
    keyClear_.setVisible(triggersOpen_ && !conflict && !capturing_ && selectedView() != nullptr &&
                         !selectedView()->keyTrigger.empty());
    keyReassign_.setVisible(triggersOpen_ && conflict);
    keyCancel_.setVisible(triggersOpen_ && conflict);
    keyMsgArea_ = {};
    triggersToggle_.setText(tr(triggersOpen_ ? "app.cues.triggers.hide" : "app.cues.triggers.show"));
    const int toggleW = std::max(triggersToggle_.idealWidth(), 170);
    if (triggersOpen_)
    {
        auto trig = d.removeFromBottom(triggerBlock);
        d.removeFromBottom(m.gap);
        triggerHeadingArea_ = trig.removeFromTop(heading);
        triggersToggle_.setBounds(triggerHeadingArea_.removeFromLeft(toggleW));
        // WS-103: fila de la tecla: [Tecla: F5] [Quitar tecla] mensaje; con un conflicto, mensaje + [Reasignar]
        // [Cancelar]
        auto keyRow = trig.removeFromTop(ctl);
        trig.removeFromTop(m.gap);
        if (conflict)
        {
            keyCancel_.setBounds(keyRow.removeFromRight(std::max(keyCancel_.idealWidth(), 110)));
            keyRow.removeFromRight(m.gap);
            keyReassign_.setBounds(keyRow.removeFromRight(std::max(keyReassign_.idealWidth(), 120)));
            keyRow.removeFromRight(m.gap * 2);
            keyMsgArea_ = keyRow;
        }
        else
        {
            keyButton_.setBounds(keyRow.removeFromLeft(std::max(keyButton_.idealWidth(), 190)));
            keyRow.removeFromLeft(m.gap);
            if (keyClear_.isVisible())
            {
                keyClear_.setBounds(keyRow.removeFromLeft(std::max(keyClear_.idealWidth(), 130)));
                keyRow.removeFromLeft(m.gap);
            }
            keyMsgArea_ = keyRow;
        }
        auto row1 = trig.removeFromTop(ctl);
        trig.removeFromTop(m.gap);
        channel_.setBounds(row1.removeFromLeft(channel_.idealWidth()));
        row1.removeFromLeft(m.gap * 3);
        if (stacked)
        {
            auto programRow = trig.removeFromTop(ctl);
            trig.removeFromTop(m.gap);
            program_.setBounds(programRow.removeFromLeft(program_.idealWidth()));
        }
        else
        {
            program_.setBounds(row1.removeFromLeft(program_.idealWidth()));
        }
        auto row2 = trig;
        assign_.setBounds(row2.removeFromLeft(std::max(assign_.idealWidth(), 110)));
        row2.removeFromLeft(m.gap);
        clear_.setBounds(row2.removeFromLeft(std::max(clear_.idealWidth(), 100)));
        row2.removeFromLeft(m.gap * 2);
        triggerInfoArea_ = row2;
    }
    else
    {
        auto head = d.removeFromBottom(heading);
        d.removeFromBottom(m.gap);
        triggersToggle_.setBounds(head.removeFromLeft(toggleW));
        head.removeFromLeft(m.gap * 2);
        triggerHeadingArea_ = {};
        keyButton_.setBounds(head.removeFromLeft(std::max(keyButton_.idealWidth(), 150)));
        head.removeFromLeft(m.gap * 2);
        triggerInfoArea_ = head; // el Program Change actual, junto a los botones
    }

    // Lista de cambios (WS-081). Con cambios ocupa todo el ancho; sin cambios, debajo de su título quedan las listas de
    // canales y plugins que incluye el snapshot, como antes.
    const int headH = std::max(ctl, m.fontHeight + 8);
    diffHeadArea_ = d.removeFromTop(headH);
    showAllButton_.setBounds(diffHeadArea_.removeFromRight(std::max(showAllButton_.idealWidth(), 140)).withHeight(ctl));
    d.removeFromTop(m.gap / 2);
    diffListArea_ = d;
    const int half = (d.getWidth() - m.gap * 2) / 2;
    channelsArea_ = d.removeFromLeft(half);
    d.removeFromLeft(m.gap * 2);
    pluginsArea_ = d;
}

// WS-081: una línea por canal con chips (icono + texto: el color nunca es la única señal) y, con "Mostrar todo", el
// detalle de cada cambio debajo. Lo que no cabe se resume en "… y N más".
void SnapshotsView::paintDiff(juce::Graphics& g, juce::Rectangle<int> area)
{
    const auto& t = theme();
    const auto m = metricsFor(density());
    const int lineH = m.fontHeight + 12;
    const int fit = std::max(area.getHeight() / lineH, 0);

    struct Chip
    {
        Icon icon;
        juce::String text;
        bool warning = false;
    };
    struct Line
    {
        juce::String head;
        std::vector<Chip> chips;
        juce::String detail; ///< línea de detalle (sin chips)
    };
    const auto iconFor = [](DiffKind kind)
    {
        switch (kind)
        {
        case DiffKind::Mute:
            return Icon::Info;
        case DiffKind::Trim:
            return Icon::Move;
        case DiffKind::Bypass:
            return Icon::Bypass;
        case DiffKind::Params:
            return Icon::Edit;
        case DiffKind::Send:
            return Icon::Send;
        case DiffKind::Missing:
            break;
        }
        return Icon::Warning;
    };

    std::vector<Line> lines;
    for (const auto& channel : diff_.channels)
    {
        Line line;
        line.head = juce::String(channel.position) + "  " + fromStd(channel.name);
        for (const auto& chip : chipsOf(channel))
            line.chips.push_back({iconFor(chip.kind), fromStd(chip.text), false});
        lines.push_back(std::move(line));
        if (showAll_)
            for (const auto& item : channel.items)
                for (const auto& text : item.details)
                {
                    Line detail;
                    detail.detail =
                        (item.subject.empty() ? juce::String() : fromStd(item.subject) + ":  ") + fromStd(text);
                    lines.push_back(std::move(detail));
                }
    }
    if (!diff_.missing.empty())
    {
        Line line;
        line.head = tr("app.cues.diff.missingHead");
        for (const auto& item : diff_.missing)
            line.chips.push_back({Icon::Warning, fromStd(item.chip), true});
        lines.push_back(std::move(line));
    }

    int headW = 0;
    const auto bold = t.uiFont(density(), true);
    for (const auto& l : lines)
        headW = std::max(headW, textWidth(bold, l.head));
    headW = juce::jlimit(100, std::max(area.getWidth() * 2 / 5, 100), headW + m.gap * 2);

    const auto chipFont = t.uiFontAt(density(), static_cast<float>(m.fontHeight) * 0.9f);
    const int chipH = lineH - 6;
    const int iconSize = chipH - 8;
    for (int i = 0; i < static_cast<int>(lines.size()) && i < fit; ++i)
    {
        auto row = area.removeFromTop(lineH);
        const bool last = i == fit - 1 && static_cast<int>(lines.size()) > fit;
        if (last)
        {
            g.setColour(t.textSecondary());
            g.setFont(t.uiFont(density()));
            g.drawFittedText(tr("app.cues.diff.moreLines", {{"count", static_cast<int>(lines.size()) - i}}), row,
                             juce::Justification::centredLeft, 1);
            break;
        }
        const auto& line = lines[static_cast<std::size_t>(i)];
        if (!line.detail.isEmpty())
        {
            g.setColour(t.textSecondary());
            drawMixedLine(g, line.detail, row.withTrimmedLeft(headW), t.uiFont(density()), t.monoFont(density()));
            continue;
        }
        g.setColour(t.textPrimary());
        g.setFont(bold);
        g.drawFittedText(line.head, row.removeFromLeft(headW), juce::Justification::centredLeft, 1);
        int x = row.getX();
        for (const auto& chip : line.chips)
        {
            const int w = iconSize + 4 + textWidth(chipFont, chip.text) + 16;
            if (x + w > row.getRight())
            {
                g.setColour(t.textSecondary());
                g.setFont(t.uiFont(density()));
                g.drawText(utf8("…"), x, row.getY(), row.getRight() - x, row.getHeight(),
                           juce::Justification::centredLeft);
                break;
            }
            const auto pill =
                juce::Rectangle<float>(static_cast<float>(x), static_cast<float>(row.getCentreY() - chipH / 2),
                                       static_cast<float>(w), static_cast<float>(chipH));
            const auto ink = chip.warning ? t.warnText() : t.textPrimary();
            g.setColour(t.surfaceRaised());
            g.fillRoundedRectangle(pill, t.cornerRadius());
            g.setColour(chip.warning ? ink : t.outline());
            g.drawRoundedRectangle(pill.reduced(0.5f), t.cornerRadius(), t.hairline());
            drawIcon(g, chip.icon,
                     juce::Rectangle<float>(pill.getX() + 7.0f, pill.getCentreY() - static_cast<float>(iconSize) * 0.5f,
                                            static_cast<float>(iconSize), static_cast<float>(iconSize)),
                     ink);
            g.setColour(ink);
            g.setFont(chipFont);
            g.drawText(chip.text, static_cast<int>(pill.getX()) + 7 + iconSize + 4, static_cast<int>(pill.getY()),
                       w - (7 + iconSize + 4) - 8, static_cast<int>(pill.getHeight()), juce::Justification::centredLeft,
                       true);
            x += w + m.gap;
        }
    }
}

void SnapshotsView::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto m = metricsFor(density());
    g.fillAll(t.background());

    console::drawHeader(g, t, density(), fromStd(snapshotCountText(source_.state())), listHeaderArea_);

    console::drawPanel(g, t, panelArea_.toFloat(), t.surface(), t.outline());

    const auto* sv = selectedView();
    if (sv == nullptr)
    {
        g.setColour(t.textSecondary());
        g.setFont(t.uiFont(density()));
        g.drawFittedText(tr("app.cues.empty"), panelArea_.reduced(m.margin * 2), juce::Justification::centred, 3);
        return;
    }

    // Título: color + número + nombre.
    if (!renaming_)
    {
        auto title = titleArea_;
        const int dot = m.controlHeight / 2;
        g.setColour(sv->colourArgb != 0 ? Theme::colour(sv->colourArgb) : t.outline());
        g.fillEllipse(static_cast<float>(title.getX()), static_cast<float>(title.getCentreY() - dot / 2),
                      static_cast<float>(dot), static_cast<float>(dot));
        title.removeFromLeft(dot + m.gap);
        g.setColour(t.textPrimary());
        g.setFont(t.uiFontAt(density(), static_cast<float>(m.fontHeight) * 1.5f, true));
        g.drawFittedText(juce::String(selectedIndex() + 1) + "  " + fromStd(sv->name), title,
                         juce::Justification::centredLeft, 1);
    }

    console::drawHeader(g, t, density(), tr("app.cues.colour.heading"), colourLabelArea_);

    // Qué incluye el snapshot: canales y plugins.
    const auto drawList =
        [&](juce::Rectangle<int> area, const juce::String& heading, const std::vector<std::string>& lines)
    {
        console::drawHeader(g, t, density(), heading, area.removeFromTop(m.fontHeight + 8));
        const int lineH = m.fontHeight + 8;
        const int fit = std::max(area.getHeight() / lineH, 0);
        const auto uiFont =
            t.uiFont(density()); // WS-141: nombres en la fuente de interfaz, números («+0,0 dB») en mono
        const auto monoFont = t.monoFont(density());
        for (int i = 0; i < static_cast<int>(lines.size()) && i < fit; ++i)
        {
            const bool last = i == fit - 1 && static_cast<int>(lines.size()) > fit;
            g.setColour(t.textPrimary());
            drawMixedLine(g,
                          last ? tr("app.cues.list.more", {{"count", static_cast<int>(lines.size()) - i}})
                               : fromStd(lines[static_cast<std::size_t>(i)]),
                          area.removeFromTop(lineH), uiFont, monoFont);
        }
    };
    // WS-081: título de la lista de cambios y, según haya cambios o no, el detalle o las listas de siempre.
    if (diff_.empty())
        console::drawHeader(g, t, density(), diffHeading(), diffHeadArea_);
    else
    {
        g.setColour(t.textPrimary());
        g.setFont(console::headerFont(density()));
        g.drawFittedText(console::headerText(diffHeading()), diffHeadArea_, juce::Justification::centredLeft, 1);
    }
    if (diff_.empty())
    {
        drawList(channelsArea_, tr("app.cues.list.channels", {{"count", lines_.channels.size()}}), lines_.channels);
        drawList(pluginsArea_, tr("app.cues.list.plugins", {{"count", lines_.plugins.size()}}), lines_.plugins);
    }
    else
    {
        paintDiff(g, diffListArea_);
    }

    // Disparadores asignados.

    const MidiProgramChange pending{channel_.value(), program_.value()};
    // WS-103: con los disparadores abiertos la tecla tiene su propia fila; plegados, va en la línea junto al botón.
    juce::String info = fromStd(triggerText(sv->trigger));
    if (const auto dup = duplicateTriggerIndex(source_.state(), sv->id, pending))
        info = tr("app.cues.trigger.duplicate", {{"channel", pending.channel},
                                                 {"program", pending.program},
                                                 {"number", *dup + 1},
                                                 {"info", triggerText(sv->trigger)}});
    g.setColour(t.textPrimary());
    g.setFont(t.uiFont(density()));
    g.drawFittedText(info, triggerInfoArea_, juce::Justification::centredLeft, 2);
    if (triggersOpen_ && !keyMsgArea_.isEmpty())
    {
        const bool alert = conflict_.has_value() || keyReason_.isNotEmpty();
        g.setColour(alert ? t.warnText() : t.textSecondary());
        g.setFont(t.uiFont(density()));
        g.drawFittedText(keyMessage(), keyMsgArea_, juce::Justification::centredLeft, 2);
    }
}
} // namespace backlinedsp::ui
