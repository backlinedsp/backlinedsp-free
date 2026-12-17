// WS-295 (d): idioma inicial de la interfaz sin selector. Lógica pura: `UiPrefs::language` y `resolveStartupLanguage`
// (--lang= > ui-prefs.json > sistema > en > es). Ningún test depende del idioma real del equipo: el del sistema se pasa
// a mano. Los catálogos «publicados» que no existen todavía (en, pt-BR) se simulan en una carpeta de usuario dentro del
// repositorio. Nombres de TEST_CASE sólo ASCII.
#include "TestTmp.h"
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/i18n/detail/Testing.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace i18n = backlinedsp::i18n;
using backlinedsp::ui::resolveStartupLanguage;
using backlinedsp::ui::UiPrefs;

namespace
{
/// WS-344: el inglés ya está publicado (`i18n/languages.json`). Los casos que fijan la regla con SÓLO el español
/// publicado, como cuando se escribieron, lo piden así (siempre después de `resetForTests`, que quita el cambio).
void onlySpanishPublished()
{
    i18n::resetForTests();
    i18n::detail::setEmbeddedLanguagesForTests(
        R"({"es":{"decimal":",","listAnd":"y","name":"Español","official":true,"plural":"es","spaceBeforePercent":true}})");
}

void writeText(const fs::path& path, const std::string& text)
{
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

/// Carpeta de usuario con un catálogo mínimo por idioma (el prefijo `app.` es el de core).
void addUserLanguages(const fs::path& dir, std::initializer_list<const char*> languages)
{
    for (const char* l : languages)
        writeText(dir / "app" / (std::string(l) + ".json"), R"({"app.rack.channel.remove":"x"})");
    i18n::setUserDirectory(dir);
}

const std::vector<std::string> kNoSystem;
} // namespace

TEST_CASE("ws295 d1 orden: linea de ordenes, preferencia, sistema, en", "[ws295][i18n][prefs]")
{
    backlinedsp::testing::ScratchDir tmp("ws295-orden");
    addUserLanguages(tmp.path(), {"en", "de", "pt-BR"});

    UiPrefs withPref;
    withPref.language = "de";
    const std::vector<std::string> system = {"pt-BR"};

    CHECK(resolveStartupLanguage("en", withPref, system) == "en");             // --lang manda sobre todo
    CHECK(resolveStartupLanguage(std::nullopt, withPref, system) == "de");     // luego la preferencia
    CHECK(resolveStartupLanguage(std::nullopt, UiPrefs{}, system) == "pt-BR"); // luego el sistema
    CHECK(resolveStartupLanguage(std::nullopt, UiPrefs{}, kNoSystem) == "en"); // luego en
    CHECK(i18n::language() == "es");                                           // la función no cambia el idioma
}

TEST_CASE("ws295 d1 una preferencia o un --lang sin catalogo no tapan al siguiente", "[ws295][i18n][prefs]")
{
    backlinedsp::testing::ScratchDir tmp("ws295-cae");
    addUserLanguages(tmp.path(), {"en", "de"});

    UiPrefs pref;
    pref.language = "xx";
    CHECK(resolveStartupLanguage("yy", pref, std::vector<std::string>{"de-DE"}) == "de"); // cae al sistema
    CHECK(resolveStartupLanguage(std::nullopt, pref, kNoSystem) == "en");
}

TEST_CASE("ws295 d2 pt-PT cae a pt-BR, xx cae a en y sin en cae a es", "[ws295][i18n][prefs]")
{
    onlySpanishPublished();
    {
        backlinedsp::testing::ScratchDir tmp("ws295-pt");
        addUserLanguages(tmp.path(), {"en", "pt-BR"});
        CHECK(resolveStartupLanguage("pt-PT", UiPrefs{}, kNoSystem) == "pt-BR");
        CHECK(resolveStartupLanguage(std::nullopt, UiPrefs{}, std::vector<std::string>{"pt-PT"}) == "pt-BR");
        CHECK(resolveStartupLanguage("xx", UiPrefs{}, kNoSystem) == "en");
    }
    onlySpanishPublished(); // sin catálogo en: la reserva final es es
    CHECK(resolveStartupLanguage("xx", UiPrefs{}, kNoSystem) == "es");
    CHECK(resolveStartupLanguage(std::nullopt, UiPrefs{}, std::vector<std::string>{"ja-JP"}) == "es");
}

TEST_CASE("ws295 d2 el idioma del sistema vale con guion o con guion bajo y en cualquier caja", "[ws295][i18n][prefs]")
{
    backlinedsp::testing::ScratchDir tmp("ws295-sistema");
    addUserLanguages(tmp.path(), {"en", "pt-BR"});
    for (const char* text : {"pt-BR", "pt_BR", "PT-br", "pt_br", "pt-PT", "pt_PT", "pt"})
        CHECK(resolveStartupLanguage(std::nullopt, UiPrefs{}, std::vector<std::string>{text}) == "pt-BR");
    for (const char* text : {"en-US", "en_US", "EN_gb"})
        CHECK(resolveStartupLanguage(std::nullopt, UiPrefs{}, std::vector<std::string>{text}) == "en");
    // Con sólo es publicado, el español del sistema («es-ES», «es_ES», «es_MX») resuelve a es.
    i18n::resetForTests();
    for (const char* text : {"es-ES", "es_ES", "es_MX", "ES"})
        CHECK(resolveStartupLanguage(std::nullopt, UiPrefs{}, std::vector<std::string>{text}) == "es");
}

TEST_CASE("ws295 d4 solo es esta publicado: sin peticion explicita todo arranca en es", "[ws295][i18n][prefs]")
{
    onlySpanishPublished();
    // WS-304 (excepción a X2 autorizada): `en` ya tiene catálogo incrustado pero sigue sin publicar (ADR-0019, E.3,
    // estado 1). La preferencia y el idioma del sistema no lo eligen; sólo una petición explícita (--lang=) lo acepta.
    UiPrefs pref;
    pref.language = "en";
    for (const char* sys : {"es-ES", "en-US", "fr_FR", "ja-JP"})
    {
        const std::vector<std::string> system = {sys};
        CHECK(resolveStartupLanguage(std::nullopt, UiPrefs{}, system) == "es");
        CHECK(resolveStartupLanguage(std::nullopt, pref, system) == "es");
        CHECK(resolveStartupLanguage("xx", pref, system) == "es"); // petición de un idioma sin catálogo: reserva
        CHECK(resolveStartupLanguage("en", pref, system) == "en"); // petición explícita de un catálogo sin publicar
    }
    CHECK(resolveStartupLanguage("qps-ploc", UiPrefs{}, kNoSystem) == "qps-ploc");
    CHECK(resolveStartupLanguage("QPS-PLOC", pref, kNoSystem) == "qps-ploc");
    // El pseudo-idioma nunca sale ni de la preferencia ni del idioma del sistema.
    pref.language = "qps-ploc";
    CHECK(resolveStartupLanguage(std::nullopt, pref, std::vector<std::string>{"qps-ploc"}) == "es");
    CHECK(resolveStartupLanguage(std::nullopt, UiPrefs{}, std::vector<std::string>{"qps-ploc"}) == "es");
}

TEST_CASE("ws295 d3 ui-prefs antiguo sin language carga igual y el idioma se guarda y se lee", "[ws295][prefs]")
{
    onlySpanishPublished();
    backlinedsp::testing::ScratchDir tmp("ws295-prefs");
    writeText(tmp.path() / "ui-prefs.json", R"({"version":1,"density":"touch","theme":"dark","thumbnails":false})");
    {
        UiPrefs old(tmp.path());
        REQUIRE(old.load());
        CHECK_FALSE(old.language.has_value());
        REQUIRE(old.density.has_value());
        CHECK(old.showThumbnails == false);
        CHECK(resolveStartupLanguage(std::nullopt, old, kNoSystem) == "es");

        old.language = "en";
        REQUIRE(old.save());
    }
    UiPrefs again(tmp.path());
    REQUIRE(again.load());
    REQUIRE(again.language.has_value());
    CHECK(*again.language == "en");
    CHECK(again.density.has_value()); // lo demás sigue ahí

    // Una clave `language` que no es texto o está vacía se ignora sin romper el resto.
    writeText(tmp.path() / "ui-prefs.json", R"({"version":1,"language":7,"density":"touch"})");
    UiPrefs bad(tmp.path());
    REQUIRE(bad.load());
    CHECK_FALSE(bad.language.has_value());
    CHECK(bad.density.has_value());
    writeText(tmp.path() / "ui-prefs.json", R"({"version":1,"language":""})");
    REQUIRE(bad.load());
    CHECK_FALSE(bad.language.has_value());
}

TEST_CASE("ws295 d4 ampliado: --lang acepta un idioma con catalogo sin publicar; preferencia y sistema no",
          "[ws295][i18n][prefs]")
{
    onlySpanishPublished();
    // «gl» con catálogo incrustado de una fuente de prueba pero sin estar en languages.json (no publicado).
    static const std::string kJson = R"({"zz295.x":"x"})";
    i18n::CatalogSource src;
    src.domain = "zz295";
    src.prefixes = {"zz295."};
    src.embeddedJson = [](std::string_view language) -> std::vector<std::string_view>
    {
        if (language == "gl")
            return {std::string_view(kJson)};
        return {};
    };
    i18n::addSource(std::move(src));

    UiPrefs pref;
    pref.language = "gl";
    const std::vector<std::string> system = {"gl-ES"};
    CHECK(resolveStartupLanguage("gl", UiPrefs{}, kNoSystem) == "gl");      // explícito: sí
    CHECK(resolveStartupLanguage("GL_es", UiPrefs{}, kNoSystem) == "es");   // sin catálogo de gl-ES: reserva
    CHECK(resolveStartupLanguage(std::nullopt, pref, kNoSystem) == "es");   // preferencia: no publicado
    CHECK(resolveStartupLanguage(std::nullopt, UiPrefs{}, system) == "es"); // sistema: no
    CHECK(resolveStartupLanguage("fr", UiPrefs{}, kNoSystem) == "es");      // sin catálogo: reserva
    CHECK(i18n::language() == "es");
}

TEST_CASE("ws295 c2 un idioma de la carpeta de usuario cuenta para la preferencia y el sistema", "[ws295][i18n][prefs]")
{
    backlinedsp::testing::ScratchDir tmp("ws295-usuario");
    addUserLanguages(tmp.path(), {"xx"});
    UiPrefs pref;
    pref.language = "xx";
    CHECK(resolveStartupLanguage(std::nullopt, pref, kNoSystem) == "xx");
    CHECK(resolveStartupLanguage(std::nullopt, UiPrefs{}, std::vector<std::string>{"xx-YY"}) == "xx");
    CHECK(resolveStartupLanguage("xx", UiPrefs{}, kNoSystem) == "xx");
}

TEST_CASE("ws295 c2 qps-ploc nunca se elige por la preferencia ni por el sistema", "[ws295][i18n][prefs]")
{
    onlySpanishPublished();
    UiPrefs pref;
    pref.language = "qps-ploc";
    const std::vector<std::string> system = {"qps-ploc", "qps"};
    // Sin su catalogo.
    CHECK(resolveStartupLanguage(std::nullopt, pref, system) == "es");
    CHECK(resolveStartupLanguage(std::nullopt, UiPrefs{}, system) == "es");
    // Con qps-ploc.json en la carpeta de usuario.
    backlinedsp::testing::ScratchDir tmp("ws295-ploc-usuario");
    addUserLanguages(tmp.path(), {"qps-ploc", "en"});
    CHECK(resolveStartupLanguage(std::nullopt, pref, system) == "en");
    CHECK(resolveStartupLanguage(std::nullopt, UiPrefs{}, system) == "en");
    CHECK(resolveStartupLanguage(std::nullopt, pref, kNoSystem) == "en");
    // Pedido de forma explicita, si.
    CHECK(resolveStartupLanguage("qps-ploc", UiPrefs{}, kNoSystem) == "qps-ploc");
}
