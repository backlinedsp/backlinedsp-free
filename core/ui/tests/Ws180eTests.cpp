// WS-180 (e): el resto de vistas y el remoto adoptan el rediseño «Consola». Lógica pura (sin JUCE). Nombres de
// TEST_CASE sólo ASCII.
//
// - Contraste WCAG AA de los textos (y de las tintas sobre rellenos) que pintan las vistas del alcance (Cues, Canales,
//   Dispositivo, Mapping, Directo, pantalla de plugin, biblioteca, Ajustes, paleta, emparejado, cierre, cortes, avisos
//   y ayuda) sobre las superficies que usan, en los tres temas del rediseño: Clásico oscuro, Clásico claro y Escenario.
// - El tema por defecto de una instalación nueva es «Clásico oscuro» y un tema ya guardado no se pisa; el tema antiguo
//   «Consola» conserva su clave interna y sólo cambia su rótulo en Ajustes.
// - Prueba estructural: las vistas del alcance no escriben colores literales ni radios a mano; todo sale de tokens. Si
//   alguien vuelve a escribir `juce::Colour(0x…)` o `Colours::…` fuera de la lista blanca, esta prueba falla.

#include "TestTmp.h" // WS-250
#include "backlinedsp/ui/DesignTokens.h"
#include "backlinedsp/ui/ThemeTokens.h"
#include "backlinedsp/ui/TypeScale.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#ifndef BACKLINEDSP_SOURCE_ROOT
#define BACKLINEDSP_SOURCE_ROOT ""
#endif

using namespace backlinedsp::ui;
namespace fs = std::filesystem;

namespace
{
constexpr ThemeMode kThemes[] = {ThemeMode::Dark, ThemeMode::Light, ThemeMode::Escenario};

const char* themeText(ThemeMode m)
{
    return themeName(m);
}

struct Pair
{
    const char* what;
    std::uint32_t text;
    std::uint32_t surface;
    double min;
};

std::string readFile(const fs::path& p)
{
    std::ifstream in(p, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

/// Quita comentarios (// y /* */) conservando las cadenas, para no contar lo que un comentario dice.
std::string stripComments(const std::string& s)
{
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size();)
    {
        if (s[i] == '"')
        {
            out += s[i++];
            while (i < s.size() && s[i] != '"')
            {
                if (s[i] == '\\' && i + 1 < s.size())
                    out += s[i++];
                out += s[i++];
            }
            if (i < s.size())
                out += s[i++];
        }
        else if (s[i] == '/' && i + 1 < s.size() && s[i + 1] == '/')
        {
            while (i < s.size() && s[i] != '\n')
                ++i;
        }
        else if (s[i] == '/' && i + 1 < s.size() && s[i + 1] == '*')
        {
            i += 2;
            while (i + 1 < s.size() && !(s[i] == '*' && s[i + 1] == '/'))
                ++i;
            i += 2;
        }
        else
            out += s[i++];
    }
    return out;
}

/// Argumentos de primer nivel de la llamada cuyo paréntesis de apertura está en `open`.
std::vector<std::string> topLevelArgs(const std::string& s, std::size_t open)
{
    std::vector<std::string> args;
    int depth = 0;
    std::string cur;
    for (std::size_t i = open; i < s.size(); ++i)
    {
        const char c = s[i];
        if (c == '(' || c == '{' || c == '[')
        {
            if (depth++ == 0)
                continue;
        }
        else if (c == ')' || c == '}' || c == ']')
        {
            if (--depth == 0)
            {
                args.push_back(cur);
                return args;
            }
        }
        else if (c == ',' && depth == 1)
        {
            args.push_back(cur);
            cur.clear();
            continue;
        }
        cur += c;
    }
    return args;
}

bool isNumberLiteral(std::string a, double& value)
{
    a.erase(std::remove_if(a.begin(), a.end(), [](unsigned char c) { return std::isspace(c) != 0; }), a.end());
    static const std::regex re(R"(^[0-9]+(\.[0-9]+)?f?$)");
    if (!std::regex_match(a, re))
        return false;
    value = std::stod(a);
    return true;
}

/// Las vistas del alcance de WS-180 (e): todo lo que se ve fuera del Rack y la Cadena.
const std::vector<std::string>& scopeFiles()
{
    static const std::vector<std::string> files = {
        "SnapshotsView.cpp", "ChannelsView.cpp",      "IoView.cpp",      "MappingView.cpp",  "MappingPanels.cpp",
        "PluginScreen.cpp",  "PluginLibraryView.cpp", "LibraryCard.cpp", "SettingsView.cpp", "CommandPalette.cpp",
        "PairingPanel.cpp",  "AppShell.cpp",          "CortesPanel.cpp", "HelpLayer.cpp",    "TextEntryPanel.cpp",
        "BudgetBarView.cpp", "MoreCard.cpp",          "MiniPanel.cpp",   "CutsCounter.cpp",  "StateChip.cpp",
        "WsButton.cpp",      "StateToggle.cpp",       "ValueLabel.cpp",  "Fader.cpp",        "ConfirmButton.cpp",
        "AppRoot.cpp"};
    return files;
}

/// Lista blanca explícita y justificada: archivo -> literal permitido -> veces.
const std::map<std::string, std::map<std::string, int>>& whitelist()
{
    static const std::map<std::string, std::map<std::string, int>> w = {
        // El QR es negro sobre blanco con zona de silencio en cualquier tema: así lo leen todas las cámaras (no es un
        // color de la interfaz sino una condición de lectura; ver PairingPanel::paint).
        {"PairingPanel.cpp", {{"Colours::white", 1}, {"Colours::black", 1}}}};
    return w;
}
TEST_CASE("ws180e contrast: view texts reach AA on the surfaces each view paints, in the three themes",
          "[ws180][ws180e][tokens]")
{
    for (const auto mode : kThemes)
    {
        const auto t = tokensFor(mode);
        const auto p = paletteFor(mode);
        INFO(themeText(mode));
        // Superficies que pintan las vistas: fondo de la vista, paneles y filas (v1) y los tokens de la consola.
        const std::uint32_t surfaces[] = {p.background, p.surface,  p.surfaceRaised, t.bg,
                                          t.surface,    t.surface2, t.surface3};
        // Textos: principal, secundario, de estado (ok, aviso, peligro) y de SHOW.
        const std::uint32_t texts[] = {p.textPrimary, p.textSecondary, t.fg,       t.fg2,       t.okText,
                                       t.bypassText,  t.dangerText,    t.lockText, t.accentText};
        for (const auto text : texts)
            for (const auto surface : surfaces)
            {
                // `accentText` sólo se usa sobre las superficies de los tokens; el resto, sobre todas.
                CHECK(contrastRatio(text, surface) >= 4.5);
            }
        // Las leyendas (`fg3`: número de canal inactivo, subtítulos de la tira y de Directo) sobre las superficies de
        // los tokens.
        for (const auto surface : {t.bg, t.surface, t.surface2, t.surface3})
            CHECK(contrastRatio(t.fg3, surface) >= 4.5);
    }
}

TEST_CASE("ws180e contrast: inks on fills used by the views reach AA", "[ws180][ws180e][tokens]")
{
    for (const auto mode : kThemes)
    {
        const auto t = tokensFor(mode);
        const auto p = paletteFor(mode);
        INFO(themeText(mode));
        // Bloque inverso del número (canal, cue): tinta #111 sobre cada color de canal y de snapshot; sin color, `bg`
        // sobre `fg`.
        for (const auto c : channelColoursFor(mode))
            CHECK(contrastRatio(kFillInk, c) >= 4.5);
        for (const auto c : kSnapshotColours)
            CHECK(contrastRatio(kFillInk, c) >= 4.5);
        CHECK(contrastRatio(t.bg, t.fg) >= 4.5);
        // Marcas M y S de Canales: letra sobre el rojo de mute y sobre el ámbar de solo.
        CHECK(contrastRatio(t.onDanger, t.dangerFill) >= 4.5);
        CHECK(contrastRatio(t.onAccent, t.accent) >= 4.5);
        // Selección (fila elegida, botón activo) y avisos con relleno de aviso (franja de Canales y de Dispositivo).
        CHECK(contrastRatio(stateTextColour(p, ControlState::Selected), p.selection) >= 4.5);
        CHECK(contrastRatio(p.textOnAccent, p.warning) >= 4.5);
        // Bypass, SHOW y modo safe como relleno con su tinta.
        CHECK(contrastRatio(t.onBypass, t.bypass) >= 4.5);
        CHECK(contrastRatio(t.onLock, t.lock) >= 4.5);
        // El borde de las filas y los paneles se ve (no textual: 3:1 con `lineStrong`; el de reposo es decorativo).
        for (const auto surface : {t.bg, t.surface, t.surface2})
            CHECK(contrastRatio(t.lineStrong, surface) >= 3.0);
    }
}

TEST_CASE("ws180e type: table headers are uppercase, spaced and never below 12 px", "[ws180][ws180e][type]")
{
    for (const auto d : {Density::Compact, Density::Normal, Density::Touch})
        for (const auto s : {TextScale::Normal, TextScale::Large, TextScale::XLarge})
        {
            const auto tk = consoleToken(ConsoleRole::TableHeader, d, s);
            CHECK(tk.uppercase);
            CHECK(tk.trackingEm >= 0.08f); // como la franja de modos (0,05) o más: se distingue de un texto normal
            CHECK(tk.strong);
            CHECK_FALSE(tk.mono);
            CHECK(tk.emPx >= 12);
        }
    // El mismo tamaño que la leyenda: la jerarquía la da el peso, las mayúsculas y el espaciado.
    CHECK(consoleToken(ConsoleRole::TableHeader, Density::Normal, TextScale::Normal).emPx ==
          consoleToken(ConsoleRole::Caption, Density::Normal, TextScale::Normal).emPx);
}

TEST_CASE("ws180e theme: a new install defaults to Clasico oscuro and a saved theme is never overwritten",
          "[ws180][ws180e][prefs]")
{
    // Instalación nueva (sin ui-prefs.json): Clásico oscuro, el de la dirección «Consola».
    const Appearance fresh = resolveAppearance({}, UiPrefs{}, {Density::Normal, ThemeMode::Dark});
    CHECK(fresh.theme == ThemeMode::Dark);
    // Quien ya eligió un tema (cualquiera de los cinco, incluido Estudio, el antiguo predeterminado) lo conserva.
    for (const auto saved : kAllThemes)
    {
        UiPrefs prefs;
        prefs.theme = saved;
        CHECK(resolveAppearance({}, prefs, {Density::Normal, ThemeMode::Dark}).theme == saved);
        AppearanceRequest cli;
        cli.theme = ThemeMode::Escenario; // la línea de comandos sigue mandando sobre lo guardado
        CHECK(resolveAppearance(cli, prefs, {Density::Normal, ThemeMode::Dark}).theme == ThemeMode::Escenario);
    }
}

namespace
{
struct PrefsDir
{
    // WS-338: carpeta única por proceso y por caso (`<raíz>/ws180e-<pid>-<n>`), dentro de build/ (WS-250), no un número
    // aleatorio en la carpeta temporal.
    backlinedsp::testing::ScratchDir scratch{"ws180e"};
    fs::path path = scratch.path();
    void write(const std::string& text) const
    {
        std::ofstream(path / UiPrefs::kFileName, std::ios::binary | std::ios::trunc) << text;
    }
};

/// Tema con el que arranca la app: el que resuelve `AppRoot` (por defecto según el archivo y luego
/// `resolveAppearance`).
ThemeMode startupTheme(const fs::path& dir)
{
    UiPrefs prefs(dir);
    prefs.load();
    return resolveAppearance({}, prefs, {Density::Normal, defaultThemeFor(prefs, ThemeMode::Dark)}).theme;
}
} // namespace

TEST_CASE("ws180e theme: Clasico oscuro only without a prefs file; an upgrade keeps the previous default",
          "[ws180][ws180e][prefs]")
{
    {
        PrefsDir d; // 1. sin archivo = instalación nueva
        CHECK(startupTheme(d.path) == ThemeMode::Dark);
    }
    {
        PrefsDir d; // 2. archivo sin clave `theme` (actualiza sin haber elegido nunca un tema)
        d.write("{\"version\":1,\"density\":\"normal\"}");
        CHECK(startupTheme(d.path) == UiPrefs::kLegacyDefaultTheme);
        CHECK(UiPrefs::kLegacyDefaultTheme == ThemeMode::Estudio);
    }
    {
        PrefsDir d; // 3. clave desconocida
        d.write("{\"theme\":\"sepia\"}");
        CHECK(startupTheme(d.path) == ThemeMode::Estudio);
    }
    {
        PrefsDir d; // 4. archivo dañado
        d.write("{no es json");
        CHECK(startupTheme(d.path) == ThemeMode::Estudio);
    }
    for (const auto saved : kAllThemes) // 5. cada uno de los cinco temas guardados
    {
        PrefsDir d;
        d.write(std::string("{\"theme\":\"") + themeName(saved) + "\"}");
        CHECK(startupTheme(d.path) == saved);
    }
}

TEST_CASE("ws180e theme: the first save writes the theme key explicitly when the file existed without one",
          "[ws180][ws180e][prefs]")
{
    for (const char* content : {"{\"version\":1}", "{\"theme\":\"sepia\"}", "{no es json"})
    {
        PrefsDir d;
        d.write(content);
        UiPrefs prefs(d.path);
        prefs.load();
        prefs.density = Density::Touch; // otra preferencia cualquiera; el tema sigue sin elegir
        REQUIRE(prefs.save());
        UiPrefs again(d.path);
        REQUIRE(again.load());
        REQUIRE(again.theme.has_value());
        CHECK(*again.theme == ThemeMode::Estudio); // queda escrito: ya no depende del valor por defecto
        CHECK(startupTheme(d.path) == ThemeMode::Estudio);
    }
    // Sin archivo previo, el primer guardado escribe «Clásico oscuro»: si no, al arrancar la vez siguiente el archivo
    // ya existiría sin clave y la instalación nueva saltaría a Estudio.
    PrefsDir d;
    UiPrefs prefs(d.path);
    prefs.load();
    prefs.density = Density::Touch;
    REQUIRE(prefs.save());
    UiPrefs again(d.path);
    REQUIRE(again.load());
    REQUIRE(again.theme.has_value());
    CHECK(*again.theme == ThemeMode::Dark);
    CHECK(startupTheme(d.path) == ThemeMode::Dark);
}

TEST_CASE("ws180e theme: the old Consola theme keeps its key and only the label in Settings changes",
          "[ws180][ws180e][prefs]")
{
    // La clave interna (ui-prefs.json, --theme=) no cambia.
    CHECK(std::string(themeName(ThemeMode::Consola)) == "consola");
    REQUIRE(themeFromName("consola").has_value());
    CHECK(*themeFromName("consola") == ThemeMode::Consola);
    CHECK(themeLabel(ThemeMode::Consola) == "Consola"); // el modelo no se renombra
    // El rótulo visible de Ajustes distingue el tema antiguo de la dirección visual «Consola».
    CHECK(themeSettingsLabel(ThemeMode::Consola) == "Consola (v2)");
    CHECK(themeSettingsLabel(ThemeMode::Dark) == "Cl\xc3\xa1sico oscuro");
    CHECK(themeSettingsLabel(ThemeMode::Light) == "Cl\xc3\xa1sico claro");
    CHECK(themeSettingsLabel(ThemeMode::Estudio) == "Estudio");
    CHECK(themeSettingsLabel(ThemeMode::Escenario) == "Escenario");
    std::set<std::string> labels;
    for (const auto m : kAllThemes)
        labels.insert(themeSettingsLabel(m));
    CHECK(labels.size() == 5); // ninguno se llama igual
    // Ninguno de los dos clásicos se llama «Consola».
    CHECK(themeSettingsLabel(ThemeMode::Dark).find("Consola") == std::string::npos);
    CHECK(themeSettingsLabel(ThemeMode::Light).find("Consola") == std::string::npos);
}

/// Violaciones de un archivo del alcance (colores literales, radios a mano, sombras), descontando la lista blanca.
std::vector<std::string> findViolations(const std::string& name, const std::string& source)
{
    // Literales de color: `juce::Colour(0x…)`, `Colours::…`, `Colour::fromRGB/HSV/…`, `Theme::colour(0x…)` y cualquier
    // constante hexadecimal de 6 u 8 dígitos (ARGB). `juce::Colour()` y `juce::Colour(argb)` (conversión de un token)
    // no.
    static const std::vector<std::pair<std::string, std::regex>> colourPatterns = {
        {"Colours::", std::regex(R"(Colours::\w+)")},
        {"juce::Colour(0x|N)", std::regex(R"(juce::Colour\s*\(\s*(0x[0-9A-Fa-f]+|[0-9]+))")},
        {"Colour::from*", std::regex(R"(Colour::from\w+)")},
        {"Theme::colour(0x", std::regex(R"(Theme::colour\s*\(\s*0x)")},
        {"hex ARGB", std::regex(R"(\b0x[0-9A-Fa-f]{6,8}\b)")}};
    static const std::vector<std::pair<std::string, std::regex>> otherPatterns = {
        {"spacing::cornerRadius", std::regex(R"(spacing::cornerRadius)")},
        {"sombra", std::regex(R"(DropShadow|dropShadow|DropShadower|setShadow)")}};
    // Radio guardado en una variable con un número literal (`const float radius = 6.0f;`): mismo criterio que los
    // radios en línea.
    static const std::regex radiusVariable(R"(\b\w*[Rr]adius\w*\s*=\s*([0-9]+(\.[0-9]+)?)f?\s*;)");

    std::vector<std::string> violations;
    const auto code = stripComments(source);
    std::map<std::string, int> found;
    for (const auto& [label, re] : colourPatterns)
        for (auto it = std::sregex_iterator(code.begin(), code.end(), re); it != std::sregex_iterator(); ++it)
            ++found[label == "Colours::" ? it->str() : label];
    for (const auto& [label, re] : otherPatterns)
        for (auto it = std::sregex_iterator(code.begin(), code.end(), re); it != std::sregex_iterator(); ++it)
            violations.push_back(name + ": " + label);
    // Radios escritos a mano: el radio de `fillRoundedRectangle`/`drawRoundedRectangle` sale del tema o de las
    // métricas; un número literal > 2,5 px es un tamaño suelto (los 1,5 px/2 px de pozos y filetes se permiten).
    for (const char* call : {"fillRoundedRectangle(", "drawRoundedRectangle("})
        for (std::size_t pos = code.find(call); pos != std::string::npos; pos = code.find(call, pos + 1))
        {
            const auto args = topLevelArgs(code, pos + std::string(call).size() - 1);
            const std::size_t radiusIndex = args.size() >= 4 ? 4 : 1; // (x, y, w, h, radio) o (rect, radio)
            double v = 0;
            if (radiusIndex < args.size() && isNumberLiteral(args[radiusIndex], v) && v > 2.5)
                violations.push_back(name + ": radio literal " + args[radiusIndex] + " en " + std::string(call));
        }
    for (auto it = std::sregex_iterator(code.begin(), code.end(), radiusVariable); it != std::sregex_iterator(); ++it)
        if (std::stod((*it)[1].str()) > 2.5)
            violations.push_back(name + ": radio literal en variable: " + it->str());
    const auto fit = whitelist().find(name);
    for (const auto& [literal, count] : found)
    {
        const int allowed = fit == whitelist().end() ? 0 : (fit->second.count(literal) ? fit->second.at(literal) : 0);
        if (count > allowed)
            violations.push_back(name + ": " + std::to_string(count) + " x " + literal + " (permitidos " +
                                 std::to_string(allowed) + ")");
    }
    return violations;
}
} // namespace

TEST_CASE("ws180e structure: the views in scope (sources and headers) write no literal colours, radii or shadows",
          "[ws180][ws180e][structure]")
{
    const fs::path dir = fs::path(BACKLINEDSP_SOURCE_ROOT) / "core" / "ui" / "src";
    REQUIRE_FALSE(fs::path(BACKLINEDSP_SOURCE_ROOT).empty());
    REQUIRE(fs::exists(dir));
    std::vector<std::string> violations;
    for (const auto& name : scopeFiles())
    {
        const auto path = dir / name;
        REQUIRE(fs::exists(path));
        for (const auto& v : findViolations(name, readFile(path)))
            violations.push_back(v);
        // La cabecera de la vista (constantes de color con nombre, radios...), si existe. Las cabeceras de tokens
        // (`DesignTokens.h`, `ThemeTokens.h`, `ThemeData.generated.h`) son el único sitio donde viven los literales y
        // no se escanean.
        const auto header = fs::path(BACKLINEDSP_SOURCE_ROOT) / "core" / "ui" / "include" / "backlinedsp" / "ui" /
                            (fs::path(name).stem().string() + ".h");
        if (fs::exists(header))
            for (const auto& v : findViolations(header.filename().string(), readFile(header)))
                violations.push_back(v);
    }
    // WS-159 (b): el modelo y la lógica del monitor de procesos (viven en `rack/`, fuera de la lista anterior).
    for (const char* rel :
         {"core/ui/src/rack/ProcessesLogic.cpp", "core/ui/include/backlinedsp/ui/rack/ProcessesModel.h"})
    {
        const auto path = fs::path(BACKLINEDSP_SOURCE_ROOT) / rel;
        REQUIRE(fs::exists(path));
        for (const auto& v : findViolations(path.filename().string(), readFile(path)))
            violations.push_back(v);
    }
    for (const auto& v : violations)
        FAIL_CHECK(v);
    CHECK(violations.empty());
}

TEST_CASE("ws180e structure: the scanner itself catches what it must and lets tokens through",
          "[ws180][ws180e][structure]")
{
    // Lo que debe fallar.
    CHECK_FALSE(findViolations("X.cpp", "g.setColour(juce::Colour(0xff112233));").empty());
    CHECK_FALSE(findViolations("X.cpp", "g.setColour(juce::Colours::red);").empty());
    CHECK_FALSE(findViolations("X.cpp", "g.setColour(Theme::colour(0xFF111111));").empty());
    CHECK_FALSE(findViolations("X.cpp", "auto c = Colour::fromRGB(1, 2, 3);").empty());
    CHECK_FALSE(findViolations("X.cpp", "constexpr auto k = 0xFF2B2924;").empty());
    CHECK_FALSE(findViolations("X.cpp", "g.fillRoundedRectangle(bounds, 6.0f);").empty());
    CHECK_FALSE(findViolations("X.cpp", "const float radius = 6.0f; g.fillRoundedRectangle(b, radius);").empty());
    CHECK_FALSE(findViolations("X.h", "static constexpr std::uint32_t kAccent = 0xFF2B2924;").empty());
    CHECK(findViolations("X.cpp", "const float radius = theme().cornerRadius();").empty());
    CHECK(findViolations("X.cpp", "const float cornerRadius = 2.0f;").empty());
    CHECK_FALSE(findViolations("X.cpp", "g.drawRoundedRectangle(r.reduced(0.5f), 8.0f, 1.0f);").empty());
    CHECK_FALSE(findViolations("X.cpp", "g.fillRoundedRectangle(0, 0, w, h, 4.0f);").empty());
    CHECK_FALSE(findViolations("X.cpp", "const float radius = static_cast<float>(spacing::cornerRadius);").empty());
    CHECK_FALSE(findViolations("X.cpp", "juce::DropShadow shadow;").empty());
    CHECK_FALSE(findViolations("PairingPanel.cpp", "a(Colours::white); b(Colours::white); c(Colours::black);").empty());
    CHECK_FALSE(findViolations("PairingPanel.cpp", "a(Colours::white); c(Colours::black); d(Colours::red);").empty());
    // Lo que debe pasar: tokens, radios del tema, comentarios y la lista blanca.
    CHECK(findViolations("X.cpp", "g.setColour(t.surface()); g.fillRoundedRectangle(b, t.cornerRadius());").empty());
    CHECK(findViolations("X.cpp", "g.drawRoundedRectangle(b, radius, t.hairline());").empty());
    CHECK(findViolations("X.cpp", "g.fillRoundedRectangle(b, 2.0f); g.fillRoundedRectangle(bar, 1.5f);").empty());
    CHECK(findViolations("X.cpp",
                         "const auto col = [](std::uint32_t a) { return juce::Colour(static_cast<juce::uint32>(a)); };")
              .empty());
    CHECK(findViolations("X.cpp", "// antes: juce::Colours::black.withAlpha(0.62f) y 0xFF111111\nint x = 1;").empty());
    CHECK(findViolations("X.cpp", "/* Colours::white */ auto s = \"juce::Colours::x\"; int y;").size() ==
          1); // la cadena sí cuenta
    CHECK(findViolations("PairingPanel.cpp", "a(Colours::white); c(Colours::black);").empty());
}

TEST_CASE("ws180e structure: the whitelist is justified and only lists existing literals", "[ws180][ws180e][structure]")
{
    // La lista blanca no puede crecer sin que alguien lo vea: hoy sólo el QR (blanco y negro de lectura).
    CHECK(whitelist().size() == 1);
    CHECK(whitelist().count("PairingPanel.cpp") == 1);
    const fs::path dir = fs::path(BACKLINEDSP_SOURCE_ROOT) / "core" / "ui" / "src";
    const auto code = stripComments(readFile(dir / "PairingPanel.cpp"));
    CHECK(code.find("Colours::white") != std::string::npos);
    CHECK(code.find("Colours::black") != std::string::npos);
}
