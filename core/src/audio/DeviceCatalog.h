#pragma once

// Catálogo de dispositivos de AudioEngine (WS-022), sin JUCE: lista, resuelve y describe sobre DeviceBackend. La
// implementación JUCE de los backends vive en JuceAudioEngine.cpp; los tests usan uno simulado. Todas las operaciones
// van serializadas con enumerationMutex(), de proceso: dos AudioEngine (el del motor y el de una pantalla) o dos hilos
// (main y el de sondas) nunca enumeran a la vez. No es API pública.

#include "backlinedsp/audio/AudioDevice.h"

#include <cstddef>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp::audio_detail
{
/// Un tipo de dispositivo visto por el catálogo. El catálogo la llama siempre con enumerationMutex() tomado.
/// @thread el que llame al catálogo (main o el hilo de sondas) @owner quien crea el catálogo @blocking ver métodos
class DeviceBackend
{
public:
    virtual ~DeviceBackend() = default;

    /// Nombre del tipo ("ASIO", "Windows Audio"...). @blocking no
    virtual std::string name() const = 0;

    /// Reescanea y devuelve los nombres sin crear dispositivos ni cargar drivers. @blocking sí (milisegundos)
    virtual AudioBackendDevices scan() = 0;

    /// Los nombres del último scan(), sin reescanear. El catálogo la usa sin el candado de enumeración cuando otro hilo
    /// lo tiene: la implementación debe aguantar un scan() simultáneo (JuceTypeBackend: candado corto de las listas).
    /// Requiere un scan() previo. @blocking no (como mucho, lo que dure un scan() en curso)
    virtual AudioBackendDevices peek() const = 0;

    /// Describe el par ya resuelto (nombres del último scan(); vacío = ese lado no se usa). Rellena canales, tasas,
    /// buffers, tasa actual, método y error; el catálogo completa backend, dispositivos, canales por defecto, avisos y
    /// tiempo. @blocking sí (carga el driver o crea el objeto de dispositivo)
    virtual AudioDeviceDescription describe(const std::string& input, const std::string& output) = 0;
};

/// Canales por defecto (desde 1) de un lado con `count` canales: los dos primeros, uno si es mono, ninguno si no hay.
/// @thread any @owner devuelve una copia @blocking no
std::vector<int> defaultChannels(std::size_t count);

/// Tasa por defecto de una lista: 48 kHz si está, si no 44,1 kHz, si no la primera ≥ 44,1 kHz, si no la primera.
/// @thread any @owner sin transferencia @blocking no
double pickDefaultSampleRate(const std::vector<double>& rates);

/// Par resuelto contra lo que hay en esta máquina. @thread any @owner valor @blocking no
struct ResolvedDevices
{
    std::string backend;
    std::string input;
    std::string output;
    std::vector<std::string> warnings;
    std::vector<std::string> warningCauses; ///< fase 4: la causa de cada aviso, del mismo tamaño que `warnings`
};

/// Resuelve el par pedido (ADR-0004: "si el dispositivo no existe se usa el de la máquina y se avisa"):
///  - backend inexistente (`requested` nulo): el del sistema (`system`) con sus dispositivos por defecto;
///  - dispositivo inexistente en un backend con dispositivo del sistema (WASAPI, DirectSound, CoreAudio): ese lado pasa
///    al dispositivo por defecto del mismo backend;
///  - dispositivo inexistente en un backend sin dispositivo del sistema (ASIO): el backend del sistema y sus defectos.
/// Un lado vacío en `wanted` sigue vacío. Cada sustitución deja un aviso en español. Pura.
/// @thread any @owner devuelve una copia @blocking no
ResolvedDevices resolveDevices(const AudioDeviceSetup& wanted, const AudioBackendDevices* requested,
                               const AudioBackendDevices& system);

/// Configuración a partir de la preferencia de una sesión (ADR-0004: `deviceHint` con un solo nombre). En backends
/// dúplex (ASIO) el nombre va a los dos lados; en los que separan entrada y salida, al lado o lados donde exista y el
/// otro lado al dispositivo del sistema. Si no existe en ninguno, queda como salida para que resolveDevices() avise.
/// @thread any @owner devuelve una copia @blocking no
AudioDeviceSetup setupFromPreference(std::string_view type, std::string_view name, double sampleRate, int bufferSize,
                                     const AudioBackendDevices& names);

/// Candado de proceso de toda enumeración/descripción y de las operaciones de main que leen las listas de los tipos
/// de dispositivo. Recursivo: openDevice() lo toma y puede describir dentro.
/// @thread any @owner estático @blocking sí (espera a la enumeración en curso)
std::recursive_mutex& enumerationMutex();

/// Lista y describe sobre un conjunto de backends. @thread any (serializado) @owner el motor @blocking ver métodos
class DeviceCatalog
{
public:
    /// `backends`: se llama con el candado tomado cada vez que hace falta la lista; el primero es el del sistema.
    /// @thread main @owner toma la función @blocking no
    explicit DeviceCatalog(std::function<std::vector<DeviceBackend*>()> backends);

    /// Nombres de los backends (la lista no cambia tras crearse). @thread any @owner devuelve una copia @blocking no
    std::vector<std::string> backendNames();

    /// Nombres de un backend. Si el candado está libre reescanea; si otro hilo está describiendo, devuelve sin esperar
    /// lo que ese hilo acaba de escanear (main nunca se queda parado tras una sonda de WASAPI exclusivo: el latido da
    /// el motor por colgado en ~1 s). Backend inexistente = `backend` vacío.
    /// @thread any @owner devuelve una copia @blocking no (ms si reescanea)
    AudioBackendDevices names(std::string_view backend);

    /// Cada dispositivo del backend descrito (entrada, salida o ambos), como AudioEngine::listDevices.
    /// @thread any @owner devuelve una copia @blocking sí (un describe por dispositivo)
    std::vector<AudioDeviceInfo> listDevices(std::string_view backend);

    /// Resuelve y describe el par de `setup` (ver resolveDevices); el dispositivo abierto sale de la caché.
    /// @thread any @owner devuelve una copia @blocking sí (describe)
    AudioDeviceDescription describe(const AudioDeviceSetup& setup);

    /// El motor abrió un dispositivo: describe() y listDevices() lo devuelven desde aquí sin crear otra instancia del
    /// driver (en ASIO, dos instancias del mismo driver no conviven). @thread main @owner copia @blocking sí (candado)
    void setOpenDevice(const AudioDeviceDescription& description);

    /// @thread main @owner sin transferencia @blocking sí (candado)
    void clearOpenDevice();

private:
    DeviceBackend* find(const std::vector<DeviceBackend*>& list, std::string_view name) const;
    const AudioDeviceDescription* openMatch(std::string_view backend, const std::string& input,
                                            const std::string& output) const;
    AudioDeviceDescription describeResolved(DeviceBackend& backend, const AudioBackendDevices& names,
                                            const std::string& input, const std::string& output);

    std::function<std::vector<DeviceBackend*>()> backends_;
    std::optional<AudioDeviceDescription> open_;
};
} // namespace backlinedsp::audio_detail
