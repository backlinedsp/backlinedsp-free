// WS-259 (CA9): el listener de Catch2 vuelve a `es` antes de cada caso en los ejecutables de core/ui/tests.
// Los dos casos van en este orden: ejecutados juntos (el ejecutable entero), el segundo demuestra que el primero no
// deja rastro; bajo ctest cada caso corre solo y ambos pasan igualmente.
#include "backlinedsp/i18n/I18n.h"

#include <catch2/catch_test_macros.hpp>

namespace i18n = backlinedsp::i18n;

TEST_CASE("ws259 ui reset 1: un caso cambia el idioma y la salida de error", "[ws259][i18n]")
{
    REQUIRE(i18n::language() == "es");
    REQUIRE(i18n::setLanguage("qps-ploc"));
    i18n::setWarningHandler([](std::string_view) {});
    REQUIRE(i18n::language() == "qps-ploc");
}

TEST_CASE("ws259 ui reset 2: el siguiente caso vuelve a es sin rastro", "[ws259][i18n]")
{
    REQUIRE(i18n::language() == "es");
    REQUIRE(i18n::tr("app.rack.channel.remove") == "Quitar canal");
}
