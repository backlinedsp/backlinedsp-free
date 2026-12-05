// WS-012 CA2/CA3: plugins VST3 reales de la máquina. Sólo corren con WS_PLUGIN_TESTS=1 (si no, SKIP), no abren ningún
// dispositivo de audio (buffers sintéticos) y el único que abre ventanas es el del editor, que se cierra solo, sin
// entrada simulada y sin pedir el primer plano (regla de ventanas del proyecto). WS-086 (b), hallazgo 7 de ADR-0009: el
// editor se abre en una pantalla virtual a la derecha de todas las reales (WS-068), nunca dentro del escritorio, y
// antes de cada apertura se comprueban el primer plano por pid y la inactividad del usuario (WindowTestGate.h).
//
// Variables de entorno:
//   WS_PLUGIN_TESTS=1                 los activa
//   WS_PLUGIN_TESTS_VST3_DIR          carpeta de los .vst3 (por defecto C:/Program Files/Common Files/VST3)
//   WS_PLUGIN_TESTS_OUT               carpeta donde guardar las capturas PNG del editor (si no, no se captura)
//   WS_PLUGIN_TESTS_SECONDS=10        segundos de ruido por plugin
//   WS_PLUGIN_TESTS_EDITORS           lista separada por ';' de plugins cuyo editor se abre (por defecto "TDR Nova")
//
// Las líneas que empiezan por "[06]" son las mediciones que se copian a las medidas de WS-012.
//
// WS-255 (regla del proyecto, 2026-11-24): sólo plugins gratuitos, los de core/tests/support/RealPluginAllowList.h (TDR
// Nova y Valhalla Supermassive). Lo que llegue por una variable de entorno y no esté en la lista se omite. Cambios:
//   - «load process and restore state»: sin T-De-Esser 2 (no está en la lista).
//   - «UA Topline loads without blocking»: SKIP en Windows. La propiedad que cubría (un plugin con la licencia caducada
//     carga y pasa audio sin bloquear ni abrir un diálogo) es de un plugin de pago y ningún gratuito la tiene: deja de
//     cubrirse en Windows; pasa a la ronda de macOS con los plugins UA propios del equipo.
//   - ws115 (editores en el hueco de 1000x500): TDR Nova (830x598 fijo: no cabe en alto y se ajusta) y Supermassive
//     (820x436: cabe). Se pierden Pro-Q 4 VST3 y CLAP (editor redimensionable: se ajustaba con «resize») y UADx
//     Enigmatic (1140x772, no cabía en ninguna dimensión); el ajuste por «resize» de un plugin real deja de cubrirse en
//     Windows (lo cubren los editores redimensionables de prueba de WS-115/WS-126).

#include "../support/RealPluginAllowList.h" // WS-255
#include "AllocationCounter.h"
#include "clap/WindowTestGate.h" // WS-086 (b)

#include "audio/JuceRuntime.h"
#include "plugins/EditorCapture.h" // WS-115: captura de producción (la de las miniaturas)
#include "plugins/JucePluginEditorHost.h"
#include "plugins/JucePluginFormats.h"
#include "plugins/JucePluginInstance.h"
#include "plugins/PluginUid.h"
#include "plugins/clap/ClapPluginFormat.h" // WS-115: Pro-Q 4 en CLAP

#include <juce_audio_processors/juce_audio_processors.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if JUCE_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

// Después de windows.h (dependen de sus tipos): bloque aparte para que clang-format no los reordene.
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
std::string envOr(const char* name, const std::string& fallback)
{
#if defined(_MSC_VER)
    char* value = nullptr;
    std::size_t size = 0;
    if (_dupenv_s(&value, &size, name) != 0 || value == nullptr)
        return fallback;
    std::string result(value);
    std::free(value);
    return result;
#else
    const char* value = std::getenv(name);
    return value != nullptr ? std::string(value) : fallback;
#endif
}

std::filesystem::path pathFromUtf8(const std::string& text)
{
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

bool realPluginTestsEnabled()
{
    return envOr("WS_PLUGIN_TESTS", "") == "1";
}

std::filesystem::path vst3Dir()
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

struct Memory
{
    double workingSetMB = 0.0;
    double privateMB = 0.0;
};

Memory processMemory()
{
    Memory memory;
#if JUCE_WINDOWS
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                             sizeof(counters)))
    {
        memory.workingSetMB = static_cast<double>(counters.WorkingSetSize) / 1048576.0;
        memory.privateMB = static_cast<double>(counters.PrivateUsage) / 1048576.0;
    }
#endif
    return memory;
}

std::string memoryText(const Memory& memory)
{
    return "working_set=" + fixed(memory.workingSetMB) + " MB private=" + fixed(memory.privateMB) + " MB";
}

/// Ventanas de nivel superior visibles de este proceso (diálogos inesperados de un plugin).
int visibleWindowsOfThisProcess()
{
#if JUCE_WINDOWS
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
#else
    return 0;
#endif
}

unsigned long foregroundPid()
{
#if JUCE_WINDOWS
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid;
#else
    return 0;
#endif
}

unsigned long thisPid()
{
#if JUCE_WINDOWS
    return GetCurrentProcessId();
#else
    return 0;
#endif
}

/// Nombre en minúsculas del ejecutable de un proceso ("code.exe"); vacío si no se puede leer.
std::string processExeName(unsigned long pid)
{
#if JUCE_WINDOWS
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
    if (process == nullptr)
        return {};
    std::wstring path(1024, L'\0');
    auto size = static_cast<DWORD>(path.size());
    std::string name;
    if (QueryFullProcessImageNameW(process, 0, path.data(), &size) != 0)
    {
        path.resize(size);
        const auto utf8 = std::filesystem::path(path).filename().u8string();
        name.assign(utf8.begin(), utf8.end());
        std::transform(name.begin(), name.end(), name.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    }
    CloseHandle(process);
    return name;
#else
    (void)pid;
    return {};
#endif
}

/// Segundos desde la última entrada de teclado o ratón del usuario; -1 si no se sabe.
double userIdleSeconds()
{
#if JUCE_WINDOWS
    LASTINPUTINFO info{};
    info.cbSize = sizeof(info);
    if (GetLastInputInfo(&info) == 0)
        return -1.0;
    return static_cast<double>(GetTickCount() - info.dwTime) / 1000.0;
#else
    return -1.0;
#endif
}

/// Regla de ventanas del proyecto para CA3: el editor sólo se abre si en primer plano no hay una aplicación del
/// usuario (TouchDesigner, Reaper, navegador...) y el usuario lleva unos segundos sin usar teclado ni ratón. WS-086
/// (b): es la guarda común de los tests de ventanas (WindowTestGate.h), que añade la inactividad. Devuelve el motivo
/// para no abrir; vacío si se puede.
std::string foregroundBlocker()
{
    return backlinedsp::test::windowTestBlocker();
}

/// WS-086 (b), hallazgo 7 de ADR-0009: una pantalla virtual, principal, a la derecha de todas las reales (píxeles
/// lógicos de JUCE). El host de editores coloca ahí la ventana: nunca toca el escritorio real.
std::vector<EditorDisplay> offDesktopDisplays()
{
    const auto total = juce::Desktop::getInstance().getDisplays().getTotalBounds(false);
    const int base = total.getRight() + 600;
    std::vector<EditorDisplay> displays(1);
    displays[0] = {base, 100, 2400, 1600, base, 100, 2400, 1560, 1.0, true};
    return displays;
}

/// El editor a su tamaño, sin pantalla completa, en la pantalla virtual.
EditorPlacement offDesktopPlacement()
{
    const auto display = offDesktopDisplays().front();
    EditorPlacement placement;
    placement.x = display.userX + 60;
    placement.y = display.userY + 60;
    placement.display = 0;
    placement.fullscreen = false;
    return placement;
}

/// Captura una ventana a PNG con PrintWindow(PW_RENDERFULLCONTENT): no la trae al frente y funciona aunque esté tapada.
bool captureWindowToPng(void* nativeHandle, const std::filesystem::path& file)
{
#if JUCE_WINDOWS
    auto* window = static_cast<HWND>(nativeHandle);
    RECT rect{};
    if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &rect, sizeof(rect))))
        GetWindowRect(window, &rect);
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
    info.bmiHeader.biHeight = -height; // de arriba abajo
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    auto* previous = SelectObject(memoryDc, bitmap);
    const bool printed = PrintWindow(window, memoryDc, 2 /* PW_RENDERFULLCONTENT */) != 0;

    // Recorte al marco visible (sin la sombra invisible del borde de Windows 11).
    const int cropX = std::max(0, static_cast<int>(rect.left - full.left));
    const int cropY = std::max(0, static_cast<int>(rect.top - full.top));
    const int cropW = std::min(width - cropX, static_cast<int>(rect.right - rect.left));
    const int cropH = std::min(height - cropY, static_cast<int>(rect.bottom - rect.top));
    juce::Image image(juce::Image::ARGB, cropW, cropH, false);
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

#if JUCE_WINDOWS
std::string narrow(const std::wstring& text)
{
    if (text.empty())
        return {};
    const int size =
        WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<std::size_t>(size), '?');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size, nullptr, nullptr);
    return result;
}

std::string hexOf(std::uintptr_t value)
{
    std::ostringstream text;
    text << "0x" << std::hex << value;
    return text.str();
}

/// Módulos de la pila actual, del más interno al más externo, como "módulo+desplazamiento" (sin símbolos); los marcos
/// seguidos del mismo módulo se resumen en el primero.
std::string moduleStack()
{
    void* frames[48]{};
    const USHORT count = CaptureStackBackTrace(1, 48, frames, nullptr);
    std::string text;
    std::wstring lastModule;
    int shown = 0;
    for (USHORT i = 0; i < count && shown < 16; ++i)
    {
        HMODULE module = nullptr;
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               static_cast<LPCWSTR>(frames[i]), &module) == 0)
            continue;
        wchar_t path[MAX_PATH]{};
        GetModuleFileNameW(module, path, MAX_PATH);
        const auto name = std::filesystem::path(path).filename().wstring();
        if (name == lastModule)
            continue;
        lastModule = name;
        const auto offset =
            static_cast<std::uintptr_t>(static_cast<const char*>(frames[i]) - reinterpret_cast<const char*>(module));
        text += (text.empty() ? "" : " < ") + narrow(name) + "+" + hexOf(offset);
        ++shown;
    }
    return text;
}

/// Diagnóstico de CA3: quién activa o enfoca ventanas de este proceso. Hook de WinEvent en contexto (el sistema llama
/// al callback dentro de la llamada que genera el evento) sólo para este proceso: instante, ventana y módulos de la
/// pila. Si el hook en contexto no se puede instalar, cae a fuera de contexto (sin pila).
class ActivationProbe
{
public:
    struct Event
    {
        std::string kind;
        double ms = 0.0;
        std::string window;
        std::string stack;
    };

    ActivationProbe()
    {
        const std::lock_guard lock(mutex());
        events().clear();
        originTick() = GetTickCount();
        const auto pid = GetCurrentProcessId();
        auto* module = GetModuleHandleW(nullptr);
        foreground_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, module, &callback, pid, 0,
                                      WINEVENT_INCONTEXT);
        focus_ = SetWinEventHook(EVENT_OBJECT_FOCUS, EVENT_OBJECT_FOCUS, module, &callback, pid, 0, WINEVENT_INCONTEXT);
        inContext() = foreground_ != nullptr && focus_ != nullptr;
        if (!inContext())
        {
            unhook();
            foreground_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, &callback, pid, 0,
                                          WINEVENT_OUTOFCONTEXT);
            focus_ = SetWinEventHook(EVENT_OBJECT_FOCUS, EVENT_OBJECT_FOCUS, nullptr, &callback, pid, 0,
                                     WINEVENT_OUTOFCONTEXT);
        }
    }

    ~ActivationProbe()
    {
        unhook();
    }

    ActivationProbe(const ActivationProbe&) = delete;
    ActivationProbe& operator=(const ActivationProbe&) = delete;

    static std::vector<Event> recorded()
    {
        const std::lock_guard lock(mutex());
        return events();
    }

    static bool withStacks()
    {
        return inContext();
    }

private:
    static std::vector<Event>& events()
    {
        static std::vector<Event> list;
        return list;
    }

    static DWORD& originTick()
    {
        static DWORD tick = 0;
        return tick;
    }

    static bool& inContext()
    {
        static bool value = false;
        return value;
    }

    static std::mutex& mutex()
    {
        static std::mutex m;
        return m;
    }

    void unhook()
    {
        if (foreground_ != nullptr)
            UnhookWinEvent(foreground_);
        if (focus_ != nullptr)
            UnhookWinEvent(focus_);
        foreground_ = nullptr;
        focus_ = nullptr;
    }

    static void CALLBACK callback(HWINEVENTHOOK, DWORD event, HWND window, LONG idObject, LONG, DWORD, DWORD eventTime)
    {
        if (event == EVENT_OBJECT_FOCUS && idObject != OBJID_CLIENT)
            return;
        Event e;
        e.kind = event == EVENT_SYSTEM_FOREGROUND ? "foreground" : "focus";
        e.ms = static_cast<double>(static_cast<LONG>(eventTime - originTick()));
        wchar_t className[128]{};
        GetClassNameW(window, className, 128);
        wchar_t rootClass[128]{};
        GetClassNameW(GetAncestor(window, GA_ROOT), rootClass, 128);
        e.window = narrow(className) + " " + hexOf(reinterpret_cast<std::uintptr_t>(window)) + " (raiz " +
                   narrow(rootClass) + " " + hexOf(reinterpret_cast<std::uintptr_t>(GetAncestor(window, GA_ROOT))) +
                   ")";
        if (inContext())
            e.stack = moduleStack();
        const std::lock_guard lock(mutex());
        if (events().size() < 16)
            events().push_back(std::move(e));
    }

    HWINEVENTHOOK foreground_ = nullptr;
    HWINEVENTHOOK focus_ = nullptr;
};
#endif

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

struct LoadedPlugin
{
    std::unique_ptr<PluginInstance> instance;
    PluginDescription description;
    double describeMs = 0.0;
    double instantiateMs = 0.0;
    std::string error;
};

LoadedPlugin loadVst3(PluginFormat& format, const std::string& fileName)
{
    if (!test::real_plugins::allowed(fileName)) // WS-255: sólo plugins gratuitos
        SKIP(test::real_plugins::rejection(fileName));
    LoadedPlugin loaded;
    const auto path = vst3Dir() / pathFromUtf8(fileName + ".vst3");
    if (!std::filesystem::exists(path))
    {
        loaded.error = "no existe " + path.string();
        return loaded;
    }
    auto start = std::chrono::steady_clock::now();
    const auto descriptions = format.describeFile(path);
    loaded.describeMs = msSince(start);
    if (descriptions.empty())
    {
        loaded.error = "describeFile no devolvió clases";
        return loaded;
    }
    loaded.description = descriptions.front();

    start = std::chrono::steady_clock::now();
    format.instantiate(loaded.description, ProcessSetup{48000.0, 64, 2},
                       [&](std::unique_ptr<PluginInstance> instance, std::string error)
                       {
                           loaded.instance = std::move(instance);
                           loaded.error = std::move(error);
                       });
    loaded.instantiateMs = msSince(start);
    return loaded;
}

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

/// Procesa `seconds` de ruido en bloques de 64 en un hilo aparte (hace de hilo de audio) con el contador armado sólo
/// alrededor de process(). Con `keyLanes` > 0 el bloque lleva además esas lanes de Sidechain (ProcessSetup) con otro
/// ruido 12 dB más bajo; las estadísticas son de las lanes Main.
ProcessStats processNoise(PluginInstance& instance, double seconds, int keyLanes = 0, int blockSize = 64,
                          double sampleRate = 48000.0)
{
    ProcessStats stats;
    std::thread audio(
        [&]
        {
            const int totalLanes = 2 + std::clamp(keyLanes, 0, 2);
            std::vector<std::vector<float>> lanes(static_cast<std::size_t>(totalLanes),
                                                  std::vector<float>(static_cast<std::size_t>(blockSize)));
            std::array<float*, 4> pointers{};
            for (std::size_t lane = 0; lane < lanes.size(); ++lane)
                pointers[lane] = lanes[lane].data();
            auto& left = lanes[0];
            auto& right = lanes[1];
            AudioBlock block{pointers.data(), totalLanes, blockSize};
            NoiseGenerator noise;
            NoiseGenerator keyNoise{0xD1B54A32D192ED03ull, 0.03125f};
            const int totalBlocks = static_cast<int>(seconds * sampleRate / blockSize);
            double sumIn = 0.0, sumOut = 0.0, totalUs = 0.0;
            std::uint64_t countIn = 0, countOut = 0, allocations = 0;
            for (int b = 0; b < totalBlocks; ++b)
            {
                noise.fill(left.data(), blockSize);
                noise.fill(right.data(), blockSize);
                for (int lane = 2; lane < totalLanes; ++lane)
                    keyNoise.fill(lanes[static_cast<std::size_t>(lane)].data(), blockSize);
                for (int i = 0; i < blockSize; ++i)
                    sumIn += static_cast<double>(left[static_cast<std::size_t>(i)]) * left[static_cast<std::size_t>(i)];
                countIn += static_cast<std::uint64_t>(blockSize);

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

                if (b > totalBlocks / 2)
                    for (int i = 0; i < blockSize; ++i)
                    {
                        const double l = left[static_cast<std::size_t>(i)];
                        const double r = right[static_cast<std::size_t>(i)];
                        if (!std::isfinite(l) || !std::isfinite(r))
                            stats.finite = false;
                        sumOut += l * l + r * r;
                        countOut += 2;
                    }
            }
            stats.blocks = totalBlocks;
            stats.averageUs = totalBlocks > 0 ? totalUs / totalBlocks : 0.0;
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
            !hasFlag(info.flags, ParamFlags::Bypass))
            return ParamIndex{i};
    }
    return std::nullopt;
}

void loadProcessAndRoundTrip(ScopedJuceRuntime& runtime, PluginFormat& format, const std::string& fileName)
{
    INFO("plugin " << fileName);
    const double seconds = std::stod(envOr("WS_PLUGIN_TESTS_SECONDS", "10"));
    const auto memoryBefore = processMemory();
    auto loaded = loadVst3(format, fileName);
    REQUIRE(loaded.error.empty());
    REQUIRE(loaded.instance != nullptr);
    auto& instance = *loaded.instance;
    auto& params = instance.parameters();

    // Como el motor (ADR-0006 §3): un plugin que declara bus de sidechain se prepara siempre con él.
    const int keyLanes = loaded.description.sidechainChannels;
    auto start = std::chrono::steady_clock::now();
    REQUIRE(instance.prepare(ProcessSetup{48000.0, 64, 2, keyLanes}));
    const double prepareMs = msSince(start);
    report(fileName + " | uid=" + loaded.description.ref.uid + " | vendor=" + loaded.description.ref.vendor +
           " | version=" + loaded.description.ref.version + " | path=" + loaded.description.ref.path);
    report(fileName + " | describeFile=" + fixed(loaded.describeMs) +
           " ms | instantiate=" + fixed(loaded.instantiateMs) + " ms | prepare+warmup=" + fixed(prepareMs) +
           " ms | latency=" + std::to_string(instance.latencySamples()) + " | tail=" +
           fixed(asJucePluginInstance(&instance)->tailSeconds(), 2) + " s | params=" + std::to_string(params.size()) +
           " | sidechain=" + std::to_string(keyLanes) + " | editor=" + (instance.hasEditor() ? "si" : "no"));

    const auto stats = processNoise(instance, seconds, keyLanes);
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
    const auto saved = instance.getState();
    const double getStateMs = msSince(start);
    REQUIRE(saved.has_value());
    params.setValue(*editable, original > 0.5f ? 0.1f : 0.9f, ChangeSource::Client);
    runtime.runFor(50);
    processNoise(instance, 0.1, keyLanes);
    const float moved = params.value(*editable);
    const auto changedState = instance.getState();
    start = std::chrono::steady_clock::now();
    REQUIRE(instance.setState(*saved));
    const double setStateMs = msSince(start);
    runtime.runFor(100);
    processNoise(instance, 0.1, keyLanes);
    const float restored = params.value(*editable);
    const auto again = instance.getState();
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

    instance.release();
    start = std::chrono::steady_clock::now();
    loaded.instance.reset();
    const double unloadMs = msSince(start);
    runtime.runFor(100);
    report(fileName + " | release+descarga=" + fixed(unloadMs) + " ms | RAM antes de cargar " +
           memoryText(memoryBefore) + " | tras descargar " + memoryText(processMemory()));
}
} // namespace

TEST_CASE("plugins real: Nova and Supermassive load process and restore state", "[plugins][real]")
{
    if (!realPluginTestsEnabled())
        SKIP("WS_PLUGIN_TESTS != 1: tests con plugins reales desactivados");
    ScopedJuceRuntime runtime;
    auto format = createJuceVst3Format();
    REQUIRE(format != nullptr);
    report("plugins de " + vst3Dir().string() + " | pid=" + std::to_string(thisPid()) + " | RAM inicial " +
           memoryText(processMemory()));
    for (const auto& fileName : test::real_plugins::allowedVst3()) // WS-255
    {
        SECTION(fileName)
        {
            loadProcessAndRoundTrip(runtime, *format, fileName);
        }
    }
}

TEST_CASE("plugins real: UA Topline loads without blocking", "[plugins][real]")
{
    if (!realPluginTestsEnabled())
        SKIP("WS_PLUGIN_TESTS != 1: tests con plugins reales desactivados");
    // WS-255: UA Topline es de pago (licencia caducada en el portátil). La propiedad «carga sin bloquear ni abrir un
    // diálogo con la licencia caducada» no la tiene ningún plugin gratuito: no se cubre en Windows (ronda de macOS).
    if (!test::real_plugins::allowed("uaudio_topline_vocal_tune"))
        SKIP(test::real_plugins::rejection("uaudio_topline_vocal_tune")
             << "; la propiedad (licencia caducada sin bloqueo) pasa a la ronda de macOS");
    ScopedJuceRuntime runtime;
    auto format = createJuceVst3Format();
    REQUIRE(format != nullptr);
    const int windowsBefore = visibleWindowsOfThisProcess();
    const auto start = std::chrono::steady_clock::now();
    auto loaded = loadVst3(*format, "uaudio_topline_vocal_tune");
    const double totalMs = msSince(start);
    REQUIRE(loaded.error.empty());
    REQUIRE(loaded.instance != nullptr);
    report("uaudio_topline_vocal_tune | uid=" + loaded.description.ref.uid + " | name=" + loaded.description.ref.name +
           " | describeFile=" + fixed(loaded.describeMs) + " ms | instantiate=" + fixed(loaded.instantiateMs) +
           " ms | total=" + fixed(totalMs) + " ms");
    CHECK(totalMs < 15000.0); // "sin bloquear": licencia caducada, sin diálogo modal

    const int keyLanes = loaded.description.sidechainChannels;
    REQUIRE(loaded.instance->prepare(ProcessSetup{48000.0, 64, 2, keyLanes}));
    runtime.runFor(2000); // deja que aparezca cualquier diálogo asíncrono
    const int windowsAfter = visibleWindowsOfThisProcess();
    const auto stats = processNoise(*loaded.instance, 2.0, keyLanes);
    report("uaudio_topline_vocal_tune | latency=" + std::to_string(loaded.instance->latencySamples()) +
           " | sidechain=" + std::to_string(keyLanes) + " | ventanas visibles nuevas del proceso tras 2 s: " +
           std::to_string(windowsAfter - windowsBefore) + " | process 2 s: avg=" + fixed(stats.averageUs) +
           " us max=" + fixed(stats.maxUs) + " us allocs=" + std::to_string(stats.allocations) +
           " | in=" + fixed(stats.inRmsDb) + " out=" + fixed(stats.outRmsDb) + " dBFS RMS");
    CHECK(windowsAfter == windowsBefore);
    CHECK(stats.allocations == 0);
    const auto state = loaded.instance->getState();
    REQUIRE(state.has_value());
    CHECK(loaded.instance->setState(*state));
    loaded.instance->release();
    const auto unloadStart = std::chrono::steady_clock::now();
    loaded.instance.reset();
    report("uaudio_topline_vocal_tune | estado " + std::to_string(state->data.size()) +
           " bytes | descarga=" + fixed(msSince(unloadStart)) + " ms");
}

TEST_CASE("plugins real: editor opens in an engine window and closing destroys it", "[plugins][real][editor]")
{
    if (!realPluginTestsEnabled())
        SKIP("WS_PLUGIN_TESTS != 1: tests con plugins reales desactivados");
    ScopedJuceRuntime runtime;
    auto format = createJuceVst3Format();
    REQUIRE(format != nullptr);
    const auto outDir = envOr("WS_PLUGIN_TESTS_OUT", "");
    juce::StringArray editors;
    editors.addTokens(juce::String(envOr("WS_PLUGIN_TESTS_EDITORS", std::string(test::real_plugins::kNova))), ";", "");

    for (const auto& editorName : editors)
    {
        const auto fileName = editorName.toStdString();
        if (!test::real_plugins::allowed(fileName)) // WS-255
        {
            report(test::real_plugins::rejection(fileName));
            continue;
        }
        INFO("editor " << fileName);
        auto loaded = loadVst3(*format, fileName);
        REQUIRE(loaded.error.empty());
        REQUIRE(loaded.instance != nullptr);
        REQUIRE(loaded.instance->prepare(ProcessSetup{48000.0, 64, 2, loaded.description.sidechainChannels}));
        REQUIRE(loaded.instance->hasEditor());

        JucePluginEditorHost host([&](PluginId id) { return id == PluginId{1} ? loaded.instance.get() : nullptr; });
        host.setDisplayProvider(offDesktopDisplays); // WS-086 (b): fuera del escritorio real
        runtime.runFor(300);
        const auto before = processMemory();
        const auto foregroundBefore = foregroundPid();
        const auto foregroundExe = processExeName(foregroundBefore);
        const double idle = userIdleSeconds();
        if (const auto blocker = foregroundBlocker(); !blocker.empty())
        {
            report(fileName + " | CA3 pendiente: no se abre el editor, " + blocker + " | usuario inactivo " +
                   fixed(idle) + " s");
            loaded.instance->release();
            loaded.instance.reset();
            SKIP("CA3 pendiente: " << blocker);
        }
        report(fileName + " | antes de abrir: primer plano " + foregroundExe + " (pid " +
               std::to_string(foregroundBefore) + "), usuario inactivo " + fixed(idle) + " s");

#if JUCE_WINDOWS
        ActivationProbe probe; // cubre los dos ciclos
#endif
        auto start = std::chrono::steady_clock::now();
        const auto opened = host.open(PluginId{1}, offDesktopPlacement(), EditorFocus{false, 0});
        const double openMs = msSince(start);
        REQUIRE(opened.ok);
        CHECK(host.visibility(PluginId{1}) == EditorVisibility::Visible);
        auto* handle = host.nativeWindowHandle(PluginId{1});
        REQUIRE(handle != nullptr);
        runtime.runFor(1500); // primer pintado del editor
        const auto withEditor = processMemory();
        const auto foregroundAfter = foregroundPid();
        const auto refusedFirst = host.refusedActivations(PluginId{1});

        std::string captureText = "sin captura (WS_PLUGIN_TESTS_OUT vacío)";
        if (!outDir.empty())
        {
            std::string slug = fileName;
            std::replace(slug.begin(), slug.end(), ' ', '-');
            std::transform(slug.begin(), slug.end(), slug.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            const auto png = pathFromUtf8(outDir) / ("05-editor-" + slug + ".png");
            captureText = captureWindowToPng(handle, png) ? "captura " + png.filename().string() : "captura FALLIDA";
        }

        host.hide(PluginId{1});
        runtime.runFor(500);
        const auto hidden = processMemory();
        CHECK(host.visibility(PluginId{1}) == EditorVisibility::Hidden);

        start = std::chrono::steady_clock::now();
        host.close(PluginId{1});
        const double closeMs = msSince(start);
        runtime.runFor(1500);
        const auto closed = processMemory();
        CHECK(host.visibility(PluginId{1}) == EditorVisibility::Closed);
        CHECK(host.nativeWindowHandle(PluginId{1}) == nullptr);
#if JUCE_WINDOWS
        CHECK(IsWindow(static_cast<HWND>(handle)) == FALSE); // la ventana se destruyó, no sólo se ocultó
#endif

        // Segundo ciclo abrir/cerrar: no debe acumular memoria. Se repite la comprobación de primer plano.
        Memory withEditor2 = closed;
        Memory closed2 = closed;
        unsigned long foregroundAfter2 = 0;
        std::uint32_t refusedSecond = 0;
        bool reopenedForeground = false;
        const auto blocker2 = foregroundBlocker();
        if (blocker2.empty())
        {
            const auto reopened = host.open(PluginId{1}, offDesktopPlacement(), EditorFocus{false, 0});
            REQUIRE(reopened.ok);
            reopenedForeground = reopened.foreground;
            runtime.runFor(1500);
            withEditor2 = processMemory();
            foregroundAfter2 = foregroundPid();
            refusedSecond = host.refusedActivations(PluginId{1});
            host.close(PluginId{1});
            runtime.runFor(1500);
            closed2 = processMemory();
        }

        // Descarga del plugin: lo que siga ocupado ya no es ni del editor ni del plugin.
        loaded.instance->release();
        loaded.instance.reset();
        runtime.runFor(500);
        const auto unloaded = processMemory();

        report(fileName + " | editor: open=" + fixed(openMs) + " ms (foreground=" + (opened.foreground ? "si" : "no") +
               ") close=" + fixed(closeMs) + " ms | " + captureText + " | activaciones no pedidas devueltas: ciclo1=" +
               std::to_string(refusedFirst) + " ciclo2=" + std::to_string(refusedSecond));
        report(fileName + " | RAM antes de abrir " + memoryText(before) + " | abierto " + memoryText(withEditor) +
               " | oculto " + memoryText(hidden) + " | cerrado (destruido) " + memoryText(closed));
        if (blocker2.empty())
            report(fileName + " | RAM 2o ciclo: abierto " + memoryText(withEditor2) + " | cerrado " +
                   memoryText(closed2) + " | tras descargar el plugin " + memoryText(unloaded));
        else
            report(fileName + " | 2o ciclo omitido: " + blocker2 + " | tras descargar el plugin " +
                   memoryText(unloaded));
        report(fileName + " | primer plano: pid antes=" + std::to_string(foregroundBefore) + " tras abrir (ciclo1)=" +
               std::to_string(foregroundAfter) + " tras abrir (ciclo2)=" + std::to_string(foregroundAfter2) +
               " (este proceso=" + std::to_string(thisPid()) + ")");
#if JUCE_WINDOWS
        for (const auto& event : ActivationProbe::recorded())
            report(
                fileName + " | sonda " + event.kind + " t=+" + fixed(event.ms, 0) + " ms " + event.window +
                (ActivationProbe::withStacks() ? " | pila: " + event.stack : " | (hook fuera de contexto, sin pila)"));
#endif
        CHECK_FALSE(opened.foreground); // sin petición de foco no se toma el primer plano
        CHECK_FALSE(reopenedForeground);
        CHECK(foregroundAfter != thisPid()); // ídem, medido en el SO 1,5 s después
        CHECK(foregroundAfter2 != thisPid());
        CHECK(withEditor.privateMB > before.privateMB);
        // Ocultar retiene la memoria; destruir libera la del editor, y otro ciclo abrir/cerrar no acumula.
        CHECK(closed.privateMB < hidden.privateMB);
        CHECK(closed2.privateMB <= closed.privateMB + 0.25 * (withEditor.privateMB - before.privateMB));
        runtime.runFor(200);
    }
}

//======================================================================================================================
// WS-115: el editor siempre cabe. Plugins reales en el hueco de 1000 x 500 de la app (sin marco), en la pantalla
// virtual: tamaño natural, mecanismo aplicado (resize, scale, clip) y captura. Antes, la medida en frío del editor (sin
// ventana). Lista en WS_PLUGIN_TESTS_WS115 (separada por ';'; "CLAP:<archivo>" = de la carpeta CLAP).
//======================================================================================================================
namespace
{
std::filesystem::path clapDirectory()
{
    return pathFromUtf8(envOr("WS_PLUGIN_TESTS_CLAP_DIR", "C:/Program Files/Common Files/CLAP"));
}

LoadedPlugin loadClapFile(PluginFormat& format, const std::string& fileName)
{
    if (!test::real_plugins::allowed(fileName, test::real_plugins::Format::Clap)) // WS-255
        SKIP(test::real_plugins::rejection(fileName));
    LoadedPlugin loaded;
    const auto path = clapDirectory() / pathFromUtf8(fileName + ".clap");
    if (!std::filesystem::exists(path))
    {
        loaded.error = "no existe " + path.string();
        return loaded;
    }
    const auto descriptions = format.describeFile(path);
    if (descriptions.empty())
    {
        loaded.error = "describeFile no devolvió plugins";
        return loaded;
    }
    loaded.description = descriptions.front();
    format.instantiate(loaded.description, ProcessSetup{48000.0, 64, 2},
                       [&](std::unique_ptr<PluginInstance> instance, std::string error)
                       {
                           loaded.instance = std::move(instance);
                           loaded.error = std::move(error);
                       });
    return loaded;
}

std::string sizeText(const std::optional<EditorSize>& size)
{
    if (!size)
        return "sin tamaño";
    std::string text = std::to_string(size->width) + "x" + std::to_string(size->height);
    if (size->resizable)
        text += " redimensionable (" + std::to_string(size->minWidth) + "x" + std::to_string(size->minHeight) + " .. " +
                std::to_string(size->maxWidth) + "x" + std::to_string(size->maxHeight) + ", 0 = sin limite)";
    else
        text += " fijo";
    return text + (size->scalable ? ", escala de contenido: si" : ", escala de contenido: no");
}

const char* fitByText(EditorFitBy fitBy)
{
    switch (fitBy)
    {
    case EditorFitBy::None:
        return "none";
    case EditorFitBy::Resize:
        return "resize";
    case EditorFitBy::Scale:
        return "scale";
    case EditorFitBy::Clip:
        return "clip";
    }
    return "?";
}

/// WS-115: captura con la función de las miniaturas (PrintWindow con PW_CLIENTONLY | PW_RENDERFULLCONTENT) a PNG.
bool captureClientToPng(void* window, const std::filesystem::path& file)
{
    const auto captured = captureEditorWindow(window, 0);
    if (captured.status != CaptureStatus::Ok || !captured.frame.valid())
        return false;
    const auto& frame = captured.frame;
    juce::Image image(juce::Image::RGB, frame.width, frame.height, false);
    {
        juce::Image::BitmapData data(image, juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < frame.height; ++y)
            for (int x = 0; x < frame.width; ++x)
            {
                const auto* pixel = frame.pixels + static_cast<std::size_t>(y) * frame.stride + x * 4;
                data.setPixelColour(x, y, juce::Colour(pixel[2], pixel[1], pixel[0]));
            }
    }
    const juce::File output(juce::String(file.wstring().c_str()));
    output.deleteFile();
    juce::FileOutputStream stream(output);
    juce::PNGImageFormat png;
    return stream.openedOk() && png.writeImageToStream(image, stream);
}

struct FitEvents final : EditorListener
{
    void onEditorAction(PluginId, EditorAction) override
    {
    }
    void onEditorChanged(PluginId, EditorVisibility, const EditorPlacement& placement) override
    {
        last = placement;
    }
    void onEditorSizeKnown(PluginId, const EditorSize& size, bool scalableKnown) override
    {
        natural = size;
        scalableTested = scalableKnown;
    }
    EditorPlacement last;
    std::optional<EditorSize> natural;
    bool scalableTested = false;
};
} // namespace

TEST_CASE("plugins real ws115: Nova and Supermassive editors always fit 1000x500 bounds",
          "[ws115][plugins][real][editor]")
{
    if (!realPluginTestsEnabled())
        SKIP("WS_PLUGIN_TESTS != 1: tests con plugins reales desactivados");
    ScopedJuceRuntime runtime;
    auto vst3 = createJuceVst3Format();
    auto clap = createClapFormat();
    REQUIRE(vst3 != nullptr);
    REQUIRE(clap != nullptr);
    const auto outDir = envOr("WS_PLUGIN_TESTS_OUT", "");
    juce::StringArray entries;
    entries.addTokens(juce::String(envOr("WS_PLUGIN_TESTS_WS115", "TDR Nova;ValhallaSupermassive")), ";", "");
    constexpr int kBoundsWidth = 1000;
    constexpr int kBoundsHeight = 500;
    for (const auto& entry : entries)
    {
        const bool isClap = entry.startsWith("CLAP:");
        const auto fileName = (isClap ? entry.fromFirstOccurrenceOf("CLAP:", false, false) : entry).toStdString();
        const auto label = std::string(isClap ? "CLAP " : "VST3 ") + fileName;
        INFO("plugin " << label);
        if (!test::real_plugins::allowed(fileName, isClap ? test::real_plugins::Format::Clap
                                                          : test::real_plugins::Format::Vst3)) // WS-255
        {
            report("ws115 " + label + " | " + test::real_plugins::rejection(fileName));
            continue;
        }
        auto loaded = isClap ? loadClapFile(*clap, fileName) : loadVst3(*vst3, fileName);
        REQUIRE(loaded.error.empty());
        REQUIRE(loaded.instance != nullptr);
        REQUIRE(loaded.instance->prepare(ProcessSetup{48000.0, 64, 2, loaded.description.sidechainChannels}));
        auto* hosted = asHostedPluginInstance(loaded.instance.get());
        REQUIRE(hosted != nullptr);
        REQUIRE(hosted->hasEditor());

        // Medida en frío, sin ventana: la primera vez y otra (con la librería del editor ya cargada).
        // WS_PLUGIN_TESTS_WS115_MEASURE=0 la omite (diagnóstico: abrir sin haber creado antes el editor).
        const bool measure = envOr("WS_PLUGIN_TESTS_WS115_MEASURE", "1") != "0";
        EditorMeasureStats cold;
        const auto measured = measure ? hosted->measureEditor(cold) : std::optional<EditorSize>{};
        EditorMeasureStats warm;
        const auto measured2 = measure ? hosted->measureEditor(warm) : std::optional<EditorSize>{};
        report("ws115 medir " + label + " | 1a vez: crear " + fixed(cold.createMs) + " ms + leer/probar escala " +
               fixed(cold.probeMs) + " ms + destruir " + fixed(cold.destroyMs) + " ms = " + fixed(cold.totalMs()) +
               " ms | 2a vez: " + fixed(warm.totalMs()) + " ms | " + sizeText(measured) +
               (cold.error.empty() ? std::string() : " | error: " + cold.error) +
               (measured2 == measured ? std::string() : " | la 2a medida difiere: " + sizeText(measured2)));
        if (measure)
            CHECK(measured.has_value());

        JucePluginEditorHost host([&](PluginId id) { return id == PluginId{1} ? loaded.instance.get() : nullptr; });
        host.setDisplayProvider(offDesktopDisplays);
        FitEvents events;
        host.setListener(&events);
        runtime.runFor(200);
        if (const auto blocker = foregroundBlocker(); !blocker.empty())
        {
            report("ws115 " + label + " | editor no abierto: " + blocker);
            loaded.instance->release();
            continue;
        }
        const auto display = offDesktopDisplays().front();
        EditorPlacement hole;
        hole.x = display.userX + 60;
        hole.y = display.userY + 60;
        hole.width = kBoundsWidth;
        hole.height = kBoundsHeight;
        hole.display = 0;
        hole.fullscreen = false;
        // WS_PLUGIN_TESTS_WS115_FRAME=native: con marco y barra (diagnóstico); por defecto sin marco, como el hueco.
        const bool native = envOr("WS_PLUGIN_TESTS_WS115_FRAME", "none") == "native";
        hole.frame = native ? EditorFrame::Native : EditorFrame::None;
        // WS_PLUGIN_TESTS_WS115_FIT=none: comportamiento de WS-063 (diagnóstico; los CHECK de bounds no aplican).
        const bool fitNone = envOr("WS_PLUGIN_TESTS_WS115_FIT", "auto") == "none";
        hole.fit = fitNone ? EditorFit::None : EditorFit::Auto;
        const auto start = std::chrono::steady_clock::now();
        const auto opened = host.open(PluginId{1}, hole, EditorFocus{false, 0});
        const double openMs = msSince(start);
        REQUIRE(opened.ok);
        runtime.runFor(std::stoi(envOr("WS_PLUGIN_TESTS_WS115_WAIT_MS", "1500"))); // primer pintado
        const auto applied = events.last;
        const auto info = host.surfaceInfo(PluginId{1});
        REQUIRE(info.has_value());
        std::string capture = "sin captura (WS_PLUGIN_TESTS_OUT vacío)";
        if (!outDir.empty())
        {
            std::string slug = std::string(isClap ? "clap-" : "vst3-") + fileName;
            std::replace(slug.begin(), slug.end(), ' ', '-');
            std::transform(slug.begin(), slug.end(), slug.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (native)
                slug += "-marco";
            if (fitNone)
                slug += "-fit-none";
            const auto png = pathFromUtf8(outDir) / ("04-" + slug + ".png");
            auto* window = host.nativeWindowHandle(PluginId{1});
            if (captureClientToPng(window, png))
                capture = png.filename().string() + " (captura de las miniaturas)";
            else
                capture = captureWindowToPng(window, png) ? png.filename().string() + " (PrintWindow de la ventana)"
                                                          : std::string("captura FALLIDA");
        }
        report("[04] ws115 " + label + " | natural " + sizeText(events.natural) + " | bounds " +
               std::to_string(kBoundsWidth) + "x" + std::to_string(kBoundsHeight) + " | aplicado ventana " +
               std::to_string(applied.width) + "x" + std::to_string(applied.height) + ", editor " +
               std::to_string(info->contentWidth) + "x" + std::to_string(info->contentHeight) + " | mecanismo " +
               fitByText(applied.fitBy) + " | escala " + fixed(applied.scale, 2) + " | recorte " +
               (applied.clipped ? "si" : "no") + " | escala probada " + (events.scalableTested ? "si" : "no") +
               " | abrir " + fixed(openMs) + " ms | " + capture);
        if (!fitNone)
        {
            CHECK(applied.x >= hole.x);
            CHECK(applied.y >= hole.y);
            CHECK(applied.x + applied.width <= hole.x + kBoundsWidth);
            CHECK(applied.y + applied.height <= hole.y + kBoundsHeight);
        }
        CHECK_FALSE(opened.foreground);

        host.close(PluginId{1});
        runtime.runFor(500);
        loaded.instance->release();
        loaded.instance.reset();
        runtime.runFor(300);
    }
}
