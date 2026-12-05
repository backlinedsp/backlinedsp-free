// WS-225 (b): vista general de medidores sobre el Rack completo con MockEngine (widgets JUCE sin ventana: nada en el
// escritorio, ninguna entrada simulada del SO, ningún dispositivo). Cubre: «Todos» abre la vista general con una ficha
// por canal (22 y 60 canales, Normal y Táctil, 1366 y 1920), el tamaño de las fichas y que la salida «Σ» queda fija a
// la derecha, la luz de pico retenida hasta «Borrar picos» (también con la vista cerrada), el toque en una ficha con el
// orden real de eventos de JUCE (banco numerado y resalte), «M» y «S», SHOW, nombres accesibles, el desplazamiento
// vertical y que sin barra la vista de varias filas sigue siendo la de siempre. Nombres de TEST_CASE sólo ASCII;
// etiqueta [ws225b].

#include "ChainTestSupport.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/PanicLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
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

/// `inputs` canales de entrada, el grupo (id inputs + 1: recibe los canales 3, 4, 5 y 9) y un bus de efecto (inputs +
/// 2).
SessionModel session(int inputs, const char* id = "sesion-A")
{
    SessionModel s;
    s.id = id;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    const auto group = static_cast<std::uint32_t>(inputs + 1);
    for (int i = 1; i <= inputs; ++i)
    {
        auto c = makeChannel(static_cast<std::uint32_t>(i), ("Canal " + std::to_string(i)).c_str(), i, 1);
        if (i == 3 || i == 4 || i == 5 || i == 9)
            c.outBus = ChannelId{group};
        s.channels.push_back(c);
    }
    auto g = makeChannel(group,
                         "Bater\xC3\xAD"
                         "a",
                         0, 1);
    g.kind = ChannelKind::Bus;
    g.busRole = BusRole::Group;
    s.channels.push_back(g);
    auto fx = makeChannel(group + 1, "Reverb", 0, 1);
    fx.kind = ChannelKind::Bus;
    s.channels.push_back(fx);
    s.nextId.ch = group + 2;
    s.nextId.pl = 1;
    return s;
}

struct Rig
{
    explicit Rig(int inputs = 20, Density d = Density::Normal, int width = 1366, int height = 768)
        : groupId(static_cast<std::uint32_t>(inputs + 1))
    {
        engine = std::make_unique<MockEngine>(session(inputs), EditionLimits::unlimited());
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setSize(width, height);
    }
    std::uint32_t groupId;
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;

    void tap(juce::Component& c)
    {
        const auto centre = c.getLocalBounds().getCentre().toFloat();
        const auto now = juce::Time::getCurrentTime();
        const auto event = [&]
        {
            return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), centre, juce::ModifierKeys(),
                                    0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now, centre, now, 1, false);
        };
        c.mouseDown(event());
        c.mouseUp(event());
    }
    void openOverview()
    {
        auto* b = rack->bankBar().button("all");
        REQUIRE(b != nullptr);
        tap(*b);
        REQUIRE(rack->overviewMode());
    }
    OverviewTileView& tile(std::uint32_t channel)
    {
        auto* t = rack->overview().tileView(ChannelId{channel});
        REQUIRE(t != nullptr);
        return *t;
    }
    /// Sube la ganancia de `channel` y mueve los niveles hasta que satura. true si lo consigue.
    bool saturate(std::uint32_t channel)
    {
        REQUIRE(engine->setTrimDb(ChannelId{channel}, 12.0f) == CommandResult::Ok);
        for (double t = 1.0; t < 20.0; t += 0.25)
        {
            engine->update(t);
            rack->updatePeakHolds();
            if (rack->peakHolds().held(ChannelId{channel}))
                return true;
        }
        return false;
    }
};
} // namespace

TEST_CASE("ws225b widget: Todos opens the overview with one tile per channel and no six-strip bank", "[ws225b][widget]")
{
    JuceFixture juce;
    struct Case
    {
        Density density;
        int width;
        int height;
        int perRow;
        int tileW; ///< las fichas crecen hasta llenar el espacio (v6)
        int tileH;
    };
    for (const auto& c :
         {Case{Density::Normal, 1366, 768, 14, 74, 188}, Case{Density::Normal, 1920, 1080, 14, 113, 292},
          Case{Density::Touch, 1366, 900, 12, 81, 214}, Case{Density::Touch, 1920, 1080, 14, 109, 274}})
    {
        INFO("densidad " << (c.density == Density::Touch ? "tactil" : "normal") << " ancho " << c.width);
        Rig rig(20, c.density, c.width, c.height); // 20 entradas + grupo + bus = 22 fichas
        auto& rack = *rig.rack;
        const auto m = layoutFor(c.density, currentTextScale());
        REQUIRE(rack.bankBarShown());
        CHECK_FALSE(rack.overviewMode()); // al abrir, el primer banco
        CHECK_FALSE(rack.overview().isVisible());
        rig.openOverview();
        CHECK(rack.selectedBankId() == "all");
        CHECK(rack.overview().isVisible());
        CHECK_FALSE(rack.bankMode());
        CHECK(rack.overview().tileCount() == 22);
        for (int i = 0; i < rack.columnCount(); ++i)
            CHECK_FALSE(rack.column(i)->isVisible()); // ninguna tira: sólo fichas
        // Tamaño de objetivo: 44 (Normal) y 56 (Táctil) como mínimo.
        const auto* first = rack.overview().tileView(0);
        REQUIRE(first != nullptr);
        CHECK(first->getWidth() >= m.ctl);
        CHECK(first->getWidth() >= tileWidth(m));
        CHECK(first->getHeight() >= tileHeight(m));
        CHECK(first->getWidth() == c.tileW);
        CHECK(first->getHeight() == c.tileH);
        // Todas las fichas del mismo tamaño y ninguna cortada por la vista
        for (int i = 0; i < rack.overview().tileCount(); ++i)
        {
            const auto* t = rack.overview().tileView(i);
            CHECK(t->getWidth() == c.tileW);
            CHECK(t->getHeight() == c.tileH);
            CHECK(t->getRight() <= rack.overview().layout().listWidth);
            CHECK(t->getBottom() <= rack.overview().layout().listHeight); // sin desplazar: todo a la vista
        }
        // Cuántas caben por fila (las entradas, hasta `perRow`).
        int inFirstRow = 0;
        for (int i = 0; i < 20; ++i)
            if (rack.overview().tileView(i)->getY() == first->getY())
                ++inFirstRow;
        CHECK(inFirstRow == std::min(c.perRow, 20));
        CHECK(rack.overview().layout().perRow == c.perRow);
        // Los buses, en fila nueva tras las entradas; el grupo con el borde distinto (su tipo).
        CHECK(rack.overview().tileView(20)->getY() > rack.overview().tileView(19)->getY());
        CHECK(rack.overview().tileView(ChannelId{rig.groupId})->tile().kind == TileKind::Group);
        // La salida «Σ» fija a la derecha, sin solapar la vista general.
        const auto outBounds = rack.outputSection().getBounds();
        CHECK(outBounds.getX() >= rack.overview().getRight());
        CHECK(outBounds.getRight() <= rack.rackViewport().getWidth());
        // La barra a la izquierda, con «Todos» seleccionado.
        CHECK(rack.bankBar().button("all")->isSelected());
        CHECK_FALSE(rack.scrollsVertically());
    }
}

TEST_CASE(
    "ws225b widget: 60 channels fit in Normal and scroll in Touch, and 152 scroll in both vertically with nothing cut",
    "[ws225b][widget]")
{
    JuceFixture juce;
    for (const auto d : {Density::Normal, Density::Touch})
    {
        const int height = d == Density::Touch ? 900 : 768;
        {
            // 60 canales: en Normal caben en 1366 (cuatro filas)
            Rig sixty(58, d, 1366, height);
            sixty.openOverview();
            CHECK(sixty.rack->overview().tileCount() == 60);
            // Normal cabe; en Táctil (fichas de 58 x 140 px, 16 por fila) cinco filas ya no caben en 900 px de alto
            CHECK(sixty.rack->overview().layout().scrolls == (d == Density::Touch));
        }
        Rig rig(150, d, 1366, height);
        rig.openOverview();
        auto& view = rig.rack->overview();
        REQUIRE(view.tileCount() == 152);
        CHECK(view.layout().scrolls);
        CHECK(view.listViewport().getVerticalScrollBar().isVisible());
        for (int i = 0; i < view.tileCount(); ++i)
        {
            const auto* t = view.tileView(i);
            CHECK(t->getRight() <= view.layout().listWidth);
            CHECK(t->getWidth() >= layoutFor(d, currentTextScale()).ctl);
        }
        // Desplazar muestra las últimas fichas.
        view.listViewport().setViewPosition(0, view.layout().contentHeight);
        CHECK(view.listViewport().getViewPositionY() > 0);
    }
}

TEST_CASE("ws225b widget: a saturated channel keeps its red light until Borrar picos, even with the view closed",
          "[ws225b][widget]")
{
    JuceFixture juce;
    Rig rig;
    auto& rack = *rig.rack;
    // Con el banco 1 a la vista (la vista general cerrada) el canal 7 satura: la retención cuenta igual.
    REQUIRE(rig.saturate(7));
    CHECK(rack.peakHolds().held(ChannelId{7}));
    auto* all = rack.bankBar().button("all");
    REQUIRE(all != nullptr);
    CHECK(all->activity() == BankActivity::Clip); // el punto de «Todos» avisa sin abrirla
    CHECK(all->getTitle().contains(juce::String::fromUTF8("satur")));
    rig.openOverview();
    CHECK(rig.tile(7).data().held);
    CHECK(rig.tile(7).getTitle().contains(juce::String::fromUTF8("satur\xC3\xB3")));
    CHECK(rack.overview().heading().contains(juce::String::fromUTF8("satur")));
}

TEST_CASE("ws225b widget: the held light survives silence and Borrar picos turns every light off", "[ws225b][widget]")
{
    JuceFixture juce;
    Rig rig;
    auto& rack = *rig.rack;
    REQUIRE(rig.saturate(7));
    rig.openOverview();
    CHECK(rig.tile(7).data().held);
    // El canal 7 pasa a silencio (mute): la luz sigue encendida, porque se retiene.
    REQUIRE(rig.engine->setMute(ChannelId{7}, true) == CommandResult::Ok);
    for (double t = 30.0; t < 32.0; t += 0.25)
    {
        rig.engine->update(t);
        rack.updatePeakHolds();
    }
    CHECK(rig.tile(7).data().held);
    CHECK(rig.tile(7).data().mute);
    CHECK(rig.tile(7).data().out.peakDb < -50.0f);
    // «Borrar picos» con el orden real de eventos de JUCE.
    rig.tap(rack.overview().clearButton());
    CHECK(rack.peakHolds().empty());
    CHECK_FALSE(rig.tile(7).data().held);
    CHECK(rack.bankBar().button("all")->activity() == BankActivity::Silent);
    CHECK(rack.overview().heading().contains(juce::String::fromUTF8("ninguno")));
}

TEST_CASE("ws225b widget: another session with the same channel ids starts with no retained peaks", "[ws225b][widget]")
{
    JuceFixture juce;
    Rig rig;
    auto& rack = *rig.rack;
    REQUIRE(rig.saturate(7));
    REQUIRE(rig.saturate(12));
    CHECK(rack.bankBar().button("all")->activity() == BankActivity::Clip);
    // `session.new` o cargar otra: mismos ids de canal (1..22), otro `session.id`.
    rig.engine->replaceSession(session(20, "sesion-B"));
    CHECK(rack.peakHolds().empty());
    CHECK(rack.bankBar().button("all")->activity() == BankActivity::Silent);
    rig.openOverview();
    CHECK_FALSE(rig.tile(7).data().held);
    CHECK_FALSE(rig.tile(12).data().held);
    CHECK(rack.overview().heading().contains(juce::String::fromUTF8("ninguno")));
}

TEST_CASE("ws225b widget: a new session id with the same channels clears the peaks even when nothing else changes",
          "[ws225b][widget]")
{
    JuceFixture juce;
    Rig rig;
    auto& rack = *rig.rack;
    REQUIRE(rig.saturate(7));
    REQUIRE(rig.saturate(12));
    const int held = rack.peakHolds().count(rig.engine->state().channels);
    REQUIRE(held >= 2);
    // El mismo `session.id` (sin avisar a la vista): se conservan.
    rig.engine->replaceSession(session(20, "sesion-A"), false);
    rack.updatePeakHolds();
    CHECK(rack.peakHolds().count(rig.engine->state().channels) == held);
    // Un `session.id` ausente o vacío no borra nada.
    rig.engine->replaceSession(session(20, ""), false);
    rack.updatePeakHolds();
    CHECK(rack.peakHolds().count(rig.engine->state().channels) == held);
    // Otro `session.id` con exactamente los mismos canales y sin ningún aviso de cambio: lo único distinto es el id, y
    // la pasada de medidores (`updatePeakHolds`, 30 Hz) lo detecta.
    rig.engine->replaceSession(session(20, "sesion-B"), false);
    CHECK(rack.peakHolds().count(rig.engine->state().channels) == held); // aún no ha corrido ninguna pasada
    rack.updatePeakHolds();
    CHECK(rack.peakHolds().empty());
    CHECK_FALSE(rack.peakHolds().held(ChannelId{7}));
    CHECK(rack.bankBar().button("all")->activity() == BankActivity::Silent);
    // Y la nueva sesión empieza a anotar sus propios picos.
    REQUIRE(rig.saturate(7));
    CHECK(rack.peakHolds().held(ChannelId{7}));
}

TEST_CASE("ws225b widget: a channel that disappears loses its peak and a new one with that id does not inherit it",
          "[ws225b][widget]")
{
    JuceFixture juce;
    Rig rig;
    auto& rack = *rig.rack;
    REQUIRE(rig.saturate(7));
    REQUIRE(rig.saturate(8));
    // Se quita el canal 7 (misma sesión): su pico se olvida; el del 8 se conserva.
    auto without = session(20);
    std::erase_if(without.channels, [](const ChannelModel& c) { return c.id.value == 7; });
    rig.engine->replaceSession(without);
    CHECK_FALSE(rack.peakHolds().held(ChannelId{7}));
    CHECK(rack.peakHolds().held(ChannelId{8}));
    // Aparece otro canal con el id 7: nace sin pico.
    rig.engine->replaceSession(session(20));
    CHECK_FALSE(rack.peakHolds().held(ChannelId{7}));
    CHECK(rack.peakHolds().held(ChannelId{8}));
    rig.openOverview();
    CHECK_FALSE(rig.tile(7).data().held);
    CHECK(rig.tile(8).data().held);
}

TEST_CASE("ws225b widget: a tap on a tile jumps to the numbered bank and highlights the strip for a moment",
          "[ws225b][widget]")
{
    JuceFixture juce;
    Rig rig;
    auto& rack = *rig.rack;
    rig.openOverview();
    // Ficha del canal 8: banco «7–12» y su tira resaltada.
    rig.tap(rig.tile(8));
    CHECK_FALSE(rack.overviewMode());
    CHECK(rack.selectedBankId() == "num:2");
    CHECK(rack.highlightedChannel().value == 8);
    CHECK(rack.highlightFrame().isVisible());
    ChannelColumn* eight = nullptr;
    for (int i = 0; i < rack.columnCount(); ++i)
        if (rack.column(i)->channelId().value == 8)
            eight = rack.column(i);
    REQUIRE(eight != nullptr);
    CHECK(eight->isVisible());
    CHECK(rack.highlightFrame().getBounds() == eight->getBounds());
    // Pasado un momento, el resalte se quita (y no vuelve solo).
    rack.expireHighlight(steadyNowMs() + 10);
    CHECK(rack.highlightFrame().isVisible());
    rack.expireHighlight(steadyNowMs() + RackView::kHighlightMs + 10);
    CHECK_FALSE(rack.highlightFrame().isVisible());
    CHECK_FALSE(rack.highlightedChannel().isValid());
    // Un grupo salta a su banco; el bus de efecto, a «Buses».
    rig.openOverview();
    rig.tap(rig.tile(rig.groupId));
    CHECK(rack.selectedBankId() == "grp:" + std::to_string(rig.groupId) + ":1");
    CHECK(rack.highlightedChannel().value == rig.groupId);
    rig.openOverview();
    rig.tap(rig.tile(rig.groupId + 1));
    CHECK(rack.selectedBankId() == "buses:1");
}

TEST_CASE("ws225b widget: M and S marks, accessible names and SHOW", "[ws225b][widget]")
{
    JuceFixture juce;
    Rig rig;
    auto& rack = *rig.rack;
    REQUIRE(rig.engine->setMute(ChannelId{4}, true) == CommandResult::Ok);
    rig.openOverview();
    CHECK(rig.tile(4).data().mute);
    CHECK(rig.tile(4).getTitle() == "Canal 4, Canal 4, en mute");
    CHECK(rig.tile(1).getTitle() == "Canal 1, Canal 1");
    CHECK(rig.tile(rig.groupId).getTitle().startsWith(juce::String::fromUTF8("Grupo ")));
    CHECK(rig.tile(rig.groupId + 1).getTitle().startsWith("Bus "));
    REQUIRE(rig.engine->setSolo(ChannelId{2}, true) == CommandResult::Ok);
    CHECK(rig.tile(2).data().solo);
    CHECK(rig.tile(2).getTitle() == "Canal 2, Canal 2, en solo");
    // Con SHOW la vista general sigue funcionando: ver, borrar picos y saltar a un banco.
    REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok);
    const int commands = rig.engine->commandCount();
    CHECK(rack.overviewMode());
    rig.tap(rack.overview().clearButton());
    rig.tap(rig.tile(2));
    CHECK(rack.selectedBankId() == "num:1");
    CHECK(rig.engine->commandCount() == commands); // sólo vista: ninguna orden al motor
    // Las fichas son botones con foco de teclado (Enter y Espacio las tocan).
    rig.openOverview();
    CHECK(rig.tile(2).getWantsKeyboardFocus());
}

TEST_CASE("ws225b widget: without a bar the old multi-row Rack is untouched and the overview is not reachable",
          "[ws225b][widget]")
{
    JuceFixture juce;
    // Cuatro canales: sin barra.
    {
        Rig rig(1, Density::Normal, 1366, 768); // 1 entrada + grupo + bus = 3 canales
        CHECK_FALSE(rig.rack->bankBarShown());
        CHECK_FALSE(rig.rack->overviewMode());
        CHECK_FALSE(rig.rack->overview().isVisible());
    }
    // Una ventana estrecha con muchos canales: sin barra, varias filas de siempre.
    {
        Rig rig(20, Density::Normal, 1100, 768);
        CHECK_FALSE(rig.rack->bankBarShown());
        CHECK_FALSE(rig.rack->overviewMode());
        CHECK(rig.rack->grid().rows > 1);
        const auto m = layoutFor(Density::Normal, currentTextScale());
        const auto today = layoutRackGrid(m, rig.rack->rackViewport().getMaximumVisibleWidth(),
                                          rig.rack->rackViewport().getMaximumVisibleHeight(), 22, 2);
        CHECK(rig.rack->grid().rows == today.rows);
        CHECK(rig.rack->grid().strips == today.strips);
    }
}

TEST_CASE("ws225b widget: the overview follows the channels (a new channel adds a tile)", "[ws225b][widget]")
{
    JuceFixture juce;
    Rig rig;
    rig.openOverview();
    const int before = rig.rack->overview().tileCount();
    REQUIRE(rig.engine->addChannel("Nuevo") == CommandResult::Ok);
    CHECK(rig.rack->overview().tileCount() == before + 1);
    CHECK(rig.rack->overview().heading().startsWith(juce::String(before + 1)));
}
