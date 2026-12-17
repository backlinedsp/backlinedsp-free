// Conversión JSON <-> mensajes del protocolo (WS-017, docs/protocol.md). nlohmann/json es detalle de implementación.

#include "backlinedsp/protocol/Codec.h"

#include "backlinedsp/session/StripBridge.h"
#include "control/ControlJson.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <type_traits>

namespace backlinedsp
{
namespace
{
using json = nlohmann::json;

/// Error de formato con el código de protocolo que le corresponde.
struct WireError
{
    ErrorCode code = ErrorCode::ProtocolBadMessage;
    std::string message;
};

[[noreturn]] void bad(std::string message)
{
    throw WireError{ErrorCode::ProtocolBadMessage, std::move(message)};
}

std::string dump(const json& value)
{
    return value.dump(-1, ' ', false, json::error_handler_t::replace);
}

JsonText toJsonText(const json& value)
{
    return dump(value);
}

json parseJsonText(const JsonText& text)
{
    if (text.empty())
        return json::object();
    auto parsed = json::parse(text, nullptr, false);
    return parsed.is_discarded() ? json::object() : parsed;
}

// --- Lectura de campos -------------------------------------------------------------------------------------------

const json& field(const json& object, const char* key)
{
    if (!object.is_object() || !object.contains(key))
        bad(std::string("falta el campo '") + key + "'");
    return object.at(key);
}

bool has(const json& object, const char* key)
{
    return object.is_object() && object.contains(key) && !object.at(key).is_null();
}

std::string getString(const json& object, const char* key)
{
    const auto& value = field(object, key);
    if (!value.is_string())
        bad(std::string("el campo '") + key + "' debe ser texto");
    return value.get<std::string>();
}

std::string getStringOr(const json& object, const char* key, std::string fallback = {})
{
    return has(object, key) ? getString(object, key) : std::move(fallback);
}

double getNumber(const json& object, const char* key)
{
    const auto& value = field(object, key);
    if (!value.is_number())
        bad(std::string("el campo '") + key + "' debe ser un número");
    return value.get<double>();
}

double getNumberOr(const json& object, const char* key, double fallback)
{
    return has(object, key) ? getNumber(object, key) : fallback;
}

/// WS-161: `gainDb` inicial de un envío (send.add, channel.addBus.sendFrom): número finito.
float getFiniteGain(const json& object)
{
    const double value = getNumber(object, "gainDb");
    if (!std::isfinite(value))
        bad("gainDb debe ser un número finito");
    if (std::abs(value) > 1.0e6)
        bad("gainDb fuera de rango (máximo 1000000 dB en valor absoluto)");
    return static_cast<float>(value);
}

/// WS-188: `gainDb` de channel.set y send.set. Un número que no cabe en un float pasa a ±inf en lugar de convertirse
/// fuera de rango; el editor de sesión lo rechaza con los demás valores no aceptados (no finitos o por encima de
/// +6 dB, validateGainDb), así que el error es el mismo que antes para ±inf.
float getGainDb(const json& object)
{
    const double value = getNumber(object, "gainDb");
    constexpr auto kFloatMax = static_cast<double>(std::numeric_limits<float>::max());
    if (value > kFloatMax)
        return std::numeric_limits<float>::infinity();
    if (value < -kFloatMax)
        return -std::numeric_limits<float>::infinity();
    return static_cast<float>(value);
}

/// WS-211: ganancia de entrada o de salida de la cadena. Como getGainDb, un número que no cabe en un float pasa a ±inf;
/// el editor de sesión (validateStageGainDb) rechaza lo no finito y lo que sale de [−24, +12] con el rango en el
/// mensaje.
float getStageGainDb(const json& object, const char* key)
{
    const double value = getNumber(object, key);
    constexpr auto kFloatMax = static_cast<double>(std::numeric_limits<float>::max());
    if (value > kFloatMax)
        return std::numeric_limits<float>::infinity();
    if (value < -kFloatMax)
        return -std::numeric_limits<float>::infinity();
    return static_cast<float>(value);
}

int getInt(const json& object, const char* key)
{
    const auto& value = field(object, key);
    if (!value.is_number_integer())
        bad(std::string("el campo '") + key + "' debe ser un entero");
    return value.get<int>();
}

int getIntOr(const json& object, const char* key, int fallback)
{
    return has(object, key) ? getInt(object, key) : fallback;
}

/// WS-123: handle nativo de ventana como número (HWND), entero >= 0; `fallback` si falta.
/// @thread any @owner valor @blocking no
std::uint64_t getWindowHandleOr(const json& object, const char* key, std::uint64_t fallback)
{
    if (!has(object, key))
        return fallback;
    const auto& value = object.at(key);
    if (value.is_number_unsigned())
        return value.get<std::uint64_t>();
    if (!value.is_number_integer() || value.get<std::int64_t>() < 0)
        bad(std::string("el campo '") + key + "' debe ser un handle de ventana (entero >= 0)");
    return static_cast<std::uint64_t>(value.get<std::int64_t>());
}

/// WS-153: entero >= 0 de 64 bits (un `seq`); `fallback` si falta. @thread any @owner valor @blocking no
std::uint64_t getUInt64Or(const json& object, const char* key, std::uint64_t fallback)
{
    if (!has(object, key))
        return fallback;
    const auto& value = object.at(key);
    if (value.is_number_unsigned())
        return value.get<std::uint64_t>();
    if (!value.is_number_integer() || value.get<std::int64_t>() < 0)
        bad(std::string("el campo '") + key + "' debe ser un entero >= 0");
    return static_cast<std::uint64_t>(value.get<std::int64_t>());
}

/// Entero sin signo de 32 bits (p. ej. un color ARGB). @thread any @owner valor @blocking no
std::uint32_t getUInt32(const json& object, const char* key)
{
    const auto& value = field(object, key);
    if (!value.is_number_integer() || value.get<std::int64_t>() < 0 || value.get<std::int64_t>() > 0xFFFFFFFFLL)
        bad(std::string("el campo '") + key + "' debe ser un entero entre 0 y 4294967295");
    return static_cast<std::uint32_t>(value.get<std::int64_t>());
}

bool getBool(const json& object, const char* key)
{
    const auto& value = field(object, key);
    if (!value.is_boolean())
        bad(std::string("el campo '") + key + "' debe ser booleano");
    return value.get<bool>();
}

bool getBoolOr(const json& object, const char* key, bool fallback)
{
    return has(object, key) ? getBool(object, key) : fallback;
}

/// `format` de diagnostics.*: "markdown" (por defecto) o "json" (WS-051).
std::string getDiagnosticsFormat(const json& object)
{
    auto format = getStringOr(object, "format", "markdown");
    if (format != "markdown" && format != "json")
        bad("el campo 'format' debe ser \"markdown\" o \"json\"");
    return format;
}

std::vector<int> getIntArray(const json& object, const char* key)
{
    const auto& value = field(object, key);
    if (!value.is_array())
        bad(std::string("el campo '") + key + "' debe ser una lista");
    std::vector<int> result;
    for (const auto& item : value)
    {
        if (!item.is_number_integer())
            bad(std::string("el campo '") + key + "' debe contener enteros");
        result.push_back(item.get<int>());
    }
    return result;
}

std::vector<int> getIntArrayOr(const json& object, const char* key)
{
    return has(object, key) ? getIntArray(object, key) : std::vector<int>{};
}

ChannelId getChannelId(const json& object, const char* key)
{
    if (const auto id = parseChannelId(getString(object, key)))
        return *id;
    bad(std::string("'") + key + "' no es un id de canal (ch1, ch2...)");
}

PluginId getPluginId(const json& object, const char* key)
{
    if (const auto id = parsePluginId(getString(object, key)))
        return *id;
    bad(std::string("'") + key + "' no es un id de plugin (pl1, pl2...)");
}

SnapshotId getSnapshotId(const json& object, const char* key)
{
    if (const auto id = parseSnapshotId(getString(object, key)))
        return *id;
    bad(std::string("'") + key + "' no es un id de snapshot (sn1, sn2...)");
}

ParamId getParamId(const json& object, const char* key)
{
    if (const auto id = parseParamId(getString(object, key)))
        return *id;
    bad(std::string("'") + key + "' no es un id de parámetro (decimal)");
}

Endpoint getEndpoint(const json& object, const char* key)
{
    if (const auto endpoint = parseEndpoint(getString(object, key)))
        return *endpoint;
    bad(std::string("'") + key + "' no es un extremo (in, pre, trim, chN.in, plN, ndN)");
}

/// WS-165: papel de un bus ("fx" o "group").
BusRole getBusRole(const json& object, const char* key)
{
    if (const auto role = parseBusRole(getString(object, key)))
        return *role;
    bad(std::string("'") + key + "' debe ser \"fx\" o \"group\"");
}

NodeId getHostNodeId(const json& object, const char* key)
{
    if (const auto node = parseHostNodeId(getString(object, key)))
        return *node;
    bad(std::string("'") + key + "' no es un id de nodo (nd1, nd2...)");
}

InputPort getPort(const json& object)
{
    const auto port = getStringOr(object, "port", "main");
    if (port == "main")
        return InputPort::Main;
    if (port == "sidechain")
        return InputPort::Sidechain;
    bad("port debe ser 'main' o 'sidechain'");
}

std::uint32_t getBindingId(const json& object, const char* key)
{
    if (const auto id = parseBindingId(getString(object, key)))
        return *id;
    bad(std::string("'") + key + "' no es un id de binding (bd1, bd2...)");
}

MidiSource getMidiSource(const json& object, const char* key)
{
    if (const auto source = parseMidiSource(getString(object, key)))
        return *source;
    throw WireError{ErrorCode::ControlInvalidSource,
                    std::string("'") + key + "' no es un origen MIDI válido (pc:1:5, cc:*:7, note:10:36)"};
}

ControlAction getControlAction(const json& object, const char* key)
{
    const auto& value = field(object, key);
    std::string problem;
    if (const auto action = controlActionFromJson(nlohmann::ordered_json::parse(value.dump()), problem))
        return *action;
    bad("'" + std::string(key) + "' no es una acción válida: " + problem);
}

json actionJson(const ControlAction& action)
{
    return json::parse(controlActionToJson(action).dump());
}

std::uint16_t getPortNumber(const json& object, const char* key, int fallback, int minimum)
{
    const int value = getIntOr(object, key, fallback);
    if (value < minimum || value > 65535)
        bad(std::string("'") + key + "' debe ser un puerto " + std::to_string(minimum) + "-65535");
    return static_cast<std::uint16_t>(value);
}

ProtocolVersion parseVersion(const std::string& text)
{
    const auto dot = text.find('.');
    if (dot == std::string::npos || dot == 0 || dot + 1 >= text.size())
        bad("protocolVersion debe tener la forma \"1.0\"");
    try
    {
        return ProtocolVersion{std::stoi(text.substr(0, dot)), std::stoi(text.substr(dot + 1))};
    }
    catch (const std::exception&)
    {
        bad("protocolVersion debe tener la forma \"1.0\"");
    }
}

std::string versionText(const ProtocolVersion& version)
{
    return std::to_string(version.majorVersion) + "." + std::to_string(version.minorVersion);
}

ClientKind parseClientKind(const std::string& text)
{
    for (const auto kind : {ClientKind::DesktopUi, ClientKind::Remote, ClientKind::Cli, ClientKind::Mirror})
        if (toString(kind) == text)
            return kind;
    bad("clientKind desconocido: " + text);
}

PluginRef parsePluginRef(const json& object)
{
    PluginRef ref;
    const auto format = parsePluginFormat(getString(object, "format"));
    if (!format)
        bad("formato de plugin desconocido");
    ref.format = *format;
    ref.uid = getString(object, "uid");
    ref.name = getStringOr(object, "name");
    ref.vendor = getStringOr(object, "vendor");
    ref.version = getStringOr(object, "version");
    ref.path = getStringOr(object, "path");
    return ref;
}

json pluginRefJson(const PluginRef& ref)
{
    json result{{"format", std::string(toString(ref.format))}, {"uid", ref.uid}};
    if (!ref.name.empty())
        result["name"] = ref.name;
    if (!ref.vendor.empty())
        result["vendor"] = ref.vendor;
    if (!ref.version.empty())
        result["version"] = ref.version;
    if (!ref.path.empty())
        result["path"] = ref.path;
    return result;
}

json limitJson(int limit)
{
    return isUnlimited(limit) ? json(nullptr) : json(limit);
}

int limitFromJson(const json& value)
{
    return value.is_number_integer() ? value.get<int>() : EditionLimits::kUnlimited;
}

// --- Comandos: JSON -> struct ------------------------------------------------------------------------------------

template <typename T> Command make(T command)
{
    return Command{std::move(command)};
}

MeterPoint parseMeterPoint(const std::string& text)
{
    if (text == "in")
        return MeterPoint::PhysicalInput;
    if (text == "out")
        return MeterPoint::PhysicalOutput;
    if (text == "channel")
        return MeterPoint::ChannelPost;
    if (text == "plugin")
        return MeterPoint::PluginOutput;
    if (text == "channelIn") // WS-211
        return MeterPoint::ChannelInput;
    if (text == "chainOut") // WS-211; WS-215: retirado, se acepta y nunca trae datos
        return MeterPoint::RetiredChainOutput;
    bad("punto de medidor desconocido: " + text);
}

std::string_view meterPointName(MeterPoint point)
{
    switch (point)
    {
    case MeterPoint::PhysicalInput:
        return "in";
    case MeterPoint::PhysicalOutput:
        return "out";
    case MeterPoint::ChannelPost:
        return "channel";
    case MeterPoint::PluginOutput:
        return "plugin";
    case MeterPoint::ChannelInput: // WS-211 (QA H9)
        return "channelIn";
    case MeterPoint::RetiredChainOutput: // WS-215
        return "chainOut";
    }
    return "in";
}

using CommandParser = std::function<Command(const json&)>;

const std::map<std::string, CommandParser, std::less<>>& commandParsers()
{
    static const std::map<std::string, CommandParser, std::less<>> parsers = []
    {
        std::map<std::string, CommandParser, std::less<>> m;
        m.emplace("param.set",
                  [](const json& d)
                  {
                      return make(ParamSet{getPluginId(d, "nodeId"), getParamId(d, "paramId"),
                                           static_cast<float>(getNumber(d, "value"))});
                  });
        m.emplace("param.gesture",
                  [](const json& d)
                  {
                      const auto phase = getString(d, "phase");
                      if (phase != "begin" && phase != "end")
                          bad("phase debe ser 'begin' o 'end'");
                      return make(ParamGesture{getPluginId(d, "nodeId"), getParamId(d, "paramId"),
                                               phase == "begin" ? GesturePhase::Begin : GesturePhase::End});
                  });
        m.emplace("plugin.load",
                  [](const json& d)
                  {
                      PluginLoad c;
                      c.channelId = getChannelId(d, "channelId");
                      if (has(d, "slot"))
                          c.slot = getInt(d, "slot");
                      c.ref = parsePluginRef(field(d, "ref"));
                      if (has(d, "place")) // WS-202
                      {
                          if (c.slot)
                              bad("place y slot son excluyentes");
                          const auto& place = d.at("place");
                          if (!place.is_object() || place.contains("after") == place.contains("parallelWith"))
                              bad("place debe tener exactamente uno de 'after' o 'parallelWith'");
                          PluginPlace parsed;
                          parsed.kind =
                              place.contains("after") ? PluginPlace::Kind::After : PluginPlace::Kind::ParallelWith;
                          parsed.anchor = getEndpoint(place, place.contains("after") ? "after" : "parallelWith");
                          c.place = parsed;
                      }
                      return make(c);
                  });
        m.emplace("plugin.remove", [](const json& d) { return make(PluginRemove{getPluginId(d, "nodeId")}); });
        m.emplace(
            "plugin.move", [](const json& d)
            { return make(PluginMove{getPluginId(d, "nodeId"), getChannelId(d, "channelId"), getInt(d, "slot")}); });
        m.emplace("plugin.bypass",
                  [](const json& d) { return make(PluginBypass{getPluginId(d, "nodeId"), getBool(d, "bypass")}); });
        m.emplace("plugin.replace", [](const json& d)
                  { return make(PluginReplace{getPluginId(d, "nodeId"), parsePluginRef(field(d, "ref"))}); });
        m.emplace("plugin.rename",
                  [](const json& d) { return make(PluginRename{getPluginId(d, "nodeId"), getString(d, "label")}); });
        const auto focusOf = [](const json& d)
        {
            EditorFocus focus;
            if (has(d, "focus"))
            {
                const auto& f = d.at("focus");
                focus.bringToFront = getBoolOr(f, "bringToFront", false);
                focus.clientPid = getIntOr(f, "clientPid", 0);
            }
            // WS-123: ventana dueña, plana en `data` como `window` en el result (0 o ausente = ninguna)
            focus.ownerWindow = getWindowHandleOr(d, "ownerWindow", 0);
            return focus;
        };
        // bounds/display/fullscreen planos en `data` (editor.open y, opcionales, editor.show); fullscreen ausente vale
        // `fullscreenDefault`.
        const auto placementOf = [](const json& d, bool fullscreenDefault)
        {
            EditorPlacement placement;
            if (has(d, "bounds"))
            {
                const auto& b = d.at("bounds");
                placement.x = getIntOr(b, "x", 0);
                placement.y = getIntOr(b, "y", 0);
                placement.width = getIntOr(b, "width", 0);
                placement.height = getIntOr(b, "height", 0);
            }
            placement.display = getIntOr(d, "display", 0);
            placement.fullscreen = getBoolOr(d, "fullscreen", fullscreenDefault);
            // WS-115: cómo hacer caber el editor y tope de su escala de contenido
            const auto fit = getStringOr(d, "fit", "auto");
            if (fit != "auto" && fit != "none")
                bad("fit debe ser 'auto' o 'none'");
            placement.fit = fit == "none" ? EditorFit::None : EditorFit::Auto;
            placement.maxScale = getNumberOr(d, "maxScale", 1.0);
            if (!(placement.maxScale >= kEditorMinContentScale && placement.maxScale <= kEditorMaxScaleLimit))
                bad("maxScale debe estar entre 0.5 y 2");
            return placement;
        };
        m.emplace("editor.open",
                  [focusOf, placementOf](const json& d)
                  {
                      EditorOpen c;
                      c.nodeId = getPluginId(d, "nodeId");
                      c.placement = placementOf(d, true);
                      c.focus = focusOf(d);
                      // WS-086 (b): marco de la ventana, decidido al crearla
                      const auto frame = getStringOr(d, "frame", "native");
                      if (frame != "native" && frame != "none")
                          bad("frame debe ser 'native' o 'none'");
                      c.placement.frame = frame == "none" ? EditorFrame::None : EditorFrame::Native;
                      return make(c);
                  });
        m.emplace("editor.show",
                  [focusOf, placementOf](const json& d)
                  {
                      EditorShow c;
                      c.nodeId = getPluginId(d, "nodeId");
                      c.focus = focusOf(d);
                      if (has(d, "bounds") || has(d, "display") || has(d, "fullscreen"))
                          c.placement = placementOf(d, false);
                      return make(c);
                  });
        m.emplace("editor.hide", [](const json& d) { return make(EditorHide{getPluginId(d, "nodeId")}); });
        // --- WS-086 (b) ---
        m.emplace("plugin.thumbnail",
                  [](const json& d)
                  {
                      PluginThumbnail c;
                      const bool byNode = has(d, "nodeId");
                      if (byNode == has(d, "ref"))
                          bad("plugin.thumbnail lleva exactamente uno de 'nodeId' o 'ref'");
                      if (byNode)
                          c.nodeId = getPluginId(d, "nodeId");
                      else
                          c.ref = parsePluginRef(field(d, "ref"));
                      c.maxWidth = getIntOr(d, "maxWidth", 320);
                      if (c.maxWidth < 32 || c.maxWidth > 1280)
                          bad("maxWidth debe estar entre 32 y 1280");
                      c.refresh = getBoolOr(d, "refresh", false);
                      return make(c);
                  });
        // --- fin WS-086 (b) ---
        m.emplace("editor.close", [](const json& d) { return make(EditorClose{getPluginId(d, "nodeId")}); });
        m.emplace("snapshot.save", [](const json& d) { return make(SnapshotSave{getString(d, "name")}); });
        m.emplace("snapshot.update",
                  [](const json& d) { return make(SnapshotUpdate{getSnapshotId(d, "snapshotId")}); });
        m.emplace("snapshot.recall",
                  [](const json& d) { return make(SnapshotRecall{getSnapshotId(d, "snapshotId")}); });
        m.emplace("snapshot.delete",
                  [](const json& d) { return make(SnapshotDelete{getSnapshotId(d, "snapshotId")}); });
        m.emplace("snapshot.rename", [](const json& d)
                  { return make(SnapshotRename{getSnapshotId(d, "snapshotId"), getString(d, "name")}); });
        m.emplace("snapshot.move",
                  [](const json& d) { return make(SnapshotMove{getSnapshotId(d, "snapshotId"), getInt(d, "index")}); });
        m.emplace("snapshot.setTrigger",
                  [](const json& d)
                  {
                      SnapshotSetTrigger c;
                      c.snapshotId = getSnapshotId(d, "snapshotId");
                      if (has(d, "midi"))
                      {
                          const auto& midi = d.at("midi");
                          if (getStringOr(midi, "type") != "programChange")
                              bad("midi.type debe ser 'programChange'");
                          c.midi = MidiProgramChange{getInt(midi, "channel"), getInt(midi, "program")};
                      }
                      return make(c);
                  });
        m.emplace(
            "channel.add", [](const json& d)
            { return make(ChannelAdd{getStringOr(d, "name"), getIntArrayOr(d, "in"), getIntArrayOr(d, "out")}); });
        m.emplace("channel.remove", [](const json& d) { return make(ChannelRemove{getChannelId(d, "channelId")}); });
        m.emplace("channel.move", // WS-135
                  [](const json& d) { return make(ChannelMove{getChannelId(d, "channelId"), getInt(d, "index")}); });
        m.emplace("channel.set",
                  [](const json& d)
                  {
                      ChannelSet c;
                      c.channelId = getChannelId(d, "channelId");
                      if (has(d, "gainDb"))
                          c.gainDb = getGainDb(d); // WS-188
                      if (has(d, "mute"))
                          c.mute = getBool(d, "mute");
                      if (has(d, "name"))
                          c.name = getString(d, "name");
                      if (has(d, "color"))
                          c.color = getString(d, "color");
                      if (has(d, "in"))
                          c.in = getIntArray(d, "in");
                      if (has(d, "out"))
                          c.out = getIntArray(d, "out");
                      if (d.contains("outBus")) // WS-165: "chN" o null (quitar); null no cuenta como «ausente»
                          c.outBus = d.at("outBus").is_null() ? ChannelId{} : getChannelId(d, "outBus");
                      if (has(d, "busRole"))
                          c.busRole = getBusRole(d, "busRole");
                      if (has(d, "inputGainDb")) // WS-211
                          c.inputGainDb = getStageGainDb(d, "inputGainDb");
                      // WS-215: la ganancia de salida de la cadena se retiró; se ignora sin leerla (valga lo que
                      // valga) y el motor avisa (`channel.chainOutGainRetired`). `null` cuenta como ausente.
                      c.retiredChainOutGainDb = has(d, "chainOutGainDb");
                      return make(c);
                  });
        m.emplace("session.new", [](const json& d) { return make(SessionNew{getStringOr(d, "name")}); }); // WS-348
        m.emplace("session.load", [](const json& d) { return make(SessionLoad{getString(d, "path")}); });
        m.emplace("session.save",
                  [](const json& d)
                  {
                      SessionSave c;
                      if (has(d, "path"))
                          c.path = getString(d, "path");
                      return make(c);
                  });
        // WS-022: `backend` y `detail` opcionales ({} sigue siendo válido); audio.describeDevice nuevo.
        m.emplace("audio.listDevices",
                  [](const json& d)
                  {
                      AudioListDevices c;
                      c.backend = getStringOr(d, "backend");
                      c.detail = getBoolOr(d, "detail", false);
                      return make(c);
                  });
        m.emplace("audio.describeDevice",
                  [](const json& d)
                  {
                      AudioDescribeDevice c;
                      c.setup.backend = getString(d, "backend");
                      c.setup.inputDevice = getStringOr(d, "inputDevice");
                      c.setup.outputDevice = getStringOr(d, "outputDevice");
                      return make(c);
                  });
        m.emplace("audio.setDevice",
                  [](const json& d)
                  {
                      AudioSetDevice c;
                      c.setup.backend = getString(d, "backend");
                      c.setup.inputDevice = getStringOr(d, "inputDevice");
                      c.setup.outputDevice = getStringOr(d, "outputDevice");
                      c.setup.sampleRate = getNumberOr(d, "sampleRate", 48000.0);
                      c.setup.bufferSize = getIntOr(d, "bufferSize", 64);
                      c.setup.inputChannels = getIntArrayOr(d, "inputChannels");
                      c.setup.outputChannels = getIntArrayOr(d, "outputChannels");
                      return make(c);
                  });
        m.emplace("plugins.list", [](const json&) { return make(PluginsList{}); });
        m.emplace("plugins.scan", [](const json& d) { return make(PluginsScan{getBoolOr(d, "rescanAll", false)}); });
        m.emplace("scanner.start",
                  [](const json& d)
                  {
                      ScannerStart c;
                      c.rescanAll = getBoolOr(d, "rescanAll", false);
                      if (has(d, "formats"))
                      {
                          const auto& formats = field(d, "formats");
                          if (!formats.is_array())
                              bad("el campo 'formats' debe ser una lista");
                          for (const auto& item : formats)
                          {
                              const auto format = item.is_string() ? parsePluginFormat(item.get<std::string>())
                                                                   : std::optional<PluginFormatId>{};
                              if (!format)
                                  bad("'formats' contiene un formato de plugin desconocido");
                              c.formats.push_back(*format);
                          }
                      }
                      if (has(d, "extraPaths"))
                      {
                          const auto& paths = field(d, "extraPaths");
                          if (!paths.is_array())
                              bad("el campo 'extraPaths' debe ser una lista");
                          for (const auto& item : paths)
                          {
                              if (!item.is_string())
                                  bad("'extraPaths' debe contener texto");
                              c.extraPaths.push_back(item.get<std::string>());
                          }
                      }
                      return make(c);
                  });
        m.emplace("scanner.cancel", [](const json&) { return make(ScannerCancel{}); });
        m.emplace("plugins.catalog", [](const json&) { return make(PluginsCatalog{}); });
        m.emplace("meters.subscribe",
                  [](const json& d)
                  {
                      MetersSubscribe c;
                      c.rateHz = getIntOr(d, "rateHz", kMeterRateHz);
                      if (has(d, "points"))
                      {
                          const auto& points = d.at("points");
                          if (!points.is_array())
                              bad("points debe ser una lista");
                          for (const auto& p : points)
                          {
                              if (!p.is_string())
                                  bad("points debe contener textos");
                              c.points.push_back(parseMeterPoint(p.get<std::string>()));
                          }
                      }
                      return make(c);
                  });
        m.emplace("meters.unsubscribe", [](const json&) { return make(MetersUnsubscribe{}); });
        m.emplace("state.get", [](const json&) { return make(StateGet{}); });
        m.emplace("engine.shutdown", [](const json& d)
                  { return make(EngineShutdown{getBoolOr(d, "save", true), getBoolOr(d, "onlyIfLastUi", false)}); });

        // --- WS-025: routing libre, modo SHOW, control externo y lista negra ---
        m.emplace("routing.connect",
                  [](const json& d)
                  {
                      return make(RoutingConnect{getChannelId(d, "channelId"), getEndpoint(d, "from"),
                                                 getEndpoint(d, "to"), getPort(d)});
                  });
        m.emplace("routing.disconnect",
                  [](const json& d)
                  {
                      return make(RoutingDisconnect{getChannelId(d, "channelId"), getEndpoint(d, "from"),
                                                    getEndpoint(d, "to"), getPort(d)});
                  });
        m.emplace("routing.addNode",
                  [](const json& d)
                  {
                      if (getStringOr(d, "kind", "sum") != "sum")
                          bad("kind debe ser 'sum'");
                      return make(RoutingAddNode{getChannelId(d, "channelId"), HostNodeKind::Sum});
                  });
        m.emplace("routing.removeNode", [](const json& d)
                  { return make(RoutingRemoveNode{getChannelId(d, "channelId"), getHostNodeId(d, "nodeId")}); });
        m.emplace("send.add",
                  [](const json& d)
                  {
                      SendAdd c;
                      c.channelId = getChannelId(d, "channelId");
                      const auto& to = field(d, "to");
                      if (has(to, "bus") == has(to, "sidechain"))
                          bad("'to' necesita exactamente uno de 'bus' o 'sidechain'");
                      if (has(to, "bus"))
                          c.toBus = getChannelId(to, "bus");
                      else
                          c.toSidechain = getPluginId(to, "sidechain");
                      c.pre = getBoolOr(d, "pre", false);
                      if (has(d, "gainDb"))
                          c.gainDb = getFiniteGain(d);
                      if (has(d, "mute"))
                          c.mute = getBool(d, "mute");
                      if (has(d, "from")) // WS-165: toma del envío; null = la clásica, como si no viniera
                          c.from = getEndpoint(d, "from");
                      return make(c);
                  });
        m.emplace("send.remove", [](const json& d)
                  { return make(SendRemove{getChannelId(d, "channelId"), getHostNodeId(d, "nodeId")}); });
        m.emplace("send.set",
                  [](const json& d)
                  {
                      SendSet c;
                      c.channelId = getChannelId(d, "channelId");
                      c.nodeId = getHostNodeId(d, "nodeId");
                      if (has(d, "gainDb"))
                          c.gainDb = getGainDb(d); // WS-188
                      if (has(d, "mute"))
                          c.mute = getBool(d, "mute");
                      if (has(d, "pre"))
                          c.pre = getBool(d, "pre");
                      if (has(d, "to")) // WS-161: nuevo destino, misma forma que en send.add
                      {
                          const auto& to = field(d, "to");
                          if (has(to, "bus") == has(to, "sidechain"))
                              bad("'to' necesita exactamente uno de 'bus' o 'sidechain'");
                          if (has(to, "bus"))
                              c.toBus = getChannelId(to, "bus");
                          else
                              c.toSidechain = getPluginId(to, "sidechain");
                      }
                      if (d.contains("from")) // WS-165: toma nueva; null = volver a la clásica
                          c.from = d.at("from").is_null() ? std::optional<Endpoint>{}
                                                          : std::optional<Endpoint>{getEndpoint(d, "from")};
                      return make(c);
                  });
        m.emplace("channel.addBus",
                  [](const json& d)
                  {
                      ChannelAddBus c;
                      c.name = getStringOr(d, "name");
                      c.width = getIntOr(d, "width", 2);
                      c.out = getIntArrayOr(d, "out");
                      if (has(d, "plugin")) // WS-161: plugin y envío en la misma orden
                          c.plugin = parsePluginRef(field(d, "plugin"));
                      if (has(d, "sendFrom"))
                      {
                          const auto& from = field(d, "sendFrom");
                          BusSendFrom send;
                          send.channelId = getChannelId(from, "channelId");
                          send.pre = getBoolOr(from, "pre", false);
                          if (has(from, "gainDb"))
                              send.gainDb = getFiniteGain(from);
                          if (has(from, "mute"))
                              send.mute = getBool(from, "mute");
                          c.sendFrom = send;
                      }
                      if (has(d, "busRole")) // WS-165
                          c.busRole = getBusRole(d, "busRole");
                      if (has(d, "outFrom"))
                          c.outFrom = getChannelId(d, "outFrom");
                      return make(c);
                  });
        m.emplace("routing.toLinear",
                  [](const json& d) { return make(RoutingToLinear{getChannelId(d, "channelId")}); });
        m.emplace("show.set", [](const json& d) { return make(ShowSet{getBool(d, "on")}); });
        m.emplace("panic.set", [](const json& d) { return make(PanicSet{getBool(d, "on")}); });      // WS-050 (a)
        m.emplace("network.set", [](const json& d) { return make(NetworkSet{getBool(d, "lan")}); }); // WS-037
        m.emplace("control.devices", [](const json&) { return make(ControlDevices{}); });
        m.emplace("control.setDevice", [](const json& d) { return make(ControlSetDevice{getStringOr(d, "device")}); });
        m.emplace("control.setOsc",
                  [](const json& d)
                  {
                      ControlSetOsc c;
                      c.osc.enabled = getBool(d, "enabled");
                      c.osc.inPort = getPortNumber(d, "inPort", 9000, 0);
                      c.osc.outHost = getStringOr(d, "outHost");
                      c.osc.outPort = getPortNumber(d, "outPort", 9001, 1);
                      return make(c);
                  });
        m.emplace("control.learn.start",
                  [](const json& d)
                  {
                      ControlLearnStart c;
                      c.action = getControlAction(d, "action");
                      c.label = getStringOr(d, "label");
                      return make(c);
                  });
        m.emplace("control.learn.cancel", [](const json&) { return make(ControlLearnCancel{}); });
        m.emplace("control.binding.add",
                  [](const json& d)
                  {
                      ControlBindingAdd c;
                      c.source = getMidiSource(d, "source");
                      c.action = getControlAction(d, "action");
                      c.label = getStringOr(d, "label");
                      return make(c);
                  });
        m.emplace("control.binding.update",
                  [](const json& d)
                  {
                      ControlBindingUpdate c;
                      c.bindingId = getBindingId(d, "bindingId");
                      if (has(d, "source"))
                          c.source = getMidiSource(d, "source");
                      if (has(d, "action"))
                          c.action = getControlAction(d, "action");
                      if (has(d, "label"))
                          c.label = getString(d, "label");
                      return make(c);
                  });
        m.emplace("control.binding.remove",
                  [](const json& d) { return make(ControlBindingRemove{getBindingId(d, "bindingId")}); });
        m.emplace("scanner.blacklist", [](const json&) { return make(ScannerBlacklist{}); });
        m.emplace("scanner.unblacklist", [](const json& d) { return make(ScannerUnblacklist{getString(d, "path")}); });
        // --- WS-038 ---
        m.emplace("chain.exportRfx",
                  [](const json& d)
                  {
                      return make(ChainExportRfx{getChannelId(d, "channelId"), getString(d, "path"),
                                                 getBoolOr(d, "includeState", false)});
                  });
        m.emplace("chain.importRfx",
                  [](const json& d)
                  {
                      ChainImportRfx c{getChannelId(d, "channelId"), getString(d, "path"), std::nullopt};
                      if (has(d, "slot"))
                          c.slot = getInt(d, "slot");
                      return make(std::move(c));
                  });
        // --- fin WS-038 ---
        // --- WS-025 (b) ---
        m.emplace("channel.solo",
                  [](const json& d) { return make(ChannelSolo{getChannelId(d, "channelId"), getBool(d, "solo")}); });
        m.emplace("audio.resetXruns", [](const json&) { return make(AudioResetXruns{}); });
        // WS-219 (b2): «Escuchar entrada»
        m.emplace("channel.listenInput", [](const json& d)
                  { return make(ChannelListenInput{getChannelId(d, "channelId"), getBool(d, "on")}); });
        m.emplace("plugin.listenBypass", // WS-220 (a)
                  [](const json& d) { return make(PluginListenBypass{getPluginId(d, "pluginId"), getBool(d, "on")}); });
        // WS-252 (b): bus de escucha; `point` se valida en el editor de sesión (protocol.badMessage)
        m.emplace("listen.set",
                  [](const json& d)
                  {
                      ListenSet c;
                      if (has(d, "out"))
                          c.out = getIntArray(d, "out");
                      if (has(d, "point"))
                          c.point = getString(d, "point");
                      if (has(d, "gainDb"))
                          c.gainDb = getGainDb(d);
                      return make(std::move(c));
                  });
        m.emplace("listen.clear", [](const json&) { return make(ListenClear{}); });
        // WS-249 (a)
        m.emplace("session.revert", [](const json&) { return make(SessionRevert{}); });
        m.emplace("session.recent.remove",
                  [](const json& d) { return make(SessionRecentRemove{getString(d, "path")}); });
        m.emplace("session.recent.clear", [](const json&) { return make(SessionRecentClear{}); });
        // WS-153: historial de cortes de audio (sólo lectura)
        m.emplace("audio.xrunLog", [](const json& d) { return make(AudioXrunLog{getUInt64Or(d, "sinceSeq", 0)}); });
        // WS-159: procesos del sistema por CPU (sólo lectura); `top` se acota a 1-50
        m.emplace("system.processes",
                  [](const json& d)
                  {
                      auto sort = getStringOr(d, "sort");
                      if (sort.empty())
                          sort = "cpu";
                      if (sort != "cpu" && sort != "memory")
                          bad("el campo 'sort' debe ser \"cpu\" o \"memory\"");
                      return make(SystemProcesses{std::clamp(getIntOr(d, "top", 15), 1, 50), std::move(sort)});
                  });
        m.emplace("snapshot.setColour", [](const json& d)
                  { return make(SnapshotSetColour{getSnapshotId(d, "snapshotId"), getUInt32(d, "argb")}); });
        m.emplace("snapshot.setKeyTrigger", [](const json& d)
                  { return make(SnapshotSetKeyTrigger{getSnapshotId(d, "snapshotId"), getStringOr(d, "key")}); });
        // --- WS-048 (a) ---
        m.emplace("session.set",
                  [](const json& d)
                  {
                      SessionSet c;
                      if (has(d, "latencyBudgetMs"))
                          c.latencyBudgetMs = static_cast<float>(getNumber(d, "latencyBudgetMs"));
                      return make(c);
                  });
        // --- fin WS-048 (a) ---
        // --- WS-051 (a) ---
        m.emplace("diagnostics.report",
                  [](const json& d)
                  {
                      DiagnosticsReport c;
                      c.format = getDiagnosticsFormat(d);
                      c.includeNotices = getBoolOr(d, "includeNotices", true);
                      return make(c);
                  });
        m.emplace("diagnostics.save",
                  [](const json& d)
                  {
                      DiagnosticsSave c;
                      c.format = getDiagnosticsFormat(d);
                      c.includeNotices = getBoolOr(d, "includeNotices", true);
                      if (has(d, "path"))
                          c.path = getString(d, "path");
                      return make(c);
                  });
        // --- fin WS-051 (a) ---
        // --- WS-054 ---
        m.emplace("audio.loopback.start",
                  [](const json& d)
                  {
                      AudioLoopbackStart c;
                      for (const char* key : {"output", "input"})
                          if (has(d, key))
                          {
                              const int channel = getInt(d, key);
                              if (channel < 1)
                                  bad(std::string("el campo '") + key + "' es un canal físico desde 1");
                              (std::string_view(key) == "output" ? c.output : c.input) = channel;
                          }
                      if (has(d, "levelDb"))
                      {
                          const double level = getNumber(d, "levelDb");
                          if (!(level >= -40.0 && level <= -6.0))
                              bad("el campo 'levelDb' debe estar entre -40 y -6 dBFS");
                          c.levelDb = static_cast<float>(level);
                      }
                      return make(c);
                  });
        m.emplace("audio.loopback.cancel", [](const json&) { return make(AudioLoopbackCancel{}); });
        // --- fin WS-054 ---
        m.emplace("plugin.copy",
                  [](const json& d)
                  {
                      PluginCopy c;
                      c.nodeId = getPluginId(d, "nodeId");
                      c.channelId = getChannelId(d, "channelId");
                      if (has(d, "slot"))
                          c.slot = getInt(d, "slot");
                      return make(c);
                  });
        // --- fin WS-025 (b) ---
        return m;
    }();
    return parsers;
}

// --- Comandos: struct -> JSON ------------------------------------------------------------------------------------

struct CommandToJson
{
    json operator()(const ParamSet& c) const
    {
        return {{"nodeId", toString(c.nodeId)}, {"paramId", toString(c.paramId)}, {"value", c.value}};
    }
    json operator()(const ParamGesture& c) const
    {
        return {{"nodeId", toString(c.nodeId)},
                {"paramId", toString(c.paramId)},
                {"phase", c.phase == GesturePhase::Begin ? "begin" : "end"}};
    }
    json operator()(const PluginLoad& c) const
    {
        json d{{"channelId", toString(c.channelId)}, {"ref", pluginRefJson(c.ref)}};
        if (c.slot)
            d["slot"] = *c.slot;
        if (c.place && c.place->kind != PluginPlace::Kind::BeforeFader) // WS-202
            d["place"] = json::object({{c.place->kind == PluginPlace::Kind::After ? "after" : "parallelWith",
                                        endpointToString(c.place->anchor)}});
        return d;
    }
    json operator()(const PluginRemove& c) const
    {
        return {{"nodeId", toString(c.nodeId)}};
    }
    json operator()(const PluginMove& c) const
    {
        return {{"nodeId", toString(c.nodeId)}, {"channelId", toString(c.channelId)}, {"slot", c.slot}};
    }
    json operator()(const PluginBypass& c) const
    {
        return {{"nodeId", toString(c.nodeId)}, {"bypass", c.bypass}};
    }
    json operator()(const PluginReplace& c) const
    {
        return {{"nodeId", toString(c.nodeId)}, {"ref", pluginRefJson(c.ref)}};
    }
    json operator()(const PluginRename& c) const
    {
        return {{"nodeId", toString(c.nodeId)}, {"label", c.label}};
    }
    static json focusJson(const EditorFocus& focus)
    {
        return {{"bringToFront", focus.bringToFront}, {"clientPid", focus.clientPid}};
    }
    /// WS-123: `ownerWindow` sólo si hay dueño (clientes y motores anteriores sin cambios).
    static void writeOwner(json& out, const EditorFocus& focus)
    {
        if (focus.ownerWindow != 0)
            out["ownerWindow"] = focus.ownerWindow;
    }
    /// WS-115: `fit` y `maxScale` sólo se escriben si no son los de por defecto (clientes 1.0 sin cambios).
    static void writeFit(json& out, const EditorPlacement& placement)
    {
        if (placement.fit == EditorFit::None)
            out["fit"] = "none";
        if (placement.maxScale != 1.0)
            out["maxScale"] = placement.maxScale;
    }
    json operator()(const EditorOpen& c) const
    {
        json out = {{"nodeId", toString(c.nodeId)},
                    {"bounds",
                     {{"x", c.placement.x},
                      {"y", c.placement.y},
                      {"width", c.placement.width},
                      {"height", c.placement.height}}},
                    {"display", c.placement.display},
                    {"fullscreen", c.placement.fullscreen},
                    {"focus", focusJson(c.focus)}};
        if (c.placement.frame == EditorFrame::None) // WS-086 (b): "native" es lo de siempre y no se escribe
            out["frame"] = "none";
        writeFit(out, c.placement); // WS-115
        writeOwner(out, c.focus);   // WS-123
        return out;
    }
    json operator()(const EditorShow& c) const
    {
        json out = {{"nodeId", toString(c.nodeId)}, {"focus", focusJson(c.focus)}};
        if (c.placement)
        {
            out["bounds"] = {{"x", c.placement->x},
                             {"y", c.placement->y},
                             {"width", c.placement->width},
                             {"height", c.placement->height}};
            out["display"] = c.placement->display;
            out["fullscreen"] = c.placement->fullscreen;
            writeFit(out, *c.placement); // WS-115
        }
        writeOwner(out, c.focus); // WS-123
        return out;
    }
    json operator()(const EditorHide& c) const
    {
        return {{"nodeId", toString(c.nodeId)}};
    }
    json operator()(const EditorClose& c) const
    {
        return {{"nodeId", toString(c.nodeId)}};
    }
    json operator()(const SnapshotSave& c) const
    {
        return {{"name", c.name}};
    }
    json operator()(const SnapshotUpdate& c) const
    {
        return {{"snapshotId", toString(c.snapshotId)}};
    }
    json operator()(const SnapshotRecall& c) const
    {
        return {{"snapshotId", toString(c.snapshotId)}};
    }
    json operator()(const SnapshotDelete& c) const
    {
        return {{"snapshotId", toString(c.snapshotId)}};
    }
    json operator()(const SnapshotRename& c) const
    {
        return {{"snapshotId", toString(c.snapshotId)}, {"name", c.name}};
    }
    json operator()(const SnapshotMove& c) const
    {
        return {{"snapshotId", toString(c.snapshotId)}, {"index", c.index}};
    }
    json operator()(const SnapshotSetTrigger& c) const
    {
        json d{{"snapshotId", toString(c.snapshotId)}, {"midi", nullptr}};
        if (c.midi)
            d["midi"] = {{"type", "programChange"}, {"channel", c.midi->channel}, {"program", c.midi->program}};
        return d;
    }
    json operator()(const ChannelAdd& c) const
    {
        return {{"name", c.name}, {"in", c.in}, {"out", c.out}};
    }
    json operator()(const ChannelRemove& c) const
    {
        return {{"channelId", toString(c.channelId)}};
    }
    json operator()(const ChannelMove& c) const // WS-135
    {
        return {{"channelId", toString(c.channelId)}, {"index", c.index}};
    }
    json operator()(const ChannelSet& c) const
    {
        json d{{"channelId", toString(c.channelId)}};
        if (c.gainDb)
            d["gainDb"] = *c.gainDb;
        if (c.mute)
            d["mute"] = *c.mute;
        if (c.name)
            d["name"] = *c.name;
        if (c.color)
            d["color"] = *c.color;
        if (c.in)
            d["in"] = *c.in;
        if (c.out)
            d["out"] = *c.out;
        if (c.outBus) // WS-165
            d["outBus"] = c.outBus->isValid() ? json(toString(*c.outBus)) : json(nullptr);
        if (c.busRole)
            d["busRole"] = busRoleToString(*c.busRole);
        if (c.inputGainDb) // WS-211
            d["inputGainDb"] = *c.inputGainDb;
        if (c.retiredChainOutGainDb) // WS-215: sólo para reproducir la orden de un cliente antiguo (tests)
            d["chainOutGainDb"] = 0.0;
        return d;
    }
    json operator()(const SessionNew& c) const
    {
        json d = json::object();
        if (!c.name.empty()) // WS-348: aditivo; sin nombre, `data` queda vacío como antes
            d["name"] = c.name;
        return d;
    }
    json operator()(const SessionLoad& c) const
    {
        return {{"path", c.path}};
    }
    json operator()(const SessionSave& c) const
    {
        json d = json::object();
        if (c.path)
            d["path"] = *c.path;
        return d;
    }
    json operator()(const AudioListDevices& c) const
    {
        json d = json::object(); // WS-022: sin campos = la forma de siempre ({})
        if (!c.backend.empty())
            d["backend"] = c.backend;
        if (c.detail)
            d["detail"] = true;
        return d;
    }
    json operator()(const AudioSetDevice& c) const
    {
        return {{"backend", c.setup.backend},
                {"inputDevice", c.setup.inputDevice},
                {"outputDevice", c.setup.outputDevice},
                {"sampleRate", c.setup.sampleRate},
                {"bufferSize", c.setup.bufferSize},
                {"inputChannels", c.setup.inputChannels},
                {"outputChannels", c.setup.outputChannels}};
    }
    json operator()(const AudioDescribeDevice& c) const // WS-022
    {
        return {
            {"backend", c.setup.backend}, {"inputDevice", c.setup.inputDevice}, {"outputDevice", c.setup.outputDevice}};
    }
    json operator()(const PluginsList&) const
    {
        return json::object();
    }
    json operator()(const PluginsScan& c) const
    {
        return {{"rescanAll", c.rescanAll}};
    }
    json operator()(const ScannerStart& c) const
    {
        json formats = json::array();
        for (const auto format : c.formats)
            formats.push_back(std::string(toString(format)));
        return {{"formats", formats}, {"extraPaths", c.extraPaths}, {"rescanAll", c.rescanAll}};
    }
    json operator()(const ScannerCancel&) const
    {
        return json::object();
    }
    json operator()(const PluginsCatalog&) const
    {
        return json::object();
    }
    json operator()(const MetersSubscribe& c) const
    {
        json points = json::array();
        for (const auto point : c.points)
            points.push_back(std::string(meterPointName(point)));
        return {{"rateHz", c.rateHz}, {"points", points}};
    }
    json operator()(const MetersUnsubscribe&) const
    {
        return json::object();
    }
    json operator()(const StateGet&) const
    {
        return json::object();
    }
    json operator()(const EngineShutdown& c) const
    {
        json data = {{"save", c.save}};
        if (c.onlyIfLastUi) // WS-198: sólo aparece cuando es true
            data["onlyIfLastUi"] = true;
        return data;
    }
    // --- WS-025 ---
    static const char* portName(InputPort port)
    {
        return port == InputPort::Sidechain ? "sidechain" : "main";
    }
    json operator()(const RoutingConnect& c) const
    {
        return {{"channelId", toString(c.channelId)},
                {"from", endpointToString(c.from)},
                {"to", endpointToString(c.to)},
                {"port", portName(c.port)}};
    }
    json operator()(const RoutingDisconnect& c) const
    {
        return {{"channelId", toString(c.channelId)},
                {"from", endpointToString(c.from)},
                {"to", endpointToString(c.to)},
                {"port", portName(c.port)}};
    }
    json operator()(const RoutingAddNode& c) const
    {
        return {{"channelId", toString(c.channelId)}, {"kind", "sum"}};
    }
    json operator()(const RoutingRemoveNode& c) const
    {
        return {{"channelId", toString(c.channelId)}, {"nodeId", hostNodeToString(c.nodeId)}};
    }
    json operator()(const SendAdd& c) const
    {
        json to = json::object();
        if (c.toSidechain.isValid())
            to["sidechain"] = toString(c.toSidechain);
        else
            to["bus"] = toString(c.toBus);
        json d{{"channelId", toString(c.channelId)}, {"to", to}, {"pre", c.pre}};
        if (c.gainDb)
            d["gainDb"] = *c.gainDb;
        if (c.mute)
            d["mute"] = *c.mute;
        if (c.from) // WS-165
            d["from"] = endpointToString(*c.from);
        return d;
    }
    json operator()(const SendRemove& c) const
    {
        return {{"channelId", toString(c.channelId)}, {"nodeId", hostNodeToString(c.nodeId)}};
    }
    json operator()(const SendSet& c) const
    {
        json d{{"channelId", toString(c.channelId)}, {"nodeId", hostNodeToString(c.nodeId)}};
        if (c.gainDb)
            d["gainDb"] = *c.gainDb;
        if (c.mute)
            d["mute"] = *c.mute;
        if (c.pre)
            d["pre"] = *c.pre;
        if (c.hasTarget())
        {
            json to = json::object();
            if (c.toSidechain.isValid())
                to["sidechain"] = toString(c.toSidechain);
            else
                to["bus"] = toString(c.toBus);
            d["to"] = std::move(to);
        }
        if (c.from) // WS-165: dentro vacío = null (volver a la toma clásica)
            d["from"] = *c.from ? json(endpointToString(**c.from)) : json(nullptr);
        return d;
    }
    json operator()(const ChannelAddBus& c) const
    {
        json d{{"name", c.name}, {"width", c.width}, {"out", c.out}};
        if (c.plugin)
            d["plugin"] = pluginRefJson(*c.plugin);
        if (c.sendFrom)
        {
            json from{{"channelId", toString(c.sendFrom->channelId)}, {"pre", c.sendFrom->pre}};
            if (c.sendFrom->gainDb)
                from["gainDb"] = *c.sendFrom->gainDb;
            if (c.sendFrom->mute)
                from["mute"] = *c.sendFrom->mute;
            d["sendFrom"] = std::move(from);
        }
        if (c.busRole) // WS-165
            d["busRole"] = busRoleToString(*c.busRole);
        if (c.outFrom.isValid())
            d["outFrom"] = toString(c.outFrom);
        return d;
    }
    json operator()(const RoutingToLinear& c) const
    {
        return {{"channelId", toString(c.channelId)}};
    }
    json operator()(const ShowSet& c) const
    {
        return {{"on", c.on}};
    }
    json operator()(const PanicSet& c) const // WS-050 (a)
    {
        return {{"on", c.on}};
    }
    json operator()(const DiagnosticsReport& c) const // WS-051 (a)
    {
        return {{"format", c.format}, {"includeNotices", c.includeNotices}};
    }
    json operator()(const DiagnosticsSave& c) const // WS-051 (a)
    {
        json d = {{"format", c.format}, {"includeNotices", c.includeNotices}};
        if (c.path)
            d["path"] = *c.path;
        return d;
    }
    json operator()(const AudioLoopbackStart& c) const // WS-054
    {
        json d = json::object();
        if (c.output)
            d["output"] = *c.output;
        if (c.input)
            d["input"] = *c.input;
        if (c.levelDb)
            d["levelDb"] = *c.levelDb;
        return d;
    }
    json operator()(const AudioLoopbackCancel&) const // WS-054
    {
        return json::object();
    }
    json operator()(const PluginThumbnail& c) const // WS-086 (b)
    {
        json d = json::object();
        if (c.nodeId)
            d["nodeId"] = toString(*c.nodeId);
        if (c.ref)
            d["ref"] = pluginRefJson(*c.ref);
        d["maxWidth"] = c.maxWidth;
        d["refresh"] = c.refresh;
        return d;
    }
    json operator()(const NetworkSet& c) const // WS-037
    {
        return {{"lan", c.lan}};
    }
    json operator()(const ControlDevices&) const
    {
        return json::object();
    }
    json operator()(const ControlSetDevice& c) const
    {
        return {{"device", c.device}};
    }
    json operator()(const ControlSetOsc& c) const
    {
        return {{"enabled", c.osc.enabled},
                {"inPort", c.osc.inPort},
                {"outHost", c.osc.outHost},
                {"outPort", c.osc.outPort}};
    }
    json operator()(const ControlLearnStart& c) const
    {
        return {{"action", actionJson(c.action)}, {"label", c.label}};
    }
    json operator()(const ControlLearnCancel&) const
    {
        return json::object();
    }
    json operator()(const ControlBindingAdd& c) const
    {
        return {{"source", toString(c.source)}, {"action", actionJson(c.action)}, {"label", c.label}};
    }
    json operator()(const ControlBindingUpdate& c) const
    {
        json d{{"bindingId", bindingIdToString(c.bindingId)}};
        if (c.source)
            d["source"] = toString(*c.source);
        if (c.action)
            d["action"] = actionJson(*c.action);
        if (c.label)
            d["label"] = *c.label;
        return d;
    }
    json operator()(const ControlBindingRemove& c) const
    {
        return {{"bindingId", bindingIdToString(c.bindingId)}};
    }
    json operator()(const ScannerBlacklist&) const
    {
        return json::object();
    }
    json operator()(const ScannerUnblacklist& c) const
    {
        return {{"path", c.path}};
    }
    // --- WS-025 (b) ---
    json operator()(const ChannelSolo& c) const
    {
        return {{"channelId", toString(c.channelId)}, {"solo", c.solo}};
    }
    json operator()(const AudioResetXruns&) const
    {
        return json::object();
    }
    json operator()(const ChannelListenInput& c) const // WS-219 (b2)
    {
        return {{"channelId", toString(c.channelId)}, {"on", c.on}};
    }
    json operator()(const PluginListenBypass& c) const // WS-220 (a)
    {
        return {{"pluginId", toString(c.pluginId)}, {"on", c.on}};
    }
    json operator()(const ListenSet& c) const // WS-252 (b)
    {
        json d = json::object();
        if (c.out)
            d["out"] = *c.out;
        if (c.point)
            d["point"] = *c.point;
        if (c.gainDb)
            d["gainDb"] = *c.gainDb;
        return d;
    }
    json operator()(const ListenClear&) const // WS-252 (b)
    {
        return json::object();
    }
    json operator()(const SessionRevert&) const // WS-249 (a)
    {
        return json::object();
    }
    json operator()(const SessionRecentRemove& c) const // WS-249 (a)
    {
        return {{"path", c.path}};
    }
    json operator()(const SessionRecentClear&) const // WS-249 (a)
    {
        return json::object();
    }
    json operator()(const ExtensionCommand& c) const // WS-260 (e1): `data` ya es JSON válido (lo escribió el códec)
    {
        if (c.data.empty())
            return json::object();
        return parseJsonText(c.data);
    }
    json operator()(const AudioXrunLog& c) const // WS-153
    {
        return {{"sinceSeq", c.sinceSeq}};
    }
    json operator()(const SystemProcesses& c) const // WS-159
    {
        return {{"top", c.top}, {"sort", c.sort}};
    }
    json operator()(const SnapshotSetColour& c) const
    {
        return {{"snapshotId", toString(c.snapshotId)}, {"argb", c.argb}};
    }
    json operator()(const SnapshotSetKeyTrigger& c) const
    {
        return {{"snapshotId", toString(c.snapshotId)}, {"key", c.key}};
    }
    // --- WS-048 (a) ---
    json operator()(const SessionSet& c) const
    {
        json d = json::object();
        if (c.latencyBudgetMs)
            d["latencyBudgetMs"] = *c.latencyBudgetMs;
        return d;
    }
    // --- fin WS-048 (a) ---
    json operator()(const PluginCopy& c) const
    {
        json d{{"nodeId", toString(c.nodeId)}, {"channelId", toString(c.channelId)}};
        if (c.slot)
            d["slot"] = *c.slot;
        return d;
    }
    // --- fin WS-025 (b) ---
    // --- WS-038 ---
    json operator()(const ChainExportRfx& c) const
    {
        json d{{"channelId", toString(c.channelId)}, {"path", c.path}};
        if (c.includeState)
            d["includeState"] = true;
        return d;
    }
    json operator()(const ChainImportRfx& c) const
    {
        json d{{"channelId", toString(c.channelId)}, {"path", c.path}};
        if (c.slot)
            d["slot"] = *c.slot;
        return d;
    }
    // --- fin WS-038 ---
};

// --- Sobre común -------------------------------------------------------------------------------------------------

json envelope(std::string_view type, json data, std::optional<std::uint64_t> id = std::nullopt)
{
    json message{{"type", std::string(type)}, {"data", std::move(data)}};
    if (id)
        message["id"] = *id;
    return message;
}

json errorInfoJson(const ErrorInfo& error)
{
    // WS-260 (e1): un código de módulo viaja en `code` en lugar del de core
    json result{{"code", error.moduleCode.empty() ? std::string(toString(error.code)) : error.moduleCode},
                {"message", error.message}};
    if (!error.details.empty())
        result["details"] = parseJsonText(error.details);
    if (!error.args.empty()) // WS-334: sólo los errores con forma en los catálogos del motor
        if (auto args = json::parse(error.args, nullptr, false); args.is_object())
            result["args"] = std::move(args); // un texto ilegible o que no es un objeto no se escribe
    return result;
}

ErrorInfo errorInfoFrom(const json& object)
{
    ErrorInfo info;
    const auto codeText = getString(object, "code");
    const auto code = parseErrorCode(codeText);
    info.code = code.value_or(ErrorCode::Internal);
    if (!code)
        info.moduleCode = codeText; // WS-260 (e1): un código que no es de core es de un módulo
    info.message = getStringOr(object, "message");
    if (has(object, "details"))
        info.details = toJsonText(object.at("details"));
    if (has(object, "args") && object.at("args").is_object()) // WS-334: sólo se acepta un objeto
        info.args = toJsonText(object.at("args"));
    return info;
}

// --- Medidores ---------------------------------------------------------------------------------------------------

json meterPair(const MeterReading& reading)
{
    return json::array({reading.peak, reading.rms});
}

json metersJson(const MetersFrame& frame)
{
    json in = json::array();
    json out = json::array();
    json channels = json::object();
    json plugins = json::object();
    json channelsIn = json::object(); // WS-211: sólo con dato; «sin dato» no viaja (la clave del canal falta)
    json listen = json::array();      // WS-252: nivel de la escucha (trim del bus de escucha), por lane
    const auto setPhysical = [](json& list, std::uint32_t owner, const MeterReading& reading)
    {
        if (owner == 0)
            return;
        while (list.size() < owner)
            list.push_back(json::array({0.0, 0.0}));
        list[owner - 1] = meterPair(reading);
    };
    const auto setLane =
        [](json& object, std::uint32_t ownerValue, bool isChannel, std::uint16_t lane, const MeterReading& reading)
    {
        const auto name = isChannel ? toString(ChannelId{ownerValue}) : toString(PluginId{ownerValue});
        auto& lanes = object[name];
        if (!lanes.is_array())
            lanes = json::array();
        while (lanes.size() <= lane)
            lanes.push_back(json::array({0.0, 0.0}));
        lanes[lane] = meterPair(reading);
    };
    // WS-211 (QA H6): una lectura de etapa con dato va a su carril; un carril que falta se deja en null y el canal
    // entero se quita al final (también si es un carril sin dato): «sin dato» nunca viaja como [0, 0] (silencio).
    const auto setStageLane =
        [](json& object, std::uint32_t ownerValue, std::uint16_t lane, const MeterReading& reading)
    {
        auto& lanes = object[toString(ChannelId{ownerValue})];
        if (!lanes.is_array())
            lanes = json::array();
        while (lanes.size() <= lane)
            lanes.push_back(nullptr);
        lanes[lane] = hasMeterData(reading) ? meterPair(reading) : json(nullptr);
    };
    const auto dropIncomplete = [](json& object)
    {
        for (auto it = object.begin(); it != object.end();)
        {
            const bool hole = std::any_of(it->begin(), it->end(), [](const json& lane) { return lane.is_null(); });
            it = hole ? object.erase(it) : std::next(it);
        }
    };
    for (const auto& reading : frame.readings)
    {
        switch (reading.key.point)
        {
        case MeterPoint::PhysicalInput:
            setPhysical(in, reading.key.owner, reading);
            break;
        case MeterPoint::PhysicalOutput:
            setPhysical(out, reading.key.owner, reading);
            break;
        case MeterPoint::ChannelPost:
            if (reading.key.owner == kListenChannelId.value) // WS-252 (CA-a7): el nivel de escucha, aparte
            {
                while (listen.size() <= reading.key.lane)
                    listen.push_back(json::array({0.0, 0.0}));
                listen[reading.key.lane] = meterPair(reading);
            }
            else
                setLane(channels, reading.key.owner, true, reading.key.lane, reading);
            break;
        case MeterPoint::PluginOutput:
            setLane(plugins, reading.key.owner, false, reading.key.lane, reading);
            break;
        case MeterPoint::ChannelInput: // WS-211: «sin dato» (kMeterNoData) no viaja como un nivel: la clave falta
            if (reading.key.owner != kListenChannelId.value) // WS-252: la entrada del bus de escucha no es un canal
                setStageLane(channelsIn, reading.key.owner, reading.key.lane, reading);
            break;
        case MeterPoint::RetiredChainOutput: // WS-215: el motor no lo produce; si llegara, no viaja
            break;
        }
    }
    dropIncomplete(channelsIn);
    json result = {{"seq", frame.seq}, {"in", in}, {"out", out}, {"channels", channels}, {"plugins", plugins}};
    // WS-211: la clave de etapa sólo sale cuando trae algún canal con dato, así que un cuadro sin ella es idéntico al
    // de antes de la ganancia de etapa. WS-215: `chainsOut` ya no sale nunca.
    if (!channelsIn.empty())
        result["channelsIn"] = std::move(channelsIn);
    // WS-252 (CA-a7): `listen` sólo con escucha designada (el motor la manda entonces siempre, en silencio sin solos):
    // un cuadro sin escucha es idéntico al de antes.
    if (!listen.empty())
        result["listen"] = std::move(listen);
    return result;
}

MeterReading readingFrom(const json& pair, MeterKey key)
{
    MeterReading reading;
    reading.key = key;
    if (pair.is_array() && pair.size() >= 2)
    {
        reading.peak = pair[0].get<float>();
        reading.rms = pair[1].get<float>();
    }
    return reading;
}

MetersFrame metersFrom(const json& d)
{
    MetersFrame frame;
    frame.seq = d.value("seq", std::uint64_t{0});
    const auto physical = [&](const char* key, MeterPoint point)
    {
        if (!d.contains(key) || !d.at(key).is_array())
            return;
        std::uint32_t owner = 1;
        for (const auto& pair : d.at(key))
            frame.readings.push_back(readingFrom(pair, MeterKey{point, owner++, 0}));
    };
    physical("in", MeterPoint::PhysicalInput);
    physical("out", MeterPoint::PhysicalOutput);
    const auto owned = [&](const char* key, MeterPoint point, bool isChannel)
    {
        if (!d.contains(key) || !d.at(key).is_object())
            return;
        for (const auto& [name, lanes] : d.at(key).items())
        {
            const auto owner = isChannel ? parseChannelId(name).value_or(ChannelId{}).value
                                         : parsePluginId(name).value_or(PluginId{}).value;
            std::uint16_t lane = 0;
            for (const auto& pair : lanes)
                frame.readings.push_back(readingFrom(pair, MeterKey{point, owner, lane++}));
        }
    };
    owned("channels", MeterPoint::ChannelPost, true);
    owned("plugins", MeterPoint::PluginOutput, false);
    owned("channelsIn", MeterPoint::ChannelInput, true);   // WS-211 (WS-215: `chainsOut` ya no se lee)
    if (d.contains("listen") && d.at("listen").is_array()) // WS-252: nivel de la escucha
    {
        std::uint16_t lane = 0;
        for (const auto& pair : d.at("listen"))
            frame.readings.push_back(
                readingFrom(pair, MeterKey{MeterPoint::ChannelPost, kListenChannelId.value, lane++}));
    }
    return frame;
}

// --- Parseo con envoltorio común ---------------------------------------------------------------------------------

struct ParsedEnvelope
{
    std::string type;
    std::optional<std::uint64_t> id;
    json data;
};

ParsedEnvelope parseEnvelope(std::string_view text)
{
    const auto root = json::parse(text, nullptr, false);
    if (root.is_discarded() || !root.is_object())
        bad("el mensaje no es un objeto JSON");
    ParsedEnvelope result;
    result.type = getString(root, "type");
    if (has(root, "id"))
    {
        const auto& id = root.at("id");
        if (!id.is_number_unsigned() || id.get<std::uint64_t>() == 0)
            bad("'id' debe ser un entero mayor o igual que 1");
        result.id = id.get<std::uint64_t>();
    }
    result.data = has(root, "data") ? root.at("data") : json::object();
    if (!result.data.is_object())
        bad("'data' debe ser un objeto");
    return result;
}

template <typename Message, typename Fn> std::optional<Message> guarded(ErrorInfo& error, Fn&& fn)
{
    try
    {
        return fn();
    }
    catch (const WireError& e)
    {
        error = ErrorInfo{e.code, e.message, {}};
    }
    catch (const json::exception& e)
    {
        error = ErrorInfo{ErrorCode::ProtocolBadMessage, std::string("JSON no válido: ") + e.what(), {}};
    }
    return std::nullopt;
}
} // namespace

std::optional<ClientMessage> parseClientMessage(std::string_view text, ErrorInfo& error)
{
    return guarded<ClientMessage>(
        error,
        [&]() -> ClientMessage
        {
            auto env = parseEnvelope(text);
            const auto& d = env.data;
            if (env.type == Hello::type)
            {
                Hello hello;
                hello.protocolVersion = parseVersion(getString(d, "protocolVersion"));
                hello.clientKind = parseClientKind(getString(d, "clientKind"));
                hello.clientName = getStringOr(d, "clientName");
                hello.token = getStringOr(d, "token");
                // WS-198: `pid` opcional; un valor que no sea un entero entre 1 y 0xFFFFFFFF se ignora (0 = no lo dice)
                if (has(d, "pid") && d.at("pid").is_number_integer() && d.at("pid").get<std::int64_t>() > 0 &&
                    d.at("pid").get<std::int64_t>() <= 0xFFFFFFFFLL)
                    hello.processId = d.at("pid").get<std::int64_t>();
                return hello;
            }
            if (env.type == Ping::type)
                return Ping{has(d, "seq") ? static_cast<std::uint64_t>(getNumber(d, "seq")) : 0};
            if (env.type == Bye::type)
                return Bye{getStringOr(d, "reason")};
            const auto found = commandParsers().find(env.type);
            if (found == commandParsers().end())
            {
                // WS-260 (e1): una orden de módulo (`<módulo>.<orden>`) con `id`; si ningún módulo la atiende, el
                // servidor la contesta en el hilo de red como un tipo desconocido.
                if (env.id && isExtensionCommandType(env.type))
                    return CommandEnvelope{*env.id, ExtensionCommand{env.type, toJsonText(d)}};
                throw WireError{ErrorCode::ProtocolUnknownType, "tipo de mensaje desconocido: " + env.type};
            }
            if (!env.id)
                bad("los comandos necesitan 'id'");
            return CommandEnvelope{*env.id, found->second(d)};
        });
}

std::optional<ServerMessage> parseServerMessage(std::string_view text, ErrorInfo& error)
{
    return guarded<ServerMessage>(
        error,
        [&]() -> ServerMessage
        {
            auto env = parseEnvelope(text);
            const auto& d = env.data;
            if (env.type == Welcome::type)
            {
                Welcome w;
                w.protocolVersion = parseVersion(getString(d, "protocolVersion"));
                w.engineVersion = getStringOr(d, "engineVersion");
                w.product = getStringOr(d, "product");
                w.instanceId = getStringOr(d, "instanceId");
                w.clientId = static_cast<std::uint32_t>(getIntOr(d, "clientId", 0));
                if (has(d, "modules"))
                    for (const auto& m : d.at("modules"))
                        w.modules.push_back(m.get<std::string>());
                if (has(d, "limits"))
                {
                    const auto& l = d.at("limits");
                    w.limits.channels = limitFromJson(l.value("channels", json(nullptr)));
                    w.limits.pluginInstances = limitFromJson(l.value("pluginInstances", json(nullptr)));
                    w.limits.remoteClients = limitFromJson(l.value("remoteClients", json(nullptr)));
                }
                return w;
            }
            if (env.type == StateFull::type)
                return StateFull{static_cast<std::uint64_t>(getNumber(d, "revision")), toJsonText(field(d, "state"))};
            if (env.type == Delta::type)
            {
                Delta delta;
                delta.revision = static_cast<std::uint64_t>(getNumber(d, "revision"));
                if (has(d, "cause"))
                {
                    const auto& c = d.at("cause");
                    delta.cause =
                        DeltaCause{static_cast<std::uint32_t>(getIntOr(c, "clientId", 0)),
                                   static_cast<std::uint64_t>(getNumberOr(c, "id", 0)), getStringOr(c, "source")};
                }
                for (const auto& op : field(d, "ops"))
                {
                    DeltaOp o;
                    const auto kind = getString(op, "op");
                    o.op = kind == "add"      ? DeltaOpKind::Add
                           : kind == "remove" ? DeltaOpKind::Remove
                                              : DeltaOpKind::Replace;
                    o.path = getString(op, "path");
                    // `has()` descarta los null: un `replace` hacia null (p. ej. scanner.currentFile) perdería su
                    // valor.
                    if (op.is_object() && op.contains("value"))
                        o.value = toJsonText(op.at("value"));
                    delta.ops.push_back(std::move(o));
                }
                return delta;
            }
            if (env.type == Result::type)
            {
                if (!env.id)
                    bad("'result' necesita 'id'");
                Result r;
                r.requestId = *env.id;
                r.ok = getBool(d, "ok");
                r.revision = static_cast<std::uint64_t>(getNumberOr(d, "revision", 0));
                if (has(d, "error"))
                    r.error = errorInfoFrom(d.at("error"));
                if (has(d, "data"))
                    r.data = toJsonText(d.at("data"));
                return r;
            }
            if (env.type == ErrorMessage::type)
                return ErrorMessage{errorInfoFrom(d)};
            if (env.type == Notice::type)
            {
                Notice n;
                const auto level = getStringOr(d, "level", "info");
                n.level = level == "error"     ? NoticeLevel::Error
                          : level == "warning" ? NoticeLevel::Warning
                                               : NoticeLevel::Info;
                n.code = getStringOr(d, "code");
                n.message = getStringOr(d, "message");
                n.loadId = static_cast<std::uint64_t>(getNumberOr(d, "loadId", 0)); // WS-195 (f)
                n.reason = getStringOr(d, "reason");                                // WS-252 (b)
                // WS-257: sujeto opcional y tolerante; un valor que no es un id de su tipo se ignora sin perder el
                // aviso.
                if (has(d, "nodeId") && d.at("nodeId").is_string())
                    n.nodeId = parsePluginId(d.at("nodeId").get<std::string>()).value_or(PluginId{});
                if (has(d, "channelId") && d.at("channelId").is_string())
                    n.channelId = parseChannelId(d.at("channelId").get<std::string>()).value_or(ChannelId{});
                // WS-334: argumentos del texto; sólo un objeto, otro tipo se ignora sin perder el resto del aviso.
                if (has(d, "args") && d.at("args").is_object())
                    n.args = toJsonText(d.at("args"));
                return n;
            }
            if (env.type == MetersFrame::type)
                return metersFrom(d);
            if (env.type == Pong::type)
                return Pong{static_cast<std::uint64_t>(getNumberOr(d, "seq", 0)),
                            static_cast<std::uint64_t>(getNumberOr(d, "revision", 0)),
                            static_cast<std::uint64_t>(getNumberOr(d, "audioBlocks", 0)),
                            static_cast<std::uint64_t>(getNumberOr(d, "clockMs", 0)), // WS-050: opcional
                            getBoolOr(d, "busy", false)};                             // WS-112: opcional
            throw WireError{ErrorCode::ProtocolUnknownType, "tipo de mensaje desconocido: " + env.type};
        });
}

std::string serialize(const ClientMessage& message)
{
    return dump(std::visit(
        [](const auto& m) -> json
        {
            using T = std::decay_t<decltype(m)>;
            if constexpr (std::is_same_v<T, Hello>)
            {
                json data = {{"protocolVersion", versionText(m.protocolVersion)},
                             {"clientKind", std::string(toString(m.clientKind))},
                             {"clientName", m.clientName},
                             {"token", m.token}};
                if (m.processId > 0) // WS-198
                    data["pid"] = m.processId;
                return envelope(Hello::type, std::move(data));
            }
            else if constexpr (std::is_same_v<T, Ping>)
                return envelope(Ping::type, {{"seq", m.seq}});
            else if constexpr (std::is_same_v<T, Bye>)
                return envelope(Bye::type, {{"reason", m.reason}});
            else
                return envelope(commandType(m.command), std::visit(CommandToJson{}, m.command), m.requestId);
        },
        message));
}

std::string serialize(const ServerMessage& message)
{
    return dump(std::visit(
        [](const auto& m) -> json
        {
            using T = std::decay_t<decltype(m)>;
            if constexpr (std::is_same_v<T, Welcome>)
            {
                return envelope(Welcome::type, {{"protocolVersion", versionText(m.protocolVersion)},
                                                {"engineVersion", m.engineVersion},
                                                {"product", m.product},
                                                {"instanceId", m.instanceId},
                                                {"clientId", m.clientId},
                                                {"modules", m.modules},
                                                {"limits",
                                                 {{"channels", limitJson(m.limits.channels)},
                                                  {"pluginInstances", limitJson(m.limits.pluginInstances)},
                                                  {"remoteClients", limitJson(m.limits.remoteClients)}}}});
            }
            else if constexpr (std::is_same_v<T, StateFull>)
                return envelope(StateFull::type, {{"revision", m.revision}, {"state", parseJsonText(m.state)}});
            else if constexpr (std::is_same_v<T, Delta>)
            {
                json ops = json::array();
                for (const auto& op : m.ops)
                {
                    json o{{"op", op.op == DeltaOpKind::Add      ? "add"
                                  : op.op == DeltaOpKind::Remove ? "remove"
                                                                 : "replace"},
                           {"path", op.path}};
                    if (op.op != DeltaOpKind::Remove)
                        o["value"] = parseJsonText(op.value);
                    ops.push_back(std::move(o));
                }
                json data{{"revision", m.revision}, {"ops", ops}};
                if (m.cause)
                {
                    if (m.cause->source.empty())
                        data["cause"] = {{"clientId", m.cause->clientId}, {"id", m.cause->requestId}};
                    else
                        data["cause"] = {{"source", m.cause->source}};
                }
                return envelope(Delta::type, std::move(data));
            }
            else if constexpr (std::is_same_v<T, Result>)
            {
                json data{{"ok", m.ok}, {"revision", m.revision}};
                if (m.error)
                    data["error"] = errorInfoJson(*m.error);
                if (!m.data.empty())
                    data["data"] = parseJsonText(m.data);
                return envelope(Result::type, std::move(data), m.requestId);
            }
            else if constexpr (std::is_same_v<T, ErrorMessage>)
                return envelope(ErrorMessage::type, errorInfoJson(m.error));
            else if constexpr (std::is_same_v<T, Notice>)
            {
                json data = {{"level", m.level == NoticeLevel::Error     ? "error"
                                       : m.level == NoticeLevel::Warning ? "warning"
                                                                         : "info"},
                             {"code", m.code},
                             {"message", m.message}};
                if (m.loadId != 0) // WS-195 (f): sólo los avisos de carga; el resto del mensaje no cambia
                    data["loadId"] = m.loadId;
                if (!m.reason.empty()) // WS-252 (b): sólo `solo.cleared` lo lleva
                    data["reason"] = m.reason;
                if (m.nodeId.isValid()) // WS-257: sujeto del aviso, opcional
                    data["nodeId"] = toString(m.nodeId);
                if (m.channelId.isValid())
                    data["channelId"] = toString(m.channelId);
                if (!m.args.empty()) // WS-334: sólo los avisos con forma en los catálogos del motor
                    if (auto args = json::parse(m.args, nullptr, false); args.is_object())
                        data["args"] = std::move(args); // un texto ilegible o que no es un objeto no se escribe
                return envelope(Notice::type, std::move(data));
            }
            else if constexpr (std::is_same_v<T, MetersFrame>)
                return envelope(MetersFrame::type, metersJson(m));
            else
            {
                json data = {{"seq", m.seq},
                             {"revision", m.revision},
                             {"audioBlocks", m.audioBlocks},
                             {"clockMs", m.clockMs}}; // WS-050
                if (m.busy)
                    data["busy"] = true; // WS-112: sólo cuando lo contesta el hilo de red
                return envelope(Pong::type, std::move(data));
            }
        },
        message));
}
} // namespace backlinedsp
