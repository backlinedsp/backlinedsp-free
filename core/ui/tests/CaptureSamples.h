#pragma once

// WS-328: datos de ejemplo de los arneses de captura en el idioma de captura (`CaptureLanguage.h`). Sólo cambian los
// nombres que el propio arnés inventa (sesión, canales, nombres de tira de la maqueta); jamás texto de la interfaz
// (eso sale del catálogo con `tr`) ni nada que imite a un plugin o a un driver. Sin la variable de idioma (español) el
// resultado es el de siempre.

#include "backlinedsp/i18n/I18n.h"

namespace backlinedsp::ui::capture_lang
{
/// `es` salvo con el inglés de captura, que usa `en` (nombres habituales del oficio: Kick, Snare, Overheads...).
inline const char* sample(const char* es, const char* en)
{
    return backlinedsp::i18n::language() == "en" ? en : es;
}
} // namespace backlinedsp::ui::capture_lang
