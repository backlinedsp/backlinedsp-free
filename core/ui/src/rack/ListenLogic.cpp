#include "backlinedsp/ui/rack/ListenLogic.h"

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/DesignText.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace backlinedsp::ui::listen
{
namespace
{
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
            return c.name.empty() ? i18n::tr("app.plugin.listen.channelFallback") : c.name;
    return i18n::tr("app.plugin.listen.channelFallback");
}

std::string joinNames(const std::vector<std::string>& names)
{
    // Cada unión es una plantilla completa («{head}, {next}» y «{head} y {last}»): el traductor ordena y puntúa.
    std::string out;
    for (std::size_t i = 0; i < names.size(); ++i)
    {
        if (i == 0)
            out = names[i];
        else if (i + 1 == names.size())
            out = i18n::tr("app.plugin.listen.names.last", {{"head", out}, {"last", names[i]}});
        else
            out = i18n::tr("app.plugin.listen.names.next", {{"head", out}, {"next", names[i]}});
    }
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
        return i18n::tr("app.plugin.listen.out.one", {{"n", outputs[0]}});
    const int a = std::min(outputs[0], outputs[1]);
    const int b = std::max(outputs[0], outputs[1]);
    if (b == a + 1)
        return i18n::tr("app.plugin.listen.out.range", {{"a", a}, {"b", b}});
    return i18n::tr("app.plugin.listen.out.pair", {{"a", a}, {"b", b}});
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
        none.text = i18n::tr("app.plugin.listen.none");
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
        one.text = i18n::tr("app.plugin.listen.out.mono", {{"label", outputsLabel(one.outputs)}});
        one.current = info.designated && sameSet(info.outputs, one.outputs);
        options.push_back(std::move(one));
    }
    return options;
}

std::string selectedText(const ListenInfo& info)
{
    return info.designated ? outputsLabel(info.outputs) : i18n::tr("app.plugin.listen.none");
}

std::string headingText()
{
    return i18n::tr("app.plugin.listen.heading");
}
std::string outputCaption()
{
    return i18n::tr("app.plugin.listen.outputCaption");
}
std::string pointCaption()
{
    return i18n::tr("app.plugin.listen.pointCaption");
}
std::string levelCaption()
{
    return i18n::tr("app.plugin.listen.levelCaption");
}
std::string noFreeOutputsText()
{
    return i18n::tr("app.plugin.listen.noFreeOutputs");
}
std::string outputLockedText()
{
    return i18n::tr("app.plugin.listen.outputLocked");
}
std::string pointText(bool afl)
{
    return i18n::tr(afl ? "app.plugin.listen.point.afl" : "app.plugin.listen.point.pfl");
}
std::string pointExplanation(bool afl)
{
    return i18n::tr(afl ? "app.plugin.listen.explain.afl" : "app.plugin.listen.explain.pfl");
}
std::string levelText(float levelDb)
{
    // WS-327: mismo formato de números que el resto de la interfaz (separador decimal del idioma, U+2212). «+» sólo en
    // lo positivo ya redondeado a una décima; el cero no lleva signo. Hilo de la interfaz (ADR-0019 §2).
    const float shown = std::round(levelDb * 10.0f) / 10.0f;
    return formatNumberText(static_cast<double>(shown), 1, shown > 0.0f) + " dB";
}
std::string outputRowTag()
{
    return i18n::tr("app.plugin.listen.rowTag");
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
        return {i18n::tr("app.plugin.listen.status.notDesignated"), false};
    case Availability::Available:
        return {i18n::tr("app.plugin.listen.status.available", {{"outputs", outputsLabel(info.outputs)},
                                                                {"point", pointText(info.afl)},
                                                                {"level", levelText(info.levelDb)}}),
                false};
    case Availability::Opening:
        return {i18n::tr("app.plugin.listen.status.opening", {{"outputs", outputsLabel(info.outputs)}}), false};
    case Availability::MissingOutputs:
        return {i18n::tr("app.plugin.listen.status.missing",
                         {{"outputs", outputsLabel(info.missing.empty() ? info.outputs : info.missing)}}),
                true};
    case Availability::Overlap:
    {
        std::vector<std::string> names;
        for (const auto& id : info.overlapping)
            names.push_back(channelName(state, id));
        return {i18n::tr("app.plugin.listen.status.overlap", {{"names", joinNames(names)}}), true};
    }
    case Availability::NoDevice:
        return {i18n::tr("app.plugin.listen.status.noDevice"), true};
    case Availability::Invalid:
        return {i18n::tr("app.plugin.listen.status.invalid"), true};
    }
    return {};
}

std::string chipText(bool onListen, int count, const std::string& channel)
{
    if (count == 1)
        return i18n::tr(onListen ? "app.plugin.listen.chip.listen.one" : "app.plugin.listen.chip.pa.one",
                        {{"channel", elide(channel, kChipChannelChars)}});
    const std::string shown = count > 99 ? std::string("99+") : std::to_string(count);
    return i18n::tr(onListen ? "app.plugin.listen.chip.listen.many" : "app.plugin.listen.chip.pa.many",
                    {{"count", count}, {"shown", shown}});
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
    if (chip.count == 1)
        chip.channel = channelName(state, chip.channels[0]);
    chip.text = chipText(chip.onListen, chip.count, chip.channel);
    // Una frase completa por forma (un canal / varios, escucha / PA): el traductor ordena las palabras.
    const std::string outputs = outputsLabel(info.outputs);
    if (chip.count == 1)
        chip.accessibleName =
            i18n::tr(chip.onListen ? "app.plugin.listen.a11y.listen.one" : "app.plugin.listen.a11y.pa.one",
                     {{"channel", chip.channel}, {"outputs", outputs}});
    else
        chip.accessibleName =
            i18n::tr(chip.onListen ? "app.plugin.listen.a11y.listen.many" : "app.plugin.listen.a11y.pa.many",
                     {{"count", chip.count}, {"outputs", outputs}});
    return chip;
}

std::string soloClearedText()
{
    // WS-253 (b): sin causa conocida (un motor anterior manda `listenChanged` para TODAS; el actual, nada si no sabe
    // cuál) el texto no afirma ninguna.
    return i18n::tr("app.plugin.listen.cleared.generic");
}

std::string soloClearedText(const std::string& reason)
{
    // WS-257 (b): `listenOutputsChanged` y `deviceChanged` dicen su causa; vacío, `listenChanged` (legado) u otro
    // valor, el genérico.
    if (reason == "listenOutputsChanged")
        return i18n::tr("app.plugin.listen.cleared.output");
    if (reason == "deviceChanged")
        return i18n::tr("app.plugin.listen.cleared.device");
    return soloClearedText();
}

std::string actionOpenDeviceText()
{
    return i18n::tr("app.plugin.listen.openDevice");
}

bool isListenNoticeCode(const std::string& code) noexcept
{
    return code == kSoloClearedKey || code == "listen.unavailable";
}
} // namespace backlinedsp::ui::listen
