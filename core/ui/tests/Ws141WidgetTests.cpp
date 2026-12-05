// WS-141: widgets JUCE SIN ventana (nada en el escritorio) sobre MockEngine. Anillo de foco azul distinto del ámbar de
// lo seleccionado, icono propio y título accesible de «Escuchar sin plugin», menú del chip «+N» de las pestañas y «+1
// parámetro» en singular en Directo. Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "backlinedsp/ui/ChainTabs.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/Theme.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <functional>
#include <memory>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

std::unique_ptr<MockEngine> demoEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    const bool ok =
        MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error);
    INFO(error);
    REQUIRE(ok);
    return engine;
}
} // namespace

// El anillo es azul en el borde, deja un halo del color de fondo por dentro y no toca el relleno ámbar de lo
// seleccionado.
TEST_CASE_METHOD(JuceFixture, "ws141 widget: the focus ring is blue over the amber fill with a background halo",
                 "[ws141][widget][focus]")
{
    for (const auto mode : kAllThemes)
    {
        const Theme theme(mode);
        juce::Image image(juce::Image::ARGB, 60, 40, true);
        {
            juce::Graphics g(image);
            g.fillAll(theme.background());
            g.setColour(theme.selection()); // el relleno de un elemento seleccionado
            g.fillRoundedRectangle(2.0f, 2.0f, 56.0f, 36.0f, 6.0f);
            theme.paintFocusRing(g, juce::Rectangle<float>(0.0f, 0.0f, 60.0f, 40.0f), 6.0f);
        }
        INFO("tema " << static_cast<int>(mode));
        CHECK(image.getPixelAt(30, 1) == theme.focusRing()); // anillo de 2 px sobre el borde
        CHECK(image.getPixelAt(1, 20) == theme.focusRing());
        CHECK(image.getPixelAt(30, 2).getARGB() == theme.background().getARGB()); // halo interior de 1 px
        CHECK(image.getPixelAt(30, 20) == theme.selection()); // el relleno ámbar sigue siendo el de «seleccionado»
        CHECK(theme.focusRing() != theme.selection());
    }
}

TEST_CASE_METHOD(JuceFixture, "ws141 widget: listen without plugin has its own icon and says its state in the title",
                 "[ws141][widget][listen]")
{
    auto engine = demoEngine();
    engine->setPluginListenPublished(true); // WS-220 (b): el motor actual publica `listenBypass`
    PluginScreen view(*engine);
    view.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    view.setSize(1366, 768);
    engine->setListener([&](const RackChange&) { view.refresh(); });
    view.showPlugin(PluginId{3});

    CHECK(view.listenButton().icon() == Icon::Headphones);
    CHECK(view.listenButton().icon() != Icon::Bypass);
    CHECK(view.listenButton().getTitle().startsWith(
        "Escuchar sin plugin: pulsa para encender o apagar")); // WS-229 (c): antes «mantén pulsado»

    REQUIRE(view.listenPress());
    view.refresh();
    CHECK(view.listenButton().getTitle() ==
          "Escuchando sin plugin: pulsa para apagar"); // WS-229 (c): antes «suelta para volver»
    CHECK(view.bypassChip().text() == "Escuchando sin plugin");
    view.listenRelease();
    view.refresh();
    CHECK(view.listenButton().getTitle().startsWith("Escuchar sin plugin: pulsa para encender o apagar")); // WS-229 (c)
}

TEST_CASE_METHOD(JuceFixture, "ws141 widget: the +N chip menu lists the hidden tabs and choosing one runs onTab",
                 "[ws141][widget][tabs]")
{
    auto engine = demoEngine();
    const auto channel = engine->state().channels[1].id;
    for (int i = 0; i < 7; ++i)
        engine->addPlugin(channel, "Plugin nuevo");
    PluginScreen view(*engine);
    view.setStyle(Theme(ThemeMode::Dark), Density::Touch);
    view.setSize(1024, 800);
    engine->setListener([&](const RackChange&) { view.refresh(); });
    view.showPlugin(PluginId{3});
    // WS-209 (c): las pestañas de la fila pasaron a la columna de la cadena; aquí se prueba la franja con pestañas
    view.tabsBar().setPluginTabsVisible(true);
    view.resized();
    auto& bar = view.tabsBar();
    REQUIRE(bar.hiddenTabCount() > 0);

    // Un toque en el chip «+N» pide el menú; el selector inyectado lo recoge (sin ventana emergente) y devuelve la
    // elección.
    juce::PopupMenu shown;
    std::function<void(int)> choose;
    int menusShown = 0;
    bar.menuRunner = [&](juce::PopupMenu menu, std::function<void(int)> onChoice)
    {
        shown = std::move(menu);
        choose = std::move(onChoice);
        ++menusShown;
    };
    std::vector<PluginId> chosen;
    bar.onTab = [&](PluginId id) { chosen.push_back(id); };
    REQUIRE(bar.pressHiddenChip());
    REQUIRE(menusShown == 1);
    REQUIRE(choose);

    // El menú tiene un elemento por pestaña oculta, con el rótulo de esa pestaña.
    std::vector<int> ids;
    std::vector<juce::String> labels;
    for (juce::PopupMenu::MenuItemIterator it(shown); it.next();)
    {
        ids.push_back(it.getItem().itemID);
        labels.push_back(it.getItem().text);
    }
    REQUIRE(static_cast<int>(ids.size()) == bar.hiddenTabCount());
    for (std::size_t k = 0; k < ids.size(); ++k)
    {
        const auto index = static_cast<std::size_t>(ids[k] - 1);
        REQUIRE(index < bar.model().tabs.size());
        CHECK_FALSE(bar.tab(static_cast<int>(index))->isVisible()); // sólo las ocultas
        CHECK(labels[k].isNotEmpty());
    }

    // Cerrar el menú sin elegir (id 0) no cambia de pestaña; elegir un elemento ejecuta `onTab` con el plugin de esa
    // pestaña.
    choose(0);
    CHECK(chosen.empty());
    choose(ids.front());
    REQUIRE(chosen.size() == 1);
    CHECK(chosen.front() == bar.model().tabs[static_cast<std::size_t>(ids.front() - 1)].plugin);
}

// H11 de la auditoría: «PÁNICO», el título del diálogo de cierre y los encabezados de Canales se veían con serifas
// porque la capa antigua pedía «Inter» (no instalada) y JUCE caía en «<Sans-Serif>». `Theme::uiFont`/`uiFontAt` usan
// ahora la Plex embebida a cualquier tamaño y peso, y una tilde no cambia el ancho (no hay sustitución de fuente a
// mitad del texto).
TEST_CASE_METHOD(JuceFixture, "ws141 widget: Theme::uiFontAt always resolves to the embedded Plex typeface",
                 "[ws141][widget][font]")
{
    auto& fonts = FontRegistry::instance();
    REQUIRE(fonts.ensureLoaded());
    for (const auto mode : kAllThemes)
        for (const auto d : {Density::Normal, Density::Touch})
            for (const bool bold : {false, true})
                for (const float factor :
                     {1.0f, 1.2f, 1.4f, 1.8f}) // los tamaños de títulos y encabezados de la capa antigua
                {
                    const Theme theme(mode);
                    const float height = static_cast<float>(metricsFor(d).fontHeight) * factor;
                    const auto font = theme.uiFontAt(d, height, bold);
                    INFO("tema " << static_cast<int>(mode) << " densidad " << static_cast<int>(d) << " negrita " << bold
                                 << " x" << factor);
                    const auto expected = fonts.typeface(bold, false);
                    REQUIRE(expected != nullptr);
                    REQUIRE(font.getTypefacePtr() != nullptr);
                    CHECK(font.getTypefacePtr()->getName() == expected->getName());
                    CHECK(font.getTypefacePtr()->getName().containsIgnoreCase("plex"));
                    const auto width = [&](const char* text)
                    { return juce::GlyphArrangement::getStringWidthInt(font, juce::String::fromUTF8(text)); };
                    CHECK(std::abs(width("PÁNICO") - width("PANICO")) <= 1);
                    CHECK(std::abs(width("ÓRGANO") - width("ORGANO")) <= 1);
                    CHECK(std::abs(width("Sesión") - width("Sesion")) <= 1);
                }
    // `uiFont` (el tamaño de cuerpo) es el mismo caso con factor 1.
    CHECK(Theme(ThemeMode::Dark).uiFont(Density::Normal, true).getTypefacePtr()->getName() ==
          fonts.typeface(true, false)->getName());
}
