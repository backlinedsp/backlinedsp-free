#include "backlinedsp/ui/IoView.h"
#include "ClippedAlpha.h" // WS-150
#include "backlinedsp/ui/ConsoleStyle.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/rack/DiagnosticsLogic.h"
#include "backlinedsp/ui/rack/EngineText.h"

#include "backlinedsp/ui/rack/PluginLibraryLogic.h" // WS-048 (b): presupuesto de latencia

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

int textWidth(const juce::Font& font, const juce::String& text)
{
    return juce::GlyphArrangement::getStringWidthInt(font, text);
}

constexpr float kDimmedAlpha = 0.5f;
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// DeviceRow
// ---------------------------------------------------------------------------------------------------------------------
DeviceRow::DeviceRow()
{
    setWantsKeyboardFocus(true);
    help::set(*this, "io.device-row");
}

void DeviceRow::setData(const AudioDeviceInfo& device, bool inUse, const std::string& summary, bool faulty)
{
    device_ = device;
    inUse_ = inUse;
    summary_ = summary;
    faulty_ = faulty;
    setTitle(tr("app.io.deviceRow.title", {{"name", std::string_view(device.name)}}));
    setDescription(inUse ? tr("app.io.deviceRow.description.inUse", {{"summary", std::string_view(summary)}})
                         : fromStd(summary));
    repaint();
}

void DeviceRow::mouseUp(const juce::MouseEvent& e)
{
    if (!e.mods.isPopupMenu() && !e.mouseWasDraggedSinceMouseDown() && getLocalBounds().contains(e.getPosition()) &&
        onSelect)
        onSelect();
}

bool DeviceRow::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        if (onSelect)
            onSelect();
        return true;
    }
    return false;
}

void DeviceRow::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto bounds = getLocalBounds().toFloat().reduced(1.0f);
    const float radius = t.cornerRadius();
    const bool noData = faulty_;

    g.setColour(inUse_ ? t.surfaceRaised() : t.surface());
    g.fillRoundedRectangle(bounds, radius);
    g.setColour(inUse_ ? t.selection() : t.outline());
    g.drawRoundedRectangle(bounds, radius, inUse_ ? t.emphasisBorder() : t.hairline());
    if (hasKeyboardFocus(false)) // WS-141: foco = anillo azul
        t.paintFocusRing(g, bounds, radius);

    auto area = getLocalBounds().reduced(spacing::s + 2, 0);
    const auto detailFont = t.uiFont(density()); // WS-141: «● EN USO · resumen» es una frase
    juce::String detail = fromStd(summary_);
    if (inUse_)
        detail = summary_.empty() ? tr("app.io.deviceRow.inUse")
                                  : tr("app.io.deviceRow.inUseSummary", {{"summary", std::string_view(summary_)}});
    const int detailW = textWidth(detailFont, detail) + spacing::s;
    g.setColour(noData ? t.warnText() : t.textSecondary());
    g.setFont(detailFont);
    g.drawFittedText(detail, area.removeFromRight(detailW), juce::Justification::centredRight, 1);
    g.setColour(noData ? t.textSecondary() : t.textPrimary());
    g.setFont(t.uiFont(density(), inUse_));
    g.drawFittedText(fromStd(device_.name), area, juce::Justification::centredLeft, 1);
}

// ---------------------------------------------------------------------------------------------------------------------
// PatchMatrix
// ---------------------------------------------------------------------------------------------------------------------
PatchMatrix::PatchMatrix(bool input) : input_(input)
{
    help::set(*this, input ? "io.patch-in" : "io.patch-out");
    setTitle(input ? tr("app.io.patch.inputs.a11y") : tr("app.io.patch.outputs.a11y"));
}

void PatchMatrix::setData(const RackState& state, bool locked)
{
    const auto& names = input_ ? state.io.inputNames : state.io.outputNames;
    // WS-252 (c): las salidas de la escucha (sólo en la matriz de salidas); sin escucha designada, ninguna.
    const std::vector<int> listenOut = !input_ && state.listen.designated ? state.listen.outputs : std::vector<int>{};
    if (names == physicalNames_ && state.channels == channels_ && locked == locked_ && listenOut == listenOutputs_)
        return;
    physicalNames_ = names;
    channels_ = state.channels;
    locked_ = locked;
    listenOutputs_ = listenOut;
    setAlpha(locked ? kDimmedAlpha + 0.1f : 1.0f);
    setSize(getWidth(), geometry().totalHeight());
    repaint();
}

PatchGeometry PatchMatrix::geometry() const
{
    const auto m = metricsFor(density());
    PatchGeometry g;
    g.cellHeight = m.controlHeight;
    g.cellWidth = m.controlHeight + 44;
    g.rowHeaderWidth = 12 * m.fontHeight;
    g.columnHeaderHeight = 2 * m.fontHeight + 14;
    g.rows = static_cast<int>(physicalNames_.size());
    g.columns = static_cast<int>(channels_.size());
    return g;
}

bool PatchMatrix::cellAssigned(int physical, int channelIndex) const
{
    return channelIndex >= 0 && channelIndex < static_cast<int>(channels_.size()) &&
           patchHas(channels_[static_cast<std::size_t>(channelIndex)], physical, input_);
}

bool PatchMatrix::isListenRow(int physical) const
{
    return std::find(listenOutputs_.begin(), listenOutputs_.end(), physical) != listenOutputs_.end();
}

void PatchMatrix::tapCell(int physical, int channelIndex)
{
    if (onToggle)
        onToggle(channelIndex, physical);
}

void PatchMatrix::styleChanged()
{
    setSize(getWidth(), geometry().totalHeight());
    repaint();
}

void PatchMatrix::mouseUp(const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu() || e.mouseWasDraggedSinceMouseDown())
        return;
    if (const auto hit = hitTestPatch(geometry(), e.x, e.y))
        tapCell(hit->physical, hit->column);
}

void PatchMatrix::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto geo = geometry();
    const float radius = t.cornerRadius();
    const auto clip = g.getClipBounds();

    // Cabecera de columnas: número del canal (mono) y su nombre.
    g.setFont(t.uiFont(density(), true));
    for (int c = 0; c < geo.columns; ++c)
    {
        const juce::Rectangle<int> col(geo.rowHeaderWidth + c * geo.cellWidth, 0, geo.cellWidth,
                                       geo.columnHeaderHeight);
        if (!col.intersects(clip))
            continue;
        const auto& ch = channels_[static_cast<std::size_t>(c)];
        g.setColour(ch.active ? t.textPrimary() : t.textSecondary());
        g.setFont(t.monoFont(density()));
        g.drawFittedText(juce::String(c + 1), col.withTrimmedBottom(geo.columnHeaderHeight / 2),
                         juce::Justification::centredBottom, 1);
        g.setColour(t.textSecondary());
        g.setFont(t.uiFontAt(density(), static_cast<float>(metricsFor(density()).fontHeight) - 1.0f));
        g.drawFittedText(fromStd(ch.name), col.withTrimmedTop(geo.columnHeaderHeight / 2).reduced(3, 0),
                         juce::Justification::centredTop, 1);
    }

    const int firstRow = std::max(0, (clip.getY() - geo.columnHeaderHeight) / std::max(geo.cellHeight, 1));
    const int lastRow =
        std::min(geo.rows - 1, (clip.getBottom() - geo.columnHeaderHeight) / std::max(geo.cellHeight, 1));
    for (int r = firstRow; r <= lastRow; ++r)
    {
        const int y = geo.columnHeaderHeight + r * geo.cellHeight;
        const bool listenRow = isListenRow(r + 1);
        g.setColour(t.textPrimary());
        g.setFont(t.uiFont(density()));
        g.drawFittedText(fromStd(physicalLabel(physicalNames_, r + 1)),
                         juce::Rectangle<int>(0, y, geo.rowHeaderWidth - spacing::s, geo.cellHeight),
                         juce::Justification::centredLeft, 1);
        if (listenRow)
        {
            // WS-252 (c): la salida es de la escucha (auriculares): ninguna celda de canal. La marca se lee, no sólo se
            // ve.
            const auto row =
                juce::Rectangle<int>(geo.rowHeaderWidth, y, std::max(geo.cellWidth * geo.columns, 1), geo.cellHeight)
                    .toFloat()
                    .reduced(3.0f);
            g.setColour(t.selection().withAlpha(0.18f));
            g.fillRoundedRectangle(row, radius);
            g.setColour(t.selection());
            g.drawRoundedRectangle(row, radius, t.hairline());
            g.setColour(t.textPrimary());
            g.setFont(t.uiFont(density(), true));
            g.drawFittedText(fromStd(listen::outputRowTag()), row.toNearestInt().reduced(spacing::s, 0),
                             juce::Justification::centredLeft, 1);
            continue;
        }
        for (int c = 0; c < geo.columns; ++c)
        {
            const auto cell =
                juce::Rectangle<int>(geo.rowHeaderWidth + c * geo.cellWidth, y, geo.cellWidth, geo.cellHeight)
                    .toFloat()
                    .reduced(3.0f);
            const bool on = cellAssigned(r + 1, c);
            g.setColour(on ? t.selection() : t.surfaceRaised());
            g.fillRoundedRectangle(cell, radius);
            g.setColour(on ? t.textPrimary() : t.outline());
            g.drawRoundedRectangle(cell, radius, on ? t.emphasisBorder() : t.hairline());
            if (on)
            {
                // La marca no depende sólo del color.
                g.setColour(t.stateText(ControlState::Selected));
                g.setFont(t.uiFont(density(), true));
                g.drawFittedText(utf8("\xe2\x9c\x93"), cell.toNearestInt(), juce::Justification::centred, 1);
            }
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// PatchPanel
// ---------------------------------------------------------------------------------------------------------------------
PatchPanel::PatchPanel()
{
    addAndMakeVisible(inputs_);
    addAndMakeVisible(outputs_);
    setTitle(tr("app.io.patch.title"));
}

void PatchPanel::setData(const RackState& state, bool locked)
{
    const auto nIn = static_cast<int>(state.io.inputNames.size());
    const auto nOut = static_cast<int>(state.io.outputNames.size());
    inputsTitle_ = tr("app.io.patch.inputsTitle", {{"unused", std::to_string(unassignedPhysicalCount(state, true))},
                                                   {"total", std::to_string(nIn)}});
    outputsTitle_ = tr("app.io.patch.outputsTitle", {{"unused", std::to_string(unassignedPhysicalCount(state, false))},
                                                     {"total", std::to_string(nOut)}});
    emptyText_ = (nIn == 0 && nOut == 0) ? tr("app.io.patch.empty") : juce::String();
    inputs_.setData(state, locked);
    outputs_.setData(state, locked);
    resized();
    repaint();
}

void PatchPanel::styleChanged()
{
    inputs_.setStyle(theme(), density());
    outputs_.setStyle(theme(), density());
    resized();
}

int PatchPanel::idealWidth() const
{
    return std::max(inputs_.idealWidth(), outputs_.idealWidth()) + 2 * metricsFor(density()).gap;
}

int PatchPanel::idealHeight() const
{
    const auto m = metricsFor(density());
    const int title = m.controlHeight;
    return m.gap + title + inputs_.idealHeight() + m.margin + title + outputs_.idealHeight() + m.margin;
}

void PatchPanel::resized()
{
    const auto m = metricsFor(density());
    const int title = m.controlHeight;
    int y = m.gap;
    inputsTitleArea_ = {m.gap, y, std::max(getWidth() - 2 * m.gap, 100), title};
    y += title;
    inputs_.setBounds(m.gap, y, inputs_.idealWidth(), inputs_.idealHeight());
    y += inputs_.idealHeight() + m.margin;
    outputsTitleArea_ = {m.gap, y, std::max(getWidth() - 2 * m.gap, 100), title};
    y += title;
    outputs_.setBounds(m.gap, y, outputs_.idealWidth(), outputs_.idealHeight());
}

void PatchPanel::paint(juce::Graphics& g)
{
    const auto& t = theme();
    console::drawHeader(g, t, density(), inputsTitle_, inputsTitleArea_);
    console::drawHeader(g, t, density(), outputsTitle_, outputsTitleArea_);
    if (emptyText_.isNotEmpty())
    {
        g.setColour(t.textSecondary());
        g.setFont(t.uiFont(density()));
        g.drawFittedText(emptyText_, getLocalBounds().reduced(spacing::l), juce::Justification::centred, 2);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// IoView
// ---------------------------------------------------------------------------------------------------------------------
IoView::IoView(IRackSource& source, std::shared_ptr<DeviceScanner> scanner)
    : source_(source), scanner_(std::move(scanner))
{
    setTitle(tr("app.io.title"));
    for (auto* c : std::initializer_list<juce::Component*>{&close_, &viewport_, &patchViewport_})
        addAndMakeVisible(*c);
    for (auto* c :
         std::initializer_list<juce::Component*>{&rescan_, &detail_, &reset_, &loopback_, &cancelLoopback_, &export_,
                                                 &exportAs_, &listenSelect_, &listenPfl_, &listenAfl_, &listenLevel_})
        listContent_.addAndMakeVisible(*c);

    viewport_.setViewedComponent(&listContent_, false);
    viewport_.setScrollBarsShown(true, false);
    viewport_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover);
    patchViewport_.setViewedComponent(&patch_, false);
    patchViewport_.setScrollBarsShown(true, true);
    patchViewport_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover);

    help::set(*this, "io.panel");
    listContent_.addChildComponent(xrunZone_);
    listContent_.addChildComponent(listenZone_); // WS-252 (c)
    help::set(listenSelect_, "io.listen-output");
    help::set(listenPfl_, "io.listen-point");
    help::set(listenAfl_, "io.listen-point");
    help::set(listenLevel_, "io.listen-level");
    listenSelect_.setTitle(tr("app.io.listen.select.a11y"));
    listenPfl_.setTitle(tr("app.io.listen.pfl.a11y"));
    listenAfl_.setTitle(tr("app.io.listen.afl.a11y"));
    listenSelect_.onClick = [this]
    {
        if (showMode_) // E5: con SHOW la salida de escucha no se cambia; se dice por qué en vez de abrir el menú
        {
            report(CommandResult::Locked);
            return;
        }
        listenSelect_.open();
    };
    listenSelect_.onChoose = [this](int id)
    {
        if (id >= 1 && id <= static_cast<int>(listenOptions_.size()))
            chooseListenOutputs(listenOptions_[static_cast<std::size_t>(id) - 1].outputs);
    };
    listenPfl_.onClick = [this] { chooseListenPoint(false); };
    listenAfl_.onClick = [this] { chooseListenPoint(true); };
    listenLevel_.onValueChanged = [this](float db) { chooseListenLevel(db); };
    help::set(close_, "io.back");
    help::set(rescan_, "io.rescan");
    help::set(detail_, "io.detail");
    help::set(reset_, "io.reset");
    help::set(loopback_, "io.loopback");
    help::set(cancelLoopback_, "io.cancel-loopback");
    help::set(export_, "io.export");
    help::set(exportAs_, "io.export-as");
    close_.setTitle(tr("app.io.back.a11y"));
    rescan_.setTitle(tr("app.io.rescan.a11y"));
    detail_.setTitle(tr("app.io.detail.a11y"));
    reset_.setTitle(tr("app.io.reset.a11y"));
    loopback_.setTitle(tr("app.io.loopback.a11y"));
    cancelLoopback_.setTitle(tr("app.io.loopback.cancel.a11y"));
    cancelLoopback_.setVisible(false);
    export_.setTitle(tr("app.settings.diagnostics.export"));
    exportAs_.setTitle(tr("app.io.exportAs.a11y"));

    close_.onClick = [this]
    {
        if (onClose)
            onClose();
    };
    rescan_.onClick = [this] { rescan(); };
    detail_.onClick = [this] { requestDetail(); };
    reset_.onClick = [this] { resetXruns(); };
    loopback_.onClick = [this] { startLoopback(); };
    cancelLoopback_.onClick = [this] { cancelLoopback(); };
    export_.onClick = [this] { exportDiagnostics(); };
    exportAs_.onClick = [this] { exportDiagnosticsAs(); };
    patch_.inputs().onToggle = [this](int channel, int physical) { tapInput(channel, physical); };
    patch_.outputs().onToggle = [this](int channel, int physical) { tapOutput(channel, physical); };

    refresh();
}

IoView::~IoView()
{
    stopTimer();
    viewport_.setViewedComponent(nullptr, false);
    patchViewport_.setViewedComponent(nullptr, false);
}

void IoView::styleChanged()
{
    for (auto* c : std::initializer_list<WsComponent*>{&close_, &rescan_, &detail_, &reset_, &loopback_,
                                                       &cancelLoopback_, &export_, &exportAs_, &patch_, &listenSelect_,
                                                       &listenPfl_, &listenAfl_, &listenLevel_})
        c->setStyle(theme(), density());
    for (auto* group : {&backendChips_, &rateChips_, &bufferChips_, &budgetChips_})
        for (auto& b : *group)
            b->setStyle(theme(), density());
    for (auto* rows : {&deviceRows_, &inputRows_, &outputRows_})
        for (auto& r : *rows)
            r->setStyle(theme(), density());
    viewport_.getVerticalScrollBar().setColour(juce::ScrollBar::thumbColourId, theme().outline());
    patchViewport_.getVerticalScrollBar().setColour(juce::ScrollBar::thumbColourId, theme().outline());
    patchViewport_.getHorizontalScrollBar().setColour(juce::ScrollBar::thumbColourId, theme().outline());
    resized();
}

void IoView::report(CommandResult result, const juce::String& okText)
{
    if (onResult)
        onResult(result, okText);
}

// ---- Catálogo -------------------------------------------------------------------------------------------------------

const DeviceCatalog::Entry* IoView::browsedEntry() const
{
    return catalog_.find(browsedBackend_);
}

const std::vector<AudioDeviceInfo>& IoView::browsedDevices() const
{
    static const std::vector<AudioDeviceInfo> none;
    const auto* entry = browsedEntry();
    return entry != nullptr ? entry->devices : none;
}

void IoView::ensureBrowsedBackend()
{
    if (catalog_.entries.empty())
        return;
    if (!browsedBackend_.empty() && catalog_.find(browsedBackend_) != nullptr)
        return;
    if (!browsedBackend_.empty() && scanning())
        return; // la búsqueda aún está llegando a ese tipo
    const auto& io = source_.state().io;
    if (catalog_.find(io.backend) != nullptr)
    {
        browsedBackend_ = io.backend;
        return;
    }
    browsedBackend_ = catalog_.entries.front().backend; // el orden es el del motor
}

void IoView::syncCatalog()
{
    if (scanner_ == nullptr)
        return;
    const auto revision = scanner_->revision();
    if (revision != seenRevision_)
    {
        catalog_ = scanner_->catalog();
        seenRevision_ = revision;
    }
    everScanned_ = revision > 0;
    if ((scanner_->scanning() || pendingId_ != 0) && !isTimerRunning())
        startTimer(pollMs);
    ensureBrowsedBackend();
}

void IoView::ensureScanned()
{
    if (scanner_ != nullptr && !showMode_ && scanner_->revision() == 0 && !scanner_->scanning())
        scanner_->start();
    refresh();
}

void IoView::rescan()
{
    if (showMode_)
    {
        report(CommandResult::Locked);
        return;
    }
    if (scanner_ == nullptr)
    {
        if (onStatus)
            onStatus(tr("app.io.status.noLister"), NoticeClass::CommandError);
        return;
    }
    if (scanner_->start() && onStatus)
        onStatus(tr("app.io.status.scanning"), NoticeClass::Confirmation);
    refresh();
}

void IoView::requestDetail()
{
    if (showMode_)
    {
        report(CommandResult::Locked);
        return;
    }
    if (scanner_ == nullptr)
        return;
    if (scanner_->scanDetail(browsedBackend_) && onStatus)
        onStatus(tr("app.io.status.describingBackend", {{"backend", std::string_view(browsedBackend_)}}),
                 NoticeClass::Confirmation);
    refresh();
}

void IoView::timerCallback()
{
    if (scanner_ == nullptr)
    {
        stopTimer();
        return;
    }
    if (pendingId_ != 0)
        (void)scanner_->describeState(); // vence la descripción que lleva demasiado pendiente
    const bool nowScanning = scanner_->scanning();
    if (scanner_->revision() != seenRevision_ || nowScanning != lastScanning_)
        refresh();
    if (!scanner_->scanning() && pendingId_ == 0)
        stopTimer();
}

// ---- Acciones -------------------------------------------------------------------------------------------------------

void IoView::selectBackend(const std::string& backend)
{
    browsedBackend_ = backend;
    refresh();
}

void IoView::requestPair(const std::string& input, const std::string& output)
{
    if (showMode_)
    {
        report(CommandResult::Locked);
        return;
    }
    if (scanner_ == nullptr)
    {
        if (onStatus)
            onStatus(tr("app.io.status.noLister"), NoticeClass::CommandError);
        return;
    }
    AudioDeviceSetup setup;
    setup.backend = browsedBackend_;
    setup.inputDevice = input;
    setup.outputDevice = output;
    pendingId_ = scanner_->describe(setup); // vuelve de inmediato; la respuesta llega a syncDescribe()
    describeInfo_ = tr("app.io.describing");
    if (!isTimerRunning())
        startTimer(pollMs);
    refresh();
}

void IoView::chooseInput(int index)
{
    const auto* entry = browsedEntry();
    if (entry == nullptr || index < 0 || index >= static_cast<int>(entry->inputs.size()))
        return;
    const auto& io = source_.state().io;
    const bool sameType = io.backend == browsedBackend_;
    std::string output = sameType ? io.outputDevice : std::string();
    if (output.empty())
        output = entry->defaultOutput;
    requestPair(entry->inputs[static_cast<std::size_t>(index)], output);
}

void IoView::chooseOutput(int index)
{
    const auto* entry = browsedEntry();
    if (entry == nullptr || index < 0 || index >= static_cast<int>(entry->outputs.size()))
        return;
    const auto& io = source_.state().io;
    const bool sameType = io.backend == browsedBackend_;
    std::string input = sameType ? io.inputDevice : std::string();
    if (input.empty())
        input = entry->defaultInput;
    requestPair(input, entry->outputs[static_cast<std::size_t>(index)]);
}

void IoView::chooseDevice(int index)
{
    const auto& devices = browsedDevices();
    if (index < 0 || index >= static_cast<int>(devices.size()))
        return;
    const auto& d = devices[static_cast<std::size_t>(index)];
    requestPair(d.isInput ? d.name : std::string(), d.isOutput ? d.name : std::string());
}

void IoView::syncDescribe()
{
    if (pendingId_ == 0 || scanner_ == nullptr)
        return;
    const auto state = scanner_->describeState();
    if (state.id != pendingId_)
        return;
    const auto names = [&]
    {
        const auto& setup = state.setup;
        if (setup.inputDevice == setup.outputDevice || setup.inputDevice.empty() || setup.outputDevice.empty())
            return fromStd(setup.inputDevice.empty() ? setup.outputDevice : setup.inputDevice);
        return fromStd(setup.inputDevice) + " / " + fromStd(setup.outputDevice);
    };
    switch (state.status)
    {
    case DescribeStatus::Pending:
        describeInfo_ = tr("app.io.describingNames", {{"names", names().toStdString()}});
        break;
    case DescribeStatus::Ok:
    {
        pendingId_ = 0;
        describeInfo_ = {};
        for (std::size_t i = 0; i < state.description.warnings.size(); ++i) // WS-334 (4c): con su causa, si la hay
            describeInfo_ += juce::String(describeInfo_.isEmpty() ? "" : "  ") +
                             fromStd(composeStatusListItem("audio.deviceWarning", state.description.warningCauses,
                                                           state.description.warnings, i));
        if (showMode_)
        {
            report(CommandResult::Locked); // el modo SHOW se activó mientras se describía: no se aplica
            break;
        }
        report(source_.selectAudioDevices(state.description),
               tr("app.io.status.device", {{"names", names().toStdString()}}));
        break;
    }
    case DescribeStatus::Failed:
    case DescribeStatus::TimedOut:
        pendingId_ = 0;
        describeInfo_ = fromStd(state.message);
        break;
    case DescribeStatus::Idle:
        pendingId_ = 0;
        describeInfo_ = {};
        break;
    }
}

void IoView::chooseSampleRate(double rate)
{
    report(source_.setSampleRate(rate), tr("app.io.status.sampleRate", {{"rate", sampleRateText(rate)}}));
}

void IoView::chooseBufferSize(int frames)
{
    report(source_.setBufferSize(frames), tr("app.io.status.buffer", {{"count", frames}}));
}

void IoView::chooseLatencyBudget(float ms)
{
    report(source_.setLatencyBudgetMs(ms), ms > 0.0f
                                               ? tr("app.io.status.budget", {{"budget", latencyBudgetChoiceText(ms)}})
                                               : tr("app.io.status.budgetOff"));
}

// ---- WS-252 (c): bloque «Escucha (auriculares)»
// ----------------------------------------------------------------------

void IoView::chooseListenOutputs(const std::vector<int>& outputs)
{
    if (outputs.empty())
    {
        report(source_.clearListen(), tr("app.io.status.listenCleared"));
        return;
    }
    ListenRequest request;
    request.outputs = outputs;
    report(source_.setListen(request), tr("app.io.status.listenOutputs", {{"outputs", listen::outputsLabel(outputs)}}));
}

void IoView::chooseListenPoint(bool afl)
{
    if (!source_.state().listen.designated)
    {
        if (onStatus)
            onStatus(tr("app.io.status.listenChooseFirst"), NoticeClass::CommandError);
        return;
    }
    ListenRequest request;
    request.afl = afl;
    report(source_.setListen(request), tr("app.io.status.listenPoint", {{"point", listen::pointText(afl)}}));
}

void IoView::chooseListenLevel(float db)
{
    ListenRequest request;
    request.levelDb = db;
    report(source_.setListen(request), {}); // el nivel se oye al moverlo: sin aviso en cada paso del arrastre
}

void IoView::tickMeters()
{
    if (listenShown_)
        listenLevel_.setMeter(source_.listenMeter());
}

void IoView::tapInput(int channelIndex, int physical)
{
    const auto& channels = source_.state().channels;
    if (channelIndex < 0 || channelIndex >= static_cast<int>(channels.size()))
        return;
    const auto& ch = channels[static_cast<std::size_t>(channelIndex)];
    const bool has = patchHas(ch, physical, true);
    report(source_.setPatchInput(ch.id, physical, !has),
           has ? tr("app.io.status.inputRemoved", {{"channel", channelIndex + 1}})
               : tr("app.io.status.inputAdded", {{"channel", channelIndex + 1}}));
}

void IoView::tapOutput(int channelIndex, int physical)
{
    const auto& channels = source_.state().channels;
    if (channelIndex < 0 || channelIndex >= static_cast<int>(channels.size()))
        return;
    const auto& ch = channels[static_cast<std::size_t>(channelIndex)];
    if (patch_.outputs().isListenRow(physical)) // WS-252 (c): el motor lo rechazaría (`routing.listenOverlap`)
    {
        if (onStatus)
            onStatus(tr("app.io.status.listenOutputTaken"), NoticeClass::CommandError);
        return;
    }
    const bool has = patchHas(ch, physical, false);
    report(source_.setPatchOutput(ch.id, physical, !has),
           has ? tr("app.io.status.outputRemoved", {{"channel", channelIndex + 1}})
               : tr("app.io.status.outputAdded", {{"channel", channelIndex + 1}}));
}

void IoView::startLoopback()
{
    report(source_.startLoopback(), tr("app.io.status.measuring"));
}

void IoView::cancelLoopback()
{
    report(source_.cancelLoopback(), tr("app.io.status.measureCancelled"));
}

void IoView::resetXruns()
{
    // WS-153 (c): la misma orden y el mismo aviso que el botón del panel de cortes.
    const auto hhmm = juce::Time::getCurrentTime().formatted("%H:%M").toStdString();
    report(source_.resetXruns(), fromStd(cuts::resetDoneText(hhmm)));
}

void IoView::exportDiagnostics()
{
    report(source_.saveDiagnostics(std::nullopt), tr("app.io.status.savingReport"));
}

void IoView::exportDiagnosticsAs()
{
    if (!onSaveDiagnosticsAs)
    {
        report(CommandResult::Unsupported);
        return;
    }
    onSaveDiagnosticsAs();
}

// ---- Construcción de la pantalla
// -------------------------------------------------------------------------------------

namespace
{
template <typename Button, typename Make>
void syncCount(std::vector<std::unique_ptr<Button>>& items, std::size_t count, juce::Component& parent, Make make)
{
    while (items.size() > count)
        items.pop_back();
    while (items.size() < count)
    {
        items.push_back(make());
        parent.addAndMakeVisible(*items.back());
    }
}
} // namespace

void IoView::rebuildChips()
{
    const auto& st = source_.state();
    const auto makeChip = [this]
    {
        auto b = std::make_unique<WsButton>();
        b->setStyle(theme(), density());
        return b;
    };

    // Tipos
    syncCount(backendChips_, catalog_.entries.size(), listContent_, makeChip);
    for (std::size_t i = 0; i < backendChips_.size(); ++i)
    {
        const auto& name = catalog_.entries[i].backend;
        help::set(*backendChips_[i], "io.backend");
        backendChips_[i]->setText(fromStd(name));
        backendChips_[i]->setSelected(name == browsedBackend_);
        backendChips_[i]->setTitle(tr("app.io.backend.a11y", {{"name", std::string_view(name)}}));
        backendChips_[i]->onClick = [this, name] { selectBackend(name); };
        setClippedAlpha(*backendChips_[i], showMode_ ? kDimmedAlpha : 1.0f);
    }

    // Dispositivos del tipo mostrado: dos listas (entradas y salidas) si el tipo las separa, una si es dúplex.
    const auto* entry = browsedEntry();
    const auto& devices = browsedDevices();
    separateMode_ = entry != nullptr && entry->separate;
    const auto makeRow = [this]
    {
        auto r = std::make_unique<DeviceRow>();
        r->setStyle(theme(), density());
        return r;
    };
    // Resumen de una fila: canales o "desconectada" si ya se describió; si no, de qué lado sirve el dispositivo.
    const auto summaryOf = [](const AudioDeviceInfo& info, bool showRole)
    {
        auto summary = deviceSummaryText(info);
        if (summary.empty() && showRole)
            summary = info.isInput && info.isOutput
                          ? i18n::tr("app.io.device.roleBoth")
                          : (info.isInput ? i18n::tr("app.io.device.roleInput") : i18n::tr("app.io.device.roleOutput"));
        return summary;
    };
    const auto fill = [&](std::vector<std::unique_ptr<DeviceRow>>& rows, const std::vector<AudioDeviceInfo>& infos,
                          const std::function<bool(const AudioDeviceInfo&)>& inUseOf,
                          const std::function<void(int)>& choose, bool showRole)
    {
        syncCount(rows, infos.size(), listContent_, makeRow);
        for (std::size_t i = 0; i < rows.size(); ++i)
        {
            rows[i]->setData(infos[i], inUseOf(infos[i]), summaryOf(infos[i], showRole), !infos[i].error.empty());
            rows[i]->onSelect = [choose, i] { choose(static_cast<int>(i)); };
            rows[i]->setAlpha(showMode_ ? kDimmedAlpha : 1.0f);
        }
    };
    const auto infoFor = [&](const std::vector<std::string>& names)
    {
        std::vector<AudioDeviceInfo> infos;
        for (const auto& name : names)
        {
            if (const auto* known = entry != nullptr ? entry->findDevice(name) : nullptr)
                infos.push_back(*known);
            else
            {
                AudioDeviceInfo bare;
                bare.backend = browsedBackend_;
                bare.name = name;
                infos.push_back(std::move(bare));
            }
        }
        return infos;
    };
    const bool sameType = st.io.backend == browsedBackend_;
    if (separateMode_)
    {
        fill(
            inputRows_, infoFor(entry->inputs), [&](const AudioDeviceInfo& d)
            { return sameType && d.name == st.io.inputDevice; }, [this](int i) { chooseInput(i); }, false);
        fill(
            outputRows_, infoFor(entry->outputs), [&](const AudioDeviceInfo& d)
            { return sameType && d.name == st.io.outputDevice; }, [this](int i) { chooseOutput(i); }, false);
        deviceRows_.clear();
    }
    else
    {
        fill(
            deviceRows_, devices, [&](const AudioDeviceInfo& d)
            { return sameType && (d.name == st.io.outputDevice || d.name == st.io.inputDevice); },
            [this](int i) { chooseDevice(i); }, true);
        inputRows_.clear();
        outputRows_.clear();
    }
    if (!devices.empty())
        deviceListInfo_ = {};
    else if (scanning())
        deviceListInfo_ = tr("app.io.list.searching", {{"backend", scanner_->currentBackend()}});
    else if (scanner_ == nullptr)
        deviceListInfo_ = tr("app.io.list.unavailable");
    else if (!everScanned_)
        deviceListInfo_ = showMode_ ? tr("app.io.list.showOff") : tr("app.io.list.pressRescan");
    else if (!catalog_.error.empty())
        deviceListInfo_ = fromStd(catalog_.error);
    else
        deviceListInfo_ = tr("app.io.list.none");

    // Tasa y buffer del dispositivo actual
    rateValues_ = st.io.sampleRates;
    bufferValues_ = st.io.bufferSizes;
    syncCount(rateChips_, rateValues_.size(), listContent_, makeChip);
    for (std::size_t i = 0; i < rateChips_.size(); ++i)
    {
        const double rate = rateValues_[i];
        help::set(*rateChips_[i], "io.rate");
        rateChips_[i]->setText(fromStd(sampleRateText(rate)));
        rateChips_[i]->setSelected(rate == st.sampleRate);
        rateChips_[i]->setTitle(tr("app.io.rate.a11y", {{"rate", sampleRateText(rate)}}));
        rateChips_[i]->onClick = [this, rate] { chooseSampleRate(rate); };
        setClippedAlpha(*rateChips_[i], showMode_ ? kDimmedAlpha : 1.0f);
    }
    syncCount(bufferChips_, bufferValues_.size(), listContent_, makeChip);
    for (std::size_t i = 0; i < bufferChips_.size(); ++i)
    {
        const int frames = bufferValues_[i];
        help::set(*bufferChips_[i], "io.buffer");
        bufferChips_[i]->setText(juce::String(frames));
        bufferChips_[i]->setSelected(frames == st.bufferSize);
        bufferChips_[i]->setTitle(tr("app.io.buffer.a11y", {{"count", frames}}));
        bufferChips_[i]->onClick = [this, frames] { chooseBufferSize(frames); };
        setClippedAlpha(*bufferChips_[i], showMode_ ? kDimmedAlpha : 1.0f);
    }
    // WS-048 (b): presupuesto de latencia por canal (valores fijos táctiles; el actual si no es uno de ellos).
    budgetValues_ = latencyBudgetChoices(st.latencyBudgetMs);
    syncCount(budgetChips_, budgetValues_.size(), listContent_, makeChip);
    for (std::size_t i = 0; i < budgetChips_.size(); ++i)
    {
        const float value = budgetValues_[i];
        help::set(*budgetChips_[i], "io.budget");
        budgetChips_[i]->setText(fromStd(latencyBudgetChoiceText(value)));
        budgetChips_[i]->setSelected(value == st.latencyBudgetMs);
        budgetChips_[i]->setTitle(tr("app.io.budget.a11y", {{"budget", latencyBudgetChoiceText(value)}}));
        budgetChips_[i]->onClick = [this, value] { chooseLatencyBudget(value); };
        setClippedAlpha(*budgetChips_[i], showMode_ ? kDimmedAlpha : 1.0f);
    }
    // WS-252 (c): bloque «Escucha (auriculares)». Un motor anterior (sin `listen`) no lo enseña.
    listenShown_ = st.listen.known;
    listenOptions_.clear();
    listenNoFree_ = {};
    listenStatus_ = {};
    listenLocked_ = {};
    listenStatusWarning_ = false;
    if (listenShown_)
    {
        const auto& l = st.listen;
        listenOptions_ = listen::outputOptions(l);
        std::vector<SelectOption> options;
        for (std::size_t i = 0; i < listenOptions_.size(); ++i)
        {
            SelectOption o;
            o.id = static_cast<int>(i) + 1;
            o.text = listenOptions_[i].text;
            o.ticked = listenOptions_[i].current;
            o.separatorBefore = i == 1; // «Sin escucha» y, debajo, las salidas
            options.push_back(std::move(o));
        }
        listenSelect_.setOptions(std::move(options));
        listenSelect_.setText(fromStd(listen::selectedText(l)));
        listenSelect_.setTitle(tr("app.io.listen.selectOpen.a11y", {{"current", listenSelect_.text().toStdString()}}));
        listenPfl_.setSelected(!l.afl);
        listenAfl_.setSelected(l.afl);
        listenLevel_.setValueDb(l.levelDb);
        listenLevel_.setActive(l.designated);
        listenLevel_.setMeter(source_.listenMeter());
        const bool noFree = !listen::hasFreeOutputs(l) && !l.designated;
        if (noFree)
            listenNoFree_ = fromStd(listen::noFreeOutputsText());
        if (showMode_)
            listenLocked_ = fromStd(listen::outputLockedText());
        const auto status = listen::statusLine(st);
        listenStatus_ = fromStd(status.text);
        listenStatusWarning_ = status.warning;
        setClippedAlpha(listenSelect_, showMode_ || noFree ? kDimmedAlpha : 1.0f); // SHOW: «Sale por» bloqueado
        setClippedAlpha(listenPfl_, l.designated ? 1.0f : kDimmedAlpha); // punto y nivel siguen operativos con SHOW
        setClippedAlpha(listenAfl_, l.designated ? 1.0f : kDimmedAlpha);
    }
    setClippedAlpha(rescan_, showMode_ || scanning() ? kDimmedAlpha : 1.0f);
    setClippedAlpha(detail_, showMode_ || scanning() || entry == nullptr || !entry->scanned || entry->detailed
                                 ? kDimmedAlpha
                                 : 1.0f);
    setClippedAlpha(loopback_, showMode_ || st.io.loopback.phase == LoopbackPhase::Measuring ? kDimmedAlpha : 1.0f);
    // WS-054 (b): el motivo del botón deshabilitado va también en su título.
    loopback_.setTitle(showMode_ ? fromStd(loopbackShowText()) : tr("app.io.loopback.a11y"));
    {
        auto summary = st.io.cuts; // WS-153 (c): se atenúa con la misma regla que «Poner a cero» del panel
        summary.total = st.io.xruns;
        setClippedAlpha(reset_, cuts::resetEnabled(summary) ? 1.0f : kDimmedAlpha);
    }
}

void IoView::setEmbedded(bool embedded)
{
    if (embedded_ == embedded)
        return;
    embedded_ = embedded;
    close_.setVisible(!embedded);
    refresh();
    resized();
}

void IoView::refresh()
{
    const auto& st = source_.state();
    showMode_ = st.showMode;
    syncCatalog();
    syncDescribe();
    lastScanning_ = scanning();
    rebuildChips();
    patch_.setData(st, showMode_);
    headerTitle_ = embedded_ ? tr("app.io.header.embedded") : tr("app.io.header.full");
    headerStatus_ = st.io.deviceName.empty()
                        ? tr("app.io.header.status", {{"state", engineStateText(st.io.engine)}})
                        : tr("app.io.header.statusDevice", {{"state", engineStateText(st.io.engine)},
                                                            {"device", std::string_view(st.io.deviceName)}});
    layoutLeft();
    layoutPatch();
    repaint();
}

void IoView::layoutLeft()
{
    const auto m = metricsFor(density());
    const auto& st = source_.state();
    const int w = std::max(viewport_.getWidth() - viewport_.getScrollBarThickness(), 240);
    const int x0 = m.gap;
    const int avail = w - 2 * m.gap;
    const int h = m.controlHeight;
    const int lineH = m.fontHeight + 12;
    labels_.clear();

    int y = m.gap;
    const auto heading = [&](const juce::String& text)
    {
        labels_.push_back({{x0, y, avail, h}, text, LabelKind::Heading});
        y += h + m.gap / 2;
    };
    const auto keyValue = [&](const juce::String& key, const juce::String& value, LabelKind kind = LabelKind::Value)
    {
        const int keyW = std::min(avail / 2, 12 * m.fontHeight);
        labels_.push_back({{x0, y, keyW, lineH}, key, LabelKind::Caption});
        labels_.push_back({{x0 + keyW, y, avail - keyW, lineH}, value, kind});
        y += lineH;
    };
    // WS-141: sólo los números van en monoespaciada; «sin dato», «midiendo…» y demás textos, en la fuente de interfaz.
    const auto numeric = [](const juce::String& text)
    {
        const auto c = text.isEmpty() ? juce::juce_wchar(0) : text[0];
        return (c >= '0' && c <= '9') || c == '+' || c == 0x2212;
    };
    const auto caption = [&](const juce::String& text)
    {
        labels_.push_back({{x0, y, avail, lineH}, text, LabelKind::Caption});
        y += lineH;
    };
    // Reparte botones en filas que saltan de línea al llegar al borde.
    const auto flow = [&](std::vector<std::unique_ptr<WsButton>>& chips)
    {
        int x = x0;
        for (auto& c : chips)
        {
            const int cw = std::max(c->idealWidth(), h);
            if (x > x0 && x + cw > x0 + avail)
            {
                x = x0;
                y += h + m.gap;
            }
            c->setBounds(x, y, cw, h);
            x += cw + m.gap;
        }
        if (!chips.empty())
            y += h + m.gap;
    };
    const auto info = [&](const juce::String& text, LabelKind kind = LabelKind::Info)
    {
        labels_.push_back({{x0, y, avail, h}, text, kind});
        y += h + m.gap;
    };

    // 1. Dispositivo
    heading(tr("app.io.section.device"));
    keyValue(tr("app.io.key.state"), fromStd(engineStateText(st.io.engine)),
             st.io.engine == EngineState::Running ? LabelKind::Value : LabelKind::Warning);
    if ((st.io.engine == EngineState::Error || st.io.engine == EngineState::DeviceLost) && !st.io.lastError.empty())
        keyValue(
            tr("app.io.key.error"), // WS-334 (3b): la causa del motor en el idioma de la interfaz; sin ella, su texto
            fromStd(composeStatusText("audio.lastError", st.io.lastErrorCause, st.io.lastError)), LabelKind::Warning);
    if (const auto restored = restoredDeviceNotice(st.io); !restored.empty()) // WS-060 (b): se restauró el anterior
    {
        labels_.push_back({{x0, y, avail, 2 * lineH}, fromStd(restored), LabelKind::Warning});
        y += 2 * lineH + m.gap / 2;
    }
    if (!st.io.inputDevice.empty() && !st.io.outputDevice.empty() && st.io.inputDevice != st.io.outputDevice)
    {
        // Entrada y salida de dispositivos distintos (WASAPI, DirectSound): se ven por separado.
        keyValue(tr("app.io.key.input"), fromStd(st.io.inputDevice));
        keyValue(tr("app.io.key.output"), fromStd(st.io.outputDevice));
        keyValue(tr("app.io.key.type"), fromStd(st.io.backend));
    }
    else
        keyValue(tr("app.io.key.device"),
                 st.io.deviceName.empty()
                     ? tr("app.io.device.none")
                     : tr("app.io.device.nameBackend", {{"name", std::string_view(st.io.deviceName)},
                                                        {"backend", std::string_view(st.io.backend)}}));
    for (std::size_t i = 0; i < st.io.warnings.size(); ++i) // WS-334 (4c): con su causa, si la hay
        info(fromStd(composeStatusListItem("audio.deviceWarning", st.io.warningCauses, st.io.warnings, i)),
             LabelKind::Warning);
    {
        const auto reported = fromStd(latencyMsText(st.io.reportedLatencyMs));
        keyValue(tr("app.io.key.reportedLatency"), reported, numeric(reported) ? LabelKind::Mono : LabelKind::Value);
        const auto opened =
            st.io.openTimeMs > 0.0f ? fromStd(latencyMsText(st.io.openTimeMs)) : tr("app.io.latency.noData");
        keyValue(tr("app.io.key.openTime"), opened, numeric(opened) ? LabelKind::Mono : LabelKind::Value);
    }
    // Lo que está pasando con la descripción del par (o del detalle de un tipo): arriba, sin desplazar la lista.
    const auto note = [&](const juce::String& text, LabelKind kind)
    {
        labels_.push_back({{x0, y, avail, 2 * lineH}, text, kind});
        y += 2 * lineH + m.gap / 2;
    };
    if (const auto* entry = browsedEntry();
        entry != nullptr && scanning() && scanner_->currentBackend() == browsedBackend_)
        note(tr("app.io.describingProgress",
                {{"done", std::to_string(entry->described)}, {"total", std::to_string(entry->devices.size())}}),
             LabelKind::Info);
    if (describeInfo_.isNotEmpty())
        note(describeInfo_, pendingId_ != 0 ? LabelKind::Info : LabelKind::Warning);
    y += m.gap / 2;
    if (showMode_)
    {
        labels_.push_back({{x0, y, avail, 2 * m.fontHeight + 16}, fromStd(showLockedText()), LabelKind::Banner});
        y += 2 * m.fontHeight + 16 + m.gap;
    }

    caption(tr("app.io.caption.backend"));
    if (backendChips_.empty())
        info(scanning() ? tr("app.io.backends.searching") : tr("app.io.backends.none"));
    flow(backendChips_);

    {
        const int rescanW = rescan_.idealWidth();
        const int detailW = detail_.idealWidth();
        labels_.push_back({{x0, y, std::max(avail - rescanW - detailW - 2 * m.gap, 40), h},
                           tr("app.io.caption.devices"),
                           LabelKind::Caption});
        rescan_.setBounds(x0 + avail - rescanW, y, rescanW, h);
        detail_.setBounds(x0 + avail - rescanW - m.gap - detailW, y, detailW, h);
        y += h + m.gap;
    }
    const int rowH = DeviceRow::preferredHeight(density());
    const auto place = [&](std::vector<std::unique_ptr<DeviceRow>>& rows)
    {
        for (auto& r : rows)
        {
            r->setBounds(x0, y, avail, rowH);
            y += rowH + m.gap;
        }
    };
    if (separateMode_)
    {
        caption(tr("app.io.caption.input"));
        place(inputRows_);
        if (inputRows_.empty())
            info(tr("app.io.list.noInputs"));
        caption(tr("app.io.caption.output"));
        place(outputRows_);
        if (outputRows_.empty())
            info(tr("app.io.list.noOutputs"));
    }
    else
    {
        place(deviceRows_);
        if (deviceRows_.empty())
            info(deviceListInfo_);
    }
    caption(tr("app.io.caption.sampleRate"));
    if (rateChips_.empty())
        info(tr("app.io.list.chooseDevice"));
    flow(rateChips_);

    caption(tr("app.io.caption.buffer"));
    if (bufferChips_.empty())
        info(tr("app.io.list.chooseDevice"));
    flow(bufferChips_);
    if (!bufferChips_.empty())
    {
        const auto current = fromStd(bufferText(st.bufferSize, st.sampleRate));
        keyValue(tr("app.io.key.currentBuffer"), current, numeric(current) ? LabelKind::Mono : LabelKind::Value);
        y += m.gap / 2;
    }

    // 2 bis. Escucha (WS-252 c, maqueta 1 de la revisión WS-181 v1): por dónde suenan los solos
    for (auto* c : std::initializer_list<juce::Component*>{&listenPfl_, &listenAfl_, &listenLevel_})
        c->setVisible(listenShown_);
    listenSelect_.setVisible(listenShown_ && listenNoFree_.isEmpty());
    listenZone_.setVisible(listenShown_);
    listenTop_ = listenBottom_ = 0;
    if (listenShown_)
    {
        const int headingY = y;
        listenTop_ = y;
        heading(fromStd(listen::headingText()));
        listenZone_.setBounds(x0, headingY, avail, h);
        const int keyW = std::min(avail / 3, 8 * m.fontHeight);
        const int ctrlX = x0 + keyW + m.gap;
        const int ctrlW = std::max(avail - keyW - m.gap, 40);
        const auto captioned = [&](const std::string& text, int rowH)
        { labels_.push_back({{x0, y, keyW, std::min(rowH, h)}, fromStd(text), LabelKind::Caption}); };
        // Sale por
        captioned(listen::outputCaption(), h);
        if (listenNoFree_.isNotEmpty())
        {
            labels_.push_back({{ctrlX, y, ctrlW, 2 * lineH}, listenNoFree_, LabelKind::Warning});
            y += 2 * lineH + m.gap;
        }
        else
        {
            const int selW = std::min(std::max(listenSelect_.idealSelectWidth(), 5 * h), ctrlW);
            listenSelect_.setBounds(ctrlX, y, selW, h);
            y += h + m.gap;
        }
        if (listenLocked_.isNotEmpty())
        {
            labels_.push_back({{x0, y, avail, 2 * lineH}, listenLocked_, LabelKind::Info});
            y += 2 * lineH + m.gap / 2;
        }
        // Punto
        captioned(listen::pointCaption(), h);
        {
            int x = ctrlX;
            for (auto* chip : {&listenPfl_, &listenAfl_})
            {
                const int cw = std::max(chip->idealWidth(), 2 * h);
                chip->setBounds(x, y, cw, h);
                x += cw + m.gap;
            }
            y += h + m.gap;
        }
        labels_.push_back(
            {{ctrlX, y, ctrlW, 2 * lineH}, fromStd(listen::pointExplanation(st.listen.afl)), LabelKind::Info});
        y += 2 * lineH + m.gap / 2;
        // Nivel (con su medidor)
        captioned(listen::levelCaption(), h);
        listenLevel_.setBounds(ctrlX, y, ctrlW, listenLevel_.idealHeight());
        y += listenLevel_.idealHeight() + m.gap;
        if (listenStatus_.isNotEmpty())
        {
            labels_.push_back({{x0, y, avail, 2 * lineH},
                               listenStatus_,
                               listenStatusWarning_ ? LabelKind::Warning : LabelKind::Info});
            y += 2 * lineH + m.gap;
        }
        listenBottom_ = y;
    }

    // 3. Presupuesto de latencia (WS-048 b)
    heading(tr("app.io.section.budget"));
    caption(tr("app.io.caption.budgetUnit"));
    flow(budgetChips_);
    labels_.push_back({{x0, y, avail, 2 * lineH},
                       st.latencyBudgetMs > 0.0f
                           ? tr("app.io.budget.on", {{"budget", latencyBudgetChoiceText(st.latencyBudgetMs)}})
                           : tr("app.io.budget.off"),
                       LabelKind::Info});
    y += 2 * lineH + m.gap;

    // 4. Diagnóstico
    heading(tr("app.io.section.diagnostics"));
    {
        const int btnW = reset_.idealWidth();
        // WS-153 (c): el mismo rótulo y el mismo número que la barra superior y el panel de cortes.
        const std::string xrunCount = std::to_string(static_cast<juce::int64>(st.io.xruns));
        auto xruns = tr("app.io.xruns", {{"count", std::string_view(xrunCount)}});
        if (st.io.cuts.since)
            if (const auto hhmm = cuts::clockOf(st.io.cuts.since->wallTime); !hhmm.empty())
                xruns =
                    tr("app.io.xrunsSince", {{"count", std::string_view(xrunCount)}, {"time", std::string_view(hhmm)}});
        labels_.push_back(
            {{x0, y, avail - btnW - m.gap, h}, xruns, st.io.xruns > 0 ? LabelKind::Warning : LabelKind::Value});
        xrunZone_.setBounds(x0, y, avail - btnW - m.gap, h);
        xrunZone_.setVisible(true);
        reset_.setBounds(x0 + avail - btnW, y, btnW, h);
        y += h + m.gap;
    }
    {
        // WS-054 (b): [Medir][texto de la fase][Cancelar mientras mide].
        const bool measuring = st.io.loopback.phase == LoopbackPhase::Measuring;
        const int btnW = std::min(loopback_.idealWidth(), avail);
        loopback_.setBounds(x0, y, btnW, h);
        const int cancelW = measuring ? std::min(cancelLoopback_.idealWidth(), std::max(avail - btnW - m.gap, 40)) : 0;
        cancelLoopback_.setVisible(measuring);
        if (measuring)
            cancelLoopback_.setBounds(x0 + avail - cancelW, y, cancelW, h);
        const int textW = std::max(avail - btnW - m.gap - (measuring ? cancelW + m.gap : 0), 40);
        const bool wide = st.io.loopback.phase == LoopbackPhase::NoSignal;
        // Sin señal pide dos líneas (nombra el cable): el texto ocupa la fila y su alto, sin tapar al botón.
        labels_.push_back(
            {{x0 + btnW + m.gap, y, textW, h},
             fromStd(loopbackText(st.io.loopback, st.sampleRate)),
             wide ? LabelKind::Warning : LabelKind::Value}); // WS-141: «midiendo…», «sin señal»… son frases
        y += h + m.gap;
        const auto rows = loopbackBreakdown(st.io.loopback, st.sampleRate);
        for (const auto& [key, value] : rows)
            keyValue(fromStd(key), fromStd(value), numeric(fromStd(value)) ? LabelKind::Mono : LabelKind::Value);
        if (!rows.empty())
            y += m.gap;
    }
    labels_.push_back({{x0, y, avail, 2 * lineH},
                       showMode_ ? fromStd(loopbackShowText()) : tr("app.io.loopback.explain"),
                       LabelKind::Info});
    y += 2 * lineH + m.gap;

    // WS-051 (b): informe de diagnóstico exportable. Los dos botones comparten fila si caben; si no, se apilan.
    caption(tr("app.io.caption.diagnosticReport"));
    {
        const int exportW = std::min(export_.idealWidth(), avail);
        const int asW = std::min(exportAs_.idealWidth(), avail);
        export_.setBounds(x0, y, exportW, h);
        if (exportW + m.gap + asW <= avail)
        {
            exportAs_.setBounds(x0 + exportW + m.gap, y, asW, h);
        }
        else
        {
            y += h + m.gap;
            exportAs_.setBounds(x0, y, asW, h);
        }
        y += h + m.gap;
    }
    labels_.push_back({{x0, y, avail, 2 * lineH}, fromStd(diagnosticsPrivacyNotice()), LabelKind::Info});
    y += 2 * lineH + m.gap;

    listContent_.setSize(w, std::max(y, viewport_.getHeight()));
    listContent_.repaint();
}

void IoView::layoutPatch()
{
    patch_.setSize(std::max(patch_.idealWidth(), patchViewport_.getMaximumVisibleWidth()),
                   std::max(patch_.idealHeight(), patchViewport_.getMaximumVisibleHeight()));
}

void IoView::resized()
{
    const auto m = metricsFor(density());
    auto area = getLocalBounds().reduced(m.margin);
    auto header = area.removeFromTop(m.controlHeight);
    if (!embedded_)
    {
        close_.setBounds(header.removeFromLeft(close_.idealWidth()));
        header.removeFromLeft(m.gap);
    }
    headerArea_ = header;
    area.removeFromTop(m.gap);

    juce::Rectangle<int> left, right;
    if (getWidth() >= 900)
    {
        left = area.removeFromLeft(std::max(static_cast<int>(area.getWidth() * 0.46f), 30 * m.fontHeight));
        area.removeFromLeft(m.margin);
        right = area;
    }
    else
    {
        left = area.removeFromTop(static_cast<int>(area.getHeight() * 0.55f));
        area.removeFromTop(m.gap);
        right = area;
    }
    viewport_.setBounds(left);
    patchHeadingArea_ = right.removeFromTop(m.controlHeight);
    patchViewport_.setBounds(right);
    layoutLeft();
    layoutPatch();
}

// ---- Pintado
// ----------------------------------------------------------------------------------------------------------

void IoView::paintLabels(juce::Graphics& g) const
{
    const auto& t = theme();
    const float radius = t.cornerRadius();
    for (const auto& label : labels_)
    {
        switch (label.kind)
        {
        case LabelKind::Heading:
            console::drawHeader(g, t, density(), label.text, label.area);
            g.setColour(t.outline());
            g.fillRect(label.area.getX(), label.area.getBottom() - 1, label.area.getWidth(), 1);
            break;
        case LabelKind::Caption:
        case LabelKind::Info:
            g.setColour(t.textSecondary());
            g.setFont(t.uiFont(density()));
            g.drawFittedText(label.text, label.area, juce::Justification::centredLeft,
                             label.kind == LabelKind::Info ? 2 : 1);
            break;
        case LabelKind::Value:
            g.setColour(t.textPrimary());
            g.setFont(t.uiFont(density()));
            g.drawFittedText(label.text, label.area, juce::Justification::centredLeft, 1);
            break;
        case LabelKind::Mono:
            g.setColour(t.textPrimary());
            g.setFont(t.monoFont(density()));
            g.drawFittedText(label.text, label.area, juce::Justification::centredLeft, 1);
            break;
        case LabelKind::Warning:
            g.setColour(t.warnText());
            g.setFont(t.uiFont(density(), true));
            g.drawFittedText(label.text, label.area, juce::Justification::centredLeft, 2);
            break;
        case LabelKind::Banner:
            g.setColour(Theme::colour(t.palette().warning));
            g.fillRoundedRectangle(label.area.toFloat(), radius);
            g.setColour(Theme::colour(t.palette().textOnAccent));
            g.setFont(t.uiFont(density(), true));
            g.drawFittedText(label.text, label.area.reduced(spacing::s, 2), juce::Justification::centredLeft, 2);
            break;
        }
    }
}

void IoView::paint(juce::Graphics& g)
{
    const auto& t = theme();
    g.fillAll(t.background());
    g.setColour(t.textPrimary());
    g.setFont(t.uiFontAt(density(), static_cast<float>(metricsFor(density()).fontHeight) * 1.25f, true));
    const int statusW =
        std::min(headerArea_.getWidth() / 2, textWidth(t.uiFont(density()), headerStatus_) + 2 * spacing::m);
    auto header = headerArea_;
    g.drawFittedText(headerTitle_, header.removeFromLeft(header.getWidth() - statusW), juce::Justification::centredLeft,
                     1);
    g.setColour(t.textSecondary());
    g.setFont(t.uiFont(density()));
    g.drawFittedText(headerStatus_, header, juce::Justification::centredRight, 1);

    console::drawHeader(g, t, density(), tr("app.io.patch.title"), patchHeadingArea_);
    g.setColour(t.outline());
    g.fillRect(patchHeadingArea_.getX(), patchHeadingArea_.getBottom() - 1, patchHeadingArea_.getWidth(), 1);
}
} // namespace backlinedsp::ui
