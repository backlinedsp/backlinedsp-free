#pragma once

// Captura y recall de snapshots (WS-019). Recall atómico: el estado destino se construye en main y se aplica entero al
// inicio de un único bloque de audio. Disparo por MIDI Program Change: el control MIDI (WS-018) recibe el
// mensaje en el hilo MIDI, lo pasa a main y allí llama a findSnapshotByTrigger() y recall().

#include "backlinedsp/graph/AudioGraph.h"
#include "backlinedsp/snapshots/Snapshot.h"

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace backlinedsp
{
/// Qué pasó en un recall. @thread main @owner valor @blocking no
struct RecallReport
{
    int paramsQueued = 0;                 ///< valores que irán en el bloque del recall
    std::vector<PluginId> missingPlugins; ///< en el snapshot pero sin instancia (faltante o inactiva)
    int unknownParams = 0;                ///< ids que el plugin ya no publica
    bool appliedImmediately = false;      ///< el callback estaba parado: se aplicó desde main
};

/// Motor de snapshots sobre AudioGraph. @thread main @owner composition root del motor @blocking no
class SnapshotEngine
{
public:
    virtual ~SnapshotEngine() = default;

    /// Captura el estado actual: valores normalizados de los parámetros publicados (salvo ReadOnly), bypass de cada
    /// plugin y ganancia/mute de cada canal activo. @thread main @owner devuelve una copia @blocking no (lee cachés
    /// atómicas; asigna)
    virtual Snapshot capture(SnapshotId id, std::string name) const = 0;

    /// Recall total (v1): construye un RecallPlan y lo entrega a AudioGraph::submitRecall(). Lo que falte se ignora y
    /// se cuenta en el informe. @thread main @owner sin transferencia @blocking no
    virtual RecallReport recall(const Snapshot& snapshot) = 0;
};

/// Snapshot cuyo disparador coincide con `message`; el primero en orden de lista si hay varios. Pura.
/// @thread any @owner valor @blocking no
std::optional<SnapshotId> findSnapshotByTrigger(std::span<const Snapshot> snapshots, MidiProgramChange message);

/// Crea el motor (WS-019). @thread main @owner el llamante recibe la propiedad; `graph` debe vivir más @blocking no
std::unique_ptr<SnapshotEngine> createSnapshotEngine(AudioGraph& graph);
} // namespace backlinedsp
