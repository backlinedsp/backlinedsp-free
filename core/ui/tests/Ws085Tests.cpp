// WS-085: tamaño de texto (métricas, preferencias, línea de comandos) y ventana (mínimos, recuperación de posición).
// Lógica pura, sin ventanas ni JUCE. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/Density.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"
#include "backlinedsp/ui/rack/WindowLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <random>

using namespace backlinedsp::ui;

namespace
{
struct TempDir
{
    std::filesystem::path path;
    TempDir()
    {
        std::random_device rd;
        path = std::filesystem::temp_directory_path() / ("ws085-" + std::to_string(rd()));
        std::filesystem::create_directories(path);
    }
    ~TempDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};
} // namespace

TEST_CASE("ws085 metrics: the text scale multiplies the font and never lowers the control height", "[ws085]")
{
    CHECK(textScaleFactor(TextScale::Normal) == 1.0f);
    CHECK(textScaleFactor(TextScale::Large) == 1.15f);
    CHECK(textScaleFactor(TextScale::XLarge) == 1.3f);
    for (const auto d : {Density::Compact, Density::Normal, Density::Touch})
    {
        const auto base = baseMetricsFor(d);
        CHECK(metricsFor(d, TextScale::Normal).fontHeight == base.fontHeight);
        CHECK(metricsFor(d, TextScale::Normal).controlHeight == base.controlHeight);
        int previous = 0;
        for (const auto s : {TextScale::Normal, TextScale::Large, TextScale::XLarge})
        {
            const auto m = metricsFor(d, s);
            CHECK(m.fontHeight >= previous);
            previous = m.fontHeight;
            CHECK(m.controlHeight >= base.controlHeight); // los controles no bajan de la altura de la densidad
            CHECK(m.faderGripWidth == base.faderGripWidth);
            CHECK(m.margin == base.margin);
            CHECK(m.gap == base.gap);
        }
    }
    CHECK(metricsFor(Density::Normal, TextScale::XLarge).fontHeight == 18);
    CHECK(metricsFor(Density::Touch, TextScale::XLarge).fontHeight == 21);
    CHECK(metricsFor(Density::Normal, TextScale::XLarge).controlHeight == 44); // Normal sigue en 44 px
    CHECK(metricsFor(Density::Touch, TextScale::XLarge).controlHeight == 56);  // Tactil sigue en 56 px
}

TEST_CASE("ws085 metrics: the process-wide scale feeds metricsFor and is independent of the density", "[ws085]")
{
    setCurrentTextScale(TextScale::Normal);
    const auto before = metricsFor(Density::Normal);
    setCurrentTextScale(TextScale::XLarge);
    CHECK(currentTextScale() == TextScale::XLarge);
    CHECK(metricsFor(Density::Normal).fontHeight == 18);
    CHECK(metricsFor(Density::Normal).fontHeight > before.fontHeight);
    CHECK(metricsFor(Density::Normal).controlHeight == before.controlHeight);
    CHECK(controlHeight(Density::Touch) == 56);
    setCurrentTextScale(TextScale::Normal);
    CHECK(metricsFor(Density::Normal).fontHeight == before.fontHeight);
}

TEST_CASE("ws085 names: text scale names and factors parse, unknown values are rejected", "[ws085]")
{
    CHECK(textScaleFromName("normal") == TextScale::Normal);
    CHECK(textScaleFromName("1.0") == TextScale::Normal);
    CHECK(textScaleFromName("large") == TextScale::Large);
    CHECK(textScaleFromName("1.15") == TextScale::Large);
    CHECK(textScaleFromName("1,3") == TextScale::XLarge);
    CHECK(textScaleFromName("xlarge") == TextScale::XLarge);
    CHECK_FALSE(textScaleFromName("2.0").has_value());
    CHECK_FALSE(textScaleFromName("").has_value());
    for (const auto s : {TextScale::Normal, TextScale::Large, TextScale::XLarge})
        CHECK(textScaleFromName(textScaleName(s)) == s);
    CHECK(textScaleLabel(TextScale::Normal) == "Normal");
    CHECK(textScaleLabel(TextScale::Large) == "Grande");
    CHECK(textScaleLabel(TextScale::XLarge) == "Muy grande");
}

TEST_CASE("ws085 prefs: text scale and window persist and old files keep working", "[ws085]")
{
    TempDir tmp;
    {
        UiPrefs prefs(tmp.path);
        prefs.density = Density::Touch;
        prefs.textScale = TextScale::XLarge;
        prefs.window = SavedWindow{-1200, 40, 1400, 800};
        REQUIRE(prefs.save());
    }
    UiPrefs loaded(tmp.path);
    REQUIRE(loaded.load());
    CHECK(loaded.density == Density::Touch);
    CHECK(loaded.textScale == TextScale::XLarge);
    REQUIRE(loaded.window.has_value());
    CHECK(*loaded.window == SavedWindow{-1200, 40, 1400, 800});

    // Un archivo de WS-061 (sin tamaño de texto ni ventana) sigue cargando.
    {
        std::ofstream out(tmp.path / UiPrefs::kFileName, std::ios::trunc);
        out << R"({"version":1,"density":"normal","theme":"light"})";
    }
    UiPrefs old(tmp.path);
    REQUIRE(old.load());
    CHECK(old.theme == ThemeMode::Light);
    CHECK_FALSE(old.textScale.has_value());
    CHECK_FALSE(old.window.has_value());

    // Valores desconocidos o ventana absurda se ignoran sin tirar el resto.
    {
        std::ofstream out(tmp.path / UiPrefs::kFileName, std::ios::trunc);
        out << R"({"density":"touch","textScale":"gigante","window":{"x":1,"y":2,"width":0,"height":50}})";
    }
    UiPrefs odd(tmp.path);
    REQUIRE(odd.load());
    CHECK(odd.density == Density::Touch);
    CHECK_FALSE(odd.textScale.has_value());
    CHECK_FALSE(odd.window.has_value());
}

TEST_CASE("ws085 prefs: the command line text scale wins over the saved one", "[ws085]")
{
    UiPrefs prefs;
    CHECK(resolveAppearance({}, prefs).textScale == TextScale::Normal);
    prefs.textScale = TextScale::Large;
    CHECK(resolveAppearance({}, prefs).textScale == TextScale::Large);
    AppearanceRequest cli;
    cli.textScale = TextScale::XLarge;
    CHECK(resolveAppearance(cli, prefs).textScale == TextScale::XLarge);
    CHECK(prefs.textScale == TextScale::Large); // las preferencias no se tocan: la opción manda sólo en ese arranque
}

TEST_CASE("ws085 window: minimum sizes per density and clamped to a small work area", "[ws085][window]")
{
    CHECK(minimumWindowSize(Density::Normal) == WindowSize{1024, 640});
    CHECK(minimumWindowSize(Density::Compact) == WindowSize{1024, 640});
    CHECK(minimumWindowSize(Density::Touch) == WindowSize{1180, 720});
    // 1366x768 con barra de tareas: el área útil es menor que el mínimo táctil en alto.
    CHECK(effectiveMinimum(Density::Touch, {0, 0, 1366, 728}) == WindowSize{1180, 720});
    CHECK(effectiveMinimum(Density::Touch, {0, 0, 1280, 680}) == WindowSize{1180, 680});
    CHECK(effectiveMinimum(Density::Normal, {0, 0, 800, 600}) == WindowSize{800, 600});
}

TEST_CASE("ws085 window: first launch centres 1280x760 on the main monitor", "[ws085][window]")
{
    const auto placed = placeWindow(std::nullopt, {{0, 0, 1920, 1040}}, Density::Normal);
    CHECK(placed == WindowRect{320, 140, 1280, 760});
    CHECK(placeWindow(std::nullopt, {}, Density::Normal) == WindowRect{0, 0, 1280, 760});
}

TEST_CASE("ws085 window: a small screen fits the work area", "[ws085][window]")
{
    // 1366x768 con la barra de tareas de 40 px.
    const auto placed = placeWindow(std::nullopt, {{0, 0, 1366, 728}}, Density::Normal);
    CHECK(placed.width == 1280);
    CHECK(placed.height == 728); // recortada al área útil
    CHECK(placed.y == 0);
    CHECK(placed.right() <= 1366);
    CHECK(placed.bottom() <= 728);
    // Pantalla aún menor que el mínimo: la ventana cabe antes que respetar el mínimo.
    const auto tiny = placeWindow(std::nullopt, {{0, 0, 900, 560}}, Density::Touch);
    CHECK(tiny == WindowRect{0, 0, 900, 560});
}

TEST_CASE("ws085 window: a saved position on a disconnected monitor is recovered", "[ws085][window]")
{
    const std::vector<WindowRect> only{{0, 0, 1920, 1040}};
    // Estaba en un segundo monitor a la derecha que ya no existe.
    const auto lost = placeWindow(SavedWindow{2200, 100, 1280, 760}, only, Density::Normal);
    CHECK(lost == WindowRect{320, 140, 1280, 760});
    // Estaba a la izquierda (coordenadas negativas).
    const auto left = placeWindow(SavedWindow{-1900, 50, 1280, 760}, only, Density::Normal);
    CHECK(left.x >= 0);
    CHECK(left.right() <= 1920);
    // Con ese segundo monitor presente se respeta.
    const std::vector<WindowRect> both{{0, 0, 1920, 1040}, {-1920, 0, 1920, 1040}};
    const auto kept = placeWindow(SavedWindow{-1900, 50, 1280, 760}, both, Density::Normal);
    CHECK(kept == WindowRect{-1900, 50, 1280, 760});
}

TEST_CASE("ws085 window: saved size is raised to the minimum, shrunk to the monitor and kept inside it",
          "[ws085][window]")
{
    const std::vector<WindowRect> one{{0, 0, 1920, 1040}};
    // Guardada con otra densidad más pequeña: en Táctil sube al mínimo táctil.
    const auto raised = placeWindow(SavedWindow{100, 100, 1024, 640}, one, Density::Touch);
    CHECK(raised.width == 1180);
    CHECK(raised.height == 720);
    // Casi toda fuera del monitor pero aún visible: se desplaza lo justo para entrar entera.
    const auto pushed = placeWindow(SavedWindow{1700, 900, 1280, 760}, one, Density::Normal);
    CHECK(pushed.right() == 1920);
    CHECK(pushed.bottom() == 1040);
    // Mayor que el monitor: se recorta.
    const auto big = placeWindow(SavedWindow{0, 0, 4000, 3000}, one, Density::Normal);
    CHECK(big == WindowRect{0, 0, 1920, 1040});
    // Visible por menos de 120x48 px: se considera perdida.
    const auto sliver = placeWindow(SavedWindow{1900, 1030, 1280, 760}, one, Density::Normal);
    CHECK(sliver == WindowRect{320, 140, 1280, 760});
}
