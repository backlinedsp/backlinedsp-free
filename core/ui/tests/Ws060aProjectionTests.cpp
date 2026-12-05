// WS-060 (a): proyeccion de engine.audio y de la latencia por nodo / PDC por conexion del documento de estado, sin red
// ni motor. La fixture `fixtures/ws060a-state-full.json` es un `state.full` real del motor con audio simulado (se
// regenera con el caso oculto [ws060a-dump] de Ws060aProtocolTests.cpp; solo ASCII). Como el dispositivo simulado no
// trae plugins con latencia, las pruebas con latencia distinta de cero la inyectan en la copia con withLatency(), con
// la misma forma y las mismas reglas que el motor (docs/protocol.md, "Latencias"). Nombres de TEST_CASE solo ASCII.

#include "Ws060aFixtures.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/IoLogic.h"
#include "backlinedsp/ui/rack/StateProjection.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <sstream>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using json = nlohmann::json;
using backlinedsp::ws060a::fixture;
using backlinedsp::ws060a::withLatency;
using Catch::Approx;

namespace
{
constexpr double kRate = 48000.0;

float ms(int samples)
{
    return static_cast<float>(samples * 1000.0 / kRate);
}

StateFull fullOf(const json& doc, std::uint64_t revision = 10)
{
    return StateFull{revision, doc.dump()};
}

ProjectedState project(const json& doc)
{
    StateMirror mirror;
    REQUIRE(mirror.applyFull(fullOf(doc)));
    return mirror.project(kReferenceLimits);
}

const ChainEdgeView* edgeBetween(const ChainState& st, NodeId from, NodeId to)
{
    for (const auto& e : st.edges)
        if (e.from == from && e.to == to)
            return &e;
    return nullptr;
}

NodeId nodeIn(NodeSpace space, std::uint32_t n)
{
    return makeNodeId(space, n);
}
} // namespace

TEST_CASE("ws060a proj: engine.audio con lastError, opening y deviceLost se proyecta a la pantalla I/O",
          "[ws060a][projection][io]")
{
    auto doc = fixture();
    // Estado real del motor simulado: en marcha y sin error.
    auto p = project(doc);
    auto rack = projectRackState(p, {});
    CHECK(rack.io.engine == EngineState::Running);
    CHECK(rack.io.backend == "Simulated");
    CHECK(rack.io.deviceName == "BacklineDSP Simulated I/O");
    CHECK(rack.io.lastError.empty());

    // "opening" (apertura fuera de main) es Starting: la pantalla dice "Abriendo..." y no bloquea nada.
    doc["engine"]["audio"]["state"] = "opening";
    rack = projectRackState(project(doc), {});
    CHECK(rack.io.engine == EngineState::Starting);

    doc["engine"]["audio"]["state"] = "error";
    doc["engine"]["audio"]["lastError"] = "el dispositivo no admite 22050 Hz";
    rack = projectRackState(project(doc), {});
    CHECK(rack.io.engine == EngineState::Error);
    CHECK(rack.io.lastError == "el dispositivo no admite 22050 Hz");

    doc["engine"]["audio"]["state"] = "deviceLost";
    rack = projectRackState(project(doc), {});
    CHECK(rack.io.engine == EngineState::DeviceLost);
    CHECK(rack.io.lastError == "el dispositivo no admite 22050 Hz");
}

TEST_CASE("ws060a proj: el estado starting y opening dicen Abriendo y un error nulo no deja texto",
          "[ws060a][projection][io]")
{
    auto doc = fixture();
    doc["engine"]["audio"]["state"] = "starting";
    doc["engine"]["audio"]["lastError"] = nullptr;
    const auto rack = projectRackState(project(doc), {});
    CHECK(engineStateText(rack.io.engine) == "Abriendo...");
    CHECK(rack.io.lastError.empty());
}

TEST_CASE("ws060a proj: el informe latency del motor simulado se lee entero", "[ws060a][projection][latency]")
{
    const auto p = project(fixture());
    REQUIRE(p.latency.known);
    CHECK(p.latency.generation == 2);
    CHECK(p.latency.maxOutputSamples == 0);
    CHECK(p.latency.nodes.size() == 20); // 5 canales x (in, pre, trim, out)
    REQUIRE(p.latency.nodes.count("ch1.trim") == 1);
    CHECK(p.latency.nodes.at("ch1.trim") == LatencyNodeSamples{0, 0});
    CHECK(p.latency.delays.empty());
}

TEST_CASE("ws060a proj: sin informe latency (motor sin audio) la ruta no se conoce", "[ws060a][projection][latency]")
{
    auto doc = fixture();
    doc.erase("latency");
    const auto p = project(doc);
    CHECK_FALSE(p.latency.known);
    const auto st = projectChainState(p, ChannelId{1});
    CHECK_FALSE(st.pathLatencyKnown);
    CHECK_FALSE(st.latencyFromEngine);
    for (const auto& e : st.edges)
    {
        CHECK(e.latencyMs == 0.0f);
        CHECK(e.pdcDelayMs == 0.0f);
    }
    // Un informe sin nodos tampoco cuenta como conocido.
    doc["latency"] = {{"generation", 1}, {"maxOutputSamples", 0}, {"nodes", json::object()}, {"delays", json::array()}};
    CHECK_FALSE(project(doc).latency.known);
}

TEST_CASE("ws060a proj: con informe la cadena marca la latencia por ruta como conocida y del motor",
          "[ws060a][projection][latency]")
{
    const auto st = projectChainState(project(fixture()), ChannelId{1});
    REQUIRE(st.valid);
    CHECK(st.pathLatencyKnown);
    CHECK(st.latencyFromEngine);
    CHECK(st.totalLatencyMs == 0.0f);
    CHECK(st.compensationMs == 0.0f);
    // Latencia cero en todo el canal: ningun cable lleva PDC.
    for (const auto& e : st.edges)
        CHECK(e.pdcDelayMs == 0.0f);
}

TEST_CASE("ws060a proj: la latencia acumulada por ruta sale de latency.nodes", "[ws060a][projection][latency]")
{
    const auto p = project(withLatency(fixture()));
    const auto st = projectChainState(p, ChannelId{1});
    REQUIRE(st.valid);
    const auto in = st.findNode(nodeIn(NodeSpace::ChannelInput, 1));
    const auto pl1 = st.findNode(nodeIn(NodeSpace::Plugin, 1));
    const auto pl2 = st.findNode(nodeIn(NodeSpace::Plugin, 2));
    const auto trim = st.findNode(nodeIn(NodeSpace::ChannelTrim, 1));
    const auto out = st.findNode(nodeIn(NodeSpace::ChannelOutput, 1));
    REQUIRE((in && pl1 && pl2 && trim && out));
    CHECK(in->pathLatencyMs == 0.0f);
    CHECK(pl1->pathLatencyMs == Approx(ms(64)));
    CHECK(pl1->latencyMs == Approx(ms(64))); // la propia del plugin
    CHECK(pl2->pathLatencyMs == Approx(ms(64)));
    CHECK(pl2->latencyMs == 0.0f);
    CHECK(trim->pathLatencyMs == Approx(ms(64)));
    CHECK(out->pathLatencyMs == Approx(ms(64)));
    CHECK(st.totalLatencyMs == Approx(ms(64)));
    CHECK(st.compensationMs == 0.0f);
}

TEST_CASE("ws060a proj: el PDC por conexion y la latencia del cable salen de latency.delays",
          "[ws060a][projection][latency]")
{
    const auto p = project(withLatency(fixture()));
    const auto st = projectChainState(p, ChannelId{2});
    REQUIRE(st.valid);
    const auto trimOut = edgeBetween(st, nodeIn(NodeSpace::ChannelTrim, 2), nodeIn(NodeSpace::ChannelOutput, 2));
    REQUIRE(trimOut != nullptr);
    CHECK(trimOut->pdcDelayMs == Approx(ms(64)));
    CHECK(trimOut->latencyMs == 0.0f); // el cable sale de un trim sin latencia propia
    const auto preTrim = edgeBetween(st, nodeIn(NodeSpace::ChannelPre, 2), nodeIn(NodeSpace::ChannelTrim, 2));
    REQUIRE(preTrim != nullptr);
    CHECK(preTrim->pdcDelayMs == 0.0f);
    // El total del canal incluye el PDC, y la parte que añade el PDC se informa aparte.
    CHECK(st.totalLatencyMs == Approx(ms(64)));
    CHECK(st.compensationMs == Approx(ms(64)));
    const auto text = routeLatencyText(st, NodeId{});
    CHECK(text.find("(motor)") != std::string::npos);
    CHECK(text.find("PDC +1,3 ms") != std::string::npos);
    // La ruta hasta la salida ya incluye el retardo.
    CHECK(routeLatencyText(st, nodeIn(NodeSpace::ChannelOutput, 2)) == "Ruta hasta Salida: 1,3 ms (motor)");
}

TEST_CASE("ws060a proj: el retardo de una key no se confunde con el del puerto principal",
          "[ws060a][projection][latency]")
{
    auto doc = withLatency(fixture());
    // Mismo origen y destino, pero hacia la key: otra conexion con otro retardo.
    doc["latency"]["delays"].push_back(
        {{"from", "ch2.trim"}, {"to", "ch2.out"}, {"samples", 96}, {"port", "sidechain"}});
    const auto p = project(doc);
    REQUIRE(p.latency.delays.size() == 2);
    CHECK_FALSE(p.latency.delays[0].sidechain);
    CHECK(p.latency.delays[1].sidechain);
    const auto st = projectChainState(p, ChannelId{2});
    const auto trimOut = edgeBetween(st, nodeIn(NodeSpace::ChannelTrim, 2), nodeIn(NodeSpace::ChannelOutput, 2));
    REQUIRE(trimOut != nullptr);
    CHECK(trimOut->port == InputPort::Main);
    CHECK(trimOut->pdcDelayMs == Approx(ms(64)));
}

TEST_CASE("ws060a proj: un plugin fuera del grafo vivo deja pasar la ruta de sus origenes",
          "[ws060a][projection][latency]")
{
    // El plugin no esta en el catalogo: suena en seco y el motor no lo publica en latency.nodes. La entrada trae 32.
    auto doc = fixture();
    doc["latency"]["nodes"]["ch1.in"] = {{"in", 0}, {"out", 32}};
    const auto st = projectChainState(project(doc), ChannelId{1});
    const auto pl1 = st.findNode(nodeIn(NodeSpace::Plugin, 1));
    const auto pl2 = st.findNode(nodeIn(NodeSpace::Plugin, 2));
    REQUIRE((pl1 && pl2));
    CHECK(pl1->pathLatencyMs == Approx(ms(32)));
    CHECK(pl2->pathLatencyMs == Approx(ms(32)));
    const auto edge = edgeBetween(st, pl1->id, pl2->id);
    REQUIRE(edge != nullptr);
    CHECK(edge->latencyMs == Approx(ms(32)));
}

TEST_CASE("ws060a proj: un delta de latency cambia la proyeccion y cuenta como relevante",
          "[ws060a][projection][latency]")
{
    StateMirror mirror;
    REQUIRE(mirror.applyFull(fullOf(withLatency(fixture()))));
    Delta delta;
    delta.revision = 11;
    delta.ops = {{DeltaOpKind::Replace, "/latency/nodes/ch1.out", R"({"in": 96, "out": 96})"},
                 {DeltaOpKind::Replace, "/latency/generation", "4"}};
    const auto applied = mirror.applyDelta(delta);
    CHECK(applied.kind == DeltaApplied::Kind::Applied);
    CHECK(applied.relevant); // /latency no esta entre las rutas irrelevantes: la vista Cadena se entera
    const auto p = mirror.project(kReferenceLimits);
    CHECK(p.latency.generation == 4);
    const auto st = projectChainState(p, ChannelId{1});
    const auto out = st.findNode(nodeIn(NodeSpace::ChannelOutput, 1));
    REQUIRE(out != nullptr);
    CHECK(out->pathLatencyMs == Approx(ms(96)));
}

TEST_CASE("ws060a proj: el mock sigue estimando y lo dice", "[ws060a][projection][latency]")
{
    SessionModel session;
    ChannelModel ch;
    ch.id = ChannelId{1};
    ch.name = "Voz";
    ch.in = {1};
    ch.out = {1};
    session.channels = {ch};
    const auto st = buildChainState(session, ChannelId{1});
    CHECK(st.pathLatencyKnown);
    CHECK_FALSE(st.latencyFromEngine);
    CHECK(routeLatencyText(st, NodeId{}).find("(estimada)") != std::string::npos);
    CHECK(latencyTextFor(st, 1.0f) == "1,0 ms (estimada)");
    auto real = st;
    real.latencyFromEngine = true;
    CHECK(latencyTextFor(real, 1.0f) == "1,0 ms (motor)");
}

TEST_CASE("ws060a proj: la fixture con latencia en disco coincide con la derivada en el test", "[ws060a][projection]")
{
    std::ifstream file(std::string(BACKLINEDSP_UI_FIXTURES_DIR) + "/ws060a-state-latency.json");
    REQUIRE(file.good());
    std::stringstream text;
    text << file.rdbuf();
    CHECK(json::parse(text.str()) == withLatency(fixture()));
}
