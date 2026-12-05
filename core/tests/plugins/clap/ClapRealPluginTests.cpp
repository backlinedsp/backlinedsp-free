// WS-014 (a) CA3 y (b) CB3: plugins CLAP reales de la máquina. Sólo corren con WS_PLUGIN_TESTS=1 (si no, SKIP) y no
// abren ningún dispositivo de audio (buffers sintéticos). Sólo el test de editores abre ventanas: cada apertura pasa
// antes por la guarda de pid en primer plano e inactividad (WindowTestGate.h; si no, SKIP con el motivo), sin pedir el
// primer plano y sin entrada simulada (regla del proyecto).
//
// Variables de entorno:
//   WS_PLUGIN_TESTS=1             los activa
//   WS_PLUGIN_TESTS_CLAP_DIR      carpeta de los .clap (por defecto C:/Program Files/Common Files/CLAP)
//   WS_PLUGIN_TESTS_SECONDS=10    segundos de ruido por plugin
//   WS_PLUGIN_TESTS_CLAP          lista separada por ';' de archivos sin extensión (por defecto, los CLAP permitidos)
//   WS_PLUGIN_TESTS_CLAP_EDITORS  lista separada por ';' de plugins cuyo editor se abre (por defecto, los permitidos)
//   WS_PLUGIN_TESTS_OUT           carpeta de las capturas PNG del editor (sólo si el primer plano es de este proceso o
//                                 de un anfitrión de agentes; si no, no se captura)
//   WS_PLUGIN_TESTS_VST3_DIR      carpeta de los .vst3 para la comparación (por defecto C:/Program Files/Common
//   Files/VST3):
//                                 si el mismo plugin existe en VST3, se procesa el mismo ruido con el host JUCE de
//                                 WS-012 y se anota su nivel de salida (diagnóstico: distingue el host CLAP del propio
//                                 plugin)
//
// Las líneas que empiezan por "[06]" son las mediciones que se copian a las medidas de WS-014.
//
// WS-255 (regla del proyecto, 2026-11-24): sólo plugins gratuitos, los de core/tests/support/RealPluginAllowList.h. Los
// CLAP instalados en el portátil Windows son de FabFilter y Auburn Sounds (Graillon 3, Micro, Pro-Q 4, Pro-C 3,
// Renegate: prohibidos) y la lista no tiene ningún CLAP, así que estos dos casos hacen SKIP en Windows: el host CLAP
// con plugins reales de terceros deja de cubrirse aquí (lo cubren `ws-test.clap`, nuestro CLAP de prueba, en [clap], y
// la ronda de macOS). Lo que llegue por las variables de entorno y no esté en la lista se omite.

#include "../../support/RealPluginAllowList.h" // WS-255
#include "../AllocationCounter.h"
#include "WindowTestGate.h"

#include "audio/JuceRuntime.h"
#include "plugins/JucePluginEditorHost.h"
#include "plugins/JucePluginFormats.h"
#include "plugins/clap/ClapLibrary.h"
#include "plugins/clap/ClapPluginFormat.h"
#include "plugins/clap/ClapPluginInstance.h"
#include "protocol/Env.h"

#include <juce_graphics/juce_graphics.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

// Después de windows.h (depende de sus tipos): bloque aparte para que clang-format no lo reordene.
#include <dwmapi.h>
#include <psapi.h>
#pragma comment(lib, "dwmapi.lib")
#endif

using namespace backlinedsp;
using namespace backlinedsp::plugins_detail;
using backlinedsp::audio_detail::ScopedJuceRuntime;
using backlinedsp::test::ScopedAllocationCounter;

namespace
{
namespace fs = std::filesystem;

fs::path pathFromUtf8(const std::string& text)
{
    return fs::path(std::u8string(text.begin(), text.end()));
}

std::string envOr(const char* name, const std::string& fallback)
{
    const auto value = getEnv(name);
    return value.empty() ? fallback : value;
}

fs::path clapDir()
{
    return pathFromUtf8(envOr("WS_PLUGIN_TESTS_CLAP_DIR", "C:/Program Files/Common Files/CLAP"));
}

fs::path vst3Dir()
{
    return pathFromUtf8(envOr("WS_PLUGIN_TESTS_VST3_DIR", "C:/Program Files/Common Files/VST3"));
}

double msSince(std::chrono::steady_clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

std::string fixed(double value, int decimals = 1)
{
    std::ostringstream text;
    text << std::fixed << std::setprecision(decimals) << value;
    return text.str();
}

void report(const std::string& line)
{
    std::cout << "[06] " << line << std::endl;
}

std::string memoryText()
{
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                             sizeof(counters)))
        return "working_set=" + fixed(static_cast<double>(counters.WorkingSetSize) / 1048576.0) +
               " MB private=" + fixed(static_cast<double>(counters.PrivateUsage) / 1048576.0) + " MB";
#endif
    return "n/d";
}

/// Ruido blanco a -18 dBFS de pico (xorshift64: sin asignar ni llamar al sistema).
struct NoiseGenerator
{
    std::uint64_t state = 0x9E3779B97F4A7C15ull;
    float gain = 0.125f;

    void fill(float* data, int samples) noexcept
    {
        for (int i = 0; i < samples; ++i)
        {
            state ^= state << 13;
            state ^= state >> 7;
            state ^= state << 17;
            const float unit = static_cast<float>(state >> 40) / 16777216.0f;
            data[i] = gain * (2.0f * unit - 1.0f);
        }
    }
};

struct ProcessStats
{
    int blocks = 0;
    double averageUs = 0.0;
    double maxUs = 0.0;
    std::uint64_t allocations = 0;
    double inRmsDb = -200.0;
    double outRmsDb = -200.0;
    bool finite = true;
};

double toDb(double rms)
{
    return rms > 0.0 ? 20.0 * std::log10(rms) : -200.0;
}

/// `seconds` de ruido en bloques de 64 en un hilo aparte (hace de audio), contando asignaciones sólo en process().
ProcessStats processNoise(PluginInstance& instance, double seconds, int keyLanes)
{
    ProcessStats stats;
    std::thread audio(
        [&]
        {
            constexpr int kBlock = 64;
            const int lanes = 2 + std::clamp(keyLanes, 0, 2);
            std::vector<std::vector<float>> data(static_cast<std::size_t>(lanes),
                                                 std::vector<float>(static_cast<std::size_t>(kBlock)));
            std::array<float*, 4> pointers{};
            for (std::size_t lane = 0; lane < data.size(); ++lane)
                pointers[lane] = data[lane].data();
            AudioBlock block{pointers.data(), lanes, kBlock};
            NoiseGenerator noise;
            NoiseGenerator keyNoise{0xD1B54A32D192ED03ull, 0.03125f};
            const int total = static_cast<int>(seconds * 48000.0 / kBlock);
            double sumIn = 0.0, sumOut = 0.0, totalUs = 0.0;
            std::uint64_t countIn = 0, countOut = 0, allocations = 0;
            for (int b = 0; b < total; ++b)
            {
                noise.fill(data[0].data(), kBlock);
                noise.fill(data[1].data(), kBlock);
                for (int lane = 2; lane < lanes; ++lane)
                    keyNoise.fill(data[static_cast<std::size_t>(lane)].data(), kBlock);
                for (const float sample : data[0])
                    sumIn += static_cast<double>(sample) * sample;
                countIn += kBlock;
                const auto start = std::chrono::steady_clock::now();
                {
                    ScopedAllocationCounter counter;
                    instance.process(block, {});
                    allocations += counter.allocations() + counter.deallocations();
                }
                const double us =
                    std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
                totalUs += us;
                stats.maxUs = std::max(stats.maxUs, us);
                if (b > total / 2)
                    for (int i = 0; i < kBlock; ++i)
                    {
                        const double l = data[0][static_cast<std::size_t>(i)];
                        const double r = data[1][static_cast<std::size_t>(i)];
                        if (!std::isfinite(l) || !std::isfinite(r))
                            stats.finite = false;
                        sumOut += l * l + r * r;
                        countOut += 2;
                    }
            }
            stats.blocks = total;
            stats.averageUs = total > 0 ? totalUs / total : 0.0;
            stats.allocations = allocations;
            stats.inRmsDb = toDb(countIn > 0 ? std::sqrt(sumIn / static_cast<double>(countIn)) : 0.0);
            stats.outRmsDb = toDb(countOut > 0 ? std::sqrt(sumOut / static_cast<double>(countOut)) : 0.0);
        });
    audio.join();
    return stats;
}

std::optional<ParamIndex> firstEditableParameter(const ParameterModel& model)
{
    for (std::uint32_t i = 0; i < model.size(); ++i)
    {
        const auto& info = model.info(ParamIndex{i});
        if (hasFlag(info.flags, ParamFlags::Automatable) && !hasFlag(info.flags, ParamFlags::ReadOnly) &&
            !hasFlag(info.flags, ParamFlags::Bypass) && !hasFlag(info.flags, ParamFlags::Hidden))
            return ParamIndex{i};
    }
    return std::nullopt;
}

/// Diagnóstico: el mismo plugin en VST3 con el host JUCE de WS-012 y el mismo ruido. Sólo informa.
void compareWithVst3(const std::string& fileName, double seconds, double clapOutDb)
{
    if (!backlinedsp::test::real_plugins::allowed(fileName)) // WS-255: sólo plugins gratuitos
    {
        report(fileName + " | comparacion VST3: " + backlinedsp::test::real_plugins::rejection(fileName));
        return;
    }
    const auto path = vst3Dir() / pathFromUtf8(fileName + ".vst3");
    if (!fs::exists(path))
    {
        report(fileName + " | comparacion VST3: no existe " + path.string());
        return;
    }
    auto format = createJuceVst3Format();
    if (format == nullptr)
        return;
    const auto descriptions = format->describeFile(path);
    if (descriptions.empty())
    {
        report(fileName + " | comparacion VST3: describeFile sin clases");
        return;
    }
    std::unique_ptr<PluginInstance> vst3;
    format->instantiate(descriptions.front(), ProcessSetup{48000.0, 64, 2},
                        [&](std::unique_ptr<PluginInstance> instance, std::string) { vst3 = std::move(instance); });
    const int keyLanes = descriptions.front().sidechainChannels;
    if (vst3 == nullptr || !vst3->prepare(ProcessSetup{48000.0, 64, 2, keyLanes}))
    {
        report(fileName + " | comparacion VST3: no carga o no se prepara");
        return;
    }
    const auto stats = processNoise(*vst3, seconds, keyLanes);
    report(fileName + " | comparacion VST3 (host JUCE, mismo ruido " + fixed(seconds, 0) +
           " s): out=" + fixed(stats.outRmsDb) + " dBFS RMS frente a CLAP out=" + fixed(clapOutDb) +
           " dBFS | avg=" + fixed(stats.averageUs) + " us | latency=" + std::to_string(vst3->latencySamples()));
    vst3->release();
}

void loadProcessAndRoundTrip(ScopedJuceRuntime& runtime, const std::string& fileName)
{
    INFO("plugin " << fileName);
    if (!backlinedsp::test::real_plugins::allowed(fileName, backlinedsp::test::real_plugins::Format::Clap)) // WS-255
        SKIP(backlinedsp::test::real_plugins::rejection(fileName));
    const double seconds = std::stod(envOr("WS_PLUGIN_TESTS_SECONDS", "10"));
    const auto path = clapDir() / pathFromUtf8(fileName + ".clap");
    if (!fs::exists(path))
    {
        report(fileName + " | no existe " + path.string() + ": se omite");
        return;
    }
    const auto memoryBefore = memoryText();

    // describeFile tal como lo hace el escáner (sin activar) y, aparte, la sonda de latencia.
    auto start = std::chrono::steady_clock::now();
    auto format = createClapFormat();
    const auto descriptions = format->describeFile(path);
    const double describeMs = msSince(start);
    REQUIRE_FALSE(descriptions.empty());
    start = std::chrono::steady_clock::now();
    const auto probed = describeClapFile(path, true);
    const double probeMs = msSince(start);
    const auto& description = descriptions.front();
    const auto probedLatency = !probed.empty() && probed.front().latencySamples ? *probed.front().latencySamples : -1;

    std::unique_ptr<PluginInstance> created;
    std::string error;
    start = std::chrono::steady_clock::now();
    format->instantiate(description, ProcessSetup{48000.0, 64, 2},
                        [&](std::unique_ptr<PluginInstance> instance, std::string message)
                        {
                            created = std::move(instance);
                            error = std::move(message);
                        });
    const double instantiateMs = msSince(start);
    INFO(error);
    REQUIRE(created != nullptr);
    auto* clap = asClapPluginInstance(created.get());
    REQUIRE(clap != nullptr);
    auto& params = created->parameters();

    const int keyLanes = description.sidechainChannels; // ADR-0006 §3: con bus de sidechain se prepara siempre con él
    start = std::chrono::steady_clock::now();
    REQUIRE(created->prepare(ProcessSetup{48000.0, 64, 2, keyLanes}));
    const double prepareMs = msSince(start);
    runtime.runFor(50);
    report(fileName + " | uid=" + description.ref.uid + " | name=" + description.ref.name + " | vendor=" +
           description.ref.vendor + " | version=" + description.ref.version + " | category=" + description.category +
           " | path=" + description.ref.path + " | clases en el archivo=" + std::to_string(descriptions.size()));
    report(fileName + " | describeFile=" + fixed(describeMs) + " ms | describe+sonda de latencia=" + fixed(probeMs) +
           " ms (latencia sonda=" + std::to_string(probedLatency) + ") | instantiate=" + fixed(instantiateMs) +
           " ms | prepare+warmup=" + fixed(prepareMs) + " ms | latency=" + std::to_string(created->latencySamples()) +
           " | tail=" + fixed(clap->tailSeconds(), 2) + " s | params=" + std::to_string(params.size()) +
           " | in=" + std::to_string(description.numInputs) + " out=" + std::to_string(description.numOutputs) +
           " sidechain=" + std::to_string(keyLanes) + " | editor=" + (created->hasEditor() ? "si" : "no") +
           " | notas=" + (clap->acceptsNotes() ? "si" : "no"));

    const auto stats = processNoise(*created, seconds, keyLanes);
    report(fileName + " | process " + fixed(seconds, 0) + " s ruido (48 kHz, bloques de 64, hilo aparte" +
           (keyLanes > 0 ? ", key de sidechain con ruido" : "") + "): blocks=" + std::to_string(stats.blocks) +
           " avg=" + fixed(stats.averageUs) + " us max=" + fixed(stats.maxUs) +
           " us (periodo 1333 us) | allocs_en_process=" + std::to_string(stats.allocations) +
           " | in=" + fixed(stats.inRmsDb) + " dBFS out=" + fixed(stats.outRmsDb) +
           " dBFS RMS | finite=" + (stats.finite ? "si" : "no"));
    CHECK(stats.allocations == 0);
    CHECK(stats.finite);

    // Estado: guardar, mover un parámetro, restaurar y comprobar que vuelve.
    const auto editable = firstEditableParameter(params);
    REQUIRE(editable.has_value());
    const float original = params.value(*editable);
    start = std::chrono::steady_clock::now();
    const auto saved = created->getState();
    const double getStateMs = msSince(start);
    REQUIRE(saved.has_value());
    params.setValue(*editable, original > 0.5f ? 0.1f : 0.9f, ChangeSource::Client);
    processNoise(*created, 0.1, keyLanes); // entrega el valor en process()
    runtime.runFor(50);
    const float moved = params.value(*editable);
    const auto changedState = created->getState();
    start = std::chrono::steady_clock::now();
    REQUIRE(created->setState(*saved));
    const double setStateMs = msSince(start);
    runtime.runFor(100);
    processNoise(*created, 0.1, keyLanes);
    runtime.runFor(50);
    const float restored = params.value(*editable);
    const auto again = created->getState();
    REQUIRE(again.has_value());
    const auto name = params.info(*editable).name;
    const std::string blobAfterMove = changedState && changedState->data != saved->data ? "distinto" : "igual";
    std::string blobAfterRestore = "identico";
    if (again->data != saved->data)
        blobAfterRestore = "distinto, " + std::to_string(again->data.size()) + " bytes";
    report(fileName + " | estado " + std::to_string(saved->data.size()) + " bytes (" + saved->codec +
           ") getState=" + fixed(getStateMs, 2) + " ms setState=" + fixed(setStateMs, 2) + " ms | param '" + name +
           "' " + fixed(original, 4) + " -> " + fixed(moved, 4) + " -> restaurado " + fixed(restored, 4) +
           " | blob tras mover: " + blobAfterMove + " | blob tras restaurar: " + blobAfterRestore);
    CHECK(std::abs(restored - original) < 1e-3f);
    CHECK(std::abs(moved - original) > 0.05f);

    clap->dispatchPendingEvents();
    const auto logs = clap->takeLogMessages();
    report(fileName + " | log del plugin: " + std::to_string(logs.size()) + " mensajes (descartados " +
           std::to_string(clap->droppedLogMessages()) + ") | reinicios=" + std::to_string(clap->restartCount()) +
           " | process_error=" + std::to_string(clap->processErrorCount()) + " | start_processing_fallido=" +
           (clap->startProcessingFailed() ? "si" : "no") + " | mark_dirty=" + std::to_string(clap->dirtyMarks()));
    for (std::size_t i = 0; i < std::min<std::size_t>(logs.size(), 5); ++i)
        report(fileName + " |   log[" + std::to_string(logs[i].severity) + "] " + logs[i].text);

    created->release();
    start = std::chrono::steady_clock::now();
    created.reset();
    const double unloadMs = msSince(start);
    runtime.runFor(100);
    report(fileName + " | release+descarga=" + fixed(unloadMs) + " ms | binarios CLAP cargados tras descargar=" +
           std::to_string(ClapLibrary::openCount()) + " | RAM antes " + memoryBefore + " | despues " + memoryText());
    CHECK(ClapLibrary::openCount() == 0);
    compareWithVst3(fileName, seconds > 2.0 ? 2.0 : seconds, stats.outRmsDb); // después de medir la descarga y la RAM
}

std::vector<std::string> splitList(const std::string& list)
{
    std::vector<std::string> items;
    for (std::size_t start = 0; start <= list.size();)
    {
        const auto end = list.find(';', start);
        const auto piece = list.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (!piece.empty())
            items.push_back(piece);
        if (end == std::string::npos)
            break;
        start = end + 1;
    }
    return items;
}

/// Captura una ventana a PNG con PrintWindow(PW_RENDERFULLCONTENT): no la trae al frente (como en WS-012).
bool captureWindowToPng(void* nativeHandle, const fs::path& file)
{
#if defined(_WIN32)
    auto* window = static_cast<HWND>(nativeHandle);
    RECT frame{};
    if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame))))
        GetWindowRect(window, &frame);
    RECT full{};
    GetWindowRect(window, &full);
    const int width = full.right - full.left;
    const int height = full.bottom - full.top;
    if (width <= 0 || height <= 0)
        return false;
    HDC screen = GetDC(nullptr);
    HDC memoryDc = CreateCompatibleDC(screen);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    auto* previous = SelectObject(memoryDc, bitmap);
    const bool printed = PrintWindow(window, memoryDc, 2 /* PW_RENDERFULLCONTENT */) != 0;
    const int cropX = std::max(0, static_cast<int>(frame.left - full.left));
    const int cropY = std::max(0, static_cast<int>(frame.top - full.top));
    const int cropW = std::min(width - cropX, static_cast<int>(frame.right - frame.left));
    const int cropH = std::min(height - cropY, static_cast<int>(frame.bottom - frame.top));
    juce::Image image(juce::Image::ARGB, std::max(1, cropW), std::max(1, cropH), false);
    {
        juce::Image::BitmapData data(image, juce::Image::BitmapData::writeOnly);
        const auto* source = static_cast<const std::uint8_t*>(bits);
        for (int y = 0; y < cropH; ++y)
            for (int x = 0; x < cropW; ++x)
            {
                const auto* pixel = source + (static_cast<std::size_t>(y + cropY) * width + (x + cropX)) * 4;
                data.setPixelColour(x, y, juce::Colour(pixel[2], pixel[1], pixel[0], static_cast<std::uint8_t>(255)));
            }
    }
    SelectObject(memoryDc, previous);
    DeleteObject(bitmap);
    DeleteDC(memoryDc);
    ReleaseDC(nullptr, screen);
    if (!printed)
        return false;
    const juce::File output(juce::String(file.wstring().c_str()));
    output.deleteFile();
    juce::FileOutputStream stream(output);
    juce::PNGImageFormat png;
    return stream.openedOk() && png.writeImageToStream(image, stream);
#else
    (void)nativeHandle;
    (void)file;
    return false;
#endif
}

/// Captura si el primer plano es nuestro (este proceso o un anfitrión de agentes) y hay carpeta de salida.
std::string captureIfAllowed(void* handle, const std::string& outDir, const std::string& name)
{
    if (outDir.empty())
        return "sin captura (WS_PLUGIN_TESTS_OUT vacio)";
    if (const auto app = test::foregroundUserApp(); !app.empty())
        return "sin captura: " + app;
    const auto png = pathFromUtf8(outDir) / pathFromUtf8(name);
    return captureWindowToPng(handle, png) ? "captura " + png.filename().string() : "captura FALLIDA";
}

std::string slugOf(std::string text)
{
    std::replace(text.begin(), text.end(), ' ', '-');
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

/// Abre, captura, redimensiona, oculta, muestra y cierra el editor de un CLAP real (WS-014 b CB3).
void exerciseEditor(ScopedJuceRuntime& runtime, const std::string& fileName, const std::string& outDir)
{
    INFO("editor " << fileName);
    if (!backlinedsp::test::real_plugins::allowed(fileName, backlinedsp::test::real_plugins::Format::Clap)) // WS-255
        SKIP(backlinedsp::test::real_plugins::rejection(fileName));
    const auto path = clapDir() / pathFromUtf8(fileName + ".clap");
    if (!fs::exists(path))
    {
        report(fileName + " | editor: no existe " + path.string() + ": se omite");
        return;
    }
    auto format = createClapFormat();
    const auto descriptions = format->describeFile(path);
    REQUIRE_FALSE(descriptions.empty());
    const auto& description = descriptions.front();
    std::unique_ptr<PluginInstance> created;
    format->instantiate(description, ProcessSetup{48000.0, 64, 2},
                        [&](std::unique_ptr<PluginInstance> instance, std::string) { created = std::move(instance); });
    REQUIRE(created != nullptr);
    REQUIRE(created->prepare(ProcessSetup{48000.0, 64, 2, description.sidechainChannels}));
    REQUIRE(created->hasEditor());
    auto* clap = asClapPluginInstance(created.get());
    REQUIRE(clap != nullptr);

    JucePluginEditorHost host([&](PluginId id) { return id == PluginId{1} ? created.get() : nullptr; });
    runtime.runFor(300);
    const auto before = memoryText();
    const auto foregroundBefore = test::foregroundPid();
    if (const auto blocker = test::windowTestBlocker(); !blocker.empty())
    {
        report(fileName + " | editor CB3 pendiente: no se abre, " + blocker);
        created->release();
        created.reset();
        SKIP("CB3 pendiente: " << blocker);
    }
    report(fileName + " | editor: antes de abrir, primer plano " + test::processExeName(foregroundBefore) + " (pid " +
           std::to_string(foregroundBefore) + "), usuario inactivo " + fixed(test::userIdleSeconds()) + " s | RAM " +
           before);

    auto start = std::chrono::steady_clock::now();
    const auto opened = host.open(PluginId{1}, EditorPlacement{60, 60, 0, 0, 0, false}, EditorFocus{false, 0});
    const double openMs = msSince(start);
    REQUIRE(opened.ok);
    auto* handle = host.nativeWindowHandle(PluginId{1});
    REQUIRE(handle != nullptr);
    runtime.runFor(1500); // primer pintado
    const auto withEditor = memoryText();
    const auto foregroundAfter = test::foregroundPid();
    const auto info = host.surfaceInfo(PluginId{1});
    REQUIRE(info.has_value());
    const auto slug = slugOf(fileName);
    const auto capture1 = captureIfAllowed(handle, outDir, "05-editor-" + slug + "-b.png");
    report(fileName + " | editor: open=" + fixed(openMs) + " ms (foreground=" + (opened.foreground ? "si" : "no") +
           ") | api=" + info->api + (info->floating ? " flotante" : " incrustada") +
           " preferida=" + (info->preferredApi.empty() ? std::string("-") : info->preferredApi) +
           (info->preferredFloating ? " flotante" : "") + " | escala=" + fixed(info->scale, 2) + " | editor " +
           std::to_string(info->contentWidth) + "x" + std::to_string(info->contentHeight) +
           " px logicos | redimensionable=" + (info->resizable ? "si" : "no") + " | " + capture1);

    // Redimensionado pedido por el host (WS-032 lo usará para pantalla completa).
    std::string resizeText = "no redimensionable: sin probar";
    if (info->resizable)
    {
        const int targetWidth = info->contentWidth * 6 / 5;
        const int targetHeight = info->contentHeight * 6 / 5;
        start = std::chrono::steady_clock::now();
        const auto resized = host.resize(PluginId{1}, targetWidth, targetHeight);
        const double resizeMs = msSince(start);
        runtime.runFor(800);
        const auto after = host.surfaceInfo(PluginId{1});
        resizeText = "resize a " + std::to_string(targetWidth) + "x" + std::to_string(targetHeight) +
                     ": ok=" + (resized.ok ? std::string("si") : std::string("no")) + " -> " +
                     std::to_string(resized.width) + "x" + std::to_string(resized.height) + " (ventana " +
                     std::to_string(after ? after->contentWidth : 0) + "x" +
                     std::to_string(after ? after->contentHeight : 0) + ") en " + fixed(resizeMs) + " ms | " +
                     captureIfAllowed(handle, outDir, "05-editor-" + slug + "-resize-b.png");
        CHECK(resized.ok);
        // Se deja el tamaño con el que se abrió: FabFilter guarda el último tamaño del editor en la configuración del
        // usuario (HKCU\Software\FabFilter\<plugin>\InterfaceWidth/Height, medido en WS-014 b).
        const auto restored = host.resize(PluginId{1}, info->contentWidth, info->contentHeight);
        runtime.runFor(300);
        resizeText += " | restaurado a " + std::to_string(restored.width) + "x" + std::to_string(restored.height);
        CHECK(restored.ok);
    }
    report(fileName + " | editor: " + resizeText);

    host.hide(PluginId{1});
    runtime.runFor(500);
    const auto hidden = memoryText();
    CHECK(host.visibility(PluginId{1}) == EditorVisibility::Hidden);
    std::string showText = "mostrar omitido";
    if (const auto blocker = test::windowTestBlocker(); blocker.empty())
    {
        start = std::chrono::steady_clock::now();
        const auto shown = host.show(PluginId{1}, EditorFocus{false, 0});
        const double showMs = msSince(start);
        runtime.runFor(800);
        CHECK(shown.ok);
        CHECK_FALSE(shown.foreground);
        showText = "show=" + fixed(showMs) + " ms (foreground=" + (shown.foreground ? "si" : "no") + ")";
    }
    else
    {
        showText = "mostrar omitido: " + blocker;
    }

    start = std::chrono::steady_clock::now();
    host.close(PluginId{1});
    const double closeMs = msSince(start);
    runtime.runFor(1500);
    const auto closed = memoryText();
    CHECK(host.visibility(PluginId{1}) == EditorVisibility::Closed);
#if defined(_WIN32)
    CHECK(IsWindow(static_cast<HWND>(handle)) == FALSE);
#endif
    CHECK(clap->guiClient() == nullptr);
    report(fileName + " | editor: " + showText + " | close=" + fixed(closeMs) +
           " ms | refusedActivations=" + std::to_string(host.refusedActivations(PluginId{1})));
    report(fileName + " | editor RAM: antes " + before + " | abierto " + withEditor + " | oculto " + hidden +
           " | cerrado " + closed);
    report(fileName + " | editor primer plano: pid antes=" + std::to_string(foregroundBefore) + " tras abrir=" +
           std::to_string(foregroundAfter) + " (este proceso=" + std::to_string(test::thisPid()) + ")");
    CHECK_FALSE(opened.foreground);
    if (foregroundBefore != 0 && foregroundBefore != test::thisPid())
        CHECK(foregroundAfter != test::thisPid());

    // Segundo ciclo abrir/cerrar (no debe acumular) y RAM tras descargar el plugin: separa caché del plugin de fuga.
    std::string secondCycle = "2o ciclo omitido";
    if (const auto blocker = test::windowTestBlocker(); blocker.empty())
    {
        const auto reopened = host.open(PluginId{1}, EditorPlacement{60, 60, 0, 0, 0, false}, EditorFocus{false, 0});
        CHECK(reopened.ok);
        CHECK_FALSE(reopened.foreground);
        runtime.runFor(1500);
        const auto withEditor2 = memoryText();
        host.close(PluginId{1});
        runtime.runFor(1500);
        secondCycle = "2o ciclo: abierto " + withEditor2 + " | cerrado " + memoryText();
    }
    else
    {
        secondCycle += ": " + blocker;
    }
    clap->dispatchPendingEvents();
    created->release();
    created.reset();
    runtime.runFor(500);
    report(fileName + " | editor RAM " + secondCycle + " | tras descargar el plugin " + memoryText() +
           " | binarios CLAP cargados=" + std::to_string(ClapLibrary::openCount()));
}
/// WS-255: la lista de la variable (o, sin ella, los CLAP permitidos) sin lo que no está en la lista de plugins
/// gratuitos; lo que se quita queda en el registro.
std::vector<std::string> allowedClapList(const std::string& fromEnv)
{
    namespace allow = backlinedsp::test::real_plugins;
    std::vector<std::string> wanted =
        fromEnv.empty() ? std::vector<std::string>(allow::kAllowedClap.begin(), allow::kAllowedClap.end())
                        : splitList(fromEnv);
    std::vector<std::string> rejected;
    auto kept = allow::onlyAllowed(wanted, allow::Format::Clap, &rejected);
    for (const auto& name : rejected)
        report(allow::rejection(name));
    return kept;
}

constexpr const char* kNoFreeClap =
    "WS-255: ningún CLAP instalado está en la lista de plugins gratuitos permitidos; el host CLAP con plugins reales "
    "no se cubre en Windows (lo cubre ws-test.clap en [clap] y la ronda de macOS)";
} // namespace

TEST_CASE("clap real: allowed CLAP editors open resize hide show and close", "[clap][real][editor]")
{
    if (getEnv("WS_PLUGIN_TESTS") != "1")
        SKIP("WS_PLUGIN_TESTS != 1: tests con plugins reales desactivados");
    const auto editors = allowedClapList(getEnv("WS_PLUGIN_TESTS_CLAP_EDITORS")); // WS-255
    if (editors.empty())
        SKIP(kNoFreeClap);
    ScopedJuceRuntime runtime;
    const auto outDir = envOr("WS_PLUGIN_TESTS_OUT", "");
    report("editores CLAP de " + clapDir().string() + " | pid=" + std::to_string(test::thisPid()) + " | RAM inicial " +
           memoryText());
    for (const auto& fileName : editors)
    {
        SECTION(fileName)
        {
            exerciseEditor(runtime, fileName, outDir);
        }
    }
}

TEST_CASE("clap real: installed CLAP plugins load process restore state and unload", "[clap][real]")
{
    if (getEnv("WS_PLUGIN_TESTS") != "1")
        SKIP("WS_PLUGIN_TESTS != 1: tests con plugins reales desactivados");
    const auto files = allowedClapList(getEnv("WS_PLUGIN_TESTS_CLAP")); // WS-255
    if (files.empty())
        SKIP(kNoFreeClap);
    ScopedJuceRuntime runtime;
    report("plugins de " + clapDir().string() + " | RAM inicial " + memoryText());
    for (const auto& fileName : files)
    {
        SECTION(fileName)
        {
            loadProcessAndRoundTrip(runtime, fileName);
        }
    }
}
