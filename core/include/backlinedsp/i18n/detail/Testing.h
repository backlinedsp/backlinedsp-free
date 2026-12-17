#pragma once
// Sólo para tests de backlinedsp-i18n: no forma parte de la API (ADR-0019) y no se usa desde el producto.
#include <cstdio>
#include <string_view>

namespace backlinedsp::i18n::detail
{
/// Sustituye el `languages.json` incrustado por `json` (para probar documentos mal tipados). `resetForTests` lo quita.
void setEmbeddedLanguagesForTests(std::string_view json);

/// WS-313: vigilancia del hilo dueño. Nº de llamadas hechas desde un hilo que no es el dueño (cuenta todas).
[[nodiscard]] int threadViolationCountForTests() noexcept;
/// Pone a cero el contador y vuelve a armar el aviso «una vez por proceso». No toca el hilo dueño.
void resetThreadViolationsForTests() noexcept;
/// Cuenta de violaciones del caso `caseName`: si no es 0 la describe en `out` (stderr en el listener) y la devuelve; el
/// listener de los ejecutables de tests termina entonces con `std::_Exit(70)`.
[[nodiscard]] int reportThreadViolations(std::string_view caseName, std::FILE* out) noexcept;
/// En Debug la violación hace `assert`; un test que llama a propósito desde otro hilo lo desactiva con `false`.
void setThreadViolationFatalForTests(bool fatal) noexcept;
} // namespace backlinedsp::i18n::detail
