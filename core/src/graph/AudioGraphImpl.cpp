// AudioGraph (WS-011 b): ADR-0006 §4-§5 y anexos A, B, G e I; ADR-0005 §5-§7.

#include "graph/AudioGraphImpl.h"

#include "graph/PlanExecutor.h"
#include "graph/Transition.h"

#include <algorithm>
#include <cassert>
#include <exception> // WS-264 (a, H1)
#include <utility>

namespace backlinedsp
{
namespace graph_detail
{
namespace
{
GainControlBlock* findChannelBlock(const CompiledGraph& graph, std::uint32_t channel) noexcept
{
    const auto& table = graph.channelControls;
    const auto it = std::lower_bound(table.begin(), table.end(), channel,
                                     [](const ChannelBinding& b, std::uint32_t key) { return b.channel < key; });
    return (it != table.end() && it->channel == channel) ? it->block : nullptr;
}

const PluginBinding* findPluginBinding(const CompiledGraph& graph, std::uint32_t plugin) noexcept
{
    const auto& table = graph.pluginControls;
    const auto it = std::lower_bound(table.begin(), table.end(), plugin,
                                     [](const PluginBinding& b, std::uint32_t key) { return b.plugin < key; });
    return (it != table.end() && it->plugin == plugin && it->block != nullptr) ? &*it : nullptr; // WS-050 (c)
}

// --- WS-056 ---
const SendBinding* findSendBinding(const CompiledGraph& graph, std::uint32_t send) noexcept
{
    const auto& table = graph.sendControls;
    const auto it = std::lower_bound(table.begin(), table.end(), send,
                                     [](const SendBinding& b, std::uint32_t key) { return b.send < key; });
    return (it != table.end() && it->send == send && it->block != nullptr) ? &*it : nullptr; // WS-050: con panicMute
}
// --- fin WS-056 ---

float bypassValue(bool bypass) noexcept
{
    return bypass ? 1.0f : 0.0f;
}

// --- WS-164 ---
/// Ganancia lineal que main publica para una vista de control: la de linearGain (silencio en el fondo, WS-186, y tope
/// de un control de host, WS-188) o, para un envío que sigue al fader (`combined`: su nivel + el del canal), el mismo
/// fondo con el tope de dos controles en serie (kMaxCombinedGainDb), lo que da un envío clásico post con los mismos
/// mandos. Sólo main: al publicar la palabra de control y al preparar un recall; el audio sigue su rampa como siempre.
float publishedGain(float gainDb, bool mute, bool combined) noexcept
{
    if (!combined)
        return linearGain(gainDb, mute);
    if (mute || !(gainDb > kSilentGainDb))
        return 0.0f;
    return static_cast<float>(std::pow(10.0, static_cast<double>(std::min(gainDb, kMaxCombinedGainDb)) / 20.0));
}
// --- fin WS-164 ---

// --- WS-050 ---
/// Con el callback parado (o un bloque que ningún grafo publicado ve aún): la rampa de un plugin pasa en el acto al
/// destino efectivo de su palabra con el pánico `panic` (WS-050 c: sólo si se oye con el pánico, boundPanicBypass).
void resetPluginRamp(PluginControlBlock& block, bool panic) noexcept
{
    const std::uint64_t word = block.word.load();
    const bool dry = panic && block.boundPanicBypass;
    block.seenSeq = ControlWord::seqOf(word);
    block.seenPanic = dry;
    block.mix.reset(effectiveBypass(ControlWord::valueOf(word), dry));
}

/// Igual para un envío: sólo los envíos a bus (boundPanicMute) siguen al pánico.
void resetSendRamp(GainControlBlock& block, bool panic) noexcept
{
    const std::uint64_t word = block.word.load();
    const bool muted = panic && block.boundPanicMute;
    block.seenSeq = ControlWord::seqOf(word);
    block.seenPanic = muted;
    block.ramp.reset(effectiveSendGain(ControlWord::valueOf(word), muted));
}

// --- fin WS-050 ---

// --- WS-211 (ADR-0017) ---
/// Paso del canal que lleva la ganancia de entrada: su entrada (PhysicalInput o la suma de un bus). WS-215 retiró la
/// ganancia de salida de la cadena, que iba en el pre.
constexpr NodeSpace kInputGainSpace = NodeSpace::ChannelInput;

/// Con el callback parado (o un bloque que ningún grafo publicado ve aún): la rampa de una ganancia de etapa pasa en el
/// acto al valor de su palabra.
void resetStageRamp(GainControlBlock& block) noexcept
{
    const std::uint64_t word = block.word.load();
    block.seenSeq = ControlWord::seqOf(word);
    block.ramp.reset(ControlWord::valueOf(word));
}
// --- fin WS-211 ---
} // namespace

std::size_t GraphMeters::readMeters(std::span<MeterReading> out)
{
    const std::size_t count = std::min(out.size(), refs_.size());
    const bool stage = stageData && stageData(); // WS-211: una vez por lectura
    for (std::size_t i = 0; i < count; ++i)
    {
        out[i].key = refs_[i].key;
        if (refs_[i].stage && !stage)
        {
            // WS-211: medición de etapas apagada (o aún sin un bloque medido): «sin dato», no silencio.
            out[i].peak = kMeterNoData;
            out[i].rms = kMeterNoData;
            continue;
        }
        if (refs_[i].lane == nullptr)
        {
            // WS-215: punto que compone main (ChannelInput de una entrada física): 0 aquí, el motor pone el valor.
            out[i].peak = 0.0f;
            out[i].rms = 0.0f;
            continue;
        }
        out[i].peak = refs_[i].lane->peak.exchange(0.0f, std::memory_order_relaxed);
        out[i].rms = refs_[i].lane->rms();
    }
    return count;
}

AudioGraphImpl::AudioGraphImpl(AudioGraphOptions options)
    : committer_(options.retireCapacity), clock_(std::move(options.clock)),
      latencySettle_(std::max(options.latencySettleMs, 0)), shareSendLines_(options.shareSendLines),
      urgentPanic_(std::move(options.urgentPanic)), // WS-179 (c)
      stageGains_(options.stageGains)               // WS-211
{
    if (!clock_)
        clock_ = [] { return std::chrono::steady_clock::now(); };
    CompileTarget target = committer_.target();
    target.shareSendLines = shareSendLines_;
    committer_.setTarget(target);
    committer_.setBinder(this);
    // WS-211: las lecturas de etapa traen dato si la medición está encendida y el audio ya midió un bloque con ella.
    meters_.stageData = [this]
    { return stageMeters_.load(std::memory_order_relaxed) && stageMetersLive_.load(std::memory_order_acquire); };
}

AudioGraphImpl::~AudioGraphImpl()
{
    // Callback parado: main es dueño de todo. Primero los recalls; los grafos caen con el committer.
    delete pendingRecall_.exchange(nullptr, std::memory_order_acq_rel);
    PreparedRecall* recall = nullptr;
    while (retiredRecalls_.tryPop(recall))
        delete recall;
    committer_.setBinder(nullptr);
}

// --- Tabla de plugins ----------------------------------------------------------------------------------------------

bool AudioGraphImpl::adoptPlugin(PluginId id, std::unique_ptr<PluginInstance> instance)
{
    if (instance == nullptr)
        return false;
    // Sin el ProcessSetup del llamante: el ancho del bus principal que declara el plugin (1 o 2) y su sidechain.
    const PluginDescription& d = instance->description();
    ProcessSetup setup;
    setup.sampleRate = spec_.sampleRate;
    setup.maxBlockSize = spec_.maxBlockSize;
    setup.numChannels = d.numInputs >= 1 ? std::min(d.numInputs, kLanesPerBuffer) : kLanesPerBuffer;
    setup.sidechainChannels = std::clamp(d.sidechainChannels, 0, kLanesPerBuffer);
    return adoptPlugin(id, std::move(instance), setup);
}

bool AudioGraphImpl::adoptPlugin(PluginId id, std::unique_ptr<PluginInstance> instance, const ProcessSetup& prepared)
{
    if (instance == nullptr || !id.isValid() || plugins_.count(id.value) != 0)
        return false;
    Adopted adopted;
    adopted.instance = std::move(instance);
    adopted.setup = prepared;
    adopted.serial = ++nextSerial_;
    plugins_.emplace(id.value, std::move(adopted));
    return true;
}

bool AudioGraphImpl::retirePlugin(PluginId id)
{
    const auto it = plugins_.find(id.value);
    if (it == plugins_.end())
        return false;
    for (const NodeDesc& node : description_.nodes)
        if (node.kind == NodeKind::Plugin && node.owner == id.value)
            return false; // sigue en la descripción vigente
    // El último grafo publicado ya no la usa: se destruye cuando liveGeneration() alcance su generación (ADR-0005 §6).
    retiredPlugins_.push_back({committer_.generation(), std::move(it->second)});
    plugins_.erase(it);
    latencyWaits_.erase(id.value);
    // WS-274 ronda 2 (H2 de la revisión): la vista de bypass se conserva con su secuencia y sólo vuelve a «sin bypass».
    // El bloque de la instancia que se adopte con este id nace con esa secuencia (bind) y el primer setPluginControl la
    // supera, así que ninguna palabra vieja de este id gana applyIfNewer: ni la de un plan pendiente, ni la de uno que
    // el audio ya tomó y que reconcileRecall() aplicará desde main al recogerlo (collectRetired), ni la del bloque en
    // curso. Antes se borraba y la secuencia de la nueva volvía a empezar de cero. Coste: unos bytes por id retirado.
    if (const auto view = bypassViews_.find(id.value); view != bypassViews_.end())
        view->second.bypass = false;
    std::erase_if(prepareChanges_, [id](const PrepareChange& change) { return change.plugin == id; }); // WS-268
    // WS-274 (D-6): un recall entregado y aún sin tomar por el audio (pendingRecall_) no debe llegar a otra instancia
    // con este mismo id: sus eventos se buscan por id de plugin (PlanExecutor). Su palabra de bypass ya no ganaría a la
    // de la nueva (la secuencia se conserva, arriba), pero se quita igual: el plan no lleva nada de un plugin que ya no
    // existe. Toda recreación pasa por aquí (adoptPlugin rechaza un id ocupado). En main: se saca el plan
    // del atómico, se le quitan los parámetros y el control de este plugin (vectores paralelos, conservando el orden
    // por plugin que exige eventsFor; sin asignar: sólo se borra y se encoge, y lo que se libera, se libera aquí) y se
    // devuelve. Mientras tanto el audio no ve ningún plan: como mucho, el recall llega un bloque más tarde. Si el audio
    // ya lo había tomado, se aplica en ese bloque al grafo vivo, que aún no tiene la instancia nueva (AudioHost retira
    // antes de publicar la descripción con ella). recallsOutstanding_ no cambia: el plan sigue en vuelo.
    if (PreparedRecall* pending = pendingRecall_.exchange(nullptr, std::memory_order_acq_rel))
    {
        RecallPlan& plan = *pending->plan;
        std::erase_if(plan.params, [id](const RecallPluginParams& params) { return params.plugin == id; });
        std::size_t kept = 0;
        for (std::size_t i = 0; i < plan.plugins.size(); ++i)
            if (plan.plugins[i].plugin != id)
            {
                plan.plugins[kept] = plan.plugins[i];
                pending->pluginWords[kept] = pending->pluginWords[i];
                ++kept;
            }
        plan.plugins.resize(kept);
        pending->pluginWords.resize(kept);
        // Sólo main publica planes (submitRecall) y main está aquí: el hueco sigue vacío (el audio sólo lo vacía).
        // Basta el store con release, que publica también lo editado para el exchange del audio.
        pendingRecall_.store(pending, std::memory_order_release);
    }
    return true;
}

PluginInstance* AudioGraphImpl::findPlugin(PluginId id)
{
    const auto it = plugins_.find(id.value);
    return it == plugins_.end() ? nullptr : it->second.instance.get();
}

std::vector<PluginSlot> AudioGraphImpl::slotTable() const
{
    std::vector<PluginSlot> table;
    table.reserve(plugins_.size());
    for (const auto& [id, adopted] : plugins_)
        if (adopted.prepared)
            table.push_back({PluginId{id}, adopted.instance.get(), adopted.setup.numChannels,
                             adopted.setup.sidechainChannels, adopted.serial});
    return table;
}

// --- Commit -------------------------------------------------------------------------------------------------------

CommitResult AudioGraphImpl::commit(const GraphDescription& description)
{
    return commitInternal(description);
}

CommitResult AudioGraphImpl::commitInternal(const GraphDescription& description)
{
    const std::vector<PluginSlot> table = slotTable();
    // Un plugin cuyo prepare() falló (p. ej. no acepta la tasa nueva) suena como Sum de paso con su mismo NodeId
    // (ADR-0006, anexo G, «Plugin que no se puede preparar con el formato nuevo»): la descripción vigente no cambia.
    // WS-268: el AudioHost lo avisa (takePrepareChanges()).
    bool rewrite = false;
    for (const NodeDesc& node : description.nodes)
        if (node.kind == NodeKind::Plugin)
            if (const auto it = plugins_.find(node.owner); it != plugins_.end() && !it->second.prepared)
                rewrite = true;
    CommitResult result;
    if (!rewrite)
        result = committer_.commit(description, table);
    else
    {
        GraphDescription passThrough = description;
        std::vector<NodeId> bypassed;
        for (NodeDesc& node : passThrough.nodes)
            if (node.kind == NodeKind::Plugin)
                if (const auto it = plugins_.find(node.owner); it != plugins_.end() && !it->second.prepared)
                {
                    node.kind = NodeKind::Sum;
                    node.owner = 0;
                    bypassed.push_back(node.id);
                }
        std::erase_if(passThrough.connections,
                      [&](const Connection& c)
                      {
                          return c.toPort == InputPort::Sidechain &&
                                 std::find(bypassed.begin(), bypassed.end(), c.to) != bypassed.end();
                      });
        result = committer_.commit(passThrough, table);
    }
    if (result.ok())
    {
        description_ = description;
        afterPublish();
    }
    return result;
}

void AudioGraphImpl::afterPublish()
{
    latencyWaits_.clear(); // las latencias asumidas son las de este commit
    if (!rendering_)
    {
        // Callback parado: se adopta en el acto (primer bloque con fundido) y lo retirado puede destruirse ya.
        committer_.exchange().adoptWhileStopped();
        markedIncoming_ = nullptr;
    }
}

const GraphDescription& AudioGraphImpl::description() const
{
    return description_;
}

CommitResult AudioGraphImpl::setCompileOptions(const GraphCompileOptions& options)
{
    const std::vector<PluginSlot> table = slotTable();
    CommitResult result = committer_.setCompileOptions(options, table);
    if (result.ok())
        afterPublish();
    return result;
}

GraphCompileOptions AudioGraphImpl::compileOptions() const
{
    return committer_.compileOptions();
}

// --- Recursos estables (CompileBinder) ---------------------------------------------------------------------------

void AudioGraphImpl::bind(CompiledGraph& graph, const GraphDescription& description)
{
    pendingMeters_.clear();
    graph.channelControls.clear();
    graph.pluginControls.clear();
    graph.sendControls.clear(); // WS-056
    std::vector<GraphMeters::Ref> pluginMeters;
    for (PlanStep& step : graph.steps)
    {
        switch (step.kind)
        {
        case NodeKind::ChannelTrim:
        {
            const std::uint32_t channel = step.owner;
            GainControlBlock* block =
                channelBlocks_.acquire(channel,
                                       [&](GainControlBlock& fresh)
                                       {
                                           const auto view = channelViews_.find(channel);
                                           publishGain(fresh, view != channelViews_.end() ? view->second : GainView{});
                                           fresh.seenSeq = ControlWord::seqOf(fresh.word.load());
                                           fresh.ramp.reset(ControlWord::valueOf(fresh.word.load()));
                                       });
            step.gain = block;
            graph.channelControls.push_back({channel, block});
            for (int lane = 0; lane < step.lanes; ++lane)
                pendingMeters_.push_back({MeterKey{MeterPoint::ChannelPost, channel, static_cast<std::uint16_t>(lane)},
                                          &block->meters[lane]});
            break;
        }
        case NodeKind::Send:
        {
            const std::uint32_t send = step.id.value; // WS-050: step.panicMute lo calcula el compilador (paso 4f)
            step.gain =
                sendBlocks_.acquire(send,
                                    [&](GainControlBlock& fresh)
                                    {
                                        const auto view = sendViews_.find(send);
                                        publishGain(fresh, view != sendViews_.end() ? view->second : GainView{});
                                        fresh.boundPanicMute = step.panicMute; // WS-050: nace ya en su destino
                                        resetSendRamp(fresh, panicTarget());   // WS-179 (c): también el pedido
                                    });
            step.gain->boundPanicMute = step.panicMute; // WS-050
            // WS-056: el recall resuelve los envíos por id; WS-050: y no abre uno silenciado por el pánico
            graph.sendControls.push_back({send, step.gain, step.panicMute});
            break;
        }
        case NodeKind::Plugin:
        {
            // Clave = número de adopción: si el mismo PluginId se retira y se adopta otra instancia, el bloque viejo
            // (bypass, rampa, "procesó") no pasa a la nueva, aunque algún grafo vivo aún lo use.
            const std::uint32_t plugin = step.owner;
            const auto adopted = plugins_.find(plugin);
            const std::uint64_t serial = adopted != plugins_.end() ? adopted->second.serial : 0;
            PluginControlBlock* block = pluginBlocks_.acquire(
                serial,
                [&](PluginControlBlock& fresh)
                {
                    const auto view = bypassViews_.find(plugin);
                    fresh.boundPanicBypass = step.panicBypass; // WS-050 (c)
                    publishBypass(fresh, view != bypassViews_.end() ? view->second : BypassView{});
                    resetPluginRamp(fresh, panicTarget()); // WS-050: nace en su destino (WS-179 c: también el pedido)
                    fresh.processed.store(adopted != plugins_.end() && adopted->second.dirty,
                                          std::memory_order_relaxed);
                });
            block->boundPanicBypass = step.panicBypass; // WS-050 (c)
            step.plugin = block;
            graph.pluginControls.push_back({plugin, block, step.panicBypass});
            if (step.latency > 0)
                step.bypassLine = bypassLines_.acquireDelayLine({step.id, step.id, InputPort::Main, step.identity},
                                                                step.lanes, step.latency + graph.maxBlock);
            for (int lane = 0; lane < step.lanes; ++lane)
                pluginMeters.push_back({MeterKey{MeterPoint::PluginOutput, plugin, static_cast<std::uint16_t>(lane)},
                                        &block->meters[lane]});
            break;
        }
        case NodeKind::PhysicalInput:
        case NodeKind::PhysicalOutput:
        case NodeKind::Sum:
            break;
        }
    }
    // --- WS-050 (c): pánico en la entrada del canal ---
    // Cada pre con cruce enlaza su rampa estable (nace en el destino del pánico vigente) y, si su seco suena, la línea
    // de su entrada: clave (entrada, pre, identidad local de la entrada), capacidad para el retardo de este plan. Si el
    // PDC del canal creció, aquí sale otra línea mayor (la vieja sigue viva para el grafo que aún la use y la nueva
    // hereda su historial en la transición): el callback nunca redimensiona.
    // WS-219 (ADR-0018): cada bloque toma el interruptor de «Escuchar entrada» del conjunto de main (uno que nace,
    // antes de darle destino: nace en seco si su canal escucha) y se anota qué suena al escuchar ese canal en este
    // plan.
    pruneInputListen(description);
    pendingListenKinds_.clear();
    for (PlanStep& step : graph.steps)
    {
        if (!step.panicCross)
            continue;
        const std::uint32_t channel = nodeNumber(step.id); // el pre: makeNodeId(ChannelPre, canal)
        const bool listen = listening(channel);            // WS-219
        step.panicBlock = panicBlocks_.acquire(step.id.value,
                                               [&](ChannelPanicBlock& fresh)
                                               {
                                                   fresh.inputListen.store(listen, std::memory_order_relaxed);
                                                   fresh.reset(panicTarget()); // WS-179 (c); WS-219
                                               });
        // WS-219: un bloque reutilizado (también uno que se retiraba) sigue al conjunto de main; con el callback en
        // marcha el audio lo ve en su próximo bloque y cruza con la rampa; parado, pasa en el acto.
        if (step.panicBlock->inputListen.exchange(listen, std::memory_order_relaxed) != listen && !rendering_)
            step.panicBlock->reset(panicTarget());
        pendingListenKinds_[channel] = step.panicSource != kNoIndex ? InputListenKind::Dry : InputListenKind::Silent;
        if (step.panicSource == kNoIndex)
            continue;
        PlanStep& source = graph.steps[step.panicSource];
        source.panicLine = panicLines_.acquireDelayLine({source.id, step.id, InputPort::Main, source.identity},
                                                        source.lanes, step.panicDelay + graph.maxBlock);
    }
    // --- fin WS-050 (c) ---
    // --- WS-211 (ADR-0017): ganancia de entrada ---
    // Todo canal del plan enlaza su bloque estable (por ChannelId) en el paso de su entrada, valga lo que valga la
    // ganancia: moverla nunca recompila y un grafo nuevo hereda la rampa en curso. Un bloque nuevo nace con el valor de
    // la vista de main (0 dB si nadie la movió), sin rampa. WS-215: el pre ya no enlaza nada (se retiró la ganancia de
    // salida de la cadena y su medidor).
    std::vector<GraphMeters::Ref> inputMeters;
    graph.stageControls.clear();
    for (PlanStep& step : graph.steps)
    {
        if (!stageGains_ || nodeSpace(step.id) != kInputGainSpace)
            continue;
        const std::uint32_t channel = nodeNumber(step.id);
        ChannelStageBlock* block = stageBlocks_.acquire(channel,
                                                        [&](ChannelStageBlock& fresh)
                                                        {
                                                            const auto view = stageViews_.find(channel);
                                                            const StageView v =
                                                                view != stageViews_.end() ? view->second : StageView{};
                                                            publishStage(fresh.input, v.input);
                                                            resetStageRamp(fresh.input);
                                                        });
        GainControlBlock& gain = block->input;
        step.stageGain = static_cast<std::uint32_t>(graph.stageControls.size());
        graph.stageControls.push_back(&gain);
        // Plan B de ADR-0017 (el render del anexo F subía más de un 5 % con los medidores por canal en el audio): el
        // ChannelInput de una entrada física lo calcula main (medidor de la entrada física × ganancia, AudioHost); el
        // audio sólo mide el de las entradas que son una suma (buses y canales sin entradas). WS-215: el punto de una
        // entrada física se publica igual, sin carril (sale con 0 o «sin dato»), para que el motor sepa qué canales
        // procesa el grafo y si la medición tiene dato (antes lo sabía por el medidor de la salida de la cadena).
        const bool composed = step.kind == NodeKind::PhysicalInput;
        for (int lane = 0; lane < step.lanes && lane < kLanesPerBuffer; ++lane)
            inputMeters.push_back({MeterKey{kMeterPointChannelInput, channel, static_cast<std::uint16_t>(lane)},
                                   composed ? nullptr : &gain.meters[lane], true});
    }
    // QA N3: validación al construir el plan (main), no por bloque en el audio. Por construcción no falla; si algún día
    // falla, esos pasos se quedan sin ganancia de etapa en lugar de leer fuera de `stageControls`.
    if (!stageIndicesValid(graph))
    {
        assert(false && "PlanStep::stageGain fuera de CompiledGraph::stageControls");
        clearInvalidStageIndices(graph); // camino de Release (el assert no existe): QA H7
    }
    // --- fin WS-211 ---
    std::stable_sort(graph.channelControls.begin(), graph.channelControls.end(),
                     [](const ChannelBinding& a, const ChannelBinding& b) { return a.channel < b.channel; });
    std::stable_sort(graph.pluginControls.begin(), graph.pluginControls.end(),
                     [](const PluginBinding& a, const PluginBinding& b) { return a.plugin < b.plugin; });
    std::stable_sort(graph.sendControls.begin(), graph.sendControls.end(), // WS-056
                     [](const SendBinding& a, const SendBinding& b) { return a.send < b.send; });
    const auto byKey = [](const GraphMeters::Ref& a, const GraphMeters::Ref& b)
    { return a.key.owner != b.key.owner ? a.key.owner < b.key.owner : a.key.lane < b.key.lane; };
    std::stable_sort(pendingMeters_.begin(), pendingMeters_.end(), byKey);
    std::stable_sort(pluginMeters.begin(), pluginMeters.end(), byKey);
    pendingMeters_.insert(pendingMeters_.end(), pluginMeters.begin(), pluginMeters.end());
    // WS-211: los puntos nuevos al final (los índices de ChannelPost y PluginOutput no cambian).
    std::stable_sort(inputMeters.begin(), inputMeters.end(), byKey);
    pendingMeters_.insert(pendingMeters_.end(), inputMeters.begin(), inputMeters.end());
}

void AudioGraphImpl::published(std::uint64_t generation)
{
    channelBlocks_.published(generation);
    sendBlocks_.published(generation);
    pluginBlocks_.published(generation);
    bypassLines_.markPublished(generation);
    panicBlocks_.published(generation);    // WS-050 (c)
    panicLines_.markPublished(generation); // WS-050 (c)
    stageBlocks_.published(generation);    // WS-211
    meters_.refs_.swap(pendingMeters_);
    pendingMeters_.clear();
    listenKinds_.swap(pendingListenKinds_); // WS-219
    pendingListenKinds_.clear();
}

// --- Controles ----------------------------------------------------------------------------------------------------

void AudioGraphImpl::publishGain(GainControlBlock& block, const GainView& view)
{
    const float value = publishedGain(view.gainDb, view.mute, view.combined); // WS-164
    block.word.store(ControlWord::pack(view.seq, value));
    if (!rendering_)
    {
        // Callback parado: el valor se aplica en el acto, sin rampa (WS-050: un envío a bus, con el pánico, en 0).
        block.seenSeq = view.seq;
        const bool muted = block.boundPanicMute && panicTarget(); // WS-179 (c): también el pedido
        block.seenPanic = muted;
        block.ramp.reset(effectiveSendGain(value, muted));
    }
}

void AudioGraphImpl::publishBypass(PluginControlBlock& block, const BypassView& view)
{
    const float value = bypassValue(view.bypass);
    block.word.store(ControlWord::pack(view.seq, value));
    if (!rendering_)
        resetPluginRamp(block, panicTarget()); // WS-050: destino efectivo (WS-179 c: también el pedido)
}

// --- WS-211 (ADR-0017) ---
void AudioGraphImpl::publishStage(GainControlBlock& block, const GainView& view)
{
    // La ganancia lineal (10^(dB/20), saturada a [−24, +12] dB; 0 dB = 1 exacto) se calcula aquí, en main: el audio
    // sólo sigue la rampa de host hacia ella.
    const float value = stageLinearGain(view.gainDb);
    block.word.store(ControlWord::pack(view.seq, value));
    if (!rendering_)
    {
        // Callback parado: el valor se aplica en el acto, sin rampa.
        block.seenSeq = view.seq;
        block.ramp.reset(value);
    }
}

void AudioGraphImpl::setChannelStageControl(const ChannelStageControl& control)
{
    // Con su secuencia: un valor que no cambia no se vuelve a publicar y su rampa (si está en una) sigue igual. Valores
    // no válidos (QA H10): NaN se rechaza (la ganancia se queda como estaba) y lo que sale de [−24, +12] dB, ±inf
    // incluido, se satura al extremo; así la vista de main y controls() nunca guardan un valor que no suena.
    float gainDb = control.inputGainDb;
    if (std::isnan(gainDb))
        return;
    gainDb = std::clamp(gainDb, kStageGainMinDb, kStageGainMaxDb);
    GainView& gain = stageViews_[control.channel.value].input;
    if (gain.gainDb == gainDb)
        return;
    gain.gainDb = gainDb;
    ++gain.seq;
    if (ChannelStageBlock* block = stageBlocks_.find(control.channel.value))
        publishStage(block->input, gain);
}
// --- fin WS-211 ---

void AudioGraphImpl::setChannelControl(const ChannelControl& control)
{
    GainView& view = channelViews_[control.channel.value];
    view.gainDb = control.gainDb;
    view.mute = control.mute;
    ++view.seq;
    if (GainControlBlock* block = channelBlocks_.find(control.channel.value))
        publishGain(*block, view);
}

PluginControlBlock* AudioGraphImpl::pluginBlockFor(std::uint32_t plugin) const noexcept
{
    const auto it = plugins_.find(plugin);
    return it == plugins_.end() ? nullptr : pluginBlocks_.find(it->second.serial);
}

void AudioGraphImpl::setPluginControl(const PluginControl& control)
{
    BypassView& view = bypassViews_[control.plugin.value];
    view.bypass = control.bypass;
    ++view.seq;
    if (PluginControlBlock* block = pluginBlockFor(control.plugin.value))
        publishBypass(*block, view);
}

void AudioGraphImpl::setSendControl(const SendControl& control)
{
    GainView& view = sendViews_[control.send.value];
    view.gainDb = control.gainDb;
    view.mute = control.mute;
    view.combined = control.followsChannel; // WS-164
    ++view.seq;
    if (GainControlBlock* block = sendBlocks_.find(control.send.value))
        publishGain(*block, view);
}

HostControls AudioGraphImpl::controls() const
{
    HostControls result;
    for (const NodeDesc& node : description_.nodes)
    {
        if (nodeSpace(node.id) == NodeSpace::ChannelInput) // WS-211: una etapa por canal descrito
        {
            const auto view = stageViews_.find(nodeNumber(node.id));
            const StageView v = view != stageViews_.end() ? view->second : StageView{};
            result.stages.push_back({ChannelId{nodeNumber(node.id)}, v.input.gainDb});
        }
        switch (node.kind)
        {
        case NodeKind::ChannelTrim:
        {
            const auto view = channelViews_.find(node.owner);
            const GainView v = view != channelViews_.end() ? view->second : GainView{};
            result.channels.push_back({ChannelId{node.owner}, v.gainDb, v.mute});
            break;
        }
        case NodeKind::Plugin:
        {
            const auto view = bypassViews_.find(node.owner);
            result.plugins.push_back({PluginId{node.owner}, view != bypassViews_.end() && view->second.bypass});
            break;
        }
        case NodeKind::Send:
        {
            const auto view = sendViews_.find(node.id.value);
            const GainView v = view != sendViews_.end() ? view->second : GainView{};
            result.sends.push_back({node.id, v.gainDb, v.mute, v.combined});
            break;
        }
        default:
            break;
        }
    }
    std::sort(result.channels.begin(), result.channels.end(),
              [](const ChannelControl& a, const ChannelControl& b) { return a.channel < b.channel; });
    std::sort(result.plugins.begin(), result.plugins.end(),
              [](const PluginControl& a, const PluginControl& b) { return a.plugin < b.plugin; });
    std::sort(result.sends.begin(), result.sends.end(),
              [](const SendControl& a, const SendControl& b) { return a.send < b.send; });
    std::sort(result.stages.begin(), result.stages.end(), // WS-211
              [](const ChannelStageControl& a, const ChannelStageControl& b) { return a.channel < b.channel; });
    return result;
}

// --- Recall -------------------------------------------------------------------------------------------------------

void AudioGraphImpl::submitRecall(std::unique_ptr<RecallPlan> plan)
{
    if (plan == nullptr)
        return;
    std::stable_sort(plan->params.begin(), plan->params.end(),
                     [](const RecallPluginParams& a, const RecallPluginParams& b) { return a.plugin < b.plugin; });
    auto prepared = std::make_unique<PreparedRecall>();
    prepared->channelWords.reserve(plan->channels.size());
    prepared->pluginWords.reserve(plan->plugins.size());
    // La vista de main refleja el recall desde ya; cada valor lleva una secuencia nueva para que un control movido
    // después de este recall le gane y uno anterior pierda (ControlWord::applyIfNewer).
    for (const ChannelControl& c : plan->channels)
    {
        GainView& view = channelViews_[c.channel.value];
        view.gainDb = c.gainDb;
        view.mute = c.mute;
        ++view.seq;
        prepared->channelWords.push_back(ControlWord::pack(view.seq, linearGain(view.gainDb, view.mute)));
    }
    for (const PluginControl& p : plan->plugins)
    {
        BypassView& view = bypassViews_[p.plugin.value];
        view.bypass = p.bypass;
        ++view.seq;
        prepared->pluginWords.push_back(ControlWord::pack(view.seq, bypassValue(view.bypass)));
    }
    // --- WS-056: niveles de envío, igual que los canales ---
    prepared->sendWords.reserve(plan->sends.size());
    for (const SendControl& c : plan->sends)
    {
        GainView& view = sendViews_[c.send.value];
        view.gainDb = c.gainDb;
        view.mute = c.mute;
        view.combined = c.followsChannel; // WS-164
        ++view.seq;
        prepared->sendWords.push_back(
            ControlWord::pack(view.seq, publishedGain(view.gainDb, view.mute, view.combined)));
    }
    // --- fin WS-056 ---
    prepared->plan = std::move(plan);
    if (!rendering_)
    {
        applyRecallStopped(*prepared);
        return;
    }
    // Un recall pendiente que el audio no llegó a tomar lo destruye main: el audio nunca lo vio. Sus parámetros se
    // pierden (lo sustituye el nuevo, AudioGraph.h); sus controles de host ya están en la vista de main y se publican
    // aquí para que el audio no se quede con valores que la vista ya no tiene.
    recallsOutstanding_.fetch_add(1, std::memory_order_acq_rel); // WS-112: antes de que el audio pueda verlo
    std::unique_ptr<PreparedRecall> superseded(pendingRecall_.exchange(prepared.release(), std::memory_order_acq_rel));
    if (superseded != nullptr)
    {
        recallsOutstanding_.fetch_sub(1, std::memory_order_acq_rel); // el sustituido nunca llegará al audio
        reconcileRecall(*superseded);
    }
}

void AudioGraphImpl::applyRecallStopped(const PreparedRecall& recall)
{
    const RecallPlan& plan = *recall.plan;
    for (std::size_t i = 0; i < plan.channels.size(); ++i)
        if (GainControlBlock* block = channelBlocks_.find(plan.channels[i].channel.value))
        {
            block->word.store(recall.channelWords[i]);
            block->seenSeq = ControlWord::seqOf(recall.channelWords[i]);
            block->ramp.reset(ControlWord::valueOf(recall.channelWords[i]));
        }
    const bool panic = panicTarget(); // WS-050: el recall se aplica "por debajo" (WS-179 c: también el pedido)
    for (std::size_t i = 0; i < plan.plugins.size(); ++i)
        if (PluginControlBlock* block = pluginBlockFor(plan.plugins[i].plugin.value))
        {
            block->word.store(recall.pluginWords[i]);
            resetPluginRamp(*block, panic);
        }
    for (std::size_t i = 0; i < plan.sends.size(); ++i) // WS-056
        if (GainControlBlock* block = sendBlocks_.find(plan.sends[i].send.value))
        {
            block->word.store(recall.sendWords[i]);
            resetSendRamp(*block, panic);
        }
    // WS-264 (a, ronda 2, H1): con el grafo parado el plan se aplica aquí, en main, y setValue es código del plugin. Un
    // try por evento: lo que lance no corta el resto del plan; el primer fallo de cada plugin queda para que AudioHost
    // avise (takeStoppedRecallFailures). No es el hilo de audio: éste nunca llega aquí (submitRecall con !rendering_).
    for (const RecallPluginParams& params : plan.params)
        if (PluginInstance* instance = findPlugin(params.plugin))
        {
            bool failed = false;
            const auto noteFailure = [&](const char* what)
            {
                if (!failed)
                    stoppedRecallFailures_.push_back({params.plugin, what});
                failed = true;
            };
            for (const ParamEvent& event : params.events)
            {
                try
                {
                    instance->parameters().setValue(event.index, event.value, ChangeSource::Snapshot);
                }
                catch (const std::exception& error)
                {
                    noteFailure(error.what());
                }
                catch (...)
                {
                    noteFailure("excepción desconocida");
                }
            }
        }
}

// WS-271 (punto 5): `prepareChanges_` no lleva candado porque sólo lo tocan prepareToRender(), retirePlugin() y esto, y
// los tres corren en el hilo de mensajes de JUCE (main): AudioHost::pump() lo recoge justo después de pumpDevice(). Ver
// prepareToRender() para quién llega ahí fuera de una orden.
std::vector<AudioGraphImpl::PrepareChange> AudioGraphImpl::takePrepareChanges() // WS-268
{
    return std::exchange(prepareChanges_, {});
}

std::vector<AudioGraphImpl::StoppedRecallFailure> AudioGraphImpl::takeStoppedRecallFailures()
{
    return std::exchange(stoppedRecallFailures_, {});
}

void AudioGraphImpl::reconcileRecall(const PreparedRecall& recall) noexcept
{
    // El audio sólo resuelve los ids en las tablas del grafo vivo: un control cuyo bloque aún no estaba en él (canal o
    // plugin de un grafo pendiente o escenificado) o que el audio no llegó a ver (recall sustituido) se publica desde
    // main con la misma secuencia y CAS. Si ya se aplicó, o main publicó después un valor más nuevo, no hace nada.
    const RecallPlan& plan = *recall.plan;
    for (std::size_t i = 0; i < plan.channels.size(); ++i)
        if (GainControlBlock* block = channelBlocks_.find(plan.channels[i].channel.value))
            block->word.applyIfNewer(recall.channelWords[i]);
    for (std::size_t i = 0; i < plan.plugins.size(); ++i)
        if (PluginControlBlock* block = pluginBlockFor(plan.plugins[i].plugin.value))
            block->word.applyIfNewer(recall.pluginWords[i]);
    for (std::size_t i = 0; i < plan.sends.size(); ++i) // WS-056
        if (GainControlBlock* block = sendBlocks_.find(plan.sends[i].send.value))
            block->word.applyIfNewer(recall.sendWords[i]);
}

void AudioGraphImpl::applyHostControls(const CompiledGraph& graph, const PreparedRecall& recall, bool panic) noexcept
{
    // WS-050: con el pánico la palabra y su secuencia cambian igual, pero la rampa de los plugins y de los envíos a bus
    // sigue en el destino del pánico (seco y 0); el valor del recall suena al salir (syncControlWithPanic).
    const RecallPlan& plan = *recall.plan;
    for (std::size_t i = 0; i < plan.channels.size(); ++i)
        if (GainControlBlock* block = findChannelBlock(graph, plan.channels[i].channel.value))
        {
            const std::uint64_t word = recall.channelWords[i];
            if (block->word.applyIfNewer(word))
            {
                block->seenSeq = ControlWord::seqOf(word);
                block->ramp.retarget(ControlWord::valueOf(word), graph.controlRampSamples);
            }
        }
    for (std::size_t i = 0; i < plan.plugins.size(); ++i)
        if (const PluginBinding* binding = findPluginBinding(graph, plan.plugins[i].plugin.value))
        {
            PluginControlBlock* block = binding->block;
            const std::uint64_t word = recall.pluginWords[i];
            if (block->word.applyIfNewer(word))
            {
                block->seenSeq = ControlWord::seqOf(word);
                if (!(panic && binding->panicBypass)) // WS-050 (c): detrás de un cruce se aplica ya, sin oírse
                    block->mix.retarget(ControlWord::valueOf(word), graph.controlRampSamples);
            }
        }
    // --- WS-056: envíos (tabla ordenada del plan vivo, búsqueda binaria: sin asignar) ---
    for (std::size_t i = 0; i < plan.sends.size(); ++i)
        if (const SendBinding* binding = findSendBinding(graph, plan.sends[i].send.value))
        {
            GainControlBlock* block = binding->block;
            const std::uint64_t word = recall.sendWords[i];
            if (block->word.applyIfNewer(word))
            {
                block->seenSeq = ControlWord::seqOf(word);
                if (!(panic && binding->panicMute))
                    block->ramp.retarget(ControlWord::valueOf(word), graph.controlRampSamples);
            }
        }
    // --- fin WS-056 ---
}

// --- Render (audio) -----------------------------------------------------------------------------------------------

DeviceBlock AudioGraphImpl::chunkView(const DeviceBlock& block, int offset, int length) noexcept
{
    const int inputs = std::min(block.numInputs, static_cast<int>(chunkInputs_.size()));
    const int outputs = std::min(block.numOutputs, static_cast<int>(chunkOutputs_.size()));
    for (int c = 0; c < inputs; ++c)
    {
        const float* in = block.inputs != nullptr ? block.inputs[c] : nullptr;
        chunkInputs_[static_cast<std::size_t>(c)] = in != nullptr ? in + offset : nullptr;
    }
    for (int c = 0; c < outputs; ++c)
    {
        float* out = block.outputs != nullptr ? block.outputs[c] : nullptr;
        chunkOutputs_[static_cast<std::size_t>(c)] = out != nullptr ? out + offset : nullptr;
    }
    return {chunkInputs_.data(), inputs, chunkOutputs_.data(), outputs, length, block.blockIndex, block.hostTimeNs};
}

void AudioGraphImpl::render(const DeviceBlock& block) noexcept
{
    const GraphFrame frame = committer_.exchange().acquire();
    CompiledGraph* graph = frame.live;
    if (graph == nullptr || block.numSamples <= 0)
        return; // las salidas del driver ya llegan a cero

    // RecallPlan del bloque (ADR-0005 §7): sólo si cabe en la cola de retirados, para devolverlo a main al terminar.
    PreparedRecall* recall = nullptr;
    if (retiredRecalls_.sizeApprox() < retiredRecalls_.capacity())
        recall = pendingRecall_.exchange(nullptr, std::memory_order_acq_rel);

    // Fundidos de K = frame.fadeBlocks bloques (fundido mínimo de 64 muestras, ADR-0006 anexo I punto 5). La rampa
    // cubre K veces el bloque actual y este bloque es el tramo frame.fadeBlock: con bloques iguales es una sola recta
    // de K * N muestras; si el driver cambia de tamaño a mitad, cada tramo sigue empalmando con el anterior.
    FadePhase phase = FadePhase::None;
    if (frame.incoming != nullptr)
    {
        if (frame.fadeBlock == 0)
        {
            markTransition(*graph, *frame.incoming); // sólo en el primer bloque k del fundido de salida
            markedIncoming_ = frame.incoming;
            transitionBlocks_.fetch_add(1, std::memory_order_relaxed);
        }
        phase = FadePhase::Out;
    }
    else if (frame.fadingIn)
    {
        if (frame.firstBlock)
        {
            if (markedIncoming_ != graph)
                markInitial(*graph); // arranque o adoptWhileStopped(): no hubo bloque de escenificación
            markedIncoming_ = nullptr;
        }
        phase = FadePhase::In;
    }
    // WS-179 (c): una petición urgente (red o pedal MIDI) que main aún no confirmó suena como el pánico (panicTarget).
    const bool panic = panicTarget(); // WS-050: una lectura por bloque
    if (recall != nullptr)
    {
        applyHostControls(*graph, *recall, panic);
        recallsApplied_.fetch_add(1, std::memory_order_relaxed);
    }

    RenderContext context;
    context.phase = phase;
    context.panic = panic;
    // --- WS-211: medición de las etapas bajo demanda, una lectura relajada por bloque. En su flanco de subida los
    // medidores de etapa empiezan de cero; apagada, se anuncia a main que no hay dato antes de procesar.
    const bool stageMeters = stageMeters_.load(std::memory_order_relaxed);
    if (!stageMeters)
        stageMetersLive_.store(false, std::memory_order_relaxed);
    context.stageMeters = stageMeters;
    context.stageMetersRestart = stageMeters && !stageMetersSeen_;
    stageMetersSeen_ = stageMeters;
    // --- fin WS-211 ---
    const int fadeBlocks = static_cast<int>(std::max<std::uint32_t>(frame.fadeBlocks, 1));
    const int fadeBlock = static_cast<int>(std::min<std::uint32_t>(frame.fadeBlock, frame.fadeBlocks - 1));
    context.fadeLength = fadeBlocks * block.numSamples;
    const int fadeBase = fadeBlock * block.numSamples;
    context.fadeOffset = fadeBase;
    context.recall = recall != nullptr ? recall->plan.get() : nullptr;
    std::uint32_t sanitized = 0;
    if (block.numSamples <= graph->maxBlock)
    {
        context.meterAlpha = meterAlphaFor(block.numSamples, graph->sampleRate);
        sanitized += runPlan(*graph, block, block.numSamples, context);
    }
    else
    {
        // Driver fuera de contrato: trozos de maxBlock con el fundido repartido en todo el bloque (anexo G).
        oversizeBlocks_.fetch_add(1, std::memory_order_relaxed);
        for (int offset = 0; offset < block.numSamples; offset += graph->maxBlock)
        {
            const int length = std::min(graph->maxBlock, block.numSamples - offset);
            context.fadeOffset = fadeBase + offset;
            context.meterAlpha = meterAlphaFor(length, graph->sampleRate);
            sanitized += runPlan(*graph, chunkView(block, offset, length), length, context);
            context.recall = nullptr;           // los eventos del recall van una sola vez, al inicio del bloque
            context.stageMetersRestart = false; // WS-211: el reinicio de los medidores de etapa, sólo en el primero
        }
    }
    if (sanitized != 0)
        nonFiniteOutputs_.fetch_add(sanitized, std::memory_order_relaxed);
    if (stageMeters) // WS-211: ya hay un bloque medido con la medición encendida (release: main lee después)
        stageMetersLive_.store(true, std::memory_order_release);
    // Último bloque del fundido de salida: el vivo ya escribió su último bloque en las líneas de toma viejas; las que
    // crecieron en el entrante heredan ahora su historial (markTransition, paso 4), antes de que el entrante escriba.
    if (frame.incoming != nullptr && frame.fadeBlock + 1 >= frame.fadeBlocks)
        copyTapHistory(*frame.incoming);
    if (recall != nullptr)
    {
        // WS-112: los plugins ya publicaron los valores del recall en su caché: main puede compararse con ella.
        recallsOutstanding_.fetch_sub(1, std::memory_order_release);
        const bool pushed = retiredRecalls_.tryPush(recall); // hueco comprobado al tomarlo: sólo el audio empuja
        (void)pushed;
    }
}

// --- Ciclo de vida del dispositivo --------------------------------------------------------------------------------

void AudioGraphImpl::resetAudioState()
{
    // Callback parado: no hay audio que conservar (ADR-0006 anexo B).
    committer_.delayLines().silence();
    bypassLines_.silence();
    panicLines_.silence(); // WS-050 (c)
    const auto resetGain = [](std::uint64_t, GainControlBlock& block)
    {
        const std::uint64_t word = block.word.load();
        block.seenSeq = ControlWord::seqOf(word);
        block.ramp.reset(ControlWord::valueOf(word));
        for (MeterLane& lane : block.meters)
            lane.reset();
    };
    channelBlocks_.forEach(resetGain);
    const bool panic = panicTarget(); // WS-050: sobrevive al reinicio (WS-179 c: y el pedido nace ya cruzado)
    sendBlocks_.forEach(
        [&](std::uint64_t key, GainControlBlock& block)
        {
            resetGain(key, block);
            resetSendRamp(block, panic);
        });
    pluginBlocks_.forEach(
        [panic](std::uint64_t, PluginControlBlock& block)
        {
            resetPluginRamp(block, panic);
            block.processed.store(false, std::memory_order_relaxed);
            for (MeterLane& lane : block.meters)
                lane.reset();
        });
    panicBlocks_.forEach([panic](std::uint64_t, ChannelPanicBlock& block) { block.reset(panic); }); // WS-050 (c)
    stageBlocks_.forEach( // WS-211: la ganancia de entrada en su valor, sin rampa, y medidores a cero
        [&](std::uint64_t key, ChannelStageBlock& block) { resetGain(key, block.input); });
    stageMetersSeen_ = false; // WS-211: el primer bloque medido tras el reinicio empieza de cero
    stageMetersLive_.store(false, std::memory_order_relaxed);
    markedIncoming_ = nullptr;
}

// WS-271 (punto 5). Invariante de hilo: siempre en main, con el callback parado. Fuera de una orden sólo llegan aquí
// dos juce::Timer del hilo de mensajes: el de EngineRunner (Engine::pump() -> AudioHost::pump: apertura o reapertura
// del dispositivo en attachEngine()) y el de JuceAudioEngine (el reintento tras perder el dispositivo, fuera de pump();
// sus cambios se recogen en la vuelta siguiente). El hilo de dispositivos (WS-060 b) nunca llega:
// AudioHost::dispatchOpen() suelta antes el renderer (detachEngine()), así que su open()/close() no prepara ni libera
// el grafo. Por eso `prepareChanges_` no lleva candado.
void AudioGraphImpl::prepareToRender(const RenderSpec& spec)
{
    rendering_ = false;
    spec_ = spec;
    // Re-prepare con calentamiento (lo hace prepare() de cada instancia) y el mismo ancho y sidechain.
    for (auto& [id, adopted] : plugins_)
    {
        // WS-268 (D3): release() también es código del plugin; esto puede correr fuera de Engine::pump() (el reintento
        // tras perder el dispositivo de JuceAudioEngine): lo que lance se contiene y se sigue con prepare().
        try
        {
            adopted.instance->release();
        }
        catch (...)
        {
        }
        ProcessSetup setup = adopted.setup;
        setup.sampleRate = spec.sampleRate;
        setup.maxBlockSize = spec.maxBlockSize;
        // WS-264 (a, ronda 2; hallazgo 1 de QA): prepare() es código del plugin y esto corre en main (AudioRenderer:
        // callback parado). Si lanza, el mismo trato que si devuelve false: suena como Sum de paso (commitInternal).
        const bool wasPrepared = adopted.prepared;
        std::string thrown;
        try
        {
            adopted.prepared = adopted.instance->prepare(setup);
        }
        catch (const std::exception& error)
        {
            adopted.prepared = false;
            thrown = error.what();
        }
        catch (...)
        {
            adopted.prepared = false;
            thrown = "excepción desconocida";
        }
        adopted.setup = setup;
        adopted.dirty = false;
        // WS-268: el fallo (cada vez) y la recuperación, para que AudioHost los avise y los publique.
        if (!adopted.prepared)
            prepareChanges_.push_back({PluginId{id}, false, std::move(thrown), setup});
        else if (!wasPrepared)
            prepareChanges_.push_back({PluginId{id}, true, {}, setup});
    }
    committer_.setTarget({spec.maxBlockSize, spec.numInputs, spec.numOutputs, spec.sampleRate, shareSendLines_});
    // Fundido mínimo de 64 muestras: con bloques más cortos cada fundido dura ⌈64/N⌉ bloques (anexo I punto 5).
    committer_.exchange().setFadeBlocks(transitionFadeBlocks(spec.maxBlockSize));
    chunkInputs_.assign(static_cast<std::size_t>(std::max(spec.numInputs, 0)), nullptr);
    chunkOutputs_.assign(static_cast<std::size_t>(std::max(spec.numOutputs, 0)), nullptr);
    // Líneas nuevas del tamaño de bloque nuevo (anexo B): las viejas, quizá dimensionadas para el bloque por defecto
    // de antes de abrir el dispositivo, se retiran en esta publicación y se destruyen tras adoptWhileStopped().
    committer_.delayLines().retireAll();
    bypassLines_.retireAll();
    panicLines_.retireAll(); // WS-050 (c)
    // Se releen las latencias y se recompila; con el callback parado se adopta en el acto (afterPublish).
    const GraphDescription current = description_; // commitInternal() la reasigna
    const CommitResult result = commitInternal(current);
    (void)result;
    collectRetired();
    resetAudioState();
    rendering_ = true;
}

void AudioGraphImpl::releaseRender()
{
    rendering_ = false;
    for (auto& [id, adopted] : plugins_)
    {
        try // WS-268 (D3): código del plugin, en main; lo que lance no corta el cambio de dispositivo
        {
            adopted.instance->release();
        }
        catch (...)
        {
        }
    }
    collectRetired();
}

// --- Mantenimiento (main) -----------------------------------------------------------------------------------------

void AudioGraphImpl::collectRetired()
{
    // Primero la generación viva y después la cola: lo retirado en G <= viva ya no lo usa ningún grafo (ADR-0005 §6).
    const std::uint64_t live = committer_.exchange().liveGeneration();
    committer_.exchange().collectRetired();
    PreparedRecall* recall = nullptr;
    while (retiredRecalls_.tryPop(recall))
    {
        reconcileRecall(*recall);
        delete recall;
    }
    committer_.delayLines().collect(live);
    bypassLines_.collect(live);
    panicLines_.collect(live); // WS-050 (c)
    const auto ignore = [](std::uint64_t, GainControlBlock&) {};
    channelBlocks_.collect(live, ignore);
    sendBlocks_.collect(live, ignore);
    panicBlocks_.collect(live, [](std::uint64_t, ChannelPanicBlock&) {}); // WS-050 (c)
    stageBlocks_.collect(live, [](std::uint64_t, ChannelStageBlock&) {}); // WS-211
    pluginBlocks_.collect(live,
                          [this](std::uint64_t serial, PluginControlBlock& block)
                          {
                              for (auto& [id, adopted] : plugins_)
                                  if (adopted.serial == serial)
                                  {
                                      adopted.dirty = adopted.dirty || block.processed.load(std::memory_order_relaxed);
                                      adopted.nonFiniteBlocks += block.nonFiniteBlocks.load(std::memory_order_relaxed);
                                  }
                          });
    for (auto it = retiredPlugins_.begin(); it != retiredPlugins_.end();)
    {
        if (it->generation <= live)
        {
            try // WS-268 (D3): código del plugin, en main
            {
                it->plugin.instance->release();
            }
            catch (...)
            {
            }
            it = retiredPlugins_.erase(it); // destruye la instancia (descarga el binario) en main
        }
        else
            ++it;
    }
}

void AudioGraphImpl::checkLatencies()
{
    // Latencia en caliente (ADR-0006 §4 y anexo B): recompila cuando una latencia lleva kLatencySettleMs en un valor
    // distinto del compilado. Un valor que vuelve al compilado cancela la espera.
    const auto now = clock_();
    bool recompile = false;
    for (const PluginLatency& assumed : committer_.assumedLatencies())
    {
        const auto plugin = plugins_.find(assumed.plugin.value);
        if (plugin == plugins_.end() || !plugin->second.prepared)
            continue;
        const int current = plugin->second.instance->latencySamples();
        LatencyWait& wait = latencyWaits_[assumed.plugin.value];
        if (current == assumed.reported)
            wait.active = false;
        else if (!wait.active || wait.value != current)
            wait = {true, current, now};
        else if (now - wait.since >= latencySettle_)
            recompile = true;
    }
    if (recompile)
    {
        const GraphDescription current = description_; // commitInternal() la reasigna
        lastLatencyCommit_ = commitInternal(current);
        if (lastLatencyCommit_.ok())
            ++latencyRecompiles_;
    }
}

void AudioGraphImpl::runMaintenance()
{
    collectRetired();
    checkLatencies();
}

std::vector<PathLatency> AudioGraphImpl::latencies() const
{
    return committer_.latencyReport().channels;
}

LatencyReport AudioGraphImpl::latencyReport() const
{
    return committer_.latencyReport();
}

MeterSource& AudioGraphImpl::meters()
{
    return meters_;
}

// --- WS-050 ---
void AudioGraphImpl::setPanic(bool on)
{
    panic_.store(on, std::memory_order_relaxed);
    if (rendering_)
        return; // el audio lo ve al inicio del próximo bloque y cruza con la rampa de pánico
    // Callback parado: los bloques pasan en el acto a su destino efectivo (sin rampa, como cualquier control).
    const bool target = panicTarget(); // WS-179 (c): un `off` no saca del pánico pedido y aún sin aplicar
    pluginBlocks_.forEach([target](std::uint64_t, PluginControlBlock& block) { resetPluginRamp(block, target); });
    sendBlocks_.forEach([target](std::uint64_t, GainControlBlock& block) { resetSendRamp(block, target); });
    panicBlocks_.forEach([target](std::uint64_t, ChannelPanicBlock& block) { block.reset(target); }); // WS-050 (c)
}

bool AudioGraphImpl::panic() const
{
    return panic_.load(std::memory_order_relaxed);
}
// --- fin WS-050 ---

// --- WS-211 ---
void AudioGraphImpl::setStageMeters(bool on)
{
    stageMeters_.store(on, std::memory_order_relaxed);
    if (!on)
        stageMetersLive_.store(false, std::memory_order_relaxed); // «sin dato» desde ya, sin esperar al audio
    // Carrera benigna (QA H4): un bloque que ya leyó «encendida» puede volver a poner stageMetersLive_ a true tras este
    // store; la lectura sigue «sin dato» porque meters_.stageData exige además stageMeters_, y si se vuelve a encender
    // antes del bloque siguiente el audio nunca dejó de medir: el dato que se lee es real y continuo, no un resto.
}

bool AudioGraphImpl::stageMeters() const
{
    return stageMeters_.load(std::memory_order_relaxed);
}
// --- fin WS-211 ---

// --- WS-219 (ADR-0018): «Escuchar entrada» ---
void AudioGraphImpl::setInputListen(ChannelId channel, bool on)
{
    if (!channel.isValid() || channel.value > kNodeNumberMask)
        return; // fuera del espacio de NodeId: no hay pre que lo represente
    const auto it = std::lower_bound(inputListen_.begin(), inputListen_.end(), channel.value);
    const bool listed = it != inputListen_.end() && *it == channel.value;
    if (on == listed)
        return;
    if (on)
        inputListen_.insert(it, channel.value);
    else
        inputListen_.erase(it);
    // Sin bloque (canal sin cruce o aún fuera del grafo) no hay nada que cambiar en el audio: si el canal gana su
    // cruce, el bloque nace con la escucha (bind). Con bloque, también uno que se retira, el interruptor cambia ya.
    ChannelPanicBlock* block = panicBlocks_.find(makeNodeId(NodeSpace::ChannelPre, channel.value).value);
    if (block == nullptr)
        return;
    block->inputListen.store(on, std::memory_order_relaxed);
    if (!rendering_)
        block->reset(panicTarget()); // callback parado: en el acto, sin rampa (con el pánico manda el pánico)
}

void AudioGraphImpl::clearInputListen()
{
    inputListen_.clear(); // conserva la capacidad
    const bool panic = panicTarget();
    panicBlocks_.forEach(
        [&](std::uint64_t, ChannelPanicBlock& block)
        {
            block.inputListen.store(false, std::memory_order_relaxed);
            if (!rendering_)
                block.reset(panic);
        });
}

InputListenKind AudioGraphImpl::inputListenKind(ChannelId channel) const
{
    const auto it = listenKinds_.find(channel.value);
    return it == listenKinds_.end() ? InputListenKind::Unchanged : it->second;
}

void AudioGraphImpl::pruneInputListen(const GraphDescription& description)
{
    // «Poda en cada commit() los canales que ya no están» (ADR-0018): los que no tienen pre en la descripción. El
    // bloque de uno podado que aún se retira conserva su interruptor: el plan que lo usa termina su fundido de salida
    // igual.
    if (inputListen_.empty())
        return;
    std::vector<std::uint32_t> described;
    for (const NodeDesc& node : description.nodes)
        if (nodeSpace(node.id) == NodeSpace::ChannelPre)
            described.push_back(nodeNumber(node.id));
    std::sort(described.begin(), described.end());
    std::erase_if(inputListen_, [&](std::uint32_t channel)
                  { return !std::binary_search(described.begin(), described.end(), channel); });
}
// --- fin WS-219 ---

RenderDiagnostics AudioGraphImpl::renderDiagnostics() const
{
    RenderDiagnostics result;
    result.nonFiniteOutputs = nonFiniteOutputs_.load(std::memory_order_relaxed);
    result.oversizeBlocks = oversizeBlocks_.load(std::memory_order_relaxed);
    for (const auto& [id, adopted] : plugins_) // std::map: ya ordenados por id
    {
        std::uint64_t blocks = adopted.nonFiniteBlocks;
        if (const PluginControlBlock* block = pluginBlocks_.find(adopted.serial))
            blocks += block->nonFiniteBlocks.load(std::memory_order_relaxed);
        if (blocks != 0)
            result.plugins.push_back({PluginId{id}, blocks});
    }
    return result;
}
} // namespace graph_detail

std::unique_ptr<AudioGraph> createAudioGraph()
{
    return std::make_unique<graph_detail::AudioGraphImpl>();
}
} // namespace backlinedsp
