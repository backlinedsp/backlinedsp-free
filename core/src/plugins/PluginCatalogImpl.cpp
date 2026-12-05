// Catálogo de plugins con caché firmada y lista negra (WS-013): ver PluginCatalogImpl.h.

#include "plugins/PluginCatalogImpl.h"

#include "session/AtomicFile.h"
#include "session/BlobCodec.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <limits>
#include <random>
#include <sstream>

namespace backlinedsp::scan_detail
{
namespace fs = std::filesystem;
using json = nlohmann::json;

namespace
{
/// Motivo de lista negra tal como lo publica el protocolo (docs/protocol.md): "crashed", "timedOut"... El archivo del
/// catálogo de versiones anteriores guardaba la grafía de ScanProtocol ("Crashed", "TimedOut"): se normaliza al leer.
std::string protocolReason(std::string reason)
{
    if (!reason.empty())
        reason[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(reason[0])));
    return reason;
}

constexpr int kFormatVersion = 2;         ///< v2 (WS-048 a): las descripciones llevan la latencia medida
constexpr int kOldestReadableVersion = 1; ///< v1 se lee igual: sin latencia (-1) y sin forzar un re-escaneo
constexpr int kBlacklistVersion = 1;

/// ¿Es un entero que cabe en int64? (un unsigned mayor que INT64_MAX se desbordaría en silencio)
bool isInt64(const json& value)
{
    return value.is_number_integer() &&
           (!value.is_number_unsigned() ||
            value.get<std::uint64_t>() <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()));
}

/// Campo entero opcional: ausente = 0; presente y entero = su valor; cualquier otro tipo = false (entrada dañada).
bool readInt64(const json& object, const char* key, std::int64_t& out)
{
    out = 0;
    const auto it = object.find(key);
    if (it == object.end())
        return true;
    if (!isInt64(*it))
        return false;
    out = it->get<std::int64_t>();
    return true;
}

/// Campo de texto opcional: ausente = vacío; presente y cadena = su valor; otro tipo = false.
bool readString(const json& object, const char* key, std::string& out)
{
    out.clear();
    const auto it = object.find(key);
    if (it == object.end())
        return true;
    if (!it->is_string())
        return false;
    out = it->get<std::string>();
    return true;
}

std::string dumpCanonical(const json& value)
{
    return value.dump(-1, ' ', false, json::error_handler_t::replace);
}

std::optional<std::string> readFile(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    if (!in.is_open())
        return std::nullopt;
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

std::string nowIsoUtc()
{
    const auto time = std::time(nullptr);
    std::tm utc{};
#if defined(_WIN32)
    gmtime_s(&utc, &time);
#else
    gmtime_r(&time, &utc);
#endif
    char buffer[32];
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &utc);
    return buffer;
}

std::string normalized(std::string_view text)
{
    std::string result;
    for (const unsigned char c : text)
        if (std::isalnum(c))
            result.push_back(static_cast<char>(std::tolower(c)));
    return result;
}

/// Compara versiones "1.2.10" por grupos de dígitos; el texto no numérico se ignora.
int compareVersions(std::string_view a, std::string_view b)
{
    const auto numbers = [](std::string_view text)
    {
        std::vector<long long> result;
        long long current = 0;
        bool inNumber = false;
        for (const char c : text)
        {
            if (std::isdigit(static_cast<unsigned char>(c)))
            {
                current = current * 10 + (c - '0');
                inNumber = true;
            }
            else if (inNumber)
            {
                result.push_back(current);
                current = 0;
                inNumber = false;
            }
        }
        if (inNumber)
            result.push_back(current);
        return result;
    };
    const auto x = numbers(a);
    const auto y = numbers(b);
    for (std::size_t i = 0; i < std::max(x.size(), y.size()); ++i)
    {
        const auto left = i < x.size() ? x[i] : 0;
        const auto right = i < y.size() ? y[i] : 0;
        if (left != right)
            return left < right ? -1 : 1;
    }
    return 0;
}

/// Preferencia entre formatos distintos al del plugin que falta: CLAP > VST3 > AU.
int formatRank(PluginFormatId format)
{
    switch (format)
    {
    case PluginFormatId::Clap:
        return 0;
    case PluginFormatId::Vst3:
        return 1;
    case PluginFormatId::AudioUnit:
        return 2;
    case PluginFormatId::Lv2:
        return 3;
    }
    return 4;
}

std::array<std::uint8_t, 32> sha256Raw(std::string_view data)
{
    const auto hex = session_detail::sha256Hex(
        std::span<const std::byte>(reinterpret_cast<const std::byte*>(data.data()), data.size()));
    std::array<std::uint8_t, 32> raw{};
    for (std::size_t i = 0; i < raw.size(); ++i)
        raw[i] = static_cast<std::uint8_t>(std::stoi(hex.substr(i * 2, 2), nullptr, 16));
    return raw;
}
} // namespace

std::string hmacSha256Hex(std::string_view key, std::string_view message)
{
    constexpr std::size_t kBlock = 64;
    std::array<std::uint8_t, kBlock> block{};
    if (key.size() > kBlock)
    {
        const auto digest = sha256Raw(key);
        std::copy(digest.begin(), digest.end(), block.begin());
    }
    else
        std::copy(key.begin(), key.end(), block.begin());

    std::string inner(kBlock, '\0');
    std::string outer(kBlock, '\0');
    for (std::size_t i = 0; i < kBlock; ++i)
    {
        inner[i] = static_cast<char>(block[i] ^ 0x36);
        outer[i] = static_cast<char>(block[i] ^ 0x5c);
    }
    inner.append(message);
    const auto innerDigest = sha256Raw(inner);
    outer.append(reinterpret_cast<const char*>(innerDigest.data()), innerDigest.size());
    const auto digest = sha256Raw(outer);

    static constexpr char kHex[] = "0123456789abcdef";
    std::string hex;
    for (const auto byte : digest)
    {
        hex.push_back(kHex[byte >> 4]);
        hex.push_back(kHex[byte & 0x0F]);
    }
    return hex;
}

CatalogImpl::CatalogImpl(fs::path dataDirectory) : dir_(std::move(dataDirectory))
{
}

fs::path CatalogImpl::catalogFile() const
{
    return dir_ / "catalog.json";
}

fs::path CatalogImpl::keyFile() const
{
    return dir_ / "catalog.key";
}

fs::path CatalogImpl::blacklistFile() const
{
    return dir_ / "blacklist.json";
}

std::string CatalogImpl::installKey()
{
    if (auto text = readFile(keyFile()); text && text->size() >= 32)
    {
        while (!text->empty() && std::isspace(static_cast<unsigned char>(text->back())))
            text->pop_back();
        if (text->size() >= 32)
            return *text;
    }
    std::random_device device;
    static constexpr char kHex[] = "0123456789abcdef";
    std::string key;
    for (int i = 0; i < 64; ++i)
        key.push_back(kHex[device() & 0x0F]);
    std::error_code ec;
    fs::create_directories(dir_, ec);
    session_detail::writeFileAtomic(keyFile(), key, false);
    return key;
}

void CatalogImpl::warn(std::string message)
{
    // Mismo mecanismo que el resto del motor para avisos de arranque (EngineImpl): una línea "[motor] ..." en stderr.
    // Además se guarda para que los tests (y quien llame) la lean sin capturar stderr.
    std::fprintf(stderr, "[motor] %s\n", message.c_str());
    warnings_.push_back(std::move(message));
}

void CatalogImpl::preserveDamaged(const fs::path& file, bool& damaged)
{
    if (!damaged)
        return;
    damaged = false; // una sola copia por arranque, haya salido bien o no
    std::error_code ec;
    if (!fs::exists(file, ec))
        return;
    std::string error;
    const auto copy = session_detail::copyDamagedFile(file, error);
    if (copy.empty())
        warn(file.filename().string() + ": estaba dañado y no se pudo guardar una copia (" + error +
             "); se sobrescribe igualmente");
    else
        warn(file.filename().string() + ": estaba dañado; se guarda una copia en " + copy.filename().string() +
             " antes de sobrescribirlo");
}

bool CatalogImpl::load()
{
    entries_.clear();
    blacklist_.clear();
    warnings_.clear();
    dirty_ = false;
    catalogDamaged_ = false;
    blacklistDamaged_ = false;
    // WS-189: cargar nunca lanza ni escribe en catalog.json / blacklist.json. Un archivo ilegible o con tipos
    // incorrectos se ignora (se avisa) y el catálogo se reescanea bajo demanda.
    loadBlacklist();
    try
    {
        if (loadCatalogFile())
            return true;
        catalogDamaged_ = true; // el archivo existe (si no, loadCatalogFile() habría devuelto true)
    }
    catch (const std::exception& error)
    {
        catalogDamaged_ = true;
        warn(std::string("catalog.json: error inesperado al leerlo (") + error.what() +
             "): se ignora y el catálogo queda vacío; reescanea los plugins");
    }
    entries_.clear();
    dirty_ = false;
    return false;
}

bool CatalogImpl::loadCatalogFile()
{
    const auto text = readFile(catalogFile());
    if (!text)
        return true; // primera ejecución: catálogo vacío

    const auto document = json::parse(*text, nullptr, false);
    if (!document.is_object() || !document.contains("entries") || !document["entries"].is_array() ||
        !document.contains("signature") || !document["signature"].is_string())
    {
        warn("catalog.json: no es un catálogo válido (vacío, truncado o con otra estructura): se ignora; reescanea los "
             "plugins");
        return false;
    }
    const auto versionIt = document.find("version");
    if (versionIt == document.end() || !isInt64(*versionIt))
    {
        warn("catalog.json: el campo \"version\" no es un entero: se ignora; reescanea los plugins");
        return false;
    }
    const auto version = versionIt->get<std::int64_t>();
    if (version < kOldestReadableVersion || version > kFormatVersion)
    {
        warn("catalog.json: versión " + std::to_string(version) + " no reconocida: se ignora; reescanea los plugins");
        return false;
    }

    // La firma cubre la versión que trae el documento: una caché v1 sigue siendo válida tal como se firmó.
    const json signed_{{"version", static_cast<int>(version)}, {"entries", document["entries"]}};
    if (hmacSha256Hex(installKey(), dumpCanonical(signed_)) != document["signature"].get<std::string>())
    {
        warn("catalog.json: la firma no coincide (editado o dañado): se ignora; reescanea los plugins");
        return false; // firma rota: se descarta la caché y se reescanea
    }

    int skipped = 0;
    for (const auto& item : document["entries"])
    {
        if (!item.is_object() || !item.contains("path") || !item["path"].is_string())
        {
            ++skipped;
            continue;
        }
        Entry entry;
        entry.path = item["path"].get<std::string>();
        if (!readInt64(item, "size", entry.signature.size) || !readInt64(item, "mtime", entry.signature.modifiedMs))
        {
            ++skipped;
            continue;
        }
        entry.signature.exists = true;
        if (item.contains("descriptions") && item["descriptions"].is_array())
            for (const auto& d : item["descriptions"])
                if (auto description = descriptionFromJson(d))
                {
                    if (description->absolutePath.empty()) // caché antigua (WS-089): la ruta de la entrada es absoluta
                        description->absolutePath = entry.path;
                    entry.descriptions.push_back(std::move(*description));
                }
        entries_[pathKey(fromUtf8(entry.path))] = std::move(entry);
    }
    if (skipped > 0)
    {
        catalogDamaged_ = true; // al reescribir se perderían esas entradas: se conserva una copia
        warn("catalog.json: " + std::to_string(skipped) +
             " entrada(s) con campos de tipo incorrecto se han ignorado; reescanea los plugins");
    }
    return true;
}

bool CatalogImpl::save()
{
    json entries = json::array();
    for (const auto& [key, entry] : entries_)
    {
        json descriptions = json::array();
        for (const auto& d : entry.descriptions)
            descriptions.push_back(descriptionToJson(d));
        entries.push_back({{"path", entry.path},
                           {"size", entry.signature.size},
                           {"mtime", entry.signature.modifiedMs},
                           {"descriptions", descriptions}});
    }
    const json signed_{{"version", kFormatVersion}, {"entries", entries}};
    json document = signed_;
    document["signature"] = hmacSha256Hex(installKey(), dumpCanonical(signed_));

    std::error_code ec;
    fs::create_directories(dir_, ec);
    preserveDamaged(catalogFile(), catalogDamaged_);
    const auto written = session_detail::writeFileAtomic(catalogFile(), dumpCanonical(document), false);
    if (written.ok)
        dirty_ = false;
    return written.ok;
}

void CatalogImpl::loadBlacklist()
{
    try
    {
        const auto text = readFile(blacklistFile());
        if (!text)
            return;
        const auto document = json::parse(*text, nullptr, false);
        if (!document.is_object() || !document.contains("entries") || !document["entries"].is_array())
        {
            blacklistDamaged_ = true;
            warn("blacklist.json: no es una lista negra válida: se ignora");
            return;
        }
        int skipped = 0;
        for (const auto& item : document["entries"])
        {
            if (!item.is_object() || !item.contains("path") || !item["path"].is_string())
            {
                ++skipped;
                continue;
            }
            BlacklistEntry entry;
            entry.path = item["path"].get<std::string>();
            // reason y when ausentes = vacío (como antes); presentes con otro tipo = entrada dañada, se salta.
            if (!readString(item, "reason", entry.reason) || !readString(item, "when", entry.when))
            {
                ++skipped;
                continue;
            }
            entry.reason = protocolReason(std::move(entry.reason));
            blacklist_[pathKey(fromUtf8(entry.path))] = std::move(entry);
        }
        if (skipped > 0)
        {
            blacklistDamaged_ = true;
            warn("blacklist.json: " + std::to_string(skipped) +
                 " entrada(s) con campos de tipo incorrecto se han ignorado");
        }
    }
    catch (const std::exception& error)
    {
        blacklistDamaged_ = true;
        blacklist_.clear();
        warn(std::string("blacklist.json: error inesperado al leerla (") + error.what() + "): se ignora");
    }
}

bool CatalogImpl::saveBlacklist()
{
    json entries = json::array();
    for (const auto& [key, entry] : blacklist_)
        entries.push_back({{"path", entry.path}, {"reason", entry.reason}, {"when", entry.when}});
    const json document{{"version", kBlacklistVersion}, {"entries", entries}};
    std::error_code ec;
    fs::create_directories(dir_, ec);
    preserveDamaged(blacklistFile(), blacklistDamaged_);
    return session_detail::writeFileAtomic(blacklistFile(),
                                           document.dump(2, ' ', false, json::error_handler_t::replace), false)
        .ok;
}

std::vector<PluginDescription> CatalogImpl::all() const
{
    std::vector<PluginDescription> result;
    for (const auto& [key, entry] : entries_)
        result.insert(result.end(), entry.descriptions.begin(), entry.descriptions.end());
    return result;
}

std::optional<PluginDescription> CatalogImpl::find(PluginFormatId format, std::string_view uid) const
{
    for (const auto& [key, entry] : entries_)
        for (const auto& d : entry.descriptions)
            if (d.ref.format == format && d.ref.uid == uid)
                return d;
    return std::nullopt;
}

bool CatalogImpl::rememberEditorSize(PluginFormatId format, std::string_view uid, std::string_view version,
                                     const EditorSize& size)
{
    bool found = false;
    bool changed = false;
    for (auto& [key, entry] : entries_)
        for (auto& d : entry.descriptions)
            if (d.ref.format == format && d.ref.uid == uid && d.ref.version == version)
            {
                found = true;
                if (d.editorSize != size)
                {
                    d.editorSize = size;
                    changed = true;
                }
            }
    if (!found)
        return false;
    if (changed)
    {
        dirty_ = true;
        return save();
    }
    return true;
}

std::vector<PluginDescription> CatalogImpl::substitutesFor(const PluginRef& missing) const
{
    const auto vendor = normalized(missing.vendor);
    const auto name = normalized(missing.name);
    std::vector<PluginDescription> candidates;
    if (name.empty())
        return candidates;
    for (const auto& [key, entry] : entries_)
        for (const auto& d : entry.descriptions)
        {
            if (normalized(d.ref.vendor) != vendor || normalized(d.ref.name) != name)
                continue;
            if (d.ref.format == missing.format && d.ref.uid == missing.uid)
                continue; // el propio plugin lo resuelve find()
            candidates.push_back(d);
        }

    // Primero el mismo formato (otra versión, la más nueva antes); luego CLAP > VST3 > AU. Estable: a igualdad,
    // el orden del catálogo.
    std::stable_sort(candidates.begin(), candidates.end(),
                     [&](const PluginDescription& a, const PluginDescription& b)
                     {
                         const bool aSame = a.ref.format == missing.format;
                         const bool bSame = b.ref.format == missing.format;
                         if (aSame != bSame)
                             return aSame;
                         if (aSame)
                             return compareVersions(a.ref.version, b.ref.version) > 0;
                         return formatRank(a.ref.format) < formatRank(b.ref.format);
                     });
    return candidates;
}

bool CatalogImpl::isBlacklisted(const fs::path& file) const
{
    return blacklist_.count(pathKey(file)) != 0;
}

std::vector<BlacklistedFile> CatalogImpl::blacklisted() const
{
    std::vector<BlacklistedFile> result;
    for (const auto& [key, entry] : blacklist_)
        result.push_back({entry.path, entry.reason, entry.when});
    return result;
}

void CatalogImpl::unblacklist(const fs::path& file)
{
    if (blacklist_.erase(pathKey(file)) != 0)
        saveBlacklist();
}

std::unordered_map<std::string, CacheInfo> CatalogImpl::cacheSnapshot() const
{
    std::unordered_map<std::string, CacheInfo> result;
    for (const auto& [key, entry] : entries_)
        result[key] = CacheInfo{entry.signature, static_cast<int>(entry.descriptions.size())};
    return result;
}

std::unordered_set<std::string> CatalogImpl::blacklistSnapshot() const
{
    std::unordered_set<std::string> result;
    for (const auto& [key, entry] : blacklist_)
        result.insert(key);
    return result;
}

void CatalogImpl::store(const fs::path& file, const FileSignature& signature,
                        std::vector<PluginDescription> descriptions)
{
    Entry entry;
    entry.path = toUtf8(file);
    entry.signature = signature;
    entry.descriptions = std::move(descriptions);
    entries_[pathKey(file)] = std::move(entry);
    dirty_ = true;
}

void CatalogImpl::blacklist(const fs::path& file, ScanFailure reason)
{
    BlacklistEntry entry;
    entry.path = toUtf8(file);
    entry.reason = protocolReason(failureName(reason));
    entry.when = nowIsoUtc();
    blacklist_[pathKey(file)] = std::move(entry);
    if (entries_.erase(pathKey(file)) != 0)
        dirty_ = true;
    saveBlacklist();
}

int CatalogImpl::pruneMissingFiles()
{
    int removed = 0;
    for (auto it = entries_.begin(); it != entries_.end();)
    {
        std::error_code ec;
        if (!fs::exists(fromUtf8(it->second.path), ec) && !ec)
        {
            it = entries_.erase(it);
            ++removed;
        }
        else
            ++it;
    }
    if (removed > 0)
        dirty_ = true;
    return removed;
}

int CatalogImpl::purgeOutside(const std::unordered_set<std::string>& keep, const std::vector<PluginFormatId>& formats)
{
    int removed = 0;
    for (auto it = entries_.begin(); it != entries_.end();)
    {
        const auto format = formatForFile(fromUtf8(it->second.path));
        const bool inScope =
            formats.empty() || (format && std::find(formats.begin(), formats.end(), *format) != formats.end());
        if (inScope && keep.count(it->first) == 0)
        {
            it = entries_.erase(it);
            ++removed;
        }
        else
            ++it;
    }
    if (removed > 0)
        dirty_ = true;
    return removed;
}

int CatalogImpl::pruneBlacklistMissing()
{
    int removed = 0;
    for (auto it = blacklist_.begin(); it != blacklist_.end();)
    {
        std::error_code ec;
        if (!fs::exists(fromUtf8(it->second.path), ec) && !ec)
        {
            it = blacklist_.erase(it);
            ++removed;
        }
        else
            ++it;
    }
    if (removed > 0)
        saveBlacklist();
    return removed;
}

std::unique_ptr<PluginCatalog> createCatalogImpl(const fs::path& dataDirectory)
{
    return std::make_unique<CatalogImpl>(dataDirectory);
}
} // namespace backlinedsp::scan_detail

namespace backlinedsp
{
std::unique_ptr<PluginCatalog> createPluginCatalog(const std::filesystem::path& dataDirectory)
{
    return scan_detail::createCatalogImpl(dataDirectory);
}
} // namespace backlinedsp
