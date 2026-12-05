// Proceso escáner (WS-013): ver ScanWorker.h. El padre nunca carga plugins; esto corre solo en el hijo `--scan-worker`.

#include "backlinedsp/plugins/ScanWorker.h"

#include "backlinedsp/plugins/PluginFormat.h"
#include "plugins/ScanProtocol.h"

#include <nlohmann/json.hpp>

#include <fstream>
#include <ostream>
#include <stdexcept>
#include <string>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace backlinedsp
{
namespace
{
using json = nlohmann::json;
namespace fs = std::filesystem;

struct ListEntry
{
    PluginFormatId format = PluginFormatId::Vst3;
    fs::path file;
};

std::vector<ListEntry> readList(const fs::path& listFile, bool& ok)
{
    std::vector<ListEntry> entries;
    std::ifstream in(listFile, std::ios::binary);
    ok = in.is_open();
    std::string line;
    while (std::getline(in, line))
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        const auto tab = line.find('\t');
        if (tab == std::string::npos)
            continue;
        const auto format = parsePluginFormat(std::string_view(line).substr(0, tab));
        if (!format)
            continue;
        entries.push_back({*format, scan_detail::fromUtf8(line.substr(tab + 1))});
    }
    return entries;
}

void emit(std::ostream& out, const json& message)
{
    // El salto de línea previo separa el mensaje de cualquier basura sin terminar que haya escrito un plugin.
    out << '\n'
        << scan_detail::kLinePrefix << message.dump(-1, ' ', false, json::error_handler_t::replace) << '\n'
        << std::flush;
}

/// Sin diálogos de error del SO si un plugin tira el proceso: el padre lo detecta por la salida y sigue.
void suppressCrashDialogs()
{
#if defined(_WIN32)
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
#endif
}
} // namespace

int runScanWorkerWith(const fs::path& listFile, std::ostream& out, const ScanDescribeFn& describe)
{
    suppressCrashDialogs();
    bool readable = false;
    const auto entries = readList(listFile, readable);
    if (!readable)
        return 2;

    emit(out, {{"ready", true}});
    for (std::size_t i = 0; i < entries.size(); ++i)
    {
        const auto index = static_cast<int>(i);
        emit(out, {{"begin", index}});
        try
        {
            const auto descriptions = describe(entries[i].format, entries[i].file);
            if (descriptions.empty())
            {
                emit(out, {{"file", index}, {"failure", scan_detail::failureName(ScanFailure::NotAPlugin)}});
                continue;
            }
            json array = json::array();
            for (const auto& description : descriptions)
                array.push_back(scan_detail::descriptionToJson(description));
            emit(out, {{"file", index}, {"descriptions", array}});
        }
        catch (...)
        {
            emit(out, {{"file", index}, {"failure", scan_detail::failureName(ScanFailure::LoadError)}});
        }
    }
    emit(out, {{"done", true}});
    return 0;
}

int runScanWorker(const fs::path& listFile, std::ostream& out)
{
    auto formats = createBuiltInPluginFormats();
    const ScanDescribeFn describe = [&formats](PluginFormatId id, const fs::path& file)
    {
        for (const auto& format : formats)
            if (format->id() == id)
                return format->describeFile(file);
        throw std::runtime_error("formato no disponible en este sistema");
    };
    return runScanWorkerWith(listFile, out, describe);
}
} // namespace backlinedsp
