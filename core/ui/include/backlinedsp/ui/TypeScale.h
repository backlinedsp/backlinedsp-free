#pragma once

#include "backlinedsp/ui/Density.h"

// WS-072 (ADR-0010, anexo B): escala tipográfica v2 en px de em por papel y densidad, multiplicada por el tamaño de
// texto de WS-085 y redondeada. Pura, sin JUCE. Familia: Plex Sans (cifras ya tabulares) o Plex Mono sólo para valores
// que se operan. El mínimo es 12 px de em; los rótulos en mayúsculas pueden bajar a 11.
namespace backlinedsp::ui
{
enum class TypeRole
{
    ValueLarge,
    Title,
    Value,
    Heading,
    Body,
    BodyStrong,
    ValueSmall,
    Caption,
    Label
};

inline constexpr int kTypeRoleCount = 9;

struct TypeToken
{
    int emPx;         ///< tamaño de em ya escalado y redondeado
    bool strong;      ///< SemiBold
    bool mono;        ///< Plex Mono (valores)
    bool uppercase;   ///< rótulo en mayúsculas
    float trackingEm; ///< espaciado entre letras, en em (+0,08 en `label`)
};

namespace detail
{
// Em con escala 1,0 por papel: columnas Compacto, Normal, Táctil (anexo B).
inline constexpr int kEm[kTypeRoleCount][3] = {{20, 22, 26}, {16, 18, 20}, {16, 18, 20}, {15, 16, 18}, {13, 14, 15},
                                               {13, 14, 15}, {12, 13, 14}, {12, 12, 13}, {11, 11, 12}};
constexpr int densityColumn(Density d) noexcept
{
    return d == Density::Compact ? 0 : (d == Density::Normal ? 1 : 2);
}
} // namespace detail

constexpr TypeToken typeToken(TypeRole role, Density d, TextScale s) noexcept
{
    const int base = detail::kEm[static_cast<int>(role)][detail::densityColumn(d)];
    TypeToken t{scaledEmPx(base, s), false, false, false, 0.0f};
    switch (role)
    {
    case TypeRole::ValueLarge:
    case TypeRole::Value:
    case TypeRole::ValueSmall:
        t.strong = true;
        t.mono = true;
        break;
    case TypeRole::Title:
    case TypeRole::Heading:
    case TypeRole::BodyStrong:
        t.strong = true;
        break;
    case TypeRole::Label:
        t.strong = true;
        t.uppercase = true;
        t.trackingEm = 0.08f;
        break;
    case TypeRole::Body:
    case TypeRole::Caption:
        break;
    }
    return t;
}

/// Alto de línea: ceil(1,3 x em).
constexpr int lineHeight(TypeRole role, Density d, TextScale s) noexcept
{
    return lineHeightForEm(typeToken(role, d, s).emPx);
}
// WS-180 (a): escala tipográfica de la dirección A «Consola», como tokens. La
// maqueta usa Bahnschrift condensada, que no existe en macOS: aquí es Plex Sans SemiBold con el mismo tamaño y un
// espaciado algo más cerrado en los tamaños grandes (la condensada de Plex no está embebida; ver el README de
// WS-180/a). Las cifras grandes (lectura de dB, número de canal) van en Plex Mono tabular. Em en px con escala 1,0 por
// densidad: Compacto, Normal (el de la maqueta) y Táctil; el tamaño de texto del usuario (WS-085) la escala igual que
// `TypeRole`.
enum class ConsoleRole
{
    Brand,         ///< «BACKLINE»+«DSP» de la barra: 15 px, mayúsculas, espaciado +0,14 em
    CueTitle,      ///< nombre del cue actual: 16 px
    ChannelName,   ///< nombre de la tira: 19 px
    ChannelNumber, ///< número en bloque inverso: 24 px, mono
    DbReadout,     ///< lectura de dB sobre el fader: 24 px, mono
    ModeLabel,     ///< pestañas de modo: 15 px, mayúsculas, +0,05 em
    ButtonCaps,    ///< SHOW y PÁNICO: mayúsculas, +0,08 em
    Stat,          ///< kHz, búfer, CPU, contador de cortes: 12 px, mono
    Caption,       ///< leyendas bajo los títulos: 12 px
    TableHeader    ///< WS-180 (e): cabeceras de listas, tablas y secciones: mayúsculas espaciadas (+0,10 em), 12 px
};

inline constexpr int kConsoleRoleCount = 10;

namespace detail
{
// Em con escala 1,0 por rol: columnas Compacto, Normal, Táctil.
inline constexpr int kConsoleEm[kConsoleRoleCount][3] = {{14, 15, 16}, {15, 16, 18}, {17, 19, 21}, {22, 24, 26},
                                                         {22, 24, 26}, {13, 15, 15}, {13, 14, 16}, {12, 12, 13},
                                                         {12, 12, 13}, {12, 12, 13}};
} // namespace detail

constexpr TypeToken consoleToken(ConsoleRole role, Density d, TextScale s) noexcept
{
    const int base = detail::kConsoleEm[static_cast<int>(role)][detail::densityColumn(d)];
    TypeToken t{scaledEmPx(base, s), true, false, false, 0.0f};
    switch (role)
    {
    case ConsoleRole::Brand:
        t.uppercase = true;
        t.trackingEm = 0.14f;
        break;
    case ConsoleRole::CueTitle:
        t.trackingEm = -0.01f;
        break;
    case ConsoleRole::ChannelName:
        t.trackingEm = -0.02f;
        break;
    case ConsoleRole::ChannelNumber:
    case ConsoleRole::DbReadout:
        t.mono = true;
        break;
    case ConsoleRole::ModeLabel:
        t.uppercase = true;
        t.trackingEm = 0.05f;
        break;
    case ConsoleRole::ButtonCaps:
        t.uppercase = true;
        t.trackingEm = 0.08f;
        break;
    case ConsoleRole::Stat:
        t.mono = true;
        t.strong = false;
        break;
    case ConsoleRole::Caption:
        t.strong = false;
        break;
    case ConsoleRole::TableHeader:
        t.uppercase = true;
        t.trackingEm = 0.10f;
        break;
    }
    return t;
}

} // namespace backlinedsp::ui
