// WS-163 (b): la columna «Salida y envíos» de la Cadena, con widgets JUCE sin ventana conectados a MockEngine (nada en
// el escritorio, ninguna entrada simulada, ningún dispositivo): la columna fija a la derecha con «Va a», «Hasta la PA»,
// el fader y una fila por bus; el reparto del ancho a 1366 y 1920 px (Normal y Táctil) con y sin panel de selección;
// crear un envío al soltar el fader de una fila (una sola orden, con ese nivel, sin pasar por 0 dB); M, Post/Pre y
// quitar; el nivel tecleable; «Va a»; las keys; SHOW; la lista que se desplaza; los objetivos táctiles y la ayuda.
// Nombres de TEST_CASE sólo ASCII; etiqueta [ws163b].

#include "ChainTestSupport.h"
#include "SliderTestSupport.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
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

/// ChainTestSupport (1 Voz, 2 Bajo, 3 Bus FX, 4 Guitarra) más `extraBuses` buses: 5 «Delay», 6 «Reverb», 7 «Bus 7»...
SessionModel session(int extraBuses)
{
    auto s = makeSession();
    makeParallel(s.channels[1]);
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

/// El Rack completo (como en la app) con una Cadena a la vista y un contador de lo que cuenta al usuario.
struct Rig
{
    explicit Rig(Density d = Density::Normal, ChannelId channel = ch(1), int extraBuses = 0, int width = 1366,
                 int height = 768)
    {
        engine = std::make_unique<MockEngine>(session(extraBuses), EditionLimits::unlimited());
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setSize(width, height);
        rack->showMode(Mode::Chain);
        chain = rack->chainView();
        REQUIRE(chain != nullptr);
        chain->setChannel(channel);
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

    ChainOutputColumn& column() const
    {
        return chain->column();
    }
    ChainOutputColumn::RowView& row(std::uint32_t bus) const
    {
        auto* r = chain->column().rowFor(ch(bus));
        REQUIRE(r != nullptr);
        return *r;
    }
    /// Avisos que ha recibido el usuario: textos de estado, textos de «hecho» y resultados que no son Ok.
    int notices() const
    {
        int failed = 0;
        for (const auto r : results)
            failed += r == CommandResult::Ok || r == CommandResult::NoChange ? 0 : 1;
        return static_cast<int>(statuses.size()) + okNotices + failed;
    }
    const std::vector<SendLine>& sendsOf(std::size_t channelIndex) const
    {
        return engine->state().channels[channelIndex].sends;
    }

    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
    ChainView* chain = nullptr;
    std::vector<CommandResult> results;
    std::vector<std::string> statuses;
    int okNotices = 0;
};

/// La Cadena sola con un contador de lo que manda el motor: cada orden que cambia algo avisa una vez (`orders`).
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
    ChainOutputColumn::RowView& row(std::uint32_t bus)
    {
        auto* r = view.column().rowFor(ch(bus));
        REQUIRE(r != nullptr);
        return *r;
    }
    MockEngine& engine;
    ChainView view;
    int orders = 0;
    std::vector<CommandResult> results;
    std::vector<std::string> statuses;
    int okNotices = 0;
};

float xAt(const LevelSlider& slider, float db)
{
    return slider.xForDb(db);
}

/// Lleva el fader a `db`: agarra el mando donde está, lo arrastra hasta `db` y suelta (WS-277: un toque ya no mueve).
void dragThumbToDb(LevelSlider& slider, float db)
{
    dragSliderToX(slider, xAt(slider, db));
}

bool near(float a, float b, float tol = 0.06f)
{
    return std::abs(a - b) <= tol;
}

std::string helpText(const char* id)
{
    const auto* entry = help::find(id);
    REQUIRE(entry != nullptr);
    return std::string(entry->text);
}

juce::Rectangle<int> inChain(const Rig& r, juce::Component& c, juce::Rectangle<int> local)
{
    return r.chain->getLocalArea(&c, local);
}
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws163b widget: the column is fixed at the right with Va a, the PA latency, the fader and one row per "
                 "bus, in Normal and Touch at 1366x768 and 1920x1080",
                 "[ws163b][widget][chain]")
{
    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto size : {std::pair<int, int>{1366, 768}, std::pair<int, int>{1920, 1080}})
        {
            INFO(static_cast<int>(density) << " " << size.first << "x" << size.second);
            Rig r(density, ch(1), 2, size.first, size.second);
            auto& column = r.column();
            REQUIRE(column.isVisible());
            // Fija a la derecha, con el ancho de la densidad, de arriba a abajo de la Cadena, sin tapar el lienzo.
            CHECK(column.getWidth() == chainSideWidth(density));
            CHECK(column.getRight() == r.chain->getWidth());
            CHECK(column.getY() >= r.chain->bandsHeight());
            CHECK(column.getBottom() == r.chain->getHeight());
            const auto& split = r.chain->widthSplit();
            CHECK_FALSE(split.coversColumn); // sin panel de selección, siempre se ve
            CHECK(split.canvas + split.column == r.chain->getWidth());
            CHECK(r.chain->canvas().getParentWidth() <= split.canvas);
            // Contenido, de arriba abajo: «Va a», «Hasta la PA», el fader con su valor y las filas.
            CHECK(column.routeCell().port().startsWith("Va a: "));
            CHECK(column.routeCell().getBottom() <= column.paBounds().getY() + 1);
            CHECK(column.paBounds().getBottom() <= column.faderSlider().getY() + 1);
            CHECK(column.faderSlider().getBottom() <= column.viewport().getY());
            CHECK(column.faderValueButton().text() == juce::String::fromUTF8(gainText(0.0f).c_str()));
            REQUIRE(column.rowCount() == 3); // 3 Bus FX, 5 Delay y 6 Reverb
            CHECK(r.row(3).data().busName == "3 Bus FX");
            CHECK(r.row(6).data().busName == "6 Reverb");
            // «Hasta la PA» sale del canal.
            CHECK(column.data().pa.startsWith("Hasta la PA "));
            // Un canal sin plugins en la lista de keys no enseña keys.
            CHECK(column.keyCount() == 0);
        }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163b widget: with the selection panel open the three share the width at 1366 Normal and the panel "
                 "covers the column in Touch, and the end of channel is never hidden",
                 "[ws163b][widget][chain][layout]")
{
    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto size : {std::pair<int, int>{1366, 768}, std::pair<int, int>{1920, 1080}})
        {
            INFO(static_cast<int>(density) << " " << size.first << "x" << size.second);
            Rig r(density, ch(1), 0, size.first, size.second);
            auto& column = r.column();
            REQUIRE(column.isVisible());
            r.chain->selectNode(preNode(1)); // el fin de canal (lo que tapaba el panel interino a 1366 px)
            REQUIRE(r.chain->sidePanelVisible());
            const auto expected = splitChainWidth(r.chain->getWidth(), density, true);
            CHECK(r.chain->widthSplit() == expected);
            const auto panel = r.chain->sidePanel().getBounds();
            const auto columnBounds = column.getBounds();
            const bool covers = expected.coversColumn;
            // 1366 px Normal cabe con los tres; Táctil no; a 1920 caben siempre.
            if (size.first == 1920 || density == Density::Normal)
                CHECK_FALSE(covers);
            else
                CHECK(covers);
            if (covers)
            {
                CHECK_FALSE(column.isVisible()); // el panel está sobre su sitio
                CHECK(panel.getX() >= columnBounds.getX() - 1);
                CHECK(panel.getRight() <= r.chain->getWidth());
            }
            else
            {
                CHECK(column.isVisible());
                CHECK_FALSE(panel.intersects(columnBounds)); // uno al lado del otro
                CHECK(panel.getRight() <= columnBounds.getX());
            }
            // El lienzo conserva al menos dos columnas de nodo y el panel no entra en él.
            CHECK(expected.canvas >= minCanvasWidth(density));
            CHECK(panel.getX() >= expected.canvas);
            // El fin de canal, desplazado hasta el final, queda entero a la izquierda del panel y de la columna.
            r.chain->scrollTo(r.chain->canvas().contentWidth(), 0);
            const auto* end = r.chain->geometry().find(preNode(1));
            REQUIRE(end != nullptr);
            const auto endRect =
                inChain(r, r.chain->canvas(), juce::Rectangle<int>(end->rect.x, end->rect.y, end->rect.w, end->rect.h));
            CHECK_FALSE(endRect.intersects(panel));
            if (column.isVisible())
                CHECK_FALSE(endRect.intersects(columnBounds));
            CHECK(endRect.getRight() <= expected.canvas);
            // Sin selección vuelve todo: la columna se ve y el panel se va.
            r.chain->clearSelection();
            CHECK_FALSE(r.chain->sidePanelVisible());
            CHECK(column.isVisible());
            CHECK_FALSE(r.chain->widthSplit().coversColumn);
        }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163b widget: releasing the fader of a row without a send creates exactly one send with that level "
                 "and never passes through 0 dB",
                 "[ws163b][widget][chain][send]")
{
    auto engine = std::make_unique<MockEngine>(session(0), EditionLimits::unlimited());
    Screen s(*engine, ch(1));
    auto& row = s.row(3);
    CHECK_FALSE(row.data().exists());
    CHECK(row.data().gainDb == kMinDb);
    CHECK(row.fader.valueDb() == kMinDb);
    // Pulsar, arrastrar por encima de 0 dB y volver: ninguna orden hasta soltar.
    pressThumb(row.fader);
    CHECK(s.orders == 0);
    for (const float db : {-30.0f, -10.0f, 0.0f, 4.0f, -3.0f, -12.0f})
    {
        row.fader.dragAt(xAt(row.fader, db));
        CHECK(s.orders == 0);
        CHECK(engine->state().channels[0].sends.empty()); // nunca hay un envío intermedio, ni a 0 dB
    }
    CHECK(near(row.fader.valueDb(), -12.0f));
    row.fader.releaseAt(xAt(row.fader, -12.0f));
    CHECK(s.orders == 1); // UNA orden
    REQUIRE(engine->state().channels[0].sends.size() == 1);
    const auto send = engine->state().channels[0].sends.front();
    CHECK(send.toBus == ch(3));
    CHECK_FALSE(send.pre);
    CHECK_FALSE(send.mute);
    CHECK(near(send.gainDb, -12.0f));
    // La fila ya enseña el envío con su nivel; mover su fader lo cambia (una orden por cambio, no crea otro).
    CHECK(row.data().exists());
    CHECK(near(row.data().gainDb, -12.0f));
    const int before = s.orders;
    dragThumbToDb(row.fader, -5.0f);
    CHECK(s.orders == before + 1); // una orden por cada cambio de valor durante el arrastre (sin limitación, como el
                                   // fader del Rack); soltar no repite la última
    REQUIRE(engine->state().channels[0].sends.size() == 1);
    CHECK(near(engine->state().channels[0].sends.front().gainDb, -5.0f));
    // Ningún aviso al usuario (sale bien: la fila ya lo dice).
    CHECK(s.notices() == 0);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163b widget: a row released at -inf creates nothing and a row "
                 "that would close a loop says why and creates nothing",
                 "[ws163b][widget][chain][send]")
{
    auto engine = std::make_unique<MockEngine>(session(1), EditionLimits::unlimited());
    REQUIRE(engine->addSend(ch(3), SendTarget::toBus(ch(5)), false, -6.0f, false) == CommandResult::Ok); // 3 -> 5
    Screen s(*engine, ch(1));
    auto& row = s.row(3);
    // Soltar en -inf: nada que crear.
    const int orders = s.orders;
    dragThumbToDb(row.fader, kMinDb);
    CHECK(s.orders == orders);
    CHECK(engine->state().channels[0].sends.empty());
    CHECK(s.notices() == 0);
    // Desde «5 Delay», la fila de «3 Bus FX» cerraría un bucle: atenuada con el motivo, el fader no cambia nada y
    // tocarla dice el motivo UNA vez.
    s.view.setChannel(ch(5));
    auto& loop = s.row(3);
    CHECK(loop.data().locked);
    CHECK(loop.data().lockedReason.find("bucle") != std::string::npos);
    CHECK(loop.fader.blocked());
    CHECK(loop.fader.getAlpha() < 1.0f);
    const int ordersBefore = s.orders;
    loop.fader.pressAt(xAt(loop.fader, -10.0f)); // bloqueado: avisa y no arrastra
    loop.fader.releaseAt(xAt(loop.fader, -10.0f));
    CHECK(s.orders == ordersBefore);
    CHECK(s.notices() == 1);
    CHECK(s.statuses.back() == loop.data().lockedReason);
    CHECK(engine->state().channels[4].sends.empty());
    CHECK(loop.fader.valueDb() == kMinDb);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163b widget: M, Post/Pre and remove work on a send row; a row without a send explains itself",
                 "[ws163b][widget][chain][send]")
{
    auto engine = std::make_unique<MockEngine>(session(0), EditionLimits::unlimited());
    REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(3)), false, -8.0f, false) == CommandResult::Ok);
    Screen s(*engine, ch(1));
    auto& row = s.row(3);
    REQUIRE(row.data().exists());
    // M
    CHECK_FALSE(row.mute.isToggled());
    row.mute.onClick();
    CHECK(engine->state().channels[0].sends.front().mute);
    CHECK(row.mute.isToggled());
    CHECK(near(engine->state().channels[0].sends.front().gainDb, -8.0f)); // el mute no toca el nivel
    row.mute.onClick();
    CHECK_FALSE(engine->state().channels[0].sends.front().mute);
    // Post/Pre
    CHECK(row.pre.text() == "Post");
    row.pre.onClick();
    CHECK(engine->state().channels[0].sends.front().pre);
    CHECK(row.pre.text() == "Pre");
    row.pre.onClick();
    CHECK_FALSE(engine->state().channels[0].sends.front().pre);
    CHECK(s.notices() == 0);
    // Quitar
    CHECK(row.remove.isVisible());
    row.remove.onClick();
    CHECK(engine->state().channels[0].sends.empty());
    CHECK_FALSE(row.data().exists());
    CHECK_FALSE(row.remove.isVisible());
    CHECK(row.fader.valueDb() == kMinDb);
    CHECK(s.notices() == 1); // «Envío quitado»: el único aviso de la acción
    // En una fila sin envío, M y Post/Pre dicen qué hacer (un aviso por toque) y no mandan nada.
    const int orders = s.orders;
    const int noticesBefore = s.notices();
    row.mute.onClick();
    CHECK(s.notices() == noticesBefore + 1);
    CHECK(s.statuses.back() == sendNeedsFaderNotice());
    row.pre.onClick();
    CHECK(s.notices() == noticesBefore + 2);
    CHECK(s.statuses.back() == sendNeedsFaderNotice());
    CHECK(s.orders == orders);
    CHECK(row.mute.getAlpha() < 1.0f);
    CHECK(row.pre.getAlpha() < 1.0f);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163b widget: with SHOW fader and M of existing sends stay alive and Post/Pre, remove, Va a and the "
                 "rows without a send are dimmed with the reason and change nothing",
                 "[ws163b][widget][chain][show]")
{
    auto engine = std::make_unique<MockEngine>(session(1), EditionLimits::unlimited());
    REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(3)), false, -8.0f, false) == CommandResult::Ok);
    Screen s(*engine, ch(1));
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    auto& live = s.row(3);    // existe
    auto& blocked = s.row(5); // no existe
    REQUIRE(live.data().exists());
    REQUIRE_FALSE(blocked.data().exists());
    // Vivos
    CHECK(live.fader.getAlpha() == 1.0f);
    CHECK(live.mute.getAlpha() == 1.0f);
    CHECK_FALSE(live.fader.blocked());
    // Atenuados, con el motivo
    CHECK(live.pre.getAlpha() < 1.0f);
    CHECK(live.remove.getAlpha() < 1.0f);
    CHECK(live.pre.getDescription() == juce::String::fromUTF8(routingShowReason().c_str()));
    CHECK(blocked.fader.getAlpha() < 1.0f);
    CHECK(blocked.fader.blocked());
    CHECK(blocked.fader.getDescription() == juce::String::fromUTF8(sendMissingShowReason().c_str()));
    CHECK(s.view.column().routeCell().locked());

    // El nivel y el mute siguen funcionando.
    s.statuses.clear();
    dragThumbToDb(live.fader, -3.0f);
    CHECK(near(engine->state().channels[0].sends.front().gainDb, -3.0f));
    live.mute.onClick();
    CHECK(engine->state().channels[0].sends.front().mute);
    CHECK(s.notices() == 0);

    // Lo estructural no manda nada y avisa UNA vez del motivo.
    const int orders = s.orders;
    live.pre.onClick();
    CHECK(s.notices() == 1);
    CHECK(s.statuses.back() == routingShowReason());
    live.remove.onClick();
    CHECK(s.notices() == 2);
    CHECK(s.statuses.back() == routingShowReason());
    dragThumbToDb(blocked.fader, -10.0f);
    CHECK(s.notices() == 3);
    CHECK(s.statuses.back() == sendMissingShowReason());
    s.view.column().routeCell().onClick(); // «Va a»: la lista sale atenuada
    REQUIRE(s.view.overlayOpen());
    REQUIRE_FALSE(s.view.overlayEntries().empty());
    for (const auto& e : s.view.overlayEntries())
        if (!e.separator) // WS-166 (a): la línea entre las salidas y los grupos no es una opción
            CHECK(e.dimmed);
    CHECK(s.orders == orders); // ni una orden de routing
    CHECK(engine->state().channels[0].sends.size() == 1);
    CHECK_FALSE(engine->state().channels[0].sends.front().pre);
    s.view.closeOverlay();
    // Crear tecleando el nivel de una fila bloqueada tampoco crea: dice el motivo.
    s.view.openLevelEntry(ch(5));
    CHECK_FALSE(s.view.levelEntry().isOpen());
    CHECK(s.statuses.back() == sendMissingShowReason());
    CHECK(engine->state().channels[0].sends.size() == 1);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163b widget: the channel fader is the same value as the Rack's, moves with the finger and can be "
                 "typed, also with SHOW",
                 "[ws163b][widget][chain][fader]")
{
    for (const bool show : {false, true})
    {
        INFO(show);
        auto engine = std::make_unique<MockEngine>(session(0), EditionLimits::unlimited());
        Screen s(*engine, ch(1));
        if (show)
            REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
        auto& column = s.view.column();
        CHECK(column.faderSlider().getAlpha() == 1.0f);
        // El valor del Rack es el de la columna: un cambio fuera de la Cadena (el Rack, el remoto) se ve aquí.
        REQUIRE(engine->setTrimDb(ch(1), -7.0f) == CommandResult::Ok);
        s.view.refresh();
        CHECK(near(column.faderSlider().valueDb(), -7.0f));
        CHECK(column.faderValueButton().text() == juce::String::fromUTF8(gainText(-7.0f).c_str()));
        // Arrastrar mueve el fader del canal (setTrimDb): el mismo `gainDb` que lee el Rack.
        pressThumb(column.faderSlider());
        column.faderSlider().dragAt(xAt(column.faderSlider(), -20.0f));
        CHECK(near(engine->state().channels[0].gainDb, -20.0f));
        column.faderSlider().dragAt(xAt(column.faderSlider(), -2.0f));
        CHECK(near(engine->state().channels[0].gainDb, -2.0f));
        column.faderSlider().releaseAt(xAt(column.faderSlider(), -2.0f));
        CHECK(near(engine->state().channels[0].gainDb, -2.0f));
        CHECK(column.faderValueButton().text() ==
              juce::String::fromUTF8(gainText(engine->state().channels[0].gainDb).c_str()));
        // Teclear el valor.
        column.faderValueButton().onClick();
        REQUIRE(s.view.levelEntry().isOpen());
        s.view.levelEntry().setName("-9,5");
        CHECK(s.view.levelEntry().submit());
        CHECK(engine->state().channels[0].gainDb == -9.5f);
        CHECK(near(column.faderSlider().valueDb(), -9.5f));
        // -inf es el fondo del fader; uno fuera de rango no se acepta y el campo sigue abierto con el motivo.
        s.view.openLevelEntry();
        s.view.levelEntry().setName("-inf");
        CHECK(s.view.levelEntry().submit());
        CHECK(engine->state().channels[0].gainDb == kMinDb);
        s.view.openLevelEntry();
        s.view.levelEntry().setName("12");
        CHECK_FALSE(s.view.levelEntry().submit());
        CHECK(s.view.levelEntry().error() == juce::String::fromUTF8(levelEntryHelpText().c_str()));
        CHECK(engine->state().channels[0].gainDb == kMinDb);
        CHECK(s.notices() == 0);
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163b widget: Va a lists the outputs, choosing one is one order and the current one sends nothing",
                 "[ws163b][widget][chain][route]")
{
    auto engine = std::make_unique<MockEngine>(session(0), EditionLimits::unlimited());
    Screen s(*engine, ch(1));
    auto& cell = s.view.column().routeCell();
    const auto routeText = cell.port().toStdString();
    CHECK(routeText.rfind("Va a: ", 0) == 0);
    cell.onClick();
    REQUIRE(s.view.overlayOpen());
    // WS-166 (a): la lista es la de `goesToEntries` (las salidas y «+ Nuevo grupo…», con una línea entre ellas); antes
    // era la de `routeEntries`. Los separadores no son opciones.
    std::vector<ChoiceEntry> entries;
    for (const auto& e : s.view.overlayEntries())
        if (!e.separator)
            entries.push_back(e);
    const auto expected = goesToEntries(engine->state(), ch(1), false);
    REQUIRE(entries.size() == expected.size());
    REQUIRE(entries.size() >= 3);
    std::string current;
    for (std::size_t i = 0; i < entries.size(); ++i)
    {
        CHECK(entries[i].id == expected[i].id);
        CHECK_FALSE(entries[i].dimmed);
        if (entries[i].current)
            current = entries[i].id;
    }
    REQUIRE_FALSE(current.empty());
    // La vigente no manda nada.
    const int before = s.orders;
    REQUIRE(s.view.chooseEntry(current));
    CHECK(s.orders == before);
    CHECK_FALSE(s.view.overlayOpen());
    // Otra: una orden y la columna lo refleja.
    cell.onClick();
    std::string other;
    std::vector<int> otherPorts;
    for (const auto& e : expected)
        if (e.kind == RouteEntry::Kind::Physical && !e.current && !e.ports.empty() && other.empty())
        {
            other = e.id;
            otherPorts = e.ports;
        }
    REQUIRE_FALSE(other.empty());
    REQUIRE(s.view.chooseEntry(other));
    // WS-166 (b): cambiar la salida de este canal cambia la latencia de un grupo de salidas (aquí se unen dos): antes
    // de aplicarla sale el aviso; «Cambiar» manda la orden (antes la mandaba la propia elección).
    REQUIRE(s.view.routeLatencyWarningOpen());
    CHECK(s.orders == before);
    REQUIRE(s.view.chooseEntry("route-latency-apply"));
    CHECK(s.orders == before + 1);
    CHECK(engine->state().channels[0].out == otherPorts);
    CHECK(cell.port().toStdString() != routeText);
    CHECK(s.notices() == 0);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163b widget: the keys a channel sends are listed with Quitar, which removes the send; with SHOW it "
                 "says why",
                 "[ws163b][widget][chain][key]")
{
    auto engine = std::make_unique<MockEngine>(session(0), EditionLimits::unlimited());
    REQUIRE(engine->addSend(ch(2), SendTarget::toSidechain(pl(1)), true, 0.0f, false) == CommandResult::Ok);
    Screen s(*engine, ch(2));
    auto& column = s.view.column();
    REQUIRE(column.keyCount() == 1);
    const auto send = column.data().keys.front();
    CHECK(send.text == "KEY \xE2\x86\x92 EQ voz \xC2\xB7 1 Voz");
    auto* key = column.keyFor(send.send);
    REQUIRE(key != nullptr);
    CHECK(key->remove.getHeight() >= controlHeight(Density::Normal));
    // SHOW: atenuada, dice el motivo y no quita nada.
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    CHECK(key->remove.getAlpha() < 1.0f);
    const int orders = s.orders;
    key->remove.onClick();
    CHECK(s.orders == orders);
    CHECK(s.notices() == 1);
    CHECK(s.statuses.back() == routingShowReason());
    CHECK(engine->state().channels[1].sends.size() == 1);
    // Fuera de SHOW la quita.
    REQUIRE(engine->setShowMode(false) == CommandResult::Ok);
    key = column.keyFor(send.send);
    REQUIRE(key != nullptr);
    key->remove.onClick();
    CHECK(engine->state().channels[1].sends.empty());
    CHECK(column.keyCount() == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws163b widget: with many buses the list scrolls while Va a and the fader stay fixed",
                 "[ws163b][widget][chain][scroll]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        INFO(static_cast<int>(density));
        Rig r(density, ch(1), 9, 1366, 768); // 3 Bus FX y 9 más: 10 filas
        auto& column = r.column();
        REQUIRE(column.rowCount() == 10);
        const auto routeBounds = column.routeCell().getBounds();
        const auto faderBounds = column.faderSlider().getBounds();
        auto& viewport = column.viewport();
        // Más contenido que sitio: la lista se desplaza.
        CHECK(column.listContentHeight() > viewport.getHeight());
        // Todas las filas son reales y la última queda fuera de la vista hasta desplazar.
        auto& last = r.row(13); // 5..13 = 9 buses extra + el 3
        const auto lastBefore = viewport.getLocalArea(&last, last.getLocalBounds());
        CHECK(lastBefore.getBottom() > viewport.getMaximumVisibleHeight());
        viewport.setViewPosition(0, column.listContentHeight());
        const auto lastAfter = viewport.getLocalArea(&last, last.getLocalBounds());
        CHECK(lastAfter.getBottom() <= viewport.getMaximumVisibleHeight() + 1);
        CHECK(lastAfter.getY() >= 0);
        // «Va a» y el fader no se movieron.
        CHECK(column.routeCell().getBounds() == routeBounds);
        CHECK(column.faderSlider().getBounds() == faderBounds);
        // Y una fila lejana se maneja igual: crea su envío al soltar.
        dragThumbToDb(last.fader, -14.0f);
        REQUIRE(r.sendsOf(0).size() == 1);
        CHECK(r.sendsOf(0).front().toBus == ch(13));
        CHECK(near(r.sendsOf(0).front().gainDb, -14.0f));
        // La lista no se reconstruyó al mover un nivel: el desplazamiento se conserva.
        CHECK(viewport.getViewPositionY() > 0);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws163b widget: a change of level only updates its row and does not rebuild the list",
                 "[ws163b][widget][chain]")
{
    auto engine = std::make_unique<MockEngine>(session(2), EditionLimits::unlimited());
    REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(3)), false, -8.0f, false) == CommandResult::Ok);
    Screen s(*engine, ch(1));
    auto& column = s.view.column();
    const int rebuilds = column.rebuilds();
    auto* before = column.rowFor(ch(3));
    REQUIRE(before != nullptr);
    const auto sendId = engine->state().channels[0].sends.front().id;
    for (int i = 0; i < 20; ++i)
        REQUIRE(engine->setSendLevel(ch(1), sendId, -30.0f + static_cast<float>(i), false) == CommandResult::Ok);
    CHECK(column.rebuilds() == rebuilds);  // sólo se actualizó la fila
    CHECK(column.rowFor(ch(3)) == before); // la misma fila (el desplazamiento y el foco se conservan)
    CHECK(near(before->fader.valueDb(), -11.0f));
    // Crear un envío tampoco reconstruye (los buses son los mismos); añadir un bus sí.
    REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(5)), false, -20.0f, false) == CommandResult::Ok);
    CHECK(column.rebuilds() == rebuilds);
    REQUIRE(engine->addBus("Bus nuevo", 2) == CommandResult::Ok);
    CHECK(column.rebuilds() == rebuilds + 1);
    CHECK(column.rowCount() == 4);
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws163b widget: every control of the column is at least one touch target (44 / 56 px) and they do not overlap",
    "[ws163b][widget][chain][touch]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        INFO(static_cast<int>(density));
        const int ctl = controlHeight(density);
        auto engine = std::make_unique<MockEngine>(session(2), EditionLimits::unlimited());
        REQUIRE(engine->addSend(ch(2), SendTarget::toBus(ch(3)), false, -8.0f, false) == CommandResult::Ok);
        REQUIRE(engine->addSend(ch(2), SendTarget::toSidechain(pl(1)), true, 0.0f, false) == CommandResult::Ok);
        Screen s(*engine, ch(2), density, 1920, 1080);
        auto& column = s.view.column();
        REQUIRE(column.rowCount() == 3);
        REQUIRE(column.keyCount() == 1);
        std::vector<juce::Component*> controls{&column.routeCell(), &column.faderSlider(), &column.faderValueButton()};
        for (const auto bus : {3u, 5u, 6u})
        {
            auto& row = s.row(bus);
            for (juce::Component* c :
                 std::initializer_list<juce::Component*>{&row.pre, &row.mute, &row.open, &row.value, &row.fader})
                controls.push_back(c);
            if (row.data().exists())
                controls.push_back(&row.remove);
        }
        controls.push_back(&column.keyFor(column.data().keys.front().send)->remove);
        for (auto* c : controls)
        {
            INFO(c->getTitle());
            REQUIRE(c->isVisible());
            CHECK(c->getHeight() >= ctl);
            CHECK(c->getWidth() >= ctl);
            // Todos caben en el ancho de la columna.
            CHECK(column.getLocalArea(c, c->getLocalBounds()).getRight() <= column.getWidth());
        }
        // Las filas miden dos objetivos de alto y no se pisan entre sí.
        for (const auto bus : {3u, 5u})
        {
            auto& a = s.row(bus);
            auto& b = s.row(bus == 3u ? 5u : 6u);
            CHECK(a.getHeight() >= 2 * ctl);
            CHECK_FALSE(a.getBounds().intersects(b.getBounds()));
        }
        // Dentro de una fila los controles no se solapan: nombre, Post/Pre, M y «->» van en la primera línea; el fader,
        // su valor y quitar en la segunda.
        auto& row = s.row(3);
        const auto disjoint = [](juce::Component& a, juce::Component& b)
        { return !a.getBounds().intersects(b.getBounds()); };
        CHECK(disjoint(row.pre, row.mute));
        CHECK(disjoint(row.mute, row.open));
        CHECK(disjoint(row.fader, row.value));
        CHECK(disjoint(row.value, row.remove));
        CHECK(disjoint(row.fader, row.pre));
        CHECK(row.remove.getBottom() <= row.fader.getY());
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163b widget: every control of the column has its help linked and every text fits a bubble",
                 "[ws163b][widget][chain][help]")
{
    for (const char* id : {"chain.column", "chain.col-route", "chain.col-fader", "chain.col-fader-value",
                           "chain.col-send-fader", "chain.col-send-value", "chain.col-send-tap", "chain.col-send-mute",
                           "chain.col-send-open", "chain.col-send-remove", "chain.col-key-remove"})
    {
        INFO(id);
        const auto text = helpText(id);
        CHECK(text.size() > 20);
        CHECK(static_cast<int>(juce::String::fromUTF8(text.c_str()).length()) <= 320);
    }
    // Los textos viejos del botón «Envío» y del panel de ±1 dB ya no existen.
    for (const char* gone : {"chain.add-send", "chain.side-send-open", "chain.side-send-down", "chain.side-send-up",
                             "chain.side-send-mute", "chain.side-send-tap", "chain.side-send-remove"})
    {
        INFO(gone);
        CHECK(help::find(gone) == nullptr);
    }
    // El de SHOW dice qué sigue vivo; el del fader de una fila, que se crea al soltar.
    CHECK(helpText("chain.col-send-fader").find("SHOW") != std::string::npos);
    CHECK(helpText("chain.col-send-fader").find("crea") != std::string::npos);
    CHECK(helpText("chain.col-send-mute").find("SHOW") != std::string::npos);

    auto engine = std::make_unique<MockEngine>(session(0), EditionLimits::unlimited());
    REQUIRE(engine->addSend(ch(2), SendTarget::toBus(ch(3)), false, -8.0f, false) == CommandResult::Ok);
    REQUIRE(engine->addSend(ch(2), SendTarget::toSidechain(pl(1)), true, 0.0f, false) == CommandResult::Ok);
    Screen s(*engine, ch(2));
    auto& column = s.view.column();
    CHECK(help::idOf(column) == "chain.column");
    CHECK(help::idOf(column.routeCell()) == "chain.col-route");
    CHECK(help::idOf(column.faderSlider()) == "chain.col-fader");
    CHECK(help::idOf(column.faderValueButton()) == "chain.col-fader-value");
    auto& row = s.row(3);
    CHECK(help::idOf(row.fader) == "chain.col-send-fader");
    CHECK(help::idOf(row.value) == "chain.col-send-value");
    CHECK(help::idOf(row.pre) == "chain.col-send-tap");
    CHECK(help::idOf(row.mute) == "chain.col-send-mute");
    CHECK(help::idOf(row.open) == "chain.col-send-open");
    CHECK(help::idOf(row.remove) == "chain.col-send-remove");
    CHECK(help::idOf(column.keyFor(column.data().keys.front().send)->remove) == "chain.col-key-remove");
    // Y la burbuja del modo «?» da el texto del control.
    CHECK(help::textFor(&row.mute).toStdString() == helpText("chain.col-send-mute"));
    CHECK(help::textFor(&column.routeCell()).toStdString() == helpText("chain.col-route"));
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws163b widget: the bar has no Envio button and selecting a node opens no panel of plus and minus 1 dB",
    "[ws163b][widget][chain]")
{
    // Y la vista no los ofrece: ninguna entrada de la barra se llama «Envío» y seleccionar nodos no abre el panel.
    auto engine = std::make_unique<MockEngine>(session(0), EditionLimits::unlimited());
    REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(3)), false, -8.0f, false) == CommandResult::Ok);
    Screen s(*engine, ch(1));
    for (const auto* b : {&s.view.previousButton(), &s.view.nextButton(), &s.view.addPluginButton(),
                          &s.view.fitButton(), &s.view.toLinearButton(), &s.view.zoomInButton(),
                          &s.view.zoomOutButton(), &s.view.helpButton(), &s.view.removeChannelButton()})
        CHECK(b->text() != juce::String::fromUTF8("Env\xC3\xADo"));
    s.view.selectNode(preNode(1));
    for (int i = 0; i < s.view.sidePanel().buttonCount(); ++i)
    {
        const auto text = s.view.sidePanel().button(i)->text();
        CHECK(text != "-1 dB");
        CHECK(text != "+1 dB");
        CHECK(text != juce::String::fromUTF8("Quitar env\xC3\xADo"));
    }
}

TEST_CASE_METHOD(JuceFixture, "ws163b widget: one notice per action", "[ws163b][widget][chain]")
{
    auto engine = std::make_unique<MockEngine>(session(0), EditionLimits::unlimited());
    Screen s(*engine, ch(1));
    auto& row = s.row(3);
    // Crear: ningún aviso (la fila lo dice); quitar: uno; M y Post/Pre con envío: ninguno.
    dragThumbToDb(row.fader, -10.0f);
    CHECK(s.notices() == 0);
    row.mute.onClick();
    row.mute.onClick();
    row.pre.onClick();
    row.pre.onClick();
    CHECK(s.notices() == 0);
    row.remove.onClick();
    CHECK(s.notices() == 1);
    // Tocar el valor de una fila bloqueada: uno.
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    const int before = s.notices();
    s.view.openLevelEntry(ch(3));
    CHECK(s.notices() == before + 1);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163b widget: the node help sheet lists the column topics and the end of channel text points to it",
                 "[ws163b][widget][chain][help]")
{
    auto engine = std::make_unique<MockEngine>(session(0), EditionLimits::unlimited());
    Screen s(*engine, ch(1));
    s.view.openHelpSheet();
    REQUIRE(s.view.helpSheetOpen());
    CHECK(s.view.helpSheet().entryCount() == static_cast<int>(allNodeHelp().size()));
    CHECK(s.view.helpSheet().contentHeight() > 0);
    // La hoja ya no dibuja la cadena [Pre] -> [Fader] -> [Salida] como nodos.
    for (const auto& h : allNodeHelp())
    {
        INFO(h.title);
        CHECK(h.diagram.find("[Fader] ->") == std::string::npos);
        CHECK(h.diagram.find("-> [Salida]") == std::string::npos);
    }
    s.view.closeHelpSheet();
    // El fin de canal remite a la columna.
    CHECK(helpFor(HelpTopic::Pre).longText.find("columna") != std::string::npos);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163b widget: a row with a creation on its way keeps the released level, ignores a second release, "
                 "gives up after a while and shows the send when it arrives",
                 "[ws163b][widget][chain][send]")
{
    auto engine = std::make_unique<MockEngine>(session(0), EditionLimits::unlimited());
    Screen s(*engine, ch(1));
    auto& column = s.view.column();
    auto& row = s.row(3);
    REQUIRE_FALSE(row.data().exists());
    // El motor aun no contesto (un motor real responde por la red): la fila enseña el nivel que se solto.
    column.markPending(ch(3), -12.0f);
    CHECK(row.pending());
    CHECK(column.isPending(ch(3)));
    CHECK(near(row.fader.valueDb(), -12.0f));
    column.setData(column.data()); // llega un estado sin el envio: no pisa lo que el tecnico acaba de pedir
    CHECK(near(row.fader.valueDb(), -12.0f));
    CHECK(row.value.text() == juce::String::fromUTF8(gainText(-12.0f).c_str()));
    // Un segundo soltado sobre la fila pendiente no manda otra creacion; el fader vuelve al nivel pedido.
    const int orders = s.orders;
    dragThumbToDb(row.fader, -3.0f);
    CHECK(s.orders == orders);
    CHECK(engine->state().channels[0].sends.empty());
    CHECK(near(row.fader.valueDb(), -12.0f));
    CHECK(s.notices() == 0);
    // Sin respuesta tampoco se queda para siempre: el temporizador de la Cadena la limpia.
    juce::Thread::sleep(static_cast<int>(ChainOutputColumn::RowView::kPendingMs) + 200);
    s.view.expirePendingSends();
    CHECK_FALSE(row.pending());
    CHECK(row.fader.valueDb() == kMinDb);
    // Si el envio llega, la fila lo enseña y deja de esperar.
    column.markPending(ch(3), -7.0f);
    REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(3)), false, -7.0f, false) == CommandResult::Ok);
    CHECK_FALSE(row.pending());
    CHECK(row.data().exists());
    CHECK(near(row.fader.valueDb(), -7.0f));
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163b widget: a creation the engine refuses leaves the row at -inf, not pending, with one notice",
                 "[ws163b][widget][chain][send]")
{
    auto engine = std::make_unique<MockEngine>(session(0), EditionLimits::unlimited());
    Screen s(*engine, ch(1));
    auto& row = s.row(3);
    // La vista aun no se entero de que arranco el SHOW (el aviso del motor llega despues): la orden sale y el motor la
    // rechaza por el camino real (`addSend` devuelve Locked), sin tocar nada de la columna a mano.
    engine->setListener({});
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    dragThumbToDb(row.fader, -12.0f);
    CHECK(engine->state().channels[0].sends.empty());
    CHECK_FALSE(row.pending());
    CHECK(s.notices() == 1);
    CHECK(s.results.back() == CommandResult::Locked);
    CHECK(row.fader.valueDb() == kMinDb);
}

TEST_CASE_METHOD(JuceFixture, "ws163b widget: the arrow keys do nothing on a row without a send and Esc cancels a drag",
                 "[ws163b][widget][chain][send]")
{
    auto engine = std::make_unique<MockEngine>(session(0), EditionLimits::unlimited());
    Screen s(*engine, ch(1));
    auto& row = s.row(3);
    const int orders = s.orders;
    CHECK_FALSE(row.fader.keyPressed(juce::KeyPress(juce::KeyPress::rightKey)));
    CHECK_FALSE(row.fader.keyPressed(juce::KeyPress(juce::KeyPress::leftKey)));
    CHECK(row.fader.valueDb() == kMinDb);
    CHECK(s.orders == orders);
    CHECK(engine->state().channels[0].sends.empty());
    // Esc en mitad de un arrastre sobre una fila sin envio: vuelve a -inf y no se manda nada, ni al soltar.
    pressThumb(row.fader);
    row.fader.dragAt(xAt(row.fader, -10.0f));
    CHECK(row.fader.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK_FALSE(row.fader.dragging());
    CHECK(row.fader.valueDb() == kMinDb);
    row.fader.releaseAt(xAt(row.fader, -10.0f)); // el dedo se levanta despues: ya no es un gesto
    CHECK(s.orders == orders);
    CHECK(engine->state().channels[0].sends.empty());
    // Con envio las flechas si cambian el nivel (1 dB, o 0,1 con Mayus) y Esc devuelve el nivel de antes (una orden).
    dragThumbToDb(row.fader, -12.0f);
    REQUIRE(engine->state().channels[0].sends.size() == 1);
    const float before = engine->state().channels[0].sends.front().gainDb;
    CHECK(row.fader.keyPressed(juce::KeyPress(juce::KeyPress::rightKey)));
    CHECK(near(engine->state().channels[0].sends.front().gainDb, before + 1.0f, 0.02f));
    pressThumb(row.fader);
    row.fader.dragAt(xAt(row.fader, -40.0f));
    CHECK(near(engine->state().channels[0].sends.front().gainDb, -40.0f));
    CHECK(row.fader.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK(near(engine->state().channels[0].sends.front().gainDb, before + 1.0f, 0.02f));
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163b widget: the fader of a send row takes the whole width of its line, at least 150 px in Normal",
                 "[ws163b][widget][chain][layout]")
{
    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto size : {std::pair<int, int>{1366, 768}, std::pair<int, int>{1920, 1080}})
        {
            INFO(static_cast<int>(density) << " " << size.first);
            Rig r(density, ch(1), 2, size.first, size.second);
            auto& row = r.row(3);
            const int ctl = controlHeight(density);
            // El fader ocupa su propia linea: ni el valor ni la papelera le quitan ancho.
            CHECK(row.fader.getWidth() >= (density == Density::Normal ? 150 : 200));
            CHECK(row.fader.getWidth() >= row.getWidth() - 2);
            CHECK(row.fader.getHeight() >= ctl);
            CHECK(row.value.getY() + row.value.getHeight() <= row.fader.getY());
            CHECK(row.remove.getBottom() <= row.fader.getY());
            CHECK(row.fader.getBottom() <= row.pre.getY());
            CHECK(row.fader.getBottom() <= row.mute.getY());
            // Recorrido real del dedo (de -inf a +6 dB): antes ~104 px en Normal a 300 px de columna.
            const float travel = row.fader.xForDb(kMaxDb) - row.fader.xForDb(kMinDb);
            CHECK(travel >= (density == Density::Normal ? 150.0f : 200.0f));
            CHECK(row.getHeight() >= 3 * ctl);
        }
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws163b widget: the list scrollbar sits at least 8 px from the arrow button in Normal and Touch at 1366",
    "[ws163b][widget][chain][layout]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        INFO(static_cast<int>(density));
        Rig r(density, ch(1), 9, 1366, 768);
        auto& column = r.column();
        REQUIRE(column.listContentHeight() > column.viewport().getHeight()); // hay barra
        const int barLeft = column.viewport().getMaximumVisibleWidth();
        for (const auto bus : {3u, 5u, 13u})
        {
            auto& row = r.row(bus);
            const auto openRect = column.viewport().getLocalArea(&row, row.open.getBounds());
            CHECK(barLeft - openRect.getRight() >= 8);
            const auto removeRect = column.viewport().getLocalArea(&row, row.remove.getBounds());
            CHECK(barLeft - removeRect.getRight() >= 8);
        }
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws163b widget: the fader of the column follows the Rack's, with MockEngine and through the Rack view",
                 "[ws163b][widget][chain][fader]")
{
    Rig r(Density::Normal, ch(1), 1);
    REQUIRE(r.engine->setTrimDb(ch(1), -7.0f) == CommandResult::Ok); // lo mueve «el Rack» (o el remoto), no la Cadena
    CHECK(near(r.column().faderSlider().valueDb(), -7.0f));
    CHECK(r.column().faderValueButton().text() == juce::String::fromUTF8(gainText(-7.0f).c_str()));
    REQUIRE(r.engine->setTrimDb(ch(1), -2.0f) == CommandResult::Ok);
    CHECK(near(r.column().faderSlider().valueDb(), -2.0f));
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws163b widget: a channel that does not fit opens at 100 percent with the Input in view, scrolls, and at the end "
    "the end of channel is whole and not covered by the column",
    "[ws163b][widget][chain][layout]")
{
    Rig r(Density::Normal, ch(1), 0, 1366, 768); // canal lineal de 2 plugins: 1298 px a 100 %, vista de 1058
    REQUIRE(r.column().isVisible());
    CHECK(r.chain->geometry().zoom == 1.0);
    CHECK_FALSE(r.chain->overview());
    CHECK(r.chain->zoomLevel() == 0);
    auto& canvas = r.chain->canvas();
    const int visible = canvas.getParentWidth();
    REQUIRE(canvas.contentWidth() > visible); // no cabe: se desplaza
    CHECK(canvas.getWidth() >= canvas.contentWidth());
    // La Entrada (con su selector) esta entera a la vista al abrir.
    r.chain->scrollTo(0, 0);
    const auto* in = r.chain->geometry().find(inNode(1));
    REQUIRE(in != nullptr);
    CHECK(in->rect.x >= 0);
    CHECK(in->rect.right() <= visible);
    REQUIRE(canvas.patchCellFor(inNode(1)) != nullptr);
    // Al desplazar al final, el fin de canal queda entero y la columna no lo tapa.
    r.chain->scrollTo(canvas.contentWidth(), 0);
    const auto* end = r.chain->geometry().find(preNode(1));
    REQUIRE(end != nullptr);
    const auto endRect = inChain(r, canvas, juce::Rectangle<int>(end->rect.x, end->rect.y, end->rect.w, end->rect.h));
    CHECK(endRect.getRight() <= visible);
    CHECK(endRect.getX() >= 0);
    CHECK_FALSE(endRect.intersects(r.column().getBounds()));
}
