// WS-253 (a): widgets JUCE sin ventana, sobre MockEngine, de los avisos menos intrusivos: la LISTA de avisos (indicador
// «Avisos» de la barra superior), sus flujos (Reiniciar el motor, Ver detalles, Canales › Dispositivo), la LÍNEA DE
// MOTIVO de la franja de modos, el reparto de las vistas internas por clase de aviso y la garantía de CA-a4: con la
// lista cerrada ningún componente de aviso solapa la zona de tiras. Sin escritorio real, sin dispositivos, sin plugins
// y sin entrada simulada: los toques son las mismas llamadas que hacen los widgets. Nombres de TEST_CASE sólo ASCII
// (ctest/Windows).

#include "AlertsProbe.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/NoticePanel.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/TypeScale.h"
#include "backlinedsp/ui/rack/BarsLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/NoticeRouting.h"
#include "backlinedsp/ui/rack/WindowLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <type_traits>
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

constexpr Density kDensities[] = {Density::Compact, Density::Normal, Density::Touch};

const char* densityTag(Density d)
{
    return d == Density::Touch ? "tactil" : (d == Density::Compact ? "compacto" : "normal");
}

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
                 int height = 768)
    {
        engine = makeEngine();
        AppShellOptions o;
        o.animate = false;
        o.autoRefresh = false;
        o.density = density;
        o.theme = theme;
        shell = std::make_unique<AppShell>(*engine, o);
        shell->setSize(width, height);
        shell->setInputsProvider([] { return ShellInputs{ConnectionStatus::Connected, true, {}}; });
        shell->engineClockText = [](std::int64_t) { return std::string("19:53"); };
        shell->nowText = [] { return std::string("2026-11-24 19:53"); };
        shell->onOpenFolder = [this](const std::string& folder) { openedFolders.push_back(folder); };
        SettingsInfo info;
        info.appVersion = "0.10.0-beta.27";
        info.engineVersion = "0.10.0-beta.27";
        shell->setSettingsInfo(info);
        refresh();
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
    void versions(const std::string& engineVersion, const std::string& appVersion)
    {
        SettingsInfo info;
        info.appVersion = appVersion;
        info.engineVersion = engineVersion;
        shell->setSettingsInfo(info);
    }
    void loss(std::uint64_t id, bool gaveUp = false)
    {
        UiLossInfo l;
        l.id = id;
        l.wallTimeMs = 1'700'000'000'000;
        l.cause = "crash";
        l.relaunches = 1;
        l.gaveUp = gaveUp;
        engine->setEngineLifecycle({"engine", l});
    }
    void loadNotice(std::uint64_t loadId, const std::string& code, const std::string& message)
    {
        CommandOutcome o;
        o.type = "notice";
        o.result = CommandResult::NoChange;
        o.errorCode = code;
        o.message = message;
        o.loadId = loadId;
        o.level = "warning";
        shell->showOutcome(o);
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<AppShell> shell;
    std::vector<std::string> openedFolders;
    juce::uint32 now = 1000;
};

/// Los pasos del reinicio, falsos: sólo cuentan.
struct FakeRestart
{
    std::atomic<int> shutdowns{0};
    std::atomic<int> launches{0};
    RestartSteps steps()
    {
        RestartSteps s;
        s.requestShutdown = [this]
        {
            ++shutdowns;
            return ShutdownReply::Stopped;
        };
        s.lockHeld = [] { return false; };
        s.launch = [this](std::string&)
        {
            ++launches;
            return true;
        };
        return s;
    }
};

juce::Rectangle<int> inShell(Rig& rig, juce::Component& c)
{
    return rig.shell->getLocalArea(&c, c.getLocalBounds());
}

juce::MouseEvent mouseAt(juce::Component& c, juce::Point<int> pos, bool down = true)
{
    const auto t = juce::Time::getCurrentTime();
    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pos.toFloat(),
                            down ? juce::ModifierKeys::leftButtonModifier : juce::ModifierKeys(), 1.0f, 0.0f, 0.0f,
                            0.0f, 0.0f, &c, &c, t, pos.toFloat(), t, 1, false);
}
} // namespace

// ---- La lista de avisos --------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws253a list: nothing that arrives opens it by itself", "[ws253][ws253a][list]")
{
    Rig rig;
    rig.shell->postAlert("audio.deviceLost", "La interfaz de audio se ha perdido.", {}, true);
    rig.shell->postAlert("x.event", "Algo que no provocaste.");
    rig.shell->showSessionProblem("No se pudo guardar: disco lleno.");
    rig.loadNotice(5, "session.gainOutOfRange", "Voz: ganancia corregida");
    rig.loss(1);
    rig.versions("0.10.0-beta.20", "0.10.0-beta.27");
    CommandOutcome latency;
    latency.type = "notice";
    latency.errorCode = "plugin.latencyDiffers";
    latency.message = "La latencia de EQ cambió.";
    rig.shell->showOutcome(latency);
    rig.shell->showNotice({NoticeKind::Error, "Bloqueado por el modo SHOW."});
    for (int i = 0; i < 60; ++i)
        rig.refresh();
    CHECK(rig.alerts().count() >= 6);
    CHECK_FALSE(rig.shell->alertListOpen()); // nunca se abre sola
    CHECK_FALSE(rig.shell->noticePanel().isOpen());
    CHECK_FALSE(rig.shell->noticePanel().isVisible());
    CHECK(rig.alerts().state().look == AlertsLook::Red); // pero el indicador sí lo dice
}

TEST_CASE_METHOD(JuceFixture, "ws253a list: opening it marks the notices seen and a standing failure stays red",
                 "[ws253][ws253a][list]")
{
    Rig rig;
    rig.shell->postAlert("a.event", "Un suceso.");
    rig.shell->postAlert("audio.deviceLost", "La interfaz de audio se ha perdido.", {}, true);
    CHECK(rig.alerts().state().look == AlertsLook::Red);
    CHECK(rig.alerts().state().count == 2);
    rig.shell->openAlertList();
    // Abrirla marca todo como visto, pero el fallo vigente sigue contando y en rojo.
    CHECK(rig.alerts().state().look == AlertsLook::Red);
    CHECK(rig.alerts().state().count == 1);
    CHECK(rig.shell->noticeCenter().unseenCount() == 0);
    rig.shell->closeAlertList();
    rig.refresh();
    CHECK(rig.alerts().state().look == AlertsLook::Red); // sigue en rojo mientras el fallo siga vigente
    // El fallo se resuelve (la interfaz volvió): queda en la lista, ya visto, y el indicador se apaga.
    rig.shell->resolveAlert("audio.deviceLost");
    CHECK(rig.alerts().has("audio.deviceLost"));
    CHECK(rig.alerts().state().look == AlertsLook::Off);
    // Un fallo que se resuelve SIN haberlo visto deja el indicador en ámbar (hay algo sin ver).
    rig.shell->postAlert("plugin.loadFailed", "No se pudo cargar un plugin.", {}, true);
    rig.shell->resolveAlert("plugin.loadFailed");
    CHECK(rig.alerts().state().look == AlertsLook::Amber);
    rig.shell->openAlertList();
    CHECK(rig.alerts().state().look == AlertsLook::Off);
    // Con la lista abierta, lo que llega ya cuenta como visto y la lista se pone al día sin cerrarse.
    rig.shell->postAlert("late.event", "Algo que llegó con la lista abierta.");
    CHECK(rig.shell->alertListOpen());
    CHECK(rig.alerts().state().look == AlertsLook::Off);
    CHECK(rig.shell->alertsList().rowCount() == 4);
}

TEST_CASE_METHOD(JuceFixture, "ws253a list: a new session empties the session entries and keeps the engine's",
                 "[ws253][ws253a][list]")
{
    Rig rig;
    rig.loss(1); // del motor / la interfaz: no es de la sesión
    rig.shell->postAlert("audio.deviceLost", "La interfaz de audio se ha perdido.", {}, true); // del motor
    rig.shell->showSessionProblem("No se pudo guardar: disco lleno.");                         // de la sesión
    rig.loadNotice(5, "session.gainOutOfRange", "Voz: ganancia corregida"); // resumen de la carga: de la sesión
    rig.refresh();
    REQUIRE(rig.alerts().has("session.problem"));
    REQUIRE(rig.alerts().has("load.summary"));
    REQUIRE(rig.alerts().has("ui.loss"));
    REQUIRE(rig.alerts().has("audio.deviceLost"));

    REQUIRE(rig.engine->newSession() == CommandResult::Ok); // otra sesión: el motor cambia `session.id`
    rig.refresh();
    rig.refresh();
    // Se van los avisos de la sesión...
    CHECK_FALSE(rig.alerts().has("session.problem"));
    CHECK_FALSE(rig.alerts().has("load.summary"));
    // ...y se quedan los que describen al motor y a la interfaz (desviación 4 de la parte a: queda pendiente de
    // decisión).
    CHECK(rig.alerts().has("ui.loss"));
    CHECK(rig.alerts().has("audio.deviceLost"));
    CHECK(rig.alerts().state().look == AlertsLook::Red);
}

TEST_CASE_METHOD(JuceFixture, "ws253a list: the cap keeps 50 entries, drops the oldest and never a standing failure",
                 "[ws253][ws253a][list]")
{
    Rig rig;
    rig.shell->postAlert("audio.deviceLost", "La interfaz de audio se ha perdido.", {},
                         true); // la más antigua y vigente
    for (int i = 0; i < 70; ++i)
        rig.shell->postAlert("n" + std::to_string(i), "Aviso " + std::to_string(i));
    CHECK(rig.alerts().count() == static_cast<int>(NoticeCenter::kMaxEntries));
    CHECK(rig.alerts().count() == 50);
    CHECK(rig.alerts().has("audio.deviceLost")); // el fallo vigente sobrevive aunque sea el más antiguo
    CHECK_FALSE(rig.alerts().has("n0"));         // lo más antiguo se descartó
    CHECK_FALSE(rig.alerts().has("n19"));
    CHECK(rig.alerts().has("n69"));                       // lo más reciente se conserva
    CHECK(rig.alerts().indexOf("audio.deviceLost") == 0); // y va arriba: fallos vigentes primero
    CHECK(rig.alerts().state().look == AlertsLook::Red);
}

TEST_CASE_METHOD(JuceFixture, "ws253a list: Escape and a tap outside close it, a tap inside does not",
                 "[ws253][ws253a][list]")
{
    for (const auto d : kDensities)
    {
        Rig rig(d);
        INFO(densityTag(d));
        rig.shell->postAlert("a", "Un aviso", "Hacer algo");
        auto& cuts = rig.shell->rack().cutsPanel();
        rig.shell->setVisible(true); // sin ventana (no está en el escritorio): sólo para que `getComponentAt` mire
        // Tocar el indicador de la barra superior la abre (con avisos sin ver abre la parte «Avisos») y la cierra.
        auto& indicator = rig.shell->rack().topBar().indicator();
        indicator.onClick();
        REQUIRE(rig.shell->alertListOpen());
        CHECK(cuts.alertsShown());
        indicator.onClick();
        CHECK_FALSE(rig.shell->alertListOpen());
        CHECK_FALSE(cuts.isOpen());
        // Tocar dentro de la tarjeta no la cierra: el toque lo recibe algo de la tarjeta, no el panel.
        rig.shell->openAlertList();
        REQUIRE(rig.shell->alertListOpen());
        const auto card = rig.shell->getLocalArea(&cuts, cuts.cardBounds());
        auto* inside = rig.shell->getComponentAt(card.getCentre());
        REQUIRE(inside != nullptr);
        CHECK(inside != &cuts);
        CHECK(cuts.isParentOf(inside));
        CHECK(rig.shell->alertListOpen());
        // Tocar fuera la cierra (lo de debajo no recibe ese toque).
        const juce::Point<int> outside(rig.shell->getWidth() / 2, rig.shell->getHeight() - 4);
        REQUIRE_FALSE(card.contains(outside));
        auto* target = rig.shell->getComponentAt(outside);
        REQUIRE(target == &cuts);
        cuts.mouseDown(mouseAt(cuts, outside));
        CHECK_FALSE(rig.shell->alertListOpen());
        // Escape la cierra.
        rig.shell->openAlertList();
        REQUIRE(rig.shell->alertListOpen());
        CHECK(cuts.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
        CHECK_FALSE(rig.shell->alertListOpen());
        CHECK_FALSE(cuts.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
        // La lista no desaparece nada de lo que guarda.
        CHECK(rig.alerts().count() == 1);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws253a list: PANIC and SHOW keep receiving the tap with the list open",
                 "[ws253][ws253a][list][panic]")
{
    for (const auto d : kDensities)
        for (const auto theme : {ThemeMode::Dark, ThemeMode::Light})
        {
            Rig rig(d, theme, 1024, 600);
            INFO(densityTag(d) << (theme == ThemeMode::Dark ? " oscuro" : " claro"));
            rig.shell->postAlert("a", "Un aviso", "Hacer algo");
            rig.shell->postAlert("audio.deviceLost", "La interfaz de audio se ha perdido.", {}, true);
            rig.shell->openAlertList();
            REQUIRE(rig.shell->alertListOpen());
            rig.shell->setVisible(true); // sin ventana (no está en el escritorio): sólo para que `getComponentAt` mire
            auto& bar = rig.shell->rack().topBar();
            for (juce::Component* target :
                 {static_cast<juce::Component*>(&bar.panicButton()), static_cast<juce::Component*>(&bar.showSwitch())})
            {
                const auto box = inShell(rig, *target);
                REQUIRE_FALSE(box.isEmpty());
                // La tarjeta no los tapa...
                CHECK_FALSE(
                    rig.shell->getLocalArea(&rig.shell->rack().cutsPanel(), rig.shell->rack().cutsPanel().cardBounds())
                        .intersects(box));
                // ...y un toque en cada punto llega al botón, no al velo de la lista.
                for (const auto p :
                     {box.getCentre(), box.getTopLeft().translated(2, 2), box.getBottomRight().translated(-3, -3)})
                {
                    auto* hit = rig.shell->getComponentAt(p);
                    REQUIRE(hit != nullptr);
                    CHECK((hit == target || target->isParentOf(hit)));
                }
            }
            // La lista sigue abierta (el toque a esos botones no la cierra por sí solo: lo decide el botón).
            CHECK(rig.shell->alertListOpen());
        }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws253a indicator: it never blinks or sounds, it only changes with the state, and says it in words",
                 "[ws253][ws253a][list][indicator]")
{
    // N4: sin parpadeo ni sonido. El indicador no es un temporizador y no tiene animación: sólo cambia con el estado.
    static_assert(!std::is_base_of_v<juce::Timer, CutsCounter>, "el indicador no puede ser un temporizador (parpadeo)");
    static_assert(!std::is_base_of_v<juce::AsyncUpdater, CutsCounter>, "ni una actualización diferida");
    Rig rig;
    auto& indicator = rig.shell->rack().topBar().indicator();
    CHECK(indicator.alerts().look == AlertsLook::Off);
    CHECK(indicator.label().alerts.empty()); // sin avisos se ve el contador de cortes de siempre
    CHECK_FALSE(indicator.label().cuts.empty());
    // El estado nunca va sólo en el color: la palabra, el número y el nombre accesible lo dicen.
    rig.shell->postAlert("a", "Un suceso");
    CHECK(indicator.alerts().look == AlertsLook::Amber);
    CHECK(indicator.label().alerts == "1 aviso");
    const auto amberName = indicator.getTitle();
    CHECK(amberName.contains("1 aviso sin ver"));
    for (int i = 0; i < 20; ++i)
        rig.refresh(); // refrescos sin cambios: ni el texto ni el nombre cambian
    CHECK(indicator.getTitle() == amberName);
    CHECK(indicator.alerts().look == AlertsLook::Amber);
    rig.shell->postAlert("audio.deviceLost", "La interfaz de audio se ha perdido.", {}, true);
    CHECK(indicator.alerts().look == AlertsLook::Red);
    CHECK(indicator.label().alerts == "2 avisos");
    CHECK(indicator.filled()); // rojo: relleno `dangerFill`
    CHECK(indicator.getTitle() != amberName);
    CHECK(indicator.getTitle().containsIgnoreCase("sonido")); // el rojo dice por qué: afecta al sonido
    // Es un botón real: foco de teclado y objetivo tocable.
    CHECK(indicator.getWantsKeyboardFocus());
    CHECK(indicator.getHeight() >= layoutFor(Density::Normal, TextScale::Normal).ctl);
    // Abrir el panel marca los avisos como vistos: la parte de avisos se va y el rojo sigue mientras el fallo siga.
    rig.shell->openAlertList();
    CHECK(indicator.alerts().look == AlertsLook::Red);
    CHECK(indicator.label().alerts == "1 aviso");
}

// ---- Flujos desde la lista -----------------------------------------------------------------------------------------

TEST_CASE_METHOD(
    JuceFixture,
    "ws253a flow: Restart the engine asks first, closing the list or 10 s cancel it, the second touch restarts once",
    "[ws253][ws253a][flow][restart]")
{
    Rig rig;
    FakeRestart fake;
    rig.shell->makeRestartSteps = [&] { return fake.steps(); };
    rig.versions("0.10.0-beta.20", "0.10.0-beta.27");
    rig.refresh();
    const std::string v4 = rig.alerts().textOf("engine.version");
    REQUIRE_FALSE(v4.empty());
    const std::string ask = "Reiniciar el motor corta el audio unos segundos.";

    // 1. Pide confirmación; cerrar la lista la cancela.
    rig.alerts().actionOf("engine.version")->onClick();
    CHECK(rig.alerts().textOf("engine.version") == ask);
    CHECK(rig.alerts().actionOf("engine.version")->text() == "Confirmar reinicio");
    rig.shell->closeAlertList();
    CHECK(rig.alerts().textOf("engine.version") == v4);
    // 2. Pide confirmación; a los 10 s vuelve sola.
    rig.alerts().actionOf("engine.version")->onClick();
    CHECK(rig.alerts().textOf("engine.version") == ask);
    rig.now += 10'500;
    rig.refresh();
    CHECK(rig.alerts().textOf("engine.version") == v4);
    CHECK(fake.shutdowns == 0);
    // 3. Pide y confirma: un solo reinicio.
    rig.alerts().actionOf("engine.version")->onClick();
    rig.alerts().actionOf("engine.version")->onClick();
    for (int i = 0; i < 100 && fake.launches == 0; ++i)
    {
        rig.refresh();
        std::this_thread::sleep_for(5ms);
    }
    CHECK(fake.shutdowns == 1);
    CHECK(fake.launches == 1);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws253a flow: See details opens the load details and closing them leaves the entry in the list",
                 "[ws253][ws253a][flow][details]")
{
    Rig rig;
    rig.loadNotice(5, "session.inputGainClamped", "Voz (+18,0 dB a +12,0 dB)");
    rig.loadNotice(5, "session.danglingReference", "Guitarra: un envio apuntaba a un canal que no existe.");
    rig.refresh();
    REQUIRE(rig.alerts().has("load.summary"));
    auto* details = rig.alerts().actionOf("load.summary");
    REQUIRE(details != nullptr);
    CHECK(details->text() == "Ver detalles");
    CHECK(rig.shell->alertListOpen());
    details->onClick();
    // Es el mismo panel con otro uso: los detalles sustituyen a la lista (no se apilan dos capas).
    CHECK(rig.shell->noticePanel().isOpen());
    CHECK(rig.shell->noticePanel().kind() == NoticePanel::Kind::Details);
    CHECK_FALSE(rig.shell->alertListOpen());
    CHECK(rig.shell->noticePanel().rowCount() == 2);
    rig.shell->noticePanel().doneButton()->onClick();
    CHECK_FALSE(rig.shell->noticePanel().isOpen());
    CHECK(rig.alerts().has("load.summary")); // la entrada se queda en la lista
    CHECK(rig.alerts().state().look == AlertsLook::Off);
}

TEST_CASE_METHOD(JuceFixture, "ws253a flow: Open folder of the report opens only on a real tap and never by itself",
                 "[ws253][ws253a][flow][report]")
{
    Rig rig;
    rig.engine->setDiagnosticsFolder("C:/Users/tecnico/AppData/Local/BacklineDSP/diagnostics");
    CHECK(rig.engine->saveDiagnostics(std::nullopt) == CommandResult::Ok);
    rig.refresh();
    REQUIRE(rig.alerts().has("diagnostics.saved")); // «Informe guardado en…» es la única confirmación que se conserva
    CHECK(rig.alerts().textOf("diagnostics.saved").find("Informe guardado en") == 0);
    CHECK_FALSE(rig.shell->noticeVisible()); // no sale en la línea de motivo
    CHECK(rig.openedFolders.empty());        // nada abre el explorador por sí solo
    auto* open = rig.alerts().actionOf("diagnostics.saved");
    REQUIRE(open != nullptr);
    CHECK(open->text() == "Abrir carpeta");
    CHECK(rig.openedFolders.empty()); // abrir la lista tampoco
    open->onClick();
    REQUIRE(rig.openedFolders.size() == 1);
    CHECK(rig.openedFolders[0] == rig.shell->reportFolder());
    rig.refresh();
    CHECK(rig.openedFolders.size() == 1);                  // refrescar no vuelve a abrir
    CHECK(rig.engine->diagnosticsSaveCalls().size() == 1); // ni a guardar
    CHECK(rig.alerts().count() == 1);                      // ni a duplicar la entrada
}

// ---- La línea de motivo --------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws253a reason: it is one line, the same reason does not stack or blink, another replaces it",
                 "[ws253][ws253a][reason]")
{
    for (const auto d : kDensities)
    {
        auto engine = makeEngine();
        RackView rack(*engine, {d, ThemeMode::Dark, false});
        rack.setSize(1366, 768);
        INFO(densityTag(d));
        auto& bar = rack.modeBar();
        CHECK_FALSE(rack.reasonLine().active());
        rack.showReason("Bloqueado por modo show");
        REQUIRE(rack.reasonLine().active());
        const auto area = bar.reasonArea();
        REQUIRE_FALSE(area.isEmpty());
        CHECK(area.getHeight() == layoutFor(d, TextScale::Normal).ctl); // una sola línea: el alto de un control
        CHECK(bar.getLocalBounds().contains(area));
        // El mismo motivo, repetido: no se apila ni se mueve ni cuenta como otro (no parpadea).
        for (int i = 0; i < 5; ++i)
            rack.showReason("Bloqueado por modo show");
        CHECK(bar.reasonArea() == area);
        CHECK(rack.reasonLine().appearances() == 1);
        CHECK(alertsprobe::rackNotices(rack).count() == 1);
        CHECK(bar.reasonText() == "Bloqueado por modo show");
        // Otro motivo SUSTITUYE al anterior en el mismo sitio: nunca dos líneas.
        rack.showReason("Esa conexion crearia un ciclo");
        CHECK(bar.reasonText() == "Esa conexion crearia un ciclo");
        CHECK(bar.reasonArea().getY() == area.getY());
        CHECK(bar.reasonArea().getHeight() == area.getHeight());
        CHECK(rack.reasonLine().appearances() == 2);
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws253a reason: it lasts 5 seconds and clears itself, and a new one starts its own 5 seconds",
                 "[ws253][ws253a][reason]")
{
    auto engine = makeEngine();
    RackView rack(*engine, {Density::Normal, ThemeMode::Dark, false});
    rack.setSize(1366, 768);
    const auto before = static_cast<std::int64_t>(juce::Time::getMillisecondCounter());
    rack.showReason("Bloqueado por modo show");
    const auto after = static_cast<std::int64_t>(juce::Time::getMillisecondCounter());
    REQUIRE(rack.reasonLine().active());
    CHECK(ReasonLine::kShowMs == 5000);
    rack.tickReason(before + 4000);
    CHECK(rack.reasonLine().active()); // a los 4 s sigue
    CHECK(rack.modeBar().reasonText() == "Bloqueado por modo show");
    rack.tickReason(after + 5001);
    CHECK_FALSE(rack.reasonLine().active()); // pasados los 5 s se borra sola
    CHECK(rack.modeBar().reasonText().isEmpty());
    CHECK(rack.modeBar().reasonArea().isEmpty()); // y la franja recupera su sitio (contador y latencia)
    // Un motivo nuevo vuelve a salir y vuelve a durar 5 s desde que sale.
    rack.showReason("Bloqueado por modo show");
    CHECK(rack.reasonLine().active());
    CHECK(rack.reasonLine().appearances() == 2);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws253a reason: a long reason stays on one line cut with an ellipsis and its whole text is accessible",
                 "[ws253][ws253a][reason]")
{
    for (const auto d : kDensities)
    {
        auto engine = makeEngine();
        RackView rack(*engine, {d, ThemeMode::Dark, false});
        rack.setSize(1024, 600); // el ancho mínimo: el hueco es el más estrecho
        INFO(densityTag(d));
        std::string text;
        while (text.size() < 700)
            text += "No se puede quitar este cable porque el modo SHOW tiene el routing bloqueado. ";
        const auto full = juce::String::fromUTF8(text.c_str());
        rack.showReason(full);
        auto& bar = rack.modeBar();
        REQUIRE(rack.reasonLine().active());
        const auto area = bar.reasonArea();
        REQUIRE_FALSE(area.isEmpty());
        // El texto no cabe en el hueco: se pinta en UNA línea y JUCE lo corta con «…» (drawText con puntos
        // suspensivos).
        const auto font = FontRegistry::instance().font(TypeRole::Body, d, TextScale::Normal);
        CHECK(juce::GlyphArrangement::getStringWidthInt(font, full) > area.getWidth());
        CHECK(area.getHeight() <= bar.getHeight());
        // El texto ENTERO queda accesible: nombre de la franja y estado del modelo.
        CHECK(bar.getTitle().contains(full));
        CHECK(bar.reasonText() == full);
        CHECK(rack.reasonLine().text() == text);
        // Nada se solapa en la franja mientras dura.
        for (const auto& part : bar.visibleParts())
            if (part != area)
                CHECK_FALSE(part.intersects(area));
    }
}

TEST_CASE_METHOD(JuceFixture, "ws253a reason: the touched control is marked a moment and the mark never takes touches",
                 "[ws253][ws253a][reason]")
{
    auto engine = makeEngine();
    RackView rack(*engine, {Density::Normal, ThemeMode::Dark, false});
    rack.setSize(1366, 768);
    auto* column = rack.column(0);
    REQUIRE(column != nullptr);
    CHECK_FALSE(rack.flashVisible());
    rack.notePressed(&column->muteToggle());
    rack.showReason("Bloqueado por modo show");
    REQUIRE(rack.flashVisible());
    CHECK(
        rack.flashBounds().intersects(rack.getLocalArea(&column->muteToggle(), column->muteToggle().getLocalBounds())));
    // No es un aviso con caja: no recoge toques.
    for (auto* child : rack.getChildren())
        if (child->isVisible() && child->getBounds() == rack.flashBounds())
            CHECK_FALSE(child->hitTest(child->getWidth() / 2, child->getHeight() / 2));
    // Se apaga solo a los pocos instantes.
    rack.tickReason(static_cast<std::int64_t>(juce::Time::getMillisecondCounter()) + ReasonLine::kFlashMs + 5);
    CHECK_FALSE(rack.flashVisible());
}

// ---- Las vistas internas dan clase a cada texto (regresión temporal 8 de la ronda anterior) -------------------------

TEST_CASE_METHOD(JuceFixture, "ws253a classes: a view text is routed by its class (confirmation, error, hint, event)",
                 "[ws253][ws253a][classes]")
{
    Rig rig;
    auto& rack = rig.shell->rack();
    rack.routeNotice("Canal en mute", NoticeClass::Confirmation);
    CHECK(rig.reasons().count() == 0); // la confirmación no se muestra
    CHECK(rig.reasons().lastConfirmed() == "Canal en mute");
    CHECK_FALSE(rack.reasonLine().active());

    rack.routeNotice("Bloqueado por modo show", NoticeClass::CommandError);
    CHECK(rack.reasonLine().active());
    CHECK(rack.reasonLine().kind() == ReasonKind::Error);
    CHECK(rig.reasons().lastShown() == "Bloqueado por modo show");

    rack.routeNotice("Toca primero la salida de origen", NoticeClass::GestureHint);
    CHECK(rack.reasonLine().kind() == ReasonKind::Hint);
    CHECK(rack.modeBar().reasonText() == "Toca primero la salida de origen");

    // Un suceso no provocado va a la lista (con el indicador en ámbar) y NO a la línea.
    const auto shownBefore = rig.reasons().count();
    const auto closedText = juce::String::fromUTF8("El motor cerr\xC3\xB3 la ventana de \xC2\xAB"
                                                   "EQ"
                                                   "\xC2\xBB");
    rack.routeNotice(closedText, NoticeClass::Event);
    CHECK(rig.reasons().count() == shownBefore);
    CHECK(rig.alerts().has("ui.event:" + closedText.toStdString()));
    CHECK(rig.alerts().state().look == AlertsLook::Amber);
    // El mismo suceso otra vez no duplica la entrada.
    rack.routeNotice(closedText, NoticeClass::Event);
    CHECK(rig.alerts().count() == 1);
    // Un fallo (Failure) enciende el rojo.
    rack.routeNotice("Fallo grave", NoticeClass::Failure);
    CHECK(rig.alerts().state().look == AlertsLook::Red);
    // Sin ventana que escuche (un Rack suelto) un suceso nunca se pierde: sale en la línea.
    auto engine = makeEngine();
    RackView loose(*engine, {Density::Normal, ThemeMode::Dark, false});
    loose.setSize(1366, 768);
    loose.routeNotice("Una ventana se ha movido", NoticeClass::Event);
    CHECK(loose.reasonLine().active());
    CHECK(loose.reasonLine().kind() == ReasonKind::Warning);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws253a classes: blocks and errors that views used to say through onStatus are seen in the line",
                 "[ws253][ws253a][classes]")
{
    // Cada vista interna publica sus textos con una clase: un bloqueo o un error SIEMPRE se ve en la línea de motivo.
    auto engine = makeEngine();
    RackView rack(*engine, {Density::Normal, ThemeMode::Dark, false});
    rack.setPluginLibrary(engine.get());
    rack.setSize(1366, 768);
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);

    // Cuenta de vistas: la Cadena (conectar con SHOW), los Cues (borrar), el Mapping... se prueban en sus propios
    // archivos; aquí, el camino de la propia tira y el de una vista interna cualquiera con un texto de bloqueo por
    // SHOW.
    rack.showMode(Mode::Channels);
    REQUIRE(rack.channelsVisible());
    auto* v = rack.channelsView();
    REQUIRE(v != nullptr);
    v->onStatus("Bloqueado por modo show", NoticeClass::CommandError);
    CHECK(rack.reasonLine().active());
    CHECK(rack.modeBar().reasonText() == "Bloqueado por modo show");
    CHECK(alertsprobe::rackNotices(rack).lastShown() == "Bloqueado por modo show");
    // Una confirmación de la misma vista no se ve.
    const auto confirmed = alertsprobe::rackNotices(rack).confirmed();
    v->onStatus("Canal en mute", NoticeClass::Confirmation);
    CHECK(alertsprobe::rackNotices(rack).confirmed() == confirmed + 1);
    CHECK(rack.modeBar().reasonText() == "Bloqueado por modo show"); // la línea no cambió
}

// ---- CA-a4: nada de aviso toca la zona de tiras ---------------------------------------------------------------------

TEST_CASE_METHOD(
    JuceFixture,
    "ws253a CA-a4: with the list closed no notice component overlaps the strips (Compact, Normal and Touch)",
    "[ws253][ws253a][layout][ca-a4]")
{
    for (const auto d : kDensities)
        for (const auto theme : {ThemeMode::Dark, ThemeMode::Light})
            for (const bool compactBar : {false, true})
                for (const bool atMinimum : {false, true})
                {
                    const auto minimum = minimumWindowSize(d);
                    // O la ventana de siempre (1366 x 768 o más) o la ventana MÍNIMA de la densidad (donde menos sitio
                    // hay).
                    Rig rig(d, theme, atMinimum ? minimum.width : std::max(1366, minimum.width),
                            atMinimum ? minimum.height : std::max(768, minimum.height));
                    rig.shell->rack().setCompactModeBar(compactBar);
                    INFO(densityTag(d) << (theme == ThemeMode::Dark ? " oscuro" : " claro")
                                       << (compactBar ? " franja compacta" : "")
                                       << (atMinimum ? " ventana minima" : ""));
                    // El peor caso: un fallo que enciende el rojo, varios avisos, un motivo en la línea y el realce a
                    // la vista.
                    rig.shell->postAlert("audio.deviceLost", "La interfaz de audio se ha perdido.", {}, true);
                    for (int i = 0; i < 5; ++i)
                        rig.shell->postAlert("e" + std::to_string(i), "Un suceso " + std::to_string(i));
                    rig.loss(1, true);
                    rig.versions("0.10.0-beta.20", "0.10.0-beta.27");
                    rig.refresh();
                    auto& rack = rig.shell->rack();
                    rack.notePressed(&rack.column(0)->muteToggle());
                    rack.showReason("Bloqueado por modo show. Sal de SHOW para cambiar el routing.");
                    rig.refresh();
                    REQUIRE_FALSE(rig.shell->alertListOpen());

                    // La zona de tiras: todas las columnas visibles (faders, medidores, M/S/B y su cabecera), en
                    // coordenadas de la ventana.
                    std::vector<juce::Rectangle<int>> strips;
                    for (int i = 0; i < rack.columnCount(); ++i)
                        if (auto* c = rack.column(i); c != nullptr && c->isVisible())
                            strips.push_back(inShell(rig, *c));
                    REQUIRE_FALSE(strips.empty());

                    // 1. El indicador (N7 = Q) vive en la barra superior y la línea, en la franja de modos: ninguno
                    // toca una tira.
                    const auto indicator = inShell(rig, rack.topBar().indicator());
                    REQUIRE(rack.topBar().indicator().isVisible());
                    CHECK(inShell(rig, rack.topBar()).contains(indicator));
                    const auto reason = rack.modeBar().reasonArea();
                    REQUIRE_FALSE(reason.isEmpty());
                    const auto reasonInShell = rig.shell->getLocalArea(&rack.modeBar(), reason);
                    CHECK(inShell(rig, rack.modeBar()).contains(reasonInShell));
                    for (const auto& s : strips)
                    {
                        CHECK_FALSE(indicator.intersects(s));
                        CHECK_FALSE(reasonInShell.intersects(s));
                    }
                    // 2. La lista cerrada no pinta nada: ni visible ni abierta (ni el panel de avisos y cortes).
                    CHECK_FALSE(rig.shell->noticePanel().isVisible());
                    CHECK_FALSE(rig.shell->noticePanel().isOpen());
                    CHECK_FALSE(rack.cutsPanel().isVisible());
                    CHECK_FALSE(rack.cutsPanel().isOpen());
                    // 3. Ningún otro hijo visible de la ventana (aparte del Rack) toca las tiras: ni caja de aviso
                    // suelta ni
                    //    «toast». (La franja «Reconectando» y el panel de motor perdido, que sí pueden, no están a la
                    //    vista.)
                    for (auto* child : rig.shell->getChildren())
                    {
                        if (child == &rack || !child->isVisible())
                            continue;
                        for (const auto& s : strips)
                            CHECK_FALSE(child->getBounds().intersects(s));
                    }
                    // 4. El único hijo del Rack que puede estar sobre una tira es el realce de 2 px del control tocado,
                    // sin texto y
                    //    sin tomar toques.
                    for (auto* child : rack.getChildren())
                    {
                        if (!child->isVisible() || child->getBounds() != rack.flashBounds())
                            continue;
                        CHECK_FALSE(child->hitTest(child->getWidth() / 2, child->getHeight() / 2));
                    }
                }
}

// ---- N7 = Q: el indicador único «N cortes · M avisos» en las ventanas mínimas
// ----------------------------------------

namespace
{
const char* scaleTag(TextScale t)
{
    return t == TextScale::XLarge ? "letra XL" : (t == TextScale::Large ? "letra grande" : "letra normal");
}

/// Una ventana con los solos, SHOW, cortes y avisos pedidos, a la ventana MÍNIMA de la densidad.
struct BarCase
{
    BarCase(Density density, ThemeMode theme, TextScale scale, int solos, bool show, int xruns, int alerts)
    {
        engine = makeEngine();
        engine->setListenPublished(true);
        for (int i = 0; i < solos; ++i)
            REQUIRE(engine->setSolo(engine->state().channels[static_cast<std::size_t>(i)].id, true) ==
                    CommandResult::Ok);
        engine->injectXruns(xruns);
        if (show)
            REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
        // WS-253 (ronda 6, N10): la ventana mínima es la de su densidad Y su tamaño de letra.
        const auto minimum = minimumWindowSizeFor(density, scale);
        AppShellOptions o;
        o.animate = false;
        o.autoRefresh = false;
        o.density = density;
        o.theme = theme;
        o.textScale = scale;
        shell = std::make_unique<AppShell>(*engine, o);
        shell->setSize(minimum.width, minimum.height);
        shell->setInputsProvider([] { return ShellInputs{ConnectionStatus::Connected, true, {}}; });
        shell->refresh(1000);
        if (alerts >= 1)
            shell->postAlert("e", "Un suceso");
        if (alerts >= 2)
            shell->postAlert("audio.deviceLost", "La interfaz de audio se ha perdido.", {}, true);
        shell->refresh(1100);
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<AppShell> shell;
};
} // namespace

TEST_CASE_METHOD(
    JuceFixture,
    "ws253q n7 bar: solos x SHOW x cuts x alerts x 3 text sizes fit at the minimum window of every density, "
    "nothing clipped or overlapped",
    "[ws253][ws253q][bars][n7]")
{
    // N7 = Q. El indicador único cabe siempre: se acorta por niveles («7 cortes · 3 avisos», «7 · 3», icono con
    // insignia) ANTES de recortar o pisar nada, y el nombre del show cede antes que cualquier control de directo.
    int cases = 0;
    int levels[3] = {0, 0, 0};
    int topLevels[7] = {0, 0, 0, 0, 0, 0, 0};
    for (const auto density : kDensities)
        for (const auto scale : {TextScale::Normal, TextScale::Large, TextScale::XLarge})
            for (const int solos : {0, 1, 3})
                for (const bool show : {false, true})
                    for (const int xruns : {0, 7})
                        for (const int alerts : {0, 1, 2}) // sin avisos, ámbar, rojo
                        {
                            BarCase c(density, ThemeMode::Dark, scale, solos, show, xruns, alerts);
                            auto& bar = c.shell->rack().topBar();
                            const int ctl = layoutFor(density, scale).ctl;
                            INFO(densityTag(density)
                                 << " " << scaleTag(scale) << " " << solos << " solo(s)" << (show ? " SHOW" : "")
                                 << " cortes " << xruns << " avisos " << alerts << " ventana "
                                 << minimumWindowSizeFor(density, scale).width << " ancho interior "
                                 << bar.measure().width << " nivel " << static_cast<int>(bar.plan().level)
                                 << " indicador " << static_cast<int>(bar.plan().indicator));
                            ++cases;
                            // N10: con el mínimo de ventana de SU letra, los 324 casos caben (también la letra XL con
                            // solos + SHOW): ninguna pieza se recorta, sale de la barra ni se solapa (las auditorías de
                            // abajo valen para todos).
                            REQUIRE(bar.plan().fits);
                            levels[static_cast<int>(bar.plan().indicator)]++;
                            topLevels[static_cast<int>(bar.plan().level)]++;
                            // El indicador está, es un botón del alto de la barra y su rótulo cabe sin recortarse.
                            auto& indicator = bar.indicator();
                            REQUIRE(indicator.isVisible());
                            CHECK(indicator.getHeight() >= ctl);
                            CHECK(indicator.getWidth() >= ctl);
                            CHECK(indicator.contentFits());
                            CHECK(indicator.level() == bar.plan().indicator);
                            CHECK(bar.cutsArea() == indicator.getBounds());
                            CHECK(
                                indicator.alerts().look ==
                                (alerts == 0 ? AlertsLook::Off : (alerts == 1 ? AlertsLook::Amber : AlertsLook::Red)));
                            // El estado dice las dos cosas en palabras o números (nunca sólo en color), y el nombre
                            // accesible siempre la frase entera.
                            const auto label = indicator.label();
                            if (bar.plan().indicator != IndicatorLevel::Badge)
                            {
                                if (alerts > 0)
                                    CHECK_FALSE(label.alerts.empty());
                                if (bar.cutsVisible())
                                    CHECK_FALSE(label.cuts.empty());
                            }
                            else if (alerts > 0 || xruns > 0)
                                CHECK_FALSE(label.badge.empty());
                            if (alerts > 0)
                                CHECK((indicator.getTitle().contains("avisos sin ver") ||
                                       indicator.getTitle().contains("aviso sin ver")));
                            if (alerts == 2)
                                CHECK(indicator.getTitle().containsIgnoreCase("sonido"));
                            if (solos > 0)
                            {
                                REQUIRE(bar.soloIndicator().isVisible());
                                CHECK(bar.soloIndicator().contentFits()); // el indicador de solo nunca se recorta
                                CHECK(bar.soloArea().getHeight() >= ctl);
                            }
                            const auto parts = bar.visibleParts();
                            for (std::size_t a = 0; a < parts.size(); ++a)
                            {
                                CHECK(bar.getLocalBounds().contains(parts[a]));
                                for (std::size_t b = a + 1; b < parts.size(); ++b)
                                    CHECK_FALSE(parts[a].intersects(parts[b]));
                            }
                            // SHOW y PÁNICO nunca se recortan; el bloque de cue (◀ bloque ▶) no queda tapado.
                            CHECK(bar.plan().show.width >= 2 * ctl);
                            CHECK(bar.plan().panic.width >= 3 * ctl);
                            CHECK_FALSE(bar.plan().block.empty());
                            CHECK(bar.plan().prev.right() <= bar.plan().block.x);
                            CHECK(bar.plan().block.right() <= bar.plan().next.x);
                            // El nombre del show cede antes que el rótulo, y éste antes que el bloque del cue.
                            if (bar.plan().indicator != IndicatorLevel::Full)
                                CHECK_FALSE(bar.plan().showName);
                        }
    CHECK(cases == 3 * 3 * 3 * 2 * 2 * 3);
    // N10: los 324 caben sin excepción (la letra XL sube el mínimo de la ventana; la normal y la grande no lo cambian).
    CHECK(levels[0] + levels[1] + levels[2] == cases);
    // Los tres niveles se usan de verdad en alguna combinación (si no, la prueba no demostraría el acortado).
    CHECK(levels[0] > 0);
    CHECK(levels[1] > 0);
    CHECK(levels[2] > 0);
    // O-b6: los escalones de la barra se alcanzan de verdad entre los casos que caben (también TightGaps), y en ellos
    // las comprobaciones de arriba (ninguna pieza recortada, fuera de la barra ni solapada) también se cumplen. N10:
    // con el mínimo de ventana de su letra ningún caso necesita ya el último recurso (`TighterGaps`, medio hueco): el
    // mínimo se calcula con holgura (un hueco) sobre el peor caso. Ese escalón se sigue ejerciendo, sin solapes ni
    // recortes, en `ws253q bar: the indicator shortens by levels…` y `ws253r6 window: minTopBarWidth…`.
    INFO("casos que caben por nivel: " << topLevels[0] << " " << topLevels[1] << " " << topLevels[2] << " "
                                       << topLevels[3] << " " << topLevels[4] << " " << topLevels[5] << " "
                                       << topLevels[6]);
    // N15 (ronda 8): con el rótulo en insignia antes que el cue sin nombre y el solo encogido, ningún caso de la
    // rejilla llega a los huecos apretados a la ventana mínima real; esos escalones los ejerce `ws253q bar: the
    // indicator shortens by levels…`.
    CHECK(topLevels[static_cast<int>(TopBarLevel::NumberOnly)] > 0);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws253q n7 modebar: the strip places everything unclipped at the minimum window of every density, "
                 "with a long reason, and keeps the gap the Avisos button had in round 3",
                 "[ws253][ws253q][bars][n7]")
{
    const std::string longReason =
        "Bloqueado por el modo SHOW: este cambio puede cortar el audio del directo. Sal de SHOW para hacerlo y "
        "vuelve a intentarlo cuando estés seguro de que la sala no está sonando en ese momento de la actuación.";
    for (const auto density : kDensities)
        for (const auto theme : {ThemeMode::Dark, ThemeMode::Light})
            for (const bool compactBar : {false, true})
                for (const bool reason : {false, true})
                {
                    const auto minimum = minimumWindowSize(density);
                    Rig rig(density, theme, minimum.width, minimum.height);
                    auto& rack = rig.shell->rack();
                    rack.setCompactModeBar(compactBar);
                    rig.shell->postAlert("audio.deviceLost", "La interfaz de audio se ha perdido.", {}, true);
                    if (reason)
                        rack.showReason(longReason);
                    rig.refresh();
                    auto& bar = rack.modeBar();
                    const int ctl = layoutFor(density, TextScale::Normal).ctl;
                    INFO(densityTag(density)
                         << (theme == ThemeMode::Dark ? " oscuro" : " claro") << (compactBar ? " franja compacta" : "")
                         << (reason ? " con motivo largo" : "") << " ventana " << minimum.width);
                    CHECK(bar.plan().fits);
                    // Todo lo de la franja cabe: nada sale de ella ni se solapa con otra pieza.
                    const auto parts = bar.visibleParts();
                    for (std::size_t a = 0; a < parts.size(); ++a)
                    {
                        CHECK(bar.getLocalBounds().contains(parts[a]));
                        for (std::size_t b = a + 1; b < parts.size(); ++b)
                            CHECK_FALSE(parts[a].intersects(parts[b]));
                    }
                    for (auto* c : std::initializer_list<juce::Component*>{
                             &bar.libraryButton(), &bar.paletteButton(), &bar.settingsButton(), &bar.helpButton(),
                             &bar.modeButton(Mode::Rack), &bar.modeButton(Mode::Mapping)})
                    {
                        CHECK(c->isVisible());
                        CHECK(bar.getLocalBounds().contains(c->getBounds()));
                        CHECK(c->getHeight() >= ctl);
                    }
                    if (reason)
                    {
                        const auto area = bar.reasonArea();
                        REQUIRE_FALSE(area.isEmpty());
                        // La línea recupera el hueco del botón: llega hasta dos huecos de la biblioteca.
                        CHECK(area.getRight() <= bar.libraryButton().getX());
                        CHECK(area.getX() >= bar.modeButton(Mode::Mapping).getRight());
                        CHECK(bar.libraryButton().getX() - area.getRight() <=
                              2 * layoutFor(density, TextScale::Normal).gap);
                        // El texto entero queda accesible aunque la línea lo corte con «…».
                        CHECK(bar.getTitle().contains(juce::String::fromUTF8("Bloqueado por el modo SHOW")));
                    }
                }
}

// ---- N7 = Q: el panel de avisos y cortes (dos partes) --------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws253q panel: one panel with two parts opened by the same indicator, the part follows what lights it",
                 "[ws253][ws253q][panel]")
{
    for (const auto d : kDensities)
    {
        Rig rig(d);
        INFO(densityTag(d));
        auto& rack = rig.shell->rack();
        auto& cuts = rack.cutsPanel();
        auto& indicator = rack.topBar().indicator();
        REQUIRE(cuts.alertsPart());
        CHECK(cuts.hasTabBar());
        CHECK(cuts.tabIds() == std::vector<std::string>{"avisos", "cortes"});
        // Sin avisos, el toque abre lo de siempre: el historial de cortes.
        indicator.onClick();
        REQUIRE(cuts.isOpen());
        CHECK(cuts.tabId().empty());
        CHECK_FALSE(rig.shell->alertListOpen());
        // Desde él se pasa a «Avisos» sin cerrar nada: es UN panel, no dos.
        cuts.alertsTabButton().onClick();
        CHECK(cuts.isOpen());
        CHECK(rig.shell->alertListOpen());
        CHECK_FALSE(rig.shell->noticePanel().isOpen()); // y el otro panel de la ventana (detalles) no existe a la vez
        (*cuts.tabButtonFor("")).onClick();
        CHECK_FALSE(rig.shell->alertListOpen());
        CHECK(cuts.isOpen());
        indicator.onClick(); // el mismo toque lo cierra
        CHECK_FALSE(cuts.isOpen());
        // Con avisos sin ver el toque abre «Avisos»; con un único panel visible.
        rig.shell->postAlert("a", "Un suceso", "Hacer algo");
        indicator.onClick();
        REQUIRE(cuts.isOpen());
        CHECK(rig.shell->alertListOpen());
        CHECK(cuts.alertsList().rowCount() == 1);
        CHECK(cuts.alertsTabButton().isToggled());
        CHECK_FALSE((*cuts.tabButtonFor("")).isToggled());
        // Mientras se ve «Avisos», lo que llega cuenta ya como visto y la lista se pone al día.
        rig.shell->postAlert("b", "Otro suceso");
        CHECK(cuts.alertsList().rowCount() == 2);
        CHECK(rig.alerts().state().count == 0);
        // El indicador sigue siendo el mismo componente y dice que el panel está abierto.
        CHECK(indicator.getTitle().contains("Cerrar el panel"));
        indicator.onClick();
        CHECK_FALSE(cuts.isOpen());
        CHECK(indicator.getTitle().contains("Abrir el panel"));
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws253q panel: the cuts part keeps its actions (reset the counter) and the rows keep their buttons",
                 "[ws253][ws253q][panel]")
{
    Rig rig;
    rig.engine->injectXruns(3);
    rig.refresh();
    auto& rack = rig.shell->rack();
    auto& cuts = rack.cutsPanel();
    rack.topBar().indicator().onClick();
    REQUIRE(cuts.isOpen());
    CHECK(cuts.tabId().empty()); // sin avisos: el historial de cortes
    CHECK(cuts.resetButton().isVisible());
    CHECK(cuts.resetButton().getHeight() >= 44);
    CHECK(cuts.bodyText().contains("3"));
    // La otra parte: una fila con su botón de acción, un objetivo tocable.
    rig.shell->postAlert("x", "Un suceso con acción", "Hacer algo");
    rig.shell->openAlertList();
    REQUIRE(rig.shell->alertListOpen());
    auto* action = cuts.alertsList().actionButton(0);
    REQUIRE(action != nullptr);
    CHECK(action->getHeight() >= 44);
    CHECK(action->text() == "Hacer algo");
    // El panel entero cabe en la ventana.
    CHECK(rig.shell->getLocalBounds().contains(rig.shell->getLocalArea(&cuts, cuts.cardBounds())));
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws253q indicator: the width does not dance with the counts, 0 to 99 cuts and 1 to 99 alerts, at every "
    "level",
    "[ws253][ws253q][indicator]")
{
    for (const auto d : kDensities)
        for (const auto scale : {TextScale::Normal, TextScale::Large, TextScale::XLarge})
            for (const auto level : {IndicatorLevel::Full, IndicatorLevel::Short, IndicatorLevel::Badge})
            {
                CutsCounter c;
                c.setStyle(ThemeMode::Dark, d, scale);
                INFO(densityTag(d) << " " << scaleTag(scale) << " nivel " << static_cast<int>(level));
                CutsSummary s;
                int widthNoAlerts = -1;
                for (const std::uint64_t total : {0, 1, 2, 7, 10, 42, 99})
                {
                    s.total = total;
                    c.setSummary(s, 0);
                    c.setAlerts(AlertsState{});
                    const int w = c.widthFor(level);
                    if (widthNoAlerts < 0)
                        widthNoAlerts = w;
                    CHECK(w == widthNoAlerts); // de 0 a 99 cortes el ancho es el mismo
                }
                s.total = 7;
                c.setSummary(s, 0);
                int widthAlerts = -1;
                for (const int count : {1, 2, 9, 10, 55, 99})
                {
                    AlertsState a;
                    a.look = AlertsLook::Amber;
                    a.count = count;
                    c.setAlerts(a);
                    const int w = c.widthFor(level);
                    if (widthAlerts < 0)
                        widthAlerts = w;
                    CHECK(w == widthAlerts); // de 1 a 99 avisos, también
                }
                // Con avisos mide lo mismo o más que sin ellos (nunca menos: la parte de avisos existe).
                CHECK(widthAlerts >= widthNoAlerts);
            }
}

// ---- ronda 6: N11 / N12 (iconos del indicador) y N13 (el panel no pisa la franja de modos)
// ----------------------------

namespace
{
/// Imagen de un indicador a un nivel, con los cortes y los avisos pedidos (densidad, tema y letra dados).
juce::Image renderIndicator(Density d, ThemeMode theme, IndicatorLevel level, std::uint64_t cuts, AlertsLook look,
                            int alerts)
{
    CutsCounter c;
    c.setStyle(theme, d, TextScale::Normal);
    CutsSummary s;
    s.total = cuts;
    c.setSummary(s, 0);
    AlertsState a;
    a.look = look;
    a.count = alerts;
    c.setAlerts(a);
    c.setLevel(level);
    c.setBounds(0, 0, c.widthFor(level) + 24, layoutFor(d, TextScale::Normal).ctl);
    return c.createComponentSnapshot(c.getLocalBounds(), true, 1.0f);
}

/// Píxeles que difieren entre dos imágenes del mismo tamaño (distancia de color por canal > 24).
int differingPixels(const juce::Image& a, const juce::Image& b)
{
    REQUIRE(a.getWidth() == b.getWidth());
    REQUIRE(a.getHeight() == b.getHeight());
    int n = 0;
    for (int y = 0; y < a.getHeight(); ++y)
        for (int x = 0; x < a.getWidth(); ++x)
        {
            const auto p = a.getPixelAt(x, y);
            const auto q = b.getPixelAt(x, y);
            if (std::abs(p.getRed() - q.getRed()) + std::abs(p.getGreen() - q.getGreen()) +
                    std::abs(p.getBlue() - q.getBlue()) >
                24)
                ++n;
        }
    return n;
}
} // namespace

TEST_CASE_METHOD(
    JuceFixture,
    "ws253r6 n11 n12 indicator: short label and badge draw a bell for the alerts and a dot that is not only colour",
    "[ws253][ws253r6][indicator][n11][n12]")
{
    for (const auto d : kDensities)
        for (const auto theme : {ThemeMode::Dark, ThemeMode::Light})
            for (const auto look : {AlertsLook::Amber, AlertsLook::Red})
            {
                INFO(densityTag(d) << (theme == ThemeMode::Dark ? " oscuro" : " claro")
                                   << (look == AlertsLook::Red ? " rojo" : " ambar"));
                // «7 · 3»: la parte de avisos (campana) cambia la imagen frente a «7» solo, y la parte de cortes no
                // cambia de sitio: lo que sale a la derecha es otro icono y otro número.
                const auto shortCuts = renderIndicator(d, theme, IndicatorLevel::Short, 7, AlertsLook::Off, 0);
                const auto shortBoth = renderIndicator(d, theme, IndicatorLevel::Short, 7, look, 3);
                CHECK(shortBoth.getWidth() > shortCuts.getWidth());
                // Insignia: con avisos se añade el punto (y el color): la imagen cambia con el MISMO ancho.
                const auto badgeCuts = renderIndicator(d, theme, IndicatorLevel::Badge, 7, AlertsLook::Off, 0);
                const auto badgeMark = renderIndicator(d, theme, IndicatorLevel::Badge, 7, look, 3);
                REQUIRE(badgeCuts.getWidth() == badgeMark.getWidth());
                CHECK(differingPixels(badgeCuts, badgeMark) > 20); // el punto y el color: la forma, no sólo el tono
                // Con 0 cortes y avisos la insignia lleva la campana: distinta de la de «0 cortes» sin avisos y de la
                // de cortes con avisos (otro icono y otro número).
                const auto badgeBell = renderIndicator(d, theme, IndicatorLevel::Badge, 0, look, 3);
                const auto badgeNone = renderIndicator(d, theme, IndicatorLevel::Badge, 0, AlertsLook::Off, 0);
                CHECK(differingPixels(badgeBell, badgeNone) > 20);
                CHECK(differingPixels(badgeBell, badgeMark) > 20);
            }
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws253r6 n13 panel: the card hangs below the mode strip, covers no button of the bars and every visible point of "
    "each button either closes the panel or acts, never nothing",
    "[ws253][ws253r6][panel][n13]")
{
    for (const auto density : kDensities)
        for (const auto scale : {TextScale::Normal, TextScale::XLarge})
            for (const bool alertsPart : {false, true})
            {
                // Ventana MÍNIMA de su densidad y letra, con un solo puesto (el indicador de solo existe) y avisos.
                BarCase c(density, ThemeMode::Dark, scale, 1, false, 0, alertsPart ? 1 : 0);
                auto& shell = *c.shell;
                shell.setVisible(true); // sin ventana de escritorio: sólo para que `getComponentAt` mire
                auto& rack = shell.rack();
                auto& cuts = rack.cutsPanel();
                INFO(densityTag(density) << " " << scaleTag(scale) << (alertsPart ? " parte Avisos" : " parte Cortes")
                                         << " ventana " << shell.getWidth() << "x" << shell.getHeight());
                if (alertsPart)
                    rack.topBar().indicator().onClick(); // con avisos sin ver abre «Avisos»
                else
                    rack.topBar().indicator().onClick(); // sin avisos abre «Historial de cortes»
                REQUIRE(cuts.isOpen());
                const auto card = shell.getLocalArea(&cuts, cuts.cardBounds());
                CHECK(shell.getLocalBounds().contains(card)); // sin salirse de la ventana
                // La tarjeta empieza bajo la franja de modos (y, por tanto, bajo la barra superior).
                const auto modeBar = shell.getLocalArea(&rack, rack.modeBar().getBounds());
                CHECK(card.getY() >= modeBar.getBottom());

                struct Target
                {
                    const char* name;
                    juce::Component* component;
                    bool acts; // true: sigue recibiendo el toque con el panel abierto; false: el toque cierra el panel
                };
                auto& top = rack.topBar();
                auto& strip = rack.modeBar();
                std::vector<Target> targets = {
                    {"PANICO", &top.panicButton(), true},          {"SHOW", &top.showSwitch(), true},
                    {"anterior", &top.prevButton(), true},         {"siguiente", &top.nextButton(), true},
                    {"cue", &top.snapshotBlock(), true},           {"indicador", &top.indicator(), true},
                    {"solo", &top.soloIndicator(), true},          {"ayuda", &strip.helpButton(), true},
                    {"biblioteca", &strip.libraryButton(), false}, {"paleta", &strip.paletteButton(), false},
                    {"ajustes", &strip.settingsButton(), false}};
                for (const auto mode : {Mode::Rack, Mode::Chain, Mode::Cues, Mode::Channels, Mode::Mapping})
                    targets.push_back({"modo", &strip.modeButton(mode), false});
                for (const auto& t : targets)
                {
                    INFO(t.name);
                    REQUIRE(t.component->isVisible());
                    const auto r = shell.getLocalArea(t.component->getParentComponent(), t.component->getBounds());
                    REQUIRE_FALSE(r.isEmpty());
                    // Ninguna parte de un botón queda bajo la tarjeta.
                    CHECK_FALSE(card.intersects(r));
                    // Todo punto visible del botón: o lo recibe el botón (actúa) o la cortina del panel (cierra); nunca
                    // la tarjeta ni «nada».
                    for (const auto p :
                         {r.getCentre(), r.getTopLeft().translated(2, 2), r.getTopRight().translated(-3, 2),
                          r.getBottomLeft().translated(2, -3), r.getBottomRight().translated(-3, -3)})
                    {
                        auto* hit = shell.getComponentAt(p);
                        REQUIRE(hit != nullptr);
                        const bool onButton = hit == t.component || t.component->isParentOf(hit);
                        if (t.acts)
                            CHECK(onButton);
                        else
                            CHECK(hit == &cuts); // el toque lo recoge el panel y lo cierra: no actúa
                        CHECK_FALSE(card.contains(p));
                    }
                }
                // El toque sobre un botón que no actúa cierra el panel (mouseDown de la cortina).
                const auto lib =
                    shell.getLocalArea(strip.libraryButton().getParentComponent(), strip.libraryButton().getBounds());
                auto* hit = shell.getComponentAt(lib.getCentre());
                REQUIRE(hit == &cuts);
                cuts.mouseDown(mouseAt(cuts, cuts.getLocalPoint(&shell, lib.getCentre())));
                CHECK_FALSE(cuts.isOpen());
            }
}

// ---- ronda 6b: el número de cue de varias cifras entra en el mínimo de la ventana
// ----------------------------------------

TEST_CASE_METHOD(
    JuceFixture,
    "ws253r6b cue: 1, 2 and 3 digit cue numbers fit at the real minimum window of every density and letter, "
    "4 digits never overlap the live controls",
    "[ws253][ws253r6b][bars][n10]")
{
    int fitted = 0;
    for (const int solos : {0, 1, 3})
    {
        auto engine = makeEngine();
        engine->setListenPublished(true);
        for (int i = 0; i < solos; ++i)
            REQUIRE(engine->setSolo(engine->state().channels[static_cast<std::size_t>(i)].id, true) ==
                    CommandResult::Ok);
        engine->injectXruns(7);
        for (const bool show : {false, true})
        {
            (void)engine->setShowMode(show);
            REQUIRE(engine->state().showMode == show);
            for (const auto density : kDensities)
                for (const auto scale : {TextScale::Normal, TextScale::Large, TextScale::XLarge})
                    for (const auto look : {AlertsLook::Off, AlertsLook::Amber, AlertsLook::Red})
                        for (const int variant : {0, 1, 2, 3})
                            for (const int cues : {8, 88, 888, 8888}) // el cue activo es el último: 1, 2, 3 y 4 cifras
                            {
                                // C-N1 (ronda 7): el peor texto REAL del indicador de solo. 0 = el del fixture; 1 = un
                                // canal con un nombre de 14 «W» (`kChipChannelChars`); 2 = «12 canales»; 3 = 120
                                // canales («99+»).
                                if (solos == 0 && variant != 0)
                                    continue;
                                if (variant == 2 && solos < 3)
                                    continue; // el recuento sólo se ve con varios solos
                                auto st = engine->state();
                                if (variant == 1 && solos == 1)
                                    st.channels.at(0).name = std::string(listen::kChipChannelChars, 'W');
                                if (variant >= 2 && st.listen.known)
                                    st.listen.soloActive.assign(variant == 2 ? 12u : 120u, st.listen.soloActive.at(0));
                                REQUIRE_FALSE(st.snapshots.empty());
                                const auto first = st.snapshots[0];
                                st.snapshots.assign(static_cast<std::size_t>(cues), first);
                                st.activeSnapshotIndex = cues - 1;
                                const auto minimum = minimumWindowSizeFor(density, scale);
                                const auto m = layoutFor(density, scale);
                                RackTopBar bar;
                                bar.setStyle(ThemeMode::Dark, density, scale);
                                bar.setSize(minimum.width, m.ctl + 2 * m.barPad);
                                bar.setAlerts(AlertsState{look, look == AlertsLook::Off ? 0 : 3});
                                bar.setState(st);
                                INFO(densityTag(density)
                                     << " " << scaleTag(scale) << " " << solos << " solo(s)" << (show ? " SHOW" : "")
                                     << " avisos " << static_cast<int>(look) << " cue " << cues << " ventana "
                                     << minimum.width);
                                const auto parts = bar.visibleParts();
                                if (cues < 1000)
                                {
                                    CHECK(bar.plan().fits);
                                    for (std::size_t a = 0; a < parts.size(); ++a)
                                    {
                                        CHECK(bar.getLocalBounds().contains(parts[a]));
                                        for (std::size_t b = a + 1; b < parts.size(); ++b)
                                            CHECK_FALSE(parts[a].intersects(parts[b]));
                                    }
                                    CHECK(bar.indicator().contentFits());
                                    if (bar.soloIndicator().isVisible())
                                        CHECK(bar.soloIndicator().contentFits());
                                    ++fitted;
                                }
                                else
                                {
                                    // Cuatro cifras (más de 999 cues): lo de directo —PÁNICO, SHOW, el indicador de
                                    // cortes y el de solos— sigue dentro de la barra y sin pisarse; lo que puede ceder
                                    // es ▶ y el cue.
                                    const std::vector<juce::Rectangle<int>> live = {bar.panicButton().getBounds(),
                                                                                    bar.showSwitch().getBounds(),
                                                                                    bar.cutsArea(), bar.soloArea()};
                                    for (std::size_t a = 0; a < live.size(); ++a)
                                    {
                                        if (live[a].isEmpty())
                                            continue;
                                        CHECK(bar.getLocalBounds().contains(live[a]));
                                        for (std::size_t b = a + 1; b < live.size(); ++b)
                                            CHECK_FALSE(live[a].intersects(live[b]));
                                    }
                                }
                            }
        }
    }
    CHECK(fitted > 3 * 2 * 3 * 3 * 3 * 3); // las variantes del peor texto suman casos
}

// ---- ronda 7: cifras grandes en el indicador (O-N1, O-N2) y el rótulo del indicador de solo (C-N1)
// -----------------------

TEST_CASE_METHOD(
    JuceFixture,
    "ws253r7 indicator: 100, 150 and 1500 cuts and 99+ alerts never clip or leave the indicator at any level",
    "[ws253][ws253r7][indicator]")
{
    for (const auto d : kDensities)
        for (const auto scale : {TextScale::Normal, TextScale::Large, TextScale::XLarge})
            for (const auto level : {IndicatorLevel::Full, IndicatorLevel::Short, IndicatorLevel::Badge})
                for (const std::uint64_t cuts :
                     {std::uint64_t{99}, std::uint64_t{100}, std::uint64_t{150}, std::uint64_t{1500}})
                    for (const int alerts : {0, 5, 99, 150})
                    {
                        CutsCounter c;
                        c.setStyle(ThemeMode::Dark, d, scale);
                        CutsSummary s;
                        s.total = cuts;
                        c.setSummary(s, 0);
                        c.setAlerts(AlertsState{alerts == 0 ? AlertsLook::Off : AlertsLook::Amber, alerts});
                        c.setLevel(level);
                        INFO(densityTag(d) << " " << scaleTag(scale) << " nivel " << static_cast<int>(level)
                                           << " cortes " << cuts << " avisos " << alerts);
                        // El ancho que pide cubre lo que dibuja: con ese ancho, el contenido cabe (nada recortado).
                        const int w = c.widthFor(level);
                        c.setBounds(0, 0, w, layoutFor(d, scale).ctl);
                        CHECK(c.contentFits());
                        // La reserva de dígitos: con 100 o más cortes o 99+ avisos nunca pide MENOS que con 99.
                        CutsCounter base;
                        base.setStyle(ThemeMode::Dark, d, scale);
                        CutsSummary s99;
                        s99.total = 99;
                        base.setSummary(s99, 0);
                        base.setAlerts(
                            AlertsState{alerts == 0 ? AlertsLook::Off : AlertsLook::Amber, alerts == 0 ? 0 : 99});
                        CHECK(w >= base.widthFor(level));
                        // El número es el tope «999+»: un total enorme no ensancha más que 1500.
                        if (cuts == 1500)
                        {
                            CutsCounter huge;
                            huge.setStyle(ThemeMode::Dark, d, scale);
                            CutsSummary sh;
                            sh.total = 5'000'000;
                            huge.setSummary(sh, 0);
                            huge.setAlerts(AlertsState{alerts == 0 ? AlertsLook::Off : AlertsLook::Amber, alerts});
                            huge.setLevel(level);
                            if (level != IndicatorLevel::Full)
                                CHECK(huge.widthFor(level) == w);
                        }
                        // La imagen sale sin error y no es vacía.
                        const auto img = c.createComponentSnapshot(c.getLocalBounds(), true, 1.0f);
                        CHECK(img.getWidth() == w);
                    }
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws253r7 solo indicator: a long channel name is cut with an ellipsis, never wider than the reference label",
    "[ws253][ws253r7][indicator]")
{
    for (const auto d : kDensities)
        for (const auto scale : {TextScale::Normal, TextScale::Large, TextScale::XLarge})
        {
            INFO(densityTag(d) << " " << scaleTag(scale));
            const auto chipOf = [](const std::string& tail)
            {
                listen::SoloChip c;
                c.visible = true;
                c.onListen = false;
                c.text = "SOLO EN LA PA \xc2\xb7 " + tail;
                c.accessibleName = "Atencion, solo en la PA: el solo de " + tail;
                return c;
            };
            SoloIndicator typical, longName, count;
            for (auto* s : {&typical, &longName, &count})
                s->setStyle(ThemeMode::Dark, d, scale);
            typical.setChip(chipOf("Voz principal"));
            longName.setChip(chipOf(std::string(listen::kChipChannelChars, 'W')));
            count.setChip(chipOf("99+ canales"));
            // Un nombre normal pide su texto entero; uno de 14 «W» no pide más que el rótulo de referencia.
            SoloIndicator reference;
            reference.setStyle(ThemeMode::Dark, d, scale);
            reference.setChip(chipOf("MMMMMMMMMM"));
            CHECK(longName.idealWidth() <= reference.idealWidth());
            CHECK(count.idealWidth() <= reference.idealWidth());
            CHECK(typical.idealWidth() <= reference.idealWidth());
            // Con el ancho que pide, «cabe» (lo recortado con «…» es lo pactado) y el nombre entero va al accesible.
            longName.setBounds(0, 0, longName.idealWidth(), layoutFor(d, scale).ctl);
            CHECK(longName.contentFits());
            CHECK(longName.getTitle().contains("WWWWWWWWWWWWWW"));
        }
}

// ---- ronda 7b: el indicador de solo cede (el nombre del canal) antes de que crezca la ventana
// --------------------------

TEST_CASE_METHOD(
    JuceFixture,
    "ws253r7b solo: at the real minimum window every name variant fits, the solo indicator yields its channel "
    "name only when there is no room, and a wide window gives it the preferred width",
    "[ws253][ws253r7b][bars][n10]")
{
    enum Variant
    {
        Short,
        VozPrincipal,
        Widest,
        Twelve,
        Many
    };
    const char* const names[] = {"Voz", "Voz principal", "14 W", "12 canales", "120 canales"};
    std::string vozCut; // combinaciones donde «Voz principal» se recorta a la ventana mínima
    int shortCut = 0;
    int checked = 0;
    auto engine = makeEngine();
    engine->setListenPublished(true);
    for (int i = 0; i < 3; ++i)
        REQUIRE(engine->setSolo(engine->state().channels[static_cast<std::size_t>(i)].id, true) == CommandResult::Ok);
    engine->injectXruns(7);
    (void)engine->setShowMode(true);
    for (const auto density : kDensities)
        for (const auto scale : {TextScale::Normal, TextScale::Large, TextScale::XLarge})
            for (const int variant : {Short, VozPrincipal, Widest, Twelve, Many})
                for (const int cues : {8, 88, 888})
                    for (const bool wide : {false, true})
                    {
                        auto st = engine->state();
                        if (variant == Twelve || variant == Many)
                            st.listen.soloActive.assign(variant == Twelve ? 12u : 120u, st.listen.soloActive.at(0));
                        else
                        {
                            st.listen.soloActive.assign(1, st.listen.soloActive.at(0));
                            st.channels.at(0).name = variant == Short ? "Voz"
                                                     : variant == VozPrincipal
                                                         ? "Voz principal"
                                                         : std::string(listen::kChipChannelChars, 'W');
                        }
                        const auto first = st.snapshots.at(0);
                        st.snapshots.assign(static_cast<std::size_t>(cues), first);
                        st.activeSnapshotIndex = cues - 1;
                        const int width = wide ? 1600 : minimumWindowSizeFor(density, scale).width;
                        const auto m = layoutFor(density, scale);
                        RackTopBar bar;
                        bar.setStyle(ThemeMode::Dark, density, scale);
                        bar.setSize(width, m.ctl + 2 * m.barPad);
                        bar.setAlerts(AlertsState{AlertsLook::Red, 3});
                        bar.setState(st);
                        const std::string tag = std::string(densityTag(density)) + " " + scaleTag(scale) + " cue " +
                                                std::to_string(cues) + (wide ? " ancho" : "");
                        INFO(tag << " " << names[variant] << " ventana " << width);
                        REQUIRE(bar.soloIndicator().isVisible());
                        CHECK(bar.plan().fits);
                        const auto parts = bar.visibleParts();
                        for (std::size_t a = 0; a < parts.size(); ++a)
                        {
                            CHECK(bar.getLocalBounds().contains(parts[a]));
                            for (std::size_t b = a + 1; b < parts.size(); ++b)
                                CHECK_FALSE(parts[a].intersects(parts[b]));
                        }
                        auto& solo = bar.soloIndicator();
                        CHECK(solo.contentFits()); // nunca por debajo del suelo
                        CHECK(solo.getWidth() >= solo.minWidth());
                        CHECK(solo.minWidth() <= solo.idealWidth());
                        if (variant == Twelve || variant == Many)
                        {
                            CHECK(solo.minWidth() == solo.idealWidth()); // «N canales» nunca se recorta
                            CHECK(
                                solo.textFits()); // R7b-3: y el texto se dibuja ENTERO en el ancho que tiene (sin «…»)
                        }
                        const bool cut = solo.getWidth() < solo.idealWidth();
                        CHECK(cut == bar.plan().soloShrunk);
                        if (wide)
                            CHECK_FALSE(cut); // en una ventana ancha, el ancho preferido
                        else if (variant == Short && cut)
                            ++shortCut;
                        else if (variant == VozPrincipal && cut)
                            vozCut += tag + "; ";
                        // El nombre entero sigue en el nombre accesible aunque se recorte.
                        if (variant == Widest)
                            CHECK(solo.getTitle().contains(std::string(listen::kChipChannelChars, 'W')));
                        ++checked;
                    }
    CHECK(checked == 3 * 3 * 5 * 3 * 2);
    CHECK(shortCut == 0); // «Voz» se ve entera a la ventana mínima en todas las combinaciones
    INFO("«Voz principal» se recorta a la ventana minima en: " << vozCut);
    // WS-258 (D3): antes de la insignia corta sólo con candado, «Voz principal» se recortaba en Normal letra grande y
    // XL con cue de tres cifras y en Táctil letra grande y XL con cue de una y de tres cifras (lista pactada, medida,
    // N15). Los píxeles que libera el candado solo (el texto «SHOW» de la insignia ya no cabe ahí) bastan para que ya
    // no se recorte en ninguna combinación: el nombre del canal se ve entero a la ventana mínima.
    CHECK(vozCut.empty());
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws253r8 reason line: a reason that does not fit is cut at a word boundary with an ellipsis, never in the "
    "middle of a word",
    "[ws253][ws253r8][reason]")
{
    const std::string longReason =
        "Bloqueado por el modo SHOW: este cambio puede cortar el audio del directo. Sal de SHOW para hacerlo y vuelve "
        "a "
        "intentarlo cuando estes seguro de que la sala no esta sonando en ese momento de la actuacion.";
    for (const auto density : kDensities)
        for (const auto theme : {ThemeMode::Dark, ThemeMode::Light})
        {
            const auto minimum = minimumWindowSize(density);
            Rig rig(density, theme, minimum.width, minimum.height);
            auto& rack = rig.shell->rack();
            rack.showReason(longReason);
            rig.refresh();
            auto& bar = rack.modeBar();
            INFO(densityTag(density) << (theme == ThemeMode::Dark ? " oscuro" : " claro"));
            REQUIRE_FALSE(bar.reasonArea().isEmpty());
            const auto shown = bar.reasonDisplayText();
            CHECK(shown != bar.reasonText()); // es largo: se corta
            REQUIRE(shown.endsWith(juce::String::fromUTF8("\xe2\x80\xa6")));
            auto head = shown.dropLastCharacters(1);
            // Lo que queda son palabras ENTERAS del principio del texto (no «este ca…»).
            CHECK(juce::String(longReason).startsWith(head));
            const auto next = juce::String(longReason).substring(head.length());
            CHECK(next.startsWith(" ")); // el corte cae justo antes de un espacio: la última palabra está completa
            CHECK(head.isNotEmpty());
            CHECK_FALSE(head.endsWith(" "));
            // Un motivo corto no se toca.
            rack.showReason("Bloqueado en modo SHOW");
            rig.refresh();
            CHECK(bar.reasonDisplayText() == bar.reasonText());
        }
    // Una sola palabra enorme que no cabe: como hasta ahora (la corta JUCE).
    Rig rig(Density::Normal, ThemeMode::Dark, 1024, 640);
    const std::string word(300, 'x');
    rig.shell->rack().showReason(word);
    rig.refresh();
    CHECK(rig.shell->rack().modeBar().reasonDisplayText() == juce::String(word));
}
