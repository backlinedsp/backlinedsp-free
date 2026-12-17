// WS-297 (c3): el valor escrito en el widget (accesibilidad) acepta coma o punto en cualquier idioma, y un texto que no
// es un número no cambia el valor (antes valía 0). Sin ventana. Nombres de TEST_CASE sólo ASCII.
#include "backlinedsp/ui/BigFader.h"
#include "backlinedsp/ui/Fader.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp::ui;

namespace
{
struct FaderProbe : Fader
{
    using Fader::createAccessibilityHandler;
    using Fader::Fader;
};
struct BigFaderProbe : BigFader
{
    using BigFader::BigFader;
    using BigFader::createAccessibilityHandler;
};
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

template <typename Probe, typename Read> void checkTyped(Probe& widget, Read valueDb)
{
    auto handler = widget.createAccessibilityHandler();
    REQUIRE(handler != nullptr);
    auto* value = handler->getValueInterface();
    REQUIRE(value != nullptr);
    value->setValueAsString(juce::String::fromUTF8("\xe2\x88\x92"
                                                   "3,5")); // el menos tipografico y la coma que escribe la propia app
    CHECK(valueDb() == -3.5f);
    value->setValueAsString("-4.5");
    CHECK(valueDb() == -4.5f);
    value->setValueAsString("2,5 dB");
    CHECK(valueDb() == 2.5f);
    value->setValueAsString("abc"); // no es un numero: el valor no cambia (antes pasaba a 0)
    CHECK(valueDb() == 2.5f);
    value->setValueAsString("");
    CHECK(valueDb() == 2.5f);
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws297 c3 el fader acepta coma o punto y ignora un texto no numerico", "[ws297][a11y]")
{
    FaderProbe fader("Trim");
    checkTyped(fader, [&] { return fader.valueDb(); });
}

TEST_CASE_METHOD(JuceFixture, "ws297 c3 el fader grande acepta coma o punto y ignora un texto no numerico",
                 "[ws297][a11y]")
{
    BigFaderProbe fader;
    checkTyped(fader, [&] { return fader.valueDb(); });
}
