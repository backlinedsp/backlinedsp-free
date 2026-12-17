// Instancia CLAP (WS-014 a): ver ClapPluginInstance.h.

#include "plugins/clap/ClapPluginInstance.h"

#include "audio/SpscQueue.h"
#include "plugins/JucePluginInstance.h"
#include "plugins/ParamStateTable.h"
#include "plugins/clap/ClapEditorSurface.h"
#include "plugins/clap/ClapLibrary.h"
#include "protocol/EngineTexts.h"

#include <clap/clap.h>

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_events/juce_events.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <exception> // WS-264 (b)
#include <limits>
#include <mutex>
#include <thread>
#include <utility>

namespace backlinedsp::plugins_detail
{
namespace
{
/// Papel de audio del hilo actual: > 0 dentro de process() y de las llamadas que el host hace en papel de audio.
/// thread_local trivial (TLS estática): leerlo o escribirlo no asigna.
thread_local int t_audioRole = 0;

struct AudioRoleScope
{
    AudioRoleScope() noexcept
    {
        ++t_audioRole;
    }
    ~AudioRoleScope()
    {
        --t_audioRole;
    }
    AudioRoleScope(const AudioRoleScope&) = delete;
    AudioRoleScope& operator=(const AudioRoleScope&) = delete;
};

/// Quién puede tocar el plugin y las estructuras que lee el audio: libre, el audio dentro de process() o main.
enum Gate : int
{
    kGateIdle = 0,
    kGateAudio = 1,
    kGateMain = 2
};

constexpr std::size_t kKeptLogMessages = 256;
constexpr std::size_t kMaxOtherThreadLogs = 1024;
constexpr int kMaxSteppedRange = 1 << 24;

float clampUnit(float value) noexcept
{
    if (!(value >= 0.0f)) // también NaN
        return 0.0f;
    return value > 1.0f ? 1.0f : value;
}

float quantize(int numSteps, float value) noexcept
{
    value = clampUnit(value);
    if (numSteps >= 2)
    {
        const auto intervals = static_cast<float>(numSteps - 1);
        value = std::round(value * intervals) / intervals;
    }
    return value;
}

/// Rango de un parámetro tal como lo usa el audio (inmutable mientras el audio puede procesar).
struct ParamSlot
{
    clap_id id = CLAP_INVALID_ID;
    double minValue = 0.0;
    double maxValue = 1.0;
    bool stepped = false;
    void* cookie = nullptr;
};

double toPlain(const ParamSlot& slot, float normalized) noexcept
{
    double plain = slot.minValue + static_cast<double>(clampUnit(normalized)) * (slot.maxValue - slot.minValue);
    if (slot.stepped)
        plain = std::round(plain);
    return std::clamp(plain, slot.minValue, slot.maxValue);
}

float toNormalized(const ParamSlot& slot, double plain) noexcept
{
    const double range = slot.maxValue - slot.minValue;
    if (!(range > 0.0) || !std::isfinite(plain))
        return 0.0f;
    return clampUnit(static_cast<float>((plain - slot.minValue) / range));
}

std::string bounded(const char* text, std::size_t capacity)
{
    if (text == nullptr)
        return {};
    std::size_t length = 0;
    while (length < capacity && text[length] != '\0')
        ++length;
    return {text, length};
}

std::int64_t microsSince(std::chrono::steady_clock::time_point start) noexcept
{
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
}

/// Mensaje de log encolado desde el audio: tamaño fijo, trivialmente copiable.
struct AudioLogEntry
{
    std::int32_t severity = 0;
    char text[kClapLogMessageBytes] = {};
};

struct StateReader
{
    const std::vector<std::byte>* data = nullptr;
    std::size_t position = 0;
};
} // namespace

//======================================================================================================================
struct ClapPluginInstance::Impl final : private juce::Timer
{
    //------------------------------------------------------------------------------------------------------------------
    /// Modelo de parámetros. Los rangos e ids (`slots`, `idIndex`) y la tabla de estado sólo cambian con el plugin
    /// desactivado o con la puerta en manos de main; los metadatos (`infos`) son sólo de main.
    class Model final : public ParameterModel
    {
    public:
        explicit Model(Impl& owner) : d(owner)
        {
        }

        std::size_t size() const override
        {
            return d.infos.size();
        }

        const ParamInfo& info(ParamIndex index) const override
        {
            static const ParamInfo kNone{};
            return index.value < d.infos.size() ? d.infos[index.value] : kNone;
        }

        std::optional<ParamIndex> find(ParamId id) const override
        {
            const auto index = d.indexOf(id.value);
            if (index == kNoIndex)
                return std::nullopt;
            return ParamIndex{index};
        }

        float value(ParamIndex index) const noexcept override
        {
            return d.state->value(index.value);
        }

        void setValue(ParamIndex index, float normalized, ChangeSource source) override
        {
            if (index.value >= d.infos.size() || hasFlag(d.infos[index.value].flags, ParamFlags::ReadOnly))
                return;
            const float value = quantize(d.infos[index.value].numSteps, normalized);
            d.state->publish(index.value, value, source);
            // Cola SPSC main -> audio (ADR-0005 §4); llena: el valor queda en la caché y se reenvía en el siguiente
            // tick.
            if (!d.paramQueue.tryPush(ParamEvent{index, value, 0}))
                d.markResend(index.value);
        }

        void gesture(ParamIndex index, GesturePhase phase, ChangeSource source) override
        {
            d.state->setClientGesture(index.value, phase == GesturePhase::Begin, source);
        }

        std::string valueToText(ParamIndex index, float normalized) const override
        {
            if (index.value >= d.slots.size())
                return {};
            const auto& slot = d.slots[index.value];
            const double plain = toPlain(slot, normalized);
            if (d.paramsExt != nullptr && d.paramsExt->value_to_text != nullptr)
            {
                char text[256] = {};
                if (d.paramsExt->value_to_text(d.plugin, slot.id, plain, text, sizeof(text)))
                    return bounded(text, sizeof(text));
            }
            char fallback[64] = {};
            std::snprintf(fallback, sizeof(fallback), "%.3f", plain);
            return fallback;
        }

        std::optional<float> textToValue(ParamIndex index, std::string_view text) const override
        {
            if (index.value >= d.slots.size() || text.empty() || d.paramsExt == nullptr ||
                d.paramsExt->text_to_value == nullptr)
                return std::nullopt;
            const auto& slot = d.slots[index.value];
            const std::string zeroTerminated(text);
            double plain = 0.0;
            if (!d.paramsExt->text_to_value(d.plugin, slot.id, zeroTerminated.c_str(), &plain) || !std::isfinite(plain))
                return std::nullopt;
            return toNormalized(slot, plain);
        }

        std::size_t takeUpdates(std::span<ParamUpdate> out) override
        {
            return d.state->take(out);
        }

        std::uint32_t layoutRevision() const noexcept override
        {
            return d.layoutRevision.load(std::memory_order_acquire);
        }

    private:
        Impl& d;
    };

    static constexpr std::uint32_t kNoIndex = 0xFFFF'FFFFu;

    //------------------------------------------------------------------------------------------------------------------
    explicit Impl(ClapPluginInstance& ownerIn)
        : owner(ownerIn), mainThread(std::this_thread::get_id()), state(std::make_unique<ParamStateTable>(0)),
          model(*this), paramQueue(kParamQueueCapacity), audioLog(kClapLogQueueCapacity),
          idleSince(std::chrono::steady_clock::now())
    {
        host.clap_version = CLAP_VERSION;
        host.host_data = this;
        host.name = "BacklineDSP";
        host.vendor = "BacklineDSP";
        host.url = "";
        host.version = BACKLINEDSP_VERSION_STRING;
        host.get_extension = &Impl::hostGetExtension;
        host.request_restart = &Impl::hostRequestRestart;
        host.request_process = &Impl::hostRequestProcess;
        host.request_callback = &Impl::hostRequestCallback;

        inList.ctx = this;
        inList.size = &Impl::inputSize;
        inList.get = &Impl::inputGet;
        emptyList.ctx = this;
        emptyList.size = &Impl::emptySize;
        emptyList.get = &Impl::emptyGet;
        outList.ctx = this;
        outList.try_push = &Impl::outputTryPush;
    }

    ~Impl() override
    {
        shutdown();
    }

    /// Destruye el plugin (desactivándolo antes si hace falta). La biblioteca se suelta después, al destruir Impl.
    void shutdown()
    {
        stopTimer();
        if (plugin == nullptr)
            return;
        if (auto* client = guiClient)
        {
            // Editor aún abierto (el host debía cerrarlo antes): la GUI se destruye antes que el plugin.
            guiClient = nullptr;
            guiOpen.store(false, std::memory_order_release);
            client->onGuiInstanceDestroyed();
        }
        gate.store(kGateMain, std::memory_order_release);
        if (prepared.load(std::memory_order_acquire))
            deactivateNow();
        // CLAP: destroy también tras un init fallido.
        if (plugin->destroy != nullptr)
            plugin->destroy(plugin);
        plugin = nullptr;
    }

    //------------------------------------------------------------------------------------------------------------------
    // Host CLAP: cualquier hilo. Sólo atómicos y colas preasignadas, salvo el log de hilos que no son de audio.
    static Impl* from(const clap_host_t* h) noexcept
    {
        return h != nullptr ? static_cast<Impl*>(h->host_data) : nullptr;
    }

    static const void* CLAP_ABI hostGetExtension(const clap_host_t*, const char* id)
    {
        if (id == nullptr)
            return nullptr;
        if (std::strcmp(id, CLAP_EXT_THREAD_CHECK) == 0)
            return &kThreadCheck;
        if (std::strcmp(id, CLAP_EXT_LOG) == 0)
            return &kLog;
        if (std::strcmp(id, CLAP_EXT_PARAMS) == 0)
            return &kParams;
        if (std::strcmp(id, CLAP_EXT_LATENCY) == 0)
            return &kLatency;
        if (std::strcmp(id, CLAP_EXT_STATE) == 0)
            return &kState;
        if (std::strcmp(id, CLAP_EXT_AUDIO_PORTS) == 0)
            return &kAudioPorts;
        if (std::strcmp(id, CLAP_EXT_TAIL) == 0)
            return &kTail;
        if (std::strcmp(id, CLAP_EXT_GUI) == 0)
            return &kGui;
        return nullptr;
    }

    static void CLAP_ABI hostRequestRestart(const clap_host_t* h)
    {
        if (auto* d = from(h))
            d->restartRequested.store(true, std::memory_order_release);
    }

    static void CLAP_ABI hostRequestProcess(const clap_host_t*)
    {
        // El host procesa siempre la instancia preparada (sin modo de reposo en v1): nada que hacer.
    }

    static void CLAP_ABI hostRequestCallback(const clap_host_t* h)
    {
        if (auto* d = from(h))
            d->callbackRequested.store(true, std::memory_order_release);
    }

    static bool CLAP_ABI isMainThread(const clap_host_t* h)
    {
        const auto* d = from(h);
        return d != nullptr && t_audioRole == 0 && std::this_thread::get_id() == d->mainThread;
    }

    static bool CLAP_ABI isAudioThread(const clap_host_t*)
    {
        return t_audioRole > 0;
    }

    static void CLAP_ABI hostLog(const clap_host_t* h, clap_log_severity severity, const char* message)
    {
        if (auto* d = from(h))
            d->enqueueLog(severity, message);
    }

    static void CLAP_ABI paramsRescan(const clap_host_t* h, clap_param_rescan_flags flags)
    {
        if (auto* d = from(h))
            d->rescanFlags.fetch_or(flags, std::memory_order_acq_rel);
    }

    static void CLAP_ABI paramsClear(const clap_host_t*, clap_id, clap_param_clear_flags)
    {
        // v1 no guarda automatizaciones ni modulaciones por parámetro: no hay referencias que borrar.
    }

    static void CLAP_ABI paramsRequestFlush(const clap_host_t* h)
    {
        if (auto* d = from(h))
            d->flushRequested.store(true, std::memory_order_release);
    }

    static void CLAP_ABI latencyChanged(const clap_host_t* h)
    {
        auto* d = from(h);
        if (d == nullptr)
            return;
        // Dentro de activate() es lo correcto (se lee después); fuera, el plugin es laxo: main relee latency.get.
        if (!(d->activating.load(std::memory_order_acquire) && std::this_thread::get_id() == d->mainThread))
            d->latencyRecheck.store(true, std::memory_order_release);
    }

    static void CLAP_ABI stateMarkDirty(const clap_host_t* h)
    {
        if (auto* d = from(h))
            d->dirtyMarks.fetch_add(1, std::memory_order_relaxed);
    }

    static bool CLAP_ABI audioPortsIsRescanFlagSupported(const clap_host_t*, uint32_t)
    {
        return true; // todo se atiende: nombres en el acto, el resto con un reinicio
    }

    static void CLAP_ABI audioPortsRescan(const clap_host_t* h, uint32_t flags)
    {
        auto* d = from(h);
        if (d == nullptr)
            return;
        if ((flags & ~static_cast<uint32_t>(CLAP_AUDIO_PORTS_RESCAN_NAMES)) != 0)
            d->portsLayoutDirty.store(true, std::memory_order_release);
        else
            d->portsNamesDirty.store(true, std::memory_order_release);
    }

    static void CLAP_ABI tailChanged(const clap_host_t* h)
    {
        if (auto* d = from(h))
            d->tailDirty.store(true, std::memory_order_release);
    }

    //------------------------------------------------------------------------------------------------------------------
    // clap.gui del host (WS-014 b): [thread-safe]. request_resize en main se contesta en el acto con la superficie; el
    // resto (y request_resize desde otro hilo) se anota con atómicos y main lo atiende en dispatchGuiRequests().
    static constexpr std::uint32_t kGuiResize = 1u << 0;
    static constexpr std::uint32_t kGuiHints = 1u << 1;
    static constexpr std::uint32_t kGuiVisibility = 1u << 2;
    static constexpr std::uint32_t kGuiClosed = 1u << 3;
    static constexpr std::uint32_t kGuiClosedDestroyed = 1u << 4;

    static void CLAP_ABI guiResizeHintsChanged(const clap_host_t* h)
    {
        if (auto* d = from(h); d != nullptr && d->guiOpen.load(std::memory_order_acquire))
            d->guiRequests.fetch_or(kGuiHints, std::memory_order_acq_rel);
    }

    static bool CLAP_ABI guiRequestResize(const clap_host_t* h, uint32_t width, uint32_t height)
    {
        auto* d = from(h);
        if (d == nullptr || !d->guiOpen.load(std::memory_order_acquire) || width == 0 || height == 0)
            return false;
        if (isMainThread(h))
            return d->guiClient != nullptr && d->guiClient->onGuiRequestResize(width, height);
        // Otro hilo: true sólo reconoce la petición (gui.h); main la aplica o la deshace con set_size.
        d->guiPendingSize.store((static_cast<std::uint64_t>(width) << 32) | height, std::memory_order_release);
        d->guiRequests.fetch_or(kGuiResize, std::memory_order_acq_rel);
        return true;
    }

    static bool CLAP_ABI guiRequestShow(const clap_host_t* h)
    {
        return requestVisibility(h, 1);
    }

    static bool CLAP_ABI guiRequestHide(const clap_host_t* h)
    {
        return requestVisibility(h, 2);
    }

    static bool requestVisibility(const clap_host_t* h, int visibility)
    {
        auto* d = from(h);
        if (d == nullptr || !d->guiOpen.load(std::memory_order_acquire))
            return false;
        d->guiVisibility.store(visibility, std::memory_order_release); // gana la última petición
        d->guiRequests.fetch_or(kGuiVisibility, std::memory_order_acq_rel);
        return true;
    }

    static void CLAP_ABI guiClosed(const clap_host_t* h, bool wasDestroyed)
    {
        if (auto* d = from(h); d != nullptr && d->guiOpen.load(std::memory_order_acquire))
            d->guiRequests.fetch_or(wasDestroyed ? kGuiClosedDestroyed : kGuiClosed, std::memory_order_acq_rel);
    }

    /// Peticiones de la GUI anotadas desde la última vez, ya fuera de la llamada del plugin. El cliente puede
    /// desregistrarse (cerrar el editor) en cualquiera de ellas. @thread main
    void dispatchGuiRequests()
    {
        const auto bits = guiRequests.exchange(0, std::memory_order_acq_rel);
        if (bits == 0)
            return;
        if ((bits & kGuiResize) != 0 && guiClient != nullptr)
        {
            const auto size = guiPendingSize.load(std::memory_order_acquire);
            guiClient->onGuiDeferredResize(static_cast<std::uint32_t>(size >> 32),
                                           static_cast<std::uint32_t>(size & 0xFFFF'FFFFu));
        }
        if ((bits & kGuiHints) != 0 && guiClient != nullptr)
            guiClient->onGuiResizeHintsChanged();
        if ((bits & (kGuiClosed | kGuiClosedDestroyed)) != 0 && guiClient != nullptr)
        {
            guiVisibility.store(0, std::memory_order_release);
            guiClient->onGuiClosed((bits & kGuiClosedDestroyed) != 0);
            return;
        }
        if ((bits & kGuiVisibility) != 0 && guiClient != nullptr)
        {
            const int visibility = guiVisibility.exchange(0, std::memory_order_acq_rel);
            if (visibility == 1)
                guiClient->onGuiRequestShow();
            else if (visibility == 2)
                guiClient->onGuiRequestHide();
        }
    }

    static const clap_host_gui_t kGui;
    static const clap_host_thread_check_t kThreadCheck;
    static const clap_host_log_t kLog;
    static const clap_host_params_t kParams;
    static const clap_host_latency_t kLatency;
    static const clap_host_state_t kState;
    static const clap_host_audio_ports_t kAudioPorts;
    static const clap_host_tail_t kTail;

    //------------------------------------------------------------------------------------------------------------------
    // Listas de eventos.
    static uint32_t CLAP_ABI inputSize(const clap_input_events_t* list)
    {
        const auto* d = static_cast<const Impl*>(list->ctx);
        return d != nullptr ? d->inCount : 0;
    }

    static const clap_event_header_t* CLAP_ABI inputGet(const clap_input_events_t* list, uint32_t index)
    {
        const auto* d = static_cast<const Impl*>(list->ctx);
        if (d == nullptr || index >= d->inCount)
            return nullptr;
        return &d->inEvents[index].header;
    }

    static uint32_t CLAP_ABI emptySize(const clap_input_events_t*)
    {
        return 0;
    }

    static const clap_event_header_t* CLAP_ABI emptyGet(const clap_input_events_t*, uint32_t)
    {
        return nullptr;
    }

    static bool CLAP_ABI outputTryPush(const clap_output_events_t* list, const clap_event_header_t* event)
    {
        auto* d = static_cast<Impl*>(list->ctx);
        if (d != nullptr && event != nullptr)
            d->onPluginEvent(*event);
        return true; // los tipos que el host no usa se aceptan y se ignoran
    }

    /// Evento de salida del plugin (en process() o en flush()): valores y gestos a la caché, sin asignar.
    void onPluginEvent(const clap_event_header_t& header) noexcept
    {
        if (header.space_id != CLAP_CORE_EVENT_SPACE_ID)
            return;
        switch (header.type)
        {
        case CLAP_EVENT_PARAM_VALUE:
            if (header.size >= sizeof(clap_event_param_value_t))
            {
                const auto& event = reinterpret_cast<const clap_event_param_value_t&>(header);
                const auto index = indexOf(event.param_id);
                if (index != kNoIndex)
                {
                    const auto source =
                        restoringState.load(std::memory_order_acquire) ? ChangeSource::Session : ChangeSource::Plugin;
                    state->publish(index, toNormalized(slots[index], event.value), source);
                }
            }
            break;
        case CLAP_EVENT_PARAM_GESTURE_BEGIN:
        case CLAP_EVENT_PARAM_GESTURE_END:
            if (header.size >= sizeof(clap_event_param_gesture_t))
            {
                const auto& event = reinterpret_cast<const clap_event_param_gesture_t&>(header);
                const auto index = indexOf(event.param_id);
                if (index != kNoIndex)
                    state->setPluginGesture(index, header.type == CLAP_EVENT_PARAM_GESTURE_BEGIN);
            }
            break;
        default:
            break;
        }
    }

    std::uint32_t indexOf(clap_id id) const noexcept
    {
        const auto it = std::lower_bound(idIndex.begin(), idIndex.end(), id,
                                         [](const auto& entry, clap_id value) { return entry.first < value; });
        if (it == idIndex.end() || it->first != id)
            return kNoIndex;
        return it->second;
    }

    /// Añade un CLAP_EVENT_PARAM_VALUE a la lista de entrada del bloque; false si no cabe. @thread audio o main con la
    /// puerta
    bool appendParamEvent(std::uint32_t index, float normalized) noexcept
    {
        if (index >= slots.size() || inCount >= inEvents.size())
            return false;
        const auto& slot = slots[index];
        auto& event = inEvents[inCount++];
        event.header.size = sizeof(clap_event_param_value_t);
        event.header.time = 0;
        event.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
        event.header.type = CLAP_EVENT_PARAM_VALUE;
        event.header.flags = 0;
        event.param_id = slot.id;
        event.cookie = slot.cookie;
        event.note_id = -1;
        event.port_index = -1;
        event.channel = -1;
        event.key = -1;
        event.value = toPlain(slot, normalized);
        return true;
    }

    /// Vacía la cola main -> audio en la lista de entrada (lo que no quepa sigue en la cola).
    void drainParamQueue() noexcept
    {
        ParamEvent event;
        while (inCount < inEvents.size() && paramQueue.tryPop(event))
            appendParamEvent(event.index.value, event.value);
    }

    /// Marca un parámetro para reenviar su valor de la caché en el siguiente tick de main. @thread any
    void markResend(std::uint32_t index) noexcept
    {
        if (index / 64 >= resendWords)
            return;
        resend[index / 64].fetch_or(std::uint64_t{1} << (index % 64), std::memory_order_acq_rel);
        resendPending.store(true, std::memory_order_release);
    }

    /// Recall que no llega al plugin en este bloque: queda en la caché y se reenvía desde main.
    void deferRecall(std::span<const ParamEvent> recall) noexcept
    {
        for (const auto& event : recall)
        {
            if (event.index.value >= slots.size())
                continue;
            state->publish(event.index.value, clampUnit(event.value), ChangeSource::Snapshot);
            markResend(event.index.value);
        }
    }

    //------------------------------------------------------------------------------------------------------------------
    // Log: el audio encola en una SPSC preasignada; los demás hilos, en un vector con mutex (no son de tiempo real).
    void enqueueLog(clap_log_severity severity, const char* message) noexcept
    {
        if (message == nullptr)
            message = "";
        if (t_audioRole > 0)
        {
            AudioLogEntry entry;
            entry.severity = severity;
            std::size_t length = 0;
            while (length + 1 < sizeof(entry.text) && message[length] != '\0')
            {
                entry.text[length] = message[length];
                ++length;
            }
            entry.text[length] = '\0';
            if (!audioLog.tryPush(entry))
                droppedLogs.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        try
        {
            const std::lock_guard lock(logMutex);
            if (otherLogs.size() < kMaxOtherThreadLogs)
                otherLogs.push_back({severity, message, false});
            else
                droppedLogs.fetch_add(1, std::memory_order_relaxed);
        }
        catch (...)
        {
            droppedLogs.fetch_add(1, std::memory_order_relaxed);
        }
    }

    void emitLog(PluginLogMessage message)
    {
        if (listener != nullptr)
        {
            listener->onPluginLog(owner, message);
            return;
        }
        keptLogs.push_back(std::move(message));
        while (keptLogs.size() > kKeptLogMessages)
            keptLogs.pop_front();
    }

    void deliverLogs()
    {
        AudioLogEntry entry;
        while (audioLog.tryPop(entry))
            emitLog({entry.severity, bounded(entry.text, sizeof(entry.text)), true});
        std::vector<PluginLogMessage> others;
        {
            const std::lock_guard lock(logMutex);
            others.swap(otherLogs);
        }
        for (auto& message : others)
            emitLog(std::move(message));
    }

    //------------------------------------------------------------------------------------------------------------------
    // Extensiones, puertos y parámetros (main, plugin desactivado o puerta en manos de main).
    template <typename T> const T* extension(const char* id) const
    {
        return plugin->get_extension != nullptr ? static_cast<const T*>(plugin->get_extension(plugin, id)) : nullptr;
    }

    void queryExtensions()
    {
        paramsExt = extension<clap_plugin_params_t>(CLAP_EXT_PARAMS);
        stateExt = extension<clap_plugin_state_t>(CLAP_EXT_STATE);
        latencyExt = extension<clap_plugin_latency_t>(CLAP_EXT_LATENCY);
        tailExt = extension<clap_plugin_tail_t>(CLAP_EXT_TAIL);
        portsExt = extension<clap_plugin_audio_ports_t>(CLAP_EXT_AUDIO_PORTS);
        configurablePortsExt = extension<clap_plugin_configurable_audio_ports_t>(CLAP_EXT_CONFIGURABLE_AUDIO_PORTS);
        if (configurablePortsExt == nullptr)
            configurablePortsExt =
                extension<clap_plugin_configurable_audio_ports_t>(CLAP_EXT_CONFIGURABLE_AUDIO_PORTS_COMPAT);
        const auto* notePorts = extension<clap_plugin_note_ports_t>(CLAP_EXT_NOTE_PORTS);
        notesIn = notePorts != nullptr && notePorts->count != nullptr && notePorts->count(plugin, true) > 0;
        guiExt = extension<clap_plugin_gui_t>(CLAP_EXT_GUI);
        editor = negotiateClapGui(plugin, guiExt).supported; // incrustada o, si no, flotante
    }

    void readPorts()
    {
        layout = {};
        if (portsExt != nullptr && portsExt->count != nullptr && portsExt->get != nullptr)
        {
            for (const bool isInput : {true, false})
            {
                auto& list = isInput ? layout.inputs : layout.outputs;
                const auto count = portsExt->count(plugin, isInput);
                for (uint32_t i = 0; i < count; ++i)
                {
                    clap_audio_port_info_t info{};
                    if (!portsExt->get(plugin, i, isInput, &info))
                        continue;
                    list.push_back({info.id, info.channel_count, (info.flags & CLAP_AUDIO_PORT_IS_MAIN) != 0,
                                    info.in_place_pair, bounded(info.name, CLAP_NAME_SIZE)});
                }
            }
        }
        // El principal va en el índice 0 con IS_MAIN; si ningún puerto lo marca, se toma el 0 (plugins laxos).
        const auto mainOf = [](const std::vector<ClapPortInfo>& list)
        {
            if (list.empty())
                return -1;
            const bool anyMain = std::any_of(list.begin(), list.end(), [](const auto& p) { return p.isMain; });
            return (list[0].isMain || !anyMain) ? 0 : -1;
        };
        layout.mainInput = mainOf(layout.inputs);
        layout.mainOutput = mainOf(layout.outputs);
        for (int i = 0; i < static_cast<int>(layout.inputs.size()); ++i)
            if (i != layout.mainInput)
            {
                layout.sidechainInput = i;
                break;
            }
    }

    void refreshPortNames()
    {
        if (prepared.load(std::memory_order_acquire) || portsExt == nullptr)
            return; // con el plugin activo los nombres se releen en el próximo reinicio
        readPorts();
    }

    bool portsFit(const ProcessSetup& s) const
    {
        const auto channels = static_cast<std::uint32_t>(s.numChannels);
        if (layout.mainOutput < 0 || layout.outputs[static_cast<std::size_t>(layout.mainOutput)].channels != channels)
            return false;
        if (layout.mainInput >= 0 && layout.inputs[static_cast<std::size_t>(layout.mainInput)].channels != channels)
            return false;
        if (s.sidechainChannels > 0 &&
            (layout.sidechainInput < 0 || layout.inputs[static_cast<std::size_t>(layout.sidechainInput)].channels !=
                                              static_cast<std::uint32_t>(s.sidechainChannels)))
            return false;
        return true;
    }

    /// Ajusta los puertos al formato pedido; si no encajan, los pide con configurable-audio-ports.
    bool configurePorts(const ProcessSetup& s)
    {
        if (s.sidechainChannels > 0 && layout.sidechainInput < 0)
            return false; // el plugin no declara puerto de sidechain
        if (portsFit(s))
            return true;
        if (configurablePortsExt == nullptr || configurablePortsExt->can_apply_configuration == nullptr ||
            configurablePortsExt->apply_configuration == nullptr || layout.mainOutput < 0)
            return false;
        const auto typeOf = [](int channels) { return channels == 1 ? CLAP_PORT_MONO : CLAP_PORT_STEREO; };
        clap_audio_port_configuration_request_t requests[3] = {};
        uint32_t count = 0;
        requests[count++] = {false, static_cast<uint32_t>(layout.mainOutput), static_cast<uint32_t>(s.numChannels),
                             typeOf(s.numChannels), nullptr};
        if (layout.mainInput >= 0)
            requests[count++] = {true, static_cast<uint32_t>(layout.mainInput), static_cast<uint32_t>(s.numChannels),
                                 typeOf(s.numChannels), nullptr};
        if (s.sidechainChannels > 0)
            requests[count++] = {true, static_cast<uint32_t>(layout.sidechainInput),
                                 static_cast<uint32_t>(s.sidechainChannels), typeOf(s.sidechainChannels), nullptr};
        if (!configurablePortsExt->can_apply_configuration(plugin, requests, count) ||
            !configurablePortsExt->apply_configuration(plugin, requests, count))
            return false;
        readPorts();
        return portsFit(s);
    }

    void allocateBuffers(const ProcessSetup& s)
    {
        const auto block = static_cast<std::size_t>(s.maxBlockSize);
        inPtrs.assign(layout.inputs.size(), {});
        inBuffers.assign(layout.inputs.size(), clap_audio_buffer_t{});
        for (std::size_t p = 0; p < layout.inputs.size(); ++p)
            inPtrs[p].assign(layout.inputs[p].channels, nullptr);
        outPtrs.assign(layout.outputs.size(), {});
        outBuffers.assign(layout.outputs.size(), clap_audio_buffer_t{});
        outScratch.assign(layout.outputs.size(), {});
        for (std::size_t p = 0; p < layout.outputs.size(); ++p)
        {
            outPtrs[p].assign(layout.outputs[p].channels, nullptr);
            outScratch[p].assign(layout.outputs[p].channels, std::vector<float>(block, 0.0f));
        }
        const auto mainInChannels =
            layout.mainInput >= 0 ? layout.inputs[static_cast<std::size_t>(layout.mainInput)].channels : 0u;
        inScratch.assign(mainInChannels, std::vector<float>(block, 0.0f));
        zeros.assign(block, 0.0f);
        mainInPlace = layout.mainInput >= 0 && layout.mainOutput >= 0 &&
                      layout.inputs[static_cast<std::size_t>(layout.mainInput)].inPlacePair ==
                          layout.outputs[static_cast<std::size_t>(layout.mainOutput)].id &&
                      layout.outputs[static_cast<std::size_t>(layout.mainOutput)].inPlacePair ==
                          layout.inputs[static_cast<std::size_t>(layout.mainInput)].id;
        inEvents.assign(kParamQueueCapacity + slots.size() + 16, clap_event_param_value_t{});
    }

    ParamInfo makeInfo(const clap_param_info_t& source, const ParamSlot& slot) const
    {
        ParamInfo info;
        info.id = ParamId{source.id};
        info.name = bounded(source.name, CLAP_NAME_SIZE);
        info.group = bounded(source.module, CLAP_PATH_SIZE);
        info.defaultValue = toNormalized(slot, source.default_value);
        const double range = slot.maxValue - slot.minValue;
        if (slot.stepped && range >= 1.0 && range <= kMaxSteppedRange)
            info.numSteps = static_cast<int>(std::llround(range)) + 1;
        const auto flags = source.flags;
        auto out = ParamFlags::None;
        const bool readOnly = (flags & CLAP_PARAM_IS_READONLY) != 0;
        if ((flags & CLAP_PARAM_IS_AUTOMATABLE) != 0 && !readOnly)
            out = out | ParamFlags::Automatable;
        if (info.numSteps > 0)
            out = out | ParamFlags::Discrete;
        if (info.numSteps == 2)
            out = out | ParamFlags::Boolean;
        if (readOnly)
            out = out | ParamFlags::ReadOnly;
        if ((flags & CLAP_PARAM_IS_HIDDEN) != 0)
            out = out | ParamFlags::Hidden;
        if ((flags & CLAP_PARAM_IS_BYPASS) != 0)
            out = out | ParamFlags::Bypass;
        info.flags = out;
        return info;
    }

    std::uint32_t paramCount() const
    {
        return paramsExt != nullptr && paramsExt->count != nullptr && paramsExt->get_info != nullptr
                   ? paramsExt->count(plugin)
                   : 0u;
    }

    /// Relee la lista entera (ids, rangos, metadatos) y rehace la tabla de estado. `initial` = recién creada: no sube
    /// la revisión. @thread main con el plugin desactivado o la puerta en manos de main
    void rebuildParams(bool initial)
    {
        std::vector<ParamSlot> freshSlots;
        std::vector<ParamInfo> freshInfos;
        const auto count = paramCount();
        freshSlots.reserve(count);
        freshInfos.reserve(count);
        for (uint32_t i = 0; i < count; ++i)
        {
            clap_param_info_t source{};
            if (!paramsExt->get_info(plugin, i, &source) || !std::isfinite(source.min_value) ||
                !std::isfinite(source.max_value) || source.max_value < source.min_value)
                continue;
            ParamSlot slot{source.id, source.min_value, source.max_value, (source.flags & CLAP_PARAM_IS_STEPPED) != 0,
                           source.cookie};
            freshInfos.push_back(makeInfo(source, slot));
            freshSlots.push_back(slot);
        }
        slots = std::move(freshSlots);
        infos = std::move(freshInfos);
        idIndex.clear();
        idIndex.reserve(slots.size());
        for (std::size_t i = 0; i < slots.size(); ++i)
            idIndex.emplace_back(slots[i].id, static_cast<std::uint32_t>(i));
        std::stable_sort(idIndex.begin(), idIndex.end(),
                         [](const auto& a, const auto& b) { return a.first < b.first; });
        idIndex.erase(std::unique(idIndex.begin(), idIndex.end(),
                                  [](const auto& a, const auto& b) { return a.first == b.first; }),
                      idIndex.end()); // ids repetidos (plugin defectuoso): gana el índice menor

        state = std::make_unique<ParamStateTable>(slots.size());
        resendWords = (slots.size() + 63) / 64;
        resend = std::make_unique<std::atomic<std::uint64_t>[]>(std::max<std::size_t>(resendWords, 1));
        for (std::size_t w = 0; w < std::max<std::size_t>(resendWords, 1); ++w)
            resend[w].store(0, std::memory_order_relaxed);
        resendPending.store(false, std::memory_order_release);
        for (std::size_t i = 0; i < slots.size(); ++i)
        {
            double plain = 0.0;
            if (paramsExt->get_value != nullptr && paramsExt->get_value(plugin, slots[i].id, &plain))
                state->storeQuietly(i, toNormalized(slots[i], plain));
        }
        if (inEvents.size() < kParamQueueCapacity + slots.size() + 16)
            inEvents.assign(kParamQueueCapacity + slots.size() + 16, clap_event_param_value_t{});
        ParamEvent stale;
        while (paramQueue.tryPop(stale))
        {
        } // índices de la lista anterior
        if (!initial)
        {
            layoutRevision.fetch_add(1, std::memory_order_acq_rel);
            layoutEventPending = true;
        }
    }

    /// Relee sólo los metadatos (rescan INFO). false si el plugin cambió la lista (hace falta rescan completo).
    bool rebuildInfos()
    {
        if (paramCount() != slots.size())
            return false;
        std::vector<ParamInfo> fresh;
        fresh.reserve(slots.size());
        for (std::size_t i = 0; i < slots.size(); ++i)
        {
            clap_param_info_t source{};
            if (!paramsExt->get_info(plugin, static_cast<uint32_t>(i), &source) || source.id != slots[i].id)
                return false;
            fresh.push_back(makeInfo(source, slots[i]));
        }
        const auto same = [](const ParamInfo& a, const ParamInfo& b)
        {
            return a.id == b.id && a.name == b.name && a.unit == b.unit && a.group == b.group &&
                   a.defaultValue == b.defaultValue && a.numSteps == b.numSteps && a.flags == b.flags;
        };
        if (std::equal(fresh.begin(), fresh.end(), infos.begin(), infos.end(), same))
            return true;
        infos = std::move(fresh);
        layoutRevision.fetch_add(1, std::memory_order_acq_rel);
        layoutEventPending = true;
        return true;
    }

    /// Relee los valores del plugin (get_value) y publica los que cambiaron. @thread main
    void refreshValues(ChangeSource source)
    {
        if (paramsExt == nullptr || paramsExt->get_value == nullptr)
            return;
        for (std::size_t i = 0; i < slots.size(); ++i)
        {
            double plain = 0.0;
            if (!paramsExt->get_value(plugin, slots[i].id, &plain))
                continue;
            const float value = toNormalized(slots[i], plain);
            if (value != state->value(i))
                state->publish(i, value, source);
        }
    }

    void handleRescans()
    {
        const auto flags = rescanFlags.exchange(0, std::memory_order_acq_rel);
        if ((flags & CLAP_PARAM_RESCAN_ALL) != 0)
        {
            pendingFullRescan = true;
            return;
        }
        if ((flags & CLAP_PARAM_RESCAN_INFO) != 0 && !rebuildInfos())
            pendingFullRescan = true;
        if ((flags & CLAP_PARAM_RESCAN_VALUES) != 0)
            refreshValues(ChangeSource::Plugin);
        // RESCAN_TEXT: el texto se pide al plugin cada vez (valueToText); no hay caché que invalidar.
    }

    int readLatency() const
    {
        if (latencyExt == nullptr || latencyExt->get == nullptr)
            return 0;
        return static_cast<int>(std::min<uint32_t>(latencyExt->get(plugin), static_cast<uint32_t>(INT_MAX)));
    }

    double readTail() const
    {
        if (tailExt == nullptr || tailExt->get == nullptr || !(setup.sampleRate > 0.0))
            return 0.0;
        const auto samples = tailExt->get(plugin);
        if (samples >= static_cast<uint32_t>(INT32_MAX))
            return std::numeric_limits<double>::infinity();
        return static_cast<double>(samples) / setup.sampleRate;
    }

    //------------------------------------------------------------------------------------------------------------------
    // Activación (main con la puerta).
    bool activateWith(const ProcessSetup& s)
    {
        readPorts();
        if (!configurePorts(s))
            return false;
        setup = s;
        maxBlock = s.maxBlockSize;
        allocateBuffers(s);
        // Lo pendiente de main llega antes de activar (flush en main con el plugin desactivado): así un cambio de
        // latencia pedido sin preparar se aplica en este activate y no obliga a un reinicio.
        resendFromCache();
        if (hasPendingParams())
            flushLocked();
        portsLayoutDirty.store(false, std::memory_order_release);
        pendingPortsRestart = false;
        silenceLanes.store(s.numChannels, std::memory_order_release);
        activating.store(true, std::memory_order_release);
        const bool ok = plugin->activate(plugin, s.sampleRate, 1, static_cast<uint32_t>(s.maxBlockSize));
        activating.store(false, std::memory_order_release);
        if (!ok)
            return false;
        processingStarted = false;
        startFailed = false;
        steadyTime = 0;
        latency.store(readLatency(), std::memory_order_release);
        tail.store(readTail(), std::memory_order_release);
        prepared.store(true, std::memory_order_release);

        // Precalentamiento con un bloque de silencio (SPIKE-juce-host, riesgo 6): start_processing + process.
        const int lanes = s.numChannels + s.sidechainChannels;
        std::vector<std::vector<float>> silence(static_cast<std::size_t>(lanes),
                                                std::vector<float>(static_cast<std::size_t>(s.maxBlockSize), 0.0f));
        std::vector<float*> pointers(silence.size());
        for (std::size_t ch = 0; ch < silence.size(); ++ch)
            pointers[ch] = silence[ch].data();
        AudioBlock warmUp{pointers.data(), lanes, s.maxBlockSize};
        processUnlocked(warmUp, {});
        latency.store(readLatency(), std::memory_order_release); // por si el plugin la fija en el primer bloque
        // Un request_restart durante activate o el precalentamiento ya lo cubre esta activación; atenderlo reiniciaría
        // en bucle a los plugins que lo piden siempre al activarse.
        restartRequested.store(false, std::memory_order_release);
        return true;
    }

    void deactivateNow()
    {
        if (processingStarted)
        {
            AudioRoleScope role;
            plugin->stop_processing(plugin);
            processingStarted = false;
        }
        prepared.store(false, std::memory_order_release);
        plugin->deactivate(plugin);
    }

    /// Reinicio pedido por el plugin (request_restart, rescan completo o puertos). Main con la puerta.
    void restartLocked()
    {
        if (prepared.load(std::memory_order_acquire))
            deactivateNow();
        if (pendingFullRescan)
        {
            pendingFullRescan = false;
            rebuildParams(false);
        }
        ++restarts;
        restartEventPending = true;
        if (!activateWith(setup))
            emitLog({CLAP_LOG_ERROR,
                     "BacklineDSP: el plugin no se pudo reactivar tras pedir un reinicio; queda en silencio", false});
    }

    /// ¿Lleva el audio kClapAudioIdleMs sin llamar a process()? Sólo main (lleva su propia marca de tiempo).
    bool audioIdle()
    {
        const auto calls = processCalls.load(std::memory_order_acquire);
        const auto now = std::chrono::steady_clock::now();
        if (calls != idleSeenCalls)
        {
            idleSeenCalls = calls;
            idleSince = now;
            return false;
        }
        return now - idleSince >= std::chrono::milliseconds(kClapAudioIdleMs);
    }

    /// Toma el plugin para main: ya aparcado por el audio, o libre con el audio parado (o sin preparar).
    bool tryAcquireForMain()
    {
        if (gate.load(std::memory_order_acquire) == kGateMain)
            return true;
        if (prepared.load(std::memory_order_acquire) && !audioIdle())
            return false;
        int expected = kGateIdle;
        return gate.compare_exchange_strong(expected, kGateMain, std::memory_order_acq_rel, std::memory_order_acquire);
    }

    void releaseToAudio() noexcept
    {
        gate.store(kGateIdle, std::memory_order_release);
    }

    /// Reenvía a la cola los valores marcados (cola llena o recall no entregado). @thread main
    void resendFromCache() noexcept
    {
        if (!resendPending.exchange(false, std::memory_order_acq_rel))
            return;
        for (std::size_t w = 0; w < resendWords; ++w)
        {
            auto bits = resend[w].exchange(0, std::memory_order_acq_rel);
            while (bits != 0)
            {
                const auto bit = static_cast<std::uint32_t>(std::countr_zero(bits));
                bits &= bits - 1;
                const auto index = static_cast<std::uint32_t>(w * 64 + bit);
                if (!paramQueue.tryPush(ParamEvent{ParamIndex{index}, state->value(index), 0}))
                {
                    resend[w].fetch_or(std::uint64_t{1} << bit, std::memory_order_acq_rel);
                    resendPending.store(true, std::memory_order_release);
                }
            }
        }
    }

    bool hasPendingParams() const noexcept
    {
        return flushRequested.load(std::memory_order_acquire) || paramQueue.sizeApprox() > 0;
    }

    /// Flush fuera de proceso (CLAP params.flush: con el plugin activo, en papel de audio). Main con la puerta.
    void flushLocked() noexcept
    {
        inCount = 0;
        drainParamQueue();
        flushRequested.store(false, std::memory_order_release);
        if (paramsExt != nullptr && paramsExt->flush != nullptr)
        {
            if (prepared.load(std::memory_order_acquire))
            {
                AudioRoleScope role;
                paramsExt->flush(plugin, &inList, &outList);
            }
            else
            {
                paramsExt->flush(plugin, &inList, &outList);
            }
        }
        inCount = 0;
    }

    /// Entrega lo pendiente fuera de proceso si el audio no lo va a hacer (getState/setState y ticks de main).
    void flushIfAudioWillNot()
    {
        resendFromCache();
        if (!hasPendingParams() || parkRequested.load(std::memory_order_acquire))
            return;
        if (tryAcquireForMain())
        {
            flushLocked();
            releaseToAudio();
        }
    }

    //------------------------------------------------------------------------------------------------------------------
    // Audio.
    void silenceMain(const AudioBlock& io) noexcept
    {
        if (io.channels == nullptr)
            return;
        // silenceLanes y no setup: main puede estar rehaciendo setup mientras el audio da silencio.
        const int lanes = std::min(io.numChannels, silenceLanes.load(std::memory_order_acquire));
        for (int ch = 0; ch < lanes; ++ch)
            if (io.channels[ch] != nullptr)
                std::memset(io.channels[ch], 0, sizeof(float) * static_cast<std::size_t>(std::max(0, io.numSamples)));
    }

    /// process() con la puerta ya tomada (por el audio, o por main en el precalentamiento).
    void processUnlocked(const AudioBlock& io, std::span<const ParamEvent> recall) noexcept
    {
        AudioRoleScope role;
        if (!prepared.load(std::memory_order_acquire) || io.channels == nullptr || startFailed)
        {
            deferRecall(recall);
            silenceMain(io);
            return;
        }
        juce::ScopedNoDenormals noDenormals;
        if (!processingStarted)
        {
            if (plugin->start_processing != nullptr && !plugin->start_processing(plugin))
            {
                startFailed = true; // hasta el próximo prepare(): silencio
                deferRecall(recall);
                silenceMain(io);
                return;
            }
            processingStarted = true;
        }

        // Primero los cambios de setValue() (cola) y después el recall: el recall gana si tocan el mismo parámetro.
        flushRequested.store(false, std::memory_order_relaxed);
        inCount = 0;
        drainParamQueue();
        for (const auto& event : recall)
        {
            if (event.index.value >= slots.size())
                continue;
            const float value = clampUnit(event.value);
            state->publish(event.index.value, value, ChangeSource::Snapshot);
            if (!appendParamEvent(event.index.value, value))
                markResend(event.index.value);
        }

        // Un bloque mayor que el preparado se trocea: el plugin nunca recibe más de maxBlockSize muestras.
        for (int offset = 0; offset < io.numSamples;)
        {
            const int count = std::min(maxBlock, io.numSamples - offset);
            processChunk(io, offset, count, offset == 0);
            offset += count;
        }
        inCount = 0;
    }

    void processChunk(const AudioBlock& io, int offset, int count, bool withEvents) noexcept
    {
        const auto frames = static_cast<std::size_t>(count);
        std::memset(zeros.data(), 0, sizeof(float) * frames); // por si un plugin escribe en una entrada
        const int mainLanes = setup.numChannels;
        const int keyLanes = setup.sidechainChannels;

        for (std::size_t p = 0; p < layout.inputs.size(); ++p)
        {
            auto& pointers = inPtrs[p];
            const bool isMain = static_cast<int>(p) == layout.mainInput;
            const bool isKey = static_cast<int>(p) == layout.sidechainInput;
            for (std::size_t c = 0; c < pointers.size(); ++c)
            {
                const int channel = static_cast<int>(c);
                int lane = -1;
                if (isMain && channel < mainLanes)
                    lane = channel;
                else if (isKey && channel < keyLanes)
                    lane = mainLanes + channel;
                float* source = (lane >= 0 && lane < io.numChannels && io.channels[lane] != nullptr)
                                    ? io.channels[lane] + offset
                                    : nullptr;
                if (isMain && !mainInPlace && source != nullptr)
                {
                    std::memcpy(inScratch[c].data(), source, sizeof(float) * frames);
                    source = inScratch[c].data();
                }
                pointers[c] = source != nullptr ? source : zeros.data();
            }
            auto& buffer = inBuffers[p];
            buffer.data32 = pointers.data();
            buffer.data64 = nullptr;
            buffer.channel_count = static_cast<uint32_t>(pointers.size());
            buffer.latency = 0;
            buffer.constant_mask = 0;
        }
        for (std::size_t p = 0; p < layout.outputs.size(); ++p)
        {
            auto& pointers = outPtrs[p];
            const bool isMain = static_cast<int>(p) == layout.mainOutput;
            for (std::size_t c = 0; c < pointers.size(); ++c)
            {
                const int channel = static_cast<int>(c);
                pointers[c] =
                    (isMain && channel < mainLanes && channel < io.numChannels && io.channels[channel] != nullptr)
                        ? io.channels[channel] + offset
                        : outScratch[p][c].data();
            }
            auto& buffer = outBuffers[p];
            buffer.data32 = pointers.data();
            buffer.data64 = nullptr;
            buffer.channel_count = static_cast<uint32_t>(pointers.size());
            buffer.latency = 0;
            buffer.constant_mask = 0;
        }

        clap_process_t process{};
        process.steady_time = steadyTime;
        process.frames_count = static_cast<uint32_t>(count);
        process.transport = nullptr; // host sin transporte (directo)
        process.audio_inputs = inBuffers.data();
        process.audio_outputs = outBuffers.data();
        process.audio_inputs_count = static_cast<uint32_t>(inBuffers.size());
        process.audio_outputs_count = static_cast<uint32_t>(outBuffers.size());
        process.in_events = withEvents ? &inList : &emptyList;
        process.out_events = &outList;
        const auto status = plugin->process(plugin, &process);
        steadyTime += count;

        if (status == CLAP_PROCESS_ERROR) // CLAP: la salida se descarta
        {
            processErrors.fetch_add(1, std::memory_order_relaxed);
            for (int ch = 0; ch < std::min(io.numChannels, mainLanes); ++ch)
                if (io.channels[ch] != nullptr)
                    std::memset(io.channels[ch] + offset, 0, sizeof(float) * frames);
        }
    }

    //------------------------------------------------------------------------------------------------------------------
    void timerCallback() override
    {
        // WS-264 (b): bucle de mensajes de JUCE, fuera de cualquier Engine::pump(). Lo que lance el envoltorio no sale
        // de aquí (terminaría el proceso); se avisa al listener (AudioHost: `plugin.exception`). Una excepción C++ no
        // cruza la ABI en C de CLAP: eso no lo cubre ningún try.
        try
        {
            owner.dispatchPendingEvents();
        }
        catch (const std::exception& error)
        {
            reportTimerException(error.what());
        }
        catch (...)
        {
            reportTimerException("excepción desconocida");
        }
    }

    void reportTimerException(const char* what)
    {
        try
        {
            if (listener != nullptr)
                listener->onPluginException(owner, what);
        }
        catch (...)
        {
        }
    }

    void startTimerIfPossible()
    {
        if (juce::MessageManager::getInstanceWithoutCreating() != nullptr)
            startTimer(kPluginEventPollIntervalMs);
    }

    //------------------------------------------------------------------------------------------------------------------
    std::shared_ptr<ClapLibrary> library; ///< primero: se suelta el último, tras destruir el plugin
    ClapPluginInstance& owner;
    PluginDescription description;
    clap_host_t host{};
    const clap_plugin_t* plugin = nullptr;
    const std::thread::id mainThread;

    const clap_plugin_params_t* paramsExt = nullptr;
    const clap_plugin_state_t* stateExt = nullptr;
    const clap_plugin_latency_t* latencyExt = nullptr;
    const clap_plugin_tail_t* tailExt = nullptr;
    const clap_plugin_audio_ports_t* portsExt = nullptr;
    const clap_plugin_configurable_audio_ports_t* configurablePortsExt = nullptr;
    bool notesIn = false;
    bool editor = false;

    // Parámetros.
    std::vector<ParamSlot> slots;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> idIndex; ///< (clap_id, índice) ordenado por id
    std::unique_ptr<ParamStateTable> state;
    std::unique_ptr<std::atomic<std::uint64_t>[]> resend;
    std::size_t resendWords = 0;
    std::atomic<bool> resendPending{false};
    std::vector<ParamInfo> infos; ///< sólo main
    std::atomic<std::uint32_t> layoutRevision{0};
    Model model;
    audio_detail::SpscQueue<ParamEvent> paramQueue; ///< main -> audio (o main con la puerta, en flush)

    // Eventos del bloque.
    std::vector<clap_event_param_value_t> inEvents;
    std::uint32_t inCount = 0;
    clap_input_events_t inList{};
    clap_input_events_t emptyList{};
    clap_output_events_t outList{};

    // Puertos y buffers (preasignados en activateWith).
    ClapPortLayout layout;
    std::vector<std::vector<float*>> inPtrs;
    std::vector<std::vector<float*>> outPtrs;
    std::vector<clap_audio_buffer_t> inBuffers;
    std::vector<clap_audio_buffer_t> outBuffers;
    std::vector<std::vector<float>> inScratch;
    std::vector<std::vector<std::vector<float>>> outScratch;
    std::vector<float> zeros;
    bool mainInPlace = false;
    int maxBlock = 0;
    std::int64_t steadyTime = 0;

    // Entre hilos.
    std::atomic<int> gate{kGateIdle};
    std::atomic<bool> prepared{false};
    std::atomic<bool> parkRequested{false};
    std::atomic<std::uint64_t> processCalls{0};
    std::atomic<int> latency{0};
    std::atomic<double> tail{0.0};
    std::atomic<bool> restartRequested{false};
    std::atomic<bool> callbackRequested{false};
    std::atomic<bool> flushRequested{false};
    std::atomic<bool> latencyRecheck{false};
    std::atomic<bool> tailDirty{false};
    std::atomic<bool> portsLayoutDirty{false};
    std::atomic<bool> portsNamesDirty{false};
    std::atomic<std::uint32_t> rescanFlags{0};
    std::atomic<std::uint32_t> dirtyMarks{0};
    std::atomic<std::uint64_t> droppedLogs{0};
    std::atomic<std::uint64_t> droppedRecall{0};
    std::atomic<std::uint64_t> processErrors{0};
    std::atomic<bool> restoringState{false};
    std::atomic<bool> activating{false};
    std::atomic<int> silenceLanes{2}; ///< lanes Main del último prepare (silencio sin leer `setup`)
    bool processingStarted = false;   ///< de quien tiene la puerta
    bool startFailed = false;

    // Log.
    audio_detail::SpscQueue<AudioLogEntry> audioLog;
    std::mutex logMutex;
    std::vector<PluginLogMessage> otherLogs;
    std::deque<PluginLogMessage> keptLogs; ///< sólo main, sin listener

    // GUI (WS-014 b).
    const clap_plugin_gui_t* guiExt = nullptr;
    ClapGuiClient* guiClient = nullptr;        ///< sólo main
    std::atomic<bool> guiOpen{false};          ///< hay cliente: la GUI existe
    std::atomic<std::uint32_t> guiRequests{0}; ///< kGui*
    std::atomic<int> guiVisibility{0};         ///< 1 = request_show, 2 = request_hide (la última)
    std::atomic<std::uint64_t> guiPendingSize{0};

    // Sólo main.
    ProcessSetup setup;
    PluginEventListener* listener = nullptr;
    bool pendingFullRescan = false;
    bool pendingPortsRestart = false;
    bool layoutEventPending = false;
    bool restartEventPending = false;
    int lastNotifiedLatency = 0;
    int restarts = 0;
    std::uint64_t idleSeenCalls = 0;
    std::chrono::steady_clock::time_point idleSince;
    std::int64_t lastStateCallMicros = 0;

    static_assert(std::atomic<double>::is_always_lock_free && std::atomic<int>::is_always_lock_free &&
                  std::atomic<std::uint64_t>::is_always_lock_free);
};

const clap_host_gui_t ClapPluginInstance::Impl::kGui{&Impl::guiResizeHintsChanged, &Impl::guiRequestResize,
                                                     &Impl::guiRequestShow, &Impl::guiRequestHide, &Impl::guiClosed};
const clap_host_thread_check_t ClapPluginInstance::Impl::kThreadCheck{&Impl::isMainThread, &Impl::isAudioThread};
const clap_host_log_t ClapPluginInstance::Impl::kLog{&Impl::hostLog};
const clap_host_params_t ClapPluginInstance::Impl::kParams{&Impl::paramsRescan, &Impl::paramsClear,
                                                           &Impl::paramsRequestFlush};
const clap_host_latency_t ClapPluginInstance::Impl::kLatency{&Impl::latencyChanged};
const clap_host_state_t ClapPluginInstance::Impl::kState{&Impl::stateMarkDirty};
const clap_host_audio_ports_t ClapPluginInstance::Impl::kAudioPorts{&Impl::audioPortsIsRescanFlagSupported,
                                                                    &Impl::audioPortsRescan};
const clap_host_tail_t ClapPluginInstance::Impl::kTail{&Impl::tailChanged};

//======================================================================================================================
ClapPluginInstance::ClapPluginInstance() : impl_(std::make_unique<Impl>(*this))
{
}

ClapPluginInstance::~ClapPluginInstance() = default;

const PluginDescription& ClapPluginInstance::description() const noexcept
{
    return impl_->description;
}

ParameterModel& ClapPluginInstance::parameters() noexcept
{
    return impl_->model;
}

bool ClapPluginInstance::prepare(const ProcessSetup& setup)
{
    auto& d = *impl_;
    if (setup.numChannels < 1 || setup.numChannels > 2 || setup.sidechainChannels < 0 || setup.sidechainChannels > 2 ||
        setup.maxBlockSize <= 0 || !(setup.sampleRate > 0.0))
        return false;
    if (d.prepared.load(std::memory_order_acquire))
        release();
    // Fuera del grafo vivo o con el callback parado (contrato de PluginInstance): main toma la puerta sin esperar.
    d.gate.store(kGateMain, std::memory_order_release);
    d.parkRequested.store(false, std::memory_order_release);
    const bool ok = d.activateWith(setup);
    if (ok)
        d.lastNotifiedLatency = d.latency.load(std::memory_order_acquire); // no es un cambio en caliente
    else
        d.readPorts(); // el layout que se probó pudo quedar a medias: se relee el real
    d.releaseToAudio();
    return ok;
}

void ClapPluginInstance::release()
{
    auto& d = *impl_;
    if (!d.prepared.load(std::memory_order_acquire))
        return;
    d.gate.store(kGateMain, std::memory_order_release);
    d.deactivateNow();
    d.parkRequested.store(false, std::memory_order_release);
    d.releaseToAudio();
}

void ClapPluginInstance::process(AudioBlock& io, std::span<const ParamEvent> recallEvents) noexcept
{
    auto& d = *impl_;
    d.processCalls.fetch_add(1, std::memory_order_acq_rel);
    int expected = kGateIdle;
    if (!d.gate.compare_exchange_strong(expected, kGateAudio, std::memory_order_acquire, std::memory_order_relaxed))
    {
        // main tiene el plugin (reinicio o flush fuera de proceso): silencio. No se toca nada de lo que main puede
        // estar rehaciendo, así que un recall en este bloque se pierde y se cuenta (droppedRecallEvents()).
        if (!recallEvents.empty())
            d.droppedRecall.fetch_add(recallEvents.size(), std::memory_order_relaxed);
        d.silenceMain(io);
        return;
    }
    if (d.parkRequested.load(std::memory_order_acquire))
    {
        // Relevo para un reinicio: el audio para el procesado y deja el plugin en manos de main.
        if (d.processingStarted)
        {
            AudioRoleScope role;
            d.plugin->stop_processing(d.plugin);
            d.processingStarted = false;
        }
        d.deferRecall(recallEvents);
        d.silenceMain(io);
        d.gate.store(kGateMain, std::memory_order_release);
        return;
    }
    d.processUnlocked(io, recallEvents);
    d.releaseToAudio();
}

int ClapPluginInstance::latencySamples() const noexcept
{
    return impl_->latency.load(std::memory_order_acquire);
}

std::optional<PluginState> ClapPluginInstance::getState()
{
    auto& d = *impl_;
    if (d.stateExt == nullptr || d.stateExt->save == nullptr)
        return std::nullopt;
    d.flushIfAudioWillNot(); // que el blob incluya los setValue() aún sin entregar

    std::vector<std::byte> data;
    clap_ostream_t stream{};
    stream.ctx = &data;
    stream.write = [](const clap_ostream_t* s, const void* buffer, uint64_t size) -> int64_t
    {
        auto* out = static_cast<std::vector<std::byte>*>(s->ctx);
        if (buffer == nullptr || size > static_cast<uint64_t>(INT64_MAX))
            return -1;
        try
        {
            const auto* bytes = static_cast<const std::byte*>(buffer);
            out->insert(out->end(), bytes, bytes + size);
        }
        catch (...)
        {
            return -1;
        }
        return static_cast<int64_t>(size);
    };
    const auto start = std::chrono::steady_clock::now();
    const bool ok = d.stateExt->save(d.plugin, &stream);
    d.lastStateCallMicros = microsSince(start);
    if (!ok)
        return std::nullopt;
    return PluginState{std::string(kClapStateCodec), std::move(data)};
}

bool ClapPluginInstance::setState(const PluginState& state)
{
    auto& d = *impl_;
    if (state.codec != kClapStateCodec || d.stateExt == nullptr || d.stateExt->load == nullptr)
        return false;
    d.flushIfAudioWillNot(); // los cambios anteriores no deben pisar el estado restaurado

    StateReader reader{&state.data, 0};
    clap_istream_t stream{};
    stream.ctx = &reader;
    stream.read = [](const clap_istream_t* s, void* buffer, uint64_t size) -> int64_t
    {
        auto* r = static_cast<StateReader*>(s->ctx);
        if (buffer == nullptr)
            return -1;
        const auto remaining = static_cast<uint64_t>(r->data->size() - r->position);
        const auto count = std::min(size, remaining);
        if (count > 0)
            std::memcpy(buffer, r->data->data() + r->position, static_cast<std::size_t>(count));
        r->position += static_cast<std::size_t>(count);
        return static_cast<int64_t>(count);
    };
    d.restoringState.store(true, std::memory_order_release);
    const auto start = std::chrono::steady_clock::now();
    const bool ok = d.stateExt->load(d.plugin, &stream);
    d.lastStateCallMicros = microsSince(start);
    d.restoringState.store(false, std::memory_order_release);
    if (!ok)
        return false;
    // Los plugins no tienen por qué avisar de cada parámetro al restaurar: se relee todo con origen Session.
    d.refreshValues(ChangeSource::Session);
    return true;
}

bool ClapPluginInstance::hasEditor() const
{
    return impl_->editor;
}

double ClapPluginInstance::tailSeconds() const noexcept
{
    return impl_->tail.load(std::memory_order_acquire);
}

void ClapPluginInstance::setEventListener(PluginEventListener* listener)
{
    impl_->listener = listener;
}

void ClapPluginInstance::dispatchPendingEvents()
{
    auto& d = *impl_;
    if (d.plugin == nullptr)
        return;

    if (d.callbackRequested.exchange(false, std::memory_order_acq_rel) && d.plugin->on_main_thread != nullptr)
        d.plugin->on_main_thread(d.plugin);
    d.dispatchGuiRequests();

    d.handleRescans();
    if (d.portsNamesDirty.exchange(false, std::memory_order_acq_rel))
        d.refreshPortNames();
    if (d.portsLayoutDirty.exchange(false, std::memory_order_acq_rel))
        d.pendingPortsRestart = true;
    if (d.latencyRecheck.exchange(false, std::memory_order_acq_rel) && d.prepared.load(std::memory_order_acquire))
        d.latency.store(d.readLatency(), std::memory_order_release);
    if (d.tailDirty.exchange(false, std::memory_order_acq_rel))
        d.tail.store(d.readTail(), std::memory_order_release);

    // Reinicio: con el plugin preparado, relevo con el audio (o el audio parado); si no, basta con rehacer en main.
    const bool needsRestart =
        d.restartRequested.load(std::memory_order_acquire) || d.pendingFullRescan || d.pendingPortsRestart;
    if (needsRestart)
    {
        if (!d.prepared.load(std::memory_order_acquire))
        {
            if (d.tryAcquireForMain())
            {
                d.restartRequested.store(false, std::memory_order_release);
                if (d.pendingFullRescan)
                {
                    d.pendingFullRescan = false;
                    d.rebuildParams(false);
                }
                if (d.pendingPortsRestart)
                {
                    d.pendingPortsRestart = false;
                    d.readPorts();
                }
                d.releaseToAudio();
            }
        }
        else
        {
            d.parkRequested.store(true, std::memory_order_release);
            if (d.tryAcquireForMain())
            {
                d.restartLocked();
                d.parkRequested.store(false, std::memory_order_release);
                d.releaseToAudio();
            }
        }
    }

    // Parámetros: si el audio no va a procesar, flush fuera de proceso (request_flush, setValue() pendientes).
    d.flushIfAudioWillNot();
    d.deliverLogs();

    if (d.layoutEventPending)
    {
        d.layoutEventPending = false;
        if (d.listener != nullptr)
            d.listener->onPluginParameterLayoutChanged(*this, d.layoutRevision.load(std::memory_order_acquire));
    }
    if (d.prepared.load(std::memory_order_acquire))
    {
        const int latency = d.latency.load(std::memory_order_acquire);
        if (latency != d.lastNotifiedLatency)
        {
            d.lastNotifiedLatency = latency;
            if (d.listener != nullptr)
                d.listener->onPluginLatencyChanged(*this, latency);
        }
    }
    if (d.restartEventPending)
    {
        d.restartEventPending = false;
        if (d.listener != nullptr)
            d.listener->onPluginRestarted(*this, d.droppedRecall.load(std::memory_order_relaxed));
    }
}

bool ClapPluginInstance::isPrepared() const noexcept
{
    return impl_->prepared.load(std::memory_order_acquire);
}

ProcessSetup ClapPluginInstance::currentSetup() const
{
    return impl_->setup;
}

std::int64_t ClapPluginInstance::lastStateCallMicros() const noexcept
{
    return impl_->lastStateCallMicros;
}

const ClapPortLayout& ClapPluginInstance::ports() const noexcept
{
    return impl_->layout;
}

bool ClapPluginInstance::acceptsNotes() const noexcept
{
    return impl_->notesIn;
}

std::vector<PluginLogMessage> ClapPluginInstance::takeLogMessages()
{
    auto& d = *impl_;
    d.deliverLogs();
    std::vector<PluginLogMessage> messages(std::make_move_iterator(d.keptLogs.begin()),
                                           std::make_move_iterator(d.keptLogs.end()));
    d.keptLogs.clear();
    return messages;
}

std::uint64_t ClapPluginInstance::droppedLogMessages() const noexcept
{
    return impl_->droppedLogs.load(std::memory_order_relaxed);
}

std::uint64_t ClapPluginInstance::droppedRecallEvents() const noexcept
{
    return impl_->droppedRecall.load(std::memory_order_relaxed);
}

std::uint64_t ClapPluginInstance::processErrorCount() const noexcept
{
    return impl_->processErrors.load(std::memory_order_relaxed);
}

bool ClapPluginInstance::startProcessingFailed() const noexcept
{
    return impl_->startFailed;
}

int ClapPluginInstance::restartCount() const noexcept
{
    return impl_->restarts;
}

std::uint32_t ClapPluginInstance::dirtyMarks() const noexcept
{
    return impl_->dirtyMarks.load(std::memory_order_relaxed);
}

const clap_plugin* ClapPluginInstance::clapPlugin() const noexcept
{
    return impl_->plugin;
}

const clap_host* ClapPluginInstance::clapHost() const noexcept
{
    return &impl_->host;
}

std::unique_ptr<EditorSurface> ClapPluginInstance::createEditorSurface(const EditorSurfaceOptions& options,
                                                                       EditorSurfaceClient& client, std::string& error)
{
    if (impl_->guiClient != nullptr)
    {
        error = "la GUI del plugin ya está abierta en otra ventana";
        return nullptr;
    }
    return createClapEditorSurface(*this, options, client, error);
}

std::optional<EditorSize> ClapPluginInstance::measureEditor(EditorMeasureStats& stats)
{
    if (!impl_->editor)
    {
        stats = {};
        stats.error = "el plugin no tiene editor";
        return std::nullopt;
    }
    return measureClapEditor(*this, stats);
}

const clap_plugin_gui* ClapPluginInstance::guiExtension() const noexcept
{
    return impl_->guiExt;
}

void ClapPluginInstance::setGuiClient(ClapGuiClient* client) noexcept
{
    auto& d = *impl_;
    d.guiClient = client;
    d.guiOpen.store(client != nullptr, std::memory_order_release);
    d.guiRequests.store(0, std::memory_order_release); // lo pendiente era de la GUI anterior
    d.guiVisibility.store(0, std::memory_order_release);
}

ClapGuiClient* ClapPluginInstance::guiClient() const noexcept
{
    return impl_->guiClient;
}

//======================================================================================================================
std::unique_ptr<ClapPluginInstance> createClapInstance(std::shared_ptr<ClapLibrary> library,
                                                       PluginDescription description, std::string& error)
{
    if (library == nullptr || library->pluginFactory() == nullptr || library->pluginFactory()->create_plugin == nullptr)
    {
        error = engine_texts::loaderClapNoFactory();
        return nullptr;
    }
    std::unique_ptr<ClapPluginInstance> instance(new ClapPluginInstance());
    auto& d = *instance->impl_;
    d.library = std::move(library);
    d.description = std::move(description);
    const auto* factory = d.library->pluginFactory();
    d.plugin = factory->create_plugin(factory, &d.host, d.description.ref.uid.c_str());
    if (d.plugin == nullptr)
    {
        error = engine_texts::loaderClapUnknownId(d.description.ref.uid);
        return nullptr;
    }
    if (d.plugin->init == nullptr || !d.plugin->init(d.plugin))
    {
        error = engine_texts::loaderClapPluginInit(d.description.ref.uid);
        return nullptr; // ~Impl llama a destroy
    }
    d.queryExtensions();
    d.readPorts();
    d.rebuildParams(true);
    d.startTimerIfPossible();
    return instance;
}

ClapPluginInstance* asClapPluginInstance(PluginInstance* instance) noexcept
{
    return dynamic_cast<ClapPluginInstance*>(instance);
}
} // namespace backlinedsp::plugins_detail
