// WS-295 (d): `--lang=` de la línea de comandos de la app y el mecanismo de idioma de los arneses de captura
// (BACKLINEDSP_TEST_LANG). Sin ventanas. Nombres de TEST_CASE sólo ASCII.
#include "CaptureLanguage.h"
#include "TestTmp.h"
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/i18n/detail/Testing.h"
#include "backlinedsp/ui/AppRoot.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace i18n = backlinedsp::i18n;
using namespace backlinedsp::ui;

TEST_CASE("ws295 d1 --lang= se lee de la linea de comandos y sin el no hay idioma pedido", "[ws295][i18n]")
{
    const auto none = appRootOptionsFromCommandLine("--density=touch", "BacklineDSP Free", "0.1.0");
    CHECK_FALSE(none.language.has_value());

    const auto en = appRootOptionsFromCommandLine("--lang=en --theme=dark", "BacklineDSP Free", "0.1.0");
    REQUIRE(en.language.has_value());
    CHECK(*en.language == "en");

    const auto ploc = appRootOptionsFromCommandLine("--lang=qps-ploc", "BacklineDSP Free", "0.1.0");
    REQUIRE(ploc.language.has_value());
    CHECK(*ploc.language == "qps-ploc");

    const auto empty = appRootOptionsFromCommandLine("--lang=", "BacklineDSP Free", "0.1.0");
    CHECK_FALSE(empty.language.has_value());
}

TEST_CASE("ws295 d6 el idioma de los arneses de captura: vacio no cambia nada, qps-ploc se aplica", "[ws295][i18n]")
{
    CHECK(backlinedsp::ui::capture_lang::applyCaptureLanguageValue("") == "es");
    CHECK(i18n::language() == "es");
    // Un código sin catálogo se avisa y se queda el idioma anterior.
    CHECK(backlinedsp::ui::capture_lang::applyCaptureLanguageValue("xx") == "es");
    CHECK(backlinedsp::ui::capture_lang::applyCaptureLanguageValue("qps-ploc") == "qps-ploc");
    CHECK(i18n::language() == "qps-ploc");
}

TEST_CASE("ws295 c2 --lang raros no rompen y resuelven por la reserva", "[ws295][i18n]")
{
    backlinedsp::testing::ScratchDir tmp("ws295-lang-raro");
    // Con catálogo en: --lang=EN-us resuelve a en; los raros caen a en. Sin catálogo en caen a es.
    for (const bool withEn : {false, true})
    {
        i18n::resetForTests();
        // WS-344: el inglés ya está publicado; este caso fija la reserva con SÓLO el español publicado y, con `withEn`,
        // el inglés llega de la carpeta de usuario.
        i18n::detail::setEmbeddedLanguagesForTests(
            R"({"es":{"decimal":",","listAnd":"y","name":"Español","official":true,"plural":"es","spaceBeforePercent":true}})");
        if (withEn)
        {
            const auto file = tmp.path() / "app" / "en.json";
            std::filesystem::create_directories(file.parent_path());
            std::ofstream(file, std::ios::binary) << R"({"app.rack.channel.remove":"x"})";
            i18n::setUserDirectory(tmp.path());
        }
        const std::string expected = withEn ? "en" : "es";
        const UiPrefs none;
        for (const char* line : {"--lang=../x", "--lang=", "--lang=EN-us", "--lang=a/b\\c", "--lang=%%%"})
        {
            const auto options = appRootOptionsFromCommandLine(line, "BacklineDSP Free", "0.1.0");
            std::optional<std::string_view> asked;
            if (options.language)
                asked = std::string_view(*options.language);
            const auto resolved = resolveStartupLanguage(asked, none, std::vector<std::string>{});
            CHECK(resolved == expected);
        }
    }
}
