// WS-259 / ADR-0019 (§12): listener de Catch2 que devuelve la biblioteca de textos al estado de fábrica (idioma `es`,
// sin carpeta de usuario ni fuentes añadidas) antes de cada caso. Se compila dentro de cada ejecutable de tests que
// enlaza `backlinedsp-i18n-test-listener`, así los tests actuales siguen viendo el español sin saber que existe la
// biblioteca.
#include <catch2/catch_test_case_info.hpp>
#include <catch2/reporters/catch_reporter_event_listener.hpp>
#include <catch2/reporters/catch_reporter_registrars.hpp>

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/i18n/detail/Testing.h"

#include <cstdio>
#include <cstdlib>
#include <string>

namespace
{
class I18nResetListener : public Catch::EventListenerBase
{
public:
    using Catch::EventListenerBase::EventListenerBase;

    void testRunStarting(Catch::TestRunInfo const& /*info*/) override
    {
        // WS-313: sin `assert` (en Debug abriría un diálogo del CRT en el escritorio); la violación la juzga
        // testCaseEnded.
        backlinedsp::i18n::detail::setThreadViolationFatalForTests(false);
    }

    void testCaseStarting(Catch::TestCaseInfo const& /*info*/) override
    {
        backlinedsp::i18n::resetForTests(); // este hilo pasa a ser el dueño
        backlinedsp::i18n::detail::resetThreadViolationsForTests();
    }

    /// WS-313: un caso que usó la biblioteca desde un hilo que no es el dueño termina el ejecutable con el código 70
    /// (sin informe de errores de Windows ni diálogos), ya destruidos los objetos del caso.
    void testCaseEnded(Catch::TestCaseStats const& stats) override
    {
        const std::string name = stats.testInfo->name;
        if (backlinedsp::i18n::detail::reportThreadViolations(name, stderr) != 0)
        {
            std::fflush(nullptr); // stdout y stderr antes de salir sin destructores
            std::_Exit(70);
        }
    }
};
} // namespace

CATCH_REGISTER_LISTENER(I18nResetListener)
