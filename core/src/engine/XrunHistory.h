#pragma once

// WS-153: historial de cortes de audio del motor, en main. Lo alimenta el AudioHost con los cortes clasificados del
// AudioEngine (takeXrunCuts) y con marcas propias (reinicio del contador, dispositivo abierto, perdido y recuperado).
// Acotado a kXrunHistoryCapacity entradas: al llenarse se pierden las más antiguas y quien pide desde un `seq` ya
// perdido recibe cuántas (`dropped`). Se publica por `audio.xrunLog {sinceSeq}` y en el informe de diagnóstico, y cada
// entrada se escribe también como una línea del registro en disco (XrunDiskLog, rotativo, escrito por main). Nunca toca
// el hilo de audio. Puro salvo XrunDiskLog (disco). No es API pública.

#include "backlinedsp/audio/AudioDevice.h"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace backlinedsp
{
/// Entradas que guarda el historial (y como mucho las que devuelve `audio.xrunLog`).
inline constexpr std::size_t kXrunHistoryCapacity = 200;

/// Tamaño a partir del cual el registro en disco rota (`audio-cuts.log` -> `audio-cuts.1.log` …).
inline constexpr std::uintmax_t kXrunLogMaxBytes = 256 * 1024;

/// Archivos rotados que se conservan además del actual.
inline constexpr int kXrunLogKeep = 2;

/// Texto reservado por entrada del historial (backend, dispositivo, motivo): nombres más largos asignan al añadirse.
inline constexpr std::size_t kXrunEntryTextReserve = 64;
/// Reserva del texto de la causa de un corte `DeviceLost` (fase 4): la mayoría caben; una con un `detail` largo asigna
/// en main.
inline constexpr std::size_t kXrunCauseReserve = 160;

/// Qué es una entrada del historial. @thread any @owner valor @blocking rt
enum class XrunEntryKind : std::uint8_t
{
    Cut,           ///< un corte de audio (XrunEntry::cut)
    Reset,         ///< el usuario puso el contador a cero (`audio.resetXruns`)
    DeviceOpened,  ///< se abrió un dispositivo (los contadores empiezan de cero)
    DeviceLost,    ///< el dispositivo se perdió (el motor lo reintenta)
    DeviceRestored ///< el dispositivo volvió (los contadores empiezan de cero)
};

/// Texto de XrunEntryKind para el protocolo ("cut", "reset", "deviceOpened", "deviceLost", "deviceRestored").
/// @thread any @owner valor @blocking rt
const char* toString(XrunEntryKind kind) noexcept;

/// Texto de XrunKind para el protocolo ("overload", "late", "driver", "startup", "interruption").
/// @thread any @owner valor @blocking rt
const char* toString(XrunKind kind) noexcept;

/// Texto de XrunSource ("callback", "gap", "driver"). @thread any @owner valor @blocking rt
const char* toString(XrunSource source) noexcept;

/// Una entrada del historial. @thread main @owner valor @blocking no
struct XrunEntry
{
    std::uint64_t seq = 0; ///< desde 1, creciente en la vida del motor
    XrunEntryKind kind = XrunEntryKind::Cut;
    std::uint64_t atMs = 0;      ///< reloj del motor (el de `pong.clockMs`)
    std::int64_t wallTimeMs = 0; ///< hora de pared en ms desde 1970-01-01 UTC
    XrunCut cut;                 ///< sólo en Cut
    // Marcas de dispositivo (DeviceOpened; DeviceLost/DeviceRestored llevan backend y nombre)
    std::string backend;
    std::string device;
    double sampleRate = 0.0;
    int bufferSize = 0;
    std::string reason; ///< DeviceLost: el motivo del motor; Reset: "user"
    /// WS-334 (fase 4): DeviceLost: la causa con forma de `reason` (JSON de `{"code", "args"}`); vacío = sin forma. El
    /// texto del disco sigue siendo `reason`.
    std::string reasonCause;
    /// WS-159: sólo en Cut y con el monitor de procesos activo: los procesos con más CPU al registrarse el corte
    /// (coincidencia en el tiempo, no causa demostrada). Vacío = el campo no aparece.
    std::vector<std::pair<std::string, double>> topProcesses;
};

/// Desde cuándo cuentan los contadores de `engine.audio.xruns`. @thread main @owner valor @blocking no
struct XrunSince
{
    std::uint64_t atMs = 0;      ///< reloj del motor
    std::int64_t wallTimeMs = 0; ///< hora de pared
    std::string reason;          ///< "open" (se abrió el dispositivo), "user" (audio.resetXruns), "deviceRestored"
};

/// @thread main @owner AudioHost @blocking no
class XrunHistory
{
public:
    /// Reserva las `capacity` entradas y el texto de cada una (kXrunEntryTextReserve) de una vez: después, añadir no
    /// asigna salvo textos más largos (el ciclo abrir/cerrar del dispositivo no deja memoria en main, WS-056).
    explicit XrunHistory(std::size_t capacity = kXrunHistoryCapacity);

    /// Añade una copia de `entry` con el `seq` siguiente y lo devuelve. Lleno, sustituye a la más antigua.
    std::uint64_t add(const XrunEntry& entry);

    struct Slice
    {
        std::vector<XrunEntry> entries; ///< con seq > sinceSeq, de más antigua a más reciente
        std::uint64_t lastSeq = 0;      ///< seq de la última entrada añadida (0 = ninguna)
        std::uint64_t dropped = 0;      ///< entradas con seq > sinceSeq que ya no están (se perdieron por el tope)
    };

    /// Entradas posteriores a `sinceSeq` (0 = todas las que quedan). @thread main @blocking no
    [[nodiscard]] Slice since(std::uint64_t sinceSeq) const;

    /// Las `count` más recientes, de más antigua a más reciente. @thread main @blocking no
    [[nodiscard]] std::vector<XrunEntry> latest(std::size_t count) const;

    /// El corte más reciente (nullptr si no hay ninguno en el historial). @thread main @blocking no
    [[nodiscard]] const XrunEntry* lastCut() const noexcept;

    [[nodiscard]] std::uint64_t lastSeq() const noexcept
    {
        return nextSeq_ - 1;
    }
    [[nodiscard]] std::size_t size() const noexcept
    {
        return count_;
    }
    [[nodiscard]] std::size_t capacity() const noexcept
    {
        return slots_.size();
    }

private:
    /// i-ésima entrada desde la más antigua (i < count_).
    [[nodiscard]] const XrunEntry& at(std::size_t i) const noexcept
    {
        return slots_[(head_ + i) % slots_.size()];
    }

    std::vector<XrunEntry> slots_; ///< anillo de tamaño fijo
    std::size_t head_ = 0;         ///< la más antigua
    std::size_t count_ = 0;
    std::uint64_t nextSeq_ = 1;
};

/// Hora local "2026-11-12T21:14:03.120+01:00" a partir de ms desde 1970 UTC. @thread any @blocking no
std::string formatLocalWallTime(std::int64_t wallTimeMs);

/// Entrada para `audio.xrunLog`, `engine.audio.xruns.last` y el informe. @thread any @owner copia @blocking no
/// WS-159: `withProcesses` = false omite `topProcesses` (el informe de diagnóstico no lleva nombres de programas).
nlohmann::json xrunEntryJson(const XrunEntry& entry, bool withProcesses = true);

/// `engine.audio.xruns.since`. @thread any @owner copia @blocking no
nlohmann::json xrunSinceJson(const XrunSince& since);

/// Una línea legible del registro en disco (sin salto final). @thread any @owner copia @blocking no
std::string xrunLogLine(const XrunEntry& entry);

/// Registro en disco rotativo: `<carpeta>/audio-cuts.log`, rota al pasar de `maxBytes` y conserva `keep` anteriores
/// (`audio-cuts.1.log` es el más reciente). Lo escribe main por lotes; un fallo de disco no se propaga (devuelve
/// false). Nunca crece sin límite: si no se puede rotar (otro programa tiene abierto el archivo, un destino ocupado),
/// se vacía y empieza con una línea que lo dice; si tampoco se puede vaciar, ese lote no se escribe.
/// @thread main @owner AudioHost @blocking sí (disco, como mucho una escritura por lote)
class XrunDiskLog
{
public:
    explicit XrunDiskLog(std::filesystem::path directory, std::uintmax_t maxBytes = kXrunLogMaxBytes,
                         int keep = kXrunLogKeep);

    /// Añade las líneas (cada una con su salto). false si no se pudo escribir (o se descartó el lote porque el
    /// archivo ya estaba en el tope y no se pudo rotar ni vaciar).
    bool append(const std::vector<std::string>& lines);

    [[nodiscard]] std::filesystem::path file() const;

    /// Veces que hubo que vaciar el archivo porque no se pudo rotar (tests y diagnóstico).
    [[nodiscard]] std::uint64_t truncations() const noexcept
    {
        return truncations_;
    }

private:
    enum class Room : std::uint8_t
    {
        Ok,        ///< cabe, o se rotó
        Truncated, ///< no se pudo rotar y se vació
        Blocked    ///< no se pudo rotar ni vaciar: este lote no se escribe
    };
    Room makeRoom();

    std::filesystem::path directory_;
    std::uintmax_t maxBytes_;
    int keep_;
    std::uint64_t truncations_ = 0;
};
} // namespace backlinedsp
