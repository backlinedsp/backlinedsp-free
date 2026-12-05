#pragma once

// Plan precompilado del grafo (ADR-0006 §5, anexo A y anexo I): pasos en orden topológico, conexiones en orden de
// empuje con su modo (préstamo, copia o suma), buffers por vida útil, punteros de AudioBlock, líneas de retardo y
// bloques de control prestados, identidades locales de nodo y de conexión ordenadas para las transiciones y el estado
// de fundido que el audio calcula en el bloque de escenificación. Lo construye el compilador en main (GraphCompiler),
// AudioGraph le enlaza sus recursos estables antes de publicarlo y lo lee el audio mientras está vivo (GraphExchange).
// No es API pública.

#include "backlinedsp/graph/GraphExchange.h"
#include "backlinedsp/graph/Rack.h"
#include "backlinedsp/plugins/PluginInstance.h"

#include <cstdint>
#include <vector>

namespace backlinedsp
{
namespace graph_detail
{
class DelayLine;
struct ChannelPanicBlock;
struct GainControlBlock;
struct PluginControlBlock;

/// Índice de buffer "ninguno". @thread any @blocking rt
inline constexpr std::uint32_t kNoBuffer = 0xFFFF'FFFFu;

/// Índice de paso o conexión "ninguno". @thread any @blocking rt
inline constexpr std::uint32_t kNoIndex = 0xFFFF'FFFFu;

/// Lanes de cada buffer del pool (v1: anchos de 1 o 2). @thread any @blocking rt
inline constexpr int kLanesPerBuffer = 2;

/// Bits de CompiledGraph::edgeFade (ADR-0006 anexo I). En una conexión sin línea de retardo cualquiera de los dos
/// funde lo que entrega. @thread any @blocking rt
inline constexpr std::uint8_t kFadeWrite = 1; ///< se funde la señal que entra en la conexión (la que escribe su línea)
inline constexpr std::uint8_t kFadeRead = 2;  ///< se funde lo que sale de su línea de retardo
/// WS-050 (c), sólo en CompiledGraph::stepFade: se funde lo que el paso escribe en su línea del seco del pánico (línea
/// nueva y vacía). @thread any @blocking rt
inline constexpr std::uint8_t kFadePanicWrite = 4;

/// Cómo entrega una conexión su señal al puerto destino (ADR-0006 anexo A, `deliver`). @thread any @blocking rt
enum class EdgeMode : std::uint8_t
{
    Borrow, ///< el destino procesa in situ el mismo buffer del origen (único lector, sin retardo, mismo ancho)
    First,  ///< primer contribuyente del puerto en el orden de proceso: copia (adaptando el ancho)
    Add     ///< resto de contribuyentes: suma (adaptando el ancho)
};

/// Conexión del plan. @thread construida en main, leída en audio @owner CompiledGraph @blocking rt
struct PlanEdge
{
    std::uint32_t fromStep = 0;
    std::uint32_t toStep = 0;
    std::uint32_t srcBuffer = kNoBuffer; ///< buffer de salida del origen
    std::uint32_t dstBuffer = kNoBuffer; ///< buffer del puerto destino (== srcBuffer en Borrow)
    std::uint32_t connection = 0;        ///< índice en GraphDescription::connections
    int delay = 0;                       ///< retardo de PDC en el plan (incluida la alineación de salidas)
    DelayLine* line = nullptr;           ///< prestada del pool de AudioGraph si delay > 0 (en una toma: la del origen)
    std::uint8_t srcLanes = 0;
    std::uint8_t dstLanes = 0;
    InputPort port = InputPort::Main;
    EdgeMode mode = EdgeMode::First;
    /// Toma (anexo F, "subir los retardos aguas arriba"): conexión hacia un Send que lleva el retardo que el PDC puso a
    /// la salida del Send, o cualquier otra conexión con retardo de un origen que ya tiene tomas (trim -> salida con la
    /// alineación de salidas). Lee de la línea de toma de su origen (PlanStep::tapLine), que se escribe una vez por
    /// bloque para todas sus tomas. Sólo se funde su lectura (kFadeRead): la escritura es de la línea, por paso
    /// (stepFade).
    bool tap = false;
};

/// Paso del plan (un nodo no huérfano). @thread construido en main, leído en audio @owner CompiledGraph @blocking rt
struct PlanStep
{
    NodeId id;
    NodeKind kind = NodeKind::Sum;
    ChannelId channel;
    std::uint32_t owner = 0;
    PluginInstance* instance = nullptr; ///< Plugin: prestada de AudioGraph
    int lanes = 0;                      ///< ancho del nodo (entrada Main y salida)
    int scLanes = 0;                    ///< Plugin con bus de sidechain: su ancho; 0 = sin puerto Sidechain
    int latency = 0;                    ///< compilada (recortada a [0, kMaxCompensationSamples])
    int inputSamples = 0;               ///< llegada a sus puertos (PDC, ya alineada)
    std::uint32_t buffer = kNoBuffer;   ///< entrada Main y, tras procesar, salida (in situ)
    std::uint32_t scBuffer = kNoBuffer; ///< entrada Sidechain
    bool mainSilent = false;            ///< puerto Main sin conexiones: se pone a cero antes de procesar
    bool scSilent = false;              ///< Sidechain declarado y sin key: se pone a cero
    std::uint32_t physBegin = 0;        ///< canales físicos en CompiledGraph::physical
    std::uint32_t physCount = 0;
    std::uint32_t edgeBegin = 0; ///< conexiones de salida en CompiledGraph::edges
    std::uint32_t edgeCount = 0;
    std::uint32_t blockBegin = 0; ///< Plugin: punteros de su AudioBlock en CompiledGraph::blockChannels
    std::uint64_t identity = 0;   ///< identidad local del nodo (ADR-0006 anexo I): id, tipo, anchos, canales, instancia
    // Recursos estables de AudioGraph (nullptr sin AudioGraph: tests del ejecutor y del compilador).
    GainControlBlock* gain = nullptr;     ///< ChannelTrim (por ChannelId) y Send (por NodeId)
    PluginControlBlock* plugin = nullptr; ///< Plugin (por PluginId): bypass, medidor y estado de la instancia
    DelayLine* bypassLine = nullptr;      ///< Plugin con latencia > 0: seco retrasado `latency` muestras
    /// Origen de alguna toma: su salida se escribe aquí una vez por bloque y cada toma la lee con su retardo. Clave =
    /// (id, identidad local del nodo): la línea sigue mientras el nodo no cambie, aunque cambien sus tomas.
    DelayLine* tapLine = nullptr;
    /// WS-050: Send que se oye con el pánico (envío a bus: llega a la entrada de un bus, que es el seco de ese bus, o
    /// a una salida sin pasar por un cruce): el pánico lo silencia. Lo calcula el compilador (WS-050 c, paso 4f).
    bool panicMute = false;
    // --- WS-050 (c): pánico en la entrada del canal ---
    /// Plugin que se oye con el pánico (fuera de todo cruce de canal): pasa a su seco propio, como en (a). Detrás de un
    /// cruce sigue procesando. Lo calcula el compilador.
    bool panicBypass = true;
    /// Pre de un canal con cruce: con el pánico su salida va hacia el seco de la entrada del canal.
    bool panicCross = false;
    std::uint32_t panicSource = kNoIndex; ///< pre con cruce: paso de la entrada; kNoIndex = seco en silencio
    int panicDelay = 0;                   ///< pre con cruce: retardo del seco (llegada al pre - salida de la entrada)
    /// WS-211 (ADR-0017): ganancia de entrada del canal, como índice en CompiledGraph::stageControls (kNoIndex =
    /// ninguna), sólo en el paso de su entrada (NodeSpace::ChannelInput: PhysicalInput, o la suma de un bus o de un
    /// canal sin entradas). La enlaza AudioGraph a su bloque estable por ChannelId en todo canal del plan, valga lo que
    /// valga: cambiarla nunca recompila. Va en el hueco de alineación que dejaba `panicDelay` antes de `panicBlock`,
    /// así que PlanStep no crece (medido en WS-211 a: un puntero más por paso costaba en el render del anexo F). Sólo
    /// la miran los casos PhysicalInput y Sum del ejecutor: los demás pasos hacen exactamente lo de antes. Una suma con
    /// etapa (entrada de un bus o de un canal sin entradas) mide su ChannelInput; el de una entrada física lo compone
    /// main (plan B). WS-215: el pre ya no lleva etapa (se retiró la ganancia de salida de la cadena).
    std::uint32_t stageGain = kNoIndex;
    ChannelPanicBlock* panicBlock = nullptr; ///< pre con cruce: rampa estable del cruce (la enlaza AudioGraph)
    /// Entrada de un canal con cruce: su salida se escribe aquí en cada bloque y el pre la lee con panicDelay. La
    /// enlaza AudioGraph (pool propio, clave (entrada, pre, identidad local de la entrada)).
    DelayLine* panicLine = nullptr;
    // --- fin WS-050 (c) ---
};

/// Identidad de contenido de una conexión (ADR-0006 anexo I): identidad local del origen + identidad local del destino
/// + puerto. El retardo se compara aparte al emparejar. @thread any @owner valor @blocking rt
struct EdgeIdentity
{
    std::uint64_t id = 0;
    std::uint32_t edge = 0; ///< índice en CompiledGraph::edges
};

/// Identidad local de un nodo del plan. @thread any @owner valor @blocking rt
struct NodeIdentity
{
    std::uint64_t id = 0;
    std::uint32_t step = 0; ///< índice en CompiledGraph::steps
};

/// Entradas de las tablas ordenadas con las que el audio resuelve un RecallPlan por id (ADR-0006 anexo A).
/// @thread construidas en main, leídas en audio @owner CompiledGraph @blocking rt
struct ChannelBinding
{
    std::uint32_t channel = 0; ///< ChannelId::value
    GainControlBlock* block = nullptr;
};
struct PluginBinding
{
    std::uint32_t plugin = 0; ///< PluginId::value
    PluginControlBlock* block = nullptr;
    bool panicBypass =
        true; ///< WS-050 (c): como PlanStep::panicBypass (el recall no saca del seco un plugin en pánico)
};
// --- WS-056 ---
struct SendBinding
{
    std::uint32_t send = 0; ///< NodeId::value del nodo Send
    GainControlBlock* block = nullptr;
    bool panicMute = false; ///< WS-050: como PlanStep::panicMute (el recall no debe abrir un envío silenciado)
};
// --- fin WS-056 ---
} // namespace graph_detail

/// Grafo listo para el audio (declarado opaco en GraphExchange.h). No se copia ni se mueve: los punteros de
/// bufferLanes y blockChannels apuntan a su propia memoria.
/// @thread construido y destruido en main; leído sólo por audio mientras está vivo @owner GraphExchange @blocking rt
class CompiledGraph
{
public:
    CompiledGraph() = default;
    CompiledGraph(const CompiledGraph&) = delete;
    CompiledGraph& operator=(const CompiledGraph&) = delete;
    ~CompiledGraph();

    std::uint64_t generation = 0; ///< la fija GraphExchange::publish()
    int maxBlock = 0;             ///< muestras por buffer; AudioGraph::render() trocea bloques mayores
    double sampleRate = 48000.0;  ///< formato con el que se compiló (rampas de control y medidores)
    int controlRampSamples = 1;   ///< rampa de ganancia, mute y bypass (kHostControlRampMs)
    int panicRampSamples = 1;     ///< WS-050: cruce del pánico en plugins y envíos a bus (kPanicRampMs)
    std::vector<graph_detail::PlanStep> steps;
    std::vector<graph_detail::PlanEdge> edges; ///< agrupadas por paso de origen, en orden de empuje
    std::vector<int> physical;                 ///< canales físicos desde 1 de PhysicalInput/PhysicalOutput
    std::uint32_t numBuffers = 0;              ///< buffers del pool por vida útil
    std::vector<float> bufferPool;             ///< numBuffers * kLanesPerBuffer * maxBlock muestras
    std::vector<float*> bufferLanes;           ///< [buffer * kLanesPerBuffer + lane]
    std::vector<float*> blockChannels;         ///< por Plugin: lanes Main y después lanes de Sidechain
    std::vector<float> scratch;                ///< kLanesPerBuffer * maxBlock: salida de líneas y seco del bypass
    float* scratchLanes[graph_detail::kLanesPerBuffer] = {};
    std::vector<float> fadeScratch; ///< kLanesPerBuffer * maxBlock: entrada fundida de una línea en transición
    float* fadeScratchLanes[graph_detail::kLanesPerBuffer] = {};
    std::vector<float>
        tapScratch; ///< kLanesPerBuffer * maxBlock: lectura de una línea de toma (la comparten sus tomas)
    float* tapScratchLanes[graph_detail::kLanesPerBuffer] = {};
    std::vector<graph_detail::EdgeIdentity> identities;        ///< identidades de contenido, ordenadas (id, índice)
    std::vector<graph_detail::NodeIdentity> nodeIdentities;    ///< identidades locales de los pasos, ordenadas
    std::vector<graph_detail::ChannelBinding> channelControls; ///< ordenadas por canal (las enlaza AudioGraph)
    std::vector<graph_detail::PluginBinding> pluginControls;   ///< ordenadas por plugin (las enlaza AudioGraph)
    std::vector<graph_detail::SendBinding> sendControls;       ///< WS-056: ordenadas por envío (recall de envíos)
    /// WS-211: bloques de las ganancias de entrada que enlazan los pasos (PlanStep::stageGain es el índice). Los
    /// prestan los ChannelStageBlock estables de AudioGraph.
    std::vector<graph_detail::GainControlBlock*> stageControls;
    // Estado de transición: lo escribe el audio en markTransition() (bloque de escenificación) y lo leen los bloques de
    // fundido. Preasignado aquí para no asignar en el audio.
    std::vector<std::uint8_t> edgeFade;  ///< por conexión: kFadeWrite | kFadeRead
    std::vector<std::uint8_t> stepKept;  ///< por paso: 1 si el nodo existe con la misma identidad en el otro grafo
    std::vector<std::uint32_t> stepPeer; ///< por paso: el mismo nodo en el otro grafo de la transición, o kNoIndex
    std::vector<std::uint8_t> stepFade;  ///< por paso: kFadeWrite = se funde lo que escribe en su línea de toma
    /// Por paso (plan entrante): línea de toma del mismo nodo en el plan vivo si es otra (creció). Al acabar el último
    /// bloque del fundido de salida el audio copia su historial a la nueva, así las tomas siguen sin hueco.
    std::vector<graph_detail::DelayLine*> tapCopyFrom;
    /// WS-050 (c): por paso (plan entrante), lo mismo para la línea del seco del pánico de una entrada que creció.
    std::vector<graph_detail::DelayLine*> panicCopyFrom;
    std::uint64_t planHash = 0;    ///< huella del plan para comprobar el determinismo (T30)
    int* destroyCounter = nullptr; ///< tests: se incrementa al destruir (T17)

    /// Lanes del buffer `buffer`. @thread audio @blocking rt
    [[nodiscard]] float* const* lanesOf(std::uint32_t buffer) const noexcept
    {
        return bufferLanes.data() + static_cast<std::size_t>(buffer) * graph_detail::kLanesPerBuffer;
    }
};

/// WS-211 (QA N3): ¿apunta todo `PlanStep::stageGain` a un bloque de `stageControls` (o vale kNoIndex)? Lo comprueba
/// main al construir el plan (AudioGraphImpl::bind): el ejecutor no repite la comprobación por bloque. Si falla, el
/// plan deja esos pasos sin ganancia de etapa en lugar de leer fuera de la tabla. @thread main @blocking no
[[nodiscard]] inline bool stageIndicesValid(const CompiledGraph& graph) noexcept
{
    for (const graph_detail::PlanStep& step : graph.steps)
        if (step.stageGain != graph_detail::kNoIndex && step.stageGain >= graph.stageControls.size())
            return false;
    return true;
}

/// WS-211 (QA H7): deja sin ganancia de etapa (kNoIndex) los pasos cuyo índice cae fuera de `stageControls`; devuelve
/// cuántos corrigió. Es lo que ejecuta `bind()` en Release, donde el `assert` no existe. @thread main @blocking no
inline std::size_t clearInvalidStageIndices(CompiledGraph& graph) noexcept
{
    std::size_t fixed = 0;
    for (graph_detail::PlanStep& step : graph.steps)
        if (step.stageGain != graph_detail::kNoIndex && step.stageGain >= graph.stageControls.size())
        {
            step.stageGain = graph_detail::kNoIndex;
            ++fixed;
        }
    return fixed;
}
} // namespace backlinedsp
