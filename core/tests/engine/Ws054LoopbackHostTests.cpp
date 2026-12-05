// WS-054: la medida de loopback con el AudioHost real (dispositivo simulado en modo manual con el cable salida ->
// entrada): `audio.loopback.start` publica `engine.audio.loopback` en `measuring` y después `done` con la latencia
// medida, la informada y la añadida; errores sin dispositivo, con un canal no abierto y con otra medida en curso;
// cancelación; reapertura del dispositivo durante la medida y vigilancia de un stream parado. Sin hardware ni ventanas.
// Nombres de TEST_CASE en ASCII.

#include "Ws056Support.h"
#include "engine/AudioState.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdlib>

using namespace backlinedsp;
using namespace backlinedsp::ws056;
using Catch::Approx;
using json = nlohmann::json;

namespace
{
/// Cable de la salida 1 a la entrada 1 con conversores declarados (10 + 6) y 37 muestras que nadie declara.
RigOptions loopbackRig()
{
    RigOptions options;
    options.loopback.enabled = true;
    options.loopback.output = 1;
    options.loopback.input = 1;
    options.loopback.extraDelaySamples = 37;
    options.loopback.reportedInputSamples = 10;
    options.loopback.reportedOutputSamples = 6;
    options.loopback.noiseLevel = std::pow(10.0f, -80.0f / 20.0f);
    return options;
}

/// ch1 (entrada 1 -> salida 2) y ch2 (entrada 2 -> salida 1): el dispositivo abre 1 y 2 en los dos lados y el retorno
/// del cable (entrada 1) nunca vuelve a la salida 1.
void loopbackSession(HostRig& rig)
{
    rig.session.channels = {channel(1, {1}, {2}), channel(2, {2}, {1})};
    rig.session.nextId = {3, 1, 1, 1};
}

json loopbackJson(const AudioHost& host)
{
    json state = {{"engine", {{"audio", json::object()}}}, {"channels", json::object()}, {"plugins", json::object()}};
    applyAudioRuntime(state, host.runtime());
    return state["engine"]["audio"]["loopback"];
}

/// Entrega bloques y bombea main hasta que la medida deja `measuring` (como mucho `seconds` de audio).
LoopbackPhase measureUntilDone(HostRig& rig, double seconds = 3.0)
{
    const int blocks = static_cast<int>(seconds * 48000.0 / 64.0);
    for (int b = 0; b < blocks; b += 8)
    {
        rig.sim->renderBlocks(8);
        rig.pump();
        if (rig.host->runtime().loopback.phase != LoopbackPhase::Measuring)
            break;
    }
    return rig.host->runtime().loopback.phase;
}
} // namespace

TEST_CASE("ws054 host: audio.loopback.start goes from measuring to done in engine.audio.loopback",
          "[ws054][host][loopback]")
{
    HostRig rig(loopbackRig());
    loopbackSession(rig);
    REQUIRE(rig.start());

    auto idle = loopbackJson(*rig.host);
    CHECK(idle["phase"] == "idle");
    CHECK(idle["id"] == 0);
    CHECK(idle["latencySamples"].is_null());

    const auto started = rig.host->startLoopback(AudioLoopbackStart{});
    REQUIRE(started.ok());
    const auto data = json::parse(started.data);
    CHECK(data["id"] == 1);
    CHECK(data["output"] == 1); // la primera salida y la primera entrada abiertas
    CHECK(data["input"] == 1);
    auto measuring = loopbackJson(*rig.host);
    CHECK(measuring["phase"] == "measuring");
    CHECK(measuring["output"] == 1);
    CHECK(measuring["input"] == 1);
    CHECK(measuring["latencySamples"].is_null());

    REQUIRE(measureUntilDone(rig) == LoopbackPhase::Done);
    const auto runtime = rig.host->runtime();
    const auto& l = runtime.loopback;
    const int expected = 2 * 64 + 10 + 6 + 37;
    CHECK(std::abs(l.latencySamples - expected) <= 1);
    CHECK(l.reportedInputSamples == 64 + 10);
    CHECK(l.reportedOutputSamples == 64 + 6);
    CHECK(l.bufferSamples == 64);
    CHECK(std::abs(l.hostAddedSamples - 37) <= 1);
    CHECK(l.repetitions == 3);
    CHECK(l.measurementsSamples.size() == 3);
    CHECK(l.error.empty());
    CHECK(rig.hasNotice("audio.loopback"));

    const auto done = loopbackJson(*rig.host);
    CHECK(done["phase"] == "done");
    CHECK(done["id"] == 1);
    CHECK(done["latencySamples"] == l.latencySamples);
    CHECK(done["latencyMs"].get<double>() == Approx(1000.0 * l.latencySamples / 48000.0).margin(0.006));
    CHECK(done["reportedMs"].get<double>() == Approx(1000.0 * 144 / 48000.0).margin(0.006));
    CHECK(done["hostAddedSamples"] == l.hostAddedSamples);
    CHECK(done["bufferSamples"] == 64);
    CHECK(done["repetitions"] == 3);
    CHECK(done["measurementsSamples"].size() == 3);
    CHECK(done["confidenceDb"].get<double>() > 60.0);
    CHECK(done["peakDb"].get<double>() == Approx(-6.0).margin(0.2));
    CHECK(done["noiseFloorDb"].get<double>() < -75.0);
    CHECK(done["error"].is_null());

    // Se puede repetir: la segunda medida lleva id 2 y da lo mismo.
    REQUIRE(rig.host->startLoopback(AudioLoopbackStart{}).ok());
    REQUIRE(measureUntilDone(rig) == LoopbackPhase::Done);
    CHECK(rig.host->runtime().loopback.id == 2);
    CHECK(std::abs(rig.host->runtime().loopback.latencySamples - expected) <= 1);
}

TEST_CASE("ws054 host: loopback errors without device, with a closed channel and while busy", "[ws054][host][loopback]")
{
    SECTION("no device open")
    {
        auto options = loopbackRig();
        options.openDevice = false;
        HostRig rig(options);
        loopbackSession(rig);
        rig.create();
        rig.host->begin(rig.session);
        for (int i = 0; i < 5; ++i)
            rig.pump();
        const auto outcome = rig.host->startLoopback(AudioLoopbackStart{});
        REQUIRE(outcome.error.has_value());
        CHECK(outcome.error->code == ErrorCode::AudioDeviceFailed);
        CHECK_FALSE(rig.host->cancelLoopback());
    }
    SECTION("channels that are not open, busy and cancel")
    {
        HostRig rig(loopbackRig());
        loopbackSession(rig);
        REQUIRE(rig.start());
        AudioLoopbackStart request;
        request.output = 5; // el simulado del banco tiene 2 salidas
        auto outcome = rig.host->startLoopback(request);
        REQUIRE(outcome.error.has_value());
        CHECK(outcome.error->code == ErrorCode::ProtocolBadMessage);
        CHECK(outcome.error->message.find("salida 5") != std::string::npos);
        request = {};
        request.input = 3;
        outcome = rig.host->startLoopback(request);
        REQUIRE(outcome.error.has_value());
        CHECK(outcome.error->code == ErrorCode::ProtocolBadMessage);
        CHECK(rig.host->runtime().loopback.phase == LoopbackPhase::Idle);

        request = {};
        request.output = 2;
        request.input = 2; // otros canales abiertos: válidos (sin cable ahí: no volverá señal)
        REQUIRE(rig.host->startLoopback(request).ok());
        outcome = rig.host->startLoopback(AudioLoopbackStart{});
        REQUIRE(outcome.error.has_value());
        CHECK(outcome.error->code == ErrorCode::EngineBusy);

        // Cancelación con el audio ya midiendo: vuelve a idle cuando el audio la cierra.
        rig.sim->renderBlocks(20);
        CHECK(rig.host->cancelLoopback());
        CHECK(measureUntilDone(rig) == LoopbackPhase::Idle);
        CHECK(rig.host->runtime().loopback.error == "medida cancelada");
        CHECK_FALSE(rig.host->cancelLoopback());
        CHECK(loopbackJson(*rig.host)["error"] == "medida cancelada");

        // Cancelación antes de que el audio la tome: idle al momento.
        REQUIRE(rig.host->startLoopback(AudioLoopbackStart{}).ok());
        CHECK(rig.host->cancelLoopback());
        CHECK(rig.host->runtime().loopback.phase == LoopbackPhase::Idle);
        rig.sim->renderBlocks(20);
        rig.pump();
        CHECK(rig.host->runtime().loopback.phase == LoopbackPhase::Idle);

        // Sin cable en 2 -> 2 (el cable va de 1 a 1): noSignal con el fondo medido.
        request = {};
        request.output = 2;
        request.input = 2;
        REQUIRE(rig.host->startLoopback(request).ok());
        CHECK(measureUntilDone(rig) == LoopbackPhase::NoSignal);
        const auto noSignal = loopbackJson(*rig.host);
        CHECK(noSignal["phase"] == "noSignal");
        CHECK(noSignal["latencySamples"].is_null());
        CHECK(noSignal["noiseFloorDb"].is_number());
    }
}

TEST_CASE("ws054 host: reopening the device aborts and the watchdog gives up on a stalled stream",
          "[ws054][host][loopback]")
{
    HostRig rig(loopbackRig());
    loopbackSession(rig);
    REQUIRE(rig.start());

    SECTION("audio.setDevice during the measurement")
    {
        REQUIRE(rig.host->startLoopback(AudioLoopbackStart{}).ok());
        rig.sim->renderBlocks(20);
        auto setup = rig.sim->openedSetup();
        setup.bufferSize = 128;
        bool reopened = false;
        rig.host->requestDevice(setup, [&](std::optional<ErrorInfo> error) { reopened = !error.has_value(); });
        REQUIRE(rig.pumpUntil([&] { return reopened; }));
        rig.pump();
        const auto runtime = rig.host->runtime();
        const auto& l = runtime.loopback;
        CHECK(l.phase == LoopbackPhase::Idle);
        CHECK(l.error.find("reabri") != std::string::npos);
    }
    SECTION("no blocks for the watchdog time")
    {
        REQUIRE(rig.host->startLoopback(AudioLoopbackStart{}).ok());
        rig.tick(kLoopbackWatchdogMs - 100);
        CHECK(rig.host->runtime().loopback.phase == LoopbackPhase::Measuring);
        rig.tick(200);
        const auto runtime = rig.host->runtime();
        const auto& l = runtime.loopback;
        CHECK(l.phase == LoopbackPhase::Idle);
        CHECK(l.error.find("dej") != std::string::npos);
        CHECK(rig.hasNotice("audio.loopback"));
        // El audio vuelve: la medida perdida no reaparece y se puede medir otra vez.
        rig.sim->renderBlocks(20);
        rig.pump();
        CHECK(rig.host->runtime().loopback.phase == LoopbackPhase::Idle);
        REQUIRE(rig.host->startLoopback(AudioLoopbackStart{}).ok());
        CHECK(measureUntilDone(rig) == LoopbackPhase::Done);
    }
}
