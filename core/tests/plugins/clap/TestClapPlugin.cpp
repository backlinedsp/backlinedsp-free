// ws-test.clap (WS-014 a; GUI en b): plugin CLAP de prueba, sólo con los headers de clap (sin JUCE) y, para la GUI,
// la API Win32. Lo cargan los tests del host CLAP por la ruta del árbol de build; nunca se copia a carpetas del
// sistema. Ver TestClapControl.h.
//
// Comprueba él mismo el modelo de hilos de CLAP con el thread-check del host: cada llamada marcada [main-thread] o
// [audio-thread] en los headers que llega en el papel equivocado suma en kQueryWrongThreadCalls.
// process() no asigna ni bloquea: buffers reservados en activate y atómicos.

#include "TestClapControl.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <new>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace
{
std::atomic<int> g_liveInstances{0};
std::atomic<int> g_entryInits{0};
std::atomic<int> g_liveGuiWindows{0};
std::atomic<int> g_guiLeakedAtDestroy{0};
constexpr int kGuiLogCapacity = 128;

enum Variant : int
{
    kPlain = 0,
    kSidechain = 1,
    kStereo = 2
};

struct ParamDef
{
    clap_id id;
    const char* name;
    const char* module;
    double minValue;
    double maxValue;
    double defaultValue;
    clap_param_info_flags flags;
};

constexpr clap_param_info_flags kAuto = CLAP_PARAM_IS_AUTOMATABLE;
constexpr clap_param_info_flags kStep = CLAP_PARAM_IS_STEPPED;
constexpr ParamDef kParams[] = {
    {kWsGain, "Gain", "", -60.0, 12.0, 0.0, kAuto},
    {kWsMode, "Mode", "", 0.0, 2.0, 0.0, kAuto | kStep | CLAP_PARAM_IS_ENUM},
    {kWsEnabled, "Enabled", "", 0.0, 1.0, 1.0, kAuto | kStep},
    {kWsBypass, "Bypass", "", 0.0, 1.0, 0.0, kAuto | kStep | CLAP_PARAM_IS_BYPASS},
    {kWsLevel, "Level", "", 0.0, 1.0, 0.0, CLAP_PARAM_IS_READONLY},
    {kWsLatency, "Latency", "", 0.0, 16384.0, 0.0, kAuto | kStep},
    {kWsTail, "Tail", "", 0.0, 30.0, 0.0, kAuto},
    {kWsProbe, "Probe", "", 0.0, 3.0, 0.0, CLAP_PARAM_IS_READONLY | kStep},
    {kWsFreq, "Freq", "Band 1", 20.0, 20000.0, 1000.0, kAuto},
    {kWsUnused, "Unused", "", 0.0, 1.0, 0.0, kAuto | CLAP_PARAM_IS_HIDDEN},
};
constexpr int kParamCount = static_cast<int>(sizeof(kParams) / sizeof(kParams[0]));
constexpr int kGainIndex = 0, kModeIndex = 1, kEnabledIndex = 2, kBypassIndex = 3, kLevelIndex = 4, kLatencyIndex = 5,
              kTailIndex = 6, kProbeIndex = 7;
constexpr uint32_t kMaxLatency = 16384;
constexpr uint32_t kStereoInitialLatency = 32;
constexpr const char* kModeNames[] = {"Clean", "Warm", "Hot"};
constexpr char kStateMagic[4] = {'W', 'S', 'T', 'C'};
constexpr uint32_t kStateVersion = 1;

int indexOf(clap_id id)
{
    for (int i = 0; i < kParamCount; ++i)
        if (kParams[i].id == id)
            return i;
    return -1;
}

struct TestClap
{
    clap_plugin_t plugin{};
    const clap_host_t* host = nullptr;
    const clap_host_params_t* hostParams = nullptr;
    const clap_host_latency_t* hostLatency = nullptr;
    const clap_host_log_t* hostLog = nullptr;
    const clap_host_thread_check_t* hostThreadCheck = nullptr;
    const clap_host_state_t* hostState = nullptr;
    const clap_host_tail_t* hostTail = nullptr;
    const clap_host_gui_t* hostGui = nullptr;
    Variant variant = kPlain;

    std::atomic<double> values[kParamCount];
    char names[kParamCount][CLAP_NAME_SIZE] = {};
    std::atomic<uint32_t> outgoing[kParamCount]; ///< bits: 1 inicio de gesto, 2 valor, 4 fin de gesto

    uint32_t mainChannels = 2;
    uint32_t keyChannels = 0;
    bool active = false;
    bool processing = false;
    double sampleRate = 48000.0;
    std::vector<float> delay[2];
    uint32_t delaySize = 0;
    uint32_t writeIndex = 0;
    uint32_t activeLatency = 0;
    double lastLevel = -1.0;
    double lastProbe = -1.0;
    std::atomic<int> pendingLogSeverity{-1};
    std::atomic<bool> restartOnActivate{false};

    std::atomic<int> activateCalls{0}, deactivateCalls{0}, startCalls{0}, stopCalls{0}, processCalls{0}, flushCalls{0},
        onMainCalls{0}, maxFrames{0}, keyChannelsSeen{0}, rejectedStates{0}, wrongThread{0}, lastMinFrames{0},
        lastMaxFrames{0}, hostGestureEvents{0};
    std::atomic<float> keyPeak{0.0f};

    // GUI (WS-014 b): sólo main, salvo lo que toca gui_request_resize desde otro hilo (atómicos).
    int guiMode = kGuiModeEmbedded;
    bool guiResizable = true;
    bool guiCreated = false;
    bool guiFloating = false;
    std::atomic<void*> guiWindow{nullptr}; ///< HWND
    void* guiParent = nullptr;             ///< HWND de set_parent o set_transient
    std::atomic<uint32_t> guiWidth{kWsGuiDefaultWidth};
    std::atomic<uint32_t> guiHeight{kWsGuiDefaultHeight};
    double guiScale = 1.0;
    char guiTitle[128] = {};
    int guiLog[kGuiLogCapacity] = {};
    int guiLogCount = 0;
    std::atomic<int> guiCreateCalls{0}, guiDestroyCalls{0}, guiShowCalls{0}, guiHideCalls{0}, guiSetSizeCalls{0},
        guiPaints{0};
};

TestClap& self(const clap_plugin_t* plugin)
{
    return *static_cast<TestClap*>(plugin->plugin_data);
}

bool onMain(const TestClap& t)
{
    return t.hostThreadCheck != nullptr && t.hostThreadCheck->is_main_thread(t.host);
}

bool onAudio(const TestClap& t)
{
    return t.hostThreadCheck != nullptr && t.hostThreadCheck->is_audio_thread(t.host);
}

void expectMain(TestClap& t)
{
    if (!onMain(t) || onAudio(t))
        t.wrongThread.fetch_add(1);
}

void expectAudio(TestClap& t)
{
    if (!onAudio(t) || onMain(t))
        t.wrongThread.fetch_add(1);
}

double clampTo(int index, double value)
{
    return std::clamp(value, kParams[index].minValue, kParams[index].maxValue);
}

uint32_t requestedLatency(const TestClap& t)
{
    return static_cast<uint32_t>(std::llround(t.values[kLatencyIndex].load()));
}

void handleEvent(TestClap& t, const clap_event_header_t& header)
{
    if (header.space_id != CLAP_CORE_EVENT_SPACE_ID)
        return;
    if (header.type == CLAP_EVENT_PARAM_GESTURE_BEGIN || header.type == CLAP_EVENT_PARAM_GESTURE_END)
    {
        t.hostGestureEvents.fetch_add(1);
        return;
    }
    if (header.type != CLAP_EVENT_PARAM_VALUE)
        return;
    const auto& event = reinterpret_cast<const clap_event_param_value_t&>(header);
    const int index = indexOf(event.param_id);
    if (index < 0 || (kParams[index].flags & CLAP_PARAM_IS_READONLY) != 0)
        return;
    const double value = clampTo(index, event.value);
    const double old = t.values[index].exchange(value);
    if (index == kLatencyIndex && t.active && requestedLatency(t) != t.activeLatency)
        t.host->request_restart(t.host); // CLAP 1.2: la latencia sólo cambia en activate
    if (index == kTailIndex && value != old && t.hostTail != nullptr && onAudio(t))
        t.hostTail->changed(t.host); // [audio-thread]
}

void pushValue(const clap_output_events_t* out, clap_id id, double value)
{
    clap_event_param_value_t event{};
    event.header = {sizeof(event), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0};
    event.param_id = id;
    event.note_id = -1;
    event.port_index = -1;
    event.channel = -1;
    event.key = -1;
    event.value = value;
    out->try_push(out, &event.header);
}

void pushGesture(const clap_output_events_t* out, clap_id id, bool begin)
{
    clap_event_param_gesture_t event{};
    event.header = {sizeof(event), 0, CLAP_CORE_EVENT_SPACE_ID,
                    static_cast<uint16_t>(begin ? CLAP_EVENT_PARAM_GESTURE_BEGIN : CLAP_EVENT_PARAM_GESTURE_END), 0};
    event.param_id = id;
    out->try_push(out, &event.header);
}

void handleInputs(TestClap& t, const clap_input_events_t* in)
{
    if (in == nullptr)
        return;
    const auto count = in->size(in);
    for (uint32_t i = 0; i < count; ++i)
        if (const auto* header = in->get(in, i))
            handleEvent(t, *header);
}

void pushOutgoing(TestClap& t, const clap_output_events_t* out)
{
    if (out == nullptr)
        return;
    for (int i = 0; i < kParamCount; ++i)
    {
        const auto bits = t.outgoing[i].exchange(0);
        if ((bits & 1u) != 0)
            pushGesture(out, kParams[i].id, true);
        if ((bits & 2u) != 0)
            pushValue(out, kParams[i].id, t.values[i].load());
        if ((bits & 4u) != 0)
            pushGesture(out, kParams[i].id, false);
    }
}

//======================================================================================================================
// clap_plugin
bool CLAP_ABI pluginInit(const clap_plugin_t* plugin)
{
    auto& t = self(plugin);
    const auto ext = [&t](const char* id) { return t.host->get_extension(t.host, id); };
    t.hostThreadCheck = static_cast<const clap_host_thread_check_t*>(ext(CLAP_EXT_THREAD_CHECK));
    t.hostParams = static_cast<const clap_host_params_t*>(ext(CLAP_EXT_PARAMS));
    t.hostLatency = static_cast<const clap_host_latency_t*>(ext(CLAP_EXT_LATENCY));
    t.hostLog = static_cast<const clap_host_log_t*>(ext(CLAP_EXT_LOG));
    t.hostState = static_cast<const clap_host_state_t*>(ext(CLAP_EXT_STATE));
    t.hostTail = static_cast<const clap_host_tail_t*>(ext(CLAP_EXT_TAIL));
    t.hostGui = static_cast<const clap_host_gui_t*>(ext(CLAP_EXT_GUI));
    expectMain(t);
    return true;
}

void destroyGuiWindow(TestClap& t);

void CLAP_ABI pluginDestroy(const clap_plugin_t* plugin)
{
    auto* t = &self(plugin);
    expectMain(*t);
    if (t->guiCreated)
    {
        g_guiLeakedAtDestroy.fetch_add(1); // CLAP: el host debe llamar a gui.destroy antes
        destroyGuiWindow(*t);
    }
    delete t;
    g_liveInstances.fetch_sub(1);
}

bool CLAP_ABI pluginActivate(const clap_plugin_t* plugin, double sampleRate, uint32_t minFrames, uint32_t maxFrames)
{
    auto& t = self(plugin);
    expectMain(t);
    if (t.active)
        t.wrongThread.fetch_add(1); // activate sobre un plugin activo: el host se equivoca
    t.sampleRate = sampleRate;
    t.lastMinFrames.store(static_cast<int>(minFrames));
    t.lastMaxFrames.store(static_cast<int>(maxFrames));
    t.delaySize = kMaxLatency + 1;
    for (auto& line : t.delay)
        line.assign(t.delaySize, 0.0f);
    t.writeIndex = 0;
    const auto latency = std::min(requestedLatency(t), kMaxLatency);
    if (latency != t.activeLatency)
    {
        t.activeLatency = latency;
        if (t.hostLatency != nullptr)
            t.hostLatency->changed(t.host); // [main-thread & being-activated]
    }
    t.active = true;
    t.activateCalls.fetch_add(1);
    if (t.restartOnActivate.load())
        t.host->request_restart(t.host);
    return true;
}

void CLAP_ABI pluginDeactivate(const clap_plugin_t* plugin)
{
    auto& t = self(plugin);
    expectMain(t);
    t.active = false;
    t.deactivateCalls.fetch_add(1);
}

bool CLAP_ABI pluginStartProcessing(const clap_plugin_t* plugin)
{
    auto& t = self(plugin);
    expectAudio(t);
    t.processing = true;
    t.startCalls.fetch_add(1);
    return true;
}

void CLAP_ABI pluginStopProcessing(const clap_plugin_t* plugin)
{
    auto& t = self(plugin);
    expectAudio(t);
    t.processing = false;
    t.stopCalls.fetch_add(1);
}

void CLAP_ABI pluginReset(const clap_plugin_t* plugin)
{
    expectAudio(self(plugin));
}

clap_process_status CLAP_ABI pluginProcess(const clap_plugin_t* plugin, const clap_process_t* process)
{
    auto& t = self(plugin);
    expectAudio(t);
    if (!t.active || !t.processing)
        t.wrongThread.fetch_add(1);
    t.processCalls.fetch_add(1);

    const double probe = (onMain(t) ? 1.0 : 0.0) + (onAudio(t) ? 2.0 : 0.0);
    if (probe != t.lastProbe)
    {
        t.lastProbe = probe;
        t.values[kProbeIndex].store(probe);
        pushValue(process->out_events, kWsProbe, probe);
    }
    handleInputs(t, process->in_events);
    if (const int severity = t.pendingLogSeverity.exchange(-1); severity >= 0 && t.hostLog != nullptr)
        t.hostLog->log(t.host, severity, "ws-test-clap: log desde process");
    pushOutgoing(t, process->out_events);

    const auto frames = process->frames_count;
    t.maxFrames.store(std::max(t.maxFrames.load(), static_cast<int>(frames)));
    if (process->audio_inputs_count < 1 || process->audio_outputs_count < 1)
        return CLAP_PROCESS_CONTINUE;
    const auto& in = process->audio_inputs[0];
    const auto& out = process->audio_outputs[0];
    const uint32_t channels = std::min({in.channel_count, out.channel_count, 2u});
    const double gainDb = t.values[kGainIndex].load();
    const float gain = static_cast<float>(std::pow(10.0, gainDb / 20.0));
    const bool dry = t.values[kBypassIndex].load() >= 0.5 || t.values[kEnabledIndex].load() < 0.5;
    const uint32_t latency = t.activeLatency;
    float peak = 0.0f;
    for (uint32_t i = 0; i < frames; ++i)
    {
        const uint32_t read = (t.writeIndex + t.delaySize - latency) % t.delaySize;
        for (uint32_t c = 0; c < channels; ++c)
        {
            auto& line = t.delay[c];
            line[t.writeIndex] = in.data32[c][i]; // se lee la entrada antes de escribir la salida (in-place)
            const float delayed = line[read];
            const float y = dry ? delayed : delayed * gain;
            out.data32[c][i] = y;
            peak = std::max(peak, std::abs(y));
        }
        t.writeIndex = (t.writeIndex + 1) % t.delaySize;
    }
    for (uint32_t c = channels; c < out.channel_count; ++c)
        std::memset(out.data32[c], 0, sizeof(float) * frames);

    if (t.variant == kSidechain && process->audio_inputs_count > 1)
    {
        const auto& key = process->audio_inputs[1];
        float keyMax = 0.0f;
        for (uint32_t c = 0; c < key.channel_count; ++c)
            for (uint32_t i = 0; i < frames; ++i)
                keyMax = std::max(keyMax, std::abs(key.data32[c][i]));
        t.keyPeak.store(keyMax);
        t.keyChannelsSeen.store(static_cast<int>(key.channel_count));
    }
    const double level = std::min(1.0, static_cast<double>(peak));
    if (std::abs(level - t.lastLevel) > 1e-6)
    {
        t.lastLevel = level;
        t.values[kLevelIndex].store(level);
        pushValue(process->out_events, kWsLevel, level);
    }
    return CLAP_PROCESS_CONTINUE;
}

void CLAP_ABI pluginOnMainThread(const clap_plugin_t* plugin)
{
    auto& t = self(plugin);
    expectMain(t);
    t.onMainCalls.fetch_add(1);
}

//======================================================================================================================
// clap.params
uint32_t CLAP_ABI paramsCount(const clap_plugin_t* plugin)
{
    expectMain(self(plugin));
    return static_cast<uint32_t>(kParamCount);
}

bool CLAP_ABI paramsGetInfo(const clap_plugin_t* plugin, uint32_t index, clap_param_info_t* info)
{
    auto& t = self(plugin);
    expectMain(t);
    if (index >= static_cast<uint32_t>(kParamCount) || info == nullptr)
        return false;
    const auto& def = kParams[index];
    *info = {};
    info->id = def.id;
    info->flags = def.flags;
    info->cookie = &t.values[index];
    std::snprintf(info->name, sizeof(info->name), "%s", t.names[index]);
    std::snprintf(info->module, sizeof(info->module), "%s", def.module);
    info->min_value = def.minValue;
    info->max_value = def.maxValue;
    info->default_value =
        (static_cast<int>(index) == kLatencyIndex && t.variant == kStereo) ? kStereoInitialLatency : def.defaultValue;
    return true;
}

bool CLAP_ABI paramsGetValue(const clap_plugin_t* plugin, clap_id id, double* value)
{
    auto& t = self(plugin);
    expectMain(t);
    const int index = indexOf(id);
    if (index < 0 || value == nullptr)
        return false;
    *value = t.values[index].load();
    return true;
}

bool CLAP_ABI paramsValueToText(const clap_plugin_t* plugin, clap_id id, double value, char* out, uint32_t capacity)
{
    expectMain(self(plugin));
    const int index = indexOf(id);
    if (index < 0 || out == nullptr || capacity == 0)
        return false;
    switch (id)
    {
    case kWsGain:
        std::snprintf(out, capacity, "%.1f dB", value);
        break;
    case kWsMode:
        std::snprintf(out, capacity, "%s", kModeNames[std::clamp(static_cast<int>(std::lround(value)), 0, 2)]);
        break;
    case kWsEnabled:
    case kWsBypass:
        std::snprintf(out, capacity, "%s", value >= 0.5 ? "On" : "Off");
        break;
    case kWsLatency:
        std::snprintf(out, capacity, "%ld smp", std::lround(value));
        break;
    case kWsTail:
        std::snprintf(out, capacity, "%.2f s", value);
        break;
    case kWsFreq:
        std::snprintf(out, capacity, "%.0f Hz", value);
        break;
    default:
        std::snprintf(out, capacity, "%.3f", value);
        break;
    }
    return true;
}

bool CLAP_ABI paramsTextToValue(const clap_plugin_t* plugin, clap_id id, const char* text, double* value)
{
    expectMain(self(plugin));
    const int index = indexOf(id);
    if (index < 0 || text == nullptr || value == nullptr)
        return false;
    if (id == kWsMode)
    {
        for (int i = 0; i < 3; ++i)
            if (std::strcmp(text, kModeNames[i]) == 0)
            {
                *value = i;
                return true;
            }
        return false;
    }
    if ((id == kWsEnabled || id == kWsBypass) && (std::strcmp(text, "On") == 0 || std::strcmp(text, "Off") == 0))
    {
        *value = text[1] == 'n' ? 1.0 : 0.0;
        return true;
    }
    char* end = nullptr;
    const double parsed = std::strtod(text, &end);
    if (end == text || !std::isfinite(parsed))
        return false;
    while (*end == ' ')
        ++end;
    for (const char* c = end; *c != '\0'; ++c) // sólo se admite una unidad detrás del número ("dB", "Hz"...)
        if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z')))
            return false;
    *value = clampTo(index, parsed);
    return true;
}

void CLAP_ABI paramsFlush(const clap_plugin_t* plugin, const clap_input_events_t* in, const clap_output_events_t* out)
{
    auto& t = self(plugin);
    if (t.active)
        expectAudio(t); // [active ? audio-thread : main-thread]
    else
        expectMain(t);
    t.flushCalls.fetch_add(1);
    handleInputs(t, in);
    pushOutgoing(t, out);
}

const clap_plugin_params_t kParamsExt{paramsCount,       paramsGetInfo,     paramsGetValue,
                                      paramsValueToText, paramsTextToValue, paramsFlush};

//======================================================================================================================
// clap.state
bool writeAll(const clap_ostream_t* stream, const void* data, uint64_t size)
{
    const auto* bytes = static_cast<const uint8_t*>(data);
    while (size > 0)
    {
        const auto written = stream->write(stream, bytes, size);
        if (written <= 0)
            return false;
        bytes += written;
        size -= static_cast<uint64_t>(written);
    }
    return true;
}

bool CLAP_ABI stateSave(const clap_plugin_t* plugin, const clap_ostream_t* stream)
{
    auto& t = self(plugin);
    expectMain(t);
    uint8_t buffer[sizeof(kStateMagic) + 2 * sizeof(uint32_t) + kParamCount * sizeof(double)] = {};
    std::memcpy(buffer, kStateMagic, sizeof(kStateMagic));
    const uint32_t header[2] = {kStateVersion, static_cast<uint32_t>(kParamCount)};
    std::memcpy(buffer + sizeof(kStateMagic), header, sizeof(header));
    for (int i = 0; i < kParamCount; ++i)
    {
        const double value = t.values[i].load();
        std::memcpy(buffer + sizeof(kStateMagic) + sizeof(header) + i * sizeof(double), &value, sizeof(double));
    }
    return writeAll(stream, buffer, sizeof(buffer));
}

bool CLAP_ABI stateLoad(const clap_plugin_t* plugin, const clap_istream_t* stream)
{
    auto& t = self(plugin);
    expectMain(t);
    std::vector<uint8_t> data;
    uint8_t chunk[64];
    for (;;)
    {
        const auto read = stream->read(stream, chunk, sizeof(chunk));
        if (read < 0)
            return false;
        if (read == 0)
            break;
        data.insert(data.end(), chunk, chunk + read);
    }
    constexpr std::size_t kExpected = sizeof(kStateMagic) + 2 * sizeof(uint32_t) + kParamCount * sizeof(double);
    uint32_t header[2] = {};
    if (data.size() == kExpected)
        std::memcpy(header, data.data() + sizeof(kStateMagic), sizeof(header));
    if (data.size() != kExpected || std::memcmp(data.data(), kStateMagic, sizeof(kStateMagic)) != 0 ||
        header[0] != kStateVersion || header[1] != static_cast<uint32_t>(kParamCount))
    {
        t.rejectedStates.fetch_add(1);
        return false;
    }
    for (int i = 0; i < kParamCount; ++i)
    {
        double value = 0.0;
        std::memcpy(&value, data.data() + sizeof(kStateMagic) + sizeof(header) + i * sizeof(double), sizeof(double));
        t.values[i].store(clampTo(i, value));
    }
    if (t.active && requestedLatency(t) != t.activeLatency)
        t.host->request_restart(t.host);
    return true;
}

const clap_plugin_state_t kStateExt{stateSave, stateLoad};

//======================================================================================================================
// clap.latency, clap.tail
uint32_t CLAP_ABI latencyGet(const clap_plugin_t* plugin)
{
    auto& t = self(plugin);
    expectMain(t);
    return t.activeLatency;
}

const clap_plugin_latency_t kLatencyExt{latencyGet};

uint32_t CLAP_ABI tailGet(const clap_plugin_t* plugin)
{
    auto& t = self(plugin);
    return static_cast<uint32_t>(std::llround(t.values[kTailIndex].load() * t.sampleRate));
}

const clap_plugin_tail_t kTailExt{tailGet};

//======================================================================================================================
// clap.audio-ports y clap.configurable-audio-ports
uint32_t CLAP_ABI portsCount(const clap_plugin_t* plugin, bool isInput)
{
    auto& t = self(plugin);
    expectMain(t);
    return isInput && t.variant == kSidechain ? 2u : 1u;
}

bool CLAP_ABI portsGet(const clap_plugin_t* plugin, uint32_t index, bool isInput, clap_audio_port_info_t* info)
{
    auto& t = self(plugin);
    expectMain(t);
    if (info == nullptr || index >= portsCount(plugin, isInput))
        return false;
    *info = {};
    const bool inPlace = t.variant != kStereo;
    if (index == 0)
    {
        info->id = 0;
        std::snprintf(info->name, sizeof(info->name), "%s", isInput ? "Main In" : "Main Out");
        info->flags = CLAP_AUDIO_PORT_IS_MAIN;
        info->channel_count = t.mainChannels;
        info->port_type = t.mainChannels == 1 ? CLAP_PORT_MONO : CLAP_PORT_STEREO;
        info->in_place_pair = inPlace ? 0 : CLAP_INVALID_ID;
        return true;
    }
    info->id = 1;
    std::snprintf(info->name, sizeof(info->name), "%s", "Sidechain");
    info->flags = 0;
    info->channel_count = t.keyChannels;
    info->port_type = t.keyChannels == 1 ? CLAP_PORT_MONO : CLAP_PORT_STEREO;
    info->in_place_pair = CLAP_INVALID_ID;
    return true;
}

const clap_plugin_audio_ports_t kPortsExt{portsCount, portsGet};

bool validRequests(const TestClap& t, const clap_audio_port_configuration_request_t* requests, uint32_t count,
                   uint32_t& mainOut, uint32_t& key)
{
    if (t.active || requests == nullptr)
        return false;
    mainOut = t.mainChannels;
    key = t.keyChannels;
    uint32_t mainIn = 0;
    bool sawMainIn = false;
    bool sawMainOut = false;
    for (uint32_t i = 0; i < count; ++i)
    {
        const auto& request = requests[i];
        if (request.channel_count < 1 || request.channel_count > 2)
            return false;
        if (request.port_index == 0)
        {
            if (request.is_input)
            {
                mainIn = request.channel_count;
                sawMainIn = true;
            }
            else
            {
                mainOut = request.channel_count;
                sawMainOut = true;
            }
        }
        else if (request.is_input && request.port_index == 1 && t.variant == kSidechain)
            key = request.channel_count;
        else
            return false;
    }
    if (sawMainIn && !sawMainOut)
        mainOut = mainIn;
    return !(sawMainIn && sawMainOut && mainIn != mainOut);
}

bool CLAP_ABI configurableCanApply(const clap_plugin_t* plugin, const clap_audio_port_configuration_request_t* requests,
                                   uint32_t count)
{
    auto& t = self(plugin);
    expectMain(t);
    uint32_t mainOut = 0, key = 0;
    return validRequests(t, requests, count, mainOut, key);
}

bool CLAP_ABI configurableApply(const clap_plugin_t* plugin, const clap_audio_port_configuration_request_t* requests,
                                uint32_t count)
{
    auto& t = self(plugin);
    expectMain(t);
    uint32_t mainOut = 0, key = 0;
    if (!validRequests(t, requests, count, mainOut, key))
        return false;
    t.mainChannels = mainOut;
    t.keyChannels = key;
    return true;
}

const clap_plugin_configurable_audio_ports_t kConfigurableExt{configurableCanApply, configurableApply};

//======================================================================================================================
// clap.gui (WS-014 b; sólo el descriptor con sidechain y sólo en Win32): ventana hija que pinta un color y su tamaño, o
// ventana flotante sin activarse que pertenece a la del host. Todas las funciones son [main-thread].
#if defined(_WIN32)
constexpr wchar_t kGuiWindowClass[] = L"WsTestClapGui";
std::atomic<bool> g_guiClassRegistered{false};

HINSTANCE moduleInstance()
{
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&moduleInstance), &module);
    return module;
}

LRESULT CALLBACK guiWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_PAINT:
    {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(window, &paint);
        RECT client{};
        GetClientRect(window, &client);
        HBRUSH brush = CreateSolidBrush(RGB(0, 128, 128));
        FillRect(dc, &client, brush);
        DeleteObject(brush);
        wchar_t text[64] = {};
        swprintf(text, 64, L"ws-test.clap %ldx%ld", static_cast<long>(client.right - client.left),
                 static_cast<long>(client.bottom - client.top));
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        DrawTextW(dc, text, -1, &client, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        EndPaint(window, &paint);
        if (auto* t = reinterpret_cast<TestClap*>(GetWindowLongPtrW(window, GWLP_USERDATA)))
            t->guiPaints.fetch_add(1);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE; // la ventana de prueba nunca se activa
    default:
        return DefWindowProcW(window, message, wParam, lParam);
    }
}

bool ensureGuiClass()
{
    if (g_guiClassRegistered.load())
        return true;
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = guiWindowProc;
    windowClass.hInstance = moduleInstance();
    windowClass.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); // IDC_ARROW (el target no define UNICODE)
    windowClass.lpszClassName = kGuiWindowClass;
    if (RegisterClassExW(&windowClass) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return false;
    g_guiClassRegistered.store(true);
    return true;
}

void unregisterGuiClass()
{
    if (g_guiClassRegistered.exchange(false))
        UnregisterClassW(kGuiWindowClass, moduleInstance()); // antes de descargar el binario: el WndProc vive aquí
}

HWND createGuiWindow(TestClap& t, HWND parent, bool floating)
{
    if (!ensureGuiClass())
        return nullptr;
    const DWORD style = floating ? (WS_POPUP | WS_CAPTION) : (WS_CHILD | WS_CLIPSIBLINGS);
    const DWORD exStyle = floating ? (WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW) : 0;
    int x = 0;
    int y = 0;
    if (floating && parent != nullptr)
    {
        RECT owner{};
        GetWindowRect(parent, &owner); // junto a la ventana del host (fuera de pantalla en los tests)
        x = owner.left;
        y = owner.bottom + 8;
    }
    HWND window = CreateWindowExW(exStyle, kGuiWindowClass, floating ? L"ws-test.clap (flotante)" : L"ws-test.clap",
                                  style, x, y, static_cast<int>(t.guiWidth.load()),
                                  static_cast<int>(t.guiHeight.load()), parent, nullptr, moduleInstance(), nullptr);
    if (window != nullptr)
    {
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&t));
        g_liveGuiWindows.fetch_add(1);
    }
    return window;
}

void resizeGuiWindow(TestClap& t, uint32_t width, uint32_t height, bool async)
{
    if (auto* window = static_cast<HWND>(t.guiWindow.load()))
        SetWindowPos(window, nullptr, 0, 0, static_cast<int>(width), static_cast<int>(height),
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | (async ? SWP_ASYNCWINDOWPOS : 0));
}
#endif

void destroyGuiWindow(TestClap& t)
{
#if defined(_WIN32)
    if (auto* window = static_cast<HWND>(t.guiWindow.exchange(nullptr)))
    {
        DestroyWindow(window);
        g_liveGuiWindows.fetch_sub(1);
    }
#else
    (void)t;
#endif
}

const char* nativeGuiApi()
{
#if defined(_WIN32)
    return CLAP_WINDOW_API_WIN32;
#else
    return nullptr; // sin GUI de prueba fuera de Windows
#endif
}

void guiRecord(TestClap& t, int call)
{
    if (t.guiLogCount < kGuiLogCapacity)
        t.guiLog[t.guiLogCount++] = call;
}

bool guiModeAllows(const TestClap& t, const char* api, bool isFloating)
{
    const char* native = nativeGuiApi();
    if (native == nullptr || api == nullptr || std::strcmp(api, native) != 0)
        return false;
    switch (t.guiMode)
    {
    case kGuiModeEmbedded:
        return !isFloating;
    case kGuiModeFloatingOnly:
        return isFloating;
    case kGuiModeBoth:
        return true;
    default:
        return false;
    }
}

bool CLAP_ABI guiIsApiSupported(const clap_plugin_t* plugin, const char* api, bool isFloating)
{
    auto& t = self(plugin);
    expectMain(t);
    return guiModeAllows(t, api, isFloating);
}

bool CLAP_ABI guiGetPreferredApi(const clap_plugin_t* plugin, const char** api, bool* isFloating)
{
    auto& t = self(plugin);
    expectMain(t);
    guiRecord(t, kGuiCallGetPreferredApi);
    const char* native = nativeGuiApi();
    if (native == nullptr || t.guiMode == kGuiModeNone || api == nullptr || isFloating == nullptr)
        return false;
    *api = native;
    *isFloating = t.guiMode != kGuiModeEmbedded;
    return true;
}

bool CLAP_ABI guiCreate(const clap_plugin_t* plugin, const char* api, bool isFloating)
{
    auto& t = self(plugin);
    expectMain(t);
    guiRecord(t, kGuiCallCreate);
    if (t.guiCreated || !guiModeAllows(t, api, isFloating))
        return false;
    t.guiCreated = true;
    t.guiFloating = isFloating;
    t.guiParent = nullptr;
    t.guiWidth.store(kWsGuiDefaultWidth);
    t.guiHeight.store(kWsGuiDefaultHeight);
    t.guiScale = 1.0;
    t.guiCreateCalls.fetch_add(1);
    return true;
}

void CLAP_ABI guiDestroy(const clap_plugin_t* plugin)
{
    auto& t = self(plugin);
    expectMain(t);
    guiRecord(t, kGuiCallDestroy);
    destroyGuiWindow(t);
    t.guiCreated = false;
    t.guiParent = nullptr;
    t.guiDestroyCalls.fetch_add(1);
}

bool CLAP_ABI guiSetScale(const clap_plugin_t* plugin, double scale)
{
    auto& t = self(plugin);
    expectMain(t);
    guiRecord(t, kGuiCallSetScale);
    if (!t.guiCreated || t.guiFloating || !(scale > 0.0))
        return false;
    t.guiScale = scale;
    return true;
}

bool CLAP_ABI guiGetSize(const clap_plugin_t* plugin, uint32_t* width, uint32_t* height)
{
    auto& t = self(plugin);
    expectMain(t);
    guiRecord(t, kGuiCallGetSize);
    if (!t.guiCreated || width == nullptr || height == nullptr)
        return false;
    *width = t.guiWidth.load();
    *height = t.guiHeight.load();
    return true;
}

bool CLAP_ABI guiCanResize(const clap_plugin_t* plugin)
{
    auto& t = self(plugin);
    expectMain(t);
    guiRecord(t, kGuiCallCanResize);
    return t.guiCreated && !t.guiFloating && t.guiResizable;
}

bool CLAP_ABI guiGetResizeHints(const clap_plugin_t* plugin, clap_gui_resize_hints_t* hints)
{
    auto& t = self(plugin);
    expectMain(t);
    guiRecord(t, kGuiCallGetResizeHints);
    if (!t.guiCreated || t.guiFloating || hints == nullptr)
        return false;
    *hints = {t.guiResizable, t.guiResizable, false, 1, 1};
    return true;
}

bool CLAP_ABI guiAdjustSize(const clap_plugin_t* plugin, uint32_t* width, uint32_t* height)
{
    auto& t = self(plugin);
    expectMain(t);
    guiRecord(t, kGuiCallAdjustSize);
    if (!t.guiCreated || t.guiFloating || !t.guiResizable || width == nullptr || height == nullptr)
        return false;
    *width = std::clamp(*width, kWsGuiMinWidth, kWsGuiMaxWidth) / 10 * 10;
    *height = std::clamp(*height, kWsGuiMinHeight, kWsGuiMaxHeight) / 10 * 10;
    return true;
}

bool CLAP_ABI guiSetSize(const clap_plugin_t* plugin, uint32_t width, uint32_t height)
{
    auto& t = self(plugin);
    expectMain(t);
    guiRecord(t, kGuiCallSetSize);
    t.guiSetSizeCalls.fetch_add(1);
    // También sin can_resize: es lo que usa el host para deshacer un request_resize que no pudo atender.
    if (!t.guiCreated || t.guiFloating || width < kWsGuiMinWidth || width > kWsGuiMaxWidth ||
        height < kWsGuiMinHeight || height > kWsGuiMaxHeight)
        return false;
    t.guiWidth.store(width);
    t.guiHeight.store(height);
#if defined(_WIN32)
    resizeGuiWindow(t, width, height, false);
#endif
    return true;
}

bool CLAP_ABI guiSetParent(const clap_plugin_t* plugin, const clap_window_t* window)
{
    auto& t = self(plugin);
    expectMain(t);
    guiRecord(t, kGuiCallSetParent);
    const char* native = nativeGuiApi();
    if (!t.guiCreated || t.guiFloating || window == nullptr || window->api == nullptr || native == nullptr ||
        std::strcmp(window->api, native) != 0 || window->ptr == nullptr || t.guiWindow.load() != nullptr)
        return false;
#if defined(_WIN32)
    HWND created = createGuiWindow(t, static_cast<HWND>(window->win32), false);
    if (created == nullptr)
        return false;
    t.guiParent = window->win32;
    t.guiWindow.store(created);
    return true;
#else
    return false;
#endif
}

bool CLAP_ABI guiSetTransient(const clap_plugin_t* plugin, const clap_window_t* window)
{
    auto& t = self(plugin);
    expectMain(t);
    guiRecord(t, kGuiCallSetTransient);
    if (!t.guiCreated || !t.guiFloating || window == nullptr || window->ptr == nullptr)
        return false;
    t.guiParent = window->ptr;
    return true;
}

void CLAP_ABI guiSuggestTitle(const clap_plugin_t* plugin, const char* title)
{
    auto& t = self(plugin);
    expectMain(t);
    guiRecord(t, kGuiCallSuggestTitle);
    std::snprintf(t.guiTitle, sizeof(t.guiTitle), "%s", title != nullptr ? title : "");
}

bool CLAP_ABI guiShow(const clap_plugin_t* plugin)
{
    auto& t = self(plugin);
    expectMain(t);
    guiRecord(t, kGuiCallShow);
    if (!t.guiCreated)
        return false;
    t.guiShowCalls.fetch_add(1);
#if defined(_WIN32)
    if (t.guiFloating && t.guiWindow.load() == nullptr)
        t.guiWindow.store(createGuiWindow(t, static_cast<HWND>(t.guiParent), true));
    auto* window = static_cast<HWND>(t.guiWindow.load());
    if (window == nullptr)
        return false;
    ShowWindow(window, SW_SHOWNA); // sin activarse
    return true;
#else
    return false;
#endif
}

bool CLAP_ABI guiHide(const clap_plugin_t* plugin)
{
    auto& t = self(plugin);
    expectMain(t);
    guiRecord(t, kGuiCallHide);
    if (!t.guiCreated)
        return false;
    t.guiHideCalls.fetch_add(1);
#if defined(_WIN32)
    if (auto* window = static_cast<HWND>(t.guiWindow.load()))
        ShowWindow(window, SW_HIDE);
#endif
    return true;
}

const clap_plugin_gui_t kGuiExt{guiIsApiSupported, guiGetPreferredApi, guiCreate,         guiDestroy,    guiSetScale,
                                guiGetSize,        guiCanResize,       guiGetResizeHints, guiAdjustSize, guiSetSize,
                                guiSetParent,      guiSetTransient,    guiSuggestTitle,   guiShow,       guiHide};

//======================================================================================================================
// ws.test-clap.control
void CLAP_ABI controlEdit(const clap_plugin_t* plugin, clap_id param, double plain)
{
    auto& t = self(plugin);
    const int index = indexOf(param);
    if (index < 0)
        return;
    t.values[index].store(clampTo(index, plain));
    t.outgoing[index].fetch_or(1u | 2u | 4u);
    if (t.hostParams != nullptr)
        t.hostParams->request_flush(t.host);
}

void CLAP_ABI controlBeginGesture(const clap_plugin_t* plugin, clap_id param)
{
    auto& t = self(plugin);
    if (const int index = indexOf(param); index >= 0)
        t.outgoing[index].fetch_or(1u);
    if (t.hostParams != nullptr)
        t.hostParams->request_flush(t.host);
}

void CLAP_ABI controlEndGesture(const clap_plugin_t* plugin, clap_id param)
{
    auto& t = self(plugin);
    if (const int index = indexOf(param); index >= 0)
        t.outgoing[index].fetch_or(4u);
    if (t.hostParams != nullptr)
        t.hostParams->request_flush(t.host);
}

void CLAP_ABI controlRequestLatency(const clap_plugin_t* plugin, uint32_t samples)
{
    auto& t = self(plugin);
    t.values[kLatencyIndex].store(clampTo(kLatencyIndex, samples));
    t.outgoing[kLatencyIndex].fetch_or(2u);
    if (t.active)
        t.host->request_restart(t.host);
}

void CLAP_ABI controlLog(const clap_plugin_t* plugin, int32_t severity, const char* text)
{
    auto& t = self(plugin);
    if (t.hostLog != nullptr)
        t.hostLog->log(t.host, severity, text);
}

void CLAP_ABI controlLogOnNextProcess(const clap_plugin_t* plugin, int32_t severity)
{
    self(plugin).pendingLogSeverity.store(severity);
}

void CLAP_ABI controlRename(const clap_plugin_t* plugin, clap_id param, const char* name)
{
    auto& t = self(plugin);
    if (const int index = indexOf(param); index >= 0 && name != nullptr)
        std::snprintf(t.names[index], sizeof(t.names[index]), "%s", name);
    if (t.hostParams != nullptr)
        t.hostParams->rescan(t.host, CLAP_PARAM_RESCAN_INFO);
}

void CLAP_ABI controlSetSilently(const clap_plugin_t* plugin, clap_id param, double plain)
{
    auto& t = self(plugin);
    if (const int index = indexOf(param); index >= 0)
        t.values[index].store(clampTo(index, plain));
    if (t.hostParams != nullptr)
        t.hostParams->rescan(t.host, CLAP_PARAM_RESCAN_VALUES);
}

void CLAP_ABI controlRequestCallback(const clap_plugin_t* plugin)
{
    auto& t = self(plugin);
    t.host->request_callback(t.host);
}

void CLAP_ABI controlMarkDirty(const clap_plugin_t* plugin)
{
    auto& t = self(plugin);
    if (t.hostState != nullptr)
        t.hostState->mark_dirty(t.host);
}

int CLAP_ABI controlThreadCheck(const clap_plugin_t* plugin)
{
    const auto& t = self(plugin);
    return (onMain(t) ? 1 : 0) | (onAudio(t) ? 2 : 0);
}

double CLAP_ABI controlPlain(const clap_plugin_t* plugin, clap_id param)
{
    const int index = indexOf(param);
    return index >= 0 ? self(plugin).values[index].load() : 0.0;
}

double CLAP_ABI controlQuery(const clap_plugin_t* plugin, int what)
{
    const auto& t = self(plugin);
    switch (what)
    {
    case kQueryActivateCalls:
        return t.activateCalls.load();
    case kQueryDeactivateCalls:
        return t.deactivateCalls.load();
    case kQueryStartCalls:
        return t.startCalls.load();
    case kQueryStopCalls:
        return t.stopCalls.load();
    case kQueryProcessCalls:
        return t.processCalls.load();
    case kQueryFlushCalls:
        return t.flushCalls.load();
    case kQueryOnMainThreadCalls:
        return t.onMainCalls.load();
    case kQueryMaxFrames:
        return t.maxFrames.load();
    case kQueryKeyPeak:
        return t.keyPeak.load();
    case kQueryKeyChannels:
        return t.keyChannelsSeen.load();
    case kQueryMainChannels:
        return t.mainChannels;
    case kQueryRejectedStates:
        return t.rejectedStates.load();
    case kQueryLiveInstances:
        return g_liveInstances.load();
    case kQueryEntryInits:
        return g_entryInits.load();
    case kQueryWrongThreadCalls:
        return t.wrongThread.load();
    case kQueryActiveLatency:
        return t.activeLatency;
    case kQueryLastMinFrames:
        return t.lastMinFrames.load();
    case kQueryLastMaxFrames:
        return t.lastMaxFrames.load();
    case kQueryHostGestureEvents:
        return t.hostGestureEvents.load();
    case kQueryGuiCreated:
        return t.guiCreated ? 1.0 : 0.0;
    case kQueryGuiFloating:
        return t.guiFloating ? 1.0 : 0.0;
    case kQueryGuiWidth:
        return t.guiWidth.load();
    case kQueryGuiHeight:
        return t.guiHeight.load();
    case kQueryGuiScale:
        return t.guiScale;
    case kQueryGuiCreateCalls:
        return t.guiCreateCalls.load();
    case kQueryGuiDestroyCalls:
        return t.guiDestroyCalls.load();
    case kQueryGuiShowCalls:
        return t.guiShowCalls.load();
    case kQueryGuiHideCalls:
        return t.guiHideCalls.load();
    case kQueryGuiSetSizeCalls:
        return t.guiSetSizeCalls.load();
    case kQueryGuiWindowVisible:
#if defined(_WIN32)
        return t.guiWindow.load() != nullptr && IsWindowVisible(static_cast<HWND>(t.guiWindow.load())) != 0 ? 1.0 : 0.0;
#else
        return 0.0;
#endif
    case kQueryGuiPaints:
        return t.guiPaints.load();
    case kQueryGuiLogCount:
        return t.guiLogCount;
    case kQueryGuiLiveWindows:
        return g_liveGuiWindows.load();
    case kQueryGuiLeakedAtDestroy:
        return g_guiLeakedAtDestroy.load();
    default:
        return -1.0;
    }
}

void CLAP_ABI controlRestartOnActivate(const clap_plugin_t* plugin, bool enabled)
{
    self(plugin).restartOnActivate.store(enabled);
}

void CLAP_ABI controlGuiConfigure(const clap_plugin_t* plugin, int mode, bool resizable)
{
    auto& t = self(plugin);
    t.guiMode = mode;
    t.guiResizable = resizable;
}

bool CLAP_ABI controlGuiRequestResize(const clap_plugin_t* plugin, uint32_t width, uint32_t height)
{
    auto& t = self(plugin);
    if (t.hostGui == nullptr || !t.hostGui->request_resize(t.host, width, height))
        return false;
    // Aceptado (o reconocido desde otro hilo): el plugin redimensiona su vista; si el host no puede, la deshará con
    // set_size.
    t.guiWidth.store(width);
    t.guiHeight.store(height);
#if defined(_WIN32)
    resizeGuiWindow(t, width, height, !onMain(t));
#endif
    return true;
}

bool CLAP_ABI controlGuiRequestShow(const clap_plugin_t* plugin)
{
    auto& t = self(plugin);
    return t.hostGui != nullptr && t.hostGui->request_show(t.host);
}

bool CLAP_ABI controlGuiRequestHide(const clap_plugin_t* plugin)
{
    auto& t = self(plugin);
    return t.hostGui != nullptr && t.hostGui->request_hide(t.host);
}

void CLAP_ABI controlGuiClosed(const clap_plugin_t* plugin, bool destroyed)
{
    auto& t = self(plugin);
    if (destroyed)
        destroyGuiWindow(t);
#if defined(_WIN32)
    else if (auto* window = static_cast<HWND>(t.guiWindow.load()))
        ShowWindow(window, SW_HIDE);
#endif
    if (t.hostGui != nullptr)
        t.hostGui->closed(t.host, destroyed);
}

void* CLAP_ABI controlGuiWindow(const clap_plugin_t* plugin)
{
    return self(plugin).guiWindow.load();
}

void* CLAP_ABI controlGuiParent(const clap_plugin_t* plugin)
{
    return self(plugin).guiParent;
}

int CLAP_ABI controlGuiLog(const clap_plugin_t* plugin, int index)
{
    const auto& t = self(plugin);
    return index >= 0 && index < t.guiLogCount ? t.guiLog[index] : -1;
}

void CLAP_ABI controlGuiClearLog(const clap_plugin_t* plugin)
{
    self(plugin).guiLogCount = 0;
}

const ws_test_clap_control kControlExt{controlEdit,
                                       controlBeginGesture,
                                       controlEndGesture,
                                       controlRequestLatency,
                                       controlLog,
                                       controlLogOnNextProcess,
                                       controlRename,
                                       controlSetSilently,
                                       controlRequestCallback,
                                       controlMarkDirty,
                                       controlThreadCheck,
                                       controlPlain,
                                       controlQuery,
                                       controlRestartOnActivate,
                                       controlGuiConfigure,
                                       controlGuiRequestResize,
                                       controlGuiRequestShow,
                                       controlGuiRequestHide,
                                       controlGuiClosed,
                                       controlGuiWindow,
                                       controlGuiParent,
                                       controlGuiLog,
                                       controlGuiClearLog};

//======================================================================================================================
const void* CLAP_ABI pluginGetExtension(const clap_plugin_t* plugin, const char* id)
{
    if (id == nullptr)
        return nullptr;
    const auto& t = self(plugin);
    if (std::strcmp(id, CLAP_EXT_PARAMS) == 0)
        return &kParamsExt;
    if (std::strcmp(id, CLAP_EXT_STATE) == 0)
        return &kStateExt;
    if (std::strcmp(id, CLAP_EXT_LATENCY) == 0)
        return &kLatencyExt;
    if (std::strcmp(id, CLAP_EXT_TAIL) == 0)
        return &kTailExt;
    if (std::strcmp(id, CLAP_EXT_AUDIO_PORTS) == 0)
        return &kPortsExt;
    if (t.variant != kStereo && (std::strcmp(id, CLAP_EXT_CONFIGURABLE_AUDIO_PORTS) == 0 ||
                                 std::strcmp(id, CLAP_EXT_CONFIGURABLE_AUDIO_PORTS_COMPAT) == 0))
        return &kConfigurableExt;
    if (t.variant == kSidechain && std::strcmp(id, CLAP_EXT_GUI) == 0)
        return &kGuiExt;
    if (std::strcmp(id, kWsTestClapControlId) == 0)
        return &kControlExt;
    return nullptr;
}

const char* const kFeatures[] = {CLAP_PLUGIN_FEATURE_AUDIO_EFFECT, CLAP_PLUGIN_FEATURE_UTILITY, nullptr};

const clap_plugin_descriptor_t kDescriptors[] = {
    {CLAP_VERSION_INIT, kWsTestClapId, "WS TestClap", "BacklineDSP", "", "", "", "1.2.3", "plugin CLAP de prueba",
     kFeatures},
    {CLAP_VERSION_INIT, kWsTestClapSidechainId, "WS TestClap Sidechain", "BacklineDSP", "", "", "", "1.2.3",
     "plugin CLAP de prueba con sidechain", kFeatures},
    {CLAP_VERSION_INIT, kWsTestClapStereoId, "WS TestClap Stereo", "BacklineDSP", "", "", "", "1.2.3",
     "plugin CLAP de prueba solo estereo", kFeatures},
};
constexpr uint32_t kDescriptorCount = 3;

TestClap* createTestClap(const clap_host_t* host, Variant variant, const clap_plugin_descriptor_t* descriptor)
{
    auto* t = new (std::nothrow) TestClap();
    if (t == nullptr)
        return nullptr;
    t->host = host;
    t->variant = variant;
    for (int i = 0; i < kParamCount; ++i)
    {
        t->values[i].store(kParams[i].defaultValue);
        t->outgoing[i].store(0);
        std::snprintf(t->names[i], sizeof(t->names[i]), "%s", kParams[i].name);
    }
    if (variant == kStereo)
        t->values[kLatencyIndex].store(kStereoInitialLatency);
    t->keyChannels = variant == kSidechain ? 2u : 0u;
    t->plugin.desc = descriptor;
    t->plugin.plugin_data = t;
    t->plugin.init = pluginInit;
    t->plugin.destroy = pluginDestroy;
    t->plugin.activate = pluginActivate;
    t->plugin.deactivate = pluginDeactivate;
    t->plugin.start_processing = pluginStartProcessing;
    t->plugin.stop_processing = pluginStopProcessing;
    t->plugin.reset = pluginReset;
    t->plugin.process = pluginProcess;
    t->plugin.get_extension = pluginGetExtension;
    t->plugin.on_main_thread = pluginOnMainThread;
    g_liveInstances.fetch_add(1);
    return t;
}

uint32_t CLAP_ABI factoryCount(const clap_plugin_factory_t*)
{
    return kDescriptorCount;
}

const clap_plugin_descriptor_t* CLAP_ABI factoryDescriptor(const clap_plugin_factory_t*, uint32_t index)
{
    return index < kDescriptorCount ? &kDescriptors[index] : nullptr;
}

const clap_plugin_t* CLAP_ABI factoryCreate(const clap_plugin_factory_t*, const clap_host_t* host, const char* id)
{
    if (host == nullptr || id == nullptr || !clap_version_is_compatible(host->clap_version))
        return nullptr;
    for (uint32_t i = 0; i < kDescriptorCount; ++i)
        if (std::strcmp(id, kDescriptors[i].id) == 0)
            if (auto* t = createTestClap(host, static_cast<Variant>(i), &kDescriptors[i]))
                return &t->plugin;
    return nullptr;
}

const clap_plugin_factory_t kFactory{factoryCount, factoryDescriptor, factoryCreate};

bool CLAP_ABI entryInit(const char*)
{
    g_entryInits.fetch_add(1);
    return true;
}

void CLAP_ABI entryDeinit()
{
#if defined(_WIN32)
    unregisterGuiClass();
#endif
}

const void* CLAP_ABI entryGetFactory(const char* id)
{
    return id != nullptr && std::strcmp(id, CLAP_PLUGIN_FACTORY_ID) == 0 ? &kFactory : nullptr;
}
} // namespace

extern "C" CLAP_EXPORT const clap_plugin_entry_t clap_entry{CLAP_VERSION_INIT, entryInit, entryDeinit, entryGetFactory};
