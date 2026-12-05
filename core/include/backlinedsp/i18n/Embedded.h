#pragma once
// ADR-0019: catálogos incrustados. Los genera `backlinedsp_embed_catalogs` (cmake/BacklineDSPI18n.cmake): una unidad
// por archivo JSON y un registro con la tabla de entradas. Sin JUCE ni JSON en esta cabecera.
#include <cstddef>
#include <functional>
#include <span>
#include <string_view>
#include <vector>

namespace backlinedsp::i18n
{
/// Un archivo JSON incrustado: `i18n/<folder>/<language>.json`. `folder == "meta"` es `i18n/languages.json`
/// (`language == "languages"`).
struct EmbeddedEntry
{
    std::string_view folder;
    std::string_view language;
    std::string_view json;
};

/// Proveedor para `CatalogSource::embeddedJson`: los JSON (todas las carpetas) del idioma pedido, salvo los de "meta".
/// La tabla debe vivir mientras viva la fuente (la generada es estática).
[[nodiscard]] std::function<std::vector<std::string_view>(std::string_view)>
embeddedProvider(std::span<const EmbeddedEntry> entries);
} // namespace backlinedsp::i18n
