#pragma once

// Implementación de AudioGraph (WS-011 b; ADR-0006 §4-§5, anexos A, B, G e I; ADR-0005 §5-§7). Compone el
// GraphCommitter (compilar y publicar) con la tabla de plugins, los recursos estables (bloques de control, líneas de
// bypass y medidores, con retiro por generación), el recall, el mantenimiento con la espera de latencia y el render del
// hilo de audio (transiciones, fundidos y troceo de bloques). Se expone aquí, fuera de la API pública, para que los
// tests y las medidas inyecten el reloj y lean sus contadores. No es API pública.

#include "audio/SpscQueue.h"
#include "backlinedsp/audio/UrgentPanic.h" // WS-179 (c)
#include "backlinedsp/graph/AudioGraph.h"
#include "graph/DelayLine.h"
#include "graph/GraphCommitter.h"
#include "graph/HostControls.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string> // WS-264 (a, H1): StoppedRecallFailure
#include <vector>

namespace backlinedsp::graph_detail
{
/// Capacidad de la cola audio -> main de RecallPlan aplicados. Ajustar tras WS-019.
inline constexpr std::size_t kRecallRetireQueueCapacity = 4;

/// Duración mínima de cada fundido de transición, de salida y de entrada (ADR-0006 anexo I punto 5): con bloques de
/// menos de 64 muestras el fundido dura ⌈64/N⌉ bloques. Con 32 muestras, un fundido de 1 bloque dejaba 4-10 dB más de
/// energía fuera del tono que el de 64 (medida de WS-011 b).
inline constexpr int kMinTransitionFadeSamples = 64;

/// Bloques de cada fundido con bloques de `maxBlock` muestras: ⌈kMinTransitionFadeSamples / maxBlock⌉, mínimo 1.
/// @thread any @blocking rt
[[nodiscard]] constexpr std::uint32_t transitionFadeBlocks(int maxBlock) noexcept
{
    if (maxBlock <= 0)
        return 1;
    return static_cast<std::uint32_t>(std::max(1, (kMinTransitionFadeSamples + maxBlock - 1) / maxBlock));
}

/// Reloj de main para la espera de latencia. @thread main @owner valor @blocking no
using MaintenanceClock = std::function<std::chrono::steady_clock::time_point()>;

/// Opciones internas de AudioGraphImpl. @thread main @owner valor @blocking no
struct AudioGraphOptions
{
    std::size_t retireCapacity = kGraphRetireQueueCapacity;
    MaintenanceClock clock;                 ///< vacío = std::chrono::steady_clock::now
    int latencySettleMs = kLatencySettleMs; ///< espera de la latencia en caliente (otro valor sólo en medidas)
    bool shareSendLines = true;             ///< líneas de toma de los Send (anexo F); false sólo en medidas
    /// WS-179 (c): peticiones de pánico urgente (red, pedal MIDI) que render() lee una vez por bloque: mientras haya
    /// alguna sin confirmar suena como setPanic(true). Inmutable tras construir; nullptr = sin atajo.
    std::shared_ptr<const UrgentPanic> urgentPanic;
    /// WS-211: enlaza las ganancias de etapa (y sus medidores) en la entrada y el pre de cada canal. false sólo en
    /// medidas: el plan queda como antes de WS-211, para comparar su coste en el mismo proceso.
    bool stageGains = true;
};

/// Pool de bloques de control por clave (ChannelId, NodeId del Send o número de adopción del plugin) con retiro por
/// generación. Un bloque retirado que vuelve a pedirse antes de destruirse se reutiliza: sólo guarda valores de control
/// y medidores, no audio.
/// @thread main @owner AudioGraphImpl @blocking no
template <typename Block> class ControlPool
{
public:
    /// Bloque de `key`; si no existe, lo crea y lo inicializa con `init` antes de que ningún grafo lo vea.
    template <typename Init> Block* acquire(std::uint64_t key, Init&& init)
    {
        Entry& entry = entries_[key];
        if (entry.block == nullptr)
        {
            entry.block = std::make_unique<Block>();
            init(*entry.block);
        }
        entry.used = true;
        entry.retiring = false;
        return entry.block.get();
    }

    [[nodiscard]] Block* find(std::uint64_t key) const noexcept
    {
        const auto it = entries_.find(key);
        return it == entries_.end() ? nullptr : it->second.block.get();
    }

    /// Se publicó `generation`: lo que no se pidió desde la publicación anterior queda retirado en ella.
    void published(std::uint64_t generation)
    {
        for (auto& [key, entry] : entries_)
        {
            if (entry.used)
                entry.used = false;
            else if (!entry.retiring)
            {
                entry.retiring = true;
                entry.generation = generation;
            }
        }
    }

    /// Destruye los retirados en una generación <= `liveGeneration` (tras leerla y vaciar la cola de grafos).
    template <typename OnDestroy> std::size_t collect(std::uint64_t liveGeneration, OnDestroy&& onDestroy)
    {
        std::size_t count = 0;
        for (auto it = entries_.begin(); it != entries_.end();)
        {
            if (it->second.retiring && it->second.generation <= liveGeneration)
            {
                onDestroy(it->first, *it->second.block);
                it = entries_.erase(it);
                ++count;
            }
            else
                ++it;
        }
        return count;
    }

    template <typename Fn> void forEach(Fn&& fn)
    {
        for (auto& [key, entry] : entries_)
            fn(key, *entry.block);
    }

    [[nodiscard]] std::size_t size() const noexcept
    {
        return entries_.size();
    }

private:
    struct Entry
    {
        std::unique_ptr<Block> block;
        bool used = false;
        bool retiring = false;
        std::uint64_t generation = 0;
    };
    std::map<std::uint64_t, Entry> entries_;
};

/// Medidores ChannelPost y PluginOutput del último grafo publicado (ADR-0006 anexo F: 592 puntos en el escenario).
/// @thread main lee; el audio escribe en los bloques de control @owner AudioGraphImpl @blocking no
class GraphMeters final : public MeterSource
{
public:
    struct Ref
    {
        MeterKey key;
        MeterLane* lane = nullptr; ///< WS-215: nullptr = punto que compone main (sale con 0 si hay dato)
        bool stage = false;        ///< WS-211: medidor de etapa (bajo demanda: «sin dato» si no se está midiendo)
    };

    std::size_t meterCount() const override
    {
        return refs_.size();
    }

    std::size_t readMeters(std::span<MeterReading> out) override;

    /// Ordenados: ChannelPost por canal, PluginOutput por plugin y, WS-211, ChannelInput por canal, al final: los
    /// índices de los puntos anteriores no cambian. El ChannelInput de una entrada física no tiene carril (`lane` =
    /// nullptr): sale con 0 y lo compone main (plan B de ADR-0017; WS-215).
    std::vector<Ref> refs_;
    /// WS-211: ¿hay dato de las etapas? (lo enlaza AudioGraphImpl: encendida en main y medida por el audio en algún
    /// bloque desde que se encendió). Sin él, las lecturas de etapa salen «sin dato» (kMeterNoData).
    std::function<bool()> stageData;
};

/// Recall preparado en main: el plan, la palabra de control de cada canal y plugin (con su secuencia, para que un
/// control movido después gane) y nada más; el audio resuelve los ids en las tablas del grafo vivo.
/// @thread construido y destruido en main, leído en audio @owner AudioGraphImpl @blocking rt (lectura)
struct PreparedRecall
{
    std::unique_ptr<RecallPlan> plan;
    std::vector<std::uint64_t> channelWords; ///< paralelo a plan->channels
    std::vector<std::uint64_t> pluginWords;  ///< paralelo a plan->plugins
    std::vector<std::uint64_t> sendWords;    ///< WS-056: paralelo a plan->sends
};

/// @thread main salvo render() (audio) @owner composition root del motor (vía createAudioGraph) @blocking ver métodos
class AudioGraphImpl final : public AudioGraph, private CompileBinder
{
public:
    explicit AudioGraphImpl(AudioGraphOptions options = {});
    ~AudioGraphImpl() override;

    AudioGraphImpl(const AudioGraphImpl&) = delete;
    AudioGraphImpl& operator=(const AudioGraphImpl&) = delete;

    // --- AudioRenderer ---------------------------------------------------------------------------------------------
    void prepareToRender(const RenderSpec& spec) override;
    void render(const DeviceBlock& block) noexcept override;
    void releaseRender() override;

    // --- AudioGraph ------------------------------------------------------------------------------------------------
    bool adoptPlugin(PluginId id, std::unique_ptr<PluginInstance> instance) override;
    bool adoptPlugin(PluginId id, std::unique_ptr<PluginInstance> instance, const ProcessSetup& prepared) override;
    bool retirePlugin(PluginId id) override;
    PluginInstance* findPlugin(PluginId id) override;
    CommitResult commit(const GraphDescription& description) override;
    const GraphDescription& description() const override;
    void setChannelControl(const ChannelControl& control) override;
    void setPluginControl(const PluginControl& control) override;
    void setSendControl(const SendControl& control) override;
    void setChannelStageControl(const ChannelStageControl& control) override; // WS-211
    CommitResult setCompileOptions(const GraphCompileOptions& options) override;
    GraphCompileOptions compileOptions() const override;
    HostControls controls() const override;
    void submitRecall(std::unique_ptr<RecallPlan> plan) override;
    void runMaintenance() override;
    std::vector<PathLatency> latencies() const override;
    LatencyReport latencyReport() const override;
    MeterSource& meters() override;
    RenderDiagnostics renderDiagnostics() const override;
    void setPanic(bool on) override;       // WS-050
    bool panic() const override;           // WS-050
    void setStageMeters(bool on) override; // WS-211
    bool stageMeters() const override;     // WS-211
    // --- WS-219 (ADR-0018) ---
    void setInputListen(ChannelId channel, bool on) override;
    void clearInputListen() override;
    InputListenKind inputListenKind(ChannelId channel) const override;
    // --- fin WS-219 ---

    // --- WS-264 (a, ronda 2, H1) ---
    /// Un setValue del plugin que lanzó al aplicar en main un recall con el grafo parado (applyRecallStopped): el
    /// plugin y el texto de la primera excepción de ese recall. @thread main @owner valor @blocking no
    struct StoppedRecallFailure
    {
        PluginId plugin;
        std::string error;
    };
    /// Los fallos de arriba desde la última llamada (uno por plugin y recall), y los olvida. AudioHost los convierte en
    /// el aviso `plugin.exception`. @thread main @owner devuelve una copia @blocking no
    std::vector<StoppedRecallFailure> takeStoppedRecallFailures();
    // --- fin WS-264 ---

    // --- WS-268 ---
    /// Un plugin adoptado al que prepareToRender() (al abrir o reabrir el dispositivo) no pudo preparar, o que vuelve a
    /// estar preparado tras un fallo así. `prepared` es cómo quedó; `error`, el texto de la excepción si prepare()
    /// lanzó (vacío si devolvió false); `setup`, el formato que se le pidió. @thread main @owner valor @blocking no
    struct PrepareChange
    {
        PluginId plugin;
        bool prepared = true;
        std::string error;
        ProcessSetup setup;
    };
    /// Lo anterior desde la última llamada, en orden, y lo olvida: cada fallo (también si ya estaba sin preparar) y
    /// cada recuperación. retirePlugin() descarta lo pendiente del plugin que retira (un id reutilizado no hereda un
    /// fallo viejo). AudioHost lo convierte en `plugin.loadFailed` y en el estado `loadFailed`.
    /// @thread main @owner devuelve una copia @blocking no
    std::vector<PrepareChange> takePrepareChanges();
    // --- fin WS-268 ---

    // --- Internas: tests y medidas ---------------------------------------------------------------------------------
    /// WS-219: ¿está `channel` en el conjunto de escucha de main? @thread main
    [[nodiscard]] bool inputListen(ChannelId channel) const noexcept
    {
        return listening(channel.value);
    }

    /// WS-219: canales en escucha (conjunto de main). @thread main
    [[nodiscard]] std::size_t inputListenCount() const noexcept
    {
        return inputListen_.size();
    }

    /// WS-219: bloque de cruce del pre de `channel` (nullptr si el canal no tiene cruce o ya se destruyó). Para leer en
    /// los tests la rampa y el interruptor. @thread main @owner puntero prestado, hasta su retiro
    [[nodiscard]] const ChannelPanicBlock* panicBlock(ChannelId channel) const noexcept
    {
        return panicBlocks_.find(makeNodeId(NodeSpace::ChannelPre, channel.value).value);
    }

    /// Bloques del driver mayores que maxBlock que render() procesó en trozos (ADR-0006 anexo G). @thread any
    [[nodiscard]] std::uint64_t oversizeBlocks() const noexcept
    {
        return oversizeBlocks_.load(std::memory_order_relaxed);
    }

    /// Transiciones que procesó render(): bloques k, el primero del fundido de salida (con K > 1 los K - 1
    /// siguientes no cuentan). @thread any
    [[nodiscard]] std::uint64_t transitionBlocks() const noexcept
    {
        return transitionBlocks_.load(std::memory_order_relaxed);
    }

    /// Salidas de nodo Plugin con NaN o Inf que render() saneó (una por nodo y trozo). @thread any
    [[nodiscard]] std::uint64_t nonFiniteOutputs() const noexcept
    {
        return nonFiniteOutputs_.load(std::memory_order_relaxed);
    }

    /// RecallPlan que render() tomó y aplicó al inicio de un bloque. @thread any
    [[nodiscard]] std::uint64_t recallsApplied() const noexcept
    {
        return recallsApplied_.load(std::memory_order_relaxed);
    }

    /// WS-112: ¿hay un recall entregado al audio que aún no terminó su bloque? (pendiente de adoptar, o adoptado y con
    /// los plugins aún sin sus valores). Uno sustituido antes de adoptarse no cuenta: nunca llegará. Con false, la
    /// caché de valores de cada ParameterModel ya refleja todos los recalls entregados (acquire con el release del
    /// audio).
    /// @thread main @blocking rt
    [[nodiscard]] bool recallInFlight() const noexcept
    {
        return recallsOutstanding_.load(std::memory_order_acquire) > 0;
    }

    /// Recompilaciones por latencia en caliente hechas por runMaintenance(). @thread main
    [[nodiscard]] std::uint64_t latencyRecompiles() const noexcept
    {
        return latencyRecompiles_;
    }

    /// Resultado de la última recompilación por latencia en caliente (avisos LatencyClamped incluidos). Lo
    /// necesitará el delta de latencias al protocolo (WS-017). @thread main
    [[nodiscard]] const CommitResult& lastLatencyCommit() const noexcept
    {
        return lastLatencyCommit_;
    }

    /// Plugins retirados que aún no se han destruido. @thread main
    [[nodiscard]] std::size_t retiredPluginCount() const noexcept
    {
        return retiredPlugins_.size();
    }

    /// Bloques de control vivos (canales, envíos y plugins). @thread main
    [[nodiscard]] std::size_t controlBlockCount() const noexcept
    {
        return channelBlocks_.size() + sendBlocks_.size() + pluginBlocks_.size();
    }

    [[nodiscard]] GraphCommitter& committer() noexcept
    {
        return committer_;
    }

    [[nodiscard]] DelayLinePool& bypassLines() noexcept
    {
        return bypassLines_;
    }

    /// WS-050 (c): líneas del seco del pánico, una por canal con cruce (entrada -> pre). @thread main
    [[nodiscard]] DelayLinePool& panicLines() noexcept
    {
        return panicLines_;
    }

    /// WS-050 (c): bloques de cruce del pánico vivos (uno por pre con cruce). @thread main
    [[nodiscard]] std::size_t panicBlockCount() const noexcept
    {
        return panicBlocks_.size();
    }

    /// WS-211: bloques de etapa vivos (ganancia de entrada, uno por canal del plan). @thread main
    [[nodiscard]] std::size_t stageBlockCount() const noexcept
    {
        return stageBlocks_.size();
    }

    /// WS-211: bloque de etapa del canal `channel` (nullptr si ningún grafo lo enlazó o ya se destruyó). Para leer en
    /// los tests la rampa y la palabra publicada. @thread main @owner puntero prestado, hasta su retiro
    [[nodiscard]] const ChannelStageBlock* stageBlock(ChannelId channel) const noexcept
    {
        return stageBlocks_.find(channel.value);
    }

    /// ¿Está entre prepareToRender() y releaseRender()? @thread main
    [[nodiscard]] bool rendering() const noexcept
    {
        return rendering_;
    }

private:
    struct Adopted
    {
        std::unique_ptr<PluginInstance> instance;
        ProcessSetup setup;
        std::uint64_t serial = 0;
        bool prepared = true; ///< false si el último prepare() falló: suena como Sum de paso
        bool dirty = false;   ///< procesó desde su último prepare() (lo recuerda main al destruir su bloque)
        std::uint64_t nonFiniteBlocks = 0; ///< bloques saneados de sus bloques de control ya destruidos
    };
    struct RetiredPlugin
    {
        std::uint64_t generation = 0;
        Adopted plugin;
    };
    struct GainView
    {
        float gainDb = 0.0f;
        bool mute = false;
        std::uint32_t seq = 0;
        bool combined = false; ///< WS-164: envío que sigue al fader (SendControl::followsChannel): tope de la suma
    };
    struct BypassView
    {
        bool bypass = false;
        std::uint32_t seq = 0;
    };
    /// WS-211: la ganancia de entrada de un canal con su secuencia (WS-215 retiró la de salida de la cadena). `mute` y
    /// `combined` no se usan.
    struct StageView
    {
        GainView input;
    };
    struct LatencyWait
    {
        bool active = false;
        int value = 0;
        std::chrono::steady_clock::time_point since{};
    };

    // CompileBinder
    void bind(CompiledGraph& graph, const GraphDescription& description) override;
    void published(std::uint64_t generation) override;

    CommitResult commitInternal(const GraphDescription& description);
    void afterPublish();
    std::vector<PluginSlot> slotTable() const;
    void publishGain(GainControlBlock& block, const GainView& view);
    void publishBypass(PluginControlBlock& block, const BypassView& view);
    void publishStage(GainControlBlock& block, const GainView& view); // WS-211
    PluginControlBlock* pluginBlockFor(std::uint32_t plugin) const noexcept;
    void applyRecallStopped(const PreparedRecall& recall);
    void reconcileRecall(const PreparedRecall& recall) noexcept;
    void collectRetired();
    void checkLatencies();
    void resetAudioState();
    void pruneInputListen(const GraphDescription& description);        // WS-219
    [[nodiscard]] bool listening(std::uint32_t channel) const noexcept // WS-219
    {
        return std::binary_search(inputListen_.begin(), inputListen_.end(), channel);
    }

    /// WS-179 (c): pánico que debe sonar: una petición urgente sin confirmar (se lee primero: main fija `panic_` y
    /// después confirma) o el de main. Lo lee el audio una vez por bloque y main al dar destino a un bloque nuevo o al
    /// reiniciar el audio, así nada nace fuera del pánico pedido. @thread any @blocking rt
    [[nodiscard]] bool panicTarget() const noexcept
    {
        return (urgentPanic_ != nullptr && urgentPanic_->forced()) || panic_.load(std::memory_order_relaxed);
    }

    // Audio.
    void applyHostControls(const CompiledGraph& graph, const PreparedRecall& recall, bool panic) noexcept;
    DeviceBlock chunkView(const DeviceBlock& block, int offset, int length) noexcept;

    // Orden de destrucción: el committer (con el intercambio y los grafos que referencian todo lo demás) se destruye
    // primero; después los recursos estables y por último las instancias.
    std::map<std::uint32_t, Adopted> plugins_;
    std::vector<RetiredPlugin> retiredPlugins_;
    ControlPool<GainControlBlock> channelBlocks_; ///< por ChannelId
    ControlPool<GainControlBlock> sendBlocks_;    ///< por NodeId del Send
    ControlPool<PluginControlBlock>
        pluginBlocks_; ///< por número de adopción: otra instancia con el mismo id, otro bloque
    DelayLinePool bypassLines_;
    ControlPool<ChannelPanicBlock> panicBlocks_; ///< WS-050 (c): por NodeId del pre
    DelayLinePool panicLines_;                   ///< WS-050 (c): seco de la entrada de cada canal con cruce
    ControlPool<ChannelStageBlock> stageBlocks_; ///< WS-211: por ChannelId (ganancias de entrada y de salida)
    GraphMeters meters_;
    std::vector<GraphMeters::Ref> pendingMeters_;
    GraphCommitter committer_;

    GraphDescription description_; ///< última publicada, tal como llegó (sin los Sum de paso de plugins sin preparar)
    std::map<std::uint32_t, GainView> channelViews_;
    std::map<std::uint32_t, GainView> sendViews_;
    std::map<std::uint32_t, BypassView> bypassViews_;
    std::map<std::uint32_t, StageView> stageViews_; ///< WS-211: por ChannelId
    // --- WS-219 (ADR-0018): «Escuchar entrada» ---
    /// Canales en escucha (ChannelId, ordenados). Es la verdad de main: bind() la copia en el bloque de cruce de cada
    /// pre (también en uno que nace) y poda lo que ya no está en la descripción. Un vector: alternar un canal que ya
    /// estuvo en el conjunto reutiliza su capacidad (sin asignar).
    std::vector<std::uint32_t> inputListen_;
    /// InputListenKind por canal del último grafo publicado (sólo Dry y Silent; el resto, Unchanged) y del que bind()
    /// acaba de enlazar, que pasa a ser el publicado en published().
    std::map<std::uint32_t, InputListenKind> listenKinds_;
    std::map<std::uint32_t, InputListenKind> pendingListenKinds_;
    // --- fin WS-219 ---
    std::map<std::uint32_t, LatencyWait> latencyWaits_;
    MaintenanceClock clock_;
    std::chrono::milliseconds latencySettle_{kLatencySettleMs};
    bool shareSendLines_ = true;
    bool stageGains_ = true; ///< WS-211: AudioGraphOptions::stageGains
    RenderSpec spec_{48000.0, kDefaultCompileBlockSize, -1, -1};
    bool rendering_ = false;
    std::vector<StoppedRecallFailure> stoppedRecallFailures_; ///< WS-264 (a, H1) @thread main
    std::vector<PrepareChange> prepareChanges_;               ///< WS-268 @thread main
    std::uint64_t nextSerial_ = 0;
    std::uint64_t latencyRecompiles_ = 0;
    CommitResult lastLatencyCommit_;

    // main -> audio: botón de pánico (WS-050); el audio lo lee una vez por bloque.
    std::atomic<bool> panic_{false};
    // red/midi -> audio: pánico urgente (WS-179 c); inmutable tras construir, el audio lo lee una vez por bloque.
    std::shared_ptr<const UrgentPanic> urgentPanic_;
    // --- WS-211: medición de las etapas bajo demanda ---
    // main -> audio: encendida (por defecto no); el audio la lee una vez por bloque (relaxed: sólo decide si mide).
    std::atomic<bool> stageMeters_{false};
    // audio -> main: el audio midió las etapas en al menos un bloque desde que la vio encendida (release tras el
    // bloque; main lo lee con acquire antes de leer los medidores). La pone a false al verla apagada.
    std::atomic<bool> stageMetersLive_{false};
    // --- fin WS-211 ---

    // main -> audio: recall pendiente; audio -> main: recalls aplicados.
    std::atomic<PreparedRecall*> pendingRecall_{nullptr};
    audio_detail::SpscQueue<PreparedRecall*> retiredRecalls_{kRecallRetireQueueCapacity};

    // Sólo audio (main con el callback parado).
    CompiledGraph* markedIncoming_ = nullptr; ///< plan entrante cuyo fundido de entrada ya calculó markTransition()
    bool stageMetersSeen_ = false; ///< WS-211: medición de etapas que vio el bloque anterior (su flanco reinicia)
    std::vector<const float*> chunkInputs_;
    std::vector<float*> chunkOutputs_;
    std::atomic<std::uint64_t> oversizeBlocks_{0};
    std::atomic<std::uint64_t> transitionBlocks_{0};
    std::atomic<std::uint64_t> recallsApplied_{0};
    std::atomic<std::uint64_t> nonFiniteOutputs_{0};
    /// WS-112: recalls entregados con el callback en marcha y aún sin terminar su bloque. main suma al entregar (y
    /// resta el sustituido); el audio resta al acabar el bloque que lo aplicó.
    std::atomic<std::int64_t> recallsOutstanding_{0};
};
} // namespace backlinedsp::graph_detail
