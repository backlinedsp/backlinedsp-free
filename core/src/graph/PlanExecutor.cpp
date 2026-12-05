#include "graph/PlanExecutor.h"

#include "graph/DelayLine.h"
#include "graph/HostControls.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <span>

namespace backlinedsp::graph_detail
{
namespace
{
/// Rampa de fundido de transición del trozo: bajada (L - 1 - p) / L o subida p / L, con p la posición dentro del
/// fundido de L muestras. Pendiente 1/L por muestra en los dos sentidos y 0 en la frontera entre los dos bloques.
struct Fade
{
    bool out = false;
    int offset = 0;
    int length = 1;
    float invLength = 1.0f;

    [[nodiscard]] float gain(int i) const noexcept
    {
        const int p = offset + i;
        if (out)
            return p >= length ? 0.0f : static_cast<float>(length - 1 - p) * invLength;
        return p >= length ? 1.0f : static_cast<float>(p) * invLength;
    }
};

void clearLanes(float* const* lanes, int count, int numSamples) noexcept
{
    for (int lane = 0; lane < count; ++lane)
        std::memset(lanes[lane], 0, static_cast<std::size_t>(numSamples) * sizeof(float));
}

void applyFade(float* samples, int numSamples, const Fade& fade) noexcept
{
    for (int i = 0; i < numSamples; ++i)
        samples[i] *= fade.gain(i);
}

/// Copia (add = false) o suma (add = true) `src` en `dst` adaptando el ancho: igual, 1 -> 2 duplica, 2 -> 1 promedia.
/// Con `fade`, cada muestra se multiplica por la rampa de transición.
void deliverInto(const float* const* src, int srcLanes, float* const* dst, int dstLanes, int numSamples, bool add,
                 const Fade* fade) noexcept
{
    const auto bytes = static_cast<std::size_t>(numSamples) * sizeof(float);
    if (srcLanes == dstLanes || srcLanes == 1)
    {
        for (int lane = 0; lane < dstLanes; ++lane)
        {
            const float* in = src[srcLanes == 1 ? 0 : lane];
            float* out = dst[lane];
            if (fade != nullptr)
            {
                if (add)
                    for (int i = 0; i < numSamples; ++i)
                        out[i] += in[i] * fade->gain(i);
                else
                    for (int i = 0; i < numSamples; ++i)
                        out[i] = in[i] * fade->gain(i);
            }
            else if (add)
                for (int i = 0; i < numSamples; ++i)
                    out[i] += in[i];
            else
                std::memcpy(out, in, bytes);
        }
        return;
    }
    // 2 -> 1: (L + R) / 2.
    const float* left = src[0];
    const float* right = src[1];
    float* out = dst[0];
    if (fade != nullptr)
    {
        if (add)
            for (int i = 0; i < numSamples; ++i)
                out[i] += 0.5f * (left[i] + right[i]) * fade->gain(i);
        else
            for (int i = 0; i < numSamples; ++i)
                out[i] = 0.5f * (left[i] + right[i]) * fade->gain(i);
    }
    else if (add)
        for (int i = 0; i < numSamples; ++i)
            out[i] += 0.5f * (left[i] + right[i]);
    else
        for (int i = 0; i < numSamples; ++i)
            out[i] = 0.5f * (left[i] + right[i]);
}

void readPhysicalInputs(const CompiledGraph& graph, const PlanStep& step, const DeviceBlock& io,
                        int numSamples) noexcept
{
    float* const* lanes = graph.lanesOf(step.buffer);
    for (int lane = 0; lane < step.lanes; ++lane)
    {
        const int channel = static_cast<int>(step.physCount) == step.lanes
                                ? graph.physical[step.physBegin + static_cast<std::uint32_t>(lane)]
                                : 0;
        const float* in =
            (io.inputs != nullptr && channel >= 1 && channel <= io.numInputs) ? io.inputs[channel - 1] : nullptr;
        if (in != nullptr)
            std::memcpy(lanes[lane], in, static_cast<std::size_t>(numSamples) * sizeof(float));
        else
            std::memset(lanes[lane], 0, static_cast<std::size_t>(numSamples) * sizeof(float));
    }
}

void writePhysicalOutputs(const CompiledGraph& graph, const PlanStep& step, const DeviceBlock& io,
                          int numSamples) noexcept
{
    if (io.outputs == nullptr)
        return;
    const float* const* lanes = graph.lanesOf(step.buffer);
    const auto count = static_cast<int>(step.physCount);
    for (int j = 0; j < count; ++j)
    {
        const int channel = graph.physical[step.physBegin + static_cast<std::uint32_t>(j)];
        if (channel < 1 || channel > io.numOutputs || io.outputs[channel - 1] == nullptr)
            continue; // canal que el dispositivo no tiene o desactivado: se ignora
        float* out = io.outputs[channel - 1];
        if (step.lanes == 1)
        {
            for (int i = 0; i < numSamples; ++i)
                out[i] += lanes[0][i];
        }
        else if (count == 1)
        {
            for (int i = 0; i < numSamples; ++i)
                out[i] += 0.5f * (lanes[0][i] + lanes[1][i]);
        }
        else
        {
            const float* in = lanes[j % 2];
            for (int i = 0; i < numSamples; ++i)
                out[i] += in[i];
        }
    }
}

/// Aplica la rampa ya sincronizada de un trim o un envío a sus lanes. Ganancia 1 estable: no toca la señal (bit a bit).
void applyRampedGain(GainControlBlock& control, float* const* lanes, int laneCount, int numSamples) noexcept
{
    LinearRamp& ramp = control.ramp;
    if (ramp.steady())
    {
        const float g = ramp.current;
        if (g == 1.0f)
            return;
        if (g == 0.0f)
        {
            clearLanes(lanes, laneCount, numSamples);
            return;
        }
        for (int lane = 0; lane < laneCount; ++lane)
            for (int i = 0; i < numSamples; ++i)
                lanes[lane][i] *= g;
        return;
    }
    for (int i = 0; i < numSamples; ++i)
    {
        const float g = ramp.next();
        for (int lane = 0; lane < laneCount; ++lane)
            lanes[lane][i] *= g;
    }
}

/// Ganancia y mute de un trim o un envío, con la rampa de su bloque estable.
void applyGain(GainControlBlock& control, float* const* lanes, int laneCount, int numSamples, int rampSamples) noexcept
{
    syncControl(control, control.ramp, rampSamples);
    applyRampedGain(control, lanes, laneCount, numSamples);
}

// --- WS-050 ---
/// Envío a bus con el pánico: destino efectivo 0 mientras dure (rampa de pánico), su nivel propio al salir.
void applySendGain(GainControlBlock& control, float* const* lanes, int laneCount, int numSamples, int rampSamples,
                   bool panic, int panicRamp) noexcept
{
    syncControlWithPanic(control, control.ramp, rampSamples, panic, panicRamp,
                         [](float own, bool on) noexcept { return effectiveSendGain(own, on); });
    applyRampedGain(control, lanes, laneCount, numSamples);
}

// --- WS-050 (c) ---
/// Entrada de un canal con cruce: su salida va a la línea del seco en cada bloque (historial listo para cuando se
/// active el pánico), fundida si la línea es nueva (markTransition/markInitial: kFadePanicWrite).
void writePanicLine(CompiledGraph& graph, std::uint32_t s, const PlanStep& step, int numSamples,
                    const Fade* fade) noexcept
{
    const float* const* src = graph.lanesOf(step.buffer);
    if (fade != nullptr && (graph.stepFade[s] & kFadePanicWrite) != 0)
    {
        for (int lane = 0; lane < step.lanes; ++lane)
            for (int i = 0; i < numSamples; ++i)
                graph.fadeScratchLanes[lane][i] = src[lane][i] * fade->gain(i);
        src = graph.fadeScratchLanes;
    }
    step.panicLine->write(src, numSamples);
}

/// Pre de un canal con cruce: la suma de sus ramas (in situ en su buffer) cruza hacia el seco de la entrada del canal,
/// leído de su línea con el retardo de la ruta más larga (o silencio si la entrada no llega al pre), con la rampa del
/// pánico. WS-219 (ADR-0018): también con «Escuchar entrada» del canal. Sin pánico ni escucha y con la rampa en reposo
/// no toca la señal (bit a bit).
void crossPanic(CompiledGraph& graph, const PlanStep& step, int numSamples, bool panic) noexcept
{
    ChannelPanicBlock& block = *step.panicBlock;
    // WS-219 (ADR-0018): destino efectivo = pánico o escucha del canal; una lectura relajada de un byte por bloque.
    const bool on = panic || block.inputListen.load(std::memory_order_relaxed);
    if (on != block.seenPanic)
    {
        block.seenPanic = on;
        block.mix.retarget(on ? 1.0f : 0.0f, graph.panicRampSamples);
    }
    if (!block.audible())
        return;
    float* const* lanes = graph.lanesOf(step.buffer);
    float* const* dry = graph.scratchLanes;
    const PlanStep* source = step.panicSource != kNoIndex ? &graph.steps[step.panicSource] : nullptr;
    if (source != nullptr && source->panicLine != nullptr)
    {
        source->panicLine->read(dry, numSamples, step.panicDelay);
        // Anchos distintos (sólo en grafos sin rack): 1 -> 2 duplica y 2 -> 1 promedia, como una conexión.
        if (source->lanes == 1 && step.lanes == 2)
            std::memcpy(dry[1], dry[0], static_cast<std::size_t>(numSamples) * sizeof(float));
        else if (source->lanes == 2 && step.lanes == 1)
            for (int i = 0; i < numSamples; ++i)
                dry[0][i] = 0.5f * (dry[0][i] + dry[1][i]);
    }
    else
        clearLanes(dry, step.lanes, numSamples);
    LinearRamp& mix = block.mix;
    if (mix.steady() && mix.current == 1.0f)
    {
        for (int lane = 0; lane < step.lanes; ++lane)
            std::memcpy(lanes[lane], dry[lane], static_cast<std::size_t>(numSamples) * sizeof(float));
        return;
    }
    // (1 - m) * suma + m * seco: exacto en los dos extremos (con m = 1 da el seco bit a bit también en la cola del
    // bloque en que acaba la rampa; `suma + m * (seco - suma)` no lo garantiza en coma flotante).
    for (int i = 0; i < numSamples; ++i)
    {
        const float m = mix.next();
        const float keep = 1.0f - m;
        for (int lane = 0; lane < step.lanes; ++lane)
            lanes[lane][i] = keep * lanes[lane][i] + m * dry[lane][i];
    }
}
// --- fin WS-050 (c) ---
// --- fin WS-050 ---

void writeMeters(MeterLane* meters, const float* const* lanes, int laneCount, int numSamples, float alpha) noexcept
{
    for (int lane = 0; lane < laneCount; ++lane)
        meters[lane].write(lanes[lane], numSamples, alpha);
}

// --- WS-211 ---
/// Medidor de una etapa: el primer trozo tras encender la medición empieza de cero (MeterLane::restart).
void writeStageMeters(MeterLane* meters, const float* const* lanes, int laneCount, int numSamples,
                      const RenderContext& context) noexcept
{
    for (int lane = 0; lane < laneCount; ++lane)
    {
        if (context.stageMetersRestart)
            meters[lane].restart(lanes[lane], numSamples);
        else
            meters[lane].write(lanes[lane], numSamples, context.meterAlpha);
    }
}
// --- fin WS-211 ---

std::span<const ParamEvent> eventsFor(const RecallPlan* recall, std::uint32_t plugin) noexcept
{
    if (recall == nullptr)
        return {};
    const auto& params = recall->params;
    const auto it = std::lower_bound(params.begin(), params.end(), plugin,
                                     [](const RecallPluginParams& p, std::uint32_t id) { return p.plugin.value < id; });
    if (it == params.end() || it->plugin.value != plugin)
        return {};
    return {it->events.data(), it->events.size()};
}

/// Saneado de la salida de un nodo Plugin: NaN e Inf a 0 en sus lanes Main. Devuelve si había alguno.
bool sanitizeLanes(float* const* lanes, int laneCount, int numSamples) noexcept
{
    int replaced = 0;
    for (int lane = 0; lane < laneCount; ++lane)
        replaced += replaceNonFinite(lanes[lane], numSamples);
    return replaced > 0;
}

/// Plugin: seco al bypass (siempre en la línea si hay latencia), process() en cada bloque, saneado de NaN/Inf, mezcla
/// del bypass y medidor. Devuelve si la salida del plugin traía NaN o Inf (ya sustituidos por 0).
///
/// No hay detección de silencio ni se usa la cola del plugin: process() se llama en cada bloque mientras el nodo esté
/// en el plan, también con la entrada en silencio o en bypass (ADR-0006 anexo I punto 5; nueve plugins de WS-014
/// declaran cola infinita). Si algún día se salta un plugin en silencio, se decidirá por energía medida a la entrada y
/// a la salida, nunca por la cola declarada.
bool processPlugin(CompiledGraph& graph, const PlanStep& step, int numSamples, const RenderContext& context) noexcept
{
    float* const* lanes = graph.lanesOf(step.buffer);
    PluginControlBlock* control = step.plugin;
    bool dry = false;
    if (control != nullptr)
    {
        // WS-050: con el pánico el destino es el seco (rampa de kPanicRampMs); el bypass propio se aplica al salir.
        // WS-050 (c): sólo si el plugin se oye con el pánico; detrás del cruce de su canal sigue procesando.
        syncControlWithPanic(*control, control->mix, graph.controlRampSamples, context.panic && step.panicBypass,
                             graph.panicRampSamples,
                             [](float own, bool on) noexcept { return effectiveBypass(own, on); });
        dry = control->bypassAudible();
    }
    if (step.bypassLine != nullptr)
    {
        // Siempre: el seco retrasado `latency` muestras está listo para cuando se active el bypass (ADR-0006 anexo A).
        step.bypassLine->write(lanes, numSamples);
        if (dry)
            step.bypassLine->read(graph.scratchLanes, numSamples, step.latency);
    }
    else if (dry)
        for (int lane = 0; lane < step.lanes; ++lane)
            std::memcpy(graph.scratchLanes[lane], lanes[lane], static_cast<std::size_t>(numSamples) * sizeof(float));

    AudioBlock block{graph.blockChannels.data() + step.blockBegin, step.lanes + step.scLanes, numSamples};
    step.instance->process(block, eventsFor(context.recall, step.owner));
    if (control == nullptr)
        return sanitizeLanes(lanes, step.lanes, numSamples); // tests del ejecutor sin AudioGraph
    control->processed.store(true, std::memory_order_relaxed);

    // Saneado (ADR-0006 anexo I punto 5): antes de mezclar el bypass, de entregar y de medir. Sin bypass sonando se
    // aprovecha la pasada del medidor: un NaN o un Inf hacen no finita la suma de cuadrados y sólo entonces se recorre
    // la salida para sustituirlos (y se vuelve a medir). Con el bypass sonando se sanea antes de mezclar.
    bool sanitized = false;
    if (dry)
    {
        sanitized = sanitizeLanes(lanes, step.lanes, numSamples);
        LinearRamp& mix = control->mix;
        if (mix.steady() && mix.current == 1.0f)
        {
            for (int lane = 0; lane < step.lanes; ++lane)
                std::memcpy(lanes[lane], graph.scratchLanes[lane],
                            static_cast<std::size_t>(numSamples) * sizeof(float));
        }
        else
        {
            for (int i = 0; i < numSamples; ++i)
            {
                const float m = mix.next();
                for (int lane = 0; lane < step.lanes; ++lane)
                    lanes[lane][i] += m * (graph.scratchLanes[lane][i] - lanes[lane][i]);
            }
        }
    }
    float peaks[kLanesPerBuffer] = {};
    float sums[kLanesPerBuffer] = {};
    bool finite = true;
    for (int lane = 0; lane < step.lanes; ++lane)
    {
        peakAndSumOfSquares(lanes[lane], numSamples, peaks[lane], sums[lane]);
        finite = finite && !isNonFinite(sums[lane]);
    }
    if (!finite && !dry)
    {
        sanitized = sanitizeLanes(lanes, step.lanes, numSamples);
        for (int lane = 0; lane < step.lanes; ++lane)
            peakAndSumOfSquares(lanes[lane], numSamples, peaks[lane], sums[lane]);
    }
    for (int lane = 0; lane < step.lanes; ++lane)
        control->meters[lane].commit(peaks[lane], sums[lane], numSamples, context.meterAlpha);
    if (sanitized)
        control->nonFiniteBlocks.fetch_add(1, std::memory_order_relaxed);
    return sanitized;
}
} // namespace

float meterAlphaFor(int numSamples, double sampleRate) noexcept
{
    if (numSamples <= 0 || sampleRate <= 0.0)
        return 0.0f;
    const double tau = kMeterRmsTimeConstantMs * sampleRate / 1000.0;
    return static_cast<float>(1.0 - std::exp(-static_cast<double>(numSamples) / tau));
}

std::uint32_t runPlan(CompiledGraph& graph, const DeviceBlock& io, int numSamples) noexcept
{
    return runPlan(graph, io, numSamples, RenderContext{});
}

std::uint32_t runPlan(CompiledGraph& graph, const DeviceBlock& io, int numSamples,
                      const RenderContext& context) noexcept
{
    const int n = std::min(numSamples, graph.maxBlock);
    if (n <= 0)
        return 0;
    std::uint32_t sanitized = 0;
    const bool fading = context.phase != FadePhase::None && context.fadeLength > 0;
    Fade fade;
    if (fading)
    {
        fade.out = context.phase == FadePhase::Out;
        fade.offset = context.fadeOffset;
        fade.length = context.fadeLength;
        fade.invLength = 1.0f / static_cast<float>(context.fadeLength);
    }

    const auto stepCount = static_cast<std::uint32_t>(graph.steps.size());
    for (std::uint32_t s = 0; s < stepCount; ++s)
    {
        const PlanStep& step = graph.steps[s];
        if (step.mainSilent)
            clearLanes(graph.lanesOf(step.buffer), step.lanes, n);
        if (step.scSilent)
            clearLanes(graph.lanesOf(step.scBuffer), step.scLanes, n);

        switch (step.kind)
        {
        case NodeKind::PhysicalInput:
            readPhysicalInputs(graph, step, io, n);
            // WS-211 (ADR-0017): ganancia de entrada del canal, antes de la línea del seco del pánico, de la toma y de
            // las entregas (la ven la cadena, las keys, la toma `in` y el seco). Su medidor lo compone main (plan B).
            if (step.stageGain != kNoIndex)
                applyGain(*graph.stageControls[step.stageGain], graph.lanesOf(step.buffer), step.lanes, n,
                          graph.controlRampSamples);
            break;
        case NodeKind::Plugin:
            if (processPlugin(graph, step, n, context))
                ++sanitized;
            break;
        case NodeKind::PhysicalOutput:
            writePhysicalOutputs(graph, step, io, n);
            break;
        case NodeKind::ChannelTrim:
            if (step.gain != nullptr)
            {
                float* const* lanes = graph.lanesOf(step.buffer);
                applyGain(*step.gain, lanes, step.lanes, n, graph.controlRampSamples);
                writeMeters(step.gain->meters, lanes, step.lanes, n, context.meterAlpha);
            }
            break;
        case NodeKind::Send:
            if (step.gain != nullptr)
            {
                if (step.panicMute) // WS-050: envío a bus, silenciado durante el pánico
                    applySendGain(*step.gain, graph.lanesOf(step.buffer), step.lanes, n, graph.controlRampSamples,
                                  context.panic, graph.panicRampSamples);
                else
                    applyGain(*step.gain, graph.lanesOf(step.buffer), step.lanes, n, graph.controlRampSamples);
            }
            break;
        case NodeKind::Sum: // su acumulador de puerto ya es su salida
            // WS-211 (ADR-0017): ganancia de entrada de un bus (o de un canal sin entradas) y su medidor ChannelInput,
            // éste sólo con la medición bajo demanda encendida. WS-215: el pre ya no lleva etapa (se retiró la
            // ganancia de salida de la cadena); una suma con etapa nunca tiene cruce del pánico.
            if (step.stageGain != kNoIndex)
            {
                GainControlBlock& stage = *graph.stageControls[step.stageGain];
                applyGain(stage, graph.lanesOf(step.buffer), step.lanes, n, graph.controlRampSamples);
                if (context.stageMeters)
                    writeStageMeters(stage.meters, graph.lanesOf(step.buffer), step.lanes, n, context);
            }
            // WS-050 (c): pánico en la entrada del canal. El pre (siempre una suma: GraphCompiler, paso 4f) cruza su
            // suma con el seco antes de entregar y de escribir su línea de toma.
            if (step.panicCross && step.panicBlock != nullptr)
                crossPanic(graph, step, n, context.panic);
            break;
        }

        // La entrada de un canal con cruce escribe su salida en la línea del seco del pánico.

        if (step.panicLine != nullptr)
            writePanicLine(graph, s, step, n, fading ? &fade : nullptr);

        // Línea de toma (anexo F): la salida del paso se escribe una vez para todas sus tomas, fundida si el paso lo
        // pide (línea nueva y vacía o seco de bypass que salta, ver markTransition).
        if (step.tapLine != nullptr)
        {
            const float* const* src = graph.lanesOf(step.buffer);
            if (fading && (graph.stepFade[s] & kFadeWrite) != 0)
            {
                for (int lane = 0; lane < step.lanes; ++lane)
                    for (int i = 0; i < n; ++i)
                        graph.fadeScratchLanes[lane][i] = src[lane][i] * fade.gain(i);
                src = graph.fadeScratchLanes;
            }
            step.tapLine->write(src, n);
        }
        int tapRead = -1; // retardo que ya está leído en tapScratch

        for (std::uint32_t e = step.edgeBegin; e < step.edgeBegin + step.edgeCount; ++e)
        {
            const PlanEdge& edge = graph.edges[e];
            const std::uint8_t bits = fading ? graph.edgeFade[e] : std::uint8_t{0};
            if (edge.tap)
            {
                // Toma: una lectura por retardo distinto, compartida por las tomas consecutivas con el mismo.
                if (edge.delay != tapRead)
                {
                    step.tapLine->read(graph.tapScratchLanes, n, edge.delay);
                    tapRead = edge.delay;
                }
                deliverInto(graph.tapScratchLanes, edge.srcLanes, graph.lanesOf(edge.dstBuffer), edge.dstLanes, n,
                            edge.mode == EdgeMode::Add, (bits & kFadeRead) != 0 ? &fade : nullptr);
                continue;
            }
            if (edge.mode == EdgeMode::Borrow)
            {
                // El destino es el único lector del buffer: el fundido se aplica in situ.
                if (bits != 0)
                {
                    float* const* lanes = graph.lanesOf(edge.srcBuffer);
                    for (int lane = 0; lane < edge.srcLanes; ++lane)
                        applyFade(lanes[lane], n, fade);
                }
                continue;
            }
            const float* const* src = graph.lanesOf(edge.srcBuffer);
            bool fadeDelivery = bits != 0;
            if (edge.line != nullptr)
            {
                // Anexo I: se funde lo que entra en la línea (el cambio de contenido sale fundido `delay` muestras
                // después) y, aparte, lo que sale de ella (cambio de retardo o de línea).
                if ((bits & kFadeWrite) != 0)
                {
                    for (int lane = 0; lane < edge.srcLanes; ++lane)
                        for (int i = 0; i < n; ++i)
                            graph.fadeScratchLanes[lane][i] = src[lane][i] * fade.gain(i);
                    src = graph.fadeScratchLanes;
                }
                edge.line->process(src, graph.scratchLanes, n, edge.delay);
                src = graph.scratchLanes;
                fadeDelivery = (bits & kFadeRead) != 0;
            }
            deliverInto(src, edge.srcLanes, graph.lanesOf(edge.dstBuffer), edge.dstLanes, n, edge.mode == EdgeMode::Add,
                        fadeDelivery ? &fade : nullptr);
        }
    }
    return sanitized;
}
} // namespace backlinedsp::graph_detail
