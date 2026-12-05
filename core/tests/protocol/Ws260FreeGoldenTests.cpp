// WS-260 (e1): prueba de caracterizacion de la Free. Un motor real sin modulos (`audio = Off`, sin autoguardado ni
// recuperacion) y un cliente que conecta: el `welcome` y el `state.full` normalizados se comparan con
// `fixtures/ws260/free-golden.json`, que se grabo sobre el arbol SIN cambios de WS-260 (commit anotado en el reporte).
// Garantiza que el enchufe de modulos no cambia ni el cable ni el estado de la Free. Nombres de TEST_CASE en ASCII.
//
// Grabar (sólo sobre un arbol sin cambios de produccion): BACKLINEDSP_WS260_RECORD=1. El modo grabacion escribe el
// archivo y FALLA a proposito: nunca pasa en verde grabando.
//
// Lo que depende de la maquina, del puerto o del momento se sustituye por "<norm>":
//   - claves: instanceId, clientId, clients, port, addresses, roots, recent, token, pid, savedAt, modifiedAt,
//     lastModified, createdAt, time, timestamp, clockMs, uptimeMs;
//   - cualquier cadena que sea una ruta absoluta (letra de unidad + ":" o empiece por "/") o contenga la carpeta de
//     datos del test.

#include "ProtocolTestSupport.h"
#include "backlinedsp/protocol/Codec.h"
#include "backlinedsp/session/SessionIo.h"
#include "protocol/EngineClient.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <cctype>
#include <fstream>
#include <set>
#include <sstream>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using json = nlohmann::json;
namespace fs = std::filesystem;

namespace
{
const std::set<std::string>& normalizedKeys()
{
    static const std::set<std::string> keys = {
        "instanceId", "clientId",   "clients",      "port",      "addresses", "roots",     "recent",  "token",   "pid",
        "savedAt",    "modifiedAt", "lastModified", "createdAt", "time",      "timestamp", "clockMs", "uptimeMs"};
    return keys;
}

bool looksLikePath(const std::string& text, const std::string& dataDir)
{
    if (!dataDir.empty() && text.find(dataDir) != std::string::npos)
        return true;
    if (text.size() >= 3 && std::isalpha(static_cast<unsigned char>(text[0])) && text[1] == ':' &&
        (text[2] == '\\' || text[2] == '/'))
        return true;
    return !text.empty() && text[0] == '/';
}

void normalize(json& value, const std::string& dataDir)
{
    if (value.is_object())
    {
        for (auto& [key, child] : value.items())
        {
            if (normalizedKeys().count(key) != 0)
                child = "<norm>";
            else
                normalize(child, dataDir);
        }
    }
    else if (value.is_array())
    {
        for (auto& child : value)
            normalize(child, dataDir);
    }
    else if (value.is_string() && looksLikePath(value.get<std::string>(), dataDir))
    {
        value = "<norm>";
    }
}

/// Carpeta de datos propia dentro de build/ (nunca %TEMP%).
fs::path goldenDataDir()
{
    const auto dir = fs::path(BACKLINEDSP_TEST_SCRATCH_260) / "golden-data";
    std::error_code ec;
    fs::remove_all(dir, ec); // la creo yo en este mismo test: dentro de build/tmp-ws-260/
    fs::create_directories(dir);
    return dir;
}
} // namespace

TEST_CASE("ws260 free golden", "[ws260][golden]")
{
    const auto dataDir = goldenDataDir();
    const auto previous = getEnv("BACKLINEDSP_DATA_DIR");
    setEnv("BACKLINEDSP_DATA_DIR", dataDir.string());

    json captured;
    {
        EngineOptions options;
        options.product = "BacklineDSP Golden";
        options.appVersion = "0.0.0-golden";
        options.sessionFile = fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline";
        options.firstPort = testPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.audio = EngineAudioMode::Off;
        options.autosave = false;
        options.recoverAutosave = false;
        options.reopenLastSession = false;
        options.limits = EditionLimits{};
        auto engine = createEngine(options);
        const auto started = engine->start();
        REQUIRE(started.ok);
        {
            PumpThread pumper([&] { engine->pump(); });
            const auto discovery = readDiscoveryFile();
            REQUIRE(discovery.has_value());

            EngineClient::Options clientOptions;
            clientOptions.port = started.port;
            clientOptions.token = discovery->token;
            EngineClient client;
            REQUIRE(client.connect(clientOptions));
            REQUIRE(client.welcome().has_value());
            REQUIRE(client.lastStateFull().has_value());

            captured["welcome"] = json::parse(serialize(ServerMessage{*client.welcome()}));
            captured["state.full"] = json::parse(serialize(ServerMessage{*client.lastStateFull()}));
            client.close();
        }
        engine->stop();
    }
    if (previous.empty())
        unsetEnv("BACKLINEDSP_DATA_DIR");
    else
        setEnv("BACKLINEDSP_DATA_DIR", previous);

    normalize(captured, dataDir.string());
    const auto text = captured.dump(2) + "\n";
    const auto golden = fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "ws260" / "free-golden.json";

    if (!getEnv("BACKLINEDSP_WS260_RECORD").empty())
    {
        fs::create_directories(golden.parent_path());
        std::ofstream out(golden, std::ios::binary);
        out << text;
        out.close();
        FAIL("modo grabacion: escrito " << golden.string() << "; ejecutar de nuevo sin BACKLINEDSP_WS260_RECORD");
    }

    std::ifstream in(golden, std::ios::binary);
    REQUIRE(in.good());
    std::ostringstream expectedText;
    expectedText << in.rdbuf();
    const auto expected = json::parse(expectedText.str());
    CHECK(captured == expected);
    if (captured != expected)
        INFO("obtenido:\n" << text);
    CHECK(text == expectedText.str());
}
