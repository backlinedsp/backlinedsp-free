#include "graph/DelayLine.h"

#include <algorithm>
#include <cstring>

namespace backlinedsp::graph_detail
{
DelayLine::DelayLine(int lanes, int minCapacity)
    : lanes_(std::max(lanes, 1)),
      capacity_(static_cast<int>(nextPowerOfTwo(static_cast<std::uint32_t>(std::max(minCapacity, 1))))),
      mask_(static_cast<std::uint32_t>(capacity_) - 1u),
      data_(static_cast<std::size_t>(lanes_) * static_cast<std::size_t>(capacity_), 0.0f)
{
}

void DelayLine::process(const float* const* src, float* const* dst, int numSamples, int delay) noexcept
{
    // Primero se escribe el bloque y después se lee `delay` atrás: con delay < numSamples parte de la lectura sale del
    // propio bloque. capacity >= delay + numSamples garantiza que no se pisa lo que aún falta leer.
    write(src, numSamples);
    read(dst, numSamples, delay);
}

void DelayLine::write(const float* const* src, int numSamples) noexcept
{
    if (numSamples <= 0)
        return;
    const auto n = static_cast<std::uint32_t>(numSamples);
    const auto cap = static_cast<std::uint32_t>(capacity_);
    const std::uint32_t start = writePos_ & mask_;
    const std::uint32_t first = std::min(n, cap - start);
    for (int lane = 0; lane < lanes_; ++lane)
    {
        float* ring = data_.data() + static_cast<std::size_t>(lane) * cap;
        std::memcpy(ring + start, src[lane], first * sizeof(float));
        if (first < n)
            std::memcpy(ring, src[lane] + first, (n - first) * sizeof(float));
    }
    writePos_ += n;
}

void DelayLine::read(float* const* dst, int numSamples, int delay) const noexcept
{
    if (numSamples <= 0)
        return;
    const auto n = static_cast<std::uint32_t>(numSamples);
    const auto cap = static_cast<std::uint32_t>(capacity_);
    const std::uint32_t start = (writePos_ - n - static_cast<std::uint32_t>(delay)) & mask_;
    const std::uint32_t first = std::min(n, cap - start);
    for (int lane = 0; lane < lanes_; ++lane)
    {
        const float* ring = data_.data() + static_cast<std::size_t>(lane) * cap;
        std::memcpy(dst[lane], ring + start, first * sizeof(float));
        if (first < n)
            std::memcpy(dst[lane] + first, ring, (n - first) * sizeof(float));
    }
}

void DelayLine::clear() noexcept
{
    std::fill(data_.begin(), data_.end(), 0.0f);
    writePos_ = 0;
}

void DelayLine::copyHistoryFrom(const DelayLine& other, int rampSamples) noexcept
{
    // Posiciones absolutas [w - count, w) de `other`, en tramos contiguos en los dos anillos (los dos son potencias de
    // dos, así que cada tramo corta como mucho en el final de uno de ellos).
    const std::uint32_t w = other.writePos_;
    const auto count = static_cast<std::uint32_t>(std::min(capacity_, other.capacity_));
    const int lanes = std::min(lanes_, other.lanes_);
    const auto cap = static_cast<std::uint32_t>(capacity_);
    const auto otherCap = static_cast<std::uint32_t>(other.capacity_);
    for (int lane = 0; lane < lanes; ++lane)
    {
        float* ring = data_.data() + static_cast<std::size_t>(lane) * cap;
        const float* source = other.data_.data() + static_cast<std::size_t>(lane) * otherCap;
        std::uint32_t done = 0;
        while (done < count)
        {
            const std::uint32_t p = w - count + done;
            const std::uint32_t from = p & other.mask_;
            const std::uint32_t to = p & mask_;
            const std::uint32_t run = std::min({count - done, otherCap - from, cap - to});
            std::memcpy(ring + to, source + from, run * sizeof(float));
            done += run;
        }
        // Rampa en el borde: lo más viejo de lo copiado sube de 0 a (ramp - 1) / ramp.
        const auto ramp = static_cast<std::uint32_t>(std::clamp(rampSamples, 0, static_cast<int>(count)));
        for (std::uint32_t r = 0; r < ramp; ++r)
            ring[(w - count + r) & mask_] *= static_cast<float>(r) / static_cast<float>(ramp);
    }
    writePos_ = w;
}

DelayLine* DelayLinePool::acquireDelayLine(const DelayKey& key, int lanes, int minCapacity)
{
    auto it = lines_.find(key);
    if (it != lines_.end())
    {
        Entry& entry = it->second;
        if (entry.line->lanes() == lanes && entry.line->capacity() >= minCapacity)
        {
            entry.used = true;
            return entry.line.get();
        }
        // No cabe: el grafo vivo puede seguir usándola hasta que se retire. Se aparta y se crea otra (vacía).
        replaced_.push_back(std::move(entry.line));
        entry.line = std::make_unique<DelayLine>(lanes, minCapacity);
        entry.used = true;
        return entry.line.get();
    }
    auto [inserted, ok] = lines_.emplace(key, Entry{std::make_unique<DelayLine>(lanes, minCapacity), true});
    (void)ok;
    return inserted->second.line.get();
}

void DelayLinePool::markPublished(std::uint64_t generation)
{
    for (auto& line : replaced_)
        retiring_.push_back({generation, std::move(line)});
    replaced_.clear();
    for (auto it = lines_.begin(); it != lines_.end();)
    {
        if (it->second.used)
        {
            it->second.used = false;
            ++it;
        }
        else
        {
            retiring_.push_back({generation, std::move(it->second.line)});
            it = lines_.erase(it);
        }
    }
}

std::size_t DelayLinePool::collect(std::uint64_t liveGeneration)
{
    const auto before = retiring_.size();
    std::erase_if(retiring_, [liveGeneration](const Retired& r) { return r.generation <= liveGeneration; });
    return before - retiring_.size();
}

void DelayLinePool::clear()
{
    lines_.clear();
    replaced_.clear();
    retiring_.clear();
}

void DelayLinePool::silence() noexcept
{
    for (auto& [key, entry] : lines_)
        entry.line->clear();
    for (auto& line : replaced_)
        line->clear();
    for (auto& retired : retiring_)
        retired.line->clear();
}

void DelayLinePool::retireAll()
{
    for (auto& [key, entry] : lines_)
        replaced_.push_back(std::move(entry.line));
    lines_.clear();
}

std::size_t DelayLinePool::memoryBytes() const noexcept
{
    std::size_t bytes = 0;
    for (const auto& [key, entry] : lines_)
        bytes += entry.line->memoryBytes();
    for (const auto& line : replaced_)
        bytes += line->memoryBytes();
    for (const auto& retired : retiring_)
        bytes += retired.line->memoryBytes();
    return bytes;
}

DelayLine* DelayLinePool::find(const DelayKey& key) const noexcept
{
    auto it = lines_.find(key);
    return it == lines_.end() ? nullptr : it->second.line.get();
}

DelayLine* DelayLinePool::findConnection(NodeId from, NodeId to, InputPort port) const noexcept
{
    const auto it = lines_.lower_bound(DelayKey{from, to, port, 0});
    if (it == lines_.end() || it->first.from != from || it->first.to != to || it->first.port != port)
        return nullptr;
    return it->second.line.get();
}

bool DelayLinePool::owns(const DelayLine* line) const noexcept
{
    for (const auto& [key, entry] : lines_)
        if (entry.line.get() == line)
            return true;
    for (const auto& replaced : replaced_)
        if (replaced.get() == line)
            return true;
    for (const auto& retired : retiring_)
        if (retired.line.get() == line)
            return true;
    return false;
}
} // namespace backlinedsp::graph_detail
