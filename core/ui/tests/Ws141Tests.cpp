// WS-141: ámbar para todo lo activo o seleccionado (el azul queda sólo para el foco de teclado) y fuente monoespaciada
// sólo en números e identificadores. Lógica pura (sin JUCE). Nombres de TEST_CASE sólo ASCII.
//
// Decisión del proyecto (2026-11-11): «ámbar para todo»; además, monoespaciada sólo en números e
// identificadores.

#include "backlinedsp/ui/DesignTokens.h"
#include "backlinedsp/ui/ThemeTokens.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <regex>
#include <string>
#include <vector>

using namespace backlinedsp::ui;

namespace
{
/// Matiz HSV en grados (0-360); 0 para grises.
double hueOf(std::uint32_t argb)
{
    const double r = ((argb >> 16) & 0xFFu) / 255.0, g = ((argb >> 8) & 0xFFu) / 255.0, b = (argb & 0xFFu) / 255.0;
    const double mx = std::max({r, g, b}), mn = std::min({r, g, b}), d = mx - mn;
    if (d < 1e-9)
        return 0.0;
    double h;
    if (mx == r)
        h = std::fmod((g - b) / d, 6.0);
    else if (mx == g)
        h = (b - r) / d + 2.0;
    else
        h = (r - g) / d + 4.0;
    h *= 60.0;
    return h < 0 ? h + 360.0 : h;
}

/// El azul del foco y los de su familia (matiz 205-260 con saturación apreciable): ninguna selección puede serlo.
bool isBlue(std::uint32_t argb)
{
    const double r = ((argb >> 16) & 0xFFu) / 255.0, g = ((argb >> 8) & 0xFFu) / 255.0, b = (argb & 0xFFu) / 255.0;
    const double mx = std::max({r, g, b}), mn = std::min({r, g, b});
    const double sat = mx <= 0.0 ? 0.0 : (mx - mn) / mx;
    const double h = hueOf(argb);
    return sat > 0.25 && h >= 205.0 && h <= 260.0;
}
} // namespace

// CA1: ningún token de selección o de «activo» de ninguno de los cinco temas es el azul del foco.
TEST_CASE("ws141 tokens: no theme uses blue as a selection", "[ws141][tokens]")
{
    for (const auto mode : kAllThemes)
    {
        const auto p = paletteFor(mode);
        INFO("tema " << static_cast<int>(mode));
        CHECK_FALSE(isBlue(p.selection));
        CHECK_FALSE(isBlue(p.solo));
        CHECK_FALSE(isBlue(stateColour(p, ControlState::Selected)));
        CHECK(stateColour(p, ControlState::Selected) == p.selection);
        CHECK(p.selection != 0xFF4C8DFFu);
        CHECK(p.selection != 0xFF1F5FD6u);
        // Los tokens v2 (capa nueva): el acento de «activo» tampoco es azul.
        CHECK_FALSE(isBlue(tokensFor(mode).accent));
        // Y los dos modelos coinciden: la paleta antigua y el acento v2 dicen lo mismo.
        CHECK(p.selection == tokensFor(mode).accent);
    }
    // Decisión del proyecto, 2026-11-11: ámbar para todo; azul sólo foco. Los clásicos usan el ámbar de sus tokens v2.
    CHECK(darkPalette().selection == 0xFFF2B53Au);
    CHECK(lightPalette().selection == 0xFFB07800u);
}

TEST_CASE("ws141 focus: the keyboard ring is the only blue and differs from the selection in every theme",
          "[ws141][tokens]")
{
    for (const auto mode : kAllThemes)
    {
        const auto p = paletteFor(mode);
        const auto ring = focusRingColour(mode);
        INFO("tema " << static_cast<int>(mode));
        CHECK(isBlue(ring));
        CHECK(ring != p.selection);
        CHECK(ring != stateColour(p, ControlState::Selected));
        // Contra el fondo de la pantalla el anillo llega a 3:1 (WCAG 1.4.11, componentes de interfaz).
        CHECK(contrastRatio(ring, p.background) >= 3.0);
        // Contra el fondo de la superficie también (los diálogos y filas se pintan sobre ella).
        CHECK(contrastRatio(ring, p.surface) >= 3.0);
    }
}

TEST_CASE("ws141 selection: the text over a selected fill reaches AA in every theme", "[ws141][tokens]")
{
    for (const auto mode : kAllThemes)
    {
        const auto p = paletteFor(mode);
        INFO("tema " << static_cast<int>(mode));
        CHECK(contrastRatio(stateTextColour(p, ControlState::Selected), p.selection) >= 4.5);
    }
}

// CA2: `monoFont` sólo en una lista blanca de columnas numéricas o identificadores. El test lee los fuentes de
// core/ui/src y cuenta las líneas con `monoFont(`; cada archivo de la lista lleva el motivo y su número exacto de usos.
// Un archivo fuera de la lista, o con más usos, falla: añadir uno obliga a justificarlo aquí.
TEST_CASE("ws141 source: monoFont only in the numeric/identifier whitelist", "[ws141][source]")
{
#ifdef BACKLINEDSP_UI_SOURCES_DIR
    namespace fs = std::filesystem;
    struct Allowed
    {
        int uses;
        const char* reason;
    };
    // Cuenta las líneas con `monoFont(`/`monoFontAt(` y con `Kind::Mono` (incluye `LabelKind::Mono` de Canales y
    // Dispositivo y `Content::Kind::Mono` de Ajustes): son las tres formas de pedir la fuente monoespaciada.
    const std::map<std::string, Allowed> whitelist = {
        {"ValueLabel.cpp", {1, "valor numérico del fader (dB)"}},
        {"ListenLevelBar.cpp",
         {2, "valor numérico del nivel de la escucha en dB (medida y pintado), como el del fader"}},
        {"ChannelsView.cpp", {4, "valor de dB del trim: medida, etiqueta LabelKind::Mono y su pintado"}},
        {"MappingView.cpp",
         {2, "columna Valor (número) y columna Detalle sólo si la fila tiene un identificador MIDI"}},
        {"SnapshotsView.cpp",
         {4, "contador numérico, disparador MIDI «PC 1:0» y números de las listas de cambios («+0,0 dB»)"}},
        {"ChainView.cpp",
         {4, "etiquetas numéricas de cable, zoom «100 %», líneas numéricas del inspector y diagrama ASCII "
             "(identificador técnico)"}},
        {"CommandPalette.cpp", {2, "atajo de teclado de cada comando (medida y pintado)"}},
        {"IoView.cpp",
         {7, "valores numéricos de Dispositivo (latencia, buffer, desglose del loopback) cuando el texto empieza por "
             "número, y (WS-180 e) el número de canal de la cabecera de columnas de la matriz de patch"}},
        {"OverviewView.cpp", {1, "número de canal de la ficha de la vista general (WS-225 b)"}},
        {"PairingPanel.cpp", {3, "URL y código de pareado (identificadores técnicos)"}},
        {"PluginLibraryView.cpp", {1, "ruta del archivo del plugin (identificador técnico)"}},
        {"SettingsView.cpp",
         {5, "rutas de archivo de Ajustes (Kind::Mono: carpeta de datos y sesión; identificadores técnicos)"}},
    };
    std::map<std::string, int> found;
    int scanned = 0;
    for (const auto& entry : fs::recursive_directory_iterator(fs::path(BACKLINEDSP_UI_SOURCES_DIR) / "src"))
    {
        if (!entry.is_regular_file() || entry.path().extension() != ".cpp" || entry.path().filename() == "Theme.cpp")
            continue; // Theme.cpp define `monoFont`
        ++scanned;
        std::ifstream in(entry.path());
        for (std::string line; std::getline(in, line);)
        {
            const auto first = line.find_first_not_of(" \t");
            if (first == std::string::npos || line.compare(first, 2, "//") == 0)
                continue;
            if (line.find("monoFont(") != std::string::npos || line.find("monoFontAt(") != std::string::npos ||
                line.find("Kind::Mono") != std::string::npos)
                ++found[entry.path().filename().string()];
        }
    }
    CHECK(scanned > 50);
    for (const auto& [file, uses] : found)
    {
        const auto it = whitelist.find(file);
        if (it == whitelist.end())
        {
            FAIL_CHECK("monoFont fuera de la lista blanca: " << file << " (" << uses << " usos)");
            continue;
        }
        CHECK(std::string(it->second.reason).size() > 10);
        INFO(file);
        CHECK(uses == it->second.uses); // igualdad: quitar un uso también obliga a actualizar la lista
    }
    for (const auto& [file, allowed] : whitelist)
        CHECK(found.count(file) == 1); // una entrada que ya no se usa se quita de la lista
#else
    SUCCEED("sin BACKLINEDSP_UI_SOURCES_DIR");
#endif
}

// El azul sólo aparece como literal en ThemeTokens.h (foco y color de datos elegible), nunca en un widget.
TEST_CASE("ws141 source: the focus blue is a literal only inside ThemeTokens.h", "[ws141][source]")
{
#ifdef BACKLINEDSP_UI_SOURCES_DIR
    namespace fs = std::filesystem;
    std::vector<std::string> offenders;
    for (const char* sub : {"src", "include"})
        for (const auto& entry : fs::recursive_directory_iterator(fs::path(BACKLINEDSP_UI_SOURCES_DIR) / sub))
        {
            const auto name = entry.path().filename().string();
            if (!entry.is_regular_file() || name == "ThemeTokens.h" || name == "ThemeData.generated.h" ||
                name == "DesignTokens.h")
                continue;
            const auto ext = entry.path().extension().string();
            if (ext != ".cpp" && ext != ".h")
                continue;
            std::ifstream in(entry.path());
            int n = 0;
            for (std::string line; std::getline(in, line); ++n)
                if (line.find("4C8DFF") != std::string::npos || line.find("1F5FD6") != std::string::npos)
                    offenders.push_back(name + ":" + std::to_string(n + 1));
        }
    for (const auto& o : offenders)
        FAIL_CHECK("azul del foco como literal fuera de ThemeTokens.h: " << o);
    CHECK(offenders.empty());
#else
    SUCCEED("sin BACKLINEDSP_UI_SOURCES_DIR");
#endif
}

// H11: `Font::withHeight` sobre `uiFont`/`monoFont` pierde la familia en JUCE 8 (el título del diálogo de cierre, los
// encabezados de Canales y «PÁNICO» a otro tamaño salían con serifas). Se usa `uiFontAt`/`monoFontAt`.
TEST_CASE("ws141 source: theme fonts are never resized with Font::withHeight", "[ws141][source]")
{
#ifdef BACKLINEDSP_UI_SOURCES_DIR
    namespace fs = std::filesystem;
    std::vector<std::string> offenders;
    for (const auto& entry : fs::recursive_directory_iterator(fs::path(BACKLINEDSP_UI_SOURCES_DIR) / "src"))
    {
        if (!entry.is_regular_file() || entry.path().extension() != ".cpp")
            continue;
        std::ifstream in(entry.path());
        int n = 0;
        for (std::string line; std::getline(in, line);)
        {
            ++n;
            if ((line.find("uiFont(") != std::string::npos || line.find("monoFont(") != std::string::npos) &&
                line.find(".withHeight(") != std::string::npos)
                offenders.push_back(entry.path().filename().string() + ":" + std::to_string(n));
        }
    }
    for (const auto& o : offenders)
        FAIL_CHECK("Font::withHeight sobre una fuente del tema: " << o);
    CHECK(offenders.empty());
#else
    SUCCEED("sin BACKLINEDSP_UI_SOURCES_DIR");
#endif
}

// Medida (no falla): imprime las líneas «[06]» de contraste de escritorio que van a `06-measure.log`.
// Uso: backlinedsp-rack-tests "[ws141][measure]"
TEST_CASE("ws141 measure: selection, text and focus ring contrast per theme", "[ws141][measure][.]")
{
    const char* names[] = {"dark", "light", "estudio", "escenario", "consola"};
    for (const auto mode : kAllThemes)
    {
        const auto p = paletteFor(mode);
        const auto ring = focusRingColour(mode);
        std::printf("[06] escritorio %-9s seleccion #%06X | texto sobre seleccion #%06X %5.2f:1 | anillo #%06X vs "
                    "fondo %5.2f:1 vs superficie %5.2f:1 vs seleccion %5.2f:1 (halo = fondo %5.2f:1)\n",
                    names[themeIndex(mode)], p.selection & 0xFFFFFFu,
                    stateTextColour(p, ControlState::Selected) & 0xFFFFFFu,
                    contrastRatio(stateTextColour(p, ControlState::Selected), p.selection), ring & 0xFFFFFFu,
                    contrastRatio(ring, p.background), contrastRatio(ring, p.surface), contrastRatio(ring, p.selection),
                    contrastRatio(ring, p.background));
    }
    SUCCEED();
}
