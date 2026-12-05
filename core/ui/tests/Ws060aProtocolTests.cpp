// WS-060 (a): la UI sobre el motor real con audio simulado (EngineOptions::audio = Device + audioEngineFactory), en el
// propio proceso. Pantalla I/O (estado real, fallo real de audio.setDevice, audio.resetXruns) y vista Cadena con la
// latencia por nodo y el PDC que publica el motor. Sin hardware, sin ventanas y sin entrada simulada. Nombres de
// TEST_CASE solo ASCII (ctest/Windows).

#include "Ws060aFixtures.h"
#include "Ws060aSupport.h"
#include "backlinedsp/ui/rack/AppShellLogic.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/IoLogic.h"
#include "backlinedsp/ui/rack/StateProjection.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <fstream>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws060a;

TEST_CASE("ws060a sim: la pantalla I/O muestra el dispositivo simulado en marcha", "[ws060a][protocol][io]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    const auto& io = rig.source.state().io;
    CHECK(io.backend == "Simulated");
    CHECK(io.deviceName == "BacklineDSP Simulated I/O");
    CHECK(io.lastError.empty());
    CHECK(engineStateText(io.engine) == "En marcha");
    // El estado proyectado coincide con lo que publica el motor.
    const auto raw = rig.rawState();
    CHECK(raw["engine"]["audio"]["state"] == "running");
    CHECK(raw["engine"]["audio"]["deviceName"] == io.deviceName);
    CHECK(raw["engine"]["audio"]["lastError"].is_null());
}

TEST_CASE("ws060a sim: un audio.setDevice que el dispositivo rechaza muestra el fallo real", "[ws060a][protocol][io]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    // El dispositivo simulado no admite 22,05 kHz: el motor responde audio.deviceFailed con el motivo del driver.
    auto unsupported = simulatedPair();
    unsupported.sampleRates = {22050.0};
    unsupported.defaultSampleRate = 22050.0;
    REQUIRE(rig.source.selectAudioDevices(unsupported) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.outcomeOf("audio.setDevice") != nullptr; }));
    const auto* outcome = rig.outcomeOf("audio.setDevice");
    // Ya no existe "Pendiente de motor": es un fallo del dispositivo, con el motivo que da el motor.
    CHECK(outcome->result == CommandResult::Invalid);
    CHECK(outcome->errorCode == "audio.deviceFailed");
    CHECK(outcome->message.find("22050") != std::string::npos);
    CHECK(outcome->message.find("Pendiente de motor") == std::string::npos);
    const auto notice = noticeForOutcome(outcome->result, outcome->message);
    REQUIRE(notice.has_value());
    CHECK(notice->kind == NoticeKind::Error);
    CHECK(notice->text == outcome->message);

    // El dispositivo activo es el que diga engine.audio: sin audio (Error + lastError) o con el anterior restaurado.
    REQUIRE(rig.waitFor([&] { return rig.source.state().io.engine != EngineState::Starting; }));
    const auto raw = rig.rawState();
    const auto& io = rig.source.state().io;
    if (io.engine == EngineState::Error)
        CHECK(io.lastError.find("22050") != std::string::npos);
    else
        CHECK(io.deviceName == "BacklineDSP Simulated I/O");
    CHECK(io.deviceName == raw["engine"]["audio"]["deviceName"].get<std::string>());
}

TEST_CASE("ws060a sim: un fallo de apertura inyectado llega a la pantalla I/O con su motivo", "[ws060a][protocol][io]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    rig.sim.load()->failNextOpens("el driver no responde");
    REQUIRE(rig.source.selectAudioDevices(simulatedPair()) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.outcomeOf("audio.setDevice") != nullptr; }));
    const auto* outcome = rig.outcomeOf("audio.setDevice");
    CHECK(outcome->result == CommandResult::Invalid);
    CHECK(outcome->errorCode == "audio.deviceFailed");
    CHECK(outcome->message.find("el driver no responde") != std::string::npos);
    REQUIRE(rig.waitFor([&] { return rig.source.state().io.engine != EngineState::Starting; }));
    const auto& io = rig.source.state().io;
    if (io.engine == EngineState::Error)
        CHECK(io.lastError.find("el driver no responde") != std::string::npos);
    // Y al volver a funcionar el dispositivo, el siguiente intento abre y limpia el error.
    rig.sim.load()->failNextOpens({});
    REQUIRE(rig.source.selectAudioDevices(simulatedPair()) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.running() && rig.source.state().io.lastError.empty(); }));
}

TEST_CASE("ws060a sim: elegir el par simulado por el protocolo termina en marcha", "[ws060a][protocol][io]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    REQUIRE(rig.source.selectAudioDevices(simulatedPair()) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.outcomeOf("audio.setDevice") != nullptr; }));
    const auto* outcome = rig.outcomeOf("audio.setDevice");
    CHECK(outcome->result == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    CHECK(rig.source.state().io.deviceName == "BacklineDSP Simulated I/O");
    CHECK(rig.source.state().io.lastError.empty());
}

TEST_CASE("ws060a sim: audio.resetXruns responde Ok y los contadores siguen publicados", "[ws060a][protocol][io]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    REQUIRE(rig.source.resetXruns() == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.outcomeOf("audio.resetXruns") != nullptr; }));
    CHECK(rig.outcomeOf("audio.resetXruns")->result == CommandResult::Ok);
    CHECK(rig.source.state().io.xruns == 0);
}

TEST_CASE("ws060a sim: un dispositivo que no abre al arrancar muestra el error del motor", "[ws060a][protocol][io]")
{
    SimRig rig("el driver no responde");
    REQUIRE(rig.waitFor([&] { return rig.source.state().io.engine == EngineState::Error; }));
    const auto& io = rig.source.state().io;
    CHECK(io.lastError.find("el driver no responde") != std::string::npos);
    CHECK(engineStateText(io.engine) == "Error");
    const auto raw = rig.rawState();
    REQUIRE(raw["engine"]["audio"]["lastError"].is_string());
    CHECK(io.lastError == raw["engine"]["audio"]["lastError"].get<std::string>());
}

TEST_CASE("ws060a sim: la vista Cadena recibe el informe de latencia del motor", "[ws060a][protocol][chain]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    REQUIRE(rig.waitFor([&] { return rig.source.chainState(ChannelId{1}).pathLatencyKnown; }));
    const auto st = rig.source.chainState(ChannelId{1});
    CHECK(st.latencyFromEngine);
    const auto raw = rig.rawState();
    REQUIRE(raw["latency"]["nodes"].is_object());
    // Cada nodo de la cadena tiene su clave en el informe: la traduccion NodeId -> clave coincide con la del motor.
    std::size_t checked = 0;
    for (const auto& node : st.nodes)
    {
        // Los plugins que no estan en el catalogo suenan en seco y no son nodos del grafo vivo: no tienen clave.
        if (node.kind == ChainNodeKind::External || node.kind == ChainNodeKind::Send ||
            node.kind == ChainNodeKind::Plugin)
            continue;
        INFO("nodo " << latencyNodeKey(node.id) << " (" << node.label << ")");
        CHECK(raw["latency"]["nodes"].contains(latencyNodeKey(node.id)));
        ++checked;
    }
    CHECK(checked >= 4); // entrada, pre, trim y salida como minimo
    CHECK(routeLatencyText(st, NodeId{}).find("(motor)") != std::string::npos);
    CHECK(routeLatencyText(st, NodeId{}).find("(estimada)") == std::string::npos);
}

TEST_CASE("ws060a sim: el total del canal y su PDC salen de channels.<id> del motor", "[ws060a][protocol][chain]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    REQUIRE(rig.waitFor([&] { return rig.source.chainState(ChannelId{1}).pathLatencyKnown; }));
    const auto raw = rig.rawState();
    const double sr = raw["engine"]["audio"]["sampleRate"].get<double>();
    for (const std::uint32_t id : {1u, 2u})
    {
        const auto key = "ch" + std::to_string(id);
        const auto st = rig.source.chainState(ChannelId{id});
        REQUIRE(st.valid);
        const auto samples = raw["channels"][key]["latencySamples"].get<int>();
        const auto comp = raw["channels"][key]["compensationSamples"].get<int>();
        CHECK(st.totalLatencyMs == Catch::Approx(static_cast<float>(samples * 1000.0 / sr)));
        CHECK(st.compensationMs == Catch::Approx(static_cast<float>(comp * 1000.0 / sr)));
    }
}

// Oculto: regenera la fixture `core/ui/tests/fixtures/ws060a-state-full.json` (documento de estado del motor simulado).
// Uso: WS060A_DUMP=<ruta> [WS060A_DUMP_LATENCY=<ruta>] backlinedsp-protocol-source-tests "[ws060a-dump]"
// (la segunda ruta recibe la variante con latencia de withLatency(), que usan las capturas)
TEST_CASE("ws060a dump: guarda el documento de estado del motor simulado", "[.][ws060a-dump]")
{
    const char* path = std::getenv("WS060A_DUMP");
    if (path == nullptr)
        SKIP("sin WS060A_DUMP");
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    REQUIRE(rig.waitFor([&] { return rig.source.chainState(ChannelId{1}).pathLatencyKnown; }));
    auto raw = rig.rawState();
    raw["session"]["path"] =
        "C:/Users/tecnico/Documents/BacklineDSP/ws060a.wstage"; // sin la carpeta temporal del autor
    std::ofstream(path) << raw.dump(1, ' ', true);
    if (const char* latencyPath = std::getenv("WS060A_DUMP_LATENCY"))
        std::ofstream(latencyPath) << backlinedsp::ws060a::withLatency(raw).dump(1, ' ', true);
}
