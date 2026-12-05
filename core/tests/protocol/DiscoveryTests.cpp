// Tests de engine.json y engine.lock (WS-017, ADR-0003 §c.1).

#include "ProtocolTestSupport.h"
#include "backlinedsp/engine/Engine.h"

#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <sstream>

using namespace backlinedsp;
namespace fs = std::filesystem;

TEST_CASE("Discovery: engine.json is written and read back", "[protocol][discovery]")
{
    testing::DataDirGuard dir;
    CHECK_FALSE(readDiscoveryFile().has_value());

    EngineDiscoveryInfo info;
    info.pid = 4242;
    info.port = 9473;
    info.httpPort = 9473;
    info.token = "0123456789abcdef0123456789abcdef";
    info.instanceId = "7c1e4a52-5b0e-4f7e-9d6b-2f1d3c4b5a69";
    REQUIRE(writeDiscoveryFile(info));
    CHECK(fs::exists(dir.path / "engine.json"));
    CHECK(userDataDirectory() == dir.path);

    const auto back = readDiscoveryFile();
    REQUIRE(back.has_value());
    CHECK(back->pid == 4242);
    CHECK(back->port == 9473);
    CHECK(back->httpPort == 9473);
    CHECK(back->token == info.token);
    CHECK(back->instanceId == info.instanceId);
    CHECK(back->protocolVersion == kProtocolVersion);

    // Reescribir lo reemplaza entero.
    info.port = 9475;
    REQUIRE(writeDiscoveryFile(info));
    CHECK(readDiscoveryFile()->port == 9475);
}

TEST_CASE("Discovery: a corrupt engine.json reads as absent", "[protocol][discovery]")
{
    testing::DataDirGuard dir;
    {
        std::ofstream file(dir.path / "engine.json");
        file << "{ esto no es json";
    }
    CHECK_FALSE(readDiscoveryFile().has_value());
    {
        std::ofstream file(dir.path / "engine.json");
        file << R"({"pid": 1})"; // faltan port y token
    }
    CHECK_FALSE(readDiscoveryFile().has_value());
}

TEST_CASE("Discovery: engine.lock is exclusive and released on destruction", "[protocol][discovery]")
{
    testing::DataDirGuard dir;
    CHECK_FALSE(isEngineLockHeld());

    auto first = tryAcquireEngineLock();
    REQUIRE(first != nullptr);
    CHECK(first->file().filename() == "engine.lock");
    CHECK(isEngineLockHeld());
    CHECK(tryAcquireEngineLock() == nullptr);

    first.reset();
    CHECK_FALSE(isEngineLockHeld());
    CHECK(tryAcquireEngineLock() != nullptr);
}

TEST_CASE("Launch: command line selects the engine role", "[protocol][launch]")
{
    const auto parse = [](std::vector<std::string> args) { return parseEngineLaunch(args); };

    CHECK_FALSE(parse({}).has_value());
    CHECK_FALSE(parse({"--ui-gallery"}).has_value());

    REQUIRE(parse({"--engine"}).has_value());
    CHECK(parse({"--engine"})->role == EngineRole::Engine);
    CHECK(parse({"--headless"})->role == EngineRole::Headless);
    CHECK(parse({"--headless", "--selftest"})->role == EngineRole::SelfTest);

    const auto launch = parse({"--headless", "--session=C:/shows/bar.wstage", "--port=9473"});
    REQUIRE(launch.has_value());
    CHECK(launch->sessionFile == fs::path("C:/shows/bar.wstage"));
    REQUIRE(launch->port.has_value());
    CHECK(*launch->port == 9473);

    EngineOptions options;
    applyLaunch(*launch, options);
    CHECK(options.firstPort == 9473);
    CHECK(options.lastPort >= options.firstPort);
    CHECK(options.sessionFile == fs::path("C:/shows/bar.wstage"));
}

TEST_CASE("Selftest: runs a throwaway engine, checks it and reports OK", "[engine][selftest]")
{
    EngineOptions options;
    options.firstPort = testing::testPort();
    options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
    std::ostringstream out;
    const auto code = runSelfTest(options, out);
    INFO(out.str());
    CHECK(code == 0);
    CHECK(out.str().rfind("OK", 0) == 0);
}
