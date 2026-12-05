#pragma once

// Ids y rangos de los parámetros del plugin de tortura (WS-020). Los tests del host los leen por estos mismos ids.

namespace backlinedsp::torture
{
namespace id
{
inline constexpr const char* latency = "latency";
inline constexpr const char* latencyFromAudio = "latencyFromAudio";
inline constexpr const char* tail = "tail";
inline constexpr const char* cpuBurn = "cpuBurn";
inline constexpr const char* hangMs = "hangMs";
inline constexpr const char* allocInProcess = "allocInProcess";
inline constexpr const char* output = "output";
inline constexpr const char* crashOn = "crashOn";
inline constexpr const char* armed = "armed";
inline constexpr const char* gain = "gain";
inline constexpr const char* processAllocs = "processAllocs"; ///< sólo lectura: asignaciones hechas dentro de process
} // namespace id

inline constexpr int kMaxLatency = 16384;
inline constexpr int kMaxHangMs = 5000;
inline constexpr int kMaxCounter = 1'000'000;
inline constexpr int kStateVersion = 1;

enum class OutputMode : int
{
    Passthrough = 0,
    Silence = 1,
    Nan = 2,
    Dc = 3
};

enum class CrashOn : int
{
    None = 0,
    Load = 1,
    Prepare = 2,
    Process = 3,
    Editor = 4
};
} // namespace backlinedsp::torture
