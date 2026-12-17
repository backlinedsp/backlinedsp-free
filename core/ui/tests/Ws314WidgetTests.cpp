// WS-314 (k2 + i3): botones, nombres accesibles y avisos de lista vacía de la biblioteca de plugins, en `es` (iguales
// que antes), en `qps-ploc` (entre ⟦ ⟧) y en `en`. Widgets JUCE sin ventana sobre MockEngine: nada en el escritorio,
// ninguna entrada simulada, ningún escaneo real (el catálogo es el simulado). Cada test fija el idioma ANTES de
// construir la vista (los textos se leen al construir) y lo devuelve a `es`. Nombres de TEST_CASE sólo ASCII.

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/PluginLibraryView.h"
#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>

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
    LanguageGuard()
    {
        i18n::resetForTests(); // cada caso parte de `es` explícito
        i18n::setLanguage("es");
    }
    ~LanguageGuard()
    {
        i18n::resetForTests();
    }
};

juce::String u(const char* utf8)
{
    return juce::String::fromUTF8(utf8);
}

std::unique_ptr<MockEngine> loadEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    const bool ok = MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::FixtureOnly,
                                         EditionLimits::unlimited(), engine, error);
    INFO(error);
    REQUIRE(ok);
    return engine;
}

/// Biblioteca con las plantillas en memoria (sin carpeta: no toca el disco).
struct Screen
{
    explicit Screen(MockEngine& e) : engine(e), view(e, e, prefs)
    {
        view.setStyle(Theme(ThemeMode::Dark), Density::Normal);
        view.setSize(1280, 720);
        view.setTemplates(&store);
        view.refresh();
    }
    MockEngine& engine;
    LibraryPrefs prefs;
    TemplateStore store;
    PluginLibraryView view;
};

void checkWrapped(const juce::String& text)
{
    INFO(text);
    CHECK(text.startsWith(juce::String::fromUTF8("\xE2\x9F\xA6")));
    CHECK(text.endsWith(juce::String::fromUTF8("\xE2\x9F\xA7")));
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws314 k2 es: la biblioteca sigue diciendo lo mismo que antes", "[ws314][widgets]")
{
    const LanguageGuard guard;
    auto engine = loadEngine();
    Screen s(*engine);
    auto& v = s.view;
    const int total = static_cast<int>(engine->catalog().size());
    CHECK(v.getTitle() == "Plugins");
    CHECK(v.pluginsTabButton().text() == "Plugins (" + juce::String(total) + ")");
    CHECK(v.failedTabButton().text() == "Fallaron (2)");
    CHECK(v.templatesTabButton().text() == "Plantillas (0)");
    CHECK(v.filtersButton().text() == "Filtros");
    CHECK(v.scanButton().text() == "Escanear");
    CHECK(v.scanAllButton().text() == "Escanear todo");
    CHECK(v.cancelButton().text() == "Cancelar");
    CHECK(v.foldersButton().text() == u("Carpetas…"));
    CHECK(v.collectionButton().text() == u("Colección ▾"));
    CHECK(v.chip(0)->text() == u("★ Favoritos"));
    CHECK(v.chip(1)->text() == "Recientes");
    REQUIRE(v.chipByText("Latencia") != nullptr);
    REQUIRE(v.chipByText("Nombre") != nullptr);

    CHECK(v.closeButton().getTitle() == "Cerrar la biblioteca");
    CHECK(v.clearSearchButton().getTitle() == u("Borrar búsqueda"));
    CHECK(v.filtersButton().getTitle() == u("Mostrar u ocultar todos los filtros"));
    CHECK(v.scanButton().getTitle() == "Escanear plugins nuevos");
    CHECK(v.scanAllButton().getTitle() == "Volver a escanear todos los plugins");
    CHECK(v.cancelButton().getTitle() == "Cancelar el escaneo");
    CHECK(v.foldersButton().getTitle() == u("Carpetas de plugins: añadir discos y carpetas"));
    CHECK(v.collectionButton().getTitle() == u("Filtrar por colección de plugins"));
    CHECK(v.chip(0)->getTitle() == u("Mostrar sólo favoritos"));

    // Vista previa: «Añadir», «Elegir», «Sustituir» y «Añadir y seguir» según el modo.
    v.selectRow(0);
    CHECK(v.chooseButton().text() == u("Añadir"));
    CHECK(v.previewCollectionButton().text() == u("Colección…"));
    REQUIRE(v.addToButton(0) != nullptr);
    CHECK(v.addToButton(0)->getTitle().startsWith(u("Añadir a canal ")));
    PluginLibraryView::PickTarget pick;
    pick.channel = addTargets(engine->state()).front().channel;
    v.setPickTarget(pick);
    CHECK(v.chooseButton().text() == "Elegir");
    CHECK(v.chooseStayButton().text() == u("Añadir y seguir"));
    pick.replace = PluginId{1};
    v.setPickTarget(pick);
    CHECK(v.chooseButton().text() == "Reemplazar");
    v.setPickTarget(std::nullopt);

    // Avisos de lista vacía: título y pista (dos frases).
    v.setQuery("zzzz-no-existe");
    CHECK(v.emptyMessage() == u("Ningún plugin coincide con la búsqueda y los filtros\nToca «Quitar filtros»"));
    v.setQuery({});
    v.showTab(PluginLibraryView::Tab::Templates);
    CHECK(v.emptyMessage() ==
          u("Aún no hay plantillas\nEn un canal, toca «⋯» y «Guardar como plantilla…» para crear una"));
    v.showTab(PluginLibraryView::Tab::Plugins);
}

TEST_CASE_METHOD(JuceFixture, "ws314 i3 es: una plantilla guardada sale con sus piezas y sus botones",
                 "[ws314][widgets]")
{
    const LanguageGuard guard;
    auto engine = loadEngine();
    Screen s(*engine);
    TemplateInfo info;
    info.name = "Voz base";
    info.file = "Voz base.RfxChain";
    info.created = "2026-11-06 12:30";
    info.latencyMs = 1.5;
    info.plugins.push_back({PluginKey{PluginFormatId::Vst3, "x"}, "EQ voz", true});
    REQUIRE(s.store.add(info) == TemplateResult::Ok);
    s.view.refreshTemplates();
    CHECK(s.view.templatesTabButton().text() == "Plantillas (1)");
    s.view.showTab(PluginLibraryView::Tab::Templates);
    REQUIRE(s.view.templateApplyButtonCount(0) > 0);
    const auto label = addTargets(engine->state()).front().label;
    CHECK(s.view.templateApplyButton(0, 0)->getTitle() ==
          u("Aplicar la plantilla «Voz base» al canal ") + juce::String::fromUTF8(label.c_str()));
    s.view.setQuery("zzzz-no-existe");
    CHECK(s.view.emptyMessage() == u("Ninguna plantilla coincide con la búsqueda"));
}

TEST_CASE_METHOD(JuceFixture, "ws314 k2 qps-ploc: la biblioteca sale entre corchetes de pseudotraduccion",
                 "[ws314][widgets]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("qps-ploc"));
    auto engine = loadEngine();
    Screen s(*engine);
    auto& v = s.view;
    for (auto* b :
         {&v.pluginsTabButton(), &v.failedTabButton(), &v.templatesTabButton(), &v.filtersButton(), &v.scanButton(),
          &v.scanAllButton(), &v.cancelButton(), &v.foldersButton(), &v.collectionButton(), &v.clearFiltersButton()})
        checkWrapped(b->text());
    for (auto* b : {&v.closeButton(), &v.clearSearchButton(), &v.filtersButton(), &v.scanButton(), &v.foldersButton()})
        checkWrapped(b->getTitle());
    checkWrapped(v.chip(0)->text());
    checkWrapped(v.chip(1)->text());
    v.selectRow(0);
    checkWrapped(v.chooseButton().text());
    checkWrapped(v.previewCollectionButton().text());
    v.setQuery("zzzz-no-existe");
    CHECK(v.emptyMessage().contains(juce::String::fromUTF8("\xE2\x9F\xA6")));
}

TEST_CASE_METHOD(JuceFixture, "ws314 k2 en: la biblioteca sale en ingles (una muestra por caso)", "[ws314][widgets]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("en"));
    auto engine = loadEngine();
    Screen s(*engine);
    auto& v = s.view;
    // Una comprobación exacta, leída del catálogo; el resto, que no sea el español.
    CHECK(v.scanButton().text() == tr("app.library.button.scan"));
    CHECK(v.scanAllButton().text() != "Escanear todo");
    CHECK(v.filtersButton().text() != "Filtros");
    CHECK(v.failedTabButton().text() != "Fallaron (2)");
    CHECK(v.templatesTabButton().text() != "Plantillas (0)");
    CHECK(v.collectionButton().text() != u("Colección ▾"));
    CHECK(v.chip(1)->text() != "Recientes");
    CHECK(v.closeButton().getTitle() != "Cerrar la biblioteca");
    CHECK(v.foldersButton().getTitle() != u("Carpetas de plugins: añadir discos y carpetas"));
    v.selectRow(0);
    CHECK(v.chooseButton().text() != u("Añadir"));
    CHECK(v.previewCollectionButton().text() != u("Colección…"));
    v.showTab(PluginLibraryView::Tab::Templates);
    CHECK(v.emptyMessage() !=
          u("Aún no hay plantillas\nEn un canal, toca «⋯» y «Guardar como plantilla…» para crear una"));
    CHECK(v.emptyMessage().isNotEmpty());
}
