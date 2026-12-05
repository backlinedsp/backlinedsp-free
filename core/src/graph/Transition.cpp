#include "graph/Transition.h"

#include "graph/DelayLine.h"
#include "graph/HostControls.h"

#include <algorithm>
#include <atomic>
#include <cstdint>

namespace backlinedsp::graph_detail
{
namespace
{
void resetTransitionState(CompiledGraph& graph) noexcept
{
    std::fill(graph.edgeFade.begin(), graph.edgeFade.end(), std::uint8_t{0});
    std::fill(graph.stepKept.begin(), graph.stepKept.end(), std::uint8_t{0});
    std::fill(graph.stepPeer.begin(), graph.stepPeer.end(), kNoIndex);
    std::fill(graph.stepFade.begin(), graph.stepFade.end(), std::uint8_t{0});
    std::fill(graph.tapCopyFrom.begin(), graph.tapCopyFrom.end(), nullptr);
    std::fill(graph.panicCopyFrom.begin(), graph.panicCopyFrom.end(), nullptr); // WS-050 (c)
}

// --- WS-050 (c) ---
/// Línea del seco que lee el pre `s` de `graph` (la de su entrada) o nullptr (sin cruce o seco en silencio).
const DelayLine* panicLineOf(const CompiledGraph& graph, std::uint32_t s) noexcept
{
    const PlanStep& step = graph.steps[s];
    if (!step.panicCross || step.panicSource == kNoIndex)
        return nullptr;
    return graph.steps[step.panicSource].panicLine;
}
// --- fin WS-050 (c) ---

/// ¿La salida del paso `s` de `graph` (nuevo en la transición) sube desde cero por sí sola?
bool risesFromSilence(const CompiledGraph& graph, std::uint32_t s) noexcept
{
    if (graph.stepKept[s] != 0)
        return false;
    const PlanStep& step = graph.steps[s];
    if (step.mainSilent || step.kind == NodeKind::PhysicalInput)
        return false;
    if (step.kind == NodeKind::Plugin && step.plugin != nullptr &&
        step.plugin->processed.load(std::memory_order_relaxed))
        return false; // estado interno de cuando estuvo en otro grafo: se funde también su salida
    return true;
}

void markOutEdges(CompiledGraph& graph, std::uint32_t s, std::uint8_t bits) noexcept
{
    const PlanStep& step = graph.steps[s];
    for (std::uint32_t e = step.edgeBegin; e < step.edgeBegin + step.edgeCount; ++e)
        graph.edgeFade[e] |= bits;
    if (step.tapLine != nullptr && (bits & kFadeWrite) != 0)
        graph.stepFade[s] |= kFadeWrite; // la escritura de su línea de toma es del paso
}
} // namespace

void markTransition(CompiledGraph& old, CompiledGraph& neu) noexcept
{
    resetTransitionState(old);
    resetTransitionState(neu);

    // 1. Nodos por identidad local.
    {
        std::size_t i = 0;
        std::size_t j = 0;
        while (i < old.nodeIdentities.size() && j < neu.nodeIdentities.size())
        {
            const NodeIdentity& a = old.nodeIdentities[i];
            const NodeIdentity& b = neu.nodeIdentities[j];
            if (a.id == b.id)
            {
                old.stepKept[a.step] = 1;
                neu.stepKept[b.step] = 1;
                old.stepPeer[a.step] = b.step;
                neu.stepPeer[b.step] = a.step;
                ++i;
                ++j;
            }
            else if (a.id < b.id)
                ++i;
            else
                ++j;
        }
    }

    // 2. Conexiones por identidad de contenido.
    const std::size_t oldCount = old.identities.size();
    const std::size_t newCount = neu.identities.size();
    std::size_t i = 0;
    std::size_t j = 0;
    while (i < oldCount || j < newCount)
    {
        const bool haveOld = i < oldCount;
        const bool haveNew = j < newCount;
        if (haveOld && haveNew && old.identities[i].id == neu.identities[j].id)
        {
            const std::uint32_t eo = old.identities[i++].edge;
            const std::uint32_t en = neu.identities[j++].edge;
            const PlanEdge& a = old.edges[eo];
            const PlanEdge& b = neu.edges[en];
            if (a.tap && b.tap)
            {
                // Dos tomas del mismo origen: su línea de toma es la misma o la que hereda su historial al crecer
                // (paso 4), así que el contenido sigue y sólo se funde la lectura si cambia el retardo.
                if (a.delay != b.delay)
                {
                    old.edgeFade[eo] |= kFadeRead;
                    neu.edgeFade[en] |= kFadeRead;
                }
            }
            else if (a.line != b.line)
            {
                // Otra línea (o una toma que deja de serlo, o al revés): la vieja funde lo que entrega y la nueva
                // empieza vacía (una toma nueva lee la línea de su origen; si ésta es nueva, el paso 4 funde su
                // escritura).
                old.edgeFade[eo] |= a.line != nullptr ? kFadeRead : kFadeWrite;
                neu.edgeFade[en] |= kFadeWrite | kFadeRead;
            }
            else if (a.delay != b.delay)
            {
                old.edgeFade[eo] |= kFadeRead;
                neu.edgeFade[en] |= kFadeRead;
            }
        }
        else if (!haveNew || (haveOld && old.identities[i].id < neu.identities[j].id))
        {
            const std::uint32_t eo = old.identities[i++].edge;
            const PlanEdge& edge = old.edges[eo];
            const PlanStep& to = old.steps[edge.toStep];
            if (old.stepKept[edge.toStep] != 0 || to.kind == NodeKind::PhysicalOutput ||
                (to.kind == NodeKind::Plugin && to.latency > 0))
                old.edgeFade[eo] |= kFadeWrite | kFadeRead;
        }
        else
        {
            const std::uint32_t en = neu.identities[j++].edge;
            if (!risesFromSilence(neu, neu.edges[en].fromStep))
                neu.edgeFade[en] |= kFadeWrite | kFadeRead;
        }
    }

    // 3. Bypass de host: el seco retrasado salta si cambia su retardo o su línea mientras suena.
    for (std::uint32_t s = 0; s < neu.steps.size(); ++s)
    {
        const PlanStep& step = neu.steps[s];
        const std::uint32_t peer = neu.stepPeer[s];
        if (step.kind != NodeKind::Plugin || peer == kNoIndex || step.plugin == nullptr)
            continue;
        const PlanStep& before = old.steps[peer];
        if ((before.latency != step.latency || before.bypassLine != step.bypassLine) && step.plugin->bypassAudible())
        {
            markOutEdges(old, peer, kFadeWrite);
            markOutEdges(neu, s, kFadeWrite);
        }
    }

    // 4. Líneas de toma del plan entrante (anexo F): la misma que en el vivo sigue tal cual; otra del mismo nodo
    // (creció con su toma más larga) hereda el historial al acabar el fundido de salida (tapCopyFrom); una línea nueva
    // de un nodo que no sube desde cero empieza vacía y se funde su escritura.
    for (std::uint32_t s = 0; s < neu.steps.size(); ++s)
    {
        const PlanStep& step = neu.steps[s];
        if (step.tapLine == nullptr)
            continue;
        const std::uint32_t peer = neu.stepPeer[s];
        DelayLine* before = peer != kNoIndex ? old.steps[peer].tapLine : nullptr;
        if (before == step.tapLine)
            continue;
        if (before != nullptr)
            neu.tapCopyFrom[s] = before;
        else if (!risesFromSilence(neu, s))
            neu.stepFade[s] |= kFadeWrite;
    }

    // 5. Pánico en la entrada del canal (WS-050 c). Con el cruce de un pre sonando (su rampa es estable: la misma en
    // los dos planes), si cambia su seco (retardo o línea) o el canal gana o pierde el cruce, se funden las salidas del
    // pre en los dos planes. Una línea del seco que creció hereda el historial de la vieja de la misma entrada al
    // acabar el fundido de salida (panicCopyFrom); una nueva sin antecesora empieza vacía y se funde su escritura.
    for (std::uint32_t s = 0; s < neu.steps.size(); ++s)
    {
        const PlanStep& step = neu.steps[s];
        const std::uint32_t peer = neu.stepPeer[s];
        const PlanStep* before = peer != kNoIndex ? &old.steps[peer] : nullptr;
        const bool crossBefore = before != nullptr && before->panicCross;
        if (!step.panicCross && !crossBefore)
            continue;
        const ChannelPanicBlock* block = step.panicCross ? step.panicBlock : before->panicBlock;
        if (block == nullptr || !block->audible())
            continue;
        const DelayLine* line = panicLineOf(neu, s);
        const bool same = step.panicCross && crossBefore && line == panicLineOf(old, peer) &&
                          (line == nullptr || before->panicDelay == step.panicDelay);
        if (same)
            continue;
        if (before != nullptr)
            markOutEdges(old, peer, kFadeWrite);
        markOutEdges(neu, s, kFadeWrite);
    }
    for (std::uint32_t s = 0; s < neu.steps.size(); ++s)
    {
        const PlanStep& step = neu.steps[s];
        if (step.panicLine == nullptr)
            continue;
        const std::uint32_t peer = neu.stepPeer[s];
        DelayLine* before = peer != kNoIndex ? old.steps[peer].panicLine : nullptr;
        if (before == step.panicLine)
            continue;
        if (before != nullptr)
            neu.panicCopyFrom[s] = before;
        else
            neu.stepFade[s] |= kFadePanicWrite;
    }
}

void copyTapHistory(CompiledGraph& neu) noexcept
{
    for (std::uint32_t s = 0; s < neu.steps.size(); ++s)
        if (DelayLine* before = neu.tapCopyFrom[s]; before != nullptr)
        {
            neu.steps[s].tapLine->copyHistoryFrom(*before, neu.maxBlock);
            neu.tapCopyFrom[s] = nullptr;
        }
    for (std::uint32_t s = 0; s < neu.steps.size(); ++s) // WS-050 (c): líneas del seco del pánico
        if (DelayLine* before = neu.panicCopyFrom[s]; before != nullptr)
        {
            neu.steps[s].panicLine->copyHistoryFrom(*before, neu.maxBlock);
            neu.panicCopyFrom[s] = nullptr;
        }
}

void markInitial(CompiledGraph& graph) noexcept
{
    resetTransitionState(graph);
    for (std::uint32_t e = 0; e < graph.edges.size(); ++e)
        if (!risesFromSilence(graph, graph.edges[e].fromStep))
            graph.edgeFade[e] |= kFadeWrite | kFadeRead;
    for (std::uint32_t s = 0; s < graph.steps.size(); ++s)
        if (graph.steps[s].tapLine != nullptr && !risesFromSilence(graph, s))
            graph.stepFade[s] |= kFadeWrite; // todas las líneas empiezan vacías
    for (std::uint32_t s = 0; s < graph.steps.size(); ++s)
        if (graph.steps[s].panicLine != nullptr)
            graph.stepFade[s] |= kFadePanicWrite; // WS-050 (c): también las del seco del pánico
}
} // namespace backlinedsp::graph_detail
