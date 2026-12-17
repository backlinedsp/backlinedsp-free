#include "backlinedsp/ui/rack/StripLogic.h"
#include "backlinedsp/i18n/I18n.h"

#include "backlinedsp/ui/DesignText.h"
#include "backlinedsp/ui/rack/ChannelsLogic.h"

#include <algorithm>

namespace backlinedsp::ui
{
namespace
{
/// "1-2", "1, 3", "3-4, 7" (ordenados, sin repetir).
std::string rangesText(std::vector<int> v)
{
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
    std::string out;
    for (std::size_t i = 0; i < v.size();)
    {
        std::size_t j = i;
        while (j + 1 < v.size() && v[j + 1] == v[j] + 1)
            ++j;
        out += (out.empty() ? "" : ", ") + std::to_string(v[i]);
        if (j > i)
            out += "-" + std::to_string(v[j]);
        i = j + 1;
    }
    return out;
}

/// Caracteres (puntos de código) de un texto UTF-8.
int codepoints(const std::string& s) noexcept
{
    int n = 0;
    for (const unsigned char c : s)
        n += (c & 0xC0) != 0x80 ? 1 : 0;
    return n;
}

/// Los primeros `n` caracteres de un texto UTF-8 (sin partir un carácter).
std::string codepointPrefix(const std::string& s, int n)
{
    int seen = 0;
    std::size_t i = 0;
    for (; i < s.size(); ++i)
    {
        if ((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80)
        {
            if (seen == n)
                break;
            ++seen;
        }
    }
    return s.substr(0, i);
}

constexpr const char* kEllipsis = "\xE2\x80\xA6";

/// Acorta `text` a `maxChars` caracteres en una palabra entera y con «…» (sólo parte una palabra si no hay otra
/// salida).
std::string shortenAtWord(const std::string& text, int maxChars)
{
    if (codepoints(text) <= maxChars)
        return text;
    std::string head = codepointPrefix(text, std::max(maxChars - 1, 1));
    const bool atBoundary = codepointPrefix(text, codepoints(head) + 1).back() == ' ';
    if (!atBoundary)
    {
        const auto space = head.find_last_of(' ');
        if (space != std::string::npos && codepoints(head.substr(0, space)) >= 3)
            head.erase(space);
    }
    while (!head.empty() && head.back() == ' ')
        head.pop_back();
    if (head.size() >= 2 && head.compare(head.size() - 2, 2, "\xC2\xB7") == 0) // « ·» final
        head.erase(head.size() - 2);
    while (!head.empty() && head.back() == ' ')
        head.pop_back();
    return head + kEllipsis;
}

std::string sendLevelText(const SendLine& send)
{
    if (send.mute)
        return i18n::tr("app.rack.strip.sendMuted");
    return formatDbText(send.gainDb, 0, send.gainDb > 0.0f);
}
} // namespace

int devicePortCount(const RackState& state, bool input) noexcept
{
    if (state.io.inputNames.empty() && state.io.outputNames.empty())
        return -1;
    return static_cast<int>(input ? state.io.inputNames.size() : state.io.outputNames.size());
}

std::vector<int> missingPorts(const std::vector<int>& ports, int available)
{
    std::vector<int> out;
    if (available < 0)
        return out;
    for (const int p : ports)
        if (p > available)
            out.push_back(p);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::string unavailableText(const std::vector<int>& ports, int available)
{
    const auto missing = missingPorts(ports, available);
    if (missing.empty())
        return {};
    const bool all = std::all_of(ports.begin(), ports.end(), [&](int p) { return p < 1 || p > available; });
    return all ? i18n::tr("app.rack.strip.unavailable")
               : i18n::tr("app.rack.strip.unavailablePorts", {{"ports", rangesText(missing)}});
}

std::string sourceCaption(const ChannelView& channel, int inputsAvailable)
{
    std::vector<int> in = channel.in;
    in.erase(std::remove_if(in.begin(), in.end(), [](int v) { return v < 1; }), in.end());
    std::sort(in.begin(), in.end());
    in.erase(std::unique(in.begin(), in.end()), in.end());
    if (in.empty())
        return (channel.bus || !channel.sendSources.empty()) ? i18n::tr("app.rack.strip.sendsCaption")
                                                             : i18n::tr("app.rack.strip.noInput");
    bool consecutive = in.size() > 1;
    for (std::size_t i = 1; i < in.size(); ++i)
        consecutive = consecutive && in[i] == in[i - 1] + 1;
    std::string text;
    if (in.size() == 1)
        text = i18n::tr("app.rack.strip.in", {{"ports", in.front()}});
    else if (consecutive)
        text = i18n::tr("app.rack.strip.in", {{"ports", std::to_string(in.front()) + "-" + std::to_string(in.back())}});
    else
    {
        std::string ports;
        for (std::size_t i = 0; i < in.size(); ++i)
            ports += (i == 0 ? "" : ", ") + std::to_string(in[i]);
        text = i18n::tr("app.rack.strip.in", {{"ports", ports}});
    }
    if (const auto missing = unavailableText(in, inputsAvailable); !missing.empty())
        text = i18n::tr("app.rack.strip.withMissing", {{"text", text}, {"missing", missing}}); // WS-196
    return text;
}

std::string stripOriginCaption(const ChannelView& channel, int inputsAvailable, int outputsAvailable)
{
    std::vector<int> in = channel.in;
    in.erase(std::remove_if(in.begin(), in.end(), [](int v) { return v < 1; }), in.end());
    std::sort(in.begin(), in.end());
    in.erase(std::unique(in.begin(), in.end()), in.end());
    // QA de WS-166 (a): un grupo no recibe por envíos sino por `outBus`: «GRUPO · 2 canales»; un bus de efecto sigue
    // igual.
    if (channel.bus && channel.busRole == BusRole::Group)
    {
        const auto n = channel.outSources.size();
        return n == 0 ? i18n::tr("app.rack.strip.group.empty") : i18n::tr("app.rack.strip.group", {{"count", n}});
    }
    std::string text = sourceCaption(channel, inputsAvailable);
    // WS-196: con la entrada ausente, «Ent 3 · no disponible» ya lo dice todo (sin «mono»/«estéreo»); con la entrada
    // presente y alguna salida ausente, «Ent 1 · Sal 3 no disponible».
    const auto outMissing = missingPorts(channel.out, outputsAvailable);
    if (!missingPorts(in, inputsAvailable).empty())
        return channel.bus ? i18n::tr("app.rack.strip.bus", {{"text", text}}) : text;
    if (!outMissing.empty())
        text = i18n::tr("app.rack.strip.withOutUnavailable", {{"text", text}, {"ports", rangesText(outMissing)}});
    else if (in.size() == 1)
        text = i18n::tr("app.rack.strip.withMono", {{"text", text}});
    else if (in.size() == 2)
        text = i18n::tr("app.rack.strip.withStereo", {{"text", text}});
    return channel.bus ? i18n::tr("app.rack.strip.bus", {{"text", text}}) : text;
}

std::string outputCaption(const std::vector<int>& physical)
{
    std::vector<int> v = physical;
    v.erase(std::remove_if(v.begin(), v.end(), [](int x) { return x < 1; }), v.end());
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
    if (v.empty())
        return i18n::tr("app.rack.strip.outNone");
    bool consecutive = v.size() > 1;
    for (std::size_t i = 1; i < v.size(); ++i)
        consecutive = consecutive && v[i] == v[i - 1] + 1;
    if (v.size() == 1)
        return i18n::tr("app.rack.strip.out", {{"ports", v.front()}});
    if (consecutive)
        return i18n::tr("app.rack.strip.out", {{"ports", std::to_string(v.front()) + "-" + std::to_string(v.back())}});
    std::string ports;
    for (std::size_t i = 0; i < v.size(); ++i)
        ports += (i == 0 ? "" : ", ") + std::to_string(v[i]);
    return i18n::tr("app.rack.strip.out", {{"ports", ports}});
}

std::vector<int> usedOutputs(const RackState& state)
{
    std::vector<int> out;
    const int available = devicePortCount(state, false); // WS-196: sin medidor para una salida que no existe
    for (const auto& channel : state.channels)
    {
        if (!channel.active)
            continue;
        for (const int physical : channel.out)
            if (physical >= 1 && (available < 0 || physical <= available))
                out.push_back(physical);
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    if (out.empty())
        out = {1, 2};
    return out;
}

OutputSplit splitOutputs(int outputs) noexcept
{
    outputs = std::max(outputs, 0);
    constexpr int kMax = 8;
    return {std::min(outputs, kMax), std::max(outputs - kMax, 0)};
}

std::string sendsCaption(const ChannelView& channel)
{
    if (channel.sends.empty())
        return {};
    return i18n::tr("app.rack.strip.sendsCount", {{"n", channel.sends.size()}});
}

// ---- WS-205 --------------------------------------------------------------------------------------------------------

int busSendCount(const ChannelView& channel)
{
    return static_cast<int>(
        std::count_if(channel.sends.begin(), channel.sends.end(), [](const SendLine& s) { return s.toBus.isValid(); }));
}

StripRoute stripRoute(const RackState& rack, ChannelId channel, int maxChars, int outputsAvailable)
{
    const auto it = std::find_if(rack.channels.begin(), rack.channels.end(),
                                 [channel](const ChannelView& c) { return c.id == channel; });
    return it == rack.channels.end() ? StripRoute{} : stripRoute(rack, *it, maxChars, outputsAvailable);
}

std::string rackChannelLabel(const RackState& rack, ChannelId id)
{
    for (std::size_t i = 0; i < rack.channels.size(); ++i)
        if (rack.channels[i].id == id)
            return std::to_string(i + 1) +
                   (rack.channels[i].name.empty() ? std::string() : " " + rack.channels[i].name);
    return "?";
}

std::string groupRouteCaption(const RackState& rack, const ChannelView& channel)
{
    if (!channel.outBus.isValid())
        return {};
    std::vector<int> ports = channel.out;
    ports.erase(std::remove_if(ports.begin(), ports.end(), [](int v) { return v < 1; }), ports.end());
    const auto group = rackChannelLabel(rack, channel.outBus);
    return ports.empty() ? group : outputCaption(ports) + " + " + group;
}

std::vector<ChannelId> channelsOutTo(const RackState& rack, ChannelId bus)
{
    std::vector<ChannelId> out;
    for (const auto& c : rack.channels)
        if (c.id != bus && c.outBus == bus)
            out.push_back(c.id);
    return out;
}

StripRoute stripRoute(const RackState& rack, const ChannelView& channel, int maxChars, int outputsAvailable)
{
    StripRoute route;
    maxChars = std::max(maxChars, 4);
    std::vector<int> ports = channel.out;
    ports.erase(std::remove_if(ports.begin(), ports.end(), [](int v) { return v < 1; }), ports.end());
    const auto groupName = channel.outBus.isValid() ? rackChannelLabel(rack, channel.outBus) : std::string();
    if (ports.empty())
        route.out = groupName.empty() ? i18n::tr("app.rack.strip.noOutput")
                                      : "\xE2\x86\x92 " + groupName; // WS-166: «→ 6 Batería»
    if (ports.empty())
        route.outShort = route.out;
    else
    {
        route.out = "\xE2\x86\x92 " + outputCaption(ports);
        route.outShort = route.out;
        if (const auto missing = unavailableText(ports, outputsAvailable); !missing.empty())
        {
            route.outShort = i18n::tr("app.rack.strip.withShortMissing", {{"text", route.out}});
            route.out = i18n::tr("app.rack.strip.withMissing", {{"text", route.out}, {"missing", missing}});
            route.outMissing = true;
        }
    }
    if (!ports.empty() && !groupName.empty()) // salida física y grupo a la vez: «→ Sal 1-2 + 6 Batería»
    {
        route.out += " + " + groupName;
        route.outShort += " + " + groupName;
    }
    route.out = shortenAtWord(route.out, maxChars);

    struct Entry
    {
        std::string name;
        std::string level;
    };
    std::vector<Entry> entries;
    for (const auto& send : channel.sends)
    {
        if (!send.toBus.isValid())
            continue;
        std::string name = "?";
        for (const auto& c : rack.channels)
            if (c.id == send.toBus)
                name = c.name;
        entries.push_back({std::move(name), sendLevelText(send)});
    }
    route.sendCount = static_cast<int>(entries.size());
    if (entries.empty())
        return route;

    const std::string prefix = "\xE2\x86\x97 ";
    const auto compose = [&](int shown)
    {
        std::string text = prefix;
        for (int i = 0; i < shown; ++i)
            text += std::string(i == 0 ? "" : " \xC2\xB7 ") + entries[static_cast<std::size_t>(i)].name + " " +
                    entries[static_cast<std::size_t>(i)].level;
        if (shown < route.sendCount)
            text += " +" + std::to_string(route.sendCount - shown);
        return text;
    };
    int shown = route.sendCount;
    while (shown > 1 && codepoints(compose(shown)) > maxChars)
        --shown;
    route.sendsHidden = route.sendCount - shown;
    route.sends = compose(shown);
    if (codepoints(route.sends) > maxChars)
    {
        // Ni el primero cabe entero: se acorta su nombre (el nivel y el «+N» se conservan).
        auto& first = entries.front();
        const int fixed = codepoints(prefix) + 1 + codepoints(first.level) +
                          (route.sendsHidden > 0 ? 2 + codepoints(std::to_string(route.sendsHidden)) : 0);
        const int room = std::max(maxChars - fixed, 2);
        first.name = codepointPrefix(first.name, room - 1) + kEllipsis;
        route.sends = compose(shown);
    }
    return route;
}

FooterSplit splitFooterWidth(int totalWidth, int gap, int routeWanted, int minZone, bool hasSends) noexcept
{
    FooterSplit s;
    if (!hasSends)
    {
        s.routeW = std::max(totalWidth, 0);
        return s;
    }
    const int room = std::max(totalWidth - gap, 0);
    s.routeW = std::clamp(routeWanted, std::min(minZone, room), std::max(room - minZone, std::min(minZone, room)));
    s.sendsW = std::max(room - s.routeW, 0);
    return s;
}

FooterLayout footerLayout(const RackState& rack, const ChannelView& channel, int outputsAvailable, int totalWidth,
                          int minZone, int gap, int pad, const std::function<int(const std::string&)>& textWidth)
{
    constexpr int kMaxChars = 64;
    const auto cell = [&](const std::string& s) { return textWidth(s) + 2 * pad; };
    const auto full = stripRoute(rack, channel, kMaxChars, outputsAvailable);
    FooterLayout out;
    out.outMissing = full.outMissing;
    out.outFull = full.out;
    out.sendsFull = full.sends;
    const bool hasSends = full.sendCount > 0;

    // Candidatos de la ruta, del más completo al más corto.
    std::vector<std::string> routes{full.out};
    if (full.outMissing)
        routes.push_back(full.outShort);
    for (int chars = codepoints(routes.back()) - 1; chars >= 6; --chars)
    {
        auto shorter = stripRoute(rack, channel, chars, outputsAvailable).out;
        if (shorter != routes.back())
            routes.push_back(std::move(shorter));
    }

    const std::string count = "\xE2\x86\x97 " + std::to_string(full.sendCount);
    // Los envíos que caben en `room` px: el texto entero, con «+N» (sin acortar nombres) o sólo «↗ N».
    const auto fitSends = [&](int room, std::string& text)
    {
        for (int chars = kMaxChars; chars >= 4; --chars)
        {
            auto s = stripRoute(rack, channel, chars, outputsAvailable).sends;
            if (s.find("\xE2\x80\xA6") != std::string::npos)
                continue; // un nombre acortado a media palabra: mejor «↗ N»
            if (cell(s) <= room)
            {
                text = std::move(s);
                return true;
            }
        }
        if (cell(count) <= room)
        {
            text = count;
            return true;
        }
        return false;
    };

    std::string sends;
    std::size_t chosen = routes.size() - 1;
    if (!hasSends)
    {
        for (std::size_t i = 0; i < routes.size(); ++i)
            if (cell(routes[i]) <= totalWidth)
            {
                chosen = i;
                break;
            }
    }
    else
    {
        bool found = false;
        for (std::size_t i = 0; i < routes.size() && !found; ++i)
            if (fitSends(totalWidth - gap - std::max(cell(routes[i]), minZone), sends))
            {
                chosen = i;
                found = true;
            }
        if (!found)
            sends = count; // ni así: la ruta más corta y «↗ N», que se recorta a la celda
    }
    out.out = routes[chosen];
    out.sends = sends;
    const auto split = splitFooterWidth(totalWidth, gap, cell(out.out), minZone, hasSends);
    out.routeW = split.routeW;
    out.sendsW = split.sendsW;
    return out;
}

StripHeaderButtons stripHeaderButtons(int stripWidth, int pad, int ctl, int titleLeft, bool /*active*/,
                                      bool nonLinear) noexcept
{
    constexpr int kGap = 4;
    StripHeaderButtons out;
    int right = stripWidth - pad - ctl - kGap; // a la izquierda de «⋯»
    const int withoutGraph = std::max(0, right - titleLeft);
    if (nonLinear && withoutGraph - (ctl + kGap) >= ctl)
    {
        out.graph = true;
        out.titleWidth = withoutGraph - (ctl + kGap);
    }
    else
        out.titleWidth = withoutGraph;
    return out;
}

NameFit stripNameFit(int available, float maxSize, float minSize, const std::function<int(float)>& widthAt) noexcept
{
    NameFit fit;
    const float floorSize = std::min(minSize, maxSize);
    fit.size = maxSize;
    if (!widthAt)
        return fit;
    while (widthAt(fit.size) > available)
    {
        if (fit.size - kStripNameStep < floorSize - 0.001f)
        {
            fit.size = floorSize;
            fit.truncated = widthAt(fit.size) > available;
            return fit;
        }
        fit.size -= kStripNameStep;
    }
    return fit;
}

std::string routeShowReason()
{
    return i18n::tr("app.rack.strip.routeLocked");
}

std::vector<RouteEntry> routeEntries(const RackState& rack, ChannelId channel, bool showMode)
{
    std::vector<RouteEntry> out;
    const auto it = std::find_if(rack.channels.begin(), rack.channels.end(),
                                 [channel](const ChannelView& c) { return c.id == channel; });
    if (it == rack.channels.end() || !it->active) // un canal inactivo (fuera de la edición) no ofrece «Va a»
        return out;
    for (const auto& option : patchOptions(rack, *it, false))
    {
        RouteEntry e;
        e.ports = option.ports;
        e.id = "route:";
        if (option.ports.empty())
            e.id += "none";
        for (std::size_t i = 0; i < option.ports.size(); ++i)
            e.id += (i == 0 ? "" : ",") + std::to_string(option.ports[i]);
        e.text = option.menuText;
        e.current = option.current;
        if (showMode)
        {
            e.dimmed = true;
            e.reason = routeShowReason();
        }
        out.push_back(std::move(e));
    }
    return out;
}

CommandResult applyRoute(IRackSource& source, ChannelId channel, const std::vector<int>& ports)
{
    const auto& rack = source.state();
    const auto it = std::find_if(rack.channels.begin(), rack.channels.end(),
                                 [channel](const ChannelView& c) { return c.id == channel; });
    if (it == rack.channels.end())
        return CommandResult::NotFound;
    // WS-166 (a): de un grupo a una salida física es UNA orden (`channel.set {out, outBus: null}`), también si la
    // salida física ya era la misma: lo que cambia es quitar el grupo.
    if (it->outBus.isValid())
    {
        std::vector<int> physical = ports;
        std::sort(physical.begin(), physical.end());
        return source.setChannelOutBus(channel, ChannelId{}, physical);
    }
    std::vector<int> mine = it->out;
    std::sort(mine.begin(), mine.end());
    mine.erase(std::unique(mine.begin(), mine.end()), mine.end());
    std::vector<int> wanted = ports;
    std::sort(wanted.begin(), wanted.end());
    if (mine == wanted)
        return CommandResult::NoChange; // la opción vigente: ninguna orden
    return source.setChannelPatch(channel, false, wanted);
}

std::string stripListenText(int availableWidth, const std::function<int(const std::string&)>& textWidth)
{
    for (const auto& text : {i18n::tr("app.rack.strip.listening"), i18n::tr("app.rack.strip.listening.short")})
        if (textWidth(text) <= availableWidth)
            return text;
    return {};
}

std::string stripListenSuffix(const ChannelView& channel)
{
    return stripListening(channel) ? i18n::tr("app.rack.strip.listeningSuffix") : std::string();
}

std::string stripAccessibleName(const ChannelView& channel, int position)
{
    if (stripListening(channel))
        return i18n::tr("app.rack.strip.title.listening", {{"n", position}, {"name", channel.name}});
    return i18n::tr("app.rack.strip.title", {{"n", position}, {"name", channel.name}});
}
} // namespace backlinedsp::ui
