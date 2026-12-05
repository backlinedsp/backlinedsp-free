// WS-203: la Cadena sin botón «Suma» y con «+ Rama en paralelo» / «+ Plugin detrás» en el menú del plugin, sobre el
// Rack completo con MockEngine y su biblioteca (widgets JUCE sin ventana: nada en el escritorio, ninguna entrada
// simulada, ningún dispositivo). Cubre el recorrido menú -> biblioteca -> «Elegir», el hueco en un canal lineal, la
// colocación en uno con ramas, «Añadir y seguir» con colocación y SHOW. Nombres de TEST_CASE sólo ASCII.

#include "backlinedsp/ui/ConsoleStyle.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/IconButton.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/WsButton.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <functional>
#include <memory>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

struct Rig
{
    explicit Rig(Density d = Density::Normal)
    {
        std::string error;
        const bool ok = MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(),
                                             engine, error);
        INFO(error);
        REQUIRE(ok);
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->setSize(1366, 768);
        rack->showMode(Mode::Chain);
        chain = rack->chainView();
        REQUIRE(chain != nullptr);
        channel = engine->state().channels[1].id; // «Bajo»: Comp bajo -> EQ bajo
        chain->setChannel(channel);
    }

    const ChannelModel& model() const
    {
        const auto& channels = engine->session().channels;
        const auto it =
            std::find_if(channels.begin(), channels.end(), [this](const ChannelModel& c) { return c.id == channel; });
        REQUIRE(it != channels.end());
        return *it;
    }
    PluginId firstPlugin() const
    {
        return model().chain.front();
    }
    NodeId nodeOf(PluginId plugin) const
    {
        return makeNodeId(NodeSpace::Plugin, plugin.value);
    }
    /// Elige la primera tarjeta de la biblioteca y «Elegir».
    void pickFirstCard()
    {
        auto* library = rack->pluginsView();
        REQUIRE(library != nullptr);
        library->selectRow(0);
        library->chooseSelected(false);
    }
    int joins() const
    {
        return static_cast<int>(model().nodes.size());
    }

    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
    ChainView* chain = nullptr;
    ChannelId channel;
};

bool connectedBothWays(const ChannelModel& c, PluginId plugin)
{
    const bool in = std::any_of(
        c.routing.begin(), c.routing.end(), [&](const ConnectionModel& k)
        { return k.to.kind == EndpointKind::Plugin && k.to.number == plugin.value && k.port == InputPort::Main; });
    const bool out = std::any_of(c.routing.begin(), c.routing.end(), [&](const ConnectionModel& k)
                                 { return k.from.kind == EndpointKind::Plugin && k.from.number == plugin.value; });
    return in && out;
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws203 widget: la barra de la Cadena ya no tiene el boton Suma", "[ws203][widget][chain]")
{
    Rig r;
    // Lista exacta de la barra: 11 botones (sin «Suma» ni, desde WS-163 b, «Envío»; WS-210 añade «Miniaturas», antes
    // 10) y, con sitio, sólo «Plugin» y «Miniaturas» llevan rótulo (antes sólo «Plugin»).
    int buttons = 0;
    std::vector<std::string> labels;
    for (auto* child : r.chain->getChildren())
        if (const auto* button = dynamic_cast<IconButton*>(child))
        {
            ++buttons;
            if (button->isVisible() && button->text().isNotEmpty())
                labels.push_back(button->text().toStdString());
        }
    std::sort(labels.begin(), labels.end());
    CHECK(buttons == 11);
    REQUIRE(labels.size() == 2);
    CHECK(labels[0] == "Miniaturas");
    CHECK(labels[1] == "Plugin");
}

TEST_CASE_METHOD(JuceFixture, "ws203 widget: las dos entradas nuevas del menu tienen ayuda corta enlazada",
                 "[ws203][widget][chain][help]")
{
    for (const char* id : {"chain.node-parallel", "chain.node-after"})
    {
        const auto* entry = help::find(id);
        REQUIRE(entry != nullptr);
        CHECK_FALSE(entry->text.empty());
        CHECK(juce::String::fromUTF8(entry->text.data(), static_cast<int>(entry->text.size())).length() <= 320);
    }
    CHECK(help::find("chain.add-sum") == nullptr);
    Rig r;
    r.chain->openMenu(r.nodeOf(r.firstPlugin()));
    REQUIRE(r.chain->overlayOpen());
    std::vector<std::string> linked;
    const std::function<void(juce::Component&)> walk = [&](juce::Component& c)
    {
        if (dynamic_cast<WsButton*>(&c) != nullptr)
            linked.push_back(help::idOf(c).toStdString());
        for (auto* child : c.getChildren())
            walk(*child);
    };
    walk(r.chain->choicePanel());
    CHECK(std::count(linked.begin(), linked.end(), "chain.node-parallel") == 1);
    CHECK(std::count(linked.begin(), linked.end(), "chain.node-after") == 1);
}

TEST_CASE("ws203 text: los rotulos en mayusculas llevan bien las vocales acentuadas y la enie",
          "[ws203][widget][chain][text]")
{
    CHECK(console::headerText(juce::String::fromUTF8("Ruta hasta Din\xC3\xA1mica voz")) ==
          juce::String::fromUTF8("RUTA HASTA DIN\xC3\x81MICA VOZ"));
    CHECK(console::headerText(juce::String::fromUTF8("se\xC3\xB1"
                                                     "al")) == juce::String::fromUTF8("SE\xC3\x91"
                                                                                      "AL"));
}

TEST_CASE_METHOD(JuceFixture,
                 "ws203 widget: rama en paralelo desde el menu, biblioteca y Elegir, en una sola operacion",
                 "[ws203][widget][chain][place]")
{
    Rig r;
    const auto anchor = r.firstPlugin();
    const auto pluginsBefore = r.engine->session().plugins.size();
    // CADENA y › ya están hechos por la Rig; «⋯» del plugin -> «+ Rama en paralelo»
    r.chain->openMenu(r.nodeOf(anchor));
    REQUIRE(r.chain->overlayOpen());
    REQUIRE(r.chain->chooseEntry("parallel-with"));
    REQUIRE(r.rack->pluginsVisible());
    const auto& target = r.rack->pluginsView()->pickTarget();
    REQUIRE(target.has_value());
    REQUIRE(target->place.has_value());
    CHECK(target->place->kind == PluginPlace::Kind::ParallelWith);
    CHECK(target->place->anchor == Endpoint{EndpointKind::Plugin, anchor.value});
    CHECK(target->channel == r.channel);

    r.pickFirstCard();
    CHECK_FALSE(r.rack->pluginsVisible());
    REQUIRE(r.rack->chainVisible());
    CHECK(r.engine->session().plugins.size() == pluginsBefore + 1);
    REQUIRE(r.joins() == 1); // la unión la creó el motor simulado
    const auto added = r.model().chain.back();
    CHECK(connectedBothWays(r.model(), added));
    CHECK(connectedBothWays(r.model(), anchor));

    // El plugin nuevo queda seleccionado y la unión dice cuántas ramas recibe.
    const auto& st = r.chain->state();
    const auto* selected = st.findNode(r.chain->selectedNode());
    REQUIRE(selected != nullptr);
    CHECK(selected->kind == ChainNodeKind::Plugin);
    CHECK(selected->plugin == added);
    const auto joinIt = std::find_if(st.nodes.begin(), st.nodes.end(),
                                     [](const ChainNodeView& n) { return n.kind == ChainNodeKind::Sum; });
    REQUIRE(joinIt != st.nodes.end());
    CHECK(joinIt->label == "\xE2\x8A\x95 2 ramas");
    CHECK(joinIt->inputs == 2);

    // La unión no ofrece quitarse mientras tenga dos ramas: sólo «+ Plugin detrás».
    r.chain->openMenu(joinIt->id);
    REQUIRE(r.chain->overlayOpen());
    for (const auto& e : r.chain->overlayEntries())
        CHECK(e.id != "remove-sum");
    r.chain->closeOverlay();

    // Quitar la rama nueva: la unión se deshace sola y no queda camino seco.
    r.chain->openMenu(r.nodeOf(added));
    REQUIRE(r.chain->chooseEntry("remove-plugin"));
    CHECK(r.joins() == 0);
    CHECK(r.model().chain.size() == 2);
    const auto& c = r.model();
    CHECK(std::none_of(c.routing.begin(), c.routing.end(),
                       [&](const ConnectionModel& k)
                       {
                           return k.from.kind == EndpointKind::In && k.to.kind == EndpointKind::Plugin &&
                                  k.to.number == c.chain[1].value;
                       }));
}

TEST_CASE_METHOD(JuceFixture, "ws203 widget: plugin detras en un canal lineal usa el hueco y sigue lineal",
                 "[ws203][widget][chain][place]")
{
    Rig r;
    const auto anchor = r.firstPlugin();
    r.chain->openMenu(r.nodeOf(anchor));
    REQUIRE(r.chain->chooseEntry("plugin-after"));
    REQUIRE(r.rack->pluginsVisible());
    const auto& target = r.rack->pluginsView()->pickTarget();
    REQUIRE(target.has_value());
    CHECK_FALSE(target->place.has_value()); // en un canal lineal, «detrás» es un hueco
    CHECK(target->gap == 1);
    r.pickFirstCard();
    REQUIRE(r.model().chain.size() == 3);
    CHECK(r.model().chain[0] == anchor);
    CHECK(r.model().routing.empty());
}

TEST_CASE_METHOD(JuceFixture, "ws203 widget: Plugin con un plugin seleccionado va detras, con hueco o con after",
                 "[ws203][widget][chain][place]")
{
    Rig r;
    const auto anchor = r.firstPlugin();
    // canal lineal con la selección en el primero: hueco 1
    r.chain->selectNode(r.nodeOf(anchor));
    r.chain->addPluginButton().onClick();
    REQUIRE(r.rack->pluginsVisible());
    REQUIRE(r.rack->pluginsView()->pickTarget().has_value());
    CHECK(r.rack->pluginsView()->pickTarget()->gap == 1);
    CHECK_FALSE(r.rack->pluginsView()->pickTarget()->place.has_value());
    r.rack->pluginsView()->onClose(); // se cancela: vuelve a la Cadena

    // canal con ramas: `after` del plugin seleccionado
    REQUIRE(r.engine->addPluginPlaced(r.channel, r.engine->catalog().front().ref,
                                      PluginPlace{PluginPlace::Kind::ParallelWith,
                                                  {EndpointKind::Plugin, anchor.value}}) == CommandResult::Ok);
    r.chain->refresh();
    r.chain->selectNode(r.nodeOf(anchor));
    r.chain->addPluginButton().onClick();
    REQUIRE(r.rack->pluginsVisible());
    const auto& target = r.rack->pluginsView()->pickTarget();
    REQUIRE((target.has_value() && target->place.has_value()));
    CHECK(target->place->kind == PluginPlace::Kind::After);
    CHECK(target->place->anchor == Endpoint{EndpointKind::Plugin, anchor.value});
    r.pickFirstCard();
    const auto added = r.model().chain.back();
    CHECK(connectedBothWays(r.model(), added));
}

TEST_CASE_METHOD(JuceFixture, "ws203 widget: Plugin sin seleccion en un canal con ramas lo deja antes del fader",
                 "[ws203][widget][chain][place]")
{
    Rig r;
    const auto anchor = r.firstPlugin();
    REQUIRE(r.engine->addPluginPlaced(r.channel, r.engine->catalog().front().ref,
                                      PluginPlace{PluginPlace::Kind::ParallelWith,
                                                  {EndpointKind::Plugin, anchor.value}}) == CommandResult::Ok);
    r.chain->refresh();
    r.chain->clearSelection();
    r.chain->addPluginButton().onClick();
    REQUIRE(r.rack->pluginsVisible());
    REQUIRE(r.rack->pluginsView()->pickTarget().has_value());
    CHECK_FALSE(r.rack->pluginsView()->pickTarget()->place.has_value()); // el motor lo pone antes del fader
    const auto before = r.model().chain.size();
    r.pickFirstCard();
    REQUIRE(r.model().chain.size() == before + 1);
    const auto added = r.model().chain.back();
    CHECK(connectedBothWays(r.model(), added)); // nunca suelto
    const auto& c = r.model();
    CHECK(std::any_of(
        c.routing.begin(), c.routing.end(), [&](const ConnectionModel& k)
        { return k.from == Endpoint{EndpointKind::Plugin, added.value} && k.to.kind == EndpointKind::Pre; }));
}

TEST_CASE_METHOD(JuceFixture, "ws203 widget: Anadir y seguir con colocacion pone el siguiente detras del anterior",
                 "[ws203][widget][chain][place]")
{
    Rig r;
    const auto anchor = r.firstPlugin();
    r.chain->openMenu(r.nodeOf(anchor));
    REQUIRE(r.chain->chooseEntry("parallel-with"));
    REQUIRE(r.rack->pluginsVisible());
    auto* library = r.rack->pluginsView();
    library->selectRow(0);
    library->chooseSelected(true);     // «Añadir y seguir»
    REQUIRE(r.rack->pluginsVisible()); // el cajón sigue abierto
    const auto first = r.model().chain.back();
    REQUIRE(library->pickTarget().has_value());
    REQUIRE(library->pickTarget()->place.has_value());
    CHECK(library->pickTarget()->place->kind == PluginPlace::Kind::After);
    CHECK(library->pickTarget()->place->anchor == Endpoint{EndpointKind::Plugin, first.value});
    library->selectRow(0);
    library->chooseSelected(false);
    REQUIRE(r.model().chain.size() == 4);
    const auto second = r.model().chain.back();
    const auto& c = r.model();
    // first -> second -> unión: en serie dentro de la misma rama
    CHECK(std::any_of(c.routing.begin(), c.routing.end(),
                      [&](const ConnectionModel& k)
                      {
                          return k.from == Endpoint{EndpointKind::Plugin, first.value} &&
                                 k.to == Endpoint{EndpointKind::Plugin, second.value};
                      }));
    CHECK(r.joins() == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws203 widget: con SHOW las entradas nuevas se atenuan y no abren la biblioteca",
                 "[ws203][widget][chain][show]")
{
    Rig r;
    const auto anchor = r.firstPlugin();
    REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
    r.chain->refresh();
    r.chain->openMenu(r.nodeOf(anchor));
    REQUIRE(r.chain->overlayOpen());
    int dimmed = 0;
    for (const auto& e : r.chain->overlayEntries())
        if (e.id == "parallel-with" || e.id == "plugin-after")
        {
            CHECK(e.dimmed);
            CHECK(e.text.find("(bloqueado)") != std::string::npos);
            ++dimmed;
        }
    CHECK(dimmed == 2);
    r.chain->chooseEntry("parallel-with");
    CHECK_FALSE(r.rack->pluginsVisible());
    // y el motor responde «bloqueado» a la orden
    CHECK(r.engine->addPluginPlaced(r.channel, r.engine->catalog().front().ref,
                                    PluginPlace{PluginPlace::Kind::ParallelWith,
                                                {EndpointKind::Plugin, anchor.value}}) == CommandResult::Locked);
    CHECK(r.joins() == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws203 widget: la etiqueta de retardo del PDC no tapa el nombre de ningun plugin",
                 "[ws203][widget][chain][pdc]")
{
    // Una rama con latencia y otra sin ella: el PDC pone retardo en el cable de la corta. La etiqueta se coloca donde
    // no cruza el rectángulo de ningún nodo.
    for (const auto density : {Density::Normal, Density::Touch})
    {
        Rig r(density);
        const auto anchor = r.firstPlugin();
        REQUIRE(r.engine->addPluginPlaced(r.channel, r.engine->catalog().front().ref,
                                          PluginPlace{PluginPlace::Kind::ParallelWith,
                                                      {EndpointKind::Plugin, anchor.value}}) == CommandResult::Ok);
        r.chain->refresh();
        r.rack->resized();
        const auto& geometry = r.chain->canvas().geometry();
        int labels = 0;
        for (std::size_t i = 0; i < r.chain->state().edges.size(); ++i)
        {
            const auto label = r.chain->canvas().edgeLabelRect(i);
            if (label.isEmpty())
                continue;
            ++labels;
            for (const auto& box : geometry.boxes)
            {
                const juce::Rectangle<int> node{box.rect.x, box.rect.y, box.rect.w, box.rect.h};
                INFO("etiqueta " << label.toString().toStdString() << " nodo " << node.toString().toStdString());
                CHECK_FALSE(label.intersects(node));
            }
        }
        REQUIRE(labels > 0); // la rama de 2,7 ms frente a la de 0,4 ms pone retardo en un cable
    }
}
