// WS-110: el motor relanzado conserva el token. Opción EngineOptions::token (32 hex), BACKLINEDSP_ENGINE_TOKEN leída
// y limpiada por applyLaunch(), engine.json con la llave dada y relanzamiento con el mismo token e instanceId nuevo.
// Nombres de TEST_CASE en ASCII (ctest/Windows).

#include "../protocol/Ws025Support.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp;
using namespace backlinedsp::testing;

namespace
{
constexpr const char* kGivenToken = "00112233445566778899aabbccddeeff";

bool isHex32(const std::string& text)
{
    return text.size() == 32 && text.find_first_not_of("0123456789abcdef") == std::string::npos;
}
} // namespace

TEST_CASE("Ws110 engine with a given token starts with it and publishes it in engine.json", "[ws110][engine]")
{
    TestEngine engine(routingSession(), [](EngineOptions& options) { options.token = kGivenToken; });
    REQUIRE(engine.discovery.has_value());
    CHECK(engine.discovery->token == kGivenToken);
    CHECK(engine.client.isOpen()); // el cliente de TestEngine conectó con el token leído de engine.json
}

TEST_CASE("Ws110 engine rejects a malformed token and generates a new one", "[ws110][engine]")
{
    for (const std::string bad : {"corto", "00112233445566778899AABBCCDDEEFF", "zz112233445566778899aabbccddeeff",
                                  "00112233445566778899aabbccddeeff00"})
    {
        TestEngine engine(routingSession(), [&](EngineOptions& options) { options.token = bad; });
        REQUIRE(engine.discovery.has_value());
        CHECK(engine.discovery->token != bad);
        CHECK(isHex32(engine.discovery->token));
    }
}

TEST_CASE("Ws110 engine without a token keeps generating a fresh one", "[ws110][engine]")
{
    std::string first;
    {
        TestEngine engine(routingSession());
        first = engine.discovery->token;
        CHECK(isHex32(first));
    }
    TestEngine second(routingSession());
    CHECK(isHex32(second.discovery->token));
    CHECK(second.discovery->token != first);
}

TEST_CASE("Ws110 relaunched engine keeps the token but gets a new instanceId", "[ws110][engine]")
{
    std::string token;
    std::string instanceId;
    {
        TestEngine first(routingSession());
        token = first.discovery->token;
        instanceId = first.discovery->instanceId;
    }
    TestEngine relaunched(routingSession(), [&](EngineOptions& options) { options.token = token; });
    CHECK(relaunched.discovery->token == token);
    CHECK(relaunched.discovery->instanceId != instanceId);
    CHECK_FALSE(relaunched.discovery->instanceId.empty());

    // Una tablet emparejada con el motor anterior entra con la misma llave.
    EngineClient tablet;
    EngineClient::Options options;
    options.port = relaunched.started.port;
    options.token = token;
    options.kind = ClientKind::Remote;
    options.name = "Tablet emparejada";
    CHECK(tablet.connect(options));
}

TEST_CASE("Ws110 relaunched engine still rejects a wrong token", "[ws110][engine]")
{
    TestEngine engine(routingSession(), [](EngineOptions& options) { options.token = kGivenToken; });
    EngineClient intruder;
    EngineClient::Options options;
    options.port = engine.started.port;
    options.token = "ffeeddccbbaa99887766554433221100";
    options.kind = ClientKind::Remote;
    CHECK_FALSE(intruder.connect(options));
    REQUIRE(intruder.lastError().has_value());
    CHECK(std::string(toString(intruder.lastError()->code)) == "auth.invalidToken");
}

TEST_CASE("Ws110 applyLaunch reads the token from the environment and clears it", "[ws110][launch]")
{
    setEnv("BACKLINEDSP_ENGINE_TOKEN", kGivenToken);
    EngineLaunch launch;
    launch.role = EngineRole::Engine;
    EngineOptions options;
    applyLaunch(launch, options);
    CHECK(options.token == kGivenToken);
    CHECK(getEnv("BACKLINEDSP_ENGINE_TOKEN").empty()); // el motor no deja la llave en su entorno

    EngineOptions untouched;
    applyLaunch(launch, untouched);
    CHECK(untouched.token.empty());
}

TEST_CASE("Ws110 the token is never a command line option", "[ws110][launch]")
{
    const std::vector<std::string> args{"--engine", std::string("--token=") + kGivenToken};
    const auto launch = parseEngineLaunch(args);
    REQUIRE(launch.has_value());
    EngineOptions options;
    applyLaunch(*launch, options);
    CHECK(options.token.empty());
}
