#pragma once

// WS-223 (a): lógica pura del reparto de un texto de aviso en líneas. Sin JUCE: el ancho de un texto lo da quien llama
// (`NoticeTextMeasure`), así que los tests usan una regla fija y la interfaz, la fuente real.
//
// WS-253 (a): ya no hay cajas flotantes (se retiró `planNoticeBox` con su geometría de botones y «+N más»). Queda el
// reparto del texto: la lista de avisos lo usa SIN límite de líneas (texto entero) y la línea de motivo, con una sola
// línea cortada con «…» y el texto entero como nombre accesible.
// @thread main

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp::ui
{
inline constexpr int kNoticeMaxLines = 3;

/// Ancho en píxeles de un texto UTF-8 de una sola línea.
using NoticeTextMeasure = std::function<int(const std::string& utf8)>;

struct WrappedNotice
{
    std::vector<std::string> lines; ///< una cadena UTF-8 por línea (1..maxLines)
    bool truncated = false;         ///< la última línea acaba en «…»: el texto completo no cabía
};

/// Parte `text` por palabras en líneas de `widthPx` como mucho, hasta `maxLines`. Una palabra más ancha que la línea se
/// parte por caracteres. Si sobra texto tras la última línea, ésta se corta con «…» al final (cabe en `widthPx`). Los
/// saltos de línea y los espacios repetidos cuentan como un espacio. Texto vacío = una línea vacía.
[[nodiscard]] WrappedNotice wrapNoticeText(std::string_view text, int widthPx, int maxLines,
                                           const NoticeTextMeasure& measure);
} // namespace backlinedsp::ui
