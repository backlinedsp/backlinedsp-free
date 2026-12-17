#include "backlinedsp/ui/rack/ChannelsLogic.h"

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/RackLogic.h"

#include "backlinedsp/ui/DesignText.h"
#include "backlinedsp/ui/MeterScale.h"
#include "backlinedsp/ui/rack/IoLogic.h"
#include "backlinedsp/ui/rack/ShowModePolicy.h"
#include "backlinedsp/ui/rack/StripLogic.h" // WS-196: canales físicos que el dispositivo no tiene

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace backlinedsp::ui
{
namespace
{
const ChannelView* findView(const RackState& state, ChannelId id) noexcept
{
    for (const auto& c : state.channels)
        if (c.id == id)
            return &c;
    return nullptr;
}

int indexOf(const RackState& state, ChannelId id) noexcept
{
    for (std::size_t i = 0; i < state.channels.size(); ++i)
        if (state.channels[i].id == id)
            return static_cast<int>(i);
    return -1;
}

bool isSpace(char c) noexcept
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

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

} // namespace

std::string channelsTabLabel(ChannelsTab tab)
{
    if (tab == ChannelsTab::Channels)
        return i18n::tr("app.channels.tab.channels");
    return i18n::tr("app.channels.tab.device");
}

// ---- Qué se puede editar -------------------------------------------------------------------------------------------

ChannelsRights channelsRights(bool showMode) noexcept
{
    const ShowModePolicy policy(showMode);
    ChannelsRights r;
    r.name = true;   // `channel.set` con `name`: el motor no lo bloquea con SHOW
    r.colour = true; // ídem con `color`
    r.trim = policy.isAllowed(RackCommand::SetTrim);
    r.muteSolo = policy.isAllowed(RackCommand::SetMute) && policy.isAllowed(RackCommand::SetSolo);
    r.patch = policy.isAllowed(RackCommand::SetPatch);
    r.device = policy.isAllowed(RackCommand::ChangeDevice) && policy.isAllowed(RackCommand::ChangeSampleRate) &&
               policy.isAllowed(RackCommand::ChangeBufferSize);
    r.structure = policy.isAllowed(RackCommand::AddChannel) && policy.isAllowed(RackCommand::RemoveChannel) &&
                  policy.isAllowed(RackCommand::MoveChannel) && policy.isAllowed(RackCommand::AddBus);
    return r;
}

std::string channelsShowText(bool showMode)
{
    if (!showMode)
        return {};
    return i18n::tr("app.channels.banner.show");
}

// ---- Lista ---------------------------------------------------------------------------------------------------------

std::string portsText(const std::vector<int>& ports)
{
    std::vector<int> sorted = ports;
    std::sort(sorted.begin(), sorted.end());
    sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());
    std::string out;
    for (std::size_t i = 0; i < sorted.size();)
    {
        std::size_t j = i;
        while (j + 1 < sorted.size() && sorted[j + 1] == sorted[j] + 1)
            ++j;
        if (!out.empty())
            out += ", ";
        out += std::to_string(sorted[i]);
        if (j > i)
            out += "-" + std::to_string(sorted[j]);
        i = j + 1;
    }
    return out;
}

namespace
{
enum class BusLabel
{
    Plain,
    Group,
    Effect
};

/// «Ent 3 (no disponible)»: el texto de un lado con lo que el dispositivo no tiene (WS-196).
std::string summarySide(std::string text, const std::vector<int>& ports, int available)
{
    if (const auto missing = unavailableText(ports, available); !missing.empty())
        return i18n::tr("app.channels.summary.withMissing", {{"text", text}, {"missing", missing}});
    return text;
}

/// El lado de salida del resumen. `group` = etiqueta del grupo por el que sale (vacía si no sale por ninguno): sin
/// salida física dice «→ 6 Batería»; con ella, «Sal 1-2 + 6 Batería» (WS-166 a).
std::string summaryOut(const ChannelView& channel, int outputsAvailable, const std::string& group)
{
    if (channel.out.empty())
        return group.empty() ? i18n::tr("app.channels.summary.noOut")
                             : i18n::tr("app.channels.viaGroup", {{"group", group}});
    const auto out = summarySide(i18n::tr("app.channels.patch.out", {{"ports", portsText(channel.out)}}), channel.out,
                                 outputsAvailable);
    return group.empty() ? out : i18n::tr("app.channels.summary.outAndGroup", {{"out", out}, {"group", group}});
}

std::string patchSummary(const ChannelView& channel, int inputsAvailable, int outputsAvailable, BusLabel busLabel,
                         const std::string& group)
{
    const auto out = summaryOut(channel, outputsAvailable, group);
    if (channel.bus)
    {
        if (busLabel == BusLabel::Group)
            return i18n::tr("app.channels.summary.group", {{"out", out}});
        if (busLabel == BusLabel::Effect)
            return i18n::tr("app.channels.summary.effectBus", {{"out", out}});
        return i18n::tr("app.channels.summary.bus", {{"out", out}});
    }
    const auto inText = portsText(channel.in);
    const auto in = inText.empty() ? i18n::tr("app.channels.summary.noIn")
                                   : summarySide(i18n::tr("app.channels.patch.in", {{"ports", inText}}), channel.in,
                                                 inputsAvailable);
    return i18n::tr("app.channels.summary.channel", {{"in", in}, {"out", out}});
}

// Una clave por combinación de mute, solo y «fuera del límite» (8) y por tipo (canal o bus).
constexpr std::array<std::string_view, 16> kRowNameKeys = {"app.channels.row.a11y.channel.plain",
                                                           "app.channels.row.a11y.channel.mute",
                                                           "app.channels.row.a11y.channel.solo",
                                                           "app.channels.row.a11y.channel.muteSolo",
                                                           "app.channels.row.a11y.channel.inactive",
                                                           "app.channels.row.a11y.channel.muteInactive",
                                                           "app.channels.row.a11y.channel.soloInactive",
                                                           "app.channels.row.a11y.channel.muteSoloInactive",
                                                           "app.channels.row.a11y.bus.plain",
                                                           "app.channels.row.a11y.bus.mute",
                                                           "app.channels.row.a11y.bus.solo",
                                                           "app.channels.row.a11y.bus.muteSolo",
                                                           "app.channels.row.a11y.bus.inactive",
                                                           "app.channels.row.a11y.bus.muteInactive",
                                                           "app.channels.row.a11y.bus.soloInactive",
                                                           "app.channels.row.a11y.bus.muteSoloInactive"};
} // namespace

std::string patchSummaryText(const ChannelView& channel)
{
    return patchSummaryText(channel, -1, -1);
}

std::string patchSummaryText(const ChannelView& channel, int inputsAvailable, int outputsAvailable)
{
    // WS-196: «Ent 3 (no disponible)», «Sal 1, 3 (3 no disponible)» si el dispositivo no tiene esos canales físicos.
    return patchSummary(channel, inputsAvailable, outputsAvailable, BusLabel::Plain, {});
}

std::vector<ChannelsRow> channelsRows(const RackState& state)
{
    std::vector<ChannelsRow> rows;
    int number = 0;
    const int inputs = devicePortCount(state, true);   // WS-196
    const int outputs = devicePortCount(state, false); // WS-196
    for (const auto& c : state.channels)
    {
        ChannelsRow r;
        r.id = c.id;
        r.number = ++number;
        r.name = c.name;
        r.colourArgb = c.colourArgb;
        r.bus = c.bus;
        r.mute = c.mute;
        r.solo = c.solo;
        r.active = c.active;
        // WS-166 (a): «Grupo · Sal 1-2» o «Bus de efecto · Sal 5-6»; si sale por un grupo: «Ent 1 · → 6 Batería» o
        // «… · Sal 1-2 + 6 Batería». Cada forma es una frase completa del catálogo (sin recortar texto traducido).
        const auto group = c.outBus.isValid() ? rackChannelLabel(state, c.outBus) : std::string();
        r.patchText =
            patchSummary(c, inputs, outputs, c.busRole == BusRole::Group ? BusLabel::Group : BusLabel::Effect, group);
        const auto flags = (c.mute ? 1u : 0u) | (c.solo ? 2u : 0u) | (c.active ? 0u : 4u);
        // i18n-keys: app.channels.row.a11y.*
        r.accessible = i18n::tr(kRowNameKeys[(c.bus ? 8u : 0u) + flags],
                                {{"number", r.number}, {"name", c.name}, {"patch", r.patchText}});
        rows.push_back(std::move(r));
    }
    return rows;
}

std::string channelsCountText(const RackState& state)
{
    const int n = static_cast<int>(state.channels.size());
    if (isUnlimited(state.limits.channels))
        return i18n::tr("app.channels.count.unlimited", {{"count", n}});
    if (state.isFreeEdition)
        return i18n::tr("app.channels.count.limitedFree", {{"used", n}, {"max", state.limits.channels}});
    return i18n::tr("app.channels.count.limited", {{"used", n}, {"max", state.limits.channels}});
}

ChannelId resolveSelection(const RackState& state, ChannelId current, int previousIndex)
{
    if (state.channels.empty())
        return {};
    if (current.isValid() && findView(state, current) != nullptr)
        return current;
    const int last = static_cast<int>(state.channels.size()) - 1;
    const int at = std::clamp(previousIndex, 0, last);
    return state.channels[static_cast<std::size_t>(at)].id;
}

// ---- Nombre --------------------------------------------------------------------------------------------------------

std::string normalizeChannelName(const std::string& raw)
{
    std::size_t b = 0;
    std::size_t e = raw.size();
    while (b < e && isSpace(raw[b]))
        ++b;
    while (e > b && isSpace(raw[e - 1]))
        --e;
    return raw.substr(b, e - b);
}

int channelNameLength(const std::string& text)
{
    int n = 0;
    for (const unsigned char c : text)
        if ((c & 0xC0) != 0x80)
            ++n;
    return n;
}

std::string channelNameProblem(const std::string& raw)
{
    const auto name = normalizeChannelName(raw);
    if (name.empty())
        return i18n::tr("app.channels.name.empty");
    if (channelNameLength(name) > kChannelNameMaxChars)
        return i18n::tr("app.channels.name.tooLong", {{"max", kChannelNameMaxChars}});
    for (const unsigned char c : name)
        if (c < 0x20 || c == 0x7F)
            return i18n::tr("app.channels.name.control");
    return {};
}

// ---- Color ---------------------------------------------------------------------------------------------------------

std::array<std::uint32_t, 12> channelPalette(ThemeMode mode)
{
    return channelColoursFor(mode);
}

ColourChoice classifyColour(std::uint32_t argb, ThemeMode mode) noexcept
{
    ColourChoice c;
    if (argb == 0)
    {
        c.none = true;
        return c;
    }
    const auto palette = channelColoursFor(mode);
    const auto rgb = argb & 0x00FFFFFFu;
    for (std::size_t i = 0; i < palette.size(); ++i)
        if ((palette[i] & 0x00FFFFFFu) == rgb)
        {
            c.paletteIndex = static_cast<int>(i);
            return c;
        }
    c.custom = true;
    return c;
}

std::string colourHex(std::uint32_t argb)
{
    if (argb == 0)
        return {};
    char buffer[16];
    std::snprintf(buffer, sizeof buffer, "#%06X", static_cast<unsigned>(argb & 0x00FFFFFFu));
    return buffer;
}

std::optional<std::uint32_t> parseColourText(const std::string& text)
{
    auto t = normalizeChannelName(text);
    if (!t.empty() && t[0] == '#')
        t.erase(0, 1);
    if (t.size() != 6 && t.size() != 3)
        return std::nullopt;
    std::uint32_t v = 0;
    for (const char c : t)
    {
        const int d = hexValue(c);
        if (d < 0)
            return std::nullopt;
        v = (v << 4) | static_cast<std::uint32_t>(d);
    }
    if (t.size() == 3) // #abc -> #aabbcc
    {
        const auto r = (v >> 8) & 0xFu;
        const auto g = (v >> 4) & 0xFu;
        const auto b = v & 0xFu;
        v = (r << 20) | (r << 16) | (g << 12) | (g << 8) | (b << 4) | b;
    }
    return 0xFF000000u | v;
}

// ---- Trim ----------------------------------------------------------------------------------------------------------

std::string trimText(float db)
{
    return formatDbUnitText(static_cast<double>(db)); // WS-140: formateador único (DesignText.h)
}

float steppedTrim(float current, int steps) noexcept
{
    const float snapped = std::round(current / kTrimStepDb) * kTrimStepDb;
    const float next = snapped + static_cast<float>(steps) * kTrimStepDb;
    return std::clamp(next, kMinDb, kMaxDb);
}

// ---- Patch ---------------------------------------------------------------------------------------------------------

std::vector<PortChoice> portChoices(const RackState& state, const ChannelView& channel, bool input)
{
    std::vector<PortChoice> out;
    if (input && channel.bus)
        return out;
    const auto& names = input ? state.io.inputNames : state.io.outputNames;
    const auto& mine = input ? channel.in : channel.out;
    for (int p = 1; p <= static_cast<int>(names.size()); ++p)
    {
        PortChoice c;
        c.physical = p;
        c.label = physicalLabel(names, p);
        c.assigned = std::find(mine.begin(), mine.end(), p) != mine.end();
        int number = 0;
        for (const auto& other : state.channels)
        {
            ++number;
            if (other.id == channel.id)
                continue;
            const auto& theirs = input ? other.in : other.out;
            if (std::find(theirs.begin(), theirs.end(), p) != theirs.end())
                c.sharedWith.push_back(number);
        }
        out.push_back(std::move(c));
    }
    return out;
}

std::string patchRejectedText(const RackState& state, const PatchRejection& rejection)
{
    std::string name = toString(rejection.channel);
    for (const auto& c : state.channels)
        if (c.id == rejection.channel)
            name = c.name;
    const auto reason = rejection.message.empty() ? describeResult(rejection.result) : rejection.message;
    if (rejection.input)
        return i18n::tr("app.channels.patch.rejected.in", {{"name", name}, {"reason", reason}});
    return i18n::tr("app.channels.patch.rejected.out", {{"name", name}, {"reason", reason}});
}

std::string noPortsText(const RackState& state, bool input, bool bus)
{
    if (input && bus)
        return i18n::tr("app.channels.patch.noPorts.bus");
    const auto& names = input ? state.io.inputNames : state.io.outputNames;
    if (names.empty())
    {
        if (input)
            return i18n::tr("app.channels.patch.noPorts.in");
        return i18n::tr("app.channels.patch.noPorts.out");
    }
    return {};
}

std::vector<PatchOption> patchOptions(const RackState& state, const ChannelView& channel, bool input)
{
    std::vector<PatchOption> out;
    if (input && channel.bus)
        return out;
    const auto& names = input ? state.io.inputNames : state.io.outputNames;
    const int count = static_cast<int>(names.size());
    if (count <= 0)
        return out;
    const auto& mine = input ? channel.in : channel.out;
    std::vector<int> mineSorted = mine;
    std::sort(mineSorted.begin(), mineSorted.end());
    mineSorted.erase(std::unique(mineSorted.begin(), mineSorted.end()), mineSorted.end());

    const auto make = [&](std::vector<int> ports)
    {
        PatchOption o;
        o.ports = std::move(ports);
        if (!o.ports.empty())
            o.label = input ? i18n::tr("app.channels.patch.in", {{"ports", portsText(o.ports)}})
                            : i18n::tr("app.channels.patch.out", {{"ports", portsText(o.ports)}});
        else
            o.label = input ? i18n::tr("app.channels.patch.noIn") : i18n::tr("app.channels.patch.noOut");
        o.current = o.ports == mineSorted;
        for (const auto& other : state.channels)
        {
            if (other.id == channel.id)
                continue;
            const auto& theirs = input ? other.in : other.out;
            for (const int p : o.ports)
                if (std::find(theirs.begin(), theirs.end(), p) != theirs.end())
                {
                    o.usedBy.push_back(other.name);
                    break;
                }
        }
        o.menuText = o.label;
        // WS-196: el patch vigente puede apuntar a un canal físico que el dispositivo no tiene (sesión de otra
        // interfaz, ampliador desconectado). Nunca se lee `names` fuera de rango (la beta.12 se cerraba aquí): se
        // rotula.
        if (o.ports.size() == 1 && o.ports.front() >= 1 && o.ports.front() <= count)
        {
            const auto& deviceName = names[static_cast<std::size_t>(o.ports.front() - 1)];
            if (!deviceName.empty())
                o.menuText = i18n::tr("app.channels.patch.withDevice", {{"text", o.menuText}, {"device", deviceName}});
        }
        if (const auto missing = unavailableText(o.ports, count); !missing.empty())
            o.menuText = i18n::tr("app.channels.patch.withMissing", {{"text", o.menuText}, {"missing", missing}});
        if (!o.usedBy.empty())
        {
            std::string names; // los nombres son datos del usuario: se unen con comas, sin traducir
            for (std::size_t i = 0; i < o.usedBy.size(); ++i)
                names += (i > 0 ? ", " : "") + o.usedBy[i];
            o.menuText = i18n::tr("app.channels.patch.inUse", {{"text", o.menuText}, {"names", names}});
        }
        // WS-252 (c): las salidas de la escucha no son de ningún canal (lo rechaza el motor): se marcan.
        if (!input && state.listen.designated)
            for (const int p : o.ports)
                if (std::find(state.listen.outputs.begin(), state.listen.outputs.end(), p) !=
                    state.listen.outputs.end())
                {
                    o.listen = true;
                    o.menuText = i18n::tr("app.channels.patch.listen", {{"text", o.menuText}});
                    break;
                }
        return o;
    };

    out.push_back(make({}));
    for (int p = 1; p <= count; ++p)
        out.push_back(make({p}));
    for (int p = 1; p + 1 <= count; p += 2)
        out.push_back(make({p, p + 1}));
    // Un patch que no es mono ni un par contiguo («Ent 1, 3», hecho en Dispositivo) se ofrece tal cual, marcado, justo
    // tras «Sin …»: así no se pierde hasta que el usuario elija otra opción.
    const bool standard = std::any_of(out.begin(), out.end(), [](const PatchOption& o) { return o.current; });
    if (!standard)
    {
        auto custom = make(mineSorted);
        out.insert(out.begin() + 1, std::move(custom));
    }
    return out;
}

std::string patchSelectText(const ChannelView& channel, bool input)
{
    const auto text = portsText(input ? channel.in : channel.out);
    if (text.empty())
        return input ? i18n::tr("app.channels.patch.noIn") : i18n::tr("app.channels.patch.noOut");
    return input ? i18n::tr("app.channels.patch.in", {{"ports", text}})
                 : i18n::tr("app.channels.patch.out", {{"ports", text}});
}

std::string patchSelectText(const ChannelView& channel, bool input, int available)
{
    auto text = patchSelectText(channel, input);
    if (const auto missing = unavailableText(input ? channel.in : channel.out, available); !missing.empty())
        return i18n::tr("app.channels.patch.withMissing", {{"text", text}, {"missing", missing}});
    return text;
}

// ---- WS-196: patch de un canal nuevo -------------------------------------------------------------------------------

NewChannelPatch newChannelPatch(const RackState& state)
{
    NewChannelPatch p;
    const int inputs = devicePortCount(state, true);
    const int outputs = devicePortCount(state, false);
    // Entrada: la de número más bajo que exista y que ningún canal use.
    for (int port = 1; port <= inputs && p.in.empty(); ++port)
    {
        const bool used = std::any_of(state.channels.begin(), state.channels.end(), [&](const ChannelView& c)
                                      { return std::find(c.in.begin(), c.in.end(), port) != c.in.end(); });
        if (!used)
            p.in = {port};
    }
    if (p.in.empty())
    {
        if (inputs < 0)
            p.notice = i18n::tr("app.channels.newChannel.noDevice");
        else if (inputs == 0)
            p.notice = i18n::tr("app.channels.newChannel.noInputs");
        else
            p.notice = i18n::tr("app.channels.newChannel.noMore");
    }
    // Salida: la principal de los demás canales (la lista más repetida entre los que salen por canales que existen; a
    // igualdad, la del primero). Sin ninguna, el par 1-2 (o la 1 si el dispositivo sólo tiene una).
    std::vector<std::pair<std::vector<int>, int>> counts;
    for (const auto& c : state.channels)
    {
        if (c.bus || c.out.empty() || !missingPorts(c.out, outputs).empty())
            continue;
        auto key = c.out;
        std::sort(key.begin(), key.end());
        key.erase(std::unique(key.begin(), key.end()), key.end());
        if (key.front() < 1)
            continue;
        const auto it = std::find_if(counts.begin(), counts.end(), [&](const auto& e) { return e.first == key; });
        if (it == counts.end())
            counts.emplace_back(std::move(key), 1);
        else
            ++it->second;
    }
    if (!counts.empty())
        p.out = std::max_element(counts.begin(), counts.end(),
                                 [](const auto& a, const auto& b) { return a.second < b.second; })
                    ->first; // max_element devuelve el primero de los empatados
    else if (outputs < 0 || outputs >= 2)
        p.out = {1, 2};
    else if (outputs == 1)
        p.out = {1};
    return p;
}

// ---- Orden ---------------------------------------------------------------------------------------------------------

std::string moveUnsupportedText()
{
    return i18n::tr("app.channels.order.unsupported");
}

MovePlan planMove(const RackState& state, ChannelId channel, bool supported)
{
    MovePlan p;
    p.supported = supported;
    const int at = indexOf(state, channel);
    const int count = static_cast<int>(state.channels.size());
    if (at < 0)
    {
        p.reason = i18n::tr("app.channels.order.notFound");
        return p;
    }
    p.canUp = at > 0;
    p.canDown = at + 1 < count;
    p.upIndex = std::max(at - 1, 0);
    p.downIndex = std::min(at + 1, std::max(count - 1, 0));
    if (state.showMode)
        p.reason = i18n::tr("app.channels.blockedShow");
    else if (!supported)
        p.reason = moveUnsupportedText();
    return p;
}

// ---- Añadir y quitar -----------------------------------------------------------------------------------------------

AddPlan planAdd(const RackState& state, bool bus)
{
    AddPlan p;
    p.bus = bus;
    int n = static_cast<int>(state.channels.size()) + 1;
    // WS-347: el nombre por defecto sale en el idioma de la interfaz al crearlo; después es texto del usuario.
    const auto nameFor = [bus](int number)
    { return bus ? "Bus " + std::to_string(number) : i18n::tr("app.default.channel", {{"n", number}}); };
    const auto taken = [&](const std::string& name)
    {
        return std::any_of(state.channels.begin(), state.channels.end(),
                           [&](const ChannelView& c) { return c.name == name; });
    };
    std::string name = nameFor(n);
    while (taken(name))
        name = nameFor(++n);
    p.name = name;
    if (state.showMode)
    {
        p.block = AddBlock::ShowMode;
        p.reason = i18n::tr("app.channels.blockedShow");
    }
    else if (!canAddOne(state.limits.channels, static_cast<int>(state.channels.size())))
    {
        p.block = AddBlock::LimitReached;
        p.reason = state.isFreeEdition ? i18n::tr("app.channels.add.freeLimit", {{"max", state.limits.channels}})
                                       : i18n::tr("app.channels.add.limit", {{"max", state.limits.channels}});
    }
    return p;
}

std::string removeConfirmText(const RemovePlan& plan)
{
    if (!plan.confirmTitle.empty())
        return plan.confirmTitle;
    return plan.bus ? i18n::tr("app.channels.remove.titleGeneric.bus")
                    : i18n::tr("app.channels.remove.titleGeneric.channel");
}

// ---- Órdenes -------------------------------------------------------------------------------------------------------

std::vector<ChannelOp> opsToRename(const RackState& state, ChannelId channel, const std::string& name)
{
    const auto* c = findView(state, channel);
    if (c == nullptr || !channelNameProblem(name).empty())
        return {};
    const auto clean = normalizeChannelName(name);
    if (clean == c->name)
        return {};
    ChannelOp op;
    op.kind = ChannelOp::Kind::Rename;
    op.channel = channel;
    op.text = clean;
    return {op};
}

std::vector<ChannelOp> opsToSetColour(const RackState& state, ChannelId channel, std::uint32_t argb)
{
    const auto* c = findView(state, channel);
    if (c == nullptr || argb == 0)
        return {};
    const auto rgb = 0xFF000000u | (argb & 0x00FFFFFFu);
    if ((c->colourArgb | 0xFF000000u) == rgb && c->colourArgb != 0)
        return {};
    ChannelOp op;
    op.kind = ChannelOp::Kind::SetColour;
    op.channel = channel;
    op.colour = rgb;
    return {op};
}

std::vector<ChannelOp> opsToStepTrim(const RackState& state, ChannelId channel, int steps)
{
    const auto* c = findView(state, channel);
    if (c == nullptr || steps == 0)
        return {};
    const float next = steppedTrim(c->gainDb, steps);
    if (next == c->gainDb)
        return {};
    ChannelOp op;
    op.kind = ChannelOp::Kind::SetTrim;
    op.channel = channel;
    op.db = next;
    return {op};
}

std::vector<ChannelOp> opsToSetTrim(const RackState& state, ChannelId channel, float db)
{
    const auto* c = findView(state, channel);
    if (c == nullptr || !std::isfinite(db))
        return {};
    db = std::clamp(db, kMinDb, kMaxDb);
    if (db == c->gainDb)
        return {};
    ChannelOp op;
    op.kind = ChannelOp::Kind::SetTrim;
    op.channel = channel;
    op.db = db;
    return {op};
}

std::vector<ChannelOp> opsToResetTrim(const RackState& state, ChannelId channel)
{
    const auto* c = findView(state, channel);
    if (c == nullptr || c->gainDb == 0.0f)
        return {};
    ChannelOp op;
    op.kind = ChannelOp::Kind::SetTrim;
    op.channel = channel;
    op.db = 0.0f;
    return {op};
}

std::vector<ChannelOp> opsToToggleMute(const RackState& state, ChannelId channel)
{
    const auto* c = findView(state, channel);
    if (c == nullptr)
        return {};
    ChannelOp op;
    op.kind = ChannelOp::Kind::SetMute;
    op.channel = channel;
    op.flag = !c->mute;
    return {op};
}

std::vector<ChannelOp> opsToToggleSolo(const RackState& state, ChannelId channel)
{
    const auto* c = findView(state, channel);
    if (c == nullptr)
        return {};
    ChannelOp op;
    op.kind = ChannelOp::Kind::SetSolo;
    op.channel = channel;
    op.flag = !c->solo;
    return {op};
}

std::vector<ChannelOp> opsToTogglePort(const RackState& state, ChannelId channel, bool input, int physical)
{
    const auto* c = findView(state, channel);
    if (c == nullptr || physical < 1 || (input && c->bus))
        return {};
    const auto& mine = input ? c->in : c->out;
    const bool has = std::find(mine.begin(), mine.end(), physical) != mine.end();
    ChannelOp op;
    op.kind = input ? ChannelOp::Kind::PatchIn : ChannelOp::Kind::PatchOut;
    op.channel = channel;
    op.port = physical;
    op.flag = !has;
    return {op};
}

std::vector<ChannelOp> opsToSetPatch(const RackState& state, ChannelId channel, bool input,
                                     const std::vector<int>& ports, bool force)
{
    const auto* c = findView(state, channel);
    if (c == nullptr || (input && c->bus))
        return {};
    const auto& mine = input ? c->in : c->out;
    std::vector<int> wanted = ports;
    std::sort(wanted.begin(), wanted.end());
    wanted.erase(std::unique(wanted.begin(), wanted.end()), wanted.end());
    wanted.erase(std::remove_if(wanted.begin(), wanted.end(), [](int p) { return p < 1; }), wanted.end());
    auto sortedMine = mine;
    std::sort(sortedMine.begin(), sortedMine.end());
    if (sortedMine == wanted && !force)
        return {};
    ChannelOp op; // WS-148: una sola orden con la lista completa; el motor la aplica de una vez
    op.kind = ChannelOp::Kind::SetPatch;
    op.channel = channel;
    op.flag = input;
    op.ports = std::move(wanted);
    return {op};
}

std::vector<ChannelOp> opsToMove(const RackState& state, ChannelId channel, int delta)
{
    const int at = indexOf(state, channel);
    if (at < 0 || delta == 0)
        return {};
    const int target = std::clamp(at + (delta < 0 ? -1 : 1), 0, static_cast<int>(state.channels.size()) - 1);
    if (target == at)
        return {};
    ChannelOp op;
    op.kind = ChannelOp::Kind::Move;
    op.channel = channel;
    op.index = target;
    return {op};
}

std::vector<ChannelOp> opsToAdd(const RackState& state, bool bus, const std::string& name)
{
    const auto plan = planAdd(state, bus);
    if (!plan.allowed())
        return {};
    ChannelOp op;
    op.kind = bus ? ChannelOp::Kind::AddBus : ChannelOp::Kind::Add;
    const auto clean = normalizeChannelName(name);
    op.text = (!clean.empty() && channelNameProblem(clean).empty()) ? clean : plan.name;
    if (!bus)
        op.notice = newChannelPatch(state).notice; // WS-196: la fuente le dará el mismo patch (sin entrada, se avisa)
    return {op};
}

std::vector<ChannelOp> opsToRemove(const RackState& state, ChannelId channel)
{
    const auto plan = planChannelRemoval(state, channel);
    if (!plan.allowed())
        return {};
    ChannelOp op;
    op.kind = ChannelOp::Kind::Remove;
    op.channel = channel;
    return {op};
}

CommandResult applyChannelOp(IRackSource& source, const ChannelOp& op)
{
    switch (op.kind)
    {
    case ChannelOp::Kind::Rename:
        return source.renameChannel(op.channel, op.text);
    case ChannelOp::Kind::SetColour:
        return source.setChannelColour(op.channel, op.colour);
    case ChannelOp::Kind::SetTrim:
        return source.setTrimDb(op.channel, op.db);
    case ChannelOp::Kind::SetMute:
        return source.setMute(op.channel, op.flag);
    case ChannelOp::Kind::SetSolo:
        return source.setSolo(op.channel, op.flag);
    case ChannelOp::Kind::PatchIn:
        return source.setPatchInput(op.channel, op.port, op.flag);
    case ChannelOp::Kind::PatchOut:
        return source.setPatchOutput(op.channel, op.port, op.flag);
    case ChannelOp::Kind::SetPatch:
        return source.setChannelPatch(op.channel, op.flag, op.ports);
    case ChannelOp::Kind::Move:
        return source.moveChannel(op.channel, op.index);
    case ChannelOp::Kind::Add:
        return source.addChannel(op.text);
    case ChannelOp::Kind::AddBus:
        return source.addBus(op.text, 2);
    case ChannelOp::Kind::Remove:
        return source.removeChannel(op.channel);
    }
    return CommandResult::Invalid;
}

std::string channelOpDoneText(const ChannelOp& op)
{
    switch (op.kind)
    {
    case ChannelOp::Kind::Rename:
        return i18n::tr("app.channels.done.rename");
    case ChannelOp::Kind::SetColour:
        return i18n::tr("app.channels.done.colour");
    case ChannelOp::Kind::SetTrim:
        return i18n::tr("app.channels.done.trim", {{"value", trimText(op.db)}});
    case ChannelOp::Kind::SetMute:
        return op.flag ? i18n::tr("app.channels.done.mute.on") : i18n::tr("app.channels.done.mute.off");
    case ChannelOp::Kind::SetSolo:
        return {}; // WS-239: el botón Solo ya enseña su estado; sin aviso de confirmación (los errores sí se avisan)
    case ChannelOp::Kind::PatchIn:
        return op.flag ? i18n::tr("app.channels.done.in.added", {{"port", op.port}})
                       : i18n::tr("app.channels.done.in.removed", {{"port", op.port}});
    case ChannelOp::Kind::PatchOut:
        return op.flag ? i18n::tr("app.channels.done.out.added", {{"port", op.port}})
                       : i18n::tr("app.channels.done.out.removed", {{"port", op.port}});
    case ChannelOp::Kind::SetPatch:
        return op.flag ? i18n::tr("app.channels.done.patch.in") : i18n::tr("app.channels.done.patch.out");
    case ChannelOp::Kind::Move:
        return i18n::tr("app.channels.done.move");
    case ChannelOp::Kind::Add:
        return op.notice.empty() ? i18n::tr("app.channels.done.add.channel") : op.notice; // WS-196
    case ChannelOp::Kind::AddBus:
        return i18n::tr("app.channels.done.add.bus");
    case ChannelOp::Kind::Remove:
        return i18n::tr("app.channels.remove.done.channel");
    }
    return {};
}
} // namespace backlinedsp::ui
