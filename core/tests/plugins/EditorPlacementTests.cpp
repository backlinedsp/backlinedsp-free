// WS-063: la ventana del editor respeta `bounds`, `display` y `fullscreen` y el host publica lo realmente aplicado.
// JUCE (TestPlugin con editor de prueba, fijo o redimensionable) y CLAP (ws-test.clap, descriptor sidechain).
//
// Todas las ventanas se abren fuera del escritorio: el host usa pantallas virtuales (setDisplayProvider) situadas a la
// derecha de la pantalla virtual real, de modo que ni «pantalla completa» ni el reposicionamiento tocan nada visible.
// Antes de cada apertura se comprueba el primer plano por pid y la inactividad del usuario (WindowTestGate.h); si no se
// cumple, SKIP con el motivo. Nunca se pide el primer plano ni se simula entrada (regla del proyecto).

#include "../support/ScopedTestThread.h" // WS-319
#include "AllocationCounter.h"
#include "TestPlugin.h"
#include "clap/TestClapControl.h"
#include "clap/WindowTestGate.h"

#include "audio/JuceRuntime.h"
#include "backlinedsp/protocol/Codec.h"
#include "plugins/EditorWindow.h"
#include "plugins/HostedPluginInstance.h"
#include "plugins/JucePluginEditorHost.h"
#include "plugins/JucePluginInstance.h"
#include "plugins/clap/ClapPluginFormat.h"
#include "plugins/clap/ClapPluginInstance.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::plugins_detail;
using backlinedsp::audio_detail::ScopedJuceRuntime;
using backlinedsp::test::ScopedAllocationCounter;
using backlinedsp::test::windowTestBlocker;

namespace
{
constexpr ProcessSetup kStereo64{48000.0, 64, 2};
constexpr int kPrimary = 1;   // la pantalla principal virtual es la segunda
constexpr int kSecondary = 0; // y la primera no lo es

void requireWindowsAllowed()
{
    if (const auto blocker = windowTestBlocker(); !blocker.empty())
        SKIP("ventana de prueba no abierta: " << blocker);
}

/// Dos pantallas virtuales a la derecha de todas las reales (píxeles lógicos de JUCE): la 0 no es la principal, la 1
/// sí. El área útil es algo menor que el área total (como con la barra de tareas).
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

    EditorPlacement last;
    EditorVisibility lastVisibility = EditorVisibility::Closed;
    int count = 0;
};

PluginResolver resolverFor(PluginInstance* instance)
{
    return [instance](PluginId id) -> PluginInstance* { return id == PluginId{1} ? instance : nullptr; };
}

struct JuceEditorPlugin
{
    std::unique_ptr<JucePluginInstance> instance;
};

JuceEditorPlugin loadJuce(int width, int height, bool resizable)
{
    test::TestPlugin::Options options;
    options.editorWidth = width;
    options.editorHeight = height;
    options.editorResizable = resizable;
    test::TestPluginFormat format(PluginFormatId::Vst3, options);
    std::unique_ptr<PluginInstance> created;
    format.instantiate(test::testPluginDescription(), ProcessSetup{},
                       [&](std::unique_ptr<PluginInstance> instance, std::string) { created = std::move(instance); });
    REQUIRE(created != nullptr);
    auto* juceInstance = asJucePluginInstance(created.get());
    REQUIRE(juceInstance != nullptr);
    created.release();
    return {std::unique_ptr<JucePluginInstance>(juceInstance)};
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
    const auto descriptions = format->describeFile(std::filesystem::path(WS_TEST_CLAP).lexically_normal());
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

/// Abre tras la guarda; sin petición de foco.
EditorShowResult openAt(JucePluginEditorHost& host, const EditorPlacement& placement)
{
    return host.open(PluginId{1}, placement, EditorFocus{false, 0});
}

/// La ventana (área cliente) ocupa el área útil de la pantalla descontado el marco nativo, salvo `slack` píxeles.
bool coversUserArea(const EditorPlacement& placement, const EditorDisplay& display, const EditorFrameInsets& frame,
                    int slack)
{
    const int left = display.userX + frame.left;
    const int top = display.userY + frame.top;
    const int width = display.userWidth - frame.left - frame.right;
    const int height = display.userHeight - frame.top - frame.bottom;
    return placement.x >= left - 1 && placement.y >= top - 1 && placement.x + placement.width <= left + width + 1 &&
           placement.y + placement.height <= top + height + 1 && placement.width >= width - slack &&
           placement.height >= height - slack;
}

/// La ventana está contenida en el área útil de la pantalla.
bool insideUserArea(const EditorPlacement& placement, const EditorDisplay& display)
{
    return placement.x >= display.userX && placement.y >= display.userY &&
           placement.x + placement.width <= display.userX + display.userWidth &&
           placement.y + placement.height <= display.userY + display.userHeight;
}
} // namespace

//======================================================================================================================
// Protocolo (sin ventanas)
//======================================================================================================================
TEST_CASE("ws063 protocol: editor.show carries optional bounds display and fullscreen", "[ws063][nowindow][protocol]")
{
    ErrorInfo error;
    const auto withBounds = parseClientMessage(
        R"({"type":"editor.show","id":3,"data":{"nodeId":"pl2","bounds":{"x":10,"y":20,"width":640,"height":480},"display":1,"fullscreen":false,"focus":{"bringToFront":true,"clientPid":42}}})",
        error);
    REQUIRE(withBounds.has_value());
    const auto* envelope = std::get_if<CommandEnvelope>(&*withBounds);
    REQUIRE(envelope != nullptr);
    const auto* show = std::get_if<EditorShow>(&envelope->command);
    REQUIRE(show != nullptr);
    REQUIRE(show->placement.has_value());
    CHECK(show->placement->x == 10);
    CHECK(show->placement->y == 20);
    CHECK(show->placement->width == 640);
    CHECK(show->placement->height == 480);
    CHECK(show->placement->display == 1);
    CHECK_FALSE(show->placement->fullscreen);
    CHECK(show->focus.bringToFront);

    // Serializar y volver a leer conserva el pedido.
    const auto text = serialize(ClientMessage{*envelope});
    const auto again = parseClientMessage(text, error);
    REQUIRE(again.has_value());
    const auto* envelope2 = std::get_if<CommandEnvelope>(&*again);
    REQUIRE(envelope2 != nullptr);
    const auto* show2 = std::get_if<EditorShow>(&envelope2->command);
    REQUIRE(show2 != nullptr);
    REQUIRE(show2->placement.has_value());
    CHECK(show2->placement->width == 640);
    CHECK(show2->placement->display == 1);

    // Sin bounds, display ni fullscreen: el comando de siempre.
    const auto plain = parseClientMessage(
        R"({"type":"editor.show","id":4,"data":{"nodeId":"pl2","focus":{"bringToFront":false,"clientPid":0}}})", error);
    REQUIRE(plain.has_value());
    const auto* show3 = std::get_if<EditorShow>(&std::get<CommandEnvelope>(*plain).command);
    REQUIRE(show3 != nullptr);
    CHECK_FALSE(show3->placement.has_value());
}

//======================================================================================================================
// JUCE
//======================================================================================================================
#if defined(_WIN32)
TEST_CASE("ws063 juce: fullscreen fills the usable area of the requested display", "[ws063][window][juce]")
{
    requireWindowsAllowed(); // SKIP con motivo antes de cualquier aserción (regla de ventanas)
    ScopedJuceRuntime runtime;
    auto plugin = loadJuce(400, 300, true);
    JucePluginEditorHost host(resolverFor(plugin.instance.get()));
    host.setDisplayProvider(virtualDisplays);
    Events events;
    host.setListener(&events);
    const auto displays = virtualDisplays();

    requireWindowsAllowed();
    const auto before = test::foregroundPid();
    const auto shown = host.open(PluginId{1}, request(5, 5, 0, 0, kSecondary, true), EditorFocus{false, 0});
    REQUIRE(shown.ok);
    runtime.runFor(100);
    CHECK(events.lastVisibility == EditorVisibility::Visible);
    CHECK(events.last.fullscreen);
    CHECK(events.last.display == kSecondary);
    CHECK(coversUserArea(events.last, displays[kSecondary], *host.frameInsets(PluginId{1}), 1));
    if (before != test::thisPid())
        CHECK(test::foregroundPid() != test::thisPid()); // no se robó el primer plano
    const auto info = host.surfaceInfo(PluginId{1});
    REQUIRE(info.has_value());
    CHECK(info->contentWidth == events.last.width);
    CHECK(info->contentHeight == events.last.height - kEditorHostBarHeight);
    host.close(PluginId{1});
}

TEST_CASE("ws063 juce: bounds resize a resizable editor to the exact size", "[ws063][window][juce]")
{
    requireWindowsAllowed(); // SKIP con motivo antes de cualquier aserción (regla de ventanas)
    ScopedJuceRuntime runtime;
    auto plugin = loadJuce(400, 300, true);
    JucePluginEditorHost host(resolverFor(plugin.instance.get()));
    host.setDisplayProvider(virtualDisplays);
    Events events;
    host.setListener(&events);
    const auto displays = virtualDisplays();
    const int x = displays[kPrimary].userX + 50;
    const int y = displays[kPrimary].userY + 80;

    REQUIRE(openAt(host, request(x, y, 640, 480, kPrimary, false)).ok);
    runtime.runFor(100);
    CHECK(events.last.x == x);
    CHECK(events.last.y == y);
    CHECK(events.last.width == 640);
    CHECK(events.last.height == 480);
    CHECK(events.last.display == kPrimary);
    CHECK_FALSE(events.last.fullscreen);
    const auto info = host.surfaceInfo(PluginId{1});
    REQUIRE(info.has_value());
    CHECK(info->resizable);
    CHECK(info->contentWidth == 640);
    CHECK(info->contentHeight == 480 - kEditorHostBarHeight);
    host.close(PluginId{1});
}

TEST_CASE("ws063 juce: bounds with a fixed editor center the window without cropping", "[ws063][window][juce]")
{
    requireWindowsAllowed(); // SKIP con motivo antes de cualquier aserción (regla de ventanas)
    ScopedJuceRuntime runtime;
    auto plugin = loadJuce(400, 300, false);
    JucePluginEditorHost host(resolverFor(plugin.instance.get()));
    host.setDisplayProvider(virtualDisplays);
    Events events;
    host.setListener(&events);
    const auto displays = virtualDisplays();
    const int x = displays[kPrimary].userX + 100;
    const int y = displays[kPrimary].userY + 100;

    REQUIRE(openAt(host, request(x, y, 900, 600, kPrimary, false)).ok);
    runtime.runFor(100);
    const auto& applied = events.last;
    CHECK(applied.width == 400); // el tamaño es el del plugin
    CHECK(applied.height == 300 + kEditorHostBarHeight);
    CHECK(applied.x == x + (900 - applied.width) / 2);
    CHECK(applied.y == y + (600 - applied.height) / 2);
    CHECK_FALSE(host.surfaceInfo(PluginId{1})->resizable);

    // Más pequeño que el editor: no se recorta, queda anclada a la esquina del pedido. WS-115: es lo de fit "none";
    // con "auto" (por defecto) el editor se escala o se recorta (Ws115EditorFitTests.cpp).
    auto small = request(x, y, 200, 100, kPrimary, false);
    small.fit = EditorFit::None;
    REQUIRE(openAt(host, small).ok);
    CHECK(events.last.width == 400);
    CHECK(events.last.x == x);
    CHECK(events.last.y == y);
    host.close(PluginId{1});
}

TEST_CASE("ws063 juce: fullscreen with a fixed editor is published as not fullscreen", "[ws063][window][juce]")
{
    requireWindowsAllowed(); // SKIP con motivo antes de cualquier aserción (regla de ventanas)
    ScopedJuceRuntime runtime;
    auto plugin = loadJuce(400, 300, false);
    JucePluginEditorHost host(resolverFor(plugin.instance.get()));
    host.setDisplayProvider(virtualDisplays);
    Events events;
    host.setListener(&events);
    const auto displays = virtualDisplays();

    REQUIRE(openAt(host, request(0, 0, 0, 0, kPrimary, true)).ok);
    runtime.runFor(100);
    CHECK_FALSE(events.last.fullscreen); // lo aplicado, no lo pedido
    CHECK(events.last.display == kPrimary);
    CHECK(events.last.width == 400);
    const auto& d = displays[kPrimary];
    CHECK(events.last.x > d.userX); // centrada en el área útil
    CHECK(events.last.x + events.last.width < d.userX + d.userWidth);
    host.close(PluginId{1});
}

TEST_CASE("ws063 juce: a display that does not exist falls back to the primary", "[ws063][window][juce]")
{
    requireWindowsAllowed(); // SKIP con motivo antes de cualquier aserción (regla de ventanas)
    ScopedJuceRuntime runtime;
    auto plugin = loadJuce(400, 300, true);
    JucePluginEditorHost host(resolverFor(plugin.instance.get()));
    host.setDisplayProvider(virtualDisplays);
    Events events;
    host.setListener(&events);
    const auto displays = virtualDisplays();

    // Pantalla completa en la pantalla 7: sale en la principal.
    REQUIRE(openAt(host, request(0, 0, 0, 0, 7, true)).ok);
    runtime.runFor(100);
    CHECK(events.last.display == kPrimary);
    CHECK(events.last.fullscreen);
    CHECK(coversUserArea(events.last, displays[kPrimary], *host.frameInsets(PluginId{1}), 1));
    host.close(PluginId{1});

    // Con bounds fuera de toda pantalla y una pantalla inexistente, la ventana entra en el área útil de la principal.
    REQUIRE(openAt(host, request(displays[kPrimary].x + 9000, -5000, 500, 400, -1, false)).ok);
    runtime.runFor(100);
    CHECK(events.last.display == kPrimary);
    CHECK(insideUserArea(events.last, displays[kPrimary]));
    CHECK(events.last.width == 500);
    CHECK(events.last.height == 400);
    host.close(PluginId{1});
}

TEST_CASE("ws063 juce: editors publish what was applied after the window changes", "[ws063][window][juce]")
{
    requireWindowsAllowed(); // SKIP con motivo antes de cualquier aserción (regla de ventanas)
    ScopedJuceRuntime runtime;
    auto plugin = loadJuce(400, 300, true);
    JucePluginEditorHost host(resolverFor(plugin.instance.get()));
    host.setDisplayProvider(virtualDisplays);
    Events events;
    host.setListener(&events);

    REQUIRE(openAt(host, request(0, 0, 0, 0, kSecondary, true)).ok);
    runtime.runFor(100);
    REQUIRE(events.last.fullscreen);
    REQUIRE(events.last.display == kSecondary);

    // El editor se reduce (p. ej. el plugin o el usuario): deja de estar a pantalla completa y lo publicado lo refleja.
    const auto result = host.resize(PluginId{1}, 500, 400);
    CHECK(result.ok);
    runtime.runFor(50);
    CHECK_FALSE(events.last.fullscreen);
    CHECK(events.last.display == kSecondary);
    CHECK(events.last.width == 500);
    CHECK(events.last.height == 400 + kEditorHostBarHeight);

    // Ocultar conserva lo aplicado.
    host.hide(PluginId{1});
    CHECK(events.lastVisibility == EditorVisibility::Hidden);
    CHECK(events.last.width == 500);
    host.close(PluginId{1});
}

TEST_CASE("ws063 juce: show with bounds repositions a hidden or visible window", "[ws063][window][juce]")
{
    requireWindowsAllowed(); // SKIP con motivo antes de cualquier aserción (regla de ventanas)
    ScopedJuceRuntime runtime;
    auto plugin = loadJuce(400, 300, true);
    JucePluginEditorHost host(resolverFor(plugin.instance.get()));
    host.setDisplayProvider(virtualDisplays);
    Events events;
    host.setListener(&events);
    const auto displays = virtualDisplays();

    REQUIRE(openAt(host, request(0, 0, 0, 0, kSecondary, true)).ok);
    host.hide(PluginId{1});
    runtime.runFor(50);

    requireWindowsAllowed();
    const int x = displays[kPrimary].userX + 20;
    const int y = displays[kPrimary].userY + 30;
    auto shown = host.showAt(PluginId{1}, request(x, y, 700, 500, kPrimary, false), EditorFocus{false, 0});
    CHECK(shown.ok);
    CHECK(host.visibility(PluginId{1}) == EditorVisibility::Visible);
    CHECK(events.last.x == x);
    CHECK(events.last.y == y);
    CHECK(events.last.width == 700);
    CHECK(events.last.height == 500);
    CHECK(events.last.display == kPrimary);
    CHECK_FALSE(events.last.fullscreen);

    // Ya visible: «Fijar» sin cerrar, ahora a pantalla completa en la otra pantalla.
    requireWindowsAllowed();
    shown = host.showAt(PluginId{1}, request(0, 0, 0, 0, kSecondary, true), EditorFocus{false, 0});
    CHECK(shown.ok);
    CHECK(events.last.display == kSecondary);
    CHECK(events.last.fullscreen);

    // show sin placement no mueve nada.
    host.hide(PluginId{1});
    requireWindowsAllowed();
    host.show(PluginId{1}, EditorFocus{false, 0});
    CHECK(events.last.fullscreen);
    CHECK(events.last.display == kSecondary);
    host.close(PluginId{1});

    // showAt de una ventana cerrada no hace nada.
    CHECK_FALSE(host.showAt(PluginId{1}, request(0, 0, 0, 0, 0, true), EditorFocus{false, 0}).ok);
}

//======================================================================================================================
// CLAP
//======================================================================================================================
TEST_CASE("ws063 clap: fullscreen on the second display and exact bounds on a resizable gui", "[ws063][window][clap]")
{
    requireWindowsAllowed(); // SKIP con motivo antes de cualquier aserción (regla de ventanas)
    ScopedJuceRuntime runtime;
    auto clap = loadClap(true);
    REQUIRE(clap.instance->hasEditor());
    JucePluginEditorHost host(resolverFor(clap.instance.get()));
    host.setDisplayProvider(virtualDisplays);
    Events events;
    host.setListener(&events);
    const auto displays = virtualDisplays();

    // La pantalla 0 es la secundaria con escala 1; la 1 es la principal con escala 2.
    REQUIRE(openAt(host, request(0, 0, 0, 0, kSecondary, true)).ok);
    runtime.runFor(100);
    CHECK(events.last.display == kSecondary);
    CHECK(events.last.fullscreen); // adjust_size redondea a 10: dentro de la tolerancia
    CHECK(coversUserArea(events.last, displays[kSecondary], *host.frameInsets(PluginId{1}), 16));
    host.close(PluginId{1});

    const int x = displays[kPrimary].userX + 40;
    const int y = displays[kPrimary].userY + 40;
    REQUIRE(openAt(host, request(x, y, 800, 600, kPrimary, false)).ok);
    runtime.runFor(100);
    const auto info = host.surfaceInfo(PluginId{1});
    REQUIRE(info.has_value());
    CHECK(info->resizable);
    CHECK(events.last.display == kPrimary);
    CHECK_FALSE(events.last.fullscreen);
    // El tamaño pedido se alcanza salvo el redondeo a 10 píxeles físicos de adjust_size; nunca lo supera.
    CHECK(events.last.width <= 800);
    CHECK(events.last.width >= 800 - 12);
    CHECK(events.last.height <= 600);
    CHECK(events.last.height >= 600 - 12);
    CHECK(events.last.x >= x);
    CHECK(events.last.x + events.last.width <= x + 800);
    host.close(PluginId{1});
    CHECK(clap.control->query(clap.plugin(), kQueryWrongThreadCalls) == 0.0);
}

TEST_CASE("ws063 clap: a gui that cannot resize is centered in the bounds at its own size", "[ws063][window][clap]")
{
    requireWindowsAllowed(); // SKIP con motivo antes de cualquier aserción (regla de ventanas)
    ScopedJuceRuntime runtime;
    auto clap = loadClap(false);
    JucePluginEditorHost host(resolverFor(clap.instance.get()));
    host.setDisplayProvider(virtualDisplays);
    Events events;
    host.setListener(&events);
    const auto displays = virtualDisplays();
    const int x = displays[kSecondary].userX + 10;
    const int y = displays[kSecondary].userY + 10;

    REQUIRE(openAt(host, request(x, y, 900, 600, kSecondary, false)).ok);
    runtime.runFor(100);
    const auto info = host.surfaceInfo(PluginId{1});
    REQUIRE(info.has_value());
    CHECK_FALSE(info->resizable);
    const auto& applied = events.last;
    CHECK(applied.width == std::max(info->contentWidth, kEditorMinWindowWidth));
    CHECK(applied.height == info->contentHeight + kEditorHostBarHeight);
    CHECK(applied.x == x + (900 - applied.width) / 2);
    CHECK(applied.y == y + (600 - applied.height) / 2);
    host.close(PluginId{1});
}

TEST_CASE("ws063 audio: no allocations in the callback while the editor is placed and resized",
          "[ws063][window][clap][audio]")
{
    ScopedJuceRuntime runtime;
    auto clap = loadClap(true);
    REQUIRE(clap.instance->prepare(kStereo64));
    JucePluginEditorHost host(resolverFor(clap.instance.get()));
    host.setDisplayProvider(virtualDisplays);
    const auto displays = virtualDisplays();
    requireWindowsAllowed();

    std::atomic<bool> stop{false};
    std::atomic<std::uint64_t> allocations{0};
    std::atomic<int> blocks{0};
    std::atomic<int> wrongBlocks{0};
    // WS-319: requireWindowsAllowed() puede hacer SKIP (lanza) con el hilo de audio en marcha: se para y se une
    // al salir por cualquier camino; con un std::thread unible el proceso terminaba (0xC0000409).
    backlinedsp::test::ScopedTestThread audio(
        [&]
        {
            std::vector<std::vector<float>> data(2, std::vector<float>(64, 0.25f));
            std::vector<float*> pointers{data[0].data(), data[1].data()};
            AudioBlock block{pointers.data(), 2, 64};
            ScopedAllocationCounter counter;
            while (!stop.load(std::memory_order_acquire))
            {
                for (auto& lane : data)
                    std::fill(lane.begin(), lane.end(), 0.25f);
                clap.instance->process(block, {});
                if (data[0][0] != 0.25f || data[1][63] != 0.25f)
                    wrongBlocks.fetch_add(1);
                blocks.fetch_add(1);
                std::this_thread::sleep_for(std::chrono::microseconds(500));
            }
            allocations.store(counter.allocations());
        },
        [&] { stop.store(true, std::memory_order_release); });

    runtime.runFor(100);
    CHECK(openAt(host, request(0, 0, 0, 0, kPrimary, true)).ok);
    runtime.runFor(100);
    requireWindowsAllowed();
    host.showAt(PluginId{1},
                request(displays[kSecondary].userX + 10, displays[kSecondary].userY + 10, 640, 480, kSecondary, false),
                EditorFocus{false, 0});
    runtime.runFor(50);
    host.resize(PluginId{1}, 450, 320);
    host.hide(PluginId{1});
    runtime.runFor(50);
    requireWindowsAllowed();
    host.showAt(PluginId{1}, request(0, 0, 0, 0, kSecondary, true), EditorFocus{false, 0});
    runtime.runFor(50);
    host.close(PluginId{1});
    runtime.runFor(100);
    audio.join(); // baja `stop` y espera al hilo

    INFO("bloques procesados: " << blocks.load());
    CHECK(blocks.load() > 50);
    CHECK(wrongBlocks.load() == 0);
    CHECK(allocations.load() == 0);
    CHECK(clap.instance->restartCount() == 0);
    CHECK(clap.control->query(clap.plugin(), kQueryWrongThreadCalls) == 0.0);
    clap.instance->release();
}
#endif
