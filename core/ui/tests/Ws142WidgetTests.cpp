// WS-142: vista Cadena con el lenguaje visual v3 (widgets JUCE sin ventana sobre MockEngine): una sola banda, botones
// con icono y rótulo, objetivos táctiles, título «Canal N · nombre» y barra de desplazamiento con color del tema. Sólo
// ASCII.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChainView.h"

#include <catch2/catch_test_macros.hpp>

using namespace chain_test;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

struct Rig
{
    Rig(Density d, int w, int h) : engine(makeSession(), EditionLimits::unlimited()), view(engine)
    {
        view.setStyle(Theme(ThemeMode::Dark), d);
        view.setSize(w, h);
        engine.setListener([this](const RackChange&) { view.refresh(); });
        view.setChannel(ch(2));
    }
    ~Rig()
    {
        engine.setListener({});
    }
    MockEngine engine;
    ChainView view;
};

/// Botones de la banda que deben verse (sin «Rack», que ya no está, y sin «Volver a cadena», que sólo está en modo
/// foco).
std::vector<IconButton*> tools(ChainView& v)
{
    return {&v.previousButton(),  &v.nextButton(), &v.zoomOutButton(),       &v.zoomInButton(),
            &v.addPluginButton(), &v.fitButton(),  &v.removeChannelButton(), &v.helpButton()};
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws142 chrome: one band, 60 px Normal and 72 px Touch, 180 px with the shell bars",
                 "[ws142][chain][widget]")
{
    for (const int w : {1366, 1024})
    {
        Rig r(Density::Normal, w, 648);
        const auto m = metricsFor(Density::Normal);
        const int band = m.controlHeight + 2 * m.gap;
        CHECK(band == 60);
        CHECK(r.view.bandsHeight() == band);
        CHECK(r.view.bandsHeight() + 2 * band <= 180); // barra superior y barra de modos del shell
    }
    Rig touch(Density::Touch, 1366, 608);
    CHECK(touch.view.bandsHeight() == 72); // decisión del proyecto, 2026-11-11
    // Misma métrica que las barras del shell y del panel de plugin (WS-139): ctl + 2·barPad; tres filas de 72 = 216 px.
    const auto lm = layoutFor(Density::Touch, currentTextScale());
    CHECK(touch.view.bandsHeight() == lm.ctl + 2 * lm.barPad);
    CHECK(touch.view.bandsHeight() + 2 * (lm.ctl + 2 * lm.barPad) == 216);
}

TEST_CASE_METHOD(JuceFixture, "ws142 buttons: touch targets, no Rack button, labels and no overlap",
                 "[ws142][chain][widget]")
{
    for (const auto d : {Density::Normal, Density::Touch})
        for (const int w : {1366, 1024})
        {
            Rig r(d, w, 640);
            const int ctl = metricsFor(d).controlHeight;
            CHECK_FALSE(r.view.closeButton().isVisible()); // la franja de modos navega
            const auto buttons = tools(r.view);
            for (std::size_t i = 0; i < buttons.size(); ++i)
            {
                INFO("densidad " << static_cast<int>(d) << " ancho " << w << " boton " << i);
                CHECK(buttons[i]->isVisible());
                CHECK(buttons[i]->getWidth() >= ctl);
                CHECK(buttons[i]->getHeight() >= ctl);
                CHECK(r.view.getLocalBounds().contains(buttons[i]->getBounds()));
                for (std::size_t j = i + 1; j < buttons.size(); ++j)
                    CHECK_FALSE(buttons[i]->getBounds().intersects(buttons[j]->getBounds()));
                CHECK_FALSE(buttons[i]->getBounds().intersects(r.view.titleBounds()));
            }
            CHECK(r.view.titleBounds().getWidth() > 0);
        }
    // Con sitio (1366 Normal) las herramientas llevan icono y rótulo, como la fila del panel de plugin.
    Rig wide(Density::Normal, 1366, 648);
    CHECK(wide.view.addPluginButton().text() == "Plugin");
    // WS-197: ch2 del mock ya no es un canal fijo: «Quitar» activo (sin motivo de bloqueo).
    CHECK(wide.view.removeChannelButton().getAlpha() == 1.0f);
    // «Quitar canal»: sólo icono con título accesible, al extremo derecho y separado de la ayuda (decisión del
    // proyecto).
    CHECK(wide.view.removeChannelButton().text().isEmpty());
    CHECK(wide.view.removeChannelButton().getTitle() == "Quitar canal");
    CHECK(wide.view.removeChannelButton().getX() > wide.view.helpButton().getRight());
    CHECK(wide.view.removeChannelButton().getX() - wide.view.helpButton().getRight() >
          wide.view.helpButton().getX() - wide.view.zoomInButton().getRight());
    // A 1024 px los botones pasan a icono (con nombre accesible).
    Rig narrow(Density::Normal, 800, 648); // WS-203: sin «Suma» caben más rótulos: el icono llega a 800 px
    CHECK(narrow.view.addPluginButton().text().isEmpty());
}

TEST_CASE_METHOD(JuceFixture, "ws142 back to chain: only in focus mode, left of the title", "[ws142][chain][widget]")
{
    Rig linear(Density::Normal, 1366, 648); // canal 2 del mock: lineal, no puede volver a lineal
    CHECK_FALSE(linear.view.state().canReturnToLinear);
    CHECK_FALSE(linear.view.toLinearButton().isVisible());

    // Quitar y volver a poner un cable deja el canal lineal pero en forma libre: se puede «volver a cadena».
    MockEngine engine(makeSession(), EditionLimits::unlimited());
    REQUIRE(engine.disconnect(ch(2), epIn(), epPlugin(3), InputPort::Main) == CommandResult::Ok);
    REQUIRE(engine.connect(ch(2), epIn(), epPlugin(3), InputPort::Main) == CommandResult::Ok);
    ChainView view(engine);
    view.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    view.setSize(1366, 648);
    view.setChannel(ch(2));
    REQUIRE(view.state().canReturnToLinear);
    CHECK(view.toLinearButton().isVisible());
    CHECK(view.toLinearButton().getRight() <= view.titleBounds().getX());
    CHECK(view.toLinearButton().getHeight() >= metricsFor(Density::Normal).controlHeight);
    CHECK(view.toLinearButton().text() == "Volver a cadena");
}

TEST_CASE_METHOD(JuceFixture, "ws142 status line: fixed at the bottom left of the canvas, inside the view",
                 "[ws142][chain][widget]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d, 1366, 640);
        r.engine.setLatencyBudgetMs(5.0f);
        r.view.refresh();
        const auto status = r.view.statusBounds();
        REQUIRE_FALSE(status.isEmpty());
        CHECK(r.view.getLocalBounds().contains(status));
        CHECK(status.getX() < r.view.getWidth() / 4); // abajo a la izquierda
        CHECK(status.getBottom() > r.view.getHeight() * 3 / 4);
        CHECK(status.getY() > r.view.bandsHeight());
        CHECK(status.contains(r.view.budgetBounds()));
        CHECK_FALSE(r.view.budgetBounds().isEmpty());
        const auto before = status;
        r.view.scrollTo(200, 0);
        CHECK(r.view.statusBounds() == before); // el desplazamiento no la mueve
    }
}

TEST_CASE_METHOD(JuceFixture, "ws142 title: N name like the plugin tab, no ch and no grafo, reason in the inspector",
                 "[ws142][chain][widget]")
{
    auto session = makeSession();
    makeParallel(session.channels[1]);
    MockEngine engine(session, EditionLimits::unlimited());
    ChainView view(engine);
    view.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    view.setSize(1366, 648);
    view.setChannel(ch(2));
    REQUIRE(view.state().shape != ChannelShape::Linear);
    CHECK(view.titleString().startsWith("2 "));
    CHECK_FALSE(view.titleString().contains("ch2"));
    CHECK_FALSE(view.titleString().contains("grafo"));
    // El motivo del grafo pasa al inspector del nodo seleccionado y a la descripcion accesible.
    CHECK(view.getDescription().contains(juce::String::fromUTF8(chainShapeNote(view.state()).c_str())));
    for (const auto& n : view.state().nodes)
        if (n.kind == ChainNodeKind::Plugin)
        {
            view.selectNode(n.id);
            break;
        }
    bool found = false;
    for (const auto& line : view.sidePanel().lineTexts())
        found = found || line.contains("Este canal tiene");
    CHECK(found);
}

TEST_CASE_METHOD(JuceFixture, "ws142 scrollbar: thumb uses a theme colour, not the JUCE default",
                 "[ws142][chain][widget]")
{
    Rig r(Density::Normal, 1366, 648);
    juce::Viewport* viewport = nullptr;
    for (auto* child : r.view.getChildren())
        if (auto* v = dynamic_cast<juce::Viewport*>(child))
            viewport = v;
    REQUIRE(viewport != nullptr);
    const Theme theme(ThemeMode::Dark);
    for (auto* bar : {&viewport->getVerticalScrollBar(), &viewport->getHorizontalScrollBar()})
    {
        CHECK(bar->findColour(juce::ScrollBar::thumbColourId) == theme.textSecondary().withAlpha(0.55f));
        CHECK(bar->findColour(juce::ScrollBar::trackColourId) == theme.surface());
    }
}
