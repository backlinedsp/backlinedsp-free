// WS-180 (d): vista Cadena «Consola» con widgets JUCE SIN ventana (nada en el escritorio) sobre MockEngine. Nodo de
// plugin con el módulo del Rack (celda del bypass con ON/BYP, ojo, miniatura de trazo), estados, puertos redondos y
// cables precalculados, y el inventario de gestos del nodo: cada toque llega a su destino como antes. Ningún test abre
// una ventana de escritorio ni simula entrada del sistema: los toques llaman a los mismos manejadores que un toque
// real. Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "ChainTestSupport.h"
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/HelpLayer.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/PluginCard.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ChainLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

using namespace chain_test;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

/// La vista Cadena sola, conectada a un motor simulado: el oyente la refresca como lo hace el Rack.
struct Screen
{
    explicit Screen(MockEngine& e, ChannelId channel, Density d = Density::Normal, ThemeMode mode = ThemeMode::Dark,
                    int width = 1366, int height = 768)
        : engine(e), view(e)
    {
        view.setStyle(Theme(mode), d);
        view.setSize(width, height);
        engine.setListener([this](const RackChange&) { view.refresh(); });
        view.onResult = [this](CommandResult r, const juce::String&) { last = r; };
        view.onStatus = [this](const juce::String& s, NoticeClass) { status = s; };
        view.setChannel(channel);
    }
    ~Screen()
    {
        engine.setListener({});
    }
    MockEngine& engine;
    ChainView view;
    CommandResult last = CommandResult::Ok;
    juce::String status;
};

std::unique_ptr<MockEngine> graphEngine()
{
    auto s = makeSession();
    makeParallel(s.channels[1]);
    return std::make_unique<MockEngine>(s, EditionLimits::unlimited());
}

bool pluginBypassed(const MockEngine& e, std::uint32_t plugin)
{
    for (const auto& p : e.session().plugins)
        if (p.id == PluginId{plugin})
            return p.bypass;
    return false;
}

IPoint centreOf(const IRect& r)
{
    return {r.x + r.w / 2, r.y + r.h / 2};
}

IPoint inMainOf(const ChainView& v, NodeId id)
{
    return v.geometry().find(id)->inMainPoint;
}

juce::Image render(juce::Component& c)
{
    juce::Image img(juce::Image::ARGB, std::max(1, c.getWidth()), std::max(1, c.getHeight()), true,
                    juce::SoftwareImageType());
    juce::Graphics g(img);
    c.paintEntireComponent(g, true);
    return img;
}

bool near(juce::Colour a, std::uint32_t argb, int tol = 6)
{
    const juce::Colour b(static_cast<juce::uint32>(argb));
    return std::abs(a.getRed() - b.getRed()) <= tol && std::abs(a.getGreen() - b.getGreen()) <= tol &&
           std::abs(a.getBlue() - b.getBlue()) <= tol;
}

juce::MouseEvent mouseAt(juce::Component& c, juce::Point<int> pos, bool down = true)
{
    const auto now = juce::Time::getCurrentTime();
    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pos.toFloat(),
                            down ? juce::ModifierKeys::leftButtonModifier : juce::ModifierKeys(), 1.0f, 0.0f, 0.0f,
                            0.0f, 0.0f, &c, &c, now, pos.toFloat(), now, 1, false);
}

const std::vector<Density> kDensities = {Density::Normal, Density::Touch};
} // namespace

TEST_CASE_METHOD(
    JuceFixture,
    "ws180d chain widget: every plugin node has a bypass cell and an eye, both full touch targets, no overlaps",
    "[ws180][ws180d][widget][chain]")
{
    for (const auto d : kDensities)
        for (const auto size : {juce::Point<int>(1366, 768), juce::Point<int>(1920, 1080)})
        {
            auto engine = graphEngine();
            Screen s(*engine, ch(2), d, ThemeMode::Dark, size.x, size.y);
            auto& canvas = s.view.canvas();
            const int ctl = controlHeight(d);
            int plugins = 0;
            for (const auto& n : s.view.state().nodes)
            {
                auto* cell = canvas.bypassFor(n.id);
                if (n.kind != ChainNodeKind::Plugin)
                {
                    CHECK(cell == nullptr);
                    continue;
                }
                ++plugins;
                REQUIRE(cell != nullptr);
                auto* eye = canvas.eyeFor(n.id);
                REQUIRE(eye != nullptr);
                const auto* box = canvas.geometry().find(n.id);
                REQUIRE(box != nullptr);
                CHECK(cell->getWidth() >= ctl);
                CHECK(cell->getHeight() >= ctl);
                CHECK(eye->getWidth() >= ctl);
                CHECK(eye->getHeight() >= ctl);
                CHECK_FALSE(cell->getBounds().intersects(eye->getBounds()));
                const juce::Rectangle<int> menu(box->menuButton.x, box->menuButton.y, box->menuButton.w,
                                                box->menuButton.h);
                CHECK_FALSE(cell->getBounds().intersects(menu));
                CHECK_FALSE(eye->getBounds().intersects(menu));
                for (const auto& zone : {box->outZone, box->inMainZone, box->inKeyZone})
                {
                    if (zone.empty())
                        continue;
                    const juce::Rectangle<int> z(zone.x, zone.y, zone.w, zone.h);
                    CHECK_FALSE(cell->getBounds().intersects(z));
                    CHECK_FALSE(eye->getBounds().intersects(z));
                }
                // El LED lleva su palabra: «ON» activo, «BYP» en bypass
                auto* look = dynamic_cast<ModuleBypassCell*>(cell);
                REQUIRE(look != nullptr);
                CHECK(std::string(look->look().label) == (n.bypass ? "BYP" : "ON"));
                CHECK(look->isEnabled());
            }
            REQUIRE(plugins >= 2);
        }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws180d chain widget: the bypass cell reaches the engine, flips ON/BYP and keeps selection and draft",
                 "[ws180][ws180d][widget][chain]")
{
    auto engine = graphEngine();
    Screen s(*engine, ch(2));
    auto& canvas = s.view.canvas();
    const auto a = plNode(3);
    const auto b = plNode(4);
    REQUIRE(canvas.bypassFor(a) != nullptr);
    CHECK_FALSE(pluginBypassed(*engine, 3));
    // Sin borrador: un toque en ON/BYP de Comp bajo manda el bypass al motor y no cambia la selección
    s.view.selectNode(b);
    const auto selectedBefore = s.view.selectedNode();
    canvas.bypassFor(a)->onClick();
    CHECK(pluginBypassed(*engine, 3));
    CHECK(s.last == CommandResult::Ok);
    CHECK(std::string(dynamic_cast<ModuleBypassCell*>(canvas.bypassFor(a))->look().label) == "BYP");
    CHECK(canvas.bypassFor(a)->isToggled());
    CHECK(canvas.cardStateOfNode(a) == CardState::Bypass);
    CHECK(s.view.selectedNode() == selectedBefore);
    CHECK_FALSE(s.view.connecting());
    CHECK_FALSE(s.view.overlayOpen());
    canvas.bypassFor(a)->onClick(); // y otro lo quita
    CHECK_FALSE(pluginBypassed(*engine, 3));
    CHECK(std::string(dynamic_cast<ModuleBypassCell*>(canvas.bypassFor(a))->look().label) == "ON");
    CHECK(canvas.cardStateOfNode(a) == CardState::Active);

    // La misma orden que «Bypass» del menú del nodo
    s.view.toggleBypass(a);
    CHECK(pluginBypassed(*engine, 3));
    s.view.openMenu(a);
    REQUIRE(s.view.overlayOpen());
    REQUIRE(s.view.chooseEntry("bypass"));
    CHECK_FALSE(pluginBypassed(*engine, 3));
}

TEST_CASE_METHOD(JuceFixture, "ws180d chain widget: the bypass cell keeps working with SHOW, like the menu entry",
                 "[ws180][ws180d][widget][chain]")
{
    auto engine = graphEngine();
    Screen s(*engine, ch(2));
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    auto& canvas = s.view.canvas();
    const auto a = plNode(3);
    REQUIRE(canvas.bypassFor(a) != nullptr);
    CHECK(canvas.bypassFor(a)->isEnabled());
    canvas.bypassFor(a)->onClick();
    CHECK(pluginBypassed(*engine, 3)); // el bypass sigue operativo con SHOW
}

TEST_CASE_METHOD(JuceFixture,
                 "ws180d chain widget: every gesture of the node keeps its destination (inventory of WS-180 d)",
                 "[ws180][ws180d][widget][chain]")
{
    for (const auto d : kDensities)
    {
        auto engine = graphEngine();
        REQUIRE(engine->disconnect(ch(2), epPlugin(3), epPre(), InputPort::Main) == CommandResult::Ok);
        Screen s(*engine, ch(2), d);
        auto& canvas = s.view.canvas();
        const auto a = plNode(3);
        const auto b = plNode(4);
        const auto* boxA = canvas.geometry().find(a);
        REQUIRE(boxA != nullptr);
        const auto parts = nodeParts(*boxA, false);

        // 1. Un toque en el nombre o en la miniatura (el cuerpo del nodo) selecciona el nodo. WS-204: el módulo con
        // celda «KEY» no tiene miniatura y la mitad de abajo de su celda del nombre es la celda «KEY»: el cuerpo es el
        // título y la meta.
        for (const auto& zone : {parts.meta, parts.identity, parts.title})
        {
            if (zone.empty())
            {
                CHECK_FALSE(parts.key.empty()); // sólo el módulo con celda «KEY» pierde la miniatura
                continue;
            }
            s.view.clearSelection();
            const auto p = centreOf(zone);
            REQUIRE(canvas.hitAt(p).kind == HitKind::Node);
            s.view.tapCanvas(p.x, p.y);
            CHECK(s.view.selectedNode() == a);
        }
        // 2. Un toque en el vacío quita la selección
        s.view.tapCanvas(canvas.getWidth() - 3, canvas.getHeight() - 3);
        CHECK(s.view.selectedNode().value == 0);

        // 3. «...»: abre el menú del nodo (con «Bypass»); «Quitar plugin» y «Añadir suma» siguen ahí
        const auto menu = centreOf(boxA->menuButton);
        REQUIRE(canvas.hitAt(menu).kind == HitKind::MenuButton);
        s.view.tapCanvas(menu.x, menu.y);
        REQUIRE(s.view.overlayOpen());
        CHECK(s.view.selectedNode() == NodeId{}); // WS-210: antes == a; «...» abre sólo el menú
        CHECK_FALSE(s.view.sidePanelVisible());
        std::vector<std::string> ids;
        for (const auto& e : s.view.overlayEntries())
            ids.push_back(e.id);
        CHECK(std::find(ids.begin(), ids.end(), "bypass") != ids.end());
        CHECK(std::find(ids.begin(), ids.end(), "parallel-with") != ids.end());
        CHECK(std::find(ids.begin(), ids.end(), "remove-plugin") != ids.end());
        s.view.closeOverlay();

        // 4. Conectar en dos toques: salida de Comp bajo y luego la entrada principal de EQ bajo
        const auto out = boxA->outPoint;
        REQUIRE(canvas.hitAt(out).kind == HitKind::OutPort);
        s.view.tapCanvas(out.x, out.y);
        CHECK(s.view.connecting());
        CHECK(s.view.connectSource() == a);
        const auto in = inMainOf(s.view, b);
        REQUIRE(canvas.hitAt(in).kind == HitKind::InPortMain);
        const auto edgesBefore = s.view.state().edges.size();
        s.view.tapCanvas(in.x, in.y);
        CHECK_FALSE(s.view.connecting());
        CHECK(s.view.state().edges.size() == edgesBefore + 1);
        CHECK(s.last == CommandResult::Ok);

        // 5. Tocar de nuevo la misma salida cancela el borrador
        s.view.tapCanvas(out.x, out.y);
        REQUIRE(s.view.connecting());
        s.view.tapCanvas(out.x, out.y);
        CHECK_FALSE(s.view.connecting());

        // 6. Con un borrador abierto, tocar el cuerpo de un nodo que admite entrada conecta ahí
        s.view.cancelConnect();
        REQUIRE(engine->disconnect(ch(2), epPlugin(3), epPlugin(4), InputPort::Main) == CommandResult::Ok);
        s.view.refresh();
        s.view.tapCanvas(out.x, out.y);
        REQUIRE(s.view.connecting());
        const auto bodyB = centreOf(canvas.geometry().find(b)->rect);
        s.view.tapCanvas(bodyB.x, bodyB.y - 20);
        CHECK_FALSE(s.view.connecting());

        // 7. Un toque en un cable lo selecciona
        const auto& st = s.view.state();
        REQUIRE_FALSE(st.edges.empty());
        int tapped = -1;
        for (std::size_t i = 0; i < st.edges.size() && tapped < 0; ++i)
        {
            const auto mid = bezierAt(
                edgeCurve(edgeStart(canvas.geometry(), st.edges[i]), edgeEnd(canvas.geometry(), st.edges[i])), 0.5);
            const auto hit = canvas.hitAt(mid);
            if (hit.kind == HitKind::Edge)
            {
                s.view.tapCanvas(mid.x, mid.y);
                tapped = hit.edge;
            }
        }
        REQUIRE(tapped >= 0); // algun cable se puede tocar
        CHECK(s.view.selectedEdge() == tapped);

        // 8. La pulsación larga explica el nodo (globo de ayuda) sin seleccionarlo ni abrir nada
        s.view.clearSelection();
        Hit longHit;
        longHit.kind = HitKind::Node;
        longHit.node = a;
        CHECK(canvas.triggerLongPress(longHit));
        CHECK(s.view.helpBubbleVisible());
        CHECK(s.view.selectedNode().value == 0);
        s.view.dismissHelpBubble();

        // 9. Vista general: tocar un nodo vuelve a 100 % centrado en él
        s.view.setSize(480, 360); // una ventana pequena: el grafo ya no cabe a 100 %
        s.view.fitToScreen();
        REQUIRE(s.view.overview());
        {
            const auto p = centreOf(canvas.geometry().find(a)->rect);
            s.view.tapCanvas(p.x, p.y);
            CHECK_FALSE(s.view.overview());
            CHECK(s.view.selectedNode() == a);
        }
    }
}

TEST_CASE_METHOD(JuceFixture, "ws180d chain widget: the key port still takes a sidechain cable",
                 "[ws180][ws180d][widget][chain]")
{
    auto engine = makeEngine();
    Screen s(*engine, ch(1));
    auto& canvas = s.view.canvas();
    const auto target = plNode(2);
    const auto* box = canvas.geometry().find(target);
    REQUIRE(box != nullptr);
    REQUIRE_FALSE(box->inKeyZone.empty());
    // El dibujo de la key (círculo con punto) cae dentro de su zona táctil
    CHECK(box->inKeyZone.contains(box->inKeyPoint));
    s.view.tapOutPort(inNode(1)); // la entrada del canal como fuente de la key
    REQUIRE(s.view.connecting());
    const auto key = box->inKeyPoint;
    REQUIRE(canvas.hitAt(key).kind == HitKind::InPortKey);
    s.view.tapCanvas(key.x, key.y);
    bool found = false;
    for (const auto& e : s.view.state().edges)
        found = found || (e.to == target && e.port == InputPort::Sidechain);
    CHECK(found);
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws180d chain widget: the node states have their own word and shape (bypass, loading, failed, missing, limit)",
    "[ws180][ws180d][widget][chain]")
{
    ChainState st;
    st.valid = true;
    st.channel = ch(1);
    st.freeForm = true;
    st.columnCount = 3;
    st.rowCount = 2;
    const auto plug = [](std::uint32_t n, const char* label, int col, int row)
    {
        ChainNodeView v;
        v.id = plNode(n);
        v.kind = ChainNodeKind::Plugin;
        v.plugin = pl(n);
        v.label = label;
        v.column = col;
        v.row = row;
        v.format = "VST3";
        v.sidechainable = false;
        return v;
    };
    auto active = plug(1, "Activo", 0, 0);
    auto bypass = plug(2, "Bypass", 1, 0);
    bypass.bypass = true;
    auto loading = plug(3, "Cargando", 2, 0);
    auto failed = plug(4, "Fallido", 0, 1);
    auto missing = plug(5, "Ausente", 1, 1);
    missing.missing = true;
    auto limit = plug(6, "Limite", 2, 1);
    st.nodes = {active, bypass, loading, failed, missing, limit};

    for (const auto d : kDensities)
        for (const auto mode : {ThemeMode::Dark, ThemeMode::Light})
        {
            ChainCanvas canvas;
            canvas.setStyle(Theme(mode), d);
            canvas.stateLookup = [&](const ChainNodeView& n) -> CardState
            {
                if (n.plugin == pl(3))
                    return CardState::Loading;
                if (n.plugin == pl(4))
                    return CardState::Failed;
                if (n.plugin == pl(6))
                    return CardState::Inactive;
                return CardState::Active;
            };
            canvas.setState(st);
            canvas.setSize(canvas.contentWidth(), canvas.contentHeight());
            const auto label = [&](const ChainNodeView& n)
            {
                auto* cell = dynamic_cast<ModuleBypassCell*>(canvas.bypassFor(n.id));
                REQUIRE(cell != nullptr);
                return std::string(cell->look().label);
            };
            CHECK(label(active) == "ON");
            CHECK(label(bypass) == "BYP");
            CHECK(label(loading) == "CARGA");
            CHECK(label(failed) == "FALLO");
            CHECK(label(missing) == "FALTA");
            CHECK(label(limit) == "L\xC3\x8DM.");
            // Cargando, fallido, faltante e inactivo no aceptan el toque del bypass; activo y bypass sí
            CHECK(canvas.bypassFor(active.id)->isEnabled());
            CHECK(canvas.bypassFor(bypass.id)->isEnabled());
            for (const auto& n : {loading, failed, missing, limit})
                CHECK_FALSE(canvas.bypassFor(n.id)->isEnabled());
            CHECK(canvas.cardStateOfNode(bypass.id) == CardState::Bypass);
            CHECK(canvas.cardStateOfNode(missing.id) == CardState::Failed);

            // Pintado real: el bypass pinta ámbar (rayado, borde, LED) y el fallo, rojo; el activo, verde
            const auto tk = tokensFor(mode);
            const auto img = render(canvas);
            const auto count = [&](const ChainNodeView& n, std::uint32_t argb, int tol)
            {
                const auto r = canvas.geometry().find(n.id)->rect;
                int hits = 0;
                for (int y = r.y; y < r.bottom(); ++y)
                    for (int x = r.x; x < r.right(); ++x)
                        hits += near(img.getPixelAt(x, y), argb, tol) ? 1 : 0;
                return hits;
            };
            INFO("densidad " << static_cast<int>(d) << " tema " << static_cast<int>(mode));
            CHECK(count(bypass, tk.bypass, 8) > 40); // borde, LED y rótulo ámbar
            CHECK(count(active, tk.bypass, 8) < 5);  // el activo no lleva ámbar
            CHECK(count(failed, tk.danger, 8) > 20); // borde y LED rojos
            CHECK(count(active, tk.ok, 8) > 10);     // LED y miniatura verdes
            CHECK(count(active, tk.danger, 8) == 0);
        }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws180d chain widget: the eye of a node keeps its five looks (open, over PANIC, hidden, dim, normal)",
                 "[ws180][ws180d][widget][chain]")
{
    ChainState st;
    st.valid = true;
    st.channel = ch(1);
    st.freeForm = true;
    st.columnCount = 5;
    st.rowCount = 1;
    for (std::uint32_t i = 1; i <= 5; ++i)
    {
        ChainNodeView v;
        v.id = plNode(i);
        v.kind = ChainNodeKind::Plugin;
        v.plugin = pl(i);
        v.label = "P" + std::to_string(i);
        v.column = static_cast<int>(i) - 1;
        v.sidechainable = false;
        st.nodes.push_back(v);
    }
    ChainCanvas canvas;
    canvas.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    FloatingSet floating;
    floating.open(pl(2));
    floating.open(pl(3));
    floating.setPanicOver(pl(3), true);
    floating.open(pl(4));
    floating.setPanicHidden(pl(4), true);
    canvas.setFloating(&floating);
    canvas.editorLookup = [](const ChainNodeView& n) -> EditorKnowledge
    {
        if (n.plugin == pl(5))
            return {true, false};
        return {true, true};
    };
    canvas.setState(st);
    const auto ink = [&](std::uint32_t n) { return dynamic_cast<ModuleEyeCell*>(canvas.eyeFor(plNode(n)))->ink(); };
    CHECK(ink(1) == ModuleEyeInk::Normal);
    CHECK(ink(2) == ModuleEyeInk::Open);
    CHECK(ink(3) == ModuleEyeInk::Over);
    CHECK(ink(4) == ModuleEyeInk::Hidden);
    CHECK(ink(5) == ModuleEyeInk::Dim);
    CHECK(canvas.eyeFor(plNode(2))->isToggled());
    CHECK_FALSE(canvas.eyeFor(plNode(5))->isEnabled());
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws180d chain widget: ports are round, centred on the cable ends, and the cable is painted between them",
    "[ws180][ws180d][widget][chain]")
{
    for (const auto d : kDensities)
        for (const auto mode : {ThemeMode::Dark, ThemeMode::Light})
        {
            auto engine = graphEngine();
            Screen s(*engine, ch(2), d, mode);
            auto& canvas = s.view.canvas();
            const auto tk = tokensFor(mode);
            const auto img = render(canvas);
            const int pr = portRadius(d);
            INFO("densidad " << static_cast<int>(d) << " tema " << static_cast<int>(mode));
            for (const auto& box : canvas.geometry().boxes)
            {
                if (box.kind != ChainNodeKind::Plugin && box.kind != ChainNodeKind::Input)
                    continue;
                // La etiqueta del PDC («+1,4 ms») o «SC» va a mitad de cable y, en un cable corto, tapa su puerto de
                // salida (así era antes): ese puerto se comprueba en los demás casos.
                bool labelled = false;
                for (const auto& e : s.view.state().edges)
                    labelled =
                        labelled || (e.from == box.id && (e.pdcDelayMs >= 0.05f || e.port == InputPort::Sidechain));
                if (labelled)
                    continue;
                const auto c = box.outPoint;
                // Círculo: el centro es el relleno (`bg`), el aro de 2 px (`fg`) está a ~pr - 1 del centro en las ocho
                // direcciones y fuera del círculo vuelve el fondo
                CHECK(near(img.getPixelAt(c.x, c.y), tk.bg));
                for (const auto& dir : {std::pair{1, 0}, std::pair{-1, 0}, std::pair{0, 1}, std::pair{0, -1}})
                {
                    const auto px = img.getPixelAt(c.x + dir.first * (pr - 1), c.y + dir.second * (pr - 1));
                    INFO("nodo " << box.id.value << " dir " << dir.first << "," << dir.second << " pixel "
                                 << px.toDisplayString(false).toStdString() << " en " << c.x << "," << c.y);
                    CHECK(near(px, tk.fg, 40));
                }
                const double diag = (pr - 1) * 0.7071;
                CHECK(near(img.getPixelAt(c.x + static_cast<int>(std::lround(diag)),
                                          c.y + static_cast<int>(std::lround(diag))),
                           tk.fg, 90)); // en diagonal también hay aro: es un círculo, no un cuadrado
                // La esquina de un cuadrado de lado 2*pr NO es del aro: ahí hay fondo
                CHECK_FALSE(near(img.getPixelAt(c.x + pr - 1, c.y + pr - 1), tk.fg, 40));
            }
            // El cable se pinta entre sus puertos: un punto de la curva (lejos de etiquetas) tiene el color del cable
            const auto& st = s.view.state();
            int painted = 0;
            for (const auto& e : st.edges)
            {
                const auto kind = cableKindFor(st, e);
                if (kind != CableKind::Main)
                    continue;
                const auto curve = edgeCurve(edgeStart(canvas.geometry(), e), edgeEnd(canvas.geometry(), e));
                const auto p = bezierAt(curve, 0.25);
                if (near(img.getPixelAt(p.x, p.y), tk.fg2, 40))
                    ++painted;
            }
            CHECK(painted >= 1);
        }
}

TEST_CASE_METHOD(JuceFixture, "ws180d chain widget: a selected cable is thicker than the same cable unselected",
                 "[ws180][ws180d][widget][chain]")
{
    for (const auto d : kDensities)
    {
        auto engine = graphEngine();
        Screen s(*engine, ch(2), d);
        auto& canvas = s.view.canvas();
        const auto tk = tokensFor(ThemeMode::Dark);
        const auto& st = s.view.state();
        int index = -1;
        for (std::size_t i = 0; i < st.edges.size(); ++i)
            if (st.edges[i].from == inNode(2) && st.edges[i].to == plNode(3))
                index = static_cast<int>(i);
        REQUIRE(index >= 0);
        const auto curve = edgeCurve(edgeStart(canvas.geometry(), st.edges[static_cast<std::size_t>(index)]),
                                     edgeEnd(canvas.geometry(), st.edges[static_cast<std::size_t>(index)]));
        const auto mid = bezierAt(curve, 0.5);
        // Altura del trazo en la vertical del punto medio: cuántos píxeles seguidos no son fondo ni rejilla
        const auto thickness = [&](const juce::Image& img)
        {
            int n = 0;
            for (int y = mid.y - 12; y <= mid.y + 12; ++y)
            {
                const auto c = img.getPixelAt(mid.x, y);
                n += (near(c, tk.fg2, 30) || near(c, tk.accent, 30)) ? 1 : 0;
            }
            return n;
        };
        s.view.clearSelection();
        const int plain = thickness(render(canvas));
        s.view.selectEdge(index);
        const auto selectedImage = render(canvas);
        const int selected = thickness(selectedImage);
        CHECK(plain >= 2);
        CHECK(selected > plain);                                            // más grueso (no sólo de otro color)
        CHECK(near(selectedImage.getPixelAt(mid.x, mid.y), tk.accent, 30)); // y en el acento
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws180d chain widget: the armed source is filled with the accent and the valid targets are tinted",
                 "[ws180][ws180d][widget][chain]")
{
    for (const auto d : kDensities)
    {
        auto engine = graphEngine();
        REQUIRE(engine->disconnect(ch(2), epPlugin(3), epPre(), InputPort::Main) == CommandResult::Ok);
        Screen s(*engine, ch(2), d);
        auto& canvas = s.view.canvas();
        const auto tk = tokensFor(ThemeMode::Dark);
        const auto before = render(canvas);
        s.view.tapOutPort(plNode(3));
        REQUIRE(s.view.connecting());
        const auto after = render(canvas);
        const auto src = canvas.geometry().find(plNode(3))->outPoint;
        CHECK_FALSE(near(before.getPixelAt(src.x, src.y), tk.accent, 20));
        CHECK(near(after.getPixelAt(src.x, src.y), tk.accent, 20)); // la salida armada, rellena de acento
        // Un destino válido: la entrada de Pre (acepta la salida de Comp bajo) lleva un aro de acento
        const auto target = canvas.geometry().find(preNode(2))->inMainPoint;
        const int pr = portRadius(d);
        const auto ring = after.getPixelAt(target.x + pr + 4, target.y);
        CHECK(near(ring, tk.accent, 40));
        CHECK_FALSE(near(before.getPixelAt(target.x + pr + 4, target.y), tk.accent, 40));
        // Y en un nodo que no sirve (otra salida) no hay aro
        s.view.cancelConnect();
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws180d chain widget: the selected node is outlined with the accent and its module tinted",
                 "[ws180][ws180d][widget][chain]")
{
    for (const auto d : kDensities)
    {
        auto engine = graphEngine();
        Screen s(*engine, ch(2), d);
        auto& canvas = s.view.canvas();
        const auto tk = tokensFor(ThemeMode::Dark);
        const auto* box = canvas.geometry().find(plNode(3));
        REQUIRE(box != nullptr);
        s.view.clearSelection();
        const auto plain = render(canvas);
        s.view.selectNode(plNode(3));
        const auto sel = render(canvas);
        const int topY = box->rect.y + 1; // el borde de 2 px por dentro del nodo
        const int midX = box->rect.x + box->rect.w / 2;
        CHECK_FALSE(near(plain.getPixelAt(midX, topY), tk.accent, 20));
        CHECK(near(sel.getPixelAt(midX, topY), tk.accent, 20));
        // El módulo se tiñe de `accentTint` (el nombre no se pierde: sigue habiendo texto claro)
        const auto parts = nodeParts(*box, false);
        CHECK(near(sel.getPixelAt(parts.name.x + 2, parts.name.y + 3), tk.accentTint, 6));
        CHECK(near(plain.getPixelAt(parts.name.x + 2, parts.name.y + 3), tk.surface2, 6));
    }
}

TEST_CASE_METHOD(JuceFixture, "ws180d chain widget: cables are precomputed, painting and selecting never rebuild them",
                 "[ws180][ws180d][widget][chain]")
{
    auto engine = graphEngine();
    Screen s(*engine, ch(2));
    auto& canvas = s.view.canvas();
    const int built = canvas.cableRebuilds();
    REQUIRE(built >= 1);
    for (int i = 0; i < 20; ++i)
        (void)render(canvas);
    CHECK(canvas.cableRebuilds() == built); // pintar no recalcula
    s.view.selectNode(plNode(3));
    s.view.selectEdge(0);
    s.view.clearSelection();
    for (int i = 0; i < 5; ++i)
        (void)render(canvas);
    CHECK(canvas.cableRebuilds() == built); // seleccionar un nodo o un cable tampoco: sólo sube con el grafo
    const int afterSelection = canvas.cableRebuilds();
    // Los medidores a 30 Hz repintan sólo su rectángulo: tampoco recalculan
    (void)s.view.pollMeters();
    CHECK(canvas.cableRebuilds() == afterSelection);
    // Un cambio del grafo sí los recalcula (una vez por cambio de estado)
    REQUIRE(engine->disconnect(ch(2), epPlugin(3), epPre(), InputPort::Main) == CommandResult::Ok);
    CHECK(canvas.cableRebuilds() > afterSelection);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws180d chain widget: help of the node cells covers Normal and Touch and help mode runs nothing",
                 "[ws180][ws180d][widget][help][chain]")
{
    const auto* text = help::find("chain.node-bypass");
    REQUIRE(text != nullptr);
    CHECK(std::string(text->text).size() <= 360); // bytes (UTF-8); el tope de 320 caracteres lo comprueba [ws154]
    const std::string base(text->text);
    CHECK(base.find("BYP") != std::string::npos);
    CHECK(base.find("ON") != std::string::npos);
    CHECK(base.find("bypass") != std::string::npos);

    for (const auto d : kDensities)
    {
        auto engine = std::make_unique<MockEngine>(makeSession(), EditionLimits::unlimited());
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        auto rack = std::make_unique<RackView>(*engine, options);
        rack->setSize(d == Density::Touch ? 1920 : 1366, d == Density::Touch ? 1080 : 768);
        rack->setVisible(true);
        rack->showMode(Mode::Chain);
        REQUIRE(rack->chainVisible());
        auto* chain = rack->chainView();
        REQUIRE(chain != nullptr);
        auto* cell = chain->canvas().bypassFor(plNode(1));
        REQUIRE(cell != nullptr);
        CHECK(help::textFor(cell) == juce::String::fromUTF8(base.c_str()));

        rack->setHelpMode(true);
        auto& layer = rack->helpLayer();
        const auto centre = rack->getLocalArea(cell, cell->getLocalBounds()).getCentre();
        REQUIRE(layer.hitTest(centre.x, centre.y)); // la capa se queda con el toque
        const bool before = pluginBypassed(*engine, 1);
        layer.mouseDown(mouseAt(layer, centre));
        layer.mouseUp(mouseAt(layer, centre, false));
        REQUIRE(layer.bubbleVisible());
        CHECK(layer.bubbleText() == help::textFor(cell));
        CHECK(pluginBypassed(*engine, 1) == before); // no ejecutó el bypass
        rack->setHelpMode(false);
    }
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws180d chain widget: with a connection armed the ON/BYP cell and the eye do not act, they behave like the body",
    "[ws180][ws180d][widget][chain]")
{
    for (const auto d : kDensities)
    {
        auto engine = graphEngine();
        REQUIRE(engine->disconnect(ch(2), epPlugin(3), epPre(), InputPort::Main) == CommandResult::Ok);
        Screen s(*engine, ch(2), d);
        auto& canvas = s.view.canvas();
        const auto a = plNode(3);
        const auto b = plNode(4);
        REQUIRE(canvas.bypassFor(a) != nullptr);
        REQUIRE(canvas.eyeFor(a) != nullptr);
        int windows = 0;
        s.view.onToggleEye = [&](PluginId) { ++windows; };

        // La logica pura decide: conecta si el nodo admite entrada y no es el origen; si no, selecciona
        CHECK(cellTapFor(s.view.state(), false, NodeId{}, a) == CellTap::Act);
        CHECK(cellTapFor(s.view.state(), true, a, b) == CellTap::Connect);
        CHECK(cellTapFor(s.view.state(), true, a, a) == CellTap::SelectNode);

        // 1. Armado desde Comp bajo, un toque en ON/BYP de EQ bajo CONECTA (como el cuerpo) y no toca el bypass
        s.view.tapOutPort(a);
        REQUIRE(s.view.connecting());
        const auto edgesBefore = s.view.state().edges.size();
        canvas.bypassFor(b)->onClick();
        CHECK_FALSE(pluginBypassed(*engine, 4));
        CHECK_FALSE(s.view.connecting());
        CHECK(s.view.state().edges.size() == edgesBefore + 1);

        // 2. Armado desde Comp bajo, un toque en su propio ON/BYP cancela el borrador y selecciona el nodo (el cuerpo
        //    del propio origen hacia lo mismo); el bypass no cambia
        s.view.clearSelection();
        s.view.tapOutPort(a);
        REQUIRE(s.view.connecting());
        canvas.bypassFor(a)->onClick();
        CHECK_FALSE(pluginBypassed(*engine, 3));
        CHECK_FALSE(s.view.connecting());
        CHECK(s.view.selectedNode() == a);

        // 3. Lo mismo con el ojo: ni abre la ventana ni queda armado (conecta o cancela como el cuerpo)
        REQUIRE(engine->disconnect(ch(2), epPlugin(3), epPlugin(4), InputPort::Main) == CommandResult::Ok);
        s.view.tapOutPort(a);
        REQUIRE(s.view.connecting());
        const auto edges2 = s.view.state().edges.size();
        canvas.eyeFor(b)->onClick();
        CHECK(windows == 0);
        CHECK_FALSE(s.view.connecting());
        CHECK(s.view.state().edges.size() == edges2 + 1);
        s.view.tapOutPort(a);
        REQUIRE(s.view.connecting());
        canvas.eyeFor(a)->onClick();
        CHECK(windows == 0);
        CHECK_FALSE(s.view.connecting());
        CHECK(s.view.selectedNode() == a);

        // 4. Sin borrador vuelven a actuar: el ojo avisa a quien abre la ventana y el bypass llega al motor
        canvas.eyeFor(a)->onClick();
        CHECK(windows == 1);
        CHECK_FALSE(s.view.connecting());
        canvas.bypassFor(a)->onClick();
        CHECK(pluginBypassed(*engine, 3));
    }
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws180d chain widget: a long press on ON/BYP or the eye explains the node and fires neither on release",
    "[ws180][ws180d][widget][chain]")
{
    auto engine = graphEngine();
    Screen s(*engine, ch(2));
    auto& canvas = s.view.canvas();
    const auto a = plNode(3);
    int windows = 0;
    s.view.onToggleEye = [&](PluginId) { ++windows; };
    for (juce::Component* cell :
         {static_cast<juce::Component*>(canvas.bypassFor(a)), static_cast<juce::Component*>(canvas.eyeFor(a))})
    {
        REQUIRE(cell != nullptr);
        s.view.dismissHelpBubble();
        s.view.clearSelection();
        const auto centre = cell->getLocalBounds().getCentre();
        cell->mouseDown(mouseAt(*cell, centre));
        juce::MessageManager::getInstance()->runDispatchLoopUntil(800); // vence el temporizador de 500 ms
        cell->mouseUp(mouseAt(*cell, centre, false));
        CHECK(s.view.helpBubbleVisible());       // explica el nodo, como la pulsacion larga en el cuerpo
        CHECK(s.view.selectedNode().value == 0); // sin seleccionar
        CHECK_FALSE(pluginBypassed(*engine, 3)); // el bypass no se dispara al soltar
        CHECK(windows == 0);                     // ni el ojo
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws180d chain widget: keyboard reaches the new cells and Esc still cancels the connection",
                 "[ws180][ws180d][widget][chain]")
{
    auto engine = graphEngine();
    Screen s(*engine, ch(2));
    auto& canvas = s.view.canvas();
    const auto a = plNode(3);
    const auto b = plNode(4);
    // Intro o Espacio sobre la celda = un toque (misma regla)
    REQUIRE(canvas.bypassFor(a)->keyPressed(juce::KeyPress(juce::KeyPress::returnKey)));
    CHECK(pluginBypassed(*engine, 3));
    REQUIRE(canvas.bypassFor(a)->keyPressed(juce::KeyPress(juce::KeyPress::spaceKey)));
    CHECK_FALSE(pluginBypassed(*engine, 3));
    // Con un borrador, Esc lo cancela (orden de prioridad de siempre) y Intro en la celda no hace bypass
    s.view.tapOutPort(a);
    REQUIRE(s.view.connecting());
    REQUIRE(s.view.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK_FALSE(s.view.connecting());
    s.view.tapOutPort(a);
    canvas.bypassFor(b)->keyPressed(juce::KeyPress(juce::KeyPress::returnKey));
    CHECK_FALSE(pluginBypassed(*engine, 4));
    CHECK_FALSE(s.view.connecting());
}

TEST_CASE_METHOD(JuceFixture, "ws180d chain widget: an edge label never touches the port zones of the nodes it joins",
                 "[ws180][ws180d][widget][chain]")
{
    for (const auto d : kDensities)
    {
        auto engine = graphEngine();
        Screen s(*engine, ch(2), d);
        auto& canvas = s.view.canvas();
        int labelled = 0;
        const auto& st = s.view.state();
        for (std::size_t i = 0; i < st.edges.size(); ++i)
        {
            const auto label = canvas.edgeLabelRect(i);
            if (label.isEmpty())
                continue;
            ++labelled;
            for (const auto id : {st.edges[i].from, st.edges[i].to})
            {
                const auto* box = canvas.geometry().find(id);
                REQUIRE(box != nullptr);
                for (const auto& zone : {box->outZone, box->inMainZone, box->inKeyZone})
                {
                    const bool touches =
                        !zone.empty() && label.intersects(juce::Rectangle<int>(zone.x, zone.y, zone.w, zone.h));
                    CHECK_FALSE(touches);
                }
            }
        }
        CHECK(labelled >= 1); // el PDC («+1,4 ms») y la key («SC») llevan etiqueta
    }
}

// WS-320: la línea de estado del lienzo no lleva separador entre rótulo y valor (diseño de WS-180 d); sólo la barra de
// MODO SHOW lleva los dos puntos. Una muestra en es y otra en en.
TEST_CASE_METHOD(JuceFixture, "ws320 chain status line: the colon only appears in SHOW mode",
                 "[ws320][ws180][widget][chain]")
{
    struct LanguageGuard
    {
        ~LanguageGuard()
        {
            backlinedsp::i18n::resetForTests();
        }
    } guard;
    for (const char* lang : {"es", "en"})
    {
        REQUIRE(backlinedsp::i18n::setLanguage(lang));
        const bool es = std::string(lang) == "es";
        auto engine = graphEngine();
        Screen s(*engine, ch(1));
        const auto normal = s.view.infoLineText().toStdString();
        INFO(lang << " normal: " << normal);
        CHECK(normal.rfind(es ? "LATENCIA DEL CANAL " : "CHANNEL LATENCY ", 0) == 0); // sin «:»
        CHECK(normal.find(':') == std::string::npos);

        REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
        const auto show = s.view.infoLineText().toStdString();
        INFO(lang << " show: " << show);
        CHECK(show.rfind(es ? "MODO SHOW \xC2\xB7 ROUTING BLOQUEADO \xC2\xB7 LATENCIA DEL CANAL: "
                            : "SHOW MODE \xC2\xB7 ROUTING LOCKED \xC2\xB7 CHANNEL LATENCY: ",
                         0) == 0);
    }
}
