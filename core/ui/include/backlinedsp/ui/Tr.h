#pragma once
// WS-297 / ADR-0019 E.4.2: puerta única de los textos traducidos hacia JUCE.
#include "backlinedsp/i18n/I18n.h"

#include <juce_core/juce_core.h>

#include <initializer_list>
#include <string_view>

namespace backlinedsp::ui
{
/// Texto de la interfaz para un componente JUCE: `i18n::tr` convertido desde UTF-8 (lección de WS-292).
/// Hilo de mensajes. Un argumento que viene de un `juce::String` se pasa como `s.toStdString()` dentro de la llamada.
[[nodiscard]] inline juce::String tr(std::string_view key, std::initializer_list<i18n::Arg> args = {})
{
    return juce::String::fromUTF8(i18n::tr(key, args).c_str());
}
} // namespace backlinedsp::ui
