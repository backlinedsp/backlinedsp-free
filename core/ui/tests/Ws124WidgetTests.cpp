// WS-124: que es cada nodo en la propia vista Cadena, con widgets JUCE sin ventana sobre MockEngine. Pulsacion larga
// (el «tooltip» que no depende de hover) con el temporizador real del lienzo y con la accion directa, texto corto en la
// franja de detalle, boton «?» con su hoja de tipos de nodo, estado vacio y tamanos tactiles por densidad. Nombres de
// TEST_CASE solo ASCII (ctest en Windows).

#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/LayoutMetrics.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

#include <set>

using namespace chain_test;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

struct Screen
{
    explicit Screen(MockEngine& e, ChannelId channel, Density d = Density::Normal) : engine(e), view(e)
    {
        view.setStyle(Theme(ThemeMode::Dark), d);
        view.setSize(1280, 720);
        engine.setListener([this](const RackChange&) { view.refresh(); });
        view.setChannel(channel);
    }
    ~Screen()
    {
        engine.setListener({});
    }
    MockEngine& engine;
    ChainView view;
};

juce::String u(const std::string& s)
{
    return juce::String::fromUTF8(s.c_str());
}

juce::MouseEvent mouseAt(juce::Component& c, juce::Point<int> pos, juce::Point<int> down, bool dragged = false)
{
    const auto now = juce::Time::getCurrentTime();
    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pos.toFloat(),
                            juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now,
                            down.toFloat(), now, 1, dragged);
}

/// Centro del cuerpo de un nodo en coordenadas del lienzo, lejos de su menu y de sus puertos. WS-204: un plugin con key
/// lleva la celda «KEY» en la mitad de abajo; el cuerpo es la de arriba (nombre y meta).
juce::Point<int> bodyCentre(ChainView& view, NodeId node)
{
    const auto* box = view.geometry().find(node);
    REQUIRE(box != nullptr);
    return {box->rect.x + box->rect.w / 2, box->rect.y + box->rect.h / 4};
}

std::unique_ptr<MockEngine> sumAndSendEngine()
{
    auto s = makeSession();
    makeParallel(s.channels[1]);
    auto e = std::make_unique<MockEngine>(s, EditionLimits::unlimited());
    REQUIRE(e->addSend(ch(2), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
    return e;
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws124 chain: a long press explains every kind of node without selecting it",
                 "[ws124][widget][help][bubble]")
{
    auto engine = sumAndSendEngine();
    Screen s(*engine, ch(2));
    REQUIRE(engine->addSumNode(ch(2)) == CommandResult::Ok); // WS-203: sin botón «Suma»; la unión se crea por la fuente
    s.view.refresh();
    REQUIRE(s.view.state().nodes.size() >=
            5); // WS-163 (a): antes >= 7 (Entrada, plugins, unión, Pre, Fader, Salida y envíos)
    std::set<HelpTopic> topics;
    for (const auto& n : s.view.state().nodes)
    {
        INFO(n.label);
        s.view.clearSelection();
        const auto before = s.view.selectedNode();
        Hit hit;
        hit.kind = HitKind::Node;
        hit.node = n.id;
        REQUIRE(s.view.canvas().triggerLongPress(hit));
        REQUIRE(s.view.helpBubbleVisible());
        const auto& help = helpForNode(n, s.view.state().isBus);
        topics.insert(help.topic);
        CHECK(s.view.helpBubbleText().contains(u(help.shortText)));
        CHECK(s.view.helpBubbleText().contains(u(help.longText)));
        CHECK(s.view.helpBubbleTitle().startsWith(u(help.title)));
        CHECK(s.view.selectedNode() == before); // explicar no selecciona
        const auto r = s.view.helpBubbleBounds();
        CHECK(r.getWidth() > 0);
        CHECK(juce::Rectangle<int>(0, 0, s.view.getWidth(), s.view.getHeight()).contains(r)); // dentro de la vista
        s.view.dismissHelpBubble();
        CHECK_FALSE(s.view.helpBubbleVisible());
    }
    // WS-163 (a): el lienzo ya no dibuja envíos, fader ni salida (antes se comprobaban Send, Trim y Output; sus textos
    // siguen cubiertos por «ws194 help: no per-point Chain bubble...»); sí la unión, la entrada, el plugin y el fin de
    // canal (Pre).
    CHECK(topics.count(HelpTopic::Sum) == 1);
    CHECK(topics.count(HelpTopic::Input) == 1);
    CHECK(topics.count(HelpTopic::Pre) == 1);
    CHECK(topics.count(HelpTopic::Plugin) == 1);
    CHECK(topics.count(HelpTopic::Send) == 0);
    CHECK(topics.count(HelpTopic::Trim) == 0);
    CHECK(topics.count(HelpTopic::Output) == 0);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws124 chain: holding the node for the long-press time shows the bubble and releasing does not tap",
                 "[ws124][widget][help][bubble][touch]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        auto engine = sumAndSendEngine();
        Screen s(*engine, ch(2), d);
        const auto id = plNode(3);
        const auto p = bodyCentre(s.view, id);
        auto& canvas = s.view.canvas();
        canvas.mouseDown(mouseAt(canvas, p, p));
        CHECK_FALSE(s.view.helpBubbleVisible()); // todavia no vencio el tiempo
        juce::MessageManager::getInstance()->runDispatchLoopUntil(ChainCanvas::kLongPressMs + 300);
        REQUIRE(s.view.helpBubbleVisible());
        CHECK(s.view.helpBubbleText().contains(u(helpFor(HelpTopic::Plugin).shortText)));
        canvas.mouseUp(mouseAt(canvas, p, p));
        CHECK(s.view.selectedNode() != id); // soltar tras una pulsacion larga no es un toque
        CHECK(s.view.helpBubbleVisible());  // el globo se queda para poder leerlo
    }
}

TEST_CASE_METHOD(JuceFixture, "ws124 chain: a short tap still selects and a drag cancels the long press",
                 "[ws124][widget][help][bubble]")
{
    auto engine = sumAndSendEngine();
    Screen s(*engine, ch(2));
    const auto id = plNode(3);
    const auto p = bodyCentre(s.view, id);
    auto& canvas = s.view.canvas();
    canvas.mouseDown(mouseAt(canvas, p, p));
    canvas.mouseUp(mouseAt(canvas, p, p));
    CHECK(s.view.selectedNode() == id);
    CHECK_FALSE(s.view.helpBubbleVisible());
    juce::MessageManager::getInstance()->runDispatchLoopUntil(ChainCanvas::kLongPressMs + 200);
    CHECK_FALSE(s.view.helpBubbleVisible()); // soltar paro el temporizador

    s.view.clearSelection();
    const auto q = bodyCentre(s.view, plNode(4));
    canvas.mouseDown(mouseAt(canvas, q, q));
    canvas.mouseDrag(mouseAt(canvas, q.translated(60, 0), q, true)); // arrastrar desplaza el lienzo, no explica
    juce::MessageManager::getInstance()->runDispatchLoopUntil(ChainCanvas::kLongPressMs + 200);
    CHECK_FALSE(s.view.helpBubbleVisible());
    canvas.mouseUp(mouseAt(canvas, q.translated(60, 0), q, true));
}

TEST_CASE_METHOD(JuceFixture, "ws124 chain: the bubble closes with a tap, Esc, a channel change or a resize",
                 "[ws124][widget][help][bubble]")
{
    auto engine = sumAndSendEngine();
    Screen s(*engine, ch(2));
    const auto show = [&]
    {
        Hit hit;
        hit.kind = HitKind::Node;
        hit.node = plNode(3);
        REQUIRE(s.view.canvas().triggerLongPress(hit));
        REQUIRE(s.view.helpBubbleVisible());
    };
    show();
    s.view.tapCanvas(1, 1); // un toque en vacio
    CHECK_FALSE(s.view.helpBubbleVisible());
    show();
    CHECK(s.view.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK_FALSE(s.view.helpBubbleVisible());
    show();
    s.view.setChannel(ch(1));
    CHECK_FALSE(s.view.helpBubbleVisible());
    s.view.setChannel(ch(2));
    show();
    s.view.setSize(1100, 700);
    CHECK_FALSE(s.view.helpBubbleVisible());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws124 chain: a long press on a key cable explains the sidechain and on a normal cable says what it "
                 "connects (WS-194)",
                 "[ws124][ws194][widget][help][bubble]")
{
    auto engine = makeEngine();
    REQUIRE(engine->connect(ch(2), epOther(1), epPlugin(3), InputPort::Sidechain) == CommandResult::Ok);
    Screen s(*engine, ch(2)); // el cable key llega al compresor del Bajo desde la entrada de Voz
    int key = -1, main = -1;
    for (std::size_t i = 0; i < s.view.state().edges.size(); ++i)
    {
        (s.view.state().edges[i].port == InputPort::Sidechain ? key : main) = static_cast<int>(i);
    }
    REQUIRE(key >= 0);
    REQUIRE(main >= 0);
    Hit hit;
    hit.kind = HitKind::Edge;
    hit.edge = key;
    CHECK(s.view.canvas().triggerLongPress(hit));
    CHECK(s.view.helpBubbleVisible());
    CHECK(s.view.helpBubbleText().contains(u(helpFor(HelpTopic::Sidechain).shortText)));
    s.view.dismissHelpBubble();
    hit.edge = main;
    // WS-194: un cable normal también se explica (la misma frase que el modo «?») y no se selecciona.
    CHECK(s.view.canvas().triggerLongPress(hit));
    CHECK(s.view.helpBubbleVisible());
    CHECK(s.view.helpBubbleTitle() == "Cable");
    CHECK(s.view.helpBubbleText().contains(u("Lleva la señal")));
    CHECK(s.view.selectedEdge() < 0);
    s.view.dismissHelpBubble();
    // Sin nada bajo el dedo tampoco
    CHECK_FALSE(s.view.canvas().triggerLongPress(Hit{}));
}

TEST_CASE_METHOD(JuceFixture, "ws124 chain: the long press also works with SHOW (the help is read-only)",
                 "[ws124][widget][help][show]")
{
    auto engine = sumAndSendEngine();
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    Screen s(*engine, ch(2));
    REQUIRE(s.view.showLocked());
    Hit hit;
    hit.kind = HitKind::Node;
    hit.node = plNode(3);
    CHECK(s.view.canvas().triggerLongPress(hit));
    CHECK(s.view.helpBubbleVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws124 chain: selecting a node writes its short help in the detail strip",
                 "[ws124][widget][help][strip]")
{
    auto engine = sumAndSendEngine();
    Screen s(*engine, ch(2));
    REQUIRE(engine->addSumNode(ch(2)) == CommandResult::Ok); // WS-203: sin botón «Suma»; la unión se crea por la fuente
    s.view.refresh();
    const auto lineIndex = [&](const juce::String& text)
    {
        const auto lines = s.view.sidePanel().lineTexts();
        for (int i = 0; i < static_cast<int>(lines.size()); ++i)
            if (lines[static_cast<std::size_t>(i)] == text)
                return i;
        return -1;
    };
    for (const auto& n : s.view.state().nodes)
    {
        if (n.kind == ChainNodeKind::External)
            continue;
        INFO(n.label);
        s.view.selectNode(n.id);
        REQUIRE(s.view.sidePanelVisible());
        const auto& help = helpForNode(n, s.view.state().isBus);
        CHECK(lineIndex(u(help.shortText)) >= 0);
    }
    // WS-163 (b): antes se seleccionaba el envio del canal (panel con -1 dB, +1 dB, mute, pre/post y quitar). Ahora el
    // envio es una fila de la columna: no se selecciona y su texto corto vive en la hoja y en la ayuda de la fila.
    REQUIRE_FALSE(s.view.state().sends.empty());
    s.view.selectNode(s.view.state().sends.front().id);
    CHECK_FALSE(s.view.sidePanelVisible());
    CHECK(s.view.selectedNode() == NodeId{});
    CHECK(s.view.column().rowCount() >= 1);
    // El plugin seleccionado sigue ofreciendo «Abrir» como primer boton de la franja.
    s.view.selectNode(plNode(3));
    REQUIRE(s.view.sidePanelVisible());
    REQUIRE(s.view.sidePanel().buttonCount() >= 2);
    CHECK(s.view.sidePanel().button(0)->text() == "Abrir");
}

TEST_CASE_METHOD(JuceFixture, "ws124 chain: the entry of a bus is explained as a Bus", "[ws124][widget][help][strip]")
{
    auto engine = sumAndSendEngine();
    Screen s(*engine, ch(3)); // Bus FX
    REQUIRE(s.view.state().isBus);
    s.view.selectNode(inNode(3));
    const auto lines = s.view.sidePanel().lineTexts();
    bool found = false;
    for (const auto& l : lines)
        found = found || l == u(helpFor(HelpTopic::Bus).shortText);
    CHECK(found);
}

TEST_CASE_METHOD(JuceFixture, "ws124 chain: the question mark opens the sheet with every type and closes again",
                 "[ws124][widget][help][sheet][touch]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        const int ctl = controlHeight(d);
        auto engine = sumAndSendEngine();
        Screen s(*engine, ch(2), d);
        auto& help = s.view.helpButton();
        CHECK(help.isVisible());
        CHECK(help.getWidth() >= ctl);
        CHECK(help.getHeight() >= ctl);
        CHECK(help.getTitle().isNotEmpty());
        CHECK(s.view.getLocalBounds().contains(help.getBounds()));
        // La cabecera no se pisa: el boton no solapa con ninguno de los vecinos
        for (auto* other : {&s.view.toLinearButton(), &s.view.zoomOutButton(), &s.view.zoomInButton(),
                            &s.view.closeButton(), &s.view.nextButton(), &s.view.previousButton()})
            CHECK_FALSE(help.getBounds().intersects(other->getBounds()));

        CHECK_FALSE(s.view.helpSheetOpen());
        help.onClick();
        REQUIRE(s.view.helpSheetOpen());
        auto& sheet = s.view.helpSheet();
        CHECK(sheet.isVisible());
        CHECK(sheet.entryCount() == 10);
        CHECK(s.view.getLocalBounds().contains(sheet.boxBounds()));
        CHECK(sheet.closeButton().getHeight() >= ctl);
        CHECK(sheet.contentHeight() > sheet.boxBounds().getHeight() / 2);
        // Esc cierra primero la hoja
        CHECK(s.view.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
        CHECK_FALSE(s.view.helpSheetOpen());
        CHECK_FALSE(sheet.isVisible());
        // Y «Cerrar» tambien
        help.onClick();
        REQUIRE(s.view.helpSheetOpen());
        sheet.closeButton().onClick();
        CHECK_FALSE(s.view.helpSheetOpen());
    }
}

TEST_CASE_METHOD(JuceFixture, "ws124 chain: the sheet and a connect draft do not mix", "[ws124][widget][help][sheet]")
{
    auto engine = sumAndSendEngine();
    Screen s(*engine, ch(2));
    s.view.tapOutPort(plNode(3));
    REQUIRE(s.view.connecting());
    s.view.openHelpSheet();
    CHECK_FALSE(s.view.connecting()); // abrir la ayuda cancela el borrador
    // Con la hoja abierta no hay globo
    Hit hit;
    hit.kind = HitKind::Node;
    hit.node = plNode(3);
    s.view.canvas().triggerLongPress(hit);
    CHECK_FALSE(s.view.helpBubbleVisible());
    s.view.closeHelpSheet();
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws124 chain: a channel without plugins explains what can be done and the hint goes away with a plugin",
    "[ws124][widget][help][empty]")
{
    auto engine = makeEngine();
    Screen s(*engine, ch(4)); // Guitarra: sin plugins
    REQUIRE(isChainEmpty(s.view.state()));
    CHECK(s.view.emptyHint() == u(emptyChainText()));
    s.view.setChannel(ch(1)); // Voz: con plugins
    CHECK(s.view.emptyHint().isEmpty());
    s.view.setChannel(ch(4));
    CHECK(s.view.emptyHint().isNotEmpty());
    REQUIRE(engine->addPlugin(ch(4), std::string("Delay")) == CommandResult::Ok);
    CHECK(s.view.emptyHint().isEmpty());
}

TEST_CASE_METHOD(JuceFixture, "ws124 chain: the help texts keep their accents in the strip and in the bubble",
                 "[ws124][widget][help][utf8]")
{
    auto engine = sumAndSendEngine();
    Screen s(*engine, ch(2));
    REQUIRE(engine->addSumNode(ch(2)) == CommandResult::Ok); // WS-203: sin botón «Suma»; la unión se crea por la fuente
    s.view.refresh();
    NodeId sum;
    for (const auto& n : s.view.state().nodes)
        if (n.kind == ChainNodeKind::Sum)
            sum = n.id;
    REQUIRE(sum.value != 0);
    s.view.selectNode(sum);
    bool found = false;
    for (const auto& l : s.view.sidePanel().lineTexts())
        found = found || l == juce::String::fromUTF8("Junta varias ramas en una sola se\xC3\xB1"
                                                     "al; se crea y se quita sola.");
    CHECK(found);
    Hit hit;
    hit.kind = HitKind::Node;
    hit.node = sum;
    REQUIRE(s.view.canvas().triggerLongPress(hit));
    CHECK(s.view.helpBubbleText().contains(juce::String::fromUTF8("se\xC3\xB1"
                                                                  "al")));
    CHECK(s.view.helpBubbleText().containsNonWhitespaceChars());
    CHECK_FALSE(s.view.helpBubbleText().contains(juce::String::fromUTF8("\xC3\x83"))); // sin doble codificacion
}

TEST_CASE_METHOD(JuceFixture, "ws124 chain: the empty state text fits in the visible width in 1024x640",
                 "[ws124][widget][help][empty][touch]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        auto engine = makeEngine();
        Screen s(*engine, ch(4), d);
        s.view.setSize(1024, 640);
        const auto rect = s.view.canvas().emptyHintRect();
        const auto m = metricsFor(d);
        const int visible =
            s.view.getWidth() - (d == Density::Touch ? 20 : 14); // ancho menos la barra de desplazamiento
        REQUIRE_FALSE(rect.isEmpty());
        CHECK(rect.getX() >= m.margin);
        CHECK(rect.getRight() <= s.view.getWidth() - m.margin);
        CHECK(rect.getRight() <= visible + 1); // y no pasa bajo la barra de desplazamiento
        CHECK(rect.getBottom() <= s.view.canvas().getHeight());
        // El texto se parte en varias filas con el ancho disponible
        juce::AttributedString a;
        a.append(s.view.emptyHint(), Theme(ThemeMode::Dark).uiFont(d), juce::Colours::white);
        juce::TextLayout layout;
        layout.createLayout(a, static_cast<float>(rect.getWidth()));
        CHECK(layout.getWidth() <= static_cast<float>(rect.getWidth()) + 1.0f);
        // Al ancho normal el texto cabe entero en su área: el alto que pide el diseño es el del área (sin recortes ni
        // elipsis).
        CHECK(layout.getNumLines() >= 1);
        CHECK(static_cast<int>(std::ceil(layout.getHeight())) <= rect.getHeight());

        // A un ancho estrecho se parte en varias filas y sigue cabiendo en el lienzo, dentro de los márgenes. WS-163
        // (b): antes 420 px; con la columna fija (300 / 360 px) a la derecha, 420 px dejarían unos 100 px al lienzo: el
        // estrecho pasa al ancho mínimo con el que el lienzo conserva dos columnas de nodo (columna +
        // `minCanvasWidth`).
        s.view.setSize(chainSideWidth(d) + m.gap + minCanvasWidth(d), 640);
        const auto narrow = s.view.canvas().emptyHintRect();
        REQUIRE_FALSE(narrow.isEmpty());
        juce::TextLayout narrowLayout;
        narrowLayout.createLayout(a, static_cast<float>(narrow.getWidth()));
        CHECK(narrowLayout.getNumLines() >= 2);
        CHECK(narrowLayout.getWidth() <= static_cast<float>(narrow.getWidth()) + 1.0f);
        CHECK(static_cast<int>(std::ceil(narrowLayout.getHeight())) <= narrow.getHeight());
        CHECK(narrow.getX() >= m.margin);
        CHECK(narrow.getRight() <= s.view.getWidth() - m.margin);
        CHECK(narrow.getBottom() <= s.view.canvas().getHeight());
    }
}
