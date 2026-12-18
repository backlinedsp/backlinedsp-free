// WS-348 (parte de clientes): el escritorio manda el nombre de la sesión nueva en el idioma de la interfaz y compone
// los avisos con «Canal N» como causa y la forma `many`. Motor REAL en proceso (audio simulado, puertos propios, sin
// ventanas). Lo del español es lo de siempre; UN test de idioma (inglés). Nombres de TEST_CASE sólo ASCII.

#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/EngineText.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <random>
#include <string>

namespace i18n = backlinedsp::i18n;
using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;

namespace
{
struct LanguageGuard
{
    LanguageGuard()
    {
        i18n::resetForTests();
    }
    ~LanguageGuard()
    {
        i18n::resetForTests();
    }
};

std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

struct Rig
{
    Rig()
        : engine(routingSession(),
                 [&](EngineOptions& options)
                 {
                     options.firstPort = nextPort();
                     options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
                     options.autosave = false;
                     options.audio = EngineAudioMode::Device;
                     options.audioEngineFactory = [] { return std::make_unique<audio_detail::SimulatedAudioEngine>(); };
                     options.role = EngineRole::Engine;
                     options.uiRelaunch = UiRelaunchMode::Off;
                 })
    {
        source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
        REQUIRE(waitFor([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }));
    }
    ~Rig()
    {
        source.disconnect();
    }

    template <typename Pred> bool waitFor(Pred done, std::chrono::milliseconds timeout = 15000ms)
    {
        return backlinedsp::testing::waitUntil(
                   done,
                   [&]
                   {
                       clock += 0.01;
                       source.update(clock);
                   },
                   timeout)
            .ok;
    }

    TestEngine engine;
    ProtocolRackSource source;
    double clock = 0.0;
};

std::string channelCause(int number)
{
    return R"({"code":"session.label.channel","args":{"number":)" + std::to_string(number) + "}}";
}

std::string part(int number)
{
    return R"({"code":"session.part.channelAmount","args":{"channel":)" + channelCause(number) +
           R"(,"amountDb":{"number":3,"decimals":1}}})";
}

std::string manyArgs(bool withTop)
{
    return R"({"form":"many","a":)" + part(1) + R"(,"b":)" + part(2) + R"(,"c":)" + part(3) + R"(,"count":2)" +
           (withTop ? R"(,"top":12)" : "") + "}";
}
} // namespace

TEST_CASE("ws348 es: a new session sent by the desktop in Spanish keeps Sin titulo", "[ws348][real]")
{
    LanguageGuard guard;
    Rig rig;
    REQUIRE(rig.source.newSession() == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showName == "Sin t\xC3\xADtulo"; }));
    CHECK(rig.source.state().sessionPath.empty());
    // y el nombre que sale en la cabecera es el del idioma (no el literal duplicado)
    CHECK(displaySessionName(rig.source.state().showName, rig.source.state().sessionPath) == "Sin t\xC3\xADtulo");
}

TEST_CASE("ws348 es: the notices with a Canal N cause and the many form compose in Spanish", "[ws348][compose]")
{
    LanguageGuard guard;
    const std::string other = "texto del motor";
    const auto retired = composeEngineText(EngineTextKind::Notice, "channel.chainOutGainRetired",
                                           R"({"channel":)" + channelCause(3) + "}", other);
    CHECK(retired != other);
    CHECK(retired.find("Canal 3") != std::string::npos);
    const auto many = composeEngineText(EngineTextKind::Notice, "session.chainOutGainRetired", manyArgs(false), other);
    CHECK(many != other);
    CHECK(many.find(" y 2 m\xC3\xA1s: ") != std::string::npos);
    CHECK(many.find("Canal 1 (3,0 dB), Canal 2 (3,0 dB), Canal 3 (3,0 dB)") != std::string::npos);
}

TEST_CASE("ws348 en: a new session from the English desktop is Untitled and the notices compose in English",
          "[ws348][i18n][real]")
{
    LanguageGuard guard;
    REQUIRE(i18n::setLanguage("en"));
    Rig rig;
    REQUIRE(rig.source.newSession() == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showName == "Untitled"; }));
    CHECK(displaySessionName(rig.source.state().showName, rig.source.state().sessionPath) == "Untitled");

    const std::string other = "texto del motor";
    const auto retired = composeEngineText(EngineTextKind::Notice, "channel.chainOutGainRetired",
                                           R"({"channel":)" + channelCause(3) + "}", other);
    CHECK(retired.find("Channel 3") != std::string::npos);
    const auto many = composeEngineText(EngineTextKind::Notice, "session.chainOutGainRetired", manyArgs(false), other);
    CHECK(many.find("Channel 1 (3.0 dB), Channel 2 (3.0 dB), Channel 3 (3.0 dB) and 2 more: ") == 0);
    const auto clamped = composeEngineText(EngineTextKind::Notice, "session.inputGainClamped", manyArgs(true), other);
    CHECK(clamped.find(" and 2 more: input gain now goes up to +12 dB") != std::string::npos);
}
