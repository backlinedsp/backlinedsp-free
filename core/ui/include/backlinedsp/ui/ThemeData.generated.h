// GENERADO por tools/gen-themes.py desde tools/themes/themes.json. NO EDITAR A MANO (WS-116 b).
// Datos puros (sin JUCE ni otros encabezados): `ThemeTokens.h` y `DesignTokens.h` los convierten en `Palette`,
// `TokenSet` y `Finish`. El orden de los temas es el de `enum class ThemeMode`.
#pragma once

#include <cstdint>

namespace backlinedsp::ui::gen
{
inline constexpr int kThemeCount = 5;
inline constexpr int kTokenCount = 27;
inline constexpr int kLegacyCount = 17;
inline constexpr int kFinishCount = 14;

inline constexpr const char* kThemeIds[kThemeCount] = {"dark", "light", "estudio", "escenario", "consola"};
inline constexpr const char* kThemeLabels[kThemeCount] = {"Clásico oscuro", "Clásico claro", "Estudio", "Escenario",
                                                          "Consola"};
inline constexpr const char* kTokenNames[kTokenCount] = {
    "bg",       "surface",  "surface2",   "surface3",   "line", "lineStrong", "fg",       "fg2",        "fg3",
    "accent",   "onAccent", "accentText", "accentTint", "ok",   "okText",     "danger",   "dangerText", "dangerFill",
    "onDanger", "bypass",   "onBypass",   "bypassText", "lock", "onLock",     "lockText", "meterTrack", "meterWarn"};
inline constexpr const char* kFinishNames[kFinishCount] = {
    "radiusCard",      "radiusStrip",    "cardBorderPx", "controlBorderPx",    "reliefPct",
    "valueScalePct",   "meterSegmented", "meterSegPx",   "meterGapPx",         "neutralFill",
    "invertSelection", "iconStrokePct",  "faderGrooves", "controlBorderStrong"};

// 27 tokens por tema, en el orden de kTokenNames (= campos de TokenSet).
inline constexpr std::uint32_t kTokens[kThemeCount][kTokenCount] = {
    {0xFF0B0C0E, 0xFF131519, 0xFF1A1D22, 0xFF23272E, 0xFF2D3139, 0xFF6F7682, 0xFFE6E8EC,
     0xFFB3B9C3, 0xFF8F95A0, 0xFFF2B53A, 0xFF14100A, 0xFFF2B53A, 0xFF2B2924, 0xFF7BE88A,
     0xFF7BE88A, 0xFFFF4B3E, 0xFFFF6A5E, 0xFFFF4B3E, 0xFF0B0C0E, 0xFFFFA726, 0xFF14100A,
     0xFFFFA726, 0xFFA78BFA, 0xFF14100A, 0xFFA78BFA, 0xFF000000, 0xFFFFA726}, // dark
    {0xFFECEDEF, 0xFFFFFFFF, 0xFFF4F5F6, 0xFFE3E5E8, 0xFFD0D3D8, 0xFF737A85, 0xFF0F1114,
     0xFF454B54, 0xFF5A616B, 0xFFB07800, 0xFF1A1304, 0xFF8A5A00, 0xFFEFEBE2, 0xFF1F9D5C,
     0xFF146F41, 0xFFD6382A, 0xFFB42318, 0xFFC42F22, 0xFFFFFFFF, 0xFFF08C00, 0xFF1A1304,
     0xFF9C4806, 0xFF7C5CD6, 0xFFFFFFFF, 0xFF6544C4, 0xFF000000, 0xFFFFA726}, // light
    {0xFF0C0C0D, 0xFF141415, 0xFF1C1C1E, 0xFF272729, 0xFF2C2C2F, 0xFF77777D, 0xFFECECEE,
     0xFFB0B0B6, 0xFF9A9AA1, 0xFF4CC3D9, 0xFF04171A, 0xFF4CC3D9, 0xFF1C2A2D, 0xFF5BC489,
     0xFF5BC489, 0xFFE5534B, 0xFFF27D75, 0xFFC42F27, 0xFFFFFFFF, 0xFFD9A441, 0xFF171005,
     0xFFD9A441, 0xFFA9A3EA, 0xFF121022, 0xFFA9A3EA, 0xFF09090A, 0xFFD9A441}, // estudio
    {0xFF000000, 0xFF0A0A0A, 0xFF151515, 0xFF222222, 0xFF333333, 0xFF8C8C8C, 0xFFFFFFFF,
     0xFFD6D6D6, 0xFFB8B8B8, 0xFFF2F2F2, 0xFF000000, 0xFFFFFFFF, 0xFF262626, 0xFF66FFA6,
     0xFF66FFA6, 0xFFFF3B30, 0xFFFF7A70, 0xFFD3201A, 0xFFFFFFFF, 0xFFFFB000, 0xFF000000,
     0xFFFFB000, 0xFFB794FF, 0xFF000000, 0xFFB794FF, 0xFF000000, 0xFFFFB000}, // escenario
    {0xFF131211, 0xFF1B1A18, 0xFF252321, 0xFF312E2B, 0xFF353230, 0xFF7F786F, 0xFFEDE9E2,
     0xFFB5AEA4, 0xFF9D968C, 0xFFEE6A3C, 0xFF150A05, 0xFFF5835A, 0xFF2D2420, 0xFF5CC27D,
     0xFF5CC27D, 0xFFE5493F, 0xFFF2786E, 0xFFC23025, 0xFFFFFFFF, 0xFFE3B23C, 0xFF181209,
     0xFFE3B23C, 0xFF7AA6E6, 0xFF0E1520, 0xFF7AA6E6, 0xFF0C0B0A, 0xFFE3B23C}, // consola
};

// Campos de `Palette` (v1) derivados con el mapa de compatibilidad (anexo C del documento de identidad v3).
inline constexpr std::uint32_t kLegacyPalette[kThemeCount][kLegacyCount] = {
    {0xFF0B0C0E, 0xFF131519, 0xFF23272E, 0xFF6F7682, 0xFFE6E8EC, 0xFFB3B9C3, 0xFF14100A, 0xFFF2B53A, 0xFFFFA726,
     0xFFA78BFA, 0xFFFF4B3E, 0xFFF2B53A, 0xFF000000, 0xFF7BE88A, 0xFFFFA726, 0xFFFF4B3E, 0xFFFFA726}, // dark
    {0xFFECEDEF, 0xFFFFFFFF, 0xFFE3E5E8, 0xFF737A85, 0xFF0F1114, 0xFF454B54, 0xFF1A1304, 0xFFB07800, 0xFFF08C00,
     0xFF7C5CD6, 0xFFC42F22, 0xFFB07800, 0xFF000000, 0xFF1F9D5C, 0xFFFFA726, 0xFFD6382A, 0xFFF08C00}, // light
    {0xFF0C0C0D, 0xFF141415, 0xFF272729, 0xFF77777D, 0xFFECECEE, 0xFFB0B0B6, 0xFF04171A, 0xFF4CC3D9, 0xFFD9A441,
     0xFFA9A3EA, 0xFFC42F27, 0xFF4CC3D9, 0xFF09090A, 0xFF5BC489, 0xFFD9A441, 0xFFE5534B, 0xFFD9A441}, // estudio
    {0xFF000000, 0xFF0A0A0A, 0xFF222222, 0xFF8C8C8C, 0xFFFFFFFF, 0xFFD6D6D6, 0xFF000000, 0xFFF2F2F2, 0xFFFFB000,
     0xFFB794FF, 0xFFD3201A, 0xFFF2F2F2, 0xFF000000, 0xFF66FFA6, 0xFFFFB000, 0xFFFF3B30, 0xFFFFB000}, // escenario
    {0xFF131211, 0xFF1B1A18, 0xFF312E2B, 0xFF7F786F, 0xFFEDE9E2, 0xFFB5AEA4, 0xFF150A05, 0xFFEE6A3C, 0xFFE3B23C,
     0xFF7AA6E6, 0xFFC23025, 0xFFEE6A3C, 0xFF0C0B0A, 0xFF5CC27D, 0xFFE3B23C, 0xFFE5493F, 0xFFE3B23C}, // consola
};

inline constexpr std::uint32_t kChannelColours[kThemeCount][12] = {
    {0xFFF2B53A, 0xFFEF5A4C, 0xFFFF9F3A, 0xFFF2D13C, 0xFF9BD35A, 0xFF4FD18B, 0xFF3CC8B4, 0xFF5EC8D8, 0xFF5AA2FF,
     0xFF8B93FF, 0xFFA78BFA, 0xFFF07AB8}, // dark
    {0xFFF2B53A, 0xFFEF5A4C, 0xFFFF9F3A, 0xFFF2D13C, 0xFF9BD35A, 0xFF4FD18B, 0xFF3CC8B4, 0xFF5EC8D8, 0xFF5AA2FF,
     0xFF8B93FF, 0xFFA78BFA, 0xFFF07AB8}, // light
    {0xFF4CC3D9, 0xFFE5534B, 0xFFD9A441, 0xFFE6D35A, 0xFF9CCB6A, 0xFF5BC489, 0xFF45C2AE, 0xFF6FB6E8, 0xFF6C9CF0,
     0xFF8F93F0, 0xFFA9A3EA, 0xFFE585B4}, // estudio
    {0xFFFFD400, 0xFFFF3B30, 0xFFFF8A00, 0xFFFFF04D, 0xFF8BE34D, 0xFF00E676, 0xFF19E0C0, 0xFF28D4FF, 0xFF3D8BFF,
     0xFF7C7CFF, 0xFFB794FF, 0xFFFF5CB0}, // escenario
    {0xFFEE6A3C, 0xFFE5493F, 0xFFE3B23C, 0xFFF0D060, 0xFFA3C964, 0xFF5CC27D, 0xFF3FBFA6, 0xFF56B8D0, 0xFF6A9FE0,
     0xFF8C92E6, 0xFFB08AE0, 0xFFE57AA8}, // consola
};
inline constexpr std::uint32_t kFamilyColours[kThemeCount][8] = {
    {0xFFFFB27A, 0xFF8AD1FF, 0xFFD9B8FF, 0xFFF5A6D6, 0xFFF0C9A0, 0xFFFFD37A, 0xFFB3C1CF, 0xFFC9D4E0}, // dark
    {0xFFFFB27A, 0xFF8AD1FF, 0xFFD9B8FF, 0xFFF5A6D6, 0xFFF0C9A0, 0xFFFFD37A, 0xFFB3C1CF, 0xFFC9D4E0}, // light
    {0xFFE29A62, 0xFF6FB6E8, 0xFFA99BE8, 0xFFE58DB3, 0xFFCFAE82, 0xFFE0C25F, 0xFF9FB0BE, 0xFFBCC4CC}, // estudio
    {0xFFFF9A3D, 0xFF4DD0FF, 0xFFC59BFF, 0xFFFF6FB8, 0xFFFFC979, 0xFFFFF04D, 0xFFB8C7D6, 0xFFE0E0E0}, // escenario
    {0xFFE8895A, 0xFF7FB7DE, 0xFFB89AE0, 0xFFE598B8, 0xFFD8B07A, 0xFFE8C15A, 0xFFA9B3BB, 0xFFC3C8CC}, // consola
};

// Reglas de acabado por tema, en el orden de kFinishNames (0 en un radio = el de la densidad).
inline constexpr int kFinish[kThemeCount][kFinishCount] = {
    {2, 2, 1, 1, 0, 100, 1, 3, 1, 0, 0, 100, 0, 0},  // dark
    {2, 2, 1, 1, 0, 100, 1, 3, 1, 0, 0, 100, 0, 0},  // light
    {3, 4, 0, 1, 0, 100, 1, 2, 1, 1, 0, 100, 0, 1},  // estudio
    {2, 2, 2, 2, 0, 120, 0, 0, 0, 0, 1, 125, 0, 1},  // escenario
    {4, 6, 1, 1, 12, 100, 1, 3, 1, 1, 0, 100, 2, 0}, // consola
};
} // namespace backlinedsp::ui::gen
