// Mapa de control: texto de MidiSource, ids de binding y estado por defecto (WS-018). Ver ControlMap.h.

#include "backlinedsp/control/ControlMap.h"

#include "backlinedsp/control/MidiMessage.h"

#include <charconv>

namespace backlinedsp
{
namespace
{
const char* kindText(MidiSourceKind kind)
{
    switch (kind)
    {
    case MidiSourceKind::ProgramChange:
        return "pc";
    case MidiSourceKind::Note:
        return "note";
    case MidiSourceKind::ControlChange:
        return "cc";
    }
    return "cc";
}

/// Entero decimal sin signo, sin espacios ni ceros raros: todo el texto debe ser el número.
std::optional<int> parseInt(std::string_view text, int minValue, int maxValue)
{
    if (text.empty())
        return std::nullopt;
    int value = 0;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc{} || end != text.data() + text.size() || value < minValue || value > maxValue)
        return std::nullopt;
    return value;
}
} // namespace

std::string toString(const MidiSource& source)
{
    std::string text = kindText(source.kind);
    text += ':';
    text += source.channel == 0 ? std::string("*") : std::to_string(source.channel);
    text += ':';
    text += std::to_string(source.number);
    if (source.bank)
        text += ":b" + std::to_string(*source.bank);
    return text;
}

std::optional<MidiSource> parseMidiSource(std::string_view text)
{
    std::string_view parts[4];
    int count = 0;
    while (true)
    {
        const auto colon = text.find(':');
        if (count == 4)
            return std::nullopt;
        parts[count++] = text.substr(0, colon);
        if (colon == std::string_view::npos)
            break;
        text.remove_prefix(colon + 1);
    }
    if (count < 3)
        return std::nullopt;

    MidiSource source;
    if (parts[0] == "pc")
        source.kind = MidiSourceKind::ProgramChange;
    else if (parts[0] == "note")
        source.kind = MidiSourceKind::Note;
    else if (parts[0] == "cc")
        source.kind = MidiSourceKind::ControlChange;
    else
        return std::nullopt;

    if (parts[1] == "*")
        source.channel = 0;
    else if (const auto channel = parseInt(parts[1], 1, 16))
        source.channel = *channel;
    else
        return std::nullopt;

    const auto number = parseInt(parts[2], 0, 127);
    if (!number)
        return std::nullopt;
    source.number = *number;

    if (count == 4)
    {
        if (source.kind != MidiSourceKind::ProgramChange || parts[3].size() < 2 || parts[3][0] != 'b')
            return std::nullopt;
        const auto bank = parseInt(parts[3].substr(1), 0, 16383);
        if (!bank)
            return std::nullopt;
        source.bank = *bank;
    }
    return source;
}

std::string describe(const MidiSource& source)
{
    std::string text;
    switch (source.kind)
    {
    case MidiSourceKind::ProgramChange:
        text = "PC ";
        break;
    case MidiSourceKind::Note:
        text = "Nota ";
        break;
    case MidiSourceKind::ControlChange:
        text = "CC ";
        break;
    }
    text += std::to_string(source.number);
    text += source.channel == 0 ? " omni" : " canal " + std::to_string(source.channel);
    if (source.bank)
        text += " banco " + std::to_string(*source.bank);
    return text;
}

std::string bindingIdToString(std::uint32_t id)
{
    return "bd" + std::to_string(id);
}

std::optional<std::uint32_t> parseBindingId(std::string_view text) noexcept
{
    if (text.size() < 3 || text[0] != 'b' || text[1] != 'd')
        return std::nullopt;
    std::uint32_t value = 0;
    const auto digits = text.substr(2);
    const auto [end, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), value);
    if (ec != std::errc{} || end != digits.data() + digits.size() || value == 0)
        return std::nullopt;
    return value;
}

bool isDefault(const ControlMap& map)
{
    return map == ControlMap{};
}

std::optional<MidiMessage> parseMidiBytes(const std::uint8_t* data, std::size_t size) noexcept
{
    if (data == nullptr || size < 2)
        return std::nullopt;
    const std::uint8_t status = data[0];
    if (status < 0x80 || status >= 0xF0)
        return std::nullopt; // datos sueltos o mensajes de sistema
    MidiMessage message;
    message.channel = static_cast<std::uint8_t>((status & 0x0F) + 1);
    message.number = data[1] & 0x7F;
    switch (status & 0xF0)
    {
    case 0xC0:
        message.kind = MidiKind::ProgramChange;
        message.value = 0;
        return message;
    case 0x90:
        if (size < 3)
            return std::nullopt;
        message.value = data[2] & 0x7F;
        message.kind = message.value == 0 ? MidiKind::NoteOff : MidiKind::Note; // velocidad 0 = Note Off (WS-050)
        return message;
    case 0x80: // WS-050: Note Off, para el binding momentáneo del pánico
        if (size < 3)
            return std::nullopt;
        message.kind = MidiKind::NoteOff;
        message.value = data[2] & 0x7F;
        return message;
    case 0xB0:
        if (size < 3)
            return std::nullopt;
        message.kind = MidiKind::ControlChange;
        message.value = data[2] & 0x7F;
        return message;
    default:
        return std::nullopt;
    }
}
} // namespace backlinedsp
