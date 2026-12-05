// Sesiones recientes (WS-249 a): las 8 últimas rutas abiertas o guardadas, en un archivo JSON de la carpeta de datos.

#include "backlinedsp/session/RecentSessions.h"

#include "session/AtomicFile.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <system_error>
#include <utility>

namespace fs = std::filesystem;

namespace backlinedsp
{
namespace
{
constexpr const char* kFormat = "backlinedsp.recentSessions";
constexpr int kVersion = 1;

/// Texto con el que se comparan dos rutas: absoluta, sin `..` ni `.`, sin barra final y (Windows) en minúsculas.
std::string comparable(const fs::path& path)
{
    std::error_code ec;
    auto text = fs::absolute(path, ec).lexically_normal().generic_string();
    while (text.size() > 1 && text.back() == '/')
        text.pop_back();
#ifdef _WIN32
    for (auto& c : text)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
#endif
    return text;
}
} // namespace

RecentSessions::RecentSessions(fs::path file, Clock clock) : file_(std::move(file)), clock_(std::move(clock))
{
}

std::string RecentSessions::toIsoUtc(std::chrono::system_clock::time_point time)
{
    const auto seconds =
        std::chrono::time_point_cast<std::chrono::seconds>(time).time_since_epoch().count(); // desde 1970-01-01
    long long days = seconds / 86400;
    long long rest = seconds % 86400;
    if (rest < 0)
    {
        rest += 86400;
        --days;
    }
    // días desde 1970-01-01 → fecha civil (algoritmo de Howard Hinnant)
    days += 719468;
    const long long era = (days >= 0 ? days : days - 146096) / 146097;
    const auto doe = static_cast<unsigned>(days - era * 146097);
    const auto yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const long long year = static_cast<long long>(yoe) + era * 400;
    const auto doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const auto mp = (5 * doy + 2) / 153;
    const auto day = doy - (153 * mp + 2) / 5 + 1;
    const auto month = mp < 10 ? mp + 3 : mp - 9;
    char text[48];
    std::snprintf(text, sizeof text, "%04lld-%02u-%02uT%02lld:%02lld:%02lldZ", year + (month <= 2 ? 1 : 0), month, day,
                  rest / 3600, rest % 3600 / 60, rest % 60);
    return text;
}

std::string RecentSessions::toUtf8(const fs::path& path)
{
    const auto text = path.generic_u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

fs::path RecentSessions::fromUtf8(const std::string& text)
{
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
}

bool RecentSessions::samePath(const fs::path& a, const fs::path& b)
{
    if (a.empty() || b.empty())
        return false;
    return comparable(a) == comparable(b);
}

void RecentSessions::load()
{
    paths_.clear();
    usedAt_.clear();
    std::ifstream in(file_, std::ios::binary);
    if (!in)
        return;
    std::ostringstream bytes;
    bytes << in.rdbuf();
    in.close();
    const auto doc = nlohmann::json::parse(bytes.str(), nullptr, false);
    if (!doc.is_object() || !doc.contains("paths") || !doc["paths"].is_array())
    {
        // WS-249 (a): un archivo con contenido que no es una lista se aparta como `.corrupto` en vez de dejar que el
        // siguiente guardado lo sobrescriba en silencio; si ya hay una copia, la nueva lleva sufijo numerado
        // (`.corrupto.2`, `.corrupto.3`…) y la anterior no se pisa. Uno vacío no tiene nada que salvar.
        const auto text = bytes.str();
        const bool blank = std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isspace(c) != 0; });
        if (!blank)
        {
            auto aside = file_;
            aside += ".corrupto";
            std::error_code ec;
            for (int n = 2; fs::exists(aside, ec) && n < 1000; ++n)
            {
                aside = file_;
                aside += ".corrupto." + std::to_string(n);
            }
            fs::rename(file_, aside, ec);
        }
        return;
    }
    for (const auto& item : doc["paths"])
    {
        // Una entrada es una ruta suelta (formato antiguo, sin fecha) o `{"path": "...", "usedAt": "..."}`.
        std::string text;
        std::string when;
        if (item.is_string())
            text = item.get<std::string>();
        else if (item.is_object() && item.contains("path") && item["path"].is_string())
        {
            text = item["path"].get<std::string>();
            if (item.contains("usedAt") && item["usedAt"].is_string())
                when = item["usedAt"].get<std::string>();
        }
        if (text.empty())
            continue;
        const auto path = fromUtf8(text);
        const bool repeated = std::any_of(paths_.begin(), paths_.end(),
                                          [&](const std::string& known) { return samePath(fromUtf8(known), path); });
        if (!repeated && paths_.size() < kMaxEntries)
        {
            paths_.push_back(text);
            usedAt_.push_back(when);
        }
    }
}

bool RecentSessions::save() const
{
    nlohmann::json entries = nlohmann::json::array();
    for (std::size_t i = 0; i < paths_.size(); ++i)
    {
        nlohmann::json entry = {{"path", paths_[i]}};
        if (i < usedAt_.size() && !usedAt_[i].empty())
            entry["usedAt"] = usedAt_[i];
        entries.push_back(std::move(entry));
    }
    nlohmann::json doc = {{"format", kFormat}, {"version", kVersion}, {"paths", entries}};
    std::error_code ec;
    if (!file_.parent_path().empty())
        fs::create_directories(file_.parent_path(), ec);
    return session_detail::writeFileAtomic(file_, doc.dump(2) + "\n", false).ok;
}

void RecentSessions::erasePath(const fs::path& session)
{
    for (std::size_t i = paths_.size(); i-- > 0;)
        if (samePath(fromUtf8(paths_[i]), session))
        {
            paths_.erase(paths_.begin() + static_cast<std::ptrdiff_t>(i));
            usedAt_.erase(usedAt_.begin() + static_cast<std::ptrdiff_t>(i));
        }
}

bool RecentSessions::add(const fs::path& session)
{
    if (session.empty())
        return true;
    erasePath(session);
    paths_.insert(paths_.begin(), toUtf8(session));
    usedAt_.insert(usedAt_.begin(), toIsoUtc(clock_ ? clock_() : std::chrono::system_clock::now()));
    if (paths_.size() > kMaxEntries)
    {
        paths_.resize(kMaxEntries);
        usedAt_.resize(kMaxEntries);
    }
    return save();
}

bool RecentSessions::remove(const fs::path& session)
{
    const auto before = paths_.size();
    erasePath(session);
    return paths_.size() != before && save();
}

bool RecentSessions::clear()
{
    paths_.clear();
    usedAt_.clear();
    return save();
}
} // namespace backlinedsp
