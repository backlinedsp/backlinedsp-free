#pragma once

// Descripción de drivers ASIO sin buffers ni stream (WS-022). juce::ASIOAudioIODevice, al crearse, hace lo que Cubase:
// createBuffers "de prueba" + start + 80 ms + stop; y si se destruye sin haber llamado a open() libera el driver sin
// disposeBuffers() (buffersCreated sólo se pone a true en open()). Con el Steinberg built-in ASIO Driver eso deja vivo
// el hilo de streaming del driver tras Release() y el proceso cae (SEGFAULT de WS-034; pila en
// la medición de WS-022). Aquí sólo se consultan metadatos: CoCreateInstance, init, getChannels,
// getChannelInfo, getBufferSize, canSampleRate, getSampleRate y Release, cada llamada al driver bajo SEH. Las funciones
// puras replican el cálculo de JUCE para que lo descrito coincida con lo que open() acepta. No es API pública.

#include "backlinedsp/audio/AudioDevice.h"

#include <string>
#include <vector>

namespace backlinedsp::audio_detail
{
/// Tamaños de buffer que ofrece JUCE para (min, max, preferido, granularidad) del driver, como
/// ASIOAudioIODevice::addBufferSizes: granularidad ≥ 0 → múltiplos (mínimo 16) hasta 6400; < 0 → potencias de 2.
/// @thread any @owner devuelve una copia @blocking no
std::vector<int> asioBufferSizes(long minSize, long maxSize, long preferredSize, long granularity);

/// Nombres de canal como los da JUCE: sin espacios a los lados y, si se repiten, numerados ("Out (1)", "Out (2)").
/// @thread any @owner devuelve una copia @blocking no
std::vector<std::string> asioChannelNames(std::vector<std::string> raw);

/// Tasas que JUCE prueba con canSampleRate(): 8000, 11025 y 12000 por potencias de 2 hasta 768 kHz, ordenadas.
/// @thread any @owner referencia estática @blocking no
const std::vector<double>& asioCandidateSampleRates();

/// ¿Está compilada la sonda (Windows con JUCE_ASIO=1)? @thread any @owner valor @blocking no
bool asioProbeAvailable();

/// Describe el driver `name` (nombre de HKLM\SOFTWARE\ASIO, el mismo que lista JUCE). Si el hilo es MTA, lo hace en un
/// hilo STA temporal. Rellena canales, tasas, buffers, tasa actual, método DriverQuery y error (driver inexistente, no
/// inicializa porque falta la interfaz, o falló bajo SEH); no pone canales por defecto ni avisos (DeviceCatalog).
/// @thread any (serializar con enumerationMutex()) @owner devuelve una copia @blocking sí (carga e inicia el driver)
AudioDeviceDescription describeAsioDriver(const std::string& name);
} // namespace backlinedsp::audio_detail
