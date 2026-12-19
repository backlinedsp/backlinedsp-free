// WS-115: el editor del plugin siempre cabe. Tamaño natural y límites publicados antes de abrir (`editorSize`), ajuste
// a `bounds` por redimensión, escala de contenido o recorte con barras (`editors.<id>.scale/clipped/fitBy`), opciones
// `fit` y `maxScale`, y tope del área útil de la pantalla también con fit "none".
//
// Ventanas: sólo en pantallas virtuales a la derecha de todas las reales (setDisplayProvider/editorDisplayProvider),
// nunca a pantalla completa sobre el escritorio real. Antes de cada apertura se comprueba el primer plano por pid y la
// inactividad del usuario (WindowTestGate.h); si no se cumple, SKIP con el motivo. Nunca se pide el primer plano ni se
// simula entrada (regla del proyecto). Nombres de TEST_CASE en ASCII (ctest en Windows).
//
// El último caso ([ws115][real][engine], sólo con WS_PLUGIN_TESTS=1) es la demostración de funcionamiento: el motor
// real (EngineImpl) con un VST3 real cuyo editor no cabe en los bounds, la conversación por protocolo y la captura.

#include "TestPlugin.h"
#include "clap/TestClapControl.h"
#include "clap/WindowTestGate.h"

#include "../engine/Ws056Support.h"
#include "../protocol/ProtocolTestSupport.h"
#include "../support/RealPluginAllowList.h" // WS-255
#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/engine/Engine.h"
#include "backlinedsp/protocol/Codec.h"
#include "backlinedsp/session/SessionIo.h"
#include "plugins/EditorWindow.h"
#include "plugins/HostedPluginInstance.h"
#include "plugins/JucePluginEditorHost.h"
#include "plugins/JucePluginFormats.h"
#include "plugins/JucePluginInstance.h"
#include "plugins/PluginCatalogImpl.h"
#include "plugins/ScanProtocol.h"
#include "plugins/clap/ClapPluginFormat.h"
#include "plugins/clap/ClapPluginInstance.h"
#include "protocol/EngineClient.h"
#include "protocol/Env.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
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
#endif

using namespace backlinedsp;
using namespace backlinedsp::plugins_detail;
using backlinedsp::audio_detail::ScopedJuceRuntime;
using backlinedsp::test::windowTestBlocker;
using json = nlohmann::json;
namespace fs = std::filesystem;

namespace
{
constexpr ProcessSetup kStereo64{48000.0, 64, 2};
constexpr int kPrimary = 1;   // la pantalla principal virtual es la segunda (1200 x 760 útiles)
constexpr int kSecondary = 0; // la primera no lo es (1000 x 660 útiles)

void requireWindowsAllowed()
{
    if (const auto blocker = windowTestBlocker(); !blocker.empty())
        SKIP("ventana de prueba no abierta: " << blocker);
}

/// Dos pantallas virtuales a la derecha de todas las reales (píxeles lógicos de JUCE), como en EditorPlacementTests.
std::vector<EditorDisplay> virtualDisplays()
{
    const auto total = juce::Desktop::getInstance().getDisplays().getTotalBounds(false);
    const int base = total.getRight() + 600;
    std::vector<EditorDisplay> displays(2);
    displays[0] = {base, 100, 1000, 700, base, 100, 1000, 660, 1.0, false};
    displays[1] = {base + 1100, 100, 1200, 800, base + 1100, 100, 1200, 760, 2.0, true};
    return displays;
}

struct Events final : EditorListener
{
    void onEditorAction(PluginId, EditorAction) override
    {
    }

    void onEditorChanged(PluginId, EditorVisibility visibility, const EditorPlacement& placement) override
    {
        last = placement;
        lastVisibility = visibility;
        ++count;
    }

    void onEditorSizeKnown(PluginId, const EditorSize& size, bool scalableKnown) override
    {
        sizes.push_back(size);
        lastScalableKnown = scalableKnown;
    }

    EditorPlacement last;
    EditorVisibility lastVisibility = EditorVisibility::Closed;
    int count = 0;
    std::vector<EditorSize> sizes;
    bool lastScalableKnown = false;
};

PluginResolver resolverFor(PluginInstance* instance)
{
    return [instance](PluginId id) -> PluginInstance* { return id == PluginId{1} ? instance : nullptr; };
}

test::TestPlugin::Options editorOptions(int width, int height, bool resizable = false)
{
    test::TestPlugin::Options options;
    options.editorWidth = width;
    options.editorHeight = height;
    options.editorResizable = resizable;
    options.editorPaints = true;
    return options;
}

std::unique_ptr<JucePluginInstance> loadJuce(const test::TestPlugin::Options& options)
{
    test::TestPluginFormat format(PluginFormatId::Vst3, options);
    std::unique_ptr<PluginInstance> created;
    format.instantiate(test::testPluginDescription(), ProcessSetup{},
                       [&](std::unique_ptr<PluginInstance> instance, std::string) { created = std::move(instance); });
    REQUIRE(created != nullptr);
    auto* juceInstance = asJucePluginInstance(created.get());
    REQUIRE(juceInstance != nullptr);
    created.release();
    return std::unique_ptr<JucePluginInstance>(juceInstance);
}

struct ClapPlugin
{
    std::unique_ptr<ClapPluginInstance> instance;
    const ws_test_clap_control* control = nullptr;

    const clap_plugin_t* plugin() const
    {
        return instance->clapPlugin();
    }
};

ClapPlugin loadClap(bool resizable)
{
    auto format = createClapFormat();
    const auto descriptions = format->describeFile(fs::path(WS_TEST_CLAP).lexically_normal());
    const auto it = std::find_if(descriptions.begin(), descriptions.end(),
                                 [](const PluginDescription& d) { return d.ref.uid == kWsTestClapSidechainId; });
    REQUIRE(it != descriptions.end());
    std::unique_ptr<PluginInstance> created;
    format->instantiate(*it, kStereo64,
                        [&](std::unique_ptr<PluginInstance> instance, std::string) { created = std::move(instance); });
    REQUIRE(created != nullptr);
    auto* clap = asClapPluginInstance(created.get());
    REQUIRE(clap != nullptr);
    created.release();
    ClapPlugin loaded;
    loaded.instance.reset(clap);
    loaded.control =
        static_cast<const ws_test_clap_control*>(loaded.plugin()->get_extension(loaded.plugin(), kWsTestClapControlId));
    REQUIRE(loaded.control != nullptr);
    loaded.control->gui_configure(loaded.plugin(), kGuiModeEmbedded, resizable);
    return loaded;
}

EditorPlacement request(int x, int y, int width, int height, int display, bool fullscreen)
{
    EditorPlacement placement;
    placement.x = x;
    placement.y = y;
    placement.width = width;
    placement.height = height;
    placement.display = display;
    placement.fullscreen = fullscreen;
    return placement;
}

/// El editor en el hueco de la app (WS-086 b / WS-092): sin marco ni barra, `bounds` es sólo el editor.
EditorPlacement frameless(int x, int y, int width, int height, int display = kPrimary)
{
    auto placement = request(x, y, width, height, display, false);
    placement.frame = EditorFrame::None;
    return placement;
}

EditorShowResult openAt(JucePluginEditorHost& host, const EditorPlacement& placement)
{
    requireWindowsAllowed(); // antes de cada apertura (regla del proyecto)
    return host.open(PluginId{1}, placement, EditorFocus{false, 0});
}

bool inside(const EditorPlacement& applied, int x, int y, int width, int height)
{
    return applied.x >= x && applied.y >= y && applied.x + applied.width <= x + width &&
           applied.y + applied.height <= y + height;
}

bool insideUserArea(const EditorPlacement& placement, const EditorDisplay& display)
{
    return inside(placement, display.userX, display.userY, display.userWidth, display.userHeight);
}
} // namespace

//======================================================================================================================
// Protocolo y catálogo (sin ventanas)
//======================================================================================================================
TEST_CASE("ws115 protocol: editor.open and editor.show carry fit and maxScale", "[ws115][nowindow][protocol]")
{
    ErrorInfo error;
    const auto open = parseClientMessage(
        R"({"type":"editor.open","id":1,"data":{"nodeId":"pl2","bounds":{"x":0,"y":0,"width":1000,"height":500},"display":0,"fullscreen":false,"frame":"none","fit":"none","maxScale":1.5,"focus":{"bringToFront":false,"clientPid":0}}})",
        error);
    REQUIRE(open.has_value());
    const auto* envelope = std::get_if<CommandEnvelope>(&*open);
    REQUIRE(envelope != nullptr);
    const auto* c = std::get_if<EditorOpen>(&envelope->command);
    REQUIRE(c != nullptr);
    CHECK(c->placement.fit == EditorFit::None);
    CHECK(c->placement.maxScale == 1.5);

    // Ida y vuelta: se conservan; sin ellos (cliente 1.0) valen auto y 1, y no se escriben.
    const auto text = serialize(ClientMessage{*envelope});
    CHECK(text.find("\"fit\":\"none\"") != std::string::npos);
    const auto again = parseClientMessage(text, error);
    REQUIRE(again.has_value());
    const auto* c2 = std::get_if<EditorOpen>(&std::get<CommandEnvelope>(*again).command);
    REQUIRE(c2 != nullptr);
    CHECK(c2->placement.fit == EditorFit::None);
    CHECK(c2->placement.maxScale == 1.5);

    const auto plain = parseClientMessage(
        R"({"type":"editor.open","id":2,"data":{"nodeId":"pl2","focus":{"bringToFront":false,"clientPid":0}}})", error);
    REQUIRE(plain.has_value());
    const auto& plainEnvelope = std::get<CommandEnvelope>(*plain);
    const auto* c3 = std::get_if<EditorOpen>(&plainEnvelope.command);
    REQUIRE(c3 != nullptr);
    CHECK(c3->placement.fit == EditorFit::Auto);
    CHECK(c3->placement.maxScale == 1.0);
    const auto plainText = serialize(ClientMessage{plainEnvelope});
    CHECK(plainText.find("\"fit\"") == std::string::npos);
    CHECK(plainText.find("maxScale") == std::string::npos);

    // editor.show: fit y maxScale viajan con la colocación.
    const auto show = parseClientMessage(
        R"({"type":"editor.show","id":3,"data":{"nodeId":"pl2","bounds":{"x":0,"y":0,"width":800,"height":600},"fit":"auto","maxScale":0.75,"focus":{"bringToFront":false,"clientPid":0}}})",
        error);
    REQUIRE(show.has_value());
    const auto* s = std::get_if<EditorShow>(&std::get<CommandEnvelope>(*show).command);
    REQUIRE(s != nullptr);
    REQUIRE(s->placement.has_value());
    CHECK(s->placement->fit == EditorFit::Auto);
    CHECK(s->placement->maxScale == 0.75);

    // Valores no válidos: protocol.badMessage.
    for (
        const auto* bad :
        {R"({"type":"editor.open","id":4,"data":{"nodeId":"pl2","fit":"stretch"}})",
         R"({"type":"editor.open","id":5,"data":{"nodeId":"pl2","maxScale":3}})",
         R"({"type":"editor.open","id":6,"data":{"nodeId":"pl2","maxScale":0.25}})",
         R"({"type":"editor.show","id":7,"data":{"nodeId":"pl2","bounds":{"x":0,"y":0,"width":8,"height":8},"fit":1}})"})
    {
        INFO(bad);
        ErrorInfo badError;
        CHECK_FALSE(parseClientMessage(bad, badError).has_value());
        CHECK(badError.code == ErrorCode::ProtocolBadMessage);
    }
}

TEST_CASE("ws115 catalog: the editor size is cached per uid and version and survives a reload",
          "[ws115][nowindow][catalog]")
{
    testing::DataDirGuard dir;
    const auto catalogDir = dir.path / "plugins";
    const auto file = dir.path / "fake" / "WS TestPlugin.vst3";
    fs::create_directories(file.parent_path());
    std::ofstream(file) << "ws115";
    const auto description = test::testPluginDescription();
    EditorSize size;
    size.width = 1600;
    size.height = 1000;
    size.minWidth = size.maxWidth = 1600;
    size.minHeight = size.maxHeight = 1000;
    size.scalable = true;
    {
        scan_detail::CatalogImpl catalog(catalogDir);
        REQUIRE(catalog.load());
        catalog.store(file, scan_detail::fileSignature(file), {description});
        REQUIRE(catalog.save());
        CHECK_FALSE(catalog.find(description.ref.format, description.ref.uid)->editorSize.has_value());
        // Otra versión: no es la del catálogo, no se guarda.
        CHECK_FALSE(catalog.rememberEditorSize(description.ref.format, description.ref.uid, "9.9.9", size));
        CHECK(catalog.rememberEditorSize(description.ref.format, description.ref.uid, description.ref.version, size));
    }
    scan_detail::CatalogImpl reopened(catalogDir);
    REQUIRE(reopened.load());
    const auto found = reopened.find(description.ref.format, description.ref.uid);
    REQUIRE(found.has_value());
    REQUIRE(found->editorSize.has_value());
    CHECK(*found->editorSize == size);

    // Un archivo nuevo o cambiado (el escáner lo vuelve a describir) pierde la caché: se vuelve a medir.
    reopened.store(file, scan_detail::fileSignature(file), {description});
    CHECK_FALSE(reopened.find(description.ref.format, description.ref.uid)->editorSize.has_value());
}

TEST_CASE("ws115 measure: JUCE and CLAP editors are measured without a window", "[ws115][nowindow][measure]")
{
    ScopedJuceRuntime runtime;
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();

    auto fixed = loadJuce(editorOptions(1600, 1000));
    EditorMeasureStats stats;
    const auto size = fixed->measureEditor(stats);
    REQUIRE(size.has_value());
    CHECK(stats.error.empty());
    CHECK(size->width == 1600);
    CHECK(size->height == 1000);
    CHECK_FALSE(size->resizable);
    CHECK(size->minWidth == 1600);
    CHECK(size->maxHeight == 1000);
    CHECK(size->scalable); // el editor JUCE se escala con una transformación
    CHECK(stats.totalMs() >= 0.0);
    CHECK(fixed->juceProcessor().getActiveEditor() == nullptr); // destruido
    std::cout << "[06] ws115 medir en frio TestPlugin 1600x1000: crear " << stats.createMs << " ms, leer y probar "
              << stats.probeMs << " ms, destruir " << stats.destroyMs << " ms" << std::endl;

    auto ignoring = editorOptions(1600, 1000);
    ignoring.editorIgnoresScale = true;
    auto stubborn = loadJuce(ignoring);
    const auto stubbornSize = stubborn->measureEditor(stats);
    REQUIRE(stubbornSize.has_value());
    CHECK_FALSE(stubbornSize->scalable);

    auto resizable = loadJuce(editorOptions(640, 480, true));
    const auto resizableSize = resizable->measureEditor(stats);
    REQUIRE(resizableSize.has_value());
    CHECK(resizableSize->resizable);
    CHECK(resizableSize->width == 640);
    CHECK(resizableSize->minWidth == 200);
    CHECK(resizableSize->minHeight == 150);
    CHECK(resizableSize->maxWidth == 2000);
    CHECK(resizableSize->maxHeight == 1500);

    auto clap = loadClap(false);
    const auto clapSize = clap.instance->measureEditor(stats);
#if defined(_WIN32)
    REQUIRE(clapSize.has_value());
    CHECK(stats.error.empty());
    CHECK(clapSize->width == static_cast<int>(kWsGuiDefaultWidth));
    CHECK(clapSize->height == static_cast<int>(kWsGuiDefaultHeight));
    CHECK_FALSE(clapSize->resizable);
    CHECK_FALSE(clapSize->scalable); // set_scale se acepta pero get_size no cambia
#else
    // WS-240: ws-test.clap sólo tiene GUI de prueba en Windows (TestClapPlugin.cpp, nativeGuiApi()): fuera de Windows
    // no admite la API nativa y no hay editor que medir. Se comprueba que entonces no se inventa un tamaño. Medir un
    // editor CLAP en macOS queda pendiente de una GUI Cocoa en el plugin de prueba.
    CHECK_FALSE(clapSize.has_value());
#endif
    CHECK(clap.instance->guiClient() == nullptr);

    CHECK(juce::Desktop::getInstance().getNumComponents() == desktopBefore); // ninguna ventana
}

//======================================================================================================================
// Ventanas (Windows; pantallas virtuales)
//======================================================================================================================
#if defined(_WIN32)
TEST_CASE("ws115 fit: a fixed 1600x1000 editor in 1200x600 bounds is scaled to 0.6", "[ws115][window][juce]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime runtime;
    auto plugin = loadJuce(editorOptions(1600, 1000));
    JucePluginEditorHost host(resolverFor(plugin.get()));
    host.setDisplayProvider(virtualDisplays);
    Events events;
    host.setListener(&events);
    const auto displays = virtualDisplays();
    const int x = displays[kPrimary].userX;
    const int y = displays[kPrimary].userY + 20;

    REQUIRE(openAt(host, frameless(x, y, 1200, 600)).ok);
    runtime.runFor(100);
    const auto applied = events.last;
    CHECK(applied.fitBy == EditorFitBy::Scale);
    CHECK(applied.scale == 0.6);
    CHECK_FALSE(applied.clipped);
    CHECK(applied.width == 960);
    CHECK(applied.height == 600);
    CHECK(inside(applied, x, y, 1200, 600));
    const auto info = host.surfaceInfo(PluginId{1});
    REQUIRE(info.has_value());
    CHECK(info->contentWidth == 960);
    CHECK(info->contentHeight == 600);
    CHECK(info->contentScale == 0.6);

    // El tamaño natural se avisó al crear la ventana y, tras el ajuste, con la escala ya probada.
    REQUIRE_FALSE(events.sizes.empty());
    CHECK(events.sizes.front().width == 1600);
    CHECK(events.sizes.front().height == 1000);
    CHECK(events.sizes.back().scalable);
    CHECK(events.lastScalableKnown);

    // Recolocar con los mismos bounds no cambia nada; con otros mayores, otra escala.
    requireWindowsAllowed();
    REQUIRE(host.showAt(PluginId{1}, frameless(x, y, 1200, 600), EditorFocus{false, 0}).ok);
    CHECK(events.last.scale == 0.6);
    CHECK(events.last.width == 960);
    requireWindowsAllowed();
    REQUIRE(host.showAt(PluginId{1}, frameless(x, y, 1200, 750), EditorFocus{false, 0}).ok);
    CHECK(events.last.scale == 0.75);
    CHECK(events.last.width == 1200);
    CHECK(events.last.height == 750);

    // El plugin crece solo (opción de tamaño propia): la ventana no sale de los bounds, se recorta.
    auto* editor = plugin->juceProcessor().getActiveEditor();
    REQUIRE(editor != nullptr);
    editor->setSize(2400, 1500); // a 0,75: 1800 x 1125
    runtime.runFor(50);
    CHECK(events.last.clipped);
    CHECK(events.last.fitBy == EditorFitBy::Clip);
    CHECK(inside(events.last, x, y, 1200, 750));
    host.close(PluginId{1});
}

TEST_CASE("ws115 fit: an editor that ignores the scale is clipped to the bounds", "[ws115][window][juce]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime runtime;
    auto options = editorOptions(1600, 1000);
    options.editorIgnoresScale = true;
    auto plugin = loadJuce(options);
    JucePluginEditorHost host(resolverFor(plugin.get()));
    host.setDisplayProvider(virtualDisplays);
    Events events;
    host.setListener(&events);
    const auto displays = virtualDisplays();
    const int x = displays[kPrimary].userX;
    const int y = displays[kPrimary].userY + 20;

    REQUIRE(openAt(host, frameless(x, y, 1200, 600)).ok);
    runtime.runFor(100);
    const auto applied = events.last;
    CHECK(applied.clipped);
    CHECK(applied.fitBy == EditorFitBy::Clip);
    CHECK(applied.scale == 1.0);
    CHECK(applied.x == x); // la ventana es exactamente los bounds
    CHECK(applied.y == y);
    CHECK(applied.width == 1200);
    CHECK(applied.height == 600);
    CHECK_FALSE(events.sizes.back().scalable);
    CHECK(events.lastScalableKnown);
    host.close(PluginId{1});
}

TEST_CASE("ws115 fit: a native plugin view is clipped with a window region", "[ws115][window][clap]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime runtime;
    auto clap = loadClap(false); // 400 x 300 píxeles físicos (267 x 200 lógicos al 150 %), sin escala de contenido
    JucePluginEditorHost host(resolverFor(clap.instance.get()));
    host.setDisplayProvider(virtualDisplays);
    Events events;
    host.setListener(&events);
    const auto displays = virtualDisplays();
    const int x = displays[kSecondary].userX + 10;
    const int y = displays[kSecondary].userY + 10;

    // Bounds menores que el editor con cualquier escala de pantalla hasta el 250 %.
    REQUIRE(openAt(host, frameless(x, y, 150, 100, kSecondary)).ok);
    runtime.runFor(150);
    const auto applied = events.last;
    CHECK(applied.clipped);
    CHECK(applied.fitBy == EditorFitBy::Clip);
    CHECK(applied.width == 150);
    CHECK(applied.height == 100);
    auto* child = static_cast<HWND>(host.pluginParentHandle(PluginId{1}));
    REQUIRE(child != nullptr);
    RECT box{};
    const int region = GetWindowRgnBox(child, &box);
    CHECK(region != ERROR); // la vista nativa tiene región: no tapa las barras de desplazamiento
    const double scale = host.surfaceInfo(PluginId{1})->scale;
    const int visibleWidth = static_cast<int>(std::lround((150 - kEditorScrollBarThickness) * scale));
    const int visibleHeight = static_cast<int>(std::lround((100 - kEditorScrollBarThickness) * scale));
    INFO("region " << box.left << "," << box.top << " " << box.right << "x" << box.bottom << " escala " << scale);
    CHECK(box.right - box.left <= visibleWidth + 1);
    CHECK(box.bottom - box.top <= visibleHeight + 1);
    CHECK(box.right - box.left >= visibleWidth - 2);

    // Con bounds de sobra el recorte (y la región) desaparecen.
    requireWindowsAllowed();
    REQUIRE(host.showAt(PluginId{1}, frameless(x, y, 900, 600, kSecondary), EditorFocus{false, 0}).ok);
    runtime.runFor(50);
    CHECK_FALSE(events.last.clipped);
    CHECK(events.last.fitBy == EditorFitBy::None);
    CHECK(GetWindowRgnBox(child, &box) == ERROR);
    host.close(PluginId{1});
}

TEST_CASE("ws115 fit: a resizable editor with a fixed aspect is resized within its limits", "[ws115][window][juce]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime runtime;
    auto options = editorOptions(400, 200, true);
    options.editorAspect = 2.0;
    auto plugin = loadJuce(options);
    JucePluginEditorHost host(resolverFor(plugin.get()));
    host.setDisplayProvider(virtualDisplays);
    Events events;
    host.setListener(&events);
    const auto displays = virtualDisplays();
    const int x = displays[kPrimary].userX;
    const int y = displays[kPrimary].userY;

    REQUIRE(openAt(host, frameless(x, y, 1000, 700)).ok);
    runtime.runFor(100);
    CHECK(events.last.fitBy == EditorFitBy::Resize);
    CHECK(events.last.scale == 1.0);
    CHECK_FALSE(events.last.clipped);
    CHECK(events.last.width == 1000);
    CHECK(events.last.height == 500); // la proporción 2:1 manda
    CHECK(events.last.y == y + 100);  // centrada en los bounds
    CHECK(inside(events.last, x, y, 1000, 700));

    // Más grande que su máximo (2000 x 1500 con proporción 2:1): su máximo, centrado.
    requireWindowsAllowed();
    REQUIRE(host.showAt(PluginId{1}, frameless(x, y, 1200, 760), EditorFocus{false, 0}).ok);
    CHECK(events.last.width == 1200);
    CHECK(events.last.height == 600);
    host.close(PluginId{1});
}

TEST_CASE("ws115 fit: maxScale above 1 enlarges a small fixed editor", "[ws115][window][juce]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime runtime;
    auto plugin = loadJuce(editorOptions(400, 300));
    JucePluginEditorHost host(resolverFor(plugin.get()));
    host.setDisplayProvider(virtualDisplays);
    Events events;
    host.setListener(&events);
    const auto displays = virtualDisplays();
    const int x = displays[kPrimary].userX;
    const int y = displays[kPrimary].userY;

    auto placement = frameless(x, y, 1000, 700);
    REQUIRE(openAt(host, placement).ok); // maxScale 1: no se amplía
    CHECK(events.last.scale == 1.0);
    CHECK(events.last.width == 400);
    placement.maxScale = 2.0;
    requireWindowsAllowed();
    REQUIRE(host.showAt(PluginId{1}, placement, EditorFocus{false, 0}).ok);
    CHECK(events.last.fitBy == EditorFitBy::Scale);
    CHECK(events.last.scale == 2.0);
    CHECK(events.last.width == 800);
    CHECK(events.last.height == 600);
    placement.maxScale = 0.5; // y por debajo de 1, el tope reduce aunque quepa
    requireWindowsAllowed();
    REQUIRE(host.showAt(PluginId{1}, placement, EditorFocus{false, 0}).ok);
    CHECK(events.last.scale == 0.5);
    CHECK(events.last.width == 200);
    host.close(PluginId{1});
}

TEST_CASE("ws115 fit: fit none keeps the WS-063 behavior except the screen cap", "[ws115][window][juce]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime runtime;
    const auto displays = virtualDisplays();
    Events events;

    SECTION("bounds smaller than a fixed editor: anchored, not clipped")
    {
        auto plugin = loadJuce(editorOptions(400, 300));
        JucePluginEditorHost host(resolverFor(plugin.get()));
        host.setDisplayProvider(virtualDisplays);
        host.setListener(&events);
        const int x = displays[kPrimary].userX + 100;
        const int y = displays[kPrimary].userY + 100;
        auto placement = request(x, y, 200, 100, kPrimary, false);
        placement.fit = EditorFit::None;
        REQUIRE(openAt(host, placement).ok);
        CHECK(events.last.width == 400);
        CHECK(events.last.height == 300 + kEditorHostBarHeight);
        CHECK(events.last.x == x);
        CHECK(events.last.y == y);
        CHECK(events.last.fitBy == EditorFitBy::None);
        CHECK_FALSE(events.last.clipped);
        CHECK(events.last.scale == 1.0);
        host.close(PluginId{1});
    }

    SECTION("a floating window at its natural size never exceeds the usable area of the screen")
    {
        auto plugin = loadJuce(editorOptions(1600, 1000));
        JucePluginEditorHost host(resolverFor(plugin.get()));
        host.setDisplayProvider(virtualDisplays);
        host.setListener(&events);
        const auto& d = displays[kSecondary]; // 1000 x 660 útiles
        auto placement = request(d.userX + 40, d.userY + 40, 0, 0, kSecondary, false);
        placement.fit = EditorFit::None;
        REQUIRE(openAt(host, placement).ok);
        runtime.runFor(100);
        CHECK(insideUserArea(events.last, d));
        CHECK(events.last.fitBy == EditorFitBy::Scale);
        CHECK(events.last.scale < 1.0);
        CHECK(events.last.display == kSecondary);

        // Pantalla completa con fit none: el mismo tope.
        auto full = request(0, 0, 0, 0, kSecondary, true);
        full.fit = EditorFit::None;
        requireWindowsAllowed();
        REQUIRE(host.showAt(PluginId{1}, full, EditorFocus{false, 0}).ok);
        CHECK(insideUserArea(events.last, d));
        host.close(PluginId{1});
    }
}

TEST_CASE("ws115 measure: an open editor is never measured a second time", "[ws115][window][juce]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime runtime;
    auto plugin = loadJuce(editorOptions(400, 300));
    JucePluginEditorHost host(resolverFor(plugin.get()));
    host.setDisplayProvider(virtualDisplays);
    const auto displays = virtualDisplays();
    REQUIRE(openAt(host, frameless(displays[kPrimary].userX, displays[kPrimary].userY, 600, 400)).ok);
    const int created = test::TestPlugin::editorsCreated();
    EditorMeasureStats stats;
    CHECK_FALSE(plugin->measureEditor(stats).has_value());
    CHECK_FALSE(stats.error.empty());
    CHECK(test::TestPlugin::editorsCreated() == created);
    host.close(PluginId{1});
}
#endif

//======================================================================================================================
// Motor: editorSize publicado antes de abrir y caché en el catálogo
//======================================================================================================================
namespace
{
/// Motor real (EngineImpl) con audio simulado en el hilo del test (que es main y bombea motor y JUCE a la vez).
struct EngineRig
{
    EngineRig(const fs::path& sessionFile, std::function<std::vector<std::unique_ptr<PluginFormat>>()> formats,
              EditorDisplayProvider displays = {}, bool coldMeasure = false)
    {
        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = sessionFile;
        options.firstPort = testing::testPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.recoverAutosave = false;
        options.autosave = false;
        options.limits = EditionLimits{};
        options.remoteUiDirectory = fs::path{};
        options.audio = EngineAudioMode::Device;
        options.audioEngineFactory = [] { return audio_detail::createSimulatedAudioEngine({}); };
        if (formats)
            options.pluginFormats = std::move(formats);
        options.editorDisplayProvider = std::move(displays);
        options.coldEditorMeasure = coldMeasure;
        engine = createEngine(options);
        started = engine->start();
        REQUIRE(started.ok);
        const auto discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());
        EngineClient::Options clientOptions;
        clientOptions.port = started.port;
        clientOptions.token = discovery->token;
        clientOptions.kind = ClientKind::DesktopUi; // la UI local: el result de editor.open lleva `window`
        clientOptions.name = "ws115";
        std::atomic<bool> done{false};
        bool connected = false;
        std::thread connector(
            [&]
            {
                connected = client.connect(clientOptions, std::chrono::seconds(5));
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
        juceRuntime->runFor(1);
    }

    void pumpFor(int ms)
    {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (std::chrono::steady_clock::now() < end)
            pumpOnce();
    }

    Result call(const Command& command, std::vector<ServerMessage>* seen = nullptr)
    {
        const auto id = client.sendCommand(command);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (std::chrono::steady_clock::now() < deadline)
        {
            pumpOnce();
            while (auto message = client.receive(std::chrono::milliseconds(0)))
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

    /// Bombea hasta que `plugins.<id>.editorSize` deja de ser null (o `timeoutMs`).
    json waitEditorSize(const std::string& id, int timeoutMs)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        json doc;
        do
        {
            pumpFor(50);
            doc = state();
            if (doc["plugins"][id]["editorSize"].is_object())
                return doc;
        } while (std::chrono::steady_clock::now() < deadline);
        return doc;
    }

    ScopedJuceRuntime* juceRuntime = nullptr;
    std::unique_ptr<Engine> engine;
    EngineStartResult started;
    EngineClient client;
};

/// Sesión con un canal y un plugin (pl1) de la referencia `ref`, con audio simulado.
fs::path writeSession(const fs::path& dir, const PluginRef& ref)
{
    SessionModel session;
    session.id = "ws115";
    session.name = "WS-115";
    session.audio.sampleRate = 48000.0;
    session.audio.bufferSize = 64;
    session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
    session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
    session.channels = {ws056::channel(1, {1}, {1}, {1})};
    session.plugins = {ws056::pluginModel(1, ref)};
    session.nextId = {2, 2, 1, 1};
    const auto file = dir / "ws115.wstage";
    REQUIRE(saveSessionFile(file, session, false).ok);
    return file;
}
} // namespace

namespace
{
/// Catálogo con la descripción del TestPlugin (y, si se da, el tamaño del editor en caché).
void seedCatalog(const fs::path& dataDir, std::optional<EditorSize> cached = std::nullopt)
{
    auto description = test::testPluginDescription();
    description.editorSize = cached;
    scan_detail::CatalogImpl catalog(dataDir / "plugins");
    REQUIRE(catalog.load());
    const auto file = dataDir / "fake-plugins" / "WS TestPlugin.vst3";
    fs::create_directories(file.parent_path());
    std::ofstream(file) << "ws115";
    catalog.store(file, scan_detail::fileSignature(file), {description});
    REQUIRE(catalog.save());
}

std::optional<EditorSize> cachedSize(const fs::path& dataDir)
{
    const auto description = test::testPluginDescription();
    scan_detail::CatalogImpl catalog(dataDir / "plugins");
    REQUIRE(catalog.load());
    const auto found = catalog.find(description.ref.format, description.ref.uid);
    REQUIRE(found.has_value());
    return found->editorSize;
}

std::function<std::vector<std::unique_ptr<PluginFormat>>()> fixedEditorFormats()
{
    return []
    {
        std::vector<std::unique_ptr<PluginFormat>> list;
        list.push_back(std::make_unique<test::TestPluginFormat>(PluginFormatId::Vst3, editorOptions(1600, 1000)));
        return list;
    };
}

void checkFixed1600x1000(const json& size)
{
    REQUIRE(size.is_object());
    CHECK(size["width"] == 1600);
    CHECK(size["height"] == 1000);
    CHECK(size["resizable"] == false);
    CHECK(size["minWidth"] == 1600);
    CHECK(size["maxHeight"] == 1000);
    CHECK(size["scalable"] == true);
}
} // namespace

TEST_CASE("ws115 engine: editorSize from the catalog cache is published before any editor.open",
          "[ws115][nowindow][engine]")
{
    ScopedJuceRuntime juce; // primero: el último en destruirse
    testing::DataDirGuard dataDir;
    EditorSize cached;
    cached.width = 1600;
    cached.height = 1000;
    cached.minWidth = cached.maxWidth = 1600;
    cached.minHeight = cached.maxHeight = 1000;
    cached.scalable = true;
    seedCatalog(dataDir.path, cached);
    const int editorsBefore = test::TestPlugin::editorsCreated();
    EngineRig rig(writeSession(dataDir.path, test::testPluginDescription().ref), fixedEditorFormats());
    rig.juceRuntime = &juce;
    const auto doc = rig.waitEditorSize("pl1", 3000);
    INFO(doc["plugins"]["pl1"].dump());
    checkFixed1600x1000(doc["plugins"]["pl1"]["editorSize"]);
    CHECK(doc["editors"].empty());                              // ninguna ventana
    CHECK(test::TestPlugin::editorsCreated() == editorsBefore); // ningún editor creado para medir
}

TEST_CASE("ws115 engine: without cache the size waits for editor.open unless the cold measure is on",
          "[ws115][nowindow][engine]")
{
    ScopedJuceRuntime juce;
    testing::DataDirGuard dataDir;
    seedCatalog(dataDir.path);
    const auto session = writeSession(dataDir.path, test::testPluginDescription().ref);
    const int editorsBefore = test::TestPlugin::editorsCreated();
    {
        // Por defecto (EngineOptions::coldEditorMeasure = false): null y ningún editor creado.
        EngineRig rig(session, fixedEditorFormats());
        rig.juceRuntime = &juce;
        rig.pumpFor(600);
        const auto doc = rig.state();
        CHECK(doc["plugins"]["pl1"]["instance"] == "ready");
        CHECK(doc["plugins"]["pl1"]["hasEditor"] == true);
        CHECK(doc["plugins"]["pl1"]["editorSize"].is_null());
        CHECK(test::TestPlugin::editorsCreated() == editorsBefore);
    }
    CHECK_FALSE(cachedSize(dataDir.path).has_value());
    {
        // Con la medida en frío: publicado sin abrir ninguna ventana, con un editor creado y destruido, y en la caché.
        EngineRig rig(session, fixedEditorFormats(), {}, true);
        rig.juceRuntime = &juce;
        const auto doc = rig.waitEditorSize("pl1", 5000);
        INFO(doc["plugins"]["pl1"].dump());
        checkFixed1600x1000(doc["plugins"]["pl1"]["editorSize"]);
        CHECK(doc["editors"].empty());
        CHECK(test::TestPlugin::editorsCreated() == editorsBefore + 1);
    }
    const auto cached = cachedSize(dataDir.path);
    REQUIRE(cached.has_value());
    CHECK(cached->width == 1600);
    CHECK(cached->scalable);
}

#if defined(_WIN32)
TEST_CASE("ws115 engine: the first editor.open publishes the size fits the editor and caches it",
          "[ws115][window][engine]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime juce;
    testing::DataDirGuard dataDir;
    seedCatalog(dataDir.path);
    const auto session = writeSession(dataDir.path, test::testPluginDescription().ref);
    const auto displays = virtualDisplays();
    {
        EngineRig rig(session, fixedEditorFormats(), virtualDisplays);
        rig.juceRuntime = &juce;
        rig.pumpFor(200);
        CHECK(rig.state()["plugins"]["pl1"]["editorSize"].is_null());
        EditorOpen open;
        open.nodeId = PluginId{1};
        open.placement = frameless(displays[kPrimary].userX, displays[kPrimary].userY + 20, 1200, 600, kPrimary);
        requireWindowsAllowed();
        const auto result = rig.call(open);
        REQUIRE(result.ok);
        rig.pumpFor(150);
        const auto doc = rig.state();
        INFO(doc["editors"].dump());
        checkFixed1600x1000(doc["plugins"]["pl1"]["editorSize"]);
        const auto& editor = doc["editors"]["pl1"];
        CHECK(editor["fitBy"] == "scale");
        CHECK(editor["scale"] == 0.6);
        CHECK(editor["clipped"] == false);
        CHECK(editor["bounds"]["width"] == 960);
        CHECK(editor["bounds"]["height"] == 600);
        CHECK(rig.call(EditorClose{PluginId{1}}).ok);
        rig.pumpFor(100);
    }
    const auto cached = cachedSize(dataDir.path);
    REQUIRE(cached.has_value());
    CHECK(cached->width == 1600);
    CHECK(cached->height == 1000);
}
#endif

//======================================================================================================================
// Funcionamiento: motor real + VST3 real cuyo editor no cabe (WS_PLUGIN_TESTS=1)
// WS-255: sólo plugins gratuitos (core/tests/support/RealPluginAllowList.h). Antes UADx Enigmatic (de pago, editor de
// 1140x772); ahora TDR Nova, cuyo editor fijo de 830x598 tampoco cabe en el hueco de 1000x500 (en alto) ni en la
// pantalla pequeña de 800x560 (en las dos dimensiones). Lo que se pierde: un editor que no cabe en ninguna dimensión
// del hueco; se mantiene la propiedad que mide el test (el editor se ajusta y se publica dentro de los límites).
//======================================================================================================================
#if defined(_WIN32)
namespace
{
/// PrintWindow(PW_RENDERFULLCONTENT) a PNG, sin traer la ventana al frente (como RealPluginTests).
bool capturePng(HWND window, const fs::path& file)
{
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
    juce::Image image(juce::Image::ARGB, width, height, false);
    {
        juce::Image::BitmapData data(image, juce::Image::BitmapData::writeOnly);
        const auto* source = static_cast<const std::uint8_t*>(bits);
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
            {
                const auto* pixel = source + (static_cast<std::size_t>(y) * width + x) * 4;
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
}

std::string envOr(const char* name, const std::string& fallback)
{
    const auto value = getEnv(name);
    return value.empty() ? fallback : value;
}
} // namespace

TEST_CASE("ws115 real engine: a real editor larger than the bounds is fitted and published",
          "[ws115][real][engine][editor]")
{
    if (getEnv("WS_PLUGIN_TESTS") != "1")
        SKIP("WS_PLUGIN_TESTS != 1: tests con plugins reales desactivados");
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime juce;
    testing::DataDirGuard dataDir;
    const auto pluginName = envOr("WS_PLUGIN_TESTS_WS115_ENGINE", std::string(test::real_plugins::kNova));
    if (!test::real_plugins::allowed(pluginName)) // WS-255: sólo plugins gratuitos
        SKIP(test::real_plugins::rejection(pluginName));
    const auto outDir = envOr("WS_PLUGIN_TESTS_OUT", "");
    const auto log = [](const std::string& line) { std::cout << "[08] " << line << std::endl; };
    const auto stamp = [start = std::chrono::steady_clock::now()]
    {
        return "t+" +
               std::to_string(static_cast<int>(
                   std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count())) +
               " ms";
    };

    // El catálogo como lo dejaría el escáner: la descripción real del archivo, sin editorSize.
    const auto file =
        fs::path(envOr("WS_PLUGIN_TESTS_VST3_DIR", "C:/Program Files/Common Files/VST3")) / (pluginName + ".vst3");
    REQUIRE(fs::exists(file));
    auto vst3 = createJuceVst3Format();
    auto descriptions = vst3->describeFile(file);
    REQUIRE_FALSE(descriptions.empty());
    {
        scan_detail::CatalogImpl catalog(dataDir.path / "plugins");
        REQUIRE(catalog.load());
        catalog.store(file, scan_detail::fileSignature(file), descriptions);
        REQUIRE(catalog.save());
    }
    const auto ref = descriptions.front().ref;
    log("plugin " + ref.name + " (" + std::string(toString(ref.format)) + " " + ref.uid + " v" + ref.version +
        "), catálogo sin editorSize, EngineOptions::coldEditorMeasure = false (por defecto)");

    // Pantallas virtuales a la derecha de las reales: la 0 grande (el hueco de la app), la 1 pequeña (tope de
    // pantalla).
    const auto total = juce::Desktop::getInstance().getDisplays().getTotalBounds(false);
    const int base = total.getRight() + 600;
    std::vector<EditorDisplay> displays(2);
    displays[0] = {base, 100, 2400, 1600, base, 100, 2400, 1560, 1.0, true};
    displays[1] = {base + 2500, 100, 800, 600, base + 2500, 100, 800, 560, 1.0, false};
    const EditorDisplayProvider provider = [displays] { return displays; };
    log("pantallas virtuales fuera del escritorio: 0 = 2400x1560 útiles, 1 = 800x560 útiles");
    const auto session = writeSession(dataDir.path, ref);
    const auto send = [&](EngineRig& rig, const Command& command)
    {
        log(stamp() + " -> " + serialize(ClientMessage{CommandEnvelope{0, command}}));
        const auto result = rig.call(command);
        log(stamp() + " <- result ok=" + std::string(result.ok ? "true" : "false") +
            (result.data.empty() ? std::string() : " data=" + result.data) +
            (result.error ? " error=" + result.error->message : std::string()));
        return result;
    };
    const auto capture = [&](EngineRig& rig, const Result& opened, const std::string& name)
    {
        rig.pumpFor(1500); // primer pintado
        const auto window =
            opened.data.empty() ? std::uint64_t{0} : json::parse(opened.data).value("window", std::uint64_t{0});
        if (outDir.empty() || window == 0)
            return;
        const auto png = fs::path(outDir) / name;
        const bool ok = capturePng(reinterpret_cast<HWND>(static_cast<std::uintptr_t>(window)), png);
        log(std::string("captura ") + (ok ? png.filename().string() : "FALLIDA"));
    };

    {
        log("== arranque 1 (sin caché)");
        EngineRig rig(session, {}, provider); // formatos integrados: el VST3 real
        rig.juceRuntime = &juce;
        rig.pumpFor(1000);
        auto doc = rig.state();
        log(stamp() + " <- state.full plugins.pl1: instance=" + doc["plugins"]["pl1"]["instance"].dump() +
            " hasEditor=" + doc["plugins"]["pl1"]["hasEditor"].dump() +
            " editorSize=" + doc["plugins"]["pl1"]["editorSize"].dump() + " editors=" + doc["editors"].dump());
        REQUIRE(doc["plugins"]["pl1"]["instance"] == "ready");

        if (const auto blocker = windowTestBlocker(); !blocker.empty())
        {
            log("editor.open omitido: " + blocker);
            SKIP("ventana de prueba no abierta: " << blocker);
        }
        // 1) El hueco de la app: 1000 x 500 sin marco (el editor de TDR Nova mide 830 x 598; antes UA, 1140 x 772).
        EditorOpen hole;
        hole.nodeId = PluginId{1};
        hole.placement = frameless(displays[0].userX + 60, displays[0].userY + 60, 1000, 500, 0);
        const auto opened = send(rig, hole);
        REQUIRE(opened.ok);
        rig.pumpFor(1500);
        doc = rig.state();
        const auto editor = doc["editors"]["pl1"];
        log(stamp() + " <- state.full editors.pl1=" + editor.dump());
        log(stamp() + " <- state.full plugins.pl1.editorSize=" + doc["plugins"]["pl1"]["editorSize"].dump());
        CHECK(doc["plugins"]["pl1"]["editorSize"].is_object());
        CHECK(editor["bounds"]["width"] <= 1000);
        CHECK(editor["bounds"]["height"] <= 500);
        CHECK(editor["bounds"]["x"] >= hole.placement.x);
        CHECK(editor["bounds"]["y"] >= hole.placement.y);
        CHECK(editor["bounds"]["x"].get<int>() + editor["bounds"]["width"].get<int>() <= hole.placement.x + 1000);
        CHECK(editor["bounds"]["y"].get<int>() + editor["bounds"]["height"].get<int>() <= hole.placement.y + 500);
        CHECK(editor["fitBy"] != "none");
        log("natural " + doc["plugins"]["pl1"]["editorSize"]["width"].dump() + "x" +
            doc["plugins"]["pl1"]["editorSize"]["height"].dump() + " -> ventana " + editor["bounds"]["width"].dump() +
            "x" + editor["bounds"]["height"].dump() + " dentro del hueco 1000x500, por " + editor["fitBy"].dump() +
            " (scale " + editor["scale"].dump() + ", clipped " + editor["clipped"].dump() + ")");
        send(rig, EditorClose{PluginId{1}});
        rig.pumpFor(300);

        // 2) Lo mismo con marco y barra de host (la ventana sin marco no se captura con PrintWindow: hallazgo de
        // WS-115).
        EditorOpen framed = hole;
        framed.placement.frame = EditorFrame::Native;
        requireWindowsAllowed();
        const auto openedFramed = send(rig, framed);
        REQUIRE(openedFramed.ok);
        capture(rig, openedFramed, "08-1-hueco-1000x500-con-marco.png");
        doc = rig.state();
        log(stamp() + " <- state.full editors.pl1=" + doc["editors"]["pl1"].dump());
        CHECK(doc["editors"]["pl1"]["bounds"]["height"] <= 500);

        // 3) Ventana flotante a tamaño natural (fit none) en la pantalla pequeña: nunca mayor que su área útil.
        EditorShow floating;
        floating.nodeId = PluginId{1};
        floating.placement = request(displays[1].userX + 20, displays[1].userY + 20, 0, 0, 1, false);
        floating.placement->fit = EditorFit::None;
        requireWindowsAllowed();
        const auto shown = send(rig, floating);
        CHECK(shown.ok);
        capture(rig, openedFramed, "08-2-flotante-fit-none-pantalla-800x560.png");
        doc = rig.state();
        log(stamp() + " <- state.full editors.pl1=" + doc["editors"]["pl1"].dump());
        const auto& b = doc["editors"]["pl1"]["bounds"];
        CHECK(b["x"] >= displays[1].userX);
        CHECK(b["y"] >= displays[1].userY);
        CHECK(b["x"].get<int>() + b["width"].get<int>() <= displays[1].userX + 800);
        CHECK(b["y"].get<int>() + b["height"].get<int>() <= displays[1].userY + 560);
        send(rig, EditorClose{PluginId{1}});
        rig.pumpFor(300);
    }
    {
        log("== arranque 2 (misma máquina y catálogo)");
        EngineRig rig(session, {}, provider);
        rig.juceRuntime = &juce;
        rig.pumpFor(1000);
        const auto doc = rig.state();
        log(stamp() + " <- state.full plugins.pl1: instance=" + doc["plugins"]["pl1"]["instance"].dump() +
            " editorSize=" + doc["plugins"]["pl1"]["editorSize"].dump() + " editors=" + doc["editors"].dump() +
            " (antes de ningún editor.open: de la caché del catálogo)");
        CHECK(doc["plugins"]["pl1"]["editorSize"].is_object());
        CHECK(doc["editors"].empty());
    }
}
#endif
