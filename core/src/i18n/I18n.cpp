// WS-259 / ADR-0019: textos por clave estable. C++20 sin JUCE; nlohmann/json sólo aquí dentro.
// Estado global del hilo de mensajes de la UI (como LocalisedStrings de JUCE): sin cerrojos, el motor no lo usa.
// WS-313: la regla «un solo hilo» se vigila con `checkThread()` (ver abajo).
#include "backlinedsp/i18n/I18n.h"

#include "backlinedsp/i18n/Embedded.h"
#include "backlinedsp/i18n/detail/Testing.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <deque>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <thread>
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

// ---------------------------------------------------------------------------------------------------------------------
// Vigilancia del hilo dueño (WS-313). Sin cerrojo: dos atómicos y una comparación por llamada.
// Dueño = el último hilo que llamó a setLanguage/resetForTests; mientras no haya ninguno, el primero que use la API.

std::atomic<std::thread::id> gOwner{std::thread::id{}};
std::atomic<int> gViolations{0};
std::atomic<bool> gWarned{false};
std::atomic<bool> gFatal{true};

void claimOwner() noexcept
{
    gOwner.store(std::this_thread::get_id(), std::memory_order_relaxed);
}

void warn(const State& s, const std::string& message);
State& state();

/// Llamar al principio de cada función pública que toque el estado compartido.
void checkThread() noexcept
{
    const auto me = std::this_thread::get_id();
    auto owner = gOwner.load(std::memory_order_relaxed);
    if (owner == me)
        return;
    if (owner == std::thread::id{})
    {
        // Nadie lo ha fijado aún: este hilo pasa a ser el dueño (si otro se adelanta, se juzga contra ése).
        if (gOwner.compare_exchange_strong(owner, me, std::memory_order_relaxed))
            return;
        if (owner == me)
            return;
    }
    gViolations.fetch_add(1, std::memory_order_relaxed);
#ifndef NDEBUG
    if (gFatal.load(std::memory_order_relaxed))
        assert(false && "i18n usada desde un hilo que no es el dueño (WS-313, ADR-0019 §2)");
#endif
    if (!gWarned.exchange(true, std::memory_order_relaxed))
    {
        try
        {
            warn(state(),
                 "i18n usada desde un hilo que no es el de la interfaz (WS-313): la API no es segura entre hilos");
        }
        catch (...)
        {
        }
    }
}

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

/// ¿Alguna fuente trae catálogo incrustado de `language`? (aunque no esté publicado)
bool hasEmbeddedCatalog(const State& s, const std::string& language)
{
    for (const auto& src : s.sources)
    {
        if (!src.embeddedJson)
            continue;
        try
        {
            if (!src.embeddedJson(language).empty())
                return true;
        }
        catch (...)
        {
        }
    }
    return false;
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
std::string interpolate(std::string_view tpl, std::span<const Arg> args, bool commaDecimal)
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

std::string interpolate(std::string_view tpl, std::initializer_list<Arg> args, bool commaDecimal)
{
    return interpolate(tpl, std::span<const Arg>(args.begin(), args.size()), commaDecimal);
}

/// true si todos los marcadores {nombre} de `tpl` tienen argumento (mismas reglas de lectura que interpolate).
bool markersBound(std::string_view tpl, std::span<const Arg> args)
{
    for (std::size_t i = 0; i < tpl.size(); ++i)
    {
        const char c = tpl[i];
        if ((c == '{' || c == '}') && i + 1 < tpl.size() && tpl[i + 1] == c)
        {
            ++i; // llave escapada
            continue;
        }
        if (c != '{')
            continue;
        std::size_t j = i + 1;
        while (j < tpl.size() && isMarkerChar(tpl[j]))
            ++j;
        if (j < tpl.size() && tpl[j] == '}' && j > i + 1)
        {
            const auto name = tpl.substr(i + 1, j - i - 1);
            if (std::none_of(args.begin(), args.end(), [&](const Arg& a) { return a.name == name; }))
                return false;
            i = j;
        }
    }
    return true;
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
    checkThread();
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
    checkThread();
    auto& s = state();
    s.userDir = std::move(dir);
    s.loaded.clear();
    scanUserDirectory(s);
    loadPublished(s);
}

bool setLanguage(std::string_view code)
{
    checkThread(); // WS-313: reclama el dueño sólo si no lo hay; otro hilo cuenta como violación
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
    checkThread();
    return state().language;
}

std::vector<Language> available()
{
    checkThread();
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
    checkThread();
    const auto& s = state();
    const auto codes = availableCodes(s);
    // El pseudo-idioma no se publica, pero --lang=qps-ploc sirve para las capturas de revisión (ADR-0019 anexo C).
    if (commandLine && normalizeCode(*commandLine) == kPseudoLanguage)
        return std::string(kPseudoLanguage);
    if (commandLine)
    {
        // WS-295 (d4 ampliado, D9 de WS-221): una petición explícita acepta cualquier idioma con catálogo incrustado
        // aunque aún no esté en languages.json. La preferencia guardada y el idioma del sistema, no.
        const auto norm = normalizeCode(*commandLine);
        if (!norm.empty() &&
            std::none_of(codes.begin(), codes.end(), [&](const auto& c) { return iequals(c, norm); }) &&
            hasEmbeddedCatalog(s, norm))
            return norm;
        if (const auto m = matchAvailable(codes, *commandLine))
            return *m;
    }
    // WS-295 (C2): el pseudo-idioma sólo se elige por petición explícita, aunque su catálogo esté en la carpeta de
    // usuario.
    auto chosen = codes;
    chosen.erase(
        std::remove_if(chosen.begin(), chosen.end(), [](const auto& c) { return iequals(c, kPseudoLanguage); }),
        chosen.end());
    if (preference)
        if (const auto m = matchAvailable(chosen, *preference))
            return *m;
    for (const auto& sys : systemLanguages)
        if (const auto m = matchAvailable(chosen, sys))
            return *m;
    if (const auto m = matchAvailable(chosen, kFallbackLanguage); m && iequals(*m, kFallbackLanguage))
        return *m;
    return std::string(kBaseLanguage);
}

static std::string trImpl(std::string_view key, std::initializer_list<Arg> args)
{
    checkThread();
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

/// WS-334 (fase 4): un objeto número `{"number": x, "decimals": n[, "sign": "always"]}` escrito con `n` decimales
/// fijos, el separador del idioma y el menos U+2212 (−0 incluido). nullopt si está mal formado (ver I18n.h).
static std::optional<std::string> formatNumberObject(const Json& object, bool commaDecimal)
{
    const auto number = object.find("number");
    const auto decimals = object.find("decimals");
    if (number == object.end() || !number->is_number() || decimals == object.end() || !decimals->is_number())
        return std::nullopt;
    // R3 (revisión de 4ab): `2.0` vale como 2 (JSON.parse no distingue entero de real); cualquier otro real, no.
    std::int64_t n = 0;
    if (decimals->is_number_integer() || decimals->is_number_unsigned())
        n = decimals->get<std::int64_t>();
    else
    {
        const double d = decimals->get<double>();
        if (!(d >= 0.0 && d <= 3.0) || d != std::floor(d))
            return std::nullopt;
        n = static_cast<std::int64_t>(d);
    }
    const double x = number->get<double>();
    if (!std::isfinite(x) || n < 0 || n > 3)
        return std::nullopt;
    bool alwaysSign = false;
    if (const auto sign = object.find("sign"); sign != object.end())
    {
        if (!sign->is_string() || sign->get_ref<const std::string&>() != "always")
            return std::nullopt;
        alwaysSign = true;
    }
    std::array<char, 400> buf{}; // |x| < 1e300 cabe en notación fija con 3 decimales
    const auto res =
        std::to_chars(buf.data(), buf.data() + buf.size(), std::fabs(x), std::chars_format::fixed, static_cast<int>(n));
    if (res.ec != std::errc{})
        return std::nullopt;
    std::string out(buf.data(), res.ptr);
    if (commaDecimal)
        std::replace(out.begin(), out.end(), '.', ',');
    if (std::signbit(x))
        return "\xE2\x88\x92" + out; // U+2212 MINUS SIGN
    return alwaysSign ? "+" + out : out;
}

/// WS-334: compone `key` con un objeto JSON de argumentos (ver I18n.h). `depth` = nivel del objeto: 0 el texto, 1 una
/// causa, 2 una causa dentro de una causa (en ese último no caben más causas).
static std::optional<std::string> composeJsonObject(State& s, std::string_view key, const Json& object,
                                                    std::string_view causePrefix, int depth)
{
    std::string fullKey(key);
    if (const auto form = object.find("form"); form != object.end())
    {
        if (!form->is_string() || form->get_ref<const std::string&>().empty())
            return std::nullopt;
        fullKey += '.' + form->get_ref<const std::string&>();
    }
    std::deque<std::string> composedCauses; // dueño de los textos de las causas mientras viven los Arg
    std::vector<Arg> args;
    for (auto it = object.begin(); it != object.end(); ++it)
    {
        const std::string& name = it.key();
        const Json& value = it.value();
        if (name == "form")
            continue;
        if (name == "count" && !value.is_number())
            return std::nullopt; // `count` elige el plural: si no es un número no hay forma segura de componer
        if (value.is_string())
            args.emplace_back(name, Value{std::string_view(value.get_ref<const std::string&>())});
        else if (value.is_number_integer())
            args.emplace_back(name, Value{value.get<std::int64_t>()});
        else if (value.is_number_unsigned())
            args.emplace_back(name, Value{static_cast<std::int64_t>(value.get<std::uint64_t>())});
        else if (value.is_number_float())
            args.emplace_back(name, Value{value.get<double>()});
        else if (value.is_object())
        {
            if (value.contains("number")) // objeto número: no es una causa y vale en cualquier nivel
            {
                auto number = formatNumberObject(value, infoOf(s, s.language).commaDecimal);
                if (!number)
                    return std::nullopt;
                composedCauses.push_back(std::move(*number));
                args.emplace_back(name, Value{std::string_view(composedCauses.back())});
                continue;
            }
            if (depth >= 2)
                return std::nullopt; // un tercer nivel de causas
            const auto code = value.find("code");
            if (code == value.end() || !code->is_string() || code->get_ref<const std::string&>().empty())
                return std::nullopt;
            static const Json kNoArgs = Json::object();
            const auto causeArgs = value.find("args");
            if (causeArgs != value.end() && !causeArgs->is_object())
                return std::nullopt;
            auto cause = composeJsonObject(s, std::string(causePrefix) + code->get_ref<const std::string&>(),
                                           causeArgs != value.end() ? *causeArgs : kNoArgs, causePrefix, depth + 1);
            if (!cause)
                return std::nullopt;
            composedCauses.push_back(std::move(*cause));
            args.emplace_back(name, Value{std::string_view(composedCauses.back())});
        }
    }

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
    const std::string* text = lookup(s, fullKey, count, fractional);
    if (text == nullptr || !markersBound(*text, args))
        return std::nullopt;
    const bool comma = infoOf(s, s.language).commaDecimal;
    if (s.language == kPseudoLanguage)
        return interpolate(pseudoLocalize(*text), args, comma);
    return interpolate(*text, args, comma);
}

static std::optional<std::string> trJsonImpl(std::string_view key, std::string_view argsJson,
                                             std::string_view causePrefix)
{
    checkThread();
    const Json object = Json::parse(argsJson, nullptr, false);
    if (!object.is_object())
        return std::nullopt;
    return composeJsonObject(state(), key, object, causePrefix, 0);
}

static bool hasImpl(std::string_view key)
{
    checkThread();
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
        checkThread();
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
    checkThread();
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

std::optional<std::string> trJson(std::string_view key, std::string_view argsJson, std::string_view causePrefix)
{
    try
    {
        return trJsonImpl(key, argsJson, causePrefix);
    }
    catch (...)
    {
        return std::nullopt;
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
    claimOwner();
    state() = makeState();
}

namespace detail
{
int threadViolationCountForTests() noexcept
{
    return gViolations.load(std::memory_order_relaxed);
}

void resetThreadViolationsForTests() noexcept
{
    gViolations.store(0, std::memory_order_relaxed);
    gWarned.store(false, std::memory_order_relaxed);
}

int reportThreadViolations(std::string_view caseName, std::FILE* out) noexcept
{
    const int n = gViolations.load(std::memory_order_relaxed);
    if (n != 0 && out != nullptr)
        std::fprintf(
            out, "[i18n] WS-313: el caso «%.*s» llamó a la biblioteca %d vez/veces desde un hilo que no es el dueño\n",
            static_cast<int>(caseName.size()), caseName.data(), n);
    return n;
}

void setThreadViolationFatalForTests(bool fatal) noexcept
{
    gFatal.store(fatal, std::memory_order_relaxed);
}

void setEmbeddedLanguagesForTests(std::string_view json)
{
    checkThread();
    auto& s = state();
    s.embeddedLanguagesOverride = std::string(json);
    s.loaded.clear();
    loadPublished(s);
}
} // namespace detail

void setWarningHandler(std::function<void(std::string_view)> handler)
{
    checkThread();
    state().warning = std::move(handler);
}

} // namespace backlinedsp::i18n
