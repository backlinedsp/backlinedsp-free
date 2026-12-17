#include "backlinedsp/ui/rack/PluginLibraryLogic.h"
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/protocol/ProtocolServer.h" // userDataDirectory()
#include "backlinedsp/ui/DesignText.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <system_error>

namespace fs = std::filesystem;

namespace backlinedsp::ui
{
namespace
{
// Plegado de U+00C0..U+00FF (Latin-1 suplemento) a ASCII en minúscula. nullptr = se deja como está (× y ÷).
constexpr const char* kLatin1Fold[64] = {
    "a", "a", "a", "a", "a", "a", "ae", "c",     "e", "e", "e", "e", "i", "i", "i",  "i",  // C0-CF
    "d", "n", "o", "o", "o", "o", "o",  nullptr, "o", "u", "u", "u", "u", "y", "th", "ss", // D0-DF
    "a", "a", "a", "a", "a", "a", "ae", "c",     "e", "e", "e", "e", "i", "i", "i",  "i",  // E0-EF
    "d", "n", "o", "o", "o", "o", "o",  nullptr, "o", "u", "u", "u", "u", "y", "th", "y"}; // F0-FF

void appendUtf8(std::string& out, char32_t cp)
{
    if (cp < 0x80)
        out += static_cast<char>(cp);
    else if (cp < 0x800)
    {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
    else if (cp < 0x10000)
    {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
    else
    {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

std::string lowerAscii(std::string_view s)
{
    std::string out(s);
    for (auto& c : out)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return out;
}

std::string envValue(const char* name)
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

bool sameKey(const PluginKey& a, const PluginKey& b)
{
    return a == b;
}

/// Quita espacios (y tabuladores) de los extremos.
std::string trimSpaces(const std::string& text)
{
    const auto isSpace = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && isSpace(text[begin]))
        ++begin;
    while (end > begin && isSpace(text[end - 1]))
        --end;
    return text.substr(begin, end - begin);
}

/// Caracteres Unicode de un texto UTF-8 (cuenta los bytes que no son de continuación).
std::size_t utf8Length(const std::string& text)
{
    std::size_t n = 0;
    for (const unsigned char c : text)
        if ((c & 0xC0) != 0x80)
            ++n;
    return n;
}
} // namespace

std::string foldText(std::string_view text)
{
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size();)
    {
        const auto b = static_cast<unsigned char>(text[i]);
        if (b < 0x80)
        {
            out += static_cast<char>(b >= 'A' && b <= 'Z' ? b - 'A' + 'a' : b);
            ++i;
            continue;
        }
        int extra = 0;
        char32_t cp = 0;
        if ((b & 0xE0) == 0xC0)
        {
            extra = 1;
            cp = b & 0x1F;
        }
        else if ((b & 0xF0) == 0xE0)
        {
            extra = 2;
            cp = b & 0x0F;
        }
        else if ((b & 0xF8) == 0xF0)
        {
            extra = 3;
            cp = b & 0x07;
        }
        if (extra == 0 || i + static_cast<std::size_t>(extra) >= text.size())
        {
            // Byte suelto o secuencia truncada: se copia tal cual.
            out += static_cast<char>(b);
            ++i;
            continue;
        }
        bool valid = true;
        for (int k = 1; k <= extra; ++k)
        {
            const auto cb = static_cast<unsigned char>(text[i + static_cast<std::size_t>(k)]);
            if ((cb & 0xC0) != 0x80)
            {
                valid = false;
                break;
            }
            cp = (cp << 6) | (cb & 0x3F);
        }
        if (!valid)
        {
            out += static_cast<char>(b);
            ++i;
            continue;
        }
        i += static_cast<std::size_t>(extra) + 1;
        if (cp >= 0x300 && cp <= 0x36F)
            continue; // acento combinado (forma NFD)
        if (cp >= 0xC0 && cp <= 0xFF && kLatin1Fold[cp - 0xC0] != nullptr)
            out += kLatin1Fold[cp - 0xC0];
        else
            appendUtf8(out, cp);
    }
    return out;
}

PluginKey keyOf(const PluginRef& ref)
{
    return {ref.format, ref.uid};
}

std::string categoryLabel(const PluginDescription& plugin)
{
    const auto& raw = plugin.category;
    const auto lower = lowerAscii(raw);
    if (plugin.isInstrument || lower.rfind("instrument", 0) == 0)
        return i18n::tr("app.library.category.instrument");
    if (lower.empty())
        return i18n::tr("app.library.category.other");
    if (lower == "audio-effect" || lower == "fx" || lower == "effect")
        return i18n::tr("app.library.category.effect");
    std::string sub = raw;
    const auto bar = raw.find('|');
    if (bar != std::string::npos)
        sub = raw.substr(bar + 1);
    const auto nextBar = sub.find('|');
    if (nextBar != std::string::npos)
        sub = sub.substr(0, nextBar);
    const auto s = lowerAscii(sub);
    if (s == "eq")
        return i18n::tr("app.library.category.eq");
    if (s == "dynamics")
        return i18n::tr("app.library.category.dynamics");
    if (s == "reverb")
        return i18n::tr("app.library.category.reverb");
    if (s == "delay")
        return i18n::tr("app.library.category.delay");
    if (s == "distortion")
        return i18n::tr("app.library.category.distortion");
    if (s == "filter")
        return i18n::tr("app.library.category.filter");
    if (s == "modulation")
        return i18n::tr("app.library.category.modulation");
    if (s == "pitch shift")
        return i18n::tr("app.library.category.pitch");
    if (s == "analyzer")
        return i18n::tr("app.library.category.analyzer");
    if (s == "tools")
        return i18n::tr("app.library.category.tools");
    if (sub.empty())
        return i18n::tr("app.library.category.effect");
    return sub;
}

// ---------------------------------------------------------------------------------------------------------------------
// LibraryPrefs
// ---------------------------------------------------------------------------------------------------------------------
LibraryPrefs::LibraryPrefs(fs::path directory) : directory_(std::move(directory))
{
}

fs::path LibraryPrefs::file() const
{
    return directory_.empty() ? fs::path{} : directory_ / kFileName;
}

bool LibraryPrefs::load()
{
    favorites_.clear();
    recent_.clear();
    scanFolders_.clear();
    keyParams_.clear();
    collections_.clear();
    nextCollectionNumber_ = 1;
    if (directory_.empty())
        return false;
    std::ifstream in(file(), std::ios::binary);
    if (!in)
        return false;
    try
    {
        const auto json = nlohmann::json::parse(in);
        const auto read = [](const nlohmann::json& list, std::vector<PluginKey>& out, std::size_t cap)
        {
            if (!list.is_array())
                return;
            for (const auto& item : list)
            {
                if (!item.is_object() || !item.contains("format") || !item.contains("uid") ||
                    !item["format"].is_string() || !item["uid"].is_string())
                    continue;
                const auto format = parsePluginFormat(item["format"].get<std::string>());
                if (!format)
                    continue;
                PluginKey key{*format, item["uid"].get<std::string>()};
                if (std::find_if(out.begin(), out.end(), [&](const PluginKey& k) { return sameKey(k, key); }) ==
                        out.end() &&
                    out.size() < cap)
                    out.push_back(std::move(key));
            }
        };
        if (json.is_object())
        {
            if (json.contains("favorites"))
                read(json["favorites"], favorites_, 100000);
            if (json.contains("recent"))
                read(json["recent"], recent_, kMaxRecent);
            // WS-087: las carpetas guardadas se conservan aunque ahora no existan (disco desconectado): la UI las
            // enseña en ámbar y el escaneo las omite.
            if (json.contains("scanFolders") && json["scanFolders"].is_array())
                for (const auto& item : json["scanFolders"])
                {
                    if (!item.is_string())
                        continue;
                    const auto path = normalizeFolderPath(item.get<std::string>());
                    if (!path.empty() && !hasScanFolder(path))
                        scanFolders_.push_back(path);
                }
            // WS-074: perfiles de parámetros clave. Una versión desconocida se ignora (la heurística manda); una
            // entrada mal formada se salta sin tirar las demás.
            if (json.contains("keyParams") && json["keyParams"].is_object() &&
                json.value("keyParamsVersion", 0) == kKeyParamsVersion)
                for (const auto& [name, list] : json["keyParams"].items())
                {
                    const auto colon = name.find(':');
                    if (colon == std::string::npos || !list.is_array())
                        continue;
                    const auto format = parsePluginFormat(name.substr(0, colon));
                    if (!format)
                        continue;
                    KeyProfile profile{PluginKey{*format, name.substr(colon + 1)}, {}};
                    for (const auto& id : list)
                        if (id.is_number_unsigned() && id.get<std::uint64_t>() <= 0xFFFFFFFFull &&
                            std::find(profile.params.begin(), profile.params.end(), ParamId{id.get<std::uint32_t>()}) ==
                                profile.params.end())
                            profile.params.push_back(ParamId{id.get<std::uint32_t>()});
                    const bool dup = std::any_of(keyParams_.begin(), keyParams_.end(),
                                                 [&](const KeyProfile& k) { return sameKey(k.key, profile.key); });
                    if (!dup)
                        keyParams_.push_back(std::move(profile));
                }
            // WS-083: colecciones. Una entrada mal formada se salta sin tirar las demás; un nombre vacío o repetido
            // también (el modelo exige nombres únicos).
            if (json.contains("collections") && json["collections"].is_array() &&
                json.value("collectionsVersion", 0) == kCollectionsVersion)
                for (const auto& item : json["collections"])
                {
                    if (!item.is_object() || !item.contains("id") || !item["id"].is_string() ||
                        !item.contains("name") || !item["name"].is_string())
                        continue;
                    Collection c;
                    c.id = item["id"].get<std::string>();
                    c.name = trimSpaces(item["name"].get<std::string>());
                    if (c.id.empty() || c.name.empty() || findCollection(c.id) != nullptr)
                        continue;
                    const auto folded = foldText(c.name);
                    if (std::any_of(collections_.begin(), collections_.end(),
                                    [&](const Collection& o) { return foldText(o.name) == folded; }))
                        continue;
                    if (item.contains("keys") && item["keys"].is_array())
                        for (const auto& k : item["keys"])
                        {
                            if (!k.is_object() || !k.contains("format") || !k.contains("uid") ||
                                !k["format"].is_string() || !k["uid"].is_string())
                                continue;
                            const auto format = parsePluginFormat(k["format"].get<std::string>());
                            if (!format)
                                continue;
                            CollectionItem entry{PluginKey{*format, k["uid"].get<std::string>()},
                                                 k.contains("name") && k["name"].is_string()
                                                     ? k["name"].get<std::string>()
                                                     : std::string{}};
                            if (std::none_of(c.items.begin(), c.items.end(),
                                             [&](const CollectionItem& o) { return sameKey(o.key, entry.key); }))
                                c.items.push_back(std::move(entry));
                        }
                    if (c.id.size() > 1 && c.id[0] == 'c')
                        nextCollectionNumber_ = std::max(nextCollectionNumber_, std::atoi(c.id.c_str() + 1) + 1);
                    collections_.push_back(std::move(c));
                }
        }
        return true;
    }
    catch (const nlohmann::json::exception&)
    {
        favorites_.clear();
        recent_.clear();
        scanFolders_.clear();
        keyParams_.clear();
        collections_.clear();
        nextCollectionNumber_ = 1;
        return false;
    }
}

bool LibraryPrefs::save() const
{
    if (directory_.empty())
        return true;
    const auto toJson = [](const std::vector<PluginKey>& keys)
    {
        auto list = nlohmann::json::array();
        for (const auto& k : keys)
            list.push_back({{"format", std::string(toString(k.format))}, {"uid", k.uid}});
        return list;
    };
    auto keyParams = nlohmann::json::object();
    for (const auto& k : keyParams_)
    {
        auto ids = nlohmann::json::array();
        for (const auto id : k.params)
            ids.push_back(id.value);
        keyParams[std::string(toString(k.key.format)) + ":" + k.key.uid] = std::move(ids);
    }
    auto collections = nlohmann::json::array();
    for (const auto& c : collections_)
    {
        auto keys = nlohmann::json::array();
        for (const auto& item : c.items)
            keys.push_back(
                {{"format", std::string(toString(item.key.format))}, {"uid", item.key.uid}, {"name", item.name}});
        collections.push_back({{"id", c.id}, {"name", c.name}, {"keys", std::move(keys)}});
    }
    nlohmann::json json = {{"version", 1},
                           {"favorites", toJson(favorites_)},
                           {"recent", toJson(recent_)},
                           {"scanFolders", scanFolders_},
                           {"keyParamsVersion", kKeyParamsVersion},
                           {"keyParams", std::move(keyParams)},
                           {"collectionsVersion", kCollectionsVersion},
                           {"collections", std::move(collections)}};
    std::error_code ec;
    fs::create_directories(directory_, ec);
    const auto target = file();
    auto temp = target;
    temp += ".tmp";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out)
            return false;
        out << json.dump(2);
        if (!out.good())
            return false;
    }
    fs::rename(temp, target, ec);
    if (ec)
    {
        fs::remove(temp, ec);
        return false;
    }
    return true;
}

bool LibraryPrefs::isFavorite(const PluginKey& key) const
{
    return std::any_of(favorites_.begin(), favorites_.end(), [&](const PluginKey& k) { return sameKey(k, key); });
}

bool LibraryPrefs::toggleFavorite(const PluginKey& key)
{
    const auto it =
        std::find_if(favorites_.begin(), favorites_.end(), [&](const PluginKey& k) { return sameKey(k, key); });
    bool now;
    if (it != favorites_.end())
    {
        favorites_.erase(it);
        now = false;
    }
    else
    {
        favorites_.push_back(key);
        now = true;
    }
    save();
    return now;
}

void LibraryPrefs::markUsed(const PluginKey& key)
{
    std::erase_if(recent_, [&](const PluginKey& k) { return sameKey(k, key); });
    recent_.insert(recent_.begin(), key);
    if (recent_.size() > kMaxRecent)
        recent_.resize(kMaxRecent);
    save();
}

const std::vector<ParamId>* LibraryPrefs::keyParamsOf(const PluginKey& key) const
{
    const auto it =
        std::find_if(keyParams_.begin(), keyParams_.end(), [&](const KeyProfile& k) { return sameKey(k.key, key); });
    return it == keyParams_.end() ? nullptr : &it->params;
}

void LibraryPrefs::setKeyParams(const PluginKey& key, std::vector<ParamId> params)
{
    const auto it =
        std::find_if(keyParams_.begin(), keyParams_.end(), [&](const KeyProfile& k) { return sameKey(k.key, key); });
    if (it != keyParams_.end())
        it->params = std::move(params);
    else
        keyParams_.push_back(KeyProfile{key, std::move(params)});
    save();
}

bool LibraryPrefs::clearKeyParams(const PluginKey& key)
{
    const auto before = keyParams_.size();
    std::erase_if(keyParams_, [&](const KeyProfile& k) { return sameKey(k.key, key); });
    if (keyParams_.size() == before)
        return false;
    save();
    return true;
}

// ---- WS-083: colecciones --------------------------------------------------------------------------------------------
std::string describeCollectionResult(CollectionResult result)
{
    switch (result)
    {
    case CollectionResult::Empty:
        return i18n::tr("app.library.collection.result.empty");
    case CollectionResult::Duplicate:
        return i18n::tr("app.library.collection.result.duplicate");
    case CollectionResult::TooLong:
        return i18n::tr("app.library.collection.result.tooLong", {{"max", kMaxCollectionNameChars}});
    case CollectionResult::NotFound:
        return i18n::tr("app.library.collection.result.notFound");
    case CollectionResult::Ok:
    case CollectionResult::NoChange:
        break;
    }
    return {};
}

const Collection* LibraryPrefs::findCollection(const std::string& id) const
{
    const auto it =
        std::find_if(collections_.begin(), collections_.end(), [&](const Collection& c) { return c.id == id; });
    return it == collections_.end() ? nullptr : &*it;
}

CollectionResult LibraryPrefs::createCollection(const std::string& name, std::string* idOut)
{
    const auto clean = trimSpaces(name);
    if (clean.empty())
        return CollectionResult::Empty;
    if (utf8Length(clean) > kMaxCollectionNameChars)
        return CollectionResult::TooLong;
    const auto folded = foldText(clean);
    if (std::any_of(collections_.begin(), collections_.end(),
                    [&](const Collection& c) { return foldText(c.name) == folded; }))
        return CollectionResult::Duplicate;
    Collection c;
    c.id = "c" + std::to_string(nextCollectionNumber_++);
    c.name = clean;
    if (idOut != nullptr)
        *idOut = c.id;
    collections_.push_back(std::move(c));
    save();
    return CollectionResult::Ok;
}

CollectionResult LibraryPrefs::renameCollection(const std::string& id, const std::string& name)
{
    const auto it =
        std::find_if(collections_.begin(), collections_.end(), [&](const Collection& c) { return c.id == id; });
    if (it == collections_.end())
        return CollectionResult::NotFound;
    const auto clean = trimSpaces(name);
    if (clean.empty())
        return CollectionResult::Empty;
    if (utf8Length(clean) > kMaxCollectionNameChars)
        return CollectionResult::TooLong;
    if (clean == it->name)
        return CollectionResult::NoChange;
    const auto folded = foldText(clean);
    if (std::any_of(collections_.begin(), collections_.end(),
                    [&](const Collection& c) { return c.id != id && foldText(c.name) == folded; }))
        return CollectionResult::Duplicate;
    it->name = clean;
    save();
    return CollectionResult::Ok;
}

bool LibraryPrefs::removeCollection(const std::string& id)
{
    const auto before = collections_.size();
    std::erase_if(collections_, [&](const Collection& c) { return c.id == id; });
    if (collections_.size() == before)
        return false;
    save();
    return true;
}

CollectionResult LibraryPrefs::addToCollection(const std::string& id, const PluginKey& key, const std::string& name)
{
    const auto it =
        std::find_if(collections_.begin(), collections_.end(), [&](const Collection& c) { return c.id == id; });
    if (it == collections_.end())
        return CollectionResult::NotFound;
    const auto found =
        std::find_if(it->items.begin(), it->items.end(), [&](const CollectionItem& i) { return sameKey(i.key, key); });
    if (found != it->items.end())
    {
        if (found->name == name || name.empty())
            return CollectionResult::NoChange;
        found->name = name; // el catálogo lo llama distinto ahora
        save();
        return CollectionResult::NoChange;
    }
    it->items.push_back({key, name});
    save();
    return CollectionResult::Ok;
}

bool LibraryPrefs::removeFromCollection(const std::string& id, const PluginKey& key)
{
    const auto it =
        std::find_if(collections_.begin(), collections_.end(), [&](const Collection& c) { return c.id == id; });
    if (it == collections_.end())
        return false;
    const auto before = it->items.size();
    std::erase_if(it->items, [&](const CollectionItem& i) { return sameKey(i.key, key); });
    if (it->items.size() == before)
        return false;
    save();
    return true;
}

bool LibraryPrefs::inCollection(const std::string& id, const PluginKey& key) const
{
    const auto* c = findCollection(id);
    return c != nullptr &&
           std::any_of(c->items.begin(), c->items.end(), [&](const CollectionItem& i) { return sameKey(i.key, key); });
}

std::vector<std::string> LibraryPrefs::collectionsOf(const PluginKey& key) const
{
    std::vector<std::string> out;
    for (const auto& c : collections_)
        if (std::any_of(c.items.begin(), c.items.end(), [&](const CollectionItem& i) { return sameKey(i.key, key); }))
            out.push_back(c.id);
    return out;
}

std::vector<CollectionItem> missingCollectionItems(const Collection& collection,
                                                   const std::vector<PluginDescription>& catalog)
{
    std::vector<CollectionItem> out;
    for (const auto& item : collection.items)
        if (std::none_of(catalog.begin(), catalog.end(),
                         [&](const PluginDescription& p) { return keyOf(p.ref) == item.key; }))
            out.push_back(item);
    return out;
}

std::string collectionLabel(const Collection& collection, const std::vector<PluginDescription>& catalog)
{
    const auto total = collection.items.size();
    const auto missing = missingCollectionItems(collection, catalog).size();
    if (missing == 0)
        return i18n::tr("app.library.collection.label",
                        {{"name", std::string_view(collection.name)}, {"total", total}});
    return i18n::tr("app.library.collection.labelMissing",
                    {{"name", std::string_view(collection.name)}, {"present", total - missing}, {"total", total}});
}

int LibraryPrefs::recentRank(const PluginKey& key) const
{
    const auto it = std::find_if(recent_.begin(), recent_.end(), [&](const PluginKey& k) { return sameKey(k, key); });
    return it == recent_.end() ? -1 : static_cast<int>(it - recent_.begin());
}

fs::path defaultLibraryPrefsDirectory()
{
    return userDataDirectory(); // WS-230 (b): una sola función para la carpeta de datos (la del motor, en core)
}

// ---------------------------------------------------------------------------------------------------------------------
// WS-087: carpetas de escaneo
// ---------------------------------------------------------------------------------------------------------------------
namespace
{
fs::path pathFromUtf8(const std::string& text)
{
    return fs::path(std::u8string(text.begin(), text.end()));
}

/// Clave de comparación: en Windows y macOS el sistema de archivos no distingue mayúsculas.
std::string folderKey(const std::string& normalized)
{
#if defined(_WIN32) || defined(__APPLE__)
    return foldText(normalized);
#else
    return normalized;
#endif
}
} // namespace

std::string normalizeFolderPath(const std::string& path)
{
    std::string out = path;
    // Espacios de los extremos (al pegar una ruta suelen venir) y comillas de "Copiar como ruta".
    const auto isSpace = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!out.empty() && isSpace(out.back()))
        out.pop_back();
    std::size_t start = 0;
    while (start < out.size() && isSpace(out[start]))
        ++start;
    out.erase(0, start);
    if (out.size() >= 2 && out.front() == '"' && out.back() == '"')
        out = out.substr(1, out.size() - 2);
    std::replace(out.begin(), out.end(), '\\', '/');
    // Barras repetidas (salvo el prefijo de red "//servidor").
    std::string collapsed;
    for (std::size_t i = 0; i < out.size(); ++i)
        if (!(out[i] == '/' && i > 1 && out[i - 1] == '/'))
            collapsed += out[i];
    out = std::move(collapsed);
    while (out.size() > 1 && out.back() == '/' && !(out.size() == 3 && out[1] == ':'))
        out.pop_back();
    return out;
}

FolderStatus scanFolderStatus(const std::string& path)
{
    if (path.empty())
        return FolderStatus::Missing;
    std::error_code ec;
    const auto folder = pathFromUtf8(path);
    const auto status = fs::status(folder, ec);
    if (ec || !fs::exists(status))
        return FolderStatus::Missing;
    if (!fs::is_directory(status))
        return FolderStatus::NotAFolder;
    fs::directory_iterator it(folder, ec);
    return ec ? FolderStatus::Unreadable : FolderStatus::Ok;
}

std::string describeFolderStatus(FolderStatus status)
{
    switch (status)
    {
    case FolderStatus::Ok:
        return {};
    case FolderStatus::Missing:
        return i18n::tr("app.library.folder.status.missing");
    case FolderStatus::NotAFolder:
        return i18n::tr("app.library.folder.status.notAFolder");
    case FolderStatus::Unreadable:
        return i18n::tr("app.library.folder.status.unreadable");
    }
    return {};
}

std::string describeAddFolderResult(AddFolderResult result)
{
    switch (result)
    {
    case AddFolderResult::Added:
        return i18n::tr("app.library.folder.add.added");
    case AddFolderResult::Duplicate:
        return i18n::tr("app.library.folder.add.duplicate");
    case AddFolderResult::Empty:
        return i18n::tr("app.library.folder.add.empty");
    case AddFolderResult::Missing:
        return i18n::tr("app.library.folder.add.missing");
    case AddFolderResult::NotAFolder:
        return i18n::tr("app.library.folder.add.notAFolder");
    case AddFolderResult::Unreadable:
        return i18n::tr("app.library.folder.add.unreadable");
    }
    return {};
}

bool LibraryPrefs::hasScanFolder(const std::string& path) const
{
    const auto key = folderKey(normalizeFolderPath(path));
    return std::any_of(scanFolders_.begin(), scanFolders_.end(),
                       [&](const std::string& f) { return folderKey(f) == key; });
}

AddFolderResult LibraryPrefs::addScanFolder(const std::string& path)
{
    const auto normalized = normalizeFolderPath(path);
    if (normalized.empty())
        return AddFolderResult::Empty;
    if (hasScanFolder(normalized))
        return AddFolderResult::Duplicate;
    switch (scanFolderStatus(normalized))
    {
    case FolderStatus::Ok:
        break;
    case FolderStatus::Missing:
        return AddFolderResult::Missing;
    case FolderStatus::NotAFolder:
        return AddFolderResult::NotAFolder;
    case FolderStatus::Unreadable:
        return AddFolderResult::Unreadable;
    }
    scanFolders_.push_back(normalized);
    save();
    return AddFolderResult::Added;
}

bool LibraryPrefs::removeScanFolder(const std::string& path)
{
    const auto key = folderKey(normalizeFolderPath(path));
    const auto it = std::find_if(scanFolders_.begin(), scanFolders_.end(),
                                 [&](const std::string& f) { return folderKey(f) == key; });
    if (it == scanFolders_.end())
        return false;
    scanFolders_.erase(it);
    save();
    return true;
}

std::vector<std::string> usableScanFolders(const LibraryPrefs& prefs)
{
    std::vector<std::string> out;
    for (const auto& folder : prefs.scanFolders())
        if (scanFolderStatus(folder) == FolderStatus::Ok)
            out.push_back(folder);
    return out;
}

std::vector<StandardScanFolder> standardScanFolders()
{
    std::vector<StandardScanFolder> out;
#if defined(_WIN32)
    const auto programFiles = normalizeFolderPath(envValue("ProgramFiles"));
    const auto local = normalizeFolderPath(envValue("LOCALAPPDATA"));
    if (!programFiles.empty())
    {
        out.push_back({programFiles + "/Common Files/VST3", "VST3"});
        out.push_back({programFiles + "/Common Files/CLAP", "CLAP"});
    }
    if (!local.empty())
    {
        out.push_back({local + "/Programs/Common/VST3", "VST3"});
        out.push_back({local + "/Programs/Common/CLAP", "CLAP"});
    }
#elif defined(__APPLE__)
    std::vector<std::string> bases{"/Library/Audio/Plug-Ins"};
    if (const auto home = normalizeFolderPath(envValue("HOME")); !home.empty())
        bases.push_back(home + "/Library/Audio/Plug-Ins");
    for (const auto& base : bases)
    {
        out.push_back({base + "/VST3", "VST3"});
        out.push_back({base + "/Components", "AU"});
        out.push_back({base + "/CLAP", "CLAP"});
    }
#else
    const auto home = normalizeFolderPath(envValue("HOME"));
    out.push_back({"/usr/lib/vst3", "VST3"});
    out.push_back({"/usr/lib/clap", "CLAP"});
    if (!home.empty())
    {
        out.push_back({home + "/.vst3", "VST3"});
        out.push_back({home + "/.clap", "CLAP"});
    }
#endif
    return out;
}

std::string describeFolderFound(const std::vector<PluginDescription>& catalog, const std::string& folder)
{
    auto prefix = normalizeFolderPath(folder);
    if (prefix.empty())
        return {};
    if (prefix.back() != '/')
        prefix += '/';
    const auto key = folderKey(prefix);
    int counts[4] = {0, 0, 0, 0};
    for (const auto& p : catalog)
    {
        // El protocolo no manda `absolutePath` (sólo `ref.path`): vale si es absoluta, que es el caso de las carpetas
        // fuera de las raíces simbólicas ($VST3, $CLAP…).
        const auto& location = !p.absolutePath.empty() ? p.absolutePath : p.ref.path;
        const auto where = folderKey(normalizeFolderPath(location));
        if (where.size() > key.size() && where.compare(0, key.size(), key) == 0)
            ++counts[static_cast<int>(p.ref.format)];
    }
    std::string out;
    for (const auto format :
         {PluginFormatId::Vst3, PluginFormatId::Clap, PluginFormatId::AudioUnit, PluginFormatId::Lv2})
    {
        const int n = counts[static_cast<int>(format)];
        if (n <= 0)
            continue;
        if (!out.empty())
            out += " · ";
        out += std::to_string(n) + " " + std::string(toString(format));
    }
    return out;
}

// ---------------------------------------------------------------------------------------------------------------------
// Filtro y orden
// ---------------------------------------------------------------------------------------------------------------------
std::vector<std::size_t> filterPlugins(const std::vector<PluginDescription>& catalog, const LibraryFilter& filter,
                                       const LibraryPrefs& prefs)
{
    std::vector<std::string> words;
    {
        const auto folded = foldText(filter.query);
        std::size_t i = 0;
        while (i < folded.size())
        {
            while (i < folded.size() && folded[i] == ' ')
                ++i;
            const auto start = i;
            while (i < folded.size() && folded[i] != ' ')
                ++i;
            if (i > start)
                words.push_back(folded.substr(start, i - start));
        }
    }

    struct Entry
    {
        std::size_t index;
        std::string name, vendor;
        int rank;
        int latency; ///< WS-048 (b): latencySamples48k; -1 = desconocida
    };
    std::vector<Entry> entries;
    for (std::size_t i = 0; i < catalog.size(); ++i)
    {
        const auto& p = catalog[i];
        if (filter.format && p.ref.format != *filter.format)
            continue;
        if (!filter.vendor.empty() && p.ref.vendor != filter.vendor)
            continue;
        if (!filter.category.empty() && categoryLabel(p) != filter.category)
            continue;
        const auto key = keyOf(p.ref);
        if (filter.favoritesOnly && !prefs.isFavorite(key))
            continue;
        if (!filter.collection.empty() && !prefs.inCollection(filter.collection, key)) // WS-083
            continue;
        const int rank = prefs.recentRank(key);
        if (filter.recentOnly && rank < 0)
            continue;
        // WS-048 (b): con tope de latencia sólo pasan los que se midieron y no lo superan.
        if (filter.maxLatencyMs)
        {
            const auto ms = pluginLatencyMs(p);
            if (!ms || *ms > *filter.maxLatencyMs + 1e-9)
                continue;
        }
        Entry e{i, foldText(p.ref.name), foldText(p.ref.vendor), rank,
                p.latencySamples48k < 0 ? -1 : p.latencySamples48k};
        const auto haystack = e.name + " " + e.vendor;
        if (!std::all_of(words.begin(), words.end(),
                         [&](const std::string& w) { return haystack.find(w) != std::string::npos; }))
            continue;
        entries.push_back(std::move(e));
    }

    std::stable_sort(entries.begin(), entries.end(),
                     [&](const Entry& a, const Entry& b)
                     {
                         if (filter.sort == LibrarySort::Latency)
                         {
                             const bool unknownA = a.latency < 0;
                             const bool unknownB = b.latency < 0;
                             if (unknownA != unknownB)
                                 return unknownB; // los desconocidos, al final
                             if (a.latency != b.latency)
                                 return a.latency < b.latency;
                         }
                         else if (filter.recentOnly && a.rank != b.rank)
                             return a.rank < b.rank;
                         if (a.name != b.name)
                             return a.name < b.name;
                         if (a.vendor != b.vendor)
                             return a.vendor < b.vendor;
                         const auto& pa = catalog[a.index].ref;
                         const auto& pb = catalog[b.index].ref;
                         if (pa.format != pb.format)
                             return pa.format < pb.format;
                         return pa.uid < pb.uid;
                     });
    std::vector<std::size_t> result;
    result.reserve(entries.size());
    for (const auto& e : entries)
        result.push_back(e.index);
    return result;
}

namespace
{
std::vector<std::string> sortedUnique(std::vector<std::string> values)
{
    std::erase_if(values, [](const std::string& s) { return s.empty(); });
    std::stable_sort(values.begin(), values.end(),
                     [](const std::string& a, const std::string& b)
                     {
                         const auto fa = foldText(a);
                         const auto fb = foldText(b);
                         return fa != fb ? fa < fb : a < b;
                     });
    values.erase(std::unique(values.begin(), values.end()), values.end());
    return values;
}
} // namespace

std::vector<std::string> vendorsOf(const std::vector<PluginDescription>& catalog)
{
    std::vector<std::string> values;
    for (const auto& p : catalog)
        values.push_back(p.ref.vendor);
    return sortedUnique(std::move(values));
}

std::vector<std::string> categoriesOf(const std::vector<PluginDescription>& catalog)
{
    std::vector<std::string> values;
    for (const auto& p : catalog)
        values.push_back(categoryLabel(p));
    return sortedUnique(std::move(values));
}

std::vector<PluginFormatId> formatsOf(const std::vector<PluginDescription>& catalog)
{
    std::vector<PluginFormatId> formats;
    for (const auto f : {PluginFormatId::Vst3, PluginFormatId::AudioUnit, PluginFormatId::Clap, PluginFormatId::Lv2})
        if (std::any_of(catalog.begin(), catalog.end(), [f](const PluginDescription& p) { return p.ref.format == f; }))
            formats.push_back(f);
    return formats;
}

// ---------------------------------------------------------------------------------------------------------------------
// Escáner
// ---------------------------------------------------------------------------------------------------------------------
double scanFraction(const ScannerState& state)
{
    if (state.filesTotal <= 0)
        return 0.0;
    return std::clamp(static_cast<double>(state.filesDone) / static_cast<double>(state.filesTotal), 0.0, 1.0);
}

std::string describeScanProgress(const ScannerState& state)
{
    if (state.filesTotal <= 0)
        return i18n::tr("app.library.scan.preparing");
    return i18n::tr("app.library.scan.progress", {{"done", state.filesDone}, {"total", state.filesTotal}});
}

std::string describeScanSummary(const ScanSummaryView& summary)
{
    // Piezas autónomas unidas con « · »; con la cancelación, el conjunto entra como marcador de su frase.
    std::string text = i18n::tr("app.library.scan.summary.found", {{"count", summary.found}});
    text += " · " + i18n::tr("app.library.scan.summary.fromCache", {{"n", summary.fromCache}});
    if (summary.failed > 0)
        text += " · " + i18n::tr("app.library.scan.summary.failed", {{"count", summary.failed}});
    if (summary.cancelled)
        return i18n::tr("app.library.scan.summary.cancelled", {{"summary", std::string_view(text)}});
    return text;
}

std::string describeBlacklistReason(const std::string& reason)
{
    if (reason == "crashed")
        return i18n::tr("app.library.blacklist.crashed");
    if (reason == "timedOut")
        return i18n::tr("app.library.blacklist.timedOut");
    return i18n::tr("app.library.blacklist.failed");
}

std::string fileNameOf(const std::string& path)
{
    const auto slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string describeSidechain(int channels)
{
    if (channels <= 0)
        return i18n::tr("app.library.sidechain.none");
    return channels == 1 ? i18n::tr("app.library.sidechain.mono") : i18n::tr("app.library.sidechain.stereo");
}

// ---------------------------------------------------------------------------------------------------------------------
// WS-048 (b): latencia por plugin, aviso al insertar y presupuesto por canal
// ---------------------------------------------------------------------------------------------------------------------
std::optional<double> pluginLatencyMs(const PluginDescription& plugin)
{
    if (plugin.latencySamples48k < 0)
        return std::nullopt;
    return static_cast<double>(plugin.latencySamples48k) / 48.0;
}

std::optional<int> pluginLatencySamplesAt(const PluginDescription& plugin, double sampleRate)
{
    if (plugin.latencySamples48k < 0)
        return std::nullopt;
    const double rate = sampleRate > 0.0 ? sampleRate : 48000.0;
    return static_cast<int>(std::lround(static_cast<double>(plugin.latencySamples48k) * rate / 48000.0));
}

std::string formatMs(double ms)
{
    if (!(ms >= 0.0))
        return "?";
    return formatMsValueText(ms); // WS-140: las latencias en ms llevan siempre un decimal
}

std::string latencyLabel(const PluginDescription& plugin)
{
    const auto ms = pluginLatencyMs(plugin);
    return ms ? formatMs(*ms) : "?";
}

namespace
{
std::string rateText(double rate)
{
    return formatSampleRateText(rate); // WS-140
}
} // namespace

std::string latencyDetailText(const PluginDescription& plugin, double sampleRate)
{
    const auto ms = pluginLatencyMs(plugin);
    if (!ms)
        return i18n::tr("app.library.latency.unmeasured");
    const double rate = sampleRate > 0.0 ? sampleRate : 48000.0;
    const std::string msText = formatMs(*ms);
    const std::string rateTextValue = rateText(rate);
    const int samples = *pluginLatencySamplesAt(plugin, rate);
    return plugin.latencyVariesWithBuffer
               ? i18n::tr("app.library.latency.detailVaries", {{"ms", std::string_view(msText)},
                                                               {"samples", samples},
                                                               {"rate", std::string_view(rateTextValue)}})
               : i18n::tr("app.library.latency.detail", {{"ms", std::string_view(msText)},
                                                         {"samples", samples},
                                                         {"rate", std::string_view(rateTextValue)}});
}

std::string latencyFilterText(std::optional<double> maxMs)
{
    if (!maxMs)
        return i18n::tr("app.library.latency.filterAny");
    return i18n::tr("app.library.latency.filterMax", {{"ms", std::string_view(formatMs(*maxMs))}});
}

double channelOwnLatencyMs(const ChainState& chain)
{
    return std::max(0.0, static_cast<double>(chain.totalLatencyMs) - static_cast<double>(chain.compensationMs));
}

namespace
{
long tenths(double ms)
{
    return std::lround(ms * 10.0);
}
} // namespace

InsertLatencyCheck checkInsertLatency(float budgetMs, double channelMs, const PluginDescription& plugin,
                                      double replacedMs)
{
    InsertLatencyCheck check;
    check.budgetMs = budgetMs > 0.0f ? static_cast<double>(budgetMs) : 0.0;
    check.channelMs = std::max(0.0, channelMs - std::max(0.0, replacedMs));
    if (const auto ms = pluginLatencyMs(plugin))
    {
        check.known = true;
        check.pluginMs = *ms;
    }
    check.totalMs = check.channelMs + check.pluginMs;
    check.exceeds = check.known && check.budgetMs > 0.0 && tenths(check.totalMs) > tenths(check.budgetMs);
    return check;
}

std::string insertWarningText(const InsertLatencyCheck& check)
{
    if (!check.exceeds)
        return {};
    return i18n::tr("app.library.insert.warning", {{"budget", std::string_view(formatMs(check.budgetMs))},
                                                   {"total", std::string_view(formatMs(check.totalMs))}});
}

std::string insertPreviewText(const InsertLatencyCheck& check)
{
    if (!check.known || check.budgetMs <= 0.0)
        return {};
    return i18n::tr("app.library.insert.preview", {{"channel", std::string_view(formatMs(check.channelMs))},
                                                   {"plugin", std::string_view(formatMs(check.pluginMs))},
                                                   {"total", std::string_view(formatMs(check.totalMs))},
                                                   {"budget", std::string_view(formatMs(check.budgetMs))}});
}

BudgetBar budgetBar(float budgetMs, double usedMs)
{
    BudgetBar bar;
    if (!(budgetMs > 0.0f))
        return bar;
    const double budget = static_cast<double>(budgetMs);
    const double used = std::max(0.0, usedMs);
    bar.fraction = static_cast<float>(std::clamp(used / budget, 0.0, 1.0));
    if (tenths(used) > tenths(budget))
    {
        bar.level = BudgetLevel::Over;
        bar.word = i18n::tr("app.library.budget.over");
    }
    else if (tenths(used) * 10 >= 7 * tenths(budget)) // 70 % del presupuesto, en décimas (sin errores de coma flotante)
    {
        bar.level = BudgetLevel::Warning;
        bar.word = i18n::tr("app.library.budget.near");
    }
    else
    {
        bar.level = BudgetLevel::Ok;
        bar.word = i18n::tr("app.library.budget.within");
    }
    bar.text = formatMs(used);
    bar.text.erase(bar.text.size() - 3); // quita " ms" del primero: "4,2 / 5 ms"
    bar.text += " / " + formatMs(budget);
    return bar;
}

std::vector<float> latencyBudgetChoices(float current)
{
    std::vector<float> values{0.0f, 2.0f, 3.0f, 5.0f, 8.0f, 10.0f};
    if (current > 0.0f && std::none_of(values.begin(), values.end(), [&](float v) { return v == current; }))
        values.push_back(current);
    std::sort(values.begin(), values.end());
    return values;
}

std::string latencyBudgetChoiceText(float budgetMs)
{
    return budgetMs > 0.0f ? formatMs(static_cast<double>(budgetMs)) : i18n::tr("app.library.budget.none");
}
} // namespace backlinedsp::ui
