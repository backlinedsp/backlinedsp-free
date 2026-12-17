#include "backlinedsp/ui/MiniPanelView.h"
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/DesignText.h"

#include "backlinedsp/ui/rack/CardLogic.h"

#include <algorithm>
#include <cmath>

namespace backlinedsp::ui
{
ParamModel makeParamModel(const ParamView& param, bool available)
{
    ParamModel model;
    model.name = paramDisplayName(param.name);
    model.norm = std::clamp(param.value, 0.0f, 1.0f);
    model.defaultNorm = std::clamp(param.defaultValue, 0.0f, 1.0f);
    model.bipolar = paramIsBipolar(param);
    model.available = available;
    if (paramIsBoolean(param))
        model.kind = ParamKind::Toggle;
    else if (param.steps >= 3 && param.steps <= 4)
    {
        model.kind = ParamKind::Choice;
        model.choiceCount = param.steps;
    }
    if (!param.text.empty())
        model.valueText = param.text;
    else if (model.kind == ParamKind::Toggle)
        model.valueText = i18n::tr(model.norm >= 0.5f ? "app.plugin.param.yes" : "app.plugin.param.no");
    else
        model.valueText = formatPercentText(static_cast<double>(model.norm));
    return model;
}

MiniPanelView::MiniPanelView(IRackSource& source) : source_(source)
{
}

MiniPanelView::~MiniPanelView()
{
    stopTimer();
}

ParamAddress MiniPanelView::address(int index) const
{
    return {plugin_, shown_[static_cast<std::size_t>(index)]};
}

void MiniPanelView::bind(PluginId plugin, const std::vector<ParamId>& keyIds, int k)
{
    const bool samePlugin = plugin == plugin_;
    plugin_ = plugin;
    keys_ = keyIds;
    k_ = std::clamp(k, 0, MiniPanel::maxParams);
    const auto detail = source_.pluginDetail(plugin_);
    const auto params = miniPanelParams(detail, keys_, k_);
    std::vector<ParamId> ids;
    for (const auto& p : params)
        ids.push_back(p.id);
    if (samePlugin && ids == shown_ && paramCount() == static_cast<int>(ids.size()))
    {
        refresh();
        return;
    }
    stopTimer();
    pending_.clear();
    shown_ = ids;
    std::vector<ParamModel> models;
    for (const auto& p : params)
        models.push_back(makeParamModel(p, detail.known));
    setParams(std::move(models));
    for (int i = 0; i < paramCount(); ++i)
    {
        bar(i).onNormChanged = [this, i](float norm) { changed(i, norm); };
        bar(i).onGesture = [this, i](bool begin) { gesture(i, begin); };
    }
    // Las barras nuevas heredan el estilo del panel.
    for (int i = 0; i < paramCount(); ++i)
        bar(i).setStyle(themeMode(), density(), textScale());
}

void MiniPanelView::refresh()
{
    if (plugin_.value == 0)
        return;
    const auto detail = source_.pluginDetail(plugin_);
    for (int i = 0; i < paramCount(); ++i)
    {
        if (bar(i).dragging() || pending_.count(i) > 0)
            continue; // lo que arrastra la mano manda hasta soltar
        const auto it = std::find_if(detail.params.begin(), detail.params.end(),
                                     [&](const ParamView& p) { return p.id == shown_[static_cast<std::size_t>(i)]; });
        if (it == detail.params.end())
            continue;
        auto model = makeParamModel(*it, detail.known);
        if (model.norm != bar(i).param().norm || model.valueText != bar(i).param().valueText ||
            model.available != bar(i).param().available)
            bar(i).setParam(std::move(model));
    }
}

void MiniPanelView::changed(int index, float norm)
{
    if (index < 0 || index >= static_cast<int>(shown_.size()))
        return;
    pending_[index] = norm;
    if (onTouched)
        onTouched();
    if (bar(index).dragging())
    {
        if (!isTimerRunning())
            startTimer(kFlushMs);
        return;
    }
    flush(); // un toque, una tecla o un doble toque salen al momento
}

void MiniPanelView::gesture(int index, bool begin)
{
    if (index < 0 || index >= static_cast<int>(shown_.size()))
        return;
    if (begin)
        (void)source_.paramGesture(address(index), GesturePhase::Begin);
    else
    {
        flush(); // el último valor llega antes del fin del gesto
        (void)source_.paramGesture(address(index), GesturePhase::End);
    }
}

void MiniPanelView::flush()
{
    if (pending_.empty())
    {
        stopTimer();
        return;
    }
    auto pending = std::move(pending_);
    pending_.clear();
    for (const auto& [index, norm] : pending)
        if (index >= 0 && index < static_cast<int>(shown_.size()))
        {
            (void)source_.setParam(address(index), norm);
            ++sent_;
        }
    bool anyDragging = false;
    for (int i = 0; i < paramCount(); ++i)
        anyDragging = anyDragging || bar(i).dragging();
    if (!anyDragging)
        stopTimer();
}

void MiniPanelView::timerCallback()
{
    flush();
}
} // namespace backlinedsp::ui
