// WS-327: el nivel de escucha («Level −10.0 dB», «(PFL, −10.0 dB)») y la ganancia de entrada en cero usan el formato de
// números del idioma activo (WS-297), no una coma fija. Lógica pura (sin JUCE). Cada test fija el idioma él mismo y el
// guardián lo restaura. Nombres de TEST_CASE sólo ASCII.
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/ListenLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/StageGainLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

namespace i18n = backlinedsp::i18n;
using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ui::listen;

namespace
{
struct LanguageGuard
{
    ~LanguageGuard()
    {
        i18n::resetForTests();
    }
};

const std::string kMinus = "\xE2\x88\x92"; // U+2212

RackState stateWithLevel(float levelDb, bool afl)
{
    RackState state;
    state.io.outputNames = {"1", "2", "3", "4", "5", "6"};
    ListenInfo info;
    info.known = true;
    info.designated = true;
    info.outputs = {3, 4};
    info.available = true;
    info.reason = "ok";
    info.freeOutputs = {3, 4, 5, 6};
    info.afl = afl;
    info.levelDb = levelDb;
    state.listen = info;
    return state;
}
} // namespace

TEST_CASE("ws327 es: el nivel de escucha conserva la coma y el menos tipografico", "[ws327][i18n]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("es"));
    CHECK(levelText(-10.0f) == kMinus + "10,0 dB");
    CHECK(levelText(0.0f) == "0,0 dB");
    CHECK(levelText(-0.04f) == "0,0 dB"); // sin cero negativo
    CHECK(levelText(0.04f) == "0,0 dB");  // ni «+» en un cero redondeado
    CHECK(levelText(3.04f) == "+3,0 dB");
    CHECK(levelText(6.0f) == "+6,0 dB");
    CHECK(levelText(-12.5f) == kMinus + "12,5 dB");
    CHECK(levelText(-40.0f) == kMinus + "40,0 dB");
    CHECK(statusLine(stateWithLevel(-10.0f, false)).text ==
          "Los solos suenan por Sal 3-4 (PFL, " + kMinus + "10,0 dB).");
}

TEST_CASE("ws327 en: el nivel de escucha usa el punto decimal del ingles", "[ws327][i18n]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("en"));
    CHECK(levelText(-10.0f) == kMinus + "10.0 dB");
    CHECK(levelText(0.0f) == "0.0 dB");
    CHECK(levelText(-0.04f) == "0.0 dB");
    CHECK(levelText(0.04f) == "0.0 dB");
    CHECK(levelText(3.04f) == "+3.0 dB");
    CHECK(levelText(6.0f) == "+6.0 dB");
    CHECK(levelText(-12.5f) == kMinus + "12.5 dB");
    CHECK(levelText(-40.0f) == kMinus + "40.0 dB");
    CHECK(statusLine(stateWithLevel(-10.0f, false)).text == "Solos play through Out 3-4 (PFL, " + kMinus + "10.0 dB).");
}

TEST_CASE("ws327 stage gain: el cero de la ganancia de entrada sigue el idioma", "[ws327][i18n]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("es"));
    CHECK(formatStageGain(0.0f) == "0,0");
    CHECK(formatStageGain(-0.04f) == "0,0");
    CHECK(formatStageGain(6.0f) == "+6,0");
    REQUIRE(i18n::setLanguage("en"));
    CHECK(formatStageGain(0.0f) == "0.0");
    CHECK(formatStageGain(-0.04f) == "0.0");
    CHECK(formatStageGain(6.0f) == "+6.0");
    CHECK(formatStageGain(-2.5f) == kMinus + "2.5");
}
