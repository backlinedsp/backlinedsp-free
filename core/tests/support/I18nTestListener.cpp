// WS-259 / ADR-0019 (§12): listener de Catch2 que devuelve la biblioteca de textos al estado de fábrica (idioma `es`,
// sin carpeta de usuario ni fuentes añadidas) antes de cada caso. Se compila dentro de cada ejecutable de tests que
// enlaza `backlinedsp-i18n-test-listener`, así los tests actuales siguen viendo el español sin saber que existe la
// biblioteca.
#include <catch2/catch_test_case_info.hpp>
#include <catch2/reporters/catch_reporter_event_listener.hpp>
#include <catch2/reporters/catch_reporter_registrars.hpp>

#include "backlinedsp/i18n/I18n.h"

namespace
{
class I18nResetListener : public Catch::EventListenerBase
{
public:
    using Catch::EventListenerBase::EventListenerBase;

    void testCaseStarting(Catch::TestCaseInfo const& /*info*/) override
    {
        backlinedsp::i18n::resetForTests();
    }
};
} // namespace

CATCH_REGISTER_LISTENER(I18nResetListener)
