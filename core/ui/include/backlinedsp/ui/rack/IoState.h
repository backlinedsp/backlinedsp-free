#pragma once

// Estado de la pantalla I/O (WS-034). Datos puros, sin JUCE: lo publica la fuente (MockEngine hoy, el protocolo del
// motor mañana) dentro de RackState. Reutiliza los tipos de dispositivo de core/audio.

#include "backlinedsp/audio/AudioDevice.h"
#include "backlinedsp/ui/rack/CutsModel.h"

#include <cstdint>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
/// Fase de la prueba de loopback ("mide tu latencia real"). La medida la hace el motor; la UI sólo la lanza y la lee.
enum class LoopbackPhase : std::uint8_t
{
    Idle,      ///< sin medir todavía
    Measuring, ///< en curso
    Done,      ///< hay resultado
    NoSignal   ///< no volvió señal: falta el cable salida -> entrada
};

struct LoopbackResult
{
    LoopbackPhase phase = LoopbackPhase::Idle;
    float latencyMs = 0.0f;
    int latencySamples = 0;
    // WS-054 (b): lo que añade la medida real del motor (`engine.audio.loopback`). Con `detailed` falso (el mock
    // antiguo, un motor sin desglose) sólo valen fase, ms y muestras.
    bool detailed = false;
    float reportedMs = 0.0f;   ///< latencia que informa el driver (entrada + salida)
    int hostAddedSamples = 0;  ///< medido - informado: lo que nadie declara (puede ser negativo)
    float confidenceDb = 0.0f; ///< pico sobre fondo
    int output = 0;            ///< canal físico de salida usado (desde 1; 0 = no consta)
    int input = 0;             ///< canal físico de entrada usado (desde 1; 0 = no consta)
    std::string error;         ///< motivo en `Idle` ("medida cancelada"); vacío = ninguno
    /// WS-334 (3b): `error` con forma, JSON de la causa `{"code","args"}` (`errorArgs.cause` del motor); vacío = sin
    /// forma. Sólo se usa para MOSTRAR (`composeStatusText`); `error` sigue siendo la identidad.
    std::string errorCause;

    friend bool operator==(const LoopbackResult&, const LoopbackResult&) = default;
};

/// Ajustes y estado del dispositivo. La tasa y el buffer vigentes están en RackState::sampleRate / bufferSize.
struct IoState
{
    EngineState engine = EngineState::Closed;
    std::string backend;    ///< tipo: "ASIO", "Windows Audio (Exclusive Mode)"...
    std::string deviceName; ///< vacío = ninguno; la salida, o la entrada si no hay salida
    std::string
        inputDevice; ///< WS-034 (b): entrada elegida (en ASIO y CoreAudio, igual que outputDevice); vacío = ninguna
    std::string outputDevice;             ///< WS-034 (b): salida elegida; vacío = ninguna
    std::vector<std::string> inputNames;  ///< canales físicos de entrada, en orden (se numeran desde 1)
    std::vector<std::string> outputNames; ///< canales físicos de salida
    std::vector<double> sampleRates;      ///< las que ofrece el dispositivo
    std::vector<int> bufferSizes;
    float reportedLatencyMs = 0.0f; ///< entrada + salida informada por el driver
    std::uint64_t xruns = 0;        ///< cortes de audio que cuentan (= `cuts.total`)
    double engineSampleRate =
        0.0; ///< WS-153 (c): `engine.audio.sampleRate` (el del motor, no el de la sesión); 0 = no consta
    int engineBufferSize = 0; ///< `engine.audio.effectiveBufferSize` (o `bufferSize`); 0 = no consta
    CutsSummary cuts;         ///< WS-153: desglose, desde cuándo y último corte (`engine.audio.xruns`)
    float openTimeMs = 0.0f;  ///< lo que tardó el último open()
    std::string lastError;
    std::string lastErrorCause; ///< WS-334 (3b): `lastError` con forma (JSON de `{"code","args"}`); vacío = sin forma
    std::vector<std::string> warnings; ///< WS-034 (b): avisos de la descripción ("no existe la salida 'X': se usa 'Y'")
    /// WS-334 (4c): la causa de cada aviso (JSON de `{"code","args"}`, vacío = sin forma), del mismo tamaño que
    /// `warnings`; vacía si el motor no la manda. Sólo compone el texto (`engine.status.audio.deviceWarning`).
    std::vector<std::string> warningCauses;
    LoopbackResult loopback;

    friend bool operator==(const IoState&, const IoState&) = default;
};
} // namespace backlinedsp::ui
