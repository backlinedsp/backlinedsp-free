#pragma once

// Diagnóstico interno del motor de audio (WS-010): desglose de open() y contadores de ejecución que no caben en
// AudioEngineStatus. Lo implementa la versión JUCE de AudioEngine; tests y herramientas lo obtienen con dynamic_cast.
// Sin JUCE. No es API pública.

#include "audio/CadenceProbe.h"

#include <cstdint>
#include <string>
#include <vector>

namespace backlinedsp::audio_detail
{
/// Un intento de apertura con un tamaño de buffer. @thread main @owner valor @blocking no
struct OpenAttempt
{
    int requestedBufferSize = 0;
    int acceptedBufferSize = 0;    ///< lo que aceptó el driver
    double driverOpenMs = 0.0;     ///< AudioIODevice::open()
    double startMs = 0.0;          ///< AudioIODevice::start() (prepara y arranca el stream)
    double firstCallbackMs = -1.0; ///< de start() al primer callback; -1 si no llegó
    double probeMs = 0.0;          ///< calentamiento + sonda de cadencia
    CadenceVerdict cadence;
    std::uint64_t probeOverruns = 0;
    std::uint64_t probeGaps = 0;
    std::string error; ///< vacío si el driver abrió
};

/// Desglose del último open() (o reintento). @thread main @owner valor @blocking no
struct OpenDiagnostics
{
    double totalOpenMs = 0.0;
    bool retry = false; ///< reintento automático tras DeviceLost
    std::vector<OpenAttempt> attempts;
};

/// Contadores acumulados del motor. @thread main @owner valor @blocking no
struct EngineRuntimeStats
{
    std::uint64_t callbacks = 0;
    std::uint64_t samples = 0;
    std::uint64_t blocks = 0;
    std::uint64_t meterPublications = 0;
    std::uint64_t eventsDrained = 0;
    std::uint64_t eventsDropped = 0;
    std::uint64_t statusNotifications = 0;
    std::uint64_t reopenAttempts = 0;
    std::uint64_t driverErrors = 0;
    std::int64_t maxGapNs = 0;
    std::int64_t maxCallbackNs = 0;
    int samplesPerMeterPublication = 0;
};

/// @thread main @owner la implementación de AudioEngine @blocking no
class EngineDiagnosticsSource
{
public:
    virtual ~EngineDiagnosticsSource() = default;

    /// @thread main @owner devuelve una copia @blocking no
    virtual OpenDiagnostics lastOpenDiagnostics() const = 0;

    /// @thread main @owner devuelve una copia @blocking no
    virtual EngineRuntimeStats runtimeStats() const = 0;
};
} // namespace backlinedsp::audio_detail
