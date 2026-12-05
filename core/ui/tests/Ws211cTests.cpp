// WS-211 (c) y WS-214: ganancia de entrada del canal (WS-215 retiró la de salida de la cadena). Lógica pura y motor
// simulado
// (MockEngine), sin JUCE: rango y cifra, el texto tecleado y el comportamiento de la fuente simulada (órdenes, rango,
// SHOW, medidores de etapa bajo demanda). WS-214 quitó de aquí la geometría de las celdas de ganancia de los nodos de
// la Cadena (ya no existen: ver `Ws214Tests.cpp`). Nombres de TEST_CASE sólo ASCII; etiqueta [ws211c].

#include "ChainTestSupport.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/StageGainLogic.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <string>

using namespace chain_test;

namespace
{
bool disjoint(const IRect& a, const IRect& b)
{
    return a.empty() || b.empty() || a.right() <= b.x || b.right() <= a.x || a.bottom() <= b.y || b.bottom() <= a.y;
}

bool inside(const IRect& inner, const IRect& outer)
{
    return inner.x >= outer.x && inner.y >= outer.y && inner.right() <= outer.right() &&
           inner.bottom() <= outer.bottom();
}

const std::string kMinus = "\xE2\x88\x92";

/// El motor simulado de las pruebas de la Cadena con las claves de ganancia publicadas (por defecto no las publica).
std::unique_ptr<MockEngine> publishedEngine()
{
    auto engine = makeEngine();
    engine->setStageGainsPublished(true);
    return engine;
}
} // namespace

// ---- Rango, cifra y texto tecleado ----------------------------------------------------------------------------------

TEST_CASE("ws211c logic: the stage gain range is minus 24 to plus 12 in steps of one tenth and mirrors the engine",
          "[ws211c][logic]")
{
    CHECK(kStageMinDb == -24.0f);
    CHECK(kStageMaxDb == 12.0f);
    CHECK(snapStageDb(6.04f) == 6.0f);
    CHECK(snapStageDb(6.06f) == Catch::Approx(6.1f));
    CHECK(snapStageDb(-30.0f) == -24.0f);
    CHECK(snapStageDb(99.0f) == 12.0f);
    CHECK(snapStageDb(std::numeric_limits<float>::quiet_NaN()) == 0.0f);
    CHECK(snapStageDb(-0.04f) == 0.0f);
    CHECK_FALSE(std::signbit(snapStageDb(-0.04f))); // nunca un cero negativo
    CHECK(snapStageDb(std::numeric_limits<float>::infinity()) == 12.0f);
}

TEST_CASE("ws211c logic: the figure uses a decimal comma, a typographic minus and never shows minus infinity",
          "[ws211c][logic]")
{
    CHECK(formatStageGain(6.0f) == "+6,0");
    CHECK(formatStageGain(-2.5f) == kMinus + "2,5");
    CHECK(formatStageGain(0.0f) == "0,0");
    CHECK(formatStageGain(-0.04f) == "0,0");
    CHECK(formatStageGain(12.0f) == "+12,0");
    CHECK(formatStageGain(-24.0f) == kMinus + "24,0");
    CHECK(formatStageGain(-100.0f) == kMinus + "24,0"); // satura: la cifra nunca sale de rango
    CHECK(formatStageGain(std::numeric_limits<float>::quiet_NaN()) == "0,0");
    CHECK(formatStageGainUnit(6.0f) == "+6,0 dB");
}

TEST_CASE(
    "ws211c logic: the typed value accepts comma, dot, sign, unit and the typographic minus, and rejects the rest",
    "[ws211c][logic]")
{
    CHECK(parseStageGainText("6") == std::optional<float>(6.0f));
    CHECK(parseStageGainText("+6,5") == std::optional<float>(6.5f));
    CHECK(parseStageGainText("-2.5") == std::optional<float>(-2.5f));
    CHECK(parseStageGainText(kMinus + "3 dB") == std::optional<float>(-3.0f));
    CHECK(parseStageGainText("  12 DB ") == std::optional<float>(12.0f));
    CHECK(parseStageGainText("1 2") == std::nullopt); // QA H1: un espacio dentro de la cifra no se junta
    CHECK(parseStageGainText("- 3") == std::nullopt);
    CHECK(parseStageGainText("2, 5") == std::nullopt);
    CHECK(parseStageGainText("   ") == std::nullopt);
    CHECK(parseStageGainText("12") == std::optional<float>(12.0f));
    CHECK(parseStageGainText("-24") == std::optional<float>(-24.0f));
    CHECK(parseStageGainText("12,04") == std::optional<float>(12.0f)); // medio paso de tolerancia
    CHECK(parseStageGainText("0") == std::optional<float>(0.0f));
    CHECK(parseStageGainText("-0") == std::optional<float>(0.0f));
    // Rechazos: fuera de rango, sin cifras, signos o puntos de más, y el silencio (esta ganancia no se silencia)
    for (const char* bad : {"12,1", "13", "18",    "24",  "-24,1", "25",  "-60", "100",  "",    " ",    "abc",
                            "+",    "-",  "1,2,3", "--3", "3-",    "1e1", "inf", "-inf", "nan", "6 dBu"})
        CHECK_FALSE(parseStageGainText(bad).has_value());
    CHECK_FALSE(parseStageGainText(kMinus + "\xE2\x88\x9E").has_value()); // «−∞»
    CHECK(stageGainEntryHelp() ==
          "Escribe una ganancia entre " + kMinus + "24 y +12 dB (por ejemplo +6 o " + kMinus + "2,5)");
}

// ---- La fuente simulada ---------------------------------------------------------------------------------------------

TEST_CASE("ws211c mock: the gains are published, change with one order each, saturate and keep working with SHOW",
          "[ws211c][mock]")
{
    auto engine = makeEngine();
    // Por defecto el motor simulado se comporta como uno anterior: sin claves, sin celdas
    CHECK_FALSE(engine->state().channels[0].stageGainsKnown);
    CHECK(engine->setInputGainDb(ch(1), 1.0f) == CommandResult::Unsupported);
    engine->setStageGainsPublished(true);
    const auto view = [&](std::uint32_t id) { return *viewOf(engine->state(), ch(id)); };
    CHECK(view(1).stageGainsKnown);
    CHECK(view(1).inputGainDb == 0.0f);

    CHECK(engine->setInputGainDb(ch(1), 6.0f) == CommandResult::Ok);
    CHECK(engine->stageGainOrders() == 1);
    CHECK(view(1).inputGainDb == 6.0f);
    CHECK(view(1).gainDb == 0.0f); // el fader no se toca
    CHECK(engine->setInputGainDb(ch(1), 6.0f) == CommandResult::NoChange);
    CHECK(engine->stageGainOrders() == 1); // lo que no cambia no cuenta como orden
    CHECK(engine->setInputGainDb(ch(1), 99.0f) == CommandResult::Ok);
    CHECK(view(1).inputGainDb == 12.0f); // satura
    CHECK(engine->setInputGainDb(ch(1), -99.0f) == CommandResult::Ok);
    CHECK(view(1).inputGainDb == -24.0f);
    CHECK(engine->setInputGainDb(ch(77), 1.0f) == CommandResult::NotFound);

    // Con SHOW sigue viva: es mezcla, como el fader
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    CHECK(engine->setInputGainDb(ch(1), 3.0f) == CommandResult::Ok);
    CHECK(engine->setInputGainDb(ch(2), 2.0f) == CommandResult::Ok);
    CHECK(engine->setTrimDb(ch(1), -1.0f) == CommandResult::Ok);
    CHECK(view(1).inputGainDb == 3.0f);
    CHECK(view(2).inputGainDb == 2.0f);
    // Un bus también las tiene
    CHECK(engine->setInputGainDb(ch(3), -4.0f) == CommandResult::Ok);
    CHECK(view(3).inputGainDb == -4.0f);

    // Un motor que no publica las claves: sin celdas y la orden dice que aún no existe
    engine->setStageGainsPublished(false);
    CHECK_FALSE(view(1).stageGainsKnown);
    CHECK(engine->setInputGainDb(ch(1), 1.0f) == CommandResult::Unsupported);
    CHECK_FALSE(stageGainsShown(view(1)));
    engine->setStageGainsPublished(true);
    CHECK(stageGainsShown(view(1)));
}

TEST_CASE("ws211c mock: the stage meters exist only on demand, the input is read after its gain and a bus has one",
          "[ws211c][mock][meters]")
{
    auto engine = publishedEngine();
    engine->update(0.5);
    // Sin pedirlos: la entrada es la del patch
    auto m = engine->meters(ch(1));
    CHECK_FALSE(m.inAfterGain);
    const float inBefore = m.in.peakDb;

    REQUIRE(engine->setInputGainDb(ch(1), 6.0f) == CommandResult::Ok);
    engine->setStageMetersWanted(true);
    CHECK(engine->stageMetersWanted());
    engine->update(0.5);
    m = engine->meters(ch(1));
    CHECK(m.inAfterGain);
    CHECK(m.in.peakDb == Catch::Approx(inBefore + 6.0f).margin(0.1f)); // tras la ganancia de entrada
    const auto bus = engine->meters(ch(3));
    CHECK(bus.inAfterGain); // un bus también tiene medidor de entrada

    engine->setStageMetersWanted(true); // idempotente: una sola suscripción
    CHECK(engine->stageMeterSubscriptions() == 1);
    engine->setStageMetersWanted(false);
    CHECK(engine->stageMeterReleases() == 1);
    engine->update(0.6);
    m = engine->meters(ch(1));
    CHECK_FALSE(m.inAfterGain); // sin dato: nunca un 0
    engine->setStageMetersWanted(false);
    CHECK(engine->stageMeterReleases() == 1);
}

TEST_CASE("ws211c mock: the output of the channel includes the input gain and the fader", "[ws211c][mock][meters]")
{
    // WS-215: antes «both gains» (entrada y salida de la cadena); la de salida se retiró y aquí la sustituye el fader.
    auto engine = publishedEngine();
    engine->update(0.5);
    const float base = engine->meters(ch(1)).out.peakDb;
    REQUIRE(engine->setInputGainDb(ch(1), 6.0f) == CommandResult::Ok);
    REQUIRE(engine->setTrimDb(ch(1), -2.0f) == CommandResult::Ok);
    engine->update(0.5);
    CHECK(engine->meters(ch(1)).out.peakDb == Catch::Approx(base + 4.0f).margin(0.1f));
}
