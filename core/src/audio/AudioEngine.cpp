// WS-022: implementaciones por defecto de los métodos nuevos de AudioEngine. Permiten que otras implementaciones de la
// interfaz (fakes de tests, futuros backends) sigan compilando; JuceAudioEngine las sustituye todas.

#include "backlinedsp/audio/AudioEngine.h"

#include "audio/DeviceFault.h" // WS-334 (3a)

#include <algorithm>

namespace backlinedsp
{
AudioBackendDevices AudioEngine::listDeviceNames(std::string_view backend)
{
    AudioBackendDevices names;
    const auto backends = listBackends();
    if (std::find(backends.begin(), backends.end(), backend) == backends.end())
        return names;
    names.backend = std::string(backend);
    for (const auto& device : listDevices(backend))
    {
        // isInput/isOutput a false y false (implementación anterior a WS-022): se deduce de los canales.
        const bool known = device.isInput || device.isOutput;
        if (known ? device.isInput : !device.inputNames.empty())
            names.inputs.push_back(device.name);
        if (known ? device.isOutput : !device.outputNames.empty())
            names.outputs.push_back(device.name);
    }
    names.separateInputsAndOutputs = names.inputs != names.outputs;
    if (!names.inputs.empty())
        names.defaultInput = names.inputs.front();
    if (!names.outputs.empty())
        names.defaultOutput = names.outputs.front();
    return names;
}

AudioDeviceDescription AudioEngine::describeDevice(const AudioDeviceSetup& setup)
{
    AudioDeviceDescription description;
    description.backend = setup.backend;
    description.inputDevice = setup.inputDevice;
    description.outputDevice = setup.outputDevice;
    audio_detail::DeviceFault::of(engine_texts::causeDeviceNoDescribe()).applyTo(description);
    return description;
}

ProbeId AudioEngine::probeAsync(const AudioDeviceSetup&, DeviceProbeCallback)
{
    return 0;
}

bool AudioEngine::cancelProbe(ProbeId)
{
    return false;
}

std::size_t AudioEngine::pumpProbes()
{
    return 0;
}

// WS-153: un motor sin clasificación de cortes no entrega ninguno (los contadores en bruto siguen en status()).
std::size_t AudioEngine::takeXrunCuts(std::vector<XrunCut>&)
{
    return 0;
}
} // namespace backlinedsp
