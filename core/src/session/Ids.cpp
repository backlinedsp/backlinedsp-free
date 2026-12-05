// Texto persistente de los ids (ADR-0004 §3): "ch3", "pl12", "sn1", "1001". WS-015.

#include "backlinedsp/Ids.h"

namespace backlinedsp
{
namespace
{
// Sólo dígitos decimales, sin signo ni espacios; cabe en 32 bits.
std::optional<std::uint32_t> parseNumber(std::string_view digits) noexcept
{
    if (digits.empty() || digits.size() > 10)
        return std::nullopt;
    std::uint64_t value = 0;
    for (char c : digits)
    {
        if (c < '0' || c > '9')
            return std::nullopt;
        value = value * 10 + static_cast<std::uint64_t>(c - '0');
    }
    if (value > 0xFFFFFFFFull)
        return std::nullopt;
    return static_cast<std::uint32_t>(value);
}

template <typename Id> std::optional<Id> parsePrefixed(std::string_view text, std::string_view prefix) noexcept
{
    if (text.size() <= prefix.size() || text.substr(0, prefix.size()) != prefix)
        return std::nullopt;
    const auto number = parseNumber(text.substr(prefix.size()));
    if (!number || *number == 0)
        return std::nullopt;
    return Id{*number};
}
} // namespace

std::string toString(ChannelId id)
{
    return "ch" + std::to_string(id.value);
}

std::string toString(PluginId id)
{
    return "pl" + std::to_string(id.value);
}

std::string toString(SnapshotId id)
{
    return "sn" + std::to_string(id.value);
}

std::string toString(ParamId id)
{
    return std::to_string(id.value);
}

std::optional<ChannelId> parseChannelId(std::string_view text) noexcept
{
    return parsePrefixed<ChannelId>(text, "ch");
}

std::optional<PluginId> parsePluginId(std::string_view text) noexcept
{
    return parsePrefixed<PluginId>(text, "pl");
}

std::optional<SnapshotId> parseSnapshotId(std::string_view text) noexcept
{
    return parsePrefixed<SnapshotId>(text, "sn");
}

std::optional<ParamId> parseParamId(std::string_view text) noexcept
{
    const auto number = parseNumber(text);
    if (!number)
        return std::nullopt;
    return ParamId{*number};
}
} // namespace backlinedsp
