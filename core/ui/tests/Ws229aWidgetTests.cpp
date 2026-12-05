// WS-229 (a): la biblioteca de plugins como lateral derecho DENTRO de la pantalla de plugin. «+ Plugin» de la columna
// de la cadena y «+ Añadir plugin» del canal vacío abren la MISMA `PluginLibraryView` del Rack sin cerrar ni pasar por
// el Rack. Widgets JUCE sin ventana sobre MockEngine (nada en el escritorio, ninguna entrada simulada, ningún
// dispositivo). Cubre: la pantalla no se cierra ni se destruye, elegir añade al final y abre la carátula, cancelar (✕,
// Esc, tocar fuera) no añade, Volver / cambiar de canal o de plugin cierran el lateral, SHOW, el editor nativo (se
// oculta con editor.hide, nunca editor.close, y vuelve) y la geometría (el lateral no tapa la franja de entrada ni la
// cadena a 1366 y 1920, Normal y Táctil; las cifras salen por «[ws229a]»). Nombres de TEST_CASE sólo ASCII; etiqueta
// [ws229].

#include "ChainTestSupport.h"
#include "backlinedsp/ui/PluginLibraryView.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/LibraryDrawerLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <iostream>
#include <memory>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace chain_test;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

using Kind = MockEngine::EditorCall::Kind;

/// 1 «Voz» [pl1, pl2], 2 «Bajo» [pl3], 3 «Vacío» sin plugins.
SessionModel session()
{
    SessionModel s;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    auto voz = makeChannel(1, "Voz", 1, 1);
    voz.chain = {PluginId{1}, PluginId{2}};
    auto bajo = makeChannel(2, "Bajo", 2, 2);
    bajo.chain = {PluginId{3}};
    auto vacio = makeChannel(3, "Vacio", 3, 3);
    s.channels = {voz, bajo, vacio};
    s.plugins = {makePlugin(1, "EQ voz"), makePlugin(2, "Comp voz"), makePlugin(3, "Comp bajo")};
    s.nextId.ch = 4;
    s.nextId.pl = 4;
    return s;
}

/// Cuenta los cambios de visibilidad y los destructores de la pantalla: no debe haber ninguno al usar el lateral.
struct VisibilityCounter : juce::ComponentListener
{
    void componentVisibilityChanged(juce::Component&) override
    {
        ++changes;
    }
    void componentBeingDeleted(juce::Component&) override
    {
        ++deleted;
    }
    int changes = 0, deleted = 0;
};

struct Rig
{
    explicit Rig(Density d = Density::Normal, int width = 1366, int height = 768, bool autoOpen = false)
    {
        engine = std::make_unique<MockEngine>(session(), EditionLimits::unlimited());
        engine->setStageGainsPublished(true);
        for (std::uint32_t n = 1; n <= 3; ++n)
        {
            engine->setHasEditor(pl(n), true);
            engine->setEditorNaturalSize(pl(n), 600, 536);
        }
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->onPluginScreenCreated = [autoOpen](PluginScreen& s)
        {
            s.setForegroundRequests(false);
            s.setDisplayOverride(0);
            s.setAutoOpenAllowed(autoOpen);
        };
        rack->floatingEditors().setAreasOverride({{0, 0, 1920, 1040}});
        rack->floatingEditors().setDisplayOverride(0);
        rack->setSize(width, height);
        rack->setVisible(true);
    }
    ~Rig()
    {
        if (screenPtr != nullptr)
            screenPtr->removeComponentListener(&counter);
        if (rack)
            rack->floatingEditors().closeAll();
    }
    PluginScreen& open(std::uint32_t plugin)
    {
        rack->showPluginScreen(true, pl(plugin));
        REQUIRE(rack->pluginScreenVisible());
        watch();
        return *rack->pluginScreen();
    }
    PluginScreen& openEmpty()
    {
        rack->showPluginScreen(true, PluginId{}, ch(3));
        REQUIRE(rack->pluginScreenVisible());
        watch();
        return *rack->pluginScreen();
    }
    void watch()
    {
        if (screenPtr == nullptr)
        {
            screenPtr = rack->pluginScreen();
            screenPtr->addComponentListener(&counter);
        }
    }
    int count(Kind kind) const
    {
        int n = 0;
        for (const auto& c : engine->editorCalls())
            n += c.kind == kind ? 1 : 0;
        return n;
    }
    std::size_t slots(std::uint32_t channel) const
    {
        for (const auto& c : engine->state().channels)
            if (c.id == ch(channel))
                return c.slots.size();
        return 0;
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
    PluginScreen* screenPtr = nullptr;
    VisibilityCounter counter;
};
} // namespace

// ---- a-CA1: abrir, la pantalla sigue abierta ------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws229 library: + Plugin opens the same library as a side drawer and the screen never closes",
                 "[ws229][widget][library]")
{
    Rig r;
    auto& s = r.open(1);
    auto* before = &s;
    int closes = 0;
    const auto prevClose = s.onClose;
    s.onClose = [&]
    {
        ++closes;
        prevClose();
    };
    r.counter.changes = 0;
    s.chainColumn().addButton().onClick();
    REQUIRE(r.rack->pluginsVisible());
    REQUIRE(r.rack->librarySideOpen());
    CHECK(s.libraryOpen());
    CHECK(r.rack->pluginScreenVisible());    // nunca se cerró ni se pasó por el Rack
    CHECK(r.rack->pluginScreen() == before); // es la misma pantalla
    CHECK(s.isVisible());
    CHECK(s.plugin() == pl(1)); // sigue en su plugin
    CHECK(closes == 0);
    CHECK(r.counter.changes == 0); // ni un solo cambio de visibilidad de la pantalla
    CHECK(r.counter.deleted == 0);
    // es la MISMA biblioteca del Rack: con su destino, su búsqueda y sus filtros
    REQUIRE(r.rack->pluginsView() != nullptr);
    REQUIRE(r.rack->pluginsView()->pickTarget().has_value());
    CHECK(r.rack->pluginsView()->pickTarget()->channel == ch(1));
    CHECK(r.rack->pluginsView()->pickTarget()->gap == 1); // detrás del activo (pl1, el primero de «Voz»), como siempre
    CHECK(r.rack->pluginsView()->getParentComponent() == r.rack.get());
    // el lateral cae dentro de la pantalla y a su derecha
    const auto screenBounds = s.getBounds();
    CHECK(screenBounds.contains(r.rack->pluginsView()->getBounds()));
    CHECK(r.rack->pluginsView()->getRight() == screenBounds.getRight());
    CHECK(r.rack->pluginsView()->isVisible());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws229 library: choosing adds to the channel, closes the drawer and opens the new plugin screen",
                 "[ws229][widget][library]")
{
    Rig r;
    auto& s = r.open(1);
    auto* screen = &s;
    r.counter.changes = 0;
    s.chainColumn().addButton().onClick();
    REQUIRE(r.rack->librarySideOpen());
    REQUIRE(r.engine->addPlugin(ch(1), "Nuevo") == CommandResult::Ok); // lo que hace la biblioteca al elegir
    r.rack->pluginsView()->onPicked();
    CHECK_FALSE(r.rack->librarySideOpen());
    CHECK_FALSE(r.rack->pluginsVisible());
    REQUIRE(r.rack->pluginScreenVisible());
    CHECK(r.rack->pluginScreen() == screen); // la misma pantalla: nunca se destruyó
    CHECK(r.counter.deleted == 0);
    CHECK(r.counter.changes == 0);           // ni siquiera se ocultó un instante
    CHECK(screen->state().label == "Nuevo"); // se abre su carátula
    CHECK(screen->state().channel == ch(1));
    CHECK(r.slots(1) == 3);
    CHECK_FALSE(screen->libraryOpen());
}

TEST_CASE_METHOD(JuceFixture, "ws229 library: cancelling with the X, Escape or a tap outside closes it without adding",
                 "[ws229][widget][library]")
{
    for (int how = 0; how < 3; ++how)
    {
        Rig r;
        auto& s = r.open(1);
        s.chainColumn().addButton().onClick();
        REQUIRE(r.rack->librarySideOpen());
        INFO("forma " << how);
        if (how == 0)
            r.rack->pluginsView()->onClose(); // «✕» (y el Esc de la propia biblioteca)
        else if (how == 1)
            CHECK(s.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey))); // Esc en la pantalla
        else
        {
            REQUIRE(s.libraryScrim().isVisible());
            s.libraryScrim().mouseDown(juce::MouseEvent(
                juce::Desktop::getInstance().getMainMouseSource(), juce::Point<float>(5, 5), juce::ModifierKeys(), 0.0f,
                0.0f, 0.0f, 0.0f, 0.0f, &s.libraryScrim(), &s.libraryScrim(), juce::Time::getCurrentTime(),
                juce::Point<float>(5, 5), juce::Time::getCurrentTime(), 1, false)); // tocar fuera
        }
        CHECK_FALSE(r.rack->librarySideOpen());
        CHECK_FALSE(r.rack->pluginsVisible());
        CHECK_FALSE(s.libraryOpen());
        CHECK_FALSE(s.libraryScrim().isVisible());
        CHECK(r.rack->pluginScreenVisible()); // el Esc o el toque fuera no cierran la pantalla
        CHECK(s.plugin() == pl(1));
        CHECK(r.slots(1) == 2); // no se añadió nada
        CHECK(r.counter.changes == 0);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws229 library: Back, a channel change and a plugin change close the drawer",
                 "[ws229][widget][library]")
{
    {
        Rig r; // «Volver»
        auto& s = r.open(1);
        s.chainColumn().addButton().onClick();
        REQUIRE(r.rack->librarySideOpen());
        s.close();
        CHECK_FALSE(r.rack->librarySideOpen());
        CHECK_FALSE(r.rack->pluginsVisible());
        CHECK_FALSE(r.rack->pluginScreenVisible()); // Volver sí vuelve al Rack, como siempre
    }
    {
        Rig r; // cambiar de canal
        auto& s = r.open(1);
        s.chainColumn().addButton().onClick();
        REQUIRE(r.rack->librarySideOpen());
        REQUIRE(s.switchToChannel(ch(2)));
        CHECK_FALSE(r.rack->librarySideOpen());
        CHECK_FALSE(r.rack->pluginsVisible());
        CHECK(r.rack->pluginScreenVisible());
        CHECK(s.plugin() == pl(3));
        CHECK(r.slots(1) == 2);
    }
    {
        Rig r; // cambiar de plugin dentro del canal
        auto& s = r.open(1);
        s.chainColumn().addButton().onClick();
        REQUIRE(r.rack->librarySideOpen());
        s.chainColumn().tapCard(1);
        CHECK(s.plugin() == pl(2));
        CHECK_FALSE(r.rack->librarySideOpen());
        CHECK_FALSE(r.rack->pluginsVisible());
        CHECK_FALSE(s.libraryOpen());
    }
    {
        Rig r; // la capa «Biblioteca» de la franja de modos con el lateral abierto cierra sólo el lateral
        auto& s = r.open(1);
        s.chainColumn().addButton().onClick();
        REQUIRE(r.rack->librarySideOpen());
        CHECK(r.rack->closeLayer());
        CHECK_FALSE(r.rack->librarySideOpen());
        CHECK(r.rack->pluginScreenVisible());
        CHECK(s.plugin() == pl(1));
    }
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws229 library: from an empty channel the drawer opens inside the empty screen and picking opens the card",
    "[ws229][widget][library][empty]")
{
    for (const bool fromColumn : {false, true})
    {
        Rig r;
        auto& s = r.openEmpty();
        REQUIRE(s.emptyMode());
        r.counter.changes = 0;
        if (fromColumn)
            s.chainColumn().addButton().onClick();
        else
            s.addFirstButton().onClick();
        REQUIRE(r.rack->librarySideOpen());
        CHECK(r.rack->pluginScreenVisible());
        CHECK(s.emptyMode());
        CHECK(r.rack->pluginsView()->pickTarget()->channel == ch(3));
        r.rack->pluginsView()->onClose();
        CHECK(s.emptyMode()); // cancelar deja el estado vacío tal cual
        CHECK_FALSE(r.rack->librarySideOpen());
        if (fromColumn)
            s.chainColumn().addButton().onClick();
        else
            s.addFirstButton().onClick();
        REQUIRE(r.rack->librarySideOpen());
        REQUIRE(r.engine->addPlugin(ch(3), "Primero") == CommandResult::Ok);
        r.rack->pluginsView()->onPicked();
        CHECK_FALSE(r.rack->librarySideOpen());
        CHECK_FALSE(s.emptyMode());
        CHECK(s.state().label == "Primero");
        CHECK(s.state().channel == ch(3));
        CHECK(r.counter.changes == 0);
        CHECK(r.counter.deleted == 0);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws229 library: with SHOW the drawer does not open and the reason is shown",
                 "[ws229][widget][library][show]")
{
    Rig r;
    auto& s = r.open(1);
    REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
    s.refresh();
    s.chainColumn().addButton().onClick();
    CHECK_FALSE(r.rack->librarySideOpen());
    CHECK_FALSE(r.rack->pluginsVisible());
    CHECK(r.rack->pluginScreenVisible());
    CHECK(s.statusText().toStdString() == describeResult(CommandResult::Locked));
    CHECK(r.slots(1) == 2);
}

// ---- Editor nativo: se oculta mientras el lateral está abierto y vuelve
// --------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws229 library: the native editor is hidden (never closed) while the drawer is open and comes back",
                 "[ws229][widget][library][editor]")
{
    Rig r(Density::Normal, 1366, 768, true);
    auto& s = r.open(1);
    r.engine->completeDeferredEditorShows();
    s.flushFollow();
    REQUIRE(r.engine->pluginDetail(pl(1)).editor == EditorStatus::Visible);
    const int hides = r.count(Kind::Hide);
    s.chainColumn().addButton().onClick();
    REQUIRE(r.rack->librarySideOpen());
    CHECK(s.hiddenByCover());
    CHECK(r.engine->pluginDetail(pl(1)).editor == EditorStatus::Hidden);
    CHECK(r.count(Kind::Hide) == hides + 1);
    CHECK(r.count(Kind::Close) == 0); // editor.hide, nunca editor.close
    // cancelar: vuelve el editor
    r.rack->pluginsView()->onClose();
    r.engine->completeDeferredEditorShows();
    s.flushFollow();
    CHECK_FALSE(s.hiddenByCover());
    CHECK(r.engine->pluginDetail(pl(1)).editor == EditorStatus::Visible);
    CHECK(r.count(Kind::Close) == 0);
    // un cambio de plugin con el lateral abierto no deja el editor del anterior flotando
    s.chainColumn().addButton().onClick();
    REQUIRE(r.rack->librarySideOpen());
    s.chainColumn().tapCard(1);
    r.engine->completeDeferredEditorShows();
    s.flushFollow();
    CHECK_FALSE(r.rack->librarySideOpen());
    CHECK(s.plugin() == pl(2));
    CHECK(r.engine->pluginDetail(pl(1)).editor != EditorStatus::Visible);
    CHECK(r.count(Kind::Close) == 0);
}

// ---- a-CA2: geometría
// -------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(
    JuceFixture,
    "ws229 library: the drawer does not cover the input strip or the chain column, 1366 and 1920, Normal and Touch",
    "[ws229][widget][library][geometry]")
{
    for (const auto d : {Density::Normal, Density::Touch})
        for (const int width : {1366, 1920})
        {
            Rig r(d, width, d == Density::Touch ? 900 : (width == 1920 ? 1080 : 768));
            auto& s = r.open(1);
            const auto strip = s.inputStripBounds();
            const auto chain = s.chainColumnBounds();
            s.chainColumn().addButton().onClick();
            REQUIRE(r.rack->librarySideOpen());
            const auto drawer = r.rack->pluginsView()->getBounds() - s.getPosition(); // en coordenadas de la pantalla
            const auto body = s.bodyBounds();
            INFO("densidad " << (d == Density::Touch ? "Tactil" : "Normal") << " ancho " << width);
            CHECK_FALSE(drawer.intersects(strip));
            CHECK_FALSE(drawer.intersects(chain));
            CHECK(drawer.getY() >=
                  s.headerBounds().getBottom()); // la cabecera (Volver, canal, pestañas) queda a la vista
            CHECK(drawer.getRight() == s.getWidth());
            const int visibleCaratula =
                body.getWidth() - body.getRight() + drawer.getX() > 0 ? drawer.getX() - body.getX() : 0;
            std::cout << "[ws229a] " << (d == Density::Touch ? "Tactil" : "Normal") << " " << width << ": pantalla "
                      << s.getWidth() << " px, lateral " << drawer.getWidth() << " px (x " << drawer.getX() << "..."
                      << drawer.getRight() << "), franja de entrada " << strip.getWidth() << " px (hasta x "
                      << strip.getRight() << "), cadena " << chain.getWidth() << " px (hasta x " << chain.getRight()
                      << "), caratula " << body.getWidth() << " px de los que quedan a la vista " << visibleCaratula
                      << " px; columna de salida tapada: "
                      << (s.channelColumn().getBounds().intersects(drawer) ? "si" : "no") << "\n";
            CHECK(drawer.getWidth() == libraryDrawerWidth(s.getWidth(), d == Density::Touch));
            CHECK(visibleCaratula >= 0);
        }
}

// ---- QA (WS-229): TODO camino de cierre del lateral pasa por `setLibraryOpen(false, ...)` y el editor vuelve
// ----------------

namespace
{
/// Abre la pantalla de «Voz» con editor visible; guarda las cuentas de hide/show antes de abrir el lateral.
struct EditorRig
{
    EditorRig() : r(Density::Normal, 1366, 768, true), s(r.open(1))
    {
        r.engine->completeDeferredEditorShows();
        s.flushFollow();
        REQUIRE(r.engine->pluginDetail(pl(1)).editor == EditorStatus::Visible);
        hides = r.count(Kind::Hide);
        shows = r.count(Kind::Show);
    }
    void openLateral()
    {
        s.chainColumn().addButton().onClick();
        REQUIRE(r.rack->librarySideOpen());
    }
    void settle()
    {
        r.engine->completeDeferredEditorShows();
        s.flushFollow();
    }
    Rig r;
    PluginScreen& s;
    int hides = 0, shows = 0;
};
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws229 library: every path that closes the drawer shows the editor again exactly once per hide",
                 "[ws229][widget][library][editor]")
{
    for (const std::string path : {"x", "esc", "outside", "show", "reconnect", "twice"})
    {
        INFO("camino " << path);
        EditorRig e;
        e.openLateral();
        if (path == "twice")
            e.s.chainColumn().addButton().onClick(); // abrir dos veces no descuadra nada
        CHECK(e.s.covered());
        CHECK(e.r.count(Kind::Hide) == e.hides + 1);
        if (path == "x" || path == "twice")
        {
            e.r.rack->pluginsView()->onClose();
            if (path == "twice")
                e.r.rack->pluginsView()->onClose(); // cerrar dos veces tampoco
        }
        else if (path == "esc")
            CHECK(e.s.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
        else if (path == "outside")
            e.s.libraryScrim().mouseDown(juce::MouseEvent(
                juce::Desktop::getInstance().getMainMouseSource(), juce::Point<float>(5, 5), juce::ModifierKeys(), 0.0f,
                0.0f, 0.0f, 0.0f, 0.0f, &e.s.libraryScrim(), &e.s.libraryScrim(), juce::Time::getCurrentTime(),
                juce::Point<float>(5, 5), juce::Time::getCurrentTime(), 1, false));
        else if (path == "show")
        {
            REQUIRE(e.r.engine->setShowMode(true) == CommandResult::Ok);
            e.s.refresh();
        }
        else
        {
            e.r.engine->simulateReconnect();
            e.s.refresh();
        }
        e.settle();
        CHECK_FALSE(e.r.rack->librarySideOpen());
        CHECK_FALSE(e.s.libraryOpen());
        CHECK_FALSE(e.s.covered());
        CHECK(e.r.count(Kind::Hide) == e.hides + 1);
        CHECK(e.r.count(Kind::Show) == e.shows + 1); // exactamente un editor.show por cada editor.hide
        CHECK(e.r.engine->pluginDetail(pl(1)).editor == EditorStatus::Visible);
        CHECK(e.r.count(Kind::Close) == 0);
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws229 library: choosing, Back and a plugin or channel change leave the screen uncovered and never "
                 "close the editor",
                 "[ws229][widget][library][editor]")
{
    for (const std::string path : {"pick", "back", "channel", "plugin"})
    {
        INFO("camino " << path);
        EditorRig e;
        e.openLateral();
        if (path == "pick")
        {
            REQUIRE(e.r.engine->addPlugin(ch(1), "Nuevo") == CommandResult::Ok);
            e.r.rack->pluginsView()->onPicked();
        }
        else if (path == "back")
            e.s.close();
        else if (path == "channel")
            REQUIRE(e.s.switchToChannel(ch(2)));
        else
            e.s.chainColumn().tapCard(1);
        e.settle();
        CHECK_FALSE(e.r.rack->librarySideOpen());
        CHECK_FALSE(e.s.libraryOpen());
        CHECK_FALSE(e.s.covered());
        CHECK(e.r.count(Kind::Close) == 0);
        CHECK(e.r.count(Kind::Hide) >= e.hides + 1); // el del plugin anterior se quedó oculto, no flotando
        CHECK(e.r.engine->pluginDetail(pl(1)).editor != EditorStatus::Visible);
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws229 library: with an app layer or the Parameters sheet open too, the editor returns only when the "
                 "last one closes",
                 "[ws229][widget][library][editor]")
{
    {
        EditorRig e; // capa de la app + lateral: el editor vuelve cuando se cierra la ULTIMA
        e.openLateral();
        e.r.rack->setEditorCovered(true);
        e.r.rack->pluginsView()->onClose();
        e.settle();
        CHECK(e.s.covered()); // la capa de la app sigue
        CHECK(e.r.count(Kind::Show) == e.shows);
        CHECK(e.r.engine->pluginDetail(pl(1)).editor == EditorStatus::Hidden);
        e.r.rack->setEditorCovered(false);
        e.settle();
        CHECK_FALSE(e.s.covered());
        CHECK(e.r.count(Kind::Show) == e.shows + 1);
        CHECK(e.r.engine->pluginDetail(pl(1)).editor == EditorStatus::Visible);
    }
    {
        EditorRig e; // lateral abierto y luego la hoja de parametros: al cerrar el lateral el editor sigue oculto hasta
                     // cerrar la hoja
        e.openLateral();
        e.s.openParamsSheet();
        REQUIRE(e.s.paramsSheetOpen());
        e.r.rack->pluginsView()->onClose();
        e.settle();
        CHECK(e.r.engine->pluginDetail(pl(1)).editor == EditorStatus::Hidden);
        e.s.closeParamsSheet();
        e.settle();
        CHECK(e.r.engine->pluginDetail(pl(1)).editor == EditorStatus::Visible);
        CHECK(e.r.count(Kind::Close) == 0);
    }
}

// ---- QA (WS-229): estado vacio con el lateral abierto: nada del centro queda cortado
// --------------------------------------

TEST_CASE_METHOD(
    JuceFixture,
    "ws229 library: in an empty channel the centre message fits in the free width and the big button is hidden",
    "[ws229][widget][library][empty][geometry]")
{
    for (const auto d : {Density::Normal, Density::Touch})
        for (const int width : {1366, 1920})
        {
            Rig r(d, width, d == Density::Touch ? 900 : (width == 1920 ? 1080 : 768));
            auto& s = r.openEmpty();
            INFO("densidad " << (d == Density::Touch ? "Tactil" : "Normal") << " ancho " << width);
            CHECK(s.addFirstButton().getWidth() > 0); // cerrado: el boton se ve
            const auto closedArea = s.emptyMessageArea();
            s.addFirstButton().onClick();
            REQUIRE(r.rack->librarySideOpen());
            const auto drawer = r.rack->pluginsView()->getBounds() - s.getPosition();
            const auto area = s.emptyMessageArea();
            CHECK(area.getWidth() > 0);
            CHECK(area.getRight() <= drawer.getX()); // el mensaje cabe a la izquierda del lateral
            CHECK(area.getWidth() < closedArea.getWidth());
            CHECK_FALSE(s.addFirstButton().getBounds().intersects(drawer)); // y el boton no queda cortado: se oculta
            CHECK(s.addFirstButton().getBounds().isEmpty());
            std::cout << "[ws229a] vacio " << (d == Density::Touch ? "Tactil" : "Normal") << " " << width
                      << ": mensaje en " << area.getWidth() << " px (cerrado " << closedArea.getWidth()
                      << " px), lateral desde x " << drawer.getX() << "\n";
            r.rack->pluginsView()->onClose();
            CHECK(s.addFirstButton().getWidth() > 0); // al cerrar el lateral vuelve el boton
            CHECK(s.emptyMessageArea() == closedArea);
        }
}
