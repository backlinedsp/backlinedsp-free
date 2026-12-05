// WS-072: sistema de diseño v2 (ADR-0010). Lógica pura, sin JUCE: contraste de los tokens, escala tipográfica,
// métricas, familia y glifo de plugin, datos de iconos, formato de dB. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/DesignText.h"
#include "backlinedsp/ui/DesignTokens.h"
#include "backlinedsp/ui/IconData.h"
#include "backlinedsp/ui/LayoutMetrics.h"
#include "backlinedsp/ui/PluginFamily.h"
#include "backlinedsp/ui/TypeScale.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdio>
#include <set>
#include <string>

using namespace backlinedsp::ui;

namespace
{
constexpr Density kDensities[] = {Density::Compact, Density::Normal, Density::Touch};
constexpr TextScale kScales[] = {TextScale::Normal, TextScale::Large, TextScale::XLarge};

std::string describe(const ContrastPair& p, double ratio)
{
    char buf[160];
    std::snprintf(buf, sizeof buf, "%s: fg=%08x bg=%08x ratio=%.2f min=%.1f", p.name, p.fg, p.bg, ratio, p.minimum);
    return buf;
}
} // namespace

TEST_CASE("ws072 tokens: every contrast pair of the ADR holds in both themes", "[ws072][tokens]")
{
    for (const auto mode : {ThemeMode::Dark, ThemeMode::Light})
    {
        const auto list = contrastPairs(mode);
        CHECK(list.count >= 60);
        for (std::size_t i = 0; i < list.count; ++i)
        {
            const auto& p = list.items[i];
            const double ratio = contrastRatio(p.fg, p.bg);
            INFO((mode == ThemeMode::Dark ? "oscuro " : "claro ") << describe(p, ratio));
            CHECK(ratio >= p.minimum);
        }
    }
}

TEST_CASE("ws072 tokens: values of the ADR annex B and the corrected prototype colours", "[ws072][tokens]")
{
    const auto d = darkTokens();
    const auto l = lightTokens();
    // WS-180 (a): el clásico oscuro es el carbón neutro de la dirección A.
    CHECK(d.bg == 0xFF0B0C0E);
    CHECK(d.surface == 0xFF131519);
    CHECK(d.surface2 == 0xFF1A1D22);
    CHECK(d.surface3 == 0xFF23272E);
    CHECK(d.fg3 == 0xFF8F95A0);
    CHECK(l.accent == 0xFFB07800); // el blanco sobre #c98a00 daba 2,95:1
    CHECK(l.accentText == 0xFF8A5A00);
    CHECK(d.dangerFill == 0xFFFF4B3E); // rojo de A: pánico y mute
    CHECK(d.lineStrong == 0xFF6F7682);
    CHECK(l.lineStrong == 0xFF737A85);
    CHECK(d.meterTrack == l.meterTrack); // el pozo del medidor es igual en los dos temas
    CHECK(d.meterTrack == 0xFF000000);
    CHECK(kChannelColours.size() == 12);
    CHECK(kFamilyColours.size() == 8);
    CHECK(tokensFor(ThemeMode::Dark).bg == d.bg);
    CHECK(tokensFor(ThemeMode::Light).bg == l.bg);
    // accentTint = accent al 8 % sobre surface2 (+-1 por redondeo).
    const auto channel = [](std::uint32_t c, int shift) { return static_cast<int>((c >> shift) & 0xFFu); };
    for (const auto* t : {&d, &l})
        for (const int shift : {16, 8, 0})
        {
            const double expected = 0.08 * channel(t->accent, shift) + 0.92 * channel(t->surface2, shift);
            CHECK(std::abs(channel(t->accentTint, shift) - expected) <= 1.5);
        }
}

TEST_CASE("ws072 type: the scale of the annex B per role and density", "[ws072][type]")
{
    struct Row
    {
        TypeRole role;
        int c, n, t;
        bool strong, mono;
    };
    const Row rows[] = {{TypeRole::ValueLarge, 20, 22, 26, true, true}, {TypeRole::Title, 16, 18, 20, true, false},
                        {TypeRole::Value, 16, 18, 20, true, true},      {TypeRole::Heading, 15, 16, 18, true, false},
                        {TypeRole::Body, 13, 14, 15, false, false},     {TypeRole::BodyStrong, 13, 14, 15, true, false},
                        {TypeRole::ValueSmall, 12, 13, 14, true, true}, {TypeRole::Caption, 12, 12, 13, false, false},
                        {TypeRole::Label, 11, 11, 12, true, false}};
    for (const auto& r : rows)
    {
        CHECK(typeToken(r.role, Density::Compact, TextScale::Normal).emPx == r.c);
        CHECK(typeToken(r.role, Density::Normal, TextScale::Normal).emPx == r.n);
        CHECK(typeToken(r.role, Density::Touch, TextScale::Normal).emPx == r.t);
        CHECK(typeToken(r.role, Density::Normal, TextScale::Normal).strong == r.strong);
        CHECK(typeToken(r.role, Density::Normal, TextScale::Normal).mono == r.mono);
    }
    const auto label = typeToken(TypeRole::Label, Density::Normal, TextScale::Normal);
    CHECK(label.uppercase);
    CHECK(label.trackingEm == 0.08f);
}

TEST_CASE("ws072 type: scaled sizes round, never go below 12 px of em (11 for labels) and lines are ceil(1.3 em)",
          "[ws072][type]")
{
    // Normal 14 -> 16 (1,15) y 18 (1,3); Compacto 13 -> 15 y 17; 15 -> 17 y 20.
    CHECK(typeToken(TypeRole::Body, Density::Normal, TextScale::Large).emPx == 16);
    CHECK(typeToken(TypeRole::Body, Density::Normal, TextScale::XLarge).emPx == 18);
    CHECK(typeToken(TypeRole::Body, Density::Compact, TextScale::XLarge).emPx == 17);
    CHECK(typeToken(TypeRole::Body, Density::Touch, TextScale::Large).emPx == 17);
    CHECK(typeToken(TypeRole::Body, Density::Touch, TextScale::XLarge).emPx == 20);
    for (const auto d : kDensities)
        for (const auto s : kScales)
            for (int r = 0; r < kTypeRoleCount; ++r)
            {
                const auto role = static_cast<TypeRole>(r);
                const auto t = typeToken(role, d, s);
                CHECK(t.emPx >= (role == TypeRole::Label ? 11 : 12));
                CHECK(lineHeight(role, d, s) == static_cast<int>(std::ceil(1.3 * t.emPx - 1e-9)));
            }
    CHECK(lineHeight(TypeRole::BodyStrong, Density::Normal, TextScale::Normal) == 19); // ceil(18,2)
    CHECK(lineHeightForEm(10) == 13);
}

TEST_CASE("ws072 metrics: card heights, glyphs and chrome of the ADR (Normal text)", "[ws072][metrics]")
{
    const auto c = layoutFor(Density::Compact, TextScale::Normal);
    const auto n = layoutFor(Density::Normal, TextScale::Normal);
    const auto t = layoutFor(Density::Touch, TextScale::Normal);
    CHECK(c.ctl == 32);
    CHECK(n.ctl == 44);
    CHECK(t.ctl == 56);
    // WS-180 (b): el módulo de plugin mide ctl + 20 (antes la tarjeta de la v2: 45 / 56 / 68); la fila de la biblioteca
    // conserva la altura de siempre en `libraryRow`.
    CHECK(c.cardFull == 56);
    CHECK(n.cardFull == 64);
    CHECK(t.cardFull == 76);
    CHECK(c.libraryRow == 45);
    CHECK(n.libraryRow == 56);
    CHECK(t.libraryRow == 68);
    CHECK(c.cardCompact == 32);
    CHECK(n.cardCompact == 44);
    CHECK(t.cardCompact == 56);
    CHECK(c.glyphFull == 33);
    CHECK(n.glyphFull == 44);
    CHECK(t.glyphFull == 56);
    CHECK(c.glyphCompact == 20);
    CHECK(n.glyphCompact == 32);
    CHECK(t.glyphCompact == 44);
    CHECK(c.thumbWidth == 44);
    CHECK(n.thumbWidth == 59);
    CHECK(t.thumbWidth == 75);
    CHECK(c.stripMinWidth == 200);
    CHECK(n.stripMinWidth == 200);
    CHECK(t.stripMinWidth == 220);
    CHECK(c.paramMin == 112);
    CHECK(n.paramMin == 120);
    CHECK(t.paramMin == 132);
    CHECK(c.textMin == 78);
    CHECK(n.textMin == 84);
    CHECK(t.textMin == 90);
    CHECK(outWidth(c, 2) == 104);
    CHECK(outWidth(n, 2) == 144);
    CHECK(outWidth(t, 2) == 184);
    CHECK(windowChrome(c) == 88);
    CHECK(windowChrome(n) == 136);
    CHECK(windowChrome(t) == 168);
    CHECK(stripChrome(c) == 105);
    CHECK(stripChrome(n) == 142);
    CHECK(stripChrome(t) == 178);
    CHECK(n.radiusCard == 8);
    CHECK(n.radiusStrip == 12);
    CHECK(n.faderMin == 2 * 44 + 2 * 8);
    CHECK(n.faderMax == 6 * 44);
    CHECK(n.channelBar == 4);
}

TEST_CASE("ws072 metrics: the control height rule of the ADR replaces the one of WS-085", "[ws072][metrics]")
{
    // Compacto con «Muy grande» = 35 px; Normal y Tactil no cambian con ninguna escala.
    CHECK(layoutFor(Density::Compact, TextScale::XLarge).ctl == 35);
    CHECK(layoutFor(Density::Compact, TextScale::Large).ctl == 32);
    for (const auto s : kScales)
    {
        CHECK(layoutFor(Density::Normal, s).ctl == 44);
        CHECK(layoutFor(Density::Touch, s).ctl == 56);
        CHECK(metricsFor(Density::Normal, s).controlHeight == 44);
        CHECK(metricsFor(Density::Touch, s).controlHeight == 56);
    }
    CHECK(metricsFor(Density::Compact, TextScale::XLarge).controlHeight == 35);
    // El módulo lleno de Normal pasa a 68 px con «Muy grande» (antes 57: la tarjeta de la v2) y el compacto no cambia;
    // la fila de la biblioteca sigue en 57.
    CHECK(layoutFor(Density::Normal, TextScale::XLarge).cardFull == 68);
    CHECK(layoutFor(Density::Normal, TextScale::XLarge).libraryRow == 57);
    CHECK(layoutFor(Density::Normal, TextScale::XLarge).cardCompact == 44);
    for (const auto d : kDensities)
        for (const auto s : kScales)
        {
            const auto m = layoutFor(d, s);
            CHECK(m.ctl >= baseMetricsFor(d).controlHeight); // nunca por debajo de la densidad
            CHECK(m.cardFull >= m.ctl + 20);
            CHECK(m.libraryRow >= m.ctl + 12);
            CHECK(m.cardCompact == m.ctl);
            CHECK(m.glyphFull == m.libraryRow - 12);
            CHECK(m.faderMin < m.faderMax);
            CHECK(m.textMin == 6 * typeToken(TypeRole::BodyStrong, d, s).emPx);
        }
    // El texto heredado de la v1 (fontHeight) no cambia: las pantallas actuales siguen igual.
    CHECK(metricsFor(Density::Normal, TextScale::XLarge).fontHeight == 18);
    CHECK(metricsFor(Density::Touch, TextScale::XLarge).fontHeight == 21);
}

TEST_CASE("ws072 family: category of the catalogue decides, the name is the fallback", "[ws072][family]")
{
    CHECK(pluginFamily("Fx|Dynamics", "x") == PluginFamily::Dynamics);
    CHECK(pluginFamily("Fx|EQ", "x") == PluginFamily::EqFilter);
    CHECK(pluginFamily("Fx|Filter", "x") == PluginFamily::EqFilter);
    CHECK(pluginFamily("Fx|Reverb", "x") == PluginFamily::Reverb);
    CHECK(pluginFamily("Fx|Spatial", "x") == PluginFamily::Reverb);
    CHECK(pluginFamily("Fx|Delay", "x") == PluginFamily::DelayMod);
    CHECK(pluginFamily("Fx|Modulation", "x") == PluginFamily::DelayMod);
    CHECK(pluginFamily("Fx|Distortion", "x") == PluginFamily::Saturation);
    CHECK(pluginFamily("Fx|Pitch Shift", "x") == PluginFamily::Pitch);
    CHECK(pluginFamily("Fx|Analyzer", "x") == PluginFamily::Utility);
    CHECK(pluginFamily("Fx|Mastering", "x") == PluginFamily::Utility);
    CHECK(pluginFamily("Instrument|Synth", "Compressor Synth") == PluginFamily::Other); // la categoría manda
    // Rasgos CLAP.
    CHECK(pluginFamily("audio-effect;compressor", "x") == PluginFamily::Dynamics);
    CHECK(pluginFamily("audio-effect;equalizer", "x") == PluginFamily::EqFilter);
    CHECK(pluginFamily("audio-effect;phaser", "x") == PluginFamily::DelayMod);
    CHECK(pluginFamily("audio-effect;pitch-correction", "x") == PluginFamily::Pitch);
    // Sin categoría útil: el nombre.
    CHECK(pluginFamily("", "Compresor Clasico") == PluginFamily::Dynamics);
    CHECK(pluginFamily("Fx", "Reverb Plato") == PluginFamily::Reverb);
    CHECK(pluginFamily("audio-effect", "Tape Echo") == PluginFamily::DelayMod);
    CHECK(pluginFamily("", "Pro-Q 4 EQ") == PluginFamily::EqFilter);
    CHECK(pluginFamily("", "Gain Utility") == PluginFamily::Utility);
    CHECK(pluginFamily("", "Sequencer") == PluginFamily::Other); // «eq» dentro de otra palabra no cuenta
    CHECK(pluginFamily("", "") == PluginFamily::Other);
    // Cada familia tiene color y nombre distintos.
    std::set<std::uint32_t> colours;
    std::set<std::string> names;
    for (int f = 0; f < 8; ++f)
    {
        colours.insert(familyColour(static_cast<PluginFamily>(f)));
        names.insert(familyName(static_cast<PluginFamily>(f)));
    }
    CHECK(colours.size() == 8);
    CHECK(names.size() == 8);
}

TEST_CASE("ws072 glyph: two letters from the name without vendor, format or architecture", "[ws072][glyph]")
{
    CHECK(glyphText("Pro-Q 4", "FabFilter") == "PQ");
    CHECK(glyphText("TDR Nova", "Tokyo Dawn") == "TN");
    CHECK(glyphText("Comp", "") == "CO");
    CHECK(glyphText("FabFilter Pro-Q 4", "FabFilter") == "PQ");
    CHECK(glyphText("Reverb Sala VST3", "") == "RS");
    CHECK(glyphText("Delay x64 (stereo)", "") == "DE");
    CHECK(glyphText("Compresor Cl\xc3\xa1sico", "") == "CC");
    CHECK(glyphText("\xc3\xa1rbol", "") == "\xc3\x81R"); // Latin-1 en mayusculas
    CHECK(glyphText("a", "") == "A");
    CHECK(glyphText("123", "") == "?");
    CHECK(glyphText("", "") == "?");
    CHECK(glyphText("VST3", "") == "?");
}

TEST_CASE("ws072 icons: 47 own icons with the names of the annex D", "[ws072][icons]")
{
    CHECK(kIconCount == 47); // 45 de WS-072 + headphones (WS-141) + minus (WS-142) + eye (WS-155) - live (WS-227)
    CHECK(kIconSpecs.size() == 47);
    std::set<std::string> names;
    for (const auto& spec : kIconSpecs)
    {
        CHECK_FALSE(spec.name.empty());
        CHECK_FALSE(spec.d.empty());
        CHECK(spec.d.front() == 'M'); // cada trazado empieza con un movimiento absoluto
        names.insert(std::string(spec.name));
    }
    CHECK(names.size() == 47); // sin repetidos
    for (const char* expected :
         {"chevronLeft", "chevronRight", "chevronUp",    "chevronDown", "close",   "more",     "back",
          "rack",        "chain",        "snapshots",    "io",          "plugins", "settings", "palette",
          "add",         "remove",       "copy",         "replace",     "move",    "edit",     "search",
          "folder",      "rescan",       "openExternal", "undo",        "bypass",  "lock",     "pin",
          "pinFilled",   "star",         "starFilled",   "warning",     "error",   "info",     "check",
          "loading",     "sidechain",    "send",         "sum",         "latency", "editor",   "genericUi",
          "tablet",      "midi",         "headphones",   "eye"})
        CHECK(names.count(expected) == 1);
    CHECK(iconSpec(Icon::Sum).name == "sum");
    CHECK(iconSpec(Icon::PinFilled).style == IconStyle::FillStroke);
    CHECK(iconSpec(Icon::More).style == IconStyle::Fill);
}

TEST_CASE("ws072 text: dB values use a decimal comma and the typographic minus", "[ws072][text]")
{
    CHECK(formatDbText(-6.2) == "\xe2\x88\x92"
                                "6,2");
    CHECK(formatDbText(-18.0, 1) == "\xe2\x88\x92"
                                    "18,0");
    CHECK(formatDbText(0.0, 1, true) == "+0,0");
    CHECK(formatDbText(1.5, 1, true) == "+1,5");
    CHECK(formatDbText(1.5) == "1,5");
    CHECK(formatDbText(-60.0) == "\xe2\x88\x92\xe2\x88\x9e");
    CHECK(formatDbText(-120.0) == "\xe2\x88\x92\xe2\x88\x9e");
    CHECK(formatDbText(-0.04, 1) == "0,0"); // nunca «−0,0»
    CHECK(formatDbText(-12.346, 2) == "\xe2\x88\x92"
                                      "12,35");
}

TEST_CASE("ws072 compat: every v1 name maps to a v2 token and the v1 palette keeps its values", "[ws072][tokens]")
{
    CHECK(kCompatMap.size() == 17);
    std::set<std::string> legacy;
    for (const auto& e : kCompatMap)
    {
        legacy.insert(std::string(e.legacy));
        CHECK(tokenByName(darkTokens(), e.v2).has_value());
        CHECK(tokenByName(lightTokens(), e.v2).has_value());
    }
    CHECK(legacy.size() == 17); // sin nombres v1 repetidos
    CHECK_FALSE(tokenByName(darkTokens(), "nope").has_value());
    CHECK(tokenByName(darkTokens(), "fg3") == 0xFF8F95A0);
    CHECK(tokenByName(lightTokens(), "accentText") == 0xFF8A5A00);
    // Las pantallas actuales siguen leyendo la paleta v1 tal cual: ningun valor cambia con WS-072.
    CHECK(darkPalette().background == 0xFF0B0C0E); // WS-180 (a): ahora se deriva de los tokens
    CHECK(darkPalette().surface == 0xFF131519);
    // WS-141 (2026-11-11), decisión del proyecto: ámbar para todo; azul sólo foco. Antes 0xFF4C8DFF / 0xFF1F5FD6.
    CHECK(darkPalette().selection == 0xFFF2B53A);
    CHECK(lightPalette().background == 0xFFECEDEF);
    CHECK(lightPalette().selection == 0xFFB07800);
}
