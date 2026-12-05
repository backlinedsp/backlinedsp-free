// WS-249 (a, CA-a5): comprobación de `dirty` con carátula abierta, con coste acotado (ver LiveDirtyWatch.h).

#include "engine/LiveDirtyWatch.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace backlinedsp::engine_detail
{
namespace
{
bool sameState(const PluginState& a, const PluginState& b)
{
    return a.codec == b.codec && a.data == b.data;
}
} // namespace

LiveDirtyWatch::LiveDirtyWatch(LiveDirtyTiming timing, std::function<Clock::time_point()> clock)
    : timing_(timing), clock_(std::move(clock))
{
}

LiveDirtyWatch::Clock::time_point LiveDirtyWatch::now() const
{
    return clock_ ? clock_() : Clock::now();
}

LiveDirtyWatch::Clock::duration LiveDirtyWatch::intervalFor(double ms) const
{
    const auto wanted = std::chrono::duration<double, std::milli>(std::max(0.0, ms) * timing_.dutyFactor);
    const auto clamped = std::clamp(wanted, std::chrono::duration<double, std::milli>(timing_.minInterval),
                                    std::chrono::duration<double, std::milli>(timing_.maxInterval));
    return std::chrono::duration_cast<Clock::duration>(clamped);
}

void LiveDirtyWatch::setOpenEditors(std::span<const PluginId> open)
{
    const auto isOpen = [&](std::uint32_t id)
    { return std::any_of(open.begin(), open.end(), [id](PluginId p) { return p.value == id; }); };
    std::erase_if(entries_, [&](const auto& item) { return !isOpen(item.first); });
    const auto t = now();
    for (const auto id : open)
        if (!entries_.contains(id.value))
        {
            Entry entry;
            entry.due = t + timing_.settleDelay;
            entry.interval = timing_.minInterval;
            entries_.emplace(id.value, std::move(entry));
        }
}

std::optional<LiveDirtyPass> LiveDirtyWatch::pump(const Probe& probe)
{
    const auto t = now();
    auto next = entries_.end();
    for (auto it = entries_.begin(); it != entries_.end(); ++it)
        if (it->second.due <= t && (next == entries_.end() || it->second.due < next->second.due))
            next = it;
    if (next == entries_.end())
        return std::nullopt;

    auto& entry = next->second;
    LiveDirtyPass pass;
    pass.plugin = PluginId{next->first};
    const auto start = now();
    std::optional<PluginState> state;
    if (probe)
        state = probe(pass.plugin);
    if (!state || state->data.empty())
        pass.failed = true; // no cuenta como cambio y no toca la muestra
    else
    {
        pass.bytes = state->data.size();
        pass.armed = entry.armed;
        if (entry.armed)
        {
            pass.changed = !sameState(*entry.sample, *state);
            // WS-254: la referencia pasa a ser lo que se acaba de ver (lo que quien llama ya notificó: `dirty` y el
            // autoguardado). Cada cambio se cuenta una vez y la comprobación puede seguir con la sesión modificada.
            if (pass.changed)
                entry.sample = std::move(state);
        }
        else if (entry.sample && sameState(*entry.sample, *state))
        {
            entry.armed = true; // dos muestras seguidas iguales: el estado se ha estabilizado
            pass.armedNow = true;
        }
        else
        {
            pass.changed = entry.sample.has_value(); // aún se estaba moviendo (p. ej. al abrir la carátula)
            entry.sample = std::move(state);
        }
    }
    const auto end = now();
    pass.ms = std::chrono::duration<double, std::milli>(end - start).count();
    entry.interval = intervalFor(pass.ms);
    entry.due = end + entry.interval;
    pass.nextInMs = std::chrono::duration_cast<std::chrono::milliseconds>(entry.interval).count();
    return pass;
}

void LiveDirtyWatch::rearm(const Saved& saved)
{
    const auto t = now();
    for (auto& [id, entry] : entries_)
    {
        if (!entry.armed)
            continue; // aún esperando a que se estabilice tras abrir la carátula: sigue esperando
        const PluginState* stored = saved ? saved(PluginId{id}) : nullptr;
        if (stored != nullptr && !stored->data.empty())
        {
            entry.sample = *stored;
            entry.due = std::max(entry.due, t + entry.interval);
        }
        else
        {
            entry.armed = false;
            entry.sample.reset();
            entry.due = t + timing_.settleDelay;
        }
    }
}

void LiveDirtyWatch::resettle()
{
    const auto t = now();
    for (auto& [id, entry] : entries_)
    {
        entry.armed = false;
        entry.sample.reset();
        entry.due = t + timing_.settleDelay;
    }
}

void LiveDirtyWatch::clear()
{
    entries_.clear();
}

std::size_t LiveDirtyWatch::watched() const noexcept
{
    return entries_.size();
}

bool LiveDirtyWatch::armed(PluginId plugin) const
{
    const auto it = entries_.find(plugin.value);
    return it != entries_.end() && it->second.armed;
}
} // namespace backlinedsp::engine_detail
