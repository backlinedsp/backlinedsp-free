#pragma once

// Modelo de snapshot v1 (ADR-0004 §6): parámetros normalizados, bypass y ganancia/mute por canal, sin blobs, para que
// el recall pase por el modelo de parámetros y se aplique en un único bloque.

#include "backlinedsp/Ids.h"
#include "backlinedsp/graph/Rack.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace backlinedsp
{
/// Alcance del snapshot. v1 sólo tiene recall total; el alcance por rack/nodo/parámetro y la lista "safe" son de Pro
/// (post-v1) y no cambian schemaVersion (ADR-0004 §6). @thread any @owner valor @blocking rt
enum class SnapshotScope : std::uint8_t
{
    All
};

/// Disparo por MIDI Program Change: canal 1-16 y programa 0-127 en valor crudo (ADR-0004 §6).
/// @thread any @owner valor @blocking rt
struct MidiProgramChange
{
    int channel = 1;
    int program = 0;

    friend constexpr bool operator==(const MidiProgramChange&, const MidiProgramChange&) noexcept = default;
};

/// Valor guardado de un parámetro. @thread any @owner valor @blocking rt
struct SnapshotParam
{
    ParamId id;
    float value = 0.0f; ///< normalizado 0..1
};

/// Estado guardado de un plugin. @thread any @owner valor @blocking no
struct SnapshotPlugin
{
    PluginId plugin;
    bool bypass = false;
    std::vector<SnapshotParam> params;
    std::string unknown; ///< claves JSON que esta versión no entiende (objeto serializado; ADR-0004 §2), al final
};

/// Estado guardado de un canal. @thread any @owner valor @blocking rt
struct SnapshotChannel
{
    ChannelId channel;
    float gainDb = 0.0f;
    bool mute = false;
    std::string unknown; ///< claves JSON desconocidas de la entrada (ver SnapshotPlugin::unknown)
};

/// Nivel guardado de un envío (nodo Host "ndN"). @thread any @owner valor @blocking rt
struct SnapshotSend
{
    NodeId node;
    float gainDb = 0.0f;
    bool mute = false;
    std::string unknown; ///< claves JSON desconocidas de la entrada (ver SnapshotPlugin::unknown)
};

/// Un snapshot. La lista vive en SessionModel::snapshots; SnapshotEngine la captura y la recalla.
/// @thread main @owner SessionModel @blocking no
struct Snapshot
{
    SnapshotId id;
    std::string name;
    SnapshotScope scope = SnapshotScope::All;
    std::optional<MidiProgramChange> trigger;
    std::vector<SnapshotChannel> channels;
    std::vector<SnapshotPlugin> plugins;
    // Aditivos de WS-024, al final para no romper la inicialización posicional.
    std::string color;               ///< "#RRGGBB"; vacío = sin color (barra de snapshots)
    std::string keyTrigger;          ///< tecla textual ("F1", "ctrl+1"); vacío = ninguna; la UI la interpreta
    std::vector<SnapshotSend> sends; ///< niveles de envío (el recall en caliente es de WS-019)
    // WS-192: claves que esta versión no entiende, conservadas tal cual al guardar (ADR-0004 §2). Objetos JSON
    // serializados, vacíos si no hay nada; ninguno se publica por el protocolo ni se toca en el recall.
    std::string unknown; ///< claves desconocidas del propio snapshot
    std::optional<std::string>
        unknownScope;               ///< `scope` presente y distinto de "all" (incluso ""), tal cual; actúa como All
    std::string triggerUnknown;     ///< claves desconocidas de `trigger` (p. ej. un disparo OSC de la Pro)
    std::string triggerMidiUnknown; ///< claves desconocidas de `trigger.midi`
    std::string
        triggerForeignMidi; ///< `trigger.midi` entero cuyo `type` no es programChange; no dispara, se reescribe igual
};
} // namespace backlinedsp
