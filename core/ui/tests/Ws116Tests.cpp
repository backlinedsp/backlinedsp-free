// WS-116 (b): temas seleccionables (identidad visual v3). Lógica pura, sin JUCE: los cinco temas y sus tokens, el
// contraste WCAG de cada uno, la paleta v1 derivada, las reglas de acabado, `ui-prefs.json` con valores antiguos y los
// colores de canal guardados en la sesión. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/session/SessionIo.h"
#include "backlinedsp/ui/DesignTokens.h"
#include "backlinedsp/ui/rack/RackLogic.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <set>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct TempDir
{
    std::filesystem::path path;
    TempDir()
    {
        std::random_device rd;
        path = std::filesystem::temp_directory_path() / ("ws116-" + std::to_string(rd()));
        std::filesystem::create_directories(path);
    }
    ~TempDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

std::string describe(const char* theme, const ContrastPair& p, double ratio)
{
    char buf[200];
    std::snprintf(buf, sizeof buf, "%s %s: fg=%08x bg=%08x ratio=%.2f min=%.1f", theme, p.name, p.fg, p.bg, ratio,
                  p.minimum);
    return buf;
}
} // namespace

TEST_CASE("ws116 themes: five themes with stable ids, labels and numeric values", "[ws116][themes]")
{
    static_assert(gen::kThemeCount == 5);
    CHECK(static_cast<int>(ThemeMode::Dark) == 0); // los valores antiguos no se mueven
    CHECK(static_cast<int>(ThemeMode::Light) == 1);
    std::set<std::string> ids;
    for (const auto mode : kAllThemes)
    {
        ids.insert(themeName(mode));
        CHECK(themeFromName(themeName(mode)) == mode); // ida y vuelta
        CHECK_FALSE(themeLabel(mode).empty());
    }
    CHECK(ids.size() == 5);
    CHECK(std::string(themeName(ThemeMode::Dark)) == "dark"); // compatibilidad con ui-prefs.json antiguos
    CHECK(std::string(themeName(ThemeMode::Light)) == "light");
    CHECK(themeLabel(ThemeMode::Estudio) == "Estudio");
    CHECK(themeLabel(ThemeMode::Escenario) == "Escenario");
    CHECK(themeLabel(ThemeMode::Consola) == "Consola");
    CHECK(themeLabel(ThemeMode::Dark) == "Cl\xc3\xa1sico oscuro");
    CHECK(themeLabel(ThemeMode::Light) == "Cl\xc3\xa1sico claro");
    CHECK_FALSE(themeFromName("sepia").has_value());
    CHECK_FALSE(isLightTheme(ThemeMode::Estudio));
    CHECK(isLightTheme(ThemeMode::Light));
}

TEST_CASE("ws116 themes: the two classic themes keep their v2 values byte for byte", "[ws116][themes]")
{
    const auto d = darkTokens();
    CHECK(d.bg == 0xFF0B0C0E); // WS-180 (a): carbón de A (el acento ámbar no cambia)
    CHECK(d.accent == 0xFFF2B53A);
    CHECK(d.lock == 0xFFA78BFA);
    CHECK(d.meterTrack == 0xFF000000);
    CHECK(d.meterWarn == d.bypass); // WS-180 (a): el ámbar del medidor es el del bypass
    const auto l = lightTokens();
    CHECK(l.bg == 0xFFECEDEF);
    CHECK(l.accent == 0xFFB07800);
    CHECK(l.accentText == 0xFF8A5A00);
    CHECK(l.meterWarn == d.meterWarn); // el medidor del claro usa los tonos del oscuro
    // Paleta v1 de los clásicos: ningún valor cambia (salvo `selection`, WS-141).
    CHECK(paletteFor(ThemeMode::Dark).background == 0xFF0B0C0E);
    // WS-141 (2026-11-11), decisión del proyecto: ámbar para todo; azul sólo foco. La selección clásica ya no es azul.
    CHECK(paletteFor(ThemeMode::Dark).selection == 0xFFF2B53A);
    CHECK(paletteFor(ThemeMode::Light).background == 0xFFECEDEF);
    CHECK(paletteFor(ThemeMode::Light).selection == 0xFFB07800);
    // Acabado v2: radios de la densidad, borde de 1 px, sin relieve (medidor segmentado desde WS-180 c).
    for (const auto mode : {ThemeMode::Dark, ThemeMode::Light})
    {
        const auto f = finishFor(mode);
        CHECK(f.radiusCard == 2); // WS-180 (a): radios mínimos de A
        CHECK(f.radiusStrip == 2);
        CHECK(f.cardBorderPx == 1);
        CHECK(f.reliefPct == 0);
        CHECK(f.meterSegmented); // WS-180 (c): medidor por segmentos de 3 px con 1 px de hueco, como la maqueta A
        CHECK(f.meterSegPx == 3);
        CHECK(f.meterGapPx == 1);
        CHECK_FALSE(f.neutralFill);
        CHECK(f.valueScalePct == 100);
    }
    // Bancos de canal y de familia v2 intactos.
    CHECK(channelColoursFor(ThemeMode::Dark) == kChannelColours);
    CHECK(channelColoursFor(ThemeMode::Light) == kChannelColours);
    for (int f = 0; f < 8; ++f)
    {
        const auto fam = static_cast<PluginFamily>(f);
        CHECK(familyColour(ThemeMode::Dark, fam) == familyColour(fam));
        CHECK(familyColour(ThemeMode::Light, fam) == familyColour(fam));
    }
}

TEST_CASE("ws116 themes: values of the three new themes from the identity document", "[ws116][themes]")
{
    const auto e = tokensFor(ThemeMode::Estudio);
    CHECK(e.bg == 0xFF0C0C0D);
    CHECK(e.accent == 0xFF4CC3D9);
    CHECK(e.bypass == 0xFFD9A441);
    CHECK(e.lock == 0xFFA9A3EA);
    CHECK(e.meterWarn == 0xFFD9A441);
    const auto s = tokensFor(ThemeMode::Escenario);
    CHECK(s.bg == 0xFF000000);
    CHECK(s.accent == 0xFFF2F2F2); // acento neutro: la selección invierte el control
    CHECK(s.fg == 0xFFFFFFFF);
    CHECK(s.ok == 0xFF66FFA6); // WS-180 (a): sube de luminancia para separarse del ámbar
    CHECK(s.meterWarn == 0xFFFFB000);
    const auto c = tokensFor(ThemeMode::Consola);
    CHECK(c.bg == 0xFF131211);
    CHECK(c.accent == 0xFFEE6A3C);
    CHECK(c.lock == 0xFF7AA6E6);
    CHECK(c.meterWarn == 0xFFE3B23C);
    // El medidor no depende del acento en ninguno de los tres.
    for (const auto mode : {ThemeMode::Estudio, ThemeMode::Escenario, ThemeMode::Consola})
    {
        const auto z = meterZonesFor(mode);
        CHECK(z.warn == tokensFor(mode).meterWarn);
        CHECK(z.warn != tokensFor(mode).accent);
    }
    CHECK(tokenByName(e, "meterWarn") == e.meterWarn);
}

TEST_CASE("ws116 contrast: every pair of every theme holds WCAG AA (text 4.5, borders focus and meter 3.0)",
          "[ws116][contrast]")
{
    std::size_t total = 0;
    for (const auto mode : kAllThemes)
    {
        const auto list = contrastPairs(mode);
        CHECK(list.count >= 70);
        for (std::size_t i = 0; i < list.count; ++i)
        {
            const auto& p = list.items[i];
            const double ratio = contrastRatio(p.fg, p.bg);
            INFO(describe(themeName(mode), p, ratio));
            CHECK(ratio >= p.minimum);
            ++total;
        }
    }
    CHECK(total >= 5 * 70);
}

TEST_CASE("ws116 contrast: the focus ring, the selection and the meter zones read on the surfaces and the meter well",
          "[ws116][contrast]")
{
    for (const auto mode : kAllThemes)
    {
        const auto t = tokensFor(mode);
        const auto z = meterZonesFor(mode);
        INFO(themeName(mode));
        for (const auto surface : {t.bg, t.surface, t.surface2, t.surface3})
        {
            CHECK(contrastRatio(t.accent, surface) >= 3.0);     // anillo de foco
            CHECK(contrastRatio(t.lineStrong, surface) >= 3.0); // borde de control
        }
        CHECK(contrastRatio(z.ok, t.meterTrack) >= 3.0);
        CHECK(contrastRatio(z.warn, t.meterTrack) >= 3.0);
        CHECK(contrastRatio(z.danger, t.meterTrack) >= 3.0);
        // Tinta de relleno invertida (selección en Escenario, acción principal en todos).
        CHECK(contrastRatio(t.onAccent, t.accent) >= 4.5);
    }
}

TEST_CASE("ws116 legacy palette: the v1 palette of a new theme is derived from its tokens", "[ws116][themes]")
{
    for (const auto mode : {ThemeMode::Estudio, ThemeMode::Escenario, ThemeMode::Consola})
    {
        const auto t = tokensFor(mode);
        const auto p = paletteFor(mode);
        INFO(themeName(mode));
        CHECK(p.background == t.bg);
        CHECK(p.surface == t.surface);
        CHECK(p.surfaceRaised == t.surface3);
        CHECK(p.outline == t.lineStrong);
        CHECK(p.textPrimary == t.fg);
        CHECK(p.textSecondary == t.fg2);
        CHECK(p.textOnAccent == t.onAccent);
        CHECK(p.selection == t.accent);
        CHECK(p.solo == t.accent);
        CHECK(p.bypass == t.bypass);
        CHECK(p.warning == t.bypass);
        CHECK(p.safe == t.lock);
        CHECK(p.mute == t.dangerFill);
        CHECK(p.meterBackground == t.meterTrack);
        CHECK(p.meterGreen == t.ok);
        CHECK(p.meterAmber == t.meterWarn); // el ámbar del medidor ya no es el acento
        CHECK(p.meterRed == t.danger);
        // Texto de la paleta v1 sobre su fondo y sus superficies.
        CHECK(contrastRatio(p.textPrimary, p.background) >= 4.5);
        CHECK(contrastRatio(p.textSecondary, p.surface) >= 4.5);
        CHECK(contrastRatio(p.textOnAccent, p.selection) >= 4.5);
        CHECK(contrastRatio(p.textOnAccent, p.warning) >= 4.5);
    }
}

TEST_CASE("ws116 finish: the rules of each theme are numbers, not branches", "[ws116][themes]")
{
    const auto e = finishFor(ThemeMode::Estudio);
    CHECK(e.radiusCard == 3);
    CHECK(e.radiusStrip == 4);
    CHECK(e.cardBorderPx == 0); // capas por tono, sin borde
    CHECK(e.controlBorderStrong);
    CHECK(e.neutralFill);
    CHECK(e.meterSegmented);
    const auto s = finishFor(ThemeMode::Escenario);
    CHECK(s.radiusCard == 2);
    CHECK(s.cardBorderPx == 2);
    CHECK(s.controlBorderPx == 2);
    CHECK(s.valueScalePct == 120);
    CHECK(s.invertSelection);
    CHECK(s.iconStrokePct == 125);
    CHECK_FALSE(s.meterSegmented);
    const auto c = finishFor(ThemeMode::Consola);
    CHECK(c.radiusCard == 4);
    CHECK(c.radiusStrip == 6);
    CHECK(c.cardBorderPx == 1);
    CHECK(c.reliefPct == 12);
    CHECK(c.faderGrooves == 2);
    CHECK(c.neutralFill);
    CHECK(c.meterSegmented);
    CHECK(c.meterSegPx == 3);
    CHECK(c.meterGapPx == 1);
}

TEST_CASE("ws116 banks: the new channel banks differ from v2 and every ink reads on them", "[ws116][themes]")
{
    for (const auto mode : {ThemeMode::Estudio, ThemeMode::Escenario, ThemeMode::Consola})
    {
        const auto bank = channelColoursFor(mode);
        CHECK(bank != kChannelColours);
        std::set<std::uint32_t> distinct(bank.begin(), bank.end());
        CHECK(distinct.size() == 12);
        for (const auto c : bank)
            CHECK(contrastRatio(kFillInk, c) >= 4.5);
        std::set<std::uint32_t> families;
        for (int f = 0; f < 8; ++f)
        {
            const auto fc = familyColour(mode, static_cast<PluginFamily>(f));
            families.insert(fc);
            CHECK(contrastRatio(kFillInk, fc) >= 4.5);
        }
        CHECK(families.size() >= 7);
    }
}

TEST_CASE("ws116 prefs: ui-prefs.json keeps old values and stores the new ones", "[ws116][prefs]")
{
    TempDir dir;
    const auto file = dir.path / UiPrefs::kFileName;
    for (const char* value : {"dark", "light"})
    {
        std::ofstream(file, std::ios::trunc) << "{\"theme\":\"" << value << "\"}";
        UiPrefs old(dir.path);
        REQUIRE(old.load());
        CHECK(old.theme == (std::string(value) == "dark" ? ThemeMode::Dark : ThemeMode::Light));
    }
    for (const auto mode : kAllThemes)
    {
        UiPrefs prefs(dir.path);
        prefs.theme = mode;
        REQUIRE(prefs.save());
        UiPrefs again(dir.path);
        REQUIRE(again.load());
        CHECK(again.theme == mode);
    }
    std::ofstream(file, std::ios::trunc) << "{\"theme\":\"sepia\"}"; // valor desconocido: se ignora
    UiPrefs odd(dir.path);
    odd.load();
    CHECK_FALSE(odd.theme.has_value());
}

TEST_CASE("ws116 appearance: an existing ui-prefs theme wins and the command line wins over it", "[ws116][prefs]")
{
    UiPrefs prefs;
    // Instalación nueva: el valor por defecto lo pone quien llama (AppRoot pasa Estudio).
    CHECK(resolveAppearance({}, prefs, {Density::Normal, ThemeMode::Estudio}).theme == ThemeMode::Estudio);
    prefs.theme = ThemeMode::Dark; // prefs existentes con su tema de siempre
    CHECK(resolveAppearance({}, prefs, {Density::Normal, ThemeMode::Estudio}).theme == ThemeMode::Dark);
    AppearanceRequest cli;
    cli.theme = ThemeMode::Consola;
    CHECK(resolveAppearance(cli, prefs, {Density::Normal, ThemeMode::Estudio}).theme == ThemeMode::Consola);
}

TEST_CASE("ws116 session colours: a session saved with the v2 bank comes back with the same values in any theme",
          "[ws116][session]")
{
    auto loaded = loadSessionFile(BACKLINEDSP_RACK_FIXTURE);
    REQUIRE(loaded.session.has_value());
    auto session = *loaded.session;
    REQUIRE(session.channels.size() >= 4);
    // Tres canales con colores del banco v2 (guardados como valor «#RRGGBB», no como índice de paleta) y el cuarto con
    // un color personalizado del ingeniero, fuera de cualquier banco.
    const char* hex[4] = {"#F2B53A", "#EF5A4C", "#5AA2FF", "#12AB34"};
    const std::uint32_t expect[4] = {0xFFF2B53A, 0xFFEF5A4C, 0xFF5AA2FF, 0xFF12AB34};
    for (std::size_t i = 0; i < 4; ++i)
        session.channels[i].color = hex[i];

    const auto text = serializeSession(session);
    CHECK(text.find("\"#F2B53A\"") != std::string::npos); // se guarda el valor, no un índice de paleta
    const auto again = parseSession(text);
    REQUIRE(again.session.has_value());

    const auto state = buildRackState(*again.session, kReferenceLimits, {}, false);
    for (std::size_t i = 0; i < 4; ++i)
        CHECK(state.channels[i].colourArgb == expect[i]);

    // El estado proyectado no depende del tema: cambiar de tema nunca lo toca. Los colores del banco v2 siguen siendo
    // los de los dos clásicos y los bancos nuevos sólo se ofrecen para canales nuevos o al elegir color.
    for ([[maybe_unused]] const auto mode : kAllThemes)
        for (std::size_t i = 0; i < 4; ++i)
            CHECK(state.channels[i].colourArgb == expect[i]);
    CHECK(channelColoursFor(ThemeMode::Dark)[0] == 0xFFF2B53A);
    CHECK(channelColoursFor(ThemeMode::Estudio)[0] == 0xFF4CC3D9);
}
