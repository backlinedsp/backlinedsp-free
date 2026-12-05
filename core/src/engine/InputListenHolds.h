#pragma once

// WS-219 (b2, ADR-0018) y WS-220 (a): retenciones de las escuchas momentáneas. Lógica pura de main, con el reloj
// inyectado (milisegundos de un reloj monótono cualquiera): quién mantiene la escucha de qué clave (un canal en
// «Escuchar entrada», un plugin en «Escuchar sin plugin») y hasta cuándo. Una clave escucha mientras algún cliente
// tenga una retención vigente; cada cliente sólo suelta la suya. Una retención dura `leaseMs` desde la última vez que
// se (re)tomó; `expire()` quita las vencidas y las devuelve. No toca el audio ni el protocolo: el motor lee `keys()`
// tras cada cambio y lo aplica. No es API pública.
//
// `ListenHolds<Id>` es genérica en el tipo de clave (cualquier id con `.value` numérico). `InputListenHolds` (canales)
// y `PluginListenHolds` (plugins) son sus dos usos. Los nombres `channel`/`channelStopped`/`channels()`/`dropChannel()`
// son los de WS-219 y se conservan para no tocar sus tests: con `ListenHolds<PluginId>` «channel» significa «clave».

#include "backlinedsp/session/SessionModel.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace backlinedsp
{
/// Una retención que ya no está: cliente, clave y si, al quitarla, la clave dejó de escuchar (nadie más la mantiene).
/// @thread main @owner valor @blocking rt
template <typename Id> struct ListenHoldLostOf
{
    Id channel; ///< la clave (canal o plugin)
    std::uint32_t client = 0;
    bool channelStopped = false;
};

using ListenHoldLost = ListenHoldLostOf<ChannelId>;

/// @thread main @owner motor (EngineImpl) @blocking rt
template <typename Id> class ListenHolds
{
public:
    using Lost = ListenHoldLostOf<Id>;

    /// Toma o renueva la retención de `client` sobre `key`: vence a `nowMs + leaseMs`.
    void hold(Id key, std::uint32_t client, std::uint64_t nowMs, std::uint64_t leaseMs)
    {
        for (auto& entry : holds_)
            if (entry.key == key && entry.client == client)
            {
                entry.deadlineMs = nowMs + leaseMs;
                return;
            }
        holds_.push_back({key, client, nowMs + leaseMs});
    }

    /// Suelta la retención de `client` sobre `key`. Si no la tenía, no hace nada.
    void release(Id key, std::uint32_t client)
    {
        std::erase_if(holds_, [&](const Hold& h) { return h.key == key && h.client == client; });
    }

    /// Suelta todas las retenciones de un cliente (cayó) o de una clave (canal o plugin borrado).
    void dropClient(std::uint32_t client)
    {
        std::erase_if(holds_, [&](const Hold& h) { return h.client == client; });
    }
    void dropChannel(Id key)
    {
        std::erase_if(holds_, [&](const Hold& h) { return h.key == key; });
    }
    void dropKey(Id key)
    {
        dropChannel(key);
    }

    /// Suelta todas (sesión nueva o cargada).
    void clear()
    {
        holds_.clear();
    }

    /// Quita las retenciones con `deadline <= nowMs` y las devuelve (en el orden en que se tomaron).
    std::vector<Lost> expire(std::uint64_t nowMs)
    {
        std::vector<Lost> lost;
        std::erase_if(holds_,
                      [&](const Hold& h)
                      {
                          if (h.deadlineMs > nowMs)
                              return false;
                          lost.push_back({h.key, h.client, false});
                          return true;
                      });
        // `channelStopped` se decide con lo que queda tras quitar todas las vencidas de esta vuelta.
        for (auto& entry : lost)
            entry.channelStopped = !listening(entry.channel);
        return lost;
    }

    /// ¿Alguna retención vigente sobre `key`?
    [[nodiscard]] bool listening(Id key) const
    {
        return std::any_of(holds_.begin(), holds_.end(), [&](const Hold& h) { return h.key == key; });
    }

    /// Claves con alguna retención, ordenadas y sin repetir.
    [[nodiscard]] std::vector<Id> keys() const
    {
        std::vector<Id> result;
        for (const auto& entry : holds_)
            result.push_back(entry.key);
        std::sort(result.begin(), result.end(), [](Id a, Id b) { return a.value < b.value; });
        result.erase(std::unique(result.begin(), result.end()), result.end());
        return result;
    }
    [[nodiscard]] std::vector<Id> channels() const
    {
        return keys();
    }

    [[nodiscard]] std::size_t size() const noexcept
    {
        return holds_.size();
    }

private:
    struct Hold
    {
        Id key;
        std::uint32_t client = 0;
        std::uint64_t deadlineMs = 0;
    };
    std::vector<Hold> holds_;
};

using InputListenHolds = ListenHolds<ChannelId>; ///< WS-219: «Escuchar entrada» por canal
using PluginListenHolds = ListenHolds<PluginId>; ///< WS-220: «Escuchar sin plugin» por plugin
} // namespace backlinedsp
