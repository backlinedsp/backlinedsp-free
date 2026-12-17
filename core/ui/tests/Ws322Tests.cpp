// WS-322: glosario de la interfaz, parte 2 (español visible). Una muestra pequeña de las 82 claves, de seis grupos
// distintos (interfaz de audio, buffer, suma, Reemplazar, conexión, Sobrecarga de CPU), fijada letra a letra.
// Lógica pura (sin JUCE). Nombres de TEST_CASE sólo ASCII.
#include "backlinedsp/i18n/I18n.h"

#include <catch2/catch_test_macros.hpp>

namespace i18n = backlinedsp::i18n;

namespace
{
struct LanguageGuard
{
    ~LanguageGuard()
    {
        i18n::resetForTests();
    }
};
} // namespace

TEST_CASE("ws322 es: una muestra de los terminos nuevos del espanol visible", "[ws322][i18n]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("es"));
    CHECK(i18n::tr("app.cuts.cause.driver") == "La interfaz o su driver avisó de un corte");
    CHECK(i18n::tr("app.cuts.detail.ms", {{"ms", "5,3 ms"}}) == "Con un buffer de 5,3 ms.");
    CHECK(i18n::tr("app.chain.kind.sum") == "SUMA");
    CHECK(i18n::tr("app.library.choose.replace") == "Reemplazar");
    CHECK(i18n::tr("app.shell.menuItem.reason.noLink") == "sin conexión");
    CHECK(i18n::tr("app.cuts.kind.overload") == "Sobrecarga de CPU");
}
