// Catálogo de dispositivos (WS-022). Ver DeviceCatalog.h.

#include "audio/DeviceCatalog.h"

#include "audio/DeviceFault.h" // WS-334 (3a)

#include <algorithm>
#include <chrono>
#include <exception>

namespace backlinedsp::audio_detail
{
namespace
{
bool contains(const std::vector<std::string>& list, const std::string& name)
{
    return std::find(list.begin(), list.end(), name) != list.end();
}

double msSince(std::chrono::steady_clock::time_point t0)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

/// ¿Tiene el backend dispositivo del sistema al que caer? (WASAPI, DirectSound, CoreAudio sí; ASIO no)
bool hasSystemDefault(const AudioBackendDevices& names)
{
    return !names.defaultInput.empty() || !names.defaultOutput.empty();
}

void finish(AudioDeviceDescription& d)
{
    d.defaultInputChannels = defaultChannels(d.inputNames.size());
    d.defaultOutputChannels = defaultChannels(d.outputNames.size());
    if (d.defaultSampleRate <= 0.0)
        d.defaultSampleRate = pickDefaultSampleRate(d.sampleRates);
}
} // namespace

std::vector<int> defaultChannels(std::size_t count)
{
    std::vector<int> channels;
    for (std::size_t i = 0; i < std::min<std::size_t>(count, 2); ++i)
        channels.push_back(static_cast<int>(i) + 1);
    return channels;
}

double pickDefaultSampleRate(const std::vector<double>& rates)
{
    for (const double preferred : {48000.0, 44100.0})
        if (std::find(rates.begin(), rates.end(), preferred) != rates.end())
            return preferred;
    for (const double rate : rates)
        if (rate >= 44100.0)
            return rate;
    return rates.empty() ? 0.0 : rates.front();
}

ResolvedDevices resolveDevices(const AudioDeviceSetup& wanted, const AudioBackendDevices* requested,
                               const AudioBackendDevices& system)
{
    ResolvedDevices r;
    const auto useSystem = [&](const std::string& missing, const std::string& backendName, bool noBackend)
    {
        r.backend = system.backend;
        r.input = wanted.inputDevice.empty() ? std::string() : system.defaultInput;
        r.output = wanted.outputDevice.empty() ? std::string() : system.defaultOutput;
        addWarning(r, noBackend
                          ? engine_texts::causeDeviceUseSystemNoBackend(missing, system.backend, r.input, r.output)
                          : engine_texts::causeDeviceUseSystemNoDevice(missing, backendName, system.backend, r.input,
                                                                       r.output));
    };

    if (requested == nullptr || requested->backend.empty())
    {
        useSystem(wanted.backend, wanted.backend, true);
        return r;
    }

    r.backend = requested->backend;
    r.input = wanted.inputDevice;
    r.output = wanted.outputDevice;
    const bool inputMissing = !wanted.inputDevice.empty() && !contains(requested->inputs, wanted.inputDevice);
    const bool outputMissing = !wanted.outputDevice.empty() && !contains(requested->outputs, wanted.outputDevice);
    if (!inputMissing && !outputMissing)
        return r;

    if (!hasSystemDefault(*requested))
    {
        const auto& missing = outputMissing ? wanted.outputDevice : wanted.inputDevice;
        useSystem(missing, requested->backend, false);
        return r;
    }
    if (outputMissing)
    {
        r.output = requested->defaultOutput;
        addWarning(r, engine_texts::causeDeviceSubstituted(false, wanted.outputDevice, requested->backend, r.output));
    }
    if (inputMissing)
    {
        r.input = requested->defaultInput;
        addWarning(r, engine_texts::causeDeviceSubstituted(true, wanted.inputDevice, requested->backend, r.input));
    }
    return r;
}

AudioDeviceSetup setupFromPreference(std::string_view type, std::string_view name, double sampleRate, int bufferSize,
                                     const AudioBackendDevices& names)
{
    AudioDeviceSetup s;
    s.backend = std::string(type);
    s.sampleRate = sampleRate;
    s.bufferSize = bufferSize;
    const std::string device(name);
    if (!names.separateInputsAndOutputs)
    {
        s.inputDevice = device;
        s.outputDevice = device;
        return s;
    }
    const bool isOutput = contains(names.outputs, device);
    const bool isInput = contains(names.inputs, device);
    s.outputDevice = isOutput || !isInput ? device : names.defaultOutput;
    s.inputDevice = isInput ? device : names.defaultInput;
    return s;
}

std::recursive_mutex& enumerationMutex()
{
    static std::recursive_mutex mutex;
    return mutex;
}

DeviceCatalog::DeviceCatalog(std::function<std::vector<DeviceBackend*>()> backends) : backends_(std::move(backends))
{
}

DeviceBackend* DeviceCatalog::find(const std::vector<DeviceBackend*>& list, std::string_view name) const
{
    for (auto* backend : list)
        if (backend != nullptr && backend->name() == name)
            return backend;
    return nullptr;
}

const AudioDeviceDescription* DeviceCatalog::openMatch(std::string_view backend, const std::string& input,
                                                       const std::string& output) const
{
    if (!open_ || open_->backend != backend)
        return nullptr;
    // Mismo par, o un lado del dispositivo abierto (en ASIO entrada y salida son el mismo driver).
    const bool sameInput = input.empty() || input == open_->inputDevice;
    const bool sameOutput = output.empty() || output == open_->outputDevice;
    return sameInput && sameOutput ? &*open_ : nullptr;
}

AudioDeviceDescription DeviceCatalog::describeResolved(DeviceBackend& backend, const AudioBackendDevices& names,
                                                       const std::string& input, const std::string& output)
{
    AudioDeviceDescription d;
    if (input.empty() && output.empty())
        DeviceFault::of(engine_texts::causeDeviceNoneGiven()).applyTo(d);
    else if (!names.separateInputsAndOutputs && !input.empty() && !output.empty() && input != output)
        DeviceFault::of(engine_texts::causeDeviceSameDevice(backend.name(), input, output)).applyTo(d);
    else if (const auto* cached = openMatch(names.backend, input, output))
    {
        d = *cached;
        d.method = DescribeMethod::OpenDevice;
        if (input.empty())
            d.inputNames.clear();
        if (output.empty())
            d.outputNames.clear();
    }
    else
    {
        try
        {
            d = backend.describe(input, output);
        }
        catch (const std::exception& e)
        {
            d = {};
            DeviceFault::of(engine_texts::causeDeviceDescribeFailed(e.what())).applyTo(d);
        }
        catch (...)
        {
            d = {};
            DeviceFault::of(engine_texts::causeDeviceDescribeUnknown()).applyTo(d);
        }
    }
    d.backend = names.backend;
    d.inputDevice = input;
    d.outputDevice = output;
    finish(d);
    return d;
}

std::vector<std::string> DeviceCatalog::backendNames()
{
    // Sin candado: la lista de backends y sus nombres no cambian una vez creados.
    std::vector<std::string> result;
    for (auto* backend : backends_())
        if (backend != nullptr)
            result.push_back(backend->name());
    return result;
}

AudioBackendDevices DeviceCatalog::names(std::string_view backend)
{
    auto* found = find(backends_(), backend);
    if (found == nullptr)
        return {};
    std::unique_lock<std::recursive_mutex> lock(enumerationMutex(), std::try_to_lock);
    return lock.owns_lock() ? found->scan() : found->peek();
}

std::vector<AudioDeviceInfo> DeviceCatalog::listDevices(std::string_view backend)
{
    const std::lock_guard<std::recursive_mutex> lock(enumerationMutex());
    std::vector<AudioDeviceInfo> result;
    auto* found = find(backends_(), backend);
    if (found == nullptr)
        return result;
    const auto names = found->scan();
    // Mismo orden que antes de WS-022: salidas y después las entradas que no son también salida.
    std::vector<std::string> all = names.outputs;
    for (const auto& name : names.inputs)
        if (!contains(all, name))
            all.push_back(name);

    for (const auto& name : all)
    {
        AudioDeviceInfo info;
        info.backend = names.backend;
        info.name = name;
        info.isInput = contains(names.inputs, name);
        info.isOutput = contains(names.outputs, name);
        const auto d =
            describeResolved(*found, names, info.isInput ? name : std::string(), info.isOutput ? name : std::string());
        info.inputNames = d.inputNames;
        info.outputNames = d.outputNames;
        info.sampleRates = d.sampleRates;
        info.bufferSizes = d.bufferSizes;
        info.defaultSampleRate = d.defaultSampleRate;
        info.defaultBufferSize = d.defaultBufferSize;
        info.error = d.error;
        info.errorCause = d.errorCause;
        result.push_back(std::move(info));
    }
    return result;
}

AudioDeviceDescription DeviceCatalog::describe(const AudioDeviceSetup& setup)
{
    const std::lock_guard<std::recursive_mutex> lock(enumerationMutex());
    const auto t0 = std::chrono::steady_clock::now(); // sin la espera del candado: sólo lo que cuesta describir
    const auto list = backends_();
    AudioDeviceDescription d;
    if (list.empty() || list.front() == nullptr)
    {
        d.backend = setup.backend;
        DeviceFault::of(engine_texts::causeDeviceNoTypes()).applyTo(d);
        d.elapsedMs = msSince(t0);
        return d;
    }

    auto* requested = find(list, setup.backend);
    const auto requestedNames = requested != nullptr ? requested->scan() : AudioBackendDevices{};
    const auto systemNames = requested == list.front() ? requestedNames : list.front()->scan();
    const auto resolved = resolveDevices(setup, requested != nullptr ? &requestedNames : nullptr, systemNames);

    auto* target = resolved.backend == requestedNames.backend && requested != nullptr ? requested : list.front();
    const auto& targetNames = target == requested ? requestedNames : systemNames;
    d = describeResolved(*target, targetNames, resolved.input, resolved.output);
    d.warnings.insert(d.warnings.begin(), resolved.warnings.begin(), resolved.warnings.end());
    d.warningCauses.insert(d.warningCauses.begin(), resolved.warningCauses.begin(), resolved.warningCauses.end());
    d.elapsedMs = msSince(t0);
    return d;
}

void DeviceCatalog::setOpenDevice(const AudioDeviceDescription& description)
{
    const std::lock_guard<std::recursive_mutex> lock(enumerationMutex());
    open_ = description;
}

void DeviceCatalog::clearOpenDevice()
{
    const std::lock_guard<std::recursive_mutex> lock(enumerationMutex());
    open_.reset();
}
} // namespace backlinedsp::audio_detail
