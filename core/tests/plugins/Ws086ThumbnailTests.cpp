// WS-086 (b): miniaturas del editor de plugin (ADR-0009, anexo C). Lógica pura sin ventanas: base64, cabecera JPEG y
// nombres de archivo, almacén (maestra de 640 px y variante de 320, anchos derivados, firma sin revisión nueva, tope de
// 96 KB por imagen y de 8 MB con LRU sobre 100 entradas, caché de disco entre arranques con purga), cadencia (800 ms,
// 3 s, 15 s, 6 por minuto, gestos y capturas lentas), códec y motor sin audio. Con ventanas (sólo Windows): captura del
// TestPlugin con un editor que pinta y de ws-test.clap (descriptor con sidechain) con contenido y sin la barra de host,
// ventanas ocultas o minimizadas que no se capturan, refresh con el editor oculto sin revisión nueva y con el proceso
// en reposo, 0 asignaciones en el callback durante 20 capturas, `frame: "none"` y el motor completo con
// `plugin.thumbnail`, deltas con `cause.source = "thumbnail"` y el catálogo. Con WS_PLUGIN_TESTS=1, TDR Nova.
//
// Reglas del proyecto: todas las ventanas se abren en pantallas virtuales a la derecha de las reales (WS-068) o fuera
// de toda pantalla real, sin pantalla completa; antes de cada apertura se comprueban el primer plano por pid y la
// inactividad del usuario (WindowTestGate.h), fuera de las aserciones (SKIP con el motivo). Nunca se pide el primer
// plano ni se simula entrada; sin dispositivos de audio reales (simulado). Nombres de TEST_CASE en ASCII.
// Variables: WS086_OUT = carpeta donde dejar las miniaturas de muestra (JPEG); las líneas "[06]" son las medidas que
// se copian a las medidas de WS-086 (b).

#include "../engine/Ws056Support.h"
#include "../protocol/Ws025Support.h"
#include "../support/RealPluginAllowList.h" // WS-255
#include "AllocationCounter.h"
#include "TestPlugin.h"
#include "clap/TestClapControl.h"
#include "clap/WindowTestGate.h"

#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/engine/Engine.h"
#include "backlinedsp/protocol/Codec.h"
#include "backlinedsp/session/SessionIo.h"
#include "plugins/EditorCapture.h"
#include "plugins/HostedPluginInstance.h"
#include "plugins/JucePluginEditorHost.h"
#include "plugins/JucePluginFormats.h"
#include "plugins/JucePluginInstance.h"
#include "plugins/ScannerInternal.h"
#include "plugins/ThumbnailScheduler.h"
#include "plugins/ThumbnailStore.h"
#include "plugins/clap/ClapPluginFormat.h"
#include "plugins/clap/ClapPluginInstance.h"
#include "protocol/EngineClient.h"

#include <juce_core/juce_core.h>
#include <juce_graphics/juce_graphics.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::plugins_detail;
using backlinedsp::audio_detail::ScopedJuceRuntime;
using backlinedsp::test::ScopedAllocationCounter;
using backlinedsp::test::windowTestBlocker;
using json = nlohmann::json;
namespace fs = std::filesystem;
using SteadyClock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using std::chrono::seconds;

namespace
{
//======================================================================================================================
// Ayudas comunes
//======================================================================================================================
void report(const std::string& line)
{
    std::cout << "[06] " << line << std::endl;
}

std::string fixed(double value, int decimals = 1)
{
    std::ostringstream text;
    text << std::fixed << std::setprecision(decimals) << value;
    return text.str();
}

std::string envValue(const char* name)
{
    return getEnv(name);
}

/// Deja una miniatura de muestra en WS086_OUT (si está definida). Para la evidencia.
void saveSample(const std::string& name, const JpegBytes& jpeg)
{
    const auto out = envValue("WS086_OUT");
    if (out.empty())
        return;
    std::error_code error;
    fs::create_directories(fs::path(out), error);
    std::ofstream file(fs::path(out) / name, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(jpeg.data()), static_cast<std::streamsize>(jpeg.size()));
    report("muestra " + name + " (" + std::to_string(jpeg.size()) + " bytes)");
}

/// Píxeles BGRA sintéticos con su dueño, como el DIB de una captura. `colour(x, y)` da {r, g, b}.
CapturedFrame syntheticFrame(int width, int height, const std::function<std::array<std::uint8_t, 3>(int, int)>& colour)
{
    auto pixels = std::make_shared<std::vector<std::uint8_t>>(static_cast<std::size_t>(width) * height * 4);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
        {
            const auto c = colour(x, y);
            auto* p = pixels->data() + (static_cast<std::size_t>(y) * width + x) * 4;
            p[0] = c[2];
            p[1] = c[1];
            p[2] = c[0];
            p[3] = 0; // PrintWindow deja el alfa sin definir
        }
    CapturedFrame frame;
    frame.width = width;
    frame.height = height;
    frame.stride = static_cast<std::size_t>(width) * 4;
    frame.pixels = pixels->data();
    frame.owner = pixels;
    return frame;
}

/// Degradado, rejilla y un bloque que se mueve con `pattern` (como el editor del TestPlugin).
CapturedFrame patternFrame(int width, int height, int pattern)
{
    return syntheticFrame(width, height,
                          [=](int x, int y) -> std::array<std::uint8_t, 3>
                          {
                              if (x % 40 == 0 || y % 40 == 0)
                                  return {230, 230, 230};
                              const int cell = pattern % 16;
                              const int cx = (cell % 4) * width / 4;
                              const int cy = (cell / 4) * height / 4;
                              if (x >= cx && x < cx + width / 4 && y >= cy && y < cy + height / 4)
                                  return {250, 220, 20};
                              return {static_cast<std::uint8_t>(40 + 180 * x / width),
                                      static_cast<std::uint8_t>(30 + (pattern * 37) % 150),
                                      static_cast<std::uint8_t>(200 - 150 * y / height)};
                          });
}

/// Ruido: lo peor para JPEG (obliga a recodificar a calidad 60 y a estrechar para caber en 96 KB).
CapturedFrame noiseFrame(int width, int height, unsigned seed)
{
    std::mt19937 random(seed);
    std::uniform_int_distribution<int> byte(0, 255);
    return syntheticFrame(width, height,
                          [&](int, int) -> std::array<std::uint8_t, 3>
                          {
                              return {static_cast<std::uint8_t>(byte(random)), static_cast<std::uint8_t>(byte(random)),
                                      static_cast<std::uint8_t>(byte(random))};
                          });
}

juce::Image decode(const JpegBytes& jpeg)
{
    const auto image = juce::ImageFileFormat::loadFrom(jpeg.data(), jpeg.size());
    return image.isValid() ? juce::SoftwareImageType().convert(image) : juce::Image();
}

/// Colores distintos (5 bits por canal) en una rejilla de 48x48: más de 2 = la imagen tiene contenido (B-CA1).
int gridColours(const juce::Image& image)
{
    if (!image.isValid())
        return 0;
    const juce::Image::BitmapData data(image, juce::Image::BitmapData::readOnly);
    std::set<std::uint32_t> colours;
    for (int gy = 0; gy < 48; ++gy)
        for (int gx = 0; gx < 48; ++gx)
        {
            const int x = std::min(image.getWidth() - 1, (2 * gx + 1) * image.getWidth() / 96);
            const int y = std::min(image.getHeight() - 1, (2 * gy + 1) * image.getHeight() / 96);
            const auto c = data.getPixelColour(x, y);
            colours.insert((static_cast<std::uint32_t>(c.getRed() >> 3) << 10) |
                           (static_cast<std::uint32_t>(c.getGreen() >> 3) << 5) |
                           static_cast<std::uint32_t>(c.getBlue() >> 3));
        }
    return static_cast<int>(colours.size());
}

/// Lo mismo sobre una captura (BGRA).
[[maybe_unused]] int frameColours(const CapturedFrame& frame)
{
    std::set<std::uint32_t> colours;
    for (int gy = 0; gy < 48; ++gy)
        for (int gx = 0; gx < 48; ++gx)
        {
            const int x = std::min(frame.width - 1, (2 * gx + 1) * frame.width / 96);
            const int y = std::min(frame.height - 1, (2 * gy + 1) * frame.height / 96);
            const auto* p = frame.pixels + static_cast<std::size_t>(y) * frame.stride + static_cast<std::size_t>(x) * 4;
            colours.insert((static_cast<std::uint32_t>(p[2] >> 3) << 10) |
                           (static_cast<std::uint32_t>(p[1] >> 3) << 5) | static_cast<std::uint32_t>(p[0] >> 3));
        }
    return static_cast<int>(colours.size());
}

/// WS-231: colores distintos (5 bits por canal) en TODOS los píxeles de la captura, y el más frecuente con su fracción.
/// Una rejilla de 48x48 puede caer entre los trazos de un editor de relleno plano con poco texto y dar 2 colores aunque
/// la captura sea buena; recorrer la imagen entera no depende de la geometría ni del DPI. Una captura en blanco sigue
/// dando 1 color.
struct ColourCensus
{
    int distinct = 0;
    double dominantFraction = 0.0;
    std::uint32_t dominant = 0; ///< 0xRRGGBB (5 bits por canal, reexpandidos)
};

[[maybe_unused]] ColourCensus censusOf(const CapturedFrame& frame)
{
    std::map<std::uint32_t, long> counts;
    for (int y = 0; y < frame.height; ++y)
    {
        const auto* line = frame.pixels + static_cast<std::size_t>(y) * frame.stride;
        for (int x = 0; x < frame.width; ++x)
        {
            const auto* p = line + static_cast<std::size_t>(x) * 4;
            ++counts[(static_cast<std::uint32_t>(p[2] >> 3) << 10) | (static_cast<std::uint32_t>(p[1] >> 3) << 5) |
                     static_cast<std::uint32_t>(p[0] >> 3)];
        }
    }
    ColourCensus census;
    census.distinct = static_cast<int>(counts.size());
    long best = 0;
    for (const auto& [key, n] : counts)
        if (n > best)
        {
            best = n;
            census.dominant = ((key >> 10 & 31) << 19) | ((key >> 5 & 31) << 11) | ((key & 31) << 3);
        }
    const double total = static_cast<double>(frame.width) * static_cast<double>(frame.height);
    census.dominantFraction = total > 0.0 ? static_cast<double>(best) / total : 0.0;
    return census;
}

ColourCensus censusOf(const juce::Image& image)
{
    ColourCensus census;
    if (!image.isValid())
        return census;
    const juce::Image::BitmapData data(image, juce::Image::BitmapData::readOnly);
    std::map<std::uint32_t, long> counts;
    for (int y = 0; y < image.getHeight(); ++y)
        for (int x = 0; x < image.getWidth(); ++x)
        {
            const auto c = data.getPixelColour(x, y);
            ++counts[(static_cast<std::uint32_t>(c.getRed() >> 3) << 10) |
                     (static_cast<std::uint32_t>(c.getGreen() >> 3) << 5) |
                     static_cast<std::uint32_t>(c.getBlue() >> 3)];
        }
    census.distinct = static_cast<int>(counts.size());
    long best = 0;
    for (const auto& [key, n] : counts)
        best = std::max(best, n);
    census.dominantFraction =
        static_cast<double>(best) / (static_cast<double>(image.getWidth()) * static_cast<double>(image.getHeight()));
    return census;
}

/// WS-231: el ÁREA del editor, sin marco ni borde: se descarta una franja de `kEditorInsetFraction` por cada lado. Un
/// único píxel o un borde de otro color no cuentan como contenido.
constexpr double kEditorInsetFraction = 0.10;
/// Fracción mínima de píxeles del área distintos del color dominante. Medida en 10 capturas buenas de los dos editores
/// de prueba: se fija con margen muy por debajo de lo medido.
constexpr double kMinContentFraction = 0.02; ///< captura (PrintWindow, sin pérdidas): 9,05 % medido en ws-test.clap
constexpr double kMinThumbContentFraction = 0.02; ///< miniatura JPEG de 320 px: 15,2 % medido en ws-test.clap

[[maybe_unused]] ColourCensus innerCensusOf(const CapturedFrame& frame)
{
    const int dx = static_cast<int>(frame.width * kEditorInsetFraction);
    const int dy = static_cast<int>(frame.height * kEditorInsetFraction);
    CapturedFrame inner = frame;
    inner.pixels = frame.pixels + static_cast<std::size_t>(dy) * frame.stride + static_cast<std::size_t>(dx) * 4;
    inner.width = frame.width - 2 * dx;
    inner.height = frame.height - 2 * dy;
    return censusOf(inner);
}

ColourCensus innerCensusOf(const juce::Image& image)
{
    const int dx = static_cast<int>(image.getWidth() * kEditorInsetFraction);
    const int dy = static_cast<int>(image.getHeight() * kEditorInsetFraction);
    return censusOf(image.getClippedImage({dx, dy, image.getWidth() - 2 * dx, image.getHeight() - 2 * dy}));
}

/// Fracción de píxeles de la fila `row` a menos de `tolerance` por canal de {r, g, b}.
[[maybe_unused]] double rowFractionNear(const CapturedFrame& frame, int row, int r, int g, int b, int tolerance = 12)
{
    int matches = 0; // `near` es una macro de windows.h
    const auto* line = frame.pixels + static_cast<std::size_t>(row) * frame.stride;
    for (int x = 0; x < frame.width; ++x)
    {
        const auto* p = line + static_cast<std::size_t>(x) * 4;
        if (std::abs(p[2] - r) <= tolerance && std::abs(p[1] - g) <= tolerance && std::abs(p[0] - b) <= tolerance)
            ++matches;
    }
    return frame.width > 0 ? static_cast<double>(matches) / frame.width : 0.0;
}

/// Pide una imagen y espera a que llegue (bombeando el almacén). nullopt si no hay.
std::optional<ThumbnailImage>
fetch(ThumbnailStore& store, const std::function<void(ThumbnailStore::ImageCallback)>& ask, bool* immediate = nullptr)
{
    bool called = false;
    std::optional<ThumbnailImage> image;
    ask(
        [&](std::optional<ThumbnailImage> served)
        {
            called = true;
            image = std::move(served);
        });
    if (immediate != nullptr)
        *immediate = called;
    for (int i = 0; i < 10 && !called; ++i)
    {
        REQUIRE(store.waitIdle(seconds(10)));
        store.poll();
    }
    REQUIRE(called);
    return image;
}

void settle(ThumbnailStore& store)
{
    REQUIRE(store.waitIdle(seconds(30)));
    store.poll();
}

std::size_t jpgBytesIn(const fs::path& directory)
{
    std::size_t total = 0;
    std::error_code error;
    for (const auto& entry : fs::directory_iterator(directory, error))
        if (entry.path().extension() == ".jpg")
            total += static_cast<std::size_t>(entry.file_size(error));
    return total;
}

/// ¿Es una miniatura del editor de prueba de 480x360 (4:3) a cualquier escala, sin pasar de la maestra de 640 px?
[[maybe_unused]] bool isEditorAspect(int width, int height)
{
    return width > 0 && width <= kThumbnailMasterMaxWidth && std::abs(height * 4 - width * 3) <= 4;
}

struct TempDir
{
    TempDir()
    {
        static std::atomic<int> counter{0};
        path = fs::temp_directory_path() /
               ("backlinedsp-ws086-" + std::to_string(SteadyClock::now().time_since_epoch().count()) + "-" +
                std::to_string(counter++));
        fs::create_directories(path);
    }
    ~TempDir()
    {
        std::error_code error;
        fs::remove_all(path, error);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    fs::path path;
};

std::optional<CommandEnvelope> parseCommand(const std::string& text, ErrorInfo& error)
{
    const auto parsed = parseClientMessage(text, error);
    if (!parsed)
        return std::nullopt;
    if (const auto* envelope = std::get_if<CommandEnvelope>(&*parsed))
        return *envelope;
    return std::nullopt;
}

ErrorCode parseError(const std::string& text)
{
    ErrorInfo error;
    INFO(text);
    REQUIRE_FALSE(parseCommand(text, error).has_value());
    return error.code;
}

#if defined(_WIN32)
//======================================================================================================================
// Ventanas (sólo Windows)
//======================================================================================================================
/// Una pantalla virtual, principal, a la derecha de todas las reales (píxeles lógicos de JUCE).
std::vector<EditorDisplay> virtualDisplays()
{
    const auto total = juce::Desktop::getInstance().getDisplays().getTotalBounds(false);
    const int base = total.getRight() + 600;
    std::vector<EditorDisplay> displays(1);
    displays[0] = {base, 100, 2400, 1600, base, 100, 2400, 1560, 1.0, true};
    return displays;
}

/// El editor a su tamaño, sin pantalla completa, en la pantalla virtual.
EditorPlacement offscreen(int dx = 50, int dy = 50, EditorFrame frame = EditorFrame::Native)
{
    const auto display = virtualDisplays().front();
    EditorPlacement placement;
    placement.x = display.userX + dx;
    placement.y = display.userY + dy;
    placement.display = 0;
    placement.fullscreen = false;
    placement.frame = frame;
    return placement;
}

/// La ventana no toca ninguna pantalla real (regla de ventanas).
bool outsideRealDesktop(void* handle)
{
    RECT rect{};
    GetWindowRect(static_cast<HWND>(handle), &rect);
    return MonitorFromRect(&rect, MONITOR_DEFAULTTONULL) == nullptr;
}

/// CPU del hilo que llama (main en estos tests), en ms.
double threadCpuMs()
{
    FILETIME created{};
    FILETIME exited{};
    FILETIME kernel{};
    FILETIME user{};
    GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user);
    const auto toMs = [](const FILETIME& t)
    { return static_cast<double>((static_cast<std::uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime) / 10000.0; };
    return toMs(kernel) + toMs(user);
}

double processCpuMs()
{
    FILETIME created{};
    FILETIME exited{};
    FILETIME kernel{};
    FILETIME user{};
    GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
    const auto toMs = [](const FILETIME& t)
    { return static_cast<double>((static_cast<std::uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime) / 10000.0; };
    return toMs(kernel) + toMs(user);
}

#define WS086_REQUIRE_WINDOWS_ALLOWED()                                                                                \
    do                                                                                                                 \
    {                                                                                                                  \
        if (const auto blocker = windowTestBlocker(); !blocker.empty())                                                \
            SKIP("ventana de prueba no abierta: " << blocker);                                                         \
    } while (false)

PluginResolver resolverFor(PluginInstance* instance)
{
    return [instance](PluginId id) -> PluginInstance* { return id == PluginId{1} ? instance : nullptr; };
}

std::unique_ptr<PluginInstance> loadPaintingTestPlugin(int width, int height)
{
    test::TestPlugin::Options options;
    options.editorWidth = width;
    options.editorHeight = height;
    options.editorPaints = true;
    test::TestPluginFormat format(PluginFormatId::Vst3, options);
    std::unique_ptr<PluginInstance> created;
    format.instantiate(test::testPluginDescription(), ProcessSetup{48000.0, 64, 2},
                       [&](std::unique_ptr<PluginInstance> instance, std::string) { created = std::move(instance); });
    REQUIRE(created != nullptr);
    return created;
}

struct ClapPlugin
{
    std::unique_ptr<PluginInstance> instance;
    PluginDescription description;
};

ClapPlugin loadTestClap()
{
    auto format = createClapFormat();
    const auto descriptions = format->describeFile(fs::path(WS_TEST_CLAP).lexically_normal());
    // Sólo la variante con sidechain expone clap.gui (hallazgo 9 de ADR-0009).
    const auto it = std::find_if(descriptions.begin(), descriptions.end(),
                                 [](const PluginDescription& d) { return d.ref.uid == kWsTestClapSidechainId; });
    REQUIRE(it != descriptions.end());
    ClapPlugin loaded;
    loaded.description = *it;
    format->instantiate(*it, ProcessSetup{48000.0, 64, 2, it->sidechainChannels},
                        [&](std::unique_ptr<PluginInstance> instance, std::string)
                        { loaded.instance = std::move(instance); });
    REQUIRE(loaded.instance != nullptr);
    auto* clap = asClapPluginInstance(loaded.instance.get());
    REQUIRE(clap != nullptr);
    const auto* plugin = clap->clapPlugin();
    const auto* control = static_cast<const ws_test_clap_control*>(plugin->get_extension(plugin, kWsTestClapControlId));
    REQUIRE(control != nullptr);
    control->gui_configure(plugin, kGuiModeEmbedded, false);
    return loaded;
}

/// Captura, codifica y comprueba la miniatura de un editor ya abierto en `host` (B-CA1). Devuelve el JPEG de 320 px.
JpegBytes checkEditorThumbnail(JucePluginEditorHost& host, ScopedJuceRuntime& runtime, PluginFormatId format,
                               const std::string& uid, const std::string& name)
{
    auto* handle = host.nativeWindowHandle(PluginId{1});
    REQUIRE(handle != nullptr);
    CHECK(outsideRealDesktop(handle));
    const int bar = host.hostBarHeight(PluginId{1});
    CHECK(bar == kEditorHostBarHeight);

    // WS-231: control de entorno ANTES de juzgar el contenido. La barra del host la pinta nuestro propio código (gris
    // 0x202124): si no aparece en la captura sin recortar, el sistema no está componiendo la ventana (escritorio
    // bloqueado, diálogo de seguridad en primer plano, sesión sin pantalla) y la prueba no puede decir nada del editor:
    // se omite con el motivo. Una captura en blanco con la barra presente NO se omite: falla (el editor no se ve de
    // verdad).
    {
        const auto control = captureEditorWindow(handle, 0);
        const bool composed = control.status == CaptureStatus::Ok && control.frame.valid() &&
                              rowFractionNear(control.frame, 1, 0x20, 0x21, 0x24) > 0.5;
        if (!composed)
        {
            const auto census = control.frame.valid() ? censusOf(control.frame) : ColourCensus{};
            SKIP("el entorno no compone la ventana del host: la barra gris (0x202124) no aparece en la captura "
                 "(estado "
                 << static_cast<int>(control.status) << ", " << census.distinct
                 << " colores); suele ser un escritorio bloqueado o un diálogo de seguridad en primer plano");
        }
    }

    // Contenido sin la barra de host: la primera fila ya es del editor, no del gris de la barra (0x202124).
    auto captured = captureEditorWindow(handle, bar);
    REQUIRE(captured.status == CaptureStatus::Ok);
    REQUIRE(captured.frame.valid());
    RECT client{};
    GetClientRect(static_cast<HWND>(handle), &client);
    CHECK(captured.frame.width == client.right - client.left);
    CHECK(captured.frame.height ==
          client.bottom - client.top - static_cast<int>(std::lround(static_cast<double>(bar) * captured.scale)));
    CHECK(rowFractionNear(captured.frame, 0, 0x20, 0x21, 0x24) < 0.5);
    {
        const auto census = censusOf(captured.frame);     // toda la imagen, no una rejilla (ver ColourCensus)
        const auto inner = innerCensusOf(captured.frame); // el área del editor, sin el borde
        INFO("captura del editor: " << census.distinct << " colores, el dominante 0x" << std::hex << census.dominant
                                    << std::dec << " ocupa " << census.dominantFraction * 100.0 << " %; en el área "
                                    << inner.distinct << " colores y " << (1.0 - inner.dominantFraction) * 100.0
                                    << " % de píxeles distintos del dominante (mínimo " << kMinContentFraction * 100.0
                                    << " %)");
        std::cout << "[06] ws231 " << name << " | captura: " << census.distinct
                  << " colores; área del editor: " << inner.distinct << " colores, "
                  << fixed((1.0 - inner.dominantFraction) * 100.0, 3) << " % distintos del dominante" << std::endl;
        CHECK(census.distinct > 2);
        CHECK(inner.distinct > 2);
        CHECK(1.0 - inner.dominantFraction >= kMinContentFraction); // contenido DENTRO del área, no un borde
    }
    report(name + " | captura PW_RENDERFULLCONTENT en main " + fixed(captured.mainMs, 2) + " ms | " +
           std::to_string(captured.frame.width) + "x" + std::to_string(captured.frame.height) + " px (escala " +
           fixed(captured.scale, 2) + ")");
    CHECK(captured.mainMs <= kThumbnailSlowCaptureMs); // B-CA4

    // Control: sin recortar, la primera fila sí es la barra.
    auto uncropped = captureEditorWindow(handle, 0);
    REQUIRE(uncropped.status == CaptureStatus::Ok);
    CHECK(rowFractionNear(uncropped.frame, 1, 0x20, 0x21, 0x24) > 0.5);

    ThumbnailStore store;
    store.submit(PluginId{1}, format, uid, std::move(captured.frame));
    settle(store);
    const auto stats = store.stats();
    report(name + " | hilo de trabajo: convertir + reducir + JPEG 640 y 320 + firma " + fixed(stats.lastEncodeMs, 2) +
           " ms");
    const auto image = fetch(store, [&](auto done) { store.requestLive(PluginId{1}, 320, done); });
    REQUIRE(image.has_value());
    CHECK(image->width <= 320);
    CHECK(image->source == ThumbnailSource::Live);
    const auto decoded = decode(*image->jpeg);
    REQUIRE(decoded.isValid());
    CHECK(decoded.getWidth() == image->width);
    CHECK(decoded.getHeight() == image->height);
    {
        const auto inner = innerCensusOf(decoded);
        INFO("miniatura: " << inner.distinct << " colores en el área y " << (1.0 - inner.dominantFraction) * 100.0
                           << " % distintos del dominante (mínimo " << kMinThumbContentFraction * 100.0 << " %)");
        std::cout << "[06] ws231 " << name << " | miniatura: área " << inner.distinct << " colores, "
                  << fixed((1.0 - inner.dominantFraction) * 100.0, 3) << " % distintos del dominante" << std::endl;
        CHECK(inner.distinct > 2);
        CHECK(1.0 - inner.dominantFraction >= kMinThumbContentFraction);
    }
    report(name + " | miniatura " + std::to_string(image->width) + "x" + std::to_string(image->height) + " JPEG " +
           std::to_string(image->jpeg->size()) + " bytes (base64 " +
           std::to_string(base64Encode(image->jpeg->data(), image->jpeg->size()).size()) + ")");
    runtime.runFor(10);
    return *image->jpeg;
}
#endif
} // namespace

//======================================================================================================================
// Lógica pura (sin ventanas)
//======================================================================================================================
TEST_CASE("ws086 store: base64 jpeg header and file names", "[ws086][nowindow][store]")
{
    const auto b64 = [](const std::string& text)
    { return base64Encode(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()); };
    CHECK(b64("").empty());
    CHECK(b64("f") == "Zg==");
    CHECK(b64("fo") == "Zm8=");
    CHECK(b64("foo") == "Zm9v");
    CHECK(b64("foobar") == "Zm9vYmFy");
    const std::array<std::uint8_t, 3> high{0xFB, 0xFF, 0xFE};
    CHECK(base64Encode(high.data(), high.size()) == "+//+");

    // Cabecera: el SOF de un JPEG de verdad; nada si no es JPEG o está cortado.
    ScopedJuceRuntime runtime;
    juce::Image image(juce::Image::RGB, 123, 45, true, juce::SoftwareImageType());
    juce::MemoryOutputStream stream;
    REQUIRE(juce::JPEGImageFormat().writeImageToStream(image, stream));
    const auto* data = static_cast<const std::uint8_t*>(stream.getData());
    const auto size = jpegDimensions(data, stream.getDataSize());
    REQUIRE(size.has_value());
    CHECK(size->first == 123);
    CHECK(size->second == 45);
    CHECK_FALSE(jpegDimensions(data, 20).has_value());
    const std::array<std::uint8_t, 4> png{0x89, 'P', 'N', 'G'};
    CHECK_FALSE(jpegDimensions(png.data(), png.size()).has_value());
    CHECK_FALSE(jpegDimensions(nullptr, 0).has_value());

    // Nombres de archivo del catálogo: formato en minúsculas y uid saneado (con hash si hubo que cambiarlo).
    CHECK(thumbnailFileStem(PluginFormatId::Vst3, "ws.test.plugin") == "vst3-ws.test.plugin");
    CHECK(thumbnailFileStem(PluginFormatId::Clap, "com.fabfilter.pro-q.4") == "clap-com.fabfilter.pro-q.4");
    const auto au = thumbnailFileStem(PluginFormatId::AudioUnit, "aufx:Nova:TDRL");
    CHECK(au.rfind("au-aufx_Nova_TDRL-", 0) == 0);
    CHECK(au.size() == std::string("au-aufx_Nova_TDRL-").size() + 8);
    CHECK(au != thumbnailFileStem(PluginFormatId::AudioUnit, "aufx/Nova/TDRL")); // el hash los distingue
    const auto longUid = std::string(300, 'a');
    CHECK(thumbnailFileStem(PluginFormatId::Vst3, longUid).size() < 120);
    CHECK(thumbnailFileStem(PluginFormatId::Vst3, "") != "vst3-");
}

TEST_CASE("ws086 store: master 640 and 320 variant, derived widths, same image keeps the revision",
          "[ws086][nowindow][store]")
{
    ScopedJuceRuntime runtime; // decodificar en el test con JUCE
    ThumbnailStoreOptions options;
    options.revisionSeed = 1000;
    ThumbnailStore store(options);
    CHECK(store.indexLoaded()); // sin disco no hay índice que cargar
    const PluginId plugin{1};

    store.submit(plugin, PluginFormatId::Vst3, "ws.test.a", patternFrame(1280, 900, 0));
    REQUIRE(store.waitIdle(seconds(10)));
    CHECK(store.poll());
    const auto first = store.live(plugin);
    REQUIRE(first.has_value());
    CHECK(first->revision > 1000);
    CHECK(first->width == 640); // maestra: 640 px de ancho como mucho
    CHECK(first->height == 450);
    const auto catalogMeta = store.catalog(PluginFormatId::Vst3, "ws.test.a");
    REQUIRE(catalogMeta.has_value());
    CHECK(catalogMeta->revision != first->revision);
    CHECK(store.liveIndex().size() == 1);
    CHECK(store.catalogIndex()->count("vst3-ws.test.a") == 1);

    // 320 ya está hecha: respuesta inmediata, decodificable y con contenido.
    bool immediate = false;
    auto image = fetch(store, [&](auto done) { store.requestLive(plugin, 320, done); }, &immediate);
    CHECK(immediate);
    REQUIRE(image.has_value());
    CHECK(image->width == 320);
    CHECK(image->height == 225);
    CHECK(image->revision == first->revision);
    CHECK(image->source == ThumbnailSource::Live);
    const auto decoded = decode(*image->jpeg);
    REQUIRE(decoded.isValid());
    CHECK(decoded.getWidth() == 320);
    CHECK(gridColours(decoded) > 2);
    saveSample("b-synthetic-pattern-320.jpg", *image->jpeg);

    // Nunca se amplía: con 1280 se sirve la maestra.
    image = fetch(store, [&](auto done) { store.requestLive(plugin, 1280, done); }, &immediate);
    CHECK(immediate);
    REQUIRE(image.has_value());
    CHECK(image->width == 640);

    // Otro ancho se deriva en el hilo de trabajo (asíncrono) y después queda en memoria.
    image = fetch(store, [&](auto done) { store.requestLive(plugin, 100, done); }, &immediate);
    CHECK_FALSE(immediate);
    REQUIRE(image.has_value());
    CHECK(image->width == 100);
    CHECK(decode(*image->jpeg).getWidth() == 100);
    CHECK(store.stats().derived == 1);
    image = fetch(store, [&](auto done) { store.requestLive(plugin, 100, done); }, &immediate);
    CHECK(immediate);

    // La misma imagen otra vez: ni revisión nueva ni cambio de metadatos.
    store.submit(plugin, PluginFormatId::Vst3, "ws.test.a", patternFrame(1280, 900, 0));
    REQUIRE(store.waitIdle(seconds(10)));
    CHECK_FALSE(store.poll());
    CHECK(store.live(plugin)->revision == first->revision);
    CHECK(store.stats().unchanged == 1);

    // Otra imagen: revisión nueva y mayor, en la viva y en el catálogo del tipo.
    store.submit(plugin, PluginFormatId::Vst3, "ws.test.a", patternFrame(1280, 900, 5));
    REQUIRE(store.waitIdle(seconds(10)));
    CHECK(store.poll());
    CHECK(store.live(plugin)->revision > first->revision);
    CHECK(store.catalog(PluginFormatId::Vst3, "ws.test.a")->revision > catalogMeta->revision);

    // Sin imagen: nullopt al momento. La retirada olvida la viva y conserva la de catálogo.
    image = fetch(store, [&](auto done) { store.requestLive(PluginId{9}, 320, done); }, &immediate);
    CHECK(immediate);
    CHECK_FALSE(image.has_value());
    store.forget(plugin);
    CHECK(store.poll());
    CHECK_FALSE(store.live(plugin).has_value());
    image = fetch(store, [&](auto done) { store.requestCatalog(PluginFormatId::Vst3, "ws.test.a", 320, done); });
    REQUIRE(image.has_value());
    CHECK(image->source == ThumbnailSource::Catalog);

    // Una captura en vuelo de una instancia retirada sólo actualiza el catálogo.
    store.submit(plugin, PluginFormatId::Vst3, "ws.test.a", patternFrame(1280, 900, 9));
    store.forget(plugin);
    REQUIRE(store.waitIdle(seconds(10)));
    store.poll();
    CHECK_FALSE(store.live(plugin).has_value());

    // Sin semilla, la revisión arranca en el reloj Unix en ms (no se repite entre arranques del motor).
    ThumbnailStore unseeded;
    unseeded.submit(plugin, PluginFormatId::Vst3, "ws.test.a", patternFrame(64, 48, 1));
    settle(unseeded);
    REQUIRE(unseeded.live(plugin).has_value());
    CHECK(unseeded.live(plugin)->revision > 1'600'000'000'000ull);
}

TEST_CASE("ws086 store: an image never exceeds 96 KB", "[ws086][nowindow][store]")
{
    ScopedJuceRuntime runtime;
    ThumbnailStore store;
    store.submit(PluginId{1}, PluginFormatId::Vst3, "ws.noise", noiseFrame(1280, 1024, 7));
    settle(store);
    const auto stats = store.stats();
    CHECK(stats.reencoded >= 1); // calidad 80 no cabía
    CHECK(stats.largestImageBytes <= kThumbnailMaxImageBytes);
    const auto master = fetch(store, [&](auto done) { store.requestLive(PluginId{1}, 1280, done); });
    REQUIRE(master.has_value());
    CHECK(master->jpeg->size() <= kThumbnailMaxImageBytes);
    CHECK(master->width <= kThumbnailMasterMaxWidth);
    CHECK(decode(*master->jpeg).isValid());
    report("ruido 1280x1024 | maestra " + std::to_string(master->width) + "x" + std::to_string(master->height) + " " +
           std::to_string(master->jpeg->size()) + " bytes (tope " + std::to_string(kThumbnailMaxImageBytes) +
           ") | codificar " + fixed(stats.lastEncodeMs, 1) + " ms");
}

TEST_CASE("ws086 store: 8 MB memory cap with LRU over 100 entries", "[ws086][nowindow][store]")
{
    ThumbnailStore store; // tope real: 8 MB
    const PluginId hot{1000};
    store.submit(hot, PluginFormatId::Vst3, "ws.hot", noiseFrame(640, 360, 1));
    settle(store);
    const auto keepHot = [&]
    {
        const auto image = fetch(store, [&](auto done) { store.requestLive(hot, 320, done); });
        REQUIRE(image.has_value());
    };
    for (std::uint32_t batch = 0; batch < 10; ++batch)
    {
        for (std::uint32_t i = 0; i < 10; ++i)
        {
            const auto id = batch * 10 + i + 1;
            store.submit(PluginId{id}, PluginFormatId::Vst3, "ws.lru." + std::to_string(id),
                         noiseFrame(640, 360, id + 7));
        }
        settle(store);
        keepHot(); // la entrada usada no es la más vieja
        CHECK(store.stats().memoryBytes <= kThumbnailMemoryCapBytes);
    }
    const auto stats = store.stats();
    INFO("memoria " << stats.memoryBytes << " bytes, vivas " << stats.liveEntries << ", expulsiones " << stats.evicted);
    CHECK(stats.memoryBytes <= kThumbnailMemoryCapBytes);
    CHECK(stats.evicted > 0);
    CHECK(store.live(hot).has_value());
    CHECK(store.live(PluginId{100}).has_value()); // la última sigue
    // Lo que quede vivo sigue sirviéndose (las variantes expulsadas se derivan otra vez).
    for (const auto& [id, meta] : store.liveIndex())
    {
        const auto image = fetch(store, [&](auto done) { store.requestLive(PluginId{id}, 320, done); });
        REQUIRE(image.has_value());
        CHECK(image->revision == meta.revision);
    }
    report("LRU 101 entradas de ruido 640x360 | memoria " + std::to_string(stats.memoryBytes) + " bytes (tope " +
           std::to_string(kThumbnailMemoryCapBytes) + ") | vivas " + std::to_string(stats.liveEntries) +
           " | catálogo " + std::to_string(stats.catalogEntries) + " | expulsiones " + std::to_string(stats.evicted) +
           " | codificar máx " + fixed(stats.maxEncodeMs, 1) + " ms");

    // Con un tope pequeño se expulsan maestras: primero las más viejas, la usada se queda y su tipo pasa a catálogo.
    ThumbnailStoreOptions small;
    small.memoryCapBytes = 1024 * 1024;
    ThumbnailStore tight(small);
    for (std::uint32_t id = 1; id <= 30; ++id)
    {
        tight.submit(PluginId{id}, PluginFormatId::Clap, "ws.tight." + std::to_string(id), noiseFrame(640, 360, id));
        settle(tight);
        const auto image = fetch(tight, [&](auto done) { tight.requestLive(PluginId{1}, 320, done); });
        REQUIRE(image.has_value());
        CHECK(tight.stats().memoryBytes <= small.memoryCapBytes);
    }
    CHECK(tight.live(PluginId{1}).has_value());
    CHECK_FALSE(tight.live(PluginId{2}).has_value());
    CHECK(tight.live(PluginId{30}).has_value());
    CHECK(tight.stats().liveEntries < 30);
}

TEST_CASE("ws086 store: disk cache survives a restart and is purged to its cap", "[ws086][nowindow][store][disk]")
{
    ScopedJuceRuntime runtime;
    TempDir dir;
    ThumbnailStoreOptions options;
    options.directory = dir.path / "thumbnails";
    const auto file = options.directory / (thumbnailFileStem(PluginFormatId::Vst3, "ws.disk.a") + ".jpg");
    std::uint64_t firstRevision = 0;
    {
        ThumbnailStore store(options);
        settle(store);
        store.submit(PluginId{1}, PluginFormatId::Vst3, "ws.disk.a", patternFrame(800, 600, 1));
        settle(store);
        firstRevision = store.live(PluginId{1})->revision;
        // La captura al cerrar: sin poll() después, el destructor la aplica y la escribe.
        store.submit(PluginId{1}, PluginFormatId::Vst3, "ws.disk.a", patternFrame(800, 600, 2));
    }
    REQUIRE(fs::exists(file));
    CHECK_FALSE(fs::exists(fs::path(file).concat(".tmp")));
    {
        ThumbnailStore store(options);
        settle(store);
        CHECK(store.indexLoaded());
        const auto meta = store.catalog(PluginFormatId::Vst3, "ws.disk.a");
        REQUIRE(meta.has_value());
        CHECK(meta->width == 640);
        CHECK(meta->height == 480);
        CHECK(meta->revision > firstRevision); // revisiones que no se repiten entre arranques
        CHECK_FALSE(store.live(PluginId{1}).has_value());
        bool immediate = true;
        const auto image = fetch(
            store, [&](auto done) { store.requestCatalog(PluginFormatId::Vst3, "ws.disk.a", 320, done); }, &immediate);
        CHECK_FALSE(immediate); // se lee del disco en el hilo de trabajo
        REQUIRE(image.has_value());
        CHECK(image->source == ThumbnailSource::Catalog);
        CHECK(image->width == 320);
        const auto decoded = decode(*image->jpeg);
        REQUIRE(decoded.isValid());
        CHECK(gridColours(decoded) > 2);
        // Es la del cierre (patrón 2), no la anterior: el bloque amarillo está en la tercera celda de la primera fila.
        const juce::Image::BitmapData pixels(decoded, juce::Image::BitmapData::readOnly);
        const auto block = pixels.getPixelColour(decoded.getWidth() * 5 / 8 + 3, decoded.getHeight() / 8 + 3);
        CHECK(block.getRed() > 200);
        CHECK(block.getBlue() < 90);
        const auto missing =
            fetch(store, [&](auto done) { store.requestCatalog(PluginFormatId::Vst3, "ws.x", 320, done); });
        CHECK_FALSE(missing.has_value());
    }
    // Purga por fecha de modificación hasta el tope de disco; la recién escrita nunca se borra.
    options.diskCapBytes = 200 * 1024;
    {
        ThumbnailStore store(options);
        settle(store);
        for (unsigned i = 0; i < 6; ++i)
        {
            std::this_thread::sleep_for(milliseconds(30)); // fechas distintas
            store.submit(PluginId{10 + i}, PluginFormatId::Clap, "ws.disk.n" + std::to_string(i),
                         noiseFrame(640, 360, i + 100));
            settle(store);
            settle(store); // escritura y purga
        }
        const auto stats = store.stats();
        CHECK(stats.diskPurged > 0);
        CHECK(jpgBytesIn(options.directory) <= options.diskCapBytes);
        CHECK(fs::exists(options.directory / (thumbnailFileStem(PluginFormatId::Clap, "ws.disk.n5") + ".jpg")));
        CHECK_FALSE(fs::exists(file)); // la más antigua
        report("disco | tope " + std::to_string(options.diskCapBytes) + " bytes | ocupado " +
               std::to_string(jpgBytesIn(options.directory)) + " | escritos " + std::to_string(stats.diskWrites) +
               " | purgados " + std::to_string(stats.diskPurged));
    }
    // Al arrancar también se purga y se ignoran los restos .tmp.
    std::ofstream(options.directory / "vst3-cortado.jpg.tmp", std::ios::binary) << "x";
    {
        ThumbnailStore store(options);
        settle(store);
        CHECK_FALSE(fs::exists(options.directory / "vst3-cortado.jpg.tmp"));
        CHECK(jpgBytesIn(options.directory) <= options.diskCapBytes);
    }
}

TEST_CASE("ws086 scheduler: cadence after show and every 15 s with 6 per minute at most",
          "[ws086][nowindow][scheduler]")
{
    using T = ThumbnailScheduler::TimePoint;
    const T t0 = T{} + std::chrono::hours(1);
    const PluginId p{1};
    ThumbnailScheduler s;
    CHECK(s.due(t0).empty());
    CHECK_FALSE(s.nextDue(p).has_value());

    s.shown(p, t0);
    CHECK(s.nextDue(p) == t0 + milliseconds(800));
    CHECK(s.due(t0 + milliseconds(799)).empty());
    auto due = s.due(t0 + milliseconds(800));
    REQUIRE(due.size() == 1);
    CHECK(due[0].first == p);
    CHECK(due[0].second == CaptureReason::AfterShow);
    s.captured(p, CaptureReason::AfterShow, t0 + milliseconds(800), 5.0);
    CHECK(s.nextDue(p) == t0 + seconds(3));
    s.shown(p, t0 + seconds(2)); // moverla avisa otra vez de «visible»: no reinicia la cadencia
    CHECK(s.nextDue(p) == t0 + seconds(3));
    s.captured(p, CaptureReason::AfterShow, t0 + seconds(3), 5.0);
    CHECK(s.nextDue(p) == t0 + seconds(18));
    due = s.due(t0 + seconds(18));
    REQUIRE(due.size() == 1);
    CHECK(due[0].second == CaptureReason::Periodic);
    s.captured(p, CaptureReason::Periodic, t0 + seconds(18), 5.0);
    CHECK(s.nextDue(p) == t0 + seconds(33));
    // La de antes de ocultar y refresh no mueven la cadencia.
    s.captured(p, CaptureReason::Refresh, t0 + seconds(20), 5.0);
    CHECK(s.nextDue(p) == t0 + seconds(33));

    // Oculta: sin cadencia; al volver, otra vez 800 ms.
    s.hidden(p);
    CHECK(s.due(t0 + seconds(100)).empty());
    CHECK_FALSE(s.nextDue(p).has_value());
    s.shown(p, t0 + seconds(200));
    CHECK(s.nextDue(p) == t0 + seconds(200) + milliseconds(800));
    // Tocaba pero no se pudo (p. ej. minimizada): se reintenta en 800 ms.
    s.deferred(p, t0 + seconds(201));
    CHECK(s.nextDue(p) == t0 + seconds(201) + milliseconds(800));
    s.forget(p);
    CHECK_FALSE(s.nextDue(p).has_value());

    // Tope: 6 capturas por minuto y editor, de cualquier motivo.
    ThumbnailScheduler r;
    r.shown(p, t0);
    for (int i = 0; i < 6; ++i)
    {
        CHECK(r.allowed(p, t0 + seconds(i)));
        r.captured(p, CaptureReason::Refresh, t0 + seconds(i), 1.0);
    }
    CHECK_FALSE(r.allowed(p, t0 + seconds(6)));
    CHECK(r.capturesInWindow(p, t0 + seconds(6)) == 6);
    CHECK(r.due(t0 + seconds(10)).empty()); // vencida pero sin hueco: queda pendiente
    CHECK(r.allowed(p, t0 + seconds(60)));
    CHECK(r.due(t0 + seconds(60)).size() == 1);
    CHECK(r.allowed(PluginId{2}, t0)); // el tope es por editor
}

TEST_CASE("ws086 scheduler: gestures postpone captures and slow captures space the period",
          "[ws086][nowindow][scheduler]")
{
    using T = ThumbnailScheduler::TimePoint;
    const T t0 = T{} + std::chrono::hours(1);
    const PluginId p{1};
    ThumbnailScheduler s;
    s.shown(p, t0);
    // Gesto de un cliente: nada hasta el `end`.
    s.clientGesture(p, ParamId{1001}, GesturePhase::Begin, t0 + milliseconds(100));
    CHECK(s.gesturing(p, t0 + milliseconds(800)));
    CHECK(s.due(t0 + milliseconds(800)).empty());
    s.clientGesture(p, ParamId{1001}, GesturePhase::End, t0 + seconds(1));
    CHECK(s.due(t0 + seconds(1)).size() == 1);
    // Gesto del plugin (ParamUpdate con gestureActive): cuenta 500 ms tras el último cambio.
    s.pluginGesture(p, t0 + seconds(1));
    CHECK(s.due(t0 + milliseconds(1499)).empty());
    CHECK(s.due(t0 + milliseconds(1500)).size() == 1);
    // Un gesto de cliente sin `end` (cliente caído) deja de bloquear a los 10 s.
    s.clientGesture(p, ParamId{2}, GesturePhase::Begin, t0 + seconds(2));
    CHECK(s.gesturing(p, t0 + seconds(11)));
    CHECK_FALSE(s.gesturing(p, t0 + seconds(12)));
    CHECK_FALSE(s.gesturing(PluginId{7}, t0));

    // Una captura de más de 40 ms en main espacia la periódica de ese editor a 60 s.
    ThumbnailScheduler slow;
    slow.shown(p, t0);
    slow.captured(p, CaptureReason::AfterShow, t0 + milliseconds(800), kThumbnailSlowCaptureMs + 15.0);
    slow.captured(p, CaptureReason::AfterShow, t0 + seconds(3), 10.0);
    CHECK(slow.nextDue(p) == t0 + seconds(63));
    // Si la primera se retrasó más allá de los 3 s, la segunda no va pegada.
    ThumbnailScheduler late;
    late.shown(p, t0);
    late.captured(p, CaptureReason::AfterShow, t0 + seconds(5), 5.0);
    CHECK(late.nextDue(p) == t0 + seconds(5) + milliseconds(800));
}

TEST_CASE("ws086 codec: plugin.thumbnail and editor.open frame round trip and errors", "[ws086][nowindow][protocol]")
{
    ErrorInfo error;
    auto envelope =
        parseCommand(R"({"type":"plugin.thumbnail","id":71,"data":{"nodeId":"pl2","maxWidth":320}})", error);
    REQUIRE(envelope.has_value());
    const auto* byNode = std::get_if<PluginThumbnail>(&envelope->command);
    REQUIRE(byNode != nullptr);
    REQUIRE(byNode->nodeId.has_value());
    CHECK(*byNode->nodeId == PluginId{2});
    CHECK_FALSE(byNode->ref.has_value());
    CHECK(byNode->maxWidth == 320);
    CHECK_FALSE(byNode->refresh);
    CHECK(commandType(envelope->command) == "plugin.thumbnail");
    auto back = parseCommand(serialize(ClientMessage{*envelope}), error);
    REQUIRE(back.has_value());
    const auto& again = std::get<PluginThumbnail>(back->command);
    CHECK(again.nodeId == byNode->nodeId);
    CHECK(again.maxWidth == 320);
    CHECK(back->requestId == 71);

    envelope = parseCommand(
        R"({"type":"plugin.thumbnail","id":72,"data":{"ref":{"format":"CLAP","uid":"ws.test.clap.sidechain"},"refresh":true}})",
        error);
    REQUIRE(envelope.has_value());
    const auto& byRef = std::get<PluginThumbnail>(envelope->command);
    CHECK_FALSE(byRef.nodeId.has_value());
    REQUIRE(byRef.ref.has_value());
    CHECK(byRef.ref->format == PluginFormatId::Clap);
    CHECK(byRef.ref->uid == "ws.test.clap.sidechain");
    CHECK(byRef.maxWidth == 320); // por defecto
    CHECK(byRef.refresh);
    back = parseCommand(serialize(ClientMessage{*envelope}), error);
    REQUIRE(back.has_value());
    const auto& refBack = std::get<PluginThumbnail>(back->command);
    REQUIRE(refBack.ref.has_value());
    CHECK(refBack.ref->uid == "ws.test.clap.sidechain");
    CHECK(refBack.refresh);

    // Exactamente uno de nodeId o ref, y maxWidth en 32..1280.
    CHECK(parseError(R"({"type":"plugin.thumbnail","id":1,"data":{}})") == ErrorCode::ProtocolBadMessage);
    CHECK(
        parseError(R"({"type":"plugin.thumbnail","id":2,"data":{"nodeId":"pl1","ref":{"format":"VST3","uid":"x"}}})") ==
        ErrorCode::ProtocolBadMessage);
    CHECK(parseError(R"({"type":"plugin.thumbnail","id":3,"data":{"nodeId":"pl1","maxWidth":31}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseError(R"({"type":"plugin.thumbnail","id":4,"data":{"nodeId":"pl1","maxWidth":1281}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseError(R"({"type":"plugin.thumbnail","id":5,"data":{"ref":{"format":"XYZ","uid":"x"}}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseCommand(R"({"type":"plugin.thumbnail","id":6,"data":{"nodeId":"pl1","maxWidth":32}})", error));
    CHECK(parseCommand(R"({"type":"plugin.thumbnail","id":7,"data":{"nodeId":"pl1","maxWidth":1280}})", error));

    // editor.open {frame}: "native" por defecto (y no se escribe), "none" ida y vuelta, otro valor no vale.
    envelope = parseCommand(R"({"type":"editor.open","id":8,"data":{"nodeId":"pl1","frame":"none"}})", error);
    REQUIRE(envelope.has_value());
    CHECK(std::get<EditorOpen>(envelope->command).placement.frame == EditorFrame::None);
    const auto openText = serialize(ClientMessage{*envelope});
    CHECK(json::parse(openText)["data"]["frame"] == "none");
    back = parseCommand(openText, error);
    REQUIRE(back.has_value());
    CHECK(std::get<EditorOpen>(back->command).placement.frame == EditorFrame::None);
    envelope = parseCommand(R"({"type":"editor.open","id":9,"data":{"nodeId":"pl1"}})", error);
    REQUIRE(envelope.has_value());
    CHECK(std::get<EditorOpen>(envelope->command).placement.frame == EditorFrame::Native);
    CHECK_FALSE(json::parse(serialize(ClientMessage{*envelope}))["data"].contains("frame"));
    CHECK(parseError(R"({"type":"editor.open","id":10,"data":{"nodeId":"pl1","frame":"glass"}})") ==
          ErrorCode::ProtocolBadMessage);

    // El código nuevo viaja en un `result`.
    CHECK(toString(ErrorCode::PluginNoThumbnail) == "plugin.noThumbnail");
    Result result;
    result.requestId = 11;
    result.ok = false;
    result.revision = 3;
    result.error = ErrorInfo{ErrorCode::PluginNoThumbnail, "sin miniatura", {}};
    const auto parsed = parseServerMessage(serialize(ServerMessage{result}), error);
    REQUIRE(parsed.has_value());
    const auto* resultBack = std::get_if<Result>(&*parsed);
    REQUIRE(resultBack != nullptr);
    REQUIRE(resultBack->error.has_value());
    CHECK(resultBack->error->code == ErrorCode::PluginNoThumbnail);
}

TEST_CASE("ws086 engine: without audio thumbnails are null and plugin.thumbnail fails cleanly",
          "[ws086][nowindow][engine]")
{
    testing::TestEngine engine(testing::routingSession());
    const auto state = engine.state();
    REQUIRE(state.at("plugins").contains("pl1"));
    for (const auto& [id, plugin] : state.at("plugins").items())
    {
        INFO(id);
        REQUIRE(plugin.contains("thumbnail")); // siempre presente
        CHECK(plugin.at("thumbnail").is_null());
    }
    CHECK(testing::errorCodeOf(engine.call(PluginThumbnail{PluginId{1}, std::nullopt, 320, false})) ==
          "plugin.noThumbnail");
    CHECK(testing::errorCodeOf(engine.call(PluginThumbnail{PluginId{99}, std::nullopt, 320, false})) ==
          "notFound.node");
    PluginRef ref;
    ref.format = PluginFormatId::Vst3;
    ref.uid = "ws.not.in.catalog";
    CHECK(testing::errorCodeOf(engine.call(PluginThumbnail{std::nullopt, ref, 320, false})) == "notFound.plugin");
    // Sólo lee: el modo SHOW no la bloquea.
    REQUIRE(engine.call(ShowSet{true}).ok);
    CHECK(testing::errorCodeOf(engine.call(PluginThumbnail{PluginId{1}, std::nullopt, 320, true})) ==
          "plugin.noThumbnail");
    REQUIRE(engine.call(ShowSet{false}).ok);
}

#if defined(_WIN32)
//======================================================================================================================
// Ventanas (Windows): pantallas virtuales fuera del escritorio real
//======================================================================================================================
TEST_CASE("ws086 capture: a hidden or minimized window is never captured", "[ws086][window][capture]")
{
    const auto none = captureEditorWindow(nullptr, 0);
    CHECK(none.status == CaptureStatus::NoWindow);
    CHECK_FALSE(none.frame.valid());
    CHECK(std::string(toString(CaptureStatus::Hidden)) == "hidden");

    WS086_REQUIRE_WINDOWS_ALLOWED();
    // Ventana de herramienta (sin botón en la barra de tareas) que no se activa, creada oculta fuera de toda pantalla.
    const int x = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN) + 600;
    HWND window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"ws086 capture probe", WS_POPUP, x,
                                  100, 320, 200, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    REQUIRE(window != nullptr);
    CHECK(outsideRealDesktop(window));
    const auto before = test::foregroundPid();

    const auto hidden = captureEditorWindow(window, 0);
    CHECK(hidden.status == CaptureStatus::Hidden);
    CHECK_FALSE(hidden.frame.valid());
    CHECK(hidden.mainMs < 5.0);
    CHECK_FALSE(editorWindowCapturable(window));

    // Minimizada sin activarse. Sólo si el sistema oculta las minimizadas (ARW_HIDE): si no, saldría una barra en el
    // escritorio real.
    MINIMIZEDMETRICS metrics{};
    metrics.cbSize = sizeof(metrics);
    const bool hideMinimized = SystemParametersInfoW(SPI_GETMINIMIZEDMETRICS, sizeof(metrics), &metrics, 0) != 0 &&
                               (metrics.iArrange & ARW_HIDE) != 0;
    if (hideMinimized && windowTestBlocker().empty())
    {
        ShowWindow(window, SW_SHOWMINNOACTIVE);
        CHECK(IsIconic(window) != 0);
        const auto minimized = captureEditorWindow(window, 0);
        CHECK(minimized.status == CaptureStatus::Minimized);
        CHECK_FALSE(minimized.frame.valid());
        CHECK_FALSE(editorWindowCapturable(window));
        ShowWindow(window, SW_HIDE);
    }
    else
        WARN("sin la parte minimizada: " << (hideMinimized ? windowTestBlocker() : std::string("ARW_HIDE no activo")));

    // Control: visible (sin activarse, fuera de pantalla) sí se captura.
    if (windowTestBlocker().empty())
    {
        ShowWindow(window, SW_SHOWNOACTIVATE);
        CHECK(editorWindowCapturable(window));
        const auto visible = captureEditorWindow(window, 0);
        CHECK(visible.status == CaptureStatus::Ok);
        CHECK(visible.frame.valid());
        ShowWindow(window, SW_HIDE);
    }
    DestroyWindow(window);
    CHECK(captureEditorWindow(window, 0).status == CaptureStatus::NoWindow);
    if (before != test::thisPid())
        CHECK(test::foregroundPid() != test::thisPid()); // no se robó el primer plano
}

#if defined(_WIN32)
// WS-231: el oráculo de las capturas, sobre imágenes sintéticas (sin ventanas): una captura en blanco o de dos colores
// nunca se da por buena, y una captura con relleno plano más un trazo de texto sí (aunque una rejilla de 48x48 pudiera
// caer entre los trazos). Y la barra gris del host: sin ella el entorno no compone la ventana (SKIP en el test real).
TEST_CASE("ws231 capture: the colour census tells a blank capture from a painted one", "[ws086][ws231][nowindow]")
{
    constexpr int w = 480, h = 300;
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(w) * h * 4, 0);
    const auto frame = [&]
    {
        CapturedFrame f;
        f.width = w;
        f.height = h;
        f.stride = static_cast<std::size_t>(w) * 4;
        f.pixels = pixels.data();
        return f;
    };
    const auto fill = [&](int x0, int y0, int x1, int y1, std::uint8_t r, std::uint8_t g, std::uint8_t b)
    {
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x)
            {
                auto* p = pixels.data() + (static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x)) * 4;
                p[0] = b;
                p[1] = g;
                p[2] = r;
                p[3] = 255;
            }
    };
    fill(0, 0, w, h, 0, 0, 0);
    CHECK(censusOf(frame()).distinct == 1); // negro: en blanco
    // WS-231 (QA): lo ROTO no pasa con un píxel suelto ni con un borde. El criterio mira el ÁREA del editor (sin el 10
    // % de cada lado) y exige que al menos kMinContentFraction de sus píxeles sean distintos del dominante.
    fill(0, 0, w, h, 0, 128, 128);
    fill(240, 150, 241, 151, 255, 255, 255); // todo plano + 1 píxel dentro del área
    CHECK(innerCensusOf(frame()).distinct == 2);
    CHECK(1.0 - innerCensusOf(frame()).dominantFraction < kMinContentFraction);
    fill(0, 0, w, h, 0, 128, 128);
    fill(0, 0, w, 20, 255, 255, 255); // sólo borde: una franja de otro color en el marco (fuera del área)
    fill(0, 0, 20, h, 255, 255, 255);
    fill(w - 20, 0, w, h, 255, 255, 255);
    fill(0, h - 20, w, h, 255, 255, 255);
    CHECK(censusOf(frame()).distinct == 2);
    CHECK(innerCensusOf(frame()).distinct == 1); // dentro del área no hay nada
    CHECK(1.0 - innerCensusOf(frame()).dominantFraction < kMinContentFraction);
    fill(0, 0, w, h, 0, 128, 128);
    fill(0, 0, 1, 1, 255, 255, 255); // un píxel justo en la esquina
    CHECK(1.0 - innerCensusOf(frame()).dominantFraction < kMinContentFraction);
    fill(0, 0, w, h, 0, 128, 128);
    fill(160, 130, 320, 170, 255, 255, 255); // un bloque de texto: contenido de verdad dentro del área
    fill(160, 130, 190, 140, 200, 230, 230);
    fill(190, 130, 220, 140, 120, 190, 190);
    CHECK(innerCensusOf(frame()).distinct > 2);
    CHECK(1.0 - innerCensusOf(frame()).dominantFraction >= kMinContentFraction);
    fill(0, 0, w, h, 0, 128, 128);
    CHECK(censusOf(frame()).distinct == 1); // teal liso: el editor no pintó nada más
    CHECK(censusOf(frame()).dominantFraction > 0.995);
    fill(100, 140, 200, 150, 255, 255, 255); // un renglón de texto blanco sin suavizar: 2 colores
    CHECK(censusOf(frame()).distinct == 2);  // sigue sin valer: >2 exige suavizado o más contenido
    fill(100, 140, 120, 150, 200, 230, 230); // y el suavizado de los bordes del texto: ya es contenido
    fill(150, 140, 170, 150, 120, 190, 190);
    const auto census = censusOf(frame());
    CHECK(census.distinct > 2);
    CHECK(census.dominantFraction < 0.995);
    // La barra del host: franja gris 0x202124 en la fila 1
    fill(0, 0, w, 24, 0x20, 0x21, 0x24);
    CHECK(rowFractionNear(frame(), 1, 0x20, 0x21, 0x24) > 0.5);
    fill(0, 0, w, 24, 0, 128, 128); // sin barra (el entorno no la compuso)
    CHECK(rowFractionNear(frame(), 1, 0x20, 0x21, 0x24) < 0.5);
}
#endif

TEST_CASE("ws086 capture: TestPlugin editor thumbnail has content and no host bar", "[ws086][window][juce]")
{
    ScopedJuceRuntime runtime;
    auto plugin = loadPaintingTestPlugin(480, 360);
    JucePluginEditorHost host(resolverFor(plugin.get()));
    host.setDisplayProvider(virtualDisplays);
    WS086_REQUIRE_WINDOWS_ALLOWED();
    const auto before = test::foregroundPid();
    REQUIRE(host.open(PluginId{1}, offscreen(), EditorFocus{false, 0}).ok);
    runtime.runFor(800); // la primera imagen estable (ADR-0009 anexo A: 253-642 ms)
    const auto jpeg =
        checkEditorThumbnail(host, runtime, PluginFormatId::Vst3, std::string(test::kTestPluginUid), "TestPlugin JUCE");
    saveSample("b-testplugin-320.jpg", jpeg);
    host.close(PluginId{1});
    runtime.runFor(50);
    if (before != test::thisPid())
        CHECK(test::foregroundPid() != test::thisPid());
}

TEST_CASE("ws086 capture: ws-test.clap editor thumbnail has content", "[ws086][window][clap]")
{
    ScopedJuceRuntime runtime;
    auto clap = loadTestClap();
    JucePluginEditorHost host(resolverFor(clap.instance.get()));
    host.setDisplayProvider(virtualDisplays);
    WS086_REQUIRE_WINDOWS_ALLOWED();
    const auto before = test::foregroundPid();
    REQUIRE(host.open(PluginId{1}, offscreen(), EditorFocus{false, 0}).ok);
    runtime.runFor(800);
    const auto jpeg = checkEditorThumbnail(host, runtime, PluginFormatId::Clap, kWsTestClapSidechainId, "ws-test.clap");
    saveSample("b-ws-test-clap-320.jpg", jpeg);
    host.close(PluginId{1});
    runtime.runFor(50);
    if (before != test::thisPid())
        CHECK(test::foregroundPid() != test::thisPid());
}

namespace
{
ws056::RigOptions paintingRig()
{
    ws056::RigOptions options;
    options.testPlugin.editorWidth = 480;
    options.testPlugin.editorHeight = 360;
    options.testPlugin.editorPaints = true;
    options.displayProvider = virtualDisplays;
    return options;
}

void addTestPlugin(ws056::HostRig& rig)
{
    rig.session.channels = {ws056::channel(1, {1}, {1}, {1})};
    rig.session.plugins = {ws056::pluginModel(1, ws056::testPluginRef())};
    rig.session.nextId = {2, 2, 1, 1};
}

std::optional<ThumbnailMeta> liveOf(const AudioRuntime& rt, std::uint32_t id)
{
    for (const auto& plugin : rt.plugins)
        if (plugin.id == PluginId{id})
            return plugin.thumbnail;
    return std::nullopt;
}

/// Bombea hasta que el host no tenga nada pendiente de miniaturas y publica (lo que hace EngineImpl).
void flushThumbnails(ws056::HostRig& rig)
{
    REQUIRE(rig.host->waitThumbnails(seconds(10)));
    if (rig.pump().thumbnailsChanged)
        rig.host->commitThumbnails();
}
} // namespace

TEST_CASE("ws086 host: hidden editor refresh keeps the revision and the process stays idle", "[ws086][window][host]")
{
    ws056::HostRig rig(paintingRig());
    addTestPlugin(rig);
    REQUIRE(rig.start());
    REQUIRE(rig.host->instanceStatus(PluginId{1}) == InstanceStatus::Ready);
    WS086_REQUIRE_WINDOWS_ALLOWED();
    REQUIRE(rig.host->editorCommand(EditorOpen{PluginId{1}, offscreen(), EditorFocus{false, 0}}, rig.session).ok());
    rig.juce.runFor(500);
    rig.tick(800); // reloj de main: toca la primera captura
    flushThumbnails(rig);
    const auto first = liveOf(rig.host->runtime(), 1);
    REQUIRE(first.has_value());
    CHECK(isEditorAspect(first->width, first->height)); // 480x360 lógicos a la escala de la pantalla, <= 640
    CHECK(rig.host->thumbnailStats().captures == 1);

    // Referencia: 2 s con el editor visible y el reloj de main a +10 s (sólo toca la de 3 s; la imagen no cambia).
    {
        const auto cpuStart = processCpuMs();
        const auto wallStart = SteadyClock::now();
        while (SteadyClock::now() - wallStart < seconds(2))
        {
            rig.tick(100);
            rig.juce.runFor(20);
        }
        const double wallMs = std::chrono::duration<double, std::milli>(SteadyClock::now() - wallStart).count();
        flushThumbnails(rig);
        report("editor visible 2 s con cadencia | CPU del proceso " +
               fixed(100.0 * (processCpuMs() - cpuStart) / wallMs, 2) + " % de un núcleo | capturas " +
               std::to_string(rig.host->thumbnailStats().captures - 1) + " | sin revisión nueva " +
               std::to_string(rig.host->thumbnailStats().store.unchanged));
    }
    CHECK(rig.host->thumbnailStats().captures == 2);
    CHECK(liveOf(rig.host->runtime(), 1)->revision == first->revision); // misma imagen: misma revisión

    // Ocultar: una captura justo antes (aún visible), igual a la anterior: sin revisión nueva.
    REQUIRE(rig.host->editorCommand(EditorHide{PluginId{1}}, rig.session).ok());
    flushThumbnails(rig);
    const auto afterHide = rig.host->thumbnailStats();
    CHECK(afterHide.captures == 3);
    CHECK(liveOf(rig.host->runtime(), 1)->revision == first->revision);

    // refresh con el editor oculto: no se captura y se sirve lo guardado.
    std::optional<EditOutcome> got;
    rig.host->requestThumbnail(PluginThumbnail{PluginId{1}, std::nullopt, 320, true}, rig.session,
                               [&](EditOutcome outcome) { got = std::move(outcome); });
    REQUIRE(got.has_value()); // la de 320 está en memoria: al momento
    REQUIRE(got->ok());
    const auto data = json::parse(got->data);
    CHECK(data.at("thumbnailRevision") == first->revision);
    CHECK(data.at("source") == "live");
    CHECK(data.at("width").get<int>() <= 320);
    CHECK(rig.host->thumbnailStats().captures == afterHide.captures);
    CHECK(rig.host->thumbnailStats().notCaptured == afterHide.notCaptured + 1);

    // 2 s con el editor oculto y el reloj de main corriendo (con la ventana visible vencerían capturas): ni capturas
    // ni CPU (capturar una ventana oculta dejaba main al 91-104 %, hallazgo 1).
    const auto cpuStart = processCpuMs();
    const auto wallStart = SteadyClock::now();
    while (SteadyClock::now() - wallStart < seconds(2))
    {
        rig.tick(100);
        rig.juce.runFor(20);
    }
    const double wallMs = std::chrono::duration<double, std::milli>(SteadyClock::now() - wallStart).count();
    const double cpu = 100.0 * (processCpuMs() - cpuStart) / wallMs;
    report("editor oculto 2 s (reloj de main +" + fixed(wallMs / 20.0 * 100.0 / 1000.0, 0) + " s) | CPU del proceso " +
           fixed(cpu, 2) + " % de un núcleo (resolución 15,6 ms) | capturas " +
           std::to_string(rig.host->thumbnailStats().captures - afterHide.captures));
    CHECK(cpu < 5.0);
    CHECK(rig.host->thumbnailStats().captures == afterHide.captures);
    CHECK(liveOf(rig.host->runtime(), 1)->revision == first->revision);

    // Con el patrón cambiado y otra vez visible, la siguiente captura sí da revisión nueva.
    rig.testFormat->lastCreated->setEditorPattern(6);
    WS086_REQUIRE_WINDOWS_ALLOWED();
    REQUIRE(rig.host->editorCommand(EditorShow{PluginId{1}, EditorFocus{false, 0}, std::nullopt}, rig.session).ok());
    rig.juce.runFor(300); // repinta al mostrarse (WM_SHOWWINDOW)
    rig.tick(800);
    flushThumbnails(rig);
    const auto changed = liveOf(rig.host->runtime(), 1);
    REQUIRE(changed.has_value());
    CHECK(changed->revision > first->revision);
    REQUIRE(rig.host->editorCommand(EditorClose{PluginId{1}}, rig.session).ok());
    flushThumbnails(rig);
    CHECK(liveOf(rig.host->runtime(), 1).has_value()); // sobrevive al cierre del editor
}

TEST_CASE("ws086 host: cadence captures and no allocations in the callback during 20 captures",
          "[ws086][window][host][audio]")
{
    ws056::HostRig rig(paintingRig());
    addTestPlugin(rig);
    REQUIRE(rig.start());
    WS086_REQUIRE_WINDOWS_ALLOWED();
    REQUIRE(rig.host->editorCommand(EditorOpen{PluginId{1}, offscreen(), EditorFocus{false, 0}}, rig.session).ok());
    rig.juce.runFor(500);

    std::atomic<bool> stop{false};
    std::atomic<std::uint64_t> allocations{0};
    std::atomic<int> blocks{0};
    std::thread audio(
        [&]
        {
            ScopedAllocationCounter counter;
            while (!stop.load(std::memory_order_acquire))
            {
                blocks.fetch_add(static_cast<int>(rig.sim->renderBlocks(1)));
                std::this_thread::sleep_for(std::chrono::microseconds(500));
            }
            allocations.store(counter.allocations());
        });

    // Cadencia con el reloj de main: 800 ms, 3 s y cada 15 s; un patrón distinto en cada una.
    const auto cpuStart = threadCpuMs();
    const auto wallStart = SteadyClock::now();
    int pattern = 0;
    for (int i = 0; i < 60 && rig.host->thumbnailStats().captures < 20; ++i)
    {
        rig.testFormat->lastCreated->setEditorPattern(++pattern);
        rig.tick(i == 0 ? 800 : (i == 1 ? 2200 : 15000));
        rig.juce.runFor(5);
        flushThumbnails(rig);
    }
    const double wallMs = std::chrono::duration<double, std::milli>(SteadyClock::now() - wallStart).count();
    const double cpu = 100.0 * (threadCpuMs() - cpuStart) / wallMs;
    stop.store(true, std::memory_order_release);
    audio.join();

    const auto stats = rig.host->thumbnailStats();
    INFO("bloques " << blocks.load() << ", capturas " << stats.captures);
    CHECK(stats.captures >= 20);
    CHECK(blocks.load() > 100);
    CHECK(allocations.load() == 0);                    // B-CA3
    CHECK(stats.maxMainMs <= kThumbnailSlowCaptureMs); // B-CA4
    std::vector<double> times = stats.recentMainMs;
    std::sort(times.begin(), times.end());
    REQUIRE_FALSE(times.empty());
    std::ostringstream all;
    for (const auto ms : stats.recentMainMs)
        all << fixed(ms, 2) << " ";
    report("TestPlugin 480x360 | " + std::to_string(stats.captures) +
           " capturas por cadencia con audio simulado | main " + "mediana " + fixed(times[times.size() / 2], 2) +
           " ms, máx " + fixed(stats.maxMainMs, 2) + " ms | " + "hilo de trabajo máx " +
           fixed(stats.store.maxEncodeMs, 2) + " ms | mayor JPEG " + std::to_string(stats.store.largestImageBytes) +
           " bytes | asignaciones en el callback " + std::to_string(allocations.load()) + " en " +
           std::to_string(blocks.load()) + " bloques | CPU de main " + fixed(cpu, 1) +
           " % de un núcleo (bucle del test sin esperas: captura, bombeo y espera al hilo de trabajo)");
    report("TestPlugin | tiempos de main por captura (ms): " + all.str());
    REQUIRE(rig.host->editorCommand(EditorClose{PluginId{1}}, rig.session).ok());
}

TEST_CASE("ws086 host: frame none creates a frameless window without host bar", "[ws086][window][host]")
{
    ScopedJuceRuntime runtime;
    auto plugin = loadPaintingTestPlugin(400, 300);
    JucePluginEditorHost host(resolverFor(plugin.get()));
    host.setDisplayProvider(virtualDisplays);
    struct Events final : EditorListener
    {
        void onEditorAction(PluginId, EditorAction) override
        {
        }
        void onEditorChanged(PluginId, EditorVisibility, const EditorPlacement& placement) override
        {
            last = placement;
        }
        EditorPlacement last;
    } events;
    host.setListener(&events);
    WS086_REQUIRE_WINDOWS_ALLOWED();
    const auto before = test::foregroundPid();
    REQUIRE(host.open(PluginId{1}, offscreen(50, 50, EditorFrame::None), EditorFocus{false, 0}).ok);
    runtime.runFor(500);
    auto* handle = host.nativeWindowHandle(PluginId{1});
    REQUIRE(handle != nullptr);
    CHECK(outsideRealDesktop(handle));
    CHECK(host.frame(PluginId{1}) == EditorFrame::None);
    CHECK(host.hostBarHeight(PluginId{1}) == 0);
    CHECK(events.last.frame == EditorFrame::None);
    const auto insets = host.frameInsets(PluginId{1});
    REQUIRE(insets.has_value());
    CHECK(insets->left == 0);
    CHECK(insets->top == 0);
    CHECK(insets->right == 0);
    CHECK(insets->bottom == 0);
    const auto style = GetWindowLongPtrW(static_cast<HWND>(handle), GWL_STYLE);
    CHECK((style & WS_CAPTION) != WS_CAPTION);
    CHECK((style & WS_THICKFRAME) == 0);
    RECT window{};
    RECT client{};
    GetWindowRect(static_cast<HWND>(handle), &window);
    GetClientRect(static_cast<HWND>(handle), &client);
    CHECK(window.right - window.left == client.right);
    CHECK(window.bottom - window.top == client.bottom);
    // Sólo el editor: tamaño publicado = el del editor, y la captura no recorta nada.
    CHECK(events.last.width == 400);
    CHECK(events.last.height == 300);
    auto captured = captureEditorWindow(handle, host.hostBarHeight(PluginId{1}));
    REQUIRE(captured.status == CaptureStatus::Ok);
    CHECK(captured.frame.height == client.bottom);
    CHECK(rowFractionNear(captured.frame, 1, 0x20, 0x21, 0x24) < 0.5);
    CHECK(frameColours(captured.frame) > 2);

    // Sin recrearla: ocultar y mostrar mantiene la ventana; open() con otro marco se ignora si ya existe.
    host.hide(PluginId{1});
    WS086_REQUIRE_WINDOWS_ALLOWED();
    REQUIRE(host.show(PluginId{1}, EditorFocus{false, 0}).ok);
    runtime.runFor(100);
    CHECK(host.nativeWindowHandle(PluginId{1}) == handle);
    REQUIRE(host.open(PluginId{1}, offscreen(60, 60, EditorFrame::Native), EditorFocus{false, 0}).ok);
    CHECK(host.nativeWindowHandle(PluginId{1}) == handle);
    CHECK(host.frame(PluginId{1}) == EditorFrame::None);
    host.close(PluginId{1});
    CHECK_FALSE(host.frame(PluginId{1}).has_value());
    runtime.runFor(50);
    if (before != test::thisPid())
        CHECK(test::foregroundPid() != test::thisPid());
}

TEST_CASE("ws086 host: window handle only for the local UI", "[ws086][window][host]")
{
    ws056::HostRig rig(paintingRig());
    addTestPlugin(rig);
    REQUIRE(rig.start());
    WS086_REQUIRE_WINDOWS_ALLOWED();
    const auto opened = rig.host->editorCommand(
        EditorOpen{PluginId{1}, offscreen(50, 50, EditorFrame::None), EditorFocus{false, 0}}, rig.session, true);
    REQUIRE(opened.ok());
    const auto local = json::parse(opened.data);
    REQUIRE(local.contains("window"));
    CHECK(local.at("window").get<std::uint64_t>() != 0);
    CHECK(local.at("foreground") == false);
    const auto remote =
        rig.host->editorCommand(EditorShow{PluginId{1}, EditorFocus{false, 0}, std::nullopt}, rig.session);
    REQUIRE(remote.ok());
    CHECK_FALSE(json::parse(remote.data).contains("window"));
    const auto rt = rig.host->runtime();
    REQUIRE(rt.editors.size() == 1);
    CHECK(rt.editors[0].placement.frame == EditorFrame::None);
    REQUIRE(rig.host->editorCommand(EditorClose{PluginId{1}}, rig.session).ok());
}

namespace
{
/// Formato VST3 de prueba: cualquier uid del catálogo falso instancia el TestPlugin con un editor que pinta.
class PaintingFormat final : public PluginFormat
{
public:
    PaintingFormat()
    {
        options_.editorWidth = 480;
        options_.editorHeight = 360;
        options_.editorPaints = true;
    }
    PluginFormatId id() const noexcept override
    {
        return PluginFormatId::Vst3;
    }
    std::vector<fs::path> defaultSearchPaths() const override
    {
        return {};
    }
    std::vector<PluginDescription> describeFile(const fs::path&) override
    {
        return {};
    }
    void instantiate(const PluginDescription& description, const ProcessSetup& setup, InstantiateCallback done) override
    {
        auto real = description;
        real.ref.uid = std::string(test::kTestPluginUid);
        test::TestPluginFormat inner(PluginFormatId::Vst3, options_);
        inner.instantiate(real, setup, std::move(done));
    }

private:
    test::TestPlugin::Options options_;
};

/// Motor real con audio simulado, escáner falso y el hilo del test como main y como hilo de mensajes de JUCE.
struct EngineRig
{
    EngineRig()
    {
        auto session = testing::routingSession();
        session.audio.sampleRate = 48000.0;
        session.audio.bufferSize = 64;
        session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
        session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
        const auto file = dataDir.path / "ws086.wstage";
        REQUIRE(saveSessionFile(file, session, false).ok);
        pluginDir = dataDir.path / "plugins-src";
        fs::create_directories(pluginDir);
        std::ofstream(pluginDir / "WS Thumbnail Probe.vst3", std::ios::binary) << "plugin";

        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = file;
        options.firstPort = testing::testPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.recoverAutosave = false;
        options.autosave = false;
        options.limits = EditionLimits{};
        options.remoteUiDirectory = fs::path{};
        options.audio = EngineAudioMode::Device;
        options.audioEngineFactory = [] { return std::make_unique<audio_detail::SimulatedAudioEngine>(); };
        options.pluginFormats = []
        {
            std::vector<std::unique_ptr<PluginFormat>> formats;
            formats.push_back(std::make_unique<PaintingFormat>());
            return formats;
        };
        const auto dir = pluginDir;
        options.scannerFactory = [dir](PluginCatalog& catalog)
        {
            scan_detail::ScannerOptions scanner;
            scanner.workerExecutable = fs::path(WS_FAKE_WORKER_EXE);
            scanner.formats = {{PluginFormatId::Vst3, {dir}}};
            return scan_detail::createScannerWith(catalog, std::move(scanner));
        };
        options.editorDisplayProvider = virtualDisplays;
        engine = createEngine(options);
        started = engine->start();
        REQUIRE(started.ok);
        discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());

        EngineClient::Options clientOptions;
        clientOptions.port = started.port;
        clientOptions.token = discovery->token;
        std::atomic<bool> done{false};
        bool connected = false;
        std::thread connector(
            [&]
            {
                connected = client.connect(clientOptions, seconds(5));
                done = true;
            });
        while (!done)
            pumpOnce();
        connector.join();
        REQUIRE(connected);
    }

    ~EngineRig()
    {
        client.close();
        engine->stop();
        engine.reset();
    }

    EngineRig(const EngineRig&) = delete;
    EngineRig& operator=(const EngineRig&) = delete;

    void pumpOnce()
    {
        engine->pump();
        juceRuntime.runFor(1);
    }

    /// Bombea `ms` y guarda lo que llegue.
    void collect(int ms, std::vector<ServerMessage>& seen)
    {
        const auto end = SteadyClock::now() + milliseconds(ms);
        while (SteadyClock::now() < end)
        {
            pumpOnce();
            while (auto message = client.receive(milliseconds(0)))
                seen.push_back(std::move(*message));
        }
    }

    Result call(const Command& command, std::vector<ServerMessage>* seen = nullptr)
    {
        const auto id = client.sendCommand(command);
        const auto deadline = SteadyClock::now() + seconds(15);
        while (SteadyClock::now() < deadline)
        {
            pumpOnce();
            while (auto message = client.receive(milliseconds(0)))
            {
                if (const auto* result = std::get_if<Result>(&*message); result && result->requestId == id)
                    return *result;
                if (seen)
                    seen->push_back(std::move(*message));
            }
        }
        FAIL("sin result");
        return {};
    }

    json state()
    {
        std::vector<ServerMessage> seen;
        call(StateGet{}, &seen);
        for (const auto& message : seen)
            if (const auto* full = std::get_if<StateFull>(&message))
                return json::parse(full->state);
        FAIL("state.get sin state.full");
        return {};
    }

    std::string scanAndFindUid()
    {
        if (!call(ScannerStart{}).ok)
            return {};
        const auto deadline = SteadyClock::now() + seconds(20);
        while (SteadyClock::now() < deadline)
        {
            const auto end = SteadyClock::now() + milliseconds(50);
            while (SteadyClock::now() < end)
                pumpOnce();
            const auto data = json::parse(call(PluginsCatalog{}).data);
            if (data.contains("plugins") && !data.at("plugins").empty())
                return data.at("plugins").at(0).at("uid").get<std::string>();
        }
        return {};
    }

    ScopedJuceRuntime juceRuntime; ///< primero: el último en destruirse
    testing::DataDirGuard dataDir;
    fs::path pluginDir;
    std::unique_ptr<Engine> engine;
    EngineStartResult started;
    std::optional<EngineDiscoveryInfo> discovery;
    EngineClient client;
};

json thumbnailData(const Result& result)
{
    REQUIRE(result.ok);
    return json::parse(result.data);
}

JpegBytes fromBase64(const std::string& text)
{
    juce::MemoryOutputStream out;
    REQUIRE(juce::Base64::convertFromBase64(out, juce::String(text)));
    const auto* data = static_cast<const std::uint8_t*>(out.getData());
    return JpegBytes(data, data + out.getDataSize());
}
} // namespace

TEST_CASE("ws086 engine: plugin.thumbnail over the protocol with state deltas and the catalog",
          "[ws086][window][engine]")
{
    // Guarda de ventanas ANTES de construir nada y fuera de las aserciones (regla del proyecto).
    WS086_REQUIRE_WINDOWS_ALLOWED();
    EngineRig rig;
    const auto uid = rig.scanAndFindUid();
    REQUIRE_FALSE(uid.empty());
    PluginRef ref;
    ref.format = PluginFormatId::Vst3;
    ref.uid = uid;
    const auto load = rig.call(PluginLoad{ChannelId{1}, std::nullopt, ref});
    REQUIRE(load.ok);
    const auto nodeId = json::parse(load.data).at("nodeId").get<std::string>();
    const PluginId id{static_cast<std::uint32_t>(std::stoul(nodeId.substr(2)))};
    bool hasEditor = false;
    for (int i = 0; i < 300 && !hasEditor; ++i)
    {
        std::vector<ServerMessage> ignored;
        rig.collect(20, ignored);
        const auto plugins = rig.state().at("plugins");
        hasEditor = plugins.contains(nodeId) && plugins.at(nodeId).value("hasEditor", false);
    }
    REQUIRE(hasEditor);

    // Antes de abrir el editor: sin miniatura en el estado ni en el catálogo, y errores del anexo B.
    auto state = rig.state();
    REQUIRE(state.at("plugins").at(nodeId).contains("thumbnail"));
    CHECK(state.at("plugins").at(nodeId).at("thumbnail").is_null());
    CHECK(testing::errorCodeOf(rig.call(PluginThumbnail{id, std::nullopt, 320, false})) == "plugin.noThumbnail");
    CHECK(testing::errorCodeOf(rig.call(PluginThumbnail{std::nullopt, ref, 320, false})) == "plugin.noThumbnail");
    CHECK(testing::errorCodeOf(rig.call(PluginThumbnail{PluginId{999}, std::nullopt, 320, false})) == "notFound.node");
    PluginRef unknown = ref;
    unknown.uid = "ws.not.in.catalog";
    CHECK(testing::errorCodeOf(rig.call(PluginThumbnail{std::nullopt, unknown, 320, false})) == "notFound.plugin");
    auto catalog = json::parse(rig.call(PluginsCatalog{}).data).at("plugins").at(0);
    REQUIRE(catalog.contains("thumbnail"));
    CHECK(catalog.at("thumbnail").is_null());

    // Editor sin marco: `window` para la UI local y `editors[id].frame`.
    WS086_REQUIRE_WINDOWS_ALLOWED(); // otra vez: justo antes de abrir
    const auto before = test::foregroundPid();
    EditorPlacement placement = offscreen(50, 50, EditorFrame::None);
    const auto opened = rig.call(EditorOpen{id, placement, EditorFocus{false, 0}});
    REQUIRE(opened.ok);
    const auto openedData = json::parse(opened.data);
    REQUIRE(openedData.contains("window"));
    CHECK(openedData.at("window").get<std::uint64_t>() != 0);

    // A los 800 ms (reloj real del motor) llega un delta con cause.source = "thumbnail".
    std::vector<ServerMessage> seen;
    std::optional<Delta> thumbDelta;
    for (int i = 0; i < 40 && !thumbDelta; ++i)
    {
        rig.collect(100, seen);
        for (const auto& message : seen)
            if (const auto* delta = std::get_if<Delta>(&message);
                delta && delta->cause && delta->cause->source == "thumbnail")
                thumbDelta = *delta;
    }
    REQUIRE(thumbDelta.has_value());
    const auto path = "/plugins/" + nodeId + "/thumbnail";
    const auto* op = testing::findOp(*thumbDelta, path);
    REQUIRE(op != nullptr);
    CHECK(op->op == DeltaOpKind::Replace);
    const auto published = json::parse(op->value);
    CHECK(published.at("source") == "live");
    CHECK(isEditorAspect(published.at("width").get<int>(), published.at("height").get<int>()));

    state = rig.state();
    const auto thumb = state.at("plugins").at(nodeId).at("thumbnail");
    CHECK(thumb == published);
    CHECK(state.at("editors").at(nodeId).at("frame") == "none");

    // La imagen: JPEG en base64, decodificable, de ancho <= maxWidth y con contenido.
    const auto small = thumbnailData(rig.call(PluginThumbnail{id, std::nullopt, 320, false}));
    CHECK(small.at("thumbnailRevision") == thumb.at("revision"));
    CHECK(small.at("mime") == "image/jpeg");
    CHECK(small.at("source") == "live");
    const auto jpeg = fromBase64(small.at("data").get<std::string>());
    const auto decoded = decode(jpeg);
    REQUIRE(decoded.isValid());
    CHECK(decoded.getWidth() == small.at("width").get<int>());
    CHECK(decoded.getWidth() <= 320);
    CHECK(gridColours(decoded) > 2);
    saveSample("b-engine-plugin-thumbnail-320.jpg", jpeg);
    report("motor | plugin.thumbnail 320: " + std::to_string(jpeg.size()) + " bytes, base64 " +
           std::to_string(small.at("data").get<std::string>().size()) + " caracteres");
    const auto tiny = thumbnailData(rig.call(PluginThumbnail{id, std::nullopt, 96, false})); // derivada: asíncrona
    CHECK(tiny.at("width") == 96);
    // refresh con el editor visible: captura antes de responder (misma imagen: misma revisión).
    const auto refreshed = thumbnailData(rig.call(PluginThumbnail{id, std::nullopt, 320, true}));
    CHECK(refreshed.at("thumbnailRevision") == thumb.at("revision"));

    // Catálogo: la última vista de ese tipo, por `plugins.catalog` y por `ref`.
    catalog = json::parse(rig.call(PluginsCatalog{}).data).at("plugins").at(0);
    REQUIRE(catalog.at("thumbnail").is_object());
    CHECK(catalog.at("thumbnail").at("width") == published.at("width"));
    const auto byRef = thumbnailData(rig.call(PluginThumbnail{std::nullopt, ref, 320, false}));
    CHECK(byRef.at("source") == "catalog");
    CHECK(byRef.at("thumbnailRevision") == catalog.at("thumbnail").at("revision"));

    // Cerrar el editor no quita la miniatura; llega al disco del motor.
    REQUIRE(rig.call(EditorClose{id}).ok);
    rig.collect(300, seen);
    state = rig.state();
    CHECK(state.at("plugins").at(nodeId).at("thumbnail").at("revision") == thumb.at("revision"));
    CHECK_FALSE(state.at("editors").contains(nodeId));
    CHECK(fs::exists(rig.dataDir.path / "thumbnails" / (thumbnailFileStem(PluginFormatId::Vst3, uid) + ".jpg")));
    if (before != test::thisPid())
        CHECK(test::foregroundPid() != test::thisPid());
}

TEST_CASE("ws086 real: TDR Nova thumbnail", "[ws086][window][real]")
{
    if (envValue("WS_PLUGIN_TESTS") != "1")
        SKIP("WS_PLUGIN_TESTS != 1: tests con plugins reales desactivados");
    const auto dir = envValue("WS_PLUGIN_TESTS_VST3_DIR").empty() ? std::string("C:/Program Files/Common Files/VST3")
                                                                  : envValue("WS_PLUGIN_TESTS_VST3_DIR");
    // WS-255: sólo plugins gratuitos (core/tests/support/RealPluginAllowList.h); TDR Nova lo es.
    const auto file = fs::path(juce::String(dir).toStdString()) / (std::string(test::real_plugins::kNova) + ".vst3");
    if (!test::real_plugins::allowed(file.filename().string()))
        SKIP(test::real_plugins::rejection(file.filename().string()));
    if (!fs::exists(file))
        SKIP("no está " << file.string());
    ScopedJuceRuntime runtime;
    auto format = createJuceVst3Format();
    REQUIRE(format != nullptr);
    const auto descriptions = format->describeFile(file);
    REQUIRE_FALSE(descriptions.empty());
    std::unique_ptr<PluginInstance> instance;
    format->instantiate(descriptions.front(), ProcessSetup{48000.0, 64, 2, descriptions.front().sidechainChannels},
                        [&](std::unique_ptr<PluginInstance> created, std::string) { instance = std::move(created); });
    REQUIRE(instance != nullptr);
    REQUIRE(instance->prepare(ProcessSetup{48000.0, 64, 2, descriptions.front().sidechainChannels}));
    REQUIRE(instance->hasEditor());
    {
        JucePluginEditorHost host(resolverFor(instance.get()));
        host.setDisplayProvider(virtualDisplays);
        WS086_REQUIRE_WINDOWS_ALLOWED();
        const auto before = test::foregroundPid();
        REQUIRE(host.open(PluginId{1}, offscreen(), EditorFocus{false, 0}).ok);
        runtime.runFor(1500);
        // Diez capturas para la mediana del tiempo de main (B-CA4).
        std::vector<double> times;
        for (int i = 0; i < 10; ++i)
        {
            const auto captured = captureEditorWindow(host.nativeWindowHandle(PluginId{1}), kEditorHostBarHeight);
            REQUIRE(captured.status == CaptureStatus::Ok);
            times.push_back(captured.mainMs);
            runtime.runFor(100);
        }
        std::sort(times.begin(), times.end());
        report("TDR Nova | 10 capturas en main: mediana " + fixed(times[5], 2) + " ms, máx " + fixed(times.back(), 2) +
               " ms");
        CHECK(times[5] <= kThumbnailSlowCaptureMs);
        const auto jpeg =
            checkEditorThumbnail(host, runtime, PluginFormatId::Vst3, descriptions.front().ref.uid, "TDR Nova");
        saveSample("b-tdr-nova-320.jpg", jpeg);
        host.close(PluginId{1});
        runtime.runFor(200);
        if (before != test::thisPid())
            CHECK(test::foregroundPid() != test::thisPid());
    }
    instance->release();
}
#endif
