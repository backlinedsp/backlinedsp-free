// WS-123: editores reales (TDR Nova y Valhalla Supermassive, VST3) cuya ventana es propiedad (owned) de una ventana de
// prueba propia que hace de app. Sólo con WS_PLUGIN_TESTS=1 (si no, SKIP).
// WS-255: sólo plugins gratuitos (core/tests/support/RealPluginAllowList.h). Supermassive sustituye a FabFilter Pro-Q 4
// (en trial) como segundo plugin, estéreo y con carátula. Propiedad de Pro-Q 4 que se pierde: su editor era el más
// pesado de crear (236-290 ms la primera vez, WS-115); lo sigue siendo TDR Nova (267 ms), y Supermassive tarda ~167 ms
// (WS-003). El paso 6b del demo oculto ([.][ws123-demo]) mide el bloqueo de main creando el editor de otra instancia
// del segundo plugin: con Supermassive el bloqueo es menor que con Pro-Q 4.
//
// - [ws123][real][window]: el motor real (EngineImpl) en este hilo, con la pantalla virtual del host de editores a la
//   derecha de las reales, y la «app» de prueba en su propio hilo (Ws123Support.h). Comprueba dueño, orden Z sin
//   placeBelow, sin parpadeo al traer la app al frente, minimizar/restaurar juntos, fuera de Alt+Tab y las condiciones
//   del teclado del plugin; mide editor.open y editor.show con y sin dueño, y 8 flotantes owned a la vez. Escribe
//   líneas «[04]»/«[06]» y, con WS_PLUGIN_TESTS_OUT, capturas compuestas 04-*.png.
// - [.][ws123-demo] (oculto, a mano): la topología de producción. `backlinedsp-free --engine --audio=simulated` en un
//   PROCESO aparte (carpeta de datos temporal propia, catálogo sembrado con los dos VST3) y la app de prueba en este
//   proceso: editor owned en el hueco -> otra ventana propia delante y vuelta -> minimizar/restaurar -> flotante owned
//   -> lo mismo sin dueño (beta.5) -> el motor muere de golpe con los editores abiertos. Líneas «[08]» y 08-*.png.
//
// Ventanas: todo fuera del escritorio real; guarda de primer plano e inactividad antes de cada apertura
// (WindowTestGate.h); nada toma el primer plano ni se activa (SetWindowPos con SWP_NOACTIVATE, SW_SHOWMINNOACTIVE y
// SW_SHOWNOACTIVATE sobre ventanas propias); nunca entrada simulada. Nombres de TEST_CASE en ASCII.

#include "../support/RealPluginAllowList.h" // WS-255
#include "Ws123Support.h"

#include "plugins/EditorWindow.h" // WS-126: kEditorFitWatchMs

#include "plugins/JucePluginFormats.h"

#include <catch2/catch_test_macros.hpp>

#include <iostream>
#include <numeric>

#if defined(_WIN32)
#include <psapi.h>
#endif

using namespace backlinedsp;
using namespace backlinedsp::ws123;
using backlinedsp::audio_detail::ScopedJuceRuntime;
using json = nlohmann::json;
namespace fs = std::filesystem;

#if defined(_WIN32)
namespace
{
void requireWindowsAllowed()
{
    if (const auto blocker = test::windowTestBlocker(); !blocker.empty())
        SKIP("ventana de prueba no abierta: " << blocker);
}

void requirePluginTests()
{
    if (getEnv("WS_PLUGIN_TESTS") != "1")
        SKIP("WS_PLUGIN_TESTS != 1: tests con plugins reales desactivados");
}

fs::path vst3Dir()
{
    return fs::path(envOr("WS_PLUGIN_TESTS_VST3_DIR", "C:/Program Files/Common Files/VST3"));
}

/// Siembra el catálogo de `dataDir` con la descripción real de los VST3 pedidos (como el escáner) y devuelve sus refs.
std::vector<PluginRef> seedRealCatalog(const fs::path& dataDir, const std::vector<std::string>& names)
{
    auto vst3 = plugins_detail::createJuceVst3Format();
    scan_detail::CatalogImpl catalog(dataDir / "plugins");
    REQUIRE(catalog.load());
    std::vector<PluginRef> refs;
    for (const auto& name : names)
    {
        if (!test::real_plugins::allowed(name)) // WS-255: sólo plugins gratuitos
            SKIP(test::real_plugins::rejection(name));
        const auto file = vst3Dir() / (name + ".vst3");
        REQUIRE(fs::exists(file));
        auto descriptions = vst3->describeFile(file);
        REQUIRE_FALSE(descriptions.empty());
        refs.push_back(descriptions.front().ref);
        catalog.store(file, scan_detail::fileSignature(file), descriptions);
    }
    REQUIRE(catalog.save());
    return refs;
}

struct Layout
{
    juce::Rectangle<int> app;
    juce::Rectangle<int> hole;
    juce::Rectangle<int> other;
    juce::Point<int> floating;
};

Layout layoutOn(const EditorDisplay& display)
{
    const int x = display.userX + 40;
    const int y = display.userY + 40;
    Layout layout;
    layout.app = {x, y, 1100, 760};
    layout.hole = {x + 40, y + 110, 900, 560};
    layout.other = {x + 260, y + 60, 1100, 760};
    layout.floating = {x + 1180, y + 20};
    return layout;
}

TestAppWindow::Options appOptions(const Layout& layout)
{
    TestAppWindow::Options options;
    options.title = L"ws123 app (dueña)";
    options.label = L"BacklineDSP · ventana de prueba (dueña)";
    options.bounds = physicalOf(layout.app);
    options.hole = physicalOf(layout.hole);
    return options;
}

TestAppWindow::Options otherOptions(const Layout& layout)
{
    TestAppWindow::Options options;
    options.title = L"ws123 otra app";
    options.label = L"Otra aplicación (como VS Code)";
    options.bounds = physicalOf(layout.other);
    options.color = RGB(30, 72, 110);
    return options;
}

EditorOpen holeOpen(PluginId id, const Layout& layout, HWND owner)
{
    EditorOpen open;
    open.nodeId = id;
    open.placement.x = layout.hole.getX();
    open.placement.y = layout.hole.getY();
    open.placement.width = layout.hole.getWidth();
    open.placement.height = layout.hole.getHeight();
    open.placement.display = 0;
    open.placement.fullscreen = false;
    open.placement.frame = EditorFrame::None;
    if (owner != nullptr)
        open.focus.ownerWindow = handleValue(owner);
    return open;
}

EditorOpen floatingOpen(PluginId id, juce::Point<int> at, HWND owner)
{
    EditorOpen open;
    open.nodeId = id;
    open.placement.x = at.x;
    open.placement.y = at.y;
    open.placement.display = 0;
    open.placement.fullscreen = false;
    open.placement.frame = EditorFrame::Native;
    open.placement.fit = EditorFit::None;
    if (owner != nullptr)
        open.focus.ownerWindow = handleValue(owner);
    return open;
}

HWND windowOf(const Result& result)
{
    return result.data.empty() ? nullptr : handleOf(json::parse(result.data).value("window", std::uint64_t{0}));
}

std::string yesNo(bool value)
{
    return value ? "sí" : "no";
}

/// Ventana hija con la vista del plugin (VST3 incrusta su HWND): existe, está habilitada y visible.
std::string pluginChildText(HWND editor)
{
    std::pair<int, int> counts{0, 0}; // hijas, habilitadas y visibles
    EnumChildWindows(
        editor,
        [](HWND child, LPARAM data) -> BOOL
        {
            auto* c = reinterpret_cast<std::pair<int, int>*>(data);
            ++c->first;
            if (IsWindowEnabled(child) != 0 && IsWindowVisible(child) != 0)
                ++c->second;
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&counts));
    return std::to_string(counts.first) + " ventanas hijas del plugin, " + std::to_string(counts.second) +
           " habilitadas y visibles";
}

/// Diagnóstico de orden Z: posiciones de la ventana en primer plano (de otra aplicación), la app, la otra ventana
/// propia y el editor, y si el editor es topmost.
std::string zText(HWND editor, HWND app, HWND other)
{
    return "orden Z: primer plano " + std::to_string(zIndex(GetForegroundWindow())) + ", app " +
           std::to_string(zIndex(app)) + ", otra " + std::to_string(zIndex(other)) + ", editor " +
           std::to_string(zIndex(editor)) + "; editor topmost " +
           yesNo((GetWindowLongPtrW(editor, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0);
}

double median(std::vector<double> values)
{
    if (values.empty())
        return 0.0;
    std::sort(values.begin(), values.end());
    const auto n = values.size();
    return n % 2 == 1 ? values[n / 2] : (values[n / 2 - 1] + values[n / 2]) / 2.0;
}

std::string statsText(const std::vector<double>& values)
{
    if (values.empty())
        return "-";
    return "mediana " + fixed(median(values)) + " ms, min " + fixed(*std::min_element(values.begin(), values.end())) +
           ", max " + fixed(*std::max_element(values.begin(), values.end())) + " (n=" + std::to_string(values.size()) +
           ")";
}

std::size_t workingSetMb()
{
    PROCESS_MEMORY_COUNTERS counters{};
    counters.cb = sizeof(counters);
    GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters));
    return counters.WorkingSetSize / (1024 * 1024);
}
} // namespace

//======================================================================================================================
// Motor real en proceso con TDR Nova y Valhalla Supermassive
//======================================================================================================================
TEST_CASE("ws123 real: TDR Nova and Supermassive owned by a test window in the hole and floating",
          "[ws123][real][window]")
{
    requirePluginTests();
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime juce;
    testing::DataDirGuard dataDir;
    const auto outDir = envOr("WS_PLUGIN_TESTS_OUT", "");
    const auto log = [](const std::string& line) { std::cout << "[04] " << line << std::endl; };
    const auto testStart = Clock::now();
    const auto refs = seedRealCatalog(dataDir.path, test::real_plugins::allowedVst3());
    const auto session = writeSession(dataDir.path, refs, "ws123-real");
    const auto layout = layoutOn(virtualDisplays()[0]);
    requireWindowsAllowed();
    TestAppWindow app(appOptions(layout));
    TestAppWindow other(otherOptions(layout));
    REQUIRE(outsideRealDesktop(physicalOf(layout.app)));
    REQUIRE(outsideRealDesktop(physicalOf(layout.other)));
    EngineRig rig(juce, session, {}, virtualDisplays); // formatos integrados: los VST3 reales
    rig.pumpFor(500);
    const auto doc = rig.state();
    REQUIRE(doc["plugins"]["pl1"]["instance"] == "ready");
    REQUIRE(doc["plugins"]["pl2"]["instance"] == "ready");
    log("app de prueba " + hexOf(app.hwnd()) + " (hilo propio), otra ventana " + hexOf(other.hwnd()) +
        ", pantalla virtual fuera del escritorio; plugins: pl1 " + refs[0].name + " v" + refs[0].version + ", pl2 " +
        refs[1].name + " v" + refs[1].version);
    const auto pump = [&] { rig.pumpOnce(); };
    const auto capture = [&](const std::vector<HWND>& windows, const std::string& name, const std::string& notes)
    {
        if (outDir.empty())
            return;
        rig.pumpFor(400);
        const bool ok = captureComposite(windows, fs::path(outDir) / name, notes);
        log("captura " + (ok ? name : name + " FALLIDA"));
    };

    for (int index = 1; index <= 2; ++index)
    {
        const PluginId id{static_cast<std::uint32_t>(index)};
        const auto name = refs[static_cast<std::size_t>(index - 1)].name;
        const std::string tag = index == 1 ? "nova" : "supermassive";
        INFO(name);

        // 1) Como la beta.5: sin dueño. Traer la app al frente la pone encima del editor (sin placeBelow se pierde).
        requireWindowsAllowed();
        auto opened = rig.call(holeOpen(id, layout, nullptr));
        REQUIRE(opened.ok);
        HWND editor = windowOf(opened);
        REQUIRE(editor != nullptr);
        rig.pumpFor(800);
        // WS-126: en la primera apertura la vigilancia del ajuste puede recrear la ventana (Nova rechaza la escala y
        // queda recortado): el HWND de la respuesta ya no existe. editor.show sin foco da el de ahora.
        rig.pumpFor(plugins_detail::kEditorFitWatchMs);
        const auto reshown = rig.call(EditorShow{id, EditorFocus{false, 0}, std::nullopt});
        REQUIRE(reshown.ok);
        editor = windowOf(reshown);
        REQUIRE(editor != nullptr);
        rig.pumpFor(100);
        log(name + " abierto sin dueño: " + zText(editor, app.hwnd(), other.hwnd()));
        CHECK(GetWindow(editor, GW_OWNER) == nullptr);
        CHECK(inAltTab(editor));
        bringAbove(other, {app.hwnd(), editor});
        bringAbove(app, {other.hwnd()});
        const bool behindRightAfter = isAbove(app.hwnd(), editor);
        rig.pumpFor(100);
        CHECK(behindRightAfter);
        log(name + " sin dueño: owner " + rig.editor(toString(id))["owner"].dump() + ", en Alt+Tab " +
            yesNo(inAltTab(editor)) +
            "; tras traer la app al frente, el editor queda detrás de la app: justo después " +
            yesNo(behindRightAfter) + ", tras 100 ms de main " + yesNo(isAbove(app.hwnd(), editor)) + " (" +
            zText(editor, app.hwnd(), other.hwnd()) + ")");
        capture({app.hwnd(), other.hwnd(), editor}, "04-" + tag + "-0-sin-dueno.png",
                "WS-123 · " + name + " SIN dueño (beta.5): al volver a la app, el editor queda detrás de ella");
        CHECK(rig.call(EditorClose{id}).ok);
        rig.pumpFor(200);

        // 2) Con dueño, en el hueco.
        requireWindowsAllowed();
        opened = rig.call(holeOpen(id, layout, app.hwnd()));
        REQUIRE(opened.ok);
        editor = windowOf(opened);
        REQUIRE(editor != nullptr);
        app.watch(editor);
        rig.pumpFor(800);
        RECT rect{};
        GetWindowRect(editor, &rect);
        CHECK(outsideRealDesktop(rect));
        auto node = rig.editor(toString(id));
        CHECK(node["owner"].get<std::uint64_t>() == handleValue(app.hwnd()));
        CHECK(node["frame"] == "none");
        CHECK(GetWindow(editor, GW_OWNER) == app.hwnd());
        CHECK((GetWindowLongPtrW(editor, GWL_EXSTYLE) & WS_EX_APPWINDOW) == 0);
        CHECK_FALSE(inAltTab(editor));
        CHECK(isAbove(editor, app.hwnd()));
        log(name + " abierto con dueño: " + zText(editor, app.hwnd(), other.hwnd()));
        log(name + " con dueño en el hueco: editors." + toString(id) + " = " + node.dump());
        log(name + " GW_OWNER " + hexOf(GetWindow(editor, GW_OWNER)) + " (app " + hexOf(app.hwnd()) +
            "), WS_EX_APPWINDOW " + yesNo((GetWindowLongPtrW(editor, GWL_EXSTYLE) & WS_EX_APPWINDOW) != 0) +
            ", en Alt+Tab: editor " + yesNo(inAltTab(editor)) + ", app " + yesNo(inAltTab(app.hwnd())) +
            ", encima de la app " + yesNo(isAbove(editor, app.hwnd())));
        capture({app.hwnd(), other.hwnd(), editor}, "04-" + tag + "-1-hueco-con-dueno.png",
                "WS-123 · " + name + " con dueño en el hueco de la app");

        // 3) Otra aplicación delante (como Alt+Tab a VS Code) y vuelta a la app.
        bringAbove(other, {app.hwnd(), editor});
        const bool coveredRightAfter = isAbove(other.hwnd(), editor);
        rig.pumpFor(100);
        CHECK(coveredRightAfter);
        log(name + " otra ventana delante: tapa al editor justo después " + yesNo(coveredRightAfter) +
            ", tras 100 ms de main " + yesNo(isAbove(other.hwnd(), editor)) + " (" +
            zText(editor, app.hwnd(), other.hwnd()) + ")");
        capture({app.hwnd(), other.hwnd(), editor}, "04-" + tag + "-2-otra-delante.png",
                "WS-123 · " + name + ": otra aplicación delante de la app y del editor");
        const auto beforeRaise = Clock::now();
        bringAbove(app, {other.hwnd()}, pump);
        rig.pumpFor(100);
        CHECK(isAbove(editor, app.hwnd()));
        CHECK(isAbove(editor, other.hwnd()));
        const int hides = app.countEvents(editor, false, beforeRaise);
        const int shows = app.countEvents(editor, true, beforeRaise);
        CHECK(hides == 0);
        CHECK(shows == 0);
        log(name + " vuelta a la app: editor encima de la app " + yesNo(isAbove(editor, app.hwnd())) +
            " y de la otra " + yesNo(isAbove(editor, other.hwnd())) + "; ocultaciones/apariciones del editor (" +
            std::to_string(hides) + "/" + std::to_string(shows) + "): sin parpadeo, sin placeBelow");
        capture({app.hwnd(), other.hwnd(), editor}, "04-" + tag + "-3-vuelta-a-la-app.png",
                "WS-123 · " + name + ": de vuelta a la app, el editor vuelve con ella, encima");

        // 4) Minimizar y restaurar la app (sin activar nada).
        app.run([](HWND w) { ShowWindow(w, SW_SHOWMINNOACTIVE); }, pump);
        rig.pumpFor(200);
        const bool hiddenWhileMinimized = IsWindowVisible(editor) == 0;
        CHECK(hiddenWhileMinimized);
        CHECK(rig.editor(toString(id))["visibility"] == "visible");
        app.run([](HWND w) { ShowWindow(w, SW_SHOWNOACTIVATE); }, pump);
        rig.pumpFor(300);
        CHECK(IsWindowVisible(editor) != 0);
        CHECK(isAbove(editor, app.hwnd()));
        log(name + " minimizar la app: editor oculto " + yesNo(hiddenWhileMinimized) + " (publicado " +
            rig.editor(toString(id))["visibility"].dump() + "); restaurar: visible " +
            yesNo(IsWindowVisible(editor) != 0) + ", encima " + yesNo(isAbove(editor, app.hwnd())));
        capture({app.hwnd(), other.hwnd(), editor}, "04-" + tag + "-4-restaurada.png",
                "WS-123 · " + name + ": la app minimizada y restaurada; el editor vuelve con ella");

        // 5) Teclado: con dueño la ventana sigue habilitada y activable y la vista del plugin está ahí.
        CHECK(IsWindowEnabled(editor) != 0);
        CHECK((GetWindowLongPtrW(editor, GWL_EXSTYLE) & WS_EX_NOACTIVATE) == 0);
        log(name + " teclado: ventana habilitada " + yesNo(IsWindowEnabled(editor) != 0) + ", WS_EX_NOACTIVATE " +
            yesNo((GetWindowLongPtrW(editor, GWL_EXSTYLE) & WS_EX_NOACTIVATE) != 0) + ", " + pluginChildText(editor) +
            " (pulsar teclas en el plugin requiere entrada real: guion manual)");
        CHECK(rig.call(EditorClose{id}).ok);
        rig.pumpFor(200);

        // 6) Flotante con marco, con dueño.
        requireWindowsAllowed();
        opened = rig.call(floatingOpen(id, layout.floating, app.hwnd()));
        REQUIRE(opened.ok);
        editor = windowOf(opened);
        REQUIRE(editor != nullptr);
        rig.pumpFor(800);
        GetWindowRect(editor, &rect);
        CHECK(outsideRealDesktop(rect));
        node = rig.editor(toString(id));
        CHECK(node["frame"] == "native");
        CHECK(node["owner"].get<std::uint64_t>() == handleValue(app.hwnd()));
        CHECK(GetWindow(editor, GW_OWNER) == app.hwnd());
        CHECK_FALSE(inAltTab(editor));
        bringAbove(other, {app.hwnd(), editor}, pump);
        bringAbove(app, {other.hwnd()}, pump);
        rig.pumpFor(100);
        CHECK(isAbove(editor, app.hwnd()));
        log(name + " flotante con marco y dueño: editors." + toString(id) + " = " + node.dump() + "; en Alt+Tab " +
            yesNo(inAltTab(editor)) + ", encima de la app " + yesNo(isAbove(editor, app.hwnd())));
        capture({app.hwnd(), other.hwnd(), editor}, "04-" + tag + "-5-flotante-con-dueno.png",
                "WS-123 · " + name + ": flotante con marco, owned por la app (fuera de Alt+Tab)");
        CHECK(rig.call(EditorClose{id}).ok);
        rig.pumpFor(200);
    }
    CHECK(ownedWindowsOf(app.hwnd()).empty());
    DWORD foregroundPid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &foregroundPid);
    CHECK(foregroundPid != GetCurrentProcessId()); // nada nuestro (app, otra, editores) tomó el primer plano
    CHECK(app.activateAppCount() == 0);
    log(app.activationReport(testStart, {GetCurrentProcessId()}));
    log("primer plano de este proceso " + yesNo(foregroundPid == GetCurrentProcessId()) +
        "; WM_ACTIVATEAPP recibidos por la app: " + std::to_string(app.activateAppCount()));
}

TEST_CASE("ws123 real: editor.open and editor.show cost with and without ownerWindow", "[ws123][real][window][measure]")
{
    requirePluginTests();
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime juce;
    testing::DataDirGuard dataDir;
    const auto refs = seedRealCatalog(dataDir.path, test::real_plugins::allowedVst3());
    const auto session = writeSession(dataDir.path, refs, "ws123-measure");
    const auto layout = layoutOn(virtualDisplays()[0]);
    requireWindowsAllowed();
    TestAppWindow app(appOptions(layout));
    EngineRig rig(juce, session, {}, virtualDisplays);
    rig.pumpFor(500);
    constexpr int rounds = 5;
    for (int index = 1; index <= 2; ++index)
    {
        const PluginId id{static_cast<std::uint32_t>(index)};
        const auto& name = refs[static_cast<std::size_t>(index - 1)].name;
        // En frío (la primera vez se crean los recursos del editor): fuera de la medida.
        requireWindowsAllowed();
        REQUIRE(rig.call(holeOpen(id, layout, nullptr)).ok);
        rig.pumpFor(300);
        REQUIRE(rig.call(EditorClose{id}).ok);
        rig.pumpFor(200);
        std::vector<double> openPlain;
        std::vector<double> openOwned;
        std::vector<double> showPlain;
        std::vector<double> showOwned;
        for (int round = 0; round < rounds; ++round)
            for (const bool owned : {false, true}) // alternados: la deriva afecta igual a los dos
            {
                requireWindowsAllowed();
                auto start = Clock::now();
                const auto opened = rig.call(holeOpen(id, layout, owned ? app.hwnd() : nullptr));
                (owned ? openOwned : openPlain).push_back(msBetween(start, Clock::now()));
                REQUIRE(opened.ok);
                CHECK((GetWindow(windowOf(opened), GW_OWNER) == app.hwnd()) == owned);
                rig.pumpFor(250);
                REQUIRE(rig.call(EditorHide{id}).ok);
                rig.pumpFor(100);
                EditorShow show;
                show.nodeId = id;
                start = Clock::now();
                REQUIRE(rig.call(show).ok);
                (owned ? showOwned : showPlain).push_back(msBetween(start, Clock::now()));
                rig.pumpFor(150);
                REQUIRE(rig.call(EditorClose{id}).ok);
                rig.pumpFor(150);
            }
        const double deltaOpen = median(openOwned) - median(openPlain);
        const double deltaShow = median(showOwned) - median(showPlain);
        std::cout << "[06] ws123 " << name << " editor.open sin dueño: " << statsText(openPlain) << std::endl;
        std::cout << "[06] ws123 " << name << " editor.open con dueño: " << statsText(openOwned) << std::endl;
        std::cout << "[06] ws123 " << name << " editor.show (oculto -> visible) sin dueño: " << statsText(showPlain)
                  << std::endl;
        std::cout << "[06] ws123 " << name << " editor.show (oculto -> visible) con dueño: " << statsText(showOwned)
                  << std::endl;
        std::cout << "[06] ws123 " << name << " diferencia de medianas (con - sin): open " << fixed(deltaOpen)
                  << " ms, show " << fixed(deltaShow) << " ms (objetivo: <= 5 ms)" << std::endl;
        CHECK(deltaShow <= 5.0);
    }
}

TEST_CASE("ws123 real: eight owned floating editors at once", "[ws123][real][window]")
{
    requirePluginTests();
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime juce;
    testing::DataDirGuard dataDir;
    const auto pair = seedRealCatalog(dataDir.path, test::real_plugins::allowedVst3());
    std::vector<PluginRef> refs;
    for (int i = 0; i < 8; ++i)
        refs.push_back(pair[static_cast<std::size_t>(i % 2)]);
    const auto session = writeSession(dataDir.path, refs, "ws123-eight");
    const auto display = virtualDisplays()[0];
    const auto layout = layoutOn(display);
    const auto outDir = envOr("WS_PLUGIN_TESTS_OUT", "");
    requireWindowsAllowed();
    TestAppWindow app(appOptions(layout));
    EngineRig rig(juce, session, {}, virtualDisplays);
    rig.pumpFor(800);
    const auto pump = [&] { rig.pumpOnce(); };
    const auto memoryBefore = workingSetMb();
    std::vector<HWND> editors;
    std::vector<double> opens;
    for (int i = 0; i < 8; ++i)
    {
        const PluginId id{static_cast<std::uint32_t>(i + 1)};
        requireWindowsAllowed();
        const auto start = Clock::now();
        const auto opened =
            rig.call(floatingOpen(id, {display.userX + 700 + i * 50, display.userY + 40 + i * 50}, app.hwnd()));
        opens.push_back(msBetween(start, Clock::now()));
        REQUIRE(opened.ok);
        editors.push_back(windowOf(opened));
        REQUIRE(editors.back() != nullptr);
        rig.pumpFor(150);
    }
    rig.pumpFor(800);
    int owned = 0;
    int outOfAltTab = 0;
    int above = 0;
    for (HWND editor : editors)
    {
        owned += GetWindow(editor, GW_OWNER) == app.hwnd() ? 1 : 0;
        outOfAltTab += inAltTab(editor) ? 0 : 1;
        above += isAbove(editor, app.hwnd()) ? 1 : 0;
    }
    CHECK(owned == 8);
    CHECK(outOfAltTab == 8);
    CHECK(above == 8);
    CHECK(ownedWindowsOf(app.hwnd()).size() == 8);
    if (!outDir.empty())
    {
        std::vector<HWND> windows{app.hwnd()};
        windows.insert(windows.end(), editors.begin(), editors.end());
        rig.pumpFor(400);
        captureComposite(windows, fs::path(outDir) / "04-ocho-flotantes-con-dueno.png",
                         "WS-123 · 8 flotantes owned a la vez (4 TDR Nova + 4 Supermassive), todos encima de la app y "
                         "fuera de Alt+Tab");
    }
    app.run([](HWND w) { ShowWindow(w, SW_SHOWMINNOACTIVE); }, pump);
    rig.pumpFor(300);
    const auto hidden = std::count_if(editors.begin(), editors.end(), [](HWND e) { return IsWindowVisible(e) == 0; });
    CHECK(hidden == 8);
    const auto start = Clock::now();
    app.run([](HWND w) { ShowWindow(w, SW_SHOWNOACTIVATE); }, pump);
    const auto restoreMs = msBetween(start, Clock::now());
    rig.pumpFor(400);
    const auto visible = std::count_if(editors.begin(), editors.end(), [](HWND e) { return IsWindowVisible(e) != 0; });
    CHECK(visible == 8);
    const auto memoryAfter = workingSetMb();
    std::cout << "[04] ws123 8 flotantes owned: con dueño " << owned << "/8, fuera de Alt+Tab " << outOfAltTab
              << "/8, encima de la app " << above << "/8; al minimizar la app ocultos " << hidden
              << "/8; al restaurar visibles " << visible << "/8" << std::endl;
    std::cout << "[06] ws123 8 flotantes owned: editor.open " << statsText(opens) << "; restaurar la app con 8 owned "
              << fixed(restoreMs) << " ms (en su hilo); working set del proceso " << memoryBefore << " -> "
              << memoryAfter << " MB" << std::endl;
    for (int i = 0; i < 8; ++i)
        CHECK(rig.call(EditorClose{PluginId{static_cast<std::uint32_t>(i + 1)}}).ok);
    rig.pumpFor(300);
    CHECK(ownedWindowsOf(app.hwnd()).empty());
}

//======================================================================================================================
// 08-funcionamiento: el motor de producción en otro proceso
//======================================================================================================================
namespace
{
/// `backlinedsp-free --engine` en un proceso hijo dentro de un Job con KILL_ON_JOB_CLOSE: si el test muere, el motor
/// muere con él.
struct ChildEngine
{
    ChildEngine(const fs::path& exe, const std::wstring& arguments)
    {
        job = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        std::wstring commandLine = L"\"" + exe.wstring() + L"\" " + arguments;
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        started = CreateProcessW(exe.wstring().c_str(), commandLine.data(), nullptr, nullptr, FALSE,
                                 CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, nullptr, &startup, &info) != 0;
        if (started)
        {
            AssignProcessToJobObject(job, info.hProcess);
            ResumeThread(info.hThread);
        }
    }

    ~ChildEngine()
    {
        kill();
        if (info.hThread != nullptr)
            CloseHandle(info.hThread);
        if (info.hProcess != nullptr)
            CloseHandle(info.hProcess);
        if (job != nullptr)
            CloseHandle(job);
    }

    ChildEngine(const ChildEngine&) = delete;
    ChildEngine& operator=(const ChildEngine&) = delete;

    bool running() const
    {
        return started && WaitForSingleObject(info.hProcess, 0) == WAIT_TIMEOUT;
    }

    /// Muerte súbita (como un cuelgue o un fallo del motor), y espera a que el proceso termine.
    void kill()
    {
        if (running())
        {
            TerminateProcess(info.hProcess, 99);
            WaitForSingleObject(info.hProcess, 5000);
        }
    }

    HANDLE job = nullptr;
    PROCESS_INFORMATION info{};
    bool started = false;
};

/// Cliente de la UI local contra un motor de otro proceso (aquí no hay que bombear al motor).
struct RemoteRig
{
    Result call(const Command& command, std::vector<ServerMessage>* seen = nullptr)
    {
        const auto id = client.sendCommand(command);
        const auto deadline = Clock::now() + std::chrono::seconds(60);
        while (Clock::now() < deadline)
            if (auto message = client.receive(std::chrono::milliseconds(20)))
            {
                if (const auto* result = std::get_if<Result>(&*message); result && result->requestId == id)
                    return *result;
                if (seen)
                    seen->push_back(std::move(*message));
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

    void drain(int ms)
    {
        const auto end = Clock::now() + std::chrono::milliseconds(ms);
        while (Clock::now() < end)
            client.receive(std::chrono::milliseconds(10));
    }

    EngineClient client;
};

fs::path engineExe()
{
    if (const auto fromEnv = getEnv("WS123_ENGINE_EXE"); !fromEnv.empty())
        return fs::path(fromEnv);
    const auto self = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
    const fs::path tests(self.getParentDirectory().getFullPathName().toWideCharPointer()); // .../core/tests/Release
    return (tests / ".." / ".." / ".." / "free" / "backlinedsp-free_artefacts" / "Release" / "backlinedsp-free.exe")
        .lexically_normal();
}
} // namespace

TEST_CASE("ws123 demo: the production engine process with owned editors", "[.][ws123-demo]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime juce;
    testing::DataDirGuard
        dataDir; // el hijo hereda BACKLINEDSP_DATA_DIR: nada toca el engine.json ni el catálogo reales
    const auto outDir = envOr("WS123_DEMO_OUT", envOr("WS_PLUGIN_TESTS_OUT", ""));
    const auto t0 = Clock::now();
    const auto stamp = [&] { return "t+" + std::to_string(static_cast<int>(msBetween(t0, Clock::now()))) + " ms"; };
    const auto log = [&](const std::string& line) { std::cout << "[08] " << stamp() << " " << line << std::endl; };
    const auto refs = seedRealCatalog(dataDir.path, test::real_plugins::allowedVst3());
    const auto session = writeSession(dataDir.path, refs, "ws123-demo");
    const auto exe = engineExe();
    REQUIRE(fs::exists(exe));
    // Puerto propio, lejos de los de los tests (29470 + 10 n) de otros agentes; la sesión como argumento aparte (JUCE
    // no quita las comillas de un `--session="..."`).
    const auto port = static_cast<std::uint16_t>(29700 + GetCurrentProcessId() % 250);
    // WS-198 (b): sin `--ui-relaunch=off`, el `--engine` relanzaría la app con ventana si esta prueba muriera.
    const std::wstring arguments = L"--engine --ui-relaunch=off --audio=simulated --port=" + std::to_wstring(port) +
                                   L" --session \"" + session.wstring() + L"\"";
    log("catálogo sembrado en la carpeta temporal con " + refs[0].name + " y " + refs[1].name +
        "; motor: " + exe.string() + " --engine --ui-relaunch=off --audio=simulated --port=" + std::to_string(port) +
        " --session <temporal>");
    const auto layout = layoutOn(virtualDisplays()[0]); // misma zona fuera del escritorio (el motor usa las pantallas
                                                        // reales: display 0 y coordenadas fuera de ella)
    requireWindowsAllowed();
    TestAppWindow app(appOptions(layout));
    TestAppWindow other(otherOptions(layout));
    REQUIRE(outsideRealDesktop(physicalOf(layout.app)));
    log("app de prueba " + hexOf(app.hwnd()) + " (pid " + std::to_string(GetCurrentProcessId()) +
        ") y otra ventana propia " + hexOf(other.hwnd()) + ", fuera del escritorio real");

    ChildEngine engine(exe, arguments);
    REQUIRE(engine.started);
    wsNoForegroundSteal.watch().addOwnPid(engine.info.dwProcessId); // WS-125: el motor también es nuestro
    log("motor arrancado en otro proceso: pid " + std::to_string(engine.info.dwProcessId));
    std::optional<EngineDiscoveryInfo> discovery;
    for (int i = 0; i < 300 && !discovery; ++i)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (auto found = readDiscoveryFile(); found && found->port == port)
            discovery = found;
    }
    if (!discovery)
    {
        DWORD code = 0;
        GetExitCodeProcess(engine.info.hProcess, &code);
        FAIL("el motor no publicó engine.json en 15 s (sigue vivo: " << yesNo(engine.running()) << ", código " << code
                                                                     << ")");
    }
    RemoteRig rig;
    EngineClient::Options options;
    options.port = port;
    options.token = discovery->token;
    options.kind = ClientKind::DesktopUi;
    options.name = "ws123-demo";
    REQUIRE(rig.client.connect(options, std::chrono::seconds(5)));
    json doc;
    for (int i = 0; i < 60; ++i)
    {
        doc = rig.state();
        if (doc["plugins"]["pl1"]["instance"] == "ready" && doc["plugins"]["pl2"]["instance"] == "ready")
            break;
        rig.drain(250);
    }
    REQUIRE(doc["plugins"]["pl1"]["instance"] == "ready");
    REQUIRE(doc["plugins"]["pl2"]["instance"] == "ready");
    log("conectado como UI local; pl1 " + refs[0].name + " y pl2 " + refs[1].name + " listos");

    const auto send = [&](const Command& command)
    {
        log("-> " + serialize(ClientMessage{CommandEnvelope{0, command}}));
        const auto start = Clock::now();
        const auto result = rig.call(command);
        log("<- result ok=" + std::string(result.ok ? "true" : "false") + " en " +
            fixed(msBetween(start, Clock::now())) + " ms" +
            (result.data.empty() ? std::string() : " data=" + result.data) +
            (result.error ? " error=" + result.error->message : std::string()));
        return result;
    };
    const auto editorsNow = [&] { return rig.state()["editors"]; };
    int shot = 0;
    const auto capture = [&](const std::vector<HWND>& windows, const std::string& slug, const std::string& notes)
    {
        ++shot;
        if (outDir.empty())
            return;
        rig.drain(400);
        const auto name = "08-" + std::to_string(shot) + "-" + slug + ".png";
        const bool ok = captureComposite(windows, fs::path(outDir) / name, notes);
        log("captura " + (ok ? name : name + " FALLIDA") + ": " + notes);
    };
    const auto requireOutside = [&](HWND editor)
    {
        RECT rect{};
        GetWindowRect(editor, &rect);
        if (!outsideRealDesktop(rect))
        {
            engine.kill();
            FAIL("la ventana del editor cayó dentro del escritorio real: se aborta");
        }
    };

    // 1) Editor de TDR Nova en el hueco, owned por la app.
    requireWindowsAllowed();
    auto opened = send(holeOpen(PluginId{1}, layout, app.hwnd()));
    REQUIRE(opened.ok);
    const HWND nova = windowOf(opened);
    REQUIRE(nova != nullptr);
    requireOutside(nova);
    app.watch(nova);
    rig.drain(1000);
    DWORD novaPid = 0;
    GetWindowThreadProcessId(nova, &novaPid);
    CHECK(novaPid == engine.info.dwProcessId);
    CHECK(GetWindow(nova, GW_OWNER) == app.hwnd());
    CHECK_FALSE(inAltTab(nova));
    CHECK(isAbove(nova, app.hwnd()));
    log("editors = " + editorsNow().dump());
    log("ventana del editor " + hexOf(nova) + " del proceso " + std::to_string(novaPid) + " (motor); GW_OWNER " +
        hexOf(GetWindow(nova, GW_OWNER)) + " = app " + hexOf(app.hwnd()) + " del proceso " +
        std::to_string(GetCurrentProcessId()) + "; en Alt+Tab: editor " + yesNo(inAltTab(nova)) + ", app " +
        yesNo(inAltTab(app.hwnd())) + "; encima de la app " + yesNo(isAbove(nova, app.hwnd())));
    capture({app.hwnd(), other.hwnd(), nova}, "hueco-con-dueno",
            "1 · TDR Nova (motor, otro proceso) owned por la app, en su hueco");

    // 2) Otra aplicación delante y vuelta a la app.
    bringAbove(other, {app.hwnd(), nova});
    rig.drain(200);
    CHECK(isAbove(other.hwnd(), nova));
    log("otra ventana delante: tapa a la app y al editor " + yesNo(isAbove(other.hwnd(), nova)));
    capture({app.hwnd(), other.hwnd(), nova}, "otra-app-delante",
            "2 · Otra aplicación delante (como Alt+Tab a VS Code)");
    const auto beforeRaise = Clock::now();
    bringAbove(app, {other.hwnd()});
    rig.drain(200);
    CHECK(isAbove(nova, app.hwnd()));
    CHECK(isAbove(nova, other.hwnd()));
    const int hides = app.countEvents(nova, false, beforeRaise);
    const int shows = app.countEvents(nova, true, beforeRaise);
    CHECK(hides == 0);
    CHECK(shows == 0);
    log("vuelta a la app: editor encima de la app " + yesNo(isAbove(nova, app.hwnd())) + " y de la otra " +
        yesNo(isAbove(nova, other.hwnd())) + "; ocultaciones/apariciones del editor " + std::to_string(hides) + "/" +
        std::to_string(shows) + " (sin parpadeo, sin placeBelow ni sondeo)");
    capture({app.hwnd(), other.hwnd(), nova}, "vuelta-a-la-app", "3 · De vuelta a la app: el editor vuelve con ella");

    // 3) Minimizar y restaurar la app.
    app.run([](HWND w) { ShowWindow(w, SW_SHOWMINNOACTIVE); });
    rig.drain(300);
    const bool hidden = IsWindowVisible(nova) == 0;
    CHECK(hidden);
    log("app minimizada: editor oculto por el SO " + yesNo(hidden) + "; publicado " +
        editorsNow()["pl1"]["visibility"].dump());
    capture({app.hwnd(), other.hwnd(), nova}, "app-minimizada", "4 · App minimizada: el editor se oculta con ella");
    app.run([](HWND w) { ShowWindow(w, SW_SHOWNOACTIVATE); });
    rig.drain(400);
    CHECK(IsWindowVisible(nova) != 0);
    CHECK(isAbove(nova, app.hwnd()));
    log("app restaurada: editor visible " + yesNo(IsWindowVisible(nova) != 0) + ", encima de la app " +
        yesNo(isAbove(nova, app.hwnd())));
    capture({app.hwnd(), other.hwnd(), nova}, "app-restaurada", "5 · App restaurada: el editor vuelve con ella");

    // 4) Flotante del segundo plugin (Supermassive) con marco, owned.
    requireWindowsAllowed();
    opened = send(floatingOpen(PluginId{2}, layout.floating, app.hwnd()));
    REQUIRE(opened.ok);
    const HWND second = windowOf(opened);
    REQUIRE(second != nullptr);
    requireOutside(second);
    rig.drain(1000);
    CHECK(GetWindow(second, GW_OWNER) == app.hwnd());
    CHECK_FALSE(inAltTab(second));
    CHECK(isAbove(second, app.hwnd()));
    log("flotante " + refs[1].name + " " + hexOf(second) + ": GW_OWNER " + hexOf(GetWindow(second, GW_OWNER)) +
        ", en Alt+Tab " + yesNo(inAltTab(second)) + "; editors = " + editorsNow().dump());
    bringAbove(other, {app.hwnd(), nova, second});
    bringAbove(app, {other.hwnd()});
    rig.drain(200);
    capture({app.hwnd(), other.hwnd(), nova, second}, "flotante-con-dueno",
            "6 · " + refs[1].name + " flotante con marco, también owned: la app y sus dos editores, juntos y encima");

    // 5) Medida en la topología real (dos procesos): editor.open y editor.show con y sin dueño.
    std::vector<double> openPlain;
    std::vector<double> openOwned;
    std::vector<double> showPlain;
    std::vector<double> showOwned;
    CHECK(send(EditorClose{PluginId{1}}).ok);
    for (int round = 0; round < 5; ++round)
        for (const bool owned : {false, true})
        {
            requireWindowsAllowed();
            auto start = Clock::now();
            const auto r = rig.call(holeOpen(PluginId{1}, layout, owned ? app.hwnd() : nullptr));
            (owned ? openOwned : openPlain).push_back(msBetween(start, Clock::now()));
            REQUIRE(r.ok);
            rig.drain(250);
            rig.call(EditorHide{PluginId{1}});
            rig.drain(100);
            EditorShow show;
            show.nodeId = PluginId{1};
            start = Clock::now();
            rig.call(show);
            (owned ? showOwned : showPlain).push_back(msBetween(start, Clock::now()));
            rig.drain(150);
            rig.call(EditorClose{PluginId{1}});
            rig.drain(150);
        }
    std::cout << "[06] ws123 dos procesos, TDR Nova editor.open sin dueño: " << statsText(openPlain) << std::endl;
    std::cout << "[06] ws123 dos procesos, TDR Nova editor.open con dueño: " << statsText(openOwned) << std::endl;
    std::cout << "[06] ws123 dos procesos, TDR Nova editor.show sin dueño: " << statsText(showPlain) << std::endl;
    std::cout << "[06] ws123 dos procesos, TDR Nova editor.show con dueño: " << statsText(showOwned) << std::endl;
    std::cout << "[06] ws123 dos procesos, diferencia de medianas (con - sin): open "
              << fixed(median(openOwned) - median(openPlain)) << " ms, show "
              << fixed(median(showOwned) - median(showPlain)) << " ms" << std::endl;
    log("medida con y sin dueño en dos procesos: ver las líneas [06]");

    // 6) Contraste: lo mismo SIN dueño (como la beta.5).
    requireWindowsAllowed();
    opened = send(holeOpen(PluginId{1}, layout, nullptr));
    REQUIRE(opened.ok);
    const HWND plain = windowOf(opened);
    REQUIRE(plain != nullptr);
    requireOutside(plain);
    rig.drain(800);
    bringAbove(other, {app.hwnd(), plain, second});
    bringAbove(app, {other.hwnd()});
    rig.drain(200);
    CHECK(GetWindow(plain, GW_OWNER) == nullptr);
    CHECK(inAltTab(plain));
    CHECK(isAbove(app.hwnd(), plain));
    log("sin dueño (beta.5): owner " + editorsNow()["pl1"]["owner"].dump() + ", en Alt+Tab " + yesNo(inAltTab(plain)) +
        "; al volver a la app el editor queda DETRÁS de ella " + yesNo(isAbove(app.hwnd(), plain)) +
        " (la beta.5 lo corregía con placeBelow y un sondeo de 250 ms)");
    capture({app.hwnd(), other.hwnd(), plain, second}, "sin-dueno-beta5",
            "7 · Sin dueño (beta.5): al volver a la app, el editor del hueco se queda detrás; el flotante owned no");
    CHECK(send(EditorClose{PluginId{1}}).ok);

    // 6b) Riesgo en la topología real: main del motor ocupado creando el editor de otra instancia del segundo plugin
    // (en el motor de producción plugin.load no bloquea main: responde en ~25 ms; crear un editor sí, 0,1-0,9 s) con el
    // editor de TDR Nova owned y visible; la app se trae al frente 100 ms después de ver al motor ocupado. Y la
    // mitigación: la app suelta la propiedad desde su hilo (entre procesos) antes de traerse al frente.
    requireWindowsAllowed();
    opened = send(holeOpen(PluginId{1}, layout, app.hwnd()));
    REQUIRE(opened.ok);
    const HWND ownedNova = windowOf(opened);
    REQUIRE(ownedNova != nullptr);
    requireOutside(ownedNova);
    rig.drain(800);
    const HWND otherWindow = other.hwnd();
    std::vector<PluginId> extra; // pl3 y pl4: otras dos instancias del segundo plugin
    for (int slot = 2; slot <= 3; ++slot)
    {
        PluginLoad load;
        load.channelId = ChannelId{1};
        load.slot = slot;
        load.ref = refs[1];
        const auto loaded = send(load);
        REQUIRE(loaded.ok);
        const auto nodeId = json::parse(loaded.data).value("nodeId", std::string("pl0"));
        extra.push_back(PluginId{static_cast<std::uint32_t>(std::stoul(nodeId.substr(2)))});
    }
    for (int i = 0; i < 60; ++i)
    {
        const auto plugins = rig.state()["plugins"];
        if (plugins[toString(extra[0])]["instance"] == "ready" && plugins[toString(extra[1])]["instance"] == "ready")
            break;
        rig.drain(250);
    }
    std::size_t nextExtra = 0;
    const auto openExtraEditor = [&]
    {
        requireWindowsAllowed();
        const auto id = extra[nextExtra++];
        CHECK(send(floatingOpen(id, {layout.floating.x + 60, layout.floating.y + 80}, app.hwnd())).ok);
    };
    const auto wait = [&] { rig.drain(5); };
    bringAbove(other, {app.hwnd(), ownedNova, second});
    auto blocked = measureWhileBlocked(
        app, ownedNova, openExtraEditor, wait, [otherWindow](HWND w) { moveJustAbove(w, {otherWindow}); }, 100);
    CHECK(blocked.detected);
    std::cout << describe("dos procesos, con dueño: el motor crea el editor de otra instancia del segundo plugin y la "
                          "app se trae al "
                          "frente",
                          blocked)
              << std::endl;
    log("riesgo en dos procesos: con el editor owned visible y el motor creando otro editor, traer la app al frente la "
        "congeló " +
        fixed(blocked.opMs) + " ms (mayor hueco de repintado " + fixed(blocked.maxGapMs) +
        " ms, main del motor ocupado " + fixed(blocked.busyMs) + " ms)");
    CHECK(send(EditorClose{extra[0]}).ok);
    rig.drain(300);
    bringAbove(other, {app.hwnd(), ownedNova, second});
    blocked = measureWhileBlocked(
        app, ownedNova, openExtraEditor, wait,
        [otherWindow, ownedNova](HWND w)
        {
            SetWindowLongPtrW(ownedNova, GWLP_HWNDPARENT, 0);
            moveJustAbove(w, {otherWindow});
        },
        100);
    CHECK(blocked.detected);
    const HWND ownerAfterDetach = GetWindow(ownedNova, GW_OWNER);
    CHECK(ownerAfterDetach == nullptr);
    std::cout << describe("dos procesos, con dueño: la app suelta la propiedad (GWLP_HWNDPARENT = 0 sobre la ventana "
                          "del motor) y se trae al frente",
                          blocked)
              << "; dueño después " << hexOf(ownerAfterDetach) << std::endl;
    log("mitigación: la app suelta la propiedad desde su hilo y se trae al frente en " + fixed(blocked.opMs) +
        " ms (mayor hueco " + fixed(blocked.maxGapMs) + " ms); dueño después " + hexOf(ownerAfterDetach));
    rig.drain(300);
    const double reownMs =
        app.run([ownedNova](HWND w) { SetWindowLongPtrW(ownedNova, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(w)); });
    rig.drain(100);
    CHECK(GetWindow(ownedNova, GW_OWNER) == app.hwnd());
    CHECK(send(EditorClose{extra[1]}).ok);
    log("con el motor libre, la app vuelve a ser dueña de la ventana del motor (GWLP_HWNDPARENT desde su hilo) en " +
        fixed(reownMs) + " ms: GW_OWNER " + hexOf(GetWindow(ownedNova, GW_OWNER)) + "; en Alt+Tab " +
        yesNo(inAltTab(ownedNova)));

    // 6c) Al revés en dos procesos: la app ocupada 1,5 s mientras el motor oculta y muestra el editor owned.
    for (const bool owned : {true, false})
    {
        if (!owned)
        {
            CHECK(send(EditorClose{PluginId{1}}).ok);
            requireWindowsAllowed();
            REQUIRE(send(holeOpen(PluginId{1}, layout, nullptr)).ok);
            rig.drain(800);
        }
        std::atomic<bool> appBusy{false};
        app.post(
            [&appBusy](HWND)
            {
                appBusy = true;
                std::this_thread::sleep_for(std::chrono::milliseconds(1500));
            });
        while (!appBusy)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        auto start = Clock::now();
        CHECK(rig.call(EditorHide{PluginId{1}}).ok);
        const double hideMs = msBetween(start, Clock::now());
        EditorShow show;
        show.nodeId = PluginId{1};
        start = Clock::now();
        CHECK(rig.call(show).ok);
        const double showMs = msBetween(start, Clock::now());
        start = Clock::now();
        rig.state(); // otra orden cualquiera: ¿main del motor ya responde?
        const double stateMs = msBetween(start, Clock::now());
        app.run([](HWND) {});
        std::cout << "[06] ws123 riesgo dos procesos, app ocupada 1,5 s | " << (owned ? "con dueño" : "sin dueño")
                  << " | el motor oculta el editor " << fixed(hideMs) << " ms, lo muestra " << fixed(showMs)
                  << " ms, state.get siguiente " << fixed(stateMs) << " ms" << std::endl;
        log(std::string("app ocupada 1,5 s ") + (owned ? "con dueño" : "sin dueño") + ": editor.hide tarda " +
            fixed(hideMs) + " ms y editor.show " + fixed(showMs) + " ms (lo que pase de unos ms es main del motor " +
            "esperando al hilo de la app)");
    }
    CHECK(send(EditorClose{PluginId{1}}).ok);
    rig.drain(300);

    // 7) El motor muere de golpe con un editor owned abierto: la app sigue viva y sin ventanas owned huérfanas.
    requireWindowsAllowed();
    opened = send(holeOpen(PluginId{1}, layout, app.hwnd()));
    REQUIRE(opened.ok);
    rig.drain(800);
    log("ventanas owned por la app antes de matar el motor: " + std::to_string(ownedWindowsOf(app.hwnd()).size()));
    const auto killAt = Clock::now();
    engine.kill();
    const auto killedAt = Clock::now();
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    const auto ticks = app.ticksBetween(killAt, Clock::now());
    const auto left = ownedWindowsOf(app.hwnd());
    CHECK_FALSE(engine.running());
    CHECK(left.empty());
    CHECK(IsWindow(app.hwnd()) != 0);
    CHECK(ticks.maxGapMs < 500.0);
    log("motor terminado de golpe (TerminateProcess) en " + fixed(msBetween(killAt, killedAt)) +
        " ms; ventanas owned que le quedan a la app: " + std::to_string(left.size()) + "; la app sigue viva " +
        yesNo(IsWindow(app.hwnd()) != 0) + " y repintando (" + std::to_string(ticks.ticks) +
        " ticks en 300 ms, mayor hueco " + fixed(ticks.maxGapMs) +
        " ms); WM_ACTIVATEAPP recibidos en toda la demo: " + std::to_string(app.activateAppCount()));
    capture({app.hwnd(), other.hwnd()}, "motor-muerto", "8 · El motor murió con el editor abierto: la app sigue sola");
    log(app.activationReport(t0, {GetCurrentProcessId(), engine.info.dwProcessId}));
    rig.client.close();
}

//======================================================================================================================
// Corrección tras QA: soltar la propiedad desde un hilo auxiliar con main del motor bloqueado 1,5 s ENTRE PROCESOS
//======================================================================================================================
// En el motor de producción plugin.load no bloquea main (instancia de forma asíncrona) y crear un editor lo bloquea
// 0,1-0,9 s, así que para un bloqueo controlado de 1,5 s en otro proceso el motor es este mismo binario lanzado como
// hijo ([.][ws123-engine-child]): EngineImpl real con el TestPlugin que tarda WS123_CHILD_DELAY_MS en instanciarse en
// main. El padre hace de app (ventana propia en su hilo de mensajes) y le habla por protocolo como la UI local.

// Herramienta oculta: el proceso hijo. No abre ventanas por su cuenta: sólo las de editor que le pide el padre, que
// comprueba la guarda antes de cada apertura. Termina al aparecer WS123_CHILD_STOP o a los 3 minutos.
TEST_CASE("ws123 tool: engine host child process", "[.][ws123-engine-child]")
{
    const auto sessionText = getEnv("WS123_CHILD_SESSION");
    if (sessionText.empty())
        SKIP("WS123_CHILD_SESSION sin definir: sólo se lanza como proceso hijo");
    const auto port = static_cast<std::uint16_t>(std::stoi(getEnv("WS123_CHILD_PORT")));
    const fs::path stopFile(getEnv("WS123_CHILD_STOP"));
    const int delayMs = std::stoi(envOr("WS123_CHILD_DELAY_MS", "1500"));
    ScopedJuceRuntime juce;
    EngineOptions options;
    options.product = "BacklineDSP Test";
    options.appVersion = "0.0.1";
    options.sessionFile = fs::path(sessionText);
    options.firstPort = port;
    options.lastPort = port;
    options.recoverAutosave = false;
    options.autosave = false;
    options.limits = EditionLimits{};
    options.remoteUiDirectory = fs::path{};
    options.audio = EngineAudioMode::Device;
    options.audioEngineFactory = [] { return audio_detail::createSimulatedAudioEngine({}); };
    options.pluginFormats = slowTestPluginFormats(delayMs);
    options.editorDisplayProvider = virtualDisplays;
    auto engine = createEngine(options);
    const auto started = engine->start();
    REQUIRE(started.ok);
    const auto deadline = Clock::now() + std::chrono::minutes(3);
    while (!fs::exists(stopFile) && Clock::now() < deadline)
    {
        engine->pump();
        juce.runFor(1);
    }
    engine->stop();
}

TEST_CASE("ws123 cross: detaching the owner from a helper thread while the engine process is blocked 1.5 s",
          "[ws123][window][risk]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    // Primer plano al empezar y al terminar (WS-125: con el usuario inactivo más de ForegroundLockTimeout, una
    // activación puede quitárselo a su aplicación; se anota, no es fallo de esta tarea).
    const auto testStart = Clock::now();
    const HWND foregroundAtStart = GetForegroundWindow();
    DWORD foregroundPidAtStart = 0;
    GetWindowThreadProcessId(foregroundAtStart, &foregroundPidAtStart);
    const double idleAtStart = test::userIdleSeconds();
    ScopedJuceRuntime juce;
    testing::DataDirGuard dataDir; // el hijo la hereda: su engine.json y su catálogo, temporales
    seedTestPluginCatalog(dataDir.path);
    const auto session = writeSession(dataDir.path, {ws056::testPluginRef()}, "ws123-cross");
    const auto port = static_cast<std::uint16_t>(29960 + GetCurrentProcessId() % 30);
    const auto stopFile = dataDir.path / "ws123-child.stop";
    const auto log = [](const std::string& line) { std::cout << "[06] ws123 entre procesos | " << line << std::endl; };
    const auto layout = layoutOn(virtualDisplays()[0]);
    requireWindowsAllowed();
    TestAppWindow app(appOptions(layout));
    TestAppWindow other(otherOptions(layout));
    const HWND otherWindow = other.hwnd();

    setEnv("WS123_CHILD_SESSION", session.string());
    setEnv("WS123_CHILD_PORT", std::to_string(port));
    setEnv("WS123_CHILD_STOP", stopFile.string());
    setEnv("WS123_CHILD_DELAY_MS", "1500");
    const auto self = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
    ChildEngine child(fs::path(self.getFullPathName().toWideCharPointer()), L"\"[ws123-engine-child]\"");
    for (const char* name : {"WS123_CHILD_SESSION", "WS123_CHILD_PORT", "WS123_CHILD_STOP", "WS123_CHILD_DELAY_MS"})
        unsetEnv(name);
    REQUIRE(child.started);
    wsNoForegroundSteal.watch().addOwnPid(child.info.dwProcessId); // WS-125: el motor también es nuestro
    std::optional<EngineDiscoveryInfo> discovery;
    for (int i = 0; i < 400 && !discovery; ++i)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (auto found = readDiscoveryFile(); found && found->port == port)
            discovery = found;
    }
    REQUIRE(discovery.has_value());
    RemoteRig rig;
    EngineClient::Options clientOptions;
    clientOptions.port = port;
    clientOptions.token = discovery->token;
    clientOptions.kind = ClientKind::DesktopUi;
    clientOptions.name = "ws123-cross";
    REQUIRE(rig.client.connect(clientOptions, std::chrono::seconds(10)));
    json doc;
    for (int i = 0; i < 80; ++i)
    {
        doc = rig.state();
        if (doc["plugins"]["pl1"]["instance"] == "ready")
            break;
        rig.drain(100);
    }
    REQUIRE(doc["plugins"]["pl1"]["instance"] == "ready");

    requireWindowsAllowed();
    const auto opened = rig.call(holeOpen(PluginId{1}, layout, app.hwnd()));
    REQUIRE(opened.ok);
    const HWND editor = windowOf(opened);
    REQUIRE(editor != nullptr);
    rig.drain(300);
    DWORD editorPid = 0;
    GetWindowThreadProcessId(editor, &editorPid);
    REQUIRE(editorPid == child.info.dwProcessId); // de verdad en otro proceso
    REQUIRE(GetWindow(editor, GW_OWNER) == app.hwnd());
    RECT rect{};
    GetWindowRect(editor, &rect);
    REQUIRE(outsideRealDesktop(rect));
    log("motor hijo pid " + std::to_string(child.info.dwProcessId) + ", editor " + hexOf(editor) +
        " owned por la app " + hexOf(app.hwnd()) + " (pid " + std::to_string(GetCurrentProcessId()) + ")");

    int slot = 1;
    const auto blockMain = [&]
    {
        PluginLoad load; // el TestPlugin tarda 1,5 s en instanciarse en main del motor hijo
        load.channelId = ChannelId{1};
        load.slot = slot++;
        load.ref = ws056::testPluginRef();
        CHECK(rig.call(load).ok);
    };
    const auto wait = [&] { rig.drain(5); };
    const auto raiseApp = [otherWindow](HWND w) { moveJustAbove(w, {otherWindow}); };
    const auto detach = [editor] { SetWindowLongPtrW(editor, GWLP_HWNDPARENT, 0); };
    const auto cover = [&] { bringAbove(other, {app.hwnd(), editor}); };
    const auto reown = [&]
    {
        rig.drain(200); // main del motor libre otra vez
        const double ms =
            app.run([editor](HWND w) { SetWindowLongPtrW(editor, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(w)); });
        CHECK(GetWindow(editor, GW_OWNER) == app.hwnd());
        return ms;
    };

    // A) Control: con dueño, la app se trae al frente desde su hilo de mensajes con main del motor bloqueado.
    cover();
    const auto control = measureWhileBlocked(app, editor, blockMain, wait, raiseApp, 200);
    CHECK(control.detected);
    std::cout << describe("entre procesos, con dueño, la app se trae al frente (control)", control) << std::endl;

    // B) Reactiva en hilo auxiliar: suelta la propiedad y, cuando la llamada vuelve, la app se trae al frente.
    cover();
    const auto helperThenRaise = measureWhileBlocked(app, editor, blockMain, wait, raiseApp, 200, detach, true);
    CHECK(helperThenRaise.detected);
    const HWND ownerAfterB = GetWindow(editor, GW_OWNER);
    std::cout << describe("entre procesos, un hilo auxiliar suelta la propiedad y, al volver, la app se trae al frente",
                          helperThenRaise)
              << "; dueño después " << hexOf(ownerAfterB) << std::endl;
    const double reownB = reown();

    // C) Reactiva en hilo auxiliar a la vez: el hilo auxiliar suelta y la app se trae al frente al mismo tiempo (el
    // usuario la activa mientras la llamada está en curso).
    cover();
    const auto helperWhileRaise = measureWhileBlocked(app, editor, blockMain, wait, raiseApp, 200, detach, false);
    CHECK(helperWhileRaise.detected);
    const HWND ownerAfterC = GetWindow(editor, GW_OWNER);
    std::cout << describe("entre procesos, un hilo auxiliar suelta la propiedad mientras la app se trae al frente",
                          helperWhileRaise)
              << "; dueño después " << hexOf(ownerAfterC) << std::endl;
    const double reownC = reown();

    // D) Preventiva: con main libre, la app suelta la propiedad (desde su hilo de mensajes y desde un hilo auxiliar),
    // y después la orden que bloquea main; la app se trae al frente durante el bloqueo.
    const double detachFreeUi = app.run([editor](HWND) { SetWindowLongPtrW(editor, GWLP_HWNDPARENT, 0); });
    CHECK(GetWindow(editor, GW_OWNER) == nullptr);
    const double reownD1 = reown();
    double detachFreeHelper = 0.0;
    std::thread helperThread(
        [&]
        {
            const auto start = Clock::now();
            detach();
            detachFreeHelper = msBetween(start, Clock::now());
        });
    helperThread.join();
    CHECK(GetWindow(editor, GW_OWNER) == nullptr);
    cover();
    const auto preventive = measureWhileBlocked(app, editor, blockMain, wait, raiseApp, 200);
    CHECK(preventive.detected);
    std::cout << describe("entre procesos, soltada antes con main libre, la app se trae al frente", preventive)
              << std::endl;
    const double reownD2 = reown();

    log("soltar con main libre: desde el hilo de mensajes de la app " + fixed(detachFreeUi, 2) +
        " ms, desde un hilo auxiliar " + fixed(detachFreeHelper, 2) + " ms; volver a ser dueña con main libre: " +
        fixed(reownB, 2) + " / " + fixed(reownC, 2) + " / " + fixed(reownD1, 2) + " / " + fixed(reownD2, 2) + " ms");
    log("resumen: control " + fixed(control.opMs) + " ms congelada; hilo auxiliar y luego subir: soltar " +
        fixed(helperThenRaise.helperMs) + " ms, la app " + fixed(helperThenRaise.opMs) +
        " ms; hilo auxiliar a la vez: soltar " + fixed(helperWhileRaise.helperMs) + " ms, la app " +
        fixed(helperWhileRaise.opMs) + " ms; preventiva: la app " + fixed(preventive.opMs) + " ms");

    CHECK(rig.call(EditorClose{PluginId{1}}).ok);
    rig.client.close();
    std::ofstream(stopFile) << "fin";
    WaitForSingleObject(child.info.hProcess, 10000);
    CHECK_FALSE(child.running());

    const HWND foregroundAtEnd = GetForegroundWindow();
    DWORD foregroundPidAtEnd = 0;
    GetWindowThreadProcessId(foregroundAtEnd, &foregroundPidAtEnd);
    const auto exeOf = [](DWORD pid)
    {
        const auto exe = test::processExeName(pid);
        return exe.empty() ? std::string("?") : exe;
    };
    log("primer plano al empezar: " + hexOf(foregroundAtStart) + " (" + exeOf(foregroundPidAtStart) + ", pid " +
        std::to_string(foregroundPidAtStart) + ", usuario inactivo " + fixed(idleAtStart) + " s); al terminar: " +
        hexOf(foregroundAtEnd) + " (" + exeOf(foregroundPidAtEnd) + ", pid " + std::to_string(foregroundPidAtEnd) +
        ")" + (foregroundAtEnd == foregroundAtStart ? "; el mismo" : "; DISTINTO del inicial (anotado para WS-125)"));
    log(app.activationReport(testStart, {GetCurrentProcessId(), child.info.dwProcessId}));
}
#endif
