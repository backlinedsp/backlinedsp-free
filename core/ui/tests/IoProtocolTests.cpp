// WS-034 (b): la pantalla I/O sobre el protocolo del motor real en el propio proceso. El AudioEngine del motor es el
// simulado de WS-022 (FakeAudioEngine, inyectado con EngineOptions::audioEngineFactory): ningun dispositivo se abre y
// no hay ventanas ni entrada simulada. Cubre audio.listDevices con entradas y salidas separadas y el mapeo de los
// comandos de la pantalla a audio.setDevice. Nombres de caso solo ASCII (ctest/Windows).

#include "../audio/FakeAudioEngine.h"
#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/ui/rack/IoLogic.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <random>
#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;

namespace
{
std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

/// Motor real con el AudioEngine simulado y la fuente conectada a el.
struct Rig
{
    Rig()
        : engine(routingSession(),
                 [this](EngineOptions& options)
                 {
                     options.firstPort = nextPort();
                     options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
                     options.audioEngineFactory = [this]
                     {
                         auto created = std::make_unique<FakeAudioEngine>();
                         fake = created.get();
                         return created;
                     };
                 })
    {
        source.setOutcomeListener([this](const CommandOutcome& outcome) { outcomes.push_back(outcome); });
        source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
        REQUIRE(waitFor([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }));
    }

    template <typename Pred> bool waitFor(Pred done, std::chrono::milliseconds timeout = 10000ms)
    {
        return backlinedsp::testing::waitUntil(
                   done,
                   [&]
                   {
                       clock += 0.01;
                       source.update(clock);
                   },
                   timeout)
            .ok;
    }

    const CommandOutcome* outcomeOf(const std::string& type) const
    {
        for (auto it = outcomes.rbegin(); it != outcomes.rend(); ++it)
            if (it->type == type)
                return &*it;
        return nullptr;
    }

    std::size_t seen(const std::string& type) const
    {
        return static_cast<std::size_t>(
            std::count_if(outcomes.begin(), outcomes.end(), [&](const auto& o) { return o.type == type; }));
    }

    std::atomic<FakeAudioEngine*> fake{nullptr};
    TestEngine engine;
    ProtocolRackSource source;
    double clock = 0.0;
    std::vector<CommandOutcome> outcomes;
};

AudioDeviceDescription wasapiPair()
{
    AudioDeviceDescription d;
    d.backend = "Windows Audio";
    d.inputDevice = "Mic";
    d.outputDevice = "Speakers";
    d.inputNames = {"In 1", "In 2"};
    d.outputNames = {"Out 1", "Out 2"};
    d.sampleRates = {48000.0};
    d.bufferSizes = {480};
    d.defaultSampleRate = 48000.0;
    d.defaultBufferSize = 480;
    return d;
}
} // namespace

TEST_CASE("ws034b protocol: audio.listDevices llega con entradas y salidas por separado", "[ws034b][protocol]")
{
    Rig r;
    REQUIRE(r.waitFor([&] { return r.source.audioBackends().size() == 2; }));
    const auto& backends = r.source.audioBackends();
    const auto wasapi =
        std::find_if(backends.begin(), backends.end(), [](const auto& b) { return b.backend == "Windows Audio"; });
    const auto asio = std::find_if(backends.begin(), backends.end(), [](const auto& b) { return b.backend == "ASIO"; });
    REQUIRE(wasapi != backends.end());
    REQUIRE(asio != backends.end());
    CHECK(wasapi->separateInputsAndOutputs);
    CHECK(wasapi->inputs == std::vector<std::string>{"Mic"});
    CHECK(wasapi->outputs == std::vector<std::string>{"Speakers"});
    CHECK(wasapi->defaultInput == "Mic");
    CHECK(wasapi->defaultOutput == "Speakers");
    CHECK_FALSE(asio->separateInputsAndOutputs);
    CHECK(asio->defaultInput.empty()); // ASIO no tiene dispositivo del sistema

    // Cada dispositivo trae de que lado sirve, aunque la lista ligera no traiga canales.
    const auto& devices = r.source.audioDevices();
    const auto speakers =
        std::find_if(devices.begin(), devices.end(), [](const auto& d) { return d.name == "Speakers"; });
    REQUIRE(speakers != devices.end());
    CHECK(speakers->isOutput);
    CHECK_FALSE(speakers->isInput);
    const auto volt = std::find_if(devices.begin(), devices.end(), [](const auto& d) { return d.name == "Volt"; });
    REQUIRE(volt != devices.end());
    CHECK(volt->isInput);
    CHECK(volt->isOutput);
}

TEST_CASE("ws034b protocol: elegir un par envia audio.setDevice y el motor sin audio responde un fallo real",
          "[ws034b][protocol]")
{
    Rig r;
    REQUIRE(r.source.selectAudioDevices(wasapiPair()) == CommandResult::Ok);
    REQUIRE(r.waitFor([&] { return r.seen("audio.setDevice") == 1; }));
    const auto* outcome = r.outcomeOf("audio.setDevice");
    REQUIRE(outcome != nullptr);
    // WS-060 (a): el caso "Pendiente de motor" ya no existe. Con el motor sin audio (`--audio=off`) la negativa es un
    // fallo real de dispositivo: Invalid con el texto del motor.
    CHECK(outcome->result == CommandResult::Invalid);
    CHECK(outcome->errorCode == "audio.deviceFailed");
    CHECK_FALSE(outcome->message.empty());
    CHECK(outcome->message.find("Pendiente de motor") == std::string::npos);
    CHECK(r.source.state().io.deviceName.empty()); // nada cambia sin el motor
}

TEST_CASE("ws034b protocol: con SHOW activo no se manda ningun cambio de dispositivo, tasa ni buffer",
          "[ws034b][protocol]")
{
    Rig r;
    REQUIRE(r.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(r.waitFor([&] { return r.source.state().showMode; }));
    CHECK(r.source.selectAudioDevices(wasapiPair()) == CommandResult::Locked);
    AudioDeviceInfo info;
    info.backend = "Windows Audio";
    info.name = "Speakers";
    info.isOutput = true;
    info.sampleRates = {48000.0};
    info.bufferSizes = {480};
    CHECK(r.source.selectAudioDevice(info) == CommandResult::Locked);
    CHECK(r.source.changeDevice("Speakers") == CommandResult::Locked);
    CHECK(r.source.setSampleRate(48000.0) == CommandResult::Locked);
    CHECK(r.source.setBufferSize(480) == CommandResult::Locked);
    std::this_thread::sleep_for(50ms);
    r.waitFor([&] { return false; }, 100ms);
    CHECK(r.seen("audio.setDevice") == 0);
}

TEST_CASE("ws034b protocol: una descripcion con error o sin tasas no llega al motor", "[ws034b][protocol]")
{
    Rig r;
    auto broken = wasapiPair();
    broken.error = "No device is connected to the PC.";
    CHECK(r.source.selectAudioDevices(broken) == CommandResult::Invalid);
    auto noRates = wasapiPair();
    noRates.sampleRates.clear();
    CHECK(r.source.selectAudioDevices(noRates) == CommandResult::Invalid);
    auto nobody = wasapiPair();
    nobody.inputDevice.clear();
    nobody.outputDevice.clear();
    CHECK(r.source.selectAudioDevices(nobody) == CommandResult::Invalid);
    // Un lado solo (sin entrada) es valido: audio.describeDevice lo permite.
    auto outputOnly = wasapiPair();
    outputOnly.inputDevice.clear();
    outputOnly.inputNames.clear();
    CHECK(r.source.selectAudioDevices(outputOnly) == CommandResult::Ok);
    REQUIRE(r.waitFor([&] { return r.seen("audio.setDevice") == 1; }));
}

TEST_CASE("ws034b protocol: tasa y buffer sin dispositivo configurado son invalidos y no se envian",
          "[ws034b][protocol]")
{
    Rig r;
    // El motor aun no tiene dispositivo: la pantalla no ofrece tasas ni buffers y el comando se rechaza en local.
    CHECK(r.source.setSampleRate(48000.0) == CommandResult::Invalid);
    CHECK(r.source.setBufferSize(64) == CommandResult::Invalid);
    r.waitFor([&] { return false; }, 100ms);
    CHECK(r.seen("audio.setDevice") == 0);
}
