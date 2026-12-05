#pragma once

// WS-159 (fase b): modelo de la medida de procesos (sin JUCE; todo se prueba sin ventanas). El motor ya muestrea y
// publica la lista (`system.processes {top, sort}`, docs/protocol.md); aquí sólo están los tipos de la respuesta y la
// cadena de `sort` del protocolo. Es la parte de MEDIDA, que se queda en `core/` (ADR-0015, D3):
// `IRackSource::requestProcesses`, `IRackSource::processes()` y los procesos de cada corte. WS-261 (parte c de WS-190):
// la PRESENTACIÓN (textos de CPU y memoria, orden estable, «hay coincidencias con los cortes», la frase del detalle de
// un corte y la pestaña «Procesos») pasó a la edición de pago (módulo de interfaz de esa edición).
// @thread main

#include <cstdint>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
/// Criterio con el que el motor ordena Y recorta la lista (`sort` de `system.processes`).
enum class ProcessSort : std::uint8_t
{
    Cpu,
    Memory
};

/// Un proceso de la respuesta (`processes[]`). Sólo nombre del ejecutable, pid, CPU y memoria: el motor no publica
/// rutas ni usuarios.
struct ProcessInfo
{
    std::string name;
    std::int64_t pid = 0;
    double cpuPercent = 0.0; ///< sobre el total de la máquina (100 = todos los núcleos)
    double memoryMb = 0.0;
    bool self = false; ///< BacklineDSP (la interfaz o el motor): nunca se marca como sospechoso
    friend bool operator==(const ProcessInfo&, const ProcessInfo&) = default;
};

/// Respuesta a `system.processes` ya interpretada. No va en RackState: las vistas la leen cuando `seq` cambia.
struct ProcessesSnapshot
{
    std::uint64_t seq = 0;  ///< sube con cada respuesta (buena o mala)
    bool loaded = false;    ///< ya llegó alguna respuesta buena
    bool ok = true;         ///< la última respuesta fue buena
    std::string error;      ///< motivo si !ok
    bool supported = true;  ///< `false`: el sistema no permite ver los procesos (macOS por ahora)
    bool warmingUp = false; ///< primera respuesta: aún no hay dos muestras
    ProcessSort sort = ProcessSort::Cpu;
    int intervalMs = 2000;
    double cpuTotalPercent = -1.0; ///< < 0 = no se sabe (`null`)
    std::string wallTime; ///< hora local legible de la muestra («2026-11-12T21:07:44.123+01:00»); vacía = no se sabe
    std::vector<ProcessInfo> processes;
    friend bool operator==(const ProcessesSnapshot&, const ProcessesSnapshot&) = default;
};

namespace procs
{
/// Cadena de `sort` del protocolo.
[[nodiscard]] const char* sortKey(ProcessSort sort) noexcept;
} // namespace procs
} // namespace backlinedsp::ui
