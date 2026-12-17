#pragma once

// WS-295 (d): mecanismo único para que los arneses de captura fijen el idioma de la interfaz.
//
//   BACKLINEDSP_TEST_LANG=<código>   (p. ej. en, qps-ploc; alias WORKSTAGE_TEST_LANG)
//
// Se lee sólo en los arneses de captura de core/ui/tests, llamando a `applyCaptureLanguage()` ANTES de construir las
// vistas. Sin la variable no hace nada (todo queda como hoy, en español). Un código sin catálogo se avisa por la salida
// de error y se queda el idioma anterior: la captura no sale «a medias». `qps-ploc` se acepta siempre (pedido
// explícito). La aplicación real no usa esto: su idioma inicial es `--lang=` > ui-prefs.json > sistema
// (resolveStartupLanguage).

#include "backlinedsp/i18n/I18n.h"
#include "protocol/Env.h"

#include <iostream>
#include <string>
#include <string_view>

namespace backlinedsp::ui::capture_lang
{
/// Fija el idioma con `code` (el valor de la variable); vacío = no hace nada. Devuelve el idioma resultante.
inline std::string applyCaptureLanguageValue(std::string_view code)
{
    if (!code.empty() && !backlinedsp::i18n::setLanguage(code))
        std::cerr << "BACKLINEDSP_TEST_LANG=" << code << ": sin catalogo, se queda " << backlinedsp::i18n::language()
                  << "\n";
    return std::string(backlinedsp::i18n::language());
}

/// Lee `BACKLINEDSP_TEST_LANG` y la aplica. Devuelve el idioma resultante.
inline std::string applyCaptureLanguage()
{
    return applyCaptureLanguageValue(backlinedsp::getAppEnv("BACKLINEDSP_TEST_LANG"));
}
} // namespace backlinedsp::ui::capture_lang
