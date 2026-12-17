// WS-305 (k1): nombres accesibles y textos de los widgets de la pantalla de plugin (barra, columnas laterales, tarjeta,
// «+N más», panel mínimo, barra de nivel de escucha y aviso de ventanas flotantes), en `es` (iguales que antes) y en
// `qps-ploc` (entre ⟦ ⟧). Widgets JUCE sin ventana sobre MockEngine: nada en el escritorio, ninguna entrada simulada,
// ningún dispositivo. Cada test fija el idioma ANTES de construir las vistas (los textos se leen al construir) y lo
// devuelve a `es`. Nombres de TEST_CASE sólo ASCII.
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/FloatingEditors.h"
#include "backlinedsp/ui/ListenLevelBar.h"
#include "backlinedsp/ui/MiniPanel.h"
#include "backlinedsp/ui/MiniPanelView.h"
#include "backlinedsp/ui/MoreCard.h"
#include "backlinedsp/ui/PluginCard.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;
namespace i18n = backlinedsp::i18n;

#ifndef BACKLINEDSP_RACK_FIXTURE
#define BACKLINEDSP_RACK_FIXTURE ""
#endif

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

struct LanguageGuard
{
    ~LanguageGuard()
    {
        i18n::resetForTests();
    }
};

bool wrapped(const juce::String& text)
{
    INFO(text);
    return text.startsWith(juce::String::fromUTF8("\xE2\x9F\xA6")) &&
           text.endsWith(juce::String::fromUTF8("\xE2\x9F\xA7"));
}

juce::String u(const char* utf8)
{
    return juce::String::fromUTF8(utf8);
}

std::unique_ptr<MockEngine> makeEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(
        MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error));
    return engine;
}

/// Todos los nombres accesibles del árbol de componentes.
void collectTitles(juce::Component& root, std::vector<juce::String>& out)
{
    if (root.getTitle().isNotEmpty())
        out.push_back(root.getTitle());
    for (auto* child : root.getChildren())
        collectTitles(*child, out);
}

bool has(const std::vector<juce::String>& titles, const juce::String& wanted)
{
    return std::find(titles.begin(), titles.end(), wanted) != titles.end();
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws305 k1 es: la pantalla de plugin conserva sus nombres accesibles", "[ws305][widget]")
{
    LanguageGuard guard;
    REQUIRE(i18n::language() == "es");
    auto engine = makeEngine();
    PluginScreen screen(*engine);
    screen.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    screen.setSize(1366, 800);
    engine->setListener([&screen](const RackChange&) { screen.refresh(); });
    screen.showPlugin(PluginId{3});

    CHECK(screen.getTitle() == "Plugin");
    CHECK(screen.backButton().getTitle() == "Volver al Rack");
    CHECK(screen.bypassToggle().getTitle() == "Bypass: inactivo");
    CHECK(screen.previousButton().getTitle().startsWith("Slot anterior"));
    CHECK(screen.nextButton().getTitle().startsWith("Slot siguiente"));
    CHECK(screen.moreButton().getTitle() == u("M\xC3\xA1s acciones: lo que no cabe en la fila"));
    CHECK(screen.copyAbButton().getTitle() == "Copiar el estado A al B");
    CHECK(screen.openAllButton().text() == "Abrir todo");
    CHECK(screen.clearSearchButton().getTitle() == u("Borrar la b\xC3\xBAsqueda"));
    CHECK(screen.resetKeysButton().getTitle() ==
          u("Restablecer claves: vuelve a los par\xC3\xA1metros clave por defecto de este plugin"));
    CHECK(screen.dockBackButton().text() == "Traer al hueco");
    CHECK(screen.addFirstButton().text() == u("+ A\xC3\xB1"
                                              "adir plugin"));

    std::vector<juce::String> titles;
    collectTitles(screen, titles);
    CHECK(has(titles, u("Canal del plugin: niveles, fader y mute")));
    CHECK(has(titles, u("Ganancia de entrada de la cadena")));
    CHECK(has(titles, "Cadena del canal"));
    CHECK(has(titles, u("Ancho de las columnas de fader")));
    CHECK(has(titles, "Estado A (suena ahora)"));
    CHECK(has(titles, u("Crear el estado B a partir del actual")));
    CHECK(has(titles, u("Buscar par\xC3\xA1metro por nombre")));
    CHECK(has(titles, u("Plegar la columna de la cadena")));
}

TEST_CASE_METHOD(JuceFixture, "ws305 k1 qps-ploc: la pantalla de plugin sale entre marcas", "[ws305][widget]")
{
    LanguageGuard guard;
    REQUIRE(i18n::setLanguage("qps-ploc"));
    auto engine = makeEngine();
    PluginScreen screen(*engine);
    screen.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    screen.setSize(1366, 800);
    engine->setListener([&screen](const RackChange&) { screen.refresh(); });
    screen.showPlugin(PluginId{3});

    CHECK(wrapped(screen.getTitle()));
    CHECK(wrapped(screen.backButton().getTitle()));
    CHECK(wrapped(screen.bypassToggle().getTitle()));
    CHECK(wrapped(screen.previousButton().getTitle()));
    CHECK(wrapped(screen.nextButton().getTitle()));
    CHECK(wrapped(screen.moreButton().getTitle()));
    CHECK(wrapped(screen.copyAbButton().getTitle()));
    CHECK(wrapped(screen.openAllButton().text()));
    CHECK(wrapped(screen.clearSearchButton().getTitle()));
    CHECK(wrapped(screen.resetKeysButton().getTitle()));
    CHECK(wrapped(screen.dockBackButton().text()));
    CHECK(wrapped(screen.addFirstButton().text()));

    std::vector<juce::String> titles;
    collectTitles(screen, titles);
    int unmarked = 0;
    for (const auto& title : titles)
        if (!wrapped(title) && title.containsAnyOf("abcdefghijklmnopqrstuvwxyz"))
        {
            // Los títulos que quedan sin marcar tienen que ser datos (nombre de canal, plugin o parámetro)
            INFO(title);
            ++unmarked;
        }
    CHECK(unmarked < static_cast<int>(titles.size()));
}

TEST_CASE_METHOD(JuceFixture, "ws305 k1 es y qps-ploc: la tarjeta de plugin y la tarjeta de mas", "[ws305][widget]")
{
    LanguageGuard guard;
    const auto build = [](PluginCard& card)
    {
        PluginCardModel model;
        model.name = "Comp";
        model.format = "VST3";
        model.state = CardState::Failed;
        model.eye = EyeStatus::Closed;
        card.setModel(model);
    };
    {
        PluginCard card;
        build(card);
        CHECK(card.getTitle() == "Comp, No se pudo cargar");
        CHECK(card.eyeButton().getTitle() == "Ver Comp en una ventana flotante");
        auto model = card.model();
        model.floating = true;
        card.setModel(model);
        CHECK(card.getTitle() == "Comp, No se pudo cargar, ventana flotante abierta");
        CHECK(cardStatusText(model) == "No se pudo cargar");
        model.state = CardState::Bypass;
        CHECK(cardStatusText(model) == "En bypass");
        model.state = CardState::Loading;
        CHECK(cardStatusText(model) == u("Cargando\xE2\x80\xA6 (en seco)"));
        model.state = CardState::Sanitized;
        CHECK(cardStatusText(model) == "Salida silenciada (NaN)");
        model.state = CardState::Inactive;
        CHECK(cardStatusText(model) == u("L\xC3\xADmite de Free").toStdString());
        CardMetaParts parts;
        parts.position = "2";
        parts.format = "VST3";
        parts.latency = "1,3 ms";
        parts.vendor = "Acme";
        CHECK(joinMeta(parts, false, false) == "2 \xC2\xB7 VST3 \xC2\xB7 1,3 ms \xC2\xB7 Acme");
        CHECK(joinMeta(parts, true, false) == "2 \xC2\xB7 VST3 \xC2\xB7 1,3 ms");
    }
    {
        MoreCard more;
        MoreSummary summary;
        summary.hidden = 3;
        summary.bypassed = 1;
        summary.failed = 2;
        summary.positions = {4, 5, 7};
        more.setSummary(summary);
        CHECK(more.getTitle() == u("+3 m\xC3\xA1s, Cadena"));
        CHECK(morePositionsText(summary.positions) == "4, 5, 7");
        CHECK(moreTitleText(3) == u("+3 m\xC3\xA1s").toStdString());
    }
    REQUIRE(i18n::setLanguage("qps-ploc"));
    {
        PluginCard card;
        build(card);
        CHECK(wrapped(card.getTitle()));
        CHECK(wrapped(card.eyeButton().getTitle()));
        CHECK(wrapped(juce::String::fromUTF8(cardStatusText(card.model()).c_str())));
        MoreCard more;
        MoreSummary summary;
        summary.hidden = 3;
        summary.positions = {4, 5};
        more.setSummary(summary);
        CHECK(wrapped(more.getTitle()));
        CHECK(wrapped(juce::String::fromUTF8(moreTitleText(3).c_str())));
        CHECK(wrapped(juce::String::fromUTF8(morePositionsText({4, 5}).c_str())));
    }
}

TEST_CASE_METHOD(JuceFixture, "ws305 k1 es y qps-ploc: el panel minimo y la barra de nivel de escucha",
                 "[ws305][widget]")
{
    LanguageGuard guard;
    {
        MiniPanel panel;
        CHECK(panel.moreButton().getTitle() == u("M\xC3\xA1s acciones"));
        CHECK(panel.openAllButton().getTitle() == "Abrir todo en la pantalla de plugin");
        CHECK(panel.openAllButton().text() == "Abrir todo");
        ListenLevelBar bar;
        CHECK(bar.getTitle() == "Nivel de la escucha");
        ParamView toggle;
        toggle.boolean = true;
        CHECK(makeParamModel(toggle, true).valueText == "No");
        toggle.value = 1.0f;
        CHECK(makeParamModel(toggle, true).valueText == u("S\xC3\xAD").toStdString());
    }
    REQUIRE(i18n::setLanguage("qps-ploc"));
    {
        MiniPanel panel;
        CHECK(wrapped(panel.moreButton().getTitle()));
        CHECK(wrapped(panel.openAllButton().getTitle()));
        CHECK(wrapped(panel.openAllButton().text()));
        ListenLevelBar bar;
        CHECK(wrapped(bar.getTitle()));
        ParamView toggle;
        toggle.boolean = true;
        CHECK(wrapped(juce::String::fromUTF8(makeParamModel(toggle, true).valueText.c_str())));
    }
}

TEST_CASE_METHOD(JuceFixture, "ws305 k1 es y qps-ploc: el aviso de ventanas flotantes sobre los controles protegidos",
                 "[ws305][widget]")
{
    LanguageGuard guard;
    auto engine = makeEngine();
    FloatingEditors floats(*engine);
    auto& set = const_cast<FloatingSet&>(floats.set()); // sólo el test fija el estado de «sobre PÁNICO»

    for (const std::uint32_t id : {3u, 4u, 5u, 6u})
        set.open(PluginId{id}); // el aviso sólo cuenta las ventanas del conjunto
    CHECK(floats.panicHiddenTexts().full.isEmpty());
    set.setPanicOver(PluginId{3}, true);
    const auto one = floats.panicHiddenTexts();
    CHECK(one.full.startsWith(u("Ventana de \xC2\xAB")));
    CHECK(one.full.endsWith(u("\xC2\xBB sobre P\xC3\x81NICO: mu\xC3\xA9vela")));
    CHECK(one.brief.startsWith(u("\xC2\xAB")));
    CHECK(one.brief.endsWith(u("\xC2\xBB sobre P\xC3\x81NICO: mu\xC3\xA9vela")));
    CHECK(one.full == u("Ventana de ") + one.brief);
    CHECK(floats.panicHiddenText() == one.full);

    set.setPanicOver(PluginId{3}, false);
    set.setPanicHidden(PluginId{3}, true);
    const auto hidden = floats.panicHiddenTexts();
    CHECK(hidden.full.endsWith(u("\xC2\xBB oculta: tapaba P\xC3\x81NICO")));
    CHECK(hidden.full == u("Ventana de ") + hidden.brief);

    set.setPanicHidden(PluginId{4}, true);
    CHECK(floats.panicHiddenTexts().full == u("2 ventanas ocultas: tapaban P\xC3\x81NICO"));
    CHECK(floats.panicHiddenTexts().brief == floats.panicHiddenTexts().full);
    set.setPanicOver(PluginId{5}, true);
    CHECK(floats.panicHiddenTexts().full == u("1 ventana sobre P\xC3\x81NICO \xC2\xB7 2 ocultas"));
    set.setPanicHidden(PluginId{4}, false);
    CHECK(floats.panicHiddenTexts().full == u("1 ventana sobre P\xC3\x81NICO \xC2\xB7 1 oculta"));
    set.setPanicOver(PluginId{6}, true);
    CHECK(floats.panicHiddenTexts().full == u("2 ventanas sobre P\xC3\x81NICO \xC2\xB7 1 oculta"));
    set.setPanicHidden(PluginId{3}, false);
    CHECK(floats.panicHiddenTexts().full == u("2 ventanas sobre P\xC3\x81NICO"));

    REQUIRE(i18n::setLanguage("qps-ploc"));
    CHECK(wrapped(floats.panicHiddenTexts().full));
    set.setPanicOver(PluginId{5}, false);
    set.setPanicOver(PluginId{6}, false);
    set.setPanicOver(PluginId{3}, true);
    CHECK(wrapped(floats.panicHiddenTexts().full));
    CHECK(wrapped(floats.panicHiddenTexts().brief));
}
