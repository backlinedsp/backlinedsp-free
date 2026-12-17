// WS-343 / WS-334 (fase 4ab): lector en C++ de la tabla de casos de `trJson` (core/tests/i18n/data/trjson-cases.json),
// la misma que leerá vitest en la ronda 4c. Los catálogos son de prueba (prefijo `tc.`), propios de la tabla. Es el
// ÚNICO test de idioma de la ronda: la tabla lleva filas en `en` (separador decimal y plantillas). Nombres de TEST_CASE
// en ASCII.
#include "backlinedsp/i18n/I18n.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace i18n = backlinedsp::i18n;
using json = nlohmann::json;

namespace
{
json readTable()
{
    std::ifstream file(std::filesystem::path(BACKLINEDSP_TEST_DATA_DIR) / "trjson-cases.json", std::ios::binary);
    REQUIRE(file.good());
    return json::parse(file);
}
} // namespace

TEST_CASE("ws343 trJson case table: every row gives the expected text in C++", "[i18n][ws343][ws334]")
{
    const json table = readTable();
    REQUIRE(table.at("version") == 1);
    const json& catalogs = table.at("catalogs");
    const std::string causePrefix = table.at("causePrefix").get<std::string>();

    i18n::resetForTests();
    i18n::CatalogSource source;
    source.domain = "test";
    source.prefixes = {"tc."};
    std::vector<std::string> docs; // dueño de los textos mientras viva la fuente
    for (const char* lang : {"es", "en"})
        docs.push_back(catalogs.at(lang).dump());
    source.embeddedJson = [docs](std::string_view language) -> std::vector<std::string_view>
    {
        if (language == "es")
            return {docs[0]};
        if (language == "en")
            return {docs[1]};
        return {};
    };
    i18n::addSource(std::move(source));

    std::size_t rows = 0;
    for (const auto& row : table.at("cases"))
    {
        const std::string id = row.at("id").get<std::string>();
        const std::string lang = row.at("lang").get<std::string>();
        INFO("caso " << id << " (" << lang << ")");
        REQUIRE(i18n::setLanguage(lang));
        CHECK(i18n::numberStyle().decimal == catalogs.at("languages").at(lang).at("decimal").get<std::string>());
        const auto text = i18n::trJson(row.at("key").get<std::string>(), row.at("args").dump(), causePrefix);
        if (row.at("expected").is_null())
            CHECK_FALSE(text.has_value());
        else
        {
            REQUIRE(text.has_value());
            CHECK(*text == row.at("expected").get<std::string>());
        }
        ++rows;
    }
    CHECK(rows >= 40);
    i18n::resetForTests();
}
