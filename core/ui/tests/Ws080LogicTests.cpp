// WS-080: Cadena v2, lógica pura (sin JUCE): identidad de los nodos, zonas internas, estado en palabras, enriquecido
// con el catálogo, zonas de agarre de los puertos y pellizco. Nombres de TEST_CASE sólo ASCII.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/rack/ChainLogic.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <limits>

using namespace chain_test;

namespace
{
ChainState stateOf(const SessionModel& session, ChannelId channel)
{
    auto st = buildChainState(session, channel);
    REQUIRE(st.valid);
    return st;
}

bool intersects(const IRect& a, const IRect& b)
{
    return !a.empty() && !b.empty() && a.x < b.right() && b.x < a.right() && a.y < b.bottom() && b.y < a.bottom();
}

bool inside(const IRect& inner, const IRect& outer)
{
    return inner.x >= outer.x && inner.y >= outer.y && inner.right() <= outer.right() &&
           inner.bottom() <= outer.bottom();
}

/// Una sesión con un plugin sin binario, otro en bypass, un envío a un bus de color y una key entre canales.
SessionModel richSession()
{
    auto s = makeSession();
    s.channels[2].color = "#F59E42"; // Bus FX
    s.channels[0].color = "#4C8DFF";
    s.plugins[0].ref.format = PluginFormatId::Clap;
    s.plugins[0].ref.vendor = "Acme";
    s.plugins[1].missing = true;
    s.plugins[1].bypass = true;
    return s;
}
} // namespace

TEST_CASE("ws080 logic: cada tipo de nodo tiene su visual y solo el plugin no es utilidad", "[ws080][logic]")
{
    using K = ChainNodeKind;
    CHECK_FALSE(nodeVisual(K::Plugin).utility);
    for (const auto kind : {K::Input, K::External, K::Sum, K::Send, K::Pre, K::Trim, K::Output})
        CHECK(nodeVisual(kind).utility);
    CHECK(nodeVisual(K::Send).icon == Icon::Send);
    CHECK(nodeVisual(K::External).icon == Icon::Send);
    CHECK(nodeVisual(K::Sum).icon == Icon::Sum);
    CHECK(nodeVisual(K::Pre).icon == Icon::Io); // WS-163 (a): antes Icon::Sum; el fin de canal lleva el icono de E/S
    CHECK(nodeVisual(K::Trim).icon == Icon::GenericUi);
    CHECK(nodeVisual(K::Input).icon == Icon::Io);
    CHECK(nodeVisual(K::Output).icon == Icon::Io);
}

TEST_CASE(
    "ws080 logic: las zonas internas del nodo caben, no pisan los puertos ni el boton y el medidor es solo del plugin",
    "[ws080][logic]")
{
    const auto st = stateOf(richSession(), ch(1));
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const auto geometry = computeChainGeometry(st, density, 1.0);
        REQUIRE_FALSE(geometry.boxes.empty());
        for (const auto& box : geometry.boxes)
        {
            const auto parts = nodeParts(box, false);
            INFO("nodo " << box.id.value << " densidad " << static_cast<int>(density));
            for (const auto& part : {parts.identity, parts.title, parts.meta, parts.status})
            {
                if (part.empty()) // WS-204: el módulo con celda «KEY» no lleva miniatura ni línea de estado
                {
                    CHECK_FALSE(parts.key.empty());
                    continue;
                }
                CHECK(inside(part, box.rect));
                CHECK_FALSE(intersects(part, box.outZone));
                CHECK_FALSE(intersects(part, box.inMainZone));
                CHECK_FALSE(intersects(part, box.inKeyZone));
                CHECK_FALSE(intersects(part, box.menuButton));
            }
            CHECK(parts.meter.empty() == (box.kind != ChainNodeKind::Plugin));
            if (!parts.meter.empty())
            {
                CHECK(inside(parts.meter, box.rect));
                CHECK_FALSE(intersects(parts.meter, parts.status));
                CHECK_FALSE(intersects(parts.meter, parts.meta));
                CHECK(parts.meter.h >= 3);
            }
            // WS-180 (d): la identidad del plugin es la miniatura de trazo (más ancha que alta: caja de la maqueta, 100
            // x 50); la de los demás nodos, el símbolo del tipo en la banda, cuadrado. Ninguna baja de 12 px.
            if (!parts.key.empty()) // WS-204: sin miniatura; la celda «KEY» ocupa su sitio
                CHECK(parts.identity.empty());
            else
            {
                if (box.kind == ChainNodeKind::Plugin)
                    CHECK(parts.identity.w >= parts.identity.h);
                else
                    CHECK(parts.identity.w == parts.identity.h);
                CHECK(parts.identity.w >= 12);
                CHECK(parts.identity.h >= 12);
            }
        }
    }
}

TEST_CASE("ws080 logic: la vista general quita caja, estado y medidor y deja titulo y una linea", "[ws080][logic]")
{
    const auto st = stateOf(richSession(), ch(1));
    const auto geometry = computeChainGeometry(st, Density::Normal, 0.5);
    for (const auto& box : geometry.boxes)
    {
        const auto parts = nodeParts(box, true);
        CHECK(parts.identity.empty());
        CHECK(parts.status.empty());
        CHECK(parts.meter.empty());
        CHECK_FALSE(parts.title.empty());
        CHECK_FALSE(parts.meta.empty());
        CHECK(inside(parts.title, box.rect));
        CHECK(inside(parts.meta, box.rect));
    }
}

TEST_CASE("ws080 logic: las zonas de agarre de los puertos miden 44 en Normal y 56 en Tactil y no se pisan",
          "[ws080][logic]")
{
    auto session = makeSession();
    makeParallel(session.channels[1]);
    const auto st = stateOf(session, ch(2));
    for (const auto& [density, target] : {std::pair{Density::Normal, 44}, std::pair{Density::Touch, 56}})
    {
        const auto geometry = computeChainGeometry(st, density, 1.0);
        for (const auto& box : geometry.boxes)
        {
            for (const auto& zone : {box.outZone, box.inMainZone, box.inKeyZone, box.menuButton})
            {
                if (zone.empty())
                    continue;
                INFO("nodo " << box.id.value << " zona " << zone.x << "," << zone.y);
                CHECK(zone.w >= target);
                CHECK(zone.h >= target);
            }
        }
        // Ninguna zona de agarre se solapa con la de otro puerto (ni de otro nodo).
        std::vector<IRect> zones;
        for (const auto& box : geometry.boxes)
            for (const auto& zone : {box.outZone, box.inMainZone, box.inKeyZone, box.menuButton})
                if (!zone.empty())
                    zones.push_back(zone);
        for (std::size_t i = 0; i < zones.size(); ++i)
            for (std::size_t j = i + 1; j < zones.size(); ++j)
                CHECK_FALSE(intersects(zones[i], zones[j]));
    }
}

TEST_CASE("ws080 logic: tocar cualquier punto de la zona de agarre acierta el puerto aunque el dibujo sea pequeno",
          "[ws080][logic]")
{
    auto session = makeSession();
    makeParallel(session.channels[1]);
    const auto st = stateOf(session, ch(2));
    const auto geometry = computeChainGeometry(st, Density::Touch, 1.0);
    const auto* box = geometry.find(plNode(3));
    REQUIRE(box != nullptr);
    REQUIRE_FALSE(box->outZone.empty());
    // Las cuatro esquinas de la zona de salida (un dedo gordo lejos del punto dibujado).
    for (const auto& p : {IPoint{box->outZone.x, box->outZone.y}, IPoint{box->outZone.right() - 1, box->outZone.y},
                          IPoint{box->outZone.x, box->outZone.bottom() - 1},
                          IPoint{box->outZone.right() - 1, box->outZone.bottom() - 1}})
    {
        const auto hit = hitTest(st, geometry, p, 28);
        CHECK(hit.kind == HitKind::OutPort);
        CHECK(hit.node == plNode(3));
    }
    // Y la entrada key del plugin con bus de sidechain.
    REQUIRE_FALSE(box->inKeyZone.empty());
    const auto key = hitTest(st, geometry, {box->inKeyZone.x + 2, box->inKeyZone.bottom() - 2}, 28);
    CHECK(key.kind == HitKind::InPortKey);
    CHECK(key.node == plNode(3));
}

TEST_CASE("ws080 logic: el nodo mide 6 x ctl de ancho y 2 x ctl de alto", "[ws080][logic]")
{
    const auto st = stateOf(makeSession(), ch(1));
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const int ctl = controlHeight(density);
        const auto geometry = computeChainGeometry(st, density, 1.0);
        for (const auto& box : geometry.boxes)
        {
            // WS-163 (a): antes todas las cajas medían 6 x ctl x 2 x ctl. Ahora la unión ⊕ mide 2 x ctl x ctl (un
            // punto) y el fin de canal (Pre) 5 x ctl; el resto, como antes.
            if (box.kind == ChainNodeKind::Sum)
            {
                CHECK(box.rect.w == 2 * ctl);
                CHECK(box.rect.h == ctl);
            }
            else
            {
                CHECK(box.rect.w == (box.kind == ChainNodeKind::Pre ? 5 * ctl : 6 * ctl));
                CHECK(box.rect.h == 2 * ctl);
            }
        }
    }
}

TEST_CASE("ws080 logic: el estado del nodo va en palabras con la prioridad de falta, bypass y key", "[ws080][logic]")
{
    auto session = richSession();
    const auto st = stateOf(session, ch(1));
    const auto* eq = st.findNode(plNode(1));
    const auto* comp = st.findNode(plNode(2));
    REQUIRE(eq != nullptr);
    REQUIRE(comp != nullptr);

    const auto eqStatus = nodeStatus(st, *eq);
    CHECK(eqStatus.chip == NodeChip::None); // WS-200: «admite key» no es «tiene key»: sin chip «SC»
    CHECK(eqStatus.text.empty());

    const auto compStatus = nodeStatus(st, *comp); // sin binario y en bypass: las dos palabras, la falta manda
    CHECK(compStatus.chip == NodeChip::Missing);
    CHECK(compStatus.text.find("FALTA") != std::string::npos);
    CHECK(compStatus.text.find("BYPASS") != std::string::npos);
    CHECK(compStatus.text.find("FALTA") < compStatus.text.find("BYPASS"));

    // Una key de otro canal: la insignia del plugin pasa a ser el estado.
    ChainNodeView keyed = *eq;
    keyed.badge = "SC <- ch1";
    const auto keyedStatus = nodeStatus(st, keyed);
    CHECK(keyedStatus.chip == NodeChip::SidechainIn);
    CHECK(keyedStatus.text == "SC <- ch1");

    // Sin bus de sidechain y sin nada: no hay estado.
    ChainNodeView plain = *eq;
    plain.sidechainable = false;
    CHECK(nodeStatus(st, plain).chip == NodeChip::None);
    CHECK(nodeStatus(st, plain).text.empty());

    // Un envio silenciado dice MUTE.
    auto sent = makeSession();
    sent.channels[0].sends = {SendModel{makeNodeId(NodeSpace::Host, 1), ch(3), PluginId{}, false, 0.0f, true}};
    const auto withSend = buildChainState(sent, ch(1));
    REQUIRE(withSend.valid);
    REQUIRE(withSend.sends.size() == 1);
    const auto* sendNode = withSend.findNode(withSend.sends.front().id);
    REQUIRE(sendNode != nullptr);
    CHECK(nodeStatus(withSend, *sendNode).chip == NodeChip::SendMute);
    CHECK(nodeStatus(withSend, *sendNode).text == "MUTE");
}

TEST_CASE("ws080 logic: la meta del plugin lleva formato y latencia, y la ruta solo si la da el motor",
          "[ws080][logic]")
{
    auto st = stateOf(richSession(), ch(1));
    ChainNodeView* eq = nullptr;
    for (auto& node : st.nodes)
        if (node.id == plNode(1))
            eq = &node;
    REQUIRE(eq != nullptr);
    eq->latencyMs = 1.25f;
    eq->pathLatencyMs = 2.5f;
    CHECK(eq->format == "CLAP");
    CHECK(nodeMetaText(st, *eq) == "CLAP \xC2\xB7 1,3 ms");

    st.latencyFromEngine = true;
    st.pathLatencyKnown = true;
    CHECK(nodeMetaText(st, *eq) == "CLAP \xC2\xB7 1,3 ms \xC2\xB7 ruta 2,5 ms");

    st.pathLatencyKnown = false; // el motor aun no publica la ruta: no se inventa
    CHECK(nodeMetaText(st, *eq).find("ruta") == std::string::npos);

    eq->format.clear();
    CHECK(nodeMetaText(st, *eq).rfind("PLUGIN", 0) == 0);

    const auto* trim = st.findNode(trimNode(1));
    REQUIRE(trim != nullptr);
    CHECK(nodeMetaText(st, *trim) == "FADER");
}

TEST_CASE("ws080 logic: buildChainState rellena formato, fabricante, familia y el color del canal de un envio",
          "[ws080][logic]")
{
    auto session = richSession();
    session.channels[0].sends = {SendModel{makeNodeId(NodeSpace::Host, 1), ch(3), PluginId{}, false, 0.0f, false}};
    const auto st = stateOf(session, ch(1));

    const auto* eq = st.findNode(plNode(1));
    REQUIRE(eq != nullptr);
    CHECK(eq->format == "CLAP");
    CHECK(eq->vendor == "Acme");
    CHECK(eq->family == PluginFamily::EqFilter); // "EQ voz": por el nombre cuando no hay catalogo
    CHECK(st.findNode(plNode(2))->family == PluginFamily::Dynamics);

    bool sawSend = false;
    for (const auto& node : st.nodes)
        if (node.kind == ChainNodeKind::Send)
        {
            sawSend = true;
            CHECK(node.accentArgb == 0xFFF59E42u); // el color del Bus FX
        }
    CHECK(sawSend);
}

TEST_CASE("ws080 logic: enrichChainNodes toma la familia del catalogo y la revision de la miniatura del slot",
          "[ws080][logic]")
{
    auto st = stateOf(makeSession(), ch(1));
    ChannelView channel;
    channel.id = ch(1);
    SlotView slot;
    slot.id = pl(1);
    slot.format = "VST3";
    slot.uid = "uid-eq";
    slot.vendor = "Acme";
    slot.thumbnail = {7, 128, 96, true};
    channel.slots = {slot};

    PluginDescription desc;
    desc.ref.format = PluginFormatId::Vst3;
    desc.ref.uid = "uid-eq";
    desc.ref.name = "EQ voz";
    desc.category = "Fx|Reverb"; // la categoria manda sobre el nombre
    const std::vector<PluginDescription> catalog{desc};

    enrichChainNodes(st, catalog, &channel);
    const auto* eq = st.findNode(plNode(1));
    REQUIRE(eq != nullptr);
    CHECK(eq->family == PluginFamily::Reverb);
    CHECK(eq->thumbnailRevision == 7);
    CHECK(eq->vendor == "Acme");
    CHECK(st.findNode(plNode(2))->thumbnailRevision == 0); // el otro plugin no tiene slot

    // Sin canal no cambia nada.
    auto untouched = stateOf(makeSession(), ch(1));
    const auto copy = untouched;
    enrichChainNodes(untouched, catalog, nullptr);
    CHECK(untouched == copy);
}

TEST_CASE("ws080 logic: el texto de armado nombra el origen y dice que se toque una entrada", "[ws080][logic]")
{
    const auto st = stateOf(makeSession(), ch(1));
    const auto text = armedText(st, plNode(2));
    CHECK(text.find("Comp voz") != std::string::npos);
    CHECK(text.find("toca una entrada") != std::string::npos);
    CHECK(text.find("Esc") != std::string::npos);
    CHECK(armedText(st, NodeId{}).find("toca una entrada") != std::string::npos); // origen desconocido: no revienta
    // La versión de la banda es corta (cabe en la mitad de la banda de herramientas) y no pierde lo esencial.
    const auto bar = armedBarText(st, plNode(2));
    CHECK(bar.find("Comp voz") != std::string::npos);
    CHECK(bar.find("toca una entrada") != std::string::npos);
    CHECK(bar.size() < text.size());
}

TEST_CASE("ws080 logic: pellizco hacia fuera sube, hacia dentro baja y cada paso consume el acumulado",
          "[ws080][logic]")
{
    double acc = 1.0;
    int steps = 0;
    for (int i = 0; i < 4; ++i) // cuatro eventos de +8 %: 1,36 > 1,25 en el cuarto o antes
        steps += pinchSteps(acc, 1.08);
    CHECK(steps == 1);
    CHECK(acc < kPinchStep);

    acc = 1.0;
    steps = 0;
    for (int i = 0; i < 4; ++i)
        steps += pinchSteps(acc, 0.92);
    CHECK(steps == -1);

    acc = 1.0;
    CHECK(pinchSteps(acc, 0.0) == 0);
    CHECK(pinchSteps(acc, -3.0) == 0);
    CHECK(pinchSteps(acc, std::numeric_limits<double>::infinity()) == 0);
    CHECK(pinchSteps(acc, std::numeric_limits<double>::quiet_NaN()) == 0);
    CHECK(acc == Catch::Approx(1.0));
}
