#include "backlinedsp/ui/rack/ThumbnailLogic.h"

#include <algorithm>

namespace backlinedsp::ui
{
int thumbnailRequestWidth(int thumbWidth) noexcept
{
    const int wanted = std::max(thumbWidth, 1) * 2;
    const int rounded = ((wanted + 63) / 64) * 64;
    return std::clamp(rounded, 64, 640);
}

std::optional<std::vector<std::uint8_t>> decodeBase64(std::string_view text)
{
    while (!text.empty() && text.back() == '=')
        text.remove_suffix(1);
    if (text.size() % 4 == 1)
        return std::nullopt;
    std::vector<std::uint8_t> out;
    out.reserve(text.size() / 4 * 3 + 3);
    std::uint32_t buffer = 0;
    int bits = 0;
    for (const char c : text)
    {
        std::uint32_t v;
        if (c >= 'A' && c <= 'Z')
            v = static_cast<std::uint32_t>(c - 'A');
        else if (c >= 'a' && c <= 'z')
            v = static_cast<std::uint32_t>(c - 'a' + 26);
        else if (c >= '0' && c <= '9')
            v = static_cast<std::uint32_t>(c - '0' + 52);
        else if (c == '+')
            v = 62;
        else if (c == '/')
            v = 63;
        else
            return std::nullopt;
        buffer = (buffer << 6) | v;
        bits += 6;
        if (bits >= 8)
        {
            bits -= 8;
            out.push_back(static_cast<std::uint8_t>((buffer >> bits) & 0xFF));
        }
    }
    return out;
}

bool ThumbnailRequests::shouldRequest(PluginId plugin, const SlotThumbnail& published, int maxWidth,
                                      bool enabled) const noexcept
{
    if (!enabled || !published.present())
        return false;
    const auto it = requested_.find(plugin.value);
    if (it == requested_.end())
        return true;
    return it->second.revision != published.revision || it->second.maxWidth < maxWidth;
}

void ThumbnailRequests::markRequested(PluginId plugin, std::uint64_t revision, int maxWidth)
{
    requested_[plugin.value] = {revision, maxWidth};
}

void ThumbnailRequests::forget(PluginId plugin)
{
    requested_.erase(plugin.value);
}
} // namespace backlinedsp::ui
