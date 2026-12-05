#pragma once

#include "backlinedsp/ui/ThemeTokens.h"

#include <array>
#include <bit>
#include <cstdint>
#include <optional>
#include <string_view>

// WS-072 (ADR-0010, anexo B): tokens de color v2, puros (sin JUCE). Es, junto con ThemeTokens.h, el único lugar donde
// viven colores literales. Los nombres son los del anexo. Todo texto da 4,5:1 o más sobre las cuatro superficies
// (`bg`, `surface`, `surface2`, `surface3`) y todo borde, foco y zona de medidor 3:1 o más; lo comprueba
// `Ws072Tests.cpp` recalculando `contrastRatio` de ThemeTokens.h.
namespace backlinedsp::ui
{
struct TokenSet
{
    std::uint32_t bg, surface, surface2, surface3; // fondo, tiras, tarjetas, controles
    std::uint32_t line, lineStrong;                // separador decorativo; foco sin ámbar, destino de arrastre
    std::uint32_t fg, fg2, fg3;                    // texto principal, secundario, leyendas
    std::uint32_t accent, onAccent, accentText, accentTint;
    std::uint32_t ok, okText;
    std::uint32_t danger, dangerText, dangerFill, onDanger;
    std::uint32_t bypass, onBypass, bypassText;
    std::uint32_t lock, onLock, lockText;
    std::uint32_t meterTrack; // pozo del medidor, igual en los dos temas
    std::uint32_t meterWarn;  // zona ámbar del medidor: ya no es el acento (WS-116 b)
};

// Los valores de los cinco temas viven en tools/themes/themes.json y de ahí los genera tools/gen-themes.py
// (ThemeData.generated.h); es la misma fuente de los que lee el remoto web (WS-116 b).
static_assert(sizeof(TokenSet) == sizeof(std::uint32_t) * gen::kTokenCount, "TokenSet: un campo por token generado");

constexpr TokenSet tokensFor(ThemeMode m) noexcept
{
    std::array<std::uint32_t, gen::kTokenCount> words{};
    for (int i = 0; i < gen::kTokenCount; ++i)
        words[static_cast<std::size_t>(i)] = gen::kTokens[themeIndex(m)][i];
    return std::bit_cast<TokenSet>(words);
}

/// Clásico oscuro y clásico claro de la v2 (ADR-0010), sin cambios de valor.
constexpr TokenSet darkTokens() noexcept
{
    return tokensFor(ThemeMode::Dark);
}

constexpr TokenSet lightTokens() noexcept
{
    return tokensFor(ThemeMode::Light);
}

/// Zonas del medidor (verde, ámbar, rojo). Cada tema nuevo trae su propio ámbar (`meterWarn`), así el medidor no
/// depende del acento. Los dos clásicos mantienen la regla v2: tonos del oscuro en los dos (el ámbar es su acento).
struct MeterZones
{
    std::uint32_t ok, warn, danger;
};

/// Tokens con los que se pinta un medidor: los del propio tema, salvo el clásico claro, que usa los del oscuro.
constexpr TokenSet meterTokensFor(ThemeMode m) noexcept
{
    return tokensFor(isLightTheme(m) ? ThemeMode::Dark : m);
}

constexpr MeterZones meterZonesFor(ThemeMode m) noexcept
{
    const TokenSet t = meterTokensFor(m);
    return {t.ok, t.meterWarn, t.danger};
}

/// Reglas de acabado de un tema como datos (WS-116 b): ningún componente decide por nombre de tema, todos leen esto.
/// `radiusCard`/`radiusStrip` en 0 significan «el de la densidad» (v2).
struct Finish
{
    int radiusCard, radiusStrip;
    int cardBorderPx;    ///< borde de tarjetas y tiras (0 = sin borde: la capa se distingue por el tono)
    int controlBorderPx; ///< borde de botones, tirador del fader y cajas de control
    int reliefPct;       ///< línea superior de luz en los controles, en % de opacidad (0 = plano)
    int valueScalePct;   ///< escala de los valores operables (Escenario: 120)
    bool meterSegmented;
    int meterSegPx, meterGapPx;
    bool neutralFill;         ///< barras de parámetro y vástago de fader en `fg2`; el acento sólo al arrastrar
    bool invertSelection;     ///< la selección invierte el control (relleno de acento, tinta `onAccent`)
    int iconStrokePct;        ///< peso del trazo de los iconos (Escenario: 125)
    int faderGrooves;         ///< ranuras en la cabeza del fader
    bool controlBorderStrong; ///< el borde de los controles es `lineStrong` (si no, `line`)
};

constexpr Finish finishFor(ThemeMode m) noexcept
{
    const int* f = gen::kFinish[themeIndex(m)];
    return {f[0], f[1], f[2], f[3], f[4], f[5], f[6] != 0, f[7], f[8], f[9] != 0, f[10] != 0, f[11], f[12], f[13] != 0};
}

/// Valor de un token por su nombre del anexo B («bg», «fg3», «dangerFill», ...). `nullopt` si no existe.
constexpr std::optional<std::uint32_t> tokenByName(const TokenSet& t, std::string_view name) noexcept
{
    struct Entry
    {
        std::string_view name;
        std::uint32_t TokenSet::* member;
    };
    constexpr Entry entries[] = {{"bg", &TokenSet::bg},
                                 {"surface", &TokenSet::surface},
                                 {"surface2", &TokenSet::surface2},
                                 {"surface3", &TokenSet::surface3},
                                 {"line", &TokenSet::line},
                                 {"lineStrong", &TokenSet::lineStrong},
                                 {"fg", &TokenSet::fg},
                                 {"fg2", &TokenSet::fg2},
                                 {"fg3", &TokenSet::fg3},
                                 {"accent", &TokenSet::accent},
                                 {"onAccent", &TokenSet::onAccent},
                                 {"accentText", &TokenSet::accentText},
                                 {"accentTint", &TokenSet::accentTint},
                                 {"ok", &TokenSet::ok},
                                 {"okText", &TokenSet::okText},
                                 {"danger", &TokenSet::danger},
                                 {"dangerText", &TokenSet::dangerText},
                                 {"dangerFill", &TokenSet::dangerFill},
                                 {"onDanger", &TokenSet::onDanger},
                                 {"bypass", &TokenSet::bypass},
                                 {"onBypass", &TokenSet::onBypass},
                                 {"bypassText", &TokenSet::bypassText},
                                 {"lock", &TokenSet::lock},
                                 {"onLock", &TokenSet::onLock},
                                 {"lockText", &TokenSet::lockText},
                                 {"meterTrack", &TokenSet::meterTrack},
                                 {"meterWarn", &TokenSet::meterWarn}};
    for (const auto& e : entries)
        if (e.name == name)
            return t.*(e.member);
    return std::nullopt;
}

/// Mapa de compatibilidad (WS-072): cada nombre de la paleta v1 (`Palette` de ThemeTokens.h) con su token sucesor v2.
/// Las pantallas actuales siguen leyendo `Palette` con sus valores de siempre, así que no cambia nada de lo que se
/// pinta; el mapa guía la migración de las pantallas (S3) y se retira con ellas. Dos nombres v1 pasan a un mismo token
/// cuando la v2 los unifica (`selection` y `solo` son `accent`).
struct CompatEntry
{
    std::string_view legacy;
    std::string_view v2;
};

inline constexpr std::array<CompatEntry, 17> kCompatMap = {{{"background", "bg"},
                                                            {"surface", "surface"},
                                                            {"surfaceRaised", "surface3"},
                                                            {"outline", "lineStrong"},
                                                            {"textPrimary", "fg"},
                                                            {"textSecondary", "fg2"},
                                                            {"textOnAccent", "onAccent"},
                                                            {"selection", "accent"},
                                                            {"bypass", "bypass"},
                                                            {"safe", "lock"},
                                                            {"mute", "dangerFill"},
                                                            {"solo", "accent"},
                                                            {"meterBackground", "meterTrack"},
                                                            {"meterGreen", "ok"},
                                                            {"meterAmber", "meterWarn"},
                                                            {"meterRed", "danger"},
                                                            {"warning", "bypass"}}};

/// Tinta de los rellenos de canal y de familia (iguales en los dos temas).
inline constexpr std::uint32_t kFillInk = 0xFF111111;

/// 12 colores de canal (anexo B), rellenos con tinta `kFillInk`. Un color de sesión fuera de la paleta se respeta.
inline constexpr std::array<std::uint32_t, 12> kChannelColours = {0xFFF2B53A, 0xFFEF5A4C, 0xFFFF9F3A, 0xFFF2D13C,
                                                                  0xFF9BD35A, 0xFF4FD18B, 0xFF3CC8B4, 0xFF5EC8D8,
                                                                  0xFF5AA2FF, 0xFF8B93FF, 0xFFA78BFA, 0xFFF07AB8};

/// Los 12 colores de canal que ofrece cada tema para canales nuevos o al elegir color. `kChannelColours` es el banco
/// v2 (el de los dos clásicos). Las sesiones guardan el valor `#RRGGBB` y nunca se reasignan: cambiar de tema no toca
/// el color de un canal ya guardado (WS-116 b, CA-b2).
constexpr std::array<std::uint32_t, 12> channelColoursFor(ThemeMode m) noexcept
{
    std::array<std::uint32_t, 12> out{};
    for (std::size_t i = 0; i < out.size(); ++i)
        out[i] = gen::kChannelColours[themeIndex(m)][i];
    return out;
}

/// 8 familias de plugin (anexo B). La familia sale de la categoría del catálogo (`pluginFamily`, PluginFamily.h).
enum class PluginFamily : std::uint8_t
{
    Dynamics,
    EqFilter,
    Reverb,
    DelayMod,
    Saturation,
    Pitch,
    Utility,
    Other
};

inline constexpr std::array<std::uint32_t, 8> kFamilyColours = {0xFFFFB27A, 0xFF8AD1FF, 0xFFD9B8FF, 0xFFF5A6D6,
                                                                0xFFF0C9A0, 0xFFFFD37A, 0xFFB3C1CF, 0xFFC9D4E0};

/// Familia del banco v2 (los clásicos); `familyColour(mode, f)` da la del tema activo.
constexpr std::uint32_t familyColour(PluginFamily f) noexcept
{
    return kFamilyColours[static_cast<std::size_t>(f)];
}

constexpr std::uint32_t familyColour(ThemeMode m, PluginFamily f) noexcept
{
    return gen::kFamilyColours[themeIndex(m)][static_cast<std::size_t>(f)];
}

/// Tiempos del anexo B, en milisegundos (el medidor, en Hz).
namespace timing
{
inline constexpr int transitionMs = 120;
inline constexpr int meterHz = 30;
inline constexpr int peakHoldMs = 1500;
inline constexpr int clipHoldMs = 2000;
inline constexpr int noticeMs = 4000;
inline constexpr int noticeWithActionMs = 12000;
inline constexpr int longPressMs = 500;
inline constexpr int holdToConfirmMs = 1000;
} // namespace timing

/// Un par de colores con el contraste mínimo que exige el ADR-0010 (4,5 texto; 3,0 bordes, foco y gráficos).
struct ContrastPair
{
    const char* name;
    std::uint32_t fg;
    std::uint32_t bg;
    double minimum;
};

/// Todos los pares del anexo B para un tema: texto sobre las 4 superficies, tintas sobre rellenos, bordes y foco sobre
/// las 4 superficies, zonas del medidor sobre el pozo, tintas sobre canales y familias. Unos 70 pares.
inline constexpr std::size_t kMaxContrastPairs = 96;
struct ContrastPairList
{
    std::array<ContrastPair, kMaxContrastPairs> items{};
    std::size_t count = 0;
};

constexpr ContrastPairList contrastPairs(ThemeMode mode) noexcept
{
    const TokenSet t = tokensFor(mode);
    const MeterZones zones = meterZonesFor(mode);
    ContrastPairList out;
    const auto add = [&out](const char* name, std::uint32_t fg, std::uint32_t bg, double min)
    { out.items[out.count++] = ContrastPair{name, fg, bg, min}; };
    const std::uint32_t surfaces[4] = {t.bg, t.surface, t.surface2, t.surface3};
    struct Named
    {
        const char* name;
        std::uint32_t colour;
    };
    const Named texts[] = {{"fg", t.fg},
                           {"fg2", t.fg2},
                           {"fg3", t.fg3},
                           {"accentText", t.accentText},
                           {"okText", t.okText},
                           {"dangerText", t.dangerText},
                           {"bypassText", t.bypassText},
                           {"lockText", t.lockText}};
    for (const auto& n : texts)
        for (int i = 0; i < 4; ++i)
            add(n.name, n.colour, surfaces[i], 4.5);
    // Cabecera de tarjeta abierta y destino de soltar: texto sobre `accentTint`.
    add("fg/accentTint", t.fg, t.accentTint, 4.5);
    add("fg2/accentTint", t.fg2, t.accentTint, 4.5);
    add("fg3/accentTint", t.fg3, t.accentTint, 4.5);
    add("accentText/accentTint", t.accentText, t.accentTint, 4.5);
    add("onAccent/accent", t.onAccent, t.accent, 4.5);
    add("onDanger/dangerFill", t.onDanger, t.dangerFill, 4.5);
    add("onBypass/bypass", t.onBypass, t.bypass, 4.5);
    add("onLock/lock", t.onLock, t.lock, 4.5);
    const Named borders[] = {{"lineStrong", t.lineStrong}, {"accent", t.accent}};
    for (const auto& n : borders)
        for (int i = 0; i < 4; ++i)
            add(n.name, n.colour, surfaces[i], 3.0);
    // Zonas del medidor sobre el pozo `meterTrack`: cada tema nuevo con su `meterWarn`; los clásicos, los tonos del
    // oscuro.
    add("meter ok", zones.ok, t.meterTrack, 3.0);
    add("meter warn", zones.warn, t.meterTrack, 3.0);
    add("meter danger", zones.danger, t.meterTrack, 3.0);
    // Foco y borde de control sobre las superficies (3:1) ya están en `lineStrong` y `accent`; el medidor en reposo
    // (`line` es decorativo y no se exige).
    // Tintas sobre los rellenos de canal y de familia.
    for (const auto c : channelColoursFor(mode))
        add("tinta/canal", kFillInk, c, 4.5);
    for (std::size_t f = 0; f < kFamilyColours.size(); ++f)
        add("tinta/familia", kFillInk, familyColour(mode, static_cast<PluginFamily>(f)), 4.5);
    return out;
}
} // namespace backlinedsp::ui
