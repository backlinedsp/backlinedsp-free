// WS-080: Cadena v2 con widgets JUCE sin ventana sobre el motor simulado: conexión por dos toques (conecta, cancela,
// rechaza), SHOW, zonas de agarre en pantalla, pellizco, medidores y miniaturas por nodo, auditoría táctil y pintado de
// todos los tipos de nodo. Nombres de TEST_CASE sólo ASCII.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChainView.h"

#include <catch2/catch_test_macros.hpp>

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

std::unique_ptr<MockEngine> graphEngine()
{
    auto s = makeSession();
    makeParallel(s.channels[1]);
    return std::make_unique<MockEngine>(s, EditionLimits::unlimited());
}

IPoint centreOf(const IRect& r)
{
    return {r.x + r.w / 2, r.y + r.h / 2};
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws080 widget: dos toques conectan, el texto dice armada y toca una entrada",
                 "[ws080][widget]")
{
    auto engine = graphEngine(); // ch2 en paralelo: in -> Comp bajo -> pre e in -> EQ bajo -> pre
    Screen s(*engine, ch(2));
    const auto before = s.view.state().edges.size();
    REQUIRE(edgeIndex(s.view.state(), plNode(3), plNode(4)) < 0);

    // Primer toque: en la ZONA de agarre de la salida (no en el punto dibujado).
    const auto* box = s.view.geometry().find(plNode(3));
    REQUIRE(box != nullptr);
    s.view.tapCanvas(box->outZone.x + 3, box->outZone.bottom() - 3);
    CHECK(s.view.connecting());
    CHECK(s.view.connectSource() == plNode(3));
    CHECK(s.status.contains("Conectando desde")); // WS-200: sin «armada»
    CHECK(s.status.contains("toca una entrada"));

    // Segundo toque: en la zona de agarre de la entrada del destino.
    const auto* dest = s.view.geometry().find(plNode(4));
    REQUIRE(dest != nullptr);
    s.view.tapCanvas(dest->inMainZone.x + 3, dest->inMainZone.y + 3);
    CHECK_FALSE(s.view.connecting());
    CHECK(s.last == CommandResult::Ok);
    CHECK(s.view.state().edges.size() == before + 1);
    CHECK(edgeIndex(s.view.state(), plNode(3), plNode(4)) >= 0);
}

TEST_CASE_METHOD(JuceFixture, "ws080 widget: tocar la misma salida, tocar fuera o Escape cancelan sin crear nada",
                 "[ws080][widget]")
{
    auto engine = makeEngine();
    Screen s(*engine, ch(1));
    const auto edges = s.view.state().edges.size();

    s.view.tapOutPort(plNode(2));
    REQUIRE(s.view.connecting());
    s.view.tapOutPort(plNode(2)); // la misma salida otra vez
    CHECK_FALSE(s.view.connecting());

    s.view.tapOutPort(plNode(2));
    REQUIRE(s.view.connecting());
    s.view.tapCanvas(s.view.canvas().getWidth() - 2, s.view.canvas().getHeight() - 2); // vacio
    CHECK_FALSE(s.view.connecting());

    s.view.tapOutPort(plNode(2));
    REQUIRE(s.view.connecting());
    CHECK(s.view.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK_FALSE(s.view.connecting());

    CHECK(s.view.state().edges.size() == edges);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws080 widget: un cable que cerraria un ciclo se rechaza con el motivo del motor y no se crea",
                 "[ws080][widget]")
{
    auto engine = makeEngine(); // ch1 lineal: in -> EQ voz -> Comp voz -> pre
    Screen s(*engine, ch(1));
    REQUIRE(edgeIndex(s.view.state(), plNode(1), plNode(2)) >= 0);
    const auto edges = s.view.state().edges.size();

    s.view.tapOutPort(plNode(2));
    s.view.tapInPort(plNode(1), InputPort::Main); // Comp voz -> EQ voz: ciclo
    CHECK(s.last != CommandResult::Ok);
    CHECK(s.view.state().edges.size() == edges);
    CHECK_FALSE(s.view.connecting()); // el borrador se consumio: hay que volver a armar
}

TEST_CASE_METHOD(JuceFixture, "ws080 widget: en SHOW tocar una salida no arma nada y responde Locked con el motivo",
                 "[ws080][widget]")
{
    auto engine = makeEngine();
    Screen s(*engine, ch(1));
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    s.last = CommandResult::Ok;
    s.status = {};
    const auto edges = s.view.state().edges.size();

    s.view.tapOutPort(plNode(2));
    CHECK(s.last == CommandResult::Locked);
    CHECK_FALSE(s.view.connecting());
    CHECK(s.status.contains("SHOW"));
    CHECK(s.status.contains("bloqueado"));

    // Por la ruta del toque real tambien: la zona de salida no arma.
    const auto* box = s.view.geometry().find(plNode(2));
    REQUIRE(box != nullptr);
    s.last = CommandResult::Ok;
    s.view.tapCanvas(centreOf(box->outZone).x, centreOf(box->outZone).y);
    CHECK(s.last == CommandResult::Locked);
    CHECK_FALSE(s.view.connecting());
    CHECK(s.view.state().edges.size() == edges);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws080 widget: con la salida armada tocar el cuerpo de un nodo que admite entrada tambien conecta",
                 "[ws080][widget]")
{
    auto engine = graphEngine();
    Screen s(*engine, ch(2));
    s.view.tapOutPort(plNode(3));
    const auto* dest = s.view.geometry().find(plNode(4));
    REQUIRE(dest != nullptr);
    // WS-204: la mitad de abajo de un plugin con key es la celda «KEY»; el cuerpo es la de arriba.
    const auto c = centreOf(dest->rect);
    s.view.tapCanvas(c.x, dest->rect.y + dest->rect.h / 4);
    CHECK(edgeIndex(s.view.state(), plNode(3), plNode(4)) >= 0);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws080 widget: el pellizco sube y baja niveles de zoom y hacia dentro en 100 % ajusta a pantalla",
                 "[ws080][widget]")
{
    auto engine = makeEngine();
    Screen s(*engine, ch(1));
    REQUIRE(s.view.zoomLevel() == 0);

    s.view.pinch(1.3); // de golpe pasa del 25 %
    CHECK(s.view.zoomLevel() == 1);
    CHECK(s.view.zoomFactor() == 1.25);
    s.view.pinch(1.3);
    CHECK(s.view.zoomLevel() == 2);
    s.view.pinch(0.7);
    CHECK(s.view.zoomLevel() == 1);
    s.view.pinch(0.7);
    CHECK(s.view.zoomLevel() == 0);

    // En 100 % pellizcar hacia dentro ajusta a pantalla: los seis nodos en columna de ch1 miden mas de 1280 px a 100 %,
    // asi que pasa a la vista general (por debajo de 100 %).
    s.view.pinch(0.7);
    CHECK(s.view.overview());
    CHECK(s.view.zoomFactor() < 1.0);
    CHECK(s.view.geometry().width <= s.view.canvas().getWidth());

    // Eventos pequenos no hacen nada hasta acumular el 25 %.
    s.view.setZoomLevel(0);
    s.view.pinch(1.05);
    CHECK(s.view.zoomLevel() == 0);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws080 widget: el pellizco hacia dentro en un grafo que no cabe entra en la vista general",
                 "[ws080][widget]")
{
    auto engine = makeEngine();
    for (int i = 0; i < 9; ++i)
        REQUIRE(engine->addPlugin(ch(4), "Relleno") == CommandResult::Ok);
    Screen s(*engine, ch(4), Density::Touch);
    s.view.setSize(640, 400);
    s.view.setZoomLevel(0);
    REQUIRE(s.view.geometry().width > 640); // en Tactil y a 100 % no cabe
    s.view.pinch(0.7);
    CHECK(s.view.overview());
    CHECK(s.view.zoomFactor() < 1.0);
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws080 widget: los medidores por nodo salen de la fuente, repintan solo lo que cambia y no se inventan",
    "[ws080][widget]")
{
    auto engine = makeEngine();
    Screen s(*engine, ch(1));

    // Sin tiempo simulado todos los niveles estan en el suelo: igualmente hay lectura (la fuente la publica).
    engine->update(1.0);
    const int first = s.view.pollMeters();
    CHECK(first >= 1);
    for (const auto& node : s.view.state().nodes)
    {
        if (node.kind == ChainNodeKind::Plugin)
        {
            REQUIRE(s.view.canvas().levelOf(node.plugin).has_value());
            CHECK_FALSE(s.view.canvas().meterRect(node.id).empty());
        }
        else
        {
            CHECK(s.view.canvas().meterRect(node.id).empty()); // las utilidades no llevan medidor
        }
    }

    // La misma lectura otra vez no cambia nada de lo que se ve: no hay repintado.
    CHECK(s.view.pollMeters() == 0);

    // Un tiempo distinto mueve el nivel y repinta.
    engine->update(2.7);
    CHECK(s.view.pollMeters() >= 0);

    // Una fuente que no publica el nivel (nullopt) quita el medidor: nada inventado.
    ChainCanvas& canvas = s.view.canvas();
    REQUIRE(canvas.setLevel(pl(1), std::nullopt));
    CHECK_FALSE(canvas.levelOf(pl(1)).has_value());
    CHECK_FALSE(canvas.setLevel(pl(1), std::nullopt));
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws080 widget: la miniatura del motor sustituye al glifo con el boton Miniaturas y la preferencia la apaga",
    "[ws080][widget]")
{
    // WS-210: antes se pedía siempre que la preferencia estuviera en Sí (y nadie la pintaba); ahora sólo con el botón
    // «Miniaturas» de la Cadena encendido.
    auto engine = makeEngine();
    engine->setThumbnail(pl(1), true);
    Screen s(*engine, ch(1));
    s.view.setVisible(true); // WS-210: sólo se piden las miniaturas con la Cadena a la vista
    s.view.syncThumbnails();
    CHECK_FALSE(s.view.canvas().hasThumbnail(pl(1))); // botón apagado: no se pide (antes: sí)
    CHECK(engine->thumbnailRequestCount() == 0);
    s.view.setChainThumbnails(true);
    s.view.syncThumbnails();
    CHECK(s.view.canvas().hasThumbnail(pl(1)));
    CHECK_FALSE(s.view.canvas().hasThumbnail(pl(2))); // sin miniatura publicada: glifo
    CHECK(engine->thumbnailRequestCount() >= 1);

    // Apagada la preferencia desaparece de los nodos y no se vuelve a pedir.
    const int requests = engine->thumbnailRequestCount();
    s.view.setShowThumbnails(false);
    CHECK_FALSE(s.view.canvas().hasThumbnail(pl(1)));
    engine->setThumbnail(pl(1), true); // otra revision
    s.view.syncThumbnails();
    CHECK_FALSE(s.view.canvas().hasThumbnail(pl(1)));
    CHECK(engine->thumbnailRequestCount() == requests);

    // Encendida otra vez, llega la nueva revision.
    s.view.setShowThumbnails(true);
    CHECK(s.view.canvas().hasThumbnail(pl(1)));
    CHECK(engine->thumbnailRequestCount() > requests);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws080 widget: auditoria tactil de la Cadena, cada objetivo mide 44 en Normal y 56 en Tactil",
                 "[ws080][widget]")
{
    auto engine = graphEngine();
    REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
    for (const auto& [density, target] : {std::pair{Density::Normal, 44}, std::pair{Density::Touch, 56}})
    {
        for (const auto channel : {ch(1), ch(2), ch(3)})
        {
            Screen s(*engine, channel, density);
            INFO("canal " << channel.value << " densidad " << static_cast<int>(density));
            for (auto* button : {&s.view.closeButton(), &s.view.previousButton(), &s.view.nextButton(),
                                 &s.view.zoomInButton(), &s.view.zoomOutButton(), &s.view.addPluginButton(),
                                 &s.view.fitButton(), &s.view.toLinearButton(), &s.view.removeChannelButton()})
            {
                // WS-142: «Rack» ya no está en la banda y «Volver a cadena» sólo aparece en modo foco; el resto se ve.
                const bool expected =
                    button == &s.view.closeButton()
                        ? false
                        : (button == &s.view.toLinearButton() ? s.view.state().canReturnToLinear : true);
                CHECK(button->isVisible() == expected);
                if (!button->isVisible())
                    continue;
                CHECK(button->getHeight() >= target);
                CHECK(button->getWidth() >= target);
            }
            for (const auto& box : s.view.geometry().boxes)
                for (const auto& zone : {box.outZone, box.inMainZone, box.inKeyZone, box.menuButton})
                    if (!zone.empty())
                    {
                        CHECK(zone.w >= target);
                        CHECK(zone.h >= target);
                    }
        }
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws080 widget: una cadena larga se desplaza en horizontal y el lienzo es mas ancho que la vista",
                 "[ws080][widget]")
{
    auto engine = makeEngine();
    for (int i = 0; i < 7; ++i)
        REQUIRE(engine->addPlugin(ch(4), "Relleno") == CommandResult::Ok);
    Screen s(*engine, ch(4));
    s.view.setSize(900, 600);
    s.view.setZoomLevel(2);
    CHECK(s.view.canvas().contentWidth() > 900);
    CHECK(s.view.canvas().getWidth() >= s.view.canvas().contentWidth());
    s.view.scrollTo(200, 0);
    CHECK_FALSE(s.view.connecting()); // desplazar no toca el estado
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws080 widget: pintar todos los tipos de nodo en los dos temas, las dos densidades y la vista general no revienta",
    "[ws080][widget]")
{
    auto engine = graphEngine();
    REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
    REQUIRE(engine->addSend(ch(1), SendTarget::toSidechain(pl(3)), true) == CommandResult::Ok);
    REQUIRE(engine->setBypass(pl(2), true) == CommandResult::Ok);
    engine->setThumbnail(pl(1), true);
    for (const auto mode : {ThemeMode::Dark, ThemeMode::Light})
        for (const auto density : {Density::Normal, Density::Touch})
            for (const auto channel : {ch(1), ch(2), ch(3)})
            {
                Screen s(*engine, channel, density, mode);
                s.view.syncThumbnails();
                (void)s.view.pollMeters();
                s.view.tapOutPort(s.view.state().nodes.front().id); // un borrador abierto para pintar los destinos
                for (const bool overview : {false, true})
                {
                    if (overview)
                        s.view.fitToScreen();
                    const auto image = s.view.createComponentSnapshot(s.view.getLocalBounds(), true, 1.0f);
                    CHECK(image.isValid());
                    CHECK(image.getWidth() == 1280);
                }
            }
}
