#pragma once
// Sólo para tests de backlinedsp-i18n: no forma parte de la API (ADR-0019) y no se usa desde el producto.
#include <string_view>

namespace backlinedsp::i18n::detail
{
/// Sustituye el `languages.json` incrustado por `json` (para probar documentos mal tipados). `resetForTests` lo quita.
void setEmbeddedLanguagesForTests(std::string_view json);
} // namespace backlinedsp::i18n::detail
