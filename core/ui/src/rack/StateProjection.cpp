#include "backlinedsp/ui/rack/StateProjection.h"

#include "backlinedsp/session/StripBridge.h"
#include "backlinedsp/ui/MeterScale.h"
#include "backlinedsp/ui/rack/RackLogic.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>

namespace backlinedsp::ui
{
namespace
{
using json = nlohmann::json;

// ---- Lectura tolerante del documento: una clave ausente o de otro tipo da el valor por defecto
// -----------------------

const json* member(const json& object, const char* key)
{
    if (!object.is_object())
        return nullptr;
    const auto it = object.find(key);
    return it == object.end() ? nullptr : &*it;
}

std::string getString(const json& object, const char* key, std::string fallback = {})
{
    const auto* v = member(object, key);
    return v != nullptr && v->is_string() ? v->get<std::string>() : fallback;
}

/// WS-334 (3b): la causa de un texto libre del estado (`lastErrorCode`/`lastErrorArgs`, `errorCode`/`errorArgs`). Sólo
/// COPIA como texto JSON la causa `args.cause` (`{"code","args"}`) si el `…Code` es el del campo; un motor anterior,
/// otro código, unos `args` que no son un objeto o sin causa dan vacío y la interfaz enseña el texto. Aquí no se
/// traduce nada (hilo de red, ADR-0019 §2).
std::string statusCauseOf(const json& object, const char* codeKey, const char* argsKey, std::string_view fieldCode)
{
    if (getString(object, codeKey) != fieldCode)
        return {};
    const auto* args = member(object, argsKey);
    const auto* cause = args != nullptr ? member(*args, "cause") : nullptr;
    if (cause == nullptr || !cause->is_object())
        return {};
    return cause->dump(-1, ' ', false, json::error_handler_t::replace);
}

/// WS-334 (4c): una lista de causas paralela a una lista de textos (`warningCauses` junto a `warnings`, WS-334 fase 4).
/// Cada objeto se COPIA como su texto JSON; `null` u otro valor, como vacío (sin forma). Si no es una lista o su tamaño
/// no coincide con `expected`, se descarta entera y la interfaz enseña los textos del motor. Aquí no se traduce nada
/// (hilo de red, ADR-0019 §2).
std::vector<std::string> causeListOf(const json& object, const char* key, std::size_t expected)
{
    std::vector<std::string> out;
    const auto* list = member(object, key);
    if (list == nullptr || !list->is_array() || list->size() != expected)
        return out;
    for (const auto& item : *list)
        out.push_back(item.is_object() ? item.dump(-1, ' ', false, json::error_handler_t::replace) : std::string{});
    return out;
}

double getNumber(const json& object, const char* key, double fallback = 0.0)
{
    const auto* v = member(object, key);
    return v != nullptr && v->is_number() ? v->get<double>() : fallback;
}

int getInt(const json& object, const char* key, int fallback = 0)
{
    return static_cast<int>(std::lround(getNumber(object, key, fallback)));
}

bool getBool(const json& object, const char* key, bool fallback = false)
{
    const auto* v = member(object, key);
    return v != nullptr && v->is_boolean() ? v->get<bool>() : fallback;
}

std::vector<int> getInts(const json& object, const char* key);

std::vector<std::string> getStrings(const json& object, const char* key)
{
    std::vector<std::string> out;
    if (const auto* v = member(object, key); v != nullptr && v->is_array())
        for (const auto& item : *v)
            out.push_back(item.is_string() ? item.get<std::string>() : std::string{});
    return out;
}

std::vector<double> getNumbers(const json& object, const char* key)
{
    std::vector<double> out;
    if (const auto* v = member(object, key); v != nullptr && v->is_array())
        for (const auto& item : *v)
            if (item.is_number())
                out.push_back(item.get<double>());
    return out;
}

// ---- WS-153: cortes de audio (`engine.audio.xruns`, `audio.xrunLog`) ------------------------------------------------

std::int64_t getInt64(const json& object, const char* key, std::int64_t fallback = 0)
{
    const auto* v = member(object, key);
    return v != nullptr && v->is_number() ? static_cast<std::int64_t>(std::llround(v->get<double>())) : fallback;
}

std::uint64_t getCount(const json& object, const char* key)
{
    return static_cast<std::uint64_t>(std::max(0.0, getNumber(object, key)));
}

CutKind cutKindFrom(const std::string& text)
{
    if (text == "late")
        return CutKind::Late;
    if (text == "driver")
        return CutKind::Driver;
    if (text == "startup")
        return CutKind::Startup;
    if (text == "interruption")
        return CutKind::Interruption;
    return CutKind::Overload;
}

std::optional<CutsSince> cutsSinceFrom(const json* v)
{
    if (v == nullptr || !v->is_object())
        return std::nullopt;
    CutsSince out;
    out.atMs = getInt64(*v, "atMs");
    out.wallTimeMs = getInt64(*v, "wallTimeMs");
    out.wallTime = getString(*v, "wallTime");
    const auto reason = getString(*v, "reason");
    out.reason = reason == "user" ? SinceReason::User
                                  : (reason == "deviceRestored" ? SinceReason::DeviceRestored : SinceReason::Open);
    return out;
}

/// Una entrada del historial o `last`. nullopt si no es un objeto o su tipo es desconocido.
std::optional<CutEntry> cutEntryFrom(const json* v)
{
    if (v == nullptr || !v->is_object())
        return std::nullopt;
    CutEntry e;
    e.seq = getCount(*v, "seq");
    const auto type = getString(*v, "type");
    if (type == "cut")
        e.type = CutEntryType::Cut;
    else if (type == "reset")
        e.type = CutEntryType::Reset;
    else if (type == "deviceOpened")
        e.type = CutEntryType::DeviceOpened;
    else if (type == "deviceLost")
        e.type = CutEntryType::DeviceLost;
    else if (type == "deviceRestored")
        e.type = CutEntryType::DeviceRestored;
    else
        return std::nullopt;
    e.kind = cutKindFrom(getString(*v, "kind"));
    e.source = getString(*v, "source");
    e.valueMs = getNumber(*v, "valueMs");
    e.periodMs = getNumber(*v, "periodMs");
    e.msSinceStreamStart = getNumber(*v, "msSinceStreamStart", -1.0); // null = no se sabe
    e.driverXruns = getInt(*v, "driverXruns");
    e.atMs = getInt64(*v, "atMs");
    e.wallTimeMs = getInt64(*v, "wallTimeMs");
    e.wallTime = getString(*v, "wallTime");
    e.backend = getString(*v, "backend");
    e.device = getString(*v, "device");
    e.reason = getString(*v, "reason");
    // WS-334 (4c): `reasonCause` ({"code","args"}) sólo en `deviceLost`; sin ella o ilegible, vacío (se enseña
    // `reason`).
    if (const auto* cause = member(*v, "reasonCause"); cause != nullptr && cause->is_object())
        e.reasonCause = cause->dump(-1, ' ', false, json::error_handler_t::replace);
    e.sampleRate = getNumber(*v, "sampleRate");
    e.bufferSize = getInt(*v, "bufferSize");
    if (const auto* top = member(*v, "topProcesses"); top != nullptr && top->is_array()) // WS-159
        for (const auto& item : *top)
            if (item.is_object() && !getString(item, "name").empty())
                e.topProcesses.push_back({getString(item, "name"), getNumber(item, "cpuPercent")});
    return e;
}

AudioDeviceDescription descriptionFrom(const json& d)
{
    AudioDeviceDescription out;
    out.backend = getString(d, "backend");
    out.inputDevice = getString(d, "inputDevice");
    out.outputDevice = getString(d, "outputDevice");
    out.inputNames = getStrings(d, "inputNames");
    out.outputNames = getStrings(d, "outputNames");
    out.sampleRates = getNumbers(d, "sampleRates");
    out.bufferSizes = getInts(d, "bufferSizes");
    out.defaultSampleRate = getNumber(d, "defaultSampleRate");
    out.defaultBufferSize = getInt(d, "defaultBufferSize");
    out.currentSampleRate = getNumber(d, "currentSampleRate");
    out.defaultInputChannels = getInts(d, "defaultInputChannels");
    out.defaultOutputChannels = getInts(d, "defaultOutputChannels");
    const auto method = getString(d, "method");
    out.method = method == "driverQuery"    ? DescribeMethod::DriverQuery
                 : method == "deviceObject" ? DescribeMethod::DeviceObject
                 : method == "openDevice"   ? DescribeMethod::OpenDevice
                                            : DescribeMethod::None;
    out.warnings = getStrings(d, "warnings");
    out.warningCauses = causeListOf(d, "warningCauses", out.warnings.size()); // WS-334 (4c)
    out.error = getString(d, "error");
    out.errorCause = statusCauseOf(d, "errorCode", "errorArgs", "audio.deviceError"); // WS-334 (3b)
    out.elapsedMs = getNumber(d, "elapsedMs");
    return out;
}

std::vector<int> getInts(const json& object, const char* key)
{
    std::vector<int> out;
    if (const auto* v = member(object, key); v != nullptr && v->is_array())
        for (const auto& item : *v)
            if (item.is_number())
                out.push_back(static_cast<int>(std::lround(item.get<double>())));
    return out;
}

std::uint32_t parseHexColour(const std::string& hex)
{
    // "#RRGGBB" -> 0xFFRRGGBB; vacío o ilegible -> 0 (sin color).
    if (hex.size() != 7 || hex[0] != '#')
        return 0;
    std::uint32_t v = 0;
    for (std::size_t i = 1; i < 7; ++i)
    {
        const char c = hex[i];
        std::uint32_t d = 0;
        if (c >= '0' && c <= '9')
            d = static_cast<std::uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f')
            d = static_cast<std::uint32_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F')
            d = static_cast<std::uint32_t>(c - 'A' + 10);
        else
            return 0;
        v = (v << 4) | d;
    }
    return 0xFF000000u | v;
}

/// Límite o uso de `limits.<key>`; `null` en `max` = ilimitado.
int limitValue(const json& limits, const char* key, bool max)
{
    const int fallback = max ? EditionLimits::kUnlimited : 0;
    const auto* entry = member(limits, key);
    if (entry == nullptr)
        return fallback;
    const auto* v = member(*entry, max ? "max" : "used");
    return v != nullptr && v->is_number() ? static_cast<int>(v->get<double>()) : fallback;
}

EngineState engineStateFrom(const std::string& text)
{
    if (text == "starting" || text == "opening") // WS-060: "opening" = abriendo el dispositivo fuera de main
        return EngineState::Starting;
    if (text == "running")
        return EngineState::Running;
    if (text == "deviceLost")
        return EngineState::DeviceLost;
    if (text == "error")
        return EngineState::Error;
    return EngineState::Closed;
}

SendModel sendFrom(const json& j)
{
    SendModel send;
    send.id = parseHostNodeId(getString(j, "id")).value_or(NodeId{});
    const auto to = getString(j, "to");
    constexpr std::string_view suffix = ":sidechain";
    if (to.size() > suffix.size() && to.compare(to.size() - suffix.size(), suffix.size(), suffix) == 0)
        send.toSidechain =
            parsePluginId(std::string_view(to).substr(0, to.size() - suffix.size())).value_or(PluginId{});
    else
        send.toBus = parseChannelId(to).value_or(ChannelId{});
    send.pre = getBool(j, "pre");
    send.gainDb = static_cast<float>(getNumber(j, "gainDb"));
    send.mute = getBool(j, "mute");
    // WS-166 (b): la toma publicada («trim», «pre», «in», «plN», «ndN»); la interfaz la LEE, no la deduce de `pre`.
    if (const auto from = getString(j, "from"); !from.empty())
        send.from = parseEndpoint(from);
    return send;
}

ChannelModel channelFrom(ChannelId id, const json& j)
{
    ChannelModel ch;
    ch.id = id;
    ch.name = getString(j, "name");
    ch.color = getString(j, "color");
    ch.in = getInts(j, "in");
    ch.out = getInts(j, "out");
    ch.gainDb = static_cast<float>(getNumber(j, "gainDb"));
    ch.mute = getBool(j, "mute");
    ch.kind = getString(j, "kind") == "bus" ? ChannelKind::Bus : ChannelKind::Input;
    ch.busWidth = getInt(j, "busWidth", 2);
    // WS-166 (a): salida a bus y papel del bus (WS-165); un motor anterior no las publica y quedan por defecto.
    if (const auto* outBus = member(j, "outBus"); outBus != nullptr && outBus->is_string())
        ch.outBus = parseChannelId(outBus->get<std::string>()).value_or(ChannelId{});
    ch.busRole = getString(j, "busRole") == "group" ? BusRole::Group : BusRole::Fx;
    // WS-211 (c): ganancia de entrada (un motor anterior no la publica: queda en 0). WS-215: `chainOutGainDb` ya no
    // existe; si un motor de la beta.17 o la beta.18 la publica, se ignora.
    ch.inputGainDb = static_cast<float>(getNumber(j, "inputGainDb"));
    if (const auto* chain = member(j, "chain"); chain != nullptr && chain->is_array())
        for (const auto& item : *chain)
            if (item.is_string())
                if (const auto pid = parsePluginId(item.get<std::string>()))
                    ch.chain.push_back(*pid);
    if (const auto* sends = member(j, "sends"); sends != nullptr && sends->is_array())
        for (const auto& item : *sends)
            ch.sends.push_back(sendFrom(item));
    if (const auto* nodes = member(j, "nodes"); nodes != nullptr && nodes->is_array())
        for (const auto& item : *nodes)
        {
            HostNodeModel node;
            node.id = parseHostNodeId(getString(item, "id")).value_or(NodeId{});
            node.kind = getString(item, "kind") == "send" ? HostNodeKind::Send : HostNodeKind::Sum;
            ch.nodes.push_back(node);
        }
    if (const auto* routing = member(j, "routing"); routing != nullptr && routing->is_array())
        for (const auto& item : *routing)
        {
            const auto from = parseEndpoint(getString(item, "from"));
            const auto to = parseEndpoint(getString(item, "to"));
            if (!from || !to)
                continue;
            const auto port = getString(item, "port") == "sidechain" ? InputPort::Sidechain : InputPort::Main;
            ch.routing.push_back({*from, *to, port});
        }
    return ch;
}

PluginModel pluginFrom(PluginId id, const json& j)
{
    PluginModel p;
    p.id = id;
    p.label = getString(j, "label");
    p.bypass = getBool(j, "bypass");
    p.missing = getBool(j, "missing");
    // --- WS-025 (b) --- ancho del bus de sidechain (0 = sin bus); null o ausente = no se sabe
    if (const auto* sc = member(j, "sidechainChannels"); sc != nullptr && sc->is_number_integer())
        p.sidechainChannels = sc->get<int>();
    // --- fin WS-025 (b) ---
    if (const auto* ref = member(j, "ref"); ref != nullptr)
    {
        p.ref.format = parsePluginFormat(getString(*ref, "format")).value_or(PluginFormatId::Vst3);
        p.ref.uid = getString(*ref, "uid");
        p.ref.name = getString(*ref, "name");
        p.ref.vendor = getString(*ref, "vendor");
        p.ref.version = getString(*ref, "version");
    }
    return p;
}

/// WS-073: `instance`, `nonFiniteBlocks` y `thumbnail` de un plugin. Tolerante: lo desconocido es Ready / sin
/// miniatura.
PluginStatus statusFrom(const json& j)
{
    PluginStatus s;
    const auto instance = getString(j, "instance");
    if (instance == "loading")
        s.instance = SlotInstance::Loading;
    else if (instance == "notInCatalog")
        s.instance = SlotInstance::NotInCatalog;
    else if (instance == "loadFailed")
        s.instance = SlotInstance::LoadFailed;
    else if (instance == "layoutUnsupported")
        s.instance = SlotInstance::LayoutUnsupported;
    else if (instance == "formatUnavailable")
        s.instance = SlotInstance::FormatUnavailable;
    else if (instance == "none")
        s.instance = SlotInstance::None;
    s.nonFiniteBlocks = std::max(0, getInt(j, "nonFiniteBlocks"));
    if (const auto* listen = member(j, "listenBypass"); listen != nullptr && listen->is_boolean()) // WS-220 (b)
    {
        s.listenBypassKnown = true;
        s.listenBypass = listen->get<bool>();
    }
    if (const auto* t = member(j, "thumbnail"); t != nullptr && t->is_object())
    {
        const auto* revision = member(*t, "revision");
        if (revision != nullptr && revision->is_number_integer() && revision->get<std::int64_t>() > 0)
        {
            s.thumbnail.revision = static_cast<std::uint64_t>(revision->get<std::int64_t>());
            s.thumbnail.width = std::max(0, getInt(*t, "width"));
            s.thumbnail.height = std::max(0, getInt(*t, "height"));
            s.thumbnail.live = getString(*t, "source") == "live";
        }
    }
    return s;
}

Snapshot snapshotFrom(SnapshotId id, const json& j)
{
    Snapshot sn;
    sn.id = id;
    sn.name = getString(j, "name");
    sn.color = getString(j, "color");
    sn.keyTrigger = getString(j, "keyTrigger");
    if (const auto* trigger = member(j, "trigger"); trigger != nullptr && trigger->is_object())
        if (const auto* midi = member(*trigger, "midi"); midi != nullptr)
            sn.trigger = MidiProgramChange{getInt(*midi, "channel", 1), getInt(*midi, "program", 0)};
    // --- WS-025 (b) --- valores guardados (para pintar diferencias con el estado actual)
    if (const auto* channels = member(j, "channels"); channels != nullptr && channels->is_object())
        for (const auto& item : channels->items())
            if (const auto channel = parseChannelId(item.key()))
                sn.channels.push_back(
                    {*channel, static_cast<float>(getNumber(item.value(), "gainDb")), getBool(item.value(), "mute")});
    if (const auto* plugins = member(j, "plugins"); plugins != nullptr && plugins->is_object())
        for (const auto& item : plugins->items())
            if (const auto plugin = parsePluginId(item.key()))
            {
                SnapshotPlugin saved;
                saved.plugin = *plugin;
                saved.bypass = getBool(item.value(), "bypass");
                if (const auto* params = member(item.value(), "params"); params != nullptr && params->is_object())
                    for (const auto& param : params->items())
                        if (const auto paramId = parseParamId(param.key()); paramId && param.value().is_number())
                            saved.params.push_back({*paramId, param.value().get<float>()});
                sn.plugins.push_back(std::move(saved));
            }
    if (const auto* sends = member(j, "sends"); sends != nullptr && sends->is_object())
        for (const auto& item : sends->items())
            if (const auto node = parseHostNodeId(item.key()))
                sn.sends.push_back(
                    {*node, static_cast<float>(getNumber(item.value(), "gainDb")), getBool(item.value(), "mute")});
    // --- fin WS-025 (b) ---
    return sn;
}

/// Claves del mapa `mapKey` en el orden de `orderKey`; si no hay orden, las del propio objeto.
std::vector<std::string> orderedKeys(const json& doc, const char* orderKey, const char* mapKey)
{
    std::vector<std::string> keys;
    const auto* map = member(doc, mapKey);
    if (map == nullptr || !map->is_object())
        return keys;
    if (const auto* order = member(doc, orderKey); order != nullptr && order->is_array())
        for (const auto& item : *order)
            if (item.is_string() && map->contains(item.get<std::string>()))
                keys.push_back(item.get<std::string>());
    if (keys.empty())
        for (const auto& item : map->items())
            keys.push_back(item.key());
    return keys;
}

/// Rutas de un delta que no cambian nada de lo que pinta el Rack ni la vista Cadena.
bool isIrrelevantPath(const std::string& path)
{
    const auto starts = [&](std::string_view prefix) { return path.compare(0, prefix.size(), prefix) == 0; };
    if (starts("/editors") || starts("/scanner") || starts("/control") || starts("/clients") ||
        starts("/modules")) // WS-260 (e5): el estado de un módulo no cambia nada del Rack
        return true;
    if (starts("/plugins/"))
    {
        // /plugins/<id>/params[/...]
        const auto second = path.find('/', 9);
        return second != std::string::npos && path.compare(second, 7, "/params") == 0;
    }
    return false;
}

/// Rutas de un delta que alimentan la pantalla del plugin: parámetros, editor nativo y su visibilidad.
bool isDetailPath(const std::string& path)
{
    const auto starts = [&](std::string_view prefix) { return path.compare(0, prefix.size(), prefix) == 0; };
    if (starts("/editors"))
        return true;
    if (!starts("/plugins/"))
        return false;
    const auto second = path.find('/', 9);
    return second != std::string::npos &&
           (path.compare(second, 7, "/params") == 0 || path.compare(second, 10, "/hasEditor") == 0);
}

ParamView paramFrom(ParamId id, const json& j)
{
    ParamView p;
    p.id = id;
    p.name = getString(j, "name");
    p.unit = getString(j, "unit");
    p.value = static_cast<float>(std::clamp(getNumber(j, "value"), 0.0, 1.0));
    p.text = getString(j, "text");
    p.defaultValue = static_cast<float>(std::clamp(getNumber(j, "default"), 0.0, 1.0));
    p.steps = std::max(0, getInt(j, "steps"));
    p.automatable = false;
    if (const auto* flags = member(j, "flags"); flags != nullptr && flags->is_array())
        for (const auto& f : *flags)
        {
            if (!f.is_string())
                continue;
            const auto name = f.get<std::string>();
            if (name == "automatable")
                p.automatable = true;
            else if (name == "discrete")
                p.discrete = true;
            else if (name == "boolean")
                p.boolean = true;
            else if (name == "bypass")
                p.bypass = true;
            else if (name == "readOnly")
                p.readOnly = true;
            else if (name == "hidden")
                p.hidden = true;
        }
    if (const auto* gesture = member(j, "gesture"); gesture != nullptr && gesture->is_object())
        p.gestureSource = getString(*gesture, "source", "client");
    return p;
}

PluginDetail detailFrom(const json& plugin, const json* editors, const std::string& key)
{
    PluginDetail d;
    d.known = true;
    d.hasEditor = getBool(plugin, "hasEditor");
    if (editors != nullptr)
        if (const auto* e = member(*editors, key.c_str()); e != nullptr)
        {
            const auto visibility = getString(*e, "visibility");
            d.editor = visibility == "visible" ? EditorStatus::Visible
                                               : (visibility == "hidden" ? EditorStatus::Hidden : EditorStatus::Closed);
            if (const auto* bounds = member(*e, "bounds"); bounds != nullptr && bounds->is_object())
            {
                d.placement.x = getInt(*bounds, "x");
                d.placement.y = getInt(*bounds, "y");
                d.placement.width = getInt(*bounds, "width");
                d.placement.height = getInt(*bounds, "height");
            }
            d.placement.display = getInt(*e, "display");
            d.placement.fullscreen = getBool(*e, "fullscreen");
            d.placement.frame = getString(*e, "frame");
            d.placement.scale = getNumber(*e, "scale", 1.0); // WS-115: escala de contenido aplicada (1 = natural)
            d.placement.clipped = getBool(*e, "clipped");    // WS-115: recorte con desplazamiento
            if (const auto* owner = member(*e, "owner"); owner != nullptr && owner->is_number_unsigned())
                d.placement.owner = owner->get<std::uint64_t>(); // WS-123: ventana dueña aplicada (0 = ninguna)
            if (const auto* window = member(*e, "window"); window != nullptr && window->is_number_unsigned())
                d.placement.window = window->get<std::uint64_t>(); // WS-134: HWND actual del editor (0 = ninguno)
        }
    if (const auto* size = member(plugin, "editorSize"); size != nullptr && size->is_object()) // WS-115
    {
        d.editorSize.known = true;
        d.editorSize.width = getInt(*size, "width");
        d.editorSize.height = getInt(*size, "height");
        d.editorSize.resizable = getBool(*size, "resizable");
        d.editorSize.minWidth = getInt(*size, "minWidth");
        d.editorSize.minHeight = getInt(*size, "minHeight");
        d.editorSize.maxWidth = getInt(*size, "maxWidth");
        d.editorSize.maxHeight = getInt(*size, "maxHeight");
        d.editorSize.scalable = getBool(*size, "scalable");
    }
    if (const auto* params = member(plugin, "params"); params != nullptr && params->is_object())
        for (const auto& id : orderedKeys(plugin, "paramOrder", "params"))
            if (const auto parsed = parseParamId(id))
                d.params.push_back(paramFrom(*parsed, params->at(id)));
    return d;
}

/// WS-061: `state.control`. Sólo lo que pinta Ajustes; un binding con origen o acción ilegible se salta.
ControlInfo controlFrom(const json& j)
{
    ControlInfo info;
    info.known = true;
    info.midiOpen = getBool(j, "midiOpen");
    info.lastError = getString(j, "lastError");
    info.lastErrorCause = statusCauseOf(j, "lastErrorCode", "lastErrorArgs", "control.lastError"); // WS-334 (3b)
    info.oscOpen = getBool(j, "oscOpen");
    info.oscPort = getInt(j, "oscPort");
    if (const auto* learn = member(j, "learn"); learn != nullptr && learn->is_object())
        info.learnArmed = getBool(*learn, "armed");
    // WS-114 (d): último mensaje MIDI (WS-062). null o ausente = ninguno todavía.
    if (const auto* last = member(j, "lastMessage"); last != nullptr && last->is_object())
    {
        const auto kind = getString(*last, "kind");
        MidiActivity activity;
        bool known = true;
        if (kind == "programChange")
            activity.kind = MidiSourceKind::ProgramChange;
        else if (kind == "controlChange")
            activity.kind = MidiSourceKind::ControlChange;
        else if (kind == "note")
            activity.kind = MidiSourceKind::Note;
        else
            known = false;
        if (known)
        {
            activity.channel = getInt(*last, "channel", 1);
            activity.number = getInt(*last, "number");
            activity.value = getInt(*last, "value");
            activity.ageMs = getInt(*last, "ageMs");
            info.lastMessage = activity;
        }
    }
    const auto* map = member(j, "map");
    if (map == nullptr || !map->is_object())
        return info;
    info.midiDevice = getString(*map, "midiDevice");
    if (const auto* osc = member(*map, "osc"); osc != nullptr && osc->is_object())
        info.oscEnabled = getBool(*osc, "enabled");
    const auto* bindings = member(*map, "bindings");
    if (bindings == nullptr || !bindings->is_object())
        return info;
    for (const auto& key : orderedKeys(*map, "bindingOrder", "bindings"))
    {
        const auto id = parseBindingId(key);
        if (!id)
            continue;
        const json& item = bindings->at(key);
        Binding binding;
        binding.id = *id;
        binding.label = getString(item, "label");
        const auto source = parseMidiSource(getString(item, "source"));
        if (!source)
            continue;
        binding.source = *source;
        const auto* action = member(item, "action");
        if (action == nullptr || !action->is_object())
            continue;
        const auto kind = getString(*action, "kind");
        if (kind == "recallSnapshot")
        {
            const auto snapshot = parseSnapshotId(getString(*action, "snapshot"));
            if (!snapshot)
                continue;
            binding.action.kind = ControlActionKind::RecallSnapshot;
            binding.action.snapshot = *snapshot;
        }
        else if (kind == "stepSnapshot")
        {
            binding.action.kind = ControlActionKind::StepSnapshot;
            binding.action.step = getInt(*action, "step", 1) < 0 ? -1 : 1;
        }
        else if (kind == "setParam")
        {
            // WS-114 (d): el objetivo y el rango (antes sólo se leía el tipo)
            binding.action.kind = ControlActionKind::SetParam;
            if (const auto plugin = parsePluginId(getString(*action, "node")))
                binding.action.param.plugin = *plugin;
            if (const auto param = parseParamId(getString(*action, "param")))
                binding.action.param.param = *param;
            binding.action.min = static_cast<float>(getNumber(*action, "min", 0.0));
            binding.action.max = static_cast<float>(getNumber(*action, "max", 1.0));
            binding.action.inverted = getBool(*action, "inverted");
        }
        else if (kind == "setBypass")
        {
            binding.action.kind = ControlActionKind::SetBypass;
            if (const auto plugin = parsePluginId(getString(*action, "node")))
                binding.action.plugin = *plugin;
        }
        else if (kind == "setMute")
        {
            binding.action.kind = ControlActionKind::SetMute;
            if (const auto channel = parseChannelId(getString(*action, "channel")))
                binding.action.channel = *channel;
        }
        else if (kind == "panic")
            binding.action.kind = ControlActionKind::Panic; // WS-050 (b)
        else
            continue;
        info.bindings.push_back(std::move(binding));
    }
    return info;
}

ScannerState scannerFrom(const json& j)
{
    ScannerState st;
    st.running = getBool(j, "running");
    st.filesDone = std::max(0, getInt(j, "filesDone"));
    st.filesTotal = std::max(0, getInt(j, "filesTotal"));
    st.currentFile = getString(j, "currentFile");
    if (const auto* summary = member(j, "lastSummary"); summary != nullptr && summary->is_object())
    {
        ScanSummaryView view;
        view.found = std::max(0, getInt(*summary, "found"));
        view.fromCache = std::max(0, getInt(*summary, "fromCache"));
        view.cancelled = getBool(*summary, "cancelled");
        if (const auto* failures = member(*summary, "failures"); failures != nullptr && failures->is_array())
            view.failed = static_cast<int>(failures->size());
        st.lastSummary = view;
    }
    return st;
}

float samplesToMs(int samples, double sampleRate) noexcept
{
    return sampleRate > 0.0 ? static_cast<float>(samples * 1000.0 / sampleRate) : 0.0f;
}
} // namespace

struct StateMirror::Impl
{
    json document = json::object();
    bool has = false;
    std::uint64_t revision = 0;
};

StateMirror::StateMirror() : impl_(std::make_unique<Impl>())
{
}
StateMirror::~StateMirror() = default;

bool StateMirror::applyFull(const StateFull& full)
{
    auto parsed = json::parse(full.state, nullptr, false);
    if (!parsed.is_object())
    {
        impl_->has = false;
        impl_->document = json::object();
        return false;
    }
    impl_->document = std::move(parsed);
    impl_->revision = full.revision;
    impl_->has = true;
    return true;
}

DeltaApplied StateMirror::applyDelta(const Delta& delta)
{
    DeltaApplied out;
    if (!impl_->has)
    {
        out.kind = DeltaApplied::Kind::Gap;
        return out;
    }
    if (delta.revision <= impl_->revision)
    {
        out.kind = DeltaApplied::Kind::Stale;
        out.relevant = false;
        return out;
    }
    if (delta.revision != impl_->revision + 1)
    {
        out.kind = DeltaApplied::Kind::Gap;
        return out;
    }
    try
    {
        json patch = json::array();
        out.relevant = false;
        for (const auto& op : delta.ops)
        {
            const char* name =
                op.op == DeltaOpKind::Add ? "add" : (op.op == DeltaOpKind::Remove ? "remove" : "replace");
            json entry = {{"op", name}, {"path", op.path}};
            if (op.op != DeltaOpKind::Remove)
                entry["value"] = json::parse(op.value);
            patch.push_back(std::move(entry));
            if (!isIrrelevantPath(op.path))
                out.relevant = true;
            if (isDetailPath(op.path))
                out.details = true;
            if (op.path.compare(0, 8, "/scanner") == 0)
                out.scanner = true;
            if (op.path.compare(0, 8, "/control") == 0)
                out.control = true; // WS-061
            if (op.path.compare(0, 8, "/modules") == 0)
                out.modules = true; // WS-260 (e5)
        }
        impl_->document.patch_inplace(patch);
    }
    catch (const json::exception&)
    {
        // El documento pudo quedar a medias: se descarta hasta el próximo state.full.
        impl_->has = false;
        out.kind = DeltaApplied::Kind::Invalid;
        return out;
    }
    impl_->revision = delta.revision;
    return out;
}

bool StateMirror::hasState() const noexcept
{
    return impl_->has;
}

std::uint64_t StateMirror::revision() const noexcept
{
    return impl_->revision;
}

ScannerState StateMirror::scanner() const
{
    if (!impl_->has)
        return {};
    const auto* scanner = member(impl_->document, "scanner");
    return scanner == nullptr ? ScannerState{} : scannerFrom(*scanner);
}

/// WS-054 (b): `engine.audio.loopback` -> LoopbackResult. `cancelled` y `failed` van a reposo con su `error`; los
/// campos `null` (o ausentes) quedan a cero.
static LoopbackResult loopbackFrom(const json& d)
{
    LoopbackResult r;
    const auto phase = getString(d, "phase");
    r.error = getString(d, "error");
    r.errorCause = statusCauseOf(d, "errorCode", "errorArgs", "audio.loopbackError"); // WS-334 (3b)
    if (phase == "measuring")
        r.phase = LoopbackPhase::Measuring;
    else if (phase == "done")
        r.phase = LoopbackPhase::Done;
    else if (phase == "noSignal")
        r.phase = LoopbackPhase::NoSignal;
    else
    {
        r.phase = LoopbackPhase::Idle;
        if (r.error.empty() && phase == "cancelled")
        {
            // Las fases `cancelled` y `failed` son del protocolo anterior a WS-054 (b): ese motor no manda el motivo.
            // Se pone el mismo que `engine.cause.loopback.cancelled` (WS-334 3b)
            r.error = "medida cancelada";
            r.errorCause = R"({"code":"loopback.cancelled"})";
        }
        else if (r.error.empty() && phase == "failed")
        {
            r.error = "la medida falló";
            r.errorCause = R"({"code":"loopback.failed"})"; // WS-334 (4c): igual que la cancelada
        }
    }
    r.output = getInt(d, "output");
    r.input = getInt(d, "input");
    if (r.phase == LoopbackPhase::Done)
    {
        r.latencySamples = getInt(d, "latencySamples");
        r.latencyMs = static_cast<float>(getNumber(d, "latencyMs"));
        r.reportedMs = static_cast<float>(getNumber(d, "reportedMs"));
        r.hostAddedSamples = getInt(d, "hostAddedSamples");
        r.detailed = member(d, "hostAddedSamples") != nullptr && member(d, "hostAddedSamples")->is_number();
    }
    if (r.phase == LoopbackPhase::Done || r.phase == LoopbackPhase::NoSignal)
        r.confidenceDb = static_cast<float>(getNumber(d, "confidenceDb"));
    return r;
}

ProjectedState StateMirror::project(const EditionLimits& fallbackLimits) const
{
    ProjectedState out;
    out.limits = fallbackLimits;
    if (!impl_->has)
        return out;
    const json& doc = impl_->document;
    out.valid = true;
    out.revision = impl_->revision;

    // Motor de audio y modo SHOW.
    if (const auto* engine = member(doc, "engine"))
    {
        out.showLocked = getBool(*engine, "showLocked");
        out.lifecycle = {}; // WS-198 (c2): rol del motor y última pérdida de la interfaz (null = nunca)
        out.lifecycle.role = getString(*engine, "role");
        if (const auto* loss = member(*engine, "uiLoss"); loss != nullptr && loss->is_object())
        {
            UiLossInfo info;
            info.id = static_cast<std::uint64_t>(std::max(0.0, getNumber(*loss, "id")));
            info.wallTimeMs = static_cast<std::int64_t>(getNumber(*loss, "wallTime"));
            info.cause = getString(*loss, "cause");
            info.relaunches = getInt(*loss, "relaunches");
            info.gaveUp = getBool(*loss, "gaveUp");
            out.lifecycle.uiLoss = info;
        }
        if (const auto* panic = member(*engine, "panic"); panic != nullptr && panic->is_object()) // WS-050 (b)
        {
            out.panicOn = getBool(*panic, "on");
            if (const auto* since = member(*panic, "since"); since != nullptr && since->is_number() && out.panicOn)
                out.panicSinceMs = static_cast<std::uint64_t>(std::max<std::int64_t>(0, since->get<std::int64_t>()));
        }
        if (const auto* audio = member(*engine, "audio"))
        {
            auto& a = out.audio;
            a.state = engineStateFrom(getString(*audio, "state"));
            a.backend = getString(*audio, "backend");
            a.deviceName = getString(*audio, "deviceName");
            a.sampleRate = getNumber(*audio, "sampleRate", 48000.0);
            a.bufferSize = getInt(*audio, "bufferSize", 64);
            a.effectiveBufferSize = getInt(*audio, "effectiveBufferSize");
            a.measuredPeriodMs = static_cast<float>(getNumber(*audio, "measuredPeriodMs"));
            a.inputLatencySamples = getInt(*audio, "inputLatencySamples");
            a.outputLatencySamples = getInt(*audio, "outputLatencySamples");
            a.driverXruns = static_cast<std::uint64_t>(std::max(0, getInt(*audio, "driverXruns")));
            a.overruns = static_cast<std::uint64_t>(std::max(0, getInt(*audio, "overruns")));
            a.callbackGaps = static_cast<std::uint64_t>(std::max(0, getInt(*audio, "callbackGaps")));
            // WS-153: cortes clasificados (el desglose lo pintará la UI más adelante; hoy sólo el total)
            out.xrunTotal.reset();
            out.xrunSince.reset();
            out.xrunLast.reset();
            out.xrunLastSeq = 0;
            if (const auto* x = member(*audio, "xruns"); x != nullptr && x->is_object())
            {
                const auto count = [&](const char* key)
                { return static_cast<std::uint64_t>(std::max(0.0, getNumber(*x, key))); };
                a.overloads = count("overload");
                a.lateCallbacks = count("late");
                a.driverCuts = count("driver");
                a.startupXruns = count("startup");
                a.interruptions = count("interruptions");
                if (const auto* total = member(*x, "total"); total != nullptr && total->is_number())
                    out.xrunTotal = count("total");
                // WS-153 (fase c): desde cuándo cuenta, el último corte y el `seq` del historial (para pedirlo).
                out.xrunSince = cutsSinceFrom(member(*x, "since"));
                out.xrunLast = cutEntryFrom(member(*x, "last"));
                out.xrunLastSeq = count("lastSeq");
            }
            a.cpuLoad = static_cast<float>(getNumber(*audio, "cpuLoad"));
            a.lastError = getString(*audio, "lastError"); // WS-060 (a): null = sin fallo
            a.lastErrorCause =
                statusCauseOf(*audio, "lastErrorCode", "lastErrorArgs", "audio.lastError"); // WS-334 (3b)
            // WS-022: entrada y salida por separado y la descripción del dispositivo configurado (null = ninguno).
            out.audioInputDevice = getString(*audio, "inputDevice");
            out.audioOutputDevice = getString(*audio, "outputDevice");
            if (const auto* device = member(*audio, "device"); device != nullptr && device->is_object())
                out.audioDevice = descriptionFrom(*device);
            if (const auto* loopback = member(*audio, "loopback"); loopback != nullptr && loopback->is_object())
                out.loopback = loopbackFrom(*loopback);
        }
    }

    // Límites y uso.
    if (const auto* limits = member(doc, "limits"); limits != nullptr && limits->is_object())
    {
        out.limits.channels = limitValue(*limits, "channels", true);
        out.limits.pluginInstances = limitValue(*limits, "pluginInstances", true);
        out.limits.remoteClients = limitValue(*limits, "remoteClients", true);
        out.usage.channels = {limitValue(*limits, "channels", false), out.limits.channels};
        out.usage.pluginInstances = {limitValue(*limits, "pluginInstances", false), out.limits.pluginInstances};
        out.usage.remoteClients = {limitValue(*limits, "remoteClients", false), out.limits.remoteClients};
        out.hasUsage = true;
    }

    // Sesión.
    auto& session = out.session;
    if (const auto* s = member(doc, "session"))
    {
        session.id = getString(*s, "id");
        session.name = getString(*s, "name");
        out.dirty = getBool(*s, "dirty");
        out.sessionPath = getString(*s, "path");
        out.sessionReadOnly = getBool(*s, "readOnly");
        if (const auto* imported = member(*s, "importedFrom"); imported != nullptr && imported->is_object())
            out.sessionImportedFrom = getString(*imported, "path"); // WS-230 (d)
        // WS-249 (a): recientes y recuperación (un motor anterior no las publica: lista vacía y null)
        if (const auto* recent = member(*s, "recent"); recent != nullptr && recent->is_array())
            for (const auto& item : *recent)
                if (item.is_object())
                    out.recentSessions.push_back({getString(item, "path"), getString(item, "name"),
                                                  getBool(item, "exists", true),
                                                  getString(item, "usedAt")}); // ausente = sin fecha
        if (const auto* recovered = member(*s, "recovered"); recovered != nullptr && recovered->is_object())
        {
            out.sessionRecovered = true;
            out.sessionRecoveredAtMs = getInt64(*recovered, "at");
            out.sessionRecoveredOriginal = getString(*recovered, "original");
        }
        // WS-048 (b): presupuesto de latencia por canal (ms). Tolerante: no numérico, negativo o no finito = 0 (sin
        // presupuesto).
        const double budget = getNumber(*s, "latencyBudgetMs", 0.0);
        session.latencyBudgetMs = std::isfinite(budget) && budget > 0.0 ? static_cast<float>(budget) : 0.0f;
    }
    if (const auto* scanner = member(doc, "scanner"); scanner != nullptr)
        out.scanner = scannerFrom(*scanner);
    // --- WS-061 --- `control`: dispositivo MIDI, learn y bindings (los de un origen o acción ilegibles se saltan)
    if (const auto* control = member(doc, "control"); control != nullptr && control->is_object())
        out.control = controlFrom(*control);
    // --- fin WS-061 ---
    // --- WS-260 (e5) --- `modules.<id>`: el estado que publica cada módulo del motor, como texto JSON compacto
    if (const auto* modules = member(doc, "modules"); modules != nullptr && modules->is_object())
        for (const auto& item : modules->items())
            out.modules[item.key()] = item.value().dump(-1, ' ', false, json::error_handler_t::replace);
    // --- fin WS-260 (e5) ---
    // --- WS-037 (b) --- `network`: sólo direcciones en texto; el puerto fuera de rango se ignora
    if (const auto* network = member(doc, "network"); network != nullptr && network->is_object())
    {
        out.network.lan = getBool(*network, "lan");
        const int port = getInt(*network, "port");
        out.network.port = port > 0 && port <= 65535 ? static_cast<std::uint16_t>(port) : std::uint16_t{0};
        if (const auto* addresses = member(*network, "addresses"); addresses != nullptr && addresses->is_array())
            for (const auto& address : *addresses)
                if (address.is_string())
                    out.network.addresses.push_back(address.get<std::string>());
    }
    // --- fin WS-037 (b) ---
    session.audio.sampleRate = out.audio.sampleRate > 0.0 ? out.audio.sampleRate : 48000.0;
    session.audio.bufferSize = out.audio.bufferSize > 0 ? out.audio.bufferSize : 64;
    session.audio.deviceType = out.audio.backend;
    session.audio.deviceName = out.audio.deviceName;

    if (const auto* channels = member(doc, "channels"))
        for (const auto& key : orderedKeys(doc, "channelOrder", "channels"))
            if (const auto id = parseChannelId(key))
            {
                const json& channel = channels->at(key);
                session.channels.push_back(channelFrom(*id, channel));
                if (member(channel, "inputGainDb") != nullptr) // WS-211 (c); WS-215: basta la de entrada
                    out.stageGainChannels.push_back(*id);
                if (const auto* listen = member(channel, "listenInput"); listen != nullptr && listen->is_boolean())
                {
                    out.listenInputChannels.push_back(*id); // WS-219 (b3)
                    if (listen->get<bool>())
                        out.listeningChannels.push_back(*id);
                }
                if (getBool(channel, "solo")) // WS-025 (b)
                    out.soloed.push_back(*id);
                out.channelLatencySamples[id->value] = getInt(channel, "latencySamples");
                out.channelCompensationSamples[id->value] = getInt(channel, "compensationSamples");
            }
    // WS-252 (b): bus de escucha y solos. Un motor anterior no trae `listen`: `known` queda en false.
    if (const auto* listen = member(doc, "listen"); listen != nullptr && listen->is_object())
    {
        auto& info = out.listen;
        info.known = true;
        info.designated = getBool(*listen, "designated");
        info.outputs = getInts(*listen, "outputs");
        info.afl = getString(*listen, "point") == "afl";
        info.levelDb = static_cast<float>(getNumber(*listen, "levelDb", -10.0));
        info.available = getBool(*listen, "available");
        info.reason = getString(*listen, "reason", "none");
        info.missing = getInts(*listen, "missing");
        info.freeOutputs = getInts(*listen, "freeOutputs");
        for (const auto& key : getStrings(*listen, "overlapping"))
            if (const auto id = parseChannelId(key))
                info.overlapping.push_back(*id);
        if (const auto* solo = member(doc, "solo"); solo != nullptr && solo->is_object())
        {
            for (const auto& key : getStrings(*solo, "active"))
                if (const auto id = parseChannelId(key))
                    info.soloActive.push_back(*id);
            info.soloOnListen = getString(*solo, "routing") == "listen";
        }
    }
    if (const auto* plugins = member(doc, "plugins"); plugins != nullptr && plugins->is_object())
        for (const auto& item : plugins->items())
            if (const auto id = parsePluginId(item.key()))
            {
                session.plugins.push_back(pluginFrom(*id, item.value()));
                out.pluginLatencySamples[id->value] = getInt(item.value(), "latencySamples");
                out.details[id->value] = detailFrom(item.value(), member(doc, "editors"), item.key());
                out.pluginStatus[id->value] = statusFrom(item.value());
            }
    // WS-060 (a): informe de latencia del grafo vivo. Sin `latency` o sin nodos (motor sin audio) = desconocida.
    if (const auto* latency = member(doc, "latency"); latency != nullptr && latency->is_object())
    {
        auto& report = out.latency;
        report.generation = static_cast<std::uint64_t>(std::max(0, getInt(*latency, "generation")));
        report.maxOutputSamples = getInt(*latency, "maxOutputSamples");
        if (const auto* nodes = member(*latency, "nodes"); nodes != nullptr && nodes->is_object())
            for (const auto& item : nodes->items())
                report.nodes[item.key()] = {getInt(item.value(), "in"), getInt(item.value(), "out")};
        if (const auto* delays = member(*latency, "delays"); delays != nullptr && delays->is_array())
            for (const auto& item : *delays)
                report.delays.push_back({getString(item, "from"), getString(item, "to"),
                                         getString(item, "port") == "sidechain", getInt(item, "samples")});
        report.known = !report.nodes.empty();
    }
    // El mapa de plugins no tiene orden propio: por número, para que la proyección sea estable.
    std::sort(session.plugins.begin(), session.plugins.end(),
              [](const PluginModel& a, const PluginModel& b) { return a.id.value < b.id.value; });

    if (const auto* snapshots = member(doc, "snapshots"))
        for (const auto& key : orderedKeys(doc, "snapshotOrder", "snapshots"))
            if (const auto id = parseSnapshotId(key))
                session.snapshots.push_back(snapshotFrom(*id, snapshots->at(key)));
    if (const auto* active = member(doc, "activeSnapshot"); active != nullptr && active->is_string())
        if (const auto id = parseSnapshotId(active->get<std::string>()))
            session.activeSnapshot = *id;
    return out;
}

bool parseCutsLogReply(std::string_view text, CutsLogReply& out)
{
    const auto doc = json::parse(text, nullptr, false);
    if (!doc.is_object())
        return false;
    const auto* entries = member(doc, "entries");
    if (entries == nullptr || !entries->is_array())
        return false;
    CutsLogReply reply;
    for (const auto& item : *entries)
        if (auto e = cutEntryFrom(&item))
            reply.entries.push_back(std::move(*e));
    std::sort(reply.entries.begin(), reply.entries.end(),
              [](const CutEntry& a, const CutEntry& b) { return a.seq < b.seq; });
    reply.lastSeq = getCount(doc, "lastSeq");
    reply.dropped = getCount(doc, "dropped");
    reply.droppedEvents = getCount(doc, "droppedEvents");
    reply.since = cutsSinceFrom(member(doc, "since"));
    reply.capacity = std::max(1, getInt(doc, "capacity", 200));
    out = std::move(reply);
    return true;
}

bool parseProcessesReply(std::string_view text, ProcessesSnapshot& out)
{
    const auto doc = json::parse(text, nullptr, false);
    if (!doc.is_object())
        return false;
    const auto* list = member(doc, "processes");
    if (list == nullptr || !list->is_array())
        return false;
    ProcessesSnapshot next;
    next.supported = getBool(doc, "supported", true);
    next.warmingUp = getBool(doc, "warmingUp", false);
    next.sort = getString(doc, "sort") == "memory" ? ProcessSort::Memory : ProcessSort::Cpu;
    next.intervalMs = std::max(1, getInt(doc, "intervalMs", 2000));
    next.cpuTotalPercent = getNumber(doc, "cpuTotalPercent", -1.0); // null = no se sabe
    next.wallTime = getString(doc, "wallTime");
    for (const auto& item : *list)
    {
        if (!item.is_object() || getString(item, "name").empty())
            continue;
        ProcessInfo p;
        p.name = getString(item, "name");
        p.pid = getInt64(item, "pid");
        p.cpuPercent = getNumber(item, "cpuPercent");
        p.memoryMb = getNumber(item, "memoryMb");
        p.self = getBool(item, "self", false);
        next.processes.push_back(std::move(p));
    }
    next.loaded = true;
    out = std::move(next);
    return true;
}

std::vector<AudioDeviceInfo> parseAudioDevices(std::string_view text)
{
    std::vector<AudioDeviceInfo> devices;
    const auto doc = json::parse(text, nullptr, false);
    const auto* backends = member(doc, "backends");
    if (backends == nullptr || !backends->is_array())
        return devices;
    for (const auto& backend : *backends)
    {
        const auto* list = member(backend, "devices");
        if (list == nullptr || !list->is_array())
            continue;
        for (const auto& d : *list)
        {
            AudioDeviceInfo info;
            info.backend = getString(backend, "name");
            info.name = getString(d, "name");
            if (const auto* v = member(d, "inputNames"); v != nullptr && v->is_array())
                for (const auto& n : *v)
                    info.inputNames.push_back(n.is_string() ? n.get<std::string>() : std::string{});
            if (const auto* v = member(d, "outputNames"); v != nullptr && v->is_array())
                for (const auto& n : *v)
                    info.outputNames.push_back(n.is_string() ? n.get<std::string>() : std::string{});
            if (const auto* v = member(d, "sampleRates"); v != nullptr && v->is_array())
                for (const auto& n : *v)
                    if (n.is_number())
                        info.sampleRates.push_back(n.get<double>());
            info.bufferSizes = getInts(d, "bufferSizes");
            info.defaultSampleRate = getNumber(d, "defaultSampleRate");
            info.defaultBufferSize = getInt(d, "defaultBufferSize");
            info.isInput = getBool(d, "isInput");
            info.isOutput = getBool(d, "isOutput");
            info.error = getString(d, "error");
            info.errorCause = statusCauseOf(d, "errorCode", "errorArgs", "audio.deviceError"); // WS-334 (3b)
            devices.push_back(std::move(info));
        }
    }
    return devices;
}

std::vector<AudioBackendDevices> parseAudioBackends(std::string_view text)
{
    std::vector<AudioBackendDevices> out;
    const auto doc = json::parse(text, nullptr, false);
    const auto* backends = member(doc, "backends");
    if (backends == nullptr || !backends->is_array())
        return out;
    for (const auto& backend : *backends)
    {
        AudioBackendDevices names;
        names.backend = getString(backend, "name");
        if (names.backend.empty())
            continue;
        names.separateInputsAndOutputs = getBool(backend, "separateInputsAndOutputs");
        names.inputs = getStrings(backend, "inputs");
        names.outputs = getStrings(backend, "outputs");
        names.defaultInput = getString(backend, "defaultInput");
        names.defaultOutput = getString(backend, "defaultOutput");
        out.push_back(std::move(names));
    }
    return out;
}

AudioDeviceDescription parseAudioDescription(std::string_view text)
{
    const auto doc = json::parse(text, nullptr, false);
    if (!doc.is_object())
    {
        AudioDeviceDescription bad;
        bad.error = "respuesta ilegible";
        return bad;
    }
    return descriptionFrom(doc);
}

std::vector<PluginDescription> parsePluginCatalog(std::string_view text)
{
    std::vector<PluginDescription> plugins;
    const auto doc = json::parse(text, nullptr, false);
    const auto* list = member(doc, "plugins");
    if (list == nullptr || !list->is_array())
        return plugins;
    for (const auto& item : *list)
    {
        const auto format = parsePluginFormat(getString(item, "format"));
        if (!format || getString(item, "uid").empty())
            continue;
        PluginDescription d;
        d.ref.format = *format;
        d.ref.uid = getString(item, "uid");
        d.ref.name = getString(item, "name");
        d.ref.vendor = getString(item, "vendor");
        d.ref.version = getString(item, "version");
        d.ref.path = getString(item, "path");
        d.category = getString(item, "category");
        d.numInputs = getInt(item, "numInputs");
        d.numOutputs = getInt(item, "numOutputs");
        d.hasEditor = getBool(item, "hasEditor");
        d.isInstrument = getBool(item, "isInstrument");
        d.acceptsMidi = getBool(item, "acceptsMidi");
        d.sidechainChannels = getInt(item, "sidechainChannels");
        // WS-048 (b): latencia medida por el escáner; ausente, ilegible o negativa = -1 ("?").
        d.latencySamples48k = std::max(-1, getInt(item, "latencySamples48k", -1));
        d.latencyVariesWithBuffer = getBool(item, "latencyVariesWithBuffer");
        plugins.push_back(std::move(d));
    }
    return plugins;
}

std::string catalogThumbnailKey(const PluginRef& ref)
{
    return std::string(toString(ref.format)) + "|" + ref.uid;
}

std::unordered_map<std::string, std::uint64_t> parseCatalogThumbnailRevisions(std::string_view text)
{
    std::unordered_map<std::string, std::uint64_t> revisions;
    const auto doc = json::parse(text, nullptr, false);
    const auto* list = member(doc, "plugins");
    if (list == nullptr || !list->is_array())
        return revisions;
    for (const auto& item : *list)
    {
        const auto format = parsePluginFormat(getString(item, "format"));
        const auto uid = getString(item, "uid");
        const auto* thumbnail = member(item, "thumbnail");
        if (!format || uid.empty() || thumbnail == nullptr || !thumbnail->is_object())
            continue;
        const auto it = thumbnail->find("revision");
        if (it == thumbnail->end() || !it->is_number_unsigned() || it->get<std::uint64_t>() == 0)
            continue;
        PluginRef ref;
        ref.format = *format;
        ref.uid = uid;
        revisions[catalogThumbnailKey(ref)] = it->get<std::uint64_t>();
    }
    return revisions;
}

namespace
{
/// docs/protocol.md dice "crashed" / "timedOut", pero el catálogo del motor guarda hoy "Crashed" / "TimedOut" para lo
/// que escanea él mismo (hallazgo WS-039 c). La UI acepta las dos grafías y habla siempre la del protocolo.
std::string normaliseBlacklistReason(const std::string& reason)
{
    std::string lower;
    for (const char c : reason)
        lower += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (lower == "crashed")
        return "crashed";
    if (lower == "timedout")
        return "timedOut";
    return reason;
}
} // namespace

std::vector<MidiDeviceInfo> parseMidiDevices(std::string_view text)
{
    std::vector<MidiDeviceInfo> devices;
    const auto doc = json::parse(text, nullptr, false);
    const auto* list = member(doc, "devices");
    if (list == nullptr || !list->is_array())
        return devices;
    for (const auto& item : *list)
    {
        MidiDeviceInfo info;
        info.id = getString(item, "id");
        info.name = getString(item, "name", info.id);
        if (!info.id.empty())
            devices.push_back(std::move(info));
    }
    return devices;
}

std::vector<BlacklistEntry> parseBlacklist(std::string_view text)
{
    std::vector<BlacklistEntry> entries;
    const auto doc = json::parse(text, nullptr, false);
    const auto* files = member(doc, "files");
    if (files == nullptr || !files->is_array())
        return entries;
    for (const auto& item : *files)
    {
        BlacklistEntry entry;
        entry.path = getString(item, "path");
        entry.reason = normaliseBlacklistReason(getString(item, "reason"));
        entry.when = getString(item, "when");
        if (!entry.path.empty())
            entries.push_back(std::move(entry));
    }
    return entries;
}

bool parseRemovedFlag(std::string_view text, bool fallback)
{
    const auto doc = json::parse(text, nullptr, false);
    return getBool(doc, "removed", fallback);
}

std::uint64_t projectedXruns(const ProjectedState& p) noexcept
{
    if (p.xrunTotal) // WS-153: el motor ya deduplica (docs/protocol.md, `engine.audio.xruns`)
        return *p.xrunTotal;
    const auto& a = p.audio; // motor anterior: la regla de siempre más las sobrecargas, como el remoto
    return a.overruns + std::max(a.driverXruns, a.callbackGaps);
}

RackState projectRackState(const ProjectedState& p, const std::vector<AudioDeviceInfo>& devices)
{
    // WS-317: sin texto traducido (esta función corre en el hilo de red); `composeRackTexts` lo añade en la interfaz.
    RackState s = buildRackData(p.session, p.limits, p.soloed, p.showLocked);
    s.connection = ConnectionStatus::Connected;
    s.sessionDirty = p.dirty;
    s.sessionPath = p.sessionPath;
    s.sessionReadOnly = p.sessionReadOnly;                   // WS-198 (c2)
    s.sessionImportedFrom = p.sessionImportedFrom;           // WS-230 (d)
    s.recentSessions = p.recentSessions;                     // WS-249 (a)
    s.sessionRecovered = p.sessionRecovered;                 // WS-249 (a)
    s.sessionRecoveredAtMs = p.sessionRecoveredAtMs;         // WS-249 (a)
    s.sessionRecoveredOriginal = p.sessionRecoveredOriginal; // WS-249 (a)
    s.sessionId = p.session.id;                              // WS-073
    s.network = p.network;                                   // WS-037 (b)
    s.control = p.control;                                   // WS-061
    s.lifecycle = p.lifecycle;                               // WS-198 (c2)
    s.listen = p.listen;                                     // WS-252 (b)
    s.panic.on = p.panicOn; // WS-050 (b): el reloj del pong lo añade ProtocolRackSource
    s.panic.sinceMs = p.panicSinceMs;
    s.sampleRate = p.session.audio.sampleRate;
    s.bufferSize = p.session.audio.bufferSize;
    for (auto& channel : s.channels) // WS-211 (c): sin las claves en el documento, la interfaz no enseña las celdas
        channel.stageGainsKnown =
            std::find(p.stageGainChannels.begin(), p.stageGainChannels.end(), channel.id) != p.stageGainChannels.end();
    for (auto& channel : s.channels) // WS-219 (b3): sin la clave el botón no sale
    {
        const auto has = [&](const std::vector<ChannelId>& v)
        { return std::find(v.begin(), v.end(), channel.id) != v.end(); };
        channel.listenInputKnown = has(p.listenInputChannels);
        channel.listenInput = has(p.listeningChannels);
    }
    if (p.hasUsage)
        s.usage = p.usage;

    // WS-081: los parámetros vivos de cada plugin salen del documento de estado (`details`), con su nombre y pasos.
    for (auto& plugin : s.live.plugins)
        if (const auto it = p.details.find(plugin.id.value); it != p.details.end() && !it->second.params.empty())
        {
            plugin.params.clear();
            for (const auto& prm : it->second.params)
                plugin.params.push_back({prm.id, prm.value, prm.steps, prm.name});
        }

    // Latencias: las que informa el motor, no las estimadas del mock.
    const double sr = p.session.audio.sampleRate;
    s.latencyMs = 0.0f;
    for (auto& channel : s.channels)
    {
        for (auto& slot : channel.slots)
        {
            const auto it = p.pluginLatencySamples.find(slot.id.value);
            slot.latencyMs = it == p.pluginLatencySamples.end() ? 0.0f : samplesToMs(it->second, sr);
            if (const auto st = p.pluginStatus.find(slot.id.value); st != p.pluginStatus.end()) // WS-073
            {
                slot.instance = st->second.instance;
                slot.nonFiniteBlocks = st->second.nonFiniteBlocks;
                slot.thumbnail = st->second.thumbnail;
                slot.listenBypassKnown = st->second.listenBypassKnown; // WS-220 (b)
                slot.listenBypass = st->second.listenBypass;
            }
        }
        if (channel.active)
            if (const auto it = p.channelLatencySamples.find(channel.id.value); it != p.channelLatencySamples.end())
                s.latencyMs = std::max(s.latencyMs, samplesToMs(it->second, sr));
    }

    // Pantalla I/O. El loopback es el de `engine.audio.loopback` (WS-054 b).
    const auto& a = p.audio;
    IoState io;
    io.engine = a.state;
    io.backend = a.backend;
    io.deviceName = a.deviceName;
    io.lastError = a.lastError;           // WS-060 (a)
    io.lastErrorCause = a.lastErrorCause; // WS-334 (3b)
    io.loopback = p.loopback;             // WS-054 (b)
    io.reportedLatencyMs = samplesToMs(a.inputLatencySamples + a.outputLatencySamples, sr);
    io.engineSampleRate = a.sampleRate; // WS-153 (c): lo que el motor tiene abierto, para el consejo del panel
    io.engineBufferSize = a.effectiveBufferSize > 0 ? a.effectiveBufferSize : a.bufferSize;
    io.xruns = projectedXruns(p);            // WS-153: la misma definición que el remoto
    io.cuts.known = p.xrunTotal.has_value(); // con un motor anterior sólo hay total
    io.cuts.total = io.xruns;
    io.cuts.overload = a.overloads;
    io.cuts.late = a.lateCallbacks;
    io.cuts.driver = a.driverCuts;
    io.cuts.startup = a.startupXruns;
    io.cuts.interruptions = a.interruptions;
    io.cuts.since = p.xrunSince;
    io.cuts.last = p.xrunLast;
    io.cuts.lastSeq = p.xrunLastSeq;
    // WS-034 (b): entrada y salida por separado. Un motor anterior a WS-022 sólo publica `deviceName`: vale para los
    // dos.
    io.inputDevice = p.audioInputDevice;
    io.outputDevice = p.audioOutputDevice;
    if (io.inputDevice.empty() && io.outputDevice.empty() && !a.deviceName.empty() && !p.audioDevice)
    {
        io.inputDevice = a.deviceName;
        io.outputDevice = a.deviceName;
    }
    if (p.audioDevice && p.audioDevice->error.empty())
    {
        // La descripción del dispositivo configurado trae canales, tasas y buffers del par.
        io.inputNames = p.audioDevice->inputNames;
        io.outputNames = p.audioDevice->outputNames;
        io.sampleRates = p.audioDevice->sampleRates;
        io.bufferSizes = p.audioDevice->bufferSizes;
        io.warnings = p.audioDevice->warnings;
        io.warningCauses = p.audioDevice->warningCauses; // WS-334 (4c)
    }
    else
    {
        // Sin descripción: la lista con detalle de `audio.listDevices`, cada lado del dispositivo que le toca.
        const AudioDeviceInfo* input = nullptr;
        const AudioDeviceInfo* output = nullptr;
        for (const auto& device : devices)
        {
            if (device.backend != a.backend)
                continue;
            if (device.name == io.inputDevice && !device.inputNames.empty())
                input = &device;
            if (device.name == io.outputDevice && !device.outputNames.empty())
                output = &device;
        }
        if (input != nullptr)
            io.inputNames = input->inputNames;
        if (output != nullptr)
            io.outputNames = output->outputNames;
        const auto* either = output != nullptr ? output : input;
        if (either != nullptr)
        {
            io.sampleRates = either->sampleRates;
            io.bufferSizes = either->bufferSizes;
        }
    }
    s.io = std::move(io);

    // Color de los snapshots: el del documento (0 = sin color).
    for (std::size_t i = 0; i < s.snapshots.size() && i < p.session.snapshots.size(); ++i)
        s.snapshots[i].colourArgb = parseHexColour(p.session.snapshots[i].color);
    return s;
}

std::string latencyNodeKey(NodeId node)
{
    const auto number = nodeNumber(node);
    switch (nodeSpace(node))
    {
    case NodeSpace::Plugin:
        return toString(PluginId{number});
    case NodeSpace::Host:
        return hostNodeToString(node);
    case NodeSpace::ChannelInput:
        return toString(ChannelId{number}) + ".in";
    case NodeSpace::ChannelPre:
        return toString(ChannelId{number}) + ".pre";
    case NodeSpace::ChannelTrim:
        return toString(ChannelId{number}) + ".trim";
    case NodeSpace::ChannelOutput:
        return toString(ChannelId{number}) + ".out";
    case NodeSpace::Listen: // WS-252 (CA-c7): las tomas de la escucha no se publican en la latencia
    case NodeSpace::Invalid:
        break;
    }
    return {};
}

ChainState projectChainState(const ProjectedState& p, ChannelId channel)
{
    ChainState st = buildChainState(p.session, channel);
    if (!st.valid)
        return st;
    // El motor publica la latencia por nodo y el PDC por conexión (WS-056/WS-060): se sustituye lo que el mock estima.
    // Sin informe (motor sin audio) no se enseña nada por ruta.
    for (auto& node : st.nodes) // WS-220 (b): la escucha se pinta como bypass; `bypass` sigue siendo el guardado
        if (node.kind == ChainNodeKind::Plugin)
            if (const auto it = p.pluginStatus.find(node.plugin.value);
                it != p.pluginStatus.end() && it->second.listenBypassKnown && it->second.listenBypass)
                node.listenBypass = true;
    const bool known = p.latency.known;
    st.pathLatencyKnown = known;
    st.latencyFromEngine = known;
    const double sr = p.session.audio.sampleRate;
    for (auto& node : st.nodes)
    {
        node.latencySamples = 0;
        node.latencyMs = 0.0f;
        node.pathLatencyMs = 0.0f;
        if (node.kind == ChainNodeKind::Plugin)
            if (const auto it = p.pluginLatencySamples.find(node.plugin.value); it != p.pluginLatencySamples.end())
            {
                node.latencySamples = it->second;
                node.latencyMs = samplesToMs(it->second, sr);
            }
        if (known)
            if (const auto it = p.latency.nodes.find(latencyNodeKey(node.id)); it != p.latency.nodes.end())
                node.pathLatencyMs = samplesToMs(it->second.out, sr);
    }
    if (known)
    {
        // Un nodo que no está en el grafo vivo (p. ej. un plugin que no está en el catálogo: suena en seco) deja pasar
        // la señal: su ruta es la de sus orígenes. Se propaga hasta que no cambie nada (el grafo es acíclico).
        const auto inReport = [&](const ChainNodeView& n) { return p.latency.nodes.count(latencyNodeKey(n.id)) != 0; };
        for (std::size_t pass = 0; pass < st.nodes.size(); ++pass)
        {
            bool changed = false;
            for (auto& node : st.nodes)
            {
                if (inReport(node))
                    continue;
                float best = 0.0f;
                for (const auto& edge : st.edges)
                    if (edge.to == node.id)
                        if (const auto* from = st.findNode(edge.from))
                            best = std::max(best, from->pathLatencyMs);
                if (best != node.pathLatencyMs)
                {
                    node.pathLatencyMs = best;
                    changed = true;
                }
            }
            if (!changed)
                break;
        }
    }
    for (auto& edge : st.edges)
    {
        edge.latencyMs = 0.0f;
        edge.pdcDelayMs = 0.0f;
        if (!known)
            continue;
        if (const auto* from = st.findNode(edge.from))
            edge.latencyMs = from->pathLatencyMs;
        const auto from = latencyNodeKey(edge.from);
        const auto to = latencyNodeKey(edge.to);
        const bool sidechain = edge.port == InputPort::Sidechain;
        for (const auto& delay : p.latency.delays)
            if (delay.from == from && delay.to == to && delay.sidechain == sidechain)
            {
                edge.pdcDelayMs = samplesToMs(delay.samples, sr);
                break;
            }
    }
    const auto it = p.channelLatencySamples.find(channel.value);
    st.totalLatencyMs = it == p.channelLatencySamples.end() ? 0.0f : samplesToMs(it->second, sr);
    if (const auto comp = p.channelCompensationSamples.find(channel.value); comp != p.channelCompensationSamples.end())
        st.compensationMs = samplesToMs(comp->second, sr);
    return st;
}

CommandResult commandResultFor(ErrorCode code) noexcept
{
    switch (code)
    {
    case ErrorCode::ShowLocked:
        return CommandResult::Locked;
    case ErrorCode::LimitChannels:
    case ErrorCode::LimitPluginInstances:
    case ErrorCode::LimitRemoteClients:
        return CommandResult::LimitReached;
    case ErrorCode::NotFoundNode:
    case ErrorCode::NotFoundChannel:
    case ErrorCode::NotFoundParam:
    case ErrorCode::NotFoundSnapshot:
    case ErrorCode::NotFoundPlugin:
    case ErrorCode::NotFoundEndpoint:
    case ErrorCode::NotFoundConnection:
    case ErrorCode::ControlNotFoundBinding:
    case ErrorCode::NotFoundBlacklist: // WS-025 (b)
        return CommandResult::NotFound;
    default:
        return CommandResult::Invalid;
    }
}

float linearToMeterDb(float linear) noexcept
{
    if (!(linear > 0.0f))
        return kMinDb;
    return clampDb(20.0f * std::log10(linear));
}
} // namespace backlinedsp::ui
