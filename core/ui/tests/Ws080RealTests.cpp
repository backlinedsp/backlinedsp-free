// WS-080: la Cadena v2 contra el motor real en proceso (audio simulado, plugin de prueba): una conexión por dos toques
// llega como `routing.connect`, el nivel por plugin del punto `plugins` de `meters` llega al nodo y en SHOW no sale
// ningún `routing.connect`. Sin ventanas, sin dispositivos reales, sin entrada simulada. Nombres de TEST_CASE sólo
// ASCII.

#include "Ws032bSupport.h"
#include "backlinedsp/ui/ChainView.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws032b;

namespace
{
struct ChainRig
{
    explicit ChainRig(EditorRig& rigIn) : rig(rigIn), view(rigIn.source)
    {
        view.setStyle(Theme(ThemeMode::Dark), Density::Normal);
        view.setSize(1280, 720);
        view.onResult = [this](CommandResult r, const juce::String&) { last = r; };
        view.onStatus = [this](const juce::String& s, NoticeClass) { status = s; };
        rig.source.setListener([this](const RackChange&) { view.refresh(); });
        view.setChannel(ChannelId{1});
    }
    ~ChainRig()
    {
        rig.source.setListener({});
    }
    EditorRig& rig;
    ChainView view;
    CommandResult last = CommandResult::Ok;
    juce::String status;
};

int countOutcomes(const EditorRig& rig, const std::string& type)
{
    int n = 0;
    for (const auto& o : rig.outcomes)
        if (o.type == type)
            ++n;
    return n;
}
} // namespace

TEST_CASE("ws080 real: una conexion por dos toques llega al motor como routing.connect y aparece en el estado",
          "[ws080][real]")
{
    EditorRig rig;
    const auto id = rig.addPlugin(kEditorPlugin);
    REQUIRE(id.value != 0);
    ChainRig chain(rig);
    const NodeId plugin = makeNodeId(NodeSpace::Plugin, id.value);
    REQUIRE(rig.waitFor([&] { return chain.view.state().findNode(plugin) != nullptr; }));

    const auto before = chain.view.state().edges.size();
    const int connects = countOutcomes(rig, "routing.connect");

    // Dos toques: la entrada del canal y la entrada del plugin nuevo (sin conectar).
    chain.view.tapOutPort(makeNodeId(NodeSpace::ChannelInput, 1));
    REQUIRE(chain.view.connecting());
    chain.view.tapInPort(plugin, InputPort::Main);
    REQUIRE(rig.waitFor([&] { return chain.view.state().edges.size() == before + 1; }));
    REQUIRE(rig.waitFor(
        [&]
        {
            return countOutcomes(rig, "routing.connect") == connects + 1;
        })); // WS-270 r2: la respuesta, no sólo el estado

    CHECK(countOutcomes(rig, "routing.connect") == connects + 1);
    REQUIRE(rig.outcomeOf("routing.connect") != nullptr);
    CHECK(rig.outcomeOf("routing.connect")->errorCode.empty());

    // El documento crudo del motor tiene el cable.
    const auto raw = rig.rawState();
    bool found = false;
    for (const auto& connection : raw["channels"]["ch1"]["routing"])
        if (connection.dump().find(toString(id)) != std::string::npos)
            found = true;
    CHECK(found);
}

TEST_CASE("ws080 real: el motor publica el nivel de salida de cada plugin y el nodo lo recibe", "[ws080][real]")
{
    EditorRig rig;
    const auto id = rig.addPlugin(kEditorPlugin);
    REQUIRE(id.value != 0);
    ChainRig chain(rig);
    const bool published = rig.waitFor([&] { return rig.source.pluginMeter(id).has_value(); });
    REQUIRE(published); // docs/protocol.md §7: el punto `plugins` de `meters`
    const auto level = *rig.source.pluginMeter(id);
    CHECK(level.peakDb >= kMinDb);
    CHECK(level.peakDb <= kMaxDb);

    // El nodo lo recibe por el sondeo de 30 Hz y su rectangulo de medidor existe.
    REQUIRE(rig.waitFor([&] { return chain.view.pollMeters() >= 0 && chain.view.canvas().levelOf(id).has_value(); }));
    CHECK_FALSE(chain.view.canvas().meterRect(makeNodeId(NodeSpace::Plugin, id.value)).empty());

    // Un plugin que no existe no tiene lectura: la fuente no inventa nada.
    CHECK_FALSE(rig.source.pluginMeter(PluginId{9999}).has_value());
}

TEST_CASE("ws080 real: en SHOW tocar una salida responde Locked y no sale ningun routing.connect", "[ws080][real]")
{
    EditorRig rig;
    ChainRig chain(rig);
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    const int connects = countOutcomes(rig, "routing.connect");

    chain.last = CommandResult::Ok;
    chain.view.tapOutPort(makeNodeId(NodeSpace::ChannelInput, 1));
    CHECK(chain.last == CommandResult::Locked);
    CHECK_FALSE(chain.view.connecting());
    chain.view.tapInPort(makeNodeId(NodeSpace::ChannelPre, 1), InputPort::Main); // sin borrador: no se manda nada
    rig.settle(200);
    CHECK(countOutcomes(rig, "routing.connect") == connects);
}
