#include "backlinedsp/ui/rack/ListenLogic.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace backlinedsp::ui::listen
{
namespace
{
constexpr const char* kDot = " \xC2\xB7 ";

bool contains(const std::vector<int>& list, int value)
{
    return std::find(list.begin(), list.end(), value) != list.end();
}

/// Acorta `text` a `maxChars` caracteres (no bytes) con «…»; la cadena es UTF-8.
std::string elide(const std::string& text, int maxChars)
{
    int chars = 0;
    std::size_t cut = text.size();
    bool over = false;
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        if ((static_cast<unsigned char>(text[i]) & 0xC0) == 0x80)
            continue; // byte de continuación
        if (chars == maxChars - 1)
            cut = i; // aquí cabe aún el «…» si el texto sigue
        if (chars == maxChars)
        {
            over = true;
            break;
        }
        ++chars;
    }
    if (!over)
        return text;
    return text.substr(0, cut) + "\xE2\x80\xA6";
}

std::string channelName(const RackState& state, ChannelId id)
{
    for (const auto& c : state.channels)
        if (c.id == id)
            return c.name.empty() ? std::string("canal") : c.name;
    return "canal";
}

std::string joinNames(const std::vector<std::string>& names)
{
    std::string out;
    for (std::size_t i = 0; i < names.size(); ++i)
        out += (i == 0 ? "" : (i + 1 == names.size() ? " y " : ", ")) + names[i];
    return out;
}
} // namespace

Availability availabilityOf(const ListenInfo& info, int deviceOutputs) noexcept
{
    if (!info.known)
        return Availability::Unknown;
    if (!info.designated)
        return Availability::NotDesignated;
    if (info.available)
        return Availability::Available;
    const auto& r = info.reason;
    if (r == "overlap")
        return Availability::Overlap;
    if (r == "invalid")
        return Availability::Invalid;
    if (r == "noDevice")
        return Availability::NoDevice;
    if (r == "missingChannels")
    {
        // Designar salidas que el dispositivo tiene pero aún no ha abierto reabre el dispositivo (P3): el motor dice
        // `missingChannels` unos segundos y no es un fallo.
        const bool allFit = !info.missing.empty() && std::all_of(info.missing.begin(), info.missing.end(), [&](int out)
                                                                 { return out >= 1 && out <= deviceOutputs; });
        return allFit ? Availability::Opening : Availability::MissingOutputs;
    }
    return Availability::NoDevice; // «none» o un motivo desconocido con la escucha designada: sin destino
}

std::string outputsLabel(const std::vector<int>& outputs)
{
    if (outputs.empty())
        return {};
    if (outputs.size() == 1)
        return "Sal " + std::to_string(outputs[0]);
    const int a = std::min(outputs[0], outputs[1]);
    const int b = std::max(outputs[0], outputs[1]);
    if (b == a + 1)
        return "Sal " + std::to_string(a) + "-" + std::to_string(b);
    return "Sal " + std::to_string(a) + " y " + std::to_string(b);
}

bool hasFreeOutputs(const ListenInfo& info) noexcept
{
    return !info.freeOutputs.empty();
}

std::vector<OutputOption> outputOptions(const ListenInfo& info)
{
    std::vector<OutputOption> options;
    {
        OutputOption none;
        none.text = "Sin escucha";
        none.current = !info.designated;
        options.push_back(std::move(none));
    }
    auto free = info.freeOutputs;
    std::sort(free.begin(), free.end());
    const auto sameSet = [](std::vector<int> a, std::vector<int> b)
    {
        std::sort(a.begin(), a.end());
        std::sort(b.begin(), b.end());
        return a == b;
    };
    for (const int out : free)
        if (out % 2 == 1 && contains(free, out + 1))
        {
            OutputOption pair;
            pair.outputs = {out, out + 1};
            pair.text = outputsLabel(pair.outputs);
            pair.current = info.designated && sameSet(info.outputs, pair.outputs);
            options.push_back(std::move(pair));
        }
    for (const int out : free)
    {
        OutputOption one;
        one.outputs = {out};
        one.text = outputsLabel(one.outputs) + " (mono)";
        one.current = info.designated && sameSet(info.outputs, one.outputs);
        options.push_back(std::move(one));
    }
    return options;
}

std::string selectedText(const ListenInfo& info)
{
    return info.designated ? outputsLabel(info.outputs) : std::string("Sin escucha");
}

std::string headingText()
{
    return "Escucha (auriculares)";
}
std::string outputCaption()
{
    return "Sale por";
}
std::string pointCaption()
{
    return "Punto";
}
std::string levelCaption()
{
    return "Nivel";
}
std::string noFreeOutputsText()
{
    return "Sin salidas libres: todas las usa alg\xC3\xBAn canal";
}
std::string outputLockedText()
{
    return "Modo SHOW: la salida de escucha no se puede cambiar. El nivel, el punto y los solos s\xC3\xAD.";
}
std::string pointText(bool afl)
{
    return afl ? "AFL" : "PFL";
}
std::string pointExplanation(bool afl)
{
    return afl ? "AFL: oyes el canal despu\xC3\xA9s de su fader y su mute."
               : "PFL: oyes el canal antes de su fader, aunque est\xC3\xA9 bajado.";
}
std::string levelText(float levelDb)
{
    char buf[32];
    const float shown = std::round(levelDb * 10.0f) / 10.0f;
    std::snprintf(buf, sizeof buf, "%.1f", static_cast<double>(std::fabs(shown)));
    std::string number = buf;
    std::replace(number.begin(), number.end(), '.', ',');
    const char* sign = shown < 0.0f ? "\xE2\x88\x92" : (shown > 0.0f ? "+" : "");
    return std::string(sign) + number + " dB";
}
std::string outputRowTag()
{
    return "Escucha";
}

StatusLine statusLine(const RackState& state)
{
    const auto& info = state.listen;
    const auto availability = availabilityOf(info, static_cast<int>(state.io.outputNames.size()));
    switch (availability)
    {
    case Availability::Unknown:
        return {};
    case Availability::NotDesignated:
        return {"Sin escucha: los solos suenan en la PA y la barra lo avisa en rojo.", false};
    case Availability::Available:
        return {"Los solos suenan por " + outputsLabel(info.outputs) + " (" + pointText(info.afl) + ", " +
                    levelText(info.levelDb) + ").",
                false};
    case Availability::Opening:
        return {"Abriendo " + outputsLabel(info.outputs) +
                    ": el audio se interrumpe unos segundos mientras el dispositivo las abre.",
                false};
    case Availability::MissingOutputs:
        return {"El dispositivo no tiene " + outputsLabel(info.missing.empty() ? info.outputs : info.missing) +
                    ". Los solos suenan en la PA.",
                true};
    case Availability::Overlap:
    {
        std::vector<std::string> names;
        for (const auto& id : info.overlapping)
            names.push_back(channelName(state, id));
        return {"Usa esas salidas: " + joinNames(names) + ". Los solos suenan en la PA hasta que las cambies.", true};
    }
    case Availability::NoDevice:
        return {"No hay dispositivo de audio abierto. Los solos suenan en la PA.", true};
    case Availability::Invalid:
        return {"La escucha guardada no es v\xC3\xA1lida. Los solos suenan en la PA.", true};
    }
    return {};
}

SoloChip soloChipOf(const RackState& state)
{
    SoloChip chip;
    const auto& info = state.listen;
    if (info.known)
        chip.channels = info.soloActive;
    else // un motor anterior no publica `solo.active`: los solos son los de siempre y suenan en la PA
        for (const auto& c : state.channels)
            if (c.solo)
                chip.channels.push_back(c.id);
    chip.count = static_cast<int>(chip.channels.size());
    if (chip.count == 0)
        return chip;
    chip.visible = true;
    chip.onListen = info.known && info.soloOnListen;
    const std::string prefix = chip.onListen ? "ESCUCHA" : "SOLO EN LA PA";
    if (chip.count == 1)
    {
        chip.channel = channelName(state, chip.channels[0]);
        chip.text = prefix + kDot + elide(chip.channel, kChipChannelChars);
    }
    else
        chip.text = prefix + kDot + (chip.count > 99 ? std::string("99+") : std::to_string(chip.count)) + " canales";
    const std::string who =
        chip.count == 1 ? "el solo de " + chip.channel : "los solos de " + std::to_string(chip.count) + " canales";
    chip.accessibleName = chip.onListen ? "Escucha: " + who + " suena por " + outputsLabel(info.outputs) +
                                              ". Tocar para quitar todos los solos"
                                        : "Atenci\xC3\xB3n, solo en la PA: " + who + " lo oye el p\xC3\xBA" +
                                              "blico. Tocar para " + "quitar todos los solos";
    return chip;
}

std::string soloClearedText()
{
    // WS-253 (b): sin causa conocida (un motor anterior manda `listenChanged` para TODAS; el actual, nada si no sabe
    // cuál) el texto no afirma ninguna.
    return "Se han quitado los solos: ha cambiado por dónde suenan (la salida de escucha o el dispositivo).";
}

std::string soloClearedText(const std::string& reason)
{
    // WS-257 (b): `listenOutputsChanged` y `deviceChanged` dicen su causa; vacío, `listenChanged` (legado) u otro
    // valor, el genérico.
    if (reason == "listenOutputsChanged")
        return "Se han quitado los solos: la salida de escucha cambió o se quitó.";
    if (reason == "deviceChanged")
        return "Se han quitado los solos: el dispositivo de audio cambió o dejó de estar disponible.";
    return soloClearedText();
}

bool isListenNoticeCode(const std::string& code) noexcept
{
    return code == kSoloClearedKey || code == "listen.unavailable";
}
} // namespace backlinedsp::ui::listen
