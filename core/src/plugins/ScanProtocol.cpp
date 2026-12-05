// Formato común del escáner (WS-013): ver ScanProtocol.h.

#include "plugins/ScanProtocol.h"

#include "protocol/PathText.h" // WS-278

#include <algorithm>
#include <cctype>
#include <chrono>
#include <system_error>

namespace backlinedsp::scan_detail
{
namespace fs = std::filesystem;
using json = nlohmann::json;

std::int64_t fileTimeToUnixMs(fs::file_time_type time)
{
#if defined(_LIBCPP_VERSION)
    // WS-240: libc++ (macOS) no trae std::chrono::clock_cast ni define __cpp_lib_chrono >= 201907L, así que caía en
    // la rama sin conversión; file_clock::to_sys es la conversión explícita a system_clock (época Unix). Como en
    // AutosaveService.cpp; MSVC sigue con clock_cast (su file_clock no garantiza to_sys).
    const auto system = std::chrono::file_clock::to_sys(time);
    return std::chrono::duration_cast<std::chrono::milliseconds>(system.time_since_epoch()).count();
#elif defined(__cpp_lib_chrono) && __cpp_lib_chrono >= 201907L
    const auto system = std::chrono::clock_cast<std::chrono::system_clock>(time);
    return std::chrono::duration_cast<std::chrono::milliseconds>(system.time_since_epoch()).count();
#else
    // Sin clock_cast: el valor solo se usa para comparar con otro igual de esta máquina.
    return std::chrono::duration_cast<std::chrono::milliseconds>(time.time_since_epoch()).count();
#endif
}

namespace
{
std::string lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::string stringOr(const json& object, const char* key)
{
    const auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string{};
}

std::int64_t intOr(const json& object, const char* key)
{
    const auto it = object.find(key);
    return it != object.end() && it->is_number_integer() ? it->get<std::int64_t>() : 0;
}

bool boolOr(const json& object, const char* key)
{
    const auto it = object.find(key);
    return it != object.end() && it->is_boolean() && it->get<bool>();
}
} // namespace

FileSignature fileSignature(const fs::path& file)
{
    FileSignature signature;
    std::error_code ec;
    const auto status = fs::status(file, ec);
    if (ec || !fs::exists(status))
        return signature;
    signature.exists = true;
    if (!fs::is_directory(status))
    {
        signature.size = static_cast<std::int64_t>(fs::file_size(file, ec));
        if (ec)
            signature.size = 0;
        signature.modifiedMs = fileTimeToUnixMs(fs::last_write_time(file, ec));
        return signature;
    }

    // Bundle: la fecha de la carpeta no cambia al reemplazar un archivo de dentro, así que se recorre el contenido.
    constexpr int kMaxEntries = 20000;
    int visited = 0;
    fs::recursive_directory_iterator it(file, fs::directory_options::skip_permission_denied, ec);
    for (; !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
    {
        if (++visited > kMaxEntries)
            break;
        std::error_code entryError;
        if (it->is_regular_file(entryError))
        {
            signature.size += static_cast<std::int64_t>(it->file_size(entryError));
            signature.modifiedMs = std::max(signature.modifiedMs, fileTimeToUnixMs(it->last_write_time(entryError)));
        }
    }
    return signature;
}

std::string pathKey(const fs::path& file)
{
    auto text = toUtf8(file.lexically_normal());
    std::replace(text.begin(), text.end(), '\\', '/');
#if defined(_WIN32)
    text = lower(std::move(text));
#endif
    return text;
}

std::string toUtf8(const fs::path& file)
{
    return pathToUtf8(file); // WS-278: el ayudante común está en protocol/PathText.h
}

fs::path fromUtf8(const std::string& text)
{
    return pathFromUtf8(text);
}

json descriptionToJson(const PluginDescription& d)
{
    json out = {{"format", std::string(toString(d.ref.format))},
                {"uid", d.ref.uid},
                {"name", d.ref.name},
                {"vendor", d.ref.vendor},
                {"version", d.ref.version},
                {"path", d.ref.path},
                {"category", d.category},
                {"numInputs", d.numInputs},
                {"numOutputs", d.numOutputs},
                {"hasEditor", d.hasEditor},
                {"isInstrument", d.isInstrument},
                {"acceptsMidi", d.acceptsMidi},
                {"absolutePath", d.absolutePath},
                {"fileSize", d.fileSize},
                {"fileModifiedMs", d.fileModifiedUnixMs},
                {"sidechainChannels", d.sidechainChannels},
                {"latency48k", d.latencySamples48k},
                {"latencyVaries", d.latencyVariesWithBuffer}};
    if (d.editorSize) // WS-115: caché del tamaño del editor (sólo si el motor lo midió)
        out["editorSize"] = {{"width", d.editorSize->width},         {"height", d.editorSize->height},
                             {"resizable", d.editorSize->resizable}, {"minWidth", d.editorSize->minWidth},
                             {"minHeight", d.editorSize->minHeight}, {"maxWidth", d.editorSize->maxWidth},
                             {"maxHeight", d.editorSize->maxHeight}, {"scalable", d.editorSize->scalable}};
    return out;
}

std::optional<PluginDescription> descriptionFromJson(const json& object)
{
    if (!object.is_object())
        return std::nullopt;
    const auto format = parsePluginFormat(stringOr(object, "format"));
    if (!format)
        return std::nullopt;
    PluginDescription d;
    d.ref.format = *format;
    d.ref.uid = stringOr(object, "uid");
    d.ref.name = stringOr(object, "name");
    d.ref.vendor = stringOr(object, "vendor");
    d.ref.version = stringOr(object, "version");
    d.ref.path = stringOr(object, "path");
    d.category = stringOr(object, "category");
    d.numInputs = static_cast<int>(intOr(object, "numInputs"));
    d.numOutputs = static_cast<int>(intOr(object, "numOutputs"));
    d.hasEditor = boolOr(object, "hasEditor");
    d.isInstrument = boolOr(object, "isInstrument");
    d.acceptsMidi = boolOr(object, "acceptsMidi");
    d.absolutePath = stringOr(object, "absolutePath");
    d.fileSize = intOr(object, "fileSize");
    d.fileModifiedUnixMs = intOr(object, "fileModifiedMs");
    d.sidechainChannels = static_cast<int>(intOr(object, "sidechainChannels"));
    // WS-048 (a): una caché anterior no trae la latencia (-1 = sin medir).
    d.latencySamples48k = object.contains("latency48k") ? static_cast<int>(intOr(object, "latency48k")) : -1;
    d.latencyVariesWithBuffer = boolOr(object, "latencyVaries");
    // WS-115: caché del tamaño del editor; sin ella (o inválida) se vuelve a medir.
    if (const auto it = object.find("editorSize"); it != object.end() && it->is_object())
    {
        EditorSize size;
        size.width = static_cast<int>(intOr(*it, "width"));
        size.height = static_cast<int>(intOr(*it, "height"));
        size.resizable = boolOr(*it, "resizable");
        size.minWidth = static_cast<int>(intOr(*it, "minWidth"));
        size.minHeight = static_cast<int>(intOr(*it, "minHeight"));
        size.maxWidth = static_cast<int>(intOr(*it, "maxWidth"));
        size.maxHeight = static_cast<int>(intOr(*it, "maxHeight"));
        size.scalable = boolOr(*it, "scalable");
        if (size.width > 0 && size.height > 0)
            d.editorSize = size;
    }
    if (d.ref.uid.empty())
        return std::nullopt;
    return d;
}

std::string failureName(ScanFailure failure)
{
    switch (failure)
    {
    case ScanFailure::Crashed:
        return "Crashed";
    case ScanFailure::TimedOut:
        return "TimedOut";
    case ScanFailure::NotAPlugin:
        return "NotAPlugin";
    case ScanFailure::LoadError:
        return "LoadError";
    }
    return "LoadError";
}

std::optional<ScanFailure> parseFailure(std::string_view name)
{
    for (const auto failure :
         {ScanFailure::Crashed, ScanFailure::TimedOut, ScanFailure::NotAPlugin, ScanFailure::LoadError})
        if (failureName(failure) == name)
            return failure;
    return std::nullopt;
}

std::string extensionFor(PluginFormatId format)
{
    switch (format)
    {
    case PluginFormatId::Vst3:
        return ".vst3";
    case PluginFormatId::Clap:
        return ".clap";
    case PluginFormatId::AudioUnit:
        return ".component";
    case PluginFormatId::Lv2:
        return {};
    }
    return {};
}

std::optional<PluginFormatId> formatForFile(const fs::path& file)
{
    const auto extension = lower(toUtf8(file.extension()));
    for (const auto format : {PluginFormatId::Vst3, PluginFormatId::Clap, PluginFormatId::AudioUnit})
        if (extension == extensionFor(format))
            return format;
    return std::nullopt;
}
} // namespace backlinedsp::scan_detail
