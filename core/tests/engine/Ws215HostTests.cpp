// WS-215 en el motor: sin ganancia de salida de la cadena. Una sesión de la beta.17 que la trae suena como si valiera
// 0 dB (bit a bit igual que la misma sesión sin la clave, también por el envío pre-fader que antes la llevaba); el
// grafo publica un ChannelInput por carril de cada canal (el de una entrada física sin carril, que compone el motor en
// su sitio) y ningún punto de la salida de la cadena; el bloque de etapa sólo tiene la ganancia de entrada. AudioHost
// con el dispositivo simulado en modo manual; sin hardware ni ventanas. Nombres de TEST_CASE en ASCII.

#include "Ws056Support.h"
#include "backlinedsp/session/SessionIo.h"
#include "graph/HostControls.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ws056;
using Catch::Approx;

// El bloque de etapa sólo guarda la ganancia de entrada (antes, también la de salida de la cadena).
static_assert(sizeof(graph_detail::ChannelStageBlock) == sizeof(graph_detail::GainControlBlock),
              "WS-215: ChannelStageBlock sólo tiene la ganancia de entrada");

namespace
{
/// Voz (entrada 1 -> retardo puro de 64 -> fader 0 dB -> salida 1, envío PRE-fader al bus Monitor -> salida 2) y el
/// bus. Con `chainOutDb` distinto de nada, la sesión se escribe como la habría guardado la beta.17 y se vuelve a leer.
SessionParseResult beta17Session(HostRig& rig, std::optional<double> chainOutDb)
{
    auto voz = channel(1, {1}, {1}, {1});
    voz.name = "Voz";
    voz.sends.push_back(SendModel{makeNodeId(NodeSpace::Host, 1), ChannelId{2}, PluginId{}, true, 0.0f, false});
    auto monitor = channel(2, {}, {2});
    monitor.name = "Monitor";
    monitor.kind = ChannelKind::Bus;
    monitor.busWidth = 1;
    SessionModel session = rig.session;
    session.channels = {voz, monitor};
    session.plugins = {pluginModel(1, fakeRef(kFakeDelay64))};
    session.nextId = {3, 2, 1, 2};
    auto doc = nlohmann::ordered_json::parse(serializeSession(session));
    if (chainOutDb)
    {
        doc["channels"][0]["chainOutGainDb"] = *chainOutDb;
        doc["channels"][1]["chainOutGainDb"] = *chainOutDb;
    }
    return parseSession(doc.dump());
}

std::size_t countCode(const SessionParseResult& result, std::string_view code)
{
    return static_cast<std::size_t>(std::count_if(result.issues.begin(), result.issues.end(),
                                                  [&](const SessionIssue& i) { return i.code == code; }));
}
} // namespace

TEST_CASE("ws215 host: a beta17 session with a chain output gain sounds as if it were 0 dB", "[ws215][host][render]")
{
    RigOptions options;
    options.inputs = 1;
    options.outputs = 2;
    HostRig with(options);
    HostRig without(options);
    const auto loaded = beta17Session(with, -3.0);
    const auto clean = beta17Session(without, std::nullopt);
    REQUIRE(loaded.session.has_value());
    REQUIRE(clean.session.has_value());
    CHECK(countCode(loaded, "session.chainOutGainRetired") == 1); // uno que nombra Voz y Monitor
    CHECK(countCode(clean, "session.chainOutGainRetired") == 0);
    with.session = *loaded.session;
    without.session = *clean.session;
    REQUIRE(with.start());
    REQUIRE(without.start());

    const auto a = with.renderAll(40);
    const auto b = without.renderAll(40);
    // Bit a bit lo mismo que sin la clave, en la salida (tras el fader) y en el envío pre-fader al bus (que antes
    // llevaba la ganancia de salida).
    CHECK(a[0] == b[0]);
    CHECK(a[1] == b[1]);
    // Y es la entrada tal cual, retrasada los 64 del plugin: nada la baja 3 dB.
    std::size_t mismatches = 0;
    const std::size_t start = 1280; // fundido de arranque y relleno del retardo, con margen
    const auto origin = static_cast<std::int64_t>(with.sim->samplePosition()) - static_cast<std::int64_t>(a[0].size());
    for (std::size_t t = start; t < a[0].size(); ++t)
    {
        const float expected = rampInput(1, origin + static_cast<std::int64_t>(t) - 64);
        mismatches += (a[0][t] != expected || a[1][t] != expected) ? 1u : 0u;
    }
    CHECK(mismatches == 0);
    // El fader no se tocó (no se pliega en el fader) y la clave se descartó: no se vuelve a guardar.
    CHECK(with.session.channels[0].gainDb == 0.0f);
    CHECK(with.session.channels[0].unknown.find("chainOutGainDb") == std::string::npos);
    CHECK(serializeSession(with.session).find("chainOutGainDb") == std::string::npos);
}

TEST_CASE("ws215 host: the graph publishes one input point per lane and no chain output point", "[ws215][host][meters]")
{
    RigOptions options;
    options.inputs = 2;
    options.outputs = 2;
    options.input = [](int channel, std::int64_t) { return channel == 1 ? 0.25f : 0.125f; };
    HostRig rig(options);
    auto voz = channel(1, {1, 2}, {1}, {});
    voz.inputGainDb = 6.0205999f; // ×2
    voz.sends.push_back(SendModel{makeNodeId(NodeSpace::Host, 1), ChannelId{2}, PluginId{}, true, 0.0f, false});
    auto monitor = channel(2, {}, {2});
    monitor.kind = ChannelKind::Bus;
    monitor.busWidth = 1;
    rig.session.channels = {voz, monitor};
    rig.session.nextId = {3, 1, 1, 2};
    REQUIRE(rig.start());
    CHECK(rig.graphImpl().stageBlockCount() == 2); // una etapa por canal del plan, como antes

    // El grafo: ChannelPost (3 carriles) y ChannelInput de Voz (2, sin carril propio) y del bus (1).
    auto& meters = rig.graphImpl().meters();
    REQUIRE(meters.meterCount() == 6);
    std::vector<MeterReading> graphReadings(meters.meterCount());
    REQUIRE(meters.readMeters(graphReadings) == 6);
    std::size_t inputs = 0;
    for (const auto& r : graphReadings)
    {
        CHECK(r.key.point != MeterPoint::RetiredChainOutput);
        inputs += r.key.point == kMeterPointChannelInput ? 1u : 0u;
    }
    CHECK(inputs == 3);

    // El cuadro del motor con la medición encendida: cada clave una sola vez (compuesta en su sitio, no añadida al
    // final), la de Voz = entrada física × ganancia y la del bus medida en el audio.
    rig.host->setStageMeters(true);
    rig.renderAll(30);
    rig.tick(40);
    rig.renderAll(10);
    const auto frame = rig.tick(40).meters;
    REQUIRE(frame.has_value());
    std::set<std::tuple<MeterPoint, std::uint32_t, std::uint16_t>> keys;
    std::map<std::pair<std::uint32_t, std::uint16_t>, float> channelIn;
    for (const auto& r : frame->readings)
    {
        CHECK(keys.insert({r.key.point, r.key.owner, r.key.lane}).second);
        CHECK(r.key.point != MeterPoint::RetiredChainOutput);
        if (r.key.point == kMeterPointChannelInput)
        {
            CHECK(hasMeterData(r));
            channelIn[{r.key.owner, r.key.lane}] = r.peak;
        }
    }
    REQUIRE(channelIn.size() == 3);
    CHECK(channelIn.at({1, 0}) == Approx(0.5f).epsilon(1e-5));  // 0,25 × 2
    CHECK(channelIn.at({1, 1}) == Approx(0.25f).epsilon(1e-5)); // 0,125 × 2
    // Bus: el envío pre-fader de Voz (estéreo -> mono: media de 0,5 y 0,25) sin ganancia de entrada propia.
    CHECK(channelIn.at({2, 0}) == Approx(0.375f).epsilon(1e-5));
}
