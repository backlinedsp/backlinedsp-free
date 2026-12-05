// WS-198 (c2, correcciones tras la QA): «Reiniciar el motor» no corta audio que no debe. Otra ventana usando el motor
// (Kept), un motor independiente (nunca se ofrece reiniciar), SHOW (atenuado), cambios sin guardar que no se pueden
// guardar (no procede), doble toque (un solo reinicio), destruir la shell en cada fase del reinicio (sin congelarse ni
// tocar objetos destruidos). Shell sobre MockEngine, sin ventana: los pasos del reinicio son falsos (sólo cuentan).
// Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "AlertsProbe.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;

#ifndef BACKLINEDSP_RACK_FIXTURE
#define BACKLINEDSP_RACK_FIXTURE ""
#endif

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
    JuceFixture()
    {
        FontRegistry::instance().ensureLoaded();
    }
};

struct Rig
{
    Rig()
    {
        std::string error;
        REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine,
                                     error));
        AppShellOptions o;
        o.animate = false;
        o.autoRefresh = false;
        shell = std::make_unique<AppShell>(*engine, o);
        shell->setSize(1366, 768);
        shell->setInputsProvider([this] { return ShellInputs{link, true, {}}; });
        shell->engineClockText = [](std::int64_t) { return std::string("19:53"); };
        versions("0.10.0-beta.20", "0.10.0-beta.21");
        refresh();
    }
    void refresh()
    {
        now += 100;
        shell->refresh(now);
    }
    void versions(const std::string& engineVersion, const std::string& appVersion)
    {
        SettingsInfo info;
        info.appVersion = appVersion;
        info.engineVersion = engineVersion;
        shell->setSettingsInfo(info);
    }
    /// La lista de avisos (WS-253 a): sin franja flotante, V4 es una fila de la lista con su botón de acción.
    alertsprobe::AlertsProbe alerts()
    {
        return alertsprobe::AlertsProbe(*shell);
    }
    /// El texto de V4 («engine.version»): el aviso del motor con otra versión, su confirmación o su estado de reinicio.
    std::string text(const std::string& key = "engine.version")
    {
        return alerts().textOf(key);
    }
    /// Pulsa el botón de acción de V4 dos veces (pide y confirma).
    void confirmRestart()
    {
        alerts().actionOf("engine.version")->onClick();
        alerts().actionOf("engine.version")->onClick();
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<AppShell> shell;
    ConnectionStatus link = ConnectionStatus::Connected;
    juce::uint32 now = 1000;
};

/// Los pasos del reinicio, falsos: sólo cuentan y se pueden retener.
struct FakeRestart
{
    std::atomic<bool> release{true};
    std::atomic<int> shutdownReply{static_cast<int>(ShutdownReply::Stopped)};
    std::atomic<bool> lockHeld{false};
    std::atomic<bool> launchOk{true};
    std::atomic<int> launches{0};
    std::atomic<int> shutdowns{0};
    std::atomic<int> prepares{0};
    std::atomic<int> aborts{0};

    RestartSteps steps()
    {
        RestartSteps s;
        s.prepare = [this] { ++prepares; };
        s.abort = [this] { ++aborts; };
        s.requestShutdown = [this]
        {
            ++shutdowns;
            while (!release)
                std::this_thread::sleep_for(1ms);
            return static_cast<ShutdownReply>(shutdownReply.load());
        };
        s.lockHeld = [this] { return lockHeld.load(); };
        s.launch = [this](std::string& error)
        {
            ++launches;
            if (!launchOk)
                error = "no hay ejecutable";
            return launchOk.load();
        };
        return s;
    }
};

const std::string kV4 = "El motor en marcha es la 0.10.0-beta.20 y esta aplicación la 0.10.0-beta.21.";

/// Espera (refrescando) a que la prueba de `done` se cumpla.
template <typename Pred> bool pump(Rig& rig, Pred done, int rounds = 200)
{
    for (int i = 0; i < rounds && !done(); ++i)
    {
        rig.refresh();
        std::this_thread::sleep_for(3ms);
    }
    return done();
}
} // namespace

// ---- 1. otra ventana usa el motor
// ------------------------------------------------------------------------------------------

TEST_CASE_METHOD(
    JuceFixture,
    "ws198c2r widget: if another window uses the engine nothing restarts, it says so and V4 stays available",
    "[ws198c2r][widgets][restart]")
{
    Rig rig;
    FakeRestart fake;
    fake.shutdownReply = static_cast<int>(ShutdownReply::Kept); // el motor contesta que otra ventana lo usa
    rig.shell->makeRestartSteps = [&] { return fake.steps(); };
    rig.refresh();
    REQUIRE(rig.alerts().actionOf("engine.version") != nullptr);
    rig.confirmRestart();
    REQUIRE(pump(rig, [&] { return rig.shell->noticeVisible(); }));
    CHECK(rig.shell->noticeText() == "Otra ventana está usando este motor. Ciérrala y vuelve a intentarlo.");
    CHECK(fake.launches == 0); // no se lanza nada
    CHECK(fake.aborts == 1);   // la ventana vuelve a conectar
    CHECK(fake.prepares == 1);
    rig.refresh();
    REQUIRE(rig.alerts().count() == 1);
    CHECK(rig.text() == kV4); // V4 sigue disponible
    REQUIRE(rig.alerts().actionOf("engine.version") != nullptr);
    CHECK(rig.alerts().actionOf("engine.version")->text() == "Reiniciar el motor");
}

// ---- 2. motor independiente
// ------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws198c2r widget: an independent engine is never offered a restart; V4 ends with where to restart it",
                 "[ws198c2r][widgets][restart]")
{
    Rig rig;
    rig.shell->setEngineAdopted(true);
    rig.engine->setEngineLifecycle({"headless", std::nullopt});
    FakeRestart fake;
    rig.shell->makeRestartSteps = [&] { return fake.steps(); };
    rig.refresh();
    REQUIRE(rig.alerts().count() == 2); // V4 y V2 conviven en la lista (ya no hay «uno a la vez»)
    CHECK(rig.alerts().has("engine.version"));
    CHECK(rig.text() == kV4 + " Reinícialo desde donde lo lanzaste.");
    CHECK(rig.alerts().actionOf("engine.version") == nullptr); // sin botón
    CHECK(rig.alerts().has("ui.adopted"));                     // V2 (motor independiente) está en la lista
    CHECK(rig.shell->noticeCenter().size() == 2);
    // Aunque algo intente reiniciar, no pasa nada.
    for (int i = 0; i < 5; ++i)
        rig.refresh();
    CHECK(fake.shutdowns == 0);
    CHECK(fake.prepares == 0);
    // Un motor adoptado con rol `engine` (de la aplicación) sí se puede reiniciar.
    Rig mine;
    mine.shell->setEngineAdopted(true);
    mine.engine->setEngineLifecycle({"engine", std::nullopt});
    mine.refresh();
    REQUIRE(mine.alerts().actionOf("engine.version") != nullptr);
    CHECK(mine.alerts().actionOf("engine.version")->text() == "Reiniciar el motor");
    // Un motor anterior a WS-198 (sin rol) adoptado es ajeno.
    Rig old;
    old.shell->setEngineAdopted(true);
    old.engine->setEngineLifecycle({"", std::nullopt});
    old.refresh();
    CHECK(old.alerts().actionOf("engine.version") == nullptr);
}

// ---- 3. SHOW
// -------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws198c2r widget: with SHOW on, restarting the engine is dimmed with its reason and does nothing",
                 "[ws198c2r][widgets][restart]")
{
    Rig rig;
    FakeRestart fake;
    rig.shell->makeRestartSteps = [&] { return fake.steps(); };
    REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok);
    rig.refresh();
    REQUIRE(rig.alerts().count() == 1);
    CHECK(rig.text() == kV4 + " Sal de SHOW para reiniciar el motor.");
    auto* button = rig.alerts().actionOf("engine.version");
    REQUIRE(button != nullptr);
    CHECK(button->text() == "Reiniciar el motor");
    CHECK_FALSE(button->isEnabled()); // atenuado
    button->onClick();                // aunque se le llame, no pide confirmación
    CHECK(rig.text() == kV4 + " Sal de SHOW para reiniciar el motor.");
    CHECK(fake.shutdowns == 0);
    // Al salir de SHOW vuelve a su texto y se puede pulsar.
    REQUIRE(rig.engine->setShowMode(false) == CommandResult::Ok);
    rig.refresh();
    CHECK(rig.text() == kV4);
    REQUIRE(rig.alerts().actionOf("engine.version") != nullptr);
    CHECK(rig.alerts().actionOf("engine.version")->isEnabled());
    // SHOW entre los dos toques: no se reinicia.
    rig.alerts().actionOf("engine.version")->onClick();
    CHECK(rig.text() == "Reiniciar el motor corta el audio unos segundos.");
    REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok);
    rig.refresh();
    // Con SHOW en medio, «Confirmar reinicio» se atenúa con el motivo (el toque no hace nada).
    CHECK(rig.text() == "Reiniciar el motor corta el audio unos segundos. Sal de SHOW para reiniciar el motor.");
    REQUIRE(rig.alerts().actionOf("engine.version") != nullptr);
    CHECK_FALSE(rig.alerts().actionOf("engine.version")->isEnabled());
    rig.alerts().actionOf("engine.version")->onClick();
    CHECK(fake.shutdowns == 0);
    CHECK(fake.prepares == 0);
}

// ---- 4. nunca perder cambios
// ---------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws198c2r widget: unsaved changes that cannot be saved block the restart (no name, newer version)",
                 "[ws198c2r][widgets][restart]")
{
    struct Case
    {
        const char* name;
        std::string path;
        bool readOnly;
    };
    for (const auto& c : {Case{"sin nombre", "", false}, Case{"de una version mas nueva", "C:/Shows/bar.wstage", true},
                          Case{"sin nombre y de solo lectura", "", true}})
    {
        Rig rig;
        FakeRestart fake;
        rig.shell->makeRestartSteps = [&] { return fake.steps(); };
        rig.engine->setSessionInfo(true, c.path, c.readOnly);
        rig.refresh();
        INFO(c.name);
        rig.alerts().actionOf("engine.version")->onClick(); // el primer toque ya no pide confirmación
        REQUIRE(rig.shell->noticeVisible());
        CHECK(rig.shell->noticeText() == "Hay cambios sin guardar que no se pueden guardar aquí. Guarda la sesión con "
                                         "otro nombre y vuelve a intentarlo.");
        CHECK(rig.text() == kV4);
        CHECK(fake.shutdowns == 0);
        CHECK(fake.prepares == 0);
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws198c2r widget: unsaved changes that can be saved restart; a failed save aborts and says so",
                 "[ws198c2r][widgets][restart]")
{
    {
        // Se puede guardar (con ruta y no es de sólo lectura): el reinicio sigue y el cierre del motor la guarda.
        Rig rig;
        FakeRestart fake;
        rig.shell->makeRestartSteps = [&] { return fake.steps(); };
        rig.engine->setSessionInfo(true, "C:/Shows/bar.wstage", false);
        rig.refresh();
        rig.confirmRestart();
        CHECK(rig.text() == "Reiniciando el motor…");
        REQUIRE(pump(rig, [&] { return fake.launches == 1; }));
        CHECK(fake.shutdowns == 1);
    }
    {
        // El guardado falla: el motor contesta error, no se para, no se lanza nada y se dice por qué.
        Rig rig;
        FakeRestart fake;
        fake.shutdownReply = static_cast<int>(ShutdownReply::Failed);
        rig.shell->makeRestartSteps = [&] { return fake.steps(); };
        rig.engine->setSessionInfo(true, "C:/Shows/bar.wstage", false);
        rig.refresh();
        rig.confirmRestart();
        REQUIRE(pump(rig, [&] { return rig.shell->noticeVisible(); }));
        CHECK(rig.shell->noticeText() == "Hay cambios sin guardar que no se pueden guardar aquí. Guarda la sesión con "
                                         "otro nombre y vuelve a intentarlo.");
        CHECK(fake.launches == 0);
        CHECK(fake.aborts == 1);
        rig.refresh();
        CHECK(rig.text() == kV4);
    }
    {
        // Sin cambios y el motor rechaza el cierre: el aviso de siempre.
        Rig rig;
        FakeRestart fake;
        fake.shutdownReply = static_cast<int>(ShutdownReply::Failed);
        rig.shell->makeRestartSteps = [&] { return fake.steps(); };
        rig.engine->setSessionInfo(false, "C:/Shows/bar.wstage", false);
        rig.refresh();
        rig.confirmRestart();
        REQUIRE(pump(rig, [&] { return rig.shell->noticeVisible(); }));
        CHECK(rig.shell->noticeText().contains("No se pudo reiniciar el motor"));
    }
}

// ---- 5. doble toque
// ------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws198c2r widget: a double tap on Confirm starts one restart only",
                 "[ws198c2r][widgets][restart]")
{
    Rig rig;
    FakeRestart fake;
    fake.release = false;
    rig.shell->makeRestartSteps = [&] { return fake.steps(); };
    rig.refresh();
    rig.alerts().actionOf("engine.version")->onClick(); // pide
    auto* confirm = rig.alerts().actionOf("engine.version");
    REQUIRE(confirm != nullptr);
    CHECK(confirm->text() == "Confirmar reinicio");
    confirm->onClick(); // confirma...
    confirm->onClick(); // ...y un segundo toque encima (mismo botón, antes de que se redibuje)
    confirm->onClick();
    REQUIRE(pump(rig, [&] { return fake.shutdowns >= 1; }));
    for (int i = 0; i < 10; ++i)
    {
        rig.refresh();
        std::this_thread::sleep_for(3ms);
    }
    CHECK(fake.shutdowns == 1);
    CHECK(fake.prepares == 1);
    fake.release = true;
    pump(rig, [&] { return fake.launches == 1; });
    CHECK(fake.launches == 1);
}

// ---- 6. cerrar la aplicación durante el reinicio
// -------------------------------------------------------------------------------

TEST_CASE_METHOD(
    JuceFixture,
    "ws198c2r widget: closing the window in every phase of the restart neither freezes nor touches destroyed objects",
    "[ws198c2r][widgets][restart]")
{
    for (const int phase : {0, 1, 2})
    {
        FakeRestart fake; // vive más que la shell: el hilo del cierre puede seguir un momento tras destruirla
        auto rig = std::make_unique<Rig>();
        rig->shell->makeRestartSteps = [&fake] { return fake.steps(); };
        rig->refresh();
        if (phase == 0)
            fake.release = false; // el cierre del motor no contesta
        if (phase == 1)
            fake.lockHeld = true; // contestó, pero el motor no suelta su lock
        rig->confirmRestart();
        REQUIRE(pump(*rig, [&] { return fake.shutdowns >= 1; }));
        if (phase >= 1)
            for (int i = 0; i < 10; ++i)
                rig->refresh();
        if (phase == 2)
        {
            // Lanzado el nuevo: se espera a que la ventana lo vea.
            REQUIRE(pump(*rig, [&] { return fake.launches == 1; }));
        }
        INFO("fase " << phase);
        const auto begin = std::chrono::steady_clock::now();
        rig.reset(); // cerrar la aplicación
        const auto ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count();
        CHECK(ms < 500);     // no espera al hilo del cierre
        fake.release = true; // el hilo suelto termina solo y sólo toca su propio estado
        std::this_thread::sleep_for(50ms);
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws198c2r widget: the instant of Reconnecting during a restart attempt neither fires V1/V2 nor erases "
                 "the visible notice",
                 "[ws198c2r][widgets][restart]")
{
    Rig rig;
    rig.shell->setEngineAdopted(true); // la ventana relanzada adopta el motor
    UiLossInfo loss;
    loss.id = 1;
    loss.wallTimeMs = 1'700'000'000'000;
    loss.cause = "crash";
    loss.relaunches = 1;
    rig.engine->setEngineLifecycle({"engine", loss});
    rig.refresh();
    REQUIRE(rig.alerts().count() == 2);
    const auto first = rig.text("ui.loss");
    CHECK(first.find("La interfaz se cerró") == 0); // V1 y V4 conviven (sin V2)
    CHECK(rig.alerts().has("engine.version"));
    CHECK(rig.shell->noticeCenter().size() == 2);

    // La ventana se desconecta y vuelve a conectar (lo que pasa un instante al intentar el reinicio).
    for (int flap = 0; flap < 3; ++flap)
    {
        rig.link = ConnectionStatus::Reconnecting;
        for (int i = 0; i < 3; ++i)
            rig.refresh();
        REQUIRE(rig.alerts().count() == 2); // los avisos no se borran
        CHECK(rig.text("ui.loss") == first);
        rig.link = ConnectionStatus::Connected;
        for (int i = 0; i < 3; ++i)
            rig.refresh();
        CHECK(rig.alerts().count() == 2);
        CHECK(rig.text("ui.loss") == first);
        CHECK(rig.shell->noticeCenter().size() == 2); // ni V1 repetido ni V2 nuevo
    }
    // Sin «✕» (WS-253 a) V1 se queda en la lista: tras otra desconexión no se repite ni sale V2.
    rig.link = ConnectionStatus::Reconnecting;
    rig.refresh();
    rig.link = ConnectionStatus::Connected;
    rig.refresh();
    CHECK(rig.shell->noticeCenter().size() == 2);
    CHECK(rig.shell->noticeCenter().find("ui.loss") != nullptr);
    CHECK(rig.shell->noticeCenter().find("ui.adopted") == nullptr);
    CHECK(rig.alerts().state().look != AlertsLook::Red); // ninguno de los dos afecta al sonido
}

// ---- segunda pasada de la QA (WS-198 c2, menores 1 a 4)
// ----------------------------------------------------------------

namespace
{
const std::string kConfirmText = "Reiniciar el motor corta el audio unos segundos.";
const std::string kShowText = "Sal de SHOW para reiniciar el motor.";
const std::string kNotBackText = "El motor no ha vuelto a arrancar. Cierra BacklineDSP y ábrelo de nuevo.";
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws198c2r widget: SHOW turned on during the confirmation dims Confirm with the same reason and does "
                 "not restart",
                 "[ws198c2r][widgets][restart]")
{
    Rig rig;
    FakeRestart fake;
    rig.shell->makeRestartSteps = [&] { return fake.steps(); };
    rig.refresh();
    rig.alerts().actionOf("engine.version")->onClick(); // pide la confirmación
    REQUIRE(rig.text() == kConfirmText);
    REQUIRE(rig.alerts().actionOf("engine.version")->text() == "Confirmar reinicio");
    CHECK(rig.alerts().actionOf("engine.version")->isEnabled());

    REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok); // SHOW en medio de los 10 s
    rig.refresh();
    CHECK(rig.text() == kConfirmText + " " + kShowText);
    auto* confirm = rig.alerts().actionOf("engine.version");
    REQUIRE(confirm != nullptr);
    CHECK(confirm->text() == "Confirmar reinicio");
    CHECK_FALSE(confirm->isEnabled()); // atenuado
    confirm->onClick();                // aunque se le llame, no reinicia
    rig.refresh();
    CHECK(fake.shutdowns == 0);
    CHECK(fake.prepares == 0);
    CHECK(rig.text() == kConfirmText + " " + kShowText);

    // Al salir de SHOW se puede confirmar de nuevo (sigue dentro de sus 10 s).
    REQUIRE(rig.engine->setShowMode(false) == CommandResult::Ok);
    rig.refresh();
    CHECK(rig.text() == kConfirmText);
    REQUIRE(rig.alerts().actionOf("engine.version") != nullptr);
    CHECK(rig.alerts().actionOf("engine.version")->isEnabled());
    rig.alerts().actionOf("engine.version")->onClick();
    REQUIRE(pump(rig, [&] { return fake.shutdowns == 1; }));
    CHECK(fake.shutdowns == 1);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws198c2r widget: if the launch fails the window reconnects and says the engine did not come back",
                 "[ws198c2r][widgets][restart]")
{
    Rig rig;
    FakeRestart fake;
    fake.launchOk = false;
    rig.shell->makeRestartSteps = [&] { return fake.steps(); };
    rig.refresh();
    rig.confirmRestart();
    REQUIRE(pump(rig,
                 [&]
                 {
                     const auto* n = rig.shell->noticeCenter().find("engine.version");
                     return n != nullptr && n->text == kNotBackText;
                 }));
    CHECK(fake.launches == 1);
    CHECK(fake.aborts == 1); // `abort` = la ventana vuelve a conectar (con el retroceso de siempre)
    // Es persistente y sin botón de reiniciar (no hay motor al que pedírselo).
    for (int i = 0; i < 20; ++i)
        rig.refresh();
    REQUIRE(rig.shell->noticeCenter().find("engine.version") != nullptr);
    CHECK(rig.shell->noticeCenter().find("engine.version")->text == kNotBackText);
    CHECK(rig.shell->noticeCenter().find("engine.version")->action.empty());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws198c2r widget: an engine that answers late after no-answer makes the notice say the real state",
                 "[ws198c2r][widgets][restart]")
{
    {
        // Contesta tarde que SE PARÓ: el aviso pasa a «no ha vuelto a arrancar».
        Rig rig;
        FakeRestart fake;
        fake.release = false;
        rig.shell->restartOptions.waitLock = 300ms;
        rig.shell->makeRestartSteps = [&] { return fake.steps(); };
        rig.refresh();
        rig.confirmRestart();
        REQUIRE(pump(rig, [&] { return rig.shell->noticeVisible(); }));
        CHECK(rig.shell->noticeText().contains("no contestó a tiempo"));
        CHECK(fake.launches == 0);
        fake.shutdownReply = static_cast<int>(ShutdownReply::Stopped);
        fake.release = true; // el motor contesta tarde
        REQUIRE(pump(rig,
                     [&]
                     {
                         const auto* n = rig.shell->noticeCenter().find("engine.version");
                         return n != nullptr && n->text == kNotBackText;
                     }));
        CHECK(rig.shell->noticeCenter().find("engine.version")->action.empty());
    }
    {
        // Contesta tarde que NO se paró (otra ventana, error): nada cambia, V4 sigue.
        Rig rig;
        FakeRestart fake;
        fake.release = false;
        rig.shell->restartOptions.waitLock = 300ms;
        rig.shell->makeRestartSteps = [&] { return fake.steps(); };
        rig.refresh();
        rig.confirmRestart();
        REQUIRE(pump(rig, [&] { return rig.shell->noticeVisible(); }));
        fake.shutdownReply = static_cast<int>(ShutdownReply::Kept);
        fake.release = true;
        for (int i = 0; i < 30; ++i)
        {
            rig.refresh();
            std::this_thread::sleep_for(3ms);
        }
        REQUIRE(rig.shell->noticeCenter().find("engine.version") != nullptr);
        CHECK(rig.shell->noticeCenter().find("engine.version")->text == kV4);
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws198c2r widget: a clean session restarts whatever it is: unnamed, or read-only (newer version)",
                 "[ws198c2r][widgets][restart]")
{
    struct Case
    {
        const char* name;
        std::string path;
        bool readOnly;
    };
    for (const auto& c :
         {Case{"limpia sin nombre", "", false}, Case{"limpia de solo lectura", "C:/Shows/bar.wstage", true},
          Case{"limpia sin nombre y de solo lectura", "", true}})
    {
        Rig rig;
        FakeRestart fake;
        rig.shell->makeRestartSteps = [&] { return fake.steps(); };
        rig.engine->setSessionInfo(false, c.path, c.readOnly); // sin cambios: nada que perder
        rig.refresh();
        INFO(c.name);
        rig.confirmRestart();
        CHECK(rig.text() == "Reiniciando el motor…");
        REQUIRE(pump(rig, [&] { return fake.launches == 1; }));
        CHECK(fake.shutdowns == 1);
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws198c2r widget: Enter and Space work Reiniciar and Confirmar, and do nothing when dimmed",
                 "[ws198c2r][widgets][restart][keys]")
{
    for (const auto key : {juce::KeyPress::returnKey, juce::KeyPress::spaceKey})
    {
        Rig rig;
        FakeRestart fake;
        rig.shell->makeRestartSteps = [&] { return fake.steps(); };
        rig.refresh();
        auto* restartButton = rig.alerts().actionOf("engine.version");
        REQUIRE(restartButton != nullptr);
        CHECK(restartButton->getWantsKeyboardFocus());
        CHECK(restartButton->keyPressed(juce::KeyPress(key)));
        CHECK(rig.text() == kConfirmText); // pidió la confirmación
        auto* confirm = rig.alerts().actionOf("engine.version");
        REQUIRE(confirm != nullptr);
        CHECK(confirm->text() == "Confirmar reinicio");
        CHECK(confirm->keyPressed(juce::KeyPress(key)));
        REQUIRE(pump(rig, [&] { return fake.shutdowns == 1; }));
        CHECK(rig.text() == "Reiniciando el motor…");
    }
    // Atenuado (SHOW): ni Intro ni Espacio hacen nada.
    for (const auto key : {juce::KeyPress::returnKey, juce::KeyPress::spaceKey})
    {
        Rig rig;
        FakeRestart fake;
        rig.shell->makeRestartSteps = [&] { return fake.steps(); };
        REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok);
        rig.refresh();
        auto* button = rig.alerts().actionOf("engine.version");
        REQUIRE(button != nullptr);
        CHECK_FALSE(button->isEnabled());
        button->keyPressed(juce::KeyPress(key));
        rig.refresh();
        CHECK(rig.text() == kV4 + " " + kShowText);
        CHECK(fake.shutdowns == 0);
        CHECK(fake.prepares == 0);
    }
}
