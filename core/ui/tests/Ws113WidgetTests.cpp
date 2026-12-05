// WS-113: panel de edición v3 con widgets JUCE SIN ventana (nada en el escritorio) sobre MockEngine, que registra las
// órdenes editor.* tal como las vería el motor. Cubre el hueco (>= 1256 x 640 a 1280 x 760), las pestañas de la cadena
// y el selector de canal (cambio de plugin con un clic: editor.hide + editor.open, nunca editor.close, sin parpadeo de
// la lista), la hoja «Parámetros», el respaldo sin editor o con rechazo, el aviso de ajuste del editor al hueco (escala
// y recorte de WS-115 simulados), las ventanas flotantes (persisten, varias a la vez, tope de 8, posición recordada,
// minimizar, cerrar todas, indicador en la tarjeta) y los pasos menos: clic simple en la carátula de la tarjeta,
// «Añadir y seguir» y «+» de las pestañas. Los casos contra el motor real están en Ws113RealTests.cpp. Nombres de
// TEST_CASE sólo ASCII (ctest en Windows).

#include "backlinedsp/ui/ChainTabs.h"
#include "backlinedsp/ui/FloatingEditors.h"
#include "backlinedsp/ui/PluginCard.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using Catch::Approx;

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

struct ScaleGuard
{
    ScaleGuard() : saved(currentTextScale())
    {
    }
    ~ScaleGuard()
    {
        setCurrentTextScale(saved);
    }
    TextScale saved;
};

using Kind = MockEngine::EditorCall::Kind;

bool disjoint(const juce::Rectangle<int>& a, const juce::Rectangle<int>& b)
{
    return !a.intersects(b);
}

/// El panel sobre MockEngine con ventanas flotantes. El canal 2 del demo lleva los plugins 3 (con editor) y 4 (sin
/// editor salvo que se lo des).
struct Panel
{
    explicit Panel(std::uint32_t plugin = 3, Density d = Density::Normal, int width = 1280, int height = 760,
                   ThemeMode mode = ThemeMode::Dark)
        : engine(demoEngine()), view(*engine), floats(*engine)
    {
        engine->setHasEditor(PluginId{4}, true);
        root.addAndMakeVisible(view);
        root.setBounds(100, 50, width, height);
        view.setStyle(Theme(mode), d);
        view.setBounds(0, 0, width, height);
        floats.setAreasOverride({{0, 0, 1920, 1040}});
        floats.setDisplayOverride(0);
        floats.setUiPrefs(&prefs);
        floats.onChanged = [this] { view.floatingChanged(); };
        floats.onStatus = [this](const juce::String& s, NoticeClass) { status = s; };
        view.setFloatingEditors(&floats);
        view.onClose = [this] { ++closed; };
        view.onStatus = [this](const juce::String& s, NoticeClass) { status = s; };
        view.onCloseAllFloating = [this] { floats.closeAll(); };
        view.onAddAfter = [this] { ++addRequests; };
        engine->setListener(
            [this](const RackChange&)
            {
                view.refresh();
                floats.refresh();
            });
        view.showPlugin(PluginId{plugin});
    }
    int count(Kind kind, std::optional<PluginId> plugin = std::nullopt) const
    {
        int n = 0;
        for (const auto& c : engine->editorCalls())
            n += c.kind == kind && (!plugin || c.plugin == *plugin) ? 1 : 0;
        return n;
    }
    std::vector<MockEngine::EditorCall> calls() const
    {
        return engine->editorCalls();
    }
    std::unique_ptr<MockEngine> engine;
    juce::Component root;
    PluginScreen view;
    FloatingEditors floats;
    UiPrefs prefs; ///< en memoria: no escribe nada en el disco del usuario
    int closed = 0;
    int addRequests = 0;
    juce::String status;
};

/// Un RackView con biblioteca sobre MockEngine, sin ventanas flotantes reales.
struct RackRig
{
    explicit RackRig(Density d = Density::Normal) : engine(demoEngine())
    {
        engine->setHasEditor(PluginId{4}, true);
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->setSize(1280, 800);
        rack->floatingEditors().setAreasOverride({{0, 0, 1920, 1040}});
        rack->floatingEditors().setDisplayOverride(0);
    }
    int count(Kind kind, std::optional<PluginId> plugin = std::nullopt) const
    {
        int n = 0;
        for (const auto& c : engine->editorCalls())
            n += c.kind == kind && (!plugin || c.plugin == *plugin) ? 1 : 0;
        return n;
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

juce::MouseEvent mouseAt(juce::Component& c, juce::Point<int> p, bool dragged = false)
{
    const auto pf = p.toFloat();
    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pf, juce::ModifierKeys(), 0.0f, 0.0f,
                            0.0f, 0.0f, 0.0f, &c, &c, juce::Time::getCurrentTime(), pf, juce::Time::getCurrentTime(), 1,
                            dragged);
}
} // namespace

// ---- (1) El hueco --------------------------------------------------------------------------------------------------
TEST_CASE_METHOD(
    JuceFixture,
    "ws113 widget: el hueco mide 924 con la cadena desplegada y 1092 con ella plegada, a 1280 x 760 en Normal",
    "[ws113][widget]")
{
    Panel p(3, Density::Normal, 1280, 760);
    auto body = p.view.bodyBounds();
    INFO("hueco " << body.getWidth() << " x " << body.getHeight());
    // WS-209 (b) y (c): antes el hueco medía 1256 (ancho menos 2 márgenes). La columna del canal quita 96 + 8 px y la
    // de la cadena, desplegada, 220 + 8 (924) o, plegada a una franja, 52 + 8 (1092).
    CHECK(body.getWidth() == 1256 - 104 - 228);
    p.view.toggleSideFold();
    body = p.view.bodyBounds();
    CHECK(body.getWidth() == 1256 - 104 - 60);
    CHECK(body.getHeight() >= 640);
    p.view.toggleSideFold();
    body = p.view.bodyBounds();
    CHECK(body.getWidth() == 1256 - 104 - 228);
    const auto sent = p.view.editorPlacement();
    CHECK(sent.width == body.getWidth());
    CHECK(sent.height == body.getHeight());
    CHECK(sent.frame == EditorFrame::None);
    CHECK_FALSE(sent.fullscreen);
    // La barra, la franja y el hueco no se pisan y el hueco llega al borde inferior con 4 px
    CHECK(p.view.headerBounds().contains(p.view.stripBounds())); // WS-139: las pestanas van en la fila de la barra
    CHECK(body.getY() >= p.view.headerBounds().getBottom());
    CHECK(body.getY() >= p.view.stripBounds().getBottom());
    CHECK(body.getBottom() <= p.view.getHeight());
    CHECK(p.view.getHeight() - body.getBottom() <= 8);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws113 widget: la franja y el hueco caben a tres tamanos de texto, dos densidades y tres anchos",
                 "[ws113][widget][audit]")
{
    ScaleGuard guard;
    for (const auto scale : {TextScale::Normal, TextScale::Large, TextScale::XLarge})
        for (const auto d : {Density::Normal, Density::Touch})
            for (const int width : {860, 1024, 1280})
            {
                setCurrentTextScale(scale);
                Panel p(3, d, width, d == Density::Touch ? 900 : 800);
                // WS-209 (c): las pestañas de la fila pasaron a la columna de la cadena; aquí se prueba la franja con
                // ellas
                p.view.tabsBar().setPluginTabsVisible(true);
                p.view.resized();
                INFO("texto " << static_cast<int>(scale) << ", " << densityName(d) << ", ancho " << width);
                const auto m = layoutFor(d, scale);
                const auto strip = p.view.stripBounds();
                CHECK(strip.getHeight() == m.ctl);
                CHECK(p.view.getLocalBounds().contains(strip));
                CHECK(p.view.bodyBounds().getY() >= strip.getBottom());
                CHECK(p.view.bodyBounds().getWidth() > 0);
                CHECK(p.view.bodyBounds().getHeight() > 0);
                // Las pestanas, el selector de canal y «+» (hijos de la franja): objetivo tactil y dentro de ella
                auto& bar = p.view.tabsBar();
                CHECK(bar.getHeight() >= m.ctl);
                CHECK(bar.addButton().getHeight() >= m.ctl);
                CHECK(bar.addButton().getWidth() >= m.ctl);
                CHECK(bar.getLocalBounds().contains(bar.addButton().getBounds()));
                for (int i = 0; i < bar.tabCount(); ++i)
                {
                    if (!bar.tab(i)->isVisible())
                        continue; // WS-139: va al menu del chip «+N»
                    CHECK(bar.tab(i)->getHeight() >= m.ctl);
                    CHECK(bar.tab(i)->getWidth() >= m.ctl);
                    const auto where = bar.tabBounds(i);
                    if (bar.model().tabs.size() >= 1 && !bar.scrolls())
                    {
                        CHECK(bar.getLocalBounds().contains(where));
                        CHECK(disjoint(where, bar.addButton().getBounds()));
                    }
                }
                for (int i = 0; i < bar.channelButtonCount(); ++i)
                {
                    if (bar.channelButton(i)->getBounds().isEmpty())
                        continue; // fuera de la ventana de botones del selector
                    CHECK(bar.channelButton(i)->getHeight() >= m.ctl);
                    CHECK(bar.channelButton(i)->getWidth() >= m.ctl);
                    CHECK(disjoint(bar.channelButton(i)->getBounds(), bar.tabsAreaBounds()));
                }
                // Las demas partes de la franja (Escuchar, chips) no pisan a las pestanas
                for (auto* c : std::initializer_list<juce::Component*>{&p.view.listenButton(), &p.view.bypassChip(),
                                                                       &p.view.showChip(), &p.view.noEditorChip()})
                    if (c->isVisible() && !c->getBounds().isEmpty())
                    {
                        CHECK(p.view.headerBounds().contains(c->getBounds())); // WS-139
                        CHECK(disjoint(bar.getBounds(), c->getBounds()));
                    }
                // La barra: botones disjuntos y del tamano de un control
                std::vector<juce::Rectangle<int>> parts;
                for (auto* c : std::initializer_list<juce::Component*>{
                         &p.view.backButton(), &p.view.previousButton(), &p.view.nextButton(), &p.view.bypassToggle(),
                         &p.view.paramsButton(), &p.view.floatButton(), &p.view.abButton(AbSlot::A),
                         &p.view.abButton(AbSlot::B)})
                {
                    if (!c->isVisible())
                        continue;
                    CHECK(c->getHeight() == m.ctl);
                    CHECK(c->getWidth() >= m.ctl);
                    CHECK(p.view.headerBounds().contains(c->getBounds()));
                    parts.push_back(c->getBounds());
                }
                for (std::size_t a = 0; a < parts.size(); ++a)
                    for (std::size_t b = a + 1; b < parts.size(); ++b)
                        CHECK(disjoint(parts[a], parts[b]));
            }
}

// ---- (2) Pestanas y selector de canal ------------------------------------------------------------------------------
TEST_CASE_METHOD(JuceFixture, "ws113 widget: las pestanas son la cadena del canal y la activa lleva el titulo completo",
                 "[ws113][widget][tabs]")
{
    Panel p(3);
    auto& bar = p.view.tabsBar();
    REQUIRE(bar.tabCount() == 2);
    CHECK(bar.tab(0)->isCurrent());
    CHECK_FALSE(bar.tab(1)->isCurrent());
    CHECK(bar.currentTabIndex() == 0);
    // El nombre completo y el formato van al titulo de la pestana activa; la otra, el nombre
    const auto label = juce::String::fromUTF8(p.view.state().label.c_str());
    CHECK(bar.tab(0)->text().contains(label));
    CHECK(bar.tab(0)->text().contains(juce::String::fromUTF8(p.view.state().format.c_str())));
    CHECK(bar.tab(1)->text() == juce::String::fromUTF8(p.engine->state().channels[1].slots[1].label.c_str()));
    // El selector de canal lista todos los canales y marca el actual
    REQUIRE(bar.channelButtonCount() == static_cast<int>(p.engine->state().channels.size()));
    int current = 0;
    for (int i = 0; i < bar.channelButtonCount(); ++i)
        current += bar.channelButton(i)->isCurrent() ? 1 : 0;
    CHECK(current == 1);
    // La franja sustituye a la identidad: el nombre completo no esta en ninguna otra parte del panel
    CHECK_FALSE(p.view.stripBounds().isEmpty());
}

TEST_CASE_METHOD(JuceFixture, "ws113 widget: un clic en otra pestana cambia de editor con hide y open, nunca close",
                 "[ws113][widget][tabs]")
{
    Panel p(3);
    REQUIRE(p.count(Kind::Open, PluginId{3}) == 1);
    auto& bar = p.view.tabsBar();
    const auto before = p.calls().size();
    bar.tab(1)->activate();
    CHECK(p.view.plugin() == PluginId{4});
    const auto calls = p.calls();
    REQUIRE(calls.size() == before + 2);
    CHECK(calls[before].kind == Kind::Hide);
    CHECK(calls[before].plugin == PluginId{3});
    CHECK(calls[before + 1].kind == Kind::Open);
    CHECK(calls[before + 1].plugin == PluginId{4});
    CHECK(calls[before + 1].placement.frame == EditorFrame::None); // sigue en el hueco, sin marco
    CHECK(calls[before + 1].focus.bringToFront);                   // un clic es un gesto
    CHECK(p.count(Kind::Close) == 0);                              // ocultar conserva la memoria del editor
    CHECK(p.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Hidden);
    CHECK(p.engine->pluginDetail(PluginId{4}).editor == EditorStatus::Visible);
    CHECK(bar.tab(1)->isCurrent());
    CHECK(p.view.nav().switches() == 1);

    // Volver a la primera: el editor oculto vuelve (open sobre la ventana que existe), todavia sin close
    bar.tab(0)->activate();
    CHECK(p.view.plugin() == PluginId{3});
    CHECK(p.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Visible);
    CHECK(p.engine->pluginDetail(PluginId{4}).editor == EditorStatus::Hidden);
    CHECK(p.count(Kind::Close) == 0);
    // Un clic en la pestana activa no manda nada
    const auto steady = p.calls().size();
    bar.tab(0)->activate();
    CHECK(p.calls().size() == steady);
}

TEST_CASE_METHOD(JuceFixture, "ws113 widget: cambiar de pestana no deja ver la lista generica ni un hueco vacio",
                 "[ws113][widget][tabs]")
{
    Panel p(3);
    REQUIRE(p.view.editorBodyActive());
    p.view.tabsBar().tab(1)->activate();
    // Justo despues del clic: el cuerpo sigue siendo el hueco del editor (visible o abriendose), no la lista
    CHECK(p.view.editorBodyActive());
    CHECK_FALSE(p.view.showsFallback());
    CHECK(p.view.bannerText().isEmpty());
    p.view.tabsBar().tab(0)->activate();
    CHECK(p.view.editorBodyActive());
    CHECK_FALSE(p.view.showsFallback());
}

TEST_CASE_METHOD(JuceFixture, "ws113 widget: las flechas y las pestanas comparten el mismo camino",
                 "[ws113][widget][tabs]")
{
    Panel p(3);
    REQUIRE(p.view.goNext());
    CHECK(p.view.plugin() == PluginId{4});
    CHECK(p.view.tabsBar().tab(1)->isCurrent());
    p.view.nextButton().onClick(); // cruza al canal siguiente
    CHECK(p.view.plugin() != PluginId{4});
    CHECK(p.count(Kind::Close) == 0);
    // La franja sigue a la cadena del canal nuevo
    int currentTabs = 0;
    for (int i = 0; i < p.view.tabsBar().tabCount(); ++i)
        currentTabs += p.view.tabsBar().tab(i)->isCurrent() ? 1 : 0;
    CHECK(currentTabs == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws113 widget: el selector de canal cambia de canal sin salir y cae en el mismo slot",
                 "[ws113][widget][tabs]")
{
    Panel p(3);
    const auto& channels = p.engine->state().channels;
    // El canal 1 del demo tiene los plugins 1 y 2: el slot 0 del 3 (que es el slot 0 de su canal) cae en el 1
    REQUIRE(channels[0].slots.size() >= 1);
    const auto target = channels[0].slots.front().id;
    const auto before = p.calls().size();
    p.view.tabsBar().channelButton(0)->activate();
    CHECK(p.view.plugin() == target);
    CHECK(p.view.state().channel == channels[0].id);
    CHECK(p.view.nav().channel() == channels[0].id);
    CHECK(p.view.nav().origin() == PanelOrigin::Rack); // cambiar de canal no cambia el origen
    CHECK(p.closed == 0);                              // sin salir del panel
    const auto calls = p.calls();
    REQUIRE(calls.size() >= before + 1);
    CHECK(calls[before].kind == Kind::Hide);
    CHECK(p.count(Kind::Close) == 0);

    // WS-226: un canal vacio tambien se abre (estado vacio con «+ Anadir plugin»); ya no avisa ni se queda donde estaba
    ChannelId empty;
    int emptyIndex = -1;
    for (std::size_t i = 0; i < channels.size(); ++i)
        if (channels[i].slots.empty())
        {
            empty = channels[i].id;
            emptyIndex = static_cast<int>(i);
        }
    if (emptyIndex >= 0)
    {
        CHECK(p.view.switchToChannel(empty));
        CHECK(p.view.emptyMode());
        CHECK(p.view.emptyChannel() == empty);
        CHECK_FALSE(p.view.plugin().isValid());
        CHECK(p.status.isEmpty());
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws113 widget: el mas de las pestanas pide anadir detras del activo y con SHOW esta bloqueado",
                 "[ws113][widget][tabs]")
{
    Panel p(3);
    CHECK(p.view.tabsBar().addButton().isEnabled());
    p.view.tabsBar().addButton().onClick();
    CHECK(p.addRequests == 1);
    REQUIRE(p.engine->setShowMode(true) == CommandResult::Ok);
    CHECK_FALSE(p.view.tabsBar().addButton().isEnabled());
    p.view.requestAddAfter();
    CHECK(p.addRequests == 1); // el cajon no se abre con SHOW (ADR-0012)
}

// ---- (1) Hoja «Parametros» y respaldo -------------------------------------------------------------------------------
TEST_CASE_METHOD(JuceFixture, "ws113 widget: Esc cierra primero la hoja Parametros y despues vuelve al modo de origen",
                 "[ws113][widget][sheet]")
{
    Panel p(3);
    p.view.openParamsSheet();
    REQUIRE(p.view.paramsSheetOpen());
    CHECK(p.view.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK_FALSE(p.view.paramsSheetOpen());
    CHECK(p.closed == 0);
    CHECK(p.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Visible); // el editor volvio
    CHECK(p.view.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK(p.closed == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws113 widget: la hoja Parametros no sobrevive a un cambio de pestana",
                 "[ws113][widget][sheet]")
{
    Panel p(3);
    p.view.openParamsSheet();
    REQUIRE(p.view.paramsSheetOpen());
    p.view.tabsBar().tab(1)->activate();
    CHECK_FALSE(p.view.paramsSheetOpen());
    CHECK(p.view.plugin() == PluginId{4});
    CHECK(p.engine->pluginDetail(PluginId{4}).editor == EditorStatus::Visible);
    CHECK(p.count(Kind::Close) == 0);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws113 widget: si el motor rechaza el editor aparece la lista sola, un aviso y Editor para reintentar",
                 "[ws113][widget][fallback]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        auto engine = demoEngine();
        engine->setRejectEditorOpen(PluginId{3}, "No se pudo crear el editor de pl3");
        PluginScreen view(*engine);
        view.setStyle(Theme(ThemeMode::Dark), d);
        view.setSize(1280, 900);
        engine->setListener([&](const RackChange&) { view.refresh(); });
        view.showPlugin(PluginId{3});
        INFO(densityName(d));
        CHECK(view.showsFallback());
        CHECK(view.paramList().controlCount() > 0);
        CHECK(view.bannerText().contains("No se pudo crear el editor de pl3"));
        CHECK_FALSE(view.paramsButton().isVisible()); // la lista ya es la vista
        REQUIRE(view.editorButton().isVisible());
        CHECK(view.editorButton().getHeight() >= minTouchTarget(d));
        engine->setRejectEditorOpen(PluginId{3}, "");
        engine->setEditorError(PluginId{3}, {});
        view.editorButton().onClick(); // reintentar
        CHECK(view.showsEditorMarker());
        CHECK(view.bannerText().isEmpty());
        CHECK_FALSE(view.editorButton().isVisible());
    }
}

// ---- (3) El editor cabe --------------------------------------------------------------------------------------------
TEST_CASE_METHOD(JuceFixture, "ws113 widget: un editor mayor que el hueco se escala y Flotante lo abre a tamano real",
                 "[ws113][widget][fit]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        auto engine = demoEngine();
        engine->setEditorNaturalSize(PluginId{3}, 1600, 1000);
        PluginScreen view(*engine);
        FloatingEditors floats(*engine);
        floats.setAreasOverride({{0, 0, 1920, 1040}});
        floats.setDisplayOverride(0);
        view.setFloatingEditors(&floats);
        floats.onChanged = [&] { view.floatingChanged(); };
        view.setStyle(Theme(ThemeMode::Dark), d);
        view.setSize(1280, d == Density::Touch ? 900 : 760);
        engine->setListener(
            [&](const RackChange&)
            {
                view.refresh();
                floats.refresh();
            });
        view.showPlugin(PluginId{3});
        INFO(densityName(d));
        REQUIRE(view.state().editorSize.known);
        CHECK(view.state().editorSize.width == 1600);
        CHECK(view.editorFit() == FitState::Scaled);
        const auto& tabs = view.tabsBar().model();
        REQUIRE_FALSE(tabs.tabs.empty());
        // WS-239: ya no hay chip de ajuste en la fila: el único botón es «Flotante» (la pestana lleva sólo nombre y
        // formato)
        CHECK(tabs.activeTitle.find(" %") == std::string::npos);
        CHECK(view.floatButton().isVisible());
        CHECK((view.floatButton().text() == "Flotante" || view.floatButton().text().isEmpty())); // Táctil: sólo icono
        CHECK(view.floatButton().getHeight() >= minTouchTarget(d));
        CHECK(view.bodyBounds().getY() >= view.headerBounds().getBottom());
        CHECK_FALSE(view.floatButton().getBounds().intersects(view.stripBounds()));

        // «Flotante»: ventana con marco, tamano natural y fit none
        view.floatButton().onClick();
        REQUIRE(view.floatingNow());
        const auto& call = engine->editorCalls().back();
        CHECK(call.kind == Kind::Open);
        CHECK(call.placement.frame == EditorFrame::Native);
        CHECK(call.placement.fit == EditorFit::None);
        CHECK(call.placement.width == 0); // tamano natural: sólo se coloca
        CHECK(call.placement.height == 0);
        CHECK_FALSE(call.placement.fullscreen);
        CHECK(engine->pluginDetail(PluginId{3}).placement.width == 1600);
        CHECK(engine->pluginDetail(PluginId{3}).placement.scale == Approx(1.0));
        CHECK(view.floatButton().isToggled()); // ya no esta en el hueco: «Flotante ✓»
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws113 widget: un editor que no cabe ni escalado dice desplazable y uno que cabe no avisa",
                 "[ws113][widget][fit]")
{
    {
        auto engine = demoEngine();
        engine->setEditorNaturalSize(PluginId{3}, 3000, 2000);
        PluginScreen view(*engine);
        view.setStyle(Theme(ThemeMode::Dark), Density::Normal);
        view.setSize(1280, 760);
        engine->setListener([&](const RackChange&) { view.refresh(); });
        view.showPlugin(PluginId{3});
        CHECK(view.editorFit() == FitState::Scrollable);
        CHECK(view.tabsBar().model().activeTitle.find("desplazable") == std::string::npos); // WS-139
        CHECK(view.floatButton().text() == "Flotante"); // WS-239: sin chip de ajuste
    }
    {
        auto engine = demoEngine();
        engine->setEditorNaturalSize(PluginId{3}, 800, 500);
        PluginScreen view(*engine);
        view.setStyle(Theme(ThemeMode::Dark), Density::Normal);
        view.setSize(1280, 760);
        engine->setListener([&](const RackChange&) { view.refresh(); });
        view.showPlugin(PluginId{3});
        CHECK(view.editorFit() == FitState::Natural);
        CHECK(view.tabsBar().model().activeTitle.find("%") == std::string::npos);
        CHECK(view.bodyBounds().getHeight() >= 640); // sin aviso, el hueco entero
    }
}

// ---- (4) Ventanas flotantes ----------------------------------------------------------------------------------------
TEST_CASE_METHOD(JuceFixture,
                 "ws113 widget: Flotante abre una ventana con marco, tamano natural y fit none, y el hueco la explica",
                 "[ws113][widget][float]")
{
    Panel p(3);
    p.engine->setEditorNaturalSize(PluginId{3}, 900, 600);
    REQUIRE(p.view.showsEditorMarker());
    const auto before = p.calls().size();
    p.view.floatButton().onClick();
    const auto calls = p.calls();
    REQUIRE(calls.size() == before + 2);
    CHECK(calls[before].kind == Kind::Close); // la ventana del hueco no tiene marco: se cierra y se abre con el nativo
    CHECK(calls[before + 1].kind == Kind::Open);
    const auto& open = calls[before + 1];
    CHECK(open.placement.frame == EditorFrame::Native);
    CHECK(open.placement.fit == EditorFit::None);
    CHECK_FALSE(open.placement.fullscreen);
    CHECK(open.placement.width == 0);
    CHECK(open.placement.height == 0);
    CHECK(open.placement.x >= 0);
    CHECK(open.placement.display == 0);
    CHECK(p.floats.contains(PluginId{3}));
    CHECK(p.view.floatingNow());
    CHECK_FALSE(p.view.showsEditorMarker()); // ya no es el editor del hueco
    CHECK_FALSE(p.view.editorBodyActive());
    CHECK(p.view.floatButton().isSelected());
    CHECK(p.view.dockBackButton().isVisible());
    CHECK(p.view.dockBackButton().getHeight() >= minTouchTarget(Density::Normal));
    CHECK(p.view.bodyBounds().contains(p.view.dockBackButton().getBounds()));
    CHECK(p.view.tabsBar().tab(0)->floating());
    CHECK(p.view.closeAllButton().isVisible());
    CHECK(p.view.closeAllButton().getTitle().contains("(1)")); // WS-139: el recuento va en el nombre accesible
    CHECK_FALSE(p.view.showsParamList());                      // no se ve la lista detras del marcador
    CHECK(p.engine->pluginDetail(PluginId{3}).placement.frame == "native");
}

TEST_CASE_METHOD(JuceFixture,
                 "ws113 widget: la ventana flotante persiste al volver, al liberar el panel y al cambiar de plugin",
                 "[ws113][widget][float]")
{
    Panel p(3);
    p.view.floatEditor(true);
    REQUIRE(p.floats.contains(PluginId{3}));
    const int hides = p.count(Kind::Hide);
    const int closes = p.count(Kind::Close);
    p.view.tabsBar().tab(1)->activate(); // otra pestana: el plugin 3 sigue flotante
    CHECK(p.count(Kind::Hide, PluginId{3}) == 0);
    CHECK(p.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Visible);
    CHECK(p.floats.contains(PluginId{3}));
    CHECK(p.view.tabsBar().tab(0)->floating());
    p.view.backButton().onClick(); // Volver
    p.view.releaseEditor();        // lo que hace RackView al cambiar de modo
    CHECK(p.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Visible);
    CHECK(p.floats.contains(PluginId{3}));
    CHECK(p.count(Kind::Hide, PluginId{3}) == 0);
    CHECK(p.count(Kind::Close) == closes); // sólo el close del cambio de marco al hacerla flotante
    (void)hides;
    // Volver a entrar en el plugin: el marcador, sin abrir otra ventana ni otro editor.open
    const int opens = p.count(Kind::Open, PluginId{3});
    p.view.showPlugin(PluginId{3});
    CHECK(p.view.floatingNow());
    CHECK(p.count(Kind::Open, PluginId{3}) == opens);
}

TEST_CASE_METHOD(JuceFixture, "ws113 widget: Traer al hueco y Flotante por segunda vez devuelven el editor al hueco",
                 "[ws113][widget][float]")
{
    Panel p(3);
    p.view.floatEditor(true);
    REQUIRE(p.view.floatingNow());
    p.view.dockBackButton().onClick();
    CHECK_FALSE(p.view.floatingNow());
    CHECK_FALSE(p.floats.contains(PluginId{3}));
    // editor.close de la ventana con marco y open sin marco en el hueco
    const auto calls = p.calls();
    CHECK(calls[calls.size() - 2].kind == Kind::Close);
    CHECK(calls.back().kind == Kind::Open);
    CHECK(calls.back().placement.frame == EditorFrame::None);
    CHECK(p.view.showsEditorMarker());
    CHECK_FALSE(p.view.dockBackButton().isVisible());
    CHECK_FALSE(p.view.closeAllButton().isVisible());

    p.view.floatEditor(true);
    REQUIRE(p.view.floatingNow());
    p.view.floatButton().onClick(); // «Flotante» con la ventana ya flotante: la devuelve
    CHECK_FALSE(p.view.floatingNow());
    CHECK(p.floats.count() == 0);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws113 widget: si el usuario cierra la ventana flotante con su marco el editor vuelve al hueco",
                 "[ws113][widget][float]")
{
    Panel p(3);
    p.engine->setEditorNaturalSize(PluginId{3}, 900, 600);
    p.view.floatEditor(true);
    p.floats.refresh(); // la ve visible: a partir de ahora, un cierre ajeno es del usuario
    REQUIRE(p.floats.contains(PluginId{3}));
    p.engine->simulateEditorClosedByUser(PluginId{3}, false); // el boton del marco oculta la ventana
    p.floats.refresh();
    CHECK_FALSE(p.floats.contains(PluginId{3}));
    CHECK_FALSE(p.view.floatingNow());
    const auto& last = p.engine->editorCalls().back();
    CHECK(last.kind == Kind::Open);
    CHECK(last.placement.frame == EditorFrame::None); // vuelve al hueco, sin marco
    CHECK(p.view.showsEditorMarker());
}

TEST_CASE_METHOD(JuceFixture, "ws113 widget: hay varias flotantes a la vez, con tope de 8 y aviso al llegar",
                 "[ws113][widget][float]")
{
    Panel p(3);
    // Dar editor a 10 plugins (el demo trae menos)
    const auto channel = p.engine->state().channels[0].id;
    while (p.engine->session().plugins.size() < 10)
        REQUIRE(p.engine->addPlugin(channel, "Plugin nuevo") == CommandResult::Ok);
    std::vector<PluginId> ids;
    for (const auto& plugin : p.engine->session().plugins)
    {
        p.engine->setHasEditor(plugin.id, true);
        ids.push_back(plugin.id);
    }
    REQUIRE(ids.size() >= 9);
    for (std::size_t i = 0; i < 8; ++i)
        CHECK(p.floats.open(ids[i], false) == FloatingEditors::OpenResult::Opened);
    CHECK(p.floats.count() == 8);
    p.status.clear();
    CHECK(p.floats.open(ids[8], false) == FloatingEditors::OpenResult::Limit);
    CHECK(p.floats.count() == 8);
    CHECK(p.status.contains("8 ventanas"));
    CHECK(p.engine->pluginDetail(ids[8]).editor == EditorStatus::Closed); // la novena no se abrio
    // Una ya abierta se trae al frente sin contar contra el tope
    CHECK(p.floats.open(ids[2], false) == FloatingEditors::OpenResult::Brought);
    // Cada una en su sitio: la cascada no las apila exactamente
    std::vector<std::pair<int, int>> where;
    for (std::size_t i = 0; i < 8; ++i)
    {
        const auto at = p.engine->pluginDetail(ids[i]).placement;
        where.emplace_back(at.x, at.y);
    }
    std::sort(where.begin(), where.end());
    CHECK(std::adjacent_find(where.begin(), where.end()) == where.end());
    // Cerrar todas
    CHECK(p.floats.closeAll() == 8);
    CHECK(p.floats.count() == 0);
    for (std::size_t i = 0; i < 8; ++i)
    {
        INFO("plugin " << ids[i].value);
        // El que el panel esta enseñando (el 3) vuelve a su hueco; el resto queda sin ventana
        CHECK(p.engine->pluginDetail(ids[i]).editor ==
              (ids[i] == PluginId{3} ? EditorStatus::Visible : EditorStatus::Closed));
    }
}

TEST_CASE_METHOD(JuceFixture, "ws113 widget: con el tope lleno Flotante avisa y el editor del panel sigue en el hueco",
                 "[ws113][widget][float]")
{
    Panel p(3);
    const auto channel = p.engine->state().channels[0].id;
    while (p.engine->session().plugins.size() < 10)
        REQUIRE(p.engine->addPlugin(channel, "Plugin nuevo") == CommandResult::Ok);
    std::vector<PluginId> others;
    for (const auto& plugin : p.engine->session().plugins)
    {
        p.engine->setHasEditor(plugin.id, true);
        if (plugin.id != PluginId{3} && others.size() < 8)
            others.push_back(plugin.id);
    }
    for (const auto id : others)
        REQUIRE(p.floats.open(id, false) == FloatingEditors::OpenResult::Opened);
    REQUIRE(p.floats.set().full());
    p.status.clear();
    p.view.floatButton().onClick();
    CHECK_FALSE(p.view.floatingNow());
    CHECK(p.status.contains("8 ventanas"));
    CHECK(p.view.showsEditorMarker()); // sigue donde estaba
    CHECK(p.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Visible);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws113 widget: la posicion de cada ventana se recuerda por plugin y se reabre donde estaba",
                 "[ws113][widget][float]")
{
    Panel p(3);
    p.engine->setEditorNaturalSize(PluginId{3}, 900, 600);
    p.engine->setEditorNaturalSize(PluginId{4}, 700, 500);
    p.view.floatEditor(true);
    p.floats.refresh();
    const auto first = p.engine->editorCalls().back().placement;
    // El usuario la arrastra a otro sitio y la cierra desde el panel
    p.engine->simulateEditorMoved(PluginId{3}, 640, 300);
    p.floats.refresh(true);
    const auto key = floatingKey(p.engine->state(), PluginId{3});
    REQUIRE(key.has_value());
    const auto saved = p.prefs.floatPosition(*key);
    REQUIRE(saved.has_value());
    CHECK(saved->x == 640);
    CHECK(saved->y == 300);
    CHECK(saved->width == 900);
    p.view.dockFloating();
    CHECK(p.floats.count() == 0);
    // Reabrir: vuelve a (640, 300), no a la cascada
    p.view.floatEditor(true);
    const auto again = p.engine->editorCalls().back().placement;
    CHECK(again.x == 640);
    CHECK(again.y == 300);
    CHECK((first.x != 640 || first.y != 300));
    // Otro plugin: su propia posicion (cascada), no la del primero
    p.view.tabsBar().tab(1)->activate();
    p.view.floatEditor(true);
    const auto other = p.engine->editorCalls().back().placement;
    CHECK((other.x != 640 || other.y != 300));
    CHECK(p.floats.count() == 2);
    // Lo guardado cabe: la posicion es la del archivo ui-prefs.json de esa clave
    CHECK(p.floats.savedPosition(PluginId{3}).has_value());
}

TEST_CASE_METHOD(JuceFixture, "ws113 widget: minimizar la app oculta las ventanas flotantes y restaurarla las muestra",
                 "[ws113][widget][float]")
{
    Panel p(3);
    p.view.floatEditor(true);
    p.view.tabsBar().tab(1)->activate();
    p.view.floatEditor(true);
    p.floats.refresh();
    REQUIRE(p.floats.count() == 2);
    const int shows = p.count(Kind::Show);
    p.floats.windowMinimised(true);
    CHECK(p.floats.minimised());
    CHECK(p.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Hidden);
    CHECK(p.engine->pluginDetail(PluginId{4}).editor == EditorStatus::Hidden);
    p.floats.refresh(); // ocultas por nosotros: no se toman por cerradas por el usuario
    CHECK(p.floats.count() == 2);
    p.floats.windowMinimised(true); // idempotente
    CHECK(p.count(Kind::Hide, PluginId{3}) == 1);
    p.floats.windowMinimised(false);
    CHECK(p.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Visible);
    CHECK(p.engine->pluginDetail(PluginId{4}).editor == EditorStatus::Visible);
    CHECK(p.count(Kind::Show) == shows + 2);
    for (const auto& c : p.calls())
        if (c.kind == Kind::Show)
            CHECK_FALSE(c.focus.bringToFront); // restaurar nunca pide el primer plano
    CHECK(p.floats.count() == 2);
}

TEST_CASE_METHOD(JuceFixture, "ws113 widget: Cerrar todas cierra las ventanas flotantes y el boton desaparece",
                 "[ws113][widget][float]")
{
    Panel p(3);
    p.view.floatEditor(true);
    p.view.tabsBar().tab(1)->activate();
    p.view.floatEditor(true);
    REQUIRE(p.floats.count() == 2);
    REQUIRE(p.view.closeAllButton().isVisible());
    CHECK(p.view.closeAllButton().getHeight() >= minTouchTarget(Density::Normal));
    p.view.closeAllButton().onClick();
    CHECK(p.floats.count() == 0);
    CHECK(p.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Closed);
    CHECK_FALSE(p.view.closeAllButton().isVisible());
    CHECK_FALSE(p.view.floatingNow());
    // El plugin que el panel estaba enseñando (el 4) recupera su editor en el hueco, sin marco
    CHECK(p.view.plugin() == PluginId{4});
    CHECK(p.view.showsEditorMarker());
    CHECK(p.engine->pluginDetail(PluginId{4}).editor == EditorStatus::Visible);
    CHECK(p.engine->pluginDetail(PluginId{4}).placement.frame == "none");
}

TEST_CASE_METHOD(JuceFixture, "ws113 widget: quitar un plugin con ventana flotante la saca del registro",
                 "[ws113][widget][float]")
{
    Panel p(3);
    p.view.floatEditor(true);
    p.view.tabsBar().tab(1)->activate();
    REQUIRE(p.floats.contains(PluginId{3}));
    REQUIRE(p.engine->removePlugin(PluginId{3}) == CommandResult::Ok);
    p.floats.refresh();
    CHECK_FALSE(p.floats.contains(PluginId{3}));
}

TEST_CASE_METHOD(JuceFixture, "ws113 widget: un plugin sin editor no se puede poner en una ventana flotante",
                 "[ws113][widget][float]")
{
    Panel p(3);
    p.engine->setHasEditor(PluginId{4}, false);
    p.view.tabsBar().tab(1)->activate();
    CHECK_FALSE(p.view.floatButton().isVisible());
    CHECK(p.floats.open(PluginId{4}, true) == FloatingEditors::OpenResult::NoEditor);
    CHECK(p.floats.count() == 0);
    CHECK(p.status.isNotEmpty());
}

// ---- (4) y (5) Con RackView
// ------------------------------------------------------------------------------------------
TEST_CASE_METHOD(JuceFixture,
                 "ws113 widget: la ventana flotante persiste al cambiar de modo y la tarjeta lleva el indicador",
                 "[ws113][widget][rack][float]")
{
    RackRig r;
    REQUIRE(r.rack->runAction("plugin:pl3") == "ok");
    REQUIRE(r.rack->runAction("plugin:float") == "ok");
    REQUIRE(r.rack->floatingCount() == 1);
    const int hides = r.count(Kind::Hide, PluginId{3});
    // Cambiar de modo (I/O, Rack) no oculta ni cierra la ventana flotante
    r.rack->runAction("view:io");
    CHECK_FALSE(r.rack->pluginScreenVisible());
    CHECK(r.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Visible);
    CHECK(r.count(Kind::Hide, PluginId{3}) == hides);
    r.rack->runAction("view:rack");
    CHECK(r.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Visible);
    // La tarjeta del Rack lo indica
    PluginCardView* card = nullptr;
    for (int i = 0; i < r.rack->columnCount() && card == nullptr; ++i)
        card = r.rack->column(i)->cards().cardFor(PluginId{3});
    REQUIRE(card != nullptr);
    CHECK(card->model().floating);
    CHECK(card->getTitle().contains("flotante"));
    PluginCardView* other = r.rack->column(1)->cards().cardFor(PluginId{4});
    if (other != nullptr)
        CHECK_FALSE(other->model().floating);
    // «Cerrar todas» (la paleta y el panel lo llaman): cierra y quita el indicador
    CHECK(r.rack->closeAllFloatingWindows() == 1);
    CHECK(r.rack->floatingCount() == 0);
    CHECK(r.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Closed);
    CHECK_FALSE(card->model().floating);
    // Sin ventanas: lo dice y no cierra nada
    CHECK(r.rack->closeAllFloatingWindows() == 0);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws113 widget: entrar de nuevo en un plugin flotante muestra el marcador y Traer al hueco lo devuelve",
                 "[ws113][widget][rack][float]")
{
    RackRig r;
    REQUIRE(r.rack->runAction("plugin:pl3") == "ok");
    REQUIRE(r.rack->runAction("plugin:float") == "ok");
    REQUIRE(r.rack->runAction("plugin:close") == "ok"); // Volver al Rack: la ventana sigue
    REQUIRE(r.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Visible);
    const int opens = r.count(Kind::Open, PluginId{3});
    REQUIRE(r.rack->runAction("plugin:pl3") == "ok");
    CHECK(r.rack->pluginScreen()->floatingNow());
    CHECK(r.count(Kind::Open, PluginId{3}) == opens); // no abre otra ventana
    CHECK(r.rack->runAction("plugin:dock") == "ok");
    CHECK(r.rack->floatingCount() == 0);
    CHECK(r.rack->pluginScreen()->showsEditorMarker());
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws113 widget: un clic simple en la caratula de la tarjeta abre el panel y en el texto sigue el mini-panel",
    "[ws113][widget][card]")
{
    PluginCard card;
    card.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
    PluginCardModel model;
    model.name = "Pro-Q 4";
    model.format = "VST3";
    card.setModel(model);
    card.setSize(320, card.metrics().cardFull);
    int activated = 0;
    int opened = 0;
    card.onActivate = [&] { ++activated; };
    card.onOpenScreen = [&] { ++opened; };
    const auto layout = card.layout();
    // Clic en la miniatura de trazo (WS-180 b: sustituye a la caratula, la caja de identidad)
    REQUIRE_FALSE(layout.sketch.isEmpty());
    card.mouseDown(mouseAt(card, layout.sketch.getCentre()));
    card.mouseUp(mouseAt(card, layout.sketch.getCentre()));
    CHECK(opened == 1);
    CHECK(activated == 0);
    // Clic en el texto: el mini-panel de siempre
    card.mouseDown(mouseAt(card, layout.text.getCentre()));
    card.mouseUp(mouseAt(card, layout.text.getCentre()));
    CHECK(opened == 1);
    CHECK(activated == 1);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws113 widget: un clic en la caratula de una tarjeta del Rack abre el panel con el Rack de origen",
                 "[ws113][widget][card][rack]")
{
    RackRig r;
    PluginCardView* card = r.rack->column(1)->cards().cardFor(PluginId{3});
    REQUIRE(card != nullptr);
    const auto box = card->layout().sketch; // WS-180 (b): la miniatura de trazo sustituye a la caratula
    REQUIRE_FALSE(box.isEmpty());
    card->mouseDown(mouseAt(*card, box.getCentre()));
    card->mouseUp(mouseAt(*card, box.getCentre()));
    REQUIRE(r.rack->pluginScreenVisible());
    CHECK(r.rack->pluginScreen()->plugin() == PluginId{3});
    CHECK(r.rack->pluginScreen()->origin() == PanelOrigin::Rack);
    CHECK(r.rack->pluginScreen()->nav().open());
    // Atras: vuelve al Rack y cierra la navegacion del panel
    r.rack->pluginScreen()->close();
    CHECK_FALSE(r.rack->pluginScreenVisible());
    CHECK_FALSE(r.rack->pluginScreen()->nav().open());
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws113 widget: Anadir y seguir encadena varios plugins sin cerrar el cajon y Elegir entra en el ultimo",
    "[ws113][widget][library]")
{
    RackRig r;
    const auto channel = r.engine->state().channels[0].id;
    const int gap = static_cast<int>(r.engine->state().channels[0].slots.size());
    r.rack->showPlugins(true, PluginLibraryView::PickTarget{channel, gap});
    REQUIRE(r.rack->pluginsVisible());
    auto* lib = r.rack->pluginsView();
    REQUIRE(r.rack->runAction("plugins:select:3") == "ok");
    CHECK(lib->chooseStayButton().isVisible());
    CHECK(lib->chooseStayButton().text() ==
          juce::String(juce::CharPointer_UTF8("Añadir y seguir"))); // UTF-8 sin doble codificar
    CHECK(lib->chooseStayButton().text().length() == 15);
    CHECK(lib->chooseStayButton().getHeight() >= minTouchTarget(Density::Normal));
    const auto base = r.engine->state().channels[0].slots.size();

    lib->chooseStayButton().onClick();
    CHECK(r.rack->pluginsVisible()); // el cajon sigue abierto
    REQUIRE(r.engine->state().channels[0].slots.size() == base + 1);
    CHECK(lib->pickTarget()->gap == gap + 1); // el siguiente va detras del que se acaba de anadir
    lib->chooseStayButton().onClick();
    CHECK(r.rack->pluginsVisible());
    REQUIRE(r.engine->state().channels[0].slots.size() == base + 2);
    const auto& slots = r.engine->state().channels[0].slots;
    CHECK(slots[static_cast<std::size_t>(gap)].id.value < slots[static_cast<std::size_t>(gap) + 1].id.value);

    // «Elegir» el tercero cierra el cajon y entra en el panel del ULTIMO anadido
    lib->chooseButton().onClick();
    CHECK_FALSE(r.rack->pluginsVisible());
    REQUIRE(r.engine->state().channels[0].slots.size() == base + 3);
    REQUIRE(r.rack->pluginScreenVisible());
    CHECK(r.rack->pluginScreen()->plugin() ==
          r.engine->state().channels[0].slots[static_cast<std::size_t>(gap) + 2].id);
}

TEST_CASE_METHOD(JuceFixture, "ws113 widget: Anadir y seguir no aparece al sustituir ni en el modo explorar",
                 "[ws113][widget][library]")
{
    RackRig r;
    REQUIRE(r.rack->runAction("replace:pl3") == "ok");
    REQUIRE(r.rack->pluginsVisible());
    r.rack->pluginsView()->selectRow(0);
    CHECK_FALSE(r.rack->pluginsView()->chooseStayButton().isVisible());
    r.rack->showPlugins(false);
    r.rack->showPlugins(true); // explorar: ya tiene sus botones «Anadir a: n»
    r.rack->pluginsView()->selectRow(0);
    CHECK_FALSE(r.rack->pluginsView()->chooseStayButton().isVisible());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws113 widget: el mas del panel abre la biblioteca detras del activo y al elegir entra en el nuevo",
                 "[ws113][widget][library]")
{
    RackRig r;
    REQUIRE(r.rack->runAction("plugin:pl3") == "ok");
    const auto channel = r.engine->state().channels[1].id;
    const PluginId next{r.engine->session().nextId.pl};
    r.engine->setHasEditor(next, true);
    REQUIRE(r.rack->runAction("plugin:add") == "ok");
    CHECK(r.rack->pluginScreenVisible()); // WS-229 (a): el cajon es un lateral dentro de la pantalla (antes otra capa)
    CHECK(r.rack->librarySideOpen());
    REQUIRE(r.rack->pluginsVisible());
    CHECK(r.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Hidden); // editor.hide, nunca close
    const auto& pick = r.rack->pluginsView()->pickTarget();
    REQUIRE(pick.has_value());
    CHECK(pick->channel == channel);
    CHECK(pick->gap == 1); // detras del plugin 3, que es el slot 0 de su canal
    CHECK_FALSE(pick->replace.isValid());
    REQUIRE(r.rack->runAction("plugins:select:3") == "ok");
    REQUIRE(r.rack->runAction("plugins:pick") == "ok");
    CHECK_FALSE(r.rack->pluginsVisible());
    REQUIRE(r.rack->pluginScreenVisible());
    CHECK(r.rack->pluginScreen()->plugin() == next);
    CHECK(r.engine->state().channels[1].slots[1].id == next); // detras del activo
    CHECK(r.count(Kind::Close) == 0);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws113 widget: cancelar la biblioteca abierta desde el mas vuelve al panel del plugin activo",
                 "[ws113][widget][library]")
{
    RackRig r;
    REQUIRE(r.rack->runAction("plugin:pl3") == "ok");
    REQUIRE(r.rack->runAction("plugin:add") == "ok");
    REQUIRE(r.rack->pluginsVisible());
    r.rack->pluginsView()->onClose();
    CHECK_FALSE(r.rack->pluginsVisible());
    REQUIRE(r.rack->pluginScreenVisible());
    CHECK(r.rack->pluginScreen()->plugin() == PluginId{3});
}

TEST_CASE_METHOD(JuceFixture, "ws113 widget: el mas conserva la Cadena como origen del panel",
                 "[ws113][widget][library][chain]")
{
    RackRig r;
    const PluginId next{r.engine->session().nextId.pl};
    r.engine->setHasEditor(next, true);
    r.rack->showChain(true, r.engine->state().channels[1].id);
    r.rack->openPluginFromChain(PluginId{3});
    REQUIRE(r.rack->pluginScreenVisible());
    CHECK(r.rack->pluginScreen()->origin() == PanelOrigin::Chain);
    REQUIRE(r.rack->runAction("plugin:add") == "ok");
    REQUIRE(r.rack->runAction("plugins:select:3") == "ok");
    REQUIRE(r.rack->runAction("plugins:pick") == "ok");
    REQUIRE(r.rack->pluginScreenVisible());
    CHECK(r.rack->pluginScreen()->plugin() == next);
    CHECK(r.rack->pluginScreen()->origin() == PanelOrigin::Chain); // el panel sigue siendo una capa sobre la Cadena
    r.rack->pluginScreen()->close();
    CHECK_FALSE(r.rack->pluginScreenVisible());
    CHECK(r.rack->chainVisible()); // Atras vuelve a la Cadena (WS-044 b se conserva)
}

TEST_CASE_METHOD(JuceFixture,
                 "ws113 widget: cambiar de modo con el panel abierto lo oculta con editor.hide y nunca con close",
                 "[ws113][widget][rack]")
{
    RackRig r;
    REQUIRE(r.rack->runAction("plugin:pl3") == "ok");
    r.rack->runAction("view:snapshots");
    CHECK_FALSE(r.rack->pluginScreenVisible());
    CHECK(r.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Hidden);
    CHECK(r.count(Kind::Close) == 0);
    CHECK_FALSE(r.rack->pluginScreen()->nav().open()); // la navegacion del panel se cierra con el panel
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws113 widget: con un editor ancho las dos columnas se pliegan y el hueco mide 1136 a 1280 x 760 en Normal",
    "[ws113][widget]")
{
    Panel p(3, Density::Normal, 1280, 760);
    p.engine->setEditorNaturalSize(PluginId{3}, 1400, 500);
    // WS-209 (c): 1256 (hueco original) - 2 franjas de 52 - 2 separaciones de 8 = 1136; 120 px menos que el original,
    // lo que ocupan las dos franjas y sus separaciones (con las columnas desplegadas serían 332).
    const auto body = p.view.bodyBounds();
    CHECK(p.view.foldDecision().left == SideFold::Collapsed);
    CHECK(p.view.foldDecision().right == SideFold::Collapsed);
    CHECK(body.getWidth() == 1256 - 2 * 52 - 2 * 8);
    CHECK(body.getHeight() >= 640);
    CHECK(p.view.editorPlacement().width == body.getWidth());
}
