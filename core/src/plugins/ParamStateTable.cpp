#include "plugins/ParamStateTable.h"

#include <bit>

namespace backlinedsp::plugins_detail
{
ParamStateTable::ParamStateTable(std::size_t count)
    : count_(count), words_((count + 63) / 64), slots_(std::make_unique<std::atomic<std::uint64_t>[]>(count)),
      pluginGesture_(std::make_unique<std::atomic<std::uint8_t>[]>(count)),
      clientGesture_(std::make_unique<bool[]>(count)), dirty_(std::make_unique<std::atomic<std::uint64_t>[]>(words_))
{
    for (std::size_t i = 0; i < count_; ++i)
    {
        slots_[i].store(pack(0.0f, ChangeSource::Plugin), std::memory_order_relaxed);
        pluginGesture_[i].store(0, std::memory_order_relaxed);
        clientGesture_[i] = false;
    }
    for (std::size_t w = 0; w < words_; ++w)
        dirty_[w].store(0, std::memory_order_relaxed);
}

std::uint64_t ParamStateTable::pack(float value, ChangeSource source) noexcept
{
    return std::uint64_t{std::bit_cast<std::uint32_t>(value)} |
           (std::uint64_t{static_cast<std::uint8_t>(source)} << 32);
}

float ParamStateTable::value(std::size_t index) const noexcept
{
    if (index >= count_)
        return 0.0f;
    return std::bit_cast<float>(static_cast<std::uint32_t>(slots_[index].load(std::memory_order_acquire)));
}

void ParamStateTable::markDirty(std::size_t index) noexcept
{
    dirty_[index / 64].fetch_or(std::uint64_t{1} << (index % 64), std::memory_order_release);
}

void ParamStateTable::publish(std::size_t index, float value, ChangeSource source) noexcept
{
    if (index >= count_)
        return;
    slots_[index].store(pack(value, source), std::memory_order_release);
    markDirty(index);
}

void ParamStateTable::storeQuietly(std::size_t index, float value) noexcept
{
    if (index >= count_)
        return;
    slots_[index].store(pack(value, ChangeSource::Plugin), std::memory_order_release);
}

void ParamStateTable::setPluginGesture(std::size_t index, bool active) noexcept
{
    if (index >= count_)
        return;
    pluginGesture_[index].store(active ? 1 : 0, std::memory_order_release);
    markDirty(index);
}

void ParamStateTable::setClientGesture(std::size_t index, bool active, ChangeSource source) noexcept
{
    if (index >= count_)
        return;
    clientGesture_[index] = active;
    // El origen del gesto sustituye al del último valor para que los demás clientes sepan quién lo tiene "tocado".
    // CAS: si el audio publica un valor a la vez, se conserva ese valor (sólo cambia el origen).
    const auto sourceBits = std::uint64_t{static_cast<std::uint8_t>(source)} << 32;
    auto current = slots_[index].load(std::memory_order_acquire);
    while (!slots_[index].compare_exchange_weak(current, (current & 0xFFFF'FFFFull) | sourceBits,
                                                std::memory_order_acq_rel, std::memory_order_acquire))
    {
    }
    markDirty(index);
}

bool ParamStateTable::gestureActive(std::size_t index) const noexcept
{
    if (index >= count_)
        return false;
    return clientGesture_[index] || pluginGesture_[index].load(std::memory_order_acquire) != 0;
}

std::size_t ParamStateTable::take(std::span<ParamUpdate> out) noexcept
{
    std::size_t written = 0;
    for (std::size_t w = 0; w < words_; ++w)
    {
        if (written == out.size())
            break;
        auto bits = dirty_[w].exchange(0, std::memory_order_acq_rel);
        while (bits != 0)
        {
            if (written == out.size())
            {
                dirty_[w].fetch_or(bits, std::memory_order_release); // sigue pendiente
                return written;
            }
            const auto bit = static_cast<std::size_t>(std::countr_zero(bits));
            bits &= bits - 1;
            const auto index = w * 64 + bit;
            const auto slot = slots_[index].load(std::memory_order_acquire);
            auto& update = out[written++];
            update.index = ParamIndex{static_cast<std::uint32_t>(index)};
            update.value = std::bit_cast<float>(static_cast<std::uint32_t>(slot));
            update.source = static_cast<ChangeSource>(static_cast<std::uint8_t>(slot >> 32));
            update.gestureActive = gestureActive(index);
        }
    }
    return written;
}

bool ParamStateTable::hasPending() const noexcept
{
    for (std::size_t w = 0; w < words_; ++w)
        if (dirty_[w].load(std::memory_order_acquire) != 0)
            return true;
    return false;
}
} // namespace backlinedsp::plugins_detail
