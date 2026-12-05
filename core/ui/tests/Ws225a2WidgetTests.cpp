// WS-225 (a2): el nombre del canal como botón, sobre el Rack completo con MockEngine (widgets JUCE sin ventana: nada en
// el escritorio, ninguna entrada simulada del SO, ningún dispositivo). Cubre: en TODAS las tiras (con y sin bancos) el
// nombre es el botón y el de acceso rápido ya no existe; el toque con el orden real de eventos de JUCE (mouseDown y
// mouseUp) en la primera y en la segunda línea de la cabecera abre la pantalla de plugin (último tocado; sin plugins,
// la biblioteca), con y sin SHOW; el nombre accesible «Abrir <nombre>»; el ancho que le queda al nombre (Normal 1366
// con seis y Táctil 1366 con cinco); los bancos de cinco en Táctil a 1366 y de seis a 1920, y el banco guardado al
// cambiar de tamaño; los grupos con el mismo nombre; y «ESCUCHANDO ENTRADA» desde qué ancho de tira sale entero.
// Nombres de TEST_CASE sólo ASCII; etiqueta [ws225a2].

#include "ChainTestSupport.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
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

constexpr std::uint32_t kGroup = 14;

/// 13 entradas, el grupo «Batería» (ch14: canales 3, 4, 5 y 9) y un bus «Reverb» (ch15). El canal 8 lleva un plugin.
SessionModel session(int inputs = 13)
{
    SessionModel s;
    s.id = "sesion-a2";
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    const auto groupId = static_cast<std::uint32_t>(inputs + 1);
    for (int i = 1; i <= inputs; ++i)
    {
        auto c = makeChannel(static_cast<std::uint32_t>(i), ("Canal " + std::to_string(i)).c_str(), i, 1);
        if (i == 3 || i == 4 || i == 5 || i == 9)
            c.outBus = ChannelId{groupId};
        if (i == 8)
            c.chain = {PluginId{1}};
        s.channels.push_back(c);
    }
    s.plugins.push_back(makePlugin(1, "EQ ocho"));
    auto g = makeChannel(groupId,
                         "Bater\xC3\xAD"
                         "a",
                         0, 1);
    g.kind = ChannelKind::Bus;
    g.busRole = BusRole::Group;
    s.channels.push_back(g);
    auto fx = makeChannel(groupId + 1, "Reverb", 0, 1);
    fx.kind = ChannelKind::Bus;
    s.channels.push_back(fx);
    s.nextId.ch = groupId + 2;
    s.nextId.pl = 2;
    return s;
}

struct Rig
{
    explicit Rig(Density d = Density::Normal, int width = 1366, int height = 768, int inputs = 13)
    {
        engine = std::make_unique<MockEngine>(session(inputs), EditionLimits::unlimited());
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->onPluginScreenCreated = [](PluginScreen& s)
        {
            s.setForegroundRequests(false);
            s.setDisplayOverride(0);
            s.setAutoOpenAllowed(false);
        };
        rack->floatingEditors().setAreasOverride({{0, 0, 1920, 1040}});
        rack->floatingEditors().setDisplayOverride(0);
        rack->setSize(width, height);
    }
    ~Rig()
    {
        rack->floatingEditors().closeAll();
    }
    /// Un toque como lo entrega JUCE (mouseDown y mouseUp) en el punto `where` de `c`.
    void tapAt(juce::Component& c, juce::Point<int> where)
    {
        const auto p = where.toFloat();
        const auto now = juce::Time::getCurrentTime();
        const auto event = [&]
        {
            return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), p, juce::ModifierKeys(), 0.0f,
                                    0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now, p, now, 1, false);
        };
        c.mouseDown(event());
        c.mouseUp(event());
    }
    void tap(juce::Component& c)
    {
        tapAt(c, c.getLocalBounds().getCentre());
    }
    ChannelColumn* column(std::uint32_t channel)
    {
        for (int i = 0; i < rack->columnCount(); ++i)
            if (rack->column(i)->channelId().value == channel)
                return rack->column(i);
        return nullptr;
    }
    std::vector<ChannelColumn*> visibleColumns()
    {
        std::vector<ChannelColumn*> out;
        for (int i = 0; i < rack->columnCount(); ++i)
            if (rack->column(i)->isVisible())
                out.push_back(rack->column(i));
        return out;
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

int titleLeftOf(ChannelColumn& c)
{
    return c.titleBounds().getX();
}
} // namespace

TEST_CASE("ws225a2 widget: every strip has the name as the edit button and no quick-access button", "[ws225a2][widget]")
{
    JuceFixture juce;
    for (const auto d : {Density::Normal, Density::Touch})
        for (const int width : {1000, 1366, 1920})
        {
            Rig rig(d, width, d == Density::Touch ? 900 : 768);
            for (int i = 0; i < rig.rack->columnCount(); ++i)
            {
                auto& c = *rig.rack->column(i);
                if (!c.isVisible())
                    continue; // fuera del banco a la vista (la misma tira, en otro banco)
                INFO("columna " << i + 1 << " " << (d == Density::Touch ? "tactil " : "normal ") << width);
                // Cubre todo el título, con el alto de la cabecera (objetivo táctil), a la izquierda de «⋯»
                CHECK(c.nameButton().getBounds() == c.titleBounds());
                CHECK(c.nameButton().getHeight() >= layoutFor(d, currentTextScale()).ctl);
                CHECK(c.nameButton().getRight() <= c.menuButton().getX());
                CHECK(c.nameButton().getWidth() > 0);
                CHECK(c.nameButton().getTitle() ==
                      juce::String("Abrir ") + juce::String::fromUTF8(c.view().name.c_str()));
                CHECK(c.nameArrowWidth() > 0);
            }
        }
}

TEST_CASE("ws225a2 widget: a tap on the first or the second header line opens the plugin screen", "[ws225a2][widget]")
{
    JuceFixture juce;
    Rig rig;
    auto& rack = *rig.rack;
    // Banco 2 («7-12»): el canal 8 lleva un plugin. El toque, con el orden real de eventos, en la primera línea.
    rig.rack->selectBank("num:2");
    auto* eight = rig.column(8);
    REQUIRE(eight != nullptr);
    REQUIRE(eight->isVisible());
    auto& name = eight->nameButton();
    rig.tapAt(name, {name.getWidth() / 2, name.getHeight() / 4});
    REQUIRE(rack.pluginScreenVisible());
    CHECK(rack.pluginScreen()->plugin() == pl(1));
    REQUIRE(rack.closeLayer());
    CHECK_FALSE(rack.pluginScreenVisible());
    // La segunda línea (entrada y tipo) también es del botón: toda la altura de la cabecera.
    rig.tapAt(name, {name.getWidth() / 2, name.getHeight() - 4});
    REQUIRE(rack.pluginScreenVisible());
    CHECK(rack.pluginScreen()->plugin() == pl(1));
    REQUIRE(rack.closeLayer());
    // Con SHOW abre igual (no es routing).
    REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok);
    rig.tap(name);
    REQUIRE(rack.pluginScreenVisible());
    CHECK(rack.pluginScreen()->plugin() == pl(1));
    REQUIRE(rack.closeLayer());
    // Un toque fuera (soltar sobre otra zona) no dispara.
    const auto p = juce::Point<int>(name.getWidth() / 2, name.getHeight() / 2).toFloat();
    const auto now = juce::Time::getCurrentTime();
    const auto event = [&](juce::Point<float> at)
    {
        return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys(), 0.0f, 0.0f,
                                0.0f, 0.0f, 0.0f, &name, &name, now, at, now, 1, false);
    };
    name.mouseDown(event(p));
    name.mouseUp(event({-30.0f, -30.0f}));
    CHECK_FALSE(rack.pluginScreenVisible());
    // El teclado (Enter) llega por el mismo camino.
    CHECK(name.getWantsKeyboardFocus());
    CHECK(name.keyPressed(juce::KeyPress(juce::KeyPress::returnKey)));
    REQUIRE(rack.pluginScreenVisible());
}

TEST_CASE("ws225a2 widget: a gesture that starts on the name and is dragged opens nothing (QA H3)", "[ws225a2][widget]")
{
    JuceFixture juce;
    Rig rig;
    auto& rack = *rig.rack;
    rack.selectBank("num:2");
    auto* eight = rig.column(8);
    REQUIRE(eight != nullptr);
    auto& name = eight->nameButton();
    const auto now = juce::Time::getCurrentTime();
    const auto event = [&](juce::Point<float> at, bool moved)
    {
        return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys(), 0.0f, 0.0f,
                                0.0f, 0.0f, 0.0f, &name, &name, now, at, now, 1, moved);
    };
    const juce::Point<float> inside(static_cast<float>(name.getWidth()) / 2.0f,
                                    static_cast<float>(name.getHeight()) / 2.0f);
    // down, drag largo (se mueve y sigue dentro del nombre), up: no abre nada
    name.mouseDown(event(inside, false));
    name.mouseDrag(event({inside.x + 20.0f, inside.y}, true));
    name.mouseUp(event({inside.x + 20.0f, inside.y}, true));
    CHECK_FALSE(rack.pluginScreenVisible());
    // down, drag largo y vuelve a soltar sobre el punto de partida: tampoco (hubo arrastre)
    name.mouseDown(event(inside, false));
    name.mouseDrag(event({inside.x + 25.0f, inside.y + 5.0f}, true));
    name.mouseUp(event(inside, true));
    CHECK_FALSE(rack.pluginScreenVisible());
    // down, up (un toque): abre
    name.mouseDown(event(inside, false));
    name.mouseUp(event(inside, false));
    REQUIRE(rack.pluginScreenVisible());
    CHECK(rack.pluginScreen()->plugin() == pl(1));
}

TEST_CASE("ws225a2 widget: a channel without plugins opens the empty screen from its name", "[ws225a2][widget]")
{
    JuceFixture juce;
    Rig rig;
    auto* one = rig.column(1);
    REQUIRE(one != nullptr);
    rig.tap(one->nameButton());
    // WS-226: antes abria la biblioteca; ahora la pantalla del canal en estado vacio
    REQUIRE(rig.rack->pluginScreenVisible());
    CHECK(rig.rack->pluginScreen()->emptyMode());
    CHECK_FALSE(rig.rack->pluginsVisible());
}

TEST_CASE("ws225a2 widget: the real width left to the name in Normal 1366 with six and Touch 1366 with five",
          "[ws225a2][widget]")
{
    JuceFixture juce;
    struct Case
    {
        Density density;
        int width;
        int height;
        int size;
        int strip;
        int title;
    };
    // El título = tira - pad - «⋯» - 4 - borde del nombre (la v5 estimaba 87 px en Normal y 84 px en Táctil con cinco).
    for (const auto& c : {Case{Density::Normal, 1366, 768, 6, 175, 69}, Case{Density::Normal, 1920, 1080, 6, 267, 161},
                          Case{Density::Touch, 1366, 900, 5, 195, 83}, Case{Density::Touch, 1920, 1080, 6, 253, 141}})
    {
        INFO((c.density == Density::Touch ? "tactil " : "normal ") << c.width);
        Rig rig(c.density, c.width, c.height);
        REQUIRE(rig.rack->bankMode());
        CHECK(rig.rack->bankSize() == c.size);
        const auto shown = rig.visibleColumns();
        REQUIRE(static_cast<int>(shown.size()) == c.size);
        const auto m = layoutFor(c.density, currentTextScale());
        for (auto* col : shown)
        {
            CHECK(col->getWidth() == c.strip);
            CHECK(col->titleBounds().getWidth() ==
                  bankTitleWidth(m, c.strip, titleLeftOf(*col))); // la regla pura = la real
        }
        CHECK(shown.front()->titleBounds().getWidth() == c.title);
        std::cout << "[a2] " << (c.density == Density::Touch ? "Tactil " : "Normal ") << c.width << ": " << c.size
                  << " por banco, tira " << c.strip << " px, nombre " << shown.front()->titleBounds().getWidth()
                  << " px (borde izquierdo " << titleLeftOf(*shown.front()) << ")\n";
    }
}

TEST_CASE("ws225a2 widget: five per bank in Touch where six leave no room for the name, six elsewhere",
          "[ws225a2][widget]")
{
    JuceFixture juce;
    const std::string dash = "\xE2\x80\x93";
    {
        Rig rig(Density::Touch, 1366, 900);
        CHECK(rig.rack->bankSize() == 5);
        REQUIRE(rig.rack->banks().size() >= 4);
        CHECK(rig.rack->banks()[0].label == "1" + dash + "5");
        CHECK(rig.rack->banks()[1].label == "6" + dash + "10");
        CHECK(rig.rack->banks()[2].label == "11" + dash + "13");
        // El banco del grupo lleva cuatro canales y su tira al final (cinco posiciones)
        rig.rack->selectBank("grp:14:1");
        CHECK(rig.visibleColumns().size() == 5);
        CHECK(rig.column(kGroup)->getX() == rig.rack->grid().strips[4].x);
    }
    {
        Rig rig(Density::Touch, 1920, 1080);
        CHECK(rig.rack->bankSize() == 6);
        CHECK(rig.rack->banks()[0].label == "1" + dash + "6");
    }
    {
        // Normal: seis siempre, también a 1366
        Rig rig(Density::Normal, 1366, 768);
        CHECK(rig.rack->bankSize() == 6);
    }
    // El umbral: 1551 px -> cinco; 1552 px -> seis (Táctil)
    {
        Rig rig(Density::Touch, 1551, 900);
        CHECK(rig.rack->bankSize() == 5);
        rig.rack->setSize(1552, 900);
        CHECK(rig.rack->bankSize() == 6);
    }
}

TEST_CASE("ws225a2 widget: the saved bank stays valid when the size changes (density or width)", "[ws225a2][widget]")
{
    JuceFixture juce;
    // 16 entradas: con cinco hay «16» como cuarto banco numerado; con seis ya no existe.
    Rig rig(Density::Touch, 1366, 900, 16);
    REQUIRE(rig.rack->bankSize() == 5);
    rig.rack->selectBank("num:4");
    CHECK(rig.rack->selectedBankId() == "num:4");
    CHECK(rig.visibleColumns().size() == 1);
    // Más ancho: seis por banco; num:4 ya no existe y se cae al primero (sin romper nada)
    rig.rack->setSize(1920, 1080);
    CHECK(rig.rack->bankSize() == 6);
    CHECK(rig.rack->selectedBankId() == "num:1");
    CHECK(rig.visibleColumns().size() == 6);
    // De vuelta a 1366, el banco que eligió vuelve
    rig.rack->setSize(1366, 900);
    CHECK(rig.rack->bankSize() == 5);
    CHECK(rig.rack->selectedBankId() == "num:4");
    // Cambio de densidad: Normal tiene seis y el mismo id ya no existe
    rig.rack->setDensity(Density::Normal);
    rig.rack->setSize(1366, 768);
    CHECK(rig.rack->bankSize() == 6);
    CHECK(rig.rack->selectedBankId() == "num:1");
}

TEST_CASE("ws225a2 widget: two groups with the same name give different bank buttons and accessible names",
          "[ws225a2][widget]")
{
    JuceFixture juce;
    auto s = session();
    auto second = makeChannel(16,
                              "Bater\xC3\xAD"
                              "a",
                              0, 1);
    second.kind = ChannelKind::Bus;
    second.busRole = BusRole::Group;
    s.channels.back().outBus = ChannelId{}; // el bus de efecto sigue siendo de efecto
    for (auto& c : s.channels)
        if (c.id.value == 1 || c.id.value == 2)
            c.outBus = second.id;
    s.channels.push_back(second);
    s.nextId.ch = 17;
    auto engine = std::make_unique<MockEngine>(s, EditionLimits::unlimited());
    RackViewOptions options;
    options.animate = false;
    RackView rack(*engine, options);
    rack.setSize(1366, 768);
    REQUIRE(rack.bankBarShown());
    std::vector<juce::String> names;
    std::vector<std::string> labels;
    for (const auto& b : rack.banks())
        if (b.kind == BankKind::Group)
        {
            labels.push_back(b.label);
            names.push_back(rack.bankBar().button(b.id)->getTitle());
        }
    REQUIRE(labels.size() == 2);
    CHECK(labels[0] != labels[1]);
    CHECK(names[0] != names[1]);
    CHECK(labels[0] == "Bater\xC3\xAD"
                       "a 14");
    CHECK(labels[1] == "Bater\xC3\xAD"
                       "a 16");
}

TEST_CASE("ws225a2 widget: ESCUCHANDO ENTRADA fits in narrower strips now that the title is wider", "[ws225a2][widget]")
{
    JuceFixture juce;
    for (const auto d : {Density::Normal, Density::Touch})
    {
        MockEngine engine(session(), EditionLimits::unlimited());
        engine.setInputListenPublished(true);
        REQUIRE(engine.setInputListen(ChannelId{2}, true) == CommandResult::Ok);
        const auto& view = engine.state().channels[1];
        REQUIRE(view.listenInput);
        int fullFrom = 0;
        int shortFrom = 0;
        int previousFull = 0;
        for (int width = 120; width <= 420; ++width)
        {
            ChannelColumn col(engine);
            col.setStyle(ThemeMode::Dark, d, TextScale::Normal);
            col.setView(view, 1, false, {});
            col.setSize(width, 640);
            const auto text = col.listenCaptionText();
            if (text == "ESCUCHANDO ENTRADA" && fullFrom == 0)
                fullFrom = width;
            if (text == "ESCUCHANDO" && shortFrom == 0)
                shortFrom = width;
            // Una vez que cabe entero, cabe en todas las más anchas
            if (fullFrom != 0)
                CHECK(text == "ESCUCHANDO ENTRADA");
            previousFull = fullFrom;
        }
        REQUIRE(fullFrom != 0);
        const auto m = layoutFor(d, currentTextScale());
        // Antes (con el botón de acceso rápido) hacían falta `ctl + 4` px más de tira.
        std::cout << "[a2] " << (d == Density::Touch ? "Tactil" : "Normal")
                  << ": ESCUCHANDO ENTRADA entero desde una tira de " << fullFrom << " px (antes "
                  << fullFrom + m.ctl + 4 << " px); ESCUCHANDO desde " << shortFrom << " px\n";
        (void)previousFull;
        CHECK(shortFrom > 0);
        CHECK(shortFrom < fullFrom);
    }
}

TEST_CASE("ws225a2 widget: the name shrinks to 13 px before it is cut, and nothing changes in wide strips",
          "[ws225a2][widget]")
{
    JuceFixture juce;
    struct Row
    {
        const char* name;
        float normal69; ///< Normal, seis por banco: tira 175 px, nombre 69 px
        bool normalCut;
        float touch83; ///< Táctil, cinco por banco: tira 195 px, nombre 83 px
        bool touchCut;
    };
    // Letra elegida (px) y si aun así se corta con «…». Máximo: 19 px en Normal y 21 px en Táctil.
    const Row rows[] = {
        {"Voz", 19.0f, false, 21.0f, false},          {"Bombo", 18.0f, false, 21.0f, false},
        {"Teclas", 19.0f, false, 21.0f, false},       {"Guitarra L", 13.0f, false, 16.0f, false},
        {"Coros agudos 2", 13.0f, true, 13.0f, true}, {"Guitarra acust. izq.", 13.0f, true, 13.0f, true}};
    const auto fitOf = [&](Density d, int width, const char* name)
    {
        MockEngine engine(session(), EditionLimits::unlimited());
        auto view = engine.state().channels[0];
        view.name = name;
        ChannelColumn col(engine);
        col.setStyle(ThemeMode::Dark, d, TextScale::Normal);
        col.setView(view, 0, false, {});
        col.setSize(width, 640);
        return std::pair{col.nameFit(), col.titleBounds().getWidth()};
    };
    for (const auto& row : rows)
    {
        INFO(row.name);
        const auto n = fitOf(Density::Normal, 175, row.name);
        CHECK(n.second == 69);
        CHECK(n.first.size == row.normal69);
        CHECK(n.first.truncated == row.normalCut);
        const auto t = fitOf(Density::Touch, 195, row.name);
        CHECK(t.second == 83);
        CHECK(t.first.size == row.touch83);
        CHECK(t.first.truncated == row.touchCut);
        // Nunca por debajo de 13 px
        CHECK(n.first.size >= kStripNameMinSize);
        CHECK(t.first.size >= kStripNameMinSize);
        // En tiras anchas (Normal 430 px sin barra y 324 px de nombre; Táctil 253 px y 141 px) todo sigue a su tamaño
        // normal, salvo el nombre de 20 letras en 253 px/141 px que baja a 15 px sin cortarse
        const auto wide = fitOf(Density::Normal, 430, row.name);
        CHECK(wide.first.size == 19.0f);
        CHECK_FALSE(wide.first.truncated);
    }
    // Táctil 1920 (141 px): los nombres normales no cambian; solo el de 20 letras baja
    for (const char* name : {"Voz", "Bombo", "Teclas", "Guitarra L"})
    {
        const auto t = fitOf(Density::Touch, 253, name);
        CHECK(t.first.size == 21.0f);
        CHECK_FALSE(t.first.truncated);
    }
    const auto longTouch = fitOf(Density::Touch, 253, "Guitarra acust. izq.");
    CHECK(longTouch.first.size == 15.0f);
    CHECK_FALSE(longTouch.first.truncated);
    // El tamaño elegido llega a lo que se ve: la segunda línea no cambia de tamaño (su alto, el de siempre)
    MockEngine engine(session(), EditionLimits::unlimited());
    auto view = engine.state().channels[0];
    view.name = "Coros agudos 2";
    ChannelColumn col(engine);
    col.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
    col.setView(view, 0, false, {});
    col.setSize(175, 640);
    CHECK(col.nameFit().size == 13.0f);
    CHECK(col.titleBounds().getHeight() >= 44 - 1); // el alto de la cabecera no cambia
}
