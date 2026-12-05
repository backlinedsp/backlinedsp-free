// WS-044: vista Cadena y su integracion en el Rack con widgets JUCE sin ventana, conectada a MockEngine. Solo ASCII.

#include "ChainTestSupport.h"
#include "SliderTestSupport.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/RackView.h"

#include <catch2/catch_test_macros.hpp>

#include <set>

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
    explicit Screen(MockEngine& e, ChannelId channel, Density d = Density::Normal, ThemeMode mode = ThemeMode::Dark)
        : engine(e), view(e)
    {
        view.setStyle(Theme(mode), d);
        view.setSize(1280, 720);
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

int edgeIndex(const ChainState& st, NodeId from, NodeId to, InputPort port = InputPort::Main)
{
    for (std::size_t i = 0; i < st.edges.size(); ++i)
        if (st.edges[i].from == from && st.edges[i].to == to && st.edges[i].port == port)
            return static_cast<int>(i);
    return -1;
}

bool hasRouting(const MockEngine& e, std::size_t channelIndex, Endpoint from, Endpoint to)
{
    for (const auto& c : e.session().channels[channelIndex].routing)
        if (c.from == from && c.to == to)
            return true;
    return false;
}

std::unique_ptr<MockEngine> graphEngine()
{
    auto s = makeSession();
    makeParallel(s.channels[1]);
    return std::make_unique<MockEngine>(s, EditionLimits::unlimited());
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ChainUI: los controles cumplen el objetivo tactil por densidad", "[ui][chain][touch]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        const int ctl = controlHeight(d);
        auto engine = makeEngine();
        REQUIRE(engine->addSend(ch(2), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
        Screen s(*engine, ch(2), d);
        for (auto* b :
             {&s.view.closeButton(), &s.view.previousButton(), &s.view.nextButton(), &s.view.toLinearButton(),
              &s.view.zoomInButton(), &s.view.zoomOutButton(), &s.view.addPluginButton(), &s.view.fitButton()})
        {
            // WS-142 (2026-11-11): «Rack» ya no está; «Volver a cadena» sólo en modo foco; el resto se ve.
            const bool expected = b == &s.view.closeButton()
                                      ? false
                                      : (b == &s.view.toLinearButton() ? s.view.state().canReturnToLinear : true);
            CHECK(b->isVisible() == expected);
            if (!b->isVisible())
                continue;
            CHECK(b->getHeight() >= ctl);
            CHECK(b->getWidth() >= ctl);
        }
        // WS-163 (b): antes se medía el panel lateral del envío (-1 dB, +1 dB, mute, pre, quitar); ahora la columna
        // «Salida y envíos»: «Va a», el fader y su valor, y por cada bus Post/Pre, M, «->», quitar, valor y fader.
        auto& column = s.view.column();
        REQUIRE(column.isVisible());
        auto* row = column.rowFor(ch(3));
        REQUIRE(row != nullptr);
        REQUIRE(row->data().exists());
        const std::vector<juce::Component*> controls{&column.routeCell(),
                                                     &column.faderSlider(),
                                                     &column.faderValueButton(),
                                                     &row->pre,
                                                     &row->mute,
                                                     &row->open,
                                                     &row->remove,
                                                     &row->value,
                                                     &row->fader};
        for (auto* c : controls)
        {
            CHECK(c->isVisible());
            CHECK(c->getHeight() >= ctl);
            CHECK(c->getWidth() >= ctl);
        }
        // El panel lateral de un plugin: todos sus botones miden al menos un objetivo.
        s.view.selectNode(plNode(3));
        REQUIRE(s.view.sidePanelVisible());
        REQUIRE(s.view.sidePanel().buttonCount() >= 2);
        for (int i = 0; i < s.view.sidePanel().buttonCount(); ++i)
            CHECK(s.view.sidePanel().button(i)->getHeight() >= ctl);
        // El lienzo nunca es mas pequeno que su contenido (hay scroll en los dos ejes) y los puertos miden un objetivo.
        CHECK(s.view.canvas().getWidth() >= s.view.canvas().contentWidth());
        CHECK(s.view.canvas().getHeight() >= s.view.canvas().contentHeight());
        for (const auto& box : s.view.geometry().boxes)
            if (!box.outZone.empty())
            {
                CHECK(box.outZone.w >= ctl);
                CHECK(box.outZone.h >= ctl);
            }
    }
}

TEST_CASE_METHOD(JuceFixture, "ChainUI: conectar en dos toques crea el cable", "[ui][chain]")
{
    auto engine = makeEngine();
    REQUIRE(engine->disconnect(ch(2), epPlugin(3), epPlugin(4), InputPort::Main) == CommandResult::Ok);
    Screen s(*engine, ch(2));

    s.view.tapOutPort(plNode(3));
    CHECK(s.view.connecting());
    CHECK(s.view.connectSource() == plNode(3));
    s.view.tapInPort(plNode(4), InputPort::Main);
    CHECK_FALSE(s.view.connecting());
    CHECK(s.last == CommandResult::Ok);
    CHECK(hasRouting(*engine, 1, epPlugin(3), epPlugin(4)));
    CHECK(edgeIndex(s.view.state(), plNode(3), plNode(4)) >= 0);
    CHECK(s.view.state().shape == ChannelShape::Linear);
    CHECK(s.view.state().canReturnToLinear);
}

TEST_CASE_METHOD(JuceFixture, "ChainUI: los toques en el lienzo usan las zonas de la geometria", "[ui][chain]")
{
    auto engine = makeEngine();
    REQUIRE(engine->disconnect(ch(2), epPlugin(3), epPlugin(4), InputPort::Main) == CommandResult::Ok);
    Screen s(*engine, ch(2));
    // La geometria se recalcula en cada cambio de estado: se vuelve a pedir antes de cada toque.
    const auto box = [&](NodeId id)
    {
        const auto* b = s.view.geometry().find(id);
        REQUIRE(b != nullptr);
        return *b;
    };
    // Tocar la entrada sin salida previa no hace nada (y lo explica).
    s.view.tapCanvas(box(plNode(4)).inMainPoint.x, box(plNode(4)).inMainPoint.y);
    CHECK_FALSE(s.view.connecting());
    CHECK(s.status.isNotEmpty());
    s.view.tapCanvas(box(plNode(3)).outPoint.x, box(plNode(3)).outPoint.y);
    REQUIRE(s.view.connecting());
    s.view.tapCanvas(box(plNode(4)).inMainPoint.x, box(plNode(4)).inMainPoint.y);
    CHECK(hasRouting(*engine, 1, epPlugin(3), epPlugin(4)));

    // Con un borrador abierto, tocar el cuerpo de un nodo que admite entrada conecta ahi.
    REQUIRE(engine->disconnect(ch(2), epPlugin(4), epPre(), InputPort::Main) == CommandResult::Ok);
    s.view.tapCanvas(box(plNode(4)).outPoint.x, box(plNode(4)).outPoint.y);
    REQUIRE(s.view.connecting());
    const auto pre = box(preNode(2));
    s.view.tapCanvas(pre.rect.x + pre.rect.w / 2, pre.rect.y + pre.rect.h - 6);
    CHECK(hasRouting(*engine, 1, epPlugin(4), epPre()));
}

TEST_CASE_METHOD(JuceFixture, "ChainUI: tocar vacio o Escape cancela la conexion", "[ui][chain]")
{
    auto engine = makeEngine();
    Screen s(*engine, ch(2));
    s.view.tapOutPort(plNode(3));
    REQUIRE(s.view.connecting());
    s.view.tapCanvas(1, 1);
    CHECK_FALSE(s.view.connecting());

    s.view.tapOutPort(plNode(3));
    REQUIRE(s.view.connecting());
    CHECK(s.view.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK_FALSE(s.view.connecting());
    CHECK_FALSE(s.view.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey))); // nada que cancelar

    // Tocar la misma salida otra vez tambien la anula; el pre y la salida del canal no tienen cable de salida.
    s.view.tapOutPort(plNode(3));
    s.view.tapOutPort(plNode(3));
    CHECK_FALSE(s.view.connecting());
    s.view.tapOutPort(preNode(2));
    CHECK_FALSE(s.view.connecting());
    CHECK(engine->commandCount() == 0);
}

TEST_CASE_METHOD(JuceFixture, "ChainUI: el menu del nodo es un panel propio con sus acciones", "[ui][chain][menu]")
{
    auto engine = makeEngine();
    Screen s(*engine, ch(2));
    s.view.openMenu(plNode(3));
    REQUIRE(s.view.overlayOpen());
    CHECK(s.view.selectedNode() == NodeId{}); // WS-210: antes == plNode(3); «...» ya no selecciona (ni abre el panel)
    CHECK_FALSE(s.view.sidePanelVisible());
    std::set<std::string> ids;
    for (const auto& e : s.view.overlayEntries())
        ids.insert(e.id);
    CHECK(ids.count("bypass") == 1);
    CHECK(ids.count("parallel-with") == 1); // WS-203
    CHECK(ids.count("plugin-after") == 1);
    CHECK(ids.count("sum-after") == 0); // ya no hay «Añadir suma tras este plugin»
    CHECK(ids.count("remove-plugin") == 1);
    CHECK_FALSE(s.view.chooseEntry("no-existe"));

    REQUIRE(s.view.chooseEntry("bypass"));
    CHECK_FALSE(s.view.overlayOpen());
    CHECK(s.engine.session().plugins[2].bypass);
    CHECK(s.view.state().findNode(plNode(3))->bypass);

    s.view.openMenu(plNode(3));
    CHECK(s.view.overlayEntries().front().text == "Quitar bypass");
    s.view.closeOverlay();
    CHECK_FALSE(s.view.overlayOpen());

    // WS-203: «+ Rama en paralelo» y «+ Plugin detrás» piden la biblioteca con la colocación y no crean ninguna suma.
    std::optional<PluginPlace> asked;
    ChannelId askedChannel;
    s.view.onRequestAddPlugin = [&](ChannelId c, std::optional<PluginPlace> p)
    {
        askedChannel = c;
        asked = p;
    };
    s.view.openMenu(plNode(3));
    REQUIRE(s.view.chooseEntry("parallel-with"));
    REQUIRE(asked.has_value());
    CHECK(askedChannel == ch(2));
    CHECK(asked->kind == PluginPlace::Kind::ParallelWith);
    CHECK(asked->anchor == epPlugin(3));
    CHECK(s.view.awaitingNewPlugin());
    s.view.cancelAddPlugin();
    asked.reset();
    s.view.openMenu(plNode(3));
    REQUIRE(s.view.chooseEntry("plugin-after"));
    REQUIRE(asked.has_value());
    CHECK(asked->kind == PluginPlace::Kind::After);
    CHECK(asked->anchor == epPlugin(3));
    s.view.cancelAddPlugin();
    CHECK(s.view.state().findNode(makeNodeId(NodeSpace::Host, 1)) == nullptr); // ninguna suma suelta
    s.view.onRequestAddPlugin = nullptr;

    s.view.openMenu(plNode(4));
    REQUIRE(s.view.chooseEntry("remove-plugin"));
    CHECK(s.view.state().findNode(plNode(4)) == nullptr);
    CHECK(s.engine.session().channels[1].chain.size() == 1);
}

TEST_CASE_METHOD(JuceFixture, "ChainUI: crear un envio desde la fila de la columna y ajustar su nivel",
                 "[ui][chain][send]")
{
    auto engine = makeEngine();
    Screen s(*engine, ch(1));
    // WS-163 (b): antes el envío se creaba con el botón «Envío» de la barra (pre o post, destino) y se ajustaba con el
    // panel lateral (-1 dB, +1 dB, mute, pre, quitar). Ahora cada bus tiene una fila en la columna: una fila sin envío
    // está a -inf y se crea al soltar su fader, con ese nivel.
    auto& column = s.view.column();
    REQUIRE(column.isVisible());
    REQUIRE(column.rowCount() == 1); // un bus: «3 Bus FX»
    auto* row = column.rowFor(ch(3));
    REQUIRE(row != nullptr);
    CHECK(row->data().busName == "3 Bus FX");
    CHECK_FALSE(row->data().exists());
    CHECK(row->data().gainDb == kMinDb);
    CHECK(s.engine.state().channels[0].sends.empty());

    // Arrastrar (incluso pasando por 0 dB) no crea nada; soltar crea UN envío post-fader con el nivel soltado.
    const auto x = [&](float db) { return row->fader.xForDb(db); };
    row->fader.pressAt(x(row->fader.valueDb()));
    row->fader.dragAt(x(0.0f));
    row->fader.dragAt(x(-12.0f));
    CHECK(s.engine.state().channels[0].sends.empty());
    row->fader.releaseAt(x(-12.0f));
    REQUIRE(s.engine.state().channels[0].sends.size() == 1);
    const auto created = s.engine.state().channels[0].sends.front();
    CHECK(created.toBus == ch(3));
    CHECK_FALSE(created.pre);
    CHECK_FALSE(created.mute);
    CHECK(std::abs(created.gainDb + 12.0f) < 0.05f);
    CHECK(row->data().exists());

    // Mover el fader de una fila con envío cambia su nivel (no crea otro).
    dragSliderToX(row->fader, x(-6.0f));
    REQUIRE(s.engine.state().channels[0].sends.size() == 1);
    CHECK(std::abs(s.engine.state().channels[0].sends.front().gainDb + 6.0f) < 0.05f);

    // M, Post/Pre y quitar.
    row->mute.onClick();
    CHECK(s.engine.state().channels[0].sends.front().mute);
    row->mute.onClick();
    CHECK_FALSE(s.engine.state().channels[0].sends.front().mute);
    CHECK(row->pre.text() == "Post");
    row->pre.onClick();
    CHECK(s.engine.state().channels[0].sends.front().pre);
    CHECK(row->pre.text() == "Pre");
    row->remove.onClick();
    CHECK(s.engine.state().channels[0].sends.empty());
    CHECK_FALSE(row->data().exists());
    CHECK(row->data().gainDb == kMinDb);

    // El valor tecleable: el campo propio de la vista, con su validación; aceptar crea el envío con ese nivel.
    s.view.openLevelEntry(ch(3));
    REQUIRE(s.view.levelEntry().isOpen());
    s.view.levelEntry().setName("hola");
    CHECK_FALSE(s.view.levelEntry().submit());
    CHECK(s.view.levelEntry().error().isNotEmpty());
    CHECK(s.engine.state().channels[0].sends.empty());
    s.view.levelEntry().setName("-9,5");
    CHECK(s.view.levelEntry().submit());
    REQUIRE(s.engine.state().channels[0].sends.size() == 1);
    CHECK(s.engine.state().channels[0].sends.front().gainDb == -9.5f);
}

TEST_CASE_METHOD(JuceFixture, "ChainUI: con SHOW los comandos de routing se atenuan y se rechazan, el nivel no",
                 "[ui][chain][show]")
{
    auto engine = makeEngine();
    REQUIRE(engine->addSend(ch(2), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
    REQUIRE(engine->disconnect(ch(2), epPlugin(3), epPlugin(4), InputPort::Main) == CommandResult::Ok);
    Screen s(*engine, ch(2));
    CHECK_FALSE(s.view.showLocked());
    CHECK(s.view.addPluginButton().getAlpha() == 1.0f);

    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    CHECK(s.view.showLocked());
    CHECK(s.view.addPluginButton().getAlpha() < 1.0f);
    CHECK(s.view.toLinearButton().getAlpha() < 1.0f);

    // Conectar: el motor responde "bloqueado" y el cable no se crea.
    s.view.tapOutPort(plNode(3));
    s.view.tapInPort(plNode(4), InputPort::Main);
    CHECK(s.last == CommandResult::Locked);
    CHECK_FALSE(hasRouting(*engine, 1, epPlugin(3), epPlugin(4)));
    s.view.addPluginButton().onClick(); // sin biblioteca: el motor simulado responde «bloqueado»
    CHECK(s.last == CommandResult::Locked);
    CHECK(s.view.state().sends.size() == 1);

    // El menu del nodo sigue abriendose: bypass operativo, el resto atenuado.
    s.view.openMenu(plNode(3));
    REQUIRE(s.view.overlayOpen());
    CHECK_FALSE(s.view.overlayEntries()[0].dimmed);
    CHECK(s.view.overlayEntries()[1].dimmed);
    s.view.closeOverlay();

    // El nivel del envio es un control continuo: sigue funcionando. WS-163 (b): antes con el «-1 dB» del panel del
    // envío; ahora con el fader de su fila en la columna.
    auto* row = s.view.column().rowFor(ch(3));
    REQUIRE(row != nullptr);
    REQUIRE(row->data().exists());
    s.last =
        CommandResult::NoChange; // el nivel que sale bien no avisa: lo que no puede pasar es que el motor lo rechace
    dragSliderToX(row->fader, row->fader.xForDb(-1.0f));
    CHECK(s.last != CommandResult::Locked);
    CHECK(std::abs(s.view.state().sends.front().gainDb + 1.0f) < 0.05f);
}

TEST_CASE_METHOD(JuceFixture, "ChainUI: seleccionar un cable y quitarlo (el lienzo ya no tiene cables fijos)",
                 "[ui][chain]")
{
    auto engine = makeEngine();
    Screen s(*engine, ch(2));
    const int idx = edgeIndex(s.view.state(), plNode(3), plNode(4));
    REQUIRE(idx >= 0);
    s.view.selectEdge(idx);
    CHECK(s.view.selectedEdge() == idx);
    REQUIRE(s.view.sidePanelVisible());
    CHECK(s.view.sidePanel().buttonCount() == 1);

    // Un cable fijo no se quita. WS-163 (a): antes se probaba con pre -> fader, que ya no se dibuja. WS-163 (c): el
    // último cable fijo que quedaba en el lienzo era el del envío que llega a un bus hacia su Entrada, y esos envíos
    // ya no son cables del lienzo («RECIBE DE»): ningún canal, ni un bus con envíos, tiene un cable fijo que tocar.
    REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
    for (const std::uint32_t channel : {1u, 2u, 3u, 4u})
    {
        s.view.setChannel(ch(channel));
        INFO(channel);
        CHECK(std::none_of(s.view.state().edges.begin(), s.view.state().edges.end(),
                           [](const ChainEdgeView& e) { return e.fixed; }));
    }
    s.view.setChannel(ch(2));

    s.view.selectEdge(edgeIndex(s.view.state(), plNode(3), plNode(4)));
    s.view.removeSelectedEdge();
    CHECK(edgeIndex(s.view.state(), plNode(3), plNode(4)) < 0);
    CHECK(s.view.selectedEdge() == -1);
    CHECK(s.view.state().shape == ChannelShape::NotAChain);

    // Tocar un cable en el lienzo lo selecciona.
    const int toPre = edgeIndex(s.view.state(), plNode(4), preNode(2));
    REQUIRE(toPre >= 0);
    const auto from = *s.view.geometry().find(plNode(4));
    const auto to = *s.view.geometry().find(preNode(2));
    s.view.tapCanvas((from.outPoint.x + to.inMainPoint.x) / 2, (from.outPoint.y + to.inMainPoint.y) / 2);
    CHECK(s.view.selectedEdge() == toPre);
}

TEST_CASE_METHOD(JuceFixture, "ChainUI: Volver a cadena solo se ofrece si el routing es una cadena", "[ui][chain]")
{
    auto engine = graphEngine();
    Screen s(*engine, ch(2));
    CHECK(s.view.toLinearButton().getAlpha() < 1.0f);
    s.view.toLinearButton().onClick();
    CHECK(s.status.contains("No se puede volver a cadena"));
    CHECK(s.view.state().freeForm);

    // Se deja como cadena: in -> pl3 -> pl4 -> pre.
    REQUIRE(engine->disconnect(ch(2), epIn(), epPlugin(4), InputPort::Main) == CommandResult::Ok);
    REQUIRE(engine->disconnect(ch(2), epPlugin(3), epPre(), InputPort::Main) == CommandResult::Ok);
    REQUIRE(engine->connect(ch(2), epPlugin(3), epPlugin(4), InputPort::Main) == CommandResult::Ok);
    CHECK(s.view.state().shape == ChannelShape::Linear);
    CHECK(s.view.toLinearButton().getAlpha() == 1.0f);
    s.view.toLinearButton().onClick();
    CHECK(s.last == CommandResult::Ok);
    CHECK_FALSE(s.view.state().freeForm);
    CHECK(engine->session().channels[1].routing.empty());
    s.view.toLinearButton().onClick(); // ya es lineal
    CHECK(s.status.contains("ya es una cadena lineal"));
}

TEST_CASE_METHOD(JuceFixture, "ChainUI: el zoom se cambia con botones y nunca baja de 100 por ciento", "[ui][chain]")
{
    auto engine = graphEngine();
    Screen s(*engine, ch(2));
    const int w0 = s.view.canvas().contentWidth();
    CHECK(s.view.zoomLevel() == 0);
    s.view.zoomOutButton().onClick();
    CHECK(s.view.zoomLevel() == 0);
    s.view.zoomInButton().onClick();
    CHECK(s.view.zoomLevel() == 1);
    CHECK(s.view.canvas().contentWidth() > w0);
    s.view.zoomInButton().onClick();
    s.view.zoomInButton().onClick();
    CHECK(s.view.zoomLevel() == 2);
    s.view.setZoomLevel(0);
    CHECK(s.view.canvas().contentWidth() == w0);
}

TEST_CASE_METHOD(JuceFixture, "ChainUI: cambiar de canal y mostrar un bus con sus envios", "[ui][chain]")
{
    auto engine = makeEngine();
    REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
    REQUIRE(engine->addSend(ch(2), SendTarget::toBus(ch(3)), true) == CommandResult::Ok);
    Screen s(*engine, ch(1));
    CHECK(s.view.channel() == ch(1));
    s.view.stepChannel(+1);
    CHECK(s.view.channel() == ch(2));
    s.view.nextButton().onClick();
    CHECK(s.view.channel() == ch(3));
    CHECK(s.view.state().isBus);
    // WS-163 (c): los dos envíos que llegan al bus ya no son bloques del lienzo (eran 2 «Otro canal»): la Entrada del
    // bus dice «RECIBE DE · 2 canales».
    int externals = 0;
    for (const auto& n : s.view.state().nodes)
        if (n.kind == ChainNodeKind::External)
            ++externals;
    CHECK(externals == 0);
    CHECK(s.view.state().findNode(inNode(3))->label == "RECIBE DE \xC2\xB7 2 canales");
    s.view.previousButton().onClick();
    CHECK(s.view.channel() == ch(2));
    s.view.stepChannel(-5);
    CHECK(s.view.channel() == ch(1));
    s.view.stepChannel(-1);
    CHECK(s.view.channel() == ch(1));

    bool closed = false;
    s.view.onClose = [&] { closed = true; };
    s.view.closeButton().onClick();
    CHECK(closed);
}

TEST_CASE_METHOD(JuceFixture, "ChainUI: el lienzo se pinta en las cuatro combinaciones de densidad y tema",
                 "[ui][chain][paint]")
{
    for (const auto d : {Density::Normal, Density::Touch})
        for (const auto mode : {ThemeMode::Dark, ThemeMode::Light})
        {
            auto s0 = makeSession();
            makeParallel(s0.channels[1]);
            s0.channels[1].routing.push_back(link(epOther(1), epPlugin(3), InputPort::Sidechain));
            MockEngine engine(s0, EditionLimits::unlimited());
            REQUIRE(engine.addSend(ch(2), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
            Screen s(engine, ch(2), d, mode);
            s.view.tapOutPort(inNode(2)); // el borrador resalta los destinos
            const auto image = s.view.createComponentSnapshot(s.view.getLocalBounds(), true, 1.0f);
            REQUIRE(image.isValid());
            CHECK(image.getWidth() == 1280);
            std::set<juce::uint32> colours;
            for (int y = 0; y < image.getHeight(); y += 23)
                for (int x = 0; x < image.getWidth(); x += 29)
                    colours.insert(image.getPixelAt(x, y).getARGB());
            CHECK(colours.size() > 4); // hay nodos, cables y texto: no es un lienzo vacio
        }
}

TEST_CASE_METHOD(JuceFixture, "RackGrafo: un canal no lineal lleva icono, cadena de solo lectura y motivo",
                 "[ui][rack][chain]")
{
    auto engine = graphEngine();
    RackView rack(*engine, {Density::Normal, ThemeMode::Dark, false});
    rack.setSize(1280, 800);
    REQUIRE(rack.columnCount() == 4);
    auto* graphColumn = rack.column(1);
    CHECK(graphColumn->graphIcon().isVisible());
    CHECK_FALSE(rack.column(0)->graphIcon().isVisible());
    CHECK(graphColumn->graphIcon().getHeight() >= 44);
    CHECK(graphColumn->graphIcon().getWidth() >= 44);
    CHECK(graphColumn->view().shape == ChannelShape::Parallel);
    CHECK(graphColumn->view().shapeReason == "ramas en paralelo");

    // WS-075: la tira de un canal grafo no ofrece la zona "Anadir plugin" (se edita en la vista Cadena); la lineal si.
    CHECK_FALSE(graphColumn->addZone().isVisible());
    CHECK(rack.column(0)->addZone().isVisible());

    // Tocar el icono abre la vista Cadena en ese canal.
    CHECK_FALSE(rack.chainVisible());
    graphColumn->graphIcon().onClick();
    REQUIRE(rack.chainVisible());
    CHECK(rack.chainView()->channel() == ch(2));
    CHECK(rack.chainView()->state().shape == ChannelShape::Parallel);
    CHECK_FALSE(rack.snapshotsVisible());
    CHECK_FALSE(rack.ioVisible());

    // Y volver al Rack cierra la vista.
    rack.chainView()->closeButton().onClick();
    CHECK_FALSE(rack.chainVisible());
}

TEST_CASE_METHOD(JuceFixture, "RackGrafo: acciones de vista y la barra abren y cierran la Cadena", "[ui][rack][chain]")
{
    auto engine = graphEngine();
    RackView rack(*engine, {Density::Normal, ThemeMode::Dark, false});
    rack.setSize(1280, 800);
    CHECK(rack.runAction("view:chain:ch3") == "ok");
    REQUIRE(rack.chainVisible());
    CHECK(rack.chainView()->channel() == ch(3));
    CHECK(rack.runAction("view:io") == "ok"); // otra pantalla la oculta
    CHECK_FALSE(rack.chainVisible());
    CHECK(rack.runAction("view:chain") == "ok"); // sin canal: conserva el ultimo
    CHECK(rack.chainView()->channel() == ch(3));
    CHECK(rack.runAction("view:rack") == "ok");
    CHECK_FALSE(rack.chainVisible());

    // El modo "Cadena" de la franja abre el primer canal grafo (ch2).
    bool found = false;
    for (auto* c : rack.getChildren())
        if (auto* bar = dynamic_cast<RackModeBar*>(c))
        {
            found = true;
            bar->modeButton(Mode::Chain).onClick();
        }
    REQUIRE(found);
    REQUIRE(rack.chainVisible());
    CHECK(rack.chainView()->channel() == ch(2));

    // Las acciones de la vista Cadena pasan por el mismo camino que los toques.
    CHECK(rack.runAction("chain:select:pl3") == "ok");
    CHECK(rack.chainView()->selectedNode() == plNode(3));
    CHECK(rack.runAction("chain:menu:pl3") == "ok");
    CHECK(rack.chainView()->overlayOpen());
    CHECK(rack.runAction("chain:pick:bypass") == "ok");
    CHECK(engine->session().plugins[2].bypass);
    CHECK(rack.runAction("chain:pick:nada") == "sin panel o entrada");
    CHECK(rack.runAction("chain:out:pl3") == "ok");
    CHECK(rack.chainView()->connecting());
    CHECK(rack.runAction("chain:cancel") == "ok");
    CHECK_FALSE(rack.chainView()->connecting());
    CHECK(rack.runAction("chain:rarisima") == "accion desconocida");
}

TEST_CASE_METHOD(JuceFixture, "RackGrafo: el envio a sidechain se dibuja en el origen y como insignia en el destino",
                 "[ui][rack][chain]")
{
    auto engine = makeEngine();
    RackView rack(*engine, {Density::Normal, ThemeMode::Dark, false});
    rack.setSize(1280, 800);
    const auto before = rack.column(0)->requiredHeight();
    REQUIRE(engine->addSend(ch(1), SendTarget::toSidechain(pl(3)), false) == CommandResult::Ok);

    auto* origin = rack.column(0);
    CHECK(origin->view().sends.size() == 1);
    CHECK(origin->view().sends[0].text == "\xE2\x86\x92 Key de Comp bajo \xC2\xB7 2 Bajo");
    // WS-205: el pie de la tira enseña sólo los envíos a buses; una key (`toSidechain`) se ve en el compresor, así que
    // no hay fila de envíos ni altura de más.
    CHECK(origin->requiredHeight() == before);
    CHECK_FALSE(origin->sendsRow().isVisible());
    CHECK(origin->routeRow().isVisible());
    CHECK(origin->view().shape == ChannelShape::Linear); // el envio no la vuelve un grafo
    CHECK_FALSE(origin->graphIcon().isVisible());

    auto* dest = rack.column(1);
    CHECK(dest->view().slots[0].scBadge == "KEY \xE2\x86\x90 1 Voz");
    CHECK(dest->view().slots[1].scBadge.empty());

    // Con un envío a un bus sí hay zona de envíos en el pie y tocarla abre la Cadena del canal de origen.
    REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
    origin = rack.column(0);
    CHECK(origin->requiredHeight() == before); // el pie es una sola fila: los envios no suman altura (WS-205)
    REQUIRE(origin->sendsRow().isVisible());
    CHECK(origin->sendsRow().text().startsWith(juce::String::fromUTF8("\xE2\x86\x97 Bus FX")));
    bool opened = false;
    origin->onOpenChain = [&](ChannelId id) { opened = id == ch(1); };
    origin->sendsRow().onClick();
    CHECK(opened);
}

// ---------------------------------------------------------------------------------------------------------------------
// WS-044 (b): "+ Plugin" por la biblioteca, "Abrir", pre/post del envio y "Ajustar a pantalla"
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ChainB: Abrir en el panel de un plugin pide su pantalla y solo ahi", "[ui][chain][b]")
{
    auto engine = makeEngine();
    Screen s(*engine, ch(1));
    PluginId opened;
    s.view.onOpenPlugin = [&](PluginId id) { opened = id; };

    s.view.selectNode(plNode(2));
    REQUIRE(s.view.sidePanelVisible());
    REQUIRE(s.view.sidePanel().buttonCount() > 0);
    CHECK(s.view.sidePanel().button(0)->text() == "Abrir");
    CHECK(s.view.sidePanel().button(0)->getHeight() >= controlHeight(Density::Normal));
    s.view.sidePanel().button(0)->onClick();
    CHECK(opened == pl(2));

    // Un nodo que no es plugin no ofrece "Abrir".
    s.view.selectNode(preNode(1));
    for (int i = 0; i < s.view.sidePanel().buttonCount(); ++i)
        CHECK(s.view.sidePanel().button(i)->text() != "Abrir");

    // Sin enlace con la pantalla del plugin, avisa en la barra de estado en vez de callar.
    Screen lone(*engine, ch(1));
    lone.view.selectNode(plNode(1));
    lone.view.sidePanel().button(0)->onClick();
    CHECK(lone.status.isNotEmpty());
}

TEST_CASE_METHOD(JuceFixture, "ChainB: la fila del envio cambia la toma pre/post y SHOW la bloquea con el motivo",
                 "[ui][chain][b]")
{
    auto engine = makeEngine();
    REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
    Screen s(*engine, ch(1));
    // WS-163 (b): antes el botón «Pasar a pre-fader» del panel lateral del envío; ahora el botón Post/Pre de su fila.
    auto* row = s.view.column().rowFor(ch(3));
    REQUIRE(row != nullptr);
    REQUIRE(row->data().exists());
    CHECK(row->pre.text() == "Post");
    row->pre.onClick();
    CHECK(s.last == CommandResult::Ok);
    CHECK(s.view.state().sends.front().pre);
    CHECK(row->pre.text() == "Pre");
    row->pre.onClick();
    CHECK_FALSE(s.view.state().sends.front().pre);

    // Con SHOW la toma es routing: atenuado, dice el motivo y no manda nada.
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    s.view.refresh();
    s.last = CommandResult::NoChange;
    s.status = {};
    CHECK(row->pre.getAlpha() < 1.0f);
    row->pre.onClick();
    CHECK(s.last == CommandResult::NoChange); // ninguna orden
    CHECK(s.status == juce::String::fromUTF8(routingShowReason().c_str()));
    CHECK_FALSE(s.view.state().sends.front().pre);
}

TEST_CASE_METHOD(JuceFixture, "ChainB: Ajustar a pantalla elige el mayor zoom que cabe", "[ui][chain][b]")
{
    auto engine = makeEngine();
    Screen s(*engine, ch(4)); // canal casi vacio: cabe incluso a 150 % (WS-080: nodos de 6 x ctl, 2100 px bastan)
    s.view.setSize(2100, 900);
    s.view.fitButton().onClick();
    CHECK(s.view.zoomLevel() >= 1);
    CHECK_FALSE(s.view.overview());
    CHECK(s.status.contains("ajustada")); // WS-200: «Cadena ajustada a la pantalla»
    CHECK(s.view.fitButton().getHeight() >= controlHeight(Density::Normal));
}

TEST_CASE_METHOD(JuceFixture, "ChainB: si no cabe a 100 % Ajustar pasa a vista general y tocar un nodo vuelve",
                 "[ui][chain][b]")
{
    auto engine = makeEngine();
    Screen s(*engine, ch(1));
    s.view.setSize(900, 420);
    s.view.fitButton().onClick();
    REQUIRE(s.view.overview());
    CHECK(s.view.zoomFactor() < 1.0);
    CHECK(s.view.zoomFactor() >= kMinOverviewZoom);
    CHECK(s.view.geometry().zoom == s.view.zoomFactor());
    CHECK(s.status.contains("Vista general"));
    CHECK(s.view.zoomOutButton().getAlpha() < 1.0f); // ya no se puede alejar mas
    const auto before = s.view.zoomFactor();
    s.view.zoomOutButton().onClick();
    CHECK(s.view.zoomFactor() == before);

    // Un toque sobre un puerto o el boton "..." cuenta como tocar el nodo (en esa escala medirian menos de un dedo).
    const auto* box = s.view.geometry().find(plNode(1));
    REQUIRE(box != nullptr);
    const auto hit = s.view.canvas().hitAt({box->outZone.x + box->outZone.w / 2, box->outZone.y + box->outZone.h / 2});
    CHECK(hit.kind == HitKind::Node);
    CHECK(hit.node == plNode(1));
    s.view.tapCanvas(box->menuButton.x + 2, box->menuButton.y + 2);
    CHECK_FALSE(s.view.overlayOpen()); // el menu no se abre en la vista general
    CHECK_FALSE(s.view.overview());    // volvio a 100 %
    CHECK(s.view.zoomFactor() == 1.0);
    CHECK(s.view.selectedNode() == plNode(1));
    CHECK(s.view.sidePanelVisible());
    CHECK_FALSE(s.view.connecting());
}

TEST_CASE_METHOD(JuceFixture, "ChainB: en la vista general + acerca a 100 % y los puertos vuelven", "[ui][chain][b]")
{
    auto engine = makeEngine();
    Screen s(*engine, ch(1));
    s.view.setSize(900, 420);
    s.view.fitButton().onClick();
    REQUIRE(s.view.overview());
    s.view.zoomInButton().onClick();
    CHECK_FALSE(s.view.overview());
    CHECK(s.view.zoomFactor() == 1.0);
    const auto* box = s.view.geometry().find(plNode(1));
    REQUIRE(box != nullptr);
    const auto hit = s.view.canvas().hitAt({box->outZone.x + box->outZone.w / 2, box->outZone.y + box->outZone.h / 2});
    CHECK(hit.kind == HitKind::OutPort);

    // Un grafo que no cabe ni al minimo se queda en el minimo y avisa de que hay que desplazarlo.
    Screen tiny(*engine, ch(1));
    tiny.view.setSize(300, 200);
    tiny.view.fitButton().onClick();
    CHECK(tiny.view.overview());
    CHECK(tiny.view.zoomFactor() == kMinOverviewZoom);
    CHECK(tiny.status.contains("mayor"));
}

TEST_CASE_METHOD(JuceFixture, "ChainB: el boton + Plugin pide la biblioteca; sin ella anade uno de relleno",
                 "[ui][chain][b]")
{
    auto engine = makeEngine();
    Screen s(*engine, ch(4));
    // Sin enlace con la biblioteca: comportamiento de (a).
    const auto before = engine->session().plugins.size();
    s.view.addPluginButton().onClick();
    CHECK(engine->session().plugins.size() == before + 1);

    // Con enlace: no carga nada, avisa a quien lo envuelve y queda esperando.
    ChannelId asked;
    std::optional<PluginPlace> askedPlace{PluginPlace{}};
    s.view.onRequestAddPlugin = [&](ChannelId id, std::optional<PluginPlace> place)
    {
        asked = id;
        askedPlace = place;
    };
    s.view.addPluginButton().onClick();
    CHECK(asked == ch(4));
    CHECK_FALSE(askedPlace.has_value()); // WS-203: el botón «Plugin» no lleva colocación; la decide el Rack
    CHECK(s.view.awaitingNewPlugin());
    CHECK(engine->session().plugins.size() == before + 1);

    // En SHOW responde Locked sin pedir la biblioteca.
    asked = ChannelId{};
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    s.view.refresh();
    s.view.cancelAddPlugin();
    s.view.addPluginButton().onClick();
    CHECK(s.last == CommandResult::Locked);
    CHECK_FALSE(asked.isValid());
    CHECK_FALSE(s.view.awaitingNewPlugin());
}

namespace
{
struct LibraryRack
{
    explicit LibraryRack(MockEngine& e) : engine(e), rack(e, RackViewOptions{Density::Normal, ThemeMode::Dark, false})
    {
        rack.setPluginLibrary(&e, {});
        rack.setSize(1280, 760);
    }
    MockEngine& engine;
    RackView rack;
};
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ChainB: + Plugin abre la biblioteca, elige y vuelve a la Cadena con el plugin seleccionado",
                 "[ui][chain][b][flow]")
{
    auto engine = makeEngine();
    LibraryRack r(*engine);
    REQUIRE(r.rack.runAction("view:chain:ch1") == "ok");
    auto* chain = r.rack.chainView();
    REQUIRE(chain != nullptr);
    const auto before = engine->session().channels[0].chain.size();

    chain->addPluginButton().onClick();
    REQUIRE(r.rack.pluginsVisible());
    CHECK_FALSE(r.rack.chainVisible());
    const auto& target = r.rack.pluginsView()->pickTarget();
    REQUIRE(target.has_value());
    CHECK(target->channel == ch(1));
    CHECK(target->gap == static_cast<int>(before)); // al final de la cadena
    CHECK(engine->session().channels[0].chain.size() == before);

    CHECK(r.rack.runAction("plugins:select:3") == "ok");
    CHECK(r.rack.runAction("plugins:pick") == "ok");
    CHECK_FALSE(r.rack.pluginsVisible());
    REQUIRE(r.rack.chainVisible()); // vuelve a la Cadena, no al Rack
    CHECK(chain->channel() == ch(1));
    REQUIRE(engine->session().channels[0].chain.size() == before + 1);
    const auto added = engine->session().channels[0].chain.back();
    CHECK(chain->selectedNode() == plNode(added.value));
    CHECK_FALSE(chain->awaitingNewPlugin());
}

TEST_CASE_METHOD(JuceFixture, "ChainB: cerrar la biblioteca sin elegir vuelve a la Cadena y no selecciona nada",
                 "[ui][chain][b][flow]")
{
    auto engine = makeEngine();
    LibraryRack r(*engine);
    r.rack.runAction("view:chain:ch2");
    auto* chain = r.rack.chainView();
    chain->addPluginButton().onClick();
    REQUIRE(r.rack.pluginsVisible());
    r.rack.pluginsView()->onClose();
    CHECK_FALSE(r.rack.pluginsVisible());
    CHECK(r.rack.chainVisible());
    CHECK_FALSE(chain->awaitingNewPlugin());
    CHECK(chain->selectedNode().value == 0);

    // La biblioteca abierta desde la barra (no desde la Cadena) vuelve al Rack, como siempre.
    r.rack.runAction("view:rack");
    r.rack.showPlugins(true);
    r.rack.pluginsView()->onClose();
    CHECK_FALSE(r.rack.chainVisible());
}

TEST_CASE_METHOD(JuceFixture, "ChainB: Abrir muestra la pantalla del plugin y al cerrarla vuelve a la Cadena",
                 "[ui][chain][b][flow]")
{
    auto engine = makeEngine();
    LibraryRack r(*engine);
    r.rack.runAction("view:chain:ch1");
    auto* chain = r.rack.chainView();
    chain->selectNode(plNode(2));
    REQUIRE(chain->sidePanelVisible());
    chain->sidePanel().button(0)->onClick(); // Abrir
    REQUIRE(r.rack.pluginScreenVisible());
    CHECK_FALSE(r.rack.chainVisible());
    r.rack.pluginScreen()->onClose();
    CHECK_FALSE(r.rack.pluginScreenVisible());
    REQUIRE(r.rack.chainVisible());
    CHECK(chain->channel() == ch(1));
    CHECK(chain->selectedNode() == plNode(2)); // conserva la seleccion

    // La pantalla del plugin abierta desde el Rack sigue volviendo al Rack.
    r.rack.runAction("view:rack");
    r.rack.showPluginScreen(true, pl(1));
    REQUIRE(r.rack.pluginScreenVisible());
    r.rack.pluginScreen()->onClose();
    CHECK_FALSE(r.rack.chainVisible());
}

TEST_CASE_METHOD(JuceFixture, "ChainB: el titulo y los textos usan el id de sesion del canal", "[ui][chain][b]")
{
    auto session = makeSession();
    // Se borraron canales: el bus tiene el id 7 y la guitarra el 9, aunque sus posiciones sean la 3 y la 4.
    session.channels[2].id = ch(7);
    session.channels[3].id = ch(9);
    session.nextId.ch = 10;
    MockEngine engine(session, EditionLimits::unlimited());
    Screen s(engine, ch(9));
    CHECK(s.view.state().position == 4);
    CHECK(chainTitle(s.view.state()) == "4 \xC2\xB7 Guitarra");
    CHECK(chainDiagnosticTitle(s.view.state()) == "ch9 \xC2\xB7 Guitarra");
    s.view.setChannel(ch(7));
    CHECK(chainDiagnosticTitle(s.view.state()) == "Bus ch7 \xC2\xB7 Bus FX");
    CHECK(chainTitle(s.view.state()).rfind(std::to_string(s.view.state().position) + " ", 0) == 0);
    REQUIRE(engine.addSend(ch(1), SendTarget::toSidechain(pl(5)), false) == CommandResult::Ok);
    REQUIRE(!engine.chainState(ch(1)).sends.empty());
    CHECK(engine.chainState(ch(1)).sends.front().destination == "Key de Reverb \xC2\xB7 3 Bus FX");
}
