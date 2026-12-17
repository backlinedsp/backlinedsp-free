#pragma once

// WS-261 (parte c de WS-190, ADR-0015 D5): la única mención de la Pro en la edición Free. Una línea de texto bajo
// Ajustes › Datos y sesión › Versiones, sin botón, sin enlace y sin precio (el enlace se añade cuando exista la web).
// La aporta `free/app` por `AppRootOptions::editionNote`: `core/ui` sólo ofrece el hueco y no contiene la frase. Texto
// aprobado el 2026-11-26 (WS-190 v1, P2).

#include <string_view>

namespace backlinedsp::free_app
{
inline constexpr std::string_view kProEditionNote =
    "Existe BacklineDSP Pro, la edición de pago: añade, entre otras cosas, qué programa del equipo trabajaba cuando "
    "hubo un corte.";

/// WS-347: la misma frase en el catálogo de la interfaz (`i18n/app`), para que salga en el idioma elegido. La constante
/// de arriba queda como el texto aprobado en español (lo fijan los tests de WS-261).
inline constexpr std::string_view kProEditionNoteKey = "app.edition.proNote";
} // namespace backlinedsp::free_app
