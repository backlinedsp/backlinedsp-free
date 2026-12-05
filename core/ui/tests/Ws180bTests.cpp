// WS-180 (b): módulo de plugin de la dirección A «Consola». Lógica pura (sin JUCE): reparto de celdas por ancho y
// prioridad, estado -> aspecto, familia -> miniatura de trazo, elección de meta y miniatura por ancho, y contraste de
// los textos de estado sobre el rayado ámbar. Nombres de TEST_CASE sólo ASCII.

#include "backlinedsp/ui/DesignTokens.h"
#include "backlinedsp/ui/LayoutMetrics.h"
#include "backlinedsp/ui/ThemeTokens.h"
#include "backlinedsp/ui/rack/ModuleLogic.h"
#include "backlinedsp/ui/rack/StripLayout.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <set>
#include <string>
#include <tuple>
#include <vector>

using namespace backlinedsp::ui;

namespace
{
ModuleCellsInput inputFor(Density d, int width, bool eye = true, bool solo = false)
{
    const auto m = layoutFor(d, TextScale::Normal);
    ModuleCellsInput in;
    in.width = width;
    in.ctl = m.ctl;
    in.textMin = m.textMin;
    in.eye = eye;
    in.solo = solo;
    return in;
}

std::uint32_t blend(std::uint32_t base, std::uint32_t over, double alpha)
{
    std::uint32_t out = 0xFF000000u;
    for (const int shift : {16, 8, 0})
    {
        const double b = static_cast<double>((base >> shift) & 0xFFu);
        const double o = static_cast<double>((over >> shift) & 0xFFu);
        out |= static_cast<std::uint32_t>(b + (o - b) * alpha + 0.5) << shift;
    }
    return out;
}
} // namespace

TEST_CASE("ws180b module: the solo cell is reserved but switched off by a constant", "[ws180][ws180b][module]")
{
    CHECK_FALSE(kModuleSoloCell);
}

TEST_CASE("ws180b module: the module is ctl + 20 high (64 Normal, 76 Touch) and three modules fit at 1366x768",
          "[ws180][ws180b][module]")
{
    const auto normal = layoutFor(Density::Normal, TextScale::Normal);
    const auto touch = layoutFor(Density::Touch, TextScale::Normal);
    CHECK(normal.cardFull == 64);
    CHECK(touch.cardFull == 76);
    CHECK(normal.cardCompact == normal.ctl);
    CHECK(touch.cardCompact == touch.ctl);
    // La biblioteca conserva su fila de siempre.
    CHECK(normal.libraryRow == 56);
    CHECK(normal.glyphFull == 44);
    for (const auto& m : {normal, touch})
    {
        // Sólo cuenta la zona de plugins de una tira a 1366x768 de ventana (alto de cliente 768).
        const int z = cardZoneHeight(m, 768);
        CHECK(cardCapacity(m, z, CardForm::Full) >= 3);
    }
}

TEST_CASE("ws180b cells: bypass, name, identity and eye tile the module and the touch targets are ctl wide",
          "[ws180][ws180b][cells]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        const auto in = inputFor(d, 260);
        const auto c = moduleCellsFor(in);
        CHECK(c.bypassX == 0);
        CHECK(c.bypassW == in.ctl);
        CHECK(c.nameX == c.bypassW);
        REQUIRE(c.eyeVisible);
        CHECK(c.eyeW == in.ctl);
        CHECK(c.eyeX + c.eyeW == in.width);
        CHECK(c.nameX + c.nameW == c.idX);
        CHECK(c.idW == in.ctl); // la columna de identidad es un objetivo táctil completo
        CHECK(c.idX + c.idW == c.eyeX);
        CHECK_FALSE(c.soloVisible);
    }
}

TEST_CASE("ws180b cells: priority is name, bypass, identity, eye, then solo", "[ws180][ws180b][cells]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        const auto base = inputFor(d, 0);
        const int floor = eyeTextMin(base.textMin) + 2 * base.namePad;
        bool eyeGone = false;
        bool soloGone = false;
        for (int w = 400; w >= 0; --w)
        {
            const auto c = moduleCellsFor(inputFor(d, w, true, true));
            INFO("ancho " << w);
            // El bypass siempre está (hasta donde cabe) y nada se sale ni se solapa.
            CHECK(c.bypassW == std::min(base.ctl, w));
            CHECK(c.nameX + c.nameW <= w);
            // La identidad nunca se quita mientras haya ancho para ella y no se solapa con el nombre
            CHECK(c.idW == std::min(base.ctl, std::max(0, w - c.bypassW)));
            CHECK(c.idX == c.nameX + c.nameW);
            if (c.eyeVisible)
            {
                CHECK_FALSE(eyeGone);    // una vez oculto no reaparece al estrechar
                CHECK(c.nameW >= floor); // el ojo no deja al nombre por debajo de su mínimo
                CHECK(c.eyeX >= c.idX + c.idW);
                CHECK(c.eyeX + c.eyeW == w);
            }
            else
                eyeGone = true;
            if (c.soloVisible)
            {
                CHECK(c.eyeVisible); // la S cede antes que el ojo
                CHECK_FALSE(soloGone);
                CHECK(c.nameW >= floor);
                CHECK(c.soloX == c.idX + c.idW); // entre la identidad y el ojo
                CHECK(c.soloX + c.soloW == c.eyeX);
                CHECK(c.soloW == base.ctl);
            }
            else
                soloGone = true;
        }
        CHECK(eyeGone);
        CHECK(soloGone);
    }
    // Sin pedirla, la S no aparece nunca, por ancho que haya.
    CHECK_FALSE(moduleCellsFor(inputFor(Density::Normal, 800)).soloVisible);
}

TEST_CASE("ws180b cells: the eye is dropped and neither the bypass nor the identity when the width is short",
          "[ws180][ws180b][cells]")
{
    const auto in = inputFor(Density::Touch, 56 + 56 + 40);
    const auto c = moduleCellsFor(in);
    CHECK(c.bypassW == in.ctl);
    CHECK(c.idW == in.ctl);
    CHECK_FALSE(c.eyeVisible);
    CHECK(c.nameW == 40);
    // Sin ojo pedido, no hay ojo aunque sobre sitio.
    CHECK_FALSE(moduleCellsFor(inputFor(Density::Normal, 300, false)).eyeVisible);
}

TEST_CASE("ws180b cells: eye widths with the identity column (Normal fits at 1366, Touch needs 240 px)",
          "[ws180][ws180b][cells]")
{
    // La columna de identidad (`ctl` de ancho, decisión del proyecto tras la QA) se lleva sitio del nombre: a 1366 px
    // con 5 tiras + salida la tarjeta mide 219 px en Normal (el ojo cabe) y 202 px en Táctil (el ojo ya no cabe: bypass
    // 56
    // + identidad 56 + ojo 56 + nombre mínimo 56 + relleno 16 = 240 px). El indicador «ventana abierta» sigue avisando.
    const auto n = moduleCellsFor(inputFor(Density::Normal, 219));
    CHECK(n.eyeVisible);
    CHECK(n.nameW >= eyeTextMin(inputFor(Density::Normal, 0).textMin));
    const auto t = inputFor(Density::Touch, 202);
    CHECK_FALSE(moduleCellsFor(t).eyeVisible);
    CHECK(moduleCellsFor(t).nameW == 90);
    int minimum = 0;
    for (int w = 100; w <= 400 && minimum == 0; ++w)
        if (moduleCellsFor(inputFor(Density::Touch, w)).eyeVisible)
            minimum = w;
    CHECK(minimum == 56 + 56 + 56 + eyeTextMin(t.textMin) + 16);
    CHECK(moduleCellsFor(inputFor(Density::Touch, 262)).eyeVisible); // 1920 px: la tarjeta mide ~330 px
}

TEST_CASE("ws180b sketch: each family gets its own drawing and the unknown ones get the plate",
          "[ws180][ws180b][sketch]")
{
    CHECK(moduleSketchFor(PluginFamily::EqFilter, "Pro-Q 4") == ModuleSketch::Eq);
    CHECK(moduleSketchFor(PluginFamily::Reverb, "Reverb plate") == ModuleSketch::Reverb);
    CHECK(moduleSketchFor(PluginFamily::DelayMod, "Echo") == ModuleSketch::Delay);
    CHECK(moduleSketchFor(PluginFamily::Dynamics, "Compresor voz") == ModuleSketch::Compressor);
    CHECK(moduleSketchFor(PluginFamily::Dynamics, "Gate") == ModuleSketch::Gate);
    CHECK(moduleSketchFor(PluginFamily::Dynamics, "ReaGate") == ModuleSketch::Compressor); // sólo palabra completa
    CHECK(moduleSketchFor(PluginFamily::Dynamics, "Noise Expander") == ModuleSketch::Gate);
    CHECK(moduleSketchFor(PluginFamily::Dynamics, "De-esser") == ModuleSketch::DeEsser);
    CHECK(moduleSketchFor(PluginFamily::Dynamics, "FabFilter Pro-DS deesser") == ModuleSketch::DeEsser);
    CHECK(moduleSketchFor(PluginFamily::Dynamics, "") == ModuleSketch::Compressor);
    CHECK(moduleSketchFor(PluginFamily::Dynamics, "Expansor") == ModuleSketch::Gate);
    CHECK(moduleSketchFor(PluginFamily::Dynamics, "Puerta de ruido") == ModuleSketch::Gate);
    CHECK(moduleSketchFor(PluginFamily::Dynamics, "Sibilancia") == ModuleSketch::DeEsser);
    CHECK(moduleSketchFor(PluginFamily::Dynamics, "Limitador") == ModuleSketch::Plate); // sin dibujo propio: placa
    CHECK(moduleSketchFor(PluginFamily::Dynamics, "Pro-L Limiter") == ModuleSketch::Plate);
    for (const auto f : {PluginFamily::Saturation, PluginFamily::Pitch, PluginFamily::Utility, PluginFamily::Other})
        CHECK(moduleSketchFor(f, "Cosa rara") == ModuleSketch::Plate);
    // Los nombres de los dibujos son distintos entre sí (para la ayuda y los lectores).
    std::set<std::string> names;
    for (const auto s : {ModuleSketch::Eq, ModuleSketch::Compressor, ModuleSketch::Gate, ModuleSketch::DeEsser,
                         ModuleSketch::Reverb, ModuleSketch::Delay, ModuleSketch::Plate})
        names.insert(moduleSketchName(s));
    CHECK(names.size() == 7);
}

TEST_CASE("ws180b sketch: the drawing follows the library classification of the plugin", "[ws180][ws180b][sketch]")
{
    // La familia sale de `pluginFamily` (la misma que la biblioteca): categoría VST3/CLAP o, si no decide, el nombre.
    CHECK(moduleSketchFor(pluginFamily("Fx|EQ", "Pro-Q 4"), "Pro-Q 4") == ModuleSketch::Eq);
    CHECK(moduleSketchFor(pluginFamily("Fx|Reverb", "Valhalla"), "Valhalla") == ModuleSketch::Reverb);
    CHECK(moduleSketchFor(pluginFamily("", "Gate"), "Gate") == ModuleSketch::Gate);
    CHECK(moduleSketchFor(pluginFamily("", "Compresor bajo"), "Compresor bajo") == ModuleSketch::Compressor);
    CHECK(moduleSketchFor(pluginFamily("", "De-esser"), "De-esser") == ModuleSketch::DeEsser);
    CHECK(moduleSketchFor(pluginFamily("Instrument|Synth", "Serum"), "Serum") == ModuleSketch::Plate);
}

TEST_CASE("ws180b look: every card state has a distinct look and none depends on colour alone", "[ws180][ws180b][look]")
{
    struct Case
    {
        CardState state;
        bool missing;
    };
    const Case cases[] = {{CardState::Active, false},  {CardState::Bypass, false}, {CardState::Loading, false},
                          {CardState::Failed, false},  {CardState::Failed, true},  {CardState::Sanitized, false},
                          {CardState::Inactive, false}};
    std::set<std::string> labels;
    std::set<std::tuple<int, bool, std::string>> looks;
    for (const auto& c : cases)
    {
        const auto look = moduleLookFor(c.state, c.missing);
        labels.insert(look.label);
        looks.insert({static_cast<int>(look.tone), look.ledFilled, look.label});
        CHECK(std::string(look.label).size() >= 2);
        CHECK(std::string(look.label).size() <= 5); // cabe en la celda de 44 px
    }
    // «ON» lo comparten activo y salida silenciada (éste con el LED rojo); el resto lleva su propio texto.
    CHECK(labels.size() == 6);
    CHECK(looks.size() == 7);
}

TEST_CASE("ws180b look: active is a filled green LED with ON and bypass has the four cues", "[ws180][ws180b][look]")
{
    const auto active = moduleLookFor(CardState::Active, false);
    CHECK(active.tone == ModuleTone::Ok);
    CHECK(active.ledFilled);
    CHECK(std::string(active.label) == "ON");
    CHECK_FALSE(active.stripes);
    CHECK_FALSE(active.strike);
    CHECK(active.bypassEnabled);

    const auto bypass = moduleLookFor(CardState::Bypass, false);
    CHECK(bypass.tone == ModuleTone::Bypass);
    CHECK_FALSE(bypass.ledFilled); // LED hueco
    CHECK(std::string(bypass.label) == "BYP");
    CHECK(bypass.stripes);       // rayado ámbar
    CHECK(bypass.strike);        // nombre tachado
    CHECK(bypass.bypassEnabled); // se puede volver a activar

    // Cargando, fallido, faltante e inactivo: la celda informa pero no manda orden.
    for (const auto s : {CardState::Loading, CardState::Failed, CardState::Inactive})
        CHECK_FALSE(moduleLookFor(s, false).bypassEnabled);
    CHECK(std::string(moduleLookFor(CardState::Failed, true).label) == "FALTA");
    CHECK(std::string(moduleLookFor(CardState::Failed, false).label) == "FALLO");
    CHECK(moduleLookFor(CardState::Sanitized, false).bypassEnabled);
}

TEST_CASE("ws180b look: the eye ink follows its status", "[ws180][ws180b][look]")
{
    CHECK(moduleEyeLookFor(EyeStatus::Closed) == ModuleEyeInk::Normal);
    CHECK(moduleEyeLookFor(EyeStatus::Hidden) == ModuleEyeInk::Normal);
    CHECK(moduleEyeLookFor(EyeStatus::Open) == ModuleEyeInk::Open);
    CHECK(moduleEyeLookFor(EyeStatus::NoEditor) == ModuleEyeInk::Dim);
    CHECK(moduleEyeLookFor(EyeStatus::Unavailable) == ModuleEyeInk::Dim);
    // Sobre PÁNICO y oculta son dos formas distintas (marca de aviso, y la oculta además tachada), no sólo dos rojos
    CHECK(moduleEyeLookFor(EyeStatus::PanicOver) == ModuleEyeInk::Over);
    CHECK(moduleEyeLookFor(EyeStatus::PanicHidden) == ModuleEyeInk::Hidden);
    CHECK(moduleEyeLookFor(EyeStatus::PanicOver) != moduleEyeLookFor(EyeStatus::PanicHidden));
}

TEST_CASE("ws180b meta: the vendor goes first, then the sketch narrows, then the unit and the format",
          "[ws180][ws180b][meta]")
{
    // Candidatas de la más completa a la más corta; las cuatro primeras se protegen con la miniatura.
    const std::vector<std::string> cands = {"1 . VST3 . 0,6 ms . Acme", "1 . VST3 . 0,6 ms", "1 . VST3 . 0,6",
                                            "1 . VST3", "1 . 0,6"};
    const auto widthOf = [](const std::string& s) { return static_cast<int>(s.size()) * 7; };
    const int wide = 48, narrow = 32, gap = 8;
    const auto choose = [&](int avail) { return chooseModuleMeta(cands, 4, avail, wide, narrow, gap, widthOf); };
    // Cabe todo, con la miniatura ancha.
    auto c = choose(24 * 7 + gap + wide);
    CHECK(c.index == 0);
    CHECK(c.sketchWidth == wide);
    // Sobra poco: se va el fabricante, la miniatura se queda.
    c = choose(17 * 7 + gap + wide);
    CHECK(c.index == 1);
    CHECK(c.sketchWidth == wide);
    // Menos: la miniatura se estrecha antes de perder la unidad.
    c = choose(17 * 7 + gap + narrow);
    CHECK(c.index == 1);
    CHECK(c.sketchWidth == narrow);
    // Menos aún: se pierde la unidad y luego la latencia, pero la miniatura (estrecha) se queda.
    c = choose(14 * 7 + gap + narrow);
    CHECK(c.index == 2);
    CHECK(c.sketchWidth == narrow);
    c = choose(8 * 7 + gap + narrow);
    CHECK(c.index == 3);
    CHECK(c.sketchWidth == narrow);
    // Sin sitio para ninguna de las protegidas con la miniatura: se va la miniatura y vuelve la meta.
    c = choose(52);
    CHECK(c.index == 4);
    CHECK(c.sketchWidth == 0);
    c = choose(60);
    CHECK(c.index == 3);
    CHECK(c.sketchWidth == 0);
    // Nada cabe: la más corta y sin miniatura (se corta con puntos suspensivos).
    c = choose(3);
    CHECK(c.index == 4);
    CHECK(c.sketchWidth == 0);
    // Sin candidatas no hay nada que elegir.
    CHECK(chooseModuleMeta({}, 4, 100, wide, narrow, gap, widthOf).sketchWidth == 0);
}

TEST_CASE("ws180b strip: the card header never carries the menu button or the editor thumbnail",
          "[ws180][ws180b][layout]")
{
    for (const auto d : {Density::Normal, Density::Touch, Density::Compact})
    {
        const auto m = layoutFor(d, TextScale::Normal);
        for (const int w : {150, 200, 260, 400, 600})
        {
            const auto fit = cardHeaderFit(m, w);
            CHECK_FALSE(fit.more);
            CHECK_FALSE(fit.thumbnail);
        }
    }
}

TEST_CASE("ws180b contrast: name and label stay AA over the amber stripes and the bypass cell tint",
          "[ws180][ws180b][contrast]")
{
    for (const auto mode : {ThemeMode::Dark, ThemeMode::Light, ThemeMode::Escenario})
    {
        const auto t = tokensFor(mode);
        // Peor caso: rayado (4 % + 10 %) y, encima, el fondo de la celda de bypass (12 %).
        const auto stripes = blend(blend(t.surface2, t.bypass, 0.04), t.bypass, 0.10);
        const auto cell = blend(stripes, t.bypass, 0.12);
        INFO("tema " << themeIndex(mode));
        CHECK(contrastRatio(t.bypassText, stripes) >= 4.5);
        CHECK(contrastRatio(t.bypassText, cell) >= 4.5);
        CHECK(contrastRatio(t.fg2, stripes) >= 4.5); // la meta en bypass usa fg2
        // El texto de «ON» y la meta del módulo normal.
        CHECK(contrastRatio(t.fg, t.surface2) >= 4.5);
        CHECK(contrastRatio(t.fg3, t.surface2) >= 4.5);
        // Ojo abierto y ojo en rojo: icono sobre su relleno.
        CHECK(contrastRatio(t.onAccent, t.accent) >= 4.5);
        CHECK(contrastRatio(t.onDanger, t.dangerFill) >= 4.5);
        // El verde del dibujo sobre la superficie del módulo se ve (elemento gráfico: 3:1).
        CHECK(contrastRatio(t.ok, t.surface2) >= 3.0);
    }
}

TEST_CASE(
    "ws180b cells: the identity is mandatory only when the name opens the mini-panel; otherwise the eye goes first",
    "[ws180][ws180b][cells]")
{
    const auto make = [](Density d, int w, bool opensScreen)
    {
        auto in = inputFor(d, w);
        in.nameOpensScreen = opensScreen;
        return in;
    };
    for (const auto d : {Density::Normal, Density::Touch})
    {
        const auto base = inputFor(d, 0);
        const int floor = eyeTextMin(base.textMin) + 2 * base.namePad;
        const int ctl = base.ctl;
        for (int w = 0; w <= 450; ++w)
        {
            INFO("ancho " << w);
            const auto mini = moduleCellsFor(make(d, w, false));  // el nombre despliega el mini-panel
            const auto screen = moduleCellsFor(make(d, w, true)); // el nombre abre la pantalla
            // Mini-panel: la identidad no se pierde mientras haya sitio; pantalla: nunca más identidad que ojo cabe
            // antes
            CHECK(mini.idW == std::min(ctl, std::max(0, w - mini.bypassW)));
            CHECK((screen.idW == 0 || screen.idW == ctl));
            // El ojo con el nombre abriendo la pantalla es siempre al menos tan visible como con el mini-panel
            CHECK((screen.eyeVisible || !mini.eyeVisible));
            // La identidad opcional sólo aparece si, tras el ojo, el nombre conserva su mínimo
            if (screen.idW > 0)
                CHECK(screen.nameW >= floor);
            if (screen.idW > 0 && base.eye)
                CHECK(screen.eyeVisible); // ojo > identidad
            // Sin solapes y todo dentro
            CHECK(screen.nameX + screen.nameW == screen.idX);
            CHECK(screen.idX + screen.idW <= w);
        }
    }
    // Táctil a 1366 (tarjeta de 202 px): con el mini-panel, LED + nombre + identidad (sin ojo); abriendo la pantalla,
    // LED + nombre + ojo (sin identidad).
    const auto touchMini = moduleCellsFor(make(Density::Touch, 202, false));
    CHECK(touchMini.idW == 56);
    CHECK_FALSE(touchMini.eyeVisible);
    const auto touchScreen = moduleCellsFor(make(Density::Touch, 202, true));
    CHECK(touchScreen.idW == 0);
    CHECK(touchScreen.eyeVisible);
    CHECK(touchScreen.eyeW == 56);
    CHECK(touchScreen.eyeX + touchScreen.eyeW == 202);
    CHECK(touchScreen.nameW == 202 - 56 - 56);
    // Normal a 1366 (219 px): LED + nombre + identidad + ojo en los dos casos
    for (const bool opensScreen : {false, true})
    {
        const auto n = moduleCellsFor(make(Density::Normal, 219, opensScreen));
        CHECK(n.idW == 44);
        CHECK(n.eyeVisible);
    }
    // Ancho intermedio documentado: con el mini-panel, entre 202 y 239 px en Táctil (y menos de 200 en Normal) gana la
    // identidad y el ojo se oculta; con la pantalla, la identidad aparece desde 240 px.
    CHECK(moduleCellsFor(make(Density::Touch, 239, false)).idW == 56);
    CHECK_FALSE(moduleCellsFor(make(Density::Touch, 239, false)).eyeVisible);
    CHECK_FALSE(moduleCellsFor(make(Density::Touch, 239, true)).idW > 0);
    CHECK(moduleCellsFor(make(Density::Touch, 240, true)).idW == 56);
    CHECK(moduleCellsFor(make(Density::Touch, 240, true)).eyeVisible);
    // La celda «S» (apagada) sigue entre la identidad y el ojo, también con la regla nueva
    auto solo = make(Density::Touch, 400, true);
    solo.solo = true;
    const auto c = moduleCellsFor(solo);
    CHECK(c.soloVisible);
    CHECK(c.soloX == c.idX + c.idW);
    CHECK(c.soloX + c.soloW == c.eyeX);
}
