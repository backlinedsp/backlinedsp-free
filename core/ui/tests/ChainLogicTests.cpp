// WS-044: geometria del lienzo, zonas tactiles, impacto, conexion en dos toques, menus y textos de la vista Cadena.
// Logica pura, sin JUCE. Nombres solo ASCII.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/ShowModePolicy.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>

using namespace chain_test;

namespace
{
ChainState parallelState()
{
    auto s = makeSession();
    makeParallel(s.channels[1]);
    s.channels[1].sends = {SendModel{makeNodeId(NodeSpace::Host, 1), ch(3), PluginId{}, false, -3.0f, false}};
    s.nextId.nd = 2;
    return buildChainState(s, ch(2));
}

bool overlaps(const IRect& a, const IRect& b)
{
    if (a.empty() || b.empty())
        return false;
    return a.x < b.right() && b.x < a.right() && a.y < b.bottom() && b.y < a.bottom();
}
} // namespace

TEST_CASE("ChainLogic: las zonas tactiles miden al menos un objetivo de la densidad y no se solapan", "[chain][logic]")
{
    const auto st = parallelState();
    for (const auto d : {Density::Normal, Density::Touch})
        for (const double zoom : kZoomLevels)
        {
            const int ctl = controlHeight(d);
            const auto g = computeChainGeometry(st, d, zoom);
            REQUIRE(g.boxes.size() == st.nodes.size());
            std::vector<IRect> zones;
            for (const auto& b : g.boxes)
            {
                for (const IRect* z : {&b.menuButton, &b.outZone, &b.inMainZone, &b.inKeyZone})
                {
                    if (z->empty())
                        continue;
                    CHECK(z->w >= ctl);
                    CHECK(z->h >= ctl);
                    zones.push_back(*z);
                }
                CHECK(b.rect.h >= 2 * ctl);
            }
            for (std::size_t i = 0; i < zones.size(); ++i)
                for (std::size_t j = i + 1; j < zones.size(); ++j)
                    CHECK_FALSE(overlaps(zones[i], zones[j]));
        }
}

TEST_CASE("ChainLogic: el zoom de los botones no baja de 100 por ciento y la vista general tiene su minimo",
          "[chain][logic]")
{
    const auto st = parallelState();
    CHECK(kZoomLevels[0] == 1.0); // WS-044 (b): por debajo de 100 % solo existe la vista general de "Ajustar"
    const auto g1 = computeChainGeometry(st, Density::Normal, 1.0);
    CHECK(g1.zoom == 1.0);
    const auto g2 = computeChainGeometry(st, Density::Normal, 1.5);
    CHECK(g2.width > g1.width);
    CHECK(g2.height > g1.height);
    CHECK(g2.find(plNode(3))->rect.w > g1.find(plNode(3))->rect.w);
}

TEST_CASE("ChainLogic: los puertos de cada nodo", "[chain][logic]")
{
    const auto st = parallelState();
    const auto g = computeChainGeometry(st, Density::Normal, 1.0);
    const auto* in = g.find(inNode(2));
    const auto* plugin = g.find(plNode(3));
    const auto* pre = g.find(preNode(2));
    const auto* trim = g.find(trimNode(2));
    const auto* out = g.find(outNode(2));
    const auto* send = g.find(makeNodeId(NodeSpace::Host, 1));
    REQUIRE((in && plugin && pre && trim && out && send));
    CHECK_FALSE(in->outZone.empty());
    CHECK(in->inMainZone.empty());
    CHECK_FALSE(plugin->outZone.empty());
    CHECK_FALSE(plugin->inMainZone.empty());
    CHECK_FALSE(plugin->inKeyZone.empty()); // un plugin tiene puerto key (si no se sabe que no lo tiene)
    CHECK_FALSE(pre->inMainZone.empty());
    CHECK(pre->outZone.empty()); // el pre -> trim -> salida lo pone el motor
    CHECK(trim->inMainZone.empty());
    CHECK(out->outZone.empty());
    CHECK(send->outZone.empty());
    CHECK(send->menuButton.w > 0);
    CHECK(out->menuButton.empty());
    CHECK(plugin->inKeyPoint.y > plugin->inMainPoint.y); // la key esta debajo de la entrada principal
}

TEST_CASE("ChainLogic: la prueba de impacto respeta el orden menu, salida, entrada, nodo, cable", "[chain][logic]")
{
    const auto st = parallelState();
    const auto g = computeChainGeometry(st, Density::Normal, 1.0);
    const auto* plugin = g.find(plNode(3));
    REQUIRE(plugin != nullptr);
    const int tol = 22;

    auto hit = hitTest(st, g, {plugin->menuButton.x + 5, plugin->menuButton.y + 5}, tol);
    CHECK(hit.kind == HitKind::MenuButton);
    CHECK(hit.node == plugin->id);

    hit = hitTest(st, g, plugin->outPoint, tol);
    CHECK(hit.kind == HitKind::OutPort);
    CHECK(hit.node == plugin->id);

    hit = hitTest(st, g, plugin->inMainPoint, tol);
    CHECK(hit.kind == HitKind::InPortMain);
    hit = hitTest(st, g, plugin->inKeyPoint, tol);
    CHECK(hit.kind == HitKind::InPortKey);
    // WS-204: sin bus de key conocido (aqui no se sabe) no hay celda «KEY»: toda la caja es el nodo; la celda se prueba
    // en Ws204Tests.
    hit = hitTest(st, g, {plugin->rect.x + plugin->rect.w / 2, plugin->rect.y + plugin->rect.h - 4}, tol);
    CHECK(hit.kind == HitKind::Node);
    hit = hitTest(st, g, {plugin->rect.x + plugin->rect.w / 2, plugin->rect.y + 4}, tol);
    CHECK(hit.kind == HitKind::Node);

    // Un punto sobre el cable pl3 -> pre, fuera de cualquier nodo.
    const auto* pre = g.find(preNode(2));
    const IPoint mid{(plugin->outPoint.x + pre->inMainPoint.x) / 2, (plugin->outPoint.y + pre->inMainPoint.y) / 2};
    hit = hitTest(st, g, mid, tol);
    CHECK(hit.kind == HitKind::Edge);
    REQUIRE(hit.edge >= 0);
    CHECK(st.edges[static_cast<std::size_t>(hit.edge)].to == preNode(2));

    CHECK(hitTest(st, g, {1, 1}, tol).kind == HitKind::None);
    CHECK(hitTest(st, g, {g.width - 2, g.height - 2}, tol).kind == HitKind::None);
}

TEST_CASE("ChainLogic: la conexion en dos toques", "[chain][logic]")
{
    ConnectDraft draft;
    ConnectRequest req;
    CHECK_FALSE(draft.active());
    CHECK(draft.tapInput(plNode(3), InputPort::Main, req) == ConnectDraft::Outcome::Ignored); // sin salida previa

    CHECK(draft.tapOutput(inNode(2)) == ConnectDraft::Outcome::Started);
    CHECK(draft.active());
    CHECK(draft.source() == inNode(2));
    CHECK(draft.tapOutput(plNode(3)) == ConnectDraft::Outcome::Replaced);
    CHECK(draft.source() == plNode(3));
    CHECK(draft.tapInput(plNode(3), InputPort::Main, req) == ConnectDraft::Outcome::Ignored); // a si mismo
    CHECK(draft.active());

    CHECK(draft.tapInput(plNode(4), InputPort::Sidechain, req) == ConnectDraft::Outcome::Ready);
    CHECK(req.from == plNode(3));
    CHECK(req.to == plNode(4));
    CHECK(req.port == InputPort::Sidechain);
    CHECK_FALSE(draft.active());

    CHECK(draft.tapOutput(plNode(3)) == ConnectDraft::Outcome::Started);
    CHECK(draft.tapOutput(plNode(3)) == ConnectDraft::Outcome::Cancelled); // la misma salida otra vez
    CHECK_FALSE(draft.active());
    draft.tapOutput(plNode(3));
    draft.cancel();
    CHECK_FALSE(draft.active());
}

TEST_CASE("ChainLogic: canConnect resalta solo destinos posibles", "[chain][logic]")
{
    auto s = makeSession();
    s.plugins[3].sidechainChannels = 0;                                      // pl4 sin bus
    const auto st = buildChainState(s, ch(2));                               // lineal: in -> pl3 -> pl4 -> pre
    CHECK(canConnect(st, inNode(2), plNode(4), InputPort::Main));            // in -> pl4 en paralelo
    CHECK_FALSE(canConnect(st, inNode(2), plNode(3), InputPort::Main));      // ya existe
    CHECK_FALSE(canConnect(st, plNode(4), plNode(3), InputPort::Main));      // ciclo
    CHECK_FALSE(canConnect(st, plNode(3), plNode(3), InputPort::Main));      // a si mismo
    CHECK_FALSE(canConnect(st, plNode(3), inNode(2), InputPort::Main));      // la entrada no recibe
    CHECK_FALSE(canConnect(st, preNode(2), plNode(3), InputPort::Main));     // el pre no es una salida
    CHECK_FALSE(canConnect(st, inNode(2), plNode(4), InputPort::Sidechain)); // pl4 no tiene bus de sidechain
    CHECK(canConnect(st, inNode(2), plNode(3), InputPort::Sidechain));       // pl3 si
    CHECK_FALSE(canConnect(st, inNode(2), trimNode(2), InputPort::Main));    // el trim lo conecta el motor
    CHECK_FALSE(canConnect(st, inNode(2), makeNodeId(NodeSpace::Plugin, 99), InputPort::Main)); // no existe
}

TEST_CASE("ChainLogic: nodos del lienzo a extremos de routing", "[chain][logic]")
{
    auto s = makeSession();
    s.channels[1].nodes = {HostNodeModel{makeNodeId(NodeSpace::Host, 4), HostNodeKind::Sum}};
    s.channels[1].routing = {link(epIn(), epPlugin(3)), link(epOther(1), epPlugin(3), InputPort::Sidechain),
                             link(epPlugin(3), epNode(4)), link(epNode(4), epPlugin(4)), link(epPlugin(4), epPre())};
    s.channels[0].sends = {SendModel{makeNodeId(NodeSpace::Host, 9), ChannelId{}, pl(3), false, 0.0f, false}};
    const auto st = buildChainState(s, ch(2));
    CHECK(endpointOf(st, inNode(2)) == Endpoint{EndpointKind::In, 0});
    CHECK(endpointOf(st, inNode(1)) == Endpoint{EndpointKind::OtherIn, 1});
    CHECK(endpointOf(st, plNode(3)) == Endpoint{EndpointKind::Plugin, 3});
    CHECK(endpointOf(st, makeNodeId(NodeSpace::Host, 4)) == Endpoint{EndpointKind::Node, 4});
    CHECK(endpointOf(st, preNode(2)) == Endpoint{EndpointKind::Pre, 0});
    CHECK_FALSE(endpointOf(st, outNode(2)).has_value());
    CHECK_FALSE(endpointOf(st, makeNodeId(NodeSpace::Plugin, 77)).has_value());
    int sidechainEdges = 0;
    for (const auto& e : st.edges)
        if (e.port == InputPort::Sidechain)
        {
            ++sidechainEdges;
            const auto eps = endpointsOf(st, e);
            REQUIRE(eps.has_value());
            CHECK(eps->from == Endpoint{EndpointKind::OtherIn, 1});
            CHECK(eps->to == Endpoint{EndpointKind::Plugin, 3});
            CHECK(eps->port == InputPort::Sidechain);
        }
    CHECK(sidechainEdges == 1);
    for (const auto& e : st.edges)
        if (e.fixed && e.to == trimNode(2))
            CHECK(endpointsOf(st, e)->to == Endpoint{EndpointKind::Trim, 0});
}

TEST_CASE("ChainLogic: menu del nodo, con el bypass operativo en SHOW", "[chain][logic]")
{
    ChainNodeView plugin;
    plugin.kind = ChainNodeKind::Plugin;
    const auto open = nodeMenuEntries(plugin, false);
    REQUIRE(open.size() == 5); // bypass, rama en paralelo, plugin detrás, separador, quitar (WS-203: sin «suma»)
    CHECK(open[0].id == "bypass");
    CHECK(open[0].text == "Bypass");
    CHECK_FALSE(open[0].dimmed);
    CHECK(open[1].id == "parallel-with");
    CHECK(open[1].text == "+ Rama en paralelo");
    CHECK(open[2].id == "plugin-after");
    CHECK(open[2].text == "+ Plugin detr\xC3\xA1s");
    CHECK(open[3].separator);
    CHECK(open[4].id == "remove-plugin");
    for (const auto& e : open)
        CHECK(e.id != "sum-after");
    plugin.bypass = true;
    CHECK(nodeMenuEntries(plugin, false)[0].text == "Quitar bypass");

    const auto locked = nodeMenuEntries(plugin, true);
    CHECK_FALSE(locked[0].dimmed); // el bypass es un control continuo
    CHECK(locked[1].dimmed);       // WS-203 (CA6): las dos entradas nuevas se atenúan con SHOW
    CHECK(locked[1].text.find("(bloqueado)") != std::string::npos);
    CHECK(locked[2].dimmed);
    CHECK(locked[2].text.find("(bloqueado)") != std::string::npos);
    CHECK(locked[4].dimmed);

    ChainNodeView n;
    n.kind = ChainNodeKind::Sum;
    // WS-203: la unión se deshace sola al quitar una rama; con dos o más entradas no se ofrece quitarla.
    CHECK(nodeMenuEntries(n, false).back().id == "remove-sum");
    CHECK(nodeMenuEntries(n, false).back().text == "Quitar uni\xC3\xB3n");
    n.inputs = 1;
    CHECK(nodeMenuEntries(n, false).back().id == "remove-sum");
    n.inputs = 2;
    for (const auto& e : nodeMenuEntries(n, false))
        CHECK(e.id != "remove-sum");
    CHECK(nodeMenuEntries(n, false).front().id == "plugin-after");
    n.kind = ChainNodeKind::Send;
    CHECK(nodeMenuEntries(n, false).front().id == "remove-send");
    // WS-163 (b): el fin de canal y el fader no tienen menú (antes «send-pre» y «send-post»): los envíos se crean en la
    // columna «Salida y envíos».
    n.kind = ChainNodeKind::Pre;
    CHECK(nodeMenuEntries(n, false).empty());
    n.kind = ChainNodeKind::Trim;
    CHECK(nodeMenuEntries(n, false).empty());
    n.kind = ChainNodeKind::Output;
    CHECK(nodeMenuEntries(n, false).empty());
    CHECK_FALSE(hasNodeMenu(ChainNodeKind::Output));
    CHECK(hasNodeMenu(ChainNodeKind::Plugin));
}

TEST_CASE("ChainLogic: textos de la banda y del panel", "[chain][logic]")
{
    const auto st = parallelState();
    CHECK(chainTitle(st) ==
          "2 \xC2\xB7 Bajo"); // WS-142 (2026-11-11): formato de la pestaña del panel; sin «Canal», «ch» ni «grafo:»
    CHECK(chainDiagnosticTitle(st) == "ch2 \xC2\xB7 Bajo \xC2\xB7 forma: ramas en paralelo");
    CHECK(chainShapeNote(st) == "Este canal tiene ramas en paralelo: en el Rack se ve resumido y se edita aqu\xC3\xAD");
    const auto lin = buildChainState(makeSession(), ch(1));
    CHECK(chainTitle(lin) == "1 \xC2\xB7 Voz");
    CHECK(chainDiagnosticTitle(lin) == "ch1 \xC2\xB7 Voz");
    CHECK(chainShapeNote(lin).empty());
    CHECK(chainTitle(buildChainState(makeSession(), ch(3))) == "3 \xC2\xB7 Bus FX");
    CHECK(chainDiagnosticTitle(buildChainState(makeSession(), ch(3))) == "Bus ch3 \xC2\xB7 Bus FX");
    CHECK(gainText(0.0f) == "+0,0 dB");
    CHECK(gainText(-6.5f) == "\xe2\x88\x92"
                             "6,5 dB");
    CHECK(latencyEstimateText(1.26f) == "1,3 ms (estimada)");
    CHECK(routeLatencyText(lin, NodeId{}).rfind("Latencia del canal: ", 0) == 0);
    CHECK(routeLatencyText(lin, plNode(2)).rfind("Ruta hasta Comp voz: ", 0) == 0);
    CHECK(tapText(true) == "pre-fader");
    CHECK(tapText(false) == "post-fader");
    CHECK(kindText(ChainNodeKind::Plugin) == "PLUGIN");
}

TEST_CASE("ChainLogic: la curva de un cable", "[chain][logic]")
{
    const auto c = edgeCurve({0, 0}, {200, 100});
    CHECK(bezierAt(c, 0.0) == IPoint{0, 0});
    CHECK(bezierAt(c, 1.0) == IPoint{200, 100});
    const auto mid = bezierAt(c, 0.5);
    CHECK(mid.x == 100);
    CHECK(mid.y == 50);
    CHECK(distanceToCurve(c, mid) < 1.0);
    CHECK(distanceToCurve(c, {100, 200}) > 100.0);
    CHECK(c.c1.y == c.p0.y); // sale horizontal
    CHECK(c.c2.y == c.p3.y); // llega horizontal
}

// ---- WS-044 (b) -----------------------------------------------------------------------------------------------------

TEST_CASE("ChainLogic b: ajustar a pantalla elige el mayor zoom que cabe y pasa a vista general si no",
          "[chain][logic][b]")
{
    const auto st = parallelState();
    for (const auto d : {Density::Normal, Density::Touch})
    {
        const auto base = computeChainGeometry(st, d, kZoomLevels[0]);
        const auto top = computeChainGeometry(st, d, kZoomLevels[2]);

        // Una ventana enorme: el ultimo nivel, y cabe.
        const auto roomy = fitZoom(st, d, top.width + 10, top.height + 10);
        CHECK(roomy.level == 2);
        CHECK(roomy.zoom == kZoomLevels[2]);
        CHECK(roomy.fits);
        CHECK_FALSE(roomy.overview);

        // Justo lo que mide a 100 %: ese nivel, sin vista general.
        const auto tight = fitZoom(st, d, base.width, base.height);
        CHECK(tight.fits);
        CHECK_FALSE(tight.overview);
        CHECK(tight.zoom >= 1.0);

        // Un pixel menos de ancho: ya no cabe a 100 % y pasa a vista general con un zoom que si cabe.
        const auto narrow = fitZoom(st, d, base.width - 1, base.height + 500);
        CHECK(narrow.overview);
        CHECK(narrow.fits);
        CHECK(narrow.level == 0);
        CHECK(narrow.zoom < 1.0);
        CHECK(narrow.zoom >= kMinOverviewZoom);
        const auto g = computeChainGeometry(st, d, narrow.zoom);
        CHECK(g.width <= base.width - 1);
        CHECK(g.height <= base.height + 500);

        // Ni al minimo cabe: se queda en el minimo y lo dice.
        const auto tiny = fitZoom(st, d, 100, 100);
        CHECK(tiny.overview);
        CHECK_FALSE(tiny.fits);
        CHECK(tiny.zoom == kMinOverviewZoom);
    }
}

TEST_CASE("ChainLogic b: ajustar crece de forma monotona con el espacio y nunca pasa del zoom maximo",
          "[chain][logic][b]")
{
    const auto st = parallelState();
    double last = 0.0;
    for (int w = 200; w <= 3000; w += 50)
    {
        const auto fit = fitZoom(st, Density::Normal, w, 3000);
        CHECK(fit.zoom >= last);
        CHECK(fit.zoom <= kZoomLevels[2]);
        last = fit.zoom;
    }
    CHECK(last == kZoomLevels[2]);
}

TEST_CASE("ChainLogic b: la geometria a vista general encoge el lienzo y deja los nodos tocables", "[chain][logic][b]")
{
    const auto st = parallelState();
    const auto full = computeChainGeometry(st, Density::Normal, 1.0);
    const auto small = computeChainGeometry(st, Density::Normal, 0.5);
    CHECK(small.width < full.width);
    CHECK(small.height < full.height);
    CHECK(small.zoom == 0.5);
    // Por debajo del minimo se recorta.
    CHECK(computeChainGeometry(st, Density::Normal, 0.01).zoom == kMinOverviewZoom);
    // El cuerpo de cada nodo sigue midiendo mas que un dedo de ancho a 0,5 (el ancho base es de 5 objetivos).
    for (const auto& b : small.boxes)
        CHECK(b.rect.w >= controlHeight(Density::Normal));
    // Y no hay dos nodos solapados.
    for (std::size_t i = 0; i < small.boxes.size(); ++i)
        for (std::size_t j = i + 1; j < small.boxes.size(); ++j)
            CHECK_FALSE(overlaps(small.boxes[i].rect, small.boxes[j].rect));
}

TEST_CASE("ChainLogic b: la latencia por ruta que el motor no da no se ensena", "[chain][logic][b]")
{
    auto st = buildChainState(makeSession(), ch(1));
    st.pathLatencyKnown = false;
    st.totalLatencyMs = 0.0f;
    for (auto& n : st.nodes)
    {
        n.latencySamples = 0;
        n.latencyMs = 0.0f;
    }
    CHECK(routeLatencyText(st, NodeId{}) == "Latencia del canal: sin dato del motor");
    CHECK(routeLatencyText(st, plNode(2)) == "Latencia por ruta: sin dato del motor");

    // Lo que el motor si informa se enseña como del motor, no como estimado.
    st.totalLatencyMs = 1.5f;
    CHECK(routeLatencyText(st, NodeId{}) == "Latencia del canal: 1,5 ms (motor)");
    for (auto& n : st.nodes)
        if (n.id == plNode(2))
        {
            n.latencySamples = 96;
            n.latencyMs = 2.0f;
        }
    CHECK(routeLatencyText(st, plNode(2)) == "Latencia de Comp voz: 2,0 ms (motor)");
    CHECK(routeLatencyText(st, preNode(1)) == "Latencia por ruta: sin dato del motor");
    CHECK(latencyReportedText(0.04f) == "0,0 ms (motor)");

    // Con la ruta conocida (el mock) sigue diciendo "estimada".
    st.pathLatencyKnown = true;
    CHECK(routeLatencyText(st, plNode(2)).find("(estimada)") != std::string::npos);
}

TEST_CASE("ChainLogic b: el titulo y las etiquetas usan el id de sesion, no la posicion", "[chain][logic][b]")
{
    auto s = makeSession();
    s.channels[1].id = ch(6); // Bajo: posicion 2, id 6
    s.nextId.ch = 7;
    const auto st = buildChainState(s, ch(6));
    REQUIRE(st.valid);
    CHECK(st.position == 2);
    CHECK(chainDiagnosticTitle(st) == "ch6 \xC2\xB7 Bajo"); // el id de sesion queda en el informe de diagnostico
    CHECK(chainTitle(st) == "2 \xC2\xB7 Bajo");
    // El envio a sidechain nombra al canal dueno del plugin destino por su id.
    s.channels[0].sends = {SendModel{makeNodeId(NodeSpace::Host, 1), ChannelId{}, pl(3), true, 0.0f, false}};
    s.nextId.nd = 2;
    const auto origin = buildChainState(s, ch(1));
    REQUIRE(origin.sends.size() == 1);
    CHECK(origin.sends.front().destination == "Key de Comp bajo \xC2\xB7 2 Bajo");
    // Y el plugin destino lleva la insignia con el id del canal de origen.
    const auto dest = buildChainState(s, ch(6));
    const auto* node = dest.findNode(plNode(3));
    REQUIRE(node != nullptr);
    CHECK(node->badge == "KEY \xE2\x86\x90 1 Voz");
}

TEST_CASE("ChainLogic b: cambiar la toma de un envio esta bloqueado por SHOW y el nivel no", "[chain][logic][b]")
{
    CHECK(isLockedByShowMode(RackCommand::SetSendPre));
    CHECK_FALSE(isLockedByShowMode(RackCommand::SetSendLevel));
}
