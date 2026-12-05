// WS-209 (a): lógica pura del acceso rápido a la pantalla de plugin desde la cabecera de la tira del Rack. Qué plugin
// abre el botón (`pluginForQuickOpen`, `LastTouchedPlugins`) y qué botones lleva la cabecera (`stripHeaderButtons`).
// Sin JUCE. Nombres de TEST_CASE sólo ASCII.

#include "backlinedsp/ui/rack/PanelSideLogic.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
SlotView slot(std::uint32_t id)
{
    SlotView s;
    s.id = PluginId{id};
    s.label = "P" + std::to_string(id);
    return s;
}

ChannelView channel(std::uint32_t id, std::initializer_list<std::uint32_t> plugins)
{
    ChannelView c;
    c.id = ChannelId{id};
    c.name = "Canal " + std::to_string(id);
    for (const auto p : plugins)
        c.slots.push_back(slot(p));
    return c;
}

RackState rackOf(std::initializer_list<ChannelView> channels)
{
    RackState r;
    r.channels = channels;
    return r;
}
} // namespace

TEST_CASE("ws209a quick open: the last touched plugin if it is still in the channel, otherwise the first",
          "[ws209][ws209a][logic]")
{
    const auto rack = rackOf({channel(1, {10, 11, 12}), channel(2, {}), channel(3, {20})});

    // nunca tocado: el primero
    CHECK(pluginForQuickOpen(rack, ChannelId{1}, std::nullopt) == PluginId{10});
    // tocado y todavía en el canal: ese
    CHECK(pluginForQuickOpen(rack, ChannelId{1}, PluginId{12}) == PluginId{12});
    CHECK(pluginForQuickOpen(rack, ChannelId{1}, PluginId{11}) == PluginId{11});
    // tocado pero quitado, o movido a otro canal: el primero
    CHECK(pluginForQuickOpen(rack, ChannelId{1}, PluginId{99}) == PluginId{10});
    CHECK(pluginForQuickOpen(rack, ChannelId{1}, PluginId{20}) == PluginId{10});
    // un id inválido no cuenta como tocado
    CHECK(pluginForQuickOpen(rack, ChannelId{1}, PluginId{}) == PluginId{10});
    // canal vacío o inexistente: nullopt (la vista abre la biblioteca)
    CHECK_FALSE(pluginForQuickOpen(rack, ChannelId{2}, std::nullopt).has_value());
    CHECK_FALSE(pluginForQuickOpen(rack, ChannelId{2}, PluginId{10}).has_value());
    CHECK_FALSE(pluginForQuickOpen(rack, ChannelId{77}, PluginId{10}).has_value());
}

TEST_CASE("ws209a last touched: remembers one plugin per channel and the latest touch wins", "[ws209][ws209a][logic]")
{
    LastTouchedPlugins last;
    CHECK_FALSE(last.lastFor(ChannelId{1}).has_value());
    last.touch(ChannelId{1}, PluginId{10});
    last.touch(ChannelId{3}, PluginId{20});
    CHECK(last.lastFor(ChannelId{1}) == PluginId{10});
    last.touch(ChannelId{1}, PluginId{12});
    CHECK(last.lastFor(ChannelId{1}) == PluginId{12});
    CHECK(last.lastFor(ChannelId{3}) == PluginId{20});
    CHECK(last.size() == 2);
    // ids inválidos: se ignoran
    last.touch(ChannelId{}, PluginId{10});
    last.touch(ChannelId{2}, PluginId{});
    CHECK(last.size() == 2);
}

TEST_CASE("ws209a last touched: prune forgets removed channels and plugins that left the channel",
          "[ws209][ws209a][logic]")
{
    LastTouchedPlugins last;
    last.touch(ChannelId{1}, PluginId{12});
    last.touch(ChannelId{2}, PluginId{5});
    last.touch(ChannelId{3}, PluginId{20});
    last.touch(ChannelId{4}, PluginId{30});

    // canal 1 sigue con el 12; el canal 2 ya no tiene el 5 (quitado); el 3 perdió el 20 a favor del 1 (movido); el 4 no
    // existe
    auto rack = rackOf({channel(1, {10, 12, 20}), channel(2, {6}), channel(3, {21})});
    last.prune(rack);
    CHECK(last.lastFor(ChannelId{1}) == PluginId{12});
    CHECK_FALSE(last.lastFor(ChannelId{2}).has_value());
    CHECK_FALSE(last.lastFor(ChannelId{3}).has_value());
    CHECK_FALSE(last.lastFor(ChannelId{4}).has_value());
    CHECK(last.size() == 1);

    // y tras olvidarlo, el acceso rápido cae en el primero
    CHECK(pluginForQuickOpen(rack, ChannelId{3}, last.lastFor(ChannelId{3})) == PluginId{21});
}

TEST_CASE("ws209a header buttons: no quick-access button any more (the name is the button), the graph icon only if the "
          "title keeps room",
          "[ws209][ws209a][logic][strip]")
{
    struct Metrics
    {
        const char* name;
        int ctl, pad, titleLeft;
    };
    for (const auto& m : {Metrics{"normal", 44, 8, 52}, Metrics{"tactil", 56, 8, 44}})
        for (const int width : {200, 220, 260, 320, 420})
            for (const bool nonLinear : {false, true})
                for (const bool active : {true, false})
                {
                    INFO(m.name << " ancho=" << width << " noLineal=" << nonLinear << " activo=" << active);
                    const auto b = stripHeaderButtons(width, m.pad, m.ctl, m.titleLeft, active, nonLinear);
                    // WS-225 (a2): sin botón de acceso rápido; el título es lo que queda entre el número y «⋯» (y el
                    // grafo)
                    if (!b.graph)
                        CHECK(b.titleWidth == std::max(0, width - m.pad - m.ctl - 4 - m.titleLeft));
                    if (!nonLinear)
                        CHECK_FALSE(b.graph);
                    if (b.graph)
                        CHECK(b.titleWidth >= m.ctl); // el icono de grafo no se queda con el sitio del nombre
                    CHECK(b.titleWidth >= 0);

                    // La colocación real (bounds de los botones) se comprueba en Ws209WidgetTests con `ChannelColumn`.
                }
}

TEST_CASE(
    "ws209a header buttons: the title keeps the whole width between the number and the menu (hand-written widths)",
    "[ws209][ws209a][logic][strip]")
{
    // WS-225 (a2): el botón de acceso rápido ya no existe; el título mide `ancho - pad - ctl - 4 - titleLeft`. Valores
    // escritos a mano (pad 8, titleLeft 48), sin la fórmula de la implementación.
    struct Row
    {
        int ctl;
        int width;
        int titleLinear; ///< canal lineal: todo el título
        bool graph;      ///< canal con ramas: ¿cabe el icono de grafo sin dejar al título por debajo de `ctl`?
        int titleGraph;  ///< y el título que queda con el icono
    };
    const Row rows[] = {
        // Normal (ctl 44)
        {44, 200, 96, true, 48},
        {44, 260, 156, true, 108},
        {44, 320, 216, true, 168},
        {44, 420, 316, true, 268},
        // Táctil (ctl 56): a 200 px el título (84) no deja `ctl` px tras el icono: sin grafo
        {56, 200, 84, false, 84},
        {56, 260, 144, true, 84},
        {56, 320, 204, true, 144},
        {56, 420, 304, true, 244},
    };
    for (const auto& row : rows)
    {
        INFO("ctl " << row.ctl << " ancho " << row.width);
        for (const bool active : {true, false}) // el estado activo ya no cambia nada
        {
            const auto linear = stripHeaderButtons(row.width, 8, row.ctl, 48, active, false);
            CHECK_FALSE(linear.graph);
            CHECK(linear.titleWidth == row.titleLinear);
            const auto branching = stripHeaderButtons(row.width, 8, row.ctl, 48, active, true);
            CHECK(branching.graph == row.graph);
            CHECK(branching.titleWidth == row.titleGraph);
            if (branching.graph)
                CHECK(branching.titleWidth >= row.ctl); // el icono nunca se queda con el sitio del nombre
        }
    }
}

TEST_CASE("ws209a last touched: another session id forgets everything even if the numeric ids repeat",
          "[ws209][ws209a][logic]")
{
    LastTouchedPlugins last;
    last.syncSession("sesion-a"); // la primera llamada sólo anota la sesión
    last.touch(ChannelId{1}, PluginId{10});
    last.syncSession("sesion-a");
    CHECK(last.lastFor(ChannelId{1}) == PluginId{10}); // misma sesión: se conserva
    last.syncSession("sesion-b");                      // se cargó otra sesión (mismos ids numéricos)
    CHECK_FALSE(last.lastFor(ChannelId{1}).has_value());
    CHECK(last.size() == 0);
    // y con esa sesión nueva, el acceso rápido cae en el primero aunque el id 10 exista en el canal 1
    const auto rack = rackOf({channel(1, {9, 10})});
    CHECK(pluginForQuickOpen(rack, ChannelId{1}, last.lastFor(ChannelId{1})) == PluginId{9});
}
