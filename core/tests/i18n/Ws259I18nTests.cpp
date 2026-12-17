// WS-259 / ADR-0019: biblioteca de textos por clave estable (backlinedsp-i18n). Sin JUCE, sin ventanas, sin red.
// Las carpetas de usuario de estos tests viven SIEMPRE dentro de `build/` (BACKLINEDSP_TEST_SCRATCH_259).
// El listener de Catch2 (support/I18nTestListener.cpp) llama a resetForTests() antes de cada caso.
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/i18n/detail/Testing.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace i18n = backlinedsp::i18n;
namespace fs = std::filesystem;

namespace
{
/// WS-344: el inglés ya está publicado (`i18n/languages.json`). Los casos que fijan la lógica de «lo publicado» con
/// SÓLO el español, como cuando se escribieron, lo piden así (el listener de Catch2 vuelve al estado de fábrica antes
/// de cada caso).
void onlySpanishPublished()
{
    i18n::detail::setEmbeddedLanguagesForTests(
        R"({"es":{"decimal":",","listAnd":"y","name":"Español","official":true,"plural":"es","spaceBeforePercent":true}})");
}

constexpr std::int64_t I64(std::int64_t v)
{
    return v;
}

/// Carpeta limpia `build/tmp-ws-259/<name>` (sólo se borra lo que cuelga de ella).
fs::path scratch(const std::string& name)
{
    const fs::path dir = fs::path(BACKLINEDSP_TEST_SCRATCH_259) / name;
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    return dir;
}

void writeFile(const fs::path& path, const std::string& text)
{
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out << text;
}

/// Recoge los avisos de la biblioteca en lugar de escribirlos en la salida de error.
struct Warnings
{
    std::vector<std::string> list;
    Warnings()
    {
        i18n::setWarningHandler([this](std::string_view m) { list.emplace_back(m); });
    }
    [[nodiscard]] int mentioning(const std::string& text) const
    {
        int n = 0;
        for (const auto& w : list)
            if (w.find(text) != std::string::npos)
                ++n;
        return n;
    }
};

/// Fuente de prueba con prefijo propio: idioma -> JSON.
i18n::CatalogSource testSource(std::string domain, std::string prefix,
                               std::vector<std::pair<std::string, std::string>> perLanguage)
{
    i18n::CatalogSource src;
    src.domain = std::move(domain);
    src.prefixes = {std::move(prefix)};
    src.embeddedJson = [docs = std::move(perLanguage)](std::string_view language)
    {
        std::vector<std::string_view> out;
        for (const auto& [lang, json] : docs)
            if (lang == language)
                out.emplace_back(json);
        return out;
    };
    return src;
}

std::size_t codePoints(const std::string& s)
{
    std::size_t n = 0;
    for (const char c : s)
        n += (static_cast<unsigned char>(c) & 0xC0) != 0x80;
    return n;
}
} // namespace

TEST_CASE("ws259 la biblioteca arranca en espanol sin llamar a setLanguage (CA1, CA2)", "[ws259][i18n]")
{
    REQUIRE(i18n::language() == "es");
    REQUIRE(i18n::tr("app.rack.channel.remove") == "Quitar canal");
    REQUIRE(i18n::tr("app.rack.channel.remove.short") == "Quitar");
    REQUIRE(i18n::tr("app.chain.toPa", {{"latency", "2,7 ms"}}) == "Hasta la PA 2,7 ms");
    REQUIRE(i18n::tr("app.default.channel", {{"n", I64(3)}}) == "Canal 3");
    REQUIRE(i18n::tr("help.topbar.cue-prev").rfind("Recupera el cue anterior.", 0) == 0);
    REQUIRE(i18n::tr("engine.notice.audio.deviceFailed", {{"detail", "driver mudo"}}) ==
            "No se pudo abrir el dispositivo de audio: driver mudo");
    REQUIRE(i18n::has("app.chain.toPa"));
    REQUIRE(i18n::has("app.chain.receives.title")); // sólo existen sus variantes de plural
    REQUIRE_FALSE(i18n::has("app.no.existe"));
}

TEST_CASE("ws259 es y en estan publicados: available y resolveInitial (CA10, WS-344)", "[ws259][i18n]")
{
    // WS-344 (D9 de WS-221): el inglés sale publicado, sin revisor nativo (`official` = false), con su nombre
    // «English».
    const auto langs = i18n::available();
    REQUIRE(langs.size() == 2);
    CHECK(langs[0].code == "en");
    CHECK(langs[0].nativeName == "English");
    CHECK_FALSE(langs[0].official);
    CHECK(langs[0].coverage > 0.99); // casi todo el español (la ayuda en pantalla aún no tiene en.json)
    CHECK(langs[1].code == "es");
    CHECK(langs[1].nativeName == "Español");
    CHECK(langs[1].official);
    CHECK(langs[1].coverage == 1.0);

    const std::vector<std::string> sys = {"en-US", "fr-FR"};
    CHECK(i18n::resolveInitial(std::nullopt, std::nullopt, sys) == "en"); // el sistema en inglés ya lo elige
    CHECK(i18n::resolveInitial("en", "de", sys) == "en");
    CHECK(i18n::resolveInitial("xx", "de", sys) == "en"); // sin catálogo: la preferencia no existe, manda el sistema
    CHECK(i18n::resolveInitial(std::nullopt, "en", sys) == "en");
    CHECK(i18n::resolveInitial(std::nullopt, "es", sys) == "es");        // la preferencia manda sobre el sistema
    CHECK(i18n::resolveInitial(std::nullopt, std::nullopt, {}) == "en"); // la reserva es en (ADR-0019 §14)
    CHECK(i18n::resolveInitial(std::nullopt, "fr", {}) == "en");
    CHECK(i18n::resolveInitial("ES", std::nullopt, {}) == "es");
    CHECK(i18n::resolveInitial(std::nullopt, "es_ES", {}) == "es");
    CHECK(i18n::language() == "es"); // resolveInitial es pura
}

TEST_CASE("ws259 cadena de reserva idioma, base, variante, en, es y clave (CA3)", "[ws259][i18n]")
{
    const auto dir = scratch("cadena");
    writeFile(
        dir / "app" / "es.json",
        R"({"app.t.k1":"es1","app.t.k2":"es2","app.t.k3":"es3","app.t.k4":"es4","app.t.k5":"es5","app.t.k6":"es6"})");
    writeFile(dir / "app" / "en.json", R"({"app.t.k2":"en2","app.t.k3":"en3","app.t.k4":"en4","app.t.k5":"en5"})");
    writeFile(dir / "app" / "pt-BR.json", R"({"app.t.k2":"br2","app.t.k3":"br3","app.t.k4":"br4"})");
    writeFile(dir / "app" / "pt.json", R"({"app.t.k3":"pt3","app.t.k4":"pt4"})");
    writeFile(dir / "app" / "pt-PT.json", R"({"app.t.k4":"ptPT4"})");
    Warnings warnings;
    i18n::setUserDirectory(dir);

    REQUIRE(i18n::setLanguage("pt-PT"));
    CHECK(i18n::tr("app.t.k4") == "ptPT4"); // el propio idioma
    CHECK(i18n::tr("app.t.k3") == "pt3");   // idioma base antes que otra variante
    CHECK(i18n::tr("app.t.k2") == "br2");   // otra variante del mismo idioma
    CHECK(i18n::tr("app.t.k5") == "en5");   // inglés
    CHECK(i18n::tr("app.t.k6") == "es6");   // español
    CHECK(warnings.list.empty());           // nada de lo anterior es una clave perdida

    const std::string missing = "\xE2\x9F\xA6"
                                "app.t.nada"
                                "\xE2\x9F\xA7";
    CHECK(i18n::tr("app.t.nada") == missing);
    CHECK(i18n::tr("app.t.nada") == missing);
    CHECK(i18n::tr("app.t.nada", {{"n", I64(2)}}) == missing);
    CHECK(warnings.mentioning("app.t.nada") == 1); // un solo aviso por clave
    CHECK(i18n::tr("app.t.otra") == "\xE2\x9F\xA6"
                                    "app.t.otra"
                                    "\xE2\x9F\xA7");
    CHECK(warnings.list.size() == 2);
}

TEST_CASE("ws259 plurales CLDR de es en pt-BR de fr e it (CA4)", "[ws259][i18n]")
{
    struct Row
    {
        const char* language;
        const char* expected[5]; // para 0, 1, 2, 5 y 1 000 000
    };
    // Categorías por idioma: es/it (1 uno; millones many), en/de (1 uno), fr/pt-BR (0 y 1 uno; millones many).
    const Row rows[] = {
        {"es", {"other", "one", "other", "other", "many"}},  {"en", {"other", "one", "other", "other", "other"}},
        {"pt-BR", {"one", "one", "other", "other", "many"}}, {"de", {"other", "one", "other", "other", "other"}},
        {"fr", {"one", "one", "other", "other", "many"}},    {"it", {"other", "one", "other", "other", "many"}},
    };
    const auto dir = scratch("plurales");
    for (const auto& row : rows)
        writeFile(dir / "app" / (std::string(row.language) + ".json"),
                  R"({"app.t.n_one":"{count} one","app.t.n_many":"{count} many","app.t.n_other":"{count} other"})");
    i18n::setUserDirectory(dir);

    const std::int64_t counts[5] = {0, 1, 2, 5, 1000000};
    for (const auto& row : rows)
    {
        INFO("idioma " << row.language);
        REQUIRE(i18n::setLanguage(row.language));
        for (int i = 0; i < 5; ++i)
        {
            INFO("count " << counts[i]);
            CHECK(i18n::tr("app.t.n", {{"count", counts[i]}}) == std::to_string(counts[i]) + " " + row.expected[i]);
        }
    }

    // Un valor entero escrito como decimal decide igual; uno con fracción es «other».
    REQUIRE(i18n::setLanguage("es"));
    CHECK(i18n::tr("app.t.n", {{"count", 1.0}}) == "1 one");
    CHECK(i18n::tr("app.t.n", {{"count", 1.5}}) == "1,5 other");
}

TEST_CASE("ws259 sin variante many se usa other (CA4)", "[ws259][i18n]")
{
    const auto dir = scratch("sin-many");
    writeFile(dir / "app" / "es.json", R"({"app.t.n_one":"{count} cosa","app.t.n_other":"{count} cosas"})");
    i18n::setUserDirectory(dir);
    CHECK(i18n::tr("app.t.n", {{"count", I64(1000000)}}) == "1000000 cosas");
    CHECK(i18n::tr("app.t.n", {{"count", I64(1)}}) == "1 cosa");
    CHECK(i18n::tr("app.chain.receives.title", {{"count", I64(1)}}) == "RECIBE DE · 1 canal");
    CHECK(i18n::tr("app.chain.receives.title", {{"count", I64(2)}}) == "RECIBE DE · 2 canales");
}

TEST_CASE("ws259 marcadores con nombre, llaves literales y marcador sin argumento (CA5)", "[ws259][i18n]")
{
    i18n::addSource(
        testSource("test", "t.",
                   {{"es", R"({"t.hello":"Hola {name}, tienes {n} avisos","t.braces":"Usa {{name}} y }}fin{{",
                                          "t.missing":"Valor: {latency} y {name}","t.dbl":"Ganancia {g} dB","t.same":"{x}{x}",
                                          "t.odd":"a { b } c {} d {x"})"},
                    {"en", R"({"t.dbl":"Gain {g} dB"})"}}));
    REQUIRE(i18n::tr("t.hello", {{"name", "Ana"}, {"n", I64(3)}}) == "Hola Ana, tienes 3 avisos");
    CHECK(i18n::tr("t.hello", {{"n", I64(3)}, {"name", "Luz"}}) == "Hola Luz, tienes 3 avisos"); // el orden no importa
    CHECK(i18n::tr("t.braces", {{"name", "NO"}}) == "Usa {name} y }fin{");                       // llaves literales
    CHECK(i18n::tr("t.missing", {{"name", "Ana"}}) == "Valor: {latency} y Ana"); // sin argumento: visible
    CHECK(i18n::tr("t.missing") == "Valor: {latency} y {name}");
    CHECK(i18n::tr("t.same", {{"x", "ab"}}) == "abab");
    CHECK(i18n::tr("t.odd", {{"x", "Z"}}) == "a { b } c {} d {x"); // llaves que no son marcador se respetan
    CHECK(i18n::tr("t.dbl", {{"g", 2.5}}) == "Ganancia 2,5 dB");   // coma decimal en es
    CHECK(i18n::tr("t.dbl", {{"g", -0.25}}) == "Ganancia -0,25 dB");
    CHECK(i18n::tr("t.dbl", {{"g", 3.0}}) == "Ganancia 3 dB");
    REQUIRE(i18n::setLanguage("en"));
    CHECK(i18n::tr("t.dbl", {{"g", 2.5}}) == "Gain 2.5 dB"); // punto en en
}

TEST_CASE("ws259 qps-ploc alarga el texto un 30 por ciento y respeta los marcadores (CA6)", "[ws259][i18n]")
{
    const std::string open = "\xE2\x9F\xA6";
    const std::string close = "\xE2\x9F\xA7";
    std::vector<std::pair<std::string, std::string>> keys; // clave, texto de es (sin marcadores)
    const char* plain[] = {"app.rack.channel.remove", "app.rack.channel.remove.short", "app.chain.toPa.noData",
                           "help.topbar.cue-prev"};
    for (const auto* k : plain)
        keys.emplace_back(k, i18n::tr(k));

    Warnings warnings;
    REQUIRE(i18n::setLanguage("qps-ploc"));
    CHECK(i18n::language() == "qps-ploc");
    for (const auto& [key, es] : keys)
    {
        INFO(key);
        const auto ploc = i18n::tr(key);
        REQUIRE(ploc.rfind(open, 0) == 0);
        REQUIRE(ploc.size() >= close.size());
        CHECK(ploc.compare(ploc.size() - close.size(), close.size(), close) == 0);
        CHECK(static_cast<double>(codePoints(ploc)) >= 1.3 * static_cast<double>(codePoints(es)));
        CHECK(ploc != es);
    }
    // Marcadores intactos y sustituidos; las llaves escapadas se quedan como llaves literales.
    const auto toPa = i18n::tr("app.chain.toPa", {{"latency", "2,7 ms"}});
    CHECK(toPa.find("2,7 ms") != std::string::npos);
    CHECK(toPa.find('{') == std::string::npos);
    CHECK(codePoints(toPa) >= static_cast<std::size_t>(1.3 * codePoints("Hasta la PA 2,7 ms")));
    CHECK(i18n::tr("app.chain.toPa").find("{latency}") != std::string::npos); // sin argumento sigue visible
    CHECK(i18n::tr("app.chain.receives.title", {{"count", I64(2)}}).find("2") != std::string::npos);

    // Se genera del español: una clave perdida sigue siendo ⟦clave⟧ y qps-ploc no está publicado.
    CHECK(i18n::tr("app.no.existe") == open + "app.no.existe" + close);
    for (const auto& l : i18n::available())
        CHECK(l.code != "qps-ploc");
}

TEST_CASE("ws259 la carpeta de usuario pisa claves y anade un idioma (CA7)", "[ws259][i18n]")
{
    onlySpanishPublished();
    const auto dir = scratch("usuario");
    writeFile(dir / "app" / "es.json", R"({"app.rack.channel.remove":"Eliminar canal"})");
    writeFile(dir / "app" / "gl.json", R"({"app.rack.channel.remove":"Quitar canle"})");
    writeFile(dir / "help" / "gl.json", R"({"help.topbar.cue-prev":"Recupera o cue anterior."})");
    writeFile(dir / "carpeta-ajena" / "gl.json",
              R"({"app.chain.toPa":"no debe verse"})"); // carpeta sin fuente: se ignora
    writeFile(dir / "app" / "no-es-json.txt", "ignorado");
    i18n::setUserDirectory(dir);

    CHECK(i18n::tr("app.rack.channel.remove") == "Eliminar canal"); // pisa
    CHECK(i18n::tr("app.rack.channel.remove.short") == "Quitar");   // lo demás, el embebido

    const auto langs = i18n::available();
    REQUIRE(langs.size() == 2);
    const auto gl = std::find_if(langs.begin(), langs.end(), [](const i18n::Language& l) { return l.code == "gl"; });
    REQUIRE(gl != langs.end());
    CHECK_FALSE(gl->official);
    // WS-300 (excepción a X2 autorizada): el total ya no es un 9 fijo. Se cuenta aparte, con las líneas
    // «"clave": …» de los es.json del repositorio (no con la biblioteca que se prueba).
    std::size_t esKeys = 0;
    for (const char* domain : {"app", "help", "engine", "remote"})
    {
        std::ifstream in(fs::path(BACKLINEDSP_I18N_SRC) / domain / "es.json", std::ios::binary);
        for (std::string line; std::getline(in, line);)
        {
            const auto first = line.find_first_not_of(" \t");
            if (first != std::string::npos && line[first] == '"' && line.find("\": ", first) != std::string::npos)
                ++esKeys;
        }
    }
    REQUIRE(esKeys >= 9);
    CHECK(gl->coverage == Catch::Approx(2.0 / static_cast<double>(esKeys))); // 2 claves del gallego entre las de es
    CHECK(i18n::tr("app.chain.toPa", {{"latency", "x"}}) == "Hasta la PA x");

    // WS-304 (excepción a X2 autorizada): la reserva es gl -> en -> es (ADR-0019 §6). Lo que da `en` para una clave
    // que `gl` no tiene se mide en el propio `en`, así el valor no depende de qué idiomas haya.
    REQUIRE(i18n::setLanguage("en"));
    const auto enShort = i18n::tr("app.rack.channel.remove.short");
    REQUIRE(enShort.rfind("\xE2\x9F\xA6", 0) != 0); // no es una clave perdida

    REQUIRE(i18n::setLanguage("gl"));
    CHECK(i18n::tr("app.rack.channel.remove") == "Quitar canle");
    CHECK(i18n::tr("help.topbar.cue-prev") == "Recupera o cue anterior.");
    CHECK(i18n::tr("app.rack.channel.remove.short") == enShort); // gl no la tiene: cae a en (y, si falta, a es)
    CHECK(i18n::resolveInitial(std::nullopt, "gl", {}) == "gl"); // un idioma de la carpeta de usuario se puede elegir
    CHECK(i18n::resolveInitial(std::nullopt, "fr", {}) == "es");

    REQUIRE_FALSE(i18n::setLanguage("zz"));
    CHECK(i18n::language() == "gl"); // se queda el anterior
}

TEST_CASE("ws259 una carpeta de usuario con una clave de otro prefijo se rechaza entera", "[ws259][i18n]")
{
    const auto dir = scratch("usuario-ajeno");
    writeFile(dir / "app" / "es.json", R"({"app.rack.channel.remove":"Eliminar","help.topbar.cue-prev":"intruso"})");
    Warnings warnings;
    i18n::setUserDirectory(dir);
    CHECK(i18n::tr("app.rack.channel.remove") == "Quitar canal");
    CHECK(i18n::tr("help.topbar.cue-prev").rfind("Recupera", 0) == 0);
    CHECK(warnings.mentioning("ajeno") == 1);
}

TEST_CASE("ws259 una fuente con una clave de prefijo ajeno se rechaza (CA8)", "[ws259][i18n]")
{
    Warnings warnings;
    // La Pro sólo define claves `pro.`: un archivo con una clave de core no entra, ni siquiera sus claves propias.
    i18n::addSource(
        testSource("pro", "pro.", {{"es", R"({"pro.hola":"Hola Pro","app.rack.channel.remove":"pisada de la Pro"})"}}));
    CHECK(i18n::tr("app.rack.channel.remove") == "Quitar canal");
    CHECK(i18n::tr("pro.hola") == "\xE2\x9F\xA6"
                                  "pro.hola"
                                  "\xE2\x9F\xA7");
    CHECK(warnings.mentioning("ajeno") == 1);

    // Una fuente cuyo prefijo se solapa con el de core ni se registra.
    i18n::addSource(testSource("intrusa", "app.", {{"es", R"({"app.rack.channel.remove":"pisada"})"}}));
    CHECK(i18n::tr("app.rack.channel.remove") == "Quitar canal");

    // Una fuente bien formada sí entra.
    i18n::addSource(testSource("pro2", "pro2.", {{"es", R"({"pro2.hola":"Hola Pro {edition}"})"}}));
    CHECK(i18n::tr("pro2.hola", {{"edition", "Pro"}}) == "Hola Pro Pro");
    CHECK(i18n::tr("app.rack.channel.remove") == "Quitar canal");
}

TEST_CASE("ws259 resolveInitial prioriza linea de ordenes, preferencia, sistema y en (CA10)", "[ws259][i18n]")
{
    const auto dir = scratch("inicial");
    for (const char* l : {"en", "de", "pt-BR"})
        writeFile(dir / "app" / (std::string(l) + ".json"), R"({"app.t.x":"x"})");
    i18n::setUserDirectory(dir);

    const std::vector<std::string> fr = {"fr-FR", "de-AT", "en-GB"};
    CHECK(i18n::resolveInitial("de", "en", fr) == "de");         // --lang manda
    CHECK(i18n::resolveInitial("xx", "pt", fr) == "pt-BR");      // --lang no existe: preferencia (idioma base)
    CHECK(i18n::resolveInitial(std::nullopt, "xx", fr) == "de"); // preferencia no existe: sistema, 1.º con catálogo
    CHECK(i18n::resolveInitial(std::nullopt, std::nullopt, fr) == "de");
    CHECK(i18n::resolveInitial(std::nullopt, std::nullopt, std::vector<std::string>{"pt-PT"}) ==
          "pt-BR"); // mismo idioma base
    CHECK(i18n::resolveInitial(std::nullopt, std::nullopt, std::vector<std::string>{"de_CH"}) == "de");
    CHECK(i18n::resolveInitial(std::nullopt, std::nullopt, std::vector<std::string>{"PT-br"}) == "pt-BR");
    CHECK(i18n::resolveInitial(std::nullopt, std::nullopt, std::vector<std::string>{"ja-JP"}) ==
          "en"); // sin coincidencia: en
    CHECK(i18n::resolveInitial(std::nullopt, std::nullopt, {}) == "en");
    CHECK(i18n::resolveInitial("", "", std::vector<std::string>{""}) == "en");
    CHECK(i18n::language() == "es"); // no cambia el idioma

    // qps-ploc no se publica: sólo se acepta pedido por --lang (capturas de revisión).
    CHECK(i18n::resolveInitial("qps-ploc", std::nullopt, {}) == "qps-ploc");
    CHECK(i18n::resolveInitial(std::nullopt, "qps-ploc", std::vector<std::string>{"qps-ploc"}) == "en");
}

TEST_CASE("ws259 estilo numerico y listas en es y en (CA11)", "[ws259][i18n]")
{
    const auto dir = scratch("numeros");
    writeFile(dir / "app" / "en.json", R"({"app.t.x":"x"})");
    writeFile(dir / "app" / "de.json", R"({"app.t.x":"x"})");
    i18n::setUserDirectory(dir);

    const std::vector<std::string> none, one = {"A"}, two = {"A", "B"}, three = {"A", "B", "C"},
                                         four = {"A", "B", "C", "D"};
    CHECK(i18n::numberStyle().decimal == ",");
    CHECK(i18n::numberStyle().spaceBeforePercent);
    CHECK(i18n::list(none).empty());
    CHECK(i18n::list(one) == "A");
    CHECK(i18n::list(two) == "A y B");
    CHECK(i18n::list(three) == "A, B y C");
    CHECK(i18n::list(four) == "A, B, C y D");

    REQUIRE(i18n::setLanguage("en"));
    CHECK(i18n::numberStyle().decimal == ".");
    CHECK_FALSE(i18n::numberStyle().spaceBeforePercent);
    CHECK(i18n::list(none).empty());
    CHECK(i18n::list(one) == "A");
    CHECK(i18n::list(two) == "A and B");
    CHECK(i18n::list(three) == "A, B and C");

    REQUIRE(i18n::setLanguage("de"));
    CHECK(i18n::numberStyle().decimal == ",");
    CHECK(i18n::list(three) == "A, B und C");
}

TEST_CASE("ws259 un catalogo danado se ignora con un aviso y tr sigue (CA12)", "[ws259][i18n]")
{
    const auto dir = scratch("danado");
    writeFile(dir / "app" / "es.json", R"({"app.rack.channel.remove": "Eliminar )"); // truncado
    writeFile(dir / "help" / "es.json", R"(["no","es","un","objeto"])");
    writeFile(dir / "engine" / "es.json", R"({"engine.notice.audio.deviceFailed": 42, "engine.t.ok": "bien"})");
    writeFile(dir / "app" / "xx.json", "\xFF\xFE basura");
    Warnings warnings;
    i18n::setUserDirectory(dir);

    CHECK(i18n::tr("app.rack.channel.remove") == "Quitar canal"); // el embebido sigue
    CHECK(i18n::tr("help.topbar.cue-prev").rfind("Recupera", 0) == 0);
    CHECK(i18n::tr("engine.t.ok") == "bien"); // la entrada válida del archivo con una entrada que no es texto
    CHECK(i18n::tr("engine.notice.audio.deviceFailed", {{"detail", "d"}}) ==
          "No se pudo abrir el dispositivo de audio: d");
    CHECK(warnings.mentioning("dañado") >= 2);
    CHECK(warnings.mentioning("no es un texto") == 1);

    // Un idioma de usuario con un archivo dañado existe (por su nombre), pero no aporta nada: cae a la reserva
    // (en y, si falta, es; ADR-0019 §6). Lo que da `en` se mide en el propio `en`.
    REQUIRE(i18n::setLanguage("en"));
    const auto enRemove = i18n::tr("app.rack.channel.remove");
    REQUIRE(enRemove.rfind("\xE2\x9F\xA6", 0) != 0); // no es una clave perdida
    REQUIRE(i18n::setLanguage("xx"));
    CHECK(i18n::tr("app.rack.channel.remove") == enRemove);
}

TEST_CASE("ws259 un catalogo incrustado danado no tumba al resto (CA12)", "[ws259][i18n]")
{
    Warnings warnings;
    i18n::addSource(testSource("roto", "roto.", {{"es", "{ esto no es json"}}));
    i18n::addSource(testSource("bueno", "bueno.", {{"es", R"({"bueno.a":"A"})"}}));
    CHECK(i18n::tr("bueno.a") == "A");
    CHECK(i18n::tr("app.rack.channel.remove") == "Quitar canal");
    CHECK(i18n::tr("roto.x") == "\xE2\x9F\xA6"
                                "roto.x"
                                "\xE2\x9F\xA7");
    CHECK(warnings.mentioning("dañado") == 1);

    // Una fuente que lanza una excepción tampoco tumba nada.
    i18n::CatalogSource throwing;
    throwing.domain = "lanza";
    throwing.prefixes = {"lanza."};
    throwing.embeddedJson = [](std::string_view) -> std::vector<std::string_view> { throw 7; };
    i18n::addSource(std::move(throwing));
    CHECK(i18n::tr("app.rack.channel.remove") == "Quitar canal");
    CHECK_FALSE(i18n::setLanguage("fr"));
}

TEST_CASE("ws259 resetForTests vuelve a es sin carpeta de usuario ni fuentes (CA9)", "[ws259][i18n]")
{
    onlySpanishPublished();
    const auto dir = scratch("reset");
    writeFile(dir / "app" / "es.json", R"({"app.rack.channel.remove":"Eliminar"})");
    writeFile(dir / "app" / "en.json", R"({"app.rack.channel.remove":"Remove"})");
    i18n::setUserDirectory(dir);
    i18n::addSource(testSource("extra", "extra.", {{"es", R"({"extra.k":"v"})"}}));
    REQUIRE(i18n::setLanguage("en"));
    CHECK(i18n::tr("app.rack.channel.remove") == "Remove");
    CHECK(i18n::tr("extra.k") == "v");

    i18n::resetForTests();
    onlySpanishPublished();
    CHECK(i18n::language() == "es");
    CHECK(i18n::tr("app.rack.channel.remove") == "Quitar canal");
    CHECK(i18n::available().size() == 1);
    CHECK_FALSE(i18n::has("extra.k"));
}

TEST_CASE("ws259 el listener deja un caso sin rastro del anterior, parte 1 (CA9)", "[ws259][i18n]")
{
    REQUIRE(i18n::language() == "es");
    REQUIRE(i18n::setLanguage("qps-ploc"));
    i18n::addSource(testSource("rastro", "rastro.", {{"es", R"({"rastro.k":"v"})"}}));
    i18n::setUserDirectory(scratch("listener"));
}

TEST_CASE("ws259 el listener deja un caso sin rastro del anterior, parte 2 (CA9)", "[ws259][i18n]")
{
    // Con el ejecutable entero esto corre tras la parte 1; solo (ctest), parte con el estado de fábrica igualmente.
    REQUIRE(i18n::language() == "es");
    REQUIRE_FALSE(i18n::has("rastro.k"));
    REQUIRE(i18n::tr("app.rack.channel.remove") == "Quitar canal");
}
