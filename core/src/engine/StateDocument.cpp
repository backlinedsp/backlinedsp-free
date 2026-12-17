// Documento de estado del protocolo desde el modelo de sesión (WS-017): ver StateDocument.h.

#include "engine/StateDocument.h"

#include "backlinedsp/session/ActiveSet.h"
#include "backlinedsp/session/StripBridge.h"
#include "control/ControlJson.h"
#include "engine/AudioCommands.h" // WS-022: audioDeviceDescriptionJson
#include "engine/AudioState.h"    // WS-056
#include "protocol/EngineTexts.h" // WS-334 (3a)

#include <algorithm>
#include <charconv>
#include <cmath>

namespace backlinedsp
{
namespace
{
using json = nlohmann::json;

/// float -> JSON con la representación decimal más corta que vuelve al mismo float (0.62f -> 0.62).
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

/// Forma del canal para el Rack (WS-025): classifyChannel() de su proyección al grafo.
const char* shapeName(const ChannelModel& channel, const SessionModel& session)
{
    switch (classifyChannel(toStripDescription(channel, session)))
    {
    case ChannelShape::Linear:
        return "linear";
    case ChannelShape::Parallel:
        return "parallel";
    case ChannelShape::SidechainRouting:
        return "sidechainRouting";
    case ChannelShape::HostNodes:
        return "hostNodes";
    case ChannelShape::NotAChain:
        return "notAChain";
    }
    return "linear";
}

/// Nombres de flags de parámetro en el protocolo (docs/protocol.md): una lista, vacía si no hay ninguno.
json paramFlagNames(ParamFlags flags)
{
    json names = json::array();
    constexpr std::pair<ParamFlags, const char*> kNames[] = {
        {ParamFlags::Automatable, "automatable"}, {ParamFlags::Discrete, "discrete"}, {ParamFlags::Boolean, "boolean"},
        {ParamFlags::ReadOnly, "readOnly"},       {ParamFlags::Hidden, "hidden"},     {ParamFlags::Bypass, "bypass"}};
    for (const auto& [flag, name] : kNames)
        if (hasFlag(flags, flag))
            names.push_back(name);
    return names;
}

/// Valores guardados de un snapshot (`channels`, `plugins`, `sends`) para que la UI pinte diferencias con el estado
/// actual sin pedirlos aparte. Indexados por id, como el resto del documento.
/// WS-107: con `StateDetail::Light` sin `plugins` (lo pone StatePublisher).
json snapshotValues(const Snapshot& snapshot, StateDetail detail)
{
    json channels = json::object();
    for (const auto& channel : snapshot.channels)
        channels[toString(channel.channel)] = {{"gainDb", jsonFloat(channel.gainDb)}, {"mute", channel.mute}};
    json sends = json::object();
    for (const auto& send : snapshot.sends)
        sends[hostNodeToString(send.node)] = {{"gainDb", jsonFloat(send.gainDb)}, {"mute", send.mute}};
    if (detail == StateDetail::Light)
        return {{"channels", channels}, {"sends", sends}};
    return {{"channels", channels}, {"plugins", snapshotPluginsJson(snapshot)}, {"sends", sends}};
}

json limitUsage(const LimitUsage& usage)
{
    return {{"used", usage.used}, {"max", isUnlimited(usage.max) ? json(nullptr) : json(usage.max)}};
}

bool contains(const std::vector<ChannelId>& list, ChannelId id)
{
    return std::find(list.begin(), list.end(), id) != list.end();
}

bool contains(const std::vector<PluginId>& list, PluginId id)
{
    return std::find(list.begin(), list.end(), id) != list.end();
}
} // namespace

// --- WS-107 ---
json stateFloat(float value)
{
    return jsonFloat(value);
}

json paramFlagsJson(ParamFlags flags)
{
    return paramFlagNames(flags);
}

json paramGestureJson(std::optional<std::uint32_t> clientId)
{
    if (!clientId)
        return nullptr;
    return {{"source", "client"}, {"clientId", *clientId}};
}

void writePluginParams(json& target, const PluginModel& plugin, const GestureMap& gestures)
{
    json paramOrder = json::array();
    json params = json::object();
    for (const auto& param : plugin.params)
    {
        const auto paramId = toString(param.id);
        paramOrder.push_back(paramId);
        std::optional<std::uint32_t> gesture;
        if (!gestures.empty())
            if (const auto g = gestures.find({plugin.id.value, param.id.value}); g != gestures.end())
                gesture = g->second;
        // WS-025 (b): metadatos siempre presentes; los da la instancia real al proyectar sus parámetros.
        params[paramId] = {{"name", param.name},
                           {"value", jsonFloat(param.value)},
                           {"text", param.text},
                           {"unit", param.unit},
                           {"default", jsonFloat(param.defaultValue)},
                           {"steps", param.numSteps},
                           {"flags", paramFlagNames(param.flags)},
                           {"gesture", paramGestureJson(gesture)}};
    }
    target["paramOrder"] = std::move(paramOrder);
    target["params"] = std::move(params);
}

json snapshotPluginsJson(const Snapshot& snapshot)
{
    json plugins = json::object();
    for (const auto& plugin : snapshot.plugins)
    {
        json params = json::object();
        for (const auto& param : plugin.params)
            params[toString(param.id)] = jsonFloat(param.value);
        plugins[toString(plugin.plugin)] = {{"bypass", plugin.bypass}, {"params", params}};
    }
    return plugins;
}
// --- fin WS-107 ---

json buildStateDocument(const StateInputs& in, StateDetail detail)
{
    const auto& session = in.session;
    const auto active = resolveActiveSet(session, in.limits);
    int remoteClients = 0;
    for (const auto& client : in.clients)
        if (!client.localUi)
            ++remoteClients;
    const auto usage = computeUsage(active, in.limits, remoteClients);

    json state = json::object();
    state["engine"] = {{"audio",
                        // Sin motor de audio en este rol todavía (WS-010 se enchufa por las interfaces de WS-006).
                        {{"state", "closed"},
                         {"backend", ""},
                         {"deviceName", ""},
                         {"sampleRate", session.audio.sampleRate},
                         {"bufferSize", session.audio.bufferSize},
                         {"effectiveBufferSize", 0},
                         {"measuredPeriodMs", 0.0},
                         {"inputLatencySamples", 0},
                         {"outputLatencySamples", 0},
                         {"cpuLoad", 0.0},
                         {"driverXruns", 0},
                         {"overruns", 0},
                         {"callbackGaps", 0},
                         // WS-153: cortes clasificados (AudioState.cpp los rellena con audio real)
                         {"xruns",
                          {{"total", 0},
                           {"overload", 0},
                           {"late", 0},
                           {"driver", 0},
                           {"startup", 0},
                           {"interruptions", 0},
                           {"since", nullptr},
                           {"last", nullptr},
                           {"lastSeq", 0}}}}},
                       {"showLocked", in.showMode}};
    // --- WS-050 (a): botón de pánico ---
    state["engine"]["panic"] = {{"on", in.panic}, {"since", in.panicSinceMs ? json(*in.panicSinceMs) : json(nullptr)}};
    // --- fin WS-050 (a) ---
    // --- WS-198: rol del motor y última pérdida de la interfaz (null si nunca) ---
    state["engine"]["role"] = in.engineRole;
    state["engine"]["uiLoss"] = in.uiLoss;
    // --- fin WS-198 ---
    // --- WS-022: entrada y salida por separado y la descripción del dispositivo configurado (null = ninguno) ---
    auto& audio = state["engine"]["audio"];
    audio["inputDevice"] = in.audioDevice != nullptr ? in.audioDevice->inputDevice : std::string();
    audio["outputDevice"] = in.audioDevice != nullptr ? in.audioDevice->outputDevice : std::string();
    audio["device"] = in.audioDevice != nullptr ? audioDeviceDescriptionJson(*in.audioDevice) : json(nullptr);
    // --- fin WS-022 ---
    state["limits"] = {{"channels", limitUsage(usage.channels)},
                       {"pluginInstances", limitUsage(usage.pluginInstances)},
                       {"remoteClients", limitUsage(usage.remoteClients)}};
    // WS-249 (a): sesiones recientes y de dónde viene la sesión (autoguardado recuperado)
    json recent = json::array();
    for (const auto& entry : in.recent)
    {
        json item = {{"path", entry.path}, {"name", entry.name}, {"exists", entry.exists}};
        if (!entry.usedAt.empty()) // WS-249 (a, ronda 3): sin fecha (archivo antiguo) el campo no se publica
            item["usedAt"] = entry.usedAt;
        recent.push_back(std::move(item));
    }
    const json recovered =
        in.recovered
            ? json{{"at", in.recovered->atUnixMs},
                   {"original", in.recovered->originalPath.empty() ? json(nullptr) : json(in.recovered->originalPath)}}
            : json(nullptr);
    state["session"] = {
        {"id", session.id},
        {"name", in.sessionName.empty() ? session.name : in.sessionName},
        {"path", in.sessionPath.empty() ? json(nullptr) : json(in.sessionPath)},
        {"dirty", in.dirty},
        {"readOnly", in.readOnly},
        {"recent", recent},                           // WS-249 (a)
        {"recovered", recovered},                     // WS-249 (a)
        {"latencyBudgetMs", session.latencyBudgetMs}, // WS-048 (a)
        // WS-230 (b): null salvo en una sesión importada de un archivo antiguo (`.wstage`)
        {"importedFrom", in.sessionImportedFrom.empty()
                             ? json(nullptr)
                             : json{{"path", in.sessionImportedFrom}, {"format", std::string(kLegacySessionFormat)}}}};

    json channelOrder = json::array();
    json channels = json::object();
    for (const auto& channel : session.channels)
    {
        const auto id = toString(channel.id);
        channelOrder.push_back(id);
        json chain = json::array();
        for (const auto plugin : channel.chain)
            chain.push_back(toString(plugin));
        // Routing libre (WS-024, ADR-0006 anexo E): mismas claves que la sesión, siempre presentes.
        json sends = json::array();
        for (const auto& send : channel.sends)
            sends.push_back(
                {{"id", hostNodeToString(send.id)},
                 {"to", send.toSidechain.isValid() ? toString(send.toSidechain) + ":sidechain" : toString(send.toBus)},
                 {"pre", send.pre},
                 {"gainDb", jsonFloat(send.gainDb)},
                 {"mute", send.mute},
                 // WS-165: la toma SIEMPRE resuelta ("trim", "pre", "in", "plN", "ndN"), para que el cliente dibuje el
                 // cable sin conocer la regla de `pre`.
                 {"from", send.from ? endpointToString(*send.from) : std::string(send.pre ? "pre" : "trim")}});
        json nodes = json::array();
        for (const auto& node : channel.nodes)
            nodes.push_back(
                {{"id", hostNodeToString(node.id)}, {"kind", node.kind == HostNodeKind::Send ? "send" : "sum"}});
        json routing = json::array();
        for (const auto& connection : channel.routing)
        {
            json c = {{"from", endpointToString(connection.from)}, {"to", endpointToString(connection.to)}};
            if (connection.port == InputPort::Sidechain)
                c["port"] = "sidechain";
            routing.push_back(std::move(c));
        }
        const bool isBus = channel.kind == ChannelKind::Bus;
        channels[id] = {{"name", channel.name},
                        {"color", channel.color},
                        {"kind", isBus ? "bus" : "input"},
                        {"busWidth", isBus ? json(channel.busWidth) : json(nullptr)},
                        // WS-165: papel del bus ("fx" | "group"; null en un canal de entrada) y salida a otro bus
                        {"busRole", isBus ? json(busRoleToString(channel.busRole)) : json(nullptr)},
                        {"outBus", channel.outBus.isValid() ? json(toString(channel.outBus)) : json(nullptr)},
                        {"sends", sends},
                        {"nodes", nodes},
                        {"routing", routing},
                        {"shape", shapeName(channel, session)},
                        {"in", channel.in},
                        {"out", channel.out},
                        {"gainDb", jsonFloat(channel.gainDb)},
                        // WS-211 (ADR-0017): ganancia de entrada, siempre presente (WS-215: `chainOutGainDb` ya no
                        // se publica)
                        {"inputGainDb", jsonFloat(channel.inputGainDb)},
                        {"mute", channel.mute},
                        {"solo", contains(in.soloed, channel.id)},             // WS-025 (b)
                        {"listenInput", contains(in.listenInput, channel.id)}, // WS-219 (b2), siempre presente
                        {"active", contains(active.activeChannels, channel.id)},
                        {"chain", chain},
                        {"latencySamples", 0}};
    }
    state["channelOrder"] = channelOrder;
    state["channels"] = channels;

    // --- WS-252 (b): bus de escucha y solos (siempre presentes; un motor anterior no trae ninguna de las dos claves)
    // ---
    {
        const auto& listen = session.listen;
        json overlapping = json::array();
        for (const auto id : in.listen.status.overlapping)
            overlapping.push_back(toString(id));
        const bool designated = !listen.outputs.empty();
        state["listen"] = {{"designated", designated},
                           {"outputs", listen.outputs},
                           {"point", listen.afl ? "afl" : "pfl"},
                           {"levelDb", jsonFloat(listen.levelDb)},
                           {"available", in.listen.status.state == ListenState::Ok},
                           {"reason", toString(in.listen.status.state)},
                           {"missing", in.listen.status.missing},
                           {"overlapping", overlapping},
                           {"freeOutputs", in.listen.freeOutputs}};
        json soloActive = json::array();
        for (const auto& channel : session.channels)
            if (contains(in.soloed, channel.id))
                soloActive.push_back(toString(channel.id));
        state["solo"] = {{"active", soloActive}, {"routing", toString(in.listen.routing)}};
    }
    // --- fin WS-252 (b) ---

    json plugins = json::object();
    for (const auto& plugin : session.plugins)
    {
        plugins[toString(plugin.id)] = {
            {"label", plugin.label},
            {"bypass", plugin.bypass},
            {"listenBypass", contains(in.listenBypass, plugin.id)}, // WS-220 (a), siempre presente
            {"active", contains(active.activePlugins, plugin.id)},
            {"missing", plugin.missing},
            {"hasEditor", false},
            {"thumbnail", nullptr},  // WS-086 (b): la pone el audio real (AudioState)
            {"editorSize", nullptr}, // WS-115: ídem
            {"sidechainChannels", plugin.sidechainChannels ? json(*plugin.sidechainChannels) : json(nullptr)},
            {"latencySamples", 0},
            {"ref",
             {{"format", std::string(toString(plugin.ref.format))},
              {"uid", plugin.ref.uid},
              {"name", plugin.ref.name},
              {"vendor", plugin.ref.vendor},
              {"version", plugin.ref.version}}}};
        if (detail == StateDetail::Full) // WS-107: en `Light` los pone StatePublisher
            writePluginParams(plugins[toString(plugin.id)], plugin, in.gestures);
    }
    state["plugins"] = plugins;

    json snapshotOrder = json::array();
    json snapshots = json::object();
    for (const auto& snapshot : session.snapshots)
    {
        const auto id = toString(snapshot.id);
        snapshotOrder.push_back(id);
        json trigger = nullptr;
        if (snapshot.trigger)
            trigger = {{"midi",
                        {{"type", "programChange"},
                         {"channel", snapshot.trigger->channel},
                         {"program", snapshot.trigger->program}}}};
        snapshots[id] = {{"name", snapshot.name},
                         {"trigger", trigger},
                         {"color", snapshot.color},
                         {"keyTrigger", snapshot.keyTrigger}};
        snapshots[id].update(snapshotValues(snapshot, detail)); // WS-025 (b): channels, plugins y sends
    }
    state["snapshotOrder"] = snapshotOrder;
    state["snapshots"] = snapshots;
    state["activeSnapshot"] = session.activeSnapshot ? json(toString(*session.activeSnapshot)) : json(nullptr);
    state["editors"] = json::object();
    state["scanner"] = {{"running", in.scanner.running},
                        {"filesDone", in.scanner.filesDone},
                        {"filesTotal", in.scanner.filesTotal},
                        {"currentFile", in.scanner.currentFile.empty() ? json(nullptr) : json(in.scanner.currentFile)},
                        {"lastSummary", in.scanner.lastSummary},
                        {"roots", in.scanner.roots}};

    json clients = json::array();
    for (const auto& client : in.clients)
        clients.push_back(
            {{"clientId", client.clientId}, {"kind", std::string(toString(client.kind))}, {"name", client.name}});
    state["clients"] = clients;
    state["network"] = {
        {"lan", in.network.lan}, {"port", in.network.port}, {"addresses", in.network.addresses}}; // WS-037

    // WS-018: `devices` llega con el comando control.devices (entrega b); enumerar el SO en cada estado sería lento.
    state["control"] = {{"map", json::parse(controlToStateJson(session.control).dump())},
                        {"learn", {{"armed", in.control.learnArmed}}},
                        {"midiOpen", in.control.midiOpen},
                        {"oscOpen", in.control.oscOpen},
                        {"oscPort", in.control.oscPort == 0 ? json(nullptr) : json(in.control.oscPort)},
                        {"dropped", in.control.dropped},
                        {"lastError", in.control.lastError.empty() ? json(nullptr) : json(in.control.lastError)},
                        {"lastMessage", nullptr}};
    // WS-334 (3a): con forma, el motivo viaja también como código y argumentos (el texto no cambia).
    engine_texts::addStatusCause(state["control"], "lastErrorCode", "lastErrorArgs",
                                 engine_texts::StatusField::ControlLastError, in.control.lastErrorCause);
    if (const auto& last = in.control.lastMessage) // WS-062
        state["control"]["lastMessage"] = {{"kind", last->kind},
                                           {"channel", last->channel},
                                           {"number", last->number},
                                           {"value", last->value},
                                           {"ageMs", last->ageMs}};
    if (in.audioRuntime != nullptr) // --- WS-056: el audio real ---
        applyAudioRuntime(state, *in.audioRuntime);
    if (in.modules != nullptr && !in.modules->empty()) // WS-260 (e2): sólo existe si algún módulo publicó
        state["modules"] = *in.modules;
    return state;
}
} // namespace backlinedsp
