// WS-265 (h3): espacios de nombres reservados para los ids de modulo. El primer segmento de un id no puede ser un
// espacio de nombres de ordenes, avisos o codigos de error de core (`license`, `limit`, `data`, `module`,
// `protocol`...). Un motor real sin audio con modulos sin ordenes (TestPlainModule) y un cliente por el protocolo. Las
// carpetas de datos viven en `build/tmp-ws-265h3/`. Nombres de TEST_CASE en ASCII; sin audio, sin plugins.

#include "../protocol/Ws025Support.h"
#include "Ws260TestModule.h"
#include "backlinedsp/edition/EngineExtension.h"
#include "protocol/Env.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <set>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::testing;
namespace fs = std::filesystem;

namespace
{
/// Carpeta de datos propia del caso, dentro de `build/tmp-ws-265h3/`; BACKLINEDSP_DATA_DIR apunta a ella mientras viva.
class Scratch
{
public:
    Scratch()
    {
        static std::atomic<int> counter{0};
        path = fs::path(BACKLINEDSP_TEST_SCRATCH_265H3) /
               ("c-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
                std::to_string(counter++));
        fs::create_directories(path);
        previous_ = getEnv("BACKLINEDSP_DATA_DIR");
        setEnv("BACKLINEDSP_DATA_DIR", path.string());
    }

    ~Scratch()
    {
        if (previous_.empty())
            unsetEnv("BACKLINEDSP_DATA_DIR");
        else
            setEnv("BACKLINEDSP_DATA_DIR", previous_);
        std::error_code ec;
        fs::remove_all(path, ec); // la creo yo, dentro de build/tmp-ws-265h3/
    }

    Scratch(const Scratch&) = delete;
    Scratch& operator=(const Scratch&) = delete;

    fs::path path;

private:
    std::string previous_;
};

/// Motor real sin audio con un modulo sin ordenes por cada id y un cliente local conectado.
class IdsEngine
{
public:
    explicit IdsEngine(std::vector<std::string> ids)
    {
        const auto file = scratch.path / "ws265h3.backline";
        REQUIRE(saveSessionFile(file, routingSession(), false).ok);
        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = file;
        options.firstPort = testPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.recoverAutosave = false;
        options.reopenLastSession = false;
        options.autosave = false;
        options.audio = EngineAudioMode::Off;
        options.limits = EditionLimits{};
        options.modules = [ids = std::move(ids)]
        {
            std::vector<std::unique_ptr<EngineModule>> modules;
            for (const auto& id : ids)
                modules.push_back(std::make_unique<TestPlainModule>(id));
            return modules;
        };
        engine = createEngine(options);
        started = engine->start();
        REQUIRE(started.ok);
        pumper = std::make_unique<PumpThread>([this] { engine->pump(); });
        const auto discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());
        EngineClient::Options clientOptions;
        clientOptions.port = started.port;
        clientOptions.token = discovery->token;
        clientOptions.kind = ClientKind::Cli;
        REQUIRE(client.connect(clientOptions));
    }

    ~IdsEngine()
    {
        client.close();
        pumper.reset();
        engine->stop();
    }

    IdsEngine(const IdsEngine&) = delete;
    IdsEngine& operator=(const IdsEngine&) = delete;

    const std::vector<std::string>& welcomeModules() const
    {
        REQUIRE(client.welcome().has_value());
        return client.welcome()->modules;
    }

    /// Ids que el informe de diagnostico da como no disponibles (el `message` lleva «<id>»).
    std::string unavailableReport()
    {
        const auto id = client.sendCommand(Command{DiagnosticsReport{"json", true}});
        const auto result = client.waitForResult(id);
        REQUIRE(result.has_value());
        REQUIRE(result->ok);
        const auto report = json::parse(json::parse(result->data)["text"].get<std::string>());
        std::string text;
        for (const auto& notice : report["notices"])
            if (notice["code"] == "engine.moduleUnavailable")
                text += notice["message"].get<std::string>() + "\n" + notice["reason"].get<std::string>() + "\n";
        return text;
    }

    Scratch scratch;
    std::unique_ptr<Engine> engine;
    EngineStartResult started;
    std::unique_ptr<PumpThread> pumper;
    EngineClient client;
};

bool contains(const std::vector<std::string>& list, const std::string& value)
{
    return std::find(list.begin(), list.end(), value) != list.end();
}

/// ¿Es `text` un segmento valido de id de modulo (`[a-z][a-z0-9]*`)?
bool isModuleSegment(std::string_view text)
{
    if (text.empty() || text.front() < 'a' || text.front() > 'z')
        return false;
    return std::all_of(text.begin(), text.end(),
                       [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); });
}
} // namespace

TEST_CASE("ws265h3 reserved module namespaces", "[ws265h3]")
{
    const std::vector<std::string> reserved = {"license.x", "limit.x",      "data.x",     "module.x", "protocol.x",
                                               "auth.x",    "connection.x", "internal.x", "solo.x",   "thumbnail.x"};
    const std::vector<std::string> allowed = {"test.license", "test.probe", "testpro.gate"};
    auto ids = reserved;
    ids.insert(ids.end(), allowed.begin(), allowed.end());
    IdsEngine e(ids);

    const auto& started = e.welcomeModules();
    for (const auto& id : reserved)
    {
        INFO(id);
        CHECK_FALSE(contains(started, id));
    }
    for (const auto& id : allowed)
    {
        INFO(id);
        CHECK(contains(started, id));
    }
    const auto report = e.unavailableReport();
    for (const auto& id : reserved)
    {
        INFO(id);
        CHECK(report.find("«" + id + "»") != std::string::npos);
    }
    CHECK(report.find("el id usa un espacio de nombres de core") != std::string::npos);
}

TEST_CASE("ws265h3 error code prefixes are reserved", "[ws265h3]")
{
    // Todo prefijo de kErrorCodeNames que seria un segmento de id valido debe estar reservado: asi un codigo nuevo de
    // core queda cubierto sin tocar la lista.
    std::set<std::string> prefixes;
    for (const auto name : kErrorCodeNames)
    {
        const auto dot = name.find('.');
        const auto prefix = name.substr(0, dot);
        if (isModuleSegment(prefix))
            prefixes.insert(std::string(prefix));
    }
    REQUIRE_FALSE(prefixes.empty());
    std::vector<std::string> ids;
    for (const auto& prefix : prefixes)
        ids.push_back(prefix + ".x");
    IdsEngine e(ids);
    const auto& started = e.welcomeModules();
    for (const auto& prefix : prefixes)
    {
        INFO(prefix);
        CHECK_FALSE(contains(started, prefix + ".x"));
    }
    CHECK(started.empty());
}
