// WS-259 / ADR-0019: textos por clave estable. C++20 sin JUCE; nlohmann/json sólo aquí dentro.
// Estado global del hilo de mensajes de la UI (como LocalisedStrings de JUCE): sin cerrojos, el motor no lo usa.
#include "backlinedsp/i18n/I18n.h"

#include "backlinedsp/i18n/Embedded.h"
#include "backlinedsp/i18n/detail/Testing.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <tuple>
#include <unordered_map>

// Registro generado por backlinedsp_embed_catalogs(backlinedsp-i18n core ...): los catálogos de core/.
std::span<const backlinedsp::i18n::EmbeddedEntry> backlinedsp_i18n_embedded_core();

namespace backlinedsp::i18n
{
namespace
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

constexpr std::string_view kPseudoLanguage = "qps-ploc";
constexpr std::string_view kBaseLanguage = "es"; // idioma de referencia: siempre completo
constexpr std::string_view kFallbackLanguage = "en";
constexpr const char* kMissingOpen = "\xE2\x9F\xA6";  // U+27E6 ⟦
constexpr const char* kMissingClose = "\xE2\x9F\xA7"; // U+27E7 ⟧

// ---------------------------------------------------------------------------------------------------------------------
// Códigos de idioma

std::string lower(std::string_view s)
{
    std::string out(s);
    for (auto& c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool iequals(std::string_view a, std::string_view b)
{
    return a.size() == b.size() && lower(a) == lower(b);
}

/// "pt_br" -> "pt-BR", "ZH-hans-cn" -> "zh-Hans-CN". "qps-ploc" se queda como está. Espacios recortados.
std::string normalizeCode(std::string_view raw)
{
    while (!raw.empty() && std::isspace(static_cast<unsigned char>(raw.front())))
        raw.remove_prefix(1);
    while (!raw.empty() && std::isspace(static_cast<unsigned char>(raw.back())))
        raw.remove_suffix(1);
    std::string s(raw);
    std::replace(s.begin(), s.end(), '_', '-');
    if (iequals(s, kPseudoLanguage))
        return std::string(kPseudoLanguage);

    std::string out;
    std::size_t start = 0;
    int index = 0;
    while (start <= s.size())
    {
        auto end = s.find('-', start);
        if (end == std::string::npos)
            end = s.size();
        std::string part = lower(std::string_view(s).substr(start, end - start));
        if (index > 0 && !part.empty())
        {
            const bool allAlpha = std::all_of(part.begin(), part.end(),
                                              [](char c) { return std::isalpha(static_cast<unsigned char>(c)); });
            if (part.size() == 4 && allAlpha)
                part[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(part[0])));
            else if (part.size() == 2 || (part.size() == 3 && !allAlpha))
                for (auto& c : part)
                    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        }
        if (index > 0)
            out += '-';
        out += part;
        ++index;
        start = end + 1;
    }
    return out;
}

std::string baseOf(std::string_view code)
{
    const auto dash = code.find('-');
    return lower(dash == std::string_view::npos ? code : code.substr(0, dash));
}

// ---------------------------------------------------------------------------------------------------------------------
// Plurales CLDR (enteros) y reglas por idioma

enum class Category
{
    One,
    Many,
    Other
};

std::string_view categoryName(Category c)
{
    switch (c)
    {
    case Category::One:
        return "one";
    case Category::Many:
        return "many";
    case Category::Other:
        break;
    }
    return "other";
}

/// Reglas de las lenguas de v1 (es, en, pt-BR, de, fr, it) más pt-PT. `rule` es el id de languages.json.
Category pluralCategory(std::string_view rule, std::int64_t count)
{
    const std::uint64_t n = count < 0 ? 0 - static_cast<std::uint64_t>(count) : static_cast<std::uint64_t>(count);
    const bool millions = n != 0 && n % 1000000 == 0; // «many» de es, it, fr y pt (CLDR 42)
    if (rule == "es" || rule == "it" || rule == "pt-PT")
        return n == 1 ? Category::One : (millions ? Category::Many : Category::Other);
    if (rule == "fr" || rule == "pt-BR")
        return n <= 1 ? Category::One : (millions ? Category::Many : Category::Other);
    // en, de y lo desconocido: uno / otro
    return n == 1 ? Category::One : Category::Other;
}

// ---------------------------------------------------------------------------------------------------------------------
// Datos por idioma: valores de reserva por idioma base, que languages.json puede pisar

struct LangInfo
{
    std::string name;
    std::string plural = "en";
    bool commaDecimal = false;
    bool spaceBeforePercent = false;
    std::string listAnd = "and";
    bool official = false;
};

LangInfo builtinInfo(std::string_view code)
{
    const auto base = baseOf(code);
    LangInfo i;
    i.name = std::string(code);
    if (base == "es")
        i = LangInfo{i.name, "es", true, true, "y", false};
    else if (base == "en")
        i = LangInfo{i.name, "en", false, false, "and", false};
    else if (base == "pt")
        i = LangInfo{i.name, iequals(code, "pt-PT") ? "pt-PT" : "pt-BR", true, false, "e", false};
    else if (base == "de")
        i = LangInfo{i.name, "de", true, true, "und", false};
    else if (base == "fr")
        i = LangInfo{i.name, "fr", true, true, "et", false};
    else if (base == "it")
        i = LangInfo{i.name, "it", true, false, "e", false};
    return i;
}

// ---------------------------------------------------------------------------------------------------------------------
// Catálogos

struct SvHash
{
    using is_transparent = void;
    std::size_t operator()(std::string_view s) const noexcept
    {
        return std::hash<std::string_view>{}(s);
    }
};
using Catalog = std::unordered_map<std::string, std::string, SvHash, std::equal_to<>>;

struct UserFile
{
    std::string folder; // "app", "pro"…
    std::string language;
    fs::path path;
};

struct State
{
    std::vector<CatalogSource> sources;
    std::map<std::string, LangInfo> published; // languages.json
    fs::path userDir;
    std::vector<UserFile> userFiles;
    std::string language{kBaseLanguage};
    std::map<std::string, Catalog> loaded; // idioma -> catálogo fusionado (caché)
    std::set<std::string> warnedKeys;
    std::function<void(std::string_view)> warning;
    std::optional<std::string> embeddedLanguagesOverride; // sólo tests (detail::setEmbeddedLanguagesForTests)
};

void warn(const State& s, const std::string& message)
{
    if (s.warning)
        s.warning(message);
    else
        std::fprintf(stderr, "[i18n] %s\n", message.c_str());
}

bool startsWithAny(std::string_view key, const std::vector<std::string>& prefixes)
{
    return std::any_of(prefixes.begin(), prefixes.end(),
                       [&](const std::string& p) { return !p.empty() && key.starts_with(p); });
}

/// Fusiona un JSON de catálogo (objeto plano clave -> texto) en `into`. Devuelve false si el documento no vale
/// (dañado, no es un objeto o con una clave fuera de `accept`): no se fusiona nada y se avisa. Una entrada que no es un
/// texto se salta con aviso.
bool mergeJson(const State& s, std::string_view text, std::string_view origin,
               const std::function<bool(std::string_view)>& accept, Catalog& into)
{
    if (text.size() >= 3 && text.substr(0, 3) == "\xEF\xBB\xBF")
        text.remove_prefix(3); // BOM
    Json doc = Json::parse(text.begin(), text.end(), nullptr, false);
    if (doc.is_discarded() || !doc.is_object())
    {
        warn(s, "catálogo dañado, se ignora: " + std::string(origin));
        return false;
    }
    for (const auto& [key, value] : doc.items())
        if (!accept(key))
        {
            warn(s, "catálogo rechazado (clave de un prefijo ajeno «" + key + "»): " + std::string(origin));
            return false;
        }
    for (const auto& [key, value] : doc.items())
    {
        if (!value.is_string())
        {
            warn(s, "entrada que no es un texto, se salta: «" + key + "» en " + std::string(origin));
            continue;
        }
        into[key] = value.get<std::string>();
    }
    return true;
}

std::optional<std::string> readFile(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return std::nullopt;
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

State makeState();

State& state()
{
    static State s = makeState();
    return s;
}

std::string stringField(const Json& obj, const char* name, std::string fallback)
{
    const auto it = obj.find(name);
    return it != obj.end() && it->is_string() ? it->get<std::string>() : std::move(fallback);
}

bool boolField(const Json& obj, const char* name, bool fallback)
{
    const auto it = obj.find(name);
    return it != obj.end() && it->is_boolean() ? it->get<bool>() : fallback;
}

/// Fusiona un languages.json en `published`. Un documento dañado o una entrada que no es un objeto se ignoran con un
/// aviso; un campo con el tipo equivocado se queda con su valor de reserva. Nunca lanza. `allowOfficial`: sólo el
/// languages.json incrustado puede declarar un idioma «oficial».
void mergeLanguages(State& s, std::string_view text, std::string_view origin, bool fromUser)
{
    Json doc = Json::parse(text.begin(), text.end(), nullptr, false);
    if (doc.is_discarded() || !doc.is_object())
    {
        warn(s, "languages.json dañado, se ignora: " + std::string(origin));
        return;
    }
    for (const auto& item : doc.items())
    {
        const auto& v = item.value();
        if (!v.is_object())
        {
            warn(s, "entrada de languages.json que no es un objeto, se salta: «" + item.key() + "» en " +
                        std::string(origin));
            continue;
        }
        const auto norm = normalizeCode(item.key());
        if (norm.empty())
            continue;
        if (fromUser)
        {
            // Un languages.json de usuario sólo describe idiomas que traen catálogo en la propia carpeta de usuario y
            // no toca nada de lo ya publicado (el español de referencia no cambia nunca por un archivo de usuario).
            if (s.published.count(norm) != 0)
            {
                warn(s, "languages.json de usuario no puede cambiar un idioma publicado, se ignora: «" + norm + "»");
                continue;
            }
            const bool hasCatalog = std::any_of(s.userFiles.begin(), s.userFiles.end(),
                                                [&](const UserFile& f) { return iequals(f.language, norm); });
            if (!hasCatalog)
            {
                warn(s,
                     "languages.json de usuario declara un idioma sin catálogo en la carpeta de usuario, se ignora: «" +
                         norm + "»");
                continue;
            }
        }
        const auto known = s.published.find(norm);
        LangInfo info = known != s.published.end() ? known->second : builtinInfo(norm);
        info.name = stringField(v, "name", info.name);
        info.plural = stringField(v, "plural", info.plural);
        if (const auto d = v.find("decimal"); d != v.end() && d->is_string())
            info.commaDecimal = d->get<std::string>() == ",";
        info.spaceBeforePercent = boolField(v, "spaceBeforePercent", info.spaceBeforePercent);
        info.listAnd = stringField(v, "listAnd", info.listAnd);
        if (!fromUser)
            info.official = boolField(v, "official", info.official);
        s.published[norm] = std::move(info);
    }
}

/// languages.json incrustado y, encima, el de la carpeta de usuario (nombre nativo y estilo de un idioma de traductor).
void loadPublished(State& s)
{
    s.published.clear();
    if (s.embeddedLanguagesOverride)
        mergeLanguages(s, *s.embeddedLanguagesOverride, "incrustado (prueba)", false);
    else
        for (const auto& e : backlinedsp_i18n_embedded_core())
            if (e.folder == "meta")
                mergeLanguages(s, e.json, "incrustado", false);
    if (!s.userDir.empty())
        if (const auto text = readFile(s.userDir / "languages.json"))
            mergeLanguages(s, *text, (s.userDir / "languages.json").string(), true);
}

State makeState()
{
    State s;
    s.sources.push_back(CatalogSource{
        "core", {"app.", "help.", "remote.", "engine."}, embeddedProvider(backlinedsp_i18n_embedded_core())});
    loadPublished(s);
    return s;
}

void scanUserDirectory(State& s)
try
{
    s.userFiles.clear();
    if (s.userDir.empty())
        return;
    std::error_code ec;
    for (fs::directory_iterator folder(s.userDir, ec), end; !ec && folder != end; folder.increment(ec))
    {
        std::error_code ec2;
        if (!folder->is_directory(ec2))
            continue;
        const auto name = folder->path().filename().string();
        const bool known = std::any_of(
            s.sources.begin(), s.sources.end(), [&](const CatalogSource& src)
            { return std::find(src.prefixes.begin(), src.prefixes.end(), name + ".") != src.prefixes.end(); });
        if (!known)
            continue;
        for (fs::directory_iterator file(folder->path(), ec2), fend; !ec2 && file != fend; file.increment(ec2))
        {
            std::error_code ec3;
            if (!file->is_regular_file(ec3) || file->path().extension() != ".json")
                continue;
            s.userFiles.push_back({name, normalizeCode(file->path().stem().string()), file->path()});
        }
    }
    std::sort(s.userFiles.begin(), s.userFiles.end(), [](const UserFile& a, const UserFile& b)
              { return std::tie(a.language, a.folder) < std::tie(b.language, b.folder); });
}
catch (...)
{
    s.userFiles.clear(); // nombres de archivo imposibles de leer: la carpeta de usuario se ignora
}

const Catalog& catalogOf(State& s, const std::string& language)
{
    if (auto it = s.loaded.find(language); it != s.loaded.end())
        return it->second;
    Catalog merged;
    for (const auto& src : s.sources)
    {
        if (!src.embeddedJson)
            continue;
        std::vector<std::string_view> docs;
        try
        {
            docs = src.embeddedJson(language);
        }
        catch (...)
        {
            warn(s, "la fuente «" + src.domain + "» falló al dar su catálogo de «" + language + "»");
        }
        for (const auto doc : docs)
        {
            Catalog part;
            const auto origin = src.domain + "/" + language + " (incrustado)";
            if (mergeJson(s, doc, origin, [&](std::string_view key) { return startsWithAny(key, src.prefixes); }, part))
                for (auto& [k, v] : part)
                    merged[k] = std::move(v);
        }
    }
    // La carpeta de usuario va después: pisa claves y añade idiomas.
    for (const auto& file : s.userFiles)
    {
        if (!iequals(file.language, language))
            continue;
        const auto text = readFile(file.path);
        const auto origin = file.path.string();
        if (!text)
        {
            warn(s, "no se pudo leer el catálogo de usuario: " + origin);
            continue;
        }
        const std::string folderPrefix = file.folder + ".";
        Catalog part;
        if (mergeJson(s, *text, origin, [&](std::string_view key) { return key.starts_with(folderPrefix); }, part))
            for (auto& [k, v] : part)
                merged[k] = std::move(v);
    }
    return s.loaded.emplace(language, std::move(merged)).first->second;
}

// ---------------------------------------------------------------------------------------------------------------------
// Idiomas disponibles

/// Códigos publicados en languages.json más los de la carpeta de usuario, ordenados.
std::vector<std::string> availableCodes(const State& s)
{
    std::set<std::string> codes;
    for (const auto& [code, info] : s.published)
        codes.insert(code);
    for (const auto& f : s.userFiles)
        codes.insert(f.language);
    codes.insert(std::string(kBaseLanguage));
    return {codes.begin(), codes.end()};
}

/// Idioma disponible que corresponde a `candidate`: exacto (sin mirar mayúsculas) y, si no, el mismo idioma base.
std::optional<std::string> matchAvailable(const std::vector<std::string>& codes, std::string_view candidate)
{
    const auto norm = normalizeCode(candidate);
    if (norm.empty())
        return std::nullopt;
    for (const auto& c : codes)
        if (iequals(c, norm))
            return c;
    const auto base = baseOf(norm);
    for (const auto& c : codes) // primero el propio idioma base («pt»), luego cualquier variante («pt-BR»)
        if (iequals(c, base))
            return c;
    for (const auto& c : codes)
        if (baseOf(c) == base)
            return c;
    return std::nullopt;
}

LangInfo infoOf(const State& s, std::string_view language)
{
    const auto lang = iequals(language, kPseudoLanguage) ? std::string(kBaseLanguage) : normalizeCode(language);
    if (auto it = s.published.find(lang); it != s.published.end())
        return it->second;
    return builtinInfo(lang);
}

// ---------------------------------------------------------------------------------------------------------------------
// Resolución de una clave

/// Cadena de reserva: idioma -> idioma base -> otras variantes del mismo idioma -> en -> es.
std::vector<std::string> fallbackChain(const State& s, const std::string& language)
{
    std::vector<std::string> chain;
    auto push = [&](const std::string& code)
    {
        if (std::find(chain.begin(), chain.end(), code) == chain.end())
            chain.push_back(code);
    };
    if (language == kPseudoLanguage)
    {
        push(std::string(kBaseLanguage)); // se genera del español
        return chain;
    }
    push(language);
    const auto base = baseOf(language);
    push(base);
    for (const auto& c : availableCodes(s))
        if (baseOf(c) == base)
            push(c);
    push(std::string(kFallbackLanguage));
    push(std::string(kBaseLanguage));
    return chain;
}

/// Texto de `key` en la cadena. `count` elige la variante de plural de cada idioma (con su propia regla).
const std::string* lookup(State& s, std::string_view key, std::optional<std::int64_t> count, bool fractionalCount)
{
    const auto chain = fallbackChain(s, s.language);
    for (const auto& lang : chain)
    {
        const Catalog& cat = catalogOf(s, lang);
        if (count || fractionalCount)
        {
            const auto cc = fractionalCount ? Category::Other : pluralCategory(infoOf(s, lang).plural, *count);
            std::string candidate(key);
            if (cc != Category::Other)
                if (auto it = cat.find(candidate + "_" + std::string(categoryName(cc))); it != cat.end())
                    return &it->second;
            if (auto it = cat.find(candidate + "_other"); it != cat.end())
                return &it->second;
        }
        if (auto it = cat.find(key); it != cat.end())
            return &it->second;
    }
    return nullptr;
}

// ---------------------------------------------------------------------------------------------------------------------
// Marcadores

bool isMarkerChar(char c)
{
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.' || c == '-';
}

std::string formatDouble(double v, bool commaDecimal)
{
    if (!std::isfinite(v))
        return std::isnan(v) ? "NaN" : (v < 0 ? "-inf" : "inf");
    std::array<char, 512> buf{}; // un double en notación fija cabe (hasta ~320 caracteres)
    auto res = std::to_chars(buf.data(), buf.data() + buf.size(), v, std::chars_format::fixed, 6);
    if (res.ec != std::errc{})
        res = std::to_chars(buf.data(), buf.data() + buf.size(), v, std::chars_format::scientific); // no cabe: 1e+300
    if (res.ec != std::errc{})
        return "?";
    std::string out(buf.data(), res.ptr);
    if (out.find('.') != std::string::npos && out.find('e') == std::string::npos)
    {
        while (out.back() == '0')
            out.pop_back();
        if (out.back() == '.')
            out.pop_back();
    }
    if (out == "-0")
        out = "0";
    if (commaDecimal)
        std::replace(out.begin(), out.end(), '.', ',');
    return out;
}

std::string formatValue(const Value& v, bool commaDecimal)
{
    if (const auto* text = std::get_if<std::string_view>(&v))
        return std::string(*text);
    if (const auto* i = std::get_if<std::int64_t>(&v))
        return std::to_string(*i);
    return formatDouble(std::get<double>(v), commaDecimal);
}

/// Sustituye {nombre}; `{{` y `}}` dan llaves literales; un marcador sin argumento se queda visible.
std::string interpolate(std::string_view tpl, std::initializer_list<Arg> args, bool commaDecimal)
{
    std::string out;
    out.reserve(tpl.size() + 16);
    for (std::size_t i = 0; i < tpl.size(); ++i)
    {
        const char c = tpl[i];
        if (c == '{' && i + 1 < tpl.size() && tpl[i + 1] == '{')
        {
            out += '{';
            ++i;
        }
        else if (c == '}' && i + 1 < tpl.size() && tpl[i + 1] == '}')
        {
            out += '}';
            ++i;
        }
        else if (c == '{')
        {
            std::size_t j = i + 1;
            while (j < tpl.size() && isMarkerChar(tpl[j]))
                ++j;
            if (j < tpl.size() && tpl[j] == '}' && j > i + 1)
            {
                const auto name = tpl.substr(i + 1, j - i - 1);
                const auto it = std::find_if(args.begin(), args.end(), [&](const Arg& a) { return a.name == name; });
                if (it != args.end())
                    out += formatValue(it->value, commaDecimal);
                else
                    out.append(tpl.substr(i, j - i + 1)); // sin argumento: visible
                i = j;
            }
            else
                out += c; // llave suelta
        }
        else
            out += c;
    }
    return out;
}

std::size_t codePoints(std::string_view s)
{
    return static_cast<std::size_t>(
        std::count_if(s.begin(), s.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}

/// qps-ploc: acentos en las vocales ASCII, relleno hasta +35 % de la plantilla y ⟦ ⟧. Los marcadores y las llaves
/// escapadas no se tocan.
std::string pseudoLocalize(std::string_view tpl)
{
    static constexpr std::string_view from = "aeiouAEIOU";
    static constexpr std::array<const char*, 10> to = {"\xC3\xA1", "\xC3\xA9", "\xC3\xAD", "\xC3\xB3", "\xC3\xBA",
                                                       "\xC3\x81", "\xC3\x89", "\xC3\x8D", "\xC3\x93", "\xC3\x9A"};
    std::string out = kMissingOpen;
    for (std::size_t i = 0; i < tpl.size(); ++i)
    {
        const char c = tpl[i];
        if ((c == '{' || c == '}') && i + 1 < tpl.size() && tpl[i + 1] == c)
        {
            out += c;
            out += c;
            ++i;
        }
        else if (c == '{')
        {
            std::size_t j = i + 1;
            while (j < tpl.size() && isMarkerChar(tpl[j]))
                ++j;
            if (j < tpl.size() && tpl[j] == '}' && j > i + 1)
            {
                out.append(tpl.substr(i, j - i + 1));
                i = j;
            }
            else
                out += c;
        }
        else if (const auto pos = from.find(c); pos != std::string_view::npos)
            out += to[pos];
        else
            out += c;
    }
    const auto extra = std::max<std::size_t>(1, (codePoints(tpl) * 35 + 99) / 100);
    out.append(extra, '~');
    out += kMissingClose;
    return out;
}

std::string missingText(std::string_view key)
{
    return std::string(kMissingOpen) + std::string(key) + kMissingClose;
}

} // namespace

// =====================================================================================================================
// API pública

std::function<std::vector<std::string_view>(std::string_view)> embeddedProvider(std::span<const EmbeddedEntry> entries)
{
    return [entries](std::string_view language)
    {
        std::vector<std::string_view> docs;
        for (const auto& e : entries)
            if (e.folder != "meta" && e.language == language)
                docs.push_back(e.json);
        return docs;
    };
}

void addSource(CatalogSource source)
{
    auto& s = state();
    if (source.domain.empty() || source.prefixes.empty() ||
        std::any_of(source.prefixes.begin(), source.prefixes.end(),
                    [](const std::string& p) { return p.size() < 2 || p.back() != '.'; }))
    {
        warn(s, "fuente de catálogos rechazada (dominio o prefijos no válidos): «" + source.domain + "»");
        return;
    }
    for (const auto& other : s.sources)
    {
        const bool sameDomain = other.domain == source.domain;
        const bool overlap =
            std::any_of(source.prefixes.begin(), source.prefixes.end(),
                        [&](const std::string& p)
                        {
                            return std::any_of(other.prefixes.begin(), other.prefixes.end(), [&](const std::string& q)
                                               { return p.starts_with(q) || q.starts_with(p); });
                        });
        if (sameDomain || overlap)
        {
            warn(s, "fuente de catálogos rechazada (dominio repetido o prefijo ajeno): «" + source.domain + "»");
            return;
        }
    }
    s.sources.push_back(std::move(source));
    s.loaded.clear();
    scanUserDirectory(s);
    loadPublished(s);
}

void setUserDirectory(fs::path dir)
{
    auto& s = state();
    s.userDir = std::move(dir);
    s.loaded.clear();
    scanUserDirectory(s);
    loadPublished(s);
}

bool setLanguage(std::string_view code)
{
    auto& s = state();
    const auto norm = normalizeCode(code);
    if (norm.empty())
        return false;
    if (norm == kPseudoLanguage)
    {
        s.language = norm;
        return true;
    }
    if (const auto exact = [&]() -> std::optional<std::string>
        {
            for (const auto& c : availableCodes(s))
                if (iequals(c, norm))
                    return c;
            return std::nullopt;
        }())
    {
        s.language = *exact;
        return true;
    }
    // Un módulo (la Pro, un test) puede traer un idioma que languages.json aún no publica.
    for (const auto& src : s.sources)
    {
        if (!src.embeddedJson)
            continue;
        try
        {
            if (!src.embeddedJson(norm).empty())
            {
                s.language = norm;
                return true;
            }
        }
        catch (...)
        {
        }
    }
    return false;
}

std::string_view language() noexcept
{
    return state().language;
}

std::vector<Language> available()
{
    auto& s = state();
    const auto& reference = catalogOf(s, std::string(kBaseLanguage));
    std::vector<Language> out;
    for (const auto& code : availableCodes(s))
    {
        Language l;
        l.code = code;
        const auto info = infoOf(s, code);
        l.nativeName = info.name;
        l.official = s.published.count(code) != 0 && info.official;
        if (code == kBaseLanguage)
            l.coverage = 1.0;
        else if (!reference.empty())
        {
            const auto& own = catalogOf(s, code);
            const auto shared = std::count_if(reference.begin(), reference.end(),
                                              [&](const auto& kv) { return own.find(kv.first) != own.end(); });
            l.coverage = static_cast<double>(shared) / static_cast<double>(reference.size());
        }
        out.push_back(std::move(l));
    }
    return out;
}

std::string resolveInitial(std::optional<std::string_view> commandLine, std::optional<std::string_view> preference,
                           std::span<const std::string> systemLanguages)
{
    const auto& s = state();
    const auto codes = availableCodes(s);
    // El pseudo-idioma no se publica, pero --lang=qps-ploc sirve para las capturas de revisión (ADR-0019 anexo C).
    if (commandLine && normalizeCode(*commandLine) == kPseudoLanguage)
        return std::string(kPseudoLanguage);
    if (commandLine)
        if (const auto m = matchAvailable(codes, *commandLine))
            return *m;
    if (preference)
        if (const auto m = matchAvailable(codes, *preference))
            return *m;
    for (const auto& sys : systemLanguages)
        if (const auto m = matchAvailable(codes, sys))
            return *m;
    if (const auto m = matchAvailable(codes, kFallbackLanguage); m && iequals(*m, kFallbackLanguage))
        return *m;
    return std::string(kBaseLanguage);
}

static std::string trImpl(std::string_view key, std::initializer_list<Arg> args)
{
    auto& s = state();
    std::optional<std::int64_t> count;
    bool fractional = false;
    for (const auto& a : args)
    {
        if (a.name != "count")
            continue;
        if (const auto* i = std::get_if<std::int64_t>(&a.value))
            count = *i;
        else if (const auto* d = std::get_if<double>(&a.value))
        {
            if (std::isfinite(*d) && *d == std::floor(*d) && std::fabs(*d) < 9.0e15)
                count = static_cast<std::int64_t>(*d);
            else
                fractional = true;
        }
        break;
    }

    const std::string* text = lookup(s, key, count, fractional);
    if (text == nullptr)
    {
        if (s.warnedKeys.insert(std::string(key)).second)
            warn(s, "clave sin texto en ningún idioma: «" + std::string(key) + "»");
        return missingText(key);
    }
    const bool comma = infoOf(s, s.language).commaDecimal;
    if (s.language == kPseudoLanguage)
        return interpolate(pseudoLocalize(*text), args, comma);
    return interpolate(*text, args, comma);
}

static bool hasImpl(std::string_view key)
{
    auto& s = state();
    static constexpr std::array<std::string_view, 6> suffixes = {"", "_zero", "_one", "_two", "_few", "_many"};
    for (const auto& lang : fallbackChain(s, s.language))
    {
        const Catalog& cat = catalogOf(s, lang);
        const std::string base(key);
        for (const auto suffix : suffixes)
            if (cat.find(base + std::string(suffix)) != cat.end())
                return true;
        if (cat.find(base + "_other") != cat.end())
            return true;
    }
    return false;
}

NumberStyle numberStyle() noexcept
{
    try
    {
        const auto& s = state();
        const auto info = infoOf(s, s.language);
        NumberStyle style;
        style.decimal = info.commaDecimal ? "," : ".";
        style.spaceBeforePercent = info.spaceBeforePercent;
        return style;
    }
    catch (...)
    {
        return NumberStyle{};
    }
}

static std::string listImpl(std::span<const std::string> items)
{
    const auto& s = state();
    if (items.empty())
        return {};
    if (items.size() == 1)
        return items.front();
    const auto word = infoOf(s, s.language).listAnd;
    std::string out;
    for (std::size_t i = 0; i + 1 < items.size(); ++i)
    {
        if (i > 0)
            out += ", ";
        out += items[i];
    }
    out += ' ' + word + ' ' + items.back();
    return out;
}

// Las funciones de consulta no lanzan nunca (ADR-0019 §6): ante cualquier fallo inesperado devuelven un valor visible.
std::string tr(std::string_view key, std::initializer_list<Arg> args)
{
    try
    {
        return trImpl(key, args);
    }
    catch (...)
    {
        return missingText(key);
    }
}

bool has(std::string_view key)
{
    try
    {
        return hasImpl(key);
    }
    catch (...)
    {
        return false;
    }
}

std::string list(std::span<const std::string> items)
{
    try
    {
        return listImpl(items);
    }
    catch (...)
    {
        return {};
    }
}

void resetForTests()
{
    state() = makeState();
}

namespace detail
{
void setEmbeddedLanguagesForTests(std::string_view json)
{
    auto& s = state();
    s.embeddedLanguagesOverride = std::string(json);
    s.loaded.clear();
    loadPublished(s);
}
} // namespace detail

void setWarningHandler(std::function<void(std::string_view)> handler)
{
    state().warning = std::move(handler);
}

} // namespace backlinedsp::i18n
