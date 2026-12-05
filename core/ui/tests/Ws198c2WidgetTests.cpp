// WS-198 (c2): los avisos V1–V4 de «cuando la interfaz se cierra sola» en la shell (AppShell) sobre MockEngine, sin
// ventana. Sin escritorio real, sin dispositivos, sin entrada simulada y sin lanzar jamás un motor ni la aplicación:
// «Reiniciar el motor» ejecuta pasos inyectados que sólo cuentan. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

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

constexpr Density kDensities[] = {Density::Normal, Density::Touch};

struct Rig
{
    explicit Rig(Density density = Density::Normal, ThemeMode theme = ThemeMode::Dark)
    {
        std::string error;
        REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine,
                                     error));
        AppShellOptions o;
        o.animate = false;
        o.autoRefresh = false;
        o.density = density;
        o.theme = theme;
        shell = std::make_unique<AppShell>(*engine, o);
        shell->setSize(1366, 768);
        shell->setInputsProvider([this] { return ShellInputs{link, true, {}}; });
        shell->engineClockText = [](std::int64_t) { return std::string("19:53"); };
        SettingsInfo info;
        info.appVersion = "0.10.0-beta.21";
        info.engineVersion = "0.10.0-beta.21";
        shell->setSettingsInfo(info);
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
    void loss(std::uint64_t id, bool gaveUp = false, int relaunches = 1, const std::string& role = "engine")
    {
        UiLossInfo l;
        l.id = id;
        l.wallTimeMs = 1'700'000'000'000;
        l.cause = "crash";
        l.relaunches = relaunches;
        l.gaveUp = gaveUp;
        engine->setEngineLifecycle({role, l});
    }
    /// La lista de avisos (WS-253 a): cada entrada es una fila; sus botones salen al abrir la lista.
    alertsprobe::AlertsProbe alerts()
    {
        return alertsprobe::AlertsProbe(*shell);
    }
    std::string text(const std::string& key)
    {
        return alerts().textOf(key);
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<AppShell> shell;
    ConnectionStatus link = ConnectionStatus::Connected;
    juce::uint32 now = 1000;
};

/// Los pasos del reinicio, falsos: sólo cuentan y se pueden retener.
struct FakeRestart
{
    std::atomic<bool> release{true}; ///< false: `engine.shutdown` no contesta todavía
    std::atomic<int> shutdownReply{static_cast<int>(ShutdownReply::Stopped)};
    std::atomic<bool> lockHeld{false};
    std::atomic<bool> launchOk{true};
    std::atomic<int> launches{0};
    std::atomic<int> shutdowns{0};

    RestartSteps steps()
    {
        RestartSteps s;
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

/// Deja salir al hilo del cierre aunque la prueba falle a medias (se destruye antes que la shell).
struct Release
{
    explicit Release(FakeRestart& f) : fake(f)
    {
    }
    ~Release()
    {
        fake.release = true;
    }
    FakeRestart& fake;
};

const std::string kV4 = "El motor en marcha es la 0.10.0-beta.20 y esta aplicación la 0.10.0-beta.21.";
} // namespace

// WS-253 (a): los avisos V1–V4 ya no salen en cajas flotantes: viven en la LISTA de avisos (indicador «Avisos» de la
// barra superior; se abre sólo al tocarlo). Cada entrada de la lista es una fila con su texto entero, su hora y, si la
// tiene, su botón de acción. No hay «✕» por fila (la lista se vacía al abrir otra sesión; V1–V4 no son de la sesión y
// siguen) y no hay «uno a la vez»: conviven todas, las que afectan al sonido primero. Los tests de abajo afirman ese
// reparto.

TEST_CASE_METHOD(JuceFixture,
                 "ws198c2 widget V1: one entry per fall, it stays, has no button and no X, a new id replaces it",
                 "[ws198c2][widgets][notices]")
{
    Rig rig;
    rig.refresh();
    CHECK(rig.alerts().count() == 0); // sin uiLoss no sale nada

    rig.loss(1);
    rig.refresh();
    REQUIRE(rig.alerts().count() == 1);
    CHECK(rig.text("ui.loss") == "La interfaz se cerró de forma inesperada a las 19:53. El audio no se cortó.");
    CHECK(rig.alerts().queue().items()[0].sticky);
    CHECK(rig.alerts().queue().items()[0].kind == FloatNoticeKind::Warning);
    CHECK(rig.alerts().state().look == AlertsLook::Amber); // ámbar: no afecta al sonido (el audio no se cortó)
    CHECK(rig.alerts().state().count == 1);
    CHECK_FALSE(rig.shell->alertListOpen());            // nunca se abre sola
    CHECK(rig.alerts().actionOf("ui.loss") == nullptr); // V1 no lleva botón
    REQUIRE(rig.shell->alertListOpen());                // (pedir la fila abre la lista, como un toque en el indicador)
    CHECK(rig.shell->alertsList().rowCloseButton(0) == nullptr); // sin «✕» por fila

    // No se va solo, ni se repite en cada vuelta, ni al abrir y cerrar la lista.
    for (int i = 0; i < 5; ++i)
        rig.refresh();
    rig.shell->closeAlertList();
    rig.refresh();
    CHECK(rig.alerts().count() == 1);
    CHECK(rig.alerts().state().look == AlertsLook::Off); // abrirla la marcó como vista

    // Otra caída (otro id) sustituye a la entrada en su sitio: no se apilan.
    rig.loss(2);
    rig.refresh();
    CHECK(rig.alerts().count() == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws198c2 widget V1: a window opened hours after the fall still shows it once",
                 "[ws198c2][widgets][notices]")
{
    // El motor ya llevaba la caída registrada (id 7) cuando esta ventana arrancó: su memoria está vacía.
    Rig rig;
    rig.loss(7);
    rig.refresh();
    REQUIRE(rig.alerts().count() == 1);
    CHECK(rig.text("ui.loss").find("19:53") != std::string::npos);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws198c2 widget V2: never together with V1 or V3; only for an independent engine, informative, once",
                 "[ws198c2][widgets][notices]")
{
    {
        Rig rig;
        rig.shell->setEngineAdopted(false); // la lanzó esta ventana
        rig.loss(1);
        rig.refresh();
        REQUIRE(rig.alerts().count() == 1); // sólo V1
        CHECK(rig.alerts().queue().items()[0].key == "ui.loss");
    }
    {
        Rig rig;
        rig.shell->setEngineAdopted(true); // la ventana relanzada adopta el motor que registró la caída
        rig.loss(1);
        rig.refresh();
        REQUIRE(rig.alerts().count() == 1); // V1 sí; V2 no (dicen lo mismo)
        CHECK(rig.alerts().queue().items()[0].key == "ui.loss");
        rig.refresh();
        CHECK(rig.alerts().count() == 1);
    }
    {
        Rig rig;
        rig.shell->setEngineAdopted(true);
        rig.loss(2, true, 3); // V3 tampoco lleva V2 al lado
        rig.refresh();
        REQUIRE(rig.alerts().count() == 1);
        CHECK(rig.alerts().queue().items()[0].key == "ui.loss");
    }
    {
        Rig rig; // motor independiente (--headless) sin caídas
        rig.shell->setEngineAdopted(true);
        rig.engine->setEngineLifecycle({"headless", std::nullopt});
        rig.refresh();
        REQUIRE(rig.alerts().count() == 1);
        CHECK(rig.alerts().queue().items()[0].key == "ui.adopted");
        CHECK(rig.alerts().queue().items()[0].kind == FloatNoticeKind::Info); // gris
        CHECK(rig.text("ui.adopted") == "Conectado a un motor independiente: no se cerrará al salir.");
        // No hay «✕»: la entrada se queda, pero no se duplica ni vuelve a salir como nueva.
        rig.alerts().actionButton(0);
        rig.shell->closeAlertList();
        for (int i = 0; i < 3; ++i)
            rig.refresh();
        CHECK(rig.alerts().count() == 1);
        CHECK(rig.alerts().state().look == AlertsLook::Off);
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws198c2 widget V3: when the engine gave up, V3 replaces V1 and its button saves the report (WS-051)",
                 "[ws198c2][widgets][notices]")
{
    Rig rig;
    rig.loss(1);
    rig.refresh();
    REQUIRE(rig.alerts().count() == 1);
    rig.loss(2, true, 3); // se agotó el relanzamiento
    rig.refresh();
    REQUIRE(rig.alerts().count() == 1); // V3 ocupa el sitio de V1
    CHECK(rig.text("ui.loss") ==
          "La interfaz se cerró 3 veces seguidas; el audio siguió sonando. Si vuelve a pasar, guarda el informe "
          "de diagnóstico.");
    auto* save = rig.alerts().actionOf("ui.loss");
    REQUIRE(save != nullptr);
    CHECK(save->text() == "Guardar informe");
    REQUIRE(rig.engine->diagnosticsSaveCalls().empty());
    save->onClick(); // el mismo `diagnostics.save` del botón del informe de WS-051
    REQUIRE(rig.engine->diagnosticsSaveCalls().size() == 1);
    CHECK(rig.engine->diagnosticsSaveCalls()[0].empty()); // ruta por defecto: la carpeta de diagnósticos
    CHECK(rig.alerts().has("ui.loss"));                   // el aviso no se va por pulsar el botón
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws198c2 widget layout: in the list the text, the action and the row fit in the card; the action is a real target",
    "[ws198c2][widgets][notices]")
{
    // WS-253 (a): sin caja flotante, la geometría de «texto + acción» es la de la fila de la lista (tarjeta anclada).
    for (const auto d : kDensities)
    {
        Rig rig(d);
        rig.versions("0.10.0-beta.20", "0.10.0-beta.21");
        rig.refresh();
        REQUIRE(rig.alerts().count() == 1);
        auto* action = rig.alerts().actionOf("engine.version");
        REQUIRE(action != nullptr);
        auto& panel = rig.shell->alertsList();
        auto& cuts = rig.shell->rack().cutsPanel();
        const auto card = rig.shell->getLocalArea(&cuts, cuts.cardBounds());
        INFO(densityName(d));
        const auto m = layoutFor(d, TextScale::Normal);
        CHECK(action->getHeight() >= m.ctl);             // objetivo tocable
        CHECK(action->getWantsKeyboardFocus());          // y con teclado
        CHECK(card.getWidth() <= rig.shell->getWidth()); // la tarjeta cabe en la ventana
        CHECK(rig.shell->getLocalBounds().contains(card));
        CHECK(panel.rowBounds(0).getHeight() >= m.ctl);
    }
    // Texto largo: la fila crece en líneas y el texto va entero (nunca cortado).
    Rig rig;
    rig.loss(3, true, 3);
    rig.refresh();
    (void)rig.alerts().actionOf("ui.loss");
    auto lines = rig.shell->alertsList().rowLines(0);
    std::string joinedText;
    for (const auto& l : lines)
        joinedText += (joinedText.empty() ? "" : " ") + l;
    CHECK(joinedText == rig.text("ui.loss"));
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws198c2 widget V4: only with different versions; the first touch asks, and goes back by itself after 10 s",
    "[ws198c2][widgets][notices]")
{
    Rig rig;
    rig.refresh();
    CHECK(rig.alerts().count() == 0); // iguales: nada

    FakeRestart fake;
    rig.shell->makeRestartSteps = [&] { return fake.steps(); };
    rig.versions("0.10.0-beta.20", "0.10.0-beta.21");
    rig.refresh();
    REQUIRE(rig.alerts().count() == 1);
    CHECK(rig.text("engine.version") == kV4);
    auto* restart = rig.alerts().actionOf("engine.version");
    REQUIRE(restart != nullptr);
    CHECK(restart->text() == "Reiniciar el motor");

    restart->onClick(); // primer toque: pide confirmación y no reinicia nada
    CHECK(fake.shutdowns == 0);
    REQUIRE(rig.alerts().count() == 1);
    CHECK(rig.text("engine.version") == "Reiniciar el motor corta el audio unos segundos.");
    auto* confirm = rig.alerts().actionOf("engine.version");
    REQUIRE(confirm != nullptr);
    CHECK(confirm->text() == "Confirmar reinicio");

    // Sin confirmar, a los 10 s vuelve a su texto (y no reinicia).
    rig.now += 10'500;
    rig.refresh();
    CHECK(fake.shutdowns == 0);
    CHECK(rig.text("engine.version") == kV4);
    CHECK(rig.alerts().actionOf("engine.version")->text() == "Reiniciar el motor");
}

TEST_CASE_METHOD(JuceFixture,
                 "ws198c2 widget V4: closing the list cancels the pending confirmation and nothing restarts",
                 "[ws198c2][widgets][notices][restart]")
{
    Rig rig;
    FakeRestart fake;
    rig.shell->makeRestartSteps = [&] { return fake.steps(); };
    rig.versions("0.10.0-beta.20", "0.10.0-beta.21");
    rig.refresh();
    rig.alerts().actionOf("engine.version")->onClick(); // pide la confirmación
    REQUIRE(rig.text("engine.version") == "Reiniciar el motor corta el audio unos segundos.");
    REQUIRE(rig.shell->alertListOpen());
    rig.shell->closeAlertList(); // cerrar la lista = cancelar (WS-253 a, desviación 3)
    CHECK(rig.text("engine.version") == kV4);
    CHECK(fake.shutdowns == 0);
    // Y se puede volver a pedir: el botón vuelve a ser «Reiniciar el motor».
    REQUIRE(rig.alerts().actionOf("engine.version") != nullptr);
    CHECK(rig.alerts().actionOf("engine.version")->text() == "Reiniciar el motor");
    // Escape cierra la lista y también cancela.
    rig.alerts().actionOf("engine.version")->onClick();
    REQUIRE(rig.text("engine.version") == "Reiniciar el motor corta el audio unos segundos.");
    CHECK(rig.shell->rack().cutsPanel().keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK_FALSE(rig.shell->alertListOpen());
    CHECK(rig.text("engine.version") == kV4);
    CHECK(fake.shutdowns == 0);
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws198c2 widget V4 restart: the window keeps running while it lasts, then the notice goes when the engine is back",
    "[ws198c2][widgets][notices][restart]")
{
    Rig rig;
    FakeRestart fake;
    fake.release = false; // `engine.shutdown` tarda: el hilo de la ventana no puede esperarlo
    fake.lockHeld = true;
    Release guard(fake);
    rig.shell->makeRestartSteps = [&] { return fake.steps(); };
    rig.versions("0.10.0-beta.20", "0.10.0-beta.21");
    rig.refresh();
    REQUIRE(rig.alerts().count() == 1);
    rig.alerts().actionOf("engine.version")->onClick();

    const auto begin = std::chrono::steady_clock::now();
    rig.alerts().actionOf("engine.version")->onClick(); // confirma: vuelve al instante
    const auto clickMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count();
    INFO("el toque tardó " << clickMs << " ms");
    CHECK(clickMs < 500);
    REQUIRE(rig.alerts().count() == 1);
    CHECK(rig.text("engine.version") == "Reiniciando el motor…");
    CHECK(rig.alerts().actionOf("engine.version") == nullptr); // sin botón de acción mientras dura
    for (int i = 0; i < 10; ++i) // la ventana sigue viva: cada vuelta del temporizador vuelve
    {
        rig.refresh();
        std::this_thread::sleep_for(5ms);
    }
    CHECK(rig.text("engine.version") == "Reiniciando el motor…");
    CHECK(fake.launches == 0);

    fake.release = true; // el motor contesta: cerrándose
    for (int i = 0; i < 200 && fake.shutdowns > 0 && rig.text("engine.version") == "Reiniciando el motor…"; ++i)
    {
        rig.refresh();
        if (i > 20)
            break;
        std::this_thread::sleep_for(5ms);
    }
    CHECK(fake.launches == 0); // el lock sigue tomado: no se lanza nada encima
    fake.lockHeld = false;
    rig.refresh();
    rig.refresh();
    CHECK(fake.launches == 1); // el motor viejo se fue: se lanza el nuevo (inyectado)
    CHECK(rig.text("engine.version") == "Reiniciando el motor…");
    // La ventana ve caer la conexión y volver: el aviso se va.
    rig.link = ConnectionStatus::Reconnecting;
    rig.refresh();
    CHECK(rig.alerts().count() == 1);
    rig.link = ConnectionStatus::Connected;
    rig.refresh();
    CHECK(rig.alerts().count() == 0);
    rig.refresh();
    CHECK(rig.alerts().count() == 0); // la misma pareja de versiones no vuelve a avisar
    CHECK(fake.launches == 1);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws198c2 widget V4 restart: a launcher that fails leaves a persistent notice and the window alive",
                 "[ws198c2][widgets][notices][restart]")
{
    Rig rig;
    FakeRestart fake;
    fake.launchOk = false;
    rig.shell->makeRestartSteps = [&] { return fake.steps(); };
    rig.versions("0.10.0-beta.20", "0.10.0-beta.21");
    rig.refresh();
    rig.alerts().actionOf("engine.version")->onClick();
    rig.alerts().actionOf("engine.version")->onClick();
    for (int i = 0; i < 100 && fake.launches == 0; ++i)
    {
        rig.refresh();
        std::this_thread::sleep_for(5ms);
    }
    rig.refresh();
    CHECK(fake.launches == 1);
    REQUIRE(rig.alerts().count() == 1);
    CHECK(rig.text("engine.version") == "El motor no ha vuelto a arrancar. Cierra BacklineDSP y ábrelo de nuevo.");
    CHECK(rig.alerts().actionOf("engine.version") == nullptr);
    CHECK(rig.alerts().queue().items()[0].sticky);
    // Sin motor no hay audio: el indicador está en ROJO (afecta al sonido) y sigue así mientras dure (WS-253 a).
    CHECK(rig.alerts().queue().items()[0].affectsSound);
    CHECK(rig.alerts().state().look == AlertsLook::Red);
    for (int i = 0; i < 20; ++i) // persistente: no se va solo
        rig.refresh();
    CHECK(rig.alerts().count() == 1);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws198c2 widget V4 restart: an engine that never releases its lock ends with the same notice",
                 "[ws198c2][widgets][notices][restart]")
{
    Rig rig;
    FakeRestart fake;
    fake.lockHeld = true; // nunca lo suelta
    rig.shell->restartOptions.waitLock = 1500ms;
    rig.shell->makeRestartSteps = [&] { return fake.steps(); };
    rig.versions("0.10.0-beta.20", "0.10.0-beta.21");
    rig.refresh();
    rig.alerts().actionOf("engine.version")->onClick();
    rig.alerts().actionOf("engine.version")->onClick();
    for (int i = 0; i < 5; ++i)
    {
        rig.refresh();
        std::this_thread::sleep_for(5ms);
    }
    CHECK(rig.text("engine.version") == "Reiniciando el motor…");
    rig.now += 2000; // pasan los 8 s (acortados a 1,5 s)
    rig.refresh();
    REQUIRE(rig.alerts().count() == 1);
    CHECK(rig.text("engine.version") == "El motor no ha vuelto a arrancar. Cierra BacklineDSP y ábrelo de nuevo.");
    CHECK(fake.launches == 0); // no se lanza otro encima de uno que sigue vivo
}

TEST_CASE_METHOD(JuceFixture,
                 "ws198c2 widget V4 restart: a new engine that the window never sees ends with the same notice",
                 "[ws198c2][widgets][notices][restart]")
{
    Rig rig;
    FakeRestart fake;
    rig.shell->restartOptions.waitReconnect = 500ms;
    rig.shell->makeRestartSteps = [&] { return fake.steps(); };
    rig.versions("0.10.0-beta.20", "0.10.0-beta.21");
    rig.refresh();
    rig.alerts().actionOf("engine.version")->onClick();
    rig.alerts().actionOf("engine.version")->onClick();
    for (int i = 0; i < 100 && fake.launches == 0; ++i)
    {
        rig.refresh();
        std::this_thread::sleep_for(5ms);
    }
    CHECK(fake.launches == 1);
    rig.link = ConnectionStatus::Reconnecting; // el viejo cayó y el nuevo no aparece
    rig.refresh();
    CHECK(rig.text("engine.version") == "Reiniciando el motor…");
    rig.now += 1000;
    rig.refresh();
    CHECK(rig.text("engine.version") == "El motor no ha vuelto a arrancar. Cierra BacklineDSP y ábrelo de nuevo.");
}

TEST_CASE_METHOD(JuceFixture,
                 "ws198c2 widget V4 restart: an engine that refuses to close keeps playing and V4 comes back",
                 "[ws198c2][widgets][notices][restart]")
{
    Rig rig;
    FakeRestart fake;
    fake.shutdownReply = static_cast<int>(ShutdownReply::Failed);
    rig.shell->makeRestartSteps = [&] { return fake.steps(); };
    rig.versions("0.10.0-beta.20", "0.10.0-beta.21");
    rig.refresh();
    rig.alerts().actionOf("engine.version")->onClick();
    rig.alerts().actionOf("engine.version")->onClick();
    for (int i = 0; i < 100 && !rig.shell->noticeVisible(); ++i)
    {
        rig.refresh();
        std::this_thread::sleep_for(5ms);
    }
    // El rechazo del cierre es el motivo de una orden: sale en la línea de motivo de la franja de modos.
    REQUIRE(rig.shell->noticeVisible());
    CHECK(rig.shell->noticeText().contains("No se pudo reiniciar el motor"));
    CHECK(rig.shell->noticeText().contains("sigue sonando"));
    CHECK(fake.launches == 0);
    rig.refresh();
    REQUIRE(rig.alerts().count() == 1);
    CHECK(rig.text("engine.version") == kV4); // se puede volver a intentar
}

TEST_CASE_METHOD(JuceFixture,
                 "ws198c2 widget: with V3 and V4 together and the list closed, no notice component touches the strips "
                 "(Normal and Touch, dark and light)",
                 "[ws198c2][widgets][notices][stack]")
{
    // WS-253 (a), CA-a4: sin cajas flotantes, V3 y V4 viven en la lista (cerrada, no pinta nada). Lo único visible es
    // el indicador «Avisos» (N7 provisional, opción P: franja de modos).
    for (const auto d : kDensities)
        for (const auto theme : {ThemeMode::Dark, ThemeMode::Light})
        {
            Rig rig(d, theme);
            rig.shell->setEngineAdopted(true);
            rig.versions("0.10.0-beta.20", "0.10.0-beta.21");
            rig.loss(3, true, 3);
            rig.refresh();
            INFO(densityName(d) << (theme == ThemeMode::Dark ? " oscuro" : " claro"));
            // Conviven (ya no hay «uno a la vez»): V3 y V4; V2 no sale junto a V3.
            REQUIRE(rig.alerts().count() == 2);
            CHECK(rig.shell->noticeCenter().size() == 2);
            CHECK_FALSE(rig.shell->alertListOpen()); // nunca se abre sola
            CHECK_FALSE(rig.shell->noticePanel().isVisible());
            CHECK_FALSE(rig.shell->noticeVisible()); // y no hay motivo en la línea
            auto& rack = rig.shell->rack();
            CHECK(rack.topBar().indicator().isVisible());
            const auto indicator =
                rack.getLocalArea(&rack.topBar().indicator(), rack.topBar().indicator().getLocalBounds());
            CHECK(rack.topBar().getBounds().contains(indicator)); // vive en la barra superior (N7 = Q)
            CHECK_FALSE(indicator.intersects(rack.modeBar().getBounds()));
            for (int i = 0; i < rack.columnCount(); ++i)
                if (auto* c = rack.column(i); c != nullptr && c->isVisible())
                    for (auto* t : {static_cast<juce::Component*>(&c->muteToggle()),
                                    static_cast<juce::Component*>(&c->soloToggle()),
                                    static_cast<juce::Component*>(&c->bypassToggle())})
                    {
                        const auto r = rack.getLocalArea(t, t->getLocalBounds());
                        if (rack.getLocalBounds().contains(r.getCentre()))
                            CHECK_FALSE(indicator.intersects(r));
                    }
        }
}
