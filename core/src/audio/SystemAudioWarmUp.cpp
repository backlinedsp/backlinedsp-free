// WS-241: calentamiento de CoreMIDI y del HAL de CoreAudio fuera del hilo de órdenes. Ver SystemAudioWarmUp.h.

#include "audio/SystemAudioWarmUp.h"

#include <atomic>

#if defined(__APPLE__)
#include <CoreAudio/CoreAudio.h>
#include <CoreMIDI/CoreMIDI.h>
#endif

namespace backlinedsp::audio_detail
{
namespace
{
std::atomic<bool>& warmedUp() noexcept
{
    static std::atomic<bool> done{false};
    return done;
}
} // namespace

bool systemAudioNeedsWarmUp() noexcept
{
#if defined(__APPLE__)
    return !warmedUp().load(std::memory_order_acquire);
#else
    return false;
#endif
}

void warmUpSystemAudio()
{
#if defined(__APPLE__)
    // CoreMIDI: cualquier llamada inicializa la conexión del proceso con el servidor (la espera de MIDIClientCreate).
    (void)MIDIGetNumberOfSources();
    // HAL: la primera consulta carga el HAL y sus complementos; después JUCE escanea en main sin esperar.
    const AudioObjectPropertyAddress devices{kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal,
                                             kAudioObjectPropertyElementMain};
    UInt32 size = 0;
    (void)AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &devices, 0, nullptr, &size);
#endif
    warmedUp().store(true, std::memory_order_release);
}
} // namespace backlinedsp::audio_detail
