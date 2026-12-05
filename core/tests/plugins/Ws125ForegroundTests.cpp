// WS-125: ninguna ventana de prueba ni de editor roba el primer plano a una aplicación ajena, tampoco con el usuario
// inactivo más de ForegroundLockTimeout (entonces Windows deja que cualquier proceso tome el primer plano).
//
// - [ws125][window]: las ventanas de prueba (la «app» de WS-123) y el editor del motor (TestPlugin, con y sin dueño) no
//   activan al mostrarse ni al cerrarse; cada caso lleva WS_NO_FOREGROUND_STEAL (WindowTestGate.h), que cuenta los
//   cambios de primer plano a ventanas nuestras y hace fallar el test si hubo alguno sin entrada del usuario.
// - [ws125][window] también: una activación que el cliente no pidió (SetWindowPos sin SWP_NOACTIVATE o SetFocus sobre
//   la ventana del editor, como haría un plugin) se rechaza y el primer plano no cambia.
// - [.][ws125-limit] (oculto): un SetForegroundWindow explícito cambia el primer plano antes del gancho WH_CBT y el
//   guardián lo devuelve; mide cuánto tarda.
// - [ws125][guardian][window]: 50 hosts creados y destruidos con los ganchos puestos (ciclo de vida, varios hosts a la
//   vez, capas apagadas y BACKLINEDSP_NO_FOREGROUND_GUARDIAN=1).
// - [ws125][engine]: una devolución del guardián llega al informe de diagnóstico como entrada «engine» (sin ventanas).
// - [ws125][real] (WS_PLUGIN_TESTS=1): TDR Nova, con y sin dueño, abrir (con la recreación de WS-126), ocultar, mostrar
//   y cerrar sin que cambie el primer plano, con el guardián del proceso por defecto (JucePluginEditorHost.cpp).
// - [.][ws125-diagnose] (oculto, a mano): por fases, qué acción toma el primer plano (crear o cerrar la app de prueba,
//   abrir o cerrar un editor con y sin dueño, con el TestPlugin y con TDR Nova real si WS_PLUGIN_TESTS=1) con las
//   cuatro combinaciones del guardián (sin él, sólo devolver, sólo prevenir, las dos). Sólo registra.
//
// Ventanas sólo en la pantalla virtual del host de editores; guarda de primer plano e inactividad antes de cada
// apertura; nunca entrada simulada. Nombres de TEST_CASE en ASCII.

#include "../support/RealPluginAllowList.h" // WS-255
#include "Ws123Support.h"

#include "plugins/EditorWindow.h"
#include "plugins/JucePluginEditorHost.h"
#include "plugins/JucePluginFormats.h"
#include "plugins/JucePluginInstance.h"
#include "protocol/Env.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <iostream>
#include <sstream>

using namespace backlinedsp;
using namespace backlinedsp::plugins_detail;
using namespace backlinedsp::ws123;
using backlinedsp::audio_detail::ScopedJuceRuntime;

#if defined(_WIN32)
namespace
{
void requireWindowsAllowed()
{
    if (const auto blocker = test::windowTestBlocker(); !blocker.empty())
        SKIP("ventana de prueba no abierta: " << blocker << " [" << test::foregroundDescription() << "]");
}

/// WS-231: «el primer plano sigue donde estaba». Si no sigue y el usuario tocó el equipo desde que empezó la prueba
/// (`inputAtStart` = test::lastInputTick() al empezar), el cambio puede ser suyo (otra ventana, un diálogo, la
/// activación pasó a ser un gesto suyo y el guardián la dejó pasar a propósito): la prueba no puede decir nada y se
/// omite con ese motivo. Si NO hubo entrada del usuario, es un fallo de verdad.
enum class ForegroundVerdict
{
    Back,
    UserActed,
    Stolen
};

/// El veredicto puro (se prueba sin ventanas): vuelto = bien; no vuelto con entrada del usuario = se omite; no vuelto
/// sin entrada del usuario = fallo.
ForegroundVerdict judgeForegroundBack(bool sameWindow, bool userInputSinceStart)
{
    if (sameWindow)
        return ForegroundVerdict::Back;
    return userInputSinceStart ? ForegroundVerdict::UserActed : ForegroundVerdict::Stolen;
}

void requireForegroundBack(HWND before, unsigned long inputAtStart, const char* when)
{
    switch (judgeForegroundBack(GetForegroundWindow() == before, test::lastInputTick() != inputAtStart))
    {
    case ForegroundVerdict::Back:
        SUCCEED(when);
        return;
    case ForegroundVerdict::UserActed:
        SKIP("el primer plano cambió y el usuario tocó el equipo durante la prueba ("
             << when << "; " << test::foregroundDescription() << "): no se puede comprobar");
    case ForegroundVerdict::Stolen:
        break;
    }
    FAIL_CHECK("el primer plano no volvió a la aplicación del usuario (" << when << ") sin entrada del usuario");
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

std::unique_ptr<PluginInstance> loadNova()
{
    const auto file =
        fs::path(envOr("WS_PLUGIN_TESTS_VST3_DIR", "C:/Program Files/Common Files/VST3")) / "TDR Nova.vst3";
    if (!test::real_plugins::allowed(file.string())) // WS-255: sólo plugins gratuitos
        return nullptr;
    if (!fs::exists(file))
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

juce::Rectangle<int> holeRect()
{
    const auto display = virtualDisplays()[0];
    return {display.userX + 80, display.userY + 120, 900, 560};
}

EditorPlacement hole()
{
    const auto r = holeRect();
    EditorPlacement placement;
    placement.x = r.getX();
    placement.y = r.getY();
    placement.width = r.getWidth();
    placement.height = r.getHeight();
    placement.display = 0;
    placement.fullscreen = false;
    placement.frame = EditorFrame::None;
    return placement;
}

TestAppWindow::Options appOptions()
{
    const auto display = virtualDisplays()[0];
    TestAppWindow::Options options;
    options.title = L"ws125 app";
    options.label = L"BacklineDSP · ventana de prueba (WS-125)";
    options.bounds = physicalOf({display.userX + 40, display.userY + 40, 1000, 720});
    options.hole = physicalOf(holeRect());
    return options;
}

EditorFocus ownedBy(HWND owner)
{
    EditorFocus focus;
    focus.ownerWindow = handleValue(owner);
    return focus;
}
} // namespace

//======================================================================================================================
// CA1: nada activa al mostrarse ni al cerrarse (en proceso; el caso en dos procesos está en Ws123RealTests.cpp)
//======================================================================================================================
TEST_CASE("ws125 window: the test app window does not take the foreground when shown or closed", "[ws125][window]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL();
    ScopedJuceRuntime juce;
    const HWND before = GetForegroundWindow();
    const auto inputAtStart = test::lastInputTick();
    {
        TestAppWindow app(appOptions());
        juce.runFor(300);
        CHECK(GetForegroundWindow() != app.hwnd());
    }
    juce.runFor(200);
    requireForegroundBack(before, inputAtStart, "fin de la prueba");
}

TEST_CASE("ws125 window: an engine editor does not take the foreground when shown or closed", "[ws125][window]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL();
    ScopedJuceRuntime juce;
    const bool owned = GENERATE(false, true);
    INFO((owned ? "con dueño" : "sin dueño"));
    const HWND before = GetForegroundWindow();
    const auto inputAtStart = test::lastInputTick();
    {
        TestAppWindow app(appOptions());
        auto plugin = loadTestPlugin();
        JucePluginEditorHost host(resolverFor(plugin.get()));
        host.setDisplayProvider(virtualDisplays);
        requireWindowsAllowed();
        REQUIRE(host.open(PluginId{1}, hole(), owned ? ownedBy(app.hwnd()) : EditorFocus{false, 0}).ok);
        juce.runFor(500);
        const HWND editor = static_cast<HWND>(host.nativeWindowHandle(PluginId{1}));
        CHECK(GetForegroundWindow() != editor);
        host.hide(PluginId{1});
        juce.runFor(100);
        requireWindowsAllowed();
        REQUIRE(host.show(PluginId{1}, EditorFocus{false, 0}).ok);
        juce.runFor(300);
        CHECK(GetForegroundWindow() != editor);
        host.close(PluginId{1});
        juce.runFor(300);
    }
    juce.runFor(200);
    requireForegroundBack(before, inputAtStart, "fin de la prueba");
}

TEST_CASE("ws125 window: an activation the client did not ask for is refused", "[ws125][window]")
{
    // Lo que hace un plugin descuidado (o JUCE al recrear una ventana): activar la ventana del editor por programa.
    // Con el permiso de primer plano heredado, sin el guardián, se lo quitaría a la aplicación del usuario.
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL();
    ScopedJuceRuntime juce;
    const bool owned = GENERATE(false, true);
    INFO((owned ? "con dueño" : "sin dueño"));
    const HWND before = GetForegroundWindow();
    const auto inputAtStart = test::lastInputTick();
    {
        TestAppWindow app(appOptions());
        auto plugin = loadTestPlugin();
        JucePluginEditorHost host(resolverFor(plugin.get()));
        host.setDisplayProvider(virtualDisplays);
        requireWindowsAllowed();
        REQUIRE(host.open(PluginId{1}, hole(), owned ? ownedBy(app.hwnd()) : EditorFocus{false, 0}).ok);
        juce.runFor(300);
        const HWND editor = static_cast<HWND>(host.nativeWindowHandle(PluginId{1}));
        REQUIRE(editor != nullptr);
        const auto refused = JucePluginEditorHost::foregroundActivationsRefused();
        requireWindowsAllowed();
        SetWindowPos(editor, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE); // sin SWP_NOACTIVATE: activa
        juce.runFor(200);
        requireForegroundBack(before, inputAtStart, "fin de la prueba");
        requireWindowsAllowed();
        SetFocus(editor); // activa la ventana de nivel superior del hilo
        juce.runFor(200);
        requireForegroundBack(before, inputAtStart, "fin de la prueba");
        // Con entrada del usuario durante los intentos (< 0,5 s antes de la activación) el guardián la deja pasar: es
        // un gesto suyo y no hay nada que rechazar. Sin entrada, el contador DEBE subir.
        if (JucePluginEditorHost::foregroundActivationsRefused() <= refused && test::lastInputTick() != inputAtStart)
            SKIP("el usuario tocó el equipo durante los intentos de activación: el guardián los trata como gesto suyo ["
                 << test::foregroundDescription() << "]");
        CHECK(JucePluginEditorHost::foregroundActivationsRefused() > refused);
        // SetForegroundWindow explícito: Windows cambia el primer plano antes de preguntar al gancho WH_CBT; lo mide
        // el test oculto [.][ws125-limit] (le quita el primer plano al usuario unos ms a propósito).
        // Lo que sí pide el cliente pasa: bringToFront abre la ventana de 2 s del guardián (sin clientPid no se
        // devuelve nada a nadie). No se ejecuta aquí: le quitaría el primer plano a la aplicación del usuario.
        host.close(PluginId{1});
        juce.runFor(300);
    }
    juce.runFor(200);
    requireForegroundBack(before, inputAtStart, "fin de la prueba");
}

TEST_CASE("ws125 limit: an explicit SetForegroundWindow on an engine window is given back", "[.][ws125-limit]")
{
    // Límite conocido del guardián: un SetForegroundWindow explícito (de un plugin, o la primera activación de un
    // proceso con permiso de primer plano heredado) cambia el primer plano antes del gancho WH_CBT; lo devuelve la
    // capa de reacción. Oculto: le quita el primer plano a la aplicación del usuario unos ms a propósito.
    requireWindowsAllowed();
    ScopedJuceRuntime juce;
    const HWND before = GetForegroundWindow();
    const auto inputAtStart = test::lastInputTick();
    for (const bool owned : {false, true})
    {
        TestAppWindow app(appOptions());
        auto plugin = loadTestPlugin();
        JucePluginEditorHost host(resolverFor(plugin.get()));
        host.setDisplayProvider(virtualDisplays);
        requireWindowsAllowed();
        REQUIRE(host.open(PluginId{1}, hole(), owned ? ownedBy(app.hwnd()) : EditorFocus{false, 0}).ok);
        juce.runFor(300);
        const HWND editor = static_cast<HWND>(host.nativeWindowHandle(PluginId{1}));
        REQUIRE(editor != nullptr);
        requireWindowsAllowed();
        const auto returned = JucePluginEditorHost::foregroundReturns();
        test::ForegroundWatch watch;
        SetForegroundWindow(editor);
        juce.runFor(300);
        watch.stop();
        const auto episodes = watch.stealEpisodes();
        std::cout << "[ws125-limit] " << (owned ? "con dueño" : "sin dueño") << " | " << watch.report()
                  << "\n  guardián: devueltas " << JucePluginEditorHost::foregroundReturns() - returned << std::endl;
        CHECK(episodes.kept == 0);
        requireForegroundBack(before, inputAtStart, "fin de la prueba");
        host.close(PluginId{1});
        juce.runFor(200);
        app.close([&] { juce.runFor(1); });
        juce.runFor(200);
    }
}

TEST_CASE("ws125 guardian: 50 hosts created and destroyed with the hooks on", "[ws125][guardian][window]")
{
    // Ciclo de vida de los ganchos (hallazgo de la integración de WS-125: SIGSEGV en [ws086][host]). Los ganchos son
    // del proceso: los pone el primer host en el hilo de mensajes y los quita el último, en ese mismo hilo; los avisos
    // que lleguen después sólo tocan estado estático. Cada 10 vueltas se abre y se cierra un editor de verdad.
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL();
    ScopedJuceRuntime juce;
    auto plugin = loadTestPlugin();
    unsetEnv("BACKLINEDSP_NO_FOREGROUND_GUARDIAN");
    JucePluginEditorHost::setForegroundKeeper(true, true);
    REQUIRE_FALSE(JucePluginEditorHost::foregroundHooksInstalled());
    int withHooks = 0;
    int releasedAfter = 0;
    for (int i = 0; i < 50; ++i)
    {
        {
            JucePluginEditorHost host(resolverFor(plugin.get()));
            host.setDisplayProvider(virtualDisplays);
            withHooks += JucePluginEditorHost::foregroundHooksInstalled() ? 1 : 0;
            if (i % 10 == 0)
            {
                requireWindowsAllowed();
                REQUIRE(host.open(PluginId{1}, hole(), EditorFocus{false, 0}).ok);
                juce.runFor(80);
                host.close(PluginId{1});
            }
            juce.runFor(5);
        }
        releasedAfter += JucePluginEditorHost::foregroundHooksInstalled() ? 0 : 1;
        juce.runFor(5); // avisos pendientes de los ganchos ya quitados
    }
    CHECK(withHooks == 50);
    CHECK(releasedAfter == 50);

    // Varios hosts a la vez: los ganchos son uno; soltar uno que no es el último no los quita.
    {
        JucePluginEditorHost first(resolverFor(plugin.get()));
        {
            JucePluginEditorHost second(resolverFor(plugin.get()));
            CHECK(JucePluginEditorHost::foregroundHooksInstalled());
        }
        CHECK(JucePluginEditorHost::foregroundHooksInstalled());
        JucePluginEditorHost::setForegroundKeeper(false, false); // las dos capas apagadas: sin ganchos
        CHECK_FALSE(JucePluginEditorHost::foregroundHooksInstalled());
        JucePluginEditorHost::setForegroundKeeper(true, true);
        CHECK(JucePluginEditorHost::foregroundHooksInstalled());
    }
    CHECK_FALSE(JucePluginEditorHost::foregroundHooksInstalled());

    // BACKLINEDSP_NO_FOREGROUND_GUARDIAN=1: ningún gancho, en cualquier proceso.
    setEnv("BACKLINEDSP_NO_FOREGROUND_GUARDIAN", "1");
    {
        JucePluginEditorHost host(resolverFor(plugin.get()));
        CHECK_FALSE(JucePluginEditorHost::foregroundHooksInstalled());
    }
    unsetEnv("BACKLINEDSP_NO_FOREGROUND_GUARDIAN");
}

TEST_CASE("ws231 foreground: a foreground that did not come back is a failure unless the user touched the machine",
          "[ws125][ws231][nowindow]")
{
    CHECK(judgeForegroundBack(true, false) == ForegroundVerdict::Back);
    CHECK(judgeForegroundBack(true, true) == ForegroundVerdict::Back);
    CHECK(judgeForegroundBack(false, true) == ForegroundVerdict::UserActed); // se omite, con motivo
    CHECK(judgeForegroundBack(false, false) == ForegroundVerdict::Stolen);   // sin entrada del usuario: fallo
}

TEST_CASE("ws125 engine: a give-back lands in the diagnostics report as an engine entry", "[ws125][engine]")
{
    // El registro del motor es el anillo del informe de diagnóstico (WS-051); la devolución no se difunde a los
    // clientes (el remoto haría un toast con cada una). Sin ventanas.
    ScopedJuceRuntime juce;
    testing::DataDirGuard dataDir;
    const auto session = writeSession(dataDir.path, {}, "ws125-log");
    // El registro es del proceso: puede traer devoluciones reales de tests anteriores (el orden es aleatorio).
    (void)JucePluginEditorHost::takeForegroundLog();
    EngineRig rig(juce, session, FormatsFactory{}, virtualDisplays);
    rig.pumpFor(200);
    JucePluginEditorHost::appendForegroundLog("prueba ws125: devuelto a code.exe (pid 1)");
    rig.pumpFor(100);
    const auto result = rig.call(DiagnosticsReport{"json", true});
    REQUIRE(result.ok);
    const auto report = json::parse(json::parse(result.data).at("text").get<std::string>());
    REQUIRE(report.at("notices").is_array());
    bool found = false; // la suya; otra devolución real del motor también vale y no se comprueba
    for (const auto& entry : report.at("notices"))
        if (entry.at("code") == "editor.foregroundReturned" &&
            entry.at("message") == "prueba ws125: devuelto a code.exe (pid 1)")
        {
            found = true;
            CHECK(entry.at("source") == "engine");
            CHECK(entry.at("level") == "info");
        }
    CHECK(found);
}

//======================================================================================================================
// CA3 (parte motor): TDR Nova real, con y sin dueño, con el guardián por defecto (WS_PLUGIN_TESTS=1)
//======================================================================================================================
TEST_CASE("ws125 real: a TDR Nova editor does not take the foreground", "[ws125][real]")
{
    if (getEnv("WS_PLUGIN_TESTS") != "1")
        SKIP("prueba con plugins reales: WS_PLUGIN_TESTS=1");
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL();
    ScopedJuceRuntime juce;
    auto plugin = loadNova();
    if (plugin == nullptr)
        SKIP("TDR Nova no está instalado");
    const auto refusedBefore = JucePluginEditorHost::foregroundActivationsRefused();
    const auto returnedBefore = JucePluginEditorHost::foregroundReturns();
    const HWND before = GetForegroundWindow();
    const auto inputAtStart = test::lastInputTick();
    for (const bool owned : {false, true})
    {
        TestAppWindow app(appOptions());
        juce.runFor(200);
        JucePluginEditorHost host(resolverFor(plugin.get()));
        host.setDisplayProvider(virtualDisplays);
        requireWindowsAllowed();
        REQUIRE(host.open(PluginId{1}, hole(), owned ? ownedBy(app.hwnd()) : EditorFocus{false, 0}).ok);
        juce.runFor(kEditorFitWatchMs + 300); // con la vigilancia de WS-126 (Nova recrea la ventana)
        requireForegroundBack(before, inputAtStart, "fin de la prueba");
        host.hide(PluginId{1});
        juce.runFor(300);
        requireWindowsAllowed();
        REQUIRE(host.show(PluginId{1}, EditorFocus{false, 0}).ok);
        juce.runFor(600);
        requireForegroundBack(before, inputAtStart, "fin de la prueba");
        host.close(PluginId{1});
        juce.runFor(300);
        app.close([&] { juce.runFor(1); });
        juce.runFor(200);
        requireForegroundBack(before, inputAtStart, "fin de la prueba");
    }
    std::cout << "[ws125] Nova: activaciones rechazadas "
              << JucePluginEditorHost::foregroundActivationsRefused() - refusedBefore << ", devoluciones "
              << JucePluginEditorHost::foregroundReturns() - returnedBefore << std::endl;
}

//======================================================================================================================
// Diagnóstico (oculto): qué acción toma el primer plano y qué capa del guardián lo evita
//======================================================================================================================
namespace
{
/// Ventanas de nivel superior visibles de este proceso (para atribuir los cambios por HWND).
std::string ourTopLevelWindows()
{
    std::ostringstream text;
    EnumWindows(
        [](HWND window, LPARAM param) -> BOOL
        {
            DWORD pid = 0;
            GetWindowThreadProcessId(window, &pid);
            if (pid != GetCurrentProcessId() || IsWindowVisible(window) == 0)
                return TRUE;
            wchar_t title[120] = {};
            GetWindowTextW(window, title, 120);
            auto& out = *reinterpret_cast<std::ostringstream*>(param);
            const auto utf8 = std::filesystem::path(title).u8string();
            out << "\n    hwnd 0x" << std::hex << reinterpret_cast<std::uintptr_t>(window) << " dueña 0x"
                << reinterpret_cast<std::uintptr_t>(GetWindow(window, GW_OWNER)) << " exStyle 0x"
                << static_cast<unsigned long>(GetWindowLongPtrW(window, GWL_EXSTYLE)) << std::dec << " «"
                << std::string(utf8.begin(), utf8.end()) << "»";
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&text));
    return text.str();
}
} // namespace

TEST_CASE("ws125 diagnose: which action takes the foreground", "[.][ws125-diagnose]")
{
    requireWindowsAllowed();
    ScopedJuceRuntime juce;
    const bool real = getEnv("WS_PLUGIN_TESTS") == "1";
    const auto phase = [&](const std::string& name, const std::function<void()>& action)
    {
        requireWindowsAllowed();
        const auto refused = JucePluginEditorHost::foregroundActivationsRefused();
        const auto returned = JucePluginEditorHost::foregroundReturns();
        test::ForegroundWatch watch;
        action();
        juce.runFor(400);
        watch.stop();
        std::cout << "[fg] fase «" << name << "» | " << watch.report() << "\n  guardián: rechazadas "
                  << JucePluginEditorHost::foregroundActivationsRefused() - refused << ", devueltas "
                  << JucePluginEditorHost::foregroundReturns() - returned << std::endl;
    };

    phase("crear la app de prueba y cerrarla",
          [&]
          {
              TestAppWindow app(appOptions());
              juce.runFor(400);
          });

    struct Mode
    {
        const char* name;
        bool prevent;
        bool giveBack;
    };
    static constexpr Mode kModes[] = {{"sin guardián", false, false},
                                      {"sólo devolver", false, true},
                                      {"sólo prevenir", true, false},
                                      {"prevenir y devolver", true, true}};

    for (const bool nova : {false, true})
    {
        if (nova && !real)
            continue;
        auto plugin = nova ? loadNova() : loadTestPlugin();
        if (plugin == nullptr)
            continue;
        const std::string who = nova ? "TDR Nova" : "TestPlugin";
        for (const auto& keeper : kModes)
        {
            JucePluginEditorHost::setForegroundKeeper(keeper.prevent, keeper.giveBack);
            for (const bool owned : {false, true})
            {
                TestAppWindow app(appOptions());
                juce.runFor(200);
                JucePluginEditorHost host(resolverFor(plugin.get()));
                host.setDisplayProvider(virtualDisplays);
                const std::string mode = std::string(owned ? " con dueño" : " sin dueño") + ", " + keeper.name;
                phase("abrir " + who + mode,
                      [&]
                      {
                          host.open(PluginId{1}, hole(), owned ? ownedBy(app.hwnd()) : EditorFocus{false, 0});
                          juce.runFor(kEditorFitWatchMs + 300); // con la vigilancia de WS-126 (puede recrear)
                          std::cout << "[fg] editor hwnd 0x" << std::hex
                                    << reinterpret_cast<std::uintptr_t>(host.nativeWindowHandle(PluginId{1}))
                                    << ", app hwnd 0x" << reinterpret_cast<std::uintptr_t>(app.hwnd()) << std::dec
                                    << "; ventanas nuestras visibles:" << ourTopLevelWindows() << std::endl;
                      });
                phase("ocultar " + who + mode, [&] { host.hide(PluginId{1}); });
                phase("mostrar " + who + mode, [&] { host.show(PluginId{1}, EditorFocus{false, 0}); });
                phase("cerrar " + who + mode, [&] { host.close(PluginId{1}); });
                phase("cerrar la app de prueba (" + who + mode + ")", [&] { app.close([&] { juce.runFor(1); }); });
            }
        }
    }
    JucePluginEditorHost::setForegroundKeeper(true, true);
}
#endif
