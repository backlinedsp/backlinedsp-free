// WS-083: copiar la cadena de un canal a otro y plantillas de canal. Parte de RackView en un archivo aparte para no
// mezclarse con el resto de la vista. Habla con el motor sólo por IRackSource: `plugin.copy` (uno por plugin, en
// orden), `chain.exportRfx` con estado y `chain.importRfx`. Los pasos que necesitan una decisión del usuario se
// resuelven en el mismo panel en línea que el menú «⋯» del canal (ChainChoicePanel), sin ventanas ni hover.

#include "backlinedsp/ui/RackView.h"

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/EngineText.h"

#include <algorithm>
#include <array>

namespace backlinedsp::ui
{
namespace
{
juce::String text(const std::string& s)
{
    return juce::String::fromUTF8(s.c_str());
}

const ChannelView* viewOf(const RackState& rack, ChannelId id)
{
    for (const auto& c : rack.channels)
        if (c.id == id)
            return &c;
    return nullptr;
}

std::string joinWith(const std::vector<std::string>& names, const char* separator)
{
    std::string out;
    for (std::size_t i = 0; i < names.size(); ++i)
        out += (i == 0 ? "" : separator) + names[i];
    return out;
}

constexpr std::int64_t kStepTimeoutMs = 15000;

const std::vector<PluginDescription>& emptyCatalog()
{
    static const std::vector<PluginDescription> none;
    return none;
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Menú «⋯» del canal
// ---------------------------------------------------------------------------------------------------------------------
std::vector<ChoiceEntry> RackView::rootChannelMenuEntries(const RemovePlan& plan) const
{
    const auto& st = source_.state();
    const auto* view = viewOf(st, plan.channel);
    const bool hasPlugins = view != nullptr && !view->slots.empty();
    std::vector<ChoiceEntry> entries;
    ChoiceEntry copy;
    copy.id = "copy-chain";
    copy.text = i18n::tr("app.templates.menu.copyChain");
    copy.dimmed = !hasPlugins || st.channels.size() < 2;
    entries.push_back(copy);
    ChoiceEntry save;
    save.id = "save-template";
    save.text = i18n::tr("app.templates.menu.save");
    save.dimmed = !hasPlugins || templates_ == nullptr;
    entries.push_back(save);
    ChoiceEntry apply;
    apply.id = "apply-template";
    apply.text = i18n::tr("app.templates.menu.apply");
    apply.dimmed = templates_ == nullptr || st.showMode;
    entries.push_back(apply);
    ChoiceEntry separator;
    separator.separator = true;
    entries.push_back(separator);
    for (auto& e : channelMenuEntries(plan))
        entries.push_back(std::move(e));
    return entries;
}

bool RackView::isTemplateMenuId(const std::string& id) const
{
    return id == "copy-chain" || id == "save-template" || id == "apply-template" || id == "mode-append" ||
           id == "mode-replace" || id == "missing-skip" || id == "missing-all" || id.compare(0, 8, "copy-to:") == 0 ||
           id.compare(0, 4, "tpl:") == 0;
}

void RackView::ensureChoicePanel()
{
    if (choice_)
        return;
    choice_ = std::make_unique<ChainChoicePanel>();
    choice_->setStyle(theme_, density_);
    choice_->onChoose = [this](const std::string& id) { chooseChannelMenuEntry(id); };
    choice_->onCancel = [this] { closeChannelMenu(); };
    addChildComponent(*choice_);
}

TextMeasure RackView::panelMeasure(bool bold) const
{
    const auto font = theme_.uiFont(density_, bold);
    return [font](const std::string& s)
    { return juce::GlyphArrangement::getStringWidth(font, juce::String::fromUTF8(s.c_str())); };
}

void RackView::showFlowPanel(const juce::String& title, std::vector<ChoiceEntry> entries, const juce::String& message,
                             const FlowFit& fit)
{
    ensureChoicePanel();
    choice_->setBounds(getLocalBounds());
    juce::String finalTitle = title;
    if (fit)
    {
        // Primera pasada: sólo para conocer el ancho que dará el panel con esta densidad y ventana.
        choice_->setContent(title, entries, {metricsFor(density_).margin, top_.getBottom()}, message);
        const auto m = metricsFor(density_);
        const float titleWidth = static_cast<float>(choice_->boxBounds().getWidth() - 2 * (m.margin / 2 + 2)) - 4.0f;
        // Las filas pierden además la barra de desplazamiento y el relleno de los botones.
        const float rowWidth = titleWidth - 16.0f - 2.0f * static_cast<float>(spacing::s);
        std::string fitted = title.toStdString();
        fit(titleWidth, rowWidth, fitted, entries);
        finalTitle = juce::String::fromUTF8(fitted.c_str());
    }
    choice_->setContent(finalTitle, std::move(entries), {metricsFor(density_).margin, top_.getBottom()}, message);
    choice_->setVisible(true);
    choice_->toFront(false);
}

void RackView::cancelTemplatePick()
{
    switch (flow_.step)
    {
    case FlowStep::PickTarget:
    case FlowStep::PickTemplate:
    case FlowStep::PickMissing:
    case FlowStep::PickMode:
        flow_ = TemplateFlow{};
        break;
    default:
        break;
    }
}

bool RackView::chooseTemplateEntry(const std::string& id)
{
    const auto& st = source_.state();
    if (id == "copy-chain")
    {
        const auto source = choiceChannel_;
        flow_ = TemplateFlow{};
        flow_.kind = FlowKind::CopyChain;
        flow_.source = source;
        flow_.sourceLabel = channelDisplayName(st, source);
        flow_.step = FlowStep::PickTarget;
        showCopyTargets();
        return true;
    }
    if (id == "save-template")
    {
        const auto channel = choiceChannel_;
        closeChannelMenu();
        beginSaveTemplate(channel);
        return true;
    }
    if (id == "apply-template")
    {
        const auto destination = choiceChannel_;
        flow_ = TemplateFlow{};
        flow_.kind = FlowKind::ApplyTemplate;
        flow_.destination = destination;
        flow_.step = FlowStep::PickTemplate;
        showTemplatePicker();
        return true;
    }
    if (id.compare(0, 8, "copy-to:") == 0)
    {
        const auto target = parseChannelId(id.substr(8));
        if (!target || flow_.kind != FlowKind::CopyChain)
            return false;
        flow_.destination = *target;
        continueTransfer();
        return true;
    }
    if (id.compare(0, 4, "tpl:") == 0)
        return chooseTemplateByName(id.substr(4));
    if (id == "missing-skip" || id == "missing-all")
    {
        flow_.missingDecided = true;
        flow_.dropMissing = id == "missing-skip";
        continueTransfer();
        return true;
    }
    if (id == "mode-append" || id == "mode-replace")
    {
        if (flow_.kind == FlowKind::None)
            return false;
        const auto mode = id == "mode-append" ? TransferMode::Append : TransferMode::Replace;
        const auto plan = planTransfer(st, flowSource(), flow_.destination, mode);
        if (!plan.allowed())
        {
            showStatus(text(plan.blockReason), FloatNoticeKind::Error); // el panel sigue abierto
            return true;
        }
        flow_.mode = mode;
        executeFlow();
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------------------------------------------------
// Copiar cadena a…
// ---------------------------------------------------------------------------------------------------------------------
void RackView::showCopyTargets()
{
    const auto& st = source_.state();
    const auto source = chainSource(st, flow_.source);
    if (!source || source->pluginCount == 0)
    {
        flow_ = TemplateFlow{};
        closeChannelMenu();
        showStatus(tr("app.templates.copy.noPlugins"), FloatNoticeKind::Error);
        return;
    }
    std::vector<ChoiceEntry> entries;
    for (const auto target : transferTargets(st, flow_.source))
    {
        const auto append = planTransfer(st, *source, target, TransferMode::Append);
        const auto replace = planTransfer(st, *source, target, TransferMode::Replace);
        const bool blocked = !append.allowed() && !replace.allowed();
        ChoiceEntry e;
        e.id = "copy-to:" + toString(target);
        const auto targetName = channelDisplayName(st, target);
        const auto* v = viewOf(st, target);
        const int targetPlugins = v != nullptr ? static_cast<int>(v->slots.size()) : 0;
        // Una clave por forma: con o sin plugins, con o sin «no permitido».
        if (targetPlugins > 0)
            e.text = blocked ? i18n::tr("app.templates.copy.targetCountBlocked",
                                        {{"name", std::string_view(targetName)}, {"count", targetPlugins}})
                             : i18n::tr("app.templates.copy.targetCount",
                                        {{"name", std::string_view(targetName)}, {"count", targetPlugins}});
        else
            e.text = blocked ? i18n::tr("app.templates.copy.targetBlocked", {{"name", std::string_view(targetName)}})
                             : targetName;
        e.dimmed = blocked;
        entries.push_back(std::move(e));
    }
    const auto sourceLabel = flow_.sourceLabel;
    const auto copyTitle = [](const std::string& label)
    { return i18n::tr("app.templates.copy.title", {{"source", std::string_view(label)}}); };
    showFlowPanel(text(copyTitle(sourceLabel)), std::move(entries),
                  text(transferSummary(source->pluginCount, source->latencyMs, st.sampleRate)),
                  [this, sourceLabel, copyTitle](float titleWidth, float, std::string& title, std::vector<ChoiceEntry>&)
                  {
                      // Un nombre largo pierde palabras con «…» en vez de partirse a mitad de palabra (WS-102).
                      title = fitTitleWithName(copyTitle, sourceLabel, i18n::tr("app.templates.copy.titleShort"),
                                               titleWidth, panelMeasure(true));
                  });
}

bool RackView::beginCopyChain(ChannelId from, ChannelId to)
{
    const auto& st = source_.state();
    flow_ = TemplateFlow{};
    flow_.kind = FlowKind::CopyChain;
    flow_.source = from;
    flow_.destination = to;
    flow_.sourceLabel = channelDisplayName(st, from);
    flow_.step = FlowStep::PickTarget;
    if (!chainSource(st, from) || viewOf(st, to) == nullptr)
    {
        flow_ = TemplateFlow{};
        showStatus(tr("app.templates.itemNotFound"), FloatNoticeKind::Error);
        return false;
    }
    choiceChannel_ = from;
    const auto source = *chainSource(st, from);
    const bool possible = planTransfer(st, source, to, TransferMode::Append).allowed() ||
                          planTransfer(st, source, to, TransferMode::Replace).allowed();
    continueTransfer();
    return possible;
}

// ---------------------------------------------------------------------------------------------------------------------
// Aplicar plantilla
// ---------------------------------------------------------------------------------------------------------------------
void RackView::showTemplatePicker()
{
    const auto& st = source_.state();
    std::vector<ChoiceEntry> entries;
    struct PickerRow // nombre, piezas del resumen y fecha de cada fila (WS-102)
    {
        std::string name;
        std::vector<std::string> pieces;
        std::string date;
    };
    std::vector<PickerRow> rows;
    if (templates_ != nullptr)
        for (const auto& info : templates_->templates())
        {
            const auto source = templateSource(info);
            const auto append = planTransfer(st, source, flow_.destination, TransferMode::Append);
            const auto replace = planTransfer(st, source, flow_.destination, TransferMode::Replace);
            ChoiceEntry e;
            e.id = "tpl:" + info.name;
            e.text = info.name + "  ·  " + transferSummary(source.pluginCount, info.latencyMs, info.sampleRate);
            if (info.created.size() >= 10)
                e.text += "  ·  " + info.created.substr(0, 10); // la fecha, sin la hora
            rows.push_back({info.name, transferSummaryPieces(source.pluginCount, info.latencyMs, info.sampleRate),
                            info.created.size() >= 10 ? info.created.substr(0, 10) : std::string{}});
            e.dimmed = !append.allowed() && !replace.allowed();
            entries.push_back(std::move(e));
        }
    juce::String message;
    if (entries.empty())
        message = tr("app.templates.pick.none");
    const auto destination = channelDisplayName(st, flow_.destination);
    const auto applyTitle = [](const std::string& label)
    { return i18n::tr("app.templates.apply.title", {{"destination", std::string_view(label)}}); };
    showFlowPanel(text(applyTitle(destination)), std::move(entries), message,
                  [this, destination, rows, applyTitle](float titleWidth, float rowWidth, std::string& title,
                                                        std::vector<ChoiceEntry>& list)
                  {
                      title = fitTitleWithName(applyTitle, destination, i18n::tr("app.templates.apply.titleShort"),
                                               titleWidth, panelMeasure(true));
                      // La fecha conserva su ancho; se recorta antes el resumen y luego el nombre (WS-102).
                      for (std::size_t i = 0; i < list.size() && i < rows.size(); ++i)
                          list[i].text =
                              fitTemplateRow(rows[i].name, rows[i].pieces, rows[i].date, rowWidth, panelMeasure(false));
                  });
}

bool RackView::beginApplyTemplate(const std::string& name, ChannelId channel)
{
    if (templates_ == nullptr)
    {
        showStatus(tr("app.templates.notConnected"), FloatNoticeKind::Error);
        return false;
    }
    flow_ = TemplateFlow{};
    flow_.kind = FlowKind::ApplyTemplate;
    flow_.destination = channel;
    flow_.step = FlowStep::PickTemplate;
    choiceChannel_ = channel;
    return chooseTemplateByName(name);
}

bool RackView::chooseTemplateByName(const std::string& name)
{
    const auto* info = templates_ != nullptr ? templates_->find(name) : nullptr;
    if (info == nullptr || flow_.kind != FlowKind::ApplyTemplate)
    {
        flow_ = TemplateFlow{};
        showStatus(tr("app.templates.result.notFound"), FloatNoticeKind::Error);
        return false;
    }
    flow_.templateName = info->name;
    flow_.sourceLabel = info->name;
    flow_.missingDecided = false;
    flow_.dropMissing = false;
    const auto& st = source_.state();
    const auto source = templateSource(*info);
    const auto append = planTransfer(st, source, flow_.destination, TransferMode::Append);
    const auto replace = planTransfer(st, source, flow_.destination, TransferMode::Replace);
    if (!append.allowed() && !replace.allowed())
    {
        flow_ = TemplateFlow{};
        closeChannelMenu();
        showStatus(text(append.blockReason), FloatNoticeKind::Error);
        return true;
    }
    continueTransfer();
    return true;
}

TransferSource RackView::flowSource() const
{
    const auto& st = source_.state();
    if (flow_.kind == FlowKind::CopyChain)
    {
        const auto source = chainSource(st, flow_.source);
        return source ? *source : TransferSource{};
    }
    const auto* info = templates_ != nullptr ? templates_->find(flow_.templateName) : nullptr;
    if (info == nullptr)
        return {};
    auto source = templateSource(*info);
    // Los plugins ausentes no gastan cupo en el motor (quedan como huecos) y, si el usuario los descarta, no se cargan.
    source.quotaCount = std::max(
        source.pluginCount -
            static_cast<int>(
                missingTemplatePlugins(*info, library_ != nullptr ? library_->catalog() : emptyCatalog()).size()),
        0);
    return source;
}

/// Siguiente decisión que falta: plugins ausentes, modo (añadir / reemplazar) o ejecutar.
void RackView::continueTransfer()
{
    const auto& st = source_.state();
    const auto source = flowSource();
    const auto append = planTransfer(st, source, flow_.destination, TransferMode::Append);
    const auto replace = planTransfer(st, source, flow_.destination, TransferMode::Replace);

    if (flow_.kind == FlowKind::ApplyTemplate && !flow_.missingDecided)
    {
        const auto* info = templates_ != nullptr ? templates_->find(flow_.templateName) : nullptr;
        const auto missing =
            info != nullptr ? missingTemplatePlugins(*info, library_ != nullptr ? library_->catalog() : emptyCatalog())
                            : std::vector<std::string>{};
        if (!missing.empty())
        {
            flow_.step = FlowStep::PickMissing;
            std::vector<ChoiceEntry> entries;
            entries.push_back({"missing-skip", i18n::tr("app.templates.missing.skip"), true, false, false});
            entries.push_back({"missing-all", i18n::tr("app.templates.missing.all"), true, false, false});
            showFlowPanel(
                tr("app.templates.missing.title"), std::move(entries),
                tr("app.templates.missing.message", {{"template", std::string_view(flow_.templateName)},
                                                     {"plugins", std::string_view(joinWith(missing, ", "))}}));
            return;
        }
        flow_.missingDecided = true;
    }

    if (!append.allowed() && !replace.allowed())
    {
        const auto reason = append.blockReason;
        flow_ = TemplateFlow{};
        closeChannelMenu();
        showStatus(text(reason), FloatNoticeKind::Error);
        return;
    }

    if (append.needsChoice)
    {
        flow_.step = FlowStep::PickMode;
        showModePanel(append, replace,
                      tr("app.templates.mode.message", {{"destination", std::string_view(append.destinationName)},
                                                        {"count", append.destinationCount},
                                                        {"incoming", append.incoming},
                                                        {"source", std::string_view(flow_.sourceLabel)}}));
        return;
    }
    // Destino vacío: Añadir y Reemplazar son lo mismo. Si pasa del presupuesto de latencia, se pide confirmar.
    flow_.mode = TransferMode::Append;
    if (append.exceedsBudget)
    {
        flow_.step = FlowStep::PickMode;
        std::vector<ChoiceEntry> entries;
        entries.push_back({"mode-append",
                           flow_.kind == FlowKind::CopyChain ? i18n::tr("app.templates.budget.copyAnyway")
                                                             : i18n::tr("app.templates.budget.applyAnyway"),
                           true, !append.allowed(), false});
        showFlowPanel(flow_.kind == FlowKind::CopyChain ? tr("app.templates.budget.copyTitle")
                                                        : tr("app.templates.apply.titleShort"),
                      std::move(entries),
                      tr("app.templates.budget.message", {{"warning", std::string_view(append.budgetWarning)}}));
        return;
    }
    executeFlow();
}

void RackView::showModePanel(const TransferPlan& append, const TransferPlan& replace, const juce::String& message)
{
    // Frases completas unidas con un salto de línea.
    std::string detail = message.toStdString();
    if (append.exceedsBudget)
        detail += "\n" + i18n::tr("app.templates.mode.atEnd", {{"warning", std::string_view(append.budgetWarning)}});
    if (replace.exceedsBudget)
        detail +=
            "\n" + i18n::tr("app.templates.mode.replacing", {{"warning", std::string_view(replace.budgetWarning)}});
    std::vector<ChoiceEntry> entries;
    ChoiceEntry a;
    a.id = "mode-append";
    a.text = append.exceedsBudget ? i18n::tr("app.templates.mode.appendOver") : i18n::tr("app.templates.mode.append");
    a.dimmed = !append.allowed();
    entries.push_back(a);
    ChoiceEntry r;
    r.id = "mode-replace";
    r.text =
        replace.exceedsBudget ? i18n::tr("app.templates.mode.replaceOver") : i18n::tr("app.templates.mode.replace");
    r.dimmed = !replace.allowed();
    entries.push_back(r);
    showFlowPanel(flow_.kind == FlowKind::CopyChain
                      ? tr("app.templates.mode.titleCopy", {{"destination", std::string_view(append.destinationName)}})
                      : tr("app.templates.apply.title", {{"destination", std::string_view(append.destinationName)}}),
                  std::move(entries), text(detail));
}

// ---------------------------------------------------------------------------------------------------------------------
// Ejecución
// ---------------------------------------------------------------------------------------------------------------------
void RackView::executeFlow()
{
    const auto& st = source_.state();
    const auto plan = planTransfer(st, flowSource(), flow_.destination, flow_.mode);
    if (!plan.allowed())
    {
        const auto reason = plan.blockReason;
        flow_ = TemplateFlow{};
        closeChannelMenu();
        showStatus(text(reason), FloatNoticeKind::Error);
        return;
    }
    std::vector<PluginId> toRemove;
    if (const auto* dst = viewOf(st, flow_.destination))
    {
        if (flow_.mode == TransferMode::Replace)
            for (const auto& slot : dst->slots)
                toRemove.push_back(slot.id);
        flow_.destinationBefore = flow_.mode == TransferMode::Replace ? 0 : static_cast<int>(dst->slots.size());
        flow_.removedExisting = !toRemove.empty();
    }
    flow_.before = allPluginIds(st);
    flow_.startedMs = flowNowMs();
    if (flow_.kind == FlowKind::CopyChain)
        if (const auto* src = viewOf(st, flow_.source))
            for (const auto& slot : src->slots)
                flow_.sourceIds.push_back(slot.id);
    flow_.step = toRemove.empty() ? FlowStep::Copying : FlowStep::Removing; // ya no es un paso de elegir
    if (choice_)
        choice_->setVisible(false);
    undo_ = {}; // la operación nueva sustituye a la anterior en la pila
    for (const auto id : toRemove)
    {
        const auto r = source_.removePlugin(id);
        if (r != CommandResult::Ok && r != CommandResult::NoChange)
        {
            abortFlow(text(describeResult(r)));
            return;
        }
    }
    if (toRemove.empty())
        startFlowWork();
    else
        pumpFlow();
}

std::int64_t RackView::flowNowMs() const
{
    return flowClock_ ? flowClock_() : static_cast<std::int64_t>(juce::Time::getMillisecondCounter());
}

void RackView::startFlowWork()
{
    if (flow_.kind == FlowKind::CopyChain)
    {
        flow_.job = std::make_unique<ChainCopyJob>(flow_.sourceIds, flow_.destination, source_.state());
        flow_.step = FlowStep::Copying;
        flow_.startedMs = flowNowMs();
        pumpFlow();
        return;
    }
    const auto* info = templates_ != nullptr ? templates_->find(flow_.templateName) : nullptr;
    if (info == nullptr)
    {
        abortFlow(tr("app.templates.result.notFound"));
        return;
    }
    flow_.step = FlowStep::Importing;
    flow_.startedMs = flowNowMs();
    flow_.expectSeq = source_.chainTransfer().seq + 1; // antes de enviar: una fuente síncrona responde dentro
    const auto r = source_.importChain(flow_.destination, templates_->pathOf(*info));
    if (r != CommandResult::Ok)
        abortFlow(text(describeResult(r)));
}

void RackView::pumpFlow()
{
    if (pumpingFlow_ || flow_.step == FlowStep::Idle)
        return;
    pumpingFlow_ = true;
    struct Reset
    {
        bool& flag;
        ~Reset()
        {
            flag = false;
        }
    } reset{pumpingFlow_};
    const auto now = flowNowMs();
    const auto& st = source_.state();
    switch (flow_.step)
    {
    case FlowStep::Removing:
    {
        const auto* dst = viewOf(st, flow_.destination);
        if (dst == nullptr)
            abortFlow(tr("app.templates.errors.channelGone"));
        else if (dst->slots.empty())
            startFlowWork();
        else if (now - flow_.startedMs > kStepTimeoutMs)
            abortFlow(tr("app.templates.errors.removeTimeout"));
        break;
    }
    case FlowStep::Copying:
    {
        if (!flow_.job)
            break;
        const auto phase = flow_.job->step(source_, now);
        if (phase == ChainCopyJob::Phase::Done)
            finishCopy();
        else if (phase == ChainCopyJob::Phase::Failed)
        {
            const auto reason = describeResult(flow_.job->failure());
            const int done = flow_.job->copied();
            const int total = flow_.job->total();
            abortFlow(reason.empty() ? tr("app.templates.copy.partial", {{"done", done}, {"total", total}})
                                     : tr("app.templates.copy.partialReason",
                                          {{"done", done}, {"total", total}, {"reason", std::string_view(reason)}}));
        }
        break;
    }
    case FlowStep::Importing:
        if (now - flow_.startedMs > kStepTimeoutMs)
            abortFlow(tr("app.templates.errors.applyTimeout"));
        break;
    case FlowStep::Dropping:
    {
        const auto* dst = viewOf(st, flow_.destination);
        if (dst == nullptr)
        {
            flow_ = TemplateFlow{};
            break;
        }
        if (static_cast<int>(dst->slots.size()) >= flow_.destinationBefore + flow_.importedCount)
        {
            // Primero se anotan los ids: quitar uno rehace el estado y con él el vector que se recorre.
            std::vector<PluginId> hollow;
            for (const auto& slot : dst->slots)
                if (slot.missing && std::find(flow_.before.begin(), flow_.before.end(), slot.id) == flow_.before.end())
                    hollow.push_back(slot.id);
            flow_ = TemplateFlow{};
            for (const auto id : hollow)
                source_.removePlugin(id);
        }
        else if (now - flow_.startedMs > kStepTimeoutMs)
            flow_ = TemplateFlow{};
        break;
    }
    default:
        break;
    }
}

void RackView::finishCopy()
{
    const int copied = flow_.job ? flow_.job->copied() : 0;
    const auto destinationName = channelDisplayName(source_.state(), flow_.destination);
    if (flow_.mode == TransferMode::Append)
    {
        undo_ = {};
        undo_.kind = UndoKind::CopyChain;
        undo_.channel = flow_.destination;
        undo_.before = flow_.before;
        undo_.count = copied;
        undo_.label = destinationName;
    }
    showStatus(
        flow_.mode == TransferMode::Replace
            ? tr("app.templates.copy.doneReplace",
                 {{"count", copied}, {"destination", std::string_view(destinationName)}})
            : tr("app.templates.copy.done", {{"count", copied}, {"destination", std::string_view(destinationName)}}));
    flow_ = TemplateFlow{};
    if (plugins_)
        plugins_->refresh();
}

void RackView::abortFlow(const juce::String& message, bool error)
{
    flow_ = TemplateFlow{};
    if (choice_)
        choice_->setVisible(false);
    showStatus(message, error ? FloatNoticeKind::Error : FloatNoticeKind::Info);
}

// ---------------------------------------------------------------------------------------------------------------------
// Respuestas del motor
// ---------------------------------------------------------------------------------------------------------------------
void RackView::onChainTransfer()
{
    const auto& result = source_.chainTransfer();
    if (result.seq == 0 || result.seq == lastTransferSeq_)
        return;
    lastTransferSeq_ = result.seq;
    if (save_.active && result.kind == ChainTransferResult::Kind::Export && result.seq >= save_.expectSeq)
        handleSaveResult(result);
    else if (flow_.step == FlowStep::Importing && result.kind == ChainTransferResult::Kind::Import &&
             result.seq >= flow_.expectSeq)
        handleImportResult(result);
}

void RackView::handleSaveResult(const ChainTransferResult& result)
{
    auto info = save_.info;
    save_ = PendingSave{};
    if (!result.ok)
    {
        showStatus(tr("app.templates.save.failed", {{"error", std::string_view(result.error)}}),
                   FloatNoticeKind::Error);
        return;
    }
    if (templates_ == nullptr)
        return;
    const auto stored = templates_->add(info);
    if (stored != TemplateResult::Ok)
    {
        showStatus(text(describeTemplateResult(stored)), FloatNoticeKind::Error);
        return;
    }
    // Frase y aviso del motor: dos piezas autónomas unidas con « · ».
    std::string message = i18n::tr("app.templates.save.saved", {{"name", std::string_view(info.name)},
                                                                {"count", static_cast<int>(info.plugins.size())}});
    if (!result.warnings.empty())
    {
        // WS-334 (4c): el aviso en el idioma de la interfaz si el motor mandó su causa; si no, su texto.
        const auto warning = composeStatusListItem("chain.warning", result.warningCauses, result.warnings, 0);
        message += " · " + i18n::tr("app.templates.save.warning",
                                    {{"warning", std::string_view(warning)}}); // p. ej. sin estado
    }
    // Con un aviso del motor (p. ej. plugins sin estado) el texto se ve; sin él es una confirmación.
    showStatus(text(message), result.warnings.empty() ? FloatNoticeKind::Info : FloatNoticeKind::Warning);
    templatesChanged();
}

void RackView::handleImportResult(const ChainTransferResult& result)
{
    if (!result.ok)
    {
        // Una clave por forma: sin detalle, con el límite de la edición o con el texto del motor, y con o sin el
        // aviso de que los plugins anteriores ya se quitaron.
        const bool limit = result.errorCode == "limit.pluginInstances";
        const bool detail = !limit && !result.error.empty();
        const bool removed = flow_.removedExisting;
        std::string message;
        if (limit)
            message = removed ? i18n::tr("app.templates.apply.failedLimitRemoved")
                              : i18n::tr("app.templates.apply.failedLimit");
        else if (detail)
            message =
                removed
                    ? i18n::tr("app.templates.apply.failedErrorRemoved", {{"error", std::string_view(result.error)}})
                    : i18n::tr("app.templates.apply.failedError", {{"error", std::string_view(result.error)}});
        else
            message = removed ? i18n::tr("app.templates.apply.failedRemoved") : i18n::tr("app.templates.apply.failed");
        abortFlow(text(message));
        return;
    }
    const auto destinationName = channelDisplayName(source_.state(), flow_.destination);
    // Frase principal y piezas autónomas («ausentes: …», «estado no aplicado: …») unidas con « · ».
    std::string message = i18n::tr("app.templates.apply.done", {{"name", std::string_view(flow_.templateName)},
                                                                {"destination", std::string_view(destinationName)},
                                                                {"count", result.count}});
    const bool dropping = flow_.dropMissing && !result.missing.empty();
    if (!result.missing.empty())
    {
        const auto names = joinWith(result.missing, ", ");
        message +=
            " · " + (dropping ? i18n::tr("app.templates.apply.missingDropped", {{"names", std::string_view(names)}})
                              : i18n::tr("app.templates.apply.missingList", {{"names", std::string_view(names)}}));
    }
    if (!result.stateNotImported.empty())
        message += " · " + i18n::tr("app.templates.apply.stateNot",
                                    {{"names", std::string_view(joinWith(result.stateNotImported, ", "))}});
    // Ausentes o sin estado: algo no quedó como en la plantilla y conviene verlo; si no, es una confirmación.
    showStatus(text(message), result.missing.empty() && result.stateNotImported.empty() ? FloatNoticeKind::Info
                                                                                        : FloatNoticeKind::Warning);

    if (dropping)
    {
        flow_.step = FlowStep::Dropping;
        flow_.importedCount = result.count;
        flow_.startedMs = flowNowMs();
        pumpFlow();
        return;
    }
    if (flow_.mode == TransferMode::Append && result.count > 0)
    {
        undo_ = {};
        undo_.kind = UndoKind::CopyChain;
        undo_.channel = flow_.destination;
        undo_.before = flow_.before;
        undo_.count = result.count;
        undo_.label = destinationName;
    }
    flow_ = TemplateFlow{};
    if (plugins_)
        plugins_->refresh();
}

// ---------------------------------------------------------------------------------------------------------------------
// Guardar como plantilla
// ---------------------------------------------------------------------------------------------------------------------
bool RackView::beginSaveTemplate(ChannelId channel)
{
    if (templates_ == nullptr)
    {
        showStatus(tr("app.templates.notConnected"), FloatNoticeKind::Error);
        return false;
    }
    const auto& st = source_.state();
    const auto* view = viewOf(st, channel);
    if (view == nullptr || view->slots.empty())
    {
        showStatus(tr("app.templates.save.noPlugins"), FloatNoticeKind::Error);
        return false;
    }
    if (!entry_)
    {
        entry_ = std::make_unique<TextEntryPanel>();
        entry_->setStyle(theme_, density_);
        addChildComponent(*entry_);
    }
    TextEntryPanel::Config config;
    config.title = tr("app.templates.save.title");
    config.summary = tr("app.templates.save.summary",
                        {{"summary", std::string_view(transferSummary(static_cast<int>(view->slots.size()),
                                                                      chainLatencyMs(*view), st.sampleRate))}});
    config.nameLabel = tr("app.templates.save.nameLabel");
    config.initialName = text(templates_->suggestName(
        view->name.empty() ? i18n::tr("app.default.channel", {{"n", toString(channel).substr(2)}}) : view->name,
        currentDateText()));
    config.withDescription = true;
    config.confirmText = tr("app.templates.save.confirm");
    entry_->onSubmit = [this, channel](const juce::String& name, const juce::String& description)
    { return submitSaveTemplate(channel, name, description); };
    entry_->onCancel = {};
    entry_->setBounds(getLocalBounds());
    entry_->open(config);
    entry_->toFront(false);
    return true;
}

juce::String RackView::submitSaveTemplate(ChannelId channel, const juce::String& name, const juce::String& description)
{
    if (templates_ == nullptr)
        return tr("app.templates.notConnected");
    const auto check = templates_->checkName(name.toStdString());
    if (check != TemplateResult::Ok)
        return text(describeTemplateResult(check));
    if (save_.active)
        return tr("app.templates.save.busy");
    const auto& st = source_.state();
    const auto* view = viewOf(st, channel);
    if (view == nullptr || view->slots.empty())
        return tr("app.templates.save.channelEmpty");
    if (!templates_->ensureFolder())
        return tr("app.templates.save.folderFailed");

    TemplateInfo info;
    info.name = name.trim().toStdString();
    info.description = description.trim().toStdString();
    info.file = templates_->freeFileName(info.name);
    info.created = currentDateTimeText();
    info.latencyMs = chainLatencyMs(*view);
    info.sampleRate = st.sampleRate;
    for (const auto& slot : view->slots)
    {
        TemplatePlugin plugin;
        plugin.name = slot.label;
        const auto format = parsePluginFormat(slot.format);
        plugin.known = format.has_value() && !slot.uid.empty();
        if (plugin.known)
            plugin.key = PluginKey{*format, slot.uid};
        info.plugins.push_back(std::move(plugin));
    }
    save_.active = true;
    save_.channel = channel;
    save_.info = info;
    save_.expectSeq = source_.chainTransfer().seq + 1; // antes de enviar: una fuente síncrona responde dentro
    const auto r = source_.exportChain(channel, templates_->pathOf(info), true);
    if (r != CommandResult::Ok)
    {
        save_ = PendingSave{};
        const auto reason = describeResult(r);
        return text(reason.empty() ? i18n::tr("app.templates.save.failedPlain") : reason);
    }
    if (save_.active)
        showStatus(tr("app.templates.save.saving"));
    return {};
}

// ---------------------------------------------------------------------------------------------------------------------
// Cajón y Ajustes
// ---------------------------------------------------------------------------------------------------------------------
void RackView::wirePluginsForTemplates()
{
    if (!plugins_)
        return;
    plugins_->setTemplates(templates_.get());
    plugins_->onApplyTemplate = [this](const std::string& name, ChannelId channel)
    { beginApplyTemplate(name, channel); };
    plugins_->onCollectionsRequested = [this]
    {
        if (onPluginFoldersRequested)
            onPluginFoldersRequested(); // Ajustes › Plugins: carpetas, colecciones y plantillas
    };
}

void RackView::templatesChanged()
{
    if (plugins_)
    {
        plugins_->refreshTemplates();
        plugins_->refresh();
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Acciones de prueba y de captura
// WS-308 (declaradas): `tplname`, `tpldesc`, `tplsave`, `tplcancel`, `tplopen`, `tplapply` y `copychain`. Las usan los
// tests y los arneses de captura por `RackView::runAction`; sus respuestas («ok», «sin panel», «no se pudo abrir»,
// «rechazado: …») son códigos de diagnóstico en español, no texto de la interfaz: no se traducen y ninguna pantalla los
// muestra. El motivo de «rechazado» sí es un texto del panel (ya traducido).
// ---------------------------------------------------------------------------------------------------------------------
std::optional<std::string> RackView::runTemplateAction(const juce::StringArray& parts)
{
    const auto kind = parts[0];
    if (kind == "tplname" && parts.size() >= 2 && entry_ && entry_->isOpen())
    {
        entry_->setName(parts.joinIntoString(":", 1));
        return "ok";
    }
    if (kind == "tpldesc" && parts.size() >= 2 && entry_ && entry_->isOpen())
    {
        entry_->setDescription(parts.joinIntoString(":", 1));
        return "ok";
    }
    if (kind == "tplsave")
        return entry_ && entry_->isOpen() ? (entry_->submit() ? "ok" : "rechazado: " + entry_->error().toStdString())
                                          : "sin panel";
    if (kind == "tplcancel")
    {
        if (entry_ && entry_->isOpen())
            entry_->cancel();
        return "ok";
    }
    if (kind == "tplopen" && parts.size() >= 2)
    {
        const auto channel = parseChannelId(parts[1].toStdString());
        return channel && beginSaveTemplate(*channel) ? "ok" : "no se pudo abrir";
    }
    if (kind == "tplapply" && parts.size() >= 3)
    {
        const auto channel = parseChannelId(parts[1].toStdString());
        return channel && beginApplyTemplate(parts.joinIntoString(":", 2).toStdString(), *channel)
                   ? "ok"
                   : "no se pudo aplicar";
    }
    if (kind == "copychain" && parts.size() >= 3)
    {
        const auto from = parseChannelId(parts[1].toStdString());
        const auto to = parseChannelId(parts[2].toStdString());
        return from && to && beginCopyChain(*from, *to) ? "ok" : "no se pudo copiar";
    }
    return std::nullopt;
}
} // namespace backlinedsp::ui
