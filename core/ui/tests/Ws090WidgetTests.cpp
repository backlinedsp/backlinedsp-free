// WS-090: quitar buses y canales desde la vista Cadena y desde la tira del Rack, con widgets JUCE sin ventana sobre el
// motor simulado. Solo ASCII en los nombres de los casos.

#include "AlertsProbe.h"
#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/RackView.h"

#include <catch2/catch_test_macros.hpp>

using namespace chain_test;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

/// La entrada «Quitar» del menu «...» de la tira. WS-083 puso delante «Copiar cadena a…» y las plantillas, asi que ya
/// no es la primera ni la unica: se busca por id y debe ser la ultima (lo destructivo, al final).
const ChoiceEntry& removeEntryOf(RackView& view)
{
    const auto& entries = view.channelMenuPanel()->entries();
    REQUIRE_FALSE(entries.empty());
    CHECK(entries.back().id == "remove-channel");
    const auto it =
        std::find_if(entries.begin(), entries.end(), [](const ChoiceEntry& e) { return e.id == "remove-channel"; });
    REQUIRE(it != entries.end());
    return *it;
}

/// Sesion de prueba mas dos canales extra (ch5, ch6) y un bus vacio (ch7).
std::unique_ptr<MockEngine> extendedEngine()
{
    auto e = makeEngine();
    REQUIRE(e->addChannel("Extra A") == CommandResult::Ok);
    REQUIRE(e->addChannel("Extra B") == CommandResult::Ok);
    REQUIRE(e->addBus("Bus vacio", 2) == CommandResult::Ok);
    return e;
}

struct ChainScreen
{
    explicit ChainScreen(MockEngine& e, ChannelId channel, Density d = Density::Normal) : engine(e), view(e)
    {
        view.setStyle(Theme(ThemeMode::Dark), d);
        view.setSize(1280, 720);
        engine.setListener([this](const RackChange&) { view.refresh(); });
        view.onResult = [this](CommandResult r, const juce::String& text)
        {
            last = r;
            if (r == CommandResult::Ok && text.isNotEmpty())
                okText = text;
        };
        view.onStatus = [this](const juce::String& s, NoticeClass) { status = s; };
        view.setChannel(channel);
    }
    ~ChainScreen()
    {
        engine.setListener({});
    }
    MockEngine& engine;
    ChainView view;
    CommandResult last = CommandResult::Ok;
    juce::String status, okText;
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws090 chain: el boton cambia de texto segun sea bus o canal y se atenua si no se puede",
                 "[ws090][widget][chain]")
{
    auto engine = extendedEngine();
    ChainScreen bus(*engine, ch(7));
    CHECK(bus.view.removeChannelButton().getTitle() == "Quitar bus");
    CHECK(bus.view.removeChannelButton().getAlpha() == 1.0f);
    CHECK(bus.view.removeChannelButton().getHeight() >= 44);

    bus.view.setChannel(ch(6));
    CHECK(bus.view.removeChannelButton().getTitle() == "Quitar canal");
    CHECK(bus.view.removeChannelButton().getAlpha() == 1.0f);

    bus.view.setChannel(ch(2)); // WS-197: ya no hay canales fijos
    CHECK(bus.view.removeChannelButton().getAlpha() == 1.0f);

    bus.view.setChannel(ch(7));
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    CHECK(bus.view.removeChannelButton().getAlpha() < 1.0f);
}

TEST_CASE_METHOD(JuceFixture, "ws090 chain: un bus con envios pide confirmacion; Mantener lo deja y Quitar lo borra",
                 "[ws090][widget][chain]")
{
    auto engine = extendedEngine();
    REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(7)), false) == CommandResult::Ok);
    REQUIRE(engine->addSend(ch(2), SendTarget::toBus(ch(7)), true) == CommandResult::Ok);
    ChainScreen s(*engine, ch(7));

    s.view.removeChannelButton().onClick();
    REQUIRE(s.view.overlayOpen());
    CHECK(s.view.choicePanel().message().contains("2 env"));
    CHECK(s.view.choicePanel().message().contains("Voz y Bajo"));
    CHECK(engine->state().channels.size() == 7); // aun no se ha quitado nada

    // Mantener: el bus y sus envios siguen.
    REQUIRE(s.view.chooseEntry("remove-keep"));
    CHECK_FALSE(s.view.overlayOpen());
    CHECK(engine->state().channels.size() == 7);
    CHECK(engine->state().channels[0].sends.size() == 1);
    CHECK(s.view.channel() == ch(7));

    // Quitar: el bus desaparece con sus envios y la vista pasa al canal anterior.
    s.view.removeChannelButton().onClick();
    REQUIRE(s.view.overlayOpen());
    REQUIRE(s.view.chooseEntry("remove-confirm"));
    CHECK(engine->state().channels.size() == 6);
    CHECK(viewOf(engine->state(), ch(7)) == nullptr);
    CHECK(engine->state().channels[0].sends.empty());
    CHECK(engine->state().channels[1].sends.empty());
    CHECK(s.last == CommandResult::Ok);
    CHECK(s.okText == "Bus quitado");
    CHECK(s.view.channel() == ch(6));
    CHECK(s.view.state().valid);
    CHECK_FALSE(s.view.overlayOpen());
}

TEST_CASE_METHOD(JuceFixture, "ws090 chain: un bus sin nada que perder se quita sin confirmar",
                 "[ws090][widget][chain]")
{
    auto engine = extendedEngine();
    ChainScreen s(*engine, ch(7));
    s.view.removeChannelButton().onClick();
    CHECK_FALSE(s.view.overlayOpen());
    CHECK(viewOf(engine->state(), ch(7)) == nullptr);
    CHECK(s.view.channel() == ch(6));
}

TEST_CASE_METHOD(JuceFixture, "ws090 chain: el primer canal se quita con confirmacion (WS-197); SHOW lo bloquea",
                 "[ws090][widget][chain]")
{
    auto engine = extendedEngine();
    ChainScreen s(*engine, ch(1));
    s.view.removeChannelButton().onClick();
    REQUIRE(s.view.overlayOpen()); // lleva plugins: pide confirmacion
    REQUIRE(s.view.chooseEntry("remove-keep"));
    CHECK(engine->state().channels.size() == 7);
    s.view.removeChannelButton().onClick();
    REQUIRE(s.view.chooseEntry("remove-confirm"));
    CHECK(engine->state().channels.size() == 6);
    CHECK(viewOf(engine->state(), ch(1)) == nullptr);

    s.view.setChannel(ch(7));
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    s.last = CommandResult::Ok;
    s.view.removeChannelButton().onClick();
    CHECK(s.last == CommandResult::Locked);
    CHECK(engine->state().channels.size() == 6);
    CHECK_FALSE(s.view.confirmRemoval(true)); // tampoco por la via directa
}

TEST_CASE_METHOD(JuceFixture, "ws090 chain: el panel lateral de Entrada y Salida ya no ofrece quitar el bus",
                 "[ws090][widget][chain][ws200]")
{
    // WS-200: Entrada y Salida se seleccionan para ver su puerto; «Quitar canal/bus» queda sólo en la papelera de la
    // barra.
    auto engine = extendedEngine();
    ChainScreen s(*engine, ch(7));
    for (const NodeId node :
         {inNode(7), preNode(7)}) // WS-163 (a): antes outNode(7); la Salida ya no es un nodo (el fin de canal sí)
    {
        s.view.selectNode(node);
        REQUIRE(s.view.sidePanelVisible());
        auto& panel = s.view.sidePanel();
        for (int i = 0; i < panel.buttonCount(); ++i)
        {
            CHECK(panel.button(i)->text() != "Quitar bus");
            CHECK(panel.button(i)->text() != "Quitar canal");
        }
    }
    REQUIRE(s.view.removeChannelButton().getTitle() == "Quitar bus");
    s.view.removeChannelButton().onClick(); // la papelera de la barra sigue quitando el bus
    CHECK(viewOf(engine->state(), ch(7)) == nullptr);
}

TEST_CASE_METHOD(JuceFixture, "ws090 rack: cada tira tiene un boton de menu del tamano de un objetivo tactil",
                 "[ws090][widget][rack][touch]")
{
    auto engine = extendedEngine();
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const int minTarget = density == Density::Touch ? 56 : 44;
        RackView view(*engine, {density, ThemeMode::Dark, false});
        view.setSize(1800, view.idealHeight(5));
        REQUIRE(view.columnCount() == 7);
        for (int i = 0; i < view.columnCount(); ++i)
        {
            auto& b = view.column(i)->menuButton();
            CHECK(b.isVisible());
            CHECK(b.getHeight() >= minTarget);
            CHECK(b.getWidth() >= minTarget);
            // No se pisa con el icono "grafo" ni se sale de la tira.
            CHECK(b.getRight() <= view.column(i)->getWidth());
            CHECK_FALSE(b.getBounds().intersects(view.column(i)->graphIcon().getBounds()));
        }
    }
}

TEST_CASE_METHOD(JuceFixture, "ws090 rack: el menu de la tira quita un canal extra con confirmacion si tiene plugins",
                 "[ws090][widget][rack]")
{
    auto engine = extendedEngine();
    REQUIRE(engine->addPlugin(ch(6), "Comp extra") == CommandResult::Ok);
    RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
    view.setSize(1800, 900);
    REQUIRE(view.columnCount() == 7);

    view.column(5)->menuButton().onClick();
    REQUIRE(view.channelMenuOpen());
    CHECK(removeEntryOf(view).text == "Quitar canal");
    CHECK_FALSE(view.chooseChannelMenuEntry("no-existe"));

    REQUIRE(view.chooseChannelMenuEntry("remove-channel"));
    REQUIRE(view.channelMenuOpen()); // ahora es la confirmacion
    CHECK(view.channelMenuPanel()->message().contains("1 plugin"));
    CHECK(engine->state().channels.size() == 7);

    REQUIRE(view.chooseChannelMenuEntry("remove-keep"));
    CHECK_FALSE(view.channelMenuOpen());
    CHECK(engine->state().channels.size() == 7);

    view.column(5)->menuButton().onClick();
    REQUIRE(view.chooseChannelMenuEntry("remove-channel"));
    REQUIRE(view.chooseChannelMenuEntry("remove-confirm"));
    CHECK_FALSE(view.channelMenuOpen());
    CHECK(engine->state().channels.size() == 6);
    CHECK(view.columnCount() == 6);
    // WS-253 (a): «Canal quitado» es una confirmación de lo que se acaba de hacer: ya no se muestra en ningún sitio.
    CHECK(alertsprobe::rackNotices(view).lastConfirmed() == "Canal quitado");
    CHECK(alertsprobe::rackNotices(view).count() == 0);
    CHECK_FALSE(view.reasonLine().active());
}

TEST_CASE_METHOD(JuceFixture, "ws090 rack: un bus con envios avisa de quien los manda y los quita con el bus",
                 "[ws090][widget][rack]")
{
    auto engine = extendedEngine();
    REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(7)), false) == CommandResult::Ok);
    RackView view(*engine, {Density::Touch, ThemeMode::Dark, false});
    view.setSize(1800, 900);

    view.column(6)->menuButton().onClick();
    REQUIRE(view.channelMenuOpen());
    CHECK(removeEntryOf(view).text == "Quitar bus");
    REQUIRE(view.chooseChannelMenuEntry("remove-channel"));
    CHECK(view.channelMenuPanel()->message().contains("1 env"));
    CHECK(view.channelMenuPanel()->message().contains("Voz"));
    REQUIRE(view.chooseChannelMenuEntry("remove-confirm"));
    CHECK(view.columnCount() == 6);
    CHECK(engine->state().channels[0].sends.empty());
    CHECK(view.column(0)->view().sends.empty());                            // la tira de Voz ya no lista el envio
    CHECK(alertsprobe::rackNotices(view).lastConfirmed() == "Bus quitado"); // confirmación: no se muestra (WS-253 a)
    CHECK_FALSE(view.reasonLine().active());
}

TEST_CASE_METHOD(JuceFixture, "ws090 rack: el primer canal se quita (WS-197) y SHOW bloquea la baja",
                 "[ws090][widget][rack]")
{
    auto engine = extendedEngine();
    RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
    view.setSize(1800, 900);

    view.column(0)->menuButton().onClick();
    REQUIRE(view.channelMenuOpen());
    CHECK_FALSE(removeEntryOf(view).dimmed);
    REQUIRE(view.chooseChannelMenuEntry("remove-channel"));
    REQUIRE(view.chooseChannelMenuEntry("remove-confirm")); // lleva plugins: pide confirmacion
    CHECK(engine->state().channels.size() == 6);
    CHECK(alertsprobe::rackNotices(view).lastConfirmed() == "Canal quitado"); // confirmación: no se muestra (WS-253 a)
    CHECK_FALSE(view.reasonLine().active());

    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    view.column(5)->menuButton().onClick();
    REQUIRE(view.chooseChannelMenuEntry("remove-channel"));
    CHECK(engine->state().channels.size() == 6);
    // El motivo del bloqueo SÍ se ve: sale en la línea de motivo de la franja de modos.
    CHECK(view.modeBar().reasonText().isNotEmpty());
    CHECK(view.reasonLine().active());
    CHECK_FALSE(view.modeBar().reasonText().contains("quitado"));
}

TEST_CASE_METHOD(JuceFixture, "ws090 rack: las acciones de captura abren el menu y eligen entradas",
                 "[ws090][widget][rack]")
{
    auto engine = extendedEngine();
    RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
    view.setSize(1800, 900);
    CHECK(view.runAction("chmenu:ch7") == "ok");
    CHECK(view.channelMenuOpen());
    CHECK(view.runAction("chpick:remove-channel") == "ok");
    CHECK(engine->state().channels.size() == 6); // el bus vacio se quita sin confirmar
    CHECK(view.runAction("chpick:remove-channel") == "entrada desconocida");
}
