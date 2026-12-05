// Cadencia de las capturas de miniatura (WS-086 b): ver ThumbnailScheduler.h.

#include "plugins/ThumbnailScheduler.h"

#include <algorithm>

namespace backlinedsp::plugins_detail
{
namespace
{
using std::chrono::milliseconds;
} // namespace

const char* toString(CaptureReason reason) noexcept
{
    switch (reason)
    {
    case CaptureReason::AfterShow:
        return "afterShow";
    case CaptureReason::Periodic:
        return "periodic";
    case CaptureReason::BeforeHide:
        return "beforeHide";
    case CaptureReason::Refresh:
        return "refresh";
    }
    return "periodic";
}

ThumbnailScheduler::Editor* ThumbnailScheduler::find(PluginId plugin)
{
    const auto it = editors_.find(plugin.value);
    return it == editors_.end() ? nullptr : &it->second;
}

const ThumbnailScheduler::Editor* ThumbnailScheduler::find(PluginId plugin) const
{
    const auto it = editors_.find(plugin.value);
    return it == editors_.end() ? nullptr : &it->second;
}

void ThumbnailScheduler::shown(PluginId plugin, TimePoint now)
{
    auto& editor = editors_[plugin.value];
    if (editor.visible)
        return; // moverse o cambiar de tamaño también avisa con «visible»: no reinicia la cadencia
    editor.visible = true;
    editor.stage = 0;
    editor.shownAt = now;
    editor.next = now + milliseconds(kThumbnailFirstCaptureMs);
}

void ThumbnailScheduler::hidden(PluginId plugin)
{
    if (auto* editor = find(plugin))
        editor->visible = false;
}

void ThumbnailScheduler::forget(PluginId plugin)
{
    editors_.erase(plugin.value);
}

void ThumbnailScheduler::clientGesture(PluginId plugin, ParamId param, GesturePhase phase, TimePoint now)
{
    auto& editor = editors_[plugin.value];
    if (phase == GesturePhase::Begin)
        editor.clientGestures[param.value] = now;
    else
        editor.clientGestures.erase(param.value);
}

void ThumbnailScheduler::pluginGesture(PluginId plugin, TimePoint now)
{
    auto& editor = editors_[plugin.value];
    editor.pluginGestureUntil = std::max(editor.pluginGestureUntil, now + milliseconds(kThumbnailPluginGestureHoldMs));
}

bool ThumbnailScheduler::gesturing(PluginId plugin, TimePoint now) const
{
    const auto* editor = find(plugin);
    if (editor == nullptr)
        return false;
    if (now < editor->pluginGestureUntil)
        return true;
    return std::any_of(editor->clientGestures.begin(), editor->clientGestures.end(), [&](const auto& entry)
                       { return now - entry.second < milliseconds(kThumbnailClientGestureTimeoutMs); });
}

int ThumbnailScheduler::capturesInWindow(PluginId plugin, TimePoint now) const
{
    const auto* editor = find(plugin);
    if (editor == nullptr)
        return 0;
    return static_cast<int>(std::count_if(editor->recent.begin(), editor->recent.end(),
                                          [&](TimePoint t) { return now - t < milliseconds(kThumbnailRateWindowMs); }));
}

bool ThumbnailScheduler::allowed(PluginId plugin, TimePoint now) const
{
    return capturesInWindow(plugin, now) < kThumbnailMaxPerWindow;
}

std::vector<std::pair<PluginId, CaptureReason>> ThumbnailScheduler::due(TimePoint now) const
{
    std::vector<std::pair<PluginId, CaptureReason>> out;
    for (const auto& [id, editor] : editors_)
    {
        if (!editor.visible || now < editor.next)
            continue;
        const PluginId plugin{id};
        if (gesturing(plugin, now) || !allowed(plugin, now))
            continue; // queda pendiente: se hará al acabar el gesto o al liberarse el tope
        out.emplace_back(plugin, editor.stage >= 2 ? CaptureReason::Periodic : CaptureReason::AfterShow);
    }
    return out;
}

void ThumbnailScheduler::captured(PluginId plugin, CaptureReason reason, TimePoint now, double mainMs)
{
    auto& editor = editors_[plugin.value];
    editor.recent.push_back(now);
    while (!editor.recent.empty() && now - editor.recent.front() >= milliseconds(kThumbnailRateWindowMs))
        editor.recent.pop_front();
    if (mainMs > kThumbnailSlowCaptureMs)
        editor.slow = true;
    if (!editor.visible || (reason != CaptureReason::AfterShow && reason != CaptureReason::Periodic))
        return; // la de antes de ocultar y refresh no mueven la cadencia
    const auto period = milliseconds(editor.slow ? kThumbnailSlowPeriodMs : kThumbnailPeriodMs);
    if (editor.stage == 0)
    {
        editor.stage = 1;
        // Si la primera se retrasó (gesto, tope) más allá de los 3 s, la segunda no va pegada a ella.
        editor.next = std::max(editor.shownAt + milliseconds(kThumbnailSecondCaptureMs),
                               now + milliseconds(kThumbnailFirstCaptureMs));
    }
    else
    {
        editor.stage = 2;
        editor.next = now + period;
    }
}

void ThumbnailScheduler::deferred(PluginId plugin, TimePoint now)
{
    if (auto* editor = find(plugin))
        editor->next = now + milliseconds(kThumbnailFirstCaptureMs);
}

std::optional<ThumbnailScheduler::TimePoint> ThumbnailScheduler::nextDue(PluginId plugin) const
{
    const auto* editor = find(plugin);
    if (editor == nullptr || !editor->visible)
        return std::nullopt;
    return editor->next;
}
} // namespace backlinedsp::plugins_detail
