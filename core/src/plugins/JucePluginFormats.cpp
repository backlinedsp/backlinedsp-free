// Formatos VST3 y AU sobre el host de JUCE (WS-012) y createBuiltInPluginFormats(), que añade CLAP (WS-014,
// core/src/plugins/clap).

#include "plugins/JucePluginFormats.h"

#include "plugins/JucePluginInstance.h"
#include "plugins/LatencyProbe.h"
#include "plugins/PluginUid.h"
#include "plugins/clap/ClapPluginFormat.h"
#include "protocol/EngineTexts.h"
#include "session/PathRoots.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <functional>
#include <span>
#include <utility>

namespace backlinedsp::plugins_detail
{
namespace
{
juce::String toJuceString(std::string_view text)
{
    return juce::String::fromUTF8(text.data(), static_cast<int>(text.size()));
}

juce::String toJucePath(const std::filesystem::path& path)
{
#if JUCE_WINDOWS
    return juce::String(path.wstring().c_str());
#else
    const auto utf8 = path.u8string();
    return juce::String::fromUTF8(reinterpret_cast<const char*>(utf8.c_str()), static_cast<int>(utf8.size()));
#endif
}

std::filesystem::path fromJucePath(const juce::String& path)
{
#if JUCE_WINDOWS
    return std::filesystem::path(path.toWideCharPointer());
#else
    return std::filesystem::path(path.toStdString());
#endif
}

std::filesystem::path pathFromUtf8(const std::string& text)
{
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

std::string utf8Of(const std::filesystem::path& path)
{
    const auto utf8 = path.u8string();
    return {utf8.begin(), utf8.end()};
}

/// Base común: un juce::AudioPluginFormat de la versión con editores (juce_audio_processors).
class JuceFormatBase : public PluginFormat
{
public:
    JuceFormatBase(std::unique_ptr<juce::AudioPluginFormat> format, PluginFormatId formatId, std::string_view codec)
        : format_(std::move(format)), id_(formatId), codec_(codec)
    {
    }

    PluginFormatId id() const noexcept override
    {
        return id_;
    }

    std::vector<std::filesystem::path> defaultSearchPaths() const override
    {
        const auto searchPath = format_->getDefaultLocationsToSearch();
        std::vector<std::filesystem::path> paths;
        for (int i = 0; i < searchPath.getNumPaths(); ++i)
            paths.push_back(fromJucePath(searchPath[i].getFullPathName()));
        return paths;
    }

protected:
    /// Campos comunes de la descripción a partir de la de JUCE (sin uid).
    PluginDescription fromJuce(const juce::PluginDescription& source, const std::filesystem::path& file) const
    {
        PluginDescription description;
        description.ref.format = id_;
        description.ref.name = source.name.toStdString();
        description.ref.vendor = source.manufacturerName.toStdString();
        description.ref.version = source.version.toStdString();
        description.category = source.category.toStdString();
        description.numInputs = source.numInputChannels;
        description.numOutputs = source.numOutputChannels;
        description.isInstrument = source.isInstrument;
        if (!file.empty())
        {
            description.absolutePath = utf8Of(file);
            description.ref.path = session_detail::toSymbolicPath(file, session_detail::defaultPathRoots())
                                       .value_or(file.generic_string());
            const juce::File juceFile(toJucePath(file));
            description.fileSize =
                juceFile.isDirectory() ? 0 : juceFile.getSize(); // bundle: tamaño del binario en WS-013
            description.fileModifiedUnixMs = juceFile.getLastModificationTime().toMilliseconds();
        }
        return description;
    }

    /// Crea la instancia: en la llamada si el formato lo permite (VST3) o en un mensaje posterior de main (AUv3). Si
    /// falla y hay `retry`, lo intenta una vez más con la descripción que devuelva.
    void createAndWrap(const juce::PluginDescription& juceDescription, PluginDescription description,
                       const ProcessSetup& setup, InstantiateCallback done,
                       std::function<std::optional<juce::PluginDescription>()> retry)
    {
        auto finish = [this, description = std::move(description), done = std::move(done), retry = std::move(retry),
                       setup](std::unique_ptr<juce::AudioPluginInstance> instance, const juce::String& error) mutable
        {
            auto message = error;
            if (instance == nullptr && retry)
                if (const auto alternative = retry())
                    instance = format_->createInstanceFromDescription(*alternative, setup.sampleRate,
                                                                      setup.maxBlockSize, message);
            if (instance == nullptr)
            {
                done(nullptr, "plugin.loadFailed: " + (message.isEmpty() ? engine_texts::loaderFormatCreateFailed()
                                                                         : message.toStdString()));
                return;
            }
            done(wrapJucePlugin(std::move(instance), std::move(description), std::string(codec_)), {});
        };

        if (format_->requiresUnblockedMessageThreadDuringCreation(juceDescription))
        {
            format_->createPluginInstanceAsync(juceDescription, setup.sampleRate, setup.maxBlockSize,
                                               std::move(finish));
            return;
        }
        juce::String error;
        auto instance =
            format_->createInstanceFromDescription(juceDescription, setup.sampleRate, setup.maxBlockSize, error);
        finish(std::move(instance), error);
    }

    std::unique_ptr<juce::AudioPluginFormat> format_;
    const PluginFormatId id_;
    const std::string_view codec_;
};

#if JUCE_PLUGINHOST_VST3
//======================================================================================================================
class JuceVst3Format final : public JuceFormatBase
{
public:
    JuceVst3Format() : JuceFormatBase(std::make_unique<juce::VST3PluginFormat>(), PluginFormatId::Vst3, kVst3StateCodec)
    {
    }

    std::vector<PluginDescription> describeFile(const std::filesystem::path& file) override
    {
        std::vector<PluginDescription> result;
        juce::OwnedArray<juce::PluginDescription> types;
        format_->findAllTypesForFile(types, toJucePath(file));

        for (const auto* type : types)
        {
            // JUCE sólo conserva un hash del class ID. Para el uid estable (ADR-0004 §4) se instancia la clase y se
            // lee el class ID de la cabecera de su .vstpreset; el hash de JUCE confirma que es la misma clase.
            juce::String error;
            auto instance = format_->createInstanceFromDescription(*type, 48000.0, 512, error);
            if (instance == nullptr)
                continue;
            std::optional<Vst3ClassId> classId;
            if (const auto* client = instance->getVST3Client())
            {
                const auto preset = client->getPreset();
                classId = vst3ClassIdFromPreset(
                    std::span<const std::byte>(static_cast<const std::byte*>(preset.getData()), preset.getSize()));
            }
            if (!classId || juceVst3UniqueId(*classId) != type->uniqueId)
                continue;

            auto description = fromJuce(*type, file);
            description.ref.uid = formatVst3ClassId(*classId);
            description.hasEditor = instance->hasEditor();
            description.acceptsMidi = instance->acceptsMidi();
            description.sidechainChannels = declaredSidechainChannels(*instance);
            // WS-048 (a): latencia para el catálogo. La instancia se envuelve sólo para medir y se destruye aquí.
            if (auto wrapped = wrapJucePlugin(std::move(instance), description, std::string(kVst3StateCodec)))
                probeLatencyInto(*wrapped, description);
            result.push_back(std::move(description));
        }
        return result;
    }

    void instantiate(const PluginDescription& description, const ProcessSetup& setup, InstantiateCallback done) override
    {
        const auto classId = parseVst3ClassId(description.ref.uid);
        if (!classId)
        {
            done(nullptr, "plugin.loadFailed: " + engine_texts::loaderInvalidVst3Uid());
            return;
        }
        if (description.absolutePath.empty())
        {
            done(nullptr, "plugin.loadFailed: " + engine_texts::loaderNoPath());
            return;
        }

        juce::PluginDescription juceDescription;
        juceDescription.pluginFormatName = juce::VST3PluginFormat::getFormatName();
        juceDescription.fileOrIdentifier = toJucePath(pathFromUtf8(description.absolutePath));
        juceDescription.name = toJuceString(description.ref.name);
        juceDescription.descriptiveName = juceDescription.name;
        juceDescription.manufacturerName = toJuceString(description.ref.vendor);
        juceDescription.version = toJuceString(description.ref.version);
        juceDescription.numInputChannels = description.numInputs;
        juceDescription.numOutputChannels = description.numOutputs;
        juceDescription.isInstrument = description.isInstrument;
        juceDescription.uniqueId = juceVst3UniqueId(*classId);
        juceDescription.deprecatedUid = juceVst3DeprecatedUid(*classId);

        // JUCE busca la clase por nombre + hash. Si el nombre cambió entre versiones del plugin, se localiza por el
        // hash del class ID en el propio archivo (carga el binario, que de todos modos se iba a cargar).
        auto retry = [this, juceDescription]() -> std::optional<juce::PluginDescription>
        {
            juce::OwnedArray<juce::PluginDescription> types;
            format_->findAllTypesForFile(types, juceDescription.fileOrIdentifier);
            for (const auto* type : types)
                if (type->uniqueId == juceDescription.uniqueId && type->name != juceDescription.name)
                    return *type;
            return std::nullopt;
        };
        createAndWrap(juceDescription, description, setup, std::move(done), std::move(retry));
    }
};
#endif

#if JUCE_PLUGINHOST_AU && JUCE_MAC
//======================================================================================================================
// Preparado para macOS (no compilado ni probado en Windows): uid "tipo:subtipo:fabricante" (ADR-0004 §4).
class JuceAudioUnitFormat final : public JuceFormatBase
{
public:
    JuceAudioUnitFormat()
        : JuceFormatBase(std::make_unique<juce::AudioUnitPluginFormat>(), PluginFormatId::AudioUnit,
                         kAudioUnitStateCodec)
    {
    }

    std::vector<PluginDescription> describeFile(const std::filesystem::path& file) override
    {
        std::vector<PluginDescription> result;
        juce::OwnedArray<juce::PluginDescription> types;
        format_->findAllTypesForFile(types, toJucePath(file));
        for (const auto* type : types)
        {
            const auto uid = auUidFromJuceIdentifier(type->fileOrIdentifier.toStdString());
            if (!uid)
                continue;
            auto description = fromJuce(*type, {});
            description.ref.uid = *uid;
            description.ref.path.clear(); // AU se localiza por sus códigos, no por ruta
            description.absolutePath = file.empty() ? std::string{} : utf8Of(file);
            description.hasEditor = true; // AU siempre ofrece al menos la vista genérica
            // sidechainChannels queda en 0: sin instanciar no se conocen los buses. Pendiente en macOS: instanciar como
            // en VST3 y usar declaredSidechainChannels().
            result.push_back(std::move(description));
        }
        return result;
    }

    void instantiate(const PluginDescription& description, const ProcessSetup& setup, InstantiateCallback done) override
    {
        const auto identifier = juceIdentifierFromAuUid(description.ref.uid);
        if (!identifier)
        {
            done(nullptr, "plugin.loadFailed: " + engine_texts::loaderInvalidAuUid());
            return;
        }
        juce::PluginDescription juceDescription;
        juceDescription.pluginFormatName = juce::AudioUnitPluginFormat::getFormatName();
        juceDescription.fileOrIdentifier = toJuceString(*identifier);
        juceDescription.name = toJuceString(description.ref.name);
        juceDescription.manufacturerName = toJuceString(description.ref.vendor);
        juceDescription.numInputChannels = description.numInputs;
        juceDescription.numOutputChannels = description.numOutputs;
        juceDescription.isInstrument = description.isInstrument;
        createAndWrap(juceDescription, description, setup, std::move(done), {});
    }
};
#endif
} // namespace

std::unique_ptr<PluginFormat> createJuceVst3Format()
{
#if JUCE_PLUGINHOST_VST3
    return std::make_unique<JuceVst3Format>();
#else
    return nullptr;
#endif
}

std::unique_ptr<PluginFormat> createJuceAudioUnitFormat()
{
#if JUCE_PLUGINHOST_AU && JUCE_MAC
    return std::make_unique<JuceAudioUnitFormat>();
#else
    return nullptr;
#endif
}
} // namespace backlinedsp::plugins_detail

namespace backlinedsp
{
std::vector<std::unique_ptr<PluginFormat>> createBuiltInPluginFormats()
{
    std::vector<std::unique_ptr<PluginFormat>> formats;
    if (auto vst3 = plugins_detail::createJuceVst3Format())
        formats.push_back(std::move(vst3));
    if (auto audioUnit = plugins_detail::createJuceAudioUnitFormat())
        formats.push_back(std::move(audioUnit));
    formats.push_back(plugins_detail::createClapFormat()); // WS-014: capa propia sobre los headers de clap
    return formats;
}
} // namespace backlinedsp
