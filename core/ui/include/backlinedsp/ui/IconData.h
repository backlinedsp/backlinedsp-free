#pragma once

#include <array>
#include <cstdint>
#include <string_view>

// WS-072 (ADR-0010, decisión 5 y anexo D; 47 con «minus» de WS-142; 48 con «eye» de WS-155): 48 iconos propios como
// trazados SVG (atributo `d`) en una rejilla de 24 px. Trazo de 1,75 px con extremos y uniones redondos (`Stroke`);
// `Fill` rellena la forma y `FillStroke` la rellena y la contornea (estrella y chincheta llenas). Ningún carácter hace
// de icono. Dibujados con primitivas (círculos, rectas, arcos): no se copian ni calcan colecciones de terceros.
// Generado a mano una vez; el remoto usará las mismas cadenas (WS-082). Sin JUCE: lo lee `Icons.cpp` con
// `juce::Drawable::parseSVGPath`.
namespace backlinedsp::ui
{
enum class Icon : std::uint8_t
{
    ChevronLeft,
    ChevronRight,
    ChevronUp,
    ChevronDown,
    Close,
    More,
    Back,
    Rack,
    Chain,
    Snapshots,
    Io,
    Plugins,
    Settings,
    Palette,
    Add,
    Remove,
    Copy,
    Replace,
    Move,
    Edit,
    Search,
    Folder,
    Rescan,
    OpenExternal,
    Undo,
    Bypass,
    Lock,
    Pin,
    PinFilled,
    Star,
    StarFilled,
    Warning,
    Error,
    Info,
    Check,
    Loading,
    Sidechain,
    Send,
    Sum,
    Latency,
    Editor,
    GenericUi,
    Tablet,
    Midi,
    Headphones, // WS-141: «Escuchar sin plugin» (antes compartía el glifo de Directo)
    Minus,      // WS-142: zoom − de la Cadena (pareja de Add)
    Eye,        // WS-155: abrir o cerrar el editor flotante del plugin
    Count_      // sólo para dimensionar tablas
};

inline constexpr int kIconCount = static_cast<int>(Icon::Count_);
inline constexpr float kIconGrid = 24.0f;
inline constexpr float kIconStroke = 1.75f;

enum class IconStyle : std::uint8_t
{
    Stroke,
    Fill,
    FillStroke
};

struct IconSpec
{
    std::string_view name; ///< nombre camelCase del anexo D (igual en el remoto)
    IconStyle style;
    std::string_view d; ///< trazado SVG, rejilla de 24 px
};

inline constexpr std::array<IconSpec, kIconCount> kIconSpecs = {{
    // Navegación
    {"chevronLeft", IconStyle::Stroke, "M15 5l-7 7l7 7"},
    {"chevronRight", IconStyle::Stroke, "M9 5l7 7l-7 7"},
    {"chevronUp", IconStyle::Stroke, "M5 15l7-7l7 7"},
    {"chevronDown", IconStyle::Stroke, "M5 9l7 7l7-7"},
    {"close", IconStyle::Stroke, "M6 6l12 12M18 6L6 18"},
    {"more", IconStyle::Fill,
     "M3.1 12a1.9 1.9 0 1 0 3.8 0a1.9 1.9 0 1 0 -3.8 0ZM10.1 12a1.9 1.9 0 1 0 3.8 0a1.9 1.9 0 1 0 -3.8 0ZM17.1 12a1.9 "
     "1.9 0 1 0 3.8 0a1.9 1.9 0 1 0 -3.8 0Z"},
    {"back", IconStyle::Stroke, "M20 12H5M11 5l-7 7l7 7"},
    // Vistas
    {"rack", IconStyle::Stroke,
     "M4.5 4h2.5a1 1 0 0 1 1 1v14a1 1 0 0 1 -1 1h-2.5a1 1 0 0 1 -1 -1v-14a1 1 0 0 1 1 -1ZM10.75 4h2.5a1 1 0 0 1 1 "
     "1v14a1 1 0 0 1 -1 1h-2.5a1 1 0 0 1 -1 -1v-14a1 1 0 0 1 1 -1ZM17 4h2.5a1 1 0 0 1 1 1v14a1 1 0 0 1 -1 1h-2.5a1 1 0 "
     "0 1 -1 -1v-14a1 1 0 0 1 1 -1Z"},
    {"chain", IconStyle::Stroke,
     "M3.25 6.5a2.25 2.25 0 1 0 4.5 0a2.25 2.25 0 1 0 -4.5 0ZM3.25 17.5a2.25 2.25 0 1 0 4.5 0a2.25 2.25 0 1 0 -4.5 "
     "0ZM16.25 12a2.25 2.25 0 1 0 4.5 0a2.25 2.25 0 1 0 -4.5 0ZM7.6 7.4L16.4 11.2M7.6 16.6L16.4 12.8"},
    {"snapshots", IconStyle::Stroke,
     "M5 7h14a2 2 0 0 1 2 2v9a2 2 0 0 1 -2 2h-14a2 2 0 0 1 -2 -2v-9a2 2 0 0 1 2 -2ZM8.75 13.5a3.25 3.25 0 1 0 6.5 "
     "0a3.25 3.25 0 1 0 -6.5 0ZM8.5 7l1.2-2.5h4.6l1.2 2.5"},
    {"io", IconStyle::Stroke,
     "M3.5 12a8.5 8.5 0 1 0 17 0a8.5 8.5 0 1 0 -17 0ZM8.75 12a3.25 3.25 0 1 0 6.5 0a3.25 3.25 0 1 0 -6.5 0ZM12 3.5V6"},
    {"plugins", IconStyle::Stroke,
     "M5 3.5h4a1.5 1.5 0 0 1 1.5 1.5v4a1.5 1.5 0 0 1 -1.5 1.5h-4a1.5 1.5 0 0 1 -1.5 -1.5v-4a1.5 1.5 0 0 1 1.5 -1.5ZM15 "
     "3.5h4a1.5 1.5 0 0 1 1.5 1.5v4a1.5 1.5 0 0 1 -1.5 1.5h-4a1.5 1.5 0 0 1 -1.5 -1.5v-4a1.5 1.5 0 0 1 1.5 -1.5ZM5 "
     "13.5h4a1.5 1.5 0 0 1 1.5 1.5v4a1.5 1.5 0 0 1 -1.5 1.5h-4a1.5 1.5 0 0 1 -1.5 -1.5v-4a1.5 1.5 0 0 1 1.5 -1.5ZM17 "
     "13.5v7M13.5 17h7"},
    {"settings", IconStyle::Stroke,
     "M8.8 12a3.2 3.2 0 1 0 6.4 0a3.2 3.2 0 1 0 -6.4 0ZM4.8 12a7.2 7.2 0 1 0 14.4 0a7.2 7.2 0 1 0 -14.4 0ZM19.2 12L22 "
     "12M17.09 17.09L19.07 19.07M12 19.2L12 22M6.91 17.09L4.93 19.07M4.8 12L2 12M6.91 6.91L4.93 4.93M12 4.8L12 2M17.09 "
     "6.91L19.07 4.93"},
    {"palette", IconStyle::Stroke,
     "M9 9h6v6H9ZM9 9V6.5A2.5 2.5 0 1 0 6.5 9H9ZM15 9V6.5A2.5 2.5 0 1 1 17.5 9H15ZM9 15v2.5A2.5 2.5 0 1 1 6.5 15H9ZM15 "
     "15v2.5A2.5 2.5 0 1 0 17.5 15H15Z"},
    // Acciones
    {"add", IconStyle::Stroke, "M12 5v14M5 12h14"},
    {"remove", IconStyle::Stroke, "M4 7h16M9 7V4.5h6V7M6 7l1 13h10l1-13M10 11v6M14 11v6"},
    {"copy", IconStyle::Stroke,
     "M10.5 8.5h7.5a2 2 0 0 1 2 2v7.5a2 2 0 0 1 -2 2h-7.5a2 2 0 0 1 -2 -2v-7.5a2 2 0 0 1 2 -2ZM15.5 8.5V6a2 2 0 0 "
     "0-2-2H6a2 2 0 0 0-2 2v7.5a2 2 0 0 0 2 2h2.5"},
    {"replace", IconStyle::Stroke, "M4 8h13M13 4l4 4l-4 4M20 16H7M11 12l-4 4l4 4"},
    {"move", IconStyle::Stroke, "M12 3v18M3 12h18M9 6l3-3l3 3M9 18l3 3l3-3M6 9l-3 3l3 3M18 9l3 3l-3 3"},
    {"edit", IconStyle::Stroke, "M4 20v-4L15.5 4.5a2.1 2.1 0 0 1 3 0l1 1a2.1 2.1 0 0 1 0 3L8 20ZM13.5 6.5l4 4"},
    {"search", IconStyle::Stroke, "M4 10.5a6.5 6.5 0 1 0 13 0a6.5 6.5 0 1 0 -13 0ZM15.5 15.5L20.5 20.5"},
    {"folder", IconStyle::Stroke,
     "M3.5 7a2 2 0 0 1 2-2H10l2 2.5h6.5a2 2 0 0 1 2 2V17.5a2 2 0 0 1-2 2h-13a2 2 0 0 1-2-2Z"},
    {"rescan", IconStyle::Stroke,
     "M20 11a8 8 0 0 0-14.3-4.5L4 8.5M4 4v4.5h4.5M4 13a8 8 0 0 0 14.3 4.5L20 15.5M20 20v-4.5h-4.5"},
    {"openExternal", IconStyle::Stroke,
     "M14 4h6v6M20 4l-9 9M18 14v4.5a1.5 1.5 0 0 1-1.5 1.5h-11A1.5 1.5 0 0 1 4 18.5v-11A1.5 1.5 0 0 1 5.5 6H10"},
    {"undo", IconStyle::Stroke, "M8 5L4 9l4 4M4 9h10a6 6 0 0 1 0 12h-4"},
    // Estado
    {"bypass", IconStyle::Stroke, "M3 14h4M17 14h4M7 14a5 5 0 0 1 10 0M9 18.5h6"},
    {"lock", IconStyle::Stroke,
     "M7 10.5h10a2 2 0 0 1 2 2v6a2 2 0 0 1 -2 2h-10a2 2 0 0 1 -2 -2v-6a2 2 0 0 1 2 -2ZM8 10.5V8a4 4 0 0 1 8 0v2.5M12 "
     "14.5v2"},
    {"pin", IconStyle::Stroke, "M9 3.5h6v1.5l-1 1v4l2.5 3.5h-9l2.5-3.5v-4l-1-1ZM12 14v6.5"},
    {"pinFilled", IconStyle::FillStroke, "M9 3.5h6v1.5l-1 1v4l2.5 3.5h-9l2.5-3.5v-4l-1-1ZM12 14v6.5"},
    {"star", IconStyle::Stroke, "M12 3.5l2.6 5.4l5.9 0.8l-4.3 4.1l1 5.9L12 16.9l-5.2 2.8l1-5.9l-4.3-4.1l5.9-0.8Z"},
    {"starFilled", IconStyle::FillStroke,
     "M12 3.5l2.6 5.4l5.9 0.8l-4.3 4.1l1 5.9L12 16.9l-5.2 2.8l1-5.9l-4.3-4.1l5.9-0.8Z"},
    {"warning", IconStyle::Stroke, "M12 3.5L21.5 20h-19ZM12 10v4.5M12 17.2h0.01"},
    {"error", IconStyle::Stroke, "M3 12a9 9 0 1 0 18 0a9 9 0 1 0 -18 0ZM9 9l6 6M15 9l-6 6"},
    {"info", IconStyle::Stroke, "M3 12a9 9 0 1 0 18 0a9 9 0 1 0 -18 0ZM12 11v6M12 7.5h0.01"},
    {"check", IconStyle::Stroke, "M4.5 12.5l5 5L19.5 6.5"},
    {"loading", IconStyle::Stroke, "M12 3a9 9 0 1 0 9 9"},
    // Señal
    {"sidechain", IconStyle::Stroke, "M3.5 12a4 4 0 1 0 8 0a4 4 0 1 0 -8 0ZM11.5 12H21M17.5 12v3.5M21 12v2.5"},
    {"send", IconStyle::Stroke, "M6 18L18 6M9 6h9v9"},
    {"sum", IconStyle::Stroke, "M18 5H6.5l6 7l-6 7H18"},
    {"latency", IconStyle::Stroke, "M3 12a9 9 0 1 0 18 0a9 9 0 1 0 -18 0ZM12 7v5l3.5 2"},
    {"editor", IconStyle::Stroke,
     "M5 4.5h14a2 2 0 0 1 2 2v11a2 2 0 0 1 -2 2h-14a2 2 0 0 1 -2 -2v-11a2 2 0 0 1 2 -2ZM3 9.5h18M6 7h0.01M8.5 7h0.01"},
    {"genericUi", IconStyle::Stroke,
     "M12.8 7a2.2 2.2 0 1 0 4.4 0a2.2 2.2 0 1 0 -4.4 0ZM6.8 17a2.2 2.2 0 1 0 4.4 0a2.2 2.2 0 1 0 -4.4 0ZM4 7h8.8M17.2 "
     "7H20M4 17h2.8M11.2 17H20"},
    {"tablet", IconStyle::Stroke,
     "M7.5 2.5h9a2.5 2.5 0 0 1 2.5 2.5v14a2.5 2.5 0 0 1 -2.5 2.5h-9a2.5 2.5 0 0 1 -2.5 -2.5v-14a2.5 2.5 0 0 1 2.5 "
     "-2.5ZM11 18.5h2"},
    {"midi", IconStyle::Stroke,
     "M3 12a9 9 0 1 0 18 0a9 9 0 1 0 -18 0ZM7 12h0.01M8.5 8.5h0.01M12 7h0.01M15.5 8.5h0.01M17 12h0.01M10 17h4"},
    {"headphones", IconStyle::Stroke,
     "M4 15v-3a8 8 0 0 1 16 0v3M4 14.5a1 1 0 0 1 1 -1h2v6h-2a1 1 0 0 1 -1 -1ZM20 14.5a1 1 0 0 0 -1 -1h-2v6h2a1 1 0 0 0 "
     "1 -1Z"},
    {"minus", IconStyle::Stroke, "M4.5 12h15"},
    {"eye", IconStyle::Stroke,
     "M2.5 12C5 7.5 8.5 5.5 12 5.5C15.5 5.5 19 7.5 21.5 12C19 16.5 15.5 18.5 12 18.5C8.5 18.5 5 16.5 2.5 12ZM9 12a3 3 "
     "0 "
     "1 0 6 0a3 3 0 1 0 -6 0Z"},
}};

constexpr const IconSpec& iconSpec(Icon i) noexcept
{
    return kIconSpecs[static_cast<std::size_t>(i)];
}
} // namespace backlinedsp::ui
