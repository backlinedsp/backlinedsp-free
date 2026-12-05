#include "backlinedsp/ui/ThumbnailCache.h"

#include <algorithm>

namespace backlinedsp::ui
{
juce::Image ThumbnailCache::decode(const ThumbnailPayload& payload)
{
    if (payload.none || payload.bytes.empty())
        return {};
    if (payload.mime == ThumbnailPayload::kMimeRgba)
    {
        const auto need = static_cast<std::size_t>(payload.width) * static_cast<std::size_t>(payload.height) * 4U;
        if (payload.width <= 0 || payload.height <= 0 || payload.bytes.size() < need)
            return {};
        juce::Image image(juce::Image::ARGB, payload.width, payload.height, false);
        juce::Image::BitmapData data(image, juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < payload.height; ++y)
            for (int x = 0; x < payload.width; ++x)
            {
                const auto* p = &payload.bytes[(static_cast<std::size_t>(y) * static_cast<std::size_t>(payload.width) +
                                                static_cast<std::size_t>(x)) *
                                               4U];
                data.setPixelColour(x, y, juce::Colour(p[0], p[1], p[2], p[3]));
            }
        return image;
    }
    return juce::ImageFileFormat::loadFrom(payload.bytes.data(), payload.bytes.size());
}

juce::Image ThumbnailCache::imageFor(PluginId plugin, const std::shared_ptr<const ThumbnailPayload>& payload)
{
    if (!payload)
        return cached(plugin);
    auto it = entries_.find(plugin.value);
    if (it != entries_.end() && it->second.revision == payload->revision && it->second.width == payload->width &&
        it->second.height == payload->height && it->second.none == payload->none)
    {
        it->second.used = ++tick_;
        return it->second.image;
    }
    Entry entry;
    entry.revision = payload->revision;
    entry.width = payload->width;
    entry.height = payload->height;
    entry.none = payload->none;
    entry.image = decode(*payload);
    ++decodes_;
    entry.used = ++tick_;
    entry.cost = entry.image.isValid() ? static_cast<std::size_t>(entry.image.getWidth()) *
                                             static_cast<std::size_t>(entry.image.getHeight()) * 4U
                                       : 0U;
    if (it != entries_.end())
    {
        bytes_ -= it->second.cost;
        it->second = std::move(entry);
        bytes_ += it->second.cost;
    }
    else
    {
        bytes_ += entry.cost;
        it = entries_.emplace(plugin.value, std::move(entry)).first;
    }
    auto image = it->second.image;
    trim(plugin.value);
    return image;
}

juce::Image ThumbnailCache::cached(PluginId plugin) const
{
    const auto it = entries_.find(plugin.value);
    return it == entries_.end() ? juce::Image() : it->second.image;
}

void ThumbnailCache::forget(PluginId plugin)
{
    const auto it = entries_.find(plugin.value);
    if (it == entries_.end())
        return;
    bytes_ -= it->second.cost;
    entries_.erase(it);
}

void ThumbnailCache::clear()
{
    entries_.clear();
    bytes_ = 0;
}

void ThumbnailCache::setMaxBytes(std::size_t maxBytes)
{
    maxBytes_ = maxBytes;
    trim(0);
}

void ThumbnailCache::trim(std::uint32_t keep)
{
    while (bytes_ > maxBytes_ && entries_.size() > 1)
    {
        auto victim = entries_.end();
        for (auto it = entries_.begin(); it != entries_.end(); ++it)
            if (it->first != keep && it->second.cost > 0 &&
                (victim == entries_.end() || it->second.used < victim->second.used))
                victim = it;
        if (victim == entries_.end())
            break;
        bytes_ -= victim->second.cost;
        entries_.erase(victim);
    }
}
} // namespace backlinedsp::ui
