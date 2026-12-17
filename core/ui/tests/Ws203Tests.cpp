// WS-203: «+ Rama en paralelo» y «+ Plugin detrás» desde el menú del plugin, fuera el botón «Suma», un plugin nuevo
// nunca queda suelto. Lógica pura y motor simulado (MockEngine), sin JUCE: el motor simulado usa las mismas funciones
// que el motor real (`placePlugin` y `unlinkPlugin` de WS-202). Nombres de TEST_CASE sólo ASCII.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/ChainNodeHelp.h"
#include "backlinedsp/ui/rack/RackLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>

using namespace chain_test;

namespace
{
PluginRef distortion()
{
    PluginRef ref;
    ref.format = PluginFormatId::Vst3;
    ref.uid = "ws203-dist";
    ref.name = "Distorsion";
    return ref;
}

PluginPlace parallelWith(std::uint32_t plugin)
{
    return PluginPlace{PluginPlace::Kind::ParallelWith, epPlugin(plugin)};
}

PluginPlace after(Endpoint anchor)
{
    return PluginPlace{PluginPlace::Kind::After, anchor};
}

bool hasLink(const ChannelModel& c, Endpoint from, Endpoint to, InputPort port = InputPort::Main)
{
    return std::find(c.routing.begin(), c.routing.end(), ConnectionModel{from, to, port}) != c.routing.end();
}

int inputsOf(const ChannelModel& c, Endpoint to)
{
    return static_cast<int>(
        std::count_if(c.routing.begin(), c.routing.end(), [&](const ConnectionModel& k) { return k.to == to; }));
}

int outputsOf(const ChannelModel& c, Endpoint from)
{
    return static_cast<int>(
        std::count_if(c.routing.begin(), c.routing.end(), [&](const ConnectionModel& k) { return k.from == from; }));
}

const ChannelModel& channelOf(MockEngine& e, std::uint32_t id)
{
    const auto& channels = e.session().channels;
    const auto it =
        std::find_if(channels.begin(), channels.end(), [id](const ChannelModel& c) { return c.id == ch(id); });
    REQUIRE(it != channels.end());
    return *it;
}

/// Todo plugin del canal tiene al menos una entrada principal y una salida: ninguno queda suelto.
bool nothingLoose(const ChannelModel& c)
{
    if (c.routing.empty())
        return true; // canal lineal: la cadena es la propia lista
    for (const auto id : c.chain)
        if (inputsOf(c, epPlugin(id.value)) == 0 || outputsOf(c, epPlugin(id.value)) == 0)
            return false;
    return true;
}

/// Camino seco: una conexión directa de la entrada a algo que sólo debería recibir señal procesada.
bool hasDryPathTo(const ChannelModel& c, Endpoint to)
{
    return hasLink(c, epIn(), to);
}
} // namespace

TEST_CASE("ws203 menu: un plugin ofrece rama en paralelo y plugin detras, y ya no suma", "[ws203][chain][logic]")
{
    ChainNodeView plugin;
    plugin.kind = ChainNodeKind::Plugin;
    const auto open = nodeMenuEntries(plugin, false);
    std::vector<std::string> ids;
    for (const auto& e : open)
        if (!e.separator)
            ids.push_back(e.id);
    CHECK(ids == std::vector<std::string>{"bypass", "parallel-with", "plugin-after", "remove-plugin"});
    for (const auto& e : open)
        CHECK(e.text.find("suma") == std::string::npos);

    // CA6: con SHOW se atenuan con «(bloqueado)»; el bypass sigue operativo.
    const auto locked = nodeMenuEntries(plugin, true);
    for (const auto& e : locked)
    {
        if (e.separator || e.id == "bypass")
            continue;
        CHECK(e.dimmed);
        CHECK(e.text.find("(bloqueado)") != std::string::npos);
    }
}

TEST_CASE("ws203 menu: la union no se puede quitar con dos o mas ramas", "[ws203][chain][logic]")
{
    ChainNodeView join;
    join.kind = ChainNodeKind::Sum;
    for (const int inputs : {0, 1})
    {
        join.inputs = inputs;
        const auto entries = nodeMenuEntries(join, false);
        CHECK(std::any_of(entries.begin(), entries.end(), [](const ChoiceEntry& e) { return e.id == "remove-sum"; }));
    }
    for (const int inputs : {2, 3})
    {
        join.inputs = inputs;
        const auto entries = nodeMenuEntries(join, false);
        CHECK(std::none_of(entries.begin(), entries.end(), [](const ChoiceEntry& e) { return e.id == "remove-sum"; }));
        CHECK(std::any_of(entries.begin(), entries.end(), [](const ChoiceEntry& e) { return e.id == "plugin-after"; }));
    }
}

TEST_CASE("ws203 help: las entradas nuevas y la union tienen ayuda corta", "[ws203][chain][logic][help]")
{
    // Las ayudas de las entradas del menú viven en HelpTexts; la unión, en la ayuda de nodos (WS-124/WS-194).
    const auto& sum = helpFor(HelpTopic::Sum);
    CHECK(sum.title.find("Suma") == 0);
    CHECK(sum.shortText.find("sola") != std::string::npos);
    CHECK(sum.longText.find("paralelo") != std::string::npos);
}

TEST_CASE("ws203 mock: rama en paralelo con un solo comando crea la union y deja el canal conectado",
          "[ws203][mock][place]")
{
    auto e = makeEngine();
    // ch2 Bajo: pl3 Comp bajo -> pl4 EQ bajo (lineal).
    REQUIRE(e->addPluginPlaced(ch(2), distortion(), parallelWith(3)) == CommandResult::Ok);
    const auto& c = channelOf(*e, 2);
    REQUIRE(c.chain.size() == 3);
    const auto added = c.chain.back();
    REQUIRE(c.nodes.size() == 1);
    const auto join = epNode(nodeNumber(c.nodes.front().id));
    // pl3 y el nuevo reciben la entrada; los dos salen a la unión; la unión sigue hacia pl4.
    CHECK(hasLink(c, epIn(), epPlugin(3)));
    CHECK(hasLink(c, epIn(), epPlugin(added.value)));
    CHECK(hasLink(c, epPlugin(3), join));
    CHECK(hasLink(c, epPlugin(added.value), join));
    CHECK(hasLink(c, join, epPlugin(4)));
    CHECK(inputsOf(c, join) == 2);
    CHECK_FALSE(hasLink(c, epPlugin(3), epPlugin(4))); // se cambió el cable por la unión
    CHECK(nothingLoose(c));

    // La Cadena rotula la unión con las ramas que recibe.
    const auto st = e->chainState(ch(2));
    const auto* node = st.findNode(c.nodes.front().id);
    REQUIRE(node != nullptr);
    CHECK(node->kind == ChainNodeKind::Sum);
    CHECK(node->inputs == 2);
    CHECK(node->label == "\xE2\x8A\x95 2 ramas");
}

TEST_CASE("ws203 mock: rama en paralelo con el ultimo plugin se junta en el fin del canal", "[ws203][mock][place]")
{
    auto e = makeEngine();
    REQUIRE(e->addPluginPlaced(ch(2), distortion(), parallelWith(4)) == CommandResult::Ok);
    const auto& c = channelOf(*e, 2);
    REQUIRE(c.chain.size() == 3);
    CHECK(c.nodes.empty()); // la unión es el propio `pre`
    CHECK(inputsOf(c, epPre()) == 2);
    CHECK(nothingLoose(c));
}

TEST_CASE("ws203 mock: plugin detras de un plugin de un canal con ramas entra en serie", "[ws203][mock][place]")
{
    auto e = makeEngine();
    REQUIRE(e->addPluginPlaced(ch(2), distortion(), parallelWith(3)) == CommandResult::Ok);
    const auto firstBranch = channelOf(*e, 2).chain.back();
    REQUIRE(e->addPluginPlaced(ch(2), distortion(), after(epPlugin(firstBranch.value))) == CommandResult::Ok);
    const auto& c = channelOf(*e, 2);
    REQUIRE(c.chain.size() == 4);
    const auto serial = c.chain.back();
    // firstBranch -> serial -> unión
    CHECK(hasLink(c, epPlugin(firstBranch.value), epPlugin(serial.value)));
    const auto join = epNode(nodeNumber(c.nodes.front().id));
    CHECK(hasLink(c, epPlugin(serial.value), join));
    CHECK_FALSE(hasLink(c, epPlugin(firstBranch.value), join));
    CHECK(inputsOf(c, join) == 2);
    CHECK(nothingLoose(c));
}

TEST_CASE("ws203 mock: detras de un plugin de un canal lineal lo deja lineal", "[ws203][mock][place]")
{
    auto e = makeEngine();
    REQUIRE(e->addPluginPlaced(ch(2), distortion(), after(epPlugin(3))) == CommandResult::Ok);
    const auto& c = channelOf(*e, 2);
    REQUIRE(c.chain.size() == 3);
    CHECK(c.chain[0] == pl(3));
    CHECK(c.chain[1].value == 6); // justo tras el ancla
    CHECK(c.chain[2] == pl(4));
    CHECK(c.routing.empty()); // sigue siendo una cadena lineal
}

TEST_CASE("ws203 mock: sin colocacion en un canal con ramas el plugin entra antes del fader, nunca suelto",
          "[ws203][mock][place]")
{
    auto e = makeEngine();
    REQUIRE(e->addPluginPlaced(ch(2), distortion(), parallelWith(3)) == CommandResult::Ok);
    const auto before = channelOf(*e, 2);

    // Por la biblioteca (hueco) y por la API de la fila «+»: las dos pasan por el mismo alta atómica.
    REQUIRE(e->addPlugin(ch(2), distortion(), 3) == CommandResult::Ok);
    auto c = channelOf(*e, 2);
    REQUIRE(c.chain.size() == before.chain.size() + 1);
    CHECK(nothingLoose(c));
    const auto added = c.chain.back();
    // lo que entraba en `pre` por el puerto principal pasa por el plugin nuevo
    CHECK(hasLink(c, epPlugin(added.value), epPre()));
    CHECK(inputsOf(c, epPlugin(added.value)) >= 1);

    REQUIRE(e->addPlugin(ch(2), "Plugin nuevo") == CommandResult::Ok); // el relleno del botón «Plugin» sin biblioteca
    CHECK(nothingLoose(channelOf(*e, 2)));
}

TEST_CASE("ws203 mock: quitar una rama no deja camino seco y la union se deshace sola", "[ws203][mock][unlink]")
{
    auto e = makeEngine();
    REQUIRE(e->addPluginPlaced(ch(2), distortion(), parallelWith(3)) == CommandResult::Ok);
    const auto branch = channelOf(*e, 2).chain.back();

    REQUIRE(e->removePlugin(branch) == CommandResult::Ok);
    const auto& c = channelOf(*e, 2);
    REQUIRE(c.chain.size() == 2);
    CHECK(c.nodes.empty());                      // la unión se deshizo sola
    CHECK(hasLink(c, epPlugin(3), epPlugin(4))); // la cadena se cierra
    CHECK(hasLink(c, epIn(), epPlugin(3)));
    CHECK_FALSE(hasDryPathTo(c, epPlugin(4))); // sin camino seco sumado a la otra rama
    CHECK(nothingLoose(c));
}

TEST_CASE("ws203 mock: quitar una rama con tres ramas deja las otras dos unidas", "[ws203][mock][unlink]")
{
    auto e = makeEngine();
    REQUIRE(e->addPluginPlaced(ch(2), distortion(), parallelWith(3)) == CommandResult::Ok);
    REQUIRE(e->addPluginPlaced(ch(2), distortion(), parallelWith(3)) == CommandResult::Ok);
    const auto third = channelOf(*e, 2).chain.back();
    const auto join = epNode(nodeNumber(channelOf(*e, 2).nodes.front().id));
    CHECK(inputsOf(channelOf(*e, 2), join) == 3);
    REQUIRE(e->removePlugin(third) == CommandResult::Ok);
    const auto& c = channelOf(*e, 2);
    CHECK(inputsOf(c, join) == 2);
    CHECK_FALSE(hasDryPathTo(c, join));
    CHECK_FALSE(hasDryPathTo(c, epPlugin(4)));
    CHECK(nothingLoose(c));
}

TEST_CASE("ws203 mock: quitar un plugin de un canal lineal lo deja como estaba", "[ws203][mock][unlink]")
{
    auto e = makeEngine();
    // Un canal libre en serie: in -> pl3 -> pl4 -> pre, y se quita pl3.
    REQUIRE(e->addPluginPlaced(ch(2), distortion(), after(epPlugin(4))) == CommandResult::Ok);
    REQUIRE(e->removePlugin(pl(4)) == CommandResult::Ok);
    const auto& c = channelOf(*e, 2);
    REQUIRE(c.chain.size() == 2);
    CHECK(c.chain[0] == pl(3));
}

TEST_CASE("ws203 mock: un ancla que no existe o es de otro canal no cambia nada", "[ws203][mock][place]")
{
    auto e = makeEngine();
    const auto before = channelOf(*e, 2);
    const auto plugins = e->session().plugins.size();
    CHECK(e->addPluginPlaced(ch(2), distortion(), parallelWith(99)) != CommandResult::Ok);
    CHECK(e->addPluginPlaced(ch(2), distortion(), parallelWith(1)) != CommandResult::Ok); // pl1 es de ch1
    CHECK(e->addPluginPlaced(ch(9), distortion(), parallelWith(3)) == CommandResult::NotFound);
    CHECK(e->addPluginPlaced(ch(2), distortion(), after(epPre())) != CommandResult::Ok);
    CHECK(e->session().plugins.size() == plugins);
    const auto& c = channelOf(*e, 2);
    CHECK(c.chain == before.chain);
    CHECK(c.routing == before.routing);
    CHECK(c.nodes.size() == before.nodes.size());
}

TEST_CASE("ws203 mock: con SHOW la colocacion responde bloqueado y no cambia nada", "[ws203][mock][show]")
{
    auto e = makeEngine();
    REQUIRE(e->setShowMode(true) == CommandResult::Ok);
    const auto before = channelOf(*e, 2);
    CHECK(e->addPluginPlaced(ch(2), distortion(), parallelWith(3)) == CommandResult::Locked);
    CHECK(e->addPluginPlaced(ch(2), distortion(), after(epPlugin(3))) == CommandResult::Locked);
    CHECK(channelOf(*e, 2).chain == before.chain);
    CHECK(channelOf(*e, 2).routing == before.routing);
}

TEST_CASE("ws203 mock: el limite de plugins tambien frena la rama en paralelo", "[ws203][mock][place]")
{
    EditionLimits limits = EditionLimits::unlimited();
    limits.pluginInstances = 5; // la sesión de prueba ya tiene 5
    auto e = makeEngine(limits);
    CHECK(e->addPluginPlaced(ch(2), distortion(), parallelWith(3)) == CommandResult::LimitReached);
    CHECK(e->session().plugins.size() == 5);
}

TEST_CASE("ws203 library: una fuente que no coloca responde no soportado", "[ws203][library]")
{
    struct Bare final : IPluginLibrarySource
    {
        const std::vector<PluginDescription>& catalog() const override
        {
            return list;
        }
        const ScannerState& scanner() const override
        {
            return state;
        }
        std::vector<BlacklistEntry> blacklist() const override
        {
            return {};
        }
        CommandResult startScan(bool) override
        {
            return CommandResult::NoChange;
        }
        CommandResult cancelScan() override
        {
            return CommandResult::NoChange;
        }
        CommandResult unblacklist(const std::string&) override
        {
            return CommandResult::NotFound;
        }
        CommandResult addPlugin(ChannelId, const PluginRef&, int) override
        {
            return CommandResult::Ok;
        }
        void setLibraryListener(std::function<void()>) override
        {
        }
        std::vector<PluginDescription> list;
        ScannerState state;
    } bare;
    CHECK(bare.addPluginPlaced(ch(2), distortion(), parallelWith(3)) == CommandResult::Unsupported);
}
