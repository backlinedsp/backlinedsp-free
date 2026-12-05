#pragma once

// WS-241: las dos esperas síncronas del sistema que crear un AudioEngine de JUCE hacía en el hilo de órdenes del motor
// (macOS). El constructor de juce::AudioDeviceManager crea un cliente de CoreMIDI (MIDIClientCreate), que la primera
// vez en el proceso espera al servidor MIDI por XPC: 14 ms lo normal, 0,6-1,6 s medidos en esta máquina y 4750 ms con
// el servidor parado (WS-240). El primer escaneo de CoreAudio espera al HAL: 86-116 ms. Las dos esperas son de
// proceso y no dependen del hilo: hechas antes en un hilo propio, en main quedan en 0,1-0,2 ms. El cliente MIDI de JUCE
// se sigue creando en main (JUCE_ASSERT_MESSAGE_THREAD y avisos en el run loop de quien lo crea): aquí sólo se consulta
// CoreMIDI sin crear ningún cliente. No es API pública.

namespace backlinedsp::audio_detail
{
/// ¿Falta calentar los servicios de audio y MIDI del sistema en este proceso? macOS: true hasta que warmUpSystemAudio()
/// termina una vez. Resto de sistemas: siempre false (nada que calentar; Windows no cambia).
/// @thread any @owner sin transferencia @blocking no
bool systemAudioNeedsWarmUp() noexcept;

/// macOS: conecta el proceso con el servidor de CoreMIDI (MIDIGetNumberOfSources, sin crear cliente) y con el HAL de
/// CoreAudio (tamaño de la lista de dispositivos). No abre ni crea dispositivos. Resto de sistemas: nada.
/// @thread cualquiera salvo audio (pensada para un hilo propio) @owner sin transferencia @blocking sí (segundos con el
/// servidor MIDI parado)
void warmUpSystemAudio();
} // namespace backlinedsp::audio_detail
