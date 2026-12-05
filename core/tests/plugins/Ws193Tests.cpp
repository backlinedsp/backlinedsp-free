// WS-193: un catalogo, una lista negra o prefs.json danados no se sobrescriben sin dejar una copia `.damaged-<fecha>`
// y un aviso; engine.json con puertos imposibles se trata como invalido. Carpetas temporales siempre; no se llama a
// scanner.start ni se escanea nada real (los tests del escaner con hijo falso estan en ScannerTests.cpp).
// Nombres de TEST_CASE en ASCII.

#include "../protocol/Ws025Support.h"
#include "plugins/PluginCatalogImpl.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <chrono>
#include <fstream>
#include <sstream>
#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::scan_detail;
namespace fs = std::filesystem;
using json = nlohmann::json;

namespace
{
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

/// Copias `<name>.damaged-AAAAMMDD-HHMMSS[-n]` que hay junto a `name`.
std::vector<fs::path> damagedCopies(const fs::path& dir, const std::string& name)
{
    std::vector<fs::path> result;
    for (const auto& entry : fs::directory_iterator(dir))
        if (entry.path().filename().string().rfind(name + ".damaged-", 0) == 0)
            result.push_back(entry.path());
    return result;
}

/// El sufijo es `.damaged-` + 8 cifras + `-` + 6 cifras.
bool hasStampFormat(const fs::path& copy, const std::string& name)
{
    const auto text = copy.filename().string();
    const auto prefix = name + ".damaged-";
    if (text.size() < prefix.size() + 15)
        return false;
    const auto stamp = text.substr(prefix.size(), 15);
    for (std::size_t i = 0; i < stamp.size(); ++i)
        if (i == 8 ? stamp[i] != '-' : !std::isdigit(static_cast<unsigned char>(stamp[i])))
            return false;
    return true;
}

template <typename Predicate> bool waitFor(Predicate predicate)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::chrono::steady_clock::now() < deadline)
    {
        if (predicate())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return predicate();
}

bool hasWarningAbout(const CatalogImpl& catalog, const std::string& text)
{
    for (const auto& warning : catalog.loadWarnings())
        if (warning.find(text) != std::string::npos && warning.find("copia") != std::string::npos)
            return true;
    return false;
}
} // namespace

// --- B: catalogo y lista negra ---

TEST_CASE("ws193 catalogo danado: la primera escritura deja una copia con los bytes originales y avisa", "[ws193]")
{
    testing::DataDirGuard guard;
    const auto dir = guard.path / "plugins";
    const std::string damaged = "{\"version\":2,\"entries\":[{\"pa";
    writeAll(dir / "catalog.json", damaged);

    CatalogImpl catalog(dir);
    REQUIRE_FALSE(catalog.load());
    CHECK(damagedCopies(dir, "catalog.json").empty()); // cargar no copia ni escribe
    REQUIRE(catalog.save());

    const auto copies = damagedCopies(dir, "catalog.json");
    REQUIRE(copies.size() == 1);
    CHECK(hasStampFormat(copies[0], "catalog.json"));
    CHECK(readAll(copies[0]) == damaged);
    CHECK(hasWarningAbout(catalog, "catalog.json"));

    CatalogImpl again(dir);
    CHECK(again.load()); // el catalogo nuevo es valido
    CHECK(again.loadWarnings().empty());

    // Una sola copia por arranque: otro guardado no crea otra.
    REQUIRE(catalog.save());
    CHECK(damagedCopies(dir, "catalog.json").size() == 1);
}

TEST_CASE("ws193 catalogo sano o ausente: guardar no crea copias", "[ws193]")
{
    testing::DataDirGuard guard;
    const auto dir = guard.path / "plugins";
    {
        CatalogImpl catalog(dir); // ausente
        REQUIRE(catalog.load());
        REQUIRE(catalog.save());
    }
    {
        CatalogImpl catalog(dir); // sano
        REQUIRE(catalog.load());
        REQUIRE(catalog.save());
        REQUIRE(catalog.save());
    }
    CHECK(damagedCopies(dir, "catalog.json").empty());
    CHECK(damagedCopies(dir, "blacklist.json").empty());
}

TEST_CASE("ws193 lista negra danada: al guardarla se deja una copia y no se repite", "[ws193]")
{
    testing::DataDirGuard guard;
    const auto dir = guard.path / "plugins";
    const std::string damaged = "[1,2";
    writeAll(dir / "blacklist.json", damaged);

    CatalogImpl catalog(dir);
    REQUIRE(catalog.load());
    CHECK(damagedCopies(dir, "blacklist.json").empty());
    catalog.blacklist(fs::path("C:/p/a.vst3"), ScanFailure::Crashed);

    const auto copies = damagedCopies(dir, "blacklist.json");
    REQUIRE(copies.size() == 1);
    CHECK(hasStampFormat(copies[0], "blacklist.json"));
    CHECK(readAll(copies[0]) == damaged);
    CHECK(hasWarningAbout(catalog, "blacklist.json"));

    CatalogImpl again(dir);
    REQUIRE(again.load());
    CHECK(again.blacklisted().size() == 1);
    CHECK(again.loadWarnings().empty());

    catalog.blacklist(fs::path("C:/p/b.vst3"), ScanFailure::TimedOut);
    CHECK(damagedCopies(dir, "blacklist.json").size() == 1);
}

// --- C: engine.json ---

TEST_CASE("ws193 engine.json con puertos fuera de rango o de otro tipo es invalido", "[ws193]")
{
    testing::DataDirGuard guard;
    const auto write = [&](const std::string& port, const std::string& httpPort)
    {
        std::string text = R"({"pid": 1, "token": "0123456789abcdef0123456789abcdef", "port": )" + port;
        if (!httpPort.empty())
            text += R"(, "httpPort": )" + httpPort;
        text += "}";
        writeAll(guard.path / "engine.json", text);
    };

    write("9473", "9474");
    auto ok = readDiscoveryFile();
    REQUIRE(ok.has_value());
    CHECK(ok->port == 9473);
    CHECK(ok->httpPort == 9474);

    write("9473", ""); // httpPort ausente = igual al puerto
    REQUIRE(readDiscoveryFile().has_value());
    CHECK(readDiscoveryFile()->httpPort == 9473);

    write("1", "65535"); // limites validos
    CHECK(readDiscoveryFile().has_value());

    for (const std::string bad : {"0", "65536", "-1", "70000", "\"9473\"", "9473.5", "null", "true", "[9473]"})
    {
        INFO("port = " << bad);
        write(bad, "");
        CHECK_FALSE(readDiscoveryFile().has_value());
        INFO("httpPort = " << bad);
        write("9473", bad);
        CHECK_FALSE(readDiscoveryFile().has_value());
    }
}

// --- D: prefs.json ---

TEST_CASE("ws193 prefs.json que no es un objeto: network.set deja una copia antes de reescribirlo", "[ws193]")
{
    const std::string damaged = "[1,2";
    fs::path prefs;
    {
        testing::TestEngine engine(testing::routingSession(), {},
                                   [&](const fs::path& dataDir)
                                   {
                                       prefs = dataDir / "prefs.json";
                                       writeAll(prefs, damaged);
                                   });
        const auto dir = prefs.parent_path();
        CHECK(damagedCopies(dir, "prefs.json").empty()); // arrancar no toca el archivo

        // LAN sigue cerrada: sólo se persiste la preferencia, sin abrir ningún socket nuevo.
        CHECK(engine.call(NetworkSet{false}).ok);
        REQUIRE(waitFor([&] { return damagedCopies(dir, "prefs.json").size() == 1; }));
        const auto copies = damagedCopies(dir, "prefs.json");
        CHECK(hasStampFormat(copies[0], "prefs.json"));
        CHECK(readAll(copies[0]) == damaged);

        REQUIRE(waitFor([&] { return json::parse(readAll(prefs), nullptr, false).is_object(); }));
        CHECK(json::parse(readAll(prefs))["network"]["lan"] == false);

        // Ya es valido: otro cambio no crea otra copia.
        CHECK(engine.call(NetworkSet{false}).ok);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        CHECK(damagedCopies(dir, "prefs.json").size() == 1);
    }
}

TEST_CASE("ws193 prefs.json sano: network.set conserva sus claves y no crea copias", "[ws193]")
{
    fs::path prefs;
    testing::TestEngine engine(testing::routingSession(), {},
                               [&](const fs::path& dataDir)
                               {
                                   prefs = dataDir / "prefs.json";
                                   writeAll(prefs, R"({"otra": 7})");
                               });
    CHECK(engine.call(NetworkSet{false}).ok);
    REQUIRE(waitFor([&] { return json::parse(readAll(prefs), nullptr, false).contains("network"); }));
    const auto document = json::parse(readAll(prefs));
    CHECK(document["otra"] == 7);
    CHECK(damagedCopies(prefs.parent_path(), "prefs.json").empty());
}
