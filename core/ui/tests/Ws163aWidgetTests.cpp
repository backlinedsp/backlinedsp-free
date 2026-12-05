// WS-163 (a): el lienzo de la Consola y la Entrada editable, sobre el Rack completo con MockEngine (widgets JUCE sin
// ventana: nada en el escritorio, ninguna entrada simulada, ningún dispositivo). Cubre lo que se ve (una fila para un
// canal lineal, el ⊕ del fin de canal con «2 ramas», nada cortado ni solapado con la fuente real), el selector
// «Ent 2 ▾» (elegir, aviso al cambiar el ancho, SHOW, bus), los estados del plugin, el panel interino del fin de canal,
// la ayuda enlazada y los objetivos táctiles. Nombres de TEST_CASE sólo ASCII; etiqueta [ws163a].

#include "ChainTestSupport.h"
#include "SliderTestSupport.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/PluginCard.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/ChainNodeHelp.h"
#include "backlinedsp/ui/rack/ChannelsLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <functional>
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

using K = ChainNodeKind;

int countKind(const ChainState& st, K kind)
{
    return static_cast<int>(
        std::count_if(st.nodes.begin(), st.nodes.end(), [kind](const ChainNodeView& n) { return n.kind == kind; }));
}

/// «Voz» (canal 1, lineal, 2 plugins), «Bajo» (canal 2 en dos ramas), «Bus FX» (3) y «Guitarra» (4, sin plugins).
SessionModel branchedSession()
{
    auto s = makeSession();
    makeParallel(s.channels[1]);
    return s;
}

struct Rig
{
    explicit Rig(Density d = Density::Normal, ChannelId channel = ch(1), SessionModel session = branchedSession(),
                 int width = 0, int height = 0)
    {
        engine = std::make_unique<MockEngine>(std::move(session), EditionLimits::unlimited());
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setSize(width > 0 ? width : (d == Density::Touch ? 1280 : 1366),
                      height > 0 ? height : (d == Density::Touch ? 800 : 768));
        rack->showMode(Mode::Chain);
        chain = rack->chainView();
        REQUIRE(chain != nullptr);
        chain->setChannel(channel);
        // Se espía lo que la vista cuenta al usuario, reenviándolo igualmente.
        const auto forwardResult = chain->onResult;
        chain->onResult = [this, forwardResult](CommandResult r, const juce::String& text)
        {
            results.push_back(r);
            if (text.isNotEmpty())
                ++okNotices;
            if (forwardResult)
                forwardResult(r, text);
        };
        const auto forwardStatus = chain->onStatus;
        chain->onStatus = [this, forwardStatus](const juce::String& text, NoticeClass cls)
        {
            statuses.push_back(text.toStdString());
            if (forwardStatus)
                forwardStatus(text, cls);
        };
    }

    ModulePatchCell* patchCell(ChannelId channel = ch(1)) const
    {
        return chain->canvas().patchCellFor(inNode(channel.value));
    }
    std::vector<int> input(ChannelId channel) const
    {
        for (const auto& c : engine->state().channels)
            if (c.id == channel)
                return c.in;
        return {};
    }
    /// Id de la opción del selector cuyos canales físicos son `ports`.
    std::string optionId(ChannelId channel, const std::vector<int>& ports) const
    {
        const auto* view = viewOf(engine->state(), channel);
        REQUIRE(view != nullptr);
        const auto options = patchOptions(engine->state(), *view, true);
        for (std::size_t i = 0; i < options.size(); ++i)
            if (options[i].ports == ports)
                return "patch:" + std::to_string(i);
        FAIL("no hay una opcion de entrada con esos puertos");
        return {};
    }
    /// Avisos que ha recibido el usuario: textos de estado, textos de «hecho» y resultados que no son Ok.
    int notices() const
    {
        int failed = 0;
        for (const auto r : results)
            failed += r == CommandResult::Ok || r == CommandResult::NoChange ? 0 : 1;
        return static_cast<int>(statuses.size()) + okNotices + failed;
    }

    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
    ChainView* chain = nullptr;
    std::vector<CommandResult> results;
    std::vector<std::string> statuses;
    int okNotices = 0;
};

std::string helpText(const char* id)
{
    const auto* entry = help::find(id);
    REQUIRE(entry != nullptr);
    return std::string(entry->text);
}

int textWidth(const juce::Font& font, const std::string& text)
{
    return juce::GlyphArrangement::getStringWidthInt(font, juce::String::fromUTF8(text.c_str()));
}

bool overlaps(const IRect& a, const IRect& b)
{
    return a.x < b.right() && b.x < a.right() && a.y < b.bottom() && b.y < a.bottom();
}
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws163a widget: a linear channel is one row Input, plugins and Fader end, and the canvas drops the "
                 "Fader, Output and send blocks",
                 "[ws163a][widget][chain]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        INFO(static_cast<int>(density));
        Rig r(density, ch(1));
        REQUIRE(r.engine->addSend(ch(1), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
        r.chain->refresh();
        const auto& st = r.chain->state();
        REQUIRE(st.sends.size() == 1);      // el envío existe...
        CHECK(countKind(st, K::Send) == 0); // ... y ya no es un bloque del lienzo
        CHECK(countKind(st, K::Trim) == 0);
        CHECK(countKind(st, K::Output) == 0);
        REQUIRE(countKind(st, K::Input) == 1);
        REQUIRE(countKind(st, K::Plugin) == 2);
        REQUIRE(countKind(st, K::Pre) == 1);
        CHECK(st.nodes.size() == 4);
        const auto& g = r.chain->geometry();
        REQUIRE(g.boxes.size() == 4);
        // Una fila: todas las cajas en la misma y.
        for (const auto& b : g.boxes)
            CHECK(b.rect.y == g.boxes.front().rect.y);
        const auto* end = g.find(preNode(1));
        REQUIRE(end != nullptr);
        CHECK(end->rect.w == 5 * controlHeight(density));
        const auto* node = st.findNode(preNode(1));
        REQUIRE(node != nullptr);
        CHECK(node->label == "Fader \xE2\x96\xB8");
        // El fin de canal está a la derecha de todo.
        for (const auto& b : g.boxes)
            CHECK(b.rect.x <= end->rect.x);
        // Cota real por densidad: el lienzo de una fila lineal mide 1298 px en Normal y 1652 en Táctil.
        CHECK(g.width == (density == Density::Normal ? 1298 : 1652));
        if (density == Density::Normal)
            CHECK(g.width <= r.rack->getWidth()); // cabe en 1366 sin desplazarse
        else
            CHECK(g.width > r.rack->getWidth()); // Táctil a 1280: no cabe; se comprueba el desplazamiento aparte
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163a widget: in Touch at 1366x768 the linear canvas is wider than the view and scrolls until the "
                 "whole end of channel is visible",
                 "[ws163a][widget][chain][touch]")
{
    Rig r(Density::Touch, ch(1), branchedSession(), 1366, 768);
    auto& canvas = r.chain->canvas();
    REQUIRE(r.chain->geometry().width == 1652);
    REQUIRE(r.chain->geometry().width > 1366); // no cabe: hay que desplazar
    const auto* end = r.chain->geometry().find(preNode(1));
    REQUIRE(end != nullptr);
    const juce::Rectangle<int> endRect(end->rect.x, end->rect.y, end->rect.w, end->rect.h);
    const auto viewBounds = r.chain->getLocalBounds();
    // Sin desplazar, el fin de canal NO está entero en la vista.
    r.chain->scrollTo(0, 0);
    CHECK(r.rack->getLocalArea(&canvas, endRect).getRight() > viewBounds.getRight());
    // Desplazado hasta el final, queda entero dentro de la vista.
    r.chain->scrollTo(canvas.contentWidth(), 0);
    const auto inRack = r.rack->getLocalArea(&canvas, endRect);
    CHECK(inRack.getRight() <= viewBounds.getRight());
    // WS-163 (b): y la columna «Salida y envíos» no lo tapa (queda a su izquierda).
    REQUIRE(r.chain->column().isVisible());
    CHECK(inRack.getRight() <= r.rack->getLocalArea(r.chain, r.chain->column().getBounds()).getX());
    CHECK(inRack.getX() >= viewBounds.getX());
    CHECK(inRack.getBottom() <= viewBounds.getBottom());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163a widget: two branches show one join with 2 ramas and the PDC, legible and not overlapping "
                 "anything",
                 "[ws163a][widget][chain]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        INFO(static_cast<int>(density));
        Rig r(density, ch(2));
        auto& canvas = r.chain->canvas();
        const auto& st = r.chain->state();
        REQUIRE(countKind(st, K::Plugin) == 2);
        REQUIRE(countKind(st, K::Pre) == 1);
        const auto* end = st.findNode(preNode(2));
        REQUIRE(end != nullptr);
        CHECK(end->inputs == 2);
        CHECK(hasJoin(*end));
        const auto caption = joinCaption(st, *end);
        CHECK(caption == "2 ramas \xC2\xB7 PDC +1,4 ms");
        // El fin de canal dice «2 ramas · PDC +1,4 ms» DENTRO de su caja, en su línea de estado, y no encima (ahí
        // chocaría con la etiqueta «+1,4 ms» del cable): no hay rótulo flotante.
        CHECK(canvas.joinLabelOf(preNode(2)).empty());
        CHECK(nodeStatus(st, *end).text == caption);
        const auto* endBox = r.chain->geometry().find(preNode(2));
        REQUIRE(endBox != nullptr);
        const auto parts = nodeParts(*endBox, false);
        REQUIRE_FALSE(parts.status.empty());
        // La fuente real del rótulo cabe entera en su línea (nada cortado a media palabra) y la línea cabe en la caja.
        const auto font = FontRegistry::instance().consoleFont(ConsoleRole::Caption, density);
        CHECK(textWidth(font, caption) <= parts.status.w);
        CHECK(parts.status.h >= 12); // la línea de estado mide lo que la fuente Caption de 12 px
        CHECK(parts.status.bottom() <= endBox->rect.bottom());
        CHECK(parts.status.y >= parts.meta.bottom());
        // Y la meta con el puerto («Sal 2») sigue entera encima.
        const auto metaFont = FontRegistry::instance().consoleFont(ConsoleRole::Stat, density);
        CHECK(textWidth(metaFont, "Sal 1-2 \xC2\xB7 no disponible") <= parts.meta.w);
        // Los plugins en paralelo están en filas distintas de la misma columna.
        const auto& g = r.chain->geometry();
        const auto* a = g.find(plNode(3));
        const auto* b = g.find(plNode(4));
        REQUIRE((a != nullptr && b != nullptr));
        CHECK(a->rect.x == b->rect.x);
        CHECK(a->rect.y != b->rect.y);
        // Un plugin con un solo cable no lleva ⊕.
        CHECK(canvas.joinLabelOf(plNode(3)).empty());
    }
}

TEST_CASE_METHOD(JuceFixture, "ws163a widget: the join of the engine is a dot with its caption and nothing else",
                 "[ws163a][widget][chain]")
{
    // Un Sum suelto creado por la fuente (el motor lo crea al poner un plugin en paralelo): se dibuja como punto.
    Rig r(Density::Normal, ch(2));
    REQUIRE(r.engine->addSumNode(ch(2)) == CommandResult::Ok);
    r.chain->refresh();
    const ChainNodeView* sum = nullptr;
    for (const auto& n : r.chain->state().nodes)
        if (n.kind == K::Sum)
            sum = &n;
    REQUIRE(sum != nullptr);
    const auto* box = r.chain->geometry().find(sum->id);
    REQUIRE(box != nullptr);
    const int ctl = controlHeight(Density::Normal);
    CHECK(box->rect.w == 2 * ctl);
    CHECK(box->rect.h == ctl);
    CHECK(box->menuButton.empty());
    // Su rótulo («1 rama» sin cables; «2 ramas · PDC…» con ellos) va encima, dentro del lienzo y sin pisar ninguna
    // caja.
    const IRect label = r.chain->canvas().joinLabelOf(sum->id);
    REQUIRE_FALSE(label.empty());
    CHECK(label.x >= 0);
    CHECK(label.y >= 0);
    CHECK(label.right() <= r.chain->canvas().contentWidth());
    for (const auto& b : r.chain->geometry().boxes)
        CHECK_FALSE(overlaps(label, b.rect));
    // La ayuda del modo «?» sobre el punto es la de la unión; sobre el selector, la del selector.
    const IPoint centre{box->rect.x + box->rect.w / 2, box->rect.y + box->rect.h / 2};
    const auto help = r.chain->canvas().helpAt({centre.x, centre.y});
    REQUIRE(help.has_value());
    CHECK(help->text.toStdString().rfind("Uni\xC3\xB3n \xE2\x8A\x95", 0) == 0);
    CHECK(help->text.contains(juce::String::fromUTF8(helpFor(HelpTopic::Sum).shortText.c_str())));
    // Tocar el punto lo selecciona (como cualquier nodo) y su panel ofrece las opciones.
    r.chain->tapCanvas(centre.x, centre.y);
    CHECK(r.chain->selectedNode() == sum->id);
    REQUIRE(r.chain->sidePanelVisible());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163a widget: the join label with the PDC fits whole above the dot with the real font, Normal and "
                 "Touch",
                 "[ws163a][widget][chain]")
{
    for (const auto density : {Density::Normal, Density::Touch})
        for (const double zoom : {1.0, 1.25, 1.5})
        {
            INFO("densidad " << static_cast<int>(density) << " zoom " << zoom);
            // In -> pl3 / pl4 -> unión -> fin de canal, a mano, con el PDC de 1,4 ms en la rama de Comp bajo.
            ChainState st;
            st.valid = true;
            st.channel = ch(2);
            st.freeForm = true;
            const auto node = [](NodeId id, K kind, const char* label, int col, int row)
            {
                ChainNodeView n;
                n.id = id;
                n.kind = kind;
                n.label = label;
                n.column = col;
                n.row = row;
                return n;
            };
            const NodeId sum = makeNodeId(NodeSpace::Host, 1);
            auto join = node(sum, K::Sum, "x", 2, 0);
            join.inputs = 2;
            st.nodes = {node(inNode(2), K::Input, "Entrada", 0, 0), node(plNode(3), K::Plugin, "Comp bajo", 1, 0),
                        node(plNode(4), K::Plugin, "EQ bajo", 1, 1), join, node(preNode(2), K::Pre, "Fader", 3, 0)};
            st.nodes[1].plugin = pl(3);
            st.nodes[2].plugin = pl(4);
            st.edges = {{inNode(2), plNode(3), InputPort::Main, false, 0.0f, 0.0f},
                        {inNode(2), plNode(4), InputPort::Main, false, 0.0f, 0.0f},
                        {plNode(3), sum, InputPort::Main, false, 1.3f, 1.4f},
                        {plNode(4), sum, InputPort::Main, false, 2.7f, 0.0f},
                        {sum, preNode(2), InputPort::Main, false, 2.7f, 0.0f}};
            st.columnCount = 4;
            st.rowCount = 2;
            ChainCanvas canvas;
            canvas.setStyle(Theme(ThemeMode::Dark), density);
            canvas.setZoom(zoom);
            canvas.setState(consoleCanvas(st));
            canvas.setSize(canvas.contentWidth(), canvas.contentHeight());
            const auto* dot = canvas.state().findNode(sum);
            REQUIRE(dot != nullptr);
            const auto caption = joinCaption(canvas.state(), *dot);
            CHECK(caption == "2 ramas \xC2\xB7 PDC +1,4 ms");
            const IRect label = canvas.joinLabelOf(sum);
            REQUIRE_FALSE(label.empty());
            const auto font = FontRegistry::instance().consoleFont(ConsoleRole::Caption, density);
            CHECK(textWidth(font, caption) <= label.w);                                          // nada cortado
            CHECK(static_cast<int>(std::ceil(font.getAscent() + font.getDescent())) <= label.h); // y cabe de alto
            for (const auto& b : canvas.geometry().boxes)
                CHECK_FALSE(overlaps(label, b.rect)); // sin solapar ninguna caja
        }
}

TEST_CASE_METHOD(JuceFixture, "ws163a widget: the Input selector shows the port and is a touch target",
                 "[ws163a][widget][chain][touch]")
{
    for (const auto density : {Density::Normal, Density::Touch})
        for (const int level : {0, 1, 2})
        {
            INFO("densidad " << static_cast<int>(density) << " nivel de zoom " << level);
            Rig r(density, ch(1));
            r.chain->setZoomLevel(level);
            auto* cell = r.patchCell();
            REQUIRE(cell != nullptr);
            CHECK(cell->isVisible());
            CHECK(cell->port() == "Ent 1");
            CHECK(cell->displayText() == "Ent 1");
            CHECK(cell->getHeight() >= controlHeight(density)); // 44 / 56 px
            CHECK(cell->getWidth() >= controlHeight(density));
            CHECK(help::idOf(*cell) == "chain.node-patch");
            CHECK(cell->getTitle().contains("Entrada del canal"));
            CHECK(cell->getTitle().contains("Ent 1"));
            // La celda está dentro del nodo y sobre la geometría de `patchCell`.
            const auto* box = r.chain->geometry().find(inNode(1));
            REQUIRE(box != nullptr);
            CHECK(cell->getBounds() ==
                  juce::Rectangle<int>(box->patchCell.x, box->patchCell.y, box->patchCell.w, box->patchCell.h));
        }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163a widget: a bus has no Input selector (its Input says RECIBE DE and has no send blocks)",
                 "[ws163a][widget][chain]")
{
    Rig r(Density::Normal, ch(3));
    REQUIRE(r.engine->addSend(ch(1), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
    r.chain->refresh();
    CHECK(r.patchCell(ch(3)) == nullptr);
    CHECK(r.chain->geometry().find(inNode(3))->patchCell.empty());
    CHECK_FALSE(r.chain->tapPatchCell());
    CHECK_FALSE(r.chain->overlayOpen());
    // WS-163 (c): la Entrada del bus dice «RECIBE DE · 1 canal» y el envío que le llega ya no es un bloque (antes 1
    // «Otro canal» y la etiqueta «Entrada del bus»).
    CHECK(countKind(r.chain->state(), K::External) == 0);
    CHECK(r.chain->state().findNode(inNode(3))->label == "RECIBE DE \xC2\xB7 1 canal");
    // Cambiar de canal vuelve a crear el selector (y lo oculta en el bus).
    r.chain->setChannel(ch(1));
    CHECK(r.patchCell(ch(1)) != nullptr);
    r.chain->setChannel(ch(3));
    CHECK(r.patchCell(ch(3)) == nullptr);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163a widget: choosing another mono input is one order and gives no notice because the selector "
                 "already shows it",
                 "[ws163a][widget][chain][input]")
{
    Rig r(Density::Normal, ch(1));
    REQUIRE(r.input(ch(1)) == std::vector<int>{1});
    auto* cell = r.patchCell();
    REQUIRE(cell != nullptr);
    cell->onClick(); // el toque en «Ent 1 ▾»
    REQUIRE(r.chain->overlayOpen());
    CHECK(r.chain->choicePanel().title().toStdString() == "Entrada de Voz");
    CHECK(r.chain->choicePanel().message().isEmpty()); // sin SHOW no hay motivo que decir
    const auto& entries = r.chain->overlayEntries();
    REQUIRE(entries == inputPatchChoices(r.engine->state(), ch(1), false));
    const auto current = std::find_if(entries.begin(), entries.end(), [](const ChoiceEntry& e) { return e.current; });
    REQUIRE(current != entries.end());
    CHECK(current->text.rfind("Ent 1", 0) == 0);

    REQUIRE(r.chain->chooseEntry(r.optionId(ch(1), {2})));
    CHECK_FALSE(r.chain->overlayOpen());
    CHECK(r.input(ch(1)) == std::vector<int>{2});
    cell = r.patchCell();
    REQUIRE(cell != nullptr);
    CHECK(cell->port() == "Ent 2"); // «Ent 2 ▾»
    CHECK(r.notices() == 0);
    REQUIRE(r.results.size() == 1);
    CHECK(r.results.front() == CommandResult::Ok);
    // También «Sin entrada»: ancho distinto (mono -> sin entrada = estéreo) y avisa, ver el caso siguiente.
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163a widget: a change of width warns which plugins restart before anything changes, and only "
                 "confirming applies it",
                 "[ws163a][widget][chain][input]")
{
    Rig r(Density::Normal, ch(1));
    REQUIRE(r.input(ch(1)) == std::vector<int>{1});
    r.patchCell()->onClick();
    REQUIRE(r.chain->overlayOpen());
    REQUIRE(r.chain->chooseEntry(r.optionId(ch(1), {1, 2}))); // mono -> estéreo
    // El aviso viene ANTES: nada ha cambiado todavía y el panel pide confirmar con el motivo.
    REQUIRE(r.chain->overlayOpen());
    CHECK(r.input(ch(1)) == std::vector<int>{1});
    CHECK(r.chain->choicePanel().title().toStdString() == "Cambiar la entrada");
    CHECK(r.chain->choicePanel().message().toStdString() == "Los 2 plugins de Voz se reiniciar\xC3\xA1n");
    REQUIRE(r.chain->overlayEntries().size() == 1);
    CHECK(r.chain->overlayEntries().front().id == "apply");
    CHECK(r.results.empty());

    // Cancelar deja todo como estaba y no avisa de nada.
    r.chain->closeOverlay();
    CHECK(r.input(ch(1)) == std::vector<int>{1});
    CHECK(r.patchCell()->port() == "Ent 1");
    CHECK(r.notices() == 0);
    CHECK(r.results.empty());

    // Confirmar aplica una sola orden y el selector ya dice «Ent 1-2»: ningún aviso más.
    r.patchCell()->onClick();
    REQUIRE(r.chain->chooseEntry(r.optionId(ch(1), {1, 2})));
    REQUIRE(r.chain->overlayOpen());
    REQUIRE(r.chain->chooseEntry("apply"));
    CHECK_FALSE(r.chain->overlayOpen());
    CHECK(r.input(ch(1)) == std::vector<int>{1, 2});
    CHECK(r.patchCell()->port() == "Ent 1-2");
    REQUIRE(r.results.size() == 1);
    CHECK(r.results.front() == CommandResult::Ok);
    CHECK(r.notices() == 0);

    // Y de estéreo a mono vuelve a avisar (los 2 plugins de «Voz»).
    r.patchCell()->onClick();
    REQUIRE(r.chain->chooseEntry(r.optionId(ch(1), {2})));
    REQUIRE(r.chain->overlayOpen());
    CHECK(r.chain->choicePanel().message().toStdString() == "Los 2 plugins de Voz se reiniciar\xC3\xA1n");
    r.chain->closeOverlay();

    // Con un solo plugin el aviso va en singular.
    r.engine->removePlugin(pl(2));
    r.chain->refresh();
    r.patchCell()->onClick();
    REQUIRE(r.chain->chooseEntry(r.optionId(ch(1), {2})));
    REQUIRE(r.chain->overlayOpen());
    CHECK(r.chain->choicePanel().message().toStdString() == "El plugin de Voz se reiniciar\xC3\xA1");
    r.chain->closeOverlay();

    // Un canal sin plugins (4 «Guitarra») cambia de ancho sin aviso: se aplica directo.
    r.chain->setChannel(ch(4));
    r.results.clear();
    r.patchCell(ch(4))->onClick();
    REQUIRE(r.chain->chooseEntry(r.optionId(ch(4), {3, 4}))); // mono -> estéreo sin plugins
    CHECK_FALSE(r.chain->overlayOpen());                      // no hay nada que reiniciar
    CHECK(r.input(ch(4)) == std::vector<int>{3, 4});
    CHECK(r.results.size() == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws163a widget: with SHOW the selector list is dimmed, says why and changes nothing",
                 "[ws163a][widget][chain][input][show]")
{
    Rig r(Density::Normal, ch(1));
    REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
    r.chain->refresh();
    CHECK(r.chain->showLocked());
    auto* cell = r.patchCell();
    REQUIRE(cell != nullptr);
    CHECK(cell->locked()); // atenuado pero se toca: explica el bloqueo
    cell->onClick();
    REQUIRE(r.chain->overlayOpen());
    CHECK(r.chain->choicePanel().message().toStdString() == routingShowReason());
    REQUIRE_FALSE(r.chain->overlayEntries().empty());
    for (const auto& e : r.chain->overlayEntries())
    {
        CHECK(e.dimmed);
        CHECK(e.reason == routingShowReason());
    }
    REQUIRE(r.chain->chooseEntry(r.optionId(ch(1), {2})));
    CHECK_FALSE(r.chain->overlayOpen());
    CHECK(r.input(ch(1)) == std::vector<int>{1}); // no cambió
    REQUIRE(r.statuses.size() == 1);              // un solo aviso: el motivo
    CHECK(r.statuses.front() == routingShowReason());
    CHECK(r.results.empty()); // la orden ni siquiera sale
    // Al salir de SHOW el selector vuelve a poder usarse.
    REQUIRE(r.engine->setShowMode(false) == CommandResult::Ok);
    r.chain->refresh();
    CHECK_FALSE(r.patchCell()->locked());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163a widget: the selector text fits whole in its cell for the longest ports, Normal and Touch",
                 "[ws163a][widget][chain][input]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        INFO(static_cast<int>(density));
        ChainCanvas canvas;
        canvas.setStyle(Theme(ThemeMode::Dark), density);
        auto engine = makeEngine();
        auto st = engine->chainState(ch(1));
        for (const char* port : {"Ent 1", "Ent 12-13", "Ent 1, 3", "Sin entrada", "Ent 3 \xC2\xB7 no disponible",
                                 "Ent 1, 3 \xC2\xB7 3 no disponible"})
        {
            for (auto& n : st.nodes)
                if (n.kind == K::Input)
                    n.badge = port;
            canvas.setState(consoleCanvas(st));
            canvas.setSize(canvas.contentWidth(), canvas.contentHeight());
            auto* cell = canvas.patchCellFor(inNode(1));
            REQUIRE(cell != nullptr);
            INFO(port);
            // El nodo mide 6 x ctl: el rótulo más largo cabe entero (sin «…»); si algún día no cupiera, se corta en
            // una palabra entera y nunca queda vacío.
            const auto shown = cell->displayText();
            CHECK(shown.isNotEmpty());
            CHECK(shown == juce::String::fromUTF8(port));
        }
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163a widget: a patch cell too narrow for its port cuts on a whole word with an ellipsis, never "
                 "empty",
                 "[ws163a][widget][chain][input]")
{
    ModulePatchCell cell;
    cell.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
    cell.setPort(juce::String::fromUTF8("Ent 3 \xC2\xB7 no disponible"));
    cell.setSize(90, 44);
    const auto narrow = cell.displayText();
    CHECK(narrow.isNotEmpty());
    CHECK(narrow != cell.port());
    CHECK(narrow.endsWith(juce::String::fromUTF8("\xE2\x80\xA6")));
    CHECK(cell.port().startsWith(narrow.dropLastCharacters(1))); // un prefijo del puerto
    cell.setSize(400, 44);
    CHECK(cell.displayText() == cell.port());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163a widget: plugin states (bypass, missing, loading, failed, over the Free limit) still read "
                 "in the new canvas",
                 "[ws163a][widget][chain]")
{
    auto session = makeSession();
    session.plugins[0].bypass = true;  // EQ voz en bypass
    session.plugins[1].missing = true; // Comp voz sin binario
    Rig r(Density::Normal, ch(1), session);
    auto& canvas = r.chain->canvas();
    const auto* eq = r.chain->state().findNode(plNode(1));
    const auto* comp = r.chain->state().findNode(plNode(2));
    REQUIRE((eq != nullptr && comp != nullptr));
    CHECK(canvas.cardStateOfNode(plNode(1)) == CardState::Bypass);
    CHECK(canvas.cardStateOfNode(plNode(2)) == CardState::Failed);
    CHECK(nodeStatus(r.chain->state(), *eq).text == "BYPASS");
    CHECK(nodeStatus(r.chain->state(), *comp).text == "FALTA");
    CHECK(canvas.bypassFor(plNode(1)) != nullptr);
    CHECK(canvas.bypassFor(plNode(1))->isToggled());
    // El LED de cada módulo y el selector de la Entrada conviven en la misma fila.
    CHECK(r.patchCell() != nullptr);

    // Cargando, fallido, saneado y sobre el límite de Free llegan por `stateLookup`: se leen con su palabra en la meta.
    ChainCanvas sheet;
    sheet.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    auto state = r.chain->state();
    sheet.stateLookup = [](const ChainNodeView& n) -> CardState
    {
        if (n.plugin == pl(1))
            return CardState::Loading;
        if (n.plugin == pl(2))
            return CardState::Inactive;
        return CardState::Active;
    };
    sheet.setState(state);
    CHECK(sheet.cardStateOfNode(plNode(1)) == CardState::Loading);
    CHECK(sheet.cardStateOfNode(plNode(2)) == CardState::Failed); // el faltante gana
    CHECK(stateCaption(CardState::Loading, false) == juce::String::fromUTF8("Cargando\xE2\x80\xA6 (en seco)"));
    CHECK(stateCaption(CardState::Inactive, false) == juce::String::fromUTF8("L\xC3\xADmite de Free"));
    CHECK(stateCaption(CardState::Failed, true) == "Falta el plugin");
    CHECK(stateCaption(CardState::Failed, false) == "No se pudo cargar");
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163a widget: tapping the end of channel selects it with no interim panel because the fader, where "
                 "it goes and the sends live in the column",
                 "[ws163a][widget][chain]")
{
    Rig r(Density::Normal, ch(1));
    REQUIRE(r.engine->addSend(ch(1), SendTarget::toBus(ch(3)), false, -12.0f, false) == CommandResult::Ok);
    r.chain->refresh();
    REQUIRE(r.engine->setTrimDb(ch(1), -3.0f) == CommandResult::Ok);
    r.chain->refresh();
    const auto* box = r.chain->geometry().find(preNode(1));
    REQUIRE(box != nullptr);
    r.chain->tapCanvas(box->rect.x + box->rect.w / 2, box->rect.y + 3); // el cuerpo del fin de canal
    CHECK(r.chain->selectedNode() == preNode(1));
    REQUIRE(r.chain->sidePanelVisible());
    // WS-163 (b): el panel interino de (a) («Fader: ...», «Sale por: ...», «Envios» y un boton por envio) ya no existe.
    const auto lines = r.chain->sidePanel().lineTexts();
    for (const auto& l : lines)
    {
        CHECK_FALSE(l.startsWith("Fader: "));
        CHECK_FALSE(l.startsWith("Sale por: "));
        CHECK(l != juce::String::fromUTF8("Env\xC3\xADos"));
    }
    auto& panel = r.chain->sidePanel();
    for (int i = 0; i < panel.buttonCount(); ++i)
        CHECK_FALSE(panel.button(i)->text().contains(juce::String::fromUTF8("\xE2\x86\x92 Bus FX")));
    // Lo mismo, en la columna: el fader del canal, «Va a» y la fila del envio con su nivel.
    auto& column = r.chain->column();
    REQUIRE(column.isVisible());
    CHECK(column.faderValueButton().text() == juce::String::fromUTF8(gainText(-3.0f).c_str()));
    CHECK(column.routeCell().port().startsWith("Va a: "));
    auto* row = column.rowFor(ch(3));
    REQUIRE(row != nullptr);
    CHECK(row->value.text() == juce::String::fromUTF8(gainText(-12.0f).c_str()));
    // Un envio ya no se selecciona (no hay panel de envio): su identidad no sobrevive como seleccion.
    REQUIRE(r.chain->state().sends.size() == 1);
    r.chain->selectNode(r.chain->state().sends.front().id);
    CHECK(r.chain->selectedNode() == NodeId{});
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163a widget: a send is created from its column row, without a send block in the canvas",
                 "[ws163a][widget][chain][send]")
{
    Rig r(Density::Normal, ch(1));
    // WS-163 (b): antes el boton «Envio» de la barra (pre-fader, destino, nace cerrado); ahora la fila del bus.
    auto* row = r.chain->column().rowFor(ch(3));
    REQUIRE(row != nullptr);
    dragSliderToX(row->fader, row->fader.xForDb(-20.0f));
    REQUIRE(r.chain->state().sends.size() == 1);
    const auto& send = r.chain->state().sends.front();
    CHECK_FALSE(send.pre); // la fila crea post-fader; la toma se cambia con Post/Pre
    CHECK(std::abs(send.gainDb + 20.0f) < 0.05f);
    row->pre.onClick();
    CHECK(r.chain->state().sends.front().pre);
    CHECK(countKind(r.chain->state(), K::Send) == 0); // y el lienzo sigue sin bloque de envio
}

TEST_CASE_METHOD(JuceFixture, "ws163a widget: help is linked on the selector and the three new canvas texts exist",
                 "[ws163a][widget][chain][help]")
{
    // El texto de cada control nuevo existe, cabe en una burbuja (<= 320) y el control lo enlaza.
    for (const char* id : {"chain.node-patch", "chain.col-send-open"})
    {
        const auto text = helpText(id);
        INFO(id);
        CHECK(text.size() > 20);
        CHECK(static_cast<int>(juce::String::fromUTF8(text.c_str()).length()) <= 320);
    }
    Rig r(Density::Normal, ch(2));
    REQUIRE(r.patchCell(ch(2)) != nullptr);
    CHECK(help::idOf(*r.patchCell(ch(2))) == "chain.node-patch");
    // La ayuda sobre el selector (modo «?») es la suya, no la del nodo.
    const auto* box = r.chain->geometry().find(inNode(2));
    REQUIRE(box != nullptr);
    const auto cellHelp =
        r.chain->canvas().helpAt({box->patchCell.x + box->patchCell.w / 2, box->patchCell.y + box->patchCell.h / 2});
    REQUIRE(cellHelp.has_value());
    CHECK(cellHelp->text.toStdString() == helpText("chain.node-patch"));
    // Sobre el fin de canal es la del fin de canal, y sobre la banda de la Entrada la de la Entrada.
    const auto* end = r.chain->geometry().find(preNode(2));
    REQUIRE(end != nullptr);
    const auto endHelp = r.chain->canvas().helpAt({end->rect.x + end->rect.w / 2, end->rect.y + 3});
    REQUIRE(endHelp.has_value());
    CHECK(endHelp->text.toStdString().rfind("Salida", 0) == 0);
    const auto inHelp = r.chain->canvas().helpAt({box->rect.x + box->rect.w / 2, box->rect.y + 3});
    REQUIRE(inHelp.has_value());
    CHECK(inHelp->text.toStdString().rfind("Entrada", 0) == 0);
    // Los tres textos de nodo (Entrada, unión y fin de canal) enlazan lo nuevo.
    CHECK(helpFor(HelpTopic::Input).shortText.find("Ent 2") != std::string::npos);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163a widget: join, end of channel and selector are at least one touch target tall at every zoom",
                 "[ws163a][widget][chain][touch]")
{
    for (const auto density : {Density::Normal, Density::Touch})
        for (const int level : {0, 1, 2})
        {
            const int ctl = controlHeight(density);
            INFO("densidad " << static_cast<int>(density) << " nivel de zoom " << level);
            Rig r(density, ch(2));
            REQUIRE(r.engine->addSumNode(ch(2)) == CommandResult::Ok);
            r.chain->setZoomLevel(level);
            r.chain->refresh();
            const auto& g = r.chain->geometry();
            for (const auto& b : g.boxes)
            {
                if (b.kind == K::Sum)
                {
                    CHECK(b.rect.h >= ctl);
                    CHECK(b.rect.w >= 2 * ctl);
                    CHECK(b.inMainZone.h >= ctl);
                    CHECK(b.outZone.h >= ctl);
                }
                if (b.kind == K::Pre)
                {
                    CHECK(b.rect.h >= 2 * ctl);
                    CHECK(b.inMainZone.w >= ctl);
                    CHECK(b.inMainZone.h >= ctl);
                }
                if (b.kind == K::Input)
                {
                    REQUIRE_FALSE(b.patchCell.empty());
                    CHECK(b.patchCell.w >= ctl);
                    CHECK(b.patchCell.h >= ctl);
                }
            }
            auto* cell = r.patchCell(ch(2));
            REQUIRE(cell != nullptr);
            CHECK(cell->getHeight() >= ctl);
            CHECK(cell->getWidth() >= ctl);
        }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163a widget: the Consola canvas fits 1366x768 and 1920x1080 for a channel with branches",
                 "[ws163a][widget][chain]")
{
    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto size : {std::pair<int, int>{1366, 768}, std::pair<int, int>{1920, 1080}})
        {
            INFO(static_cast<int>(density) << " " << size.first << "x" << size.second);
            Rig r(density, ch(2), branchedSession(), size.first, size.second);
            // Entrada, dos ramas y el fin de canal: 3 columnas. Táctil a 1366 px: 2 columnas de 336 px, el fin de canal
            // de 280 y los huecos pasan de 1366 y la vista se desplaza o se ajusta; a 1920 px cabe en todo.
            CHECK(r.chain->state().columnCount == 3);
            CHECK(r.chain->geometry().height <= size.second);
            // Dos ramas: 968 px en Normal y 1232 en Táctil; cabe en todos los casos (1232 < 1366).
            CHECK(r.chain->geometry().width == (density == Density::Normal ? 968 : 1232));
            CHECK(r.chain->geometry().width <= size.first);
        }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163a widget: an open list hides the status label so its last option is not covered, in Normal, "
                 "Touch and SHOW, and the Key list too",
                 "[ws163a][widget][chain]")
{
    for (const auto density : {Density::Normal, Density::Touch})
        for (const bool show : {false, true})
        {
            INFO(static_cast<int>(density) << (show ? " SHOW" : ""));
            Rig r(density, ch(2));
            if (show)
            {
                REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
                r.chain->refresh();
            }
            REQUIRE_FALSE(r.chain->statusBounds().isEmpty());
            CHECK(r.chain->statusShown());
            r.patchCell(ch(2))->onClick();
            REQUIRE(r.chain->overlayOpen());
            // El panel y el rótulo se cruzan en la geometría (el defecto del QA)...
            const auto box = r.chain->choicePanel().boxBounds();
            CHECK(box.intersects(r.chain->statusBounds()));
            // ... y por eso el rótulo no se pinta mientras la lista está abierta.
            CHECK_FALSE(r.chain->statusShown());
            r.chain->closeOverlay();
            CHECK(r.chain->statusShown());
        }
    // «Key desde…» usa el mismo panel: el mismo arreglo lo cubre.
    auto s = makeSession();
    s.plugins[2].sidechainChannels = 2;
    s.plugins[0].sidechainChannels = 2;
    Rig r(Density::Normal, ch(2), s);
    r.chain->openKeyPicker(pl(3));
    REQUIRE(r.chain->overlayOpen());
    CHECK_FALSE(r.chain->statusShown());
}

TEST_CASE_METHOD(JuceFixture, "ws163a widget: with SHOW the Post/Pre button of a send row comes out dimmed",
                 "[ws163a][widget][chain][show]")
{
    // WS-163 (b): antes la lista pre/post del boton «Envio» de la barra; ahora el boton Post/Pre de la fila.
    Rig r(Density::Normal, ch(1));
    REQUIRE(r.engine->addSend(ch(1), SendTarget::toBus(ch(3)), false, -12.0f, false) == CommandResult::Ok);
    r.chain->refresh();
    auto* row = r.chain->column().rowFor(ch(3));
    REQUIRE(row != nullptr);
    CHECK(row->pre.getAlpha() == 1.0f);
    REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
    r.chain->refresh();
    CHECK(row->pre.getAlpha() < 1.0f);
}
