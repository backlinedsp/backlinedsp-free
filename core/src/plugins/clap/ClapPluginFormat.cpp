// Formato CLAP (WS-014 a): ver ClapPluginFormat.h.

#include "plugins/clap/ClapPluginFormat.h"

#include "plugins/LatencyProbe.h"
#include "plugins/ScanProtocol.h"
#include "plugins/clap/ClapLibrary.h"
#include "plugins/clap/ClapPluginInstance.h"
#include "protocol/EngineTexts.h"
#include "protocol/Env.h"
#include "session/PathRoots.h"

#include <clap/factory/plugin-factory.h>
#include <clap/plugin-features.h>
#include <clap/plugin.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <stdexcept>
#include <string>

namespace backlinedsp::plugins_detail
{
namespace
{
namespace fs = std::filesystem;

std::string utf8Of(const fs::path& path)
{
    const auto utf8 = path.u8string();
    return {utf8.begin(), utf8.end()};
}

fs::path pathFromUtf8(const std::string& text)
{
    return fs::path(std::u8string(text.begin(), text.end()));
}

std::string textOr(const char* text)
{
    return text != nullptr ? std::string(text) : std::string{};
}

/// Campos comunes de la descripción a partir del descriptor (sin puertos).
PluginDescription fromDescriptor(const clap_plugin_descriptor_t& descriptor, const fs::path& file)
{
    PluginDescription description;
    description.ref.format = PluginFormatId::Clap;
    description.ref.uid = textOr(descriptor.id);
    description.ref.name = textOr(descriptor.name);
    description.ref.vendor = textOr(descriptor.vendor);
    description.ref.version = textOr(descriptor.version);
    std::string category;
    for (auto* const* feature = descriptor.features; feature != nullptr && *feature != nullptr; ++feature)
    {
        if (std::strcmp(*feature, CLAP_PLUGIN_FEATURE_INSTRUMENT) == 0)
            description.isInstrument = true;
        category += (category.empty() ? "" : "|") + std::string(*feature);
    }
    description.category = category;
    description.absolutePath = utf8Of(file);
    description.ref.path =
        session_detail::toSymbolicPath(file, session_detail::defaultPathRoots()).value_or(file.generic_string());
    std::error_code ec;
    const auto status = fs::status(file, ec);
    if (!ec && fs::is_regular_file(status))
        description.fileSize = static_cast<std::int64_t>(fs::file_size(file, ec));
    const auto modified = fs::last_write_time(file, ec);
    if (!ec)
        description.fileModifiedUnixMs = scan_detail::fileTimeToUnixMs(modified); // WS-240
    return description;
}

/// Puertos -> canales principales y de sidechain (ADR-0006 §3: v1 prepara keys mono o estéreo).
void applyPorts(PluginDescription& description, const ClapPortLayout& ports)
{
    if (ports.mainInput >= 0)
        description.numInputs = static_cast<int>(ports.inputs[static_cast<std::size_t>(ports.mainInput)].channels);
    if (ports.mainOutput >= 0)
        description.numOutputs = static_cast<int>(ports.outputs[static_cast<std::size_t>(ports.mainOutput)].channels);
    if (ports.sidechainInput >= 0)
        description.sidechainChannels =
            std::clamp(static_cast<int>(ports.inputs[static_cast<std::size_t>(ports.sidechainInput)].channels), 0, 2);
}

//======================================================================================================================
class ClapFormat final : public PluginFormat
{
public:
    PluginFormatId id() const noexcept override
    {
        return PluginFormatId::Clap;
    }

    std::vector<fs::path> defaultSearchPaths() const override
    {
        return clapSearchPaths();
    }

    std::vector<PluginDescription> describeFile(const fs::path& file) override
    {
        std::vector<PluginDescription> result;
        for (auto& described : describeClapFile(file, false))
            result.push_back(std::move(described.description));
        return result;
    }

    void instantiate(const PluginDescription& description, const ProcessSetup&, InstantiateCallback done) override
    {
        if (description.ref.uid.empty())
        {
            done(nullptr, "plugin.loadFailed: " + engine_texts::loaderEmptyClapUid());
            return;
        }
        if (description.absolutePath.empty())
        {
            done(nullptr, "plugin.loadFailed: " + engine_texts::loaderNoPath());
            return;
        }
        std::string error;
        auto library = ClapLibrary::open(pathFromUtf8(description.absolutePath), error);
        if (library == nullptr)
        {
            done(nullptr, "plugin.loadFailed: " + error);
            return;
        }
        auto instance = createClapInstance(std::move(library), description, error);
        if (instance == nullptr)
        {
            done(nullptr, "plugin.loadFailed: " + error);
            return;
        }
        done(std::move(instance), {});
    }
};
} // namespace

std::vector<fs::path> clapSearchPaths()
{
    std::vector<fs::path> paths;
    const auto add = [&paths](const fs::path& path)
    {
        if (!path.empty() && std::find(paths.begin(), paths.end(), path) == paths.end())
            paths.push_back(path);
    };
    const auto roots = session_detail::defaultPathRoots();
    for (const char* root : {"CLAP", "CLAP_USER"})
        if (const auto it = roots.find(root); it != roots.end())
            add(it->second);

#if defined(_WIN32)
    constexpr char kSeparator = ';';
#else
    constexpr char kSeparator = ':';
#endif
    const auto fromEnv = getEnv("CLAP_PATH");
    std::size_t start = 0;
    while (start <= fromEnv.size())
    {
        const auto end = fromEnv.find(kSeparator, start);
        const auto piece = fromEnv.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (!piece.empty())
            add(pathFromUtf8(piece));
        if (end == std::string::npos)
            break;
        start = end + 1;
    }
    return paths;
}

std::vector<ClapDescribed> describeClapFile(const fs::path& file, bool probeLatency)
{
    std::vector<ClapDescribed> result;
    std::string error;
    bool notAPlugin = false;
    auto library = ClapLibrary::open(file, error, &notAPlugin);
    if (library == nullptr)
    {
        if (notAPlugin)
            return result;
        throw std::runtime_error(error);
    }
    const auto* factory = library->pluginFactory();
    if (factory == nullptr || factory->get_plugin_count == nullptr || factory->get_plugin_descriptor == nullptr)
        return result;

    const auto count = factory->get_plugin_count(factory);
    for (uint32_t i = 0; i < count; ++i)
    {
        const auto* descriptor = factory->get_plugin_descriptor(factory, i);
        if (descriptor == nullptr || descriptor->id == nullptr || descriptor->id[0] == '\0' ||
            !clap_version_is_compatible(descriptor->clap_version))
            continue;
        ClapDescribed described;
        described.description = fromDescriptor(*descriptor, file);

        // Como en VST3 (WS-012): se instancia brevemente para leer puertos y editor; si no carga, no se cataloga.
        auto instance = createClapInstance(library, described.description, error);
        if (instance == nullptr)
            continue;
        applyPorts(described.description, instance->ports());
        described.description.hasEditor = instance->hasEditor();
        described.description.acceptsMidi = instance->acceptsNotes();
        probeLatencyInto(*instance, described.description); // WS-048 (a): latencia a 48 kHz/64 para el catálogo
        if (probeLatency)
        {
            const ProcessSetup setup{48000.0, 512, std::clamp(described.description.numOutputs, 1, 2),
                                     described.description.sidechainChannels};
            if (instance->prepare(setup))
                described.latencySamples = instance->latencySamples();
            instance->release();
        }
        instance.reset();
        result.push_back(std::move(described));
    }
    return result;
}

std::unique_ptr<PluginFormat> createClapFormat()
{
    return std::make_unique<ClapFormat>();
}
} // namespace backlinedsp::plugins_detail
