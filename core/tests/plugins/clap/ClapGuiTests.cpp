// WS-014 (b) CB2/CB4: GUI de CLAP (clap.gui), host de editores común a los formatos, listener de eventos unificado y
// órdenes editor.* del protocolo, contra el plugin de prueba ws-test.clap (descriptor ws.test.clap.sidechain: ventana
// hija Win32 que pinta un color) y el TestPlugin JUCE de WS-012. Sin plugins instalados ni dispositivos de audio.
//
// [window]: abren ventanas reales de este proceso. Antes de cada apertura se comprueba el primer plano por pid y la
// inactividad del usuario (WindowTestGate.h); si no se cumple, SKIP con el motivo. Se abren fuera de la zona visible
// del escritorio (a la derecha de la pantalla virtual), sin pedir el primer plano y sin ninguna entrada simulada
// (regla del proyecto). [nowindow]: no crean ninguna ventana.

#include "../../support/ScopedTestThread.h" // WS-065
#include "../AllocationCounter.h"
#include "../TestPlugin.h"
#include "TestClapControl.h"
#include "WindowTestGate.h"

#include "audio/JuceRuntime.h"
#include "backlinedsp/protocol/Codec.h"
#include "plugins/EditorCommands.h"
#include "plugins/HostedPluginInstance.h"
#include "plugins/JucePluginEditorHost.h"
#include "plugins/JucePluginInstance.h"
#include "plugins/clap/ClapEditorSurface.h"
#include "plugins/clap/ClapPluginFormat.h"
#include "plugins/clap/ClapPluginInstance.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <map>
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
using backlinedsp::test::ScopedAllocationCounter;
using backlinedsp::test::windowTestBlocker;
using Catch::Approx;

namespace
{
namespace fs = std::filesystem;

constexpr ProcessSetup kStereo64{48000.0, 64, 2};

fs::path testClapPath()
{
    return fs::path(WS_TEST_CLAP).lexically_normal();
}

struct LoadedClap
{
    std::unique_ptr<ClapPluginInstance> instance;
    const ws_test_clap_control* control = nullptr;

    const clap_plugin_t* plugin() const
    {
        return instance->clapPlugin();
    }

    double query(int what) const
    {
        return control->query(plugin(), what);
    }

    int count(int what) const
    {
        return static_cast<int>(std::lround(query(what)));
    }

    std::vector<int> guiLog() const
    {
        std::vector<int> calls;
        for (int i = 0;; ++i)
        {
            const int call = control->gui_log(plugin(), i);
            if (call < 0)
                return calls;
            calls.push_back(call);
        }
    }

    void* view() const
    {
        return control->gui_window(plugin());
    }
};

LoadedClap loadClap(const std::string& uid = kWsTestClapSidechainId)
{
    auto format = createClapFormat();
    const auto descriptions = format->describeFile(testClapPath());
    const auto it = std::find_if(descriptions.begin(), descriptions.end(),
                                 [&uid](const PluginDescription& d) { return d.ref.uid == uid; });
    INFO("ws-test.clap debe describir " << uid);
    REQUIRE(it != descriptions.end());
    std::unique_ptr<PluginInstance> created;
    std::string error;
    format->instantiate(*it, kStereo64,
                        [&](std::unique_ptr<PluginInstance> instance, std::string message)
                        {
                            created = std::move(instance);
                            error = std::move(message);
                        });
    INFO(error);
    REQUIRE(created != nullptr);
    auto* clap = asClapPluginInstance(created.get());
    REQUIRE(clap != nullptr);
    created.release();
    LoadedClap loaded;
    loaded.instance.reset(clap);
    loaded.control =
        static_cast<const ws_test_clap_control*>(loaded.plugin()->get_extension(loaded.plugin(), kWsTestClapControlId));
    REQUIRE(loaded.control != nullptr);
    return loaded;
}

struct LoadedJuce
{
    std::unique_ptr<JucePluginInstance> instance;
    test::TestPlugin* plugin = nullptr;
};

LoadedJuce loadTestPlugin()
{
    test::TestPluginFormat format(PluginFormatId::Vst3);
    std::unique_ptr<PluginInstance> created;
    format.instantiate(test::testPluginDescription(), ProcessSetup{},
                       [&](std::unique_ptr<PluginInstance> instance, std::string) { created = std::move(instance); });
    REQUIRE(created != nullptr);
    auto* juceInstance = asJucePluginInstance(created.get());
    REQUIRE(juceInstance != nullptr);
    created.release();
    return {std::unique_ptr<JucePluginInstance>(juceInstance), format.lastCreated};
}

PluginResolver resolverFor(std::map<std::uint32_t, PluginInstance*> instances)
{
    return [instances](PluginId id) -> PluginInstance*
    {
        const auto it = instances.find(id.value);
        return it == instances.end() ? nullptr : it->second;
    };
}

struct EditorEvents final : EditorListener
{
    struct Change
    {
        PluginId plugin;
        EditorVisibility visibility;
        EditorPlacement placement;
    };

    void onEditorAction(PluginId, EditorAction action) override
    {
        actions.push_back(action);
    }

    void onEditorChanged(PluginId plugin, EditorVisibility visibility, const EditorPlacement& placement) override
    {
        changes.push_back({plugin, visibility, placement});
    }

    std::vector<EditorVisibility> visibilities(PluginId plugin) const
    {
        std::vector<EditorVisibility> out;
        for (const auto& change : changes)
            if (change.plugin == plugin && (out.empty() || out.back() != change.visibility))
                out.push_back(change.visibility);
        return out;
    }

    std::vector<EditorAction> actions;
    std::vector<Change> changes;
};

/// Posición fuera de la zona visible: a la derecha de todas las pantallas (píxeles lógicos de JUCE).
EditorPlacement offscreenPlacement(int slot = 0)
{
    const auto total = juce::Desktop::getInstance().getDisplays().getTotalBounds(false);
    EditorPlacement placement;
    placement.x = total.getRight() + 400 + slot * 60;
    placement.y = total.getY() + 100 + slot * 60;
    placement.fullscreen = false;
    return placement;
}

/// Comprueba la guarda (pid en primer plano e inactividad) justo antes de abrir; si no se puede, SKIP con el motivo.
void requireWindowsAllowed()
{
    if (const auto blocker = windowTestBlocker(); !blocker.empty())
        SKIP("ventana de prueba no abierta: " << blocker);
}

/// Abre el editor fuera de la pantalla tras la guarda. WS-065: se llama fuera de las aserciones
/// (`const auto r = openOffscreen(...); REQUIRE(r.ok);`): un SKIP lanzado dentro de REQUIRE(...) Catch2 lo cuenta como
/// fallo ("unexpected exception ... nested SKIP() called"): eran los "clap gui" que fallaban con el usuario activo.
EditorShowResult openOffscreen(JucePluginEditorHost& host, PluginId plugin, int slot = 0)
{
    requireWindowsAllowed();
    return host.open(plugin, offscreenPlacement(slot), EditorFocus{false, 0});
}

/// Lo que el plugin pidió desde su GUI llega a main en dispatchPendingEvents() (o el temporizador de la instancia) y al
/// host en un mensaje posterior.
void pump(ScopedJuceRuntime& runtime, ClapPluginInstance& instance, int ms = 80)
{
    instance.dispatchPendingEvents();
    runtime.runFor(ms);
}

bool isSubsequence(const std::vector<int>& calls, const std::vector<int>& expected)
{
    std::size_t next = 0;
    for (const int call : calls)
        if (next < expected.size() && call == expected[next])
            ++next;
    return next == expected.size();
}

bool contains(const std::vector<int>& calls, int call)
{
    return std::find(calls.begin(), calls.end(), call) != calls.end();
}

#if defined(_WIN32)
bool windowExists(void* handle)
{
    return handle != nullptr && IsWindow(static_cast<HWND>(handle)) != FALSE;
}

bool windowVisible(void* handle)
{
    return handle != nullptr && IsWindowVisible(static_cast<HWND>(handle)) != FALSE;
}

/// Ventanas de nivel superior de este proceso (visibles u ocultas).
int topLevelWindowsOfThisProcess()
{
    int count = 0;
    EnumWindows(
        [](HWND window, LPARAM parameter) -> BOOL
        {
            DWORD pid = 0;
            GetWindowThreadProcessId(window, &pid);
            if (pid == GetCurrentProcessId())
                ++*reinterpret_cast<int*>(parameter);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&count));
    return count;
}
#endif

struct Block
{
    Block(int lanes, int samples)
        : data(static_cast<std::size_t>(lanes), std::vector<float>(static_cast<std::size_t>(samples), 0.0f))
    {
        for (auto& lane : data)
            pointers.push_back(lane.data());
        block = AudioBlock{pointers.data(), lanes, samples};
    }

    void fill(float value)
    {
        for (auto& lane : data)
            std::fill(lane.begin(), lane.end(), value);
    }

    std::vector<std::vector<float>> data;
    std::vector<float*> pointers;
    AudioBlock block{};
};

/// Listener común registrado a la vez en una instancia JUCE y en una CLAP.
struct UnifiedEvents final : PluginEventListener
{
    struct Event
    {
        const PluginInstance* instance = nullptr;
        int latency = -1;
        std::uint32_t layout = 0;
        std::thread::id thread;
    };

    void onPluginLatencyChanged(PluginInstance& instance, int latencySamples) override
    {
        latencies.push_back({&instance, latencySamples, 0, std::this_thread::get_id()});
    }

    void onPluginParameterLayoutChanged(PluginInstance& instance, std::uint32_t layoutRevision) override
    {
        layouts.push_back({&instance, -1, layoutRevision, std::this_thread::get_id()});
    }

    void onPluginRestarted(PluginInstance& instance, std::uint64_t droppedRecallEvents) override
    {
        restarts.push_back({&instance, droppedRecallEvents});
    }

    void onPluginLog(PluginInstance& instance, const PluginLogMessage& message) override
    {
        logs.push_back({&instance, message.text});
    }

    std::vector<Event> latencies;
    std::vector<Event> layouts;
    std::vector<std::pair<const PluginInstance*, std::uint64_t>> restarts;
    std::vector<std::pair<const PluginInstance*, std::string>> logs;
};

std::string editorJson(const std::string& type, std::uint64_t id, const std::string& data)
{
    return R"({"type":")" + type + R"(","id":)" + std::to_string(id) + R"(,"data":)" + data + "}";
}

/// JSON del cliente -> parseClientMessage -> applyEditorCommand -> Result -> serialize -> parseServerMessage.
Result roundTrip(PluginEditorHost& host, const EditorCommandContext& context, const std::string& json)
{
    ErrorInfo parseError;
    const auto message = parseClientMessage(json, parseError);
    INFO(json << " -> " << parseError.message);
    REQUIRE(message.has_value());
    const auto* envelope = std::get_if<CommandEnvelope>(&*message);
    REQUIRE(envelope != nullptr);
    const auto outcome = applyEditorCommand(host, envelope->command, context);
    REQUIRE(outcome.handled);
    Result result;
    result.requestId = envelope->requestId;
    result.ok = !outcome.error.has_value();
    result.error = outcome.error;
    result.data = outcome.data;
    const auto text = serialize(ServerMessage{result});
    const auto parsed = parseServerMessage(text, parseError);
    INFO(text);
    REQUIRE(parsed.has_value());
    const auto* back = std::get_if<Result>(&*parsed);
    REQUIRE(back != nullptr);
    return *back;
}

std::string errorName(const Result& result)
{
    return result.error ? std::string(kErrorCodeNames[static_cast<std::size_t>(result.error->code)]) : std::string();
}
} // namespace

//======================================================================================================================
// Sin ventanas
//======================================================================================================================
TEST_CASE("clap gui: negotiation prefers embedded, falls back to floating and records the preferred api",
          "[clap][gui][nowindow]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    const auto* gui = loaded.instance->guiExtension();
    REQUIRE(gui != nullptr);
    const auto* native = clapPlatformWindowApi();
#if defined(_WIN32)
    REQUIRE(native != nullptr);
    CHECK(std::string(native) == CLAP_WINDOW_API_WIN32);

    auto choice = negotiateClapGui(loaded.plugin(), gui);
    CHECK(choice.supported);
    CHECK(choice.api == native);
    CHECK_FALSE(choice.floating);
    CHECK(choice.preferredApi == CLAP_WINDOW_API_WIN32);
    CHECK_FALSE(choice.preferredFloating);

    // Incrustada gana aunque el plugin prefiera flotante.
    loaded.control->gui_configure(loaded.plugin(), kGuiModeBoth, true);
    choice = negotiateClapGui(loaded.plugin(), gui);
    CHECK(choice.supported);
    CHECK_FALSE(choice.floating);
    CHECK(choice.preferredFloating);

    // Sólo flotante: se acepta flotante.
    loaded.control->gui_configure(loaded.plugin(), kGuiModeFloatingOnly, true);
    choice = negotiateClapGui(loaded.plugin(), gui);
    CHECK(choice.supported);
    CHECK(choice.floating);

    // Ninguna API admitida: sin editor.
    loaded.control->gui_configure(loaded.plugin(), kGuiModeNone, true);
    choice = negotiateClapGui(loaded.plugin(), gui);
    CHECK_FALSE(choice.supported);
    CHECK(choice.api == nullptr);
    CHECK(choice.preferredApi.empty());
#elif defined(__APPLE__)
    // WS-240: en macOS el host ofrece Cocoa; ws-test.clap no tiene GUI de prueba fuera de Windows (nativeGuiApi() ==
    // nullptr en TestClapPlugin.cpp), así que no admite ninguna API y no hay editor. La preferencia incrustada/flotante
    // con Cocoa queda sin cubrir hasta que el plugin de prueba tenga GUI Cocoa (pendiente, ver WS-240).
    REQUIRE(native != nullptr);
    CHECK(std::string(native) == CLAP_WINDOW_API_COCOA);
    CHECK_FALSE(negotiateClapGui(loaded.plugin(), gui).supported);
#else
    CHECK(native == nullptr);
    CHECK_FALSE(negotiateClapGui(loaded.plugin(), gui).supported);
#endif
    // Un plugin sin clap.gui y argumentos nulos no tienen editor.
    auto plain = loadClap(kWsTestClapId);
    CHECK(plain.instance->guiExtension() == nullptr);
    CHECK_FALSE(negotiateClapGui(plain.plugin(), nullptr).supported);
    CHECK_FALSE(negotiateClapGui(nullptr, gui).supported);

    // Negociar no crea nada.
    CHECK(loaded.count(kQueryGuiCreateCalls) == 0);
    CHECK(loaded.count(kQueryGuiLiveWindows) == 0);
    CHECK(loaded.count(kQueryWrongThreadCalls) == 0);
}

TEST_CASE("clap gui: hasEditor is published by describeFile and by the instance", "[clap][gui][nowindow]")
{
    ScopedJuceRuntime runtime;
    const auto described = describeClapFile(testClapPath(), false);
    REQUIRE(described.size() == 3);
    CHECK_FALSE(described[0].description.hasEditor); // ws.test.clap: sin clap.gui
    CHECK_FALSE(described[2].description.hasEditor); // ws.test.clap.stereo: sin clap.gui
    auto sidechain = loadClap(kWsTestClapSidechainId);
    auto plain = loadClap(kWsTestClapId);
#if defined(_WIN32)
    CHECK(described[1].description.hasEditor);
    CHECK(sidechain.instance->hasEditor());
#else
    CHECK_FALSE(described[1].description.hasEditor); // la GUI de prueba sólo existe en Win32
#endif
    CHECK_FALSE(plain.instance->hasEditor());

    // Las dos instancias del host implementan la interfaz común; un PluginInstance cualquiera no.
    auto juce = loadTestPlugin();
    CHECK(asHostedPluginInstance(sidechain.instance.get()) == sidechain.instance.get());
    CHECK(asHostedPluginInstance(juce.instance.get()) == juce.instance.get());
    CHECK(asHostedPluginInstance(nullptr) == nullptr);
    CHECK_FALSE(juce.instance->hasEditor()); // el TestPlugin no tiene editor
}

TEST_CASE("clap gui: physical and logical sizes follow the window api", "[clap][gui][nowindow]")
{
    // win32: píxeles físicos (lógico = físico / escala); cocoa: lógicos.
    CHECK(clapToLogical(500, 1.25, true) == 400);
    CHECK(clapFromLogical(400, 1.25, true) == 500u);
    CHECK(clapToLogical(600, 1.5, true) == 400);
    CHECK(clapFromLogical(400, 1.5, true) == 600u);
    CHECK(clapToLogical(500, 1.25, false) == 500);
    CHECK(clapFromLogical(500, 1.25, false) == 500u);
    CHECK(clapToLogical(800, 1.0, true) == 800);
    // Nunca 0 ni negativo; escala inválida = 1.
    CHECK(clapToLogical(0, 2.0, true) == 1);
    CHECK(clapFromLogical(0, 2.0, true) == 2u); // 1 px lógico a escala 2
    CHECK(clapFromLogical(-5, 1.0, false) == 1u);
    CHECK(clapToLogical(300, 0.0, true) == 300);
    CHECK(clapFromLogical(300, -1.0, true) == 300u);
    for (const double scale : {1.0, 1.25, 1.5, 1.75, 2.0})
        for (const int logical : {200, 333, 640, 1000})
            CHECK(clapToLogical(clapFromLogical(logical, scale, true), scale, true) == logical);
}

TEST_CASE("clap gui: plugin requests without an open editor are refused", "[clap][gui][nowindow]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    const auto* plugin = loaded.plugin();
    CHECK_FALSE(loaded.control->gui_request_resize(plugin, 500, 400));
    CHECK_FALSE(loaded.control->gui_request_show(plugin));
    CHECK_FALSE(loaded.control->gui_request_hide(plugin));
    bool fromOtherThread = true;
    std::thread other([&] { fromOtherThread = loaded.control->gui_request_resize(plugin, 500, 400); });
    other.join();
    CHECK_FALSE(fromOtherThread);
    loaded.control->gui_closed(plugin, true); // se ignora: no hay GUI
    loaded.instance->dispatchPendingEvents();
    runtime.runFor(50);
    CHECK(loaded.instance->guiClient() == nullptr);
    CHECK(loaded.count(kQueryGuiCreateCalls) == 0);
    CHECK(loaded.count(kQueryGuiLiveWindows) == 0);
    CHECK(loaded.count(kQueryGuiWidth) == static_cast<int>(kWsGuiDefaultWidth)); // nada aceptado
}

TEST_CASE("editor host: CLAP without gui, JUCE without editor and unknown ids open nothing", "[clap][gui][nowindow]")
{
    ScopedJuceRuntime runtime;
    auto plain = loadClap(kWsTestClapId);
    auto juce = loadTestPlugin();
#if defined(_WIN32)
    const int windowsBefore = topLevelWindowsOfThisProcess();
#endif
    JucePluginEditorHost host(resolverFor({{1, plain.instance.get()}, {2, juce.instance.get()}}));
    EditorEvents events;
    host.setListener(&events);
    for (const std::uint32_t id : {1u, 2u, 3u})
    {
        INFO("plugin " << id);
        CHECK_FALSE(host.open(PluginId{id}, offscreenPlacement(), {}).ok);
        CHECK_FALSE(host.show(PluginId{id}, {}).ok);
        host.hide(PluginId{id});
        host.close(PluginId{id});
        CHECK(host.visibility(PluginId{id}) == EditorVisibility::Closed);
        CHECK(host.nativeWindowHandle(PluginId{id}) == nullptr);
        CHECK(host.pluginParentHandle(PluginId{id}) == nullptr);
        CHECK_FALSE(host.surfaceInfo(PluginId{id}).has_value());
        CHECK_FALSE(host.resize(PluginId{id}, 400, 300).ok);
    }
    CHECK(host.openWindowCount() == 0);
    CHECK(events.changes.empty());
    runtime.runFor(50);
#if defined(_WIN32)
    CHECK(topLevelWindowsOfThisProcess() == windowsBefore);
#endif
}

TEST_CASE("plugins: unified event listener receives latency and layout changes from JUCE and CLAP",
          "[clap][gui][nowindow][events]")
{
    ScopedJuceRuntime runtime;
    auto juce = loadTestPlugin();
    auto clap = loadClap(kWsTestClapId);
    UnifiedEvents events;
    std::vector<HostedPluginInstance*> hosted{asHostedPluginInstance(juce.instance.get()),
                                              asHostedPluginInstance(clap.instance.get())};
    for (auto* instance : hosted)
    {
        REQUIRE(instance != nullptr);
        instance->setEventListener(&events);
        REQUIRE(instance->prepare(kStereo64));
        CHECK(instance->isPrepared());
        CHECK(instance->currentSetup().maxBlockSize == 64);
    }

    // JUCE: latencia desde main y cambio de nombre de un parámetro.
    juce.plugin->setLatencyFromMainThread(77);
    juce.plugin->renameDrive("Drive 2");
    // CLAP: cambio de nombre (rescan INFO) y latencia en caliente (request_restart; sin audio, main toma el plugin).
    clap.control->rename(clap.plugin(), kWsGain, "Volume");
    clap.control->request_latency(clap.plugin(), 256);
    runtime.runFor(kClapAudioIdleMs * 2 + kPluginEventPollIntervalMs * 6);
    for (auto* instance : hosted)
        instance->dispatchPendingEvents();

    const auto mainThread = std::this_thread::get_id();
    const auto latencyOf = [&](const PluginInstance* instance)
    {
        int value = -1;
        for (const auto& event : events.latencies)
            if (event.instance == instance)
            {
                value = event.latency;
                CHECK(event.thread == mainThread);
            }
        return value;
    };
    CHECK(latencyOf(juce.instance.get()) == 77);
    CHECK(latencyOf(clap.instance.get()) == 256);
    CHECK(juce.instance->latencySamples() == 77);
    CHECK(clap.instance->latencySamples() == 256);
    const auto layoutsOf = [&](const PluginInstance* instance)
    {
        return std::count_if(events.layouts.begin(), events.layouts.end(),
                             [&](const UnifiedEvents::Event& e) { return e.instance == instance; });
    };
    CHECK(layoutsOf(juce.instance.get()) >= 1);
    CHECK(layoutsOf(clap.instance.get()) >= 1);
    for (const auto& event : events.layouts)
        CHECK(event.thread == mainThread);
    for (auto* instance : hosted)
    {
        instance->setEventListener(nullptr);
        instance->release();
    }
}

TEST_CASE("plugins: unified listener reports a CLAP restart with dropped recalls and the plugin log",
          "[clap][gui][nowindow][events]")
{
    ScopedJuceRuntime runtime;
    auto clap = loadClap(kWsTestClapId);
    UnifiedEvents events;
    HostedPluginInstance& instance = *clap.instance;
    instance.setEventListener(&events);
    REQUIRE(instance.prepare(kStereo64));

    clap.control->log(clap.plugin(), CLAP_LOG_INFO, "hola desde main");
    clap.control->request_latency(clap.plugin(), 128);
    runtime.runFor(kClapAudioIdleMs * 2 + kPluginEventPollIntervalMs * 6);
    instance.dispatchPendingEvents();

    REQUIRE(events.restarts.size() == 1);
    CHECK(events.restarts[0].first == clap.instance.get());
    CHECK(events.restarts[0].second == clap.instance->droppedRecallEvents());
    CHECK(clap.instance->restartCount() == 1);
    REQUIRE_FALSE(events.logs.empty());
    CHECK(events.logs[0].first == clap.instance.get());
    CHECK(events.logs[0].second == "hola desde main");
    instance.setEventListener(nullptr);
}

TEST_CASE("editor protocol: editor commands map to notFound.node and plugin.noEditor without windows",
          "[clap][gui][nowindow][protocol]")
{
    ScopedJuceRuntime runtime;
    auto plain = loadClap(kWsTestClapId); // sin clap.gui
    JucePluginEditorHost host(resolverFor({{1, plain.instance.get()}}));
    EditorCommandContext context;
    context.nodeExists = [](PluginId id) { return id == PluginId{1}; };
    context.hasEditor = [&](PluginId id) { return id == PluginId{1} && plain.instance->hasEditor(); };

    const std::string open =
        R"({"nodeId":"pl9","bounds":{"x":10,"y":10,"width":0,"height":0},"display":0,"fullscreen":false,"focus":{"bringToFront":false,"clientPid":0}})";
    auto result = roundTrip(host, context, editorJson("editor.open", 7, open));
    CHECK(result.requestId == 7);
    CHECK_FALSE(result.ok);
    CHECK(errorName(result) == "notFound.node");

    auto openPl1 = open;
    openPl1.replace(openPl1.find("pl9"), 3, "pl1");
    result = roundTrip(host, context, editorJson("editor.open", 8, openPl1));
    CHECK(errorName(result) == "plugin.noEditor");
    result =
        roundTrip(host, context,
                  editorJson("editor.show", 9, R"({"nodeId":"pl1","focus":{"bringToFront":false,"clientPid":0}})"));
    CHECK(errorName(result) == "plugin.noEditor");
    result = roundTrip(host, context, editorJson("editor.hide", 10, R"({"nodeId":"pl1"})"));
    CHECK(errorName(result) == "plugin.noEditor");
    result = roundTrip(host, context, editorJson("editor.close", 11, R"({"nodeId":"pl1"})"));
    CHECK(errorName(result) == "plugin.noEditor");
    CHECK(result.error->message.find("pl1") != std::string::npos);

    // Una orden que no es editor.* no se toca.
    const auto other = applyEditorCommand(host, Command{ParamSet{PluginId{1}, ParamId{1001}, 0.5f}}, context);
    CHECK_FALSE(other.handled);
    CHECK(host.openWindowCount() == 0);
}

//======================================================================================================================
// Con ventanas (guarda por pid e inactividad antes de cada apertura)
//======================================================================================================================
#if defined(_WIN32)
TEST_CASE("clap gui: open embeds the plugin view under the host bar in CLAP order", "[clap][gui][window]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    REQUIRE(loaded.instance->hasEditor());
    JucePluginEditorHost host(resolverFor({{1, loaded.instance.get()}}));
    EditorEvents events;
    host.setListener(&events);
    loaded.control->gui_clear_log(loaded.plugin());

    const auto opened = openOffscreen(host, PluginId{1});
    REQUIRE(opened.ok);
    runtime.runFor(100);
    CHECK(host.visibility(PluginId{1}) == EditorVisibility::Visible);
    const auto calls = loaded.guiLog();
    // gui.h: create -> set_scale -> can_resize -> get_size -> set_parent -> show.
    CHECK(isSubsequence(calls, {kGuiCallCreate, kGuiCallSetScale, kGuiCallCanResize, kGuiCallGetSize, kGuiCallSetParent,
                                kGuiCallShow}));
    CHECK_FALSE(contains(calls, kGuiCallSetTransient));

    auto* hostWindow = static_cast<HWND>(host.nativeWindowHandle(PluginId{1}));
    auto* parent = static_cast<HWND>(host.pluginParentHandle(PluginId{1}));
    auto* view = static_cast<HWND>(loaded.view());
    REQUIRE(hostWindow != nullptr);
    REQUIRE(parent != nullptr);
    REQUIRE(view != nullptr);
    CHECK(loaded.control->gui_parent(loaded.plugin()) == parent);
    CHECK(GetParent(view) == parent);
    CHECK(GetAncestor(view, GA_ROOT) == hostWindow);
    CHECK(windowVisible(hostWindow));
    CHECK(windowVisible(view));

    const auto info = host.surfaceInfo(PluginId{1});
    REQUIRE(info.has_value());
    CHECK(info->api == CLAP_WINDOW_API_WIN32);
    CHECK_FALSE(info->floating);
    CHECK(info->resizable);
    CHECK(loaded.query(kQueryGuiScale) == Approx(info->scale));
    CHECK(info->contentWidth == clapToLogical(kWsGuiDefaultWidth, info->scale, true));
    CHECK(info->contentHeight == clapToLogical(kWsGuiDefaultHeight, info->scale, true));

    // El contenedor está justo bajo la barra y mide lo que el plugin (píxeles físicos, +-1 por redondeo).
    RECT client{};
    GetClientRect(parent, &client);
    CHECK(std::abs(static_cast<int>(client.right) - static_cast<int>(kWsGuiDefaultWidth)) <= 1);
    CHECK(std::abs(static_cast<int>(client.bottom) - static_cast<int>(kWsGuiDefaultHeight)) <= 1);
    POINT origin{0, 0};
    MapWindowPoints(parent, hostWindow, &origin, 1);
    CHECK(origin.x == 0);
    CHECK(std::abs(origin.y - static_cast<LONG>(std::lround(kEditorHostBarHeight * info->scale))) <= 1);

    // La ventana mide el editor más la barra, en píxeles lógicos.
    REQUIRE_FALSE(events.changes.empty());
    const auto& placement = events.changes.back().placement;
    CHECK(placement.width == std::max(info->contentWidth, 320));
    CHECK(placement.height == info->contentHeight + kEditorHostBarHeight);
    INFO("WM_PAINT del plugin: " << loaded.count(kQueryGuiPaints) << " (fuera de pantalla puede no pintar)");
    CHECK(loaded.count(kQueryWrongThreadCalls) == 0);
    host.close(PluginId{1});
    CHECK(loaded.count(kQueryGuiDestroyCalls) == 1);
}

TEST_CASE("clap gui: open without focus does not take the foreground", "[clap][gui][window]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    JucePluginEditorHost host(resolverFor({{1, loaded.instance.get()}}));
    requireWindowsAllowed();
    const auto before = test::foregroundPid();
    const auto opened = openOffscreen(host, PluginId{1});
    REQUIRE(opened.ok);
    runtime.runFor(400); // da tiempo a cualquier activación diferida
    auto* hostWindow = static_cast<HWND>(host.nativeWindowHandle(PluginId{1}));
    CHECK_FALSE(opened.foreground);
    CHECK(GetForegroundWindow() != hostWindow);
    CHECK(GetForegroundWindow() != static_cast<HWND>(loaded.view()));
    if (before != 0 && before != test::thisPid())
        CHECK(test::foregroundPid() != test::thisPid()); // el primer plano sigue siendo de quien lo tenía
    CHECK(windowVisible(hostWindow));                    // se mostró, sin activarse
    INFO("activaciones devueltas por la guarda: " << host.refusedActivations(PluginId{1}));
    host.close(PluginId{1});
}

TEST_CASE("clap gui: hide keeps the view and show brings it back", "[clap][gui][window]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    JucePluginEditorHost host(resolverFor({{1, loaded.instance.get()}}));
    EditorEvents events;
    host.setListener(&events);
    const auto openResult = openOffscreen(host, PluginId{1});
    REQUIRE(openResult.ok);
    auto* hostWindow = host.nativeWindowHandle(PluginId{1});
    auto* view = loaded.view();
    loaded.control->gui_clear_log(loaded.plugin());

    host.hide(PluginId{1});
    CHECK(host.visibility(PluginId{1}) == EditorVisibility::Hidden);
    CHECK_FALSE(windowVisible(hostWindow));
    CHECK(windowExists(view)); // ocultar no destruye
    CHECK_FALSE(windowVisible(view));
    CHECK(loaded.count(kQueryGuiHideCalls) == 1);
    CHECK(loaded.guiLog() == std::vector<int>{kGuiCallHide});

    requireWindowsAllowed();
    const auto shown = host.show(PluginId{1}, EditorFocus{false, 0});
    CHECK(shown.ok);
    CHECK_FALSE(shown.foreground);
    CHECK(host.visibility(PluginId{1}) == EditorVisibility::Visible);
    CHECK(windowVisible(hostWindow));
    CHECK(windowVisible(view));
    CHECK(loaded.view() == view); // la misma vista: no se recreó
    CHECK(loaded.count(kQueryGuiCreateCalls) == 1);
    CHECK(loaded.count(kQueryGuiShowCalls) == 2);
    CHECK(events.visibilities(PluginId{1}) == std::vector<EditorVisibility>{EditorVisibility::Visible,
                                                                            EditorVisibility::Hidden,
                                                                            EditorVisibility::Visible});
    host.close(PluginId{1});
}

TEST_CASE("clap gui: close destroys the view and the window and the editor reopens", "[clap][gui][window]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    JucePluginEditorHost host(resolverFor({{1, loaded.instance.get()}}));
    EditorEvents events;
    host.setListener(&events);
    for (int cycle = 1; cycle <= 2; ++cycle)
    {
        INFO("ciclo " << cycle);
        const auto openResult = openOffscreen(host, PluginId{1});
        REQUIRE(openResult.ok);
        runtime.runFor(50);
        auto* hostWindow = host.nativeWindowHandle(PluginId{1});
        auto* parent = host.pluginParentHandle(PluginId{1});
        auto* view = loaded.view();
        REQUIRE(windowExists(view));
        CHECK(loaded.instance->guiClient() != nullptr);

        host.close(PluginId{1});
        CHECK(host.visibility(PluginId{1}) == EditorVisibility::Closed);
        CHECK(host.openWindowCount() == 0);
        CHECK(loaded.count(kQueryGuiDestroyCalls) == cycle);
        CHECK(loaded.count(kQueryGuiCreateCalls) == cycle);
        CHECK(loaded.count(kQueryGuiCreated) == 0);
        CHECK_FALSE(windowExists(view));
        CHECK_FALSE(windowExists(parent));
        CHECK_FALSE(windowExists(hostWindow));
        CHECK(loaded.count(kQueryGuiLiveWindows) == 0);
        CHECK(loaded.instance->guiClient() == nullptr);
        REQUIRE_FALSE(events.changes.empty());
        CHECK(events.changes.back().visibility == EditorVisibility::Closed);
        runtime.runFor(50);
    }
    CHECK(loaded.count(kQueryWrongThreadCalls) == 0);
}

TEST_CASE("clap gui: request_resize on main is accepted when it fits and rejected when it does not",
          "[clap][gui][window]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    JucePluginEditorHost host(resolverFor({{1, loaded.instance.get()}}));
    EditorEvents events;
    host.setListener(&events);
    const auto openResult = openOffscreen(host, PluginId{1});
    REQUIRE(openResult.ok);
    const double scale = host.surfaceInfo(PluginId{1})->scale;

    CHECK(loaded.control->gui_request_resize(loaded.plugin(), 600, 450)); // en main: el host contesta en el acto
    auto info = host.surfaceInfo(PluginId{1});
    CHECK(info->contentWidth == clapToLogical(600, scale, true));
    CHECK(info->contentHeight == clapToLogical(450, scale, true));
    CHECK(loaded.count(kQueryGuiWidth) == 600);
    REQUIRE_FALSE(events.changes.empty());
    CHECK(events.changes.back().placement.height == info->contentHeight + kEditorHostBarHeight);
    CHECK(loaded.count(kQueryGuiSetSizeCalls) == 0); // aceptar no obliga a set_size (gui.h)

    // Más grande que cualquier pantalla, o vacío: rechazado y sin cambios.
    CHECK_FALSE(loaded.control->gui_request_resize(loaded.plugin(), 30000, 30000));
    CHECK_FALSE(loaded.control->gui_request_resize(loaded.plugin(), 0, 450));
    info = host.surfaceInfo(PluginId{1});
    CHECK(info->contentWidth == clapToLogical(600, scale, true));
    CHECK(loaded.count(kQueryGuiWidth) == 600);
    host.close(PluginId{1});
}

TEST_CASE("clap gui: request_resize from another thread is applied on main or undone with set_size",
          "[clap][gui][window]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    JucePluginEditorHost host(resolverFor({{1, loaded.instance.get()}}));
    const auto openResult = openOffscreen(host, PluginId{1});
    REQUIRE(openResult.ok);
    const double scale = host.surfaceInfo(PluginId{1})->scale;

    bool accepted = false;
    std::thread first([&] { accepted = loaded.control->gui_request_resize(loaded.plugin(), 640, 480); });
    first.join();
    CHECK(accepted); // sólo reconoce la petición
    CHECK(host.surfaceInfo(PluginId{1})->contentWidth == clapToLogical(kWsGuiDefaultWidth, scale, true));
    pump(runtime, *loaded.instance);
    CHECK(host.surfaceInfo(PluginId{1})->contentWidth == clapToLogical(640, scale, true));
    CHECK(host.surfaceInfo(PluginId{1})->contentHeight == clapToLogical(480, scale, true));

    // No cabe: se reconoce desde el otro hilo y main lo deshace con set_size al tamaño que tenía.
    const int setSizeBefore = loaded.count(kQueryGuiSetSizeCalls);
    std::thread second([&] { accepted = loaded.control->gui_request_resize(loaded.plugin(), 9000, 9000); });
    second.join();
    CHECK(accepted);
    pump(runtime, *loaded.instance);
    CHECK(loaded.count(kQueryGuiSetSizeCalls) == setSizeBefore + 1);
    CHECK(loaded.count(kQueryGuiWidth) == 640);
    CHECK(loaded.count(kQueryGuiHeight) == 480);
    CHECK(host.surfaceInfo(PluginId{1})->contentWidth == clapToLogical(640, scale, true));
    CHECK(loaded.count(kQueryWrongThreadCalls) == 0); // set_size llegó en main
    host.close(PluginId{1});
}

TEST_CASE("clap gui: host resize goes through adjust_size and set_size", "[clap][gui][window]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    JucePluginEditorHost host(resolverFor({{1, loaded.instance.get()}}));
    EditorEvents events;
    host.setListener(&events);
    const auto openResult = openOffscreen(host, PluginId{1});
    REQUIRE(openResult.ok);
    const double scale = host.surfaceInfo(PluginId{1})->scale;
    loaded.control->gui_clear_log(loaded.plugin());

    const auto expected = [&](int logical, std::uint32_t minimum, std::uint32_t maximum)
    { return std::clamp(clapFromLogical(logical, scale, true), minimum, maximum) / 10 * 10; };
    const int width = clapToLogical(733, scale, true);
    const int height = clapToLogical(555, scale, true);
    const auto changesBefore = events.changes.size();
    auto result = host.resize(PluginId{1}, width, height);
    CHECK(result.ok);
    const auto expectedWidth = expected(width, kWsGuiMinWidth, kWsGuiMaxWidth);
    const auto expectedHeight = expected(height, kWsGuiMinHeight, kWsGuiMaxHeight);
    CHECK(loaded.count(kQueryGuiWidth) == static_cast<int>(expectedWidth)); // adjust_size redondea a 10
    CHECK(loaded.count(kQueryGuiHeight) == static_cast<int>(expectedHeight));
    CHECK(result.width == clapToLogical(expectedWidth, scale, true));
    CHECK(result.height == clapToLogical(expectedHeight, scale, true));
    CHECK(isSubsequence(loaded.guiLog(), {kGuiCallAdjustSize, kGuiCallSetSize}));
    CHECK(events.changes.size() > changesBefore); // la ventana cambió de tamaño

    // Demasiado pequeño: adjust_size lo lleva al mínimo del plugin.
    result = host.resize(PluginId{1}, 50, 50);
    CHECK(result.ok);
    CHECK(loaded.count(kQueryGuiWidth) == static_cast<int>(expected(50, kWsGuiMinWidth, kWsGuiMaxWidth)));
    CHECK(loaded.count(kQueryGuiHeight) == static_cast<int>(expected(50, kWsGuiMinHeight, kWsGuiMaxHeight)));
    CHECK_FALSE(host.resize(PluginId{1}, 0, 300).ok);
    host.close(PluginId{1});
}

TEST_CASE("clap gui: a gui that cannot resize refuses host resize", "[clap][gui][window]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    loaded.control->gui_configure(loaded.plugin(), kGuiModeEmbedded, false);
    JucePluginEditorHost host(resolverFor({{1, loaded.instance.get()}}));
    const auto openResult = openOffscreen(host, PluginId{1});
    REQUIRE(openResult.ok);
    const auto info = host.surfaceInfo(PluginId{1});
    REQUIRE(info.has_value());
    CHECK_FALSE(info->resizable);
    loaded.control->gui_clear_log(loaded.plugin());

    const auto result = host.resize(PluginId{1}, 500, 400);
    CHECK_FALSE(result.ok);
    CHECK(result.width == info->contentWidth);
    CHECK(result.height == info->contentHeight);
    CHECK(loaded.count(kQueryGuiSetSizeCalls) == 0);
    CHECK_FALSE(contains(loaded.guiLog(), kGuiCallAdjustSize));
    // El propio plugin sí puede pedir otro tamaño (request_resize no depende de can_resize).
    CHECK(loaded.control->gui_request_resize(loaded.plugin(), 500, 400));
    host.close(PluginId{1});
}

TEST_CASE("clap gui: request_show request_hide and closed from the plugin drive the host", "[clap][gui][window]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    JucePluginEditorHost host(resolverFor({{1, loaded.instance.get()}}));
    EditorEvents events;
    host.setListener(&events);
    const auto openResult = openOffscreen(host, PluginId{1});
    REQUIRE(openResult.ok);
    auto* hostWindow = host.nativeWindowHandle(PluginId{1});

    CHECK(loaded.control->gui_request_hide(loaded.plugin()));
    CHECK(host.visibility(PluginId{1}) == EditorVisibility::Visible); // se atiende después, fuera de la llamada
    pump(runtime, *loaded.instance);
    CHECK(host.visibility(PluginId{1}) == EditorVisibility::Hidden);
    CHECK_FALSE(windowVisible(hostWindow));
    CHECK(loaded.count(kQueryGuiHideCalls) == 1);

    requireWindowsAllowed();
    CHECK(loaded.control->gui_request_show(loaded.plugin()));
    pump(runtime, *loaded.instance);
    CHECK(host.visibility(PluginId{1}) == EditorVisibility::Visible);
    CHECK(windowVisible(hostWindow));
    CHECK(GetForegroundWindow() != static_cast<HWND>(hostWindow)); // a petición del plugin nunca se pide foco
    CHECK(loaded.count(kQueryGuiShowCalls) == 2);

    // La GUI se perdió (was_destroyed): el host cierra el editor y confirma con destroy.
    loaded.control->gui_closed(loaded.plugin(), true);
    pump(runtime, *loaded.instance);
    CHECK(host.visibility(PluginId{1}) == EditorVisibility::Closed);
    CHECK(host.openWindowCount() == 0);
    CHECK(loaded.count(kQueryGuiDestroyCalls) == 1);
    CHECK_FALSE(windowExists(hostWindow));
    CHECK(events.visibilities(PluginId{1}) ==
          std::vector<EditorVisibility>{EditorVisibility::Visible, EditorVisibility::Hidden, EditorVisibility::Visible,
                                        EditorVisibility::Closed});
    CHECK(loaded.count(kQueryWrongThreadCalls) == 0);
}

TEST_CASE("clap gui: floating only plugin gets a transient window next to the host bar", "[clap][gui][window]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    loaded.control->gui_configure(loaded.plugin(), kGuiModeFloatingOnly, true);
    JucePluginEditorHost host(resolverFor({{1, loaded.instance.get()}}));
    EditorEvents events;
    host.setListener(&events);
    loaded.control->gui_clear_log(loaded.plugin());

    const auto openResult = openOffscreen(host, PluginId{1});
    REQUIRE(openResult.ok);
    runtime.runFor(50);
    const auto calls = loaded.guiLog();
    CHECK(isSubsequence(calls, {kGuiCallCreate, kGuiCallSetTransient, kGuiCallSuggestTitle, kGuiCallShow}));
    CHECK_FALSE(contains(calls, kGuiCallSetParent));
    CHECK(loaded.count(kQueryGuiFloating) == 1);
    const auto info = host.surfaceInfo(PluginId{1});
    REQUIRE(info.has_value());
    CHECK(info->floating);
    CHECK_FALSE(info->resizable);
    CHECK(host.pluginParentHandle(PluginId{1}) == nullptr);
    auto* hostWindow = static_cast<HWND>(host.nativeWindowHandle(PluginId{1}));
    auto* view = static_cast<HWND>(loaded.view());
    REQUIRE(view != nullptr);
    CHECK(loaded.control->gui_parent(loaded.plugin()) == hostWindow);
    CHECK(GetWindow(view, GW_OWNER) == hostWindow); // pertenece a la ventana del host (set_transient)
    CHECK(windowVisible(view));
    REQUIRE_FALSE(events.changes.empty());
    CHECK(events.changes.back().placement.height == kEditorHostBarHeight); // sólo la barra

    host.hide(PluginId{1});
    CHECK_FALSE(windowVisible(view));
    requireWindowsAllowed();
    CHECK(host.show(PluginId{1}, EditorFocus{false, 0}).ok);
    CHECK(windowVisible(view));
    CHECK(GetForegroundWindow() != view);

    // El usuario cierra la ventana flotante sin destruirla: el host la da por oculta.
    loaded.control->gui_closed(loaded.plugin(), false);
    pump(runtime, *loaded.instance);
    CHECK(host.visibility(PluginId{1}) == EditorVisibility::Hidden);
    CHECK(loaded.count(kQueryGuiDestroyCalls) == 0);
    host.close(PluginId{1});
    CHECK(loaded.count(kQueryGuiDestroyCalls) == 1);
    CHECK_FALSE(windowExists(view));
    CHECK(loaded.count(kQueryWrongThreadCalls) == 0);
}

TEST_CASE("clap gui: hidden editors are capped by kMaxHiddenEditors across CLAP instances", "[clap][gui][window]")
{
    static_assert(kMaxHiddenEditors == 2, "el test abre kMaxHiddenEditors + 1 editores");
    ScopedJuceRuntime runtime;
    auto a = loadClap();
    auto b = loadClap();
    auto c = loadClap();
    JucePluginEditorHost host(resolverFor({{1, a.instance.get()}, {2, b.instance.get()}, {3, c.instance.get()}}));
    for (std::uint32_t id = 1; id <= 3; ++id)
    {
        const auto openResult = openOffscreen(host, PluginId{id}, static_cast<int>(id));
        REQUIRE(openResult.ok);
        host.hide(PluginId{id});
    }
    // El más antiguo se destruye para liberar su memoria; los otros dos siguen ocultos.
    CHECK(host.visibility(PluginId{1}) == EditorVisibility::Closed);
    CHECK(host.visibility(PluginId{2}) == EditorVisibility::Hidden);
    CHECK(host.visibility(PluginId{3}) == EditorVisibility::Hidden);
    CHECK(host.openWindowCount() == 2);
    CHECK(a.count(kQueryGuiDestroyCalls) == 1);
    CHECK(b.count(kQueryGuiDestroyCalls) == 0);
    CHECK(c.count(kQueryGuiDestroyCalls) == 0);
    host.closeAll();
    CHECK(b.count(kQueryGuiDestroyCalls) == 1);
    CHECK(c.count(kQueryGuiDestroyCalls) == 1);
    CHECK(a.count(kQueryGuiLiveWindows) == 0);
}

TEST_CASE("clap gui: audio keeps processing without allocations while the editor opens resizes and closes",
          "[clap][gui][window][audio]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    REQUIRE(loaded.instance->prepare(kStereo64));
    JucePluginEditorHost host(resolverFor({{1, loaded.instance.get()}}));
    requireWindowsAllowed();

    std::atomic<bool> stop{false};
    std::atomic<std::uint64_t> allocations{0};
    std::atomic<int> blocks{0};
    std::atomic<int> wrongBlocks{0};
    // WS-065: la guarda puede hacer SKIP (lanza) con el hilo de audio en marcha: se para y se une al salir; con un
    // std::thread unible el proceso terminaba (0xC0000409).
    backlinedsp::test::ScopedTestThread audio(
        [&]
        {
            Block block(2, 64);
            ScopedAllocationCounter counter; // después de preparar el bloque: sólo cuenta process()
            while (!stop.load(std::memory_order_acquire))
            {
                block.fill(0.25f);
                loaded.instance->process(block.block, {});
                // Ganancia 0 dB y latencia 0: la salida es la entrada. Cualquier silencio sería la GUI tocando el
                // audio.
                if (block.data[0][0] != 0.25f || block.data[1][63] != 0.25f)
                    wrongBlocks.fetch_add(1);
                blocks.fetch_add(1);
                std::this_thread::sleep_for(std::chrono::microseconds(500));
            }
            allocations.store(counter.allocations());
        },
        [&] { stop.store(true, std::memory_order_release); });

    runtime.runFor(100);
    const auto opened = openOffscreen(host, PluginId{1});
    CHECK(opened.ok);
    runtime.runFor(100);
    CHECK(loaded.control->gui_request_resize(loaded.plugin(), 520, 390));
    host.resize(PluginId{1}, 450, 320);
    host.hide(PluginId{1});
    runtime.runFor(50);
    requireWindowsAllowed();
    host.show(PluginId{1}, EditorFocus{false, 0});
    runtime.runFor(50);
    host.close(PluginId{1});
    runtime.runFor(100);
    audio.join();

    INFO("bloques procesados: " << blocks.load());
    CHECK(blocks.load() > 50);
    CHECK(wrongBlocks.load() == 0);
    CHECK(allocations.load() == 0);
    CHECK(loaded.instance->droppedRecallEvents() == 0);
    CHECK(loaded.instance->restartCount() == 0); // la GUI no reinicia ni toma la puerta del audio
    CHECK(loaded.count(kQueryWrongThreadCalls) == 0);
    loaded.instance->release();
}

TEST_CASE("clap gui: editor commands through the protocol open show hide and close the CLAP editor",
          "[clap][gui][window][protocol]")
{
    ScopedJuceRuntime runtime;
    auto loaded = loadClap();
    JucePluginEditorHost host(resolverFor({{2, loaded.instance.get()}}));
    EditorCommandContext context;
    context.nodeExists = [](PluginId id) { return id == PluginId{2}; };
    context.hasEditor = [&](PluginId id) { return id == PluginId{2} && loaded.instance->hasEditor(); };

    const auto placement = offscreenPlacement();
    const std::string open =
        R"({"nodeId":"pl2","bounds":{"x":)" + std::to_string(placement.x) + R"(,"y":)" + std::to_string(placement.y) +
        R"(,"width":0,"height":0},"display":0,"fullscreen":false,"focus":{"bringToFront":false,"clientPid":0}})";
    requireWindowsAllowed();
    auto result = roundTrip(host, context, editorJson("editor.open", 57, open));
    CHECK(result.ok);
    CHECK(result.requestId == 57);
    CHECK(result.data == R"({"foreground":false})");
    CHECK(host.visibility(PluginId{2}) == EditorVisibility::Visible);
    CHECK(loaded.count(kQueryGuiCreateCalls) == 1);

    result = roundTrip(host, context, editorJson("editor.hide", 59, R"({"nodeId":"pl2"})"));
    CHECK(result.ok);
    CHECK(result.data.empty());
    CHECK(host.visibility(PluginId{2}) == EditorVisibility::Hidden);

    requireWindowsAllowed();
    result =
        roundTrip(host, context,
                  editorJson("editor.show", 58, R"({"nodeId":"pl2","focus":{"bringToFront":false,"clientPid":0}})"));
    CHECK(result.ok);
    CHECK(result.data == R"({"foreground":false})");
    CHECK(host.visibility(PluginId{2}) == EditorVisibility::Visible);

    result = roundTrip(host, context, editorJson("editor.close", 67, R"({"nodeId":"pl2"})"));
    CHECK(result.ok);
    CHECK(host.visibility(PluginId{2}) == EditorVisibility::Closed);
    CHECK(loaded.count(kQueryGuiDestroyCalls) == 1);

    // Cerrado: show pide abrirlo antes; hide y close son idempotentes.
    result =
        roundTrip(host, context,
                  editorJson("editor.show", 68, R"({"nodeId":"pl2","focus":{"bringToFront":false,"clientPid":0}})"));
    CHECK(errorName(result) == "plugin.noEditor");
    CHECK(roundTrip(host, context, editorJson("editor.hide", 69, R"({"nodeId":"pl2"})")).ok);
    CHECK(roundTrip(host, context, editorJson("editor.close", 70, R"({"nodeId":"pl2"})")).ok);
    CHECK(host.openWindowCount() == 0);
}

TEST_CASE("clap gui: destroying the instance with the editor still open destroys the gui first", "[clap][gui][window]")
{
    ScopedJuceRuntime runtime;
    auto keeper = loadClap(kWsTestClapId); // mantiene el binario cargado para leer sus contadores globales
    auto loaded = loadClap();
    JucePluginEditorHost host(resolverFor({{1, loaded.instance.get()}}));
    const auto openResult = openOffscreen(host, PluginId{1});
    REQUIRE(openResult.ok);
    auto* hostWindow = host.nativeWindowHandle(PluginId{1});
    const int leakedBefore = keeper.count(kQueryGuiLeakedAtDestroy);
    REQUIRE(keeper.count(kQueryGuiLiveWindows) == 1);

    loaded.instance.reset(); // contrato roto a propósito: close() debía ir antes
    CHECK(keeper.count(kQueryGuiLiveWindows) == 0);
    CHECK(keeper.count(kQueryGuiLeakedAtDestroy) == leakedBefore); // gui.destroy llegó antes que plugin.destroy

    host.close(PluginId{1}); // la superficie ya no toca la instancia
    CHECK(host.openWindowCount() == 0);
    CHECK_FALSE(windowExists(hostWindow));
    runtime.runFor(50);
}
#endif
