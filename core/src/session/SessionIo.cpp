// Lectura y escritura de `.backline` v1 (ADR-0004). WS-015.

#include "backlinedsp/session/SessionIo.h"

#include "backlinedsp/session/RoutingControls.h" // WS-164
#include "backlinedsp/session/StripBridge.h"
#include "control/ControlJson.h"
#include "graph/GainRange.h"      // WS-188
#include "protocol/EngineTexts.h" // WS-334 (2a3)
#include "session/AtomicFile.h"
#include "session/BlobCodec.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <thread>

namespace backlinedsp
{
namespace
{
using json = nlohmann::ordered_json;
namespace sd = session_detail;
namespace et = engine_texts;
using Cause = engine_texts::Cause;

/// Error de lectura con la ruta JSON Pointer del dato afectado.
struct ParseError
{
    std::string code;
    std::string message;
    std::string pointer;
    /// WS-334 (fase 4ab, C3): los `args` del motivo (con su `form`) que recompone el cliente; vacío = sin forma.
    std::string args = {};
};

// --- Escritura ---------------------------------------------------------------------------------------------------

/// float -> JSON con la representación decimal más corta que vuelve al mismo float (0.4213f -> 0.4213, no
/// 0.42129999399185181). nlohmann guarda los reales como double, así que se pasa por texto.
json jsonFloat(float value)
{
    if (!std::isfinite(value))
        return 0.0;
    char buffer[32];
    const auto [end, ec] = std::to_chars(buffer, buffer + sizeof(buffer), value);
    if (ec != std::errc{})
        return static_cast<double>(value);
    return std::stod(std::string(buffer, end));
}

json jsonSampleRate(double rate)
{
    if (rate == std::floor(rate) && std::abs(rate) < 1e12)
        return static_cast<std::int64_t>(rate);
    return rate;
}

void appendUnknown(json& object, const UnknownKeys& unknown)
{
    if (unknown.empty())
        return;
    const auto extra = json::parse(unknown, nullptr, false);
    if (!extra.is_object())
        return;
    for (auto it = extra.begin(); it != extra.end(); ++it)
        if (!object.contains(it.key()))
            object[it.key()] = it.value();
}

/// WS-195: ¿lleva estas claves desconocidas la clave `key`? (texto vacío o que no es un objeto: no).
bool hasUnknownKey(const UnknownKeys& unknown, std::string_view key)
{
    if (unknown.empty())
        return false;
    const auto extra = json::parse(unknown, nullptr, false);
    return extra.is_object() && extra.contains(std::string(key));
}

/// WS-195 (d): identidad de una conexión para sus claves desconocidas: "from>to" o "from>to#sidechain".
std::string connectionKey(const ConnectionModel& connection)
{
    return endpointToString(connection.from) + ">" + endpointToString(connection.to) +
           (connection.port == InputPort::Sidechain ? "#sidechain" : "");
}

/// WS-195 (e): huella de la topología CONOCIDA de un canal: cadena, nodos (id y tipo), conexiones (identidad y puerto)
/// y envíos (id y destino). No cuentan el nivel, el mute, el `pre`, la toma `from` de un envío conocido, el bypass de
/// un plugin, los parámetros, el nombre ni la salida a bus: no cambian el grafo que las piezas desconocidas daban por
/// hecho (D2 de WS-195). Lo desconocido de un canal sólo se escribe mientras la huella sea la de la carga.
std::string routingFingerprint(const ChannelModel& channel)
{
    std::string s = "chain:";
    for (const auto id : channel.chain)
        s += toString(id) + ",";
    s += "|nodes:";
    for (const auto& node : channel.nodes)
        s += hostNodeToString(node.id) + (node.kind == HostNodeKind::Send ? "s," : "m,");
    s += "|routing:";
    for (const auto& connection : channel.routing)
        s += connectionKey(connection) + ",";
    s += "|sends:";
    for (const auto& send : channel.sends)
        s += hostNodeToString(send.id) + ">" +
             (send.toSidechain.isValid() ? toString(send.toSidechain) + ":sc" : toString(send.toBus)) + ",";
    return s;
}

/// Huella de un canal cuyas piezas desconocidas ya se descartaron: no coincide con ninguna huella real, así que volver
/// a la topología de antes no las resucita.
constexpr const char* kDroppedTopology = "dropped";

bool hasForeignPieces(const ChannelModel& channel)
{
    return !channel.foreign.sends.empty() || !channel.foreign.nodes.empty() || !channel.foreign.routing.empty();
}

/// ¿Se escriben las piezas desconocidas del canal? Sí si las hay y la huella sigue siendo la de la carga.
bool foreignAlive(const ChannelModel& channel)
{
    return hasForeignPieces(channel) && channel.foreign.topology == routingFingerprint(channel);
}

/// Números "nd" de los nodos y envíos desconocidos del canal.
std::set<std::uint32_t> foreignNodeNumbers(const ChannelModel& channel)
{
    std::set<std::uint32_t> numbers;
    for (const auto* list : {&channel.foreign.sends, &channel.foreign.nodes})
        for (const auto& text : *list)
        {
            const auto item = json::parse(text, nullptr, false);
            if (item.is_object() && item.contains("id") && item["id"].is_string())
                if (const auto id = parseHostNodeId(item["id"].get<std::string>()))
                    numbers.insert(nodeNumber(*id));
        }
    return numbers;
}

/// WS-195 (d): añade al objeto las claves desconocidas del elemento `key` del ruteo del canal (si hay). WS-195 (e): si
/// las piezas desconocidas del canal ya no se escriben (la huella cambió), un `from` conservado que nombra uno de sus
/// nodos desconocidos tampoco: apuntaría a un nodo que ya no existe.
void appendForeignKeys(json& object, const ChannelModel& channel, const std::string& key)
{
    const auto it = channel.foreign.keys.find(key);
    if (it == channel.foreign.keys.end())
        return;
    if (hasForeignPieces(channel) && !foreignAlive(channel))
    {
        auto keys = json::parse(it->second, nullptr, false);
        if (keys.is_object() && keys.contains("from") && keys["from"].is_string())
            if (const auto endpoint = parseEndpoint(keys["from"].get<std::string>());
                endpoint && endpoint->kind == EndpointKind::Node &&
                foreignNodeNumbers(channel).contains(endpoint->number))
            {
                keys.erase("from");
                appendUnknown(object, keys.empty() ? UnknownKeys{} : keys.dump());
                return;
            }
    }
    appendUnknown(object, it->second);
}

/// WS-195 (e): las piezas enteras desconocidas de una lista (envíos, nodos o conexiones), al final de ella y en su
/// orden.
void appendForeignPieces(json& list, const std::vector<std::string>& pieces)
{
    for (const auto& text : pieces)
        if (auto item = json::parse(text, nullptr, false); item.is_object())
            list.push_back(std::move(item));
}

json toJson(const ChannelModel& channel)
{
    json out = json::object();
    out["id"] = toString(channel.id);
    out["name"] = channel.name;
    out["color"] = channel.color;
    const bool isBus = channel.kind == ChannelKind::Bus;
    if (isBus)
    {
        out["kind"] = "bus";
        out["busWidth"] = channel.busWidth;
        if (channel.busRole == BusRole::Group) // WS-164: "fx" (por defecto) se omite
            out["busRole"] = "group";
    }
    else if (!channel.in.empty() ||
             !hasUnknownKey(channel.unknown, "kind")) // WS-195: un kind desconocido sin `in` no gana uno
        out["in"] = channel.in;                       // un bus no tiene `in` (ADR-0006 anexo E)
    out["out"] = channel.out;
    if (channel.outBus.isValid()) // WS-164: salida a bus; se omite si no hay
        out["outBus"] = toString(channel.outBus);
    out["gainDb"] = jsonFloat(channel.gainDb);
    out["mute"] = channel.mute;
    // WS-211 (ADR-0017): ganancia de entrada, sólo si no vale 0 (un canal sin ella se escribe como antes, byte a byte).
    // -0.0 cuenta como 0. WS-215: un "chainOutGainDb" de la beta.17 o la beta.18 no se vuelve a escribir (se descarta
    // al leer, decisión del proyecto del 2026-11-17).
    if (channel.inputGainDb != 0.0f)
        out["inputGainDb"] = jsonFloat(channel.inputGainDb);
    json chain = json::array();
    for (auto id : channel.chain)
        chain.push_back(toString(id));
    out["chain"] = std::move(chain);
    // Routing libre (WS-024): las claves se omiten mientras estén vacías, así un canal lineal se escribe como antes.
    const bool alive = foreignAlive(channel); // WS-195 (e): piezas enteras desconocidas, sólo con la huella de la carga
    if (!channel.sends.empty() || (alive && !channel.foreign.sends.empty()))
    {
        json sends = json::array();
        for (const auto& send : channel.sends)
        {
            json s = json::object();
            s["id"] = hostNodeToString(send.id);
            s["to"] = send.toSidechain.isValid() ? toString(send.toSidechain) + ":sidechain" : toString(send.toBus);
            // WS-164: toma intermedia ("in", "pl3", "nd5"). Sin ella (o `Pre`/`Trim`, que son la toma clásica) se omite
            // y manda `pre`.
            if (hasIntermediateTap(send))
                s["from"] = endpointToString(*send.from);
            s["pre"] = send.pre;
            s["gainDb"] = jsonFloat(send.gainDb);
            s["mute"] = send.mute;
            appendForeignKeys(s, channel, hostNodeToString(send.id)); // WS-195 (d)
            sends.push_back(std::move(s));
        }
        if (alive)
            appendForeignPieces(sends, channel.foreign.sends);
        out["sends"] = std::move(sends);
    }
    if (!channel.nodes.empty() || (alive && !channel.foreign.nodes.empty()))
    {
        json nodes = json::array();
        for (const auto& node : channel.nodes)
        {
            json n = json::object();
            n["id"] = hostNodeToString(node.id);
            n["kind"] = node.kind == HostNodeKind::Send ? "send" : "sum";
            appendForeignKeys(n, channel, hostNodeToString(node.id)); // WS-195 (d)
            nodes.push_back(std::move(n));
        }
        if (alive)
            appendForeignPieces(nodes, channel.foreign.nodes);
        out["nodes"] = std::move(nodes);
    }
    if (!channel.routing.empty() || (alive && !channel.foreign.routing.empty()))
    {
        json routing = json::array();
        for (const auto& connection : channel.routing)
        {
            json c = json::object();
            c["from"] = endpointToString(connection.from);
            c["to"] = endpointToString(connection.to);
            if (connection.port == InputPort::Sidechain)
                c["port"] = "sidechain";
            appendForeignKeys(c, channel, connectionKey(connection)); // WS-195 (d)
            routing.push_back(std::move(c));
        }
        if (alive)
            appendForeignPieces(routing, channel.foreign.routing);
        out["routing"] = std::move(routing);
    }
    appendUnknown(out, channel.unknown);
    return out;
}

/// sha256 y base64 de un blob, calculados fuera de nlohmann (son lo más caro de guardar: ~130 KB de texto por blob).
struct EncodedState
{
    std::string sha256;
    std::string base64;
};

json toJson(const PluginModel& plugin, const EncodedState* encoded, const std::string& placeholder)
{
    json out = json::object();
    out["id"] = toString(plugin.id);
    out["label"] = plugin.label;
    out["bypass"] = plugin.bypass;

    json ref = json::object();
    ref["format"] = std::string(toString(plugin.ref.format));
    ref["uid"] = plugin.ref.uid;
    ref["name"] = plugin.ref.name;
    ref["vendor"] = plugin.ref.vendor;
    ref["version"] = plugin.ref.version;
    ref["path"] = plugin.ref.path;
    appendUnknown(ref, plugin.refUnknown); // WS-195
    out["ref"] = std::move(ref);
    if (plugin.sidechainChannels)
        out["sidechainChannels"] = *plugin.sidechainChannels;

    if (plugin.state && encoded)
    {
        json state = json::object();
        state["codec"] = plugin.state->codec;
        state["sha256"] = encoded->sha256;
        state["base64"] = placeholder; // se sustituye por el base64 real tras volcar el JSON (ver serializeSession)
        out["state"] = std::move(state);
    }

    json params = json::array();
    for (const auto& param : plugin.params)
    {
        json p = json::object();
        p["id"] = toString(param.id);
        p["name"] = param.name;
        p["value"] = jsonFloat(param.value);
        p["text"] = param.text;
        params.push_back(std::move(p));
    }
    out["params"] = std::move(params);
    appendUnknown(out, plugin.unknown);
    return out;
}

/// WS-195 (e): niveles de cue de envíos y nodos desconocidos (ndN -> objeto JSON tal cual), que van tras los conocidos.
using ForeignCueLevels = std::vector<std::pair<std::string, json>>;

json toJson(const Snapshot& snapshot, const ForeignCueLevels& foreignLevels = {})
{
    json out = json::object();
    out["id"] = toString(snapshot.id);
    out["name"] = snapshot.name;
    // WS-192: un alcance desconocido se conserva tal cual (se comporta como "all" pero no se reescribe).
    out["scope"] = snapshot.unknownScope ? *snapshot.unknownScope : std::string("all");
    if (!snapshot.color.empty())
        out["color"] = snapshot.color;
    if (!snapshot.keyTrigger.empty())
        out["keyTrigger"] = snapshot.keyTrigger;
    if (snapshot.trigger || !snapshot.triggerForeignMidi.empty() || !snapshot.triggerUnknown.empty())
    {
        json trigger = json::object();
        if (snapshot.trigger)
        {
            json midi = json::object();
            midi["type"] = "programChange";
            midi["channel"] = snapshot.trigger->channel;
            midi["program"] = snapshot.trigger->program;
            appendUnknown(midi, snapshot.triggerMidiUnknown);
            trigger["midi"] = std::move(midi);
        }
        else if (const auto foreign = json::parse(snapshot.triggerForeignMidi, nullptr, false); foreign.is_object())
            trigger["midi"] = foreign; // WS-192: disparo MIDI de otro tipo, tal cual
        appendUnknown(trigger, snapshot.triggerUnknown);
        out["trigger"] = std::move(trigger);
    }
    json channels = json::object();
    for (const auto& channel : snapshot.channels)
    {
        json c = json::object();
        c["gainDb"] = jsonFloat(channel.gainDb);
        c["mute"] = channel.mute;
        appendUnknown(c, channel.unknown);
        channels[toString(channel.channel)] = std::move(c);
    }
    out["channels"] = std::move(channels);
    json plugins = json::object();
    for (const auto& plugin : snapshot.plugins)
    {
        json params = json::object();
        for (const auto& param : plugin.params)
            params[toString(param.id)] = jsonFloat(param.value);
        json p = json::object();
        p["bypass"] = plugin.bypass;
        p["params"] = std::move(params);
        appendUnknown(p, plugin.unknown);
        plugins[toString(plugin.plugin)] = std::move(p);
    }
    out["plugins"] = std::move(plugins);
    if (!snapshot.sends.empty() || !foreignLevels.empty())
    {
        json sends = json::object();
        for (const auto& send : snapshot.sends)
        {
            json s = json::object();
            s["gainDb"] = jsonFloat(send.gainDb);
            s["mute"] = send.mute;
            appendUnknown(s, send.unknown);
            sends[hostNodeToString(send.node)] = std::move(s);
        }
        for (const auto& [key, level] : foreignLevels)
            if (!sends.contains(key))
                sends[key] = level;
        out["sends"] = std::move(sends);
    }
    appendUnknown(out, snapshot.unknown);
    return out;
}

// --- Lectura -----------------------------------------------------------------------------------------------------

std::string child(const std::string& pointer, std::string_view key)
{
    return pointer + "/" + std::string(key);
}

std::string child(const std::string& pointer, std::size_t index)
{
    return pointer + "/" + std::to_string(index);
}

/// El nombre del tipo de `value` para `engine.cause.session.type.actual.*`.
const char* typeForm(const json& value)
{
    if (value.is_null())
        return "null";
    if (value.is_boolean())
        return "boolean";
    if (value.is_number())
        return "number";
    if (value.is_string())
        return "string";
    if (value.is_array())
        return "array";
    return "object";
}

[[noreturn]] void fail(std::string_view code, const et::EngineText& text, const std::string& pointer)
{
    throw ParseError{std::string(code), text.message, pointer, text.args};
}

/// `expected` = «object», «array», «string», «boolean», «number» o «integer» (`engine.cause.session.type.expected.*`).
[[noreturn]] void failType(const json& value, const char* expected, const std::string& pointer)
{
    fail("session.invalidType", et::sessionInvalidType(expected, typeForm(value)), pointer);
}

const json& requireKey(const json& object, std::string_view key, const std::string& pointer)
{
    if (const auto it = object.find(std::string(key)); it != object.end())
        return *it;
    fail("session.missingField", et::sessionMissingField(key), pointer);
}

const json* optionalKey(const json& object, std::string_view key)
{
    const auto it = object.find(std::string(key));
    return it == object.end() ? nullptr : &*it;
}

const json& asObject(const json& value, const std::string& pointer)
{
    if (!value.is_object())
        failType(value, "object", pointer);
    return value;
}

const json& asArray(const json& value, const std::string& pointer)
{
    if (!value.is_array())
        failType(value, "array", pointer);
    return value;
}

std::string asString(const json& value, const std::string& pointer)
{
    if (!value.is_string())
        failType(value, "string", pointer);
    return value.get<std::string>();
}

bool asBool(const json& value, const std::string& pointer)
{
    if (!value.is_boolean())
        failType(value, "boolean", pointer);
    return value.get<bool>();
}

double asNumber(const json& value, const std::string& pointer)
{
    if (!value.is_number())
        failType(value, "number", pointer);
    return value.get<double>();
}

int asInt(const json& value, const std::string& pointer)
{
    if (!value.is_number_integer())
        failType(value, "integer", pointer);
    const auto v = value.get<std::int64_t>();
    if (v < -2147483647 || v > 2147483647)
        fail("session.outOfRange", et::sessionOutOfRange(et::OutOfRange::Integer), pointer);
    return static_cast<int>(v);
}

std::uint32_t asCounter(const json& value, const std::string& pointer)
{
    if (!value.is_number_integer())
        failType(value, "integer", pointer);
    const auto v = value.get<std::int64_t>();
    if (v < 1 || v > 0xFFFFFFFFll)
        fail("session.outOfRange", et::sessionOutOfRange(et::OutOfRange::Counter), pointer);
    return static_cast<std::uint32_t>(v);
}

float asFloat(const json& value, const std::string& pointer)
{
    return static_cast<float>(asNumber(value, pointer));
}

// --- WS-188 ---
/// Número en texto corto para un aviso ("1000", "1e+30", "inf").
std::string shortNumber(double value)
{
    char buffer[32];
    const auto [end, ec] = std::to_chars(buffer, buffer + sizeof(buffer), value);
    return ec == std::errc{} ? std::string(buffer, end) : std::string("?");
}

// --- WS-232: nombres que el usuario ve, para los avisos de carga (nunca ids internos: nd7, ch2, sn1, pl3) ---
/// Recorta un nombre del usuario a 40 caracteres (no bytes) con «…» para que el aviso entero no pase de ~300, y cambia
/// las comillas «» que traiga por ‹› para no romper las del texto.
std::string shownName(const std::string& name)
{
    constexpr std::size_t kMaxChars = 40;
    std::string out;
    std::size_t chars = 0;
    for (std::size_t i = 0; i < name.size();)
    {
        const auto lead = static_cast<unsigned char>(name[i]);
        const std::size_t length = lead < 0x80 ? 1 : lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2;
        if (chars == kMaxChars)
            return out + "\xE2\x80\xA6";
        out += name.substr(i, length);
        i += length;
        ++chars;
    }
    for (const auto& [from, to] :
         {std::pair<std::string_view, std::string_view>{"\xC2\xAB", "\xE2\x80\xB9"}, {"\xC2\xBB", "\xE2\x80\xBA"}})
        for (std::size_t at = out.find(from); at != std::string::npos; at = out.find(from, at + to.size()))
            out.replace(at, from.size(), to);
    return out;
}

// --- WS-334 (fase 4ab, C3): los sujetos de los avisos son PIEZAS que el cliente traduce (`engine_texts`) ---
/// Una incidencia con el texto en español y los `args` de una función de `engine_texts`.
SessionIssue issueOf(IssueSeverity severity, std::string code, const et::EngineText& text, std::string pointer)
{
    return SessionIssue{severity, std::move(code), text.message, std::move(pointer), {}, text.args};
}

/// Los ids internos para diagnóstico, unidos con «, » (los vacíos no cuentan): el final « (nd7, pl9).» del aviso.
std::string joinIds(const std::vector<std::string>& ids)
{
    std::string joined;
    for (const auto& id : ids)
        if (!id.empty())
            joined += (joined.empty() ? "" : ", ") + id;
    return joined;
}

/// «Canal 2 · Guitarra» (o «Canal 2» sin nombre); con `lower`, «canal 2 · Guitarra» para ir dentro de una frase.
/// `number` es el que ve el usuario: la POSICIÓN del canal en la sesión, empezando en 1 (la regla de la interfaz:
/// `ChannelsLogic.cpp`, `channelPosition` en `ChainState.cpp`), NO su id interno (con ch3 y sin ch2, el ch3 es el
/// «Canal 2»).
Cause channelLabel(std::size_t number, const std::string& name, bool lower = false)
{
    return et::sessionChannelLabel(number, shownName(name), lower);
}

/// Igual, calculando la posición de `channel` dentro de `channels` (la lista ya leída de la sesión).
Cause channelLabel(const ChannelModel& channel, const std::vector<ChannelModel>& channels, bool lower = false)
{
    std::size_t number = 0;
    for (std::size_t i = 0; i < channels.size(); ++i)
        if (channels[i].id == channel.id)
        {
            number = i + 1;
            break;
        }
    return channelLabel(number, channel.name, lower);
}

/// El canal `id` si ya se leyó; si no existe, «un canal que no existe» (su id va al final del aviso, con los ids).
Cause channelLabelOf(ChannelId id, const std::vector<ChannelModel>& channels, bool lower = false)
{
    for (const auto& channel : channels)
        if (channel.id == id)
            return channelLabel(channel, channels, lower);
    return et::sessionChannelMissing();
}

/// «Cue 4 · Canción 4» (o «Cue 4» sin nombre). `number` es la posición del cue en la sesión (la que enseña la interfaz,
/// `cueLabel(index + 1, ...)`), no su id interno.
Cause cueLabel(std::size_t number, const Snapshot& snapshot)
{
    return et::sessionCueLabel(number, shownName(snapshot.name));
}

/// «Plugin «Comp bajo» (canal 3 · Bajo)»; sin canal que lo use, sólo «Plugin «Comp bajo»». Nunca el uid interno: sin
/// nombre, «Plugin sin nombre (VST3)».
Cause pluginLabel(const PluginModel& plugin, const std::vector<ChannelModel>& channels, bool lower = false)
{
    const auto& name = !plugin.label.empty() ? plugin.label : plugin.ref.name;
    const std::string format(toString(plugin.ref.format));
    for (std::size_t i = 0; i < channels.size(); ++i)
        if (std::find(channels[i].chain.begin(), channels[i].chain.end(), plugin.id) != channels[i].chain.end())
            return et::sessionPluginLabel(shownName(name), format, i + 1, shownName(channels[i].name), lower);
    return et::sessionPluginLabel(shownName(name), format, 0, {}, lower);
}

/// «del plugin «Comp» (canal 3)»: la contracción de «de» + «el plugin».
Cause ofPlugin(const PluginModel& plugin, const std::vector<ChannelModel>& channels)
{
    return et::sessionOfPlugin(pluginLabel(plugin, channels, true));
}

/// Un extremo de conexión o una toma con palabras («de su entrada», «a la entrada del canal 2 · Guitarra», «del plugin
/// «EQ» (canal 2 · Guitarra)», «a un nodo interno»). `to` elige «a»/«al» en lugar de «de»/«del». `session` ya trae
/// canales y plugins leídos.
Cause endpointPiece(bool to, const Endpoint& endpoint, const SessionModel& session)
{
    switch (endpoint.kind)
    {
    case EndpointKind::In:
        return et::sessionEndpoint(to, et::EndpointShape::In);
    case EndpointKind::Pre:
        return et::sessionEndpoint(to, et::EndpointShape::Pre);
    case EndpointKind::Trim:
        return et::sessionEndpoint(to, et::EndpointShape::Trim);
    case EndpointKind::OtherIn:
        for (const auto& channel : session.channels)
            if (channel.id == ChannelId{endpoint.number})
                return et::sessionEndpoint(to, et::EndpointShape::OtherIn,
                                           channelLabel(channel, session.channels, true));
        return et::sessionEndpoint(to, et::EndpointShape::OtherInMissing);
    case EndpointKind::Plugin:
        for (const auto& plugin : session.plugins)
            if (plugin.id.value == endpoint.number)
                return et::sessionEndpoint(to, et::EndpointShape::Plugin, pluginLabel(plugin, session.channels, true));
        return et::sessionEndpoint(to, et::EndpointShape::PluginMissing);
    case EndpointKind::Node:
        return et::sessionEndpoint(to, et::EndpointShape::Node);
    }
    return et::sessionEndpoint(to, et::EndpointShape::Other);
}

/// El id interno de un extremo (para el final del aviso): «pl9», «nd5», «ch2»; vacío si no lleva.
std::string endpointId(const Endpoint& endpoint)
{
    switch (endpoint.kind)
    {
    case EndpointKind::OtherIn:
        return toString(ChannelId{endpoint.number});
    case EndpointKind::Plugin:
        return toString(PluginId{endpoint.number});
    case EndpointKind::Node:
        return "nd" + std::to_string(endpoint.number);
    default:
        return {};
    }
}

/// La incidencia de un elemento de ruteo (envío, nodo o conexión) que no se pudo leer: se descarta, sin nombres de
/// claves. `list` = «sends», «nodes» o «routing».
et::EngineText routingElementText(const Cause& channel, std::string_view list, const ParseError& error)
{
    const auto part = list == "sends"   ? et::SessionPart::Send
                      : list == "nodes" ? et::SessionPart::Node
                                        : et::SessionPart::Connection;
    std::string key;
    if (error.code == "session.missingField")
    {
        const auto args = json::parse(error.args, nullptr, false);
        if (args.is_object())
            key = args.value("field", std::string());
    }
    else
        key = error.pointer.substr(
            error.pointer.find_last_of('/') == std::string::npos ? 0 : error.pointer.find_last_of('/') + 1);
    const bool element = error.code == "session.invalidType" && !key.empty() &&
                         std::all_of(key.begin(), key.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
    return et::sessionRoutingElement(error.code, channel, et::sessionPart(part), et::sessionField(key), element);
}

/// `gainDb` guardado de un canal, un envío o un valor de snapshot. Lo que el editor de sesión no aceptaría por
/// protocolo (por encima de +6 dB, o un número que no cabe en un float) se carga saturado
/// (graph_detail::saturateGainDb) con un aviso `session.gainOutOfRange`: la sesión no se rechaza. `where` dice dónde
/// (el canal o el cue) y `what` qué nivel es (el fader, un envío, un canal de un cue); WS-232: sin ids internos.
float readGainDb(const json& value, const std::string& pointer, const Cause& where, const Cause& what,
                 std::vector<SessionIssue>& issues, const std::string& diag = {})
{
    const double saved = asNumber(value, pointer);
    const auto gain = graph_detail::saturateGainDb(saved);
    if (gain.saturated)
    {
        const bool above = saved > static_cast<double>(graph_detail::kMaxGainDb);
        const auto text = above ? et::sessionGainAbove(where, what, saved, graph_detail::kMaxGainDb, gain.value, diag)
                                : et::sessionGainInvalid(where, what, saved, gain.value, diag);
        issues.push_back(issueOf(IssueSeverity::Warning, "session.gainOutOfRange", text, pointer));
    }
    return gain.value;
}
// --- fin WS-188 ---

// --- WS-211 (ADR-0017) ---
/// WS-229 (b): una ganancia de entrada guardada POR ENCIMA del tope nuevo (+12 dB; la beta.20 llegaba a +24) que hay
/// que avisar: canal (nombre guardado o id), cantidad y su puntero.
struct ClampedInputGain
{
    std::string channel;
    double amountDb = 0.0;
    std::string pointer;
};

/// Ganancia de entrada guardada en un canal (`key` = "inputGainDb"; WS-215 retiró "chainOutGainDb"). Fuera
/// de [−24, +12] dB, o un número que no cabe en un float, se carga saturada (graph_detail::saturateStageGainDb): la
/// sesión no se rechaza. Por debajo del mínimo (o NaN) avisa con `session.gainOutOfRange`, uno por valor, como el
/// fader; por ENCIMA del tope se anota en `clamped` y parseSession da UN solo aviso `session.inputGainClamped` con
/// todos los canales (WS-229 b). Un valor que no es un número sí rechaza la sesión, como `gainDb`.
float readStageGainDb(const json& value, const std::string& pointer, const Cause& where, const std::string& channelName,
                      std::vector<SessionIssue>& issues, std::vector<ClampedInputGain>& clamped)
{
    const double saved = asNumber(value, pointer);
    const auto gain = graph_detail::saturateStageGainDb(saved);
    if (gain.saturated && (saved > static_cast<double>(graph_detail::kStageGainMaxDb)))
    {
        clamped.push_back({channelName, saved, pointer});
        return gain.value;
    }
    if (gain.saturated)
        issues.push_back(issueOf(IssueSeverity::Warning, "session.gainOutOfRange",
                                 std::isnan(saved)
                                     ? et::sessionGainInputNotNumber(where, gain.value)
                                     : et::sessionGainInputRange(where, saved, graph_detail::kStageGainMinDb,
                                                                 graph_detail::kStageGainMaxDb, gain.value),
                                 pointer));
    return gain.value;
}
// --- fin WS-211 ---

// --- WS-215 ---
/// Un "chainOutGainDb" guardado (beta.17 o beta.18) que hay que avisar: canal (nombre guardado o id), cantidad en dB y
/// su puntero.
struct RetiredChainOutGain
{
    std::string channel;
    double amountDb = 0.0;
    std::string pointer;
};

/// Cantidad del aviso para un "chainOutGainDb" guardado. nullopt si no hay nada que avisar: 0 dB (no cambiaba nada) o
/// un valor que no es un número finito (tampoco sonaba). En los dos casos la clave también se descarta.
std::optional<double> retiredChainOutGainAmount(const json& value)
{
    if (!value.is_number())
        return std::nullopt;
    const double db = value.get<double>();
    if (!std::isfinite(db) || db == 0.0)
        return std::nullopt;
    return db;
}

/// UN aviso `session.chainOutGainRetired` por sesión con todos los canales afectados (la interfaz enseña un aviso
/// flotante cada vez: con uno por canal sólo se vería el último). Un canal: «Voz: la ganancia de salida de la cadena
/// (−3,0 dB) ya no existe y no se aplica. Ajusta el fader si hace falta; al guardar la sesión, este aviso desaparece.»
/// Varios: «Voz (−3,0 dB), Bajo (+2,0 dB): la ganancia de salida de la cadena ya no existe y no se aplica. …».
SessionIssue retiredChainOutGainIssue(const std::vector<RetiredChainOutGain>& retired)
{
    std::vector<et::ChannelAmount> channels;
    for (const auto& r : retired)
        channels.push_back({r.channel, r.amountDb});
    return issueOf(IssueSeverity::Warning, "session.chainOutGainRetired", et::sessionChainOutGainRetired(channels),
                   retired.size() == 1 ? retired[0].pointer : std::string("/channels"));
}
// --- fin WS-215 ---

// --- WS-229 (b) ---
/// UN aviso `session.inputGainClamped` por sesión con todos los canales cuya ganancia de entrada guardada pasaba del
/// tope nuevo (+12 dB; la beta.20 llegaba a +24) y se carga en +12. Un canal: «Voz (+18,0 dB): la ganancia de entrada
/// llega ahora hasta +12 dB; se carga en +12 dB. Al guardar la sesión queda así y este aviso desaparece.» Varios: «Voz
/// (+18,0 dB), Bajo (+24,0 dB): …».
SessionIssue clampedInputGainIssue(const std::vector<ClampedInputGain>& clamped)
{
    std::vector<et::ChannelAmount> channels;
    for (const auto& c : clamped)
        channels.push_back({c.channel, c.amountDb});
    return issueOf(IssueSeverity::Warning, "session.inputGainClamped",
                   et::sessionInputGainClamped(channels, shortNumber(graph_detail::kStageGainMaxDb)),
                   clamped.size() == 1 ? clamped[0].pointer : std::string("/channels"));
}
// --- fin WS-229 (b) ---

template <typename Id, typename Parser>
Id asId(const json& value, const std::string& pointer, Parser parser, const char* example)
{
    const auto text = asString(value, pointer);
    if (const auto id = parser(text))
        return *id;
    fail("session.invalidId", et::sessionInvalidId(et::IdKind::Generic, text, example), pointer);
}

UnknownKeys collectUnknown(const json& object, const std::set<std::string, std::less<>>& known)
{
    json extra = json::object();
    for (auto it = object.begin(); it != object.end(); ++it)
        if (!known.contains(it.key()))
            extra[it.key()] = it.value();
    return extra.empty() ? UnknownKeys{} : extra.dump();
}

ChannelModel readChannel(const json& value, const std::string& pointer, std::size_t index,
                         std::vector<SessionIssue>& issues, std::vector<RetiredChainOutGain>& retired,
                         std::vector<ClampedInputGain>& clamped)
{
    const auto& object = asObject(value, pointer);
    ChannelModel channel;
    channel.id = asId<ChannelId>(requireKey(object, "id", pointer), child(pointer, "id"), parseChannelId, "ch1");
    channel.name = asString(requireKey(object, "name", pointer), child(pointer, "name"));
    if (const auto* v = optionalKey(object, "color"))
        channel.color = asString(*v, child(pointer, "color"));
    for (const char* key : {"in", "out"})
    {
        auto& target = std::string_view(key) == "in" ? channel.in : channel.out;
        if (const auto* v = optionalKey(object, key))
        {
            const auto& list = asArray(*v, child(pointer, key));
            for (std::size_t i = 0; i < list.size(); ++i)
            {
                const int port = asInt(list[i], child(child(pointer, key), i));
                if (port < 1)
                    fail("session.outOfRange", et::sessionOutOfRange(et::OutOfRange::Ports),
                         child(child(pointer, key), i));
                target.push_back(port);
            }
        }
    }
    if (const auto* v = optionalKey(object, "gainDb"))
        channel.gainDb = readGainDb(*v, child(pointer, "gainDb"), channelLabel(index + 1, channel.name),
                                    et::sessionPartFaderLevel(), issues);
    if (const auto* v = optionalKey(object, "mute"))
        channel.mute = asBool(*v, child(pointer, "mute"));
    // WS-211: ganancia de entrada (sin la clave, 0 dB).
    if (const auto* v = optionalKey(object, "inputGainDb"))
        channel.inputGainDb =
            readStageGainDb(*v, child(pointer, "inputGainDb"), channelLabel(index + 1, channel.name),
                            channel.name.empty() ? toString(channel.id) : channel.name, issues, clamped);
    // WS-215: la ganancia de salida de la cadena ya no existe. Si la sesión la trae distinta de 0 no se aplica (no se
    // pliega en el fader: el envío pre-fader la llevaba) y se avisa, con un solo aviso para toda la sesión (lo junta
    // parseSession). La clave se descarta (es «conocida»): al guardar desaparece y el aviso con ella (decisión del
    // proyecto, 2026-11-17; una beta anterior que abra la sesión guardada verá 0 dB).
    if (const auto* v = optionalKey(object, "chainOutGainDb"))
        if (const auto amount = retiredChainOutGainAmount(*v))
            retired.push_back({channel.name.empty() ? toString(channel.id) : channel.name, *amount,
                               child(pointer, "chainOutGainDb")});
    if (const auto* v = optionalKey(object, "chain"))
    {
        const auto& list = asArray(*v, child(pointer, "chain"));
        for (std::size_t i = 0; i < list.size(); ++i)
            channel.chain.push_back(asId<PluginId>(list[i], child(child(pointer, "chain"), i), parsePluginId, "pl1"));
    }
    // Canal bus (WS-024): `kind` y `busWidth`; un bus no tiene `in`.
    bool keepKind = false;   // WS-195: `kind` de una versión posterior
    bool keepOutBus = false; // WS-195: `outBus` con un texto que no es un canal
    if (const auto* v = optionalKey(object, "kind"))
    {
        const auto kind = asString(*v, child(pointer, "kind"));
        if (kind == "bus")
            channel.kind = ChannelKind::Bus;
        else if (kind != "input")
        {
            // WS-195: el texto desconocido se conserva (clave desconocida `kind`) y el canal actúa como de entrada.
            keepKind = true;
            issues.push_back(issueOf(
                IssueSeverity::Warning, "session.unknownChannelKind",
                et::sessionChannelIssue(et::ChannelIssue::UnknownKind, channelLabel(index + 1, channel.name), kind),
                child(pointer, "kind")));
        }
    }
    if (const auto* v = optionalKey(object, "busWidth"))
    {
        const int width = asInt(*v, child(pointer, "busWidth"));
        if (width == 1 || width == 2)
            channel.busWidth = width;
        else
            issues.push_back(issueOf(
                IssueSeverity::Warning, "session.invalidBusWidth",
                et::sessionChannelIssue(et::ChannelIssue::InvalidBusWidth, channelLabel(index + 1, channel.name)),
                child(pointer, "busWidth")));
    }
    if (channel.kind == ChannelKind::Bus && !channel.in.empty())
    {
        issues.push_back(
            issueOf(IssueSeverity::Warning, "session.busHasInput",
                    et::sessionChannelIssue(et::ChannelIssue::BusHasInput, channelLabel(index + 1, channel.name)),
                    child(pointer, "in")));
        channel.in.clear();
    }
    std::set<std::string, std::less<>> known{"id",     "name", "color", "kind",  "busWidth", "in",      "out",
                                             "gainDb", "mute", "chain", "sends", "nodes",    "routing", "outBus"};
    if (keepKind)
    {
        // WS-195 (e): de un canal de `kind` desconocido se conservan también un `in` vacío explícito y su `busWidth`
        // (la parte b los perdía al guardar: `in` sólo se escribe si no está vacío, `busWidth` sólo en un bus).
        known.erase("kind");
        known.erase("busWidth");
        if (const auto* in = optionalKey(object, "in"); in != nullptr && in->is_array() && in->empty())
            known.erase("in");
    }
    known.insert(
        {"inputGainDb", "chainOutGainDb"}); // WS-211; WS-215: "chainOutGainDb" se lee para avisar y se descarta
    // --- WS-164: papel del bus y salida a bus. Nada de esto impide cargar: lo que no vale se avisa y se ignora. ---
    if (const auto* v = optionalKey(object, "busRole"))
    {
        const std::string role = v->is_string() ? v->get<std::string>() : std::string();
        if (role == "group" || role == "fx")
        {
            known.insert("busRole");
            if (role == "group" && channel.kind != ChannelKind::Bus)
                issues.push_back(issueOf(
                    IssueSeverity::Warning, "session.invalidBusRole",
                    et::sessionChannelIssue(et::ChannelIssue::InvalidBusRole, channelLabel(index + 1, channel.name)),
                    child(pointer, "busRole")));
            else if (role == "group")
                channel.busRole = BusRole::Group;
        }
        else // valor de una versión futura: se conserva tal cual (clave desconocida) y el bus queda como de efecto
            issues.push_back(
                issueOf(IssueSeverity::Warning, "session.unknownBusRole",
                        et::sessionChannelIssue(et::ChannelIssue::UnknownBusRole, channelLabel(index + 1, channel.name),
                                                v->is_string() ? v->get<std::string>() : v->dump()),
                        child(pointer, "busRole")));
    }
    if (const auto* v = optionalKey(object, "outBus"))
    {
        // La validación (que exista, que sea un bus, que no sea el propio canal) va en readChannelRouting(), con todos
        // los canales ya leídos.
        const auto target = v->is_string() ? parseChannelId(v->get<std::string>()) : std::optional<ChannelId>{};
        if (target)
            channel.outBus = *target;
        else if (v->is_string())
        {
            // WS-195: un texto que no es `chN` es de una versión posterior: sin salida a bus, pero se conserva tal
            // cual.
            keepOutBus = true;
            issues.push_back({IssueSeverity::Info, "session.foreignKept",
                              "outBus " + v->dump() + " no es un canal de esta versión; se conserva tal cual.",
                              child(pointer, "outBus")});
        }
        else
            issues.push_back(
                issueOf(IssueSeverity::Warning, "session.invalidRouting",
                        et::sessionChannelIssue(et::ChannelIssue::InvalidOutBus, channelLabel(index + 1, channel.name)),
                        child(pointer, "outBus")));
    }
    // --- fin WS-164 ---
    if (keepOutBus)
        known.erase("outBus");
    channel.unknown = collectUnknown(object, known);
    return channel;
}

std::uint32_t parseHostNumber(const json& object, const std::string& pointer)
{
    const auto idText = asString(requireKey(object, "id", pointer), child(pointer, "id"));
    const auto id = parseHostNodeId(idText);
    if (!id)
        fail("session.invalidId", et::sessionInvalidId(et::IdKind::Node, idText), child(pointer, "id"));
    return id->value;
}

/// Lee un elemento de `sends[]`; lanza ParseError si no es legible. WS-188: un `gainDb` fuera de rango se satura y
/// avisa en `issues`.
SendModel readSend(const json& value, const std::string& pointer, const Cause& where, std::vector<SessionIssue>& issues)
{
    const auto& object = asObject(value, pointer);
    SendModel send;
    send.id = NodeId{parseHostNumber(object, pointer)};
    const auto target = asString(requireKey(object, "to", pointer), child(pointer, "to"));
    constexpr std::string_view suffix = ":sidechain";
    const std::string_view view = target;
    if (const auto bus = parseChannelId(target))
        send.toBus = *bus;
    else if (view.size() > suffix.size() && view.substr(view.size() - suffix.size()) == suffix &&
             parsePluginId(view.substr(0, view.size() - suffix.size())))
        send.toSidechain = *parsePluginId(view.substr(0, view.size() - suffix.size()));
    else
        fail("session.invalidSendTarget",
             et::EngineText{"destino de envío no válido \"" + target + "\" (ch4 o pl9:sidechain)", {}},
             child(pointer, "to"));
    if (const auto* v = optionalKey(object, "pre"))
        send.pre = asBool(*v, child(pointer, "pre"));
    if (const auto* v = optionalKey(object, "gainDb"))
        send.gainDb = readGainDb(*v, child(pointer, "gainDb"), where, et::sessionPartSendLevel(), issues,
                                 hostNodeToString(send.id));
    if (const auto* v = optionalKey(object, "mute"))
        send.mute = asBool(*v, child(pointer, "mute"));
    // WS-164: toma intermedia. Ilegible -> aviso y toma clásica (el envío no se pierde). "pre"/"trim" son la toma
    // clásica: se normalizan a `pre` sin `from`. Que la toma sea del propio canal lo comprueba readChannelRouting().
    if (const auto* v = optionalKey(object, "from"))
    {
        const auto endpoint = v->is_string() ? parseEndpoint(v->get<std::string>()) : std::optional<Endpoint>{};
        if (!endpoint && v->is_string())
            // WS-195 (d): un texto que no se reconoce es de una versión posterior: toma clásica, pero se conserva tal
            // cual (como clave desconocida del envío; lo recoge readChannelRouting).
            issues.push_back({IssueSeverity::Info, "session.foreignKept",
                              "La toma " + v->dump() + " del envío " + hostNodeToString(send.id) +
                                  " no es de esta versión; el envío sale de su toma clásica y el texto se conserva.",
                              child(pointer, "from")});
        else if (!endpoint)
            issues.push_back(issueOf(IssueSeverity::Warning, "session.invalidRouting",
                                     et::sessionInvalidSendTap(where, v->dump(), hostNodeToString(send.id)),
                                     child(pointer, "from")));
        else if (endpoint->kind == EndpointKind::Pre || endpoint->kind == EndpointKind::Trim)
            send.pre = endpoint->kind == EndpointKind::Pre;
        else
            send.from = *endpoint;
    }
    return send;
}

HostNodeModel readHostNode(const json& value, const std::string& pointer)
{
    const auto& object = asObject(value, pointer);
    HostNodeModel node;
    node.id = NodeId{parseHostNumber(object, pointer)};
    const auto kind = asString(requireKey(object, "kind", pointer), child(pointer, "kind"));
    if (kind == "sum")
        node.kind = HostNodeKind::Sum;
    else if (kind == "send")
        node.kind = HostNodeKind::Send;
    else
        fail("session.invalidNodeKind", et::EngineText{"tipo de nodo no válido \"" + kind + "\" (sum o send)", {}},
             child(pointer, "kind"));
    return node;
}

ConnectionModel readConnection(const json& value, const std::string& pointer)
{
    const auto& object = asObject(value, pointer);
    ConnectionModel connection;
    for (const char* key : {"from", "to"})
    {
        const auto text = asString(requireKey(object, key, pointer), child(pointer, key));
        const auto endpoint = parseEndpoint(text);
        if (!endpoint)
            fail("session.invalidEndpoint", et::EngineText{"extremo de conexión no válido \"" + text + "\"", {}},
                 child(pointer, key));
        (std::string_view(key) == "from" ? connection.from : connection.to) = *endpoint;
    }
    if (const auto* v = optionalKey(object, "port"))
    {
        const auto port = asString(*v, child(pointer, "port"));
        if (port == "sidechain")
            connection.port = InputPort::Sidechain;
        else if (port != "main")
            fail("session.invalidPort", et::EngineText{"puerto no válido \"" + port + "\" (main o sidechain)", {}},
                 child(pointer, "port"));
    }
    return connection;
}

/// Lee y valida `sends`, `nodes` y `routing` de un canal ya leído (WS-024). Lo inválido se descarta con un aviso y el
/// resto de la sesión carga. `usedNodes` recoge los números "nd" de toda la sesión para detectar duplicados.
void readChannelRouting(const json& channelJson, const std::string& pointer, ChannelModel& channel,
                        const SessionModel& session, std::set<std::uint32_t>& usedNodes,
                        std::vector<SessionIssue>& issues)
{
    const auto warn = [&](std::string code, const et::EngineText& text, std::string at)
    { issues.push_back(issueOf(IssueSeverity::Warning, std::move(code), text, std::move(at))); };
    const auto findChannel = [&](ChannelId id) -> const ChannelModel*
    {
        for (const auto& c : session.channels)
            if (c.id == id)
                return &c;
        return nullptr;
    };
    const auto findPlugin = [&](PluginId id) -> const PluginModel*
    {
        for (const auto& p : session.plugins)
            if (p.id == id)
                return &p;
        return nullptr;
    };
    // ¿Se puede conectar una key al plugin? Sin dato (`sidechainChannels` ausente) se acepta.
    const auto hasKeyPort = [&](const PluginModel& p) { return !p.sidechainChannels || *p.sidechainChannels > 0; };

    // WS-195 (e): manejadores de piezas DESCONOCIDAS por lista (`nodes`, `sends`, `routing`). Devuelve true si el
    // elemento es de una versión posterior: ya se guardó tal cual, fuera del modelo vivo, y la lectura sigue con el
    // siguiente.
    std::map<std::string, std::function<bool(const json&, const std::string&)>, std::less<>> foreignPieceOf;
    // WS-232: «Canal 2 · Guitarra» (una pieza que el cliente traduce).
    const Cause me = channelLabel(channel, session.channels);
    const auto readList = [&](const char* key, auto reader, auto accept)
    {
        const auto* list = optionalKey(channelJson, key);
        if (list == nullptr)
            return;
        const auto listPointer = child(pointer, key);
        if (!list->is_array())
        {
            warn("session.invalidRouting",
                 et::sessionChannelIssue(std::string_view(key) == "sends"   ? et::ChannelIssue::InvalidSends
                                         : std::string_view(key) == "nodes" ? et::ChannelIssue::InvalidNodes
                                                                            : et::ChannelIssue::InvalidRouting,
                                         me),
                 listPointer);
            return;
        }
        for (std::size_t i = 0; i < list->size(); ++i)
        {
            const auto at = child(listPointer, i);
            if (const auto handler = foreignPieceOf.find(std::string_view(key));
                handler != foreignPieceOf.end() && handler->second((*list)[i], at))
                continue;
            try
            {
                accept(reader((*list)[i], at), at, (*list)[i]);
            }
            catch (const ParseError& e)
            {
                warn(e.code, routingElementText(me, key, e), e.pointer);
            }
        }
    };
    const auto claimNode = [&](NodeId id, const std::string& at)
    {
        if (usedNodes.insert(nodeNumber(id)).second)
            return true;
        warn("session.duplicateNode",
             et::sessionDuplicateNode(at.find("/sends/") != std::string::npos, me, hostNodeToString(id)), at);
        return false;
    };

    // WS-195 (e): aviso informativo de una pieza desconocida conservada, y los nodos desconocidos de ESTE canal (sus
    // ids quedan reservados en `usedNodes`).
    const auto keptInfo = [&](std::string message, std::string at)
    { issues.push_back({IssueSeverity::Info, "session.foreignKept", std::move(message), std::move(at)}); };
    std::set<std::uint32_t> foreignNodeIds;
    // El id "ndN" legible de un elemento; nullopt si no es un objeto con `id` texto legible.
    const auto hostIdOf = [](const json& item) -> std::optional<NodeId>
    {
        if (!item.is_object())
            return std::nullopt;
        const auto* id = optionalKey(item, "id");
        if (id == nullptr || !id->is_string())
            return std::nullopt;
        return parseHostNodeId(id->get<std::string>());
    };
    // WS-195 (d): las claves desconocidas de cada elemento van en `channel.foreign.keys`, por identidad (no dentro de
    // SendModel/HostNodeModel/ConnectionModel: applyStrip rehace esas listas).
    const auto keepKeys = [&](const std::string& key, const json& item, const std::set<std::string, std::less<>>& known)
    {
        if (auto unknown = collectUnknown(item, known); !unknown.empty())
            channel.foreign.keys.emplace(key, std::move(unknown));
    };
    foreignPieceOf["nodes"] = [&](const json& item, const std::string& at)
    {
        // Un nodo de un tipo que esta versión no conoce (`kind` texto distinto de sum y send), con id legible.
        const auto id = hostIdOf(item);
        const auto* kind = id ? optionalKey(item, "kind") : nullptr;
        if (!id || kind == nullptr || !kind->is_string() || kind->get<std::string>() == "sum" ||
            kind->get<std::string>() == "send")
            return false;
        if (!claimNode(*id, at)) // id repetido: inválido, avisado y descartado
            return true;
        channel.foreign.nodes.push_back(item.dump());
        foreignNodeIds.insert(nodeNumber(*id));
        keptInfo("El nodo " + hostNodeToString(*id) + " es de un tipo que esta versión no conoce (" + kind->dump() +
                     "); no se usa y se conserva tal cual.",
                 at);
        return true;
    };
    readList("nodes", readHostNode,
             [&](const HostNodeModel& node, const std::string& at, const json& item)
             {
                 if (claimNode(node.id, at))
                 {
                     channel.nodes.push_back(node);
                     keepKeys(hostNodeToString(node.id), item, {"id", "kind"});
                 }
             });
    // --- WS-164: salida a bus. Debe ser OTRO canal de la sesión y un bus; si no, aviso y el canal sale sólo por `out`.
    if (channel.outBus.isValid())
    {
        const auto* bus = findChannel(channel.outBus);
        if (bus == nullptr || bus->kind != ChannelKind::Bus || channel.outBus == channel.id)
        {
            warn("session.danglingReference",
                 channel.outBus == channel.id ? et::sessionDangling(et::Dangling::OutBusSelf, me, {}, {})
                 : bus == nullptr
                     ? et::sessionDangling(et::Dangling::OutBusMissing, me, {}, toString(channel.outBus))
                     : et::sessionDangling(et::Dangling::OutBusNotBus, me, channelLabel(*bus, session.channels), {}),
                 child(pointer, "outBus"));
            channel.outBus = ChannelId{};
        }
    }
    // Toma de un envío: la entrada, un plugin de la cadena o un nodo Sum del PROPIO canal. Si no, la toma clásica.
    const auto validTap = [&](const Endpoint& from)
    {
        switch (from.kind)
        {
        case EndpointKind::In:
            return true;
        case EndpointKind::OtherIn:
            return from.number == channel.id.value; // "chN.in" del propio canal es su entrada
        case EndpointKind::Plugin:
            return std::any_of(channel.chain.begin(), channel.chain.end(),
                               [&](PluginId id) { return id.value == from.number; }) &&
                   findPlugin(PluginId{from.number}) != nullptr;
        case EndpointKind::Node:
            return std::any_of(channel.nodes.begin(), channel.nodes.end(), [&](const HostNodeModel& n)
                               { return nodeNumber(n.id) == from.number && n.kind == HostNodeKind::Sum; });
        case EndpointKind::Pre:
        case EndpointKind::Trim:
            return false; // readSend() ya los normalizó
        }
        return false;
    };
    // --- fin WS-164 ---
    const auto readSendWarning = [&](const json& item, const std::string& at)
    { return readSend(item, at, me, issues); };
    foreignPieceOf["sends"] = [&](const json& item, const std::string& at)
    {
        // Un envío cuyo destino `to` es un texto sin forma `chN` ni `plN:sidechain`, con id legible.
        const auto id = hostIdOf(item);
        const auto* to = id ? optionalKey(item, "to") : nullptr;
        if (!id || to == nullptr || !to->is_string())
            return false;
        const auto text = to->get<std::string>();
        constexpr std::string_view suffix = ":sidechain";
        const std::string_view view = text;
        const bool known = parseChannelId(text).has_value() ||
                           (view.size() > suffix.size() && view.substr(view.size() - suffix.size()) == suffix &&
                            parsePluginId(view.substr(0, view.size() - suffix.size())).has_value());
        if (known)
            return false;
        if (!claimNode(*id, at))
            return true;
        channel.foreign.sends.push_back(item.dump());
        foreignNodeIds.insert(nodeNumber(*id));
        keptInfo("El envío " + hostNodeToString(*id) + " va a " + to->dump() +
                     ", un destino que esta versión no conoce; no se usa y se conserva tal cual.",
                 at);
        return true;
    };
    readList(
        "sends", readSendWarning,
        [&](SendModel send, const std::string& at, const json& item)
        {
            if (send.from && send.from->kind == EndpointKind::Node && foreignNodeIds.contains(send.from->number))
            {
                // WS-195 (e): la toma es un nodo desconocido de este canal: el envío sale de su toma clásica y el texto
                // se conserva como clave desconocida (se reescribe tal cual si el ruteo del canal no cambia).
                keptInfo("La toma " + endpointToString(*send.from) + " del envío " + hostNodeToString(send.id) +
                             " es un nodo desconocido de este canal; el envío sale de su toma clásica y el texto se "
                             "conserva.",
                         child(at, "from"));
                send.from.reset();
            }
            else if (send.from && !validTap(*send.from)) // WS-164
            {
                warn("session.danglingReference",
                     et::sessionDangling(et::Dangling::SendTap, me, endpointPiece(false, *send.from, session),
                                         joinIds({hostNodeToString(send.id), endpointId(*send.from)})),
                     child(at, "from"));
                send.from.reset();
            }
            else if (send.from && send.from->kind == EndpointKind::OtherIn)
                send.from = Endpoint{EndpointKind::In, 0};
            if (send.toSidechain.isValid())
            {
                const auto* target = findPlugin(send.toSidechain);
                if (target == nullptr)
                    return warn("session.danglingReference",
                                et::sessionDangling(et::Dangling::SendKeyMissing, me, {},
                                                    joinIds({hostNodeToString(send.id), toString(send.toSidechain)})),
                                child(at, "to"));
                if (!hasKeyPort(*target))
                    return warn("session.sidechainPort",
                                et::sessionSidechainPort(et::SidechainProblem::Send, me,
                                                         ofPlugin(*target, session.channels),
                                                         hostNodeToString(send.id)),
                                child(at, "to"));
            }
            else
            {
                const auto* bus = findChannel(send.toBus);
                if (bus == nullptr || bus->kind != ChannelKind::Bus)
                    return warn("session.danglingReference",
                                bus == nullptr
                                    ? et::sessionDangling(et::Dangling::SendBusMissing, me, {},
                                                          joinIds({hostNodeToString(send.id), toString(send.toBus)}))
                                    : et::sessionDangling(et::Dangling::SendNotBus, me,
                                                          channelLabel(*bus, session.channels),
                                                          hostNodeToString(send.id)),
                                child(at, "to"));
            }
            if (claimNode(send.id, at))
            {
                channel.sends.push_back(send);
                std::set<std::string, std::less<>> known{"id", "to", "from", "pre", "gainDb", "mute"};
                // Un `from` de texto ilegible (readSend lo avisó como Info) se conserva con las claves
                // desconocidas.
                if (const auto* from = optionalKey(item, "from"); from && from->is_string())
                {
                    const auto endpoint = parseEndpoint(from->get<std::string>());
                    if (!endpoint ||
                        (endpoint->kind == EndpointKind::Node && foreignNodeIds.contains(endpoint->number)))
                        known.erase("from"); // WS-195 (e): una toma desconocida o de un nodo desconocido se conserva
                }
                keepKeys(hostNodeToString(send.id), item, known);
            }
        });
    foreignPieceOf["routing"] = [&](const json& item, const std::string& at)
    {
        // Una conexión con un extremo que `parseEndpoint` no reconoce, un puerto distinto de main y sidechain, o un
        // extremo que es un nodo desconocido de este canal. Sin `from`/`to` texto no es desconocida sino inválida.
        if (!item.is_object())
            return false;
        const auto* from = optionalKey(item, "from");
        const auto* to = optionalKey(item, "to");
        if (from == nullptr || to == nullptr || !from->is_string() || !to->is_string())
            return false;
        const auto fromEndpoint = parseEndpoint(from->get<std::string>());
        const auto toEndpoint = parseEndpoint(to->get<std::string>());
        bool foreign = !fromEndpoint || !toEndpoint;
        if (const auto* port = optionalKey(item, "port"); port != nullptr && port->is_string())
            foreign = foreign || (port->get<std::string>() != "main" && port->get<std::string>() != "sidechain");
        for (const auto& endpoint : {fromEndpoint, toEndpoint})
            if (endpoint && endpoint->kind == EndpointKind::Node && foreignNodeIds.contains(endpoint->number))
                foreign = true;
        if (!foreign)
            return false;
        channel.foreign.routing.push_back(item.dump());
        keptInfo("La conexión " + from->dump() + " -> " + to->dump() +
                     " usa algo que esta versión no conoce; no se usa y se conserva tal cual.",
                 at);
        return true;
    };
    readList("routing", readConnection,
             [&](const ConnectionModel& c, const std::string& at, const json& item)
             {
                 const auto nodeKnown = [&](const Endpoint& e)
                 {
                     return std::any_of(channel.nodes.begin(), channel.nodes.end(),
                                        [&](const HostNodeModel& n) { return nodeNumber(n.id) == e.number; });
                 };
                 for (const auto* e : {&c.from, &c.to})
                 {
                     const auto side = child(at, e == &c.from ? "from" : "to");
                     if (e->kind == EndpointKind::Plugin && findPlugin(PluginId{e->number}) == nullptr)
                         return warn(
                             "session.danglingReference",
                             et::sessionDangling(et::Dangling::ConnectionPlugin, me, {}, toString(PluginId{e->number})),
                             side);
                     if (e->kind == EndpointKind::OtherIn && findChannel(ChannelId{e->number}) == nullptr)
                         return warn("session.danglingReference",
                                     et::sessionDangling(et::Dangling::ConnectionChannel, me, {},
                                                         toString(ChannelId{e->number})),
                                     side);
                     if (e->kind == EndpointKind::Node && !nodeKnown(*e))
                         return warn("session.danglingReference",
                                     et::sessionDangling(et::Dangling::ConnectionNode, me, {}, endpointId(*e)), side);
                 }
                 const bool fromOk = c.from.kind == EndpointKind::In || c.from.kind == EndpointKind::OtherIn ||
                                     c.from.kind == EndpointKind::Plugin || c.from.kind == EndpointKind::Node;
                 const bool toOk = c.to.kind == EndpointKind::Pre || c.to.kind == EndpointKind::Plugin ||
                                   c.to.kind == EndpointKind::Node;
                 if (!fromOk || !toOk)
                     return warn("session.invalidConnection",
                                 et::sessionInvalidConnection(me, endpointPiece(false, c.from, session),
                                                              endpointPiece(true, c.to, session)),
                                 at);
                 if (c.port == InputPort::Sidechain)
                 {
                     if (c.to.kind != EndpointKind::Plugin)
                         return warn("session.sidechainPort",
                                     et::sessionSidechainPort(et::SidechainProblem::ConnectionNotPlugin, me, {}, {}),
                                     child(at, "port"));
                     const auto* target = findPlugin(PluginId{c.to.number});
                     if (target != nullptr && !hasKeyPort(*target))
                         return warn("session.sidechainPort",
                                     et::sessionSidechainPort(et::SidechainProblem::Connection, me,
                                                              ofPlugin(*target, session.channels), {}),
                                     child(at, "port"));
                 }
                 channel.routing.push_back(c);
                 keepKeys(connectionKey(c), item, {"from", "to", "port"});
             });
}

// --- WS-164 ---
/// Grafo de la sesión entera (todos los canales activos, sin límites de edición) para buscar ciclos al cargar.
GraphDescription describeSession(const SessionModel& session)
{
    RackLayout rack;
    for (const auto& channel : session.channels)
        rack.channels.push_back(toStripDescription(channel, session));
    return describeRack(rack);
}

/// ¿Se llega de `from` a `to` siguiendo las conexiones de `graph`? (recorrido con vistos, sin recursión)
bool reaches(const GraphDescription& graph, NodeId from, NodeId to)
{
    std::map<std::uint32_t, std::vector<std::uint32_t>> next;
    for (const auto& c : graph.connections)
        next[c.from.value].push_back(c.to.value);
    std::set<std::uint32_t> seen{from.value};
    std::vector<std::uint32_t> stack{from.value};
    while (!stack.empty())
    {
        const auto node = stack.back();
        stack.pop_back();
        if (node == to.value)
            return true;
        if (const auto it = next.find(node); it != next.end())
            for (const auto target : it->second)
                if (seen.insert(target).second)
                    stack.push_back(target);
    }
    return false;
}

/// ¿Ya se leyó el canal `id`? (para decidir si un aviso lleva su id).
bool findChannelById(const std::vector<ChannelModel>& channels, ChannelId id)
{
    return std::any_of(channels.begin(), channels.end(), [&](const ChannelModel& c) { return c.id == id; });
}

/// Una sesión editada a mano puede cerrar un bucle con una salida a bus (Bus A sale a B y B sale a A) o con una toma
/// (Reverb envía a sí misma desde su propio plugin). Se vacían con aviso `session.routingCycle` primero los `outBus`
/// cuya conexión trim -> entrada del bus está en un ciclo y, si aún queda alguno, las tomas cuya conexión toma -> Send
/// está en un ciclo (el envío vuelve a su toma clásica). Un ciclo que no pasa por ninguna de las dos (p. ej. un bus que
/// se envía a sí mismo) ya existía antes de WS-164 y no se toca: lo rechaza el motor al compilar ese canal.
void breakRoutingCycles(SessionModel& session, std::vector<SessionIssue>& issues)
{
    GraphDescription graph = describeSession(session);
    if (!hasCycle(graph))
        return;
    std::vector<std::size_t> loopedOutputs;
    for (std::size_t c = 0; c < session.channels.size(); ++c)
    {
        const auto& channel = session.channels[c];
        if (channel.outBus.isValid() && reaches(graph, makeNodeId(NodeSpace::ChannelInput, channel.outBus.value),
                                                makeNodeId(NodeSpace::ChannelTrim, channel.id.value)))
            loopedOutputs.push_back(c);
    }
    for (const auto c : loopedOutputs)
    {
        auto& channel = session.channels[c];
        issues.push_back(
            issueOf(IssueSeverity::Warning, "session.routingCycle",
                    et::sessionRoutingCycleOutBus(
                        channelLabel(channel, session.channels), channelLabelOf(channel.outBus, session.channels),
                        findChannelById(session.channels, channel.outBus) ? std::string() : toString(channel.outBus)),
                    child(child("/channels", c), "outBus")));
        channel.outBus = ChannelId{};
    }
    graph = describeSession(session);
    if (!hasCycle(graph))
        return;
    for (std::size_t c = 0; c < session.channels.size(); ++c)
    {
        auto& channel = session.channels[c];
        const ChannelStrip strip = toStripDescription(channel, session);
        for (std::size_t k = 0; k < channel.sends.size(); ++k)
        {
            auto& send = channel.sends[k];
            const NodeId tap = strip.sends[k].tap;
            if (!hasIntermediateTap(send) || !reaches(graph, send.id, tap))
                continue;
            issues.push_back(
                issueOf(IssueSeverity::Warning, "session.routingCycle",
                        et::sessionRoutingCycleSendTap(channelLabel(channel, session.channels),
                                                       endpointPiece(false, *send.from, session),
                                                       joinIds({hostNodeToString(send.id), endpointId(*send.from)})),
                        child(child("/channels", c), "sends")));
            send.from.reset();
        }
    }
}
// --- fin WS-164 ---

/// Lee un plugin. Un sha256 que no cuadra no es un error: se añade un aviso y el plugin queda sin estado.
PluginModel readPlugin(const json& value, const std::string& pointer, std::vector<SessionIssue>& issues,
                       const std::vector<ChannelModel>& channels)
{
    const auto& object = asObject(value, pointer);
    PluginModel plugin;
    plugin.id = asId<PluginId>(requireKey(object, "id", pointer), child(pointer, "id"), parsePluginId, "pl1");
    if (const auto* v = optionalKey(object, "label"))
        plugin.label = asString(*v, child(pointer, "label"));
    if (const auto* v = optionalKey(object, "bypass"))
        plugin.bypass = asBool(*v, child(pointer, "bypass"));

    const auto refPointer = child(pointer, "ref");
    const auto& ref = asObject(requireKey(object, "ref", pointer), refPointer);
    const auto formatText = asString(requireKey(ref, "format", refPointer), child(refPointer, "format"));
    const auto format = parsePluginFormat(formatText);
    if (!format)
        fail("session.unknownFormat", et::sessionUnknownFormat(pluginLabel(plugin, channels), formatText),
             child(refPointer, "format"));
    plugin.ref.format = *format;
    plugin.ref.uid = asString(requireKey(ref, "uid", refPointer), child(refPointer, "uid"));
    plugin.refUnknown = collectUnknown(ref, {"format", "uid", "name", "vendor", "version", "path"}); // WS-195
    for (auto [key, target] : {std::pair<const char*, std::string*>{"name", &plugin.ref.name},
                               {"vendor", &plugin.ref.vendor},
                               {"version", &plugin.ref.version},
                               {"path", &plugin.ref.path}})
        if (const auto* v = optionalKey(ref, key))
            *target = asString(*v, child(refPointer, key));

    if (const auto* v = optionalKey(object, "sidechainChannels"))
    {
        const int width = asInt(*v, child(pointer, "sidechainChannels"));
        if (width < 0 || width > 2)
            fail("session.outOfRange", et::sessionOutOfRange(et::OutOfRange::SidechainChannels),
                 child(pointer, "sidechainChannels"));
        plugin.sidechainChannels = width;
    }

    if (const auto* v = optionalKey(object, "state"))
    {
        const auto statePointer = child(pointer, "state");
        const auto& state = asObject(*v, statePointer);
        PluginState parsed;
        parsed.codec = asString(requireKey(state, "codec", statePointer), child(statePointer, "codec"));
        const auto digest = asString(requireKey(state, "sha256", statePointer), child(statePointer, "sha256"));
        const auto text = asString(requireKey(state, "base64", statePointer), child(statePointer, "base64"));
        auto bytes = sd::base64Decode(text);
        if (!bytes)
        {
            issues.push_back(issueOf(IssueSeverity::Warning, "session.pluginStateEncoding",
                                     et::sessionPluginState(false, pluginLabel(plugin, channels)),
                                     child(statePointer, "base64")));
        }
        else if (sd::sha256Hex(*bytes) != digest)
        {
            issues.push_back(issueOf(IssueSeverity::Warning, "session.pluginStateHash",
                                     et::sessionPluginState(true, pluginLabel(plugin, channels)), statePointer));
        }
        else
        {
            parsed.data = std::move(*bytes);
            plugin.state = std::move(parsed);
        }
    }

    if (const auto* v = optionalKey(object, "params"))
    {
        const auto paramsPointer = child(pointer, "params");
        const auto& list = asArray(*v, paramsPointer);
        for (std::size_t i = 0; i < list.size(); ++i)
        {
            const auto p = child(paramsPointer, i);
            const auto& item = asObject(list[i], p);
            ParamProjection param;
            const auto idText = asString(requireKey(item, "id", p), child(p, "id"));
            const auto id = parseParamId(idText);
            if (!id)
                fail("session.invalidId", et::sessionInvalidId(et::IdKind::Param, idText), child(p, "id"));
            param.id = *id;
            if (const auto* n = optionalKey(item, "name"))
                param.name = asString(*n, child(p, "name"));
            param.value = asFloat(requireKey(item, "value", p), child(p, "value"));
            if (const auto* t = optionalKey(item, "text"))
                param.text = asString(*t, child(p, "text"));
            plugin.params.push_back(std::move(param));
        }
    }
    plugin.unknown = collectUnknown(object, {"id", "label", "bypass", "ref", "sidechainChannels", "state", "params"});
    return plugin;
}

Snapshot readSnapshot(const json& value, const std::string& pointer, std::size_t index,
                      std::vector<SessionIssue>& issues, const std::vector<ChannelModel>& channels)
{
    const auto& object = asObject(value, pointer);
    Snapshot snapshot;
    snapshot.id = asId<SnapshotId>(requireKey(object, "id", pointer), child(pointer, "id"), parseSnapshotId, "sn1");
    if (const auto* v = optionalKey(object, "name"))
        snapshot.name = asString(*v, child(pointer, "name"));
    if (const auto* v = optionalKey(object, "scope"))
    {
        const auto scope = asString(*v, child(pointer, "scope"));
        if (scope != "all")
        {
            snapshot.unknownScope = scope; // WS-192: también "" se conserva al guardar
            issues.push_back(issueOf(IssueSeverity::Warning, "session.unknownScope",
                                     et::sessionCueIssue(et::CueIssue::UnknownScope, cueLabel(index + 1, snapshot)),
                                     child(pointer, "scope")));
        }
    }
    if (const auto* v = optionalKey(object, "color"))
    {
        const auto color = asString(*v, child(pointer, "color"));
        const bool valid =
            color.size() == 7 && color[0] == '#' &&
            std::all_of(color.begin() + 1, color.end(), [](unsigned char c) { return std::isxdigit(c) != 0; });
        if (valid || color.empty())
            snapshot.color = color;
        else
            issues.push_back(issueOf(
                IssueSeverity::Warning, "session.invalidColor",
                et::sessionCueIssue(et::CueIssue::InvalidColor, cueLabel(index + 1, snapshot), shownName(color)),
                child(pointer, "color")));
    }
    if (const auto* v = optionalKey(object, "keyTrigger"))
        snapshot.keyTrigger = asString(*v, child(pointer, "keyTrigger"));
    if (const auto* v = optionalKey(object, "trigger"))
    {
        const auto triggerPointer = child(pointer, "trigger");
        const auto& trigger = asObject(*v, triggerPointer);
        if (const auto* m = optionalKey(trigger, "midi"))
        {
            const auto midiPointer = child(triggerPointer, "midi");
            const auto& midi = asObject(*m, midiPointer);
            std::string midiType = "programChange";
            if (const auto* ty = optionalKey(midi, "type"))
                midiType = asString(*ty, child(midiPointer, "type"));
            if (midiType != "programChange")
            {
                // WS-192: un disparo de otro tipo (de una versión futura) no se interpreta como Program Change, pero se
                // conserva entero para reescribirlo idéntico.
                snapshot.triggerForeignMidi = midi.dump();
                issues.push_back(
                    issueOf(IssueSeverity::Warning, "session.unknownTrigger",
                            et::sessionCueIssue(et::CueIssue::UnknownTrigger, cueLabel(index + 1, snapshot)),
                            child(midiPointer, "type")));
            }
            else
            {
                MidiProgramChange pc;
                pc.channel = asInt(requireKey(midi, "channel", midiPointer), child(midiPointer, "channel"));
                pc.program = asInt(requireKey(midi, "program", midiPointer), child(midiPointer, "program"));
                if (pc.channel < 1 || pc.channel > 16)
                    fail("session.outOfRange", et::sessionOutOfRange(et::OutOfRange::MidiChannel),
                         child(midiPointer, "channel"));
                if (pc.program < 0 || pc.program > 127)
                    fail("session.outOfRange", et::sessionOutOfRange(et::OutOfRange::MidiProgram),
                         child(midiPointer, "program"));
                snapshot.trigger = pc;
                snapshot.triggerMidiUnknown = collectUnknown(midi, {"type", "channel", "program"});
            }
        }
        snapshot.triggerUnknown = collectUnknown(trigger, {"midi"});
    }
    if (const auto* v = optionalKey(object, "channels"))
    {
        const auto channelsPointer = child(pointer, "channels");
        for (auto& [key, item] : asObject(*v, channelsPointer).items())
        {
            const auto p = child(channelsPointer, key);
            const auto id = parseChannelId(key);
            if (!id)
                fail("session.invalidId", et::sessionInvalidId(et::IdKind::Channel, key), p);
            const auto& c = asObject(item, p);
            SnapshotChannel channel;
            channel.channel = *id;
            if (const auto* g = optionalKey(c, "gainDb"))
                channel.gainDb = readGainDb(*g, child(p, "gainDb"), cueLabel(index + 1, snapshot),
                                            et::sessionPartChannelLevel(channelLabelOf(*id, channels)), issues);
            if (const auto* m = optionalKey(c, "mute"))
                channel.mute = asBool(*m, child(p, "mute"));
            channel.unknown = collectUnknown(c, {"gainDb", "mute"});
            snapshot.channels.push_back(std::move(channel));
        }
    }
    if (const auto* v = optionalKey(object, "plugins"))
    {
        const auto pluginsPointer = child(pointer, "plugins");
        for (auto& [key, item] : asObject(*v, pluginsPointer).items())
        {
            const auto p = child(pluginsPointer, key);
            const auto id = parsePluginId(key);
            if (!id)
                fail("session.invalidId", et::sessionInvalidId(et::IdKind::Plugin, key), p);
            const auto& o = asObject(item, p);
            SnapshotPlugin plugin;
            plugin.plugin = *id;
            if (const auto* b = optionalKey(o, "bypass"))
                plugin.bypass = asBool(*b, child(p, "bypass"));
            if (const auto* params = optionalKey(o, "params"))
            {
                const auto paramsPointer = child(p, "params");
                for (auto& [paramKey, paramValue] : asObject(*params, paramsPointer).items())
                {
                    const auto pp = child(paramsPointer, paramKey);
                    const auto paramId = parseParamId(paramKey);
                    if (!paramId)
                        fail("session.invalidId", et::sessionInvalidId(et::IdKind::Param, paramKey), pp);
                    plugin.params.push_back({*paramId, asFloat(paramValue, pp)});
                }
            }
            plugin.unknown = collectUnknown(o, {"bypass", "params"});
            snapshot.plugins.push_back(std::move(plugin));
        }
    }
    if (const auto* v = optionalKey(object, "sends"))
    {
        const auto sendsPointer = child(pointer, "sends");
        for (auto& [key, item] : asObject(*v, sendsPointer).items())
        {
            const auto p = child(sendsPointer, key);
            const auto id = parseHostNodeId(key);
            if (!id)
                fail("session.invalidId", et::sessionInvalidId(et::IdKind::NodeKey, key), p);
            const auto& o = asObject(item, p);
            SnapshotSend send;
            send.node = *id;
            if (const auto* g = optionalKey(o, "gainDb"))
                send.gainDb = readGainDb(*g, child(p, "gainDb"), cueLabel(index + 1, snapshot),
                                         et::sessionPartSendLevel(), issues, key);
            if (const auto* m = optionalKey(o, "mute"))
                send.mute = asBool(*m, child(p, "mute"));
            send.unknown = collectUnknown(o, {"gainDb", "mute"});
            snapshot.sends.push_back(std::move(send));
        }
    }
    snapshot.unknown = collectUnknown(
        object, {"id", "name", "scope", "color", "keyTrigger", "trigger", "channels", "plugins", "sends"});
    return snapshot;
}

template <typename Id, typename Items, typename GetId>
void requireUniqueIds(const Items& items, GetId getId, const char* listName)
{
    std::set<std::uint32_t> seen;
    for (std::size_t i = 0; i < items.size(); ++i)
        if (!seen.insert(getId(items[i]).value).second)
            fail("session.duplicateId", et::sessionDuplicateId(toString(getId(items[i]))),
                 std::string("/") + listName + "/" + std::to_string(i) + "/id");
}

SessionModel readSession(const json& root, std::vector<SessionIssue>& issues)
{
    const auto& object = asObject(root, "");
    SessionModel session;
    if (const auto* v = optionalKey(object, "id"))
        session.id = asString(*v, "/id");
    if (const auto* v = optionalKey(object, "name"))
        session.name = asString(*v, "/name");
    if (const auto* v = optionalKey(object, "savedWith"))
    {
        const auto& saved = asObject(*v, "/savedWith");
        for (auto [key, target] : {std::pair<const char*, std::string*>{"app", &session.savedWith.app},
                                   {"version", &session.savedWith.version},
                                   {"os", &session.savedWith.os}})
            if (const auto* s = optionalKey(saved, key))
                *target = asString(*s, child("/savedWith", key));
    }
    if (const auto* v = optionalKey(object, "audio"))
    {
        const auto& audio = asObject(*v, "/audio");
        if (const auto* s = optionalKey(audio, "sampleRate"))
            session.audio.sampleRate = asNumber(*s, "/audio/sampleRate");
        if (const auto* s = optionalKey(audio, "bufferSize"))
            session.audio.bufferSize = asInt(*s, "/audio/bufferSize");
        session.audio.unknown = collectUnknown(audio, {"sampleRate", "bufferSize", "deviceHint"}); // WS-195
        if (const auto* s = optionalKey(audio, "deviceHint"))
        {
            const auto& hint = asObject(*s, "/audio/deviceHint");
            if (const auto* t = optionalKey(hint, "type"))
                session.audio.deviceType = asString(*t, "/audio/deviceHint/type");
            if (const auto* t = optionalKey(hint, "name"))
                session.audio.deviceName = asString(*t, "/audio/deviceHint/name");
            // --- WS-056: entrada y salida por separado (opcionales; sin ellas, `name`) ---
            if (const auto* t = optionalKey(hint, "input"))
                session.audio.inputDevice = asString(*t, "/audio/deviceHint/input");
            if (const auto* t = optionalKey(hint, "output"))
                session.audio.outputDevice = asString(*t, "/audio/deviceHint/output");
            // --- fin WS-056 ---
            session.audio.deviceHintUnknown = collectUnknown(hint, {"type", "name", "input", "output"}); // WS-195
        }
    }
    if (const auto* v = optionalKey(object, "channels"))
    {
        const auto& list = asArray(*v, "/channels");
        std::vector<RetiredChainOutGain> retired; // WS-215
        std::vector<ClampedInputGain> clamped;    // WS-229 (b)
        for (std::size_t i = 0; i < list.size(); ++i)
            session.channels.push_back(readChannel(list[i], child("/channels", i), i, issues, retired, clamped));
        if (!retired.empty())
            issues.push_back(retiredChainOutGainIssue(retired));
        if (!clamped.empty())
            issues.push_back(clampedInputGainIssue(clamped));
    }
    if (const auto* v = optionalKey(object, "plugins"))
    {
        const auto& list = asArray(*v, "/plugins");
        for (std::size_t i = 0; i < list.size(); ++i)
            session.plugins.push_back(readPlugin(list[i], child("/plugins", i), issues, session.channels));
    }
    if (const auto* v = optionalKey(object, "snapshots"))
    {
        const auto& list = asArray(*v, "/snapshots");
        for (std::size_t i = 0; i < list.size(); ++i)
            session.snapshots.push_back(readSnapshot(list[i], child("/snapshots", i), i, issues, session.channels));
    }
    if (const auto* v = optionalKey(object, "activeSnapshot"); v != nullptr && !v->is_null())
        session.activeSnapshot = asId<SnapshotId>(*v, "/activeSnapshot", parseSnapshotId, "sn1");
    if (const auto* v = optionalKey(object, "control"))
    {
        // WS-018: lo que no es válido se omite con un aviso; un binding de una versión futura no impide abrir la
        // sesión.
        std::vector<std::string> problems;
        std::vector<std::string> problemArgs;                  // WS-334 (4ab, C3): paralela a `problems`
        std::vector<std::pair<std::size_t, std::string>> kept; // WS-195: asignaciones de una versión posterior
        session.control = controlFromJson(*v, problems, &kept, &problemArgs);
        for (const auto& [index, message] : kept)
            issues.push_back(
                {IssueSeverity::Info, "session.foreignKept", message, child(child("/control", "bindings"), index)});
        for (std::size_t i = 0; i < problems.size(); ++i)
            issues.push_back({IssueSeverity::Warning,
                              "session.invalidControl",
                              problems[i],
                              "/control",
                              {},
                              i < problemArgs.size() ? problemArgs[i] : std::string()});
    }

    // Routing libre (WS-024): necesita todos los canales y plugins ya leídos.
    std::set<std::uint32_t> usedNodes;
    if (const auto* v = optionalKey(object, "channels"))
        for (std::size_t i = 0; i < session.channels.size() && i < v->size(); ++i)
            readChannelRouting((*v)[i], child("/channels", i), session.channels[i], session, usedNodes, issues);
    breakRoutingCycles(session, issues); // WS-164
    // WS-195 (e): la huella de la topología conocida de cada canal con piezas desconocidas (D2).
    for (auto& channel : session.channels)
        if (hasForeignPieces(channel))
            channel.foreign.topology = routingFingerprint(channel);

    requireUniqueIds<ChannelId>(session.channels, [](const ChannelModel& c) { return c.id; }, "channels");
    requireUniqueIds<PluginId>(session.plugins, [](const PluginModel& p) { return p.id; }, "plugins");
    requireUniqueIds<SnapshotId>(session.snapshots, [](const Snapshot& s) { return s.id; }, "snapshots");

    // Referencias colgantes: no impiden cargar, pero se avisa (ADR-0004 §3: al borrar se purgan referencias).
    std::set<std::uint32_t> pluginIds;
    for (const auto& plugin : session.plugins)
        pluginIds.insert(plugin.id.value);
    for (std::size_t c = 0; c < session.channels.size(); ++c)
        for (std::size_t i = 0; i < session.channels[c].chain.size(); ++i)
            if (!pluginIds.contains(session.channels[c].chain[i].value))
                issues.push_back(issueOf(IssueSeverity::Warning, "session.danglingReference",
                                         et::sessionDangling(et::Dangling::ChainHole,
                                                             channelLabel(session.channels[c], session.channels), {},
                                                             toString(session.channels[c].chain[i])),
                                         child(child(child("/channels", c), "chain"), i)));

    // WS-195 (e): los niveles de cue de envíos y nodos DESCONOCIDOS salen de `snapshot.sends` (ni el recall ni el
    // estado los ven) y se guardan tal cual en el canal dueño, por cue.
    {
        std::map<std::uint32_t, std::size_t> foreignOwner; // número "nd" -> índice del canal
        for (std::size_t c = 0; c < session.channels.size(); ++c)
            for (const auto number : foreignNodeNumbers(session.channels[c]))
                foreignOwner.emplace(number, c);
        const auto* snapshotsJson = optionalKey(object, "snapshots");
        if (!foreignOwner.empty() && snapshotsJson != nullptr)
            for (std::size_t i = 0; i < session.snapshots.size() && i < snapshotsJson->size(); ++i)
            {
                auto& sends = session.snapshots[i].sends;
                const auto* rawSends = optionalKey((*snapshotsJson)[i], "sends");
                for (std::size_t k = 0; k < sends.size();)
                {
                    const auto owner = foreignOwner.find(nodeNumber(sends[k].node));
                    const auto key = hostNodeToString(sends[k].node);
                    if (owner == foreignOwner.end() || rawSends == nullptr || !rawSends->is_object() ||
                        !rawSends->contains(key))
                    {
                        ++k;
                        continue;
                    }
                    auto& levels = session.channels[owner->second].foreign.cueLevels[toString(session.snapshots[i].id)];
                    auto merged = levels.empty() ? json::object() : json::parse(levels);
                    merged[key] = (*rawSends)[key];
                    levels = merged.dump();
                    sends.erase(sends.begin() + static_cast<std::ptrdiff_t>(k));
                }
            }
    }

    // Niveles de envío de snapshot que apuntan a un nodo que ya no existe: se descartan con aviso.
    for (std::size_t i = 0; i < session.snapshots.size(); ++i)
    {
        auto& sends = session.snapshots[i].sends;
        for (std::size_t k = 0; k < sends.size();)
        {
            if (usedNodes.contains(nodeNumber(sends[k].node)))
            {
                ++k;
                continue;
            }
            issues.push_back(
                issueOf(IssueSeverity::Warning, "session.danglingReference",
                        et::sessionDangling(et::Dangling::CueSendLevel, cueLabel(i + 1, session.snapshots[i]), {},
                                            hostNodeToString(sends[k].node)),
                        child(child("/snapshots", i), "sends")));
            sends.erase(sends.begin() + static_cast<std::ptrdiff_t>(k));
        }
    }

    // nextId: debe ser mayor que cualquier id usado, o se reutilizarían ids (ADR-0004 §3).
    std::uint32_t maxCh = 0, maxPl = 0, maxSn = 0;
    for (const auto& c : session.channels)
        maxCh = std::max(maxCh, c.id.value);
    for (const auto& p : session.plugins)
        maxPl = std::max(maxPl, p.id.value);
    for (const auto& s : session.snapshots)
        maxSn = std::max(maxSn, s.id.value);
    const std::uint32_t maxNd = usedNodes.empty() ? 0 : *usedNodes.rbegin();
    session.nextId = {maxCh + 1, maxPl + 1, maxSn + 1, maxNd + 1};
    if (const auto* v = optionalKey(object, "nextId"))
    {
        const auto& next = asObject(*v, "/nextId");
        if (const auto* n = optionalKey(next, "ch"))
            session.nextId.ch = std::max(session.nextId.ch, asCounter(*n, "/nextId/ch"));
        if (const auto* n = optionalKey(next, "pl"))
            session.nextId.pl = std::max(session.nextId.pl, asCounter(*n, "/nextId/pl"));
        if (const auto* n = optionalKey(next, "sn"))
            session.nextId.sn = std::max(session.nextId.sn, asCounter(*n, "/nextId/sn"));
        if (const auto* n = optionalKey(next, "nd"))
        {
            const auto declared = asCounter(*n, "/nextId/nd");
            if (maxNd >= declared)
                issues.push_back(issueOf(IssueSeverity::Warning, "session.ndAboveNext",
                                         et::sessionNdAboveNext("nd" + std::to_string(maxNd)), "/nextId/nd"));
            session.nextId.nd = std::max(session.nextId.nd, declared);
        }
        session.nextIdUnknown = collectUnknown(next, {"ch", "pl", "sn", "nd"}); // WS-195
    }

    // WS-048 (a): presupuesto de latencia por canal (ms). Tolerante: ausente, no numérico o fuera de 0..1000 = sin
    // presupuesto.
    if (const auto* v = optionalKey(object, "latencyBudgetMs"))
    {
        if (v->is_number() && v->get<double>() >= 0.0 && v->get<double>() <= 1000.0)
            session.latencyBudgetMs = v->get<float>();
        else
            issues.push_back(issueOf(IssueSeverity::Warning, "session.badLatencyBudget", et::sessionBadLatencyBudget(),
                                     "/latencyBudgetMs"));
    }

    // WS-252 (b): bus de escucha. Tolerante: una escucha mal formada se ignora con aviso y la sesión carga sin ella
    // (como si no se hubiera designado).
    if (const auto* v = optionalKey(object, "listen"))
    {
        bool valid = v->is_object();
        ListenModel listen;
        if (valid)
        {
            if (const auto* outs = optionalKey(*v, "outputs"); outs != nullptr && outs->is_array())
                for (const auto& item : *outs)
                {
                    if (item.is_number_integer())
                        listen.outputs.push_back(item.get<int>());
                    else
                        valid = false;
                }
            else
                valid = false;
            // 1 o 2 salidas desde 1 y sin repetir (las mismas reglas que `listen.set`)
            valid = valid && !listen.outputs.empty() && listen.outputs.size() <= 2 &&
                    std::all_of(listen.outputs.begin(), listen.outputs.end(), [](int ch) { return ch >= 1; }) &&
                    (listen.outputs.size() < 2 || listen.outputs[0] != listen.outputs[1]);
            if (const auto* point = optionalKey(*v, "point"))
            {
                if (point->is_string() && (point->get<std::string>() == "pfl" || point->get<std::string>() == "afl"))
                    listen.afl = point->get<std::string>() == "afl";
                else
                    valid = false;
            }
            if (const auto* level = optionalKey(*v, "levelDb"))
            {
                if (level->is_number() && level->get<double>() <= 6.0)
                    listen.levelDb = level->get<float>();
                else
                    valid = false;
            }
        }
        if (valid)
        {
            listen.unknown = collectUnknown(*v, {"outputs", "point", "levelDb"});
            session.listen = std::move(listen);
        }
        else
            issues.push_back(issueOf(IssueSeverity::Warning, "session.badListen", et::sessionBadListen(), "/listen"));
    }

    session.unknown =
        collectUnknown(object, {"format", "schemaVersion", "id", "name", "savedWith", "audio", "channels", "plugins",
                                "snapshots", "activeSnapshot", "control", "nextId", "latencyBudgetMs", "listen"});
    return session;
}

/// Un error que impide abrir la sesión: `text` lleva el español y los `args` del motivo (`engine.cause.<código>`).
SessionParseResult errorResult(std::string code, const et::EngineText& text, std::string pointer,
                               std::string causeForm = {})
{
    SessionParseResult result;
    result.issues.push_back(
        {IssueSeverity::Error, std::move(code), text.message, std::move(pointer), std::move(causeForm), text.args});
    return result;
}
} // namespace

namespace
{
// --- WS-195 (f): el aviso único de lo que la sesión trae de una versión posterior
// ---------------------------------------
bool nonEmpty(const std::string& text)
{
    return !text.empty();
}

/// ¿Hay en el modelo algo desconocido que NO sea una pieza de ruteo ni una asignación de control enteras (claves y
/// textos desconocidos de cualquier objeto)? Son los «otros ajustes» del aviso.
bool hasOtherUnknown(const SessionModel& session)
{
    if (nonEmpty(session.unknown) || nonEmpty(session.nextIdUnknown) || nonEmpty(session.audio.unknown) ||
        nonEmpty(session.audio.deviceHintUnknown) || nonEmpty(session.control.unknown) ||
        nonEmpty(session.control.oscUnknown) || nonEmpty(session.listen.unknown))
        return true;
    for (const auto& binding : session.control.bindings)
        if (nonEmpty(binding.unknown) || nonEmpty(binding.actionUnknown))
            return true;
    for (const auto& channel : session.channels)
        if (nonEmpty(channel.unknown) || !channel.foreign.keys.empty())
            return true;
    for (const auto& plugin : session.plugins)
        if (nonEmpty(plugin.unknown) || nonEmpty(plugin.refUnknown))
            return true;
    for (const auto& snapshot : session.snapshots)
    {
        if (nonEmpty(snapshot.unknown) || snapshot.unknownScope.has_value() || nonEmpty(snapshot.triggerUnknown) ||
            nonEmpty(snapshot.triggerMidiUnknown) || nonEmpty(snapshot.triggerForeignMidi))
            return true;
        for (const auto& channel : snapshot.channels)
            if (nonEmpty(channel.unknown))
                return true;
        for (const auto& plugin : snapshot.plugins)
            if (nonEmpty(plugin.unknown))
                return true;
        for (const auto& send : snapshot.sends)
            if (nonEmpty(send.unknown))
                return true;
    }
    return false;
}

/// UN aviso `session.foreignDataKept` (Warning) por carga si la sesión trae algo de una versión posterior; ninguno si
/// no.
std::optional<SessionIssue> foreignDataIssue(const SessionModel& session)
{
    const std::size_t controlAssignments = session.control.foreignBindings.size();
    std::size_t routingPieces = 0;
    for (const auto& channel : session.channels)
        routingPieces += channel.foreign.sends.size() + channel.foreign.nodes.size() + channel.foreign.routing.size();
    const bool other = hasOtherUnknown(session);
    if (controlAssignments == 0 && routingPieces == 0 && !other)
        return std::nullopt;
    return issueOf(IssueSeverity::Warning, "session.foreignDataKept",
                   et::sessionForeignDataKept(controlAssignments, routingPieces, other), "");
}
} // namespace

namespace
{
/// `session.newerSchema`: un esquema que no cabe en un `int` (absurdo) sale con su número y sin `args`.
et::EngineText newerSchemaText(std::int64_t schemaVersion)
{
    constexpr std::int64_t kMax = 2147483647;
    if (schemaVersion <= kMax)
        return et::sessionNewerSchema(static_cast<int>(schemaVersion), kSessionSchemaVersion);
    auto text = et::sessionNewerSchema(static_cast<int>(kMax), kSessionSchemaVersion);
    const auto at = text.message.find(std::to_string(kMax));
    if (at != std::string::npos)
        text.message.replace(at, std::to_string(kMax).size(), std::to_string(schemaVersion));
    text.args.clear();
    return text;
}
} // namespace

SessionParseResult parseSession(std::string_view text)
{
    // BOM UTF-8 tolerado al leer (no se escribe, ADR-0004 §1).
    if (text.size() >= 3 && text.substr(0, 3) == "\xEF\xBB\xBF")
        text.remove_prefix(3);

    json root;
    try
    {
        root = json::parse(text);
    }
    catch (const json::exception& e) // WS-188: también out_of_range (un número que desborda, p. ej. 1e400)
    {
        return errorResult("session.invalidJson", et::sessionInvalidJsonSyntax(e.what()), "");
    }

    try
    {
        if (!root.is_object())
            return errorResult("session.invalidJson", et::sessionInvalidJsonRoot(), "");

        const auto* format = optionalKey(root, "format");
        if (format == nullptr || !format->is_string() || !isReadableSessionFormat(format->get<std::string>()))
            return errorResult("session.notASession", et::sessionNotASession(), "/format");

        const auto* version = optionalKey(root, "schemaVersion");
        if (version == nullptr || !version->is_number_integer())
            return errorResult("session.invalidSchemaVersion", et::sessionInvalidSchemaVersion(false),
                               "/schemaVersion");
        const auto schemaVersion = version->get<std::int64_t>();
        if (schemaVersion < 1)
            return errorResult("session.invalidSchemaVersion", et::sessionInvalidSchemaVersion(true), "/schemaVersion");

        SessionParseResult result;
        result.importedLegacyFormat = format->get<std::string>() == kLegacySessionFormat; // WS-230 (b)
        if (schemaVersion > kSessionSchemaVersion)
        {
            result.readOnly = true;
            result.issues.push_back(issueOf(IssueSeverity::Warning, "session.newerSchema",
                                            newerSchemaText(schemaVersion), "/schemaVersion"));
        }
        // Migraciones: hoy sólo existe el esquema 1. Cada salto futuro se aplica aquí, en orden.

        result.session = readSession(root, result.issues);
        // WS-195 (f): un solo aviso por carga; en sólo lectura (esquema mayor) no se emite, ya avisa
        // `session.newerSchema`.
        if (!result.readOnly)
            if (auto issue = foreignDataIssue(*result.session))
                result.issues.push_back(std::move(*issue));
        return result;
    }
    catch (const ParseError& e)
    {
        return errorResult(e.code, et::EngineText{e.message, e.args}, e.pointer);
    }
    catch (const json::exception& e)
    {
        return errorResult("session.invalid", et::sessionInvalidDetail(e.what()), "");
    }
}

ForeignRoutingStatus foreignRoutingStatus(const ChannelModel& channel)
{
    ForeignRoutingStatus status;
    status.sends = channel.foreign.sends.size();
    status.nodes = channel.foreign.nodes.size();
    status.routing = channel.foreign.routing.size();
    status.dropped = hasForeignPieces(channel) && !foreignAlive(channel);
    return status;
}

void pruneForeignRoutingKeys(ChannelModel& channel)
{
    // WS-195 (e), D2: si la topología conocida del canal cambió, sus piezas desconocidas se descartan DE FORMA
    // PERMANENTE (volver a la topología anterior no las resucita); las de otros canales no se tocan.
    if (hasForeignPieces(channel) && !foreignAlive(channel))
        channel.foreign.topology = kDroppedTopology;
    if (channel.foreign.keys.empty())
        return;
    std::set<std::string, std::less<>> alive;
    for (const auto& send : channel.sends)
        alive.insert(hostNodeToString(send.id));
    for (const auto& node : channel.nodes)
        alive.insert(hostNodeToString(node.id));
    for (const auto& connection : channel.routing)
        alive.insert(connectionKey(connection));
    std::erase_if(channel.foreign.keys, [&](const auto& entry) { return !alive.contains(entry.first); });
}

void eraseUnknownKey(UnknownKeys& unknown, std::string_view key)
{
    if (unknown.empty())
        return;
    auto extra = json::parse(unknown, nullptr, false);
    if (!extra.is_object())
        return;
    const std::string name(key);
    if (!extra.contains(name))
        return;
    extra.erase(name);
    unknown = extra.empty() ? UnknownKeys{} : extra.dump();
}

std::string serializeSession(const SessionModel& session)
{
    // Los blobs se codifican en paralelo (sha256 + base64 de 64 x 100 KB dominan el coste) y su texto base64 no pasa
    // por nlohmann: va un marcador en el JSON y se sustituye al final. Base64 no necesita escapes JSON.
    std::vector<EncodedState> encoded(session.plugins.size());
    {
        std::vector<std::size_t> work;
        std::size_t totalBytes = 0;
        for (std::size_t i = 0; i < session.plugins.size(); ++i)
            if (session.plugins[i].state)
            {
                work.push_back(i);
                totalBytes += session.plugins[i].state->data.size();
            }
        const auto encodeOne = [&](std::size_t i)
        {
            const auto& data = session.plugins[i].state->data;
            encoded[i] = {sd::sha256Hex(data), sd::base64Encode(data)};
        };
        const unsigned cores = std::max(1u, std::thread::hardware_concurrency());
        const std::size_t threadCount = totalBytes < (1u << 20) ? 1 : std::min<std::size_t>(cores, work.size());
        if (threadCount <= 1)
        {
            for (auto i : work)
                encodeOne(i);
        }
        else
        {
            std::atomic<std::size_t> next{0};
            std::vector<std::thread> threads;
            for (std::size_t t = 0; t < threadCount; ++t)
                threads.emplace_back(
                    [&]
                    {
                        for (auto k = next.fetch_add(1); k < work.size(); k = next.fetch_add(1))
                            encodeOne(work[k]);
                    });
            for (auto& t : threads)
                t.join();
        }
    }
    const std::string placeholder =
        "@@WSBLOB" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "@@";

    json root = json::object();
    root["format"] = std::string(kSessionFormat);
    root["schemaVersion"] = kSessionSchemaVersion;
    root["id"] = session.id;
    root["name"] = session.name;

    json saved = json::object();
    saved["app"] = session.savedWith.app;
    saved["version"] = session.savedWith.version;
    saved["os"] = session.savedWith.os;
    root["savedWith"] = std::move(saved);

    json hint = json::object();
    hint["type"] = session.audio.deviceType;
    hint["name"] = session.audio.deviceName;
    if (!session.audio.inputDevice.empty()) // WS-056: sólo si se conocen; una sesión anterior se escribe igual
        hint["input"] = session.audio.inputDevice;
    if (!session.audio.outputDevice.empty())
        hint["output"] = session.audio.outputDevice;
    json audio = json::object();
    audio["sampleRate"] = jsonSampleRate(session.audio.sampleRate);
    audio["bufferSize"] = session.audio.bufferSize;
    appendUnknown(hint, session.audio.deviceHintUnknown); // WS-195
    audio["deviceHint"] = std::move(hint);
    appendUnknown(audio, session.audio.unknown);
    root["audio"] = std::move(audio);

    json channels = json::array();
    for (const auto& channel : session.channels)
        channels.push_back(toJson(channel));
    root["channels"] = std::move(channels);

    json plugins = json::array();
    for (std::size_t i = 0; i < session.plugins.size(); ++i)
        plugins.push_back(toJson(session.plugins[i], &encoded[i], placeholder));
    root["plugins"] = std::move(plugins);

    json snapshots = json::array();
    for (const auto& snapshot : session.snapshots)
    {
        // WS-195 (e): niveles de este cue de los envíos y nodos desconocidos de los canales cuya huella no cambió.
        ForeignCueLevels foreignLevels;
        for (const auto& channel : session.channels)
            if (foreignAlive(channel))
                if (const auto it = channel.foreign.cueLevels.find(toString(snapshot.id));
                    it != channel.foreign.cueLevels.end())
                    if (const auto levels = json::parse(it->second, nullptr, false); levels.is_object())
                        for (auto lv = levels.begin(); lv != levels.end(); ++lv)
                            foreignLevels.emplace_back(lv.key(), lv.value());
        snapshots.push_back(toJson(snapshot, foreignLevels));
    }
    root["snapshots"] = std::move(snapshots);

    if (session.activeSnapshot)
        root["activeSnapshot"] = toString(*session.activeSnapshot);

    if (!isDefault(session.control))
        root["control"] = controlToJson(session.control);

    // WS-048 (a): se omite sin presupuesto, así una sesión anterior se escribe igual.
    if (session.latencyBudgetMs > 0.0f)
        root["latencyBudgetMs"] = session.latencyBudgetMs;

    // WS-252 (b): sólo con escucha designada, así una sesión sin ella se escribe byte a byte igual que antes.
    if (!session.listen.outputs.empty())
    {
        json listen = json::object();
        listen["outputs"] = session.listen.outputs;
        listen["point"] = session.listen.afl ? "afl" : "pfl";
        listen["levelDb"] = session.listen.levelDb;
        appendUnknown(listen, session.listen.unknown);
        root["listen"] = std::move(listen);
    }

    json next = json::object();
    next["ch"] = session.nextId.ch;
    next["pl"] = session.nextId.pl;
    next["sn"] = session.nextId.sn;
    if (session.nextId.nd > 1)
        next["nd"] = session.nextId.nd;
    appendUnknown(next, session.nextIdUnknown); // WS-195
    root["nextId"] = std::move(next);

    appendUnknown(root, session.unknown);
    const auto skeleton = root.dump(2, ' ', false, json::error_handler_t::replace);

    // Sustituye cada marcador (entre comillas) por su base64, en el orden en que aparecen los plugins.
    const std::string quoted = "\"" + placeholder + "\"";
    std::size_t total = skeleton.size() + 1;
    for (const auto& e : encoded)
        total += e.base64.size();
    std::string text;
    text.reserve(total);
    std::size_t position = 0;
    for (std::size_t i = 0; i < session.plugins.size(); ++i)
    {
        if (!session.plugins[i].state)
            continue;
        const auto found = skeleton.find(quoted, position);
        if (found == std::string::npos)
            break;
        text.append(skeleton, position, found - position);
        text.push_back('"');
        text += encoded[i].base64;
        text.push_back('"');
        position = found + quoted.size();
    }
    text.append(skeleton, position, std::string::npos);
    text.push_back('\n');
    return text;
}

SessionParseResult loadSessionFile(const std::filesystem::path& file)
{
    std::ifstream in(file, std::ios::binary);
    if (!in)
        return errorResult("session.fileUnreadable",
                           et::EngineText{engine_texts::causeMessage(engine_texts::causeSessionFile("open")), {}}, "",
                           "open");
    std::ostringstream buffer;
    buffer << in.rdbuf();
    if (in.bad())
        return errorResult("session.fileUnreadable",
                           et::EngineText{engine_texts::causeMessage(engine_texts::causeSessionFile("read")), {}}, "",
                           "read");
    return parseSession(buffer.str());
}

SessionWriteResult saveSessionFile(const std::filesystem::path& file, const SessionModel& session, bool keepBackup)
{
    const auto result = sd::writeFileAtomic(file, serializeSession(session), keepBackup);
    return {result.ok, result.error, result.causeCode, result.causeDetail};
}
} // namespace backlinedsp
