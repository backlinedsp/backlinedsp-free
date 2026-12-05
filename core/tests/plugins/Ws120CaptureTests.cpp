// WS-120: las miniaturas de editores sin marco no salen negras.
//
// - [ws120][blank]: isBlankFrame distingue una imagen sin contenido (negra o de un solo color) de una con contenido.
//   Sin ventanas.
// - [ws120][window] (TestPlugin) y [ws120][real] (WS_PLUGIN_TESTS=1: TDR Nova y Supermassive VST3): abre el editor SIN
// marco
//   en la pantalla virtual del host de editores, captura con cada método por separado y con la cadena completa
//   (`captureEditorWindow`), registra ms y si cada método dio contenido (WS120_EVIDENCE_DIR: guarda un BMP por método)
//   y comprueba la regla del criterio: la captura que se entrega nunca es negra (Ok con contenido o Blank, sin imagen).
//
// Ventanas sólo en la pantalla virtual (a la derecha de las reales); guarda de primer plano e inactividad antes de cada
// apertura; nunca entrada simulada. Nombres de TEST_CASE en ASCII (ctest en Windows).
// WS-255: sólo plugins gratuitos (core/tests/support/RealPluginAllowList.h). Valhalla Supermassive sustituye a
// FabFilter Pro-Q 4 (en trial). Propiedad que cubría Pro-Q 4: su editor sin marco sale negro con PrintWindow (como TDR
// Nova y UA, WS-115 hallazgo 9), es decir, ejercía la rama «Blank» de la regla. TDR Nova la sigue ejerciendo en el
// primer método
// (`printWindow`); si Supermassive pinta con PrintWindow, el registro lo dice y la regla se comprueba igual (Ok con
// contenido o Blank sin imagen).

#include "../support/RealPluginAllowList.h" // WS-255
#include "Ws123Support.h"

#include "plugins/EditorCapture.h"
#include "plugins/EditorWindow.h"
#include "plugins/JucePluginEditorHost.h"
#include "plugins/JucePluginFormats.h"
#include "plugins/JucePluginInstance.h"
#include "plugins/ThumbnailStore.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <fstream>
#include <iostream>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::plugins_detail;
using namespace backlinedsp::ws123; // envOr
using backlinedsp::audio_detail::ScopedJuceRuntime;

namespace
{
CapturedFrame frameOver(std::vector<std::uint8_t>& pixels, int width, int height)
{
    CapturedFrame frame;
    frame.width = width;
    frame.height = height;
    frame.stride = static_cast<std::size_t>(width) * 4;
    frame.pixels = pixels.data();
    return frame;
}
} // namespace

TEST_CASE("ws120 blank: only near-black images are blank, any other single colour is content", "[ws120][blank]")
{
    constexpr int w = 200;
    constexpr int h = 120;
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(w) * h * 4, 0);
    const auto fill = [&](std::uint8_t b, std::uint8_t g, std::uint8_t r, std::uint8_t a)
    {
        for (std::size_t i = 0; i < pixels.size(); i += 4)
        {
            pixels[i] = b;
            pixels[i + 1] = g;
            pixels[i + 2] = r;
            pixels[i + 3] = a;
        }
    };

    fill(0, 0, 0, 0);
    CHECK(isBlankFrame(frameOver(pixels, w, h))); // (b) negro puro

    // (c) negro con ruido por debajo de 8
    std::uint32_t seed = 12345;
    for (std::size_t i = 0; i < pixels.size(); i += 4)
    {
        seed = seed * 1664525u + 1013904223u;
        pixels[i] = pixels[i + 1] = pixels[i + 2] = static_cast<std::uint8_t>((seed >> 24) % 7);
        pixels[i + 3] = 255;
    }
    CHECK(isBlankFrame(frameOver(pixels, w, h)));

    fill(0x8f, 0x6a, 0x4a, 255); // (a) azul pizarra uniforme: la captura es legitima
    CHECK_FALSE(isBlankFrame(frameOver(pixels, w, h)));

    fill(20, 20, 20, 255); // (d) gris 20 uniforme
    CHECK_FALSE(isBlankFrame(frameOver(pixels, w, h)));

    fill(255, 255, 255, 0); // blanco uniforme tampoco es negro
    CHECK_FALSE(isBlankFrame(frameOver(pixels, w, h)));

    // Fondo negro con una franja clara (un eje, un fader): contenido.
    fill(0, 0, 0, 255);
    for (int y = 50; y < 70; ++y)
        for (int x = 0; x < w; ++x)
            pixels[(static_cast<std::size_t>(y) * w + x) * 4 + 1] = 200;
    CHECK_FALSE(isBlankFrame(frameOver(pixels, w, h)));

    CHECK(isBlankFrame(CapturedFrame{})); // sin imagen: sin contenido
    CHECK(std::string(toString(CaptureStatus::Blank)) == "blank");
    CHECK(std::string(toString(CaptureMethod::ScreenBlt)) == "screenBlt");
}

#if defined(_WIN32)
namespace
{
void requireWindowsAllowed()
{
    if (const auto blocker = test::windowTestBlocker(); !blocker.empty())
        SKIP("ventana de prueba no abierta: " << blocker);
}

PluginResolver resolverFor(PluginInstance* instance)
{
    return [instance](PluginId id) -> PluginInstance* { return id == PluginId{1} ? instance : nullptr; };
}

std::unique_ptr<PluginInstance> loadTestPlugin()
{
    test::TestPlugin::Options options;
    options.editorWidth = 800;
    options.editorHeight = 500;
    options.editorResizable = true;
    options.editorPaints = true;
    test::TestPluginFormat format(PluginFormatId::Vst3, options);
    std::unique_ptr<PluginInstance> created;
    format.instantiate(test::testPluginDescription(), ProcessSetup{},
                       [&](std::unique_ptr<PluginInstance> instance, std::string) { created = std::move(instance); });
    REQUIRE(created != nullptr);
    return created;
}

std::unique_ptr<PluginInstance> loadVst3(const std::string& fileName)
{
    if (!test::real_plugins::allowed(fileName)) // WS-255: sólo plugins gratuitos
        SKIP(test::real_plugins::rejection(fileName));
    const auto file =
        std::filesystem::path(envOr("WS_PLUGIN_TESTS_VST3_DIR", "C:/Program Files/Common Files/VST3")) / fileName;
    if (!std::filesystem::exists(file))
        return nullptr;
    auto format = createJuceVst3Format();
    const auto descriptions = format->describeFile(file);
    if (descriptions.empty())
        return nullptr;
    std::unique_ptr<PluginInstance> created;
    format->instantiate(descriptions.front(), ProcessSetup{48000.0, 64, 2},
                        [&](std::unique_ptr<PluginInstance> instance, std::string) { created = std::move(instance); });
    return created;
}

EditorPlacement framelessHole(int width = 900, int height = 560)
{
    const auto display = ws123::virtualDisplays()[0];
    EditorPlacement placement;
    placement.x = display.userX + 80;
    placement.y = display.userY + 120;
    placement.width = width;
    placement.height = height;
    placement.display = 0;
    placement.fullscreen = false;
    placement.frame = EditorFrame::None;
    return placement;
}

void writeBmp(const std::filesystem::path& file, const CapturedFrame& frame)
{
    const auto rowBytes = static_cast<std::uint32_t>(frame.width) * 4;
    const std::uint32_t size = 54 + rowBytes * static_cast<std::uint32_t>(frame.height);
    std::ofstream out(file, std::ios::binary);
    const auto u32 = [&](std::uint32_t v) { out.write(reinterpret_cast<const char*>(&v), 4); };
    const auto u16 = [&](std::uint16_t v) { out.write(reinterpret_cast<const char*>(&v), 2); };
    out.write("BM", 2);
    u32(size);
    u32(0);
    u32(54);
    u32(40);
    u32(static_cast<std::uint32_t>(frame.width));
    u32(static_cast<std::uint32_t>(-frame.height)); // alto negativo: de arriba abajo
    u16(1);
    u16(32);
    u32(0);
    u32(rowBytes * static_cast<std::uint32_t>(frame.height));
    for (int i = 0; i < 4; ++i)
        u32(0);
    for (int y = 0; y < frame.height; ++y)
        out.write(reinterpret_cast<const char*>(frame.pixels + static_cast<std::size_t>(y) * frame.stride), rowBytes);
}

/// Abre `plugin` sin marco en la pantalla virtual, captura con cada método y con la cadena, y comprueba la regla.
/// Devuelve cuántos métodos individuales dieron contenido.
int measureEditor(const std::string& name, std::unique_ptr<PluginInstance> plugin, bool mustCapture,
                  int holeWidth = 900, int holeHeight = 560)
{
    ScopedJuceRuntime juce;
    int withContent = 0;
    JucePluginEditorHost host(resolverFor(plugin.get()));
    host.setDisplayProvider(ws123::virtualDisplays);
    requireWindowsAllowed();
    REQUIRE(host.open(PluginId{1}, framelessHole(holeWidth, holeHeight), EditorFocus{false, 0}).ok);
    juce.runFor(1500); // el editor tarda en pintar la primera vez
    void* window = host.nativeWindowHandle(PluginId{1});
    REQUIRE(window != nullptr);

    const std::string evidenceDir = envOr("WS120_EVIDENCE_DIR", "");
    struct Row
    {
        const char* label;
        std::uint8_t mask;
    };
    const Row rows[] = {{"printWindow", 1}, {"printWindowWhole", 2}, {"children", 4}, {"screenBlt", 8}, {"cadena", 15}};
    for (const auto& row : rows)
    {
        double total = 0.0;
        constexpr int kRuns = 10;
        CaptureResult last;
        for (int i = 0; i < kRuns; ++i)
        {
            last = captureEditorWindowWith(window, 0, row.mask);
            total += last.mainMs;
            juce.runFor(20);
        }
        const bool content = last.status == CaptureStatus::Ok && !isBlankFrame(last.frame);
        std::cout << "[ws120] " << name << " | " << row.label << " | estado " << toString(last.status) << " | metodo "
                  << toString(last.method) << " | contenido " << (content ? "si" : "no") << " | " << (total / kRuns)
                  << " ms/captura | " << last.frame.width << "x" << last.frame.height << std::endl;
        if (content && row.mask != 15)
            ++withContent;
        if (content && !evidenceDir.empty())
        {
            std::string safe = name + "-" + std::to_string(holeWidth) + "x" + std::to_string(holeHeight);
            std::replace(safe.begin(), safe.end(), ' ', '-');
            writeBmp(std::filesystem::path(evidenceDir) / ("08-" + safe + "-" + row.label + ".bmp"), last.frame);
        }
        // Regla del criterio: lo que se entrega nunca es una imagen sin contenido.
        if (last.status == CaptureStatus::Ok)
            CHECK_FALSE(isBlankFrame(last.frame));
        else
            CHECK(last.frame.pixels == nullptr);
    }
    const auto chain = captureEditorWindow(window, 0);
    INFO(name << ": la cadena completa");
    if (mustCapture)
        CHECK(chain.status == CaptureStatus::Ok);
    else
        CHECK((chain.status == CaptureStatus::Ok || chain.status == CaptureStatus::Blank));
    host.close(PluginId{1});
    juce.runFor(300);
    return withContent;
}
} // namespace

TEST_CASE("ws120 window: a frameless TestPlugin editor is captured with content", "[ws120][window]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL();
    CHECK(measureEditor("TestPlugin", loadTestPlugin(), true) >= 1);
}

TEST_CASE("ws120 real: frameless TDR Nova and Supermassive are captured with content or marked blank",
          "[ws120][real][window]")
{
    if (getEnv("WS_PLUGIN_TESTS") != "1")
        SKIP("WS_PLUGIN_TESTS=1 para los plugins reales");
    requireWindowsAllowed();
    // Los plugins reales toman el primer plano al crearse (hallazgo de WS-125, que lo arregla en el motor): aqui solo
    // se registra, no se hace fallar este test por algo que no es de captura.
    test::ForegroundWatch watch;
    for (const auto& name : test::real_plugins::allowedVst3())
    {
        const auto file = name + ".vst3";
        INFO(file);
        auto plugin = loadVst3(file);
        if (plugin == nullptr)
        {
            std::cout << "[ws120] " << file << ": no instalado, se omite" << std::endl;
            continue;
        }
        measureEditor(file, std::move(plugin), name == test::real_plugins::kNova);
        // Hueco menor que el natural (como en WS-115): el motor escala o recorta el editor.
        auto narrow = loadVst3(file);
        REQUIRE(narrow != nullptr);
        measureEditor(file, std::move(narrow), name == test::real_plugins::kNova, 600, 300);
    }
    watch.stop();
    std::cout << "[fg] ws120 real | " << watch.report() << std::endl;
}

TEST_CASE("ws120 window: a blank editor keeps the previous thumbnail and warns once", "[ws120][window][host]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL();
    ws056::RigOptions options;
    options.testPlugin.editorWidth = 480;
    options.testPlugin.editorHeight = 360;
    options.testPlugin.editorPaints = true;
    options.displayProvider = ws123::virtualDisplays;
    ws056::HostRig rig(options);
    rig.session.channels = {ws056::channel(1, {1}, {1}, {1})};
    rig.session.plugins = {ws056::pluginModel(1, ws056::testPluginRef())};
    rig.session.nextId = {2, 2, 1, 1};
    REQUIRE(rig.start());
    const auto flush = [&]
    {
        REQUIRE(rig.host->waitThumbnails(std::chrono::seconds(10)));
        if (rig.pump().thumbnailsChanged)
            rig.host->commitThumbnails();
    };
    const auto live = [&]() -> std::optional<ThumbnailMeta>
    {
        for (const auto& plugin : rig.host->runtime().plugins)
            if (plugin.id == PluginId{1})
                return plugin.thumbnail;
        return std::nullopt;
    };
    const auto warnings = [&]
    {
        return std::count_if(rig.notices.begin(), rig.notices.end(),
                             [](const Notice& notice) { return notice.code == "thumbnail.unavailable"; });
    };

    const auto display = ws123::virtualDisplays().front();
    EditorPlacement placement;
    placement.x = display.userX + 50;
    placement.y = display.userY + 50;
    placement.display = 0;
    placement.fullscreen = false;
    placement.frame = EditorFrame::None;
    placement.width = 480;
    placement.height = 360;
    requireWindowsAllowed();
    REQUIRE(rig.host->editorCommand(EditorOpen{PluginId{1}, placement, EditorFocus{false, 0}}, rig.session).ok());
    rig.juce.runFor(500);

    // 1) Captura buena.
    rig.tick(800);
    flush();
    const auto good = live();
    REQUIRE(good.has_value());
    CHECK(rig.host->thumbnailStats().captures == 1);
    CHECK(rig.host->thumbnailStats().blank == 0);

    // 2) El editor pasa a pintar un solo color: las capturas siguientes son Blank y no pisan la buena.
    rig.testFormat->lastCreated->setEditorPattern(-1);
    // La ventana sin fondo propio no se repinta sola: ocultar y mostrar la repinta (como en ws086).
    REQUIRE(rig.host->editorCommand(EditorHide{PluginId{1}}, rig.session).ok());
    rig.juce.runFor(100);
    requireWindowsAllowed();
    REQUIRE(rig.host->editorCommand(EditorShow{PluginId{1}, EditorFocus{false, 0}, std::nullopt}, rig.session).ok());
    rig.juce.runFor(300);
    flush();
    // Ocultar captura antes (con el contenido bueno todavia); desde aqui toda captura debe salir en blanco.
    const auto baseline = rig.host->thumbnailStats().captures;
    const auto baselineLive = live();
    REQUIRE(baselineLive.has_value());
    CHECK(baselineLive->revision == good->revision);
    for (int i = 0; i < 10 && rig.host->thumbnailStats().blank < 2; ++i)
    {
        rig.tick(15000);
        rig.juce.runFor(5);
        flush();
    }
    const auto stats = rig.host->thumbnailStats();
    CHECK(stats.blank >= 2);
    CHECK(stats.captures == baseline); // ninguna captura sin contenido se entrega al almacen
    const auto kept = live();
    REQUIRE(kept.has_value());
    CHECK(kept->revision == good->revision);
    CHECK(warnings() == 1); // un solo aviso por plugin aunque la captura en blanco se repita

    REQUIRE(rig.host->editorCommand(EditorClose{PluginId{1}}, rig.session).ok());
    flush();
    CHECK(live().has_value());
}
#endif
