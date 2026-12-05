// WS-163 (c): «+ Bus de efecto» y «Recibe de» en la Cadena, con widgets JUCE sin ventana conectados a MockEngine (nada
// en el escritorio, ninguna entrada simulada, ningún dispositivo): la Entrada de un bus dice «RECIBE DE · N canales» y
// los envíos que llegan ya no son bloques; tocarla abre el panel con una fila por canal (las MISMAS filas que la
// columna); soltar el fader de una fila sin envío crea UN envío; M, Post/Pre y quitar; SHOW; «+ Bus de efecto» al final
// de las filas (biblioteca en modo elegir, un plugin crea bus, plugin y envío en UNA orden y la fila nueva sale a −∞);
// el caso b de WS-184 contado en toques; objetivos táctiles y ayuda. Nombres de TEST_CASE sólo ASCII; etiqueta
// [ws163c].

#include "ChainTestSupport.h"
#include "SliderTestSupport.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/PluginLibraryView.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ChainLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace chain_test;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

/// ChainTestSupport (1 Voz, 2 Bajo, 3 Bus FX, 4 Guitarra) más `extraBuses` buses: 5 «Delay», 6 «Reverb»...
SessionModel session(int extraBuses)
{
    auto s = makeSession();
    static const char* names[] = {"Delay", "Reverb", "Plate", "Hall", "Room", "Slap", "Chorus", "Flanger", "Vocal FX"};
    for (int i = 0; i < extraBuses; ++i)
    {
        const auto id = static_cast<std::uint32_t>(5 + i);
        auto bus = makeChannel(id, names[i % 9], 0, 1);
        bus.kind = ChannelKind::Bus;
        s.channels.push_back(bus);
    }
    s.nextId.ch = static_cast<std::uint32_t>(5 + extraBuses);
    return s;
}

int ctlOf(Density d)
{
    return metricsFor(d).controlHeight;
}

/// La Cadena sola con un contador de lo que manda el motor y de lo que le dice al usuario.
struct Screen
{
    explicit Screen(MockEngine& e, ChannelId channel, Density d = Density::Normal, int w = 1366, int h = 768)
        : engine(e), view(e)
    {
        view.setStyle(Theme(ThemeMode::Dark), d);
        view.setSize(w, h);
        engine.setListener(
            [this](const RackChange&)
            {
                ++orders;
                view.refresh();
            });
        view.onResult = [this](CommandResult r, const juce::String& text)
        {
            results.push_back(r);
            if (text.isNotEmpty())
                ++okNotices;
        };
        view.onStatus = [this](const juce::String& s, NoticeClass) { statuses.push_back(s.toStdString()); };
        view.setChannel(channel);
    }
    ~Screen()
    {
        engine.setListener({});
    }
    int notices() const
    {
        int failed = 0;
        for (const auto r : results)
            failed += r == CommandResult::Ok || r == CommandResult::NoChange ? 0 : 1;
        return static_cast<int>(statuses.size()) + okNotices + failed;
    }
    ChainOutputColumn::RowView& panelRow(std::uint32_t from)
    {
        auto* r = view.receives().rowFor(ch(from));
        REQUIRE(r != nullptr);
        return *r;
    }
    ChainOutputColumn::RowView& columnRow(std::uint32_t bus)
    {
        auto* r = view.column().rowFor(ch(bus));
        REQUIRE(r != nullptr);
        return *r;
    }
    /// Toca el cuerpo de la Entrada del bus (coordenadas del lienzo).
    void tapInput()
    {
        const auto* box = view.geometry().find(inNode(view.channel().value));
        REQUIRE(box != nullptr);
        view.tapCanvas(box->rect.x + box->rect.w / 2, box->rect.y + box->rect.h / 2);
    }
    MockEngine& engine;
    ChainView view;
    int orders = 0;
    std::vector<CommandResult> results;
    std::vector<std::string> statuses;
    int okNotices = 0;
};

void dragThumbToDb(LevelSlider& slider, float db)
{
    dragSliderToX(slider, slider.xForDb(db));
}

bool near(float a, float b, float tol = 0.06f)
{
    return std::abs(a - b) <= tol;
}

const SendLine* sendOf(const MockEngine& e, std::uint32_t channel, std::uint32_t bus)
{
    for (const auto& c : e.state().channels)
        if (c.id == ch(channel))
            for (const auto& s : c.sends)
                if (s.toBus == ch(bus))
                    return &s;
    return nullptr;
}

std::string helpText(const char* id)
{
    const auto* entry = help::find(id);
    REQUIRE(entry != nullptr);
    return std::string(entry->text);
}

juce::MouseEvent mouseAt(juce::Component& c, juce::Point<int> pos)
{
    const auto now = juce::Time::getCurrentTime();
    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pos.toFloat(), juce::ModifierKeys(),
                            0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now, pos.toFloat(), now, 1, false);
}

/// El Rack completo con la biblioteca del motor simulado (para el modo elegir de «+ Bus de efecto»).
struct LibraryRack
{
    explicit LibraryRack(MockEngine& e, Density d = Density::Normal)
        : engine(e), rack(e, RackViewOptions{d, ThemeMode::Dark, false})
    {
        rack.setPluginLibrary(&e, {});
        rack.setSize(1366, 768);
    }
    MockEngine& engine;
    RackView rack;
};

int reverbRow(PluginLibraryView& library)
{
    for (int i = 0; i < library.rowCount(); ++i)
        if (const auto* p = library.rowPlugin(i); p != nullptr && p->ref.name == "Reverb Sala")
            return i;
    return -1;
}
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws163c widget: the Chain of a bus says RECIBE DE with its summary and has no block per arriving send",
                 "[ws163c][widget][chain]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        INFO(static_cast<int>(density));
        auto engine = std::make_unique<MockEngine>(session(0), EditionLimits::unlimited());
        REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(3)), false, -12.0f, false) == CommandResult::Ok);
        REQUIRE(engine->addSend(ch(2), SendTarget::toBus(ch(3)), true, -15.0f, false) == CommandResult::Ok);
        REQUIRE(engine->addSend(ch(4), SendTarget::toBus(ch(3)), false, -3.0f, false) == CommandResult::Ok);
        Screen s(*engine, ch(3), density);
        const auto& state = s.view.state();
        REQUIRE(state.valid);
        CHECK(std::none_of(state.nodes.begin(), state.nodes.end(),
                           [](const ChainNodeView& n) { return n.kind == ChainNodeKind::External; }));
        const auto* input = state.findNode(inNode(3));
        REQUIRE(input != nullptr);
        CHECK(input->label == "RECIBE DE \xC2\xB7 3 canales");
        CHECK(input->badge.find("1 Voz") == 0);
        CHECK(input->badge.find("+1") != std::string::npos);
        // La Entrada es la primera columna y está en el lienzo con su caja táctil.
        CHECK(input->column == 0);
        const auto* box = s.view.geometry().find(input->id);
        REQUIRE(box != nullptr);
        CHECK(box->rect.h >= ctlOf(density));
        CHECK(box->rect.w >= ctlOf(density));
        // El estado completo (el informe, la latencia) sigue sabiendo de los tres envíos.
        const auto full = engine->chainState(ch(3));
        CHECK(std::count_if(full.nodes.begin(), full.nodes.end(),
                            [](const ChainNodeView& n) { return n.kind == ChainNodeKind::External; }) == 3);
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163c widget: touching the Input of a bus opens Recibe de with one row per channel and nothing else "
                 "does",
                 "[ws163c][widget][chain]")
{
    auto engine = std::make_unique<MockEngine>(session(0), EditionLimits::unlimited());
    REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(3)), false, -12.0f, false) == CommandResult::Ok);
    Screen s(*engine, ch(3));
    REQUIRE_FALSE(s.view.receives().isOpen());
    const int ordersBefore = s.orders;
    s.tapInput();
    REQUIRE(s.view.receives().isOpen());
    CHECK(s.view.receives().rowCount() == 3); // 1 Voz, 2 Bajo, 4 Guitarra (el propio bus no)
    CHECK(s.view.receives().data().title == juce::String::fromUTF8("RECIBE DE \xC2\xB7 1 canal"));
    CHECK(s.orders == ordersBefore); // abrir el panel no manda nada
    CHECK(s.notices() == 0);
    // Cerrar y volver a abrir: «Cerrar», Esc y tocar fuera de la caja cierran.
    s.view.receives().closeButton().onClick();
    CHECK_FALSE(s.view.receives().isOpen());
    s.tapInput();
    REQUIRE(s.view.receives().isOpen());
    CHECK(s.view.receives().keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK_FALSE(s.view.receives().isOpen());
    s.tapInput();
    REQUIRE(s.view.receives().isOpen());
    REQUIRE_FALSE(s.view.receives().boxBounds().contains(1, 1));
    s.view.receives().mouseUp(mouseAt(s.view.receives(), {1, 1}));
    CHECK_FALSE(s.view.receives().isOpen());
    // Pasar a otro canal cierra el panel: «Recibe de» es de un bus.
    s.tapInput();
    REQUIRE(s.view.receives().isOpen());
    s.view.setChannel(ch(1));
    CHECK_FALSE(s.view.receives().isOpen());

    // Un canal normal no abre nada al tocar su Entrada; un plugin del bus tampoco (se selecciona).
    const auto* inBox = s.view.geometry().find(inNode(1));
    REQUIRE(inBox != nullptr);
    s.view.tapCanvas(inBox->rect.x + inBox->rect.w / 2, inBox->rect.y + inBox->rect.h / 2);
    CHECK_FALSE(s.view.receives().isOpen());
    s.view.setChannel(ch(3));
    const auto* pluginBox = s.view.geometry().find(plNode(5));
    REQUIRE(pluginBox != nullptr);
    s.view.tapCanvas(pluginBox->rect.x + pluginBox->rect.w / 2, pluginBox->rect.y + pluginBox->rect.h / 2);
    CHECK_FALSE(s.view.receives().isOpen());
    CHECK(s.view.selectedNode() == plNode(5));
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163c widget: the rows of Recibe de are the same component and the same data as the column rows",
                 "[ws163c][widget][chain]")
{
    auto engine = std::make_unique<MockEngine>(session(0), EditionLimits::unlimited());
    REQUIRE(engine->addSend(ch(2), SendTarget::toBus(ch(3)), true, -9.0f, true) == CommandResult::Ok);
    // La columna del canal 2 y el panel del bus 3 enseñan la misma fila: el envío del canal 2 al bus 3.
    Screen fromChannel(*engine, ch(2));
    const auto columnRow = fromChannel.columnRow(3).data();
    REQUIRE(columnRow.exists());
    fromChannel.view.setChannel(ch(3));
    fromChannel.view.openReceives();
    REQUIRE(fromChannel.view.receives().isOpen());
    auto& panelRow = fromChannel.panelRow(2);
    static_assert(std::is_same_v<std::remove_reference_t<decltype(panelRow)>, ChainOutputColumn::RowView>);
    CHECK(panelRow.data() == columnRow);
    CHECK(panelRow.side() == ChainOutputColumn::RowView::Side::FromChannel);
    CHECK(panelRow.key() == ch(2));
    CHECK(panelRow.pre.text() == "Pre");
    CHECK(panelRow.mute.isToggled());
    CHECK(near(panelRow.fader.valueDb(), -9.0f));
    CHECK(panelRow.value.text().isNotEmpty());
    // Los nombres accesibles dicen de quién es el envío (no a qué bus va).
    CHECK(panelRow.getTitle().contains("2 Bajo"));
    CHECK(panelRow.getTitle().startsWith(juce::String::fromUTF8("Env\xc3\xado de")));
    CHECK(help::idOf(panelRow.open) == "chain.recv-send-open");
    // Una fila sin envío: −∞ y no existe, igual que en la columna.
    auto& voz = fromChannel.panelRow(1);
    CHECK_FALSE(voz.data().exists());
    CHECK(voz.fader.valueDb() == kMinDb);
    const auto vozRows = channelSendRows(engine->state(), ch(1), false);
    const auto vozToBus = std::find_if(vozRows.begin(), vozRows.end(), [](const SendRow& r) { return r.bus == ch(3); });
    REQUIRE(vozToBus != vozRows.end());
    CHECK(voz.data() == *vozToBus);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163c widget: releasing a row without a send creates one send at that level and the other actions "
                 "send one order each",
                 "[ws163c][widget][chain]")
{
    auto engine = std::make_unique<MockEngine>(session(0), EditionLimits::unlimited());
    REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(3)), false, -12.0f, false) == CommandResult::Ok);
    Screen s(*engine, ch(3));
    s.view.openReceives();
    REQUIRE(s.view.receives().isOpen());

    // Fila sin envío (2 Bajo): arrastrar por 0 dB no manda nada; soltar crea UN envío post-fader a ese nivel.
    s.orders = 0;
    auto& bajo = s.panelRow(2);
    pressThumb(bajo.fader);
    for (const float db : {-20.0f, 0.0f, 3.0f, -9.0f})
    {
        bajo.fader.dragAt(bajo.fader.xForDb(db));
        CHECK(s.orders == 0);
        CHECK(sendOf(*engine, 2, 3) == nullptr);
    }
    bajo.fader.releaseAt(bajo.fader.xForDb(-9.0f));
    CHECK(s.orders == 1);
    REQUIRE(sendOf(*engine, 2, 3) != nullptr);
    CHECK(near(sendOf(*engine, 2, 3)->gainDb, -9.0f));
    CHECK_FALSE(sendOf(*engine, 2, 3)->pre);
    CHECK(s.panelRow(2).data().exists());
    CHECK(s.notices() == 0);

    // Mover el fader de un envío que existe: cambia su nivel, no crea otro.
    s.orders = 0;
    dragThumbToDb(s.panelRow(1).fader, -6.0f);
    CHECK(s.orders == 1);
    CHECK(near(sendOf(*engine, 1, 3)->gainDb, -6.0f));
    CHECK(engine->state().channels[0].sends.size() == 1);

    // M, Post/Pre y quitar: una orden cada uno.
    s.orders = 0;
    s.panelRow(1).mute.onClick();
    CHECK(s.orders == 1);
    CHECK(sendOf(*engine, 1, 3)->mute);
    CHECK(near(sendOf(*engine, 1, 3)->gainDb, -6.0f));
    s.panelRow(1).pre.onClick();
    CHECK(s.orders == 2);
    CHECK(sendOf(*engine, 1, 3)->pre);
    s.panelRow(1).remove.onClick();
    CHECK(s.orders == 3);
    CHECK(sendOf(*engine, 1, 3) == nullptr);
    CHECK_FALSE(s.panelRow(1).data().exists());
    CHECK(s.panelRow(1).fader.valueDb() == kMinDb);

    // Tecleado: el valor de una fila sin envío lo crea con ese nivel (una orden), como en la columna.
    s.orders = 0;
    s.panelRow(4).value.onClick();
    REQUIRE(s.view.levelEntry().isOpen());
    s.view.levelEntry().setName("-7,5");
    REQUIRE(s.view.levelEntry().submit());
    CHECK(s.orders == 1);
    REQUIRE(sendOf(*engine, 4, 3) != nullptr);
    CHECK(near(sendOf(*engine, 4, 3)->gainDb, -7.5f));

    // «→» abre la Cadena del canal que manda y cierra el panel.
    s.panelRow(2).open.onClick();
    CHECK(s.view.channel() == ch(2));
    CHECK_FALSE(s.view.receives().isOpen());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163c widget: with SHOW the fader and M of the sends that exist stay alive and the rest says why",
                 "[ws163c][widget][chain][show]")
{
    auto engine = std::make_unique<MockEngine>(session(0), EditionLimits::unlimited());
    REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(3)), false, -12.0f, false) == CommandResult::Ok);
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    Screen s(*engine, ch(3));
    s.view.openReceives();
    REQUIRE(s.view.receives().isOpen());

    // La fila que existe: fader y M vivos.
    s.orders = 0;
    dragThumbToDb(s.panelRow(1).fader, -5.0f);
    CHECK(s.orders == 1);
    CHECK(near(sendOf(*engine, 1, 3)->gainDb, -5.0f));
    s.panelRow(1).mute.onClick();
    CHECK(s.orders == 2);
    CHECK(sendOf(*engine, 1, 3)->mute);
    CHECK(s.notices() == 0);

    // Post/Pre y quitar: no cambian nada de routing y dicen el motivo (un solo aviso por acción).
    s.orders = 0;
    s.panelRow(1).pre.onClick();
    CHECK(s.orders == 0);
    CHECK(s.notices() == 1);
    CHECK(s.statuses.back() == routingShowReason());
    s.panelRow(1).remove.onClick();
    CHECK(s.orders == 0);
    CHECK(s.notices() == 2);
    CHECK(sendOf(*engine, 1, 3) != nullptr);

    // Una fila sin envío: atenuada con el motivo; soltar su fader dice «Este envío aún no existe» y no crea nada.
    auto& bajo = s.panelRow(2);
    CHECK(bajo.data().locked);
    CHECK(bajo.data().lockedReason == sendMissingShowReason());
    CHECK(bajo.fader.blocked());
    CHECK(bajo.getAlpha() == 1.0f);
    CHECK(bajo.fader.getAlpha() < 1.0f);
    const int noticesBefore = s.notices();
    bajo.fader.pressAt(bajo.fader.xForDb(-9.0f));
    bajo.fader.releaseAt(bajo.fader.xForDb(-9.0f));
    CHECK(s.notices() == noticesBefore + 1);
    CHECK(s.statuses.back() == sendMissingShowReason());
    CHECK(s.orders == 0);
    CHECK(sendOf(*engine, 2, 3) == nullptr);
    bajo.mute.onClick();
    CHECK(s.notices() == noticesBefore + 2); // M de una fila sin envío: un aviso, sin orden
    CHECK(s.orders == 0);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163c widget: + Bus de efecto is the last thing of the send rows, whatever the number of buses",
                 "[ws163c][widget][chain]")
{
    for (const int extra : {0, 1, 6})
    {
        INFO(extra);
        auto engine = std::make_unique<MockEngine>(session(extra), EditionLimits::unlimited());
        REQUIRE(engine->addSend(ch(1), SendTarget::toSidechain(pl(3)), true, 0.0f, false) == CommandResult::Ok);
        Screen s(*engine, ch(1));
        auto& column = s.view.column();
        auto& button = column.addEffectBusButton();
        REQUIRE(button.isVisible());
        CHECK(button.text() == juce::String::fromUTF8("+ Bus de efecto"));
        const int rows = column.rowCount();
        REQUIRE(rows == 1 + extra); // Bus FX y los extra
        // Debajo de la última fila de envío y encima de las keys.
        const auto lastRow = column.rowFor(ch(extra == 0 ? 3u : static_cast<std::uint32_t>(4 + extra)));
        REQUIRE(lastRow != nullptr);
        CHECK(button.getY() >= lastRow->getBottom());
        CHECK(button.getBottom() <= column.listContentHeight());
        REQUIRE(column.keyCount() == 1);
        CHECK(column.keyFor(column.data().keys.front().send)->getY() >= button.getBottom());
    }
}

TEST_CASE_METHOD(JuceFixture, "ws163c widget: + Bus de efecto asks for a library pick and with SHOW only says why",
                 "[ws163c][widget][chain]")
{
    auto engine = std::make_unique<MockEngine>(session(0), EditionLimits::unlimited());
    Screen s(*engine, ch(2));
    std::vector<ChannelId> asked;
    s.view.onRequestEffectBus = [&asked](ChannelId c) { asked.push_back(c); };
    s.orders = 0;
    s.view.column().addEffectBusButton().onClick();
    REQUIRE(asked.size() == 1);
    CHECK(asked.front() == ch(2));
    CHECK(s.orders == 0); // pedir el plugin no crea nada: el bus nace al elegirlo
    CHECK(s.notices() == 0);

    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    s.orders = 0;
    s.view.column().addEffectBusButton().onClick();
    CHECK(asked.size() == 1);
    CHECK(s.notices() == 1);
    CHECK(s.statuses.back() == effectBusShowReason());
    CHECK(s.view.column().addEffectBusButton().getAlpha() < 1.0f);
    CHECK(s.orders == 0);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163c widget: + Bus de efecto, tapping a plugin creates bus and plugin in one order, no send, and "
                 "the new row is at -inf until its fader is released",
                 "[ws163c][widget][chain]")
{
    auto engine = std::make_unique<MockEngine>(session(0), EditionLimits::unlimited());
    LibraryRack r(*engine);
    r.rack.showMode(Mode::Chain);
    auto* chain = r.rack.chainView();
    REQUIRE(chain != nullptr);
    chain->setChannel(ch(1));
    const auto busesBefore = engine->state().channels.size();

    chain->column().addEffectBusButton().onClick();
    REQUIRE(r.rack.pluginsVisible());
    REQUIRE(r.rack.pluginsView()->pickTarget().has_value());
    const auto target = *r.rack.pluginsView()->pickTarget();
    CHECK(target.newEffectBus);
    CHECK(target.channel == ch(1));
    CHECK(engine->state().channels.size() == busesBefore); // abrir la biblioteca no crea nada
    CHECK(engine->state().channels[0].sends.empty());

    std::vector<CommandResult> results;
    const auto forward = r.rack.pluginsView()->onResult;
    r.rack.pluginsView()->onResult = [&](CommandResult res, const juce::String& text)
    {
        results.push_back(res);
        if (forward)
            forward(res, text);
    };
    const int row = reverbRow(*r.rack.pluginsView());
    REQUIRE(row >= 0);
    r.rack.pluginsView()->selectRow(row);                            // un toque en la tarjeta: sin «Elegir»
    REQUIRE(engine->state().channels.size() == busesBefore + 1);     // bus y plugin de una vez
    CHECK(results == std::vector<CommandResult>{CommandResult::Ok}); // un solo aviso
    const auto bus = engine->state().channels.back();
    CHECK(bus.bus);
    CHECK(bus.name == "Reverb");
    REQUIRE(bus.slots.size() == 1);
    CHECK(bus.slots.front().label == "Reverb Sala");
    CHECK(bus.out == engine->state().channels[0].out); // sale por la salida de este canal
    // ADR-0013 decision 2: ningun envio por adelantado, ni cerrado.
    CHECK(sendOf(*engine, 1, bus.id.value) == nullptr);
    CHECK(engine->state().channels[0].sends.empty());

    // Vuelve a la Cadena del mismo canal y la fila nueva esta a −∞ como cualquier fila sin envio.
    CHECK_FALSE(r.rack.pluginsVisible());
    REQUIRE(r.rack.chainVisible());
    CHECK(chain->channel() == ch(1));
    auto* newRow = chain->column().rowFor(bus.id);
    REQUIRE(newRow != nullptr);
    CHECK_FALSE(newRow->data().exists());
    CHECK(newRow->fader.valueDb() == kMinDb);
    CHECK(newRow->value.text().contains(juce::String::fromUTF8("\xe2\x88\x9e"))); // «−∞ dB»
    // Al soltar su fader nace el envio (post-fader, con ese nivel).
    dragThumbToDb(newRow->fader, -12.0f);
    REQUIRE(sendOf(*engine, 1, bus.id.value) != nullptr);
    CHECK(near(sendOf(*engine, 1, bus.id.value)->gainDb, -12.0f));
    CHECK_FALSE(sendOf(*engine, 1, bus.id.value)->pre);
}

TEST_CASE_METHOD(JuceFixture, "ws163c widget: a second tap on the card after the bus was created creates no second bus",
                 "[ws163c][widget][chain]")
{
    auto engine = std::make_unique<MockEngine>(session(0), EditionLimits::unlimited());
    LibraryRack r(*engine);
    r.rack.showMode(Mode::Chain);
    auto* chain = r.rack.chainView();
    REQUIRE(chain != nullptr);
    chain->setChannel(ch(1));
    const auto before = engine->state().channels.size();
    chain->column().addEffectBusButton().onClick();
    REQUIRE(r.rack.pluginsVisible());
    auto* library = r.rack.pluginsView();
    const int row = reverbRow(*library);
    REQUIRE(row >= 0);
    library->selectRow(row);
    library->selectRow(row); // el doble toque: la biblioteca ya se cerro al crear el bus
    CHECK(engine->state().channels.size() == before + 1);
    CHECK(engine->state().channels[0].slots.size() == 2); // y no se cargo nada en el canal de partida
    CHECK_FALSE(r.rack.pluginsVisible());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163c widget: when the engine refuses the bus the library says so once, nothing is created and no "
                 "row appears",
                 "[ws163c][widget][chain]")
{
    EditionLimits limits = EditionLimits::unlimited();
    limits.channels = 4; // la sesion ya tiene cuatro canales
    auto engine = std::make_unique<MockEngine>(session(0), limits);
    LibraryRack r(*engine);
    r.rack.showMode(Mode::Chain);
    auto* chain = r.rack.chainView();
    REQUIRE(chain != nullptr);
    chain->setChannel(ch(1));
    const int rowsBefore = chain->column().rowCount();
    chain->column().addEffectBusButton().onClick();
    REQUIRE(r.rack.pluginsVisible());
    std::vector<CommandResult> results;
    const auto forward = r.rack.pluginsView()->onResult;
    r.rack.pluginsView()->onResult = [&](CommandResult res, const juce::String& text)
    {
        results.push_back(res);
        if (forward)
            forward(res, text);
    };
    const int row = reverbRow(*r.rack.pluginsView());
    REQUIRE(row >= 0);
    r.rack.pluginsView()->selectRow(row);
    CHECK(results == std::vector<CommandResult>{CommandResult::LimitReached}); // un solo aviso
    CHECK(engine->state().channels.size() == 4);
    CHECK(engine->state().channels[0].sends.empty());
    CHECK(chain->column().rowCount() == rowsBefore);
    CHECK(r.rack.pluginsVisible()); // la biblioteca sigue abierta: nada se creo
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws163c widget: leaving the library of + Bus de efecto creates nothing and from the Chain of a bus the "
    "new bus leaves by that bus output without a send",
    "[ws163c][widget][chain]")
{
    auto engine = std::make_unique<MockEngine>(session(0), EditionLimits::unlimited());
    LibraryRack r(*engine);
    r.rack.showMode(Mode::Chain);
    auto* chain = r.rack.chainView();
    REQUIRE(chain != nullptr);
    chain->setChannel(ch(2));
    const auto before = engine->state().channels.size();
    chain->column().addEffectBusButton().onClick();
    REQUIRE(r.rack.pluginsVisible());
    r.rack.pluginsView()->onClose();
    CHECK_FALSE(r.rack.pluginsVisible());
    CHECK(r.rack.chainVisible());
    CHECK(engine->state().channels.size() == before);
    CHECK(chain->channel() == ch(2));
    CHECK(chain->selectedNode().value == 0);

    // Desde la Cadena de un bus («Bus FX»): lo mismo que desde un canal. El bus nuevo sale por la salida de «Bus FX»,
    // no lleva ningun envio y su fila en la columna de «Bus FX» esta a -inf; al soltar el fader nace el envio Bus FX ->
    // Reverb.
    chain->setChannel(ch(3));
    chain->column().addEffectBusButton().onClick();
    REQUIRE(r.rack.pluginsVisible());
    const int row = reverbRow(*r.rack.pluginsView());
    REQUIRE(row >= 0);
    r.rack.pluginsView()->selectRow(row);
    REQUIRE(engine->state().channels.size() == before + 1);
    const auto reverb = engine->state().channels.back().id;
    CHECK(engine->state().channels.back().out == engine->state().channels[2].out);
    CHECK(sendOf(*engine, 3, reverb.value) == nullptr);
    CHECK(chain->channel() == ch(3));
    auto* newRow = chain->column().rowFor(reverb);
    REQUIRE(newRow != nullptr);
    CHECK_FALSE(newRow->data().exists());
    CHECK_FALSE(newRow->data().locked); // un bus nuevo no cierra ningun bucle
    dragThumbToDb(newRow->fader, -9.0f);
    REQUIRE(sendOf(*engine, 3, reverb.value) != nullptr);
    CHECK(near(sendOf(*engine, 3, reverb.value)->gainDb, -9.0f));

    // Con SHOW la biblioteca no se abre desde «+ Bus de efecto».
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    chain->column().addEffectBusButton().onClick();
    CHECK_FALSE(r.rack.pluginsVisible());
    CHECK(engine->state().channels.size() == before + 1);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163c widget: case b of WS-184 takes 4 touches for the first channel and 2 for each one more, "
                 "counted by the real actions",
                 "[ws163c][widget][chain][touches]")
{
    auto engine = std::make_unique<MockEngine>(session(0), EditionLimits::unlimited());
    LibraryRack r(*engine);
    // Cada toque es UNA llamada de estas funciones: el contador sube dentro de la propia accion, no aparte.
    int touches = 0;
    const auto tapTab = [&]
    {
        ++touches;
        r.rack.showMode(Mode::Chain);
    };
    const auto tapButton = [&](IconButton& b)
    {
        ++touches;
        b.onClick();
    };
    const auto tapCard = [&](PluginLibraryView& library, int row)
    {
        ++touches;
        library.selectRow(row);
    };
    const auto tapFader = [&](ChainOutputColumn::RowView& row, float db)
    {
        ++touches;
        dragThumbToDb(row.fader, db);
    };

    tapTab(); // toque 1: CADENA
    auto* chain = r.rack.chainView();
    REQUIRE(chain != nullptr);
    chain->setChannel(ch(1)); // el canal de partida (no es un toque: es el canal en el que se estaba)
    tapButton(chain->column().addEffectBusButton()); // toque 2: «+ Bus de efecto»
    REQUIRE(r.rack.pluginsVisible());
    const int row = reverbRow(*r.rack.pluginsView());
    REQUIRE(row >= 0);
    tapCard(*r.rack.pluginsView(), row); // toque 3: la tarjeta de la reverb
    REQUIRE(r.rack.chainVisible());
    const auto reverb = engine->state().channels.back().id;
    auto* firstRow = chain->column().rowFor(reverb);
    REQUIRE(firstRow != nullptr);
    CHECK_FALSE(firstRow->data().exists());
    tapFader(*firstRow, -12.0f); // toque 4: la fila del bus a −12 (al soltar nace el envio)
    CHECK(touches == 4);
    REQUIRE(sendOf(*engine, 1, reverb.value) != nullptr);
    CHECK(near(sendOf(*engine, 1, reverb.value)->gainDb, -12.0f));

    // Cada canal mas: › y su fila (al soltar el fader se crea el envio): 2 toques. Se hacen tres canales.
    for (const std::uint32_t channel : {2u, 3u, 4u})
    {
        INFO(channel);
        const int before = touches;
        tapButton(chain->nextButton());
        REQUIRE(chain->channel() == ch(channel));
        auto* rowN = chain->column().rowFor(reverb);
        REQUIRE(rowN != nullptr);
        CHECK_FALSE(rowN->data().exists());
        tapFader(*rowN, -12.0f);
        CHECK(touches - before == 2);
        REQUIRE(sendOf(*engine, channel, reverb.value) != nullptr);
        CHECK(near(sendOf(*engine, channel, reverb.value)->gainDb, -12.0f));
        CHECK_FALSE(sendOf(*engine, channel, reverb.value)->pre);
    }
    // La reverb es una sola: un bus nuevo y un plugin; cuatro envios.
    const auto buses = std::count_if(engine->state().channels.begin(), engine->state().channels.end(),
                                     [](const ChannelView& c) { return c.bus; });
    CHECK(buses == 2); // Bus FX y Reverb
    CHECK(engine->state().channels.back().slots.size() == 1);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163c widget: a Recibe de row that would close a loop is dimmed with its reason and sends no order",
                 "[ws163c][widget][chain]")
{
    auto engine = std::make_unique<MockEngine>(session(1), EditionLimits::unlimited());
    // «Bus FX» (3) ya manda a «Delay» (5): «Delay» no puede mandar a «Bus FX» (cerraria un bucle).
    REQUIRE(engine->addSend(ch(3), SendTarget::toBus(ch(5)), false, -6.0f, false) == CommandResult::Ok);
    Screen s(*engine, ch(3));
    s.view.openReceives();
    REQUIRE(s.view.receives().isOpen());
    auto& delay = s.panelRow(5);
    REQUIRE(delay.data().locked);
    CHECK_FALSE(delay.data().lockedReason.empty());
    CHECK(delay.data().lockedReason == busReceiveRows(engine->state(), ch(3), false)[3].lockedReason);
    CHECK(delay.fader.blocked());
    CHECK(delay.fader.getAlpha() < 1.0f);
    CHECK(delay.mute.getAlpha() < 1.0f); // sin envio
    s.orders = 0;
    dragThumbToDb(delay.fader, -9.0f);
    CHECK(s.notices() == 1); // un solo aviso: por que no se puede
    CHECK(s.statuses.back() == delay.data().lockedReason);
    CHECK(s.orders == 0);
    delay.mute.onClick();
    CHECK(s.orders == 0);
    delay.pre.onClick();
    CHECK(s.orders == 0);
    CHECK(sendOf(*engine, 5, 3) == nullptr);
    // Teclear su valor tampoco crea nada: dice el motivo.
    delay.value.onClick();
    CHECK_FALSE(s.view.levelEntry().isOpen());
    CHECK(s.orders == 0);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163c widget: the status label is hidden while Recibe de is open, with and without SHOW, in Normal "
                 "and Touch",
                 "[ws163c][widget][chain]")
{
    for (const auto density : {Density::Normal, Density::Touch})
        for (const bool show : {false, true})
        {
            INFO(static_cast<int>(density) << (show ? " SHOW" : ""));
            auto engine = std::make_unique<MockEngine>(session(0), EditionLimits::unlimited());
            Screen s(*engine, ch(3), density);
            if (show)
                REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
            REQUIRE_FALSE(s.view.statusBounds().isEmpty());
            CHECK(s.view.statusShown());
            s.view.openReceives();
            REQUIRE(s.view.receives().isOpen());
            CHECK_FALSE(s.view.statusShown());
            s.view.closeReceives();
            CHECK(s.view.statusShown());
        }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163c widget: after creating an effect bus with many buses the list scrolls so the new row is "
                 "in view",
                 "[ws163c][widget][chain]")
{
    auto engine = std::make_unique<MockEngine>(session(9), EditionLimits::unlimited());
    LibraryRack r(*engine, Density::Touch);
    r.rack.showMode(Mode::Chain);
    auto* chain = r.rack.chainView();
    REQUIRE(chain != nullptr);
    chain->setChannel(ch(1));
    auto& column = chain->column();
    REQUIRE(column.rowCount() == 10);
    CHECK(column.viewport().getViewPositionY() == 0);
    column.addEffectBusButton().onClick();
    REQUIRE(r.rack.pluginsVisible());
    const int row = reverbRow(*r.rack.pluginsView());
    REQUIRE(row >= 0);
    r.rack.pluginsView()->selectRow(row);
    REQUIRE(r.rack.chainVisible());
    REQUIRE(column.rowCount() == 11);
    auto* newRow = column.rowFor(engine->state().channels.back().id);
    REQUIRE(newRow != nullptr);
    const auto& vp = column.viewport();
    CHECK(vp.getViewPositionY() > 0);
    const int top = newRow->getY() - vp.getViewPositionY();
    CHECK(top >= 0);
    CHECK(top + newRow->getHeight() <= vp.getMaximumVisibleHeight());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163c widget: Recibe de follows the engine while it is open without rebuilding its rows",
                 "[ws163c][widget][chain]")
{
    auto engine = std::make_unique<MockEngine>(session(0), EditionLimits::unlimited());
    REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(3)), false, -12.0f, false) == CommandResult::Ok);
    Screen s(*engine, ch(3));
    s.view.openReceives();
    REQUIRE(s.view.receives().isOpen());
    const int rebuilds = s.view.receives().rebuilds();
    // Un cambio de nivel desde fuera (el Rack, el remoto, un cue) se ve en la fila sin reconstruirla.
    const auto* send = sendOf(*engine, 1, 3);
    REQUIRE(send != nullptr);
    REQUIRE(engine->setSendLevel(ch(1), send->id, -4.0f, false) == CommandResult::Ok);
    CHECK(near(s.panelRow(1).fader.valueDb(), -4.0f));
    CHECK(s.view.receives().rebuilds() == rebuilds);
    // Y un envío creado desde fuera pasa de −∞ a existir.
    REQUIRE(engine->addSend(ch(2), SendTarget::toBus(ch(3)), false, -20.0f, false) == CommandResult::Ok);
    CHECK(s.panelRow(2).data().exists());
    CHECK(near(s.panelRow(2).fader.valueDb(), -20.0f));
    CHECK(s.view.receives().data().title == juce::String::fromUTF8("RECIBE DE \xC2\xB7 2 canales"));
    // El resumen del bloque también cambia.
    CHECK(s.view.state().findNode(inNode(3))->label == "RECIBE DE \xC2\xB7 2 canales");
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163c widget: the new controls are at least one touch target (44 / 56 px), fit the view and do not "
                 "overlap",
                 "[ws163c][widget][chain][touch]")
{
    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto size : {std::pair<int, int>{1366, 768}, std::pair<int, int>{1920, 1080}})
        {
            INFO(static_cast<int>(density));
            INFO(size.first);
            const int ctl = ctlOf(density);
            auto engine = std::make_unique<MockEngine>(session(8), EditionLimits::unlimited());
            REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(3)), false, -12.0f, false) == CommandResult::Ok);
            Screen s(*engine, ch(3), density, size.first, size.second);

            // «+ Bus de efecto» de la columna.
            auto& button = s.view.column().addEffectBusButton();
            REQUIRE(button.isVisible());
            CHECK(button.getHeight() >= ctl);
            CHECK(button.getWidth() >= ctl);
            CHECK(s.view.column().getLocalArea(&button, button.getLocalBounds()).getRight() <=
                  s.view.column().getWidth());

            // El bloque «RECIBE DE» del lienzo.
            const auto* box = s.view.geometry().find(inNode(3));
            REQUIRE(box != nullptr);
            CHECK(box->rect.h >= ctl);

            // El panel: la caja cabe en la vista; «Cerrar» y cada control de cada fila miden al menos un objetivo.
            s.view.openReceives();
            auto& panel = s.view.receives();
            REQUIRE(panel.isOpen());
            CHECK(panel.getBounds() == s.view.getLocalBounds());
            const auto boxBounds = panel.boxBounds();
            CHECK(s.view.getLocalBounds().contains(boxBounds));
            REQUIRE(panel.closeButton().isVisible());
            CHECK(panel.closeButton().getHeight() >= ctl);
            CHECK(panel.closeButton().getWidth() >= ctl);
            REQUIRE(panel.rowCount() == 3 + 8);
            for (const std::uint32_t from : {1u, 2u, 4u, 5u})
            {
                auto& row = s.panelRow(from);
                std::vector<juce::Component*> controls{&row.pre, &row.mute, &row.open, &row.value, &row.fader};
                if (row.data().exists())
                    controls.push_back(&row.remove);
                for (auto* c : controls)
                {
                    INFO(c->getTitle());
                    CHECK(c->getHeight() >= ctl);
                    CHECK(c->getWidth() >= ctl);
                    // Cabe dentro del ancho de la caja del panel.
                    CHECK(panel.getLocalArea(c, c->getLocalBounds()).getRight() <= boxBounds.getRight());
                }
                CHECK(row.getHeight() >= 2 * ctl);
            }
            // Las filas no se pisan y la barra de la lista no tapa «→» ni la papelera.
            auto& a = s.panelRow(1);
            auto& b = s.panelRow(2);
            CHECK_FALSE(a.getBounds().intersects(b.getBounds()));
            const int scroll = panel.viewport().getScrollBarThickness();
            CHECK(panel.viewport().getMaximumVisibleWidth() >= a.getWidth() + 8 - 1);
            CHECK(scroll > 0);
        }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163c widget: the controls of Recibe de and + Bus de efecto have help linked and fit a bubble",
                 "[ws163c][widget][chain][help]")
{
    for (const char* id : {"chain.add-effect-bus", "chain.receives", "chain.receives-close", "chain.recv-send-open"})
    {
        INFO(id);
        const auto text = helpText(id);
        CHECK(text.size() > 20);
        CHECK(static_cast<int>(juce::String::fromUTF8(text.c_str()).length()) <= 320);
    }
    auto engine = std::make_unique<MockEngine>(session(1), EditionLimits::unlimited());
    REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(3)), false, -12.0f, false) == CommandResult::Ok);
    Screen s(*engine, ch(3));
    CHECK(help::idOf(s.view.column().addEffectBusButton()) == "chain.add-effect-bus");
    s.view.openReceives();
    auto& panel = s.view.receives();
    CHECK(help::idOf(panel) == "chain.receives");
    CHECK(help::idOf(panel.closeButton()) == "chain.receives-close");
    auto& row = s.panelRow(1);
    CHECK(help::idOf(row.fader) == "chain.col-send-fader");
    CHECK(help::idOf(row.value) == "chain.col-send-value");
    CHECK(help::idOf(row.pre) == "chain.col-send-tap");
    CHECK(help::idOf(row.mute) == "chain.col-send-mute");
    CHECK(help::idOf(row.open) == "chain.recv-send-open");
    CHECK(help::idOf(row.remove) == "chain.col-send-remove");
    // El bloque del bus se explica en la hoja ⓘ y en el globo del nodo.
    const auto& node = *s.view.state().findNode(inNode(3));
    const auto hover = nodeHoverText(node, true);
    CHECK(hover.find("RECIBE DE") != std::string::npos);
}
