#pragma once

// Ayuda de la vista Cadena (WS-124): qué es cada tipo de nodo. Lógica pura, sin JUCE: los textos viven sólo aquí
// (UTF-8) y los usan el globo de pulsación larga, la franja de detalle, la hoja «?» y el estado vacío. La prueba
// (Ws124LogicTests) comprueba las cadenas exactas y los límites de longitud.

#include "backlinedsp/ui/rack/ChainState.h"

#include <string>
#include <vector>

namespace backlinedsp::ui
{
/// Qué se explica. Casi todos son un tipo de nodo; `Sidechain` es el cable/puerto key y `Bus` es la entrada de un bus.
enum class HelpTopic : std::uint8_t
{
    Input,
    Output,
    Plugin,
    Sum,
    Send,
    Sidechain,
    Trim,
    Pre,
    Bus,
    External
};

struct NodeHelp
{
    HelpTopic topic = HelpTopic::Input;
    std::string title;     ///< «Suma»
    std::string shortText; ///< una frase, como mucho `kHelpShortMaxChars` caracteres
    std::string longText;  ///< 2 o 3 frases
    std::string diagram;   ///< mini-diagrama ASCII de una a tres líneas (fuente mono)
};

/// Longitud máxima (en caracteres, no en bytes) del texto corto.
inline constexpr int kHelpShortMaxChars = 90;

/// Todos los temas en el orden de la hoja «?».
[[nodiscard]] const std::vector<NodeHelp>& allNodeHelp();
[[nodiscard]] const NodeHelp& helpFor(HelpTopic topic);

/// Tema de un nodo del lienzo. La entrada de un canal bus es `Bus` (en un canal normal, `Input`).
[[nodiscard]] HelpTopic helpTopicFor(const ChainNodeView& node, bool channelIsBus) noexcept;
/// Tema de un cable: `Sidechain` si entra por el puerto key; si no, no hay ayuda propia (nullptr).
[[nodiscard]] const NodeHelp* helpForEdge(const ChainEdgeView& edge) noexcept;
/// Ayuda del nodo, con el tema anterior.
[[nodiscard]] const NodeHelp& helpForNode(const ChainNodeView& node, bool channelIsBus);

/// WS-194: máximo de caracteres (no bytes) del nombre de un nodo en la burbuja; el resto se recorta con «…».
inline constexpr int kHoverNameMaxChars = 20;
/// Recorta `text` (UTF-8) a `maxChars` caracteres, con «…» al final si se recortó.
[[nodiscard]] std::string ellipsize(const std::string& text, int maxChars);

/// WS-194: texto de la burbuja del modo «?» sobre un nodo del lienzo: su tipo (título con el nombre del nodo si lo
/// tiene, frase corta y explicación larga), los mismos textos que la pulsación larga.
[[nodiscard]] std::string nodeHoverText(const ChainNodeView& node, bool channelIsBus);
/// WS-194: lo mismo sobre un cable: el sidechain lleva su texto propio; cualquier otro dice qué conecta.
[[nodiscard]] std::string edgeHoverText(const ChainState& state, const ChainEdgeView& edge);

/// Número de caracteres (puntos de código) de un texto UTF-8.
[[nodiscard]] int utf8Length(const std::string& text) noexcept;

/// Estado vacío: el canal no tiene plugins, así que el lienzo sólo enseña entrada, trim y salida.
[[nodiscard]] bool isChainEmpty(const ChainState& state) noexcept;
/// Una frase que explica qué se puede hacer (paralelos, envíos, sidechain, sumas).
[[nodiscard]] std::string emptyChainText();

[[nodiscard]] std::string helpSheetTitle();
/// Remite al capítulo del manual (no hay visor de manual en la app: se nombra el capítulo).
[[nodiscard]] std::string helpManualText();
/// Nombre del archivo del capítulo del manual.
[[nodiscard]] std::string helpManualFile();
} // namespace backlinedsp::ui
