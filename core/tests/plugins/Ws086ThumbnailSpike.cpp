// WS-086 (a): spike de miniaturas del editor de plugin y de reparentado entre procesos. Sin cambios de producto: usa
// JucePluginEditorHost tal cual (WS-012/WS-014 b/WS-063) con pantallas virtuales fuera del escritorio (WS-068).
//
// Oculto ([.ws086-spike]): no corre en ctest ni en CI. Se lanza a mano:
//   backlinedsp-tests "[ws086-spike]" (o un caso por nombre)
// Variables de entorno:
// - WS_PLUGIN_TESTS=1: activa el caso con plugins reales (si no, SKIP).
// - WS086_VST3: lista ';' de .vst3 sin extensión; por defecto los permitidos (TDR Nova y ValhallaSupermassive).
// - WS086_CLAP: lista ';' de .clap sin extensión; por defecto ninguno.
//   WS-255: sólo plugins gratuitos (core/tests/support/RealPluginAllowList.h); lo que no esté en esa lista se omite
//   aunque venga en estas variables. Antes: NeuralAmpModeler (fuera de la lista) y FabFilter Pro-Q 4 CLAP (en trial).
// - WS086_OUT: carpeta donde guardar las miniaturas (JPEG 80 y PNG a 320 px); vacía = no se guardan.
//
// Qué mide, por plugin: apertura, tiempo hasta la primera imagen con contenido, coste de cada método de captura
// (PrintWindow con PW_RENDERFULLCONTENT, PrintWindow clásico, BitBlt del DC y, en editores JUCE del propio proceso,
// juce::Component::createComponentSnapshot), si la imagen tiene contenido con la ventana visible fuera del escritorio y
// con la ventana oculta, reducción a 320 y 96 px y codificación PNG/JPEG 80 (bytes y base64), CPU del hilo, de DWM y
// del proceso con el editor visible u oculto, RAM y módulos gráficos (OpenGL, D3D) que carga el plugin.
//
// Reglas del proyecto: las ventanas se crean fuera del escritorio real (a la derecha de todas las pantallas), sin
// pantalla completa ni bounds dentro del escritorio; antes de cada apertura o muestra se comprueba el primer plano por
// pid y la inactividad del usuario (WindowTestGate.h); nunca se pide el primer plano ni se simula entrada; nada de esto
// toca el hilo de audio ni abre dispositivos de audio. Las líneas "[06]" se copian a
// las medidas de WS-086 (a).

#include "../support/RealPluginAllowList.h" // WS-255
#include "TestPlugin.h"
#include "clap/TestClapControl.h"
#include "clap/WindowTestGate.h"

#include "audio/JuceRuntime.h"
#include "plugins/HostedPluginInstance.h"
#include "plugins/JucePluginEditorHost.h"
#include "plugins/JucePluginFormats.h"
#include "plugins/JucePluginInstance.h"
#include "plugins/clap/ClapPluginFormat.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_graphics/juce_graphics.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <memory>
#include <optional>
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

// Después de windows.h (dependen de sus tipos): bloque aparte para que clang-format no los reordene.
#include <dwmapi.h>
#include <psapi.h>
#include <realtimeapiset.h>
#include <tlhelp32.h>
#pragma comment(lib, "dwmapi.lib")
#endif

using namespace backlinedsp;
using namespace backlinedsp::plugins_detail;
using backlinedsp::audio_detail::ScopedJuceRuntime;

#if defined(_WIN32)
namespace
{
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

constexpr ProcessSetup kStereo64{48000.0, 64, 2};
constexpr int kRepeats = 10;
constexpr const char* kChildName = "ws086 spike child: engine editor window for the reparent experiment";

double msSince(Clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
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

std::string hexOf(const void* pointer)
{
    std::ostringstream text;
    text << "0x" << std::hex << reinterpret_cast<std::uintptr_t>(pointer);
    return text.str();
}

fs::path pathFromUtf8(const std::string& text)
{
    return fs::path(std::u8string(text.begin(), text.end()));
}

std::string envOr(const char* name, const std::string& fallback)
{
    const auto value = getEnv(name);
    return value.empty() ? fallback : value;
}

std::vector<std::string> splitList(const std::string& text)
{
    std::vector<std::string> out;
    std::string item;
    std::istringstream in(text);
    while (std::getline(in, item, ';'))
        if (!item.empty())
            out.push_back(item);
    return out;
}

std::string readText(const fs::path& file)
{
    std::ifstream in(file);
    if (!in)
        return {};
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

/// Escribe y renombra: el otro proceso nunca lee un archivo a medias.
void writeText(const fs::path& file, const std::string& text)
{
    auto temporary = file;
    temporary += ".tmp";
    {
        std::ofstream out(temporary, std::ios::trunc);
        out << text;
    }
    std::error_code error;
    fs::rename(temporary, file, error);
}

void writeBytes(const fs::path& file, const juce::MemoryBlock& data)
{
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(static_cast<const char*>(data.getData()), static_cast<std::streamsize>(data.getSize()));
}

std::string fileSafe(std::string text)
{
    for (auto& c : text)
        if (!std::isalnum(static_cast<unsigned char>(c)))
            c = '-';
    return text;
}

double median(std::vector<double> values)
{
    if (values.empty())
        return 0.0;
    std::sort(values.begin(), values.end());
    return values[values.size() / 2];
}

double maxOf(const std::vector<double>& values)
{
    return values.empty() ? 0.0 : *std::max_element(values.begin(), values.end());
}

void requireWindowsAllowed()
{
    if (const auto blocker = test::windowTestBlocker(); !blocker.empty())
        SKIP("ventana de prueba no abierta: " << blocker);
}

//======================================================================================================================
// CPU, RAM y módulos
//======================================================================================================================
/// Ticks del TSC por milisegundo (QueryThreadCycleTime cuenta en esa unidad con TSC invariante).
double cyclesPerMs()
{
    static const double value = []
    {
        ULONG64 c0 = 0;
        ULONG64 c1 = 0;
        QueryThreadCycleTime(GetCurrentThread(), &c0);
        const auto start = Clock::now();
        volatile std::uint64_t sink = 0;
        while (msSince(start) < 60.0)
            sink = sink + 1;
        QueryThreadCycleTime(GetCurrentThread(), &c1);
        return static_cast<double>(c1 - c0) / msSince(start);
    }();
    return value;
}

/// CPU consumida por este hilo, en ms (precisa: ciclos, no la granularidad de 15,6 ms de GetThreadTimes).
double threadCpuMs()
{
    ULONG64 cycles = 0;
    QueryThreadCycleTime(GetCurrentThread(), &cycles);
    return static_cast<double>(cycles) / cyclesPerMs();
}

double fileTimeMs(const FILETIME& time)
{
    ULARGE_INTEGER value{};
    value.LowPart = time.dwLowDateTime;
    value.HighPart = time.dwHighDateTime;
    return static_cast<double>(value.QuadPart) / 10000.0;
}

double processCpuMs(HANDLE process)
{
    FILETIME created{};
    FILETIME exited{};
    FILETIME kernel{};
    FILETIME user{};
    if (GetProcessTimes(process, &created, &exited, &kernel, &user) == 0)
        return -1.0;
    return fileTimeMs(kernel) + fileTimeMs(user);
}

/// CPU de otro proceso de la sesión (dwm.exe), si el sistema deja leerla.
class OtherProcessCpu
{
public:
    explicit OtherProcessCpu(const wchar_t* exe)
    {
        DWORD session = 0;
        ProcessIdToSessionId(GetCurrentProcessId(), &session);
        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE)
            return;
        PROCESSENTRY32W entry{};
        entry.dwSize = sizeof(entry);
        for (BOOL ok = Process32FirstW(snapshot, &entry); ok != 0; ok = Process32NextW(snapshot, &entry))
        {
            DWORD other = 0;
            if (_wcsicmp(entry.szExeFile, exe) == 0 && ProcessIdToSessionId(entry.th32ProcessID, &other) != 0 &&
                other == session)
            {
                handle_ = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
                break;
            }
        }
        CloseHandle(snapshot);
    }

    ~OtherProcessCpu()
    {
        if (handle_ != nullptr)
            CloseHandle(handle_);
    }

    OtherProcessCpu(const OtherProcessCpu&) = delete;
    OtherProcessCpu& operator=(const OtherProcessCpu&) = delete;

    double ms() const
    {
        return handle_ != nullptr ? processCpuMs(handle_) : -1.0;
    }

private:
    HANDLE handle_ = nullptr;
};

struct Memory
{
    double workingSetMB = 0.0;
    double privateMB = 0.0;
};

Memory processMemory()
{
    Memory memory;
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                             sizeof(counters)))
    {
        memory.workingSetMB = static_cast<double>(counters.WorkingSetSize) / 1048576.0;
        memory.privateMB = static_cast<double>(counters.PrivateUsage) / 1048576.0;
    }
    return memory;
}

std::string memoryText(const Memory& memory)
{
    return "ws=" + fixed(memory.workingSetMB) + " MB priv=" + fixed(memory.privateMB) + " MB";
}

/// Módulos gráficos cargados en el proceso (lo que usa el plugin para pintar, junto con lo que ya usa JUCE).
std::vector<std::string> graphicsModules()
{
    static constexpr const wchar_t* kNames[] = {L"opengl32.dll", L"d3d9.dll",     L"d3d11.dll",    L"d3d12.dll",
                                                L"d2d1.dll",     L"dxgi.dll",     L"vulkan-1.dll", L"dcomp.dll",
                                                L"gdiplus.dll",  L"nvoglv64.dll", L"atio6axx.dll", L"ig9icd64.dll"};
    std::vector<std::string> out;
    for (const auto* name : kNames)
        if (GetModuleHandleW(name) != nullptr)
        {
            std::string narrow;
            for (const wchar_t* c = name; *c != L'\0'; ++c)
                narrow.push_back(static_cast<char>(*c)); // nombres ASCII
            out.push_back(narrow);
        }
    return out;
}

std::string joined(const std::vector<std::string>& items)
{
    std::string out;
    for (const auto& item : items)
        out += (out.empty() ? "" : ",") + item;
    return out.empty() ? "ninguno" : out;
}

//======================================================================================================================
// Pantallas virtuales y colocación fuera del escritorio
//======================================================================================================================
/// Una pantalla virtual, principal, a la derecha de todas las reales (píxeles lógicos de JUCE).
std::vector<EditorDisplay> spikeDisplays()
{
    const auto total = juce::Desktop::getInstance().getDisplays().getTotalBounds(false);
    const int base = total.getRight() + 600;
    std::vector<EditorDisplay> displays(1);
    displays[0] = {base, 100, 2400, 1600, base, 100, 2400, 1560, 1.0, true};
    return displays;
}

/// Sin pantalla completa y con el tamaño propio del editor: sólo se coloca, fuera del escritorio.
EditorPlacement offscreen(int dx, int dy)
{
    const auto display = spikeDisplays().front();
    EditorPlacement placement;
    placement.x = display.userX + dx;
    placement.y = display.userY + dy;
    placement.width = 0;
    placement.height = 0;
    placement.display = 0;
    placement.fullscreen = false;
    return placement;
}

/// La ventana no toca ninguna pantalla real (comprobación de la regla de ventanas).
bool outsideRealDesktop(HWND window)
{
    RECT rect{};
    GetWindowRect(window, &rect);
    return MonitorFromRect(&rect, MONITOR_DEFAULTTONULL) == nullptr;
}

//======================================================================================================================
// Imágenes: análisis, captura y codificación
//======================================================================================================================
struct Look
{
    int distinct = 0;
    double meanLuma = 0.0;
    std::string verdict = "vacía";

    bool hasContent() const
    {
        return verdict == "con contenido";
    }
};

/// Muestra 48x48 puntos: colores distintos (5 bits por canal) y luminancia media.
Look look(const juce::Image& image)
{
    Look out;
    if (!image.isValid() || image.getWidth() < 2 || image.getHeight() < 2)
        return out;
    const juce::Image::BitmapData data(image, juce::Image::BitmapData::readOnly);
    std::vector<bool> seen(32768, false);
    double luma = 0.0;
    int samples = 0;
    for (int j = 0; j < 48; ++j)
        for (int i = 0; i < 48; ++i)
        {
            const auto c = data.getPixelColour((image.getWidth() - 1) * i / 47, (image.getHeight() - 1) * j / 47);
            const int key = ((c.getRed() >> 3) << 10) | ((c.getGreen() >> 3) << 5) | (c.getBlue() >> 3);
            if (!seen[static_cast<std::size_t>(key)])
            {
                seen[static_cast<std::size_t>(key)] = true;
                ++out.distinct;
            }
            luma += 0.2126 * c.getRed() + 0.7152 * c.getGreen() + 0.0722 * c.getBlue();
            ++samples;
        }
    out.meanLuma = luma / samples;
    if (out.distinct <= 1 && out.meanLuma < 4.0)
        out.verdict = "negra";
    else if (out.distinct <= 2)
        out.verdict = "uniforme";
    else
        out.verdict = "con contenido";
    return out;
}

/// Diferencia media por canal (0..255) entre dos imágenes, muestreando 48x48 posiciones relativas; -1 si falta una.
double difference(const juce::Image& a, const juce::Image& b)
{
    if (!a.isValid() || !b.isValid())
        return -1.0;
    const juce::Image::BitmapData da(a, juce::Image::BitmapData::readOnly);
    const juce::Image::BitmapData db(b, juce::Image::BitmapData::readOnly);
    double sum = 0.0;
    for (int j = 0; j < 48; ++j)
        for (int i = 0; i < 48; ++i)
        {
            const auto ca = da.getPixelColour((a.getWidth() - 1) * i / 47, (a.getHeight() - 1) * j / 47);
            const auto cb = db.getPixelColour((b.getWidth() - 1) * i / 47, (b.getHeight() - 1) * j / 47);
            sum += std::abs(ca.getRed() - cb.getRed()) + std::abs(ca.getGreen() - cb.getGreen()) +
                   std::abs(ca.getBlue() - cb.getBlue());
        }
    return sum / (48.0 * 48.0 * 3.0);
}

/// DIB de 32 bits de arriba abajo sobre un DC de memoria.
class DibSurface
{
public:
    DibSurface(int width, int height) : width_(width), height_(height)
    {
        screen_ = GetDC(nullptr);
        dc_ = CreateCompatibleDC(screen_);
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = width;
        info.bmiHeader.biHeight = -height;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        bitmap_ = CreateDIBSection(screen_, &info, DIB_RGB_COLORS, &bits_, nullptr, 0);
        previous_ = SelectObject(dc_, bitmap_);
    }

    ~DibSurface()
    {
        SelectObject(dc_, previous_);
        DeleteObject(bitmap_);
        DeleteDC(dc_);
        ReleaseDC(nullptr, screen_);
    }

    DibSurface(const DibSurface&) = delete;
    DibSurface& operator=(const DibSurface&) = delete;

    HDC dc() const noexcept
    {
        return dc_;
    }

    /// Copia a una juce::Image de software (BGRA en memoria en los dos), sin las `cropTop` primeras filas.
    juce::Image toImage(int cropTop) const
    {
        const int height = height_ - cropTop;
        if (bits_ == nullptr || height <= 0 || width_ <= 0)
            return {};
        juce::Image image(juce::Image::ARGB, width_, height, false, juce::SoftwareImageType());
        juce::Image::BitmapData data(image, juce::Image::BitmapData::writeOnly);
        const auto* source = static_cast<const std::uint8_t*>(bits_);
        for (int y = 0; y < height; ++y)
        {
            auto* line = data.getLinePointer(y);
            std::memcpy(line, source + static_cast<std::size_t>(y + cropTop) * static_cast<std::size_t>(width_) * 4,
                        static_cast<std::size_t>(width_) * 4);
            for (int x = 0; x < width_; ++x)
                line[x * 4 + 3] = 255;
        }
        return image;
    }

private:
    int width_ = 0;
    int height_ = 0;
    HDC screen_ = nullptr;
    HDC dc_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ previous_ = nullptr;
    void* bits_ = nullptr;
};

enum class Method
{
    PrintFull,    ///< PrintWindow(PW_CLIENTONLY | PW_RENDERFULLCONTENT): lo que DWM tiene compuesto
    PrintClassic, ///< PrintWindow(PW_CLIENTONLY): WM_PRINT / WM_PRINTCLIENT, lo que la ventana sepa pintar en un DC
    BitBlt,       ///< BitBlt del DC del área cliente
    Snapshot      ///< juce::Component::createComponentSnapshot del AudioProcessorEditor (sólo editores JUCE)
};

const char* methodName(Method method)
{
    switch (method)
    {
    case Method::PrintFull:
        return "PrintWindow(PW_RENDERFULLCONTENT)";
    case Method::PrintClassic:
        return "PrintWindow(clasico)";
    case Method::BitBlt:
        return "BitBlt(DC de la ventana)";
    case Method::Snapshot:
        return "createComponentSnapshot";
    }
    return "?";
}

struct Grab
{
    juce::Image image;
    double apiMs = 0.0;  ///< la llamada de captura
    double copyMs = 0.0; ///< a juce::Image de software
    double cpuMs = 0.0;  ///< CPU de este hilo en total
    bool apiOk = false;
};

constexpr UINT kPwClientOnly = 0x1;
constexpr UINT kPwRenderFullContent = 0x2;

Grab grabWindow(Method method, HWND window, int cropTop)
{
    Grab grab;
    RECT client{};
    GetClientRect(window, &client);
    const int width = client.right - client.left;
    const int height = client.bottom - client.top;
    if (width <= 0 || height <= 0)
        return grab;
    const double cpu0 = threadCpuMs();
    DibSurface surface(width, height);
    const auto start = Clock::now();
    if (method == Method::BitBlt)
    {
        HDC source = GetDC(window);
        grab.apiOk = ::BitBlt(surface.dc(), 0, 0, width, height, source, 0, 0, SRCCOPY | CAPTUREBLT) != 0;
        ReleaseDC(window, source);
    }
    else
    {
        const UINT flags = method == Method::PrintFull ? (kPwClientOnly | kPwRenderFullContent) : kPwClientOnly;
        grab.apiOk = PrintWindow(window, surface.dc(), flags) != 0;
    }
    GdiFlush();
    grab.apiMs = msSince(start);
    const auto copyStart = Clock::now();
    grab.image = surface.toImage(cropTop);
    grab.copyMs = msSince(copyStart);
    grab.cpuMs = threadCpuMs() - cpu0;
    return grab;
}

Grab grabSnapshot(juce::Component& editor, float scale)
{
    Grab grab;
    const double cpu0 = threadCpuMs();
    const auto start = Clock::now();
    const auto native = editor.createComponentSnapshot(editor.getLocalBounds(), true, scale);
    grab.apiMs = msSince(start);
    grab.apiOk = native.isValid();
    const auto copyStart = Clock::now();
    grab.image = juce::SoftwareImageType().convert(native);
    grab.copyMs = msSince(copyStart);
    grab.cpuMs = threadCpuMs() - cpu0;
    return grab;
}

juce::Component* topLevelFor(void* handle)
{
    auto& desktop = juce::Desktop::getInstance();
    for (int i = 0; i < desktop.getNumComponents(); ++i)
        if (auto* component = desktop.getComponent(i); component != nullptr && component->getWindowHandle() == handle)
            return component;
    return nullptr;
}

juce::Component* findProcessorEditor(juce::Component* root)
{
    if (root == nullptr)
        return nullptr;
    if (dynamic_cast<juce::AudioProcessorEditor*>(root) != nullptr)
        return root;
    for (auto* child : root->getChildren())
        if (auto* found = findProcessorEditor(child))
            return found;
    return nullptr;
}

struct Encoded
{
    int width = 0;
    int height = 0;
    double scaleMs = 0.0;
    double pngMs = 0.0;
    double jpegMs = 0.0;
    double cpuMs = 0.0;
    std::size_t pngBytes = 0;
    std::size_t jpegBytes = 0;
    std::size_t jpegBase64 = 0;
    juce::MemoryBlock png;
    juce::MemoryBlock jpeg;
};

/// Reduce a `maxWidth` px de ancho (alta calidad) y codifica en PNG y JPEG 80.
Encoded encodeThumb(const juce::Image& full, int maxWidth)
{
    Encoded out;
    if (!full.isValid())
        return out;
    const double cpu0 = threadCpuMs();
    out.width = std::min(maxWidth, full.getWidth());
    out.height = std::max(1, static_cast<int>(std::lround(static_cast<double>(full.getHeight()) * out.width /
                                                          static_cast<double>(full.getWidth()))));
    auto start = Clock::now();
    const auto thumb = full.rescaled(out.width, out.height, juce::Graphics::highResamplingQuality);
    out.scaleMs = msSince(start);

    start = Clock::now();
    {
        juce::MemoryOutputStream stream;
        juce::PNGImageFormat png;
        png.writeImageToStream(thumb, stream);
        out.png = stream.getMemoryBlock();
    }
    out.pngMs = msSince(start);

    start = Clock::now();
    {
        juce::MemoryOutputStream stream;
        juce::JPEGImageFormat jpeg;
        jpeg.setQuality(0.8f);
        jpeg.writeImageToStream(thumb, stream);
        out.jpeg = stream.getMemoryBlock();
    }
    out.jpegMs = msSince(start);
    out.pngBytes = out.png.getSize();
    out.jpegBytes = out.jpeg.getSize();
    out.jpegBase64 = static_cast<std::size_t>(juce::Base64::toBase64(out.jpeg.getData(), out.jpeg.getSize()).length());
    out.cpuMs = threadCpuMs() - cpu0;
    return out;
}

//======================================================================================================================
// Editor JUCE de prueba que pinta (el editor de TestPlugin es un componente vacío)
//======================================================================================================================
std::atomic<int> g_spikePaints{0};

/// 800x480 con degradado, 48 «mandos» con texto y un medidor animado a 30 Hz (coste de pintado de un editor real).
class SpikeEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit SpikeEditor(juce::AudioProcessor& processor) : juce::AudioProcessorEditor(processor)
    {
        setOpaque(true);
        setSize(800, 480);
        startTimerHz(30);
    }

    ~SpikeEditor() override
    {
        stopTimer();
    }

    void paint(juce::Graphics& g) override
    {
        g_spikePaints.fetch_add(1);
        g.setGradientFill(juce::ColourGradient(juce::Colour(0xff1d3557), 0.0f, 0.0f, juce::Colour(0xffe63946),
                                               static_cast<float>(getWidth()), static_cast<float>(getHeight()), false));
        g.fillAll();
        for (int i = 0; i < 48; ++i)
        {
            const auto cell = juce::Rectangle<float>(20.0f + static_cast<float>(i % 8) * 95.0f,
                                                     20.0f + static_cast<float>(i / 8) * 68.0f, 60.0f, 60.0f);
            g.setColour(juce::Colours::white.withAlpha(0.85f));
            g.drawEllipse(cell.reduced(6.0f), 2.0f);
            g.setColour(juce::Colour(0xfff1faee));
            g.fillEllipse(cell.reduced(18.0f));
            g.setColour(juce::Colours::black);
            g.drawText(juce::String(i), cell.toNearestInt(), juce::Justification::centred);
        }
        g.setColour(juce::Colours::lime);
        g.fillRect(20, getHeight() - 30, static_cast<int>(phase_ * static_cast<double>(getWidth() - 40)), 12);
    }

private:
    void timerCallback() override
    {
        phase_ = std::fmod(phase_ + 0.02, 1.0);
        repaint();
    }

    double phase_ = 0.0;
};

class SpikePlugin final : public juce::AudioPluginInstance
{
public:
    SpikePlugin()
        : juce::AudioPluginInstance(BusesProperties()
                                        .withInput("In", juce::AudioChannelSet::stereo(), true)
                                        .withOutput("Out", juce::AudioChannelSet::stereo(), true))
    {
    }

    void fillInPluginDescription(juce::PluginDescription& description) const override
    {
        description.name = "WS086 Spike";
        description.pluginFormatName = "Spike";
        description.manufacturerName = "BacklineDSP";
        description.fileOrIdentifier = "ws086.spike";
        description.numInputChannels = 2;
        description.numOutputChannels = 2;
    }

    const juce::String getName() const override
    {
        return "WS086 Spike";
    }

    void prepareToPlay(double, int) override
    {
    }

    void releaseResources() override
    {
    }

    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override
    {
    }

    double getTailLengthSeconds() const override
    {
        return 0.0;
    }

    bool acceptsMidi() const override
    {
        return false;
    }

    bool producesMidi() const override
    {
        return false;
    }

    juce::AudioProcessorEditor* createEditor() override
    {
        return new SpikeEditor(*this);
    }

    bool hasEditor() const override
    {
        return true;
    }

    int getNumPrograms() override
    {
        return 1;
    }

    int getCurrentProgram() override
    {
        return 0;
    }

    void setCurrentProgram(int) override
    {
    }

    const juce::String getProgramName(int) override
    {
        return {};
    }

    void changeProgramName(int, const juce::String&) override
    {
    }

    void getStateInformation(juce::MemoryBlock&) override
    {
    }

    void setStateInformation(const void*, int) override
    {
    }
};

std::unique_ptr<PluginInstance> loadSpikeJuce()
{
    auto description = test::testPluginDescription();
    description.ref.uid = "ws086.spike";
    description.ref.name = "WS086 Spike (editor JUCE)";
    return wrapJucePlugin(std::make_unique<SpikePlugin>(), description, "juce.spike");
}

std::unique_ptr<PluginInstance> loadTestClap()
{
    auto format = createClapFormat();
    const auto descriptions = format->describeFile(fs::path(WS_TEST_CLAP).lexically_normal());
    REQUIRE_FALSE(descriptions.empty());
    // Sólo la variante con sidechain expone clap.gui (TestClapPlugin.cpp, get_extension).
    auto it = std::find_if(descriptions.begin(), descriptions.end(),
                           [](const PluginDescription& d) { return d.ref.uid == kWsTestClapSidechainId; });
    if (it == descriptions.end())
        it = descriptions.begin();
    std::unique_ptr<PluginInstance> created;
    format->instantiate(*it, kStereo64,
                        [&](std::unique_ptr<PluginInstance> instance, std::string) { created = std::move(instance); });
    REQUIRE(created != nullptr);
    return created;
}

struct RealPlugin
{
    std::unique_ptr<PluginInstance> instance;
    PluginDescription description;
    std::string error;
    double loadMs = 0.0;
};

RealPlugin loadReal(PluginFormat& format, const fs::path& path)
{
    RealPlugin loaded;
    if (!fs::exists(path))
    {
        loaded.error = "no existe " + path.string();
        return loaded;
    }
    const auto start = Clock::now();
    const auto descriptions = format.describeFile(path);
    if (descriptions.empty())
    {
        loaded.error = "describeFile sin clases";
        return loaded;
    }
    loaded.description = descriptions.front();
    format.instantiate(loaded.description, kStereo64,
                       [&](std::unique_ptr<PluginInstance> instance, std::string error)
                       {
                           loaded.instance = std::move(instance);
                           loaded.error = std::move(error);
                       });
    loaded.loadMs = msSince(start);
    if (loaded.instance != nullptr &&
        !loaded.instance->prepare(ProcessSetup{48000.0, 64, 2, loaded.description.sidechainChannels}))
        loaded.error = "prepare falló";
    return loaded;
}

//======================================================================================================================
// Recorrido de medidas de un editor
//======================================================================================================================
struct MethodResult
{
    double apiMedian = 0.0;
    double apiMax = 0.0;
    double copyMedian = 0.0;
    double cpuMedian = 0.0;
    bool apiOk = false;
    Look look;
    double diff = -1.0;
    juce::Image last;
};

MethodResult measureMethod(ScopedJuceRuntime& runtime, Method method, HWND window, int cropTop, juce::Component* editor,
                           float scale, const juce::Image& reference, int repeats)
{
    MethodResult result;
    std::vector<double> api;
    std::vector<double> copy;
    std::vector<double> cpu;
    for (int i = 0; i < repeats; ++i)
    {
        const auto grab =
            method == Method::Snapshot ? grabSnapshot(*editor, scale) : grabWindow(method, window, cropTop);
        api.push_back(grab.apiMs);
        copy.push_back(grab.copyMs);
        cpu.push_back(grab.cpuMs);
        result.apiOk = grab.apiOk;
        result.last = grab.image;
        runtime.runFor(20);
    }
    result.apiMedian = median(api);
    result.apiMax = maxOf(api);
    result.copyMedian = median(copy);
    result.cpuMedian = median(cpu);
    result.look = look(result.last);
    result.diff = difference(result.last, reference);
    return result;
}

std::string resultText(const MethodResult& r)
{
    return std::string("api med=") + fixed(r.apiMedian, 2) + " max=" + fixed(r.apiMax, 2) +
           " ms | copia=" + fixed(r.copyMedian, 2) + " ms | cpu hilo med=" + fixed(r.cpuMedian, 2) +
           " ms | ok=" + (r.apiOk ? "si" : "no") + " | " + r.look.verdict + " (" + std::to_string(r.look.distinct) +
           " colores, luma " + fixed(r.look.meanLuma, 0) + ") | dif. con la referencia=" + fixed(r.diff, 1) + " | " +
           std::to_string(r.last.getWidth()) + "x" + std::to_string(r.last.getHeight());
}

/// Módulo donde arranca un hilo (NtQueryInformationThread, ThreadQuerySetWin32StartAddress) y su descripción.
std::string threadLabel(HANDLE thread)
{
    std::string label;
    PWSTR description = nullptr;
    if (SUCCEEDED(GetThreadDescription(thread, &description)) && description != nullptr)
    {
        for (const wchar_t* c = description; *c != L'\0'; ++c)
            label.push_back(*c < 128 ? static_cast<char>(*c) : '?');
        LocalFree(description);
    }
    using QueryThread = LONG(WINAPI*)(HANDLE, int, PVOID, ULONG, PULONG);
    static const auto query =
        reinterpret_cast<QueryThread>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread"));
    void* start = nullptr;
    if (query != nullptr && query(thread, 9 /* ThreadQuerySetWin32StartAddress */, &start, sizeof(start), nullptr) == 0)
    {
        HMODULE module = nullptr;
        wchar_t path[MAX_PATH]{};
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               static_cast<LPCWSTR>(start), &module) != 0 &&
            GetModuleFileNameW(module, path, MAX_PATH) != 0)
        {
            const auto name = fs::path(path).filename().wstring();
            std::string narrow;
            for (const auto c : name)
                narrow.push_back(c < 128 ? static_cast<char>(c) : '?');
            const auto offset =
                static_cast<std::uintptr_t>(static_cast<const char*>(start) - reinterpret_cast<const char*>(module));
            std::ostringstream text;
            text << narrow << "+0x" << std::hex << offset;
            label += (label.empty() ? "" : " ") + text.str();
        }
    }
    return label.empty() ? "?" : label;
}

/// CPU por hilo del proceso (ms) en este instante.
std::vector<std::pair<DWORD, double>> threadCpuSnapshot()
{
    std::vector<std::pair<DWORD, double>> out;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return out;
    THREADENTRY32 entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL ok = Thread32First(snapshot, &entry); ok != 0; ok = Thread32Next(snapshot, &entry))
    {
        if (entry.th32OwnerProcessID != GetCurrentProcessId())
            continue;
        HANDLE thread = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ThreadID);
        if (thread == nullptr)
            continue;
        ULONG64 cycles = 0;
        if (QueryThreadCycleTime(thread, &cycles) != 0)
            out.emplace_back(entry.th32ThreadID, static_cast<double>(cycles) / cyclesPerMs());
        CloseHandle(thread);
    }
    CloseHandle(snapshot);
    return out;
}

/// CPU del proceso durante `milliseconds` bombeando mensajes, con el desglose de los hilos que más consumen.
double cpuPercentOver(ScopedJuceRuntime& runtime, int milliseconds, std::string* breakdown = nullptr)
{
    const auto threadsBefore = threadCpuSnapshot();
    const double cpu0 = processCpuMs(GetCurrentProcess());
    const double main0 = threadCpuMs();
    const auto start = Clock::now();
    runtime.runFor(milliseconds);
    const double wall = msSince(start);
    const double mainMs = threadCpuMs() - main0;
    const double percent = 100.0 * (processCpuMs(GetCurrentProcess()) - cpu0) / wall;
    if (breakdown != nullptr)
    {
        std::vector<std::pair<double, DWORD>> deltas;
        for (const auto& [id, after] : threadCpuSnapshot())
        {
            double before = 0.0;
            for (const auto& [id0, value] : threadsBefore)
                if (id0 == id)
                    before = value;
            deltas.emplace_back(after - before, id);
        }
        std::sort(deltas.rbegin(), deltas.rend());
        std::ostringstream text;
        text << "main " << fixed(100.0 * mainMs / wall) << " %";
        for (std::size_t i = 0; i < deltas.size() && i < 3; ++i)
        {
            HANDLE thread = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, deltas[i].second);
            const std::string label = thread != nullptr ? threadLabel(thread) : std::string("?");
            if (thread != nullptr)
                CloseHandle(thread);
            text << " | hilo " << deltas[i].second << (deltas[i].second == GetCurrentThreadId() ? " (main)" : "") << " "
                 << fixed(100.0 * deltas[i].first / wall) << " % [" << label << "]";
        }
        *breakdown = text.str();
    }
    return percent;
}

/// Sondea con PrintWindow(PW_RENDERFULLCONTENT) hasta una imagen con contenido estable (dos seguidas, diferencia < 3).
std::pair<double, double> waitForContent(ScopedJuceRuntime& runtime, HWND window, int cropTop, Clock::time_point since,
                                         double limitMs, int& polls)
{
    juce::Image previous;
    double firstAny = -1.0;
    polls = 0;
    while (msSince(since) < limitMs)
    {
        runtime.runFor(50);
        const auto grab = grabWindow(Method::PrintFull, window, cropTop);
        ++polls;
        if (!look(grab.image).hasContent())
            continue;
        if (firstAny < 0.0)
            firstAny = msSince(since);
        if (previous.isValid() && difference(previous, grab.image) < 3.0)
            return {firstAny, msSince(since)};
        previous = grab.image;
    }
    return {firstAny, -1.0};
}

/// Abre el editor de `instance` fuera del escritorio y mide (ver la cabecera). false si la guarda lo impidió.
bool exercise(ScopedJuceRuntime& runtime, const std::string& label, PluginInstance& instance,
              const std::function<int()>& paints)
{
    JucePluginEditorHost host([&](PluginId id) -> PluginInstance* { return id == PluginId{1} ? &instance : nullptr; });
    host.setDisplayProvider(spikeDisplays);
    runtime.runFor(200);
    const auto modulesBefore = graphicsModules();
    const auto memoryBefore = processMemory();

    if (const auto blocker = test::windowTestBlocker(); !blocker.empty())
    {
        report(label + " | no se abre el editor: " + blocker);
        return false;
    }
    const auto foregroundBefore = test::foregroundPid();
    const auto openStart = Clock::now();
    const auto shown = host.open(PluginId{1}, offscreen(50, 50), EditorFocus{false, 0});
    const double openMs = msSince(openStart);
    if (!shown.ok)
    {
        report(label + " | open falló");
        return true;
    }
    auto* window = static_cast<HWND>(host.nativeWindowHandle(PluginId{1}));
    REQUIRE(window != nullptr);
    CHECK(outsideRealDesktop(window));
    const double scale = static_cast<double>(GetDpiForWindow(window)) / 96.0;
    const int cropTop = static_cast<int>(std::lround(kEditorHostBarHeight * scale));
    RECT client{};
    GetClientRect(window, &client);
    RECT onScreen{};
    GetWindowRect(window, &onScreen);
    report(label + " | open=" + fixed(openMs) + " ms | cliente " + std::to_string(client.right) + "x" +
           std::to_string(client.bottom) + " px fisicos en (" + std::to_string(onScreen.left) + "," +
           std::to_string(onScreen.top) + "), fuera de toda pantalla real=" +
           (outsideRealDesktop(window) ? "si" : "NO") + " | escala " + fixed(scale, 2) + " | primer plano " +
           (test::foregroundPid() == foregroundBefore ? "sin cambios" : "CAMBIO") + " (activaciones devueltas " +
           std::to_string(host.refusedActivations(PluginId{1})) + ")");

    int polls = 0;
    const auto [firstAny, stable] = waitForContent(runtime, window, cropTop, openStart, 5000.0, polls);
    const auto memoryOpen = processMemory();
    report(label + " | primera imagen con contenido a " + fixed(firstAny, 0) + " ms y estable a " + fixed(stable, 0) +
           " ms desde open (sondeo cada 50 ms, " + std::to_string(polls) + " capturas; -1 = no llegó en 5 s)");
    runtime.runFor(300);

    const auto reference = grabWindow(Method::PrintFull, window, cropTop).image;
    auto* editor = findProcessorEditor(topLevelFor(window));
    std::vector<Method> methods{Method::PrintFull, Method::PrintClassic, Method::BitBlt};
    if (editor != nullptr)
        methods.push_back(Method::Snapshot);
    for (const auto method : methods)
    {
        const auto r =
            measureMethod(runtime, method, window, cropTop, editor, static_cast<float>(scale), reference, kRepeats);
        report(label + " | visible | " + methodName(method) + " | " + resultText(r));
    }

    const auto out = pathFromUtf8(getEnv("WS086_OUT"));
    for (const int width : {320, 96})
    {
        const auto e = encodeThumb(reference, width);
        report(label + " | miniatura " + std::to_string(e.width) + "x" + std::to_string(e.height) +
               " | reducir=" + fixed(e.scaleMs, 2) + " ms | PNG=" + fixed(e.pngMs, 2) + " ms " +
               std::to_string(e.pngBytes) + " B | JPEG80=" + fixed(e.jpegMs, 2) + " ms " + std::to_string(e.jpegBytes) +
               " B (base64 " + std::to_string(e.jpegBase64) + " B) | cpu hilo=" + fixed(e.cpuMs, 2) + " ms | origen " +
               std::to_string(reference.getWidth()) + "x" + std::to_string(reference.getHeight()));
        if (width == 320 && !out.empty())
        {
            fs::create_directories(out);
            writeBytes(out / (fileSafe(label) + "-320.jpg"), e.jpeg);
            writeBytes(out / (fileSafe(label) + "-320.png"), e.png);
        }
    }
    {
        // La reducción y la codificación no necesitan main: en otro hilo, sobre una copia.
        const auto copy = reference.createCopy();
        Encoded e;
        const auto start = Clock::now();
        std::thread worker([&] { e = encodeThumb(copy, 320); });
        worker.join();
        report(label + " | miniatura 320 en otro hilo: " + fixed(msSince(start), 2) + " ms en total, " +
               std::to_string(e.jpegBytes) + " B JPEG");
    }
    {
        OtherProcessCpu dwm(L"dwm.exe");
        const double dwm0 = dwm.ms();
        const double cpu0 = processCpuMs(GetCurrentProcess());
        const auto start = Clock::now();
        constexpr int kBurst = 20;
        for (int i = 0; i < kBurst; ++i)
            (void)grabWindow(Method::PrintFull, window, cropTop);
        const double wall = msSince(start);
        const double dwm1 = dwm.ms();
        report(label + " | rafaga de " + std::to_string(kBurst) + " PrintWindow(PW_RENDERFULLCONTENT): " +
               fixed(wall / kBurst, 2) + " ms/captura de pared | CPU proceso " +
               fixed((processCpuMs(GetCurrentProcess()) - cpu0) / kBurst, 2) + " ms/captura | CPU dwm.exe " +
               (dwm0 >= 0.0 && dwm1 >= 0.0 ? fixed((dwm1 - dwm0) / kBurst, 2) + " ms/captura"
                                           : std::string("no legible")) +
               " (granularidad 15,6 ms: media de la ráfaga)");
    }

    const int paints0 = paints ? paints() : 0;
    std::string visibleThreads;
    const double visibleCpu = cpuPercentOver(runtime, 3000, &visibleThreads);
    const int visiblePaints = paints ? paints() - paints0 : -1;

    host.hide(PluginId{1});
    runtime.runFor(300);
    // CPU oculta antes de cualquier captura de la ventana oculta, y después.
    std::string hiddenThreadsBefore;
    const double hiddenCpuBefore = cpuPercentOver(runtime, 2000, &hiddenThreadsBefore);
    for (const auto method : methods)
    {
        const auto r = measureMethod(runtime, method, window, cropTop, editor, static_cast<float>(scale), reference, 3);
        report(label + " | OCULTA | " + methodName(method) + " | " + resultText(r));
    }
    const int paints1 = paints ? paints() : 0;
    std::string hiddenThreads;
    const double hiddenCpu = cpuPercentOver(runtime, 3000, &hiddenThreads);
    const int hiddenPaints = paints ? paints() - paints1 : -1;
    report(label + " | CPU del proceso: visible fuera del escritorio 3 s=" + fixed(visibleCpu) +
           " % | oculta 2 s antes de capturarla=" + fixed(hiddenCpuBefore) + " % | oculta 3 s tras capturarla=" +
           fixed(hiddenCpu) + " % de un núcleo | repintados del editor: visible=" + std::to_string(visiblePaints) +
           " oculta=" + std::to_string(hiddenPaints) + " (-1 = sin contador)");
    report(label + " | hilos visible: " + visibleThreads);
    report(label + " | hilos oculta antes de capturar: " + hiddenThreadsBefore);
    report(label + " | hilos oculta tras capturar: " + hiddenThreads);

    if (const auto blocker = test::windowTestBlocker(); !blocker.empty())
        report(label + " | no se vuelve a mostrar: " + blocker);
    else
    {
        const auto showStart = Clock::now();
        host.show(PluginId{1}, EditorFocus{false, 0});
        const double showMs = msSince(showStart);
        int showPolls = 0;
        const auto [showAny, showStable] = waitForContent(runtime, window, cropTop, showStart, 3000.0, showPolls);
        std::string shownThreads;
        const double shownCpu = cpuPercentOver(runtime, 1500, &shownThreads);
        report(label + " | volver a mostrar oculta: show=" + fixed(showMs) + " ms | contenido a " + fixed(showAny, 0) +
               " ms, estable a " + fixed(showStable, 0) + " ms | CPU 1,5 s después=" + fixed(shownCpu) + " % (" +
               shownThreads + ")");
    }

    const auto closeStart = Clock::now();
    host.close(PluginId{1});
    const double closeMs = msSince(closeStart);
    runtime.runFor(300);
    const auto memoryAfter = processMemory();
    const auto modulesAfter = graphicsModules();
    std::vector<std::string> added;
    for (const auto& module : modulesAfter)
        if (std::find(modulesBefore.begin(), modulesBefore.end(), module) == modulesBefore.end())
            added.push_back(module);
    report(label + " | close=" + fixed(closeMs) + " ms | RAM antes " + memoryText(memoryBefore) + " | con editor " +
           memoryText(memoryOpen) + " | tras cerrar " + memoryText(memoryAfter));
    report(label + " | modulos graficos: antes " + joined(modulesBefore) + " | nuevos con el editor " + joined(added));
    if (foregroundBefore != test::thisPid())
        CHECK(test::foregroundPid() != test::thisPid()); // no se robó el primer plano
    return true;
}
} // namespace

//======================================================================================================================
// Casos
//======================================================================================================================
TEST_CASE("ws086 spike: thumbnail of an in-process JUCE editor", "[.ws086-spike][capture][juce]")
{
    requireWindowsAllowed();
    ScopedJuceRuntime runtime;
    report("pid=" + std::to_string(test::thisPid()) + " | ciclos/ms=" + fixed(cyclesPerMs(), 0) +
           " | modulos graficos al empezar: " + joined(graphicsModules()));
    auto plugin = loadSpikeJuce();
    REQUIRE(plugin != nullptr);
    if (!exercise(runtime, "JUCE spike 800x480", *plugin, [] { return g_spikePaints.load(); }))
        SKIP("guarda de ventanas: " << test::windowTestBlocker());
}

TEST_CASE("ws086 spike: thumbnail of the ws-test.clap editor", "[.ws086-spike][capture][clap]")
{
    requireWindowsAllowed();
    ScopedJuceRuntime runtime;
    auto plugin = loadTestClap();
    if (!exercise(runtime, "ws-test.clap", *plugin, {}))
        SKIP("guarda de ventanas: " << test::windowTestBlocker());
}

TEST_CASE("ws086 spike: thumbnails of installed VST3 and CLAP editors", "[.ws086-spike][capture][real]")
{
    if (getEnv("WS_PLUGIN_TESTS") != "1")
        SKIP("WS_PLUGIN_TESTS != 1: plugins reales desactivados");
    requireWindowsAllowed();
    ScopedJuceRuntime runtime;
    const auto vst3Dir = pathFromUtf8(envOr("WS_PLUGIN_TESTS_VST3_DIR", "C:/Program Files/Common Files/VST3"));
    const auto clapDir = pathFromUtf8(envOr("WS_PLUGIN_TESTS_CLAP_DIR", "C:/Program Files/Common Files/CLAP"));
    struct Item
    {
        std::string label;
        fs::path path;
        bool clap;
    };
    std::vector<Item> items;
    namespace allow = backlinedsp::test::real_plugins; // WS-255
    const auto vst3Names = getEnv("WS086_VST3").empty() ? allow::allowedVst3() : splitList(getEnv("WS086_VST3"));
    for (const auto& name : vst3Names)
        if (allow::allowed(name, allow::Format::Vst3))
            items.push_back({name + " (VST3)", vst3Dir / pathFromUtf8(name + ".vst3"), false});
        else
            report(allow::rejection(name));
    for (const auto& name : splitList(envOr("WS086_CLAP", "")))
        if (allow::allowed(name, allow::Format::Clap))
            items.push_back({name + " (CLAP)", clapDir / pathFromUtf8(name + ".clap"), true});
        else
            report(allow::rejection(name));

    for (const auto& item : items)
    {
        auto format = item.clap ? createClapFormat() : createJuceVst3Format();
        auto loaded = loadReal(*format, item.path);
        if (!loaded.error.empty() || loaded.instance == nullptr || !loaded.instance->hasEditor())
        {
            report(item.label + " | se omite: " + (loaded.error.empty() ? std::string("sin editor") : loaded.error));
            continue;
        }
        report(item.label + " | cargado en " + fixed(loaded.loadMs) + " ms | " + loaded.description.ref.vendor + " " +
               loaded.description.ref.version);
        const bool opened = exercise(runtime, item.label, *loaded.instance, {});
        loaded.instance->release();
        loaded.instance.reset();
        runtime.runFor(300);
        if (!opened)
            SKIP("guarda de ventanas en " << item.label << ": " << test::windowTestBlocker());
    }
}

//======================================================================================================================
// (ii) Reparentado entre procesos: la ventana de editor de un proceso «motor» (hijo) dentro de una ventana de la «app»
// (este proceso). Mide SetParent, la colocación que hace después el motor (JUCE cree que sigue siendo de nivel
// superior), DestroyWindow de la app con el motor colgado y qué le pasa a la ventana del motor. También registra una
// miniatura viva de DWM entre procesos (DwmRegisterThumbnail) como alternativa sin captura.
//======================================================================================================================
namespace
{
struct PlacementEvents final : EditorListener
{
    void onEditorAction(PluginId, EditorAction) override
    {
    }

    void onEditorChanged(PluginId, EditorVisibility, const EditorPlacement& placement) override
    {
        last = placement;
        ++count;
    }

    EditorPlacement last;
    int count = 0;
};

/// ¿Está `upper` por encima de `lower` en el orden Z (las dos de nivel superior)?
bool isAbove(HWND upper, HWND lower)
{
    for (HWND w = GetWindow(upper, GW_HWNDNEXT); w != nullptr; w = GetWindow(w, GW_HWNDNEXT))
        if (w == lower)
            return true;
    return false;
}

/// Ventana de la «app»: emergente sin activación, fuera del escritorio, con WS_CLIPCHILDREN.
HWND createAppWindow(int x, int y, int width, int height)
{
    static const wchar_t* kClass = L"WS086SpikeApp";
    static bool registered = false;
    if (!registered)
    {
        WNDCLASSEXW windowClass{};
        windowClass.cbSize = sizeof(windowClass);
        windowClass.lpfnWndProc = DefWindowProcW;
        windowClass.hInstance = GetModuleHandleW(nullptr);
        windowClass.hbrBackground = static_cast<HBRUSH>(GetStockObject(DKGRAY_BRUSH));
        windowClass.lpszClassName = kClass;
        registered = RegisterClassExW(&windowClass) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
    }
    HWND window = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, kClass, L"ws086 app", WS_POPUP | WS_CLIPCHILDREN,
                                  x, y, width, height, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (window != nullptr)
        ShowWindow(window, SW_SHOWNA);
    return window;
}

std::string dpiText(HWND window)
{
    const auto context = GetWindowDpiAwarenessContext(window);
    const char* awareness = AreDpiAwarenessContextsEqual(context, DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) ? "PMv2"
                            : AreDpiAwarenessContextsEqual(context, DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE)  ? "PMv1"
                            : AreDpiAwarenessContextsEqual(context, DPI_AWARENESS_CONTEXT_SYSTEM_AWARE)       ? "system"
                            : AreDpiAwarenessContextsEqual(context, DPI_AWARENESS_CONTEXT_UNAWARE) ? "unaware"
                                                                                                   : "otro";
    return std::string(awareness) + " " + std::to_string(GetDpiForWindow(window)) + " dpi";
}

bool waitForFile(ScopedJuceRuntime& runtime, const fs::path& file, int milliseconds)
{
    const auto start = Clock::now();
    while (msSince(start) < milliseconds)
    {
        if (fs::exists(file))
            return true;
        runtime.runFor(20);
    }
    return fs::exists(file);
}
} // namespace

TEST_CASE("ws086 spike: cross-process SetParent of an engine editor window", "[.ws086-spike][reparent]")
{
    requireWindowsAllowed();
    ScopedJuceRuntime runtime;
    const auto dir = fs::temp_directory_path() / ("ws086-reparent-" + std::to_string(test::thisPid()));
    std::error_code ignored;
    fs::remove_all(dir, ignored);
    fs::create_directories(dir);
    const auto exe = juce::File::getSpecialLocation(juce::File::currentExecutableFile);

    requireWindowsAllowed(); // el hijo abre su ventana (y vuelve a comprobarlo)
    _putenv_s("WS086_CHILD_DIR", dir.string().c_str());
    juce::ChildProcess child;
    const bool started = child.start(juce::StringArray{exe.getFullPathName(), kChildName},
                                     juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr);
    _putenv_s("WS086_CHILD_DIR", "");
    REQUIRE(started);
    struct KillOnExit
    {
        juce::ChildProcess& process;
        ~KillOnExit()
        {
            if (process.isRunning())
                process.kill();
        }
    } killOnExit{child};

    std::string text;
    for (int i = 0; i < 300 && text.empty(); ++i)
    {
        runtime.runFor(50);
        text = readText(dir / "hwnd.txt");
    }
    if (text.empty() || text.rfind("blocked", 0) == 0)
    {
        child.kill();
        SKIP("el hijo no abrió su ventana: " << (text.empty() ? std::string("sin respuesta en 15 s") : text));
    }
    std::istringstream fields(text);
    unsigned long long topValue = 0;
    unsigned long long parentValue = 0;
    unsigned long childPid = 0;
    fields >> topValue >> parentValue >> childPid;
    auto* engineTop = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(topValue));
    REQUIRE(IsWindow(engineTop) != 0);
    DWORD ownerPid = 0;
    GetWindowThreadProcessId(engineTop, &ownerPid);
    CHECK(ownerPid == childPid);
    CHECK(outsideRealDesktop(engineTop));
    RECT engineRect{};
    GetWindowRect(engineTop, &engineRect);
    report("reparent | ventana del motor " + hexOf(engineTop) + " (pid " + std::to_string(childPid) + ") en (" +
           std::to_string(engineRect.left) + "," + std::to_string(engineRect.top) + ") " +
           std::to_string(engineRect.right - engineRect.left) + "x" +
           std::to_string(engineRect.bottom - engineRect.top) + " | " + dpiText(engineTop));

    // La «app»: más a la derecha, también fuera de toda pantalla real.
    HWND app = createAppWindow(engineRect.right + 400, engineRect.top, 1000, 800);
    REQUIRE(app != nullptr);
    struct DestroyOnExit
    {
        HWND& window;
        ~DestroyOnExit()
        {
            if (window != nullptr && IsWindow(window) != 0)
                DestroyWindow(window);
        }
    } destroyOnExit{app};
    CHECK(outsideRealDesktop(app));
    report("reparent | ventana de la app " + hexOf(app) + " (pid " + std::to_string(test::thisPid()) + ") | " +
           dpiText(app));
    const auto foregroundBefore = test::foregroundPid();

    // Colocación coordinada sin parentesco (lo actual, ADR-0003): la app mueve la ventana del motor directamente, a la
    // vez que la suya (DeferWindowPos), y la deja justo encima de la suya en el orden Z sin activarla.
    {
        RECT appRect{};
        GetWindowRect(app, &appRect);
        GetWindowRect(engineTop, &engineRect);
        auto start = Clock::now();
        HDWP batch = BeginDeferWindowPos(2);
        if (batch != nullptr)
            batch = DeferWindowPos(batch, app, nullptr, appRect.left + 40, appRect.top + 20, 0, 0,
                                   SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        if (batch != nullptr)
            batch = DeferWindowPos(batch, engineTop, nullptr, engineRect.left + 40, engineRect.top + 20, 0, 0,
                                   SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        const bool deferred = batch != nullptr && EndDeferWindowPos(batch) != 0;
        const double deferMs = msSince(start);
        RECT movedEngine{};
        GetWindowRect(engineTop, &movedEngine);
        start = Clock::now();
        const bool raised =
            SetWindowPos(engineTop, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE) != 0;
        const double raiseMs = msSince(start);
        const bool aboveAfterRaise = isAbove(engineTop, app);
        // La otra vía: la app se coloca justo debajo del editor (mover la ventana propia hacia abajo no pide permisos).
        start = Clock::now();
        const bool lowered = SetWindowPos(app, engineTop, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE) != 0;
        const double lowerMs = msSince(start);
        runtime.runFor(300); // el motor recibe WM_WINDOWPOSCHANGED y publica lo aplicado (ver child.log)
        report(std::string("reparent | coordinada desde la app: DeferWindowPos(app + motor, otro proceso) ") +
               (deferred ? "ok" : "FALLA") + " " + fixed(deferMs, 2) + " ms, motor movido " +
               std::to_string(movedEngine.left - engineRect.left) + "," +
               std::to_string(movedEngine.top - engineRect.top) + " px | SetWindowPos(motor, HWND_TOP, NOACTIVATE) " +
               (raised ? "ok" : "FALLA") + " " + fixed(raiseMs, 2) +
               " ms, motor encima de la app: " + (aboveAfterRaise ? "si" : "no") +
               " | SetWindowPos(app, insertAfter=motor, NOACTIVATE) " + (lowered ? "ok" : "FALLA") + " " +
               fixed(lowerMs, 2) + " ms, motor encima de la app: " + (isAbove(engineTop, app) ? "si" : "no") +
               " | primer plano " + (test::foregroundPid() == foregroundBefore ? "sin cambios" : "CAMBIO"));
    }

    // Alternativa: miniatura viva de DWM entre procesos (la compone DWM sobre la ventana de la app; sin captura).
    {
        HTHUMBNAIL thumbnail = nullptr;
        auto start = Clock::now();
        const HRESULT registered = DwmRegisterThumbnail(app, engineTop, &thumbnail);
        const double registerMs = msSince(start);
        SIZE source{};
        HRESULT queried = E_FAIL;
        HRESULT updated = E_FAIL;
        double updateMs = 0.0;
        if (SUCCEEDED(registered))
        {
            queried = DwmQueryThumbnailSourceSize(thumbnail, &source);
            DWM_THUMBNAIL_PROPERTIES properties{};
            properties.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_SOURCECLIENTAREAONLY;
            properties.rcDestination = RECT{0, 0, 320, 240};
            properties.fVisible = TRUE;
            properties.fSourceClientAreaOnly = TRUE;
            start = Clock::now();
            updated = DwmUpdateThumbnailProperties(thumbnail, &properties);
            updateMs = msSince(start);
            runtime.runFor(200);
            DwmUnregisterThumbnail(thumbnail);
        }
        report(std::string("reparent | DwmRegisterThumbnail entre procesos: ") +
               (SUCCEEDED(registered) ? "ok" : "FALLA") + " en " + fixed(registerMs, 2) + " ms | origen " +
               std::to_string(source.cx) + "x" + std::to_string(source.cy) +
               (SUCCEEDED(queried) ? "" : " (query falla)") + " | update " + (SUCCEEDED(updated) ? "ok" : "falla") +
               " " + fixed(updateMs, 2) + " ms");
    }

    // SetParent entre procesos, con el estilo de hija.
    const auto style = GetWindowLongPtrW(engineTop, GWL_STYLE);
    const auto reparentStart = Clock::now();
    SetLastError(0);
    SetWindowLongPtrW(engineTop, GWL_STYLE,
                      (style & ~static_cast<LONG_PTR>(WS_POPUP | WS_CAPTION | WS_THICKFRAME | WS_SYSMENU |
                                                      WS_MINIMIZEBOX | WS_MAXIMIZEBOX)) |
                          WS_CHILD);
    HWND previousParent = SetParent(engineTop, app);
    const DWORD setParentError = GetLastError();
    SetWindowPos(engineTop, nullptr, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    const double reparentMs = msSince(reparentStart);
    runtime.runFor(200);
    RECT inside{};
    GetWindowRect(engineTop, &inside);
    POINT relative{inside.left, inside.top};
    ScreenToClient(app, &relative);
    report("reparent | SetWindowLongPtr(WS_CHILD) + SetParent + SetWindowPos: " + fixed(reparentMs, 2) +
           " ms | SetParent " + (GetParent(engineTop) == app ? "ok" : "FALLA") + " (padre anterior " +
           hexOf(previousParent) + ", GetLastError " + std::to_string(setParentError) + ") | raíz = app: " +
           (GetAncestor(engineTop, GA_ROOT) == app ? "si" : "no") + " | relativa (" + std::to_string(relative.x) + "," +
           std::to_string(relative.y) + ") | DPI tras reparentar " + dpiText(engineTop) + " | primer plano " +
           (test::foregroundPid() == foregroundBefore ? "sin cambios" : "CAMBIO"));

    // El motor recoloca su ventana como siempre (editor.show con bounds): JUCE la cree de nivel superior.
    writeText(dir / "move", "1");
    if (waitForFile(runtime, dir / "moved.txt", 4000))
    {
        GetWindowRect(engineTop, &inside);
        relative = POINT{inside.left, inside.top};
        ScreenToClient(app, &relative);
        RECT appRect{};
        GetWindowRect(app, &appRect);
        report("reparent | tras showAt del motor: relativa a la app (" + std::to_string(relative.x) + "," +
               std::to_string(relative.y) + "), app " + std::to_string(appRect.right - appRect.left) + "x" +
               std::to_string(appRect.bottom - appRect.top) + " | visible dentro de la app: " +
               (relative.x >= 0 && relative.y >= 0 && relative.x < appRect.right - appRect.left &&
                        relative.y < appRect.bottom - appRect.top
                    ? "si"
                    : "NO"));
    }
    else
        report("reparent | el motor no confirmó el showAt en 4 s");

    // El motor se cuelga (un plugin que bloquea main) y la app cierra su ventana.
    writeText(dir / "hang", "1");
    double destroyMs = -1.0;
    if (waitForFile(runtime, dir / "hanging.txt", 4000))
    {
        runtime.runFor(300);
        const auto destroyStart = Clock::now();
        DestroyWindow(app);
        destroyMs = msSince(destroyStart);
        app = nullptr;
    }
    report("reparent | DestroyWindow(app) con el motor colgado 2500 ms: " + fixed(destroyMs, 0) +
           " ms bloqueada | la ventana del motor sigue existiendo: " + (IsWindow(engineTop) != 0 ? "si" : "NO"));
    if (app != nullptr)
        DestroyWindow(app);

    if (!child.waitForProcessToFinish(20000))
    {
        writeText(dir / "quit", "1");
        if (!child.waitForProcessToFinish(5000))
            child.kill();
    }
    const auto exitCode = child.getExitCode();
    const auto output = child.readAllProcessOutput();
    report("reparent | proceso motor terminó con código " + std::to_string(exitCode) +
           " | done=" + (fs::exists(dir / "done.txt") ? "si" : "no"));
    std::istringstream lines(readText(dir / "child.log"));
    for (std::string line; std::getline(lines, line);)
        report("reparent | " + line);
    if (exitCode != 0)
        std::cout << output.toStdString() << std::endl;
    if (foregroundBefore != test::thisPid())
        CHECK(test::foregroundPid() != test::thisPid());
    fs::remove_all(dir, ignored);
}

// Cuerpo del proceso «motor» del experimento: oculto; sin WS086_CHILD_DIR no hace nada.
TEST_CASE(kChildName, "[.ws086-child]")
{
    const auto dirText = getEnv("WS086_CHILD_DIR");
    if (dirText.empty())
        SKIP("sólo como proceso hijo del experimento de reparentado (WS086_CHILD_DIR)");
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    const auto dir = pathFromUtf8(dirText);
    std::ofstream log(dir / "child.log", std::ios::app);
    const auto start = Clock::now();
    const auto note = [&](const std::string& line)
    { log << "motor +" << fixed(msSince(start), 0) << " ms | " << line << std::endl; };

    if (const auto blocker = test::windowTestBlocker(); !blocker.empty())
    {
        writeText(dir / "hwnd.txt", "blocked " + blocker);
        note("no se abre: " + blocker);
        return;
    }
    ScopedJuceRuntime runtime;
    auto plugin = loadTestClap();
    JucePluginEditorHost host([&](PluginId id) -> PluginInstance*
                              { return id == PluginId{1} ? plugin.get() : nullptr; });
    host.setDisplayProvider(spikeDisplays);
    PlacementEvents events;
    host.setListener(&events);
    REQUIRE(host.open(PluginId{1}, offscreen(50, 50), EditorFocus{false, 0}).ok);
    runtime.runFor(300);
    auto* top = static_cast<HWND>(host.nativeWindowHandle(PluginId{1}));
    auto* pluginParent = static_cast<HWND>(host.pluginParentHandle(PluginId{1}));
    note("editor ws-test.clap abierto; publicado x=" + std::to_string(events.last.x) +
         " y=" + std::to_string(events.last.y) + " (lógicos), " + dpiText(top));
    writeText(dir / "hwnd.txt", std::to_string(reinterpret_cast<std::uintptr_t>(top)) + " " +
                                    std::to_string(reinterpret_cast<std::uintptr_t>(pluginParent)) + " " +
                                    std::to_string(GetCurrentProcessId()));

    bool moved = false;
    bool hung = false;
    int published = events.count;
    std::optional<Clock::time_point> destroyedAt;
    while (msSince(start) < 25000.0)
    {
        runtime.runFor(20);
        if (events.count != published && IsWindow(top) != 0)
        {
            published = events.count;
            RECT rect{};
            GetWindowRect(top, &rect);
            note("publica x=" + std::to_string(events.last.x) + " y=" + std::to_string(events.last.y) + " " +
                 std::to_string(events.last.width) + "x" + std::to_string(events.last.height) +
                 " (lógicos) | GetWindowRect (" + std::to_string(rect.left) + "," + std::to_string(rect.top) +
                 ") | padre " + hexOf(GetParent(top)));
        }
        if (!destroyedAt && IsWindow(top) == 0)
        {
            destroyedAt = Clock::now();
            note("la ventana del motor ya no existe: la destruyó otro proceso (el host aún la cree abierta: "
                 "visibilidad " +
                 std::string(host.visibility(PluginId{1}) == EditorVisibility::Visible ? "visible" : "otra") + ")");
        }
        if (destroyedAt && msSince(*destroyedAt) > 500.0)
            break;
        if (!moved && fs::exists(dir / "move"))
        {
            moved = true;
            const auto again = offscreen(60, 60);
            host.showAt(PluginId{1}, again, EditorFocus{false, 0});
            runtime.runFor(100);
            RECT rect{};
            GetWindowRect(top, &rect);
            HWND parent = GetParent(top);
            POINT relative{rect.left, rect.top};
            if (parent != nullptr)
                ScreenToClient(parent, &relative);
            note("showAt(" + std::to_string(again.x) + "," + std::to_string(again.y) + " lógicos) -> publicado x=" +
                 std::to_string(events.last.x) + " y=" + std::to_string(events.last.y) + " | GetWindowRect (" +
                 std::to_string(rect.left) + "," + std::to_string(rect.top) + ") | relativa al padre " + hexOf(parent) +
                 " (" + std::to_string(relative.x) + "," + std::to_string(relative.y) + ")");
            writeText(dir / "moved.txt", "1");
        }
        if (!hung && fs::exists(dir / "hang"))
        {
            hung = true;
            writeText(dir / "hanging.txt", "1");
            note("hilo de mensajes del motor bloqueado 2500 ms (como un plugin que bloquea main)");
            Sleep(2500);
            note("fin del bloqueo");
        }
        if (fs::exists(dir / "quit"))
        {
            note("quit");
            break;
        }
    }
    const auto closeStart = Clock::now();
    host.close(PluginId{1});
    note("host.close tras la destrucción externa: " + fixed(msSince(closeStart), 1) + " ms, sin crash");
    runtime.runFor(100);
    plugin.reset();
    note("instancia descargada; fin limpio");
    writeText(dir / "done.txt", "1");
}

#else
TEST_CASE("ws086 spike: thumbnails (Windows only)", "[.ws086-spike]")
{
    SKIP("spike de WS-086 sólo en Windows; macOS queda para WS-042 (CGWindowListCreateImage / ScreenCaptureKit)");
}
#endif
