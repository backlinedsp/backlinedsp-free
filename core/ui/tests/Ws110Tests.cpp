// WS-110: EngineProcess pasa la llave del motor al hijo por el entorno (BACKLINEDSP_ENGINE_TOKEN), nunca por la línea
// de comandos, y no la deja en el entorno de la app. El hijo es backlinedsp-env-echo, que imprime lo que recibió.
// Nombres de TEST_CASE en ASCII (ctest/Windows).

#include "backlinedsp/ui/EngineProcess.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
constexpr const char* kToken = "00112233445566778899aabbccddeeff";

/// Lanza el eco y espera a que termine; devuelve lo que imprimió.
std::string runEcho(EngineProcess& process, const std::string& token)
{
    std::string error;
    REQUIRE(
        process.launch(juce::File(WS110_ENV_ECHO_EXE), {}, error, token, false)); // WS-198: false = sin relanzamiento
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (process.running() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    // El hilo que lee la salida puede ir un poco por detrás del fin del proceso.
    for (int i = 0; i < 100 && process.recentOutput().find("TOKEN=") == std::string::npos; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    return process.recentOutput();
}
} // namespace

TEST_CASE("Ws110 process: the token reaches the child through the environment, not the command line",
          "[ws110][process]")
{
    EngineProcess process;
    const auto output = runEcho(process, kToken);
    CHECK(output.find(std::string("TOKEN=") + kToken) != std::string::npos);
    const auto args = output.substr(0, output.find('\n'));
    CHECK(args.find(kToken) == std::string::npos);
    CHECK(args.find("[--engine]") != std::string::npos);
    // WS-198 (c1-CA1): el motor recibe el pid de esta interfaz y, con relaunchUi = false, `--ui-relaunch=off`
    CHECK(args.find("[--ui-pid=" + std::to_string(currentProcessId()) + "]") != std::string::npos);
    CHECK(args.find("[--ui-relaunch=off]") != std::string::npos);
    CHECK(juce::SystemStats::getEnvironmentVariable("BACKLINEDSP_ENGINE_TOKEN", {})
              .isEmpty()); // la app no conserva la variable
}

TEST_CASE("Ws110 process: a launch without a token passes none", "[ws110][process]")
{
    EngineProcess process;
    const auto output = runEcho(process, {});
    CHECK(output.find("TOKEN=(ninguno)") != std::string::npos);
}

TEST_CASE("Ws110 process: a relaunch with the same token gives the new child the same key", "[ws110][process]")
{
    EngineProcess process;
    const auto first = runEcho(process, kToken);
    const auto second = runEcho(process, kToken); // launch() sustituye al hijo anterior, como relaunchEngine()
    CHECK(first.find(kToken) != std::string::npos);
    CHECK(second.find(kToken) != std::string::npos);
}
