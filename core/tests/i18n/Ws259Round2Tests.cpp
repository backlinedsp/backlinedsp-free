// WS-259, ronda 2 de QA: tr/language() no lanzan con JSON bien formado pero mal tipado, llaves escapadas en qps-ploc,
// números extremos y enteros `int` como argumento. Carpetas de usuario dentro de `build/`
// (BACKLINEDSP_TEST_SCRATCH_259).
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/i18n/detail/Testing.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cfloat>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <string_view>
#include <type_traits>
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

i18n::CatalogSource testSource(std::string domain, std::string prefix, std::string json)
{
    i18n::CatalogSource src;
    src.domain = std::move(domain);
    src.prefixes = {std::move(prefix)};
    src.embeddedJson = [doc = std::move(json)](std::string_view language)
    {
        std::vector<std::string_view> out;
        if (language == "es")
            out.emplace_back(doc);
        return out;
    };
    return src;
}
} // namespace

TEST_CASE("ws259 languages.json incrustado mal tipado no lanza y se ignora lo malo (QA 1)", "[ws259][i18n]")
{
    Warnings warnings;
    i18n::detail::setEmbeddedLanguagesForTests(
        R"({"es":{"official":"si","name":3,"decimal":5,"spaceBeforePercent":"x","listAnd":[1],"plural":7},)"
        R"("xx":3,"zz":[],"3":{"name":"Tres"},"yy":{"name":"Yy","official":true,"decimal":"."}})");
    REQUIRE_NOTHROW(i18n::tr("app.rack.channel.remove"));
    REQUIRE_NOTHROW(i18n::language());
    REQUIRE_NOTHROW(i18n::available());
    CHECK(i18n::tr("app.rack.channel.remove") == "Quitar canal");
    CHECK(warnings.mentioning("no es un objeto") == 2);
    CHECK(i18n::numberStyle().decimal == ","); // el campo mal tipado cae al valor de reserva de es
    CHECK(i18n::numberStyle().spaceBeforePercent);
    const std::vector<std::string> three = {"A", "B", "C"};
    CHECK(i18n::list(three) == "A, B y C");
    const auto langs = i18n::available();
    const auto yy = std::find_if(langs.begin(), langs.end(), [](const i18n::Language& l) { return l.code == "yy"; });
    REQUIRE(yy != langs.end());
    CHECK(yy->nativeName == "Yy");
    CHECK(yy->official); // el incrustado sí puede declarar idiomas oficiales
    const auto es = std::find_if(langs.begin(), langs.end(), [](const i18n::Language& l) { return l.code == "es"; });
    REQUIRE(es != langs.end());
    CHECK_FALSE(es->official); // "official": "si" no es un booleano
}

TEST_CASE(
    "ws259 languages.json de usuario: solo idiomas con catalogo propio, nada de lo publicado, nunca oficial (ronda 3)",
    "[ws259][i18n]")
{
    onlySpanishPublished();
    const auto dir = scratch("languages-usuario");
    writeFile(dir / "languages.json",
              R"({"es":{"name":"Espanol roto","decimal":".","official":false,"plural":"en","listAnd":"and"},)"
              R"("gl":{"name":"Galego","decimal":",","official":true},)"
              R"("sin":{"name":"Sin catalogo"},"xx":3})");
    writeFile(dir / "app" / "gl.json", R"({"app.t.k":"g"})");
    Warnings warnings;
    REQUIRE_NOTHROW(i18n::setUserDirectory(dir));

    // El español no cambia: nombre, decimal, plural, lista y oficial.
    const auto langs = i18n::available();
    const auto find = [&](const std::string& code)
    { return std::find_if(langs.begin(), langs.end(), [&](const i18n::Language& l) { return l.code == code; }); };
    REQUIRE(find("es") != langs.end());
    CHECK(find("es")->nativeName == "Español");
    CHECK(find("es")->official);
    CHECK(i18n::numberStyle().decimal == ",");
    const std::vector<std::string> three = {"A", "B", "C"};
    CHECK(i18n::list(three) == "A, B y C");
    CHECK(warnings.mentioning("idioma publicado") == 1);

    // gl tiene catálogo: entra con su nombre, pero nunca como oficial.
    REQUIRE(find("gl") != langs.end());
    CHECK(find("gl")->nativeName == "Galego");
    CHECK_FALSE(find("gl")->official);
    // «sin» no tiene catálogo: ni disponible, ni elegible, ni activable.
    CHECK(find("sin") == langs.end());
    CHECK(warnings.mentioning("sin catálogo") == 1);
    CHECK(i18n::resolveInitial("sin", "sin", std::vector<std::string>{"sin"}) == "es");
    CHECK_FALSE(i18n::setLanguage("sin"));
    CHECK(warnings.mentioning("no es un objeto") == 1);
    CHECK(langs.size() == 2);
}

TEST_CASE("ws259 languages.json de usuario danado o con raiz que no es objeto se ignora (QA 1)", "[ws259][i18n]")
{
    onlySpanishPublished();
    const auto dir = scratch("languages-danado");
    writeFile(dir / "languages.json", "[1,2,3]");
    Warnings warnings;
    REQUIRE_NOTHROW(i18n::setUserDirectory(dir));
    CHECK(warnings.mentioning("dañado") == 1);
    writeFile(dir / "languages.json", "{ no es json");
    REQUIRE_NOTHROW(i18n::setUserDirectory(dir));
    CHECK(warnings.mentioning("dañado") == 2);
    CHECK(i18n::available().size() == 1);
    CHECK(i18n::tr("app.rack.channel.remove") == "Quitar canal");
}

TEST_CASE("ws259 bool y tipos de caracter no entran como entero en Arg (ronda 3)", "[ws259][i18n]")
{
    using i18n::Arg;
    using SV = std::string_view;
    static_assert(std::is_constructible_v<Arg, SV, int>);
    static_assert(std::is_constructible_v<Arg, SV, unsigned>);
    static_assert(std::is_constructible_v<Arg, SV, long>);
    static_assert(std::is_constructible_v<Arg, SV, std::size_t>);
    static_assert(std::is_constructible_v<Arg, SV, std::int64_t>);
    static_assert(std::is_constructible_v<Arg, SV, double>);
    static_assert(std::is_constructible_v<Arg, SV, const char*>);
    static_assert(!std::is_constructible_v<Arg, SV, bool>);
    static_assert(!std::is_constructible_v<Arg, SV, char>);
    static_assert(!std::is_constructible_v<Arg, SV, wchar_t>);
    static_assert(!std::is_constructible_v<Arg, SV, char8_t>);
    static_assert(!std::is_constructible_v<Arg, SV, char16_t>);
    static_assert(!std::is_constructible_v<Arg, SV, char32_t>);
    SUCCEED("comprobado en tiempo de compilación");
}

TEST_CASE("ws259 catalogos con valores que no son texto o raiz que no es objeto no lanzan (QA 1)", "[ws259][i18n]")
{
    Warnings warnings;
    i18n::addSource(
        testSource("tipos", "tipos.", R"({"tipos.num":1,"tipos.nulo":null,"tipos.obj":{"a":1},"tipos.ok":"ok"})"));
    i18n::addSource(testSource("raiz", "raiz.", "42"));
    i18n::addSource(testSource("vacio", "vacio.", ""));
    CHECK_NOTHROW(i18n::tr("tipos.ok"));
    CHECK(i18n::tr("tipos.ok") == "ok");
    CHECK(i18n::tr("tipos.num") == "\xE2\x9F\xA6"
                                   "tipos.num"
                                   "\xE2\x9F\xA7");
    CHECK(i18n::tr("app.rack.channel.remove") == "Quitar canal");
    CHECK(warnings.mentioning("no es un texto") == 3);
    CHECK(warnings.mentioning("dañado") == 2);
}

TEST_CASE("ws259 qps-ploc respeta las llaves escapadas y los marcadores (QA 2)", "[ws259][i18n]")
{
    i18n::addSource(testSource("llaves", "t.", R"({"t.braces":"Usa {{name}} y }}fin{{ con {x}"})"));
    CHECK(i18n::tr("t.braces", {{"x", "Z"}}) == "Usa {name} y }fin{ con Z");
    REQUIRE(i18n::setLanguage("qps-ploc"));
    const auto ploc = i18n::tr("t.braces", {{"x", "Z"}});
    CHECK(ploc.find("{námé}") !=
          std::string::npos); // `{{name}}` sigue dando una llave literal a cada lado (texto con acento)
    CHECK(ploc.find("}f") != std::string::npos);
    CHECK(ploc.find("n{") != std::string::npos);
    CHECK(ploc.find("{{") == std::string::npos); // ya resueltas: no quedan llaves dobles
    CHECK(ploc.find(" Z") != std::string::npos);
    CHECK(ploc.find("{x}") == std::string::npos);
    // La plantilla sin resolver conserva `{{`/`}}` tal cual en el relleno: la longitud crece >= 30 % sobre la
    // plantilla.
    CHECK(ploc.size() > std::string("Usa {name} y }fin{ con Z").size());
}

TEST_CASE("ws259 numeros extremos, NaN e infinito no desbordan ni lanzan (QA 3)", "[ws259][i18n]")
{
    i18n::addSource(testSource("num", "t.", R"({"t.v":"[{v}]"})"));
    const auto render = [](double v) { return i18n::tr("t.v", {{"v", v}}); };
    CHECK(render(std::numeric_limits<double>::quiet_NaN()) == "[NaN]");
    CHECK(render(std::numeric_limits<double>::infinity()) == "[inf]");
    CHECK(render(-std::numeric_limits<double>::infinity()) == "[-inf]");
    CHECK(render(1e57).size() > 50);
    CHECK(render(DBL_MAX).size() >= 300);
    CHECK(render(-DBL_MAX).size() >= 300);
    CHECK(render(DBL_MAX).front() == '[');
    CHECK(render(DBL_MAX).back() == ']');
    CHECK(render(DBL_MIN) == "[0]");
    CHECK(render(-0.0) == "[0]");
    CHECK(render(1.0e-7) == "[0]");
    CHECK(render(0.5) == "[0,5]");
    // Un conteo extremo tampoco rompe el plural.
    i18n::addSource(testSource("cnt", "c.", R"({"c.n_one":"uno","c.n_other":"{count} varios"})"));
    CHECK(i18n::tr("c.n", {{"count", std::numeric_limits<double>::quiet_NaN()}}) == "NaN varios");
    CHECK(i18n::tr("c.n", {{"count", 1e300}}).find("varios") != std::string::npos);
    CHECK(i18n::tr("c.n", {{"count", std::numeric_limits<std::int64_t>::min()}}).find("varios") != std::string::npos);
}

TEST_CASE("ws259 un int como valor de Arg compila y decide el plural (QA 5)", "[ws259][i18n]")
{
    i18n::addSource(
        testSource("ent", "e.", R"({"e.n_one":"{count} cosa","e.n_other":"{count} cosas","e.v":"{n}/{m}"})"));
    CHECK(i18n::tr("e.n", {{"count", 1}}) == "1 cosa");
    CHECK(i18n::tr("e.n", {{"count", 3}}) == "3 cosas");
    CHECK(i18n::tr("e.v", {{"n", 3}, {"m", std::size_t{7}}}) == "3/7");
    CHECK(i18n::tr("e.v", {{"n", 2u}, {"m", -4L}}) == "2/-4");
    CHECK(i18n::tr("e.v", {{"n", std::int64_t{5}}, {"m", 1.5}}) == "5/1,5");
}
