#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/DesignText.h"
#include "backlinedsp/ui/rack/PluginScreenState.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace backlinedsp::ui
{
namespace
{
std::string trim(std::string_view text)
{
    std::size_t a = 0;
    std::size_t b = text.size();
    while (a < b && (text[a] == ' ' || text[a] == '\t'))
        ++a;
    while (b > a && (text[b - 1] == ' ' || text[b - 1] == '\t'))
        --b;
    return std::string(text.substr(a, b - a));
}

struct Located
{
    std::size_t channel = 0;
    std::size_t slot = 0;
};

PluginNeighbour neighbourAt(const RackState& rack, Located at, ChannelId from)
{
    const auto& ch = rack.channels[at.channel];
    PluginNeighbour n;
    n.plugin = ch.slots[at.slot].id;
    n.channel = ch.id;
    n.channelNumber = static_cast<int>(at.channel) + 1;
    n.slotIndex = static_cast<int>(at.slot);
    n.otherChannel = ch.id != from;
    return n;
}
} // namespace

/// WS-347: los rechazos del motor cuyo texto ya es una frase completa («No se pudo crear el editor de pl3», «El plugin
/// pl3 no tiene editor», «El motor se está cerrando…»): no llevan el prefijo «El motor no pudo abrir el editor:».
namespace
{
bool isCompleteSentenceCode(std::string_view code)
{
    return code == "plugin.noEditor.createFailed" || code == "plugin.noEditor.noEditor" ||
           code == "engine.busy.stopping";
}
} // namespace

std::string editorUnavailableText(bool hasEditor, const std::string& engineMessage, std::string_view engineCode)
{
    if (!hasEditor)
        return i18n::tr("app.plugin.editor.none");
    if (engineMessage.empty())
        return {};
    // Si el motivo ya es una frase completa («No se pudo…», «El plugin no respondió…») se muestra sin prefijo, para no
    // repetir la idea (WS-098).
    std::string reason = engineMessage;
    while (!reason.empty() && (reason.back() == '.' || reason.back() == ' '))
        reason.pop_back();
    // WS-347: con el código del motor se decide por él (vale en cualquier idioma del texto); sin código (un motor
    // anterior, los dobles de prueba) queda la heurística de siempre por los prefijos en español.
    const auto startsWith = [&](std::string_view p) { return reason.compare(0, p.size(), p) == 0; };
    // Un código que no figura en la lista no cambia nada respecto a antes: cae a la heurística de prefijos.
    const bool full = isCompleteSentenceCode(engineCode) ||
                      (startsWith("No se pudo") || startsWith("El plugin") || startsWith("El motor"));
    if (full)
        return i18n::tr("app.plugin.editor.reasonFull", {{"reason", reason}});
    return i18n::tr("app.plugin.editor.failed", {{"reason", reason}});
}

SplitName splitParamName(std::string_view name)
{
    SplitName out;
    const auto bar = name.find('|');
    if (bar == std::string_view::npos)
    {
        out.name = trim(name);
        return out;
    }
    out.group = trim(name.substr(0, bar));
    out.name = trim(name.substr(bar + 1));
    if (out.name.empty()) // "Grupo|": el grupo es el propio nombre
    {
        out.name = out.group;
        out.group.clear();
    }
    return out;
}

float snapParamValue(const ParamView& param, float value) noexcept
{
    value = std::clamp(std::isfinite(value) ? value : 0.0f, 0.0f, 1.0f);
    if (const int intervals = paramIntervals(param); intervals > 0)
        value = std::round(value * static_cast<float>(intervals)) / static_cast<float>(intervals);
    return value;
}

std::string paramValueText(const ParamView& param)
{
    if (!param.text.empty())
        return param.text;
    return formatPercentText(static_cast<double>(param.value)); // WS-140
}

std::optional<float> parseParamInput(const ParamView& param, std::string_view text)
{
    std::string t;
    for (const char c : text)
    {
        if (c == ',')
            t += '.';
        else if (c != ' ' && c != '\t')
            t += c;
    }
    if (!t.empty() && t.back() == '%')
        t.pop_back();
    if (t.empty())
        return std::nullopt;
    char* end = nullptr;
    const double percent = std::strtod(t.c_str(), &end);
    if (end == t.c_str() || *end != '\0' || !std::isfinite(percent))
        return std::nullopt;
    return snapParamValue(param, static_cast<float>(percent / 100.0));
}

std::string paramInputText(const ParamView& param)
{
    std::string s = formatNumberTrimText(static_cast<double>(param.value) * 100.0, 1); // WS-140
    return s;
}

float stepParamValue(const ParamView& param, int direction, bool coarse) noexcept
{
    const int sign = direction < 0 ? -1 : 1;
    if (const int intervals = paramIntervals(param); intervals > 0)
        return snapParamValue(param, param.value + static_cast<float>(sign) / static_cast<float>(intervals));
    return snapParamValue(param, param.value + static_cast<float>(sign) * (coarse ? 0.1f : 0.01f));
}

PluginScreenState buildEmptyChannelState(const RackState& rack, ChannelId channel)
{
    PluginScreenState out;
    out.showMode = rack.showMode;
    for (std::size_t c = 0; c < rack.channels.size(); ++c)
    {
        const auto& ch = rack.channels[c];
        if (!(ch.id == channel))
            continue;
        if (!ch.slots.empty())
            return out;
        out.valid = true;
        out.emptyChannel = true;
        out.channel = ch.id;
        out.channelNumber = static_cast<int>(c) + 1;
        out.channelName = ch.name;
        out.active = ch.active;
        return out;
    }
    return out;
}

PluginScreenState buildPluginScreenState(const RackState& rack, PluginId plugin, const PluginDetail& detail)
{
    PluginScreenState out;
    out.plugin = plugin;
    out.showMode = rack.showMode;

    // Posición global: canales en orden, slots en orden de proceso.
    std::vector<Located> order;
    std::optional<std::size_t> self;
    for (std::size_t c = 0; c < rack.channels.size(); ++c)
        for (std::size_t s = 0; s < rack.channels[c].slots.size(); ++s)
        {
            if (rack.channels[c].slots[s].id == plugin)
                self = order.size();
            order.push_back({c, s});
        }
    if (!self)
        return out;

    const auto here = order[*self];
    const auto& ch = rack.channels[here.channel];
    const auto& slot = ch.slots[here.slot];
    out.valid = true;
    out.channel = ch.id;
    out.channelNumber = static_cast<int>(here.channel) + 1;
    out.slotIndex = static_cast<int>(here.slot);
    out.slotCount = static_cast<int>(ch.slots.size());
    out.channelName = ch.name;
    out.label = slot.label;
    out.format = slot.format;
    out.uid = slot.uid;
    out.vendor = slot.vendor;       // WS-079
    out.thumbnail = slot.thumbnail; // WS-079
    out.bypass = slot.bypass;
    out.listenBypassKnown = slot.listenBypassKnown; // WS-220 (b)
    out.listenBypass = slot.listenBypassKnown && slot.listenBypass;
    out.missing = slot.missing;
    out.active = slot.active && ch.active;
    out.latencyMs = slot.latencyMs;
    out.hasEditor = detail.hasEditor && !slot.missing;
    out.editor = out.hasEditor ? detail.editor : EditorStatus::Closed;
    out.editorWindow = detail.placement;
    out.editorHandle = out.hasEditor ? detail.editorWindow : 0; // WS-092
    out.editorSize = detail.editorSize;                         // WS-115
    out.editorError = detail.editorError;
    out.editorErrorCode = detail.editorErrorCode; // WS-347
    if (*self > 0)
        out.prev = neighbourAt(rack, order[*self - 1], ch.id);
    if (*self + 1 < order.size())
        out.next = neighbourAt(rack, order[*self + 1], ch.id);

    // Parámetros visibles: sin grupo primero, luego cada grupo en orden de aparición (estable).
    std::vector<ParamRow> rows;
    std::vector<std::string> groupOrder;
    for (const auto& p : detail.params)
    {
        if (p.hidden)
        {
            ++out.hiddenParams;
            continue;
        }
        auto split = splitParamName(p.name);
        ParamRow row;
        row.param = p;
        row.displayName = split.name.empty() ? std::to_string(p.id.value) : split.name;
        row.group = std::move(split.group);
        if (!row.group.empty() && std::find(groupOrder.begin(), groupOrder.end(), row.group) == groupOrder.end())
            groupOrder.push_back(row.group);
        rows.push_back(std::move(row));
    }
    const auto take = [&](const std::string& group)
    {
        const int first = static_cast<int>(out.params.size());
        for (auto& r : rows)
            if (r.group == group)
                out.params.push_back(r);
        const int count = static_cast<int>(out.params.size()) - first;
        if (count > 0)
            out.groups.push_back({group, first, count});
    };
    take({});
    for (const auto& g : groupOrder)
        take(g);
    return out;
}
} // namespace backlinedsp::ui
