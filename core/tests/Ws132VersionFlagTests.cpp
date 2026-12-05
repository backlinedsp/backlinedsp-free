// WS-132 CA2: `backlinedsp-free --version` y `--help` imprimen en la salida estándar y terminan con 0 sin abrir la GUI
// ni lanzar el motor hijo. Ejecuta el binario real (WS_SCAN_WORKER_APP = backlinedsp-free); sin ventanas.

#include <juce_core/juce_core.h>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>

namespace
{
struct RunResult
{
    bool started = false;
    bool finished = false;
    int exitCode = -1;
    std::string output;
};

RunResult runFree(const char* flag)
{
    RunResult result;
    juce::ChildProcess child;
    // Sin ventanas ni dispositivos: el binario debe salir antes de crear la app JUCE. Tope de 20 s; si no, se mata.
    result.started = child.start(juce::StringArray{WS_SCAN_WORKER_APP, flag});
    if (!result.started)
        return result;
    result.output = child.readAllProcessOutput().toStdString();
    result.finished = child.waitForProcessToFinish(20000);
    if (!result.finished)
        child.kill();
    result.exitCode = static_cast<int>(child.getExitCode());
    return result;
}
} // namespace

TEST_CASE("ws132 version imprime la version y sale con 0", "[ws132][version]")
{
    INFO("hace falta backlinedsp-free compilado con este arbol (tools/build.sh sin --target): " << WS_SCAN_WORKER_APP);
    REQUIRE(std::filesystem::exists(std::filesystem::path(WS_SCAN_WORKER_APP)));

    const auto r = runFree("--version");
    REQUIRE(r.started);
    REQUIRE(r.finished);
    CHECK(r.exitCode == 0);
    INFO("salida: " << r.output);
    CHECK(r.output.rfind("BacklineDSP Free ", 0) == 0);
    CHECK(r.output.find(BACKLINEDSP_VERSION_STRING) != std::string::npos);
    CHECK(r.output.find('(') != std::string::npos); // (commit)
}

TEST_CASE("ws132 help imprime el uso y sale con 0", "[ws132][version]")
{
    REQUIRE(std::filesystem::exists(std::filesystem::path(WS_SCAN_WORKER_APP)));

    const auto r = runFree("--help");
    REQUIRE(r.started);
    REQUIRE(r.finished);
    CHECK(r.exitCode == 0);
    INFO("salida: " << r.output);
    CHECK(r.output.find("Uso: backlinedsp-free") != std::string::npos);
    CHECK(r.output.find("--version") != std::string::npos);
}
