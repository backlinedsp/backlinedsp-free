#include "plugins/PluginUid.h"

#include <cstring>

namespace backlinedsp::plugins_detail
{
namespace
{
int hexValue(char c) noexcept
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

constexpr std::uint8_t byteOf(std::uint32_t value, int shift) noexcept
{
    return static_cast<std::uint8_t>((value >> shift) & 0xFFu);
}

// getHashForRange de JUCE (juce_VST3PluginFormatImpl.h): value = value * 31 + (uint32) item.
template <typename Range> std::int32_t juceHash(const Range& range) noexcept
{
    std::uint32_t value = 0;
    for (const auto& item : range)
        value = value * 31u + static_cast<std::uint32_t>(item);
    return static_cast<std::int32_t>(value);
}

bool isFourCharCode(std::string_view code) noexcept
{
    return code.size() == 4;
}
} // namespace

std::optional<Vst3ClassId> parseVst3ClassId(std::string_view text) noexcept
{
    if (text.size() != 32)
        return std::nullopt;

    Vst3ClassId id{};
    for (std::size_t i = 0; i < 32; ++i)
    {
        const int digit = hexValue(text[i]);
        if (digit < 0)
            return std::nullopt;
        id[i / 8] = (id[i / 8] << 4) | static_cast<std::uint32_t>(digit);
    }
    return id;
}

std::string formatVst3ClassId(const Vst3ClassId& id)
{
    static constexpr char kDigits[] = "0123456789ABCDEF";
    std::string text(32, '0');
    for (std::size_t word = 0; word < 4; ++word)
        for (std::size_t nibble = 0; nibble < 8; ++nibble)
            text[word * 8 + nibble] = kDigits[(id[word] >> (28 - 4 * nibble)) & 0xFu];
    return text;
}

std::array<std::uint8_t, 16> vst3TuidBytes(const Vst3ClassId& id) noexcept
{
    std::array<std::uint8_t, 16> data{};
#if defined(_WIN32)
    // COM_COMPATIBLE (funknown.cpp, FUID::from4Int): Data1 y Data2/Data3 en little endian, el resto en orden.
    data[0] = byteOf(id[0], 0);
    data[1] = byteOf(id[0], 8);
    data[2] = byteOf(id[0], 16);
    data[3] = byteOf(id[0], 24);
    data[4] = byteOf(id[1], 16);
    data[5] = byteOf(id[1], 24);
    data[6] = byteOf(id[1], 0);
    data[7] = byteOf(id[1], 8);
#else
    for (int i = 0; i < 4; ++i)
        data[static_cast<std::size_t>(i)] = byteOf(id[0], 24 - 8 * i);
    for (int i = 0; i < 4; ++i)
        data[static_cast<std::size_t>(4 + i)] = byteOf(id[1], 24 - 8 * i);
#endif
    for (int i = 0; i < 4; ++i)
    {
        data[static_cast<std::size_t>(8 + i)] = byteOf(id[2], 24 - 8 * i);
        data[static_cast<std::size_t>(12 + i)] = byteOf(id[3], 24 - 8 * i);
    }
    return data;
}

std::int32_t juceVst3UniqueId(const Vst3ClassId& id) noexcept
{
    return juceHash(id);
}

std::int32_t juceVst3DeprecatedUid(const Vst3ClassId& id) noexcept
{
    // JUCE recorre el TUID como `char` (con signo en MSVC y en x86 con GCC/Clang): se reproduce esa extensión de signo.
    const auto bytes = vst3TuidBytes(id);
    std::array<char, 16> chars{};
    std::memcpy(chars.data(), bytes.data(), bytes.size());
    return juceHash(chars);
}

std::optional<Vst3ClassId> vst3ClassIdFromPreset(std::span<const std::byte> preset) noexcept
{
    // vstpresetfile.cpp: ChunkID "VST3" (4) + int32 versión (4) + class ID ASCII (32) + TSize de la lista (8) = 48.
    constexpr std::size_t kHeaderSize = 4 + 4 + 32 + 8;
    if (preset.size() < kHeaderSize)
        return std::nullopt;
    if (std::memcmp(preset.data(), "VST3", 4) != 0)
        return std::nullopt;
    const auto* classId = reinterpret_cast<const char*>(preset.data() + 8);
    return parseVst3ClassId(std::string_view(classId, 32));
}

std::optional<std::string> auUidFromJuceIdentifier(std::string_view fileOrIdentifier)
{
    constexpr std::string_view kPrefix = "AudioUnit:";
    if (fileOrIdentifier.substr(0, kPrefix.size()) != kPrefix)
        return std::nullopt;

    // Mismo criterio que getComponentDescFromIdentifier de JUCE: lo que sigue al último ':' o '/'.
    const auto cut = fileOrIdentifier.find_last_of(":/");
    const auto codes = fileOrIdentifier.substr(cut + 1);
    const auto comma1 = codes.find(',');
    const auto comma2 = comma1 == std::string_view::npos ? comma1 : codes.find(',', comma1 + 1);
    if (comma2 == std::string_view::npos || codes.find(',', comma2 + 1) != std::string_view::npos)
        return std::nullopt;

    const auto type = codes.substr(0, comma1);
    const auto subtype = codes.substr(comma1 + 1, comma2 - comma1 - 1);
    const auto manufacturer = codes.substr(comma2 + 1);
    if (!isFourCharCode(type) || !isFourCharCode(subtype) || !isFourCharCode(manufacturer))
        return std::nullopt;

    std::string uid;
    uid.reserve(14);
    uid.append(type).append(":").append(subtype).append(":").append(manufacturer);
    return uid;
}

std::optional<std::string> juceIdentifierFromAuUid(std::string_view uid)
{
    if (uid.size() != 14 || uid[4] != ':' || uid[9] != ':')
        return std::nullopt;
    std::string identifier = "AudioUnit:";
    identifier.append(uid.substr(0, 4)).append(",").append(uid.substr(5, 4)).append(",").append(uid.substr(10, 4));
    return identifier;
}
} // namespace backlinedsp::plugins_detail
