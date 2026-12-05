// WS-255 (regla del proyecto, 2026-11-24): los tests con plugins reales usan sólo plugins gratuitos.
//
// - [ws255][allowlist]: la lista única de core/tests/support/RealPluginAllowList.h acepta TDR Nova y Valhalla
//   Supermassive y nada más (ni FabFilter, ni los Valhalla de pago, ni UA, ni ningún CLAP). Sin plugins ni ventanas.
// - [ws255][real] (sólo con WS_PLUGIN_TESTS=1): la primera carga de Valhalla Supermassive en esta ronda, mínima y SIN
//   carátula: describeFile + instanciar + preparar + procesar un bloque de ruido sintético (sin dispositivo de audio),
//   comprobando que el proceso no abre ninguna ventana visible (registro, bienvenida, actualización) y que el primer
//   plano no cambia. Nombres de TEST_CASE en ASCII.

#include "../support/RealPluginAllowList.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using namespace backlinedsp::test;

TEST_CASE("ws255 allow list: only TDR Nova and Valhalla Supermassive may be loaded by real plugin tests",
          "[ws255][allowlist]")
{
    using real_plugins::allowed;
    using real_plugins::Format;
    CHECK(allowed("TDR Nova"));
    CHECK(allowed("TDR Nova.vst3"));
    CHECK(allowed("C:/Program Files/Common Files/VST3/TDR Nova.vst3"));
    CHECK(allowed("C:\\Program Files\\Common Files\\VST3\\ValhallaSupermassive.vst3"));
    CHECK(allowed("valhallasupermassive")); // sin distinguir mayúsculas, como el sistema de archivos de Windows
    CHECK(real_plugins::allowedVst3() == std::vector<std::string>{"TDR Nova", "ValhallaSupermassive"});

    // Los de pago o en trial instalados en el portátil (WS-255): ninguno.
    for (const char* paid : {"FabFilter Pro-Q 4", "FabFilter Pro-C 3", "FabFilter Micro", "FabFilter Saturn 2",
                             "ValhallaDelay", "ValhallaPlate", "ValhallaVintageVerb", "ValhallaFutureVerb",
                             "uaudio_enigmatic_amp", "uaudio_topline_vocal_tune", "uaudio_little_labs_vog",
                             "Auburn Sounds Graillon 3", "Auburn Sounds Renegate-64", "Cymatics Deja Vu",
                             "T-De-Esser 2", "NeuralAmpModeler", "TDR Nova 2", "ValhallaSupermassive Pro"})
    {
        INFO(paid);
        CHECK_FALSE(allowed(paid));
        CHECK(real_plugins::rejection(paid).find("WS-255") != std::string::npos);
    }
    // CLAP: ninguno (los instalados son FabFilter y Auburn Sounds); ni siquiera los nombres de los VST3 permitidos.
    CHECK_FALSE(allowed("FabFilter Pro-Q 4.clap", Format::Clap));
    CHECK_FALSE(allowed("Auburn Sounds Graillon 3", Format::Clap));
    CHECK_FALSE(allowed("TDR Nova", Format::Clap));

    std::vector<std::string> rejected;
    const auto kept = real_plugins::onlyAllowed(
        {"TDR Nova", "FabFilter Pro-Q 4", "ValhallaSupermassive", "ValhallaPlate"}, Format::Vst3, &rejected);
    CHECK(kept == std::vector<std::string>{"TDR Nova", "ValhallaSupermassive"});
    CHECK(rejected == std::vector<std::string>{"FabFilter Pro-Q 4", "ValhallaPlate"});
}

#if defined(_WIN32)

#include "audio/JuceRuntime.h"
#include "backlinedsp/audio/AudioBlock.h"
#include "plugins/JucePluginFormats.h"
#include "protocol/Env.h"

#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace
{
/// Ventanas de nivel superior VISIBLES de este proceso (un diálogo de registro o de bienvenida lo sería).
int visibleTopLevelWindowsOfThisProcess()
{
    int count = 0;
    EnumWindows(
        [](HWND window, LPARAM parameter) -> BOOL
        {
            DWORD pid = 0;
            GetWindowThreadProcessId(window, &pid);
            if (pid == GetCurrentProcessId() && IsWindowVisible(window))
                ++*reinterpret_cast<int*>(parameter);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&count));
    return count;
}

double msSince(std::chrono::steady_clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}
} // namespace

TEST_CASE("ws255 real: Supermassive loads and processes one block without opening any window", "[ws255][real]")
{
    if (backlinedsp::getEnv("WS_PLUGIN_TESTS") != "1")
        SKIP("WS_PLUGIN_TESTS != 1: tests con plugins reales desactivados");
    namespace fs = std::filesystem;
    const auto name = std::string(real_plugins::kSupermassive);
    REQUIRE(real_plugins::allowed(name));
    const auto dirText = backlinedsp::getEnv("WS_PLUGIN_TESTS_VST3_DIR");
    const fs::path dir = dirText.empty() ? fs::path("C:/Program Files/Common Files/VST3")
                                         : fs::path(std::u8string(dirText.begin(), dirText.end()));
    const auto file = dir / (name + ".vst3");
    if (!fs::exists(file))
        SKIP("no está instalado: " << file.string());

    backlinedsp::audio_detail::ScopedJuceRuntime runtime;
    const auto log = [](const std::string& line) { std::cout << "[ws255] " << line << std::endl; };
    const HWND foregroundBefore = GetForegroundWindow();
    const int windowsBefore = visibleTopLevelWindowsOfThisProcess();

    auto format = backlinedsp::plugins_detail::createJuceVst3Format();
    REQUIRE(format != nullptr);
    auto start = std::chrono::steady_clock::now();
    const auto descriptions = format->describeFile(file);
    const double describeMs = msSince(start);
    REQUIRE_FALSE(descriptions.empty());
    const auto& description = descriptions.front();
    log("describeFile " + std::to_string(describeMs) + " ms: " + description.ref.name + " | " + description.ref.vendor +
        " | v" + description.ref.version + " | uid " + description.ref.uid + " | entradas " +
        std::to_string(description.numInputs) + ", salidas " + std::to_string(description.numOutputs) + ", sidechain " +
        std::to_string(description.sidechainChannels));

    std::unique_ptr<backlinedsp::PluginInstance> instance;
    std::string error;
    start = std::chrono::steady_clock::now();
    format->instantiate(description, backlinedsp::ProcessSetup{48000.0, 64, 2},
                        [&](std::unique_ptr<backlinedsp::PluginInstance> created, std::string e)
                        {
                            instance = std::move(created);
                            error = std::move(e);
                        });
    const double instantiateMs = msSince(start);
    INFO("error al instanciar: " << error);
    REQUIRE(instance != nullptr);
    REQUIRE(instance->prepare(backlinedsp::ProcessSetup{48000.0, 64, 2, description.sidechainChannels}));
    log("instanciado y preparado en " + std::to_string(instantiateMs) +
        " ms (48 kHz, 64 muestras, estéreo); latencia " + std::to_string(instance->latencySamples()) +
        "; editor propio " + (instance->hasEditor() ? "si" : "no") + " (NO se abre)");

    // Un bloque de ruido sintético (sin dispositivo de audio), en este hilo: sólo comprueba que procesa y no explota.
    std::array<float, 64> left{};
    std::array<float, 64> right{};
    std::uint32_t seed = 0x2545F491u;
    for (std::size_t i = 0; i < left.size(); ++i)
    {
        seed = seed * 1664525u + 1013904223u;
        left[i] = right[i] = 0.1f * (static_cast<float>(seed >> 8) / 16777216.0f - 0.5f);
    }
    std::array<float*, 2> lanes{left.data(), right.data()};
    backlinedsp::AudioBlock block{lanes.data(), 2, 64};
    instance->process(block, {});
    bool finite = true;
    for (std::size_t i = 0; i < left.size(); ++i)
        finite = finite && std::isfinite(left[i]) && std::isfinite(right[i]);
    CHECK(finite);
    const auto state = instance->getState();
    REQUIRE(state.has_value());
    log("un bloque procesado (muestras finitas: " + std::string(finite ? "si" : "no") + "); getState " +
        std::to_string(state->data.size()) + " bytes (" + state->codec + ")");

    runtime.runFor(2000); // deja que aparezca cualquier ventana o diálogo asíncrono del plugin
    const int windowsAfter = visibleTopLevelWindowsOfThisProcess();
    const HWND foregroundAfter = GetForegroundWindow();
    log("ventanas visibles de este proceso: antes " + std::to_string(windowsBefore) + ", despues " +
        std::to_string(windowsAfter) + "; primer plano " +
        (foregroundAfter == foregroundBefore ? "sin cambios" : "CAMBIO"));
    CHECK(windowsAfter == windowsBefore);
    CHECK(foregroundAfter == foregroundBefore);

    instance->release();
    instance.reset();
    runtime.runFor(200);
}
#endif
