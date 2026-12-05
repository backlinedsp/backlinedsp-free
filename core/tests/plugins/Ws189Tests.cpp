// WS-189: cargar el catálogo local y la lista negra nunca lanza, no escribe en los archivos del usuario y avisa.
// Carpetas temporales siempre; no se llama a scanner.start ni se escanea nada. Nombres de TEST_CASE en ASCII.

#include "../protocol/ProtocolTestSupport.h"
#include "plugins/PluginCatalogImpl.h"
#include "protocol/EngineClient.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <fstream>
#include <sstream>

using namespace backlinedsp;
using namespace backlinedsp::scan_detail;
namespace fs = std::filesystem;
using json = nlohmann::json;

namespace
{
const std::string kKey(64, 'a');

std::string readAll(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

void writeAll(const fs::path& file, const std::string& text)
{
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary | std::ios::trunc) << text;
}

/// Escribe catalog.json firmado con la clave de la carpeta temporal (la que leerá installKey()).
void writeSignedCatalog(const fs::path& dir, int version, const json& entries)
{
    writeAll(dir / "catalog.key", kKey);
    const json signed_{{"version", version}, {"entries", entries}};
    json document = signed_;
    document["signature"] = hmacSha256Hex(kKey, signed_.dump(-1, ' ', false, json::error_handler_t::replace));
    writeAll(dir / "catalog.json", document.dump());
}

json goodEntry(const std::string& path)
{
    return {{"path", path}, {"size", 10}, {"mtime", 20}, {"descriptions", json::array()}};
}

struct TempDir
{
    testing::DataDirGuard guard; // también apunta BACKLINEDSP_DATA_DIR a una carpeta temporal
    fs::path dir = guard.path / "plugins";
};
} // namespace

TEST_CASE("ws189 catalogo vacio, truncado o no JSON: load no lanza y deja el archivo intacto", "[ws189]")
{
    TempDir tmp;
    for (const std::string text :
         {std::string{}, std::string("{\"version\":2,\"entries\":[{\"pa"), std::string("hola")})
    {
        writeAll(tmp.dir / "catalog.json", text);
        CatalogImpl catalog(tmp.dir);
        bool result = true;
        REQUIRE_NOTHROW(result = catalog.load());
        CHECK_FALSE(result);
        CHECK(catalog.all().empty());
        CHECK_FALSE(catalog.loadWarnings().empty());
        CHECK(readAll(tmp.dir / "catalog.json") == text);
    }
}

TEST_CASE("ws189 catalogo con version cadena o entries no lista se trata como cache invalida", "[ws189]")
{
    TempDir tmp;
    const std::string badVersion = R"({"version":"2","entries":[],"signature":"x"})";
    const std::string badEntries = R"({"version":2,"entries":{"a":1},"signature":"x"})";
    for (const auto& text : {badVersion, badEntries})
    {
        writeAll(tmp.dir / "catalog.json", text);
        CatalogImpl catalog(tmp.dir);
        bool result = true;
        REQUIRE_NOTHROW(result = catalog.load());
        CHECK_FALSE(result);
        CHECK(catalog.all().empty());
        CHECK_FALSE(catalog.loadWarnings().empty());
        CHECK(readAll(tmp.dir / "catalog.json") == text);
    }
}

TEST_CASE("ws189 catalogo firmado con size cadena: se salta la entrada y se cargan las demas", "[ws189]")
{
    TempDir tmp;
    json bad = goodEntry("C:/plugins/malo.vst3");
    bad["size"] = "grande";
    json badMtime = goodEntry("C:/plugins/malo2.vst3");
    badMtime["mtime"] = 1.5;
    writeSignedCatalog(tmp.dir, 2, json::array({bad, goodEntry("C:/plugins/bueno.vst3"), badMtime}));
    const auto before = readAll(tmp.dir / "catalog.json");

    CatalogImpl catalog(tmp.dir);
    bool result = false;
    REQUIRE_NOTHROW(result = catalog.load());
    CHECK(result);
    const auto snapshot = catalog.cacheSnapshot();
    CHECK(snapshot.size() == 1);
    CHECK(snapshot.count(pathKey(fs::path("C:/plugins/bueno.vst3"))) == 1);
    CHECK_FALSE(catalog.loadWarnings().empty());
    CHECK(readAll(tmp.dir / "catalog.json") == before);
}

TEST_CASE("ws189 catalogo valido se sigue cargando sin avisos", "[ws189]")
{
    TempDir tmp;
    writeSignedCatalog(tmp.dir, 2, json::array({goodEntry("C:/plugins/a.vst3"), goodEntry("C:/plugins/b.vst3")}));
    CatalogImpl catalog(tmp.dir);
    REQUIRE(catalog.load());
    CHECK(catalog.cacheSnapshot().size() == 2);
    CHECK(catalog.loadWarnings().empty());
}

TEST_CASE("ws189 lista negra con reason o when numericos: se salta la entrada, no lanza", "[ws189]")
{
    TempDir tmp;
    const json entries =
        json::array({{{"path", "C:/p/a.vst3"}, {"reason", 7}, {"when", "2026-11-14T00:00:00Z"}},
                     {{"path", "C:/p/b.vst3"}, {"reason", "Crashed"}, {"when", 123}},
                     {{"path", "C:/p/c.vst3"}, {"reason", "Crashed"}, {"when", "2026-11-14T00:00:00Z"}}});
    const std::string text = json{{"version", 1}, {"entries", entries}}.dump();
    writeAll(tmp.dir / "blacklist.json", text);

    CatalogImpl catalog(tmp.dir);
    REQUIRE_NOTHROW(catalog.load());
    const auto listed = catalog.blacklisted();
    REQUIRE(listed.size() == 1);
    CHECK(listed[0].reason == "crashed");
    CHECK_FALSE(catalog.loadWarnings().empty());
    CHECK(readAll(tmp.dir / "blacklist.json") == text);
}

TEST_CASE("ws189 lista negra no JSON o con entries de otro tipo: se ignora", "[ws189]")
{
    TempDir tmp;
    for (const std::string text : {std::string{}, std::string("{\"entries\":3}"), std::string("[1,2")})
    {
        writeAll(tmp.dir / "blacklist.json", text);
        CatalogImpl catalog(tmp.dir);
        REQUIRE_NOTHROW(catalog.load());
        CHECK(catalog.blacklisted().empty());
        CHECK(readAll(tmp.dir / "blacklist.json") == text);
    }
}

TEST_CASE("ws189 el motor arranca con catalogo y lista negra danados y no toca los archivos", "[ws189]")
{
    testing::DataDirGuard dataDir;
    const auto pluginsDir = dataDir.path / "plugins";
    const std::string catalogText = R"({"version":"dos","entries":[{"path":5}],"signature":false})";
    const std::string blacklistText = R"({"version":1,"entries":[{"path":"C:/p/a.vst3","reason":42,"when":[1,2]}]})";
    writeAll(pluginsDir / "catalog.json", catalogText);
    writeAll(pluginsDir / "blacklist.json", blacklistText);

    EngineOptions options;
    options.product = "BacklineDSP Test";
    options.appVersion = "0.0.1";
    options.sessionFile = fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline";
    options.firstPort = testing::testPort();
    options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
    options.recoverAutosave = false;
    options.autosave = false;
    auto engine = createEngine(options); // audio = Off por defecto: sin dispositivo; no se llama a scanner.start
    EngineStartResult started;
    REQUIRE_NOTHROW(started = engine->start());
    CHECK(started.ok);
    engine->stop();

    CHECK(readAll(pluginsDir / "catalog.json") == catalogText);
    CHECK(readAll(pluginsDir / "blacklist.json") == blacklistText);
}
