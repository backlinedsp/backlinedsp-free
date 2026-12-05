#pragma once

// WS-011: banco de pruebas del grafo. GraphRig = GraphCommitter + fakes preparados + un "hilo de audio" simulado que
// hace GraphExchange::acquire() y runPlan() sobre DeviceBlock sintéticos (sin dispositivo real).

#include "FakePlugin.h"
#include "backlinedsp/graph/Rack.h"
#include "graph/GraphCommitter.h"
#include "graph/PlanExecutor.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace backlinedsp::test
{
inline NodeId inNode(std::uint32_t channel)
{
    return makeNodeId(NodeSpace::ChannelInput, channel);
}
inline NodeId preNode(std::uint32_t channel)
{
    return makeNodeId(NodeSpace::ChannelPre, channel);
}
inline NodeId trimNode(std::uint32_t channel)
{
    return makeNodeId(NodeSpace::ChannelTrim, channel);
}
inline NodeId outNode(std::uint32_t channel)
{
    return makeNodeId(NodeSpace::ChannelOutput, channel);
}
inline NodeId plNode(std::uint32_t plugin)
{
    return makeNodeId(NodeSpace::Plugin, plugin);
}
inline NodeId ndNode(std::uint32_t number)
{
    return makeNodeId(NodeSpace::Host, number);
}

/// Canal de entrada lineal.
ChannelStrip linearChannel(std::uint32_t id, std::vector<int> inputs, std::vector<int> outputs,
                           std::vector<std::uint32_t> chain);

/// Canal bus lineal.
ChannelStrip busChannel(std::uint32_t id, int width, std::vector<int> outputs, std::vector<std::uint32_t> chain);

/// Envío post-fader (o pre) a un bus.
SendStrip sendToBus(std::uint32_t nd, std::uint32_t bus, bool preFader = false);

/// Envío post-fader a la key de un plugin.
SendStrip sendToKey(std::uint32_t nd, std::uint32_t plugin);

/// Salidas capturadas: por canal físico (índice 0 = canal 1), todas las muestras de los bloques procesados.
using Capture = std::vector<std::vector<float>>;

/// Entrada sintética: valor del canal físico `channel` (desde 1) en la muestra absoluta `sample`.
using InputFn = std::function<float(int channel, std::int64_t sample)>;

/// Impulso unidad en la muestra 0 de los canales indicados.
InputFn impulseAt(std::vector<int> channels);

class GraphRig
{
public:
    explicit GraphRig(int maxBlock = 64, int numInputs = 8, int numOutputs = 8,
                      std::size_t retireCapacity = kGraphRetireQueueCapacity);

    /// Crea y prepara un fake con el ancho dado (y su bus de sidechain si lo declara).
    FakePlugin& addPlugin(std::uint32_t id, int numChannels, FakePlugin::Config config = {});
    FakePlugin& plugin(std::uint32_t id);

    std::vector<graph_detail::PluginSlot> slots() const;
    CommitResult commit(const GraphDescription& description);
    CommitResult commitRack(const RackLayout& rack);
    CommitResult setOptions(const GraphCompileOptions& options);

    /// "Hilo de audio" simulado: acquire() + runPlan() durante `blocks` bloques de maxBlock muestras.
    Capture render(int blocks, const InputFn& input, std::vector<GraphFrame>* frames = nullptr);
    /// Como render() pero con un DeviceBlock dado (canales nullptr, etc.).
    void renderRaw(const DeviceBlock& block);

    graph_detail::GraphCommitter committer;
    int maxBlock;
    int numInputs;
    int numOutputs;

private:
    std::map<std::uint32_t, std::unique_ptr<FakePlugin>> plugins_;
    std::int64_t position_ = 0;
};

/// Nombre "from->to" (con ":sc" si es sidechain) de una conexión, para comparar con pdc_model.py.
std::string connectionName(const Connection& connection);

/// Retardos del informe como mapa nombre -> muestras.
std::map<std::string, int> delayMap(const LatencyReport& report);

/// PathLatency como mapa "chN" -> (samples, compensación).
std::map<std::string, std::pair<int, int>> pathMap(const LatencyReport& report);

/// in/out de un nodo en el informe.
std::optional<std::pair<int, int>> nodeLatency(const LatencyReport& report, NodeId node);

/// Muestras distintas de cero (|x| > 1e-6) de una señal: muestra -> valor.
std::map<std::int64_t, float> nonZero(const std::vector<float>& signal);

/// ¿Hay un aviso de ese tipo para ese nodo (y valor, si se da)?
bool hasWarning(const CommitResult& result, GraphWarningKind kind, NodeId node, std::optional<int> value = {});

/// Conexiones (por connectionName) que una transición before -> after funde de salida (identidades de `before` que
/// `after` no tiene), funde de entrada (al revés) o conserva. Mismo criterio que markTransition (ADR-0006 anexo A).
struct TransitionSets
{
    std::set<std::string> fadeOut;
    std::set<std::string> fadeIn;
    std::set<std::string> kept; ///< conexiones de `after` con la misma identidad que en `before`
};
TransitionSets transitionSets(const CompiledGraph& before, const GraphDescription& beforeDesc,
                              const CompiledGraph& after, const GraphDescription& afterDesc);

/// Registra un fake estéreo con id y configuración (lo usa buildScenario con GraphRig o con GraphHost).
using AddPluginFn = std::function<void(std::uint32_t id, const FakePlugin::Config& config)>;

/// Escenario del anexo F: 64 canales estéreo x 8 plugins + 8 envíos a 8 buses estéreo con 1 plugin. Registra los fakes
/// con `add` (latencias del repertorio de WS-003; `worst` añade 1074 en ch1) y devuelve el layout. Entradas 1-128,
/// salidas 1-128 (canales) y 129-144 (buses): hacen falta 128 entradas y 144 salidas. Plugins 1-520.
RackLayout buildScenario(const AddPluginFn& add, bool worst, bool zeroCost);

/// buildScenario() registrando los fakes en `rig`.
RackLayout buildScenario(GraphRig& rig, bool worst, bool zeroCost);
} // namespace backlinedsp::test
