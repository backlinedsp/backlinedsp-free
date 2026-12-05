// Edición del modelo de sesión por comandos (WS-017): ver SessionEditor.h.

#include "engine/SessionEditor.h"

#include "backlinedsp/audio/AudioDevice.h"
#include "backlinedsp/edition/LimitChecks.h"
#include "backlinedsp/session/ActiveSet.h"
#include "backlinedsp/session/PluginPlacement.h"
#include "backlinedsp/session/SessionIo.h"
#include "backlinedsp/session/StripBridge.h"
#include "engine/Listen.h" // WS-252 (b)
#include "engine/RoutingEditor.h"
#include "graph/GainRange.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <string_view>

namespace backlinedsp
{
ErrorInfo makeError(ErrorCode code, std::string message)
{
    return ErrorInfo{code, std::move(message), {}};
}

ErrorInfo makeLimitError(ErrorCode code, int used, int max, std::string message)
{
    nlohmann::json details{{"used", used}};
    details["max"] = isUnlimited(max) ? nlohmann::json(nullptr) : nlohmann::json(max);
    return ErrorInfo{code, std::move(message), details.dump()};
}

std::optional<ErrorInfo> checkOutAgainstListen(const SessionModel& session, const std::vector<int>& out)
{
    std::vector<int> shared;
    for (const int ch : out)
        if (std::find(session.listen.outputs.begin(), session.listen.outputs.end(), ch) != session.listen.outputs.end())
            shared.push_back(ch);
    if (shared.empty())
        return std::nullopt;
    auto error = makeError(ErrorCode::RoutingListenOverlap,
                           "La salida " + std::to_string(shared.front()) +
                               " es la de la escucha (auriculares): elige otra salida o cambia la escucha");
    error.details = nlohmann::json{{"outputs", shared}}.dump();
    return error;
}

std::optional<ErrorInfo> validateControlAction(const SessionModel& s, const ControlAction& action)
{
    const auto findPlugin = [&](PluginId id)
    { return std::find_if(s.plugins.begin(), s.plugins.end(), [&](const PluginModel& p) { return p.id == id; }); };
    switch (action.kind)
    {
    case ControlActionKind::RecallSnapshot:
        if (std::none_of(s.snapshots.begin(), s.snapshots.end(),
                         [&](const Snapshot& sn) { return sn.id == action.snapshot; }))
            return makeError(ErrorCode::NotFoundSnapshot, "No existe el snapshot " + toString(action.snapshot));
        return std::nullopt;
    case ControlActionKind::StepSnapshot:
        if (action.step != 1 && action.step != -1)
            return makeError(ErrorCode::ProtocolBadMessage, "step debe ser 1 o -1");
        return std::nullopt;
    case ControlActionKind::SetParam:
    {
        const auto plugin = findPlugin(action.param.plugin);
        if (plugin == s.plugins.end())
            return makeError(ErrorCode::NotFoundNode, "No existe el nodo " + toString(action.param.plugin));
        if (!plugin->params.empty() &&
            std::none_of(plugin->params.begin(), plugin->params.end(),
                         [&](const ParamProjection& p) { return p.id == action.param.param; }))
            return makeError(ErrorCode::NotFoundParam, "El plugin " + toString(action.param.plugin) +
                                                           " no tiene el parámetro " + toString(action.param.param));
        if (!(action.min >= 0.0f && action.min <= 1.0f && action.max >= 0.0f && action.max <= 1.0f))
            return makeError(ErrorCode::ProtocolBadMessage, "min y max deben estar entre 0 y 1");
        return std::nullopt;
    }
    case ControlActionKind::SetBypass:
        if (findPlugin(action.plugin) == s.plugins.end())
            return makeError(ErrorCode::NotFoundNode, "No existe el nodo " + toString(action.plugin));
        return std::nullopt;
    case ControlActionKind::SetMute:
        if (std::none_of(s.channels.begin(), s.channels.end(),
                         [&](const ChannelModel& c) { return c.id == action.channel; }))
            return makeError(ErrorCode::NotFoundChannel, "No existe el canal " + toString(action.channel));
        return std::nullopt;
    case ControlActionKind::Panic: // WS-050: sin campos que validar
        return std::nullopt;
    }
    return std::nullopt;
}

// --- WS-188 ---
std::optional<ErrorInfo> validateGainDb(const std::optional<float>& gainDb)
{
    if (!gainDb || graph_detail::isAcceptedGainDb(*gainDb))
        return std::nullopt;
    if (!std::isfinite(*gainDb))
        return makeError(ErrorCode::ProtocolBadMessage, "gainDb debe ser un número finito");
    char received[32];
    const auto written = std::to_chars(received, received + sizeof(received), *gainDb);
    char maximum[32];
    const auto maxWritten = std::to_chars(maximum, maximum + sizeof(maximum), graph_detail::kMaxGainDb);
    return makeError(ErrorCode::ProtocolBadMessage, "gainDb fuera de rango: el máximo es +" +
                                                        std::string(maximum, maxWritten.ptr) + " dB (llegó " +
                                                        std::string(received, written.ptr) + ")");
}
// --- fin WS-188 ---

// --- WS-211 ---
std::optional<ErrorInfo> validateStageGainDb(const std::optional<float>& gainDb, std::string_view field)
{
    if (!gainDb || graph_detail::isAcceptedStageGainDb(*gainDb))
        return std::nullopt;
    if (!std::isfinite(*gainDb))
        return makeError(ErrorCode::ProtocolBadMessage, std::string(field) + " debe ser un número finito");
    char received[32];
    const auto written = std::to_chars(received, received + sizeof(received), *gainDb);
    // WS-229 (b): el rango sale de las constantes (antes el texto «de -24 a +24 dB» estaba escrito aquí a mano).
    const auto range = "de " + std::to_string(static_cast<int>(graph_detail::kStageGainMinDb)) + " a +" +
                       std::to_string(static_cast<int>(graph_detail::kStageGainMaxDb)) + " dB";
    return makeError(ErrorCode::ProtocolBadMessage, std::string(field) + " fuera de rango: " + range + " (llegó " +
                                                        std::string(received, written.ptr) + ")");
}
// --- fin WS-211 ---

namespace
{
EditOutcome fail(ErrorCode code, std::string message)
{
    EditOutcome outcome;
    outcome.error = makeError(code, std::move(message));
    return outcome;
}

EditOutcome failLimit(const LimitError& limit)
{
    EditOutcome outcome;
    outcome.error = makeLimitError(limit.code, limit.used, limit.max, limit.message);
    return outcome;
}

EditOutcome okWith(std::string data = {})
{
    EditOutcome outcome;
    outcome.data = std::move(data);
    return outcome;
}

std::string formatValue(float value)
{
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.3f", static_cast<double>(value));
    return buffer;
}

EditOutcome failInfo(ErrorInfo error)
{
    EditOutcome outcome;
    outcome.error = std::move(error);
    return outcome;
}

std::optional<ErrorInfo> validateMidiSource(const MidiSource& source)
{
    const bool valid =
        source.channel >= 0 && source.channel <= 16 && source.number >= 0 && source.number <= 127 &&
        (!source.bank || (source.kind == MidiSourceKind::ProgramChange && *source.bank >= 0 && *source.bank <= 16383));
    if (valid)
        return std::nullopt;
    return makeError(
        ErrorCode::ControlInvalidSource,
        "Origen MIDI no válido: canal 0-16 (0 = omni), número 0-127 y banco 0-16383 sólo en Program Change");
}

class Applier
{
public:
    Applier(SessionModel& session, const EditionLimits& limits) : s(session), limits(limits)
    {
    }

    // Cualquier comando que no edita el modelo.
    template <typename T> EditOutcome operator()(const T&) const
    {
        EditOutcome outcome;
        outcome.handled = false;
        return outcome;
    }

    EditOutcome operator()(const ParamSet& c)
    {
        auto* plugin = findPlugin(c.nodeId);
        if (!plugin)
            return noNode(c.nodeId);
        auto* param = findParam(*plugin, c.paramId);
        if (!param)
            return fail(ErrorCode::NotFoundParam,
                        "El plugin " + toString(c.nodeId) + " no tiene el parámetro " + toString(c.paramId));
        if (!(c.value >= 0.0f && c.value <= 1.0f))
            return fail(ErrorCode::ProtocolBadMessage, "El valor del parámetro debe estar entre 0 y 1");
        // Procesador nulo: no hay plugin que formatee el texto; se muestra el valor normalizado.
        param->value = c.value;
        param->text = formatValue(c.value);
        return okWith();
    }

    EditOutcome operator()(const PluginLoad& c)
    {
        auto* channel = findChannel(c.channelId);
        if (!channel)
            return noChannel(c.channelId);
        if (const auto active = resolveActiveSet(s, limits); !isActive(active, c.channelId))
            return fail(ErrorCode::LimitChannels,
                        "El canal " + toString(c.channelId) + " está fuera de la edición y no se puede editar");
        if (const auto limit = checkCanAddPlugin(s, limits))
            return failLimit(*limit);
        if (c.place && c.slot)
            return fail(ErrorCode::ProtocolBadMessage, "place y slot son excluyentes");
        const int size = static_cast<int>(channel->chain.size());
        const int slot = c.slot.value_or(size);
        if (slot < 0 || slot > size)
            return fail(ErrorCode::ProtocolBadMessage, "slot fuera de rango (0 a " + std::to_string(size) + ")");

        PluginModel plugin;
        plugin.ref = c.ref;
        plugin.label = c.ref.name.empty() ? c.ref.uid : c.ref.name;
        return adopt(*channel, std::move(plugin), slot, c.place);
    }

    /// WS-202: mete un plugin nuevo (de `plugin.load` o `plugin.copy`) en el canal como una sola orden atómica. Un
    /// canal libre que es una cadena vuelve a forma lineal (WS-025 b); el plugin queda conectado según `place` o, sin
    /// él, en el hueco `slot` (canal lineal) o antes del fader (canal con ramas). Si algo falla no cambia nada.
    EditOutcome adopt(ChannelModel& channel, PluginModel plugin, int slot, const std::optional<PluginPlace>& place)
    {
        plugin.id = PluginId{s.nextId.pl};
        const auto id = plugin.id;
        ChannelModel candidate = channel;
        normalizeToLinearIfChain(candidate, s);
        candidate.chain.insert(candidate.chain.begin() + slot, id);
        s.plugins.push_back(std::move(plugin)); // provisional: placePlugin() lo busca en la sesión
        PlacementResult placed;
        if (place || !candidate.routing.empty())
            placed = placePlugin(s, candidate, id, place.value_or(PluginPlace{}));
        if (placed.error)
        {
            s.plugins.pop_back();
            return failInfo(std::move(*placed.error));
        }
        ++s.nextId.pl;
        channel = std::move(candidate);
        nlohmann::json data{{"nodeId", toString(id)}};
        if (placed.join)
            data["joinId"] = endpointToString(*placed.join);
        return okWith(data.dump());
    }

    // --- WS-025 (b) ---
    EditOutcome operator()(const PluginCopy& c)
    {
        const auto* source = findPlugin(c.nodeId);
        if (!source)
            return noNode(c.nodeId);
        auto* channel = findChannel(c.channelId);
        if (!channel)
            return noChannel(c.channelId);
        if (const auto active = resolveActiveSet(s, limits); !isActive(active, c.channelId))
            return fail(ErrorCode::LimitChannels,
                        "El canal " + toString(c.channelId) + " está fuera de la edición y no se puede editar");
        if (const auto limit = checkCanAddPlugin(s, limits))
            return failLimit(*limit);
        const int size = static_cast<int>(channel->chain.size());
        const int slot = c.slot.value_or(size);
        if (slot < 0 || slot > size)
            return fail(ErrorCode::ProtocolBadMessage, "slot fuera de rango (0 a " + std::to_string(size) + ")");

        PluginModel copy = *source; // referencia, etiqueta, bypass, estado (blob) y parámetros con sus metadatos
        return adopt(*channel, std::move(copy), slot, std::nullopt); // WS-202: sin `place`, nunca queda suelto
    }

    EditOutcome operator()(const SnapshotSetColour& c)
    {
        auto* snapshot = findSnapshot(c.snapshotId);
        if (!snapshot)
            return noSnapshot(c.snapshotId);
        if (c.argb == 0)
        {
            snapshot->color.clear();
            return okWith();
        }
        char buffer[8];
        std::snprintf(buffer, sizeof(buffer), "#%06X", static_cast<unsigned>(c.argb & 0x00FFFFFFu));
        snapshot->color = buffer;
        return okWith();
    }

    EditOutcome operator()(const SnapshotSetKeyTrigger& c)
    {
        auto* snapshot = findSnapshot(c.snapshotId);
        if (!snapshot)
            return noSnapshot(c.snapshotId);
        const bool printable =
            std::none_of(c.key.begin(), c.key.end(), [](unsigned char ch) { return ch < 0x20 || ch == 0x7F; });
        if (c.key.size() > 32 || !printable)
            return fail(ErrorCode::ProtocolBadMessage,
                        "key debe tener como mucho 32 bytes y ningún carácter de control (p. ej. F1 o ctrl+1)");
        snapshot->keyTrigger = c.key;
        return okWith();
    }
    // --- fin WS-025 (b) ---

    EditOutcome operator()(const PluginRemove& c)
    {
        if (!findPlugin(c.nodeId))
            return noNode(c.nodeId);
        removePlugin(c.nodeId);
        return okWith();
    }

    EditOutcome operator()(const PluginMove& c)
    {
        if (!findPlugin(c.nodeId))
            return noNode(c.nodeId);
        if (!findChannel(c.channelId))
            return noChannel(c.channelId);
        if (const auto active = resolveActiveSet(s, limits); !isActive(active, c.channelId))
            return fail(ErrorCode::LimitChannels,
                        "El canal " + toString(c.channelId) + " está fuera de la edición y no se puede editar");
        auto* target = findChannel(c.channelId);
        // Tamaño de la cadena de destino sin el plugin (si ya vivía allí): validar antes de tocar nada.
        const int size =
            static_cast<int>(target->chain.size()) -
            (std::find(target->chain.begin(), target->chain.end(), c.nodeId) != target->chain.end() ? 1 : 0);
        if (c.slot < 0 || c.slot > size)
            return fail(ErrorCode::ProtocolBadMessage, "slot fuera de rango (0 a " + std::to_string(size) + ")");
        const bool sameChannel = std::find(target->chain.begin(), target->chain.end(), c.nodeId) != target->chain.end();
        if (!sameChannel)
            purgePluginRouting(s, c.nodeId, false); // el cable del canal de origen ya no tiene a dónde ir
        for (auto& channel : s.channels)
            std::erase(channel.chain, c.nodeId);
        target->chain.insert(target->chain.begin() + c.slot, c.nodeId);
        return okWith();
    }

    EditOutcome operator()(const PluginBypass& c)
    {
        auto* plugin = findPlugin(c.nodeId);
        if (!plugin)
            return noNode(c.nodeId);
        plugin->bypass = c.bypass;
        return okWith();
    }

    EditOutcome operator()(const PluginReplace& c)
    {
        auto* plugin = findPlugin(c.nodeId);
        if (!plugin)
            return noNode(c.nodeId);
        // Conserva id y posición; el estado y los parámetros eran del plugin anterior.
        plugin->ref = c.ref;
        plugin->refUnknown.clear(); // WS-195: las claves desconocidas de `ref` eran del plugin anterior
        plugin->missing = false;
        plugin->state.reset();
        plugin->params.clear();
        return okWith();
    }

    EditOutcome operator()(const PluginRename& c)
    {
        auto* plugin = findPlugin(c.nodeId);
        if (!plugin)
            return noNode(c.nodeId);
        plugin->label = c.label;
        return okWith();
    }

    /// WS-252 (b): `listen.set`. Valida todo antes de tocar la sesión; el motor lleva después la escucha al audio.
    EditOutcome operator()(const ListenSet& c)
    {
        if (!c.out && !c.point && !c.gainDb)
            return fail(ErrorCode::ProtocolBadMessage, "listen.set necesita out, point o gainDb");
        if (c.point && *c.point != "pfl" && *c.point != "afl")
            return fail(ErrorCode::ProtocolBadMessage, "point debe ser \"pfl\" o \"afl\"");
        if (auto bad = validateGainDb(c.gainDb))
            return failInfo(*bad);
        if (c.out)
        {
            if (!isValidListenOutputs(*c.out))
                return fail(ErrorCode::ProtocolBadMessage,
                            "out: la escucha usa una salida (mono) o dos, desde la 1 y sin repetir");
            if (const auto overlap = listenOverlap(s, *c.out); !overlap.empty())
            {
                nlohmann::json channels = nlohmann::json::array();
                for (const auto id : overlap)
                    channels.push_back(toString(id));
                auto error = makeError(ErrorCode::RoutingListenOverlap,
                                       "Esas salidas ya son las de " + toString(overlap.front()) +
                                           (overlap.size() > 1 ? " y otros" : "") + ": la escucha necesita las suyas");
                error.details = nlohmann::json{{"channels", channels}}.dump();
                return failInfo(std::move(error));
            }
        }
        else if (s.listen.outputs.empty())
            return fail(ErrorCode::ProtocolBadMessage, "No hay escucha designada: indica out");
        if (c.out)
        {
            if (s.listen.outputs.empty()) // al designarla nace con los valores por defecto (punto PFL, -10 dB)
                s.listen = ListenModel{};
            s.listen.outputs = *c.out;
        }
        if (c.point)
            s.listen.afl = *c.point == "afl";
        if (c.gainDb)
            s.listen.levelDb = *c.gainDb;
        return okWith();
    }

    EditOutcome operator()(const ListenClear&)
    {
        if (s.listen.outputs.empty())
        {
            EditOutcome outcome;
            outcome.modifiesSession = false; // nada que quitar: no ensucia la sesión
            return outcome;
        }
        s.listen = ListenModel{};
        return okWith();
    }

    EditOutcome operator()(const ChannelAdd& c)
    {
        if (const auto limit = checkCanAddChannel(s, limits))
            return failLimit(*limit);
        if (const auto overlap = checkOutAgainstListen(s, c.out)) // WS-252 (b)
            return failInfo(*overlap);
        // WS-217 (D3): las entradas se validan como en channel.set (1 o 2, desde 1, sin repetir) en vez de fallar al
        // compilar con InvalidNode.
        if (!c.in.empty())
            if (auto bad = badPortList(std::optional<std::vector<int>>(c.in), "in"))
                return *bad;
        ChannelModel channel;
        channel.id = ChannelId{s.nextId.ch++};
        channel.name = c.name.empty() ? "Canal " + std::to_string(channel.id.value) : c.name;
        channel.color = defaultChannelColor(channel.id.value);
        channel.in = c.in;
        channel.out = c.out;
        const auto channelId = toString(channel.id);
        s.channels.push_back(std::move(channel));
        return okWith(nlohmann::json{{"channelId", channelId}}.dump());
    }

    EditOutcome operator()(const ChannelRemove& c)
    {
        auto* channel = findChannel(c.channelId);
        if (!channel)
            return noChannel(c.channelId);
        const auto chain = channel->chain; // copia: removePlugin() modifica las cadenas
        // WS-164 (D8): a dónde salía el canal, para quien salga por él (heredan su grupo y sus salidas físicas).
        const auto heirOut = channel->out;
        const auto heirOutBus = channel->outBus;
        for (const auto plugin : chain)
            removePlugin(plugin);
        std::erase_if(s.channels, [&](const ChannelModel& ch) { return ch.id == c.channelId; });
        purgeChannelRouting(s, c.channelId, heirOut, heirOutBus);
        for (auto& snapshot : s.snapshots)
            std::erase_if(snapshot.channels, [&](const SnapshotChannel& sc) { return sc.channel == c.channelId; });
        std::erase_if(s.control.bindings, [&](const Binding& b)
                      { return b.action.kind == ControlActionKind::SetMute && b.action.channel == c.channelId; });
        return okWith();
    }

    /// WS-135: sólo cambia el orden de `s.channels`. Snapshots, envíos, routing y bindings referencian canales por id.
    EditOutcome operator()(const ChannelMove& c)
    {
        const auto it = std::find_if(s.channels.begin(), s.channels.end(),
                                     [&](const ChannelModel& ch) { return ch.id == c.channelId; });
        if (it == s.channels.end())
            return noChannel(c.channelId);
        if (c.index < 0 || c.index >= static_cast<int>(s.channels.size()))
            return fail(ErrorCode::ProtocolBadMessage,
                        "index fuera de rango (0 a " + std::to_string(s.channels.size() - 1) + ")");
        auto moved = std::move(*it);
        s.channels.erase(it);
        s.channels.insert(s.channels.begin() + c.index, std::move(moved));
        return okWith();
    }

    /// WS-148: `in`/`out` de `channel.set` sustituyen la lista COMPLETA del lado en una sola orden. Puertos desde 1 y
    /// sin repetidos. Sólo se valida la orden: una sesión guardada con otra lista sigue cargando (la carga no pasa por
    /// aquí).
    static std::optional<EditOutcome> badPortList(const std::optional<std::vector<int>>& ports, const char* side)
    {
        if (!ports)
            return std::nullopt;
        if (std::string_view(side) == "in" && ports->size() > 2) // el nodo de entrada es mono o estéreo (WS-148)
        {
            EditOutcome outcome;
            outcome.error = ErrorInfo{ErrorCode::ProtocolBadMessage,
                                      "in: un canal admite 1 o 2 entradas físicas, no " + std::to_string(ports->size()),
                                      nlohmann::json{{"commitError", "invalidNode"}, {"detail", "in"}}.dump()};
            return outcome;
        }
        auto sorted = *ports;
        std::sort(sorted.begin(), sorted.end());
        for (std::size_t i = 0; i < sorted.size(); ++i)
        {
            const bool zero = sorted[i] < 1;
            const bool repeated = i > 0 && sorted[i] == sorted[i - 1];
            if (!zero && !repeated)
                continue;
            EditOutcome outcome;
            outcome.error = ErrorInfo{ErrorCode::ProtocolBadMessage,
                                      std::string(side) + ": los canales físicos van desde 1 y no se repiten",
                                      nlohmann::json{{"commitError", "invalidChannel"}, {"detail", side}}.dump()};
            return outcome;
        }
        return std::nullopt;
    }

    EditOutcome operator()(const ChannelSet& c)
    {
        auto* channel = findChannel(c.channelId);
        if (!channel)
            return noChannel(c.channelId);
        if (auto bad = badPortList(c.in, "in"))
            return *bad;
        if (auto bad = badPortList(c.out, "out"))
            return *bad;
        if (c.out)
            if (const auto overlap = checkOutAgainstListen(s, *c.out)) // WS-252 (b)
                return failInfo(*overlap);
        if (auto bad = validateGainDb(c.gainDb)) // WS-188: no finito o por encima de +6 dB
            return failInfo(*bad);
        if (auto bad = validateStageGainDb(c.inputGainDb, "inputGainDb")) // WS-211: todo o nada
            return failInfo(*bad);
        // WS-215: `retiredChainOutGainDb` (la ganancia de salida de la cadena retirada) no se valida ni se aplica; el
        // aviso lo da el motor (EngineImpl::onCommand).
        if (c.color && !isColor(*c.color))
            return fail(ErrorCode::ProtocolBadMessage, "color debe tener la forma #RRGGBB");
        // WS-165: salida a bus y papel del bus. Se valida todo antes de asignar nada: si algo falla no cambia nada.
        if (c.busRole && channel->kind != ChannelKind::Bus)
            return fail(ErrorCode::ProtocolBadMessage,
                        "busRole sólo vale en un bus y " + toString(c.channelId) + " no lo es");
        if (c.outBus)
            if (auto bad = RoutingEditor(s, limits).validateOutBus(c.channelId, *c.outBus))
                return *bad;
        if (c.gainDb)
            channel->gainDb = *c.gainDb;
        if (c.inputGainDb)
            channel->inputGainDb = *c.inputGainDb;
        if (c.mute)
            channel->mute = *c.mute;
        if (c.name)
            channel->name = *c.name;
        if (c.color)
            channel->color = *c.color;
        if (c.in)
            channel->in = *c.in;
        if (c.out)
            channel->out = *c.out;
        // WS-195: el texto desconocido de una clave que se sustituye se borra (si no, reaparecería al guardar).
        if (c.outBus)
        {
            channel->outBus = *c.outBus;
            eraseUnknownKey(channel->unknown, "outBus");
        }
        if (c.busRole)
        {
            channel->busRole = *c.busRole;
            eraseUnknownKey(channel->unknown, "busRole");
        }
        return okWith();
    }

    // --- WS-048 (a) ---
    EditOutcome operator()(const SessionSet& c)
    {
        if (c.latencyBudgetMs &&
            !(std::isfinite(*c.latencyBudgetMs) && *c.latencyBudgetMs >= 0.0f && *c.latencyBudgetMs <= 1000.0f))
            return fail(ErrorCode::ProtocolBadMessage, "latencyBudgetMs debe estar entre 0 y 1000");
        if (c.latencyBudgetMs)
            s.latencyBudgetMs = *c.latencyBudgetMs;
        return okWith();
    }
    // --- fin WS-048 (a) ---

    EditOutcome operator()(const SnapshotSave& c)
    {
        Snapshot snapshot = capture();
        snapshot.id = SnapshotId{s.nextId.sn++};
        snapshot.name = c.name.empty() ? "Cue " + std::to_string(snapshot.id.value) : c.name;
        const auto snapshotId = toString(snapshot.id);
        s.activeSnapshot = snapshot.id;
        s.snapshots.push_back(std::move(snapshot));
        return okWith(nlohmann::json{{"snapshotId", snapshotId}}.dump());
    }

    EditOutcome operator()(const SnapshotUpdate& c)
    {
        auto* snapshot = findSnapshot(c.snapshotId);
        if (!snapshot)
            return noSnapshot(c.snapshotId);
        auto fresh = capture();
        // WS-192: recapturar no borra las claves desconocidas de cada entrada (se casan por id); las del propio
        // snapshot, `scope` y `trigger` ni se tocan porque sólo se reemplazan estas tres listas.
        for (auto& entry : fresh.channels)
            for (const auto& old : snapshot->channels)
                if (old.channel == entry.channel)
                    entry.unknown = old.unknown;
        for (auto& entry : fresh.plugins)
            for (const auto& old : snapshot->plugins)
                if (old.plugin == entry.plugin)
                    entry.unknown = old.unknown;
        for (auto& entry : fresh.sends)
            for (const auto& old : snapshot->sends)
                if (old.node == entry.node)
                    entry.unknown = old.unknown;
        snapshot->channels = std::move(fresh.channels);
        snapshot->plugins = std::move(fresh.plugins);
        snapshot->sends = std::move(fresh.sends); // WS-025 (b)
        return okWith();
    }

    EditOutcome operator()(const SnapshotRecall& c)
    {
        const auto* snapshot = findSnapshot(c.snapshotId);
        if (!snapshot)
            return noSnapshot(c.snapshotId);
        for (const auto& saved : snapshot->channels)
            if (auto* channel = findChannel(saved.channel))
            {
                channel->gainDb = saved.gainDb;
                channel->mute = saved.mute;
            }
        for (const auto& saved : snapshot->plugins)
            if (auto* plugin = findPlugin(saved.plugin))
            {
                plugin->bypass = saved.bypass;
                for (const auto& value : saved.params)
                    if (auto* param = findParam(*plugin, value.id))
                    {
                        param->value = value.value;
                        param->text = formatValue(value.value);
                    }
            }
        // WS-025 (b): niveles de envío (nodos Host: sus ids son únicos en toda la sesión)
        for (const auto& saved : snapshot->sends)
            for (auto& channel : s.channels)
                for (auto& send : channel.sends)
                    if (send.id == saved.node)
                    {
                        send.gainDb = saved.gainDb;
                        send.mute = saved.mute;
                    }
        s.activeSnapshot = c.snapshotId;
        return okWith();
    }

    EditOutcome operator()(const SnapshotDelete& c)
    {
        if (!findSnapshot(c.snapshotId))
            return noSnapshot(c.snapshotId);
        std::erase_if(s.snapshots, [&](const Snapshot& sn) { return sn.id == c.snapshotId; });
        std::erase_if(
            s.control.bindings, [&](const Binding& b)
            { return b.action.kind == ControlActionKind::RecallSnapshot && b.action.snapshot == c.snapshotId; });
        if (s.activeSnapshot == c.snapshotId)
            s.activeSnapshot.reset();
        return okWith();
    }

    EditOutcome operator()(const SnapshotRename& c)
    {
        auto* snapshot = findSnapshot(c.snapshotId);
        if (!snapshot)
            return noSnapshot(c.snapshotId);
        snapshot->name = c.name;
        return okWith();
    }

    EditOutcome operator()(const SnapshotMove& c)
    {
        const auto it = std::find_if(s.snapshots.begin(), s.snapshots.end(),
                                     [&](const Snapshot& sn) { return sn.id == c.snapshotId; });
        if (it == s.snapshots.end())
            return noSnapshot(c.snapshotId);
        if (c.index < 0 || c.index >= static_cast<int>(s.snapshots.size()))
            return fail(ErrorCode::ProtocolBadMessage,
                        "index fuera de rango (0 a " + std::to_string(s.snapshots.size() - 1) + ")");
        auto moved = std::move(*it);
        s.snapshots.erase(it);
        s.snapshots.insert(s.snapshots.begin() + c.index, std::move(moved));
        return okWith();
    }

    EditOutcome operator()(const SnapshotSetTrigger& c)
    {
        auto* snapshot = findSnapshot(c.snapshotId);
        if (!snapshot)
            return noSnapshot(c.snapshotId);
        if (c.midi && (c.midi->channel < 1 || c.midi->channel > 16 || c.midi->program < 0 || c.midi->program > 127))
            return fail(ErrorCode::ProtocolBadMessage, "El Program Change necesita canal 1-16 y programa 0-127");
        snapshot->trigger = c.midi;
        snapshot->triggerForeignMidi.clear(); // WS-192: el disparo nuevo (o quitarlo) sustituye al conservado
        return okWith();
    }

    // --- WS-025: routing libre ---
    EditOutcome operator()(const RoutingConnect& c)
    {
        return RoutingEditor(s, limits).connect(c);
    }
    EditOutcome operator()(const RoutingDisconnect& c)
    {
        return RoutingEditor(s, limits).disconnect(c);
    }
    EditOutcome operator()(const RoutingAddNode& c)
    {
        return RoutingEditor(s, limits).addNode(c);
    }
    EditOutcome operator()(const RoutingRemoveNode& c)
    {
        return RoutingEditor(s, limits).removeNode(c);
    }
    EditOutcome operator()(const SendAdd& c)
    {
        return RoutingEditor(s, limits).addSend(c);
    }
    EditOutcome operator()(const SendRemove& c)
    {
        return RoutingEditor(s, limits).removeSend(c);
    }
    EditOutcome operator()(const SendSet& c)
    {
        return RoutingEditor(s, limits).setSend(c);
    }
    EditOutcome operator()(const ChannelAddBus& c)
    {
        if (!c.plugin && !c.sendFrom && !c.outFrom.isValid())
            return RoutingEditor(s, limits).addBus(c);

        // WS-161: bus, plugin y envío en una orden atómica, sobre una copia de la sesión: si algo falla (límites de
        // canales o de plugins, canal origen inexistente, ciclo) no se crea nada ni se gastan ids. WS-165: `outFrom`
        // (el canal pasa a salir por el grupo nuevo) la hace en `RoutingEditor::addBus`, que valida antes de tocar.
        SessionModel candidate = s;
        auto result = RoutingEditor(candidate, limits).addBus(c);
        if (!result.ok())
            return result;
        const ChannelId busId = candidate.channels.back().id;
        nlohmann::json data{{"channelId", toString(busId)}};
        if (c.plugin)
        {
            PluginLoad load;
            load.channelId = busId;
            load.ref = *c.plugin;
            auto loaded = Applier(candidate, limits)(load);
            if (!loaded.ok())
                return loaded;
            data["pluginId"] = nlohmann::json::parse(loaded.data).at("nodeId");
        }
        if (c.sendFrom)
        {
            SendAdd send;
            send.channelId = c.sendFrom->channelId;
            send.toBus = busId;
            send.pre = c.sendFrom->pre;
            send.gainDb = c.sendFrom->gainDb;
            send.mute = c.sendFrom->mute;
            auto added = RoutingEditor(candidate, limits).addSend(send);
            if (!added.ok())
                return added;
            data["nodeId"] = nlohmann::json::parse(added.data).at("nodeId");
        }
        s = std::move(candidate);
        return okWith(data.dump());
    }
    EditOutcome operator()(const RoutingToLinear& c)
    {
        return RoutingEditor(s, limits).toLinear(c);
    }

    // --- WS-018 b: bindings del mapa de control ---
    EditOutcome operator()(const ControlBindingAdd& c)
    {
        if (const auto error = validateMidiSource(c.source))
            return failInfo(*error);
        if (const auto error = validateControlAction(s, c.action))
            return failInfo(*error);
        Binding binding;
        binding.id = s.control.nextBindingId++;
        binding.source = c.source;
        binding.action = c.action;
        binding.label = c.label;
        const auto id = bindingIdToString(binding.id);
        s.control.bindings.push_back(std::move(binding));
        return okWith(nlohmann::json{{"bindingId", id}}.dump());
    }

    EditOutcome operator()(const ControlBindingUpdate& c)
    {
        auto* binding = findBinding(c.bindingId);
        if (!binding)
            return noBinding(c.bindingId);
        if (c.source)
            if (const auto error = validateMidiSource(*c.source))
                return failInfo(*error);
        if (c.action)
            if (const auto error = validateControlAction(s, *c.action))
                return failInfo(*error);
        if (c.source)
            binding->source = *c.source;
        if (c.action)
        {
            binding->action = *c.action;
            binding->actionUnknown.clear(); // WS-195: eran claves de la acción anterior
        }
        if (c.label)
            binding->label = *c.label;
        return okWith();
    }

    EditOutcome operator()(const ControlBindingRemove& c)
    {
        if (!findBinding(c.bindingId))
            return noBinding(c.bindingId);
        std::erase_if(s.control.bindings, [&](const Binding& b) { return b.id == c.bindingId; });
        return okWith();
    }

private:
    SessionModel& s;
    const EditionLimits& limits;

    Binding* findBinding(std::uint32_t id)
    {
        const auto it = std::find_if(s.control.bindings.begin(), s.control.bindings.end(),
                                     [&](const Binding& b) { return id != 0 && b.id == id; });
        return it == s.control.bindings.end() ? nullptr : &*it;
    }

    static EditOutcome noBinding(std::uint32_t id)
    {
        return fail(ErrorCode::ControlNotFoundBinding, "No existe el binding " + bindingIdToString(id));
    }

    static bool isColor(const std::string& text)
    {
        return text.size() == 7 && text[0] == '#' &&
               std::all_of(text.begin() + 1, text.end(), [](unsigned char ch) { return std::isxdigit(ch) != 0; });
    }

    static bool isActive(const ActiveSet& active, ChannelId id)
    {
        return std::find(active.activeChannels.begin(), active.activeChannels.end(), id) != active.activeChannels.end();
    }

    ChannelModel* findChannel(ChannelId id)
    {
        const auto it =
            std::find_if(s.channels.begin(), s.channels.end(), [&](const ChannelModel& c) { return c.id == id; });
        return it == s.channels.end() ? nullptr : &*it;
    }

    PluginModel* findPlugin(PluginId id)
    {
        const auto it =
            std::find_if(s.plugins.begin(), s.plugins.end(), [&](const PluginModel& p) { return p.id == id; });
        return it == s.plugins.end() ? nullptr : &*it;
    }

    static ParamProjection* findParam(PluginModel& plugin, ParamId id)
    {
        const auto it = std::find_if(plugin.params.begin(), plugin.params.end(),
                                     [&](const ParamProjection& p) { return p.id == id; });
        return it == plugin.params.end() ? nullptr : &*it;
    }

    Snapshot* findSnapshot(SnapshotId id)
    {
        const auto it =
            std::find_if(s.snapshots.begin(), s.snapshots.end(), [&](const Snapshot& sn) { return sn.id == id; });
        return it == s.snapshots.end() ? nullptr : &*it;
    }

    static EditOutcome noNode(PluginId id)
    {
        return fail(ErrorCode::NotFoundNode, "No existe el nodo " + toString(id));
    }
    static EditOutcome noChannel(ChannelId id)
    {
        return fail(ErrorCode::NotFoundChannel, "No existe el canal " + toString(id));
    }
    static EditOutcome noSnapshot(SnapshotId id)
    {
        return fail(ErrorCode::NotFoundSnapshot, "No existe el snapshot " + toString(id));
    }

    void removePlugin(PluginId id)
    {
        purgePluginRouting(s, id, true);
        for (auto& channel : s.channels)
            std::erase(channel.chain, id);
        std::erase_if(s.plugins, [&](const PluginModel& p) { return p.id == id; });
        for (auto& snapshot : s.snapshots)
            std::erase_if(snapshot.plugins, [&](const SnapshotPlugin& sp) { return sp.plugin == id; });
        // WS-018: los bindings de control que apuntaban al plugin se purgan con él (ADR-0004 §3).
        std::erase_if(s.control.bindings,
                      [&](const Binding& b)
                      {
                          return (b.action.kind == ControlActionKind::SetParam && b.action.param.plugin == id) ||
                                 (b.action.kind == ControlActionKind::SetBypass && b.action.plugin == id);
                      });
    }

    Snapshot capture() const
    {
        Snapshot snapshot;
        for (const auto& channel : s.channels)
        {
            snapshot.channels.push_back({channel.id, channel.gainDb, channel.mute});
            for (const auto& send : channel.sends) // WS-025 (b)
                snapshot.sends.push_back({send.id, send.gainDb, send.mute});
        }
        for (const auto& plugin : s.plugins)
        {
            SnapshotPlugin saved;
            saved.plugin = plugin.id;
            saved.bypass = plugin.bypass;
            for (const auto& param : plugin.params)
                saved.params.push_back({param.id, param.value});
            snapshot.plugins.push_back(std::move(saved));
        }
        return snapshot;
    }
};
} // namespace

EditOutcome SessionEditor::apply(const Command& command)
{
    Applier applier(session_, limits_);
    auto outcome = std::visit(applier, command);
    // WS-195 (d): lo desconocido de un envío, nodo o conexión que ya no existe se vacía (una conexión recreada igual
    // nace sin las claves de la anterior).
    if (outcome.ok() && outcome.handled)
        for (auto& channel : session_.channels)
            pruneForeignRoutingKeys(channel);
    // WS-025 (b): un snapshot no guarda niveles de envíos que ya no existen (quitados, o de un canal borrado).
    if (outcome.ok() && outcome.handled)
    {
        const auto exists = [&](NodeId node)
        {
            return std::any_of(session_.channels.begin(), session_.channels.end(),
                               [&](const ChannelModel& channel)
                               {
                                   return std::any_of(channel.sends.begin(), channel.sends.end(),
                                                      [&](const SendModel& send) { return send.id == node; });
                               });
        };
        for (auto& snapshot : session_.snapshots)
            std::erase_if(snapshot.sends, [&](const SnapshotSend& saved) { return !exists(saved.node); });
    }
    return outcome;
}

/// WS-195: la preferencia de audio de la sesión tras abrir `setup`. Con otro backend, otra entrada u otra salida se
/// vacían las claves desconocidas de `audio` y `audio.deviceHint` (eran del dispositivo anterior); con el mismo y sólo
/// otra frecuencia o bloque, se conservan.
void applyAudioDeviceSetup(AudioPreference& audio, const AudioDeviceSetup& setup)
{
    // Dispositivo efectivo: una sesión anterior a WS-056 (o sin `type`) no trae `input`/`output` o `type`; lo que la
    // sesión no dice no cuenta como un cambio (si no, abrir el mismo dispositivo borraría lo desconocido sin que nadie
    // cambie nada).
    const bool legacyNames = audio.inputDevice.empty() && audio.outputDevice.empty() && !audio.deviceName.empty();
    const std::string& newName = !setup.outputDevice.empty() ? setup.outputDevice : setup.inputDevice;
    const bool otherBackend = !audio.deviceType.empty() && audio.deviceType != setup.backend;
    const bool otherDevice = otherBackend || (legacyNames ? audio.deviceName != newName
                                                          : audio.inputDevice != setup.inputDevice ||
                                                                audio.outputDevice != setup.outputDevice);
    audio.deviceType = setup.backend;
    audio.deviceName = !setup.outputDevice.empty() ? setup.outputDevice : setup.inputDevice;
    audio.inputDevice = setup.inputDevice;
    audio.outputDevice = setup.outputDevice;
    audio.sampleRate = setup.sampleRate;
    audio.bufferSize = setup.bufferSize;
    if (otherDevice)
    {
        audio.unknown.clear();
        audio.deviceHintUnknown.clear();
    }
}
} // namespace backlinedsp
