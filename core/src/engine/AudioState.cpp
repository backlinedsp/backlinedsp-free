// Runtime de audio en el documento de estado (WS-056). Ver AudioState.h.

#include "engine/AudioState.h"

#include "backlinedsp/session/StripBridge.h"
#include "engine/AudioCommands.h" // audioDeviceDescriptionJson
#include "protocol/EngineTexts.h" // WS-334 (3a)

#include <cmath>

namespace backlinedsp
{
namespace
{
using json = nlohmann::json;

const char* stateName(EngineState state, bool starting, bool opening) noexcept
{
    if (opening) // WS-060 (b): sondando o abriendo el dispositivo en el hilo de dispositivos
        return "opening";
    switch (state)
    {
    case EngineState::Closed:
        return starting ? "starting" : "closed";
    case EngineState::Starting:
        return "starting";
    case EngineState::Running:
        return "running";
    case EngineState::DeviceLost:
        return "deviceLost";
    case EngineState::Error:
        return "error";
    }
    return "closed";
}

const char* visibilityName(EditorVisibility visibility) noexcept
{
    switch (visibility)
    {
    case EditorVisibility::Closed:
        return "closed";
    case EditorVisibility::Hidden:
        return "hidden";
    case EditorVisibility::Visible:
        return "visible";
    }
    return "closed";
}

/// WS-115: `editors.<id>.fitBy`.
const char* fitByName(EditorFitBy fitBy) noexcept
{
    switch (fitBy)
    {
    case EditorFitBy::None:
        return "none";
    case EditorFitBy::Resize:
        return "resize";
    case EditorFitBy::Scale:
        return "scale";
    case EditorFitBy::Clip:
        return "clip";
    }
    return "none";
}

/// Dos decimales: cpuLoad cambia en cada lectura y no merece un delta por cada milésima.
double rounded(float value)
{
    return std::isfinite(value) ? std::round(static_cast<double>(value) * 100.0) / 100.0 : 0.0;
}

/// Un decimal (niveles en dB). @thread any @blocking no
json decibels(float value)
{
    return std::isfinite(value) ? json(std::round(static_cast<double>(value) * 10.0) / 10.0) : json(nullptr);
}

/// WS-054: `engine.audio.loopback`. Latencias sólo con `done`; pico y fondo con `done` y `noSignal`; null si no.
json loopbackJson(const LoopbackRuntime& l)
{
    const bool done = l.phase == LoopbackPhase::Done;
    const bool levels = done || l.phase == LoopbackPhase::NoSignal;
    const auto samples = [&](int value) { return done ? json(value) : json(nullptr); };
    const auto ms = [&](double value)
    { return done && l.sampleRate > 0.0 ? json(std::round(value * 100000.0 / l.sampleRate) / 100.0) : json(nullptr); };
    json result = {{"phase", toString(l.phase)},
                   {"id", l.id},
                   {"output", l.id != 0 ? json(l.output) : json(nullptr)},
                   {"input", l.id != 0 ? json(l.input) : json(nullptr)},
                   {"latencySamples", samples(l.latencySamples)},
                   {"latencyMs", ms(l.latencySamples)},
                   {"reportedInputSamples", samples(l.reportedInputSamples)},
                   {"reportedOutputSamples", samples(l.reportedOutputSamples)},
                   {"reportedMs", ms(l.reportedInputSamples + l.reportedOutputSamples)},
                   {"bufferSamples", samples(l.bufferSamples)},
                   {"hostAddedSamples", samples(l.hostAddedSamples)},
                   {"confidenceDb", levels ? decibels(l.confidenceDb) : json(nullptr)},
                   {"peakDb", levels ? decibels(l.peakDb) : json(nullptr)},
                   {"noiseFloorDb", levels ? decibels(l.noiseFloorDb) : json(nullptr)},
                   {"repetitions", done ? json(l.repetitions) : json(nullptr)},
                   {"measurementsSamples", done ? json(l.measurementsSamples) : json(nullptr)},
                   {"spreadSamples", samples(l.spreadSamples)},
                   {"error", l.error.empty() ? json(nullptr) : json(l.error)}};
    engine_texts::addStatusCause(result, "errorCode", "errorArgs", engine_texts::StatusField::AudioLoopbackError,
                                 l.errorCause);
    return result;
}
} // namespace

std::string nodeKey(NodeId node)
{
    const auto number = nodeNumber(node);
    const auto channel = [&](const char* suffix) { return toString(ChannelId{number}) + suffix; };
    switch (nodeSpace(node))
    {
    case NodeSpace::Plugin:
        return toString(PluginId{number});
    case NodeSpace::Host:
        return hostNodeToString(node);
    case NodeSpace::ChannelInput:
        return channel(".in");
    case NodeSpace::ChannelPre:
        return channel(".pre");
    case NodeSpace::ChannelTrim:
        return channel(".trim");
    case NodeSpace::ChannelOutput:
        return channel(".out");
    case NodeSpace::Listen: // WS-252: no debería llegar (AudioHost quita la escucha de `latency`)
        return "ls" + std::to_string(number);
    case NodeSpace::Invalid:
        break;
    }
    return "node" + std::to_string(node.value);
}

void applyAudioRuntime(json& state, const AudioRuntime& rt)
{
    // --- engine.audio: la pantalla I/O (el `io` de WS-056) ---
    auto& audio = state["engine"]["audio"];
    const auto& s = rt.status;
    const bool hasFormat = s.sampleRate > 0.0;
    audio["state"] = stateName(s.state, rt.starting, rt.opening);
    audio["backend"] = s.backend;
    audio["deviceName"] = s.deviceName;
    if (hasFormat)
    {
        audio["sampleRate"] = s.sampleRate;
        audio["bufferSize"] = s.bufferSize;
    }
    audio["effectiveBufferSize"] = s.effectiveBufferSize;
    audio["measuredPeriodMs"] = rounded(s.measuredPeriodMs * 10.0f) / 10.0; // tres decimales
    audio["inputLatencySamples"] = s.inputLatencySamples;
    audio["outputLatencySamples"] = s.outputLatencySamples;
    audio["cpuLoad"] = rounded(s.cpuLoad);
    audio["driverXruns"] = s.driverXruns;
    audio["overruns"] = s.overruns;
    audio["callbackGaps"] = s.callbackGaps;
    // WS-112: para atribuir saltos y xruns: último segundo completo y desde la apertura o audio.resetXruns
    audio["maxGapNs"] = s.maxGapNs;
    audio["maxCallbackNs"] = s.maxCallbackNs;
    audio["peakGapNs"] = s.peakGapNs;
    audio["peakCallbackNs"] = s.peakCallbackNs;
    // WS-153: cortes de audio clasificados (los tres de arriba siguen en bruto). `total` es lo que enseñan la UI y el
    // remoto; `since`, desde cuándo cuentan; `last`, el corte más reciente; `lastSeq`, para pedir `audio.xrunLog`.
    audio["xruns"] = {{"total", xrunTotal(s)},
                      {"overload", s.overloads},
                      {"late", s.lateCallbacks},
                      {"driver", s.driverCuts},
                      {"startup", s.startupXruns},
                      {"interruptions", s.interruptions},
                      {"since", rt.xrunSince ? xrunSinceJson(*rt.xrunSince) : json(nullptr)},
                      {"last", rt.xrunLast ? xrunEntryJson(*rt.xrunLast, false) : json(nullptr)},
                      {"lastSeq", rt.xrunLastSeq}};
    audio["numInputs"] = s.numInputs;
    audio["numOutputs"] = s.numOutputs;
    audio["lastError"] = s.lastError.empty() ? json(nullptr) : json(s.lastError);
    // WS-334 (3a): con forma, el motivo viaja también como código y argumentos (el texto de arriba no cambia).
    engine_texts::addStatusCause(audio, "lastErrorCode", "lastErrorArgs", engine_texts::StatusField::AudioLastError,
                                 s.lastErrorCause);
    // WS-060 (b): duración del último open() (con la vuelta al anterior si la hubo) en el hilo de dispositivos.
    audio["openMs"] = rt.lastOpenMs ? json(std::round(*rt.lastOpenMs * 10.0) / 10.0) : json(nullptr);
    if (rt.device)
    {
        audio["inputDevice"] = rt.device->inputDevice;
        audio["outputDevice"] = rt.device->outputDevice;
        audio["device"] = audioDeviceDescriptionJson(*rt.device);
    }
    audio["render"] = {{"nonFiniteOutputs", rt.render.nonFiniteOutputs},
                       {"oversizeBlocks", rt.render.oversizeBlocks},
                       {"recallRetries", rt.recallRetries},
                       {"graphGeneration", rt.graphGeneration}};
    audio["loopback"] = loopbackJson(rt.loopback); // WS-054

    // --- latencia por canal (incluye la alineación de salidas del PDC) ---
    auto& channels = state["channels"];
    for (const auto& path : rt.latency.channels)
    {
        const auto id = toString(path.channel);
        if (!channels.contains(id))
            continue;
        channels[id]["latencySamples"] = path.samples;
        channels[id]["compensationSamples"] = path.compensationSamples;
    }

    // --- plugins: latencia real, editor y estado de la instancia ---
    auto& plugins = state["plugins"];
    for (const auto& plugin : rt.plugins)
    {
        const auto id = toString(plugin.id);
        if (!plugins.contains(id))
            continue;
        auto& p = plugins[id];
        p["latencySamples"] = plugin.latencySamples;
        p["hasEditor"] = plugin.hasEditor;
        p["instance"] = toString(plugin.status);
        p["nonFiniteBlocks"] = plugin.nonFiniteBlocks;
        // WS-115: tamaño natural y límites del editor (null sin instancia, sin editor o aún sin medir)
        p["editorSize"] = nullptr;
        if (const auto& size = plugin.editorSize)
            p["editorSize"] = {{"width", size->width},         {"height", size->height},
                               {"resizable", size->resizable}, {"minWidth", size->minWidth},
                               {"minHeight", size->minHeight}, {"maxWidth", size->maxWidth},
                               {"maxHeight", size->maxHeight}, {"scalable", size->scalable}};
        if (plugin.thumbnail) // WS-086 (b): la de esta instancia
            p["thumbnail"] = {{"revision", plugin.thumbnail->revision},
                              {"width", plugin.thumbnail->width},
                              {"height", plugin.thumbnail->height},
                              {"source", "live"}};
    }

    // --- WS-086 (b): sin imagen viva, la de catálogo de su tipo (formato + uid de `ref`) ---
    if (rt.catalogThumbnails && !rt.catalogThumbnails->empty())
        for (auto& [id, p] : plugins.items())
        {
            if (!p.is_object() || (p.contains("thumbnail") && !p["thumbnail"].is_null()) || !p.contains("ref"))
                continue;
            const auto& ref = p["ref"];
            const auto format = parsePluginFormat(ref.value("format", std::string()));
            if (!format)
                continue;
            const auto meta =
                rt.catalogThumbnails->find(plugins_detail::thumbnailFileStem(*format, ref.value("uid", std::string())));
            if (meta == rt.catalogThumbnails->end())
                continue;
            p["thumbnail"] = {{"revision", meta->second.revision},
                              {"width", meta->second.width},
                              {"height", meta->second.height},
                              {"source", "catalog"}};
        }

    // --- latencia por nodo y PDC por conexión (vista Cadena, WS-044 b) ---
    json nodes = json::object();
    for (const auto& node : rt.latency.nodes)
        nodes[nodeKey(node.node)] = {{"in", node.inputSamples}, {"out", node.outputSamples}};
    json delays = json::array();
    for (const auto& delay : rt.latency.delays)
    {
        json item = {{"from", nodeKey(delay.connection.from)},
                     {"to", nodeKey(delay.connection.to)},
                     {"samples", delay.delaySamples}};
        if (delay.connection.toPort == InputPort::Sidechain)
            item["port"] = "sidechain";
        delays.push_back(std::move(item));
    }
    state["latency"] = {{"generation", rt.latency.generation},
                        {"maxOutputSamples", rt.latency.maxOutputSamples},
                        {"nodes", std::move(nodes)},
                        {"delays", std::move(delays)}};

    // --- editores que existen en el motor ---
    json editors = json::object();
    for (const auto& editor : rt.editors)
        editors[toString(editor.id)] = {{"visibility", visibilityName(editor.visibility)},
                                        {"bounds",
                                         {{"x", editor.placement.x},
                                          {"y", editor.placement.y},
                                          {"width", editor.placement.width},
                                          {"height", editor.placement.height}}},
                                        {"display", editor.placement.display},
                                        {"fullscreen", editor.placement.fullscreen},
                                        // WS-086 (b): marco con el que se creó la ventana
                                        {"frame", editor.placement.frame == EditorFrame::None ? "none" : "native"},
                                        // WS-115: cómo cabe el editor
                                        {"scale", editor.placement.scale},
                                        {"clipped", editor.placement.clipped},
                                        {"fitBy", fitByName(editor.placement.fitBy)},
                                        // WS-123: ventana dueña aplicada (HWND como número; 0 = ninguna)
                                        {"owner", editor.placement.owner},
                                        // WS-134: HWND actual de la ventana (0 = ninguna); cambia si WS-126 la recrea
                                        {"window", editor.placement.window}};
    state["editors"] = std::move(editors);
}
} // namespace backlinedsp
