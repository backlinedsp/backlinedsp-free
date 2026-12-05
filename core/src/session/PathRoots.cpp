#include "session/PathRoots.h"

#include <cstdlib>

namespace fs = std::filesystem;

namespace backlinedsp::session_detail
{
namespace
{
std::string environmentVariable(const char* name)
{
#ifdef _WIN32
    char* value = nullptr;
    std::size_t size = 0;
    std::string out;
    if (_dupenv_s(&value, &size, name) == 0 && value != nullptr)
        out = value;
    std::free(value);
    return out;
#else
    const char* value = std::getenv(name);
    return value ? value : "";
#endif
}
} // namespace

PathRootMap defaultPathRoots()
{
    PathRootMap roots;
#ifdef _WIN32
    if (auto common = environmentVariable("CommonProgramFiles"); !common.empty())
    {
        roots["VST3"] = fs::path(common) / "VST3";
        roots["CLAP"] = fs::path(common) / "CLAP";
    }
    if (auto local = environmentVariable("LOCALAPPDATA"); !local.empty())
    {
        roots["VST3_USER"] = fs::path(local) / "Programs" / "Common" / "VST3";
        roots["CLAP_USER"] = fs::path(local) / "Programs" / "Common" / "CLAP";
    }
#elif defined(__APPLE__)
    roots["VST3"] = "/Library/Audio/Plug-Ins/VST3";
    roots["CLAP"] = "/Library/Audio/Plug-Ins/CLAP";
    if (auto home = environmentVariable("HOME"); !home.empty())
    {
        roots["VST3_USER"] = fs::path(home) / "Library/Audio/Plug-Ins/VST3";
        roots["CLAP_USER"] = fs::path(home) / "Library/Audio/Plug-Ins/CLAP";
    }
#else
    roots["VST3"] = "/usr/lib/vst3";
    roots["CLAP"] = "/usr/lib/clap";
    if (auto home = environmentVariable("HOME"); !home.empty())
    {
        roots["VST3_USER"] = fs::path(home) / ".vst3";
        roots["CLAP_USER"] = fs::path(home) / ".clap";
    }
#endif
    return roots;
}

std::optional<fs::path> resolveSymbolicPath(std::string_view symbolic, const PathRootMap& roots)
{
    if (symbolic.empty() || symbolic.front() != '$')
        return std::nullopt;
    const auto slash = symbolic.find('/');
    const auto rootName = symbolic.substr(1, slash == std::string_view::npos ? std::string_view::npos : slash - 1);
    const auto it = roots.find(rootName);
    if (it == roots.end())
        return std::nullopt;

    fs::path result = it->second;
    if (slash == std::string_view::npos)
        return result;

    // Se rechazan ".." y separadores o unidades de Windows en el resto: una sesión ajena no debe poder apuntar fuera
    // de la raíz.
    std::string_view rest = symbolic.substr(slash + 1);
    while (!rest.empty())
    {
        const auto next = rest.find('/');
        const auto part = rest.substr(0, next);
        if (part == ".." || part.find('\\') != std::string_view::npos || part.find(':') != std::string_view::npos)
            return std::nullopt;
        if (!part.empty() && part != ".")
            result /= fs::path(std::u8string(part.begin(), part.end()));
        if (next == std::string_view::npos)
            break;
        rest.remove_prefix(next + 1);
    }
    return result;
}

std::optional<std::string> toSymbolicPath(const fs::path& absolute, const PathRootMap& roots)
{
    std::optional<std::string> best;
    std::size_t bestLength = 0;
    const auto target = absolute.lexically_normal();
    for (const auto& [name, root] : roots)
    {
        const auto normalRoot = root.lexically_normal();
        const auto relative = target.lexically_relative(normalRoot);
        if (relative.empty() || *relative.begin() == "..")
            continue;
        const auto length = normalRoot.native().size();
        if (length > bestLength)
        {
            bestLength = length;
            best = "$" + name + "/" + relative.generic_string();
        }
    }
    return best;
}
} // namespace backlinedsp::session_detail
