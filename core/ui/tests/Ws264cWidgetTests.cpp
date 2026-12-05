// WS-264 (c2): widgets JUCE sin ventana, sobre MockEngine, de las dos filas ámbar nuevas (`plugin.exception` y
// `engine.internalError`: fila de la lista, indicador ámbar, nada flotante, la lista no se abre sola) y de la fila roja
// `plugin.loadFailed`, que se apaga sola cuando su plugin, visto fallido, vuelve a `Ready` o se quita. Los textos del
// motor son literales de `core/src/engine/AudioHost.cpp` y `EngineImpl.cpp` (c1). Sin escritorio real, sin
// dispositivos, sin plugins y sin entrada simulada. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "AlertsProbe.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/EngineAlertsLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <thread>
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
    explicit Rig(Density density = Density::Normal, ThemeMode theme = ThemeMode::Dark)
    {
        engine = makeEngine();
        AppShellOptions o;
        o.animate = false;
        o.autoRefresh = false;
        o.density = density;
        o.theme = theme;
        shell = std::make_unique<AppShell>(*engine, o);
        shell->setSize(1366, 768);
        shell->engineClockText = [](std::int64_t) { return std::string("19:53"); };
        shell->setInputsProvider([] { return ShellInputs{ConnectionStatus::Connected, true, {}}; });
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
    /// Un aviso del motor tal como llega de la fuente (sin refrescar después).
    void put(const std::string& code, const std::string& level, const std::string& message)
    {
        CommandOutcome o;
        o.type = "notice";
        o.result = CommandResult::NoChange;
        o.errorCode = code;
        o.message = message;
        o.level = level;
        shell->showOutcome(o);
    }
    void notice(const std::string& code, const std::string& level, const std::string& message)
    {
        put(code, level, message);
        refresh();
    }
    /// Los plugins del rack en orden (los slots de los canales).
    [[nodiscard]] std::vector<PluginId> plugins() const
    {
        std::vector<PluginId> out;
        for (const auto& channel : engine->state().channels)
            for (const auto& slot : channel.slots)
                out.push_back(slot.id);
        return out;
    }
    [[nodiscard]] const SlotView* slot(PluginId id) const
    {
        for (const auto& channel : engine->state().channels)
            for (const auto& s : channel.slots)
                if (s.id == id)
                    return &s;
        return nullptr;
    }
    /// Texto de `plugin.loadFailed` con el formato del motor (`AudioHost.cpp`, sesión que carga).
    [[nodiscard]] static std::string loadFailedText(PluginId id, const std::string& name = "Valhalla Room")
    {
        const auto pl = toString(id);
        return "No se pudo cargar " + pl + ": " + pl + " (" + name +
               ", vst3) no acepta 2 canales a 48000 Hz. Suena en seco.";
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;
};

// Los textos reales de c1 (AudioHost.cpp / EngineImpl.cpp).
const std::string kRecallWhole = "Valhalla Room dio un error interno al mostrar un valor. El recall se aplicó entero.";
const std::string kRawText = "Valhalla Room dio un error interno al mostrar un valor. Se muestra el valor sin formato.";
const std::string kSetValue =
    "Valhalla Room dio un error interno al fijar un parámetro. El parámetro conserva su valor.";
const std::string kOtherPlugin = "Reverb sala dio un error interno al mostrar un valor. El recall se aplicó entero.";
const std::string kInternalError = "El motor tuvo un error interno y sigue funcionando.";

const std::string kExceptionKey = "engine.notice.plugin.exception|";
} // namespace

// ---- CA-c6: la fila ámbar
// --------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws264c widget amber row: plugin.exception is a row, amber, nothing floating",
                 "[ws264c][widget]")
{
    for (const auto& [code, text] : std::vector<std::pair<std::string, std::string>>{
             {"plugin.exception", kRecallWhole}, {"engine.internalError", kInternalError}})
    {
        INFO(code);
        Rig rig;
        REQUIRE(rig.alerts().state().look == AlertsLook::Off);
        const auto children = rig.shell->getNumChildComponents();
        rig.notice(code, "warning", text);
        REQUIRE(rig.alerts().count() == 1);
        const auto item = rig.alerts().queue().items().at(0);
        CHECK(item.text == text); // el texto del motor, entero
        CHECK_FALSE(item.affectsSound);
        CHECK(item.active);
        CHECK(item.action.empty()); // sin botón
        CHECK(rig.alerts().state().look == AlertsLook::Amber);
        CHECK(rig.alerts().state().count == 1);
        CHECK_FALSE(rig.shell->alertListOpen()); // nunca se abre sola
        CHECK(rig.reasons().count() == 0);       // sin línea de motivo
        CHECK(rig.shell->rack().modeBar().reasonText().isEmpty());
        CHECK(rig.shell->getNumChildComponents() == children); // ningún componente flotante nuevo
        // Abrir la lista la marca vista y el indicador se apaga.
        rig.shell->openAlertList();
        rig.refresh();
        rig.shell->closeAlertList();
        rig.refresh();
        CHECK(rig.alerts().state().look == AlertsLook::Off);
        CHECK(rig.alerts().count() == 1); // la fila se queda en la lista
    }
}

TEST_CASE_METHOD(JuceFixture, "ws264c widget amber row: one row per plugin and operation, the same one twice is one",
                 "[ws264c][widget]")
{
    Rig rig;
    rig.notice("plugin.exception", "warning", kRecallWhole);
    rig.notice("plugin.exception", "warning", kRecallWhole); // el mismo texto: una
    CHECK(rig.alerts().count() == 1);
    rig.notice("plugin.exception", "warning", kOtherPlugin); // otro plugin: dos
    CHECK(rig.alerts().count() == 2);
    rig.notice("plugin.exception", "warning", kRawText); // el primer plugin, otra operación (N5): tres
    rig.notice("plugin.exception", "warning", kSetValue);
    CHECK(rig.alerts().count() == 4);
    rig.notice("engine.internalError", "warning", kInternalError);
    rig.notice("engine.internalError", "warning", kInternalError); // una sola fila fija
    CHECK(rig.alerts().count() == 5);
    CHECK(rig.alerts().state().look == AlertsLook::Amber);
    CHECK_FALSE(rig.shell->noticeCenter().hasActiveFailure()); // ninguna es un fallo que afecte al sonido
}

TEST_CASE_METHOD(JuceFixture, "ws264c widget amber row: both densities and themes", "[ws264c][widget]")
{
    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto theme : {ThemeMode::Dark, ThemeMode::Light})
        {
            Rig rig(density, theme);
            rig.notice("plugin.exception", "warning", kRecallWhole);
            CHECK(rig.alerts().state().look == AlertsLook::Amber);
            CHECK_FALSE(rig.shell->alertListOpen());
        }
}

// ---- CA-c7: SHOW
// ------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws264c show mode: the same row and the same amber indicator, nothing more",
                 "[ws264c][widget]")
{
    Rig rig;
    rig.shell->rack().topBar().onShowMode(true);
    rig.refresh();
    REQUIRE(rig.engine->state().showMode);
    const auto children = rig.shell->getNumChildComponents();
    rig.notice("plugin.exception", "warning", kRecallWhole);
    rig.notice("engine.internalError", "warning", kInternalError);
    CHECK(rig.alerts().count() == 2);
    CHECK(rig.alerts().state().look == AlertsLook::Amber);
    CHECK_FALSE(rig.shell->alertListOpen());
    CHECK(rig.reasons().count() == 0);
    CHECK(rig.shell->getNumChildComponents() == children);
    rig.shell->rack().topBar().onShowMode(false);
    rig.refresh();
    CHECK(rig.alerts().count() == 2); // quitar SHOW no cambia nada
    CHECK(rig.alerts().state().look == AlertsLook::Amber);
    CHECK_FALSE(rig.shell->alertListOpen());
    CHECK(rig.reasons().count() == 0);
}

// ---- CA-c8: de la sesión --------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws264c session scope: plugin.exception leaves with the session, engine.internalError stays",
                 "[ws264c][widget]")
{
    Rig rig;
    rig.notice("plugin.exception", "warning", kRecallWhole);
    rig.notice("engine.internalError", "warning", kInternalError);
    REQUIRE(rig.alerts().count() == 2);
    std::this_thread::sleep_for(5ms);
    // Un aviso de la sesión nueva llega ANTES que el estado que cuenta el cambio de sesión: se conserva.
    rig.put("plugin.exception", "warning", kOtherPlugin);
    (void)rig.engine->newSession();
    rig.refresh();
    CHECK_FALSE(rig.alerts().has(engineAlertKey("plugin.exception", kRecallWhole)));
    CHECK(rig.alerts().has(engineAlertKey("plugin.exception", kOtherPlugin)));
    CHECK(rig.alerts().has(engineAlertKey("engine.internalError", kInternalError)));
    // Otra sesión más: lo «nuevo» ya es viejo y se va; lo del motor se queda.
    std::this_thread::sleep_for(5ms);
    (void)rig.engine->newSession();
    rig.refresh();
    CHECK_FALSE(rig.alerts().has(engineAlertKey("plugin.exception", kOtherPlugin)));
    CHECK(rig.alerts().has(engineAlertKey("engine.internalError", kInternalError)));
}

// ---- CA-c9: plugin.loadFailed se apaga sola -------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws264c load failed resolves on ready: the row stays in the list without red",
                 "[ws264c][widget]")
{
    Rig rig;
    const auto ids = rig.plugins();
    REQUIRE(!ids.empty());
    const auto id = ids[0];
    const auto text = Rig::loadFailedText(id);
    const auto key = engineAlertKey("plugin.loadFailed", text);
    rig.engine->setSlotInstance(id, SlotInstance::LoadFailed);
    rig.refresh();
    rig.notice("plugin.loadFailed", "error", text);
    REQUIRE(rig.alerts().has(key));
    CHECK(rig.alerts().state().look == AlertsLook::Red);
    {
        const auto* n = rig.shell->noticeCenter().find(key);
        REQUIRE(n != nullptr);
        CHECK(n->active);
        CHECK(n->affectsSound); // la hora va en rojo: `affectsSound && active`
    }
    // Sigue fallido: se queda.
    rig.refresh();
    CHECK(rig.shell->noticeCenter().find(key)->active);
    // Vuelve a `Ready`: la fila queda en la lista, sin rojo.
    rig.engine->setSlotInstance(id, SlotInstance::Ready);
    rig.refresh();
    REQUIRE(rig.alerts().has(key));
    const auto* n = rig.shell->noticeCenter().find(key);
    CHECK_FALSE(n->active);
    CHECK_FALSE((n->affectsSound && n->active)); // la hora deja de ir en rojo
    CHECK_FALSE(rig.shell->noticeCenter().hasActiveFailure());
    CHECK(rig.alerts().state().look != AlertsLook::Red);
    CHECK(rig.slot(id)->instance == SlotInstance::Ready); // la tarjeta recuperada
    CHECK(rig.alerts().count() == 1);
    CHECK_FALSE(rig.shell->alertListOpen());
}

// ---- CA-c10: cuándo NO se apaga
// --------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws264c load failed not resolved when: still failed, race, other plugin",
                 "[ws264c][widget]")
{
    Rig rig;
    const auto ids = rig.plugins();
    REQUIRE(ids.size() >= 2);
    const auto a = ids[0];
    const auto b = ids[1];
    const auto keyA = engineAlertKey("plugin.loadFailed", Rig::loadFailedText(a));
    const auto active = [&](const std::string& key)
    {
        const auto* n = rig.shell->noticeCenter().find(key);
        return n != nullptr && n->active;
    };
    // (a) sigue en LoadFailed
    rig.engine->setSlotInstance(a, SlotInstance::LoadFailed);
    rig.refresh();
    rig.notice("plugin.loadFailed", "error", Rig::loadFailedText(a));
    for (int i = 0; i < 3; ++i)
        rig.refresh();
    CHECK(active(keyA));
    // (c) otro plugin: `b` fallido y recuperado no apaga la fila de `a`
    rig.engine->setSlotInstance(b, SlotInstance::LoadFailed);
    rig.refresh();
    rig.engine->setSlotInstance(b, SlotInstance::Ready);
    rig.refresh();
    CHECK(active(keyA));
    // (d) otros códigos del mismo plugin no se tocan
    rig.notice("plugin.nonFinite", "warning", "Valhalla Room entrega muestras NaN o infinitas: el motor las silencia");
    rig.notice("plugin.stateRejected", "warning", "Valhalla Room rechazó su estado guardado: arranca con sus valores");
    rig.engine->setSlotInstance(a, SlotInstance::Ready);
    rig.refresh();
    CHECK_FALSE(active(keyA)); // ésta sí
    const auto* nf = rig.shell->noticeCenter().find(
        engineAlertKey("plugin.nonFinite", "Valhalla Room entrega muestras NaN o infinitas: el motor las silencia"));
    REQUIRE(nf != nullptr);
    CHECK(nf->active);
    CHECK(nf->affectsSound);
    const auto* sr = rig.shell->noticeCenter().find(
        engineAlertKey("plugin.stateRejected", "Valhalla Room rechazó su estado guardado: arranca con sus valores"));
    REQUIRE(sr != nullptr);
    CHECK(sr->active);
    CHECK(rig.alerts().state().look == AlertsLook::Red); // siguen los dos rojos
}

TEST_CASE_METHOD(JuceFixture, "ws264c load failed not resolved when: the notice arrives before the state",
                 "[ws264c][widget]")
{
    // (b) el aviso llega con el slot aún `Ready`: no se apaga hasta haberlo visto fallido.
    Rig rig;
    const auto id = rig.plugins().at(0);
    const auto key = engineAlertKey("plugin.loadFailed", Rig::loadFailedText(id));
    rig.notice("plugin.loadFailed", "error", Rig::loadFailedText(id));
    for (int i = 0; i < 4; ++i)
        rig.refresh();
    REQUIRE(rig.shell->noticeCenter().find(key) != nullptr);
    CHECK(rig.shell->noticeCenter().find(key)->active);
    CHECK(rig.alerts().state().look == AlertsLook::Red);
    // El estado lo cuenta después y entonces sí se apaga al recuperarse.
    rig.engine->setSlotInstance(id, SlotInstance::LoadFailed);
    rig.refresh();
    CHECK(rig.shell->noticeCenter().find(key)->active);
    rig.engine->setSlotInstance(id, SlotInstance::Ready);
    rig.refresh();
    CHECK_FALSE(rig.shell->noticeCenter().find(key)->active);
}

TEST_CASE_METHOD(JuceFixture, "ws264c load failed not resolved when: a text without plN never goes off by itself",
                 "[ws264c][widget]")
{
    // (e) los textos de WS-253 («EQ voz no se pudo cargar…») no llevan `plN`.
    Rig rig;
    const auto id = rig.plugins().at(0);
    const std::string text = "EQ voz no se pudo cargar: falta un archivo. Suena en seco.";
    rig.engine->setSlotInstance(id, SlotInstance::LoadFailed);
    rig.refresh();
    rig.notice("plugin.loadFailed", "error", text);
    rig.engine->setSlotInstance(id, SlotInstance::Ready);
    rig.refresh();
    rig.refresh();
    CHECK(rig.shell->noticeCenter().find(engineAlertKey("plugin.loadFailed", text))->active);
    CHECK(rig.alerts().state().look == AlertsLook::Red);
}

TEST_CASE_METHOD(JuceFixture, "ws264c load failed not resolved when: it fails again with the same text",
                 "[ws264c][widget]")
{
    // (f) vuelve a fallar con el mismo texto: la fila vuelve a estar vigente, roja y sin ver; y se apaga otra vez.
    Rig rig;
    const auto id = rig.plugins().at(0);
    const auto text = Rig::loadFailedText(id);
    const auto key = engineAlertKey("plugin.loadFailed", text);
    rig.engine->setSlotInstance(id, SlotInstance::LoadFailed);
    rig.refresh();
    rig.notice("plugin.loadFailed", "error", text);
    rig.engine->setSlotInstance(id, SlotInstance::Ready);
    rig.refresh();
    REQUIRE_FALSE(rig.shell->noticeCenter().find(key)->active);
    rig.shell->openAlertList(); // la fila resuelta, vista
    rig.refresh();
    rig.shell->closeAlertList();
    rig.refresh();
    REQUIRE(rig.shell->noticeCenter().find(key)->seen);
    // Segundo fallo.
    rig.engine->setSlotInstance(id, SlotInstance::LoadFailed);
    rig.refresh();
    rig.notice("plugin.loadFailed", "error", text);
    {
        const auto* n = rig.shell->noticeCenter().find(key);
        REQUIRE(n != nullptr);
        CHECK(n->active);
        CHECK(n->affectsSound);
        CHECK_FALSE(n->seen);
        CHECK(rig.alerts().state().look == AlertsLook::Red);
    }
    // Y se apaga otra vez al recuperarse.
    rig.engine->setSlotInstance(id, SlotInstance::Ready);
    rig.refresh();
    CHECK_FALSE(rig.shell->noticeCenter().find(key)->active);
    CHECK(rig.alerts().state().look != AlertsLook::Red);
    CHECK(rig.alerts().count() == 1); // una sola fila, no se duplicó
}

TEST_CASE_METHOD(JuceFixture, "ws264c load failed resolves on ready: also when the plugin is removed",
                 "[ws264c][widget]")
{
    // Decisión 3 del proyecto (§7): sólo `plugin.loadFailed`, visto fallido y luego ausente.
    Rig rig;
    const auto id = rig.plugins().at(0);
    const auto text = Rig::loadFailedText(id);
    const auto key = engineAlertKey("plugin.loadFailed", text);
    const std::string sr = "Valhalla Room rechazó su estado guardado: arranca con sus valores";
    rig.engine->setSlotInstance(id, SlotInstance::LoadFailed);
    rig.refresh();
    rig.notice("plugin.loadFailed", "error", text);
    rig.notice("plugin.stateRejected", "warning", sr);
    REQUIRE(rig.engine->removePlugin(id) == CommandResult::Ok);
    rig.refresh();
    REQUIRE(rig.slot(id) == nullptr);
    CHECK_FALSE(rig.shell->noticeCenter().find(key)->active);
    CHECK(rig.shell->noticeCenter().find(engineAlertKey("plugin.stateRejected", sr))->active); // otro código: intacto
}

TEST_CASE_METHOD(JuceFixture,
                 "ws264c load failed not resolved when: a plugin that was never seen failed is not removed-resolved",
                 "[ws264c][widget]")
{
    // Quitar un plugin cuya fila nunca se vio fallida (aviso adelantado al estado) no la apaga.
    Rig rig;
    const auto id = rig.plugins().at(0);
    const auto key = engineAlertKey("plugin.loadFailed", Rig::loadFailedText(id));
    rig.notice("plugin.loadFailed", "error", Rig::loadFailedText(id));
    REQUIRE(rig.engine->removePlugin(id) == CommandResult::Ok);
    rig.refresh();
    CHECK(rig.shell->noticeCenter().find(key)->active);
}
