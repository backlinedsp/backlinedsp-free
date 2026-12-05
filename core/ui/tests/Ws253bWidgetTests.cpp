// WS-253 (b): widgets JUCE sin ventana, sobre MockEngine, de la reclasificación de los avisos: los fallos del motor que
// antes no se veían llegan a la lista en rojo mientras siguen vigentes (CA-b4), lo que el usuario acaba de hacer no se
// muestra en ningún sitio (CA-b1), los errores de orden y los rechazos tardíos salen UNA vez en la línea de motivo
// (CA-b2), los sucesos no provocados van a la lista en ámbar (CA-b3) y nada tapa el medidor de la escucha ni descoloca
// la etiqueta «Sale por» (CA-b6). Sin escritorio real, sin dispositivos, sin plugins y sin entrada simulada: los toques
// son las mismas llamadas que hacen los widgets. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "AlertsProbe.h"
#include "backlinedsp/graph/Rack.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/IoView.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/EngineAlertsLogic.h"
#include "backlinedsp/ui/rack/ListenLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/SessionLogic.h"
#include "backlinedsp/ui/rack/WindowLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <typeinfo>
#include <vector>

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

constexpr Density kDensities[] = {Density::Normal, Density::Touch};
constexpr ThemeMode kThemes[] = {ThemeMode::Dark, ThemeMode::Light};

std::unique_ptr<MockEngine> makeEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(
        MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error));
    return engine;
}

struct Rig
{
    explicit Rig(Density density = Density::Normal, ThemeMode theme = ThemeMode::Dark, int width = 1366,
                 int height = 768, bool connected = true)
    {
        engine = makeEngine();
        AppShellOptions o;
        o.animate = false;
        o.autoRefresh = false;
        o.density = density;
        o.theme = theme;
        shell = std::make_unique<AppShell>(*engine, o);
        shell->setSize(width, height);
        shell->engineClockText = [](std::int64_t) { return std::string("19:53"); };
        if (connected)
        {
            connect();
            refresh();
        }
    }
    /// `setInputsProvider` ya refresca: es el PRIMER refresco con el motor conectado y con sesión (el que cuenta la
    /// carga 1).
    void connect()
    {
        shell->setInputsProvider([] { return ShellInputs{ConnectionStatus::Connected, true, {}}; });
    }
    void refresh()
    {
        now += 100;
        shell->refresh(now);
    }
    alertsprobe::AlertsProbe alerts()
    {
        return alertsprobe::AlertsProbe(*shell);
    }
    alertsprobe::RackNotices reasons()
    {
        return alertsprobe::rackNotices(shell->rack());
    }
    /// Un aviso del motor tal como llega de la fuente (`CommandOutcome` de tipo "notice").
    void notice(const std::string& code, const std::string& level, const std::string& message,
                const std::string& reason = {})
    {
        CommandOutcome o;
        o.type = "notice";
        o.result = CommandResult::NoChange;
        o.errorCode = code;
        o.message = message;
        o.level = level;
        o.reason = reason;
        shell->showOutcome(o);
        refresh();
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;
};

struct Failure
{
    const char* code;
    const char* level;
    const char* text;
};

// Los fallos mínimos de CA-b4.
const Failure kFailures[] = {
    {"audio.deviceLost", "warning", "Se perdió el dispositivo de audio: la interfaz USB. El motor lo reintenta."},
    {"audio.deviceFailed", "error", "No se pudo abrir el dispositivo de audio: está en uso."},
    {"plugin.loadFailed", "error", "EQ voz no se pudo cargar: falta un archivo. Suena en seco."},
    {"audio.channelRejected", "error", "El canal ch3 no suena: ancho de 3 canales."},
    {"plugin.notInCatalog", "warning", "Reverb sala no está en el catálogo de plugins de esta máquina. Suena en seco."},
    {"session.pluginMissing", "warning", "Falta EQ voz (VST3); se conservan su estado y sus parámetros"},
    {"audio.deviceMissing", "warning", "El dispositivo de la sesión no existe: se usa el del sistema."},
    {"plugin.stateRejected", "warning", "EQ voz rechazó su estado guardado: arranca con sus valores por defecto"},
    {"plugin.nonFinite", "warning", "EQ voz entrega muestras NaN o infinitas: el motor las silencia"},
};

juce::Rectangle<int> inShell(Rig& rig, juce::Component& c)
{
    return rig.shell->getLocalArea(&c, c.getLocalBounds());
}
} // namespace

// ---- CA-b4: los fallos del motor llegan a la lista, en rojo mientras siguen vigentes ------------------------------

TEST_CASE_METHOD(JuceFixture, "ws253b engine: each failure of the engine reaches the list and lights the indicator red",
                 "[ws253b][engine][widget]")
{
    for (const auto& failure : kFailures)
    {
        INFO(failure.code);
        Rig rig;
        REQUIRE(rig.alerts().state().look == AlertsLook::Off);
        rig.notice(failure.code, failure.level, failure.text);
        REQUIRE(rig.alerts().count() == 1);
        const auto item = rig.alerts().queue().items().at(0);
        CHECK(item.text == failure.text); // el texto del motor, entero
        CHECK(item.affectsSound);
        CHECK(item.active);
        CHECK(rig.alerts().state().look == AlertsLook::Red);
        CHECK_FALSE(rig.shell->alertListOpen()); // nunca se abre sola
        CHECK(rig.reasons().count() == 0);       // y no sale en la línea: no es un error de orden
        CHECK(rig.shell->rack().modeBar().reasonText().isEmpty());
    }
}

TEST_CASE_METHOD(JuceFixture, "ws253b engine: two plugins that fail are two rows, the same one twice stays one",
                 "[ws253b][engine][widget]")
{
    Rig rig;
    rig.notice("plugin.loadFailed", "error", "EQ voz no se pudo cargar. Suena en seco.");
    rig.notice("plugin.loadFailed", "error", "Reverb sala no se pudo cargar. Suena en seco.");
    rig.notice("plugin.loadFailed", "error", "EQ voz no se pudo cargar. Suena en seco.");
    CHECK(rig.alerts().count() == 2);
    rig.notice("audio.deviceLost", "warning", "uno");
    rig.notice("audio.deviceLost", "warning", "dos"); // el dispositivo es uno solo
    CHECK(rig.alerts().count() == 3);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws253b engine: audio.deviceRestored switches the red off and the entry stays in the list",
                 "[ws253b][engine][widget]")
{
    Rig rig;
    rig.notice("audio.deviceLost", "warning", "Se perdió el dispositivo de audio. El motor lo reintenta.");
    rig.notice("audio.deviceFailed", "error", "No se pudo abrir el dispositivo de audio.");
    REQUIRE(rig.alerts().state().look == AlertsLook::Red);
    rig.notice("audio.deviceRestored", "info", "El dispositivo de audio volvió");
    CHECK(rig.alerts().count() == 2); // quedan en el historial, ya no vigentes
    CHECK_FALSE(rig.shell->noticeCenter().hasActiveFailure());
    CHECK(rig.alerts().state().look != AlertsLook::Red); // ámbar: sin ver, o apagado si ya se vieron
    auto alerts = rig.alerts(); // WS-256: en una variable (la sonda temporal moría con su lista antes del bucle)
    const auto queue = alerts.queue();
    REQUIRE(queue.items().size() == 2);
    for (const auto& item : queue.items())
        CHECK_FALSE(item.active);
    // Otro fallo después vuelve a poner el rojo.
    rig.notice("audio.deviceLost", "warning", "Se perdió otra vez.");
    CHECK(rig.alerts().state().look == AlertsLook::Red);
}

TEST_CASE_METHOD(JuceFixture, "ws253b engine: opening the list keeps a failure still in force red",
                 "[ws253b][engine][widget]")
{
    Rig rig;
    rig.notice("plugin.loadFailed", "error", "EQ voz no se pudo cargar. Suena en seco.");
    rig.shell->openAlertList();
    rig.refresh();
    CHECK(rig.alerts().state().look == AlertsLook::Red);
    rig.shell->closeAlertList();
    rig.refresh();
    CHECK(rig.alerts().state().look == AlertsLook::Red); // sigue mientras el fallo siga vigente
}

TEST_CASE_METHOD(JuceFixture, "ws253b engine: the audio running again switches the device failure off by itself",
                 "[ws253b][engine][widget]")
{
    {
        Rig rig;
        rig.notice("audio.deviceLost", "warning", "Se perdió el dispositivo de audio. El motor lo reintenta.");
        // El aviso puede llegar antes que el estado que lo cuenta: con el audio aún «en marcha» no se apaga.
        rig.refresh();
        rig.refresh();
        CHECK(rig.alerts().state().look == AlertsLook::Red);
        rig.engine->injectEngineState(EngineState::DeviceLost);
        rig.refresh();
        CHECK(rig.alerts().state().look == AlertsLook::Red);
        rig.engine->injectEngineState(EngineState::Running); // vuelve sin `audio.deviceRestored`
        rig.refresh();
        CHECK_FALSE(rig.shell->noticeCenter().hasActiveFailure());
        CHECK(rig.alerts().count() == 1);
    }
    {
        // «No se pudo abrir»: el motor sigue en marcha con el dispositivo anterior y `lastError`; con el siguiente
        // `audio.setDevice` que sale bien el error se va y el rojo también.
        Rig rig;
        rig.engine->setIoLastError("el dispositivo está en uso");
        rig.notice("audio.deviceFailed", "error",
                   "No se pudo abrir el dispositivo de audio: está en uso. Sigue sonando el anterior.");
        rig.refresh();
        CHECK(rig.alerts().state().look == AlertsLook::Red);
        rig.engine->setIoLastError("");
        rig.refresh();
        CHECK_FALSE(rig.shell->noticeCenter().hasActiveFailure());
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws253b engine: audio.deviceMissing red is switched off by deviceRestored and by the audio",
                 "[ws253b][engine][widget]")
{
    {
        // C-b4: `audio.deviceRestored` apaga también el rojo de «el dispositivo de la sesión no existe».
        Rig rig;
        rig.notice("audio.deviceMissing", "warning", "El dispositivo de la sesión no existe: se usa el del sistema.");
        REQUIRE(rig.alerts().state().look == AlertsLook::Red);
        rig.notice("audio.deviceRestored", "info", "El dispositivo de audio volvió");
        CHECK_FALSE(rig.shell->noticeCenter().hasActiveFailure());
        CHECK(rig.alerts().has(kKeyDeviceMissing)); // queda en el historial, ya no vigente
        CHECK(rig.alerts().state().look != AlertsLook::Red);
    }
    {
        // ... y el audio que se ve mal y vuelve a «En marcha» sin error, como con `deviceLost`.
        Rig rig;
        rig.notice("audio.deviceMissing", "warning", "El dispositivo de la sesión no existe: se usa el del sistema.");
        rig.engine->injectEngineState(EngineState::DeviceLost);
        rig.refresh();
        CHECK(rig.alerts().state().look == AlertsLook::Red);
        rig.engine->injectEngineState(EngineState::Running);
        rig.refresh();
        CHECK_FALSE(rig.shell->noticeCenter().hasActiveFailure());
        CHECK(rig.alerts().has(kKeyDeviceMissing));
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws253r7 engine: applying another audio device setup switches off the standing device failures",
                 "[ws253b][ws253r7][engine][widget]")
{
    // C-N2: audio.deviceMissing con el audio ya «En marcha» (suena por otro dispositivo) es un fallo vigente legítimo:
    // se queda en rojo hasta `audio.deviceRestored` O hasta que el usuario aplique otra configuración de dispositivo.
    Rig rig;
    rig.notice("audio.deviceMissing", "warning", "El dispositivo de la sesión no existe: se usa el del sistema.");
    rig.refresh(); // el audio ya está en marcha y sin error: no se apaga por el estado
    CHECK(rig.alerts().state().look == AlertsLook::Red);
    // Una orden de dispositivo que el motor RECHAZA no apaga nada.
    CommandOutcome setDevice;
    setDevice.type = "audio.setDevice";
    setDevice.result = CommandResult::Locked;
    rig.shell->showOutcome(setDevice);
    CHECK(rig.alerts().state().look == AlertsLook::Red);
    // Una que sale bien, sí: el aviso queda en la lista pero deja de estar vigente.
    setDevice.result = CommandResult::Ok;
    rig.shell->showOutcome(setDevice);
    CHECK_FALSE(rig.shell->noticeCenter().hasActiveFailure());
    CHECK(rig.alerts().state().look != AlertsLook::Red);
    CHECK(rig.alerts().has(kKeyDeviceMissing));
    // Otras órdenes (la tasa, un solo, …) no lo apagan.
    rig.notice("audio.deviceLost", "warning", "El dispositivo se perdió.");
    CHECK(rig.alerts().state().look == AlertsLook::Red);
    CommandOutcome other;
    other.type = "audio.setSampleRate";
    other.result = CommandResult::Ok;
    rig.shell->showOutcome(other);
    CHECK(rig.alerts().state().look == AlertsLook::Red);
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws253r8 engine: a standing failure that is not a device one stays red after a successful audio.setDevice",
    "[ws253b][ws253r8][engine][widget]")
{
    // R7b-1: `audio.setDevice` Ok apaga sólo los fallos de dispositivo; uno de plugin (que afecta al sonido) sigue
    // vigente.
    Rig rig;
    rig.notice("plugin.loadFailed", "error", "EQ voz no se pudo cargar: falta un archivo. Suena en seco.");
    rig.notice("audio.deviceMissing", "warning", "El dispositivo de la sesión no existe: se usa el del sistema.");
    REQUIRE(rig.alerts().state().look == AlertsLook::Red);
    CommandOutcome setDevice;
    setDevice.type = "audio.setDevice";
    setDevice.result = CommandResult::Ok;
    rig.shell->showOutcome(setDevice);
    const auto* missing = rig.shell->noticeCenter().find(kKeyDeviceMissing);
    REQUIRE(missing != nullptr);
    CHECK_FALSE(missing->active); // el de dispositivo se apagó
    const auto* plugin = rig.shell->noticeCenter().find(
        engineAlertKey("plugin.loadFailed", "EQ voz no se pudo cargar: falta un archivo. Suena en seco."));
    REQUIRE(plugin != nullptr);
    CHECK(plugin->active);
    CHECK(rig.shell->noticeCenter().hasActiveFailure());
    CHECK(rig.alerts().state().look == AlertsLook::Red);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws253b engine: a session change empties the failures of the old session but keeps the "
                 "ones that arrive with the new one",
                 "[ws253b][engine][widget]")
{
    Rig rig;
    rig.notice("plugin.loadFailed", "error", "Viejo no se pudo cargar. Suena en seco.");
    rig.notice("audio.deviceLost", "warning", "El dispositivo se perdió."); // del motor: no es de la sesión
    rig.notice("audio.deviceMissing", "warning", "El dispositivo de la sesión no existe.");
    rig.refresh();
    REQUIRE(rig.alerts().count() == 3);
    std::this_thread::sleep_for(5ms);
    // El aviso de un plugin de la sesión nueva llega ANTES que el estado que cuenta el cambio de sesión.
    CommandOutcome fresh;
    fresh.type = "notice";
    fresh.result = CommandResult::NoChange;
    fresh.errorCode = "plugin.loadFailed";
    fresh.level = "error";
    fresh.message = "Nuevo no se pudo cargar. Suena en seco.";
    rig.shell->showOutcome(fresh); // sin refrescar entre medias: el estado aún no ha contado el cambio de sesión
    (void)rig.engine->newSession();
    rig.refresh();
    CHECK_FALSE(rig.alerts().has(engineAlertKey("plugin.loadFailed", "Viejo no se pudo cargar. Suena en seco.")));
    CHECK(rig.alerts().has(engineAlertKey("plugin.loadFailed", "Nuevo no se pudo cargar. Suena en seco.")));
    CHECK(rig.alerts().has(kKeyDeviceLost));
    CHECK(rig.alerts().has(kKeyDeviceMissing)); // C2: los fallos vigentes del motor se quedan
    // Otra sesión más: ahora lo «nuevo» ya es viejo y se va; lo del motor se queda.
    std::this_thread::sleep_for(5ms);
    (void)rig.engine->newSession();
    rig.refresh();
    CHECK_FALSE(rig.alerts().has(engineAlertKey("plugin.loadFailed", "Nuevo no se pudo cargar. Suena en seco.")));
    CHECK(rig.alerts().has(kKeyDeviceLost));
}

TEST_CASE_METHOD(JuceFixture,
                 "ws253b engine: the alerts that arrive before the very first refresh with a session are kept",
                 "[ws253b][engine][widget]")
{
    // C-x (QA 2026-11-25), GUARDIA: la QA temía que `lastCenterSyncMs_ = INT64_MAX` hiciera que el primer refresco con
    // sesión (serial 0 -> 1) vaciara también los avisos del motor llegados antes. No se reproduce: ese valor sólo lo ve
    // el refresco del CONSTRUCTOR de `AppShell` (`ShellInputs{}` por defecto = conectado), cuando el centro está
    // necesariamente vacío (aún no existía la ventana que recibe los avisos); a partir de ahí `lastCenterSyncMs_` ya es
    // la hora real del refresco anterior y `clearSession` conserva lo posterior. Se comprobó con un código de
    // depuración temporal (sid, serial y filas del centro en cada refresco) y con 10 ejecuciones. Este test fija lo que
    // importa al usuario: los avisos del arranque (uno de sesión y uno del dispositivo) publicados antes del primer
    // refresco con el motor conectado sobreviven a él y sólo se vacían (los de sesión) al abrir otra sesión.
    Rig rig(Density::Normal, ThemeMode::Dark, 1366, 768, /*connected*/ false);
    rig.shell->showOutcome(
        []
        {
            CommandOutcome o;
            o.type = "notice";
            o.result = CommandResult::NoChange;
            o.errorCode = "plugin.loadFailed";
            o.level = "error";
            o.message = "Arranque no se pudo cargar. Suena en seco.";
            return o;
        }());
    rig.shell->showOutcome(
        []
        {
            CommandOutcome o;
            o.type = "notice";
            o.result = CommandResult::NoChange;
            o.errorCode = "audio.deviceLost";
            o.level = "warning";
            o.message = "Se perdió el dispositivo de audio.";
            return o;
        }());
    rig.connect(); // el primer refresco con el motor conectado (el del constructor no tenía avisos)
    CHECK(rig.alerts().has(engineAlertKey("plugin.loadFailed", "Arranque no se pudo cargar. Suena en seco.")));
    CHECK(rig.alerts().has(kKeyDeviceLost));
    CHECK(rig.alerts().state().look == AlertsLook::Red);
    // Y una sesión posterior sigue vaciando lo de la anterior.
    std::this_thread::sleep_for(5ms);
    (void)rig.engine->newSession();
    rig.refresh();
    CHECK_FALSE(rig.alerts().has(engineAlertKey("plugin.loadFailed", "Arranque no se pudo cargar. Suena en seco.")));
    CHECK(rig.alerts().has(kKeyDeviceLost));
}

// ---- CA-b3: sucesos no provocados y estados: lista, ámbar -----------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws253b events: what the user did not cause goes to the list in amber, not to the line",
                 "[ws253b][events][widget]")
{
    const Failure events[] = {
        {"solo.cleared", "warning", "texto del motor"},
        {"listen.unavailable", "warning", "La escucha no está disponible: el dispositivo no tiene la salida 7."},
        {"plugin.latencyDiffers", "warning", "EQ: la latencia real es de 64 muestras."},
        {"network.lanFailed", "error", "No se pudo abrir la red local."},
        {"channel.listenExpired", "warning", "«Escuchar entrada» de Voz se soltó."},
    };
    for (const auto& event : events)
    {
        INFO(event.code);
        Rig rig;
        rig.notice(event.code, event.level, event.text,
                   std::string(event.code) == "solo.cleared" ? "listenChanged" : "");
        REQUIRE(rig.alerts().count() == 1);
        CHECK_FALSE(rig.alerts().queue().items().at(0).affectsSound);
        CHECK(rig.alerts().state().look == AlertsLook::Amber);
        CHECK(rig.reasons().count() == 0);
        CHECK_FALSE(rig.shell->alertListOpen());
    }
    // Un suceso de una vista (ventana movida, escucha) se reparte igual: lista, ámbar, sin línea.
    Rig rig;
    rig.shell->rack().routeNotice(juce::String::fromUTF8("La ventana de «X» se apartó"), NoticeClass::Event);
    rig.refresh();
    CHECK(rig.alerts().count() == 1);
    CHECK(rig.alerts().state().look == AlertsLook::Amber);
    CHECK(rig.reasons().count() == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws253b events: the cleared solos text names no cause, whatever the engine reason",
                 "[ws253b][events][widget]")
{
    for (const char* reason : {"listenChanged", "", "otra"})
    {
        Rig rig;
        rig.notice("solo.cleared", "warning", "Se han quitado los solos", reason);
        const auto text = rig.alerts().textOf("solo.cleared");
        INFO(reason);
        CHECK_FALSE(text.empty());
        CHECK(text.find("ya no est") == std::string::npos);
        CHECK(text.find("Se han quitado los solos") == 0);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws253b events: the codes left out do not appear anywhere", "[ws253b][events][widget]")
{
    // La fuente ya no los reenvía; si llegaran igual a la lista, el aviso de un código «fuera» no cambia el indicador.
    Rig rig;
    for (const char* code : {"panic.on", "panic.off", "audio.reopening", "audio.loopback", "plugin.slowState"})
    {
        EngineAlertPlan plan = planEngineAlert(code, "info", "x");
        CHECK_FALSE(plan.show);
    }
    CHECK(rig.alerts().count() == 0);
    CHECK(rig.alerts().state().look == AlertsLook::Off);
}

// ---- CA-b1: lo que el usuario acaba de hacer no se muestra ------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws253b confirmations: a normal session of use shows nothing anywhere",
                 "[ws253b][confirm][widget]")
{
    for (const auto density : kDensities)
        for (const auto theme : kThemes)
        {
            Rig rig(density, theme, 1366, 900);
            auto& rack = rig.shell->rack();
            const auto id0 = rig.engine->state().channels[0].id;
            const auto expectNothing = [&](const std::string& what)
            {
                rig.refresh();
                INFO(what);
                CHECK(rig.reasons().count() == 0);
                CHECK(rack.modeBar().reasonText().isEmpty());
                CHECK(rig.alerts().count() == 0);
                CHECK(rig.alerts().state().look == AlertsLook::Off);
                CHECK_FALSE(rig.shell->alertListOpen());
            };
            // mute, fader
            REQUIRE(rack.column(0) != nullptr);
            rack.column(0)->onMute(id0, true);
            expectNothing("mute");
            rack.column(0)->onTrim(id0, -3.0f);
            expectNothing("fader");
            // cue: «Recall: X»
            rack.showMode(Mode::Cues);
            REQUIRE(rack.snapshotsView() != nullptr);
            REQUIRE(rig.engine->state().snapshots.size() > 1);
            rack.snapshotsView()->recallIndex(1);
            expectNothing("cue");
            // patch: asignar y quitar una entrada y una salida («Entrada asignada al canal 1», ...)
            rack.showView(RackView::MainView::Io);
            REQUIRE(rack.ioView() != nullptr);
            rack.ioView()->tapInput(0, 7);
            expectNothing("patch input");
            rack.ioView()->tapInput(0, 7);
            expectNothing("patch input off");
            rack.ioView()->tapOutput(0, 4);
            expectNothing("patch output");
            rack.ioView()->tapOutput(0, 4);
            expectNothing("patch output off");
            // SHOW y PÁNICO activados y desactivados
            rack.topBar().onShowMode(true);
            expectNothing("SHOW on");
            rack.topBar().onShowMode(false);
            expectNothing("SHOW off");
            rack.topBar().onPanic(true);
            expectNothing("panic on");
            rack.topBar().onPanic(false);
            expectNothing("panic off");
            // guardar
            rig.shell->onSaveRequested = [] {};
            rig.shell->runMenuCommand(MenuCommand::SaveSession);
            expectNothing("save");
            // y las confirmaciones SÍ se produjeron (y se descartaron): «Recall», SHOW y PÁNICO.
            std::string all;
            for (const auto& c : rig.reasons().confirmations())
                all += c.text + "\n";
            CHECK(all.find("Recall:") != std::string::npos);
            CHECK(all.find("Entrada asignada al canal 1") != std::string::npos); // patch
            CHECK(all.find("Salida asignada al canal 1") != std::string::npos);
            CHECK(all.find("Modo SHOW") != std::string::npos);
            CHECK(all.find("desactivado") != std::string::npos);
        }
}

TEST_CASE_METHOD(JuceFixture, "ws253b confirmations: SHOW and PANIC from the menu are not shown either",
                 "[ws253b][confirm][widget]")
{
    Rig rig;
    rig.shell->runMenuCommand(MenuCommand::EnableShowMode);
    rig.refresh();
    rig.shell->runMenuCommand(MenuCommand::PanicToggle);
    rig.refresh();
    CHECK(rig.reasons().count() == 0);
    CHECK(rig.shell->rack().modeBar().reasonText().isEmpty());
    CHECK(rig.alerts().count() == 0);
    CHECK(rig.alerts().state().look == AlertsLook::Off);
}

// ---- CA-b2: errores de orden y bloqueos: la línea, uno solo por toque ----------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws253b reason: a late rejection of the engine goes to the line, once",
                 "[ws253b][reason][widget]")
{
    for (const auto result :
         {CommandResult::Locked, CommandResult::LimitReached, CommandResult::Invalid, CommandResult::NotFound})
    {
        Rig rig;
        // El motor dijo Ok al enviar la orden y la rechaza después (la respuesta llega por el listener de resultados).
        CommandOutcome o;
        o.type = "channel.set";
        o.result = result;
        o.message = "motivo del motor";
        rig.shell->showOutcome(o);
        rig.refresh();
        INFO(static_cast<int>(result));
        CHECK(rig.reasons().count() == 1);
        CHECK(rig.reasons().lastShown() == "motivo del motor");
        CHECK(rig.shell->rack().modeBar().reasonText() == "motivo del motor");
        CHECK(rig.alerts().count() == 0); // no es un suceso: la lista no se entera
        // Repetirlo no apila ni parpadea: el mismo motivo es la misma aparición.
        rig.shell->showOutcome(o);
        CHECK(rig.reasons().count() == 1);
    }
    // Una orden que salió bien no dice nada.
    Rig rig;
    CommandOutcome ok;
    ok.type = "channel.set";
    ok.result = CommandResult::Ok;
    rig.shell->showOutcome(ok);
    CHECK(rig.reasons().count() == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws253b reason: touching a locked output in the Chain with SHOW says it once",
                 "[ws253b][reason][widget]")
{
    for (const auto density : kDensities)
    {
        Rig rig(density);
        (void)rig.engine->setShowMode(true);
        rig.refresh();
        auto& rack = rig.shell->rack();
        const auto ch = rig.engine->state().channels[0].id;
        rack.showChain(true, ch);
        REQUIRE(rack.chainView() != nullptr);
        rig.refresh();
        const int before = rig.reasons().count();
        rack.chainView()->tapOutPort(makeNodeId(NodeSpace::ChannelInput, ch.value));
        rig.refresh();
        // UN motivo por toque (antes dos textos distintos: el de la Cadena y «Bloqueado por el modo SHOW»).
        CHECK(rig.reasons().count() == before + 1);
        CHECK(rig.reasons().lastShown().find("SHOW") != std::string::npos);
        CHECK(rig.alerts().count() == 0);
        // Tocar otra vez el mismo bloqueo no apila nada.
        rack.chainView()->tapOutPort(makeNodeId(NodeSpace::ChannelInput, ch.value));
        CHECK(rig.reasons().count() == before + 1);
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws253b reason: a different local rejection right after a reason replaces it instead of being lost",
                 "[ws253b][reason][widget]")
{
    // O-b2 (QA 2026-11-25): antes `RackView::report` descartaba CUALQUIER rechazo local que llegara dentro de los 450
    // ms del realce de un motivo. Sólo el eco del mismo toque (la Cadena con SHOW) debe quedar en un único motivo; un
    // rechazo distinto sustituye al anterior en la línea.
    for (const auto density : kDensities)
    {
        Rig rig(density);
        (void)rig.engine->setShowMode(true);
        rig.refresh();
        auto& rack = rig.shell->rack();
        const auto ch = rig.engine->state().channels[0].id;
        rack.showChain(true, ch);
        REQUIRE(rack.chainView() != nullptr);
        rig.refresh();
        const int before = rig.reasons().count();
        // 1) El mismo toque: la Cadena explica el bloqueo y NO publica además el genérico.
        rack.chainView()->tapOutPort(makeNodeId(NodeSpace::ChannelInput, ch.value));
        CHECK(rig.reasons().count() == before + 1);
        const auto first = rig.reasons().lastShown();
        CHECK(first.find("SHOW") != std::string::npos);
        // 2) Otro rechazo, DISTINTO, dentro de la ventana del realce: sale y sustituye al anterior.
        REQUIRE(rack.chainView()->onResult != nullptr);
        rack.chainView()->onResult(CommandResult::LimitReached, {});
        CHECK(rig.reasons().count() == before + 2);
        const auto second = rig.reasons().lastShown();
        CHECK(second != first);
        CHECK(second.find("mite") != std::string::npos); // «Límite de la edición alcanzado»
        CHECK(rack.modeBar().reasonText().toStdString() == second);
        // 3) El mismo rechazo repetido mientras sigue a la vista no apila una segunda línea.
        rack.chainView()->onResult(CommandResult::LimitReached, {});
        CHECK(rig.reasons().count() == before + 2);
    }
}

// ---- CA-b6: nada tapa el medidor de la escucha; «Sale por» alineada ---------------------------------------------

namespace
{
ListenRequest listenOn(std::vector<int> out)
{
    ListenRequest request;
    request.outputs = std::move(out);
    return request;
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws253b listen: no notice covers the listen meter, with a line, a failure and an event",
                 "[ws253b][listen][widget]")
{
    for (const auto density : kDensities)
        for (const auto theme : kThemes)
        {
            Rig rig(density, theme, 1366, 1500);
            rig.engine->setListenPublished(true);
            REQUIRE(rig.engine->setListen(listenOn({7, 8})) == CommandResult::Ok);
            REQUIRE(rig.engine->setSolo(rig.engine->state().channels[0].id, true) == CommandResult::Ok);
            auto& rack = rig.shell->rack();
            rack.showView(RackView::MainView::Io);
            rig.refresh();
            auto* io = rack.ioView();
            REQUIRE(io != nullptr);
            REQUIRE(io->listenBlockVisible());
            io->scrollLeftTo(std::max(0, io->listenLevelBar().getY() - 300)); // el bloque queda a la vista
            rig.refresh();
            // Todo lo que un aviso puede mostrar a la vez: línea de motivo larga, fallo (rojo) y suceso (ámbar).
            rig.shell->showNotice({NoticeKind::Error, "Hay cambios sin guardar que no se pueden guardar ahora mismo."});
            rig.notice("audio.deviceLost", "warning", "Se perdió el dispositivo de audio. El motor lo reintenta.");
            rig.notice("solo.cleared", "warning", "x", "listenChanged");
            REQUIRE_FALSE(rig.shell->alertListOpen());
            rig.shell->setVisible(true); // sin ventana (no está en el escritorio): sólo para que `getComponentAt` mire
            auto& bar = io->listenLevelBar();
            REQUIRE(bar.isVisible());
            const auto area = inShell(rig, bar);
            REQUIRE_FALSE(area.isEmpty());
            INFO("medidor " << area.toString() << " ventana " << rig.shell->getLocalBounds().toString() << " io "
                            << inShell(rig, *io).toString() << " visible " << bar.isShowing());
            INFO((density == Density::Touch ? "tactil " : "normal ")
                 << (theme == ThemeMode::Dark ? "oscuro" : "claro"));
            // Ninguna pieza del Rack ni de la ventana (salvo el propio medidor y quienes lo contienen) pisa el medidor.
            for (const auto p :
                 {area.getCentre(), area.getTopLeft().translated(2, 2), area.getBottomRight().translated(-2, -2)})
            {
                auto* hit = rig.shell->getComponentAt(p);
                REQUIRE(hit != nullptr);
                CHECK((hit == &bar || bar.isParentOf(hit) || hit->isParentOf(&bar)));
            }
            // La línea de motivo, el indicador y la lista cerrada viven fuera del área del medidor.
            CHECK_FALSE(inShell(rig, rack.modeBar()).intersects(area));
            CHECK_FALSE(rig.shell->noticePanel().isVisible());
            CHECK_FALSE(rack.cutsPanel().isOpen());
            // Con la lista ABIERTA (N8: la tarjeta cubre la parte alta de las tiras): ver el test siguiente, que
            // afirma qué ocurre con el medidor de la escucha.
        }
}

TEST_CASE_METHOD(JuceFixture, "ws253b listen: with the list open the card never reaches the listen meter",
                 "[ws253b][listen][widget]")
{
    // C-b6 (QA 2026-11-25), medido: con el panel abierto (N8) la tarjeta ocupa la parte alta de la ventana (y 76 a 308
    // en Normal y Tactil, a la derecha) y el medidor de la escucha de Canales > Dispositivo queda mucho mas abajo
    // (y >= 1008 en el reparto de la vista): la tarjeta NO lo tapa en ninguna densidad ni altura. Lo que si ocurre:
    // la cortina del panel (55 % del fondo, ver `CortesPanel::paint`) velo todo lo que no sea PANICO, contador, SHOW,
    // ayuda y cue, y recibe el toque: tocar sobre el medidor sólo cierra el panel.
    for (const auto density : kDensities)
        for (const int height : {768, 1500})
        {
            Rig rig(density, ThemeMode::Dark, 1366, height);
            INFO((density == Density::Touch ? "tactil" : "normal") << " alto " << height);
            rig.engine->setListenPublished(true);
            REQUIRE(rig.engine->setListen(listenOn({7, 8})) == CommandResult::Ok);
            REQUIRE(rig.engine->setSolo(rig.engine->state().channels[0].id, true) == CommandResult::Ok);
            auto& rack = rig.shell->rack();
            rack.showView(RackView::MainView::Io);
            rig.refresh();
            auto* io = rack.ioView();
            REQUIRE(io != nullptr);
            REQUIRE(io->listenBlockVisible());
            rig.shell->setVisible(true);
            rig.notice("solo.cleared", "warning", "x", "listenChanged");
            rig.shell->openAlertList();
            rig.refresh();
            REQUIRE(rig.shell->alertListOpen());
            auto& bar = io->listenLevelBar();
            const auto area = inShell(rig, bar);
            REQUIRE_FALSE(area.isEmpty());
            const auto card = rig.shell->getLocalArea(&rack.cutsPanel(), rack.cutsPanel().cardBounds());
            INFO("medidor " << area.toString() << " tarjeta " << card.toString());
            CHECK_FALSE(card.intersects(area)); // la tarjeta no tapa el medidor
            CHECK(card.getBottom() < area.getY());
            if (rig.shell->getLocalBounds().contains(area.getCentre())) // dentro de la ventana: lo recibe la cortina
                CHECK(rig.shell->getComponentAt(area.getCentre()) == &rack.cutsPanel());
        }
}

// ---- O-b4: con el panel abierto, qué toques actúan y cuáles sólo lo cierran ---------------------------------------

namespace
{
juce::MouseEvent mouseAt(juce::Component& c, juce::Point<int> pos)
{
    const auto t = juce::Time::getCurrentTime();
    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pos.toFloat(),
                            juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, t,
                            pos.toFloat(), t, 1, false);
}
} // namespace

TEST_CASE_METHOD(
    JuceFixture,
    "ws253b panel: with the panel open library palette settings and modes only close it, the live controls act",
    "[ws253b][panel][widget]")
{
    // Comportamiento ACTUAL (`RackView.cpp:215-226`), afirmado sin cambiarlo (decisión pendiente): PÁNICO,
    // SHOW, ◀ ▶, el bloque de cue, el indicador/contador de cortes, «?» y el indicador de solos reciben el toque con el
    // panel abierto; biblioteca, paleta, Ajustes y los cinco modos reciben el toque en el velo: el panel se cierra y
    // ese toque no actúa (el widget de debajo no lo ve: `getComponentAt` devuelve el panel).
    for (const auto density : kDensities)
    {
        Rig rig(density, ThemeMode::Dark, 1366, 768);
        INFO((density == Density::Touch ? "tactil" : "normal"));
        auto& rack = rig.shell->rack();
        rig.shell->setVisible(true); // sin ventana de escritorio: sólo para que `getComponentAt` mire
        auto& cuts = rack.cutsPanel();
        std::vector<std::pair<const char*, juce::Component*>> live = {
            {"panico", &rack.topBar().panicButton()},  {"show", &rack.topBar().showSwitch()},
            {"anterior", &rack.topBar().prevButton()}, {"siguiente", &rack.topBar().nextButton()},
            {"cue", &rack.topBar().snapshotBlock()},   {"cortes", &rack.topBar().cutsCounter()},
            {"ayuda", &rack.modeBar().helpButton()},
        };
        std::vector<std::pair<std::string, juce::Component*>> veiled = {
            {"biblioteca", &rack.modeBar().libraryButton()},
            {"paleta", &rack.modeBar().paletteButton()},
            {"ajustes", &rack.modeBar().settingsButton()},
        };
        for (const auto mode : kModes)
            veiled.emplace_back("modo " + std::to_string(static_cast<int>(mode)), &rack.modeBar().modeButton(mode));

        rig.shell->openAlertList();
        rig.refresh();
        REQUIRE(rig.shell->alertListOpen());
        for (const auto& [name, c] : live)
        {
            INFO(name);
            REQUIRE(c->isVisible());
            auto* hit = rig.shell->getComponentAt(inShell(rig, *c).getCentre());
            REQUIRE(hit != nullptr);
            CHECK((hit == c || c->isParentOf(hit))); // el toque llega al control, no al panel
            CHECK_FALSE((hit == &cuts || cuts.isParentOf(hit)));
        }
        for (const auto& [name, c] : veiled)
        {
            INFO(name);
            REQUIRE(c->isVisible());
            rig.shell->openAlertList();
            REQUIRE(rig.shell->alertListOpen());
            const auto mode = rack.modeBar().activeMode();
            // El punto del botón al que llega el velo: el centro, o (en Táctil la tarjeta del panel, que empieza en
            // x 507, cubre la mitad derecha del botón del modo 5; medido en esta ronda) un punto de su parte libre.
            const auto box = inShell(rig, *c);
            juce::Point<int> point = box.getCentre();
            for (const auto candidate : {box.getCentre(), juce::Point<int>(box.getX() + 8, box.getCentreY())})
                if (rig.shell->getComponentAt(candidate) == &cuts)
                {
                    point = candidate;
                    break;
                }
            auto* hit = rig.shell->getComponentAt(point);
            REQUIRE(hit == &cuts); // el velo recibe el toque; el botón no
            cuts.mouseDown(mouseAt(cuts, point));
            CHECK_FALSE(rig.shell->alertListOpen());    // el toque cierra el panel...
            CHECK(rack.modeBar().activeMode() == mode); // ...y no cambia de modo
            CHECK_FALSE(rig.shell->settingsVisible());  // ...ni abre Ajustes
            CHECK_FALSE(rack.pluginsVisible());         // ...ni la biblioteca
            CHECK_FALSE(rig.shell->paletteVisible());   // ...ni la paleta
        }
    }
}

TEST_CASE_METHOD(JuceFixture, "ws253b listen: the Sale por caption is centred on its drop-down, as Punto and Nivel are",
                 "[ws253b][listen][widget]")
{
    for (const auto density : kDensities)
        for (const auto theme : kThemes)
        {
            Rig rig(density, theme, 1366, 1500);
            rig.engine->setListenPublished(true);
            REQUIRE(rig.engine->setListen(listenOn({7, 8})) == CommandResult::Ok);
            rig.shell->rack().showView(RackView::MainView::Io);
            rig.refresh();
            auto* io = rig.shell->rack().ioView();
            REQUIRE(io != nullptr);
            REQUIRE(io->listenBlockVisible());
            INFO((density == Density::Touch ? "tactil " : "normal ")
                 << (theme == ThemeMode::Dark ? "oscuro" : "claro"));
            const auto caption = io->captionArea(juce::String::fromUTF8(listen::outputCaption().c_str()));
            REQUIRE_FALSE(caption.isEmpty());
            const auto select = io->listenSelect().getBounds();
            REQUIRE(io->listenSelect().isVisible());
            // Misma altura y mismo centro: la etiqueta se pinta centrada en su zona, igual que el rótulo del
            // desplegable.
            CHECK(caption.getHeight() == select.getHeight());
            CHECK(caption.getCentreY() == select.getCentreY());
            CHECK(caption.getY() == select.getY());
            // Y las otras dos filas del bloque, con sus controles.
            const auto point = io->captionArea(juce::String::fromUTF8(listen::pointCaption().c_str()));
            const auto pfl = io->listenPointButton(false).getBounds();
            REQUIRE_FALSE(point.isEmpty());
            CHECK(point.getCentreY() == pfl.getCentreY());
            CHECK(point.getHeight() == pfl.getHeight());
            const auto level = io->captionArea(juce::String::fromUTF8(listen::levelCaption().c_str()));
            REQUIRE_FALSE(level.isEmpty());
            CHECK(level.getY() == io->listenLevelBar().getBounds().getY());
        }
}
