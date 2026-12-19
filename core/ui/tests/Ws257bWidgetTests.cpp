// WS-257 (b): widgets JUCE sin ventana, sobre MockEngine, de las filas rojas de plugin y de canal con sujeto (`nodeId`
// / `channelId`): se apagan (aspecto «resuelto» de WS-253, sin cambio de aspecto) cuando, ya vistas, el plugin o el
// canal se quita o se sustituye; carga y catálogo, también al recuperarse; y de los textos de `solo.cleared` por causa.
// Sin escritorio real, sin dispositivos, sin plugins y sin entrada simulada. Nombres de TEST_CASE sólo ASCII
// (ctest/Windows).

#include "AlertsProbe.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/EngineAlertsLogic.h"
#include "backlinedsp/ui/rack/ListenLogic.h"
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
    /// Un aviso del motor tal como llega de la fuente, con su sujeto (sin refrescar después).
    void put(const std::string& code, const std::string& level, const std::string& message, PluginId plugin = {},
             ChannelId channel = {}, const std::string& reason = {})
    {
        CommandOutcome o;
        o.type = "notice";
        o.result = CommandResult::NoChange;
        o.errorCode = code;
        o.message = message;
        o.level = level;
        o.plugin = plugin;
        o.channel = channel;
        o.reason = reason;
        shell->showOutcome(o);
    }
    void notice(const std::string& code, const std::string& level, const std::string& message, PluginId plugin = {},
                ChannelId channel = {}, const std::string& reason = {})
    {
        put(code, level, message, plugin, channel, reason);
        refresh();
    }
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
    [[nodiscard]] ChannelId channelOf(PluginId id) const
    {
        for (const auto& channel : engine->state().channels)
            for (const auto& s : channel.slots)
                if (s.id == id)
                    return channel.id;
        return {};
    }
    [[nodiscard]] const CenterNotice* row(const std::string& key) const
    {
        return shell->noticeCenter().find(key);
    }
    [[nodiscard]] bool active(const std::string& key) const
    {
        const auto* n = row(key);
        return n != nullptr && n->active;
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;
};

const std::string kLoadFailed = "No se pudo cargar Valhalla Room: no acepta 2 canales a 48000 Hz. Suena en seco.";
const std::string kNotInCatalog = "Valhalla Room no está en el catálogo de plugins de esta máquina. Suena en seco. "
                                  "Escanea los plugins o sustitúyelo.";
const std::string kMissing = "Falta Valhalla Room (VST3); se conservan su estado y sus parámetros";
const std::string kStateRejected = "Valhalla Room rechazó su estado guardado: arranca con sus valores por defecto.";
const std::string kNonFinite = "Valhalla Room entrega muestras NaN o infinitas: el motor las silencia.";
const std::string kChannelRejected = "Voz no suena: no se pudo montar en el motor.";

struct Case
{
    std::string code;
    std::string level;
    std::string text;
    SlotInstance failing; ///< el estado con el que el fallo se ve (`Ready` = no hay estado de fallo)
};

const std::vector<Case>& pluginCases()
{
    static const std::vector<Case> cases = {
        {"plugin.loadFailed", "error", kLoadFailed, SlotInstance::LoadFailed},
        {"plugin.notInCatalog", "warning", kNotInCatalog, SlotInstance::NotInCatalog},
        {"session.pluginMissing", "warning", kMissing, SlotInstance::NotInCatalog},
        {"plugin.stateRejected", "warning", kStateRejected, SlotInstance::Ready},
        {"plugin.nonFinite", "warning", kNonFinite, SlotInstance::Ready}};
    return cases;
}
} // namespace

// ---- CA-b4: quitar el plugin o el canal
// ------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws257b widget removed: every red plugin row goes off when its plugin is removed",
                 "[ws257b][widget]")
{
    for (const auto& c : pluginCases())
    {
        INFO(c.code);
        Rig rig;
        const auto id = rig.plugins().at(0);
        const auto key = engineAlertKey(c.code, c.text, toString(id));
        rig.engine->setSlotInstance(id, c.failing);
        rig.refresh();
        rig.notice(c.code, c.level, c.text, id);
        REQUIRE(rig.alerts().has(key));
        {
            const auto* n = rig.row(key);
            CHECK(n->active);
            CHECK(n->affectsSound); // rojo mientras vigente
        }
        CHECK(rig.alerts().state().look == AlertsLook::Red);
        CHECK(rig.shell->noticeCenter().hasActiveFailure());
        rig.refresh(); // sigue ahí: se queda
        CHECK(rig.active(key));
        REQUIRE(rig.engine->removePlugin(id) == CommandResult::Ok);
        rig.refresh();
        REQUIRE(rig.slot(id) == nullptr);
        REQUIRE(rig.alerts().has(key)); // la fila sigue en la lista
        const auto* n = rig.row(key);
        CHECK_FALSE(n->active);
        CHECK_FALSE((n->affectsSound && n->active)); // la hora deja de ir en rojo
        CHECK_FALSE(rig.shell->noticeCenter().hasActiveFailure());
        CHECK(rig.alerts().state().look != AlertsLook::Red); // el indicador, sin rojo
        CHECK(rig.alerts().count() == 1);
        CHECK_FALSE(rig.shell->alertListOpen());
    }
}

TEST_CASE_METHOD(JuceFixture, "ws257b widget removed: a rejected channel row goes off when the channel is removed",
                 "[ws257b][widget]")
{
    Rig rig;
    const auto channel = rig.engine->state().channels.at(0).id;
    const auto key = engineAlertKey("audio.channelRejected", kChannelRejected, toString(channel));
    rig.notice("audio.channelRejected", "error", kChannelRejected, {}, channel);
    REQUIRE(rig.alerts().has(key));
    CHECK(rig.alerts().state().look == AlertsLook::Red);
    for (int i = 0; i < 3; ++i)
        rig.refresh();
    CHECK(rig.active(key)); // el canal sigue ahí
    REQUIRE(rig.engine->removeChannel(channel) == CommandResult::Ok);
    rig.refresh();
    REQUIRE(rig.alerts().has(key));
    const auto* n = rig.row(key);
    CHECK_FALSE(n->active);
    CHECK_FALSE((n->affectsSound && n->active));
    CHECK_FALSE(rig.shell->noticeCenter().hasActiveFailure());
    CHECK(rig.alerts().state().look != AlertsLook::Red);
}

// ---- CA-b5: recuperarse ---------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws257b widget recovered: loadFailed in every failed state goes off on Ready",
                 "[ws257b][widget]")
{
    for (const auto failed :
         {SlotInstance::LoadFailed, SlotInstance::LayoutUnsupported, SlotInstance::FormatUnavailable})
    {
        Rig rig;
        const auto id = rig.plugins().at(0);
        const auto key = engineAlertKey("plugin.loadFailed", kLoadFailed, toString(id));
        rig.engine->setSlotInstance(id, failed);
        rig.refresh();
        rig.notice("plugin.loadFailed", "error", kLoadFailed, id);
        REQUIRE(rig.active(key));
        CHECK(rig.alerts().state().look == AlertsLook::Red);
        rig.engine->setSlotInstance(id, SlotInstance::Ready);
        rig.refresh();
        REQUIRE(rig.alerts().has(key));
        CHECK_FALSE(rig.active(key));
        CHECK(rig.alerts().state().look != AlertsLook::Red);
        CHECK(rig.slot(id) != nullptr); // la tarjeta sigue: se recuperó, no se quitó
    }
}

TEST_CASE_METHOD(JuceFixture, "ws257b widget recovered: notInCatalog and pluginMissing go off when the plugin is Ready",
                 "[ws257b][widget]")
{
    for (const auto& c : {pluginCases().at(1), pluginCases().at(2)})
    {
        INFO(c.code);
        Rig rig;
        const auto id = rig.plugins().at(0);
        const auto key = engineAlertKey(c.code, c.text, toString(id));
        rig.engine->setSlotInstance(id, SlotInstance::NotInCatalog);
        rig.refresh();
        rig.notice(c.code, c.level, c.text, id);
        REQUIRE(rig.active(key));
        rig.engine->setSlotInstance(id, SlotInstance::Ready);
        rig.refresh();
        CHECK_FALSE(rig.active(key));
        CHECK(rig.alerts().state().look != AlertsLook::Red);
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws257b widget recovered: stateRejected and nonFinite do not go off on Ready, only removed",
                 "[ws257b][widget]")
{
    for (const auto& c : {pluginCases().at(3), pluginCases().at(4)})
    {
        INFO(c.code);
        Rig rig;
        const auto id = rig.plugins().at(0);
        const auto key = engineAlertKey(c.code, c.text, toString(id));
        rig.notice(c.code, c.level, c.text, id);
        rig.engine->setSlotInstance(id, SlotInstance::Loading);
        rig.refresh();
        rig.engine->setSlotInstance(id, SlotInstance::Ready);
        for (int i = 0; i < 3; ++i)
            rig.refresh();
        CHECK(rig.active(key)); // `Ready` no los apaga
        CHECK(rig.alerts().state().look == AlertsLook::Red);
        REQUIRE(rig.engine->removePlugin(id) == CommandResult::Ok);
        rig.refresh();
        CHECK_FALSE(rig.active(key)); // quitarlos, sí
    }
}

TEST_CASE_METHOD(JuceFixture, "ws257b widget recovered: a rejected channel does not go off while it is there",
                 "[ws257b][widget]")
{
    Rig rig;
    const auto channel = rig.engine->state().channels.at(0).id;
    const auto key = engineAlertKey("audio.channelRejected", kChannelRejected, toString(channel));
    rig.notice("audio.channelRejected", "error", kChannelRejected, {}, channel);
    for (int i = 0; i < 4; ++i)
        rig.refresh();
    CHECK(rig.active(key));
}

// ---- CA-b6: cuándo NO se apaga --------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws257b widget not resolved when: the notice arrives before the state that holds it",
                 "[ws257b][widget]")
{
    // (a) un plugin que ya no está cuando llega el aviso nunca se vio fallido: se queda hasta otra sesión (riesgo 1).
    Rig rig;
    const auto id = rig.plugins().at(0);
    const auto key = engineAlertKey("plugin.loadFailed", kLoadFailed, toString(id));
    rig.notice("plugin.loadFailed", "error", kLoadFailed, id); // el estado aún dice `Ready`
    for (int i = 0; i < 4; ++i)
        rig.refresh();
    CHECK(rig.active(key));
    // El estado lo cuenta después: ahora sí se apaga al recuperarse.
    rig.engine->setSlotInstance(id, SlotInstance::LoadFailed);
    rig.refresh();
    CHECK(rig.active(key));
    rig.engine->setSlotInstance(id, SlotInstance::Ready);
    rig.refresh();
    CHECK_FALSE(rig.active(key));
}

TEST_CASE_METHOD(JuceFixture, "ws257b widget not resolved when: another plugin is removed or recovers",
                 "[ws257b][widget]")
{
    // (b)
    Rig rig;
    const auto ids = rig.plugins();
    REQUIRE(ids.size() >= 2);
    const auto a = ids[0];
    const auto b = ids[1];
    const auto keyA = engineAlertKey("plugin.nonFinite", kNonFinite, toString(a));
    const auto keyLoad = engineAlertKey("plugin.loadFailed", kLoadFailed, toString(a));
    rig.engine->setSlotInstance(a, SlotInstance::LoadFailed);
    rig.refresh();
    rig.notice("plugin.nonFinite", "warning", kNonFinite, a);
    rig.notice("plugin.loadFailed", "error", kLoadFailed, a);
    rig.engine->setSlotInstance(b, SlotInstance::LoadFailed); // otro plugin cae y se recupera
    rig.refresh();
    rig.engine->setSlotInstance(b, SlotInstance::Ready);
    rig.refresh();
    REQUIRE(rig.engine->removePlugin(b) == CommandResult::Ok);
    rig.refresh();
    CHECK(rig.active(keyA));
    CHECK(rig.active(keyLoad));
    CHECK(rig.alerts().state().look == AlertsLook::Red);
}

TEST_CASE_METHOD(JuceFixture, "ws257b widget not resolved when: the plugin moves to another channel",
                 "[ws257b][widget]")
{
    // (c) mismo id, otro canal: la fila le sigue.
    Rig rig;
    const auto id = rig.plugins().at(0);
    const auto origin = rig.channelOf(id);
    ChannelId destination;
    for (const auto& channel : rig.engine->state().channels)
        if (channel.id != origin)
        {
            destination = channel.id;
            break;
        }
    REQUIRE(destination.isValid());
    const auto key = engineAlertKey("plugin.nonFinite", kNonFinite, toString(id));
    rig.notice("plugin.nonFinite", "warning", kNonFinite, id);
    rig.refresh();
    REQUIRE(rig.active(key));
    REQUIRE(rig.engine->movePlugin(id, destination, 0) == CommandResult::Ok);
    rig.refresh();
    REQUIRE(rig.slot(id) != nullptr);
    CHECK(rig.channelOf(id) == destination);
    CHECK(rig.active(key));
    CHECK(rig.alerts().state().look == AlertsLook::Red);
}

TEST_CASE_METHOD(JuceFixture, "ws257b widget not resolved when: seen failed that goes to Loading or NotInCatalog",
                 "[ws257b][widget]")
{
    // (d) cubre el H1 de WS-271: un plugin visto fallido que pasa a `Loading` o `NotInCatalog` deja la fila vigente.
    for (const auto other : {SlotInstance::Loading, SlotInstance::NotInCatalog})
    {
        Rig rig;
        const auto id = rig.plugins().at(0);
        const auto key = engineAlertKey("plugin.loadFailed", kLoadFailed, toString(id));
        rig.engine->setSlotInstance(id, SlotInstance::LoadFailed);
        rig.refresh();
        rig.notice("plugin.loadFailed", "error", kLoadFailed, id);
        rig.engine->setSlotInstance(id, other);
        for (int i = 0; i < 3; ++i)
            rig.refresh();
        CHECK(rig.active(key));
        CHECK(rig.alerts().state().look == AlertsLook::Red);
        rig.engine->setSlotInstance(id, SlotInstance::Ready); // y al final sí se recupera
        rig.refresh();
        CHECK_FALSE(rig.active(key));
    }
}

TEST_CASE_METHOD(JuceFixture, "ws257b widget not resolved when: a notice without subject is not tracked",
                 "[ws257b][widget]")
{
    // (e) un motor anterior no manda sujeto: stateRejected, nonFinite y channelRejected no se apagan al quitar nada.
    Rig rig;
    const auto id = rig.plugins().at(0);
    const auto channel = rig.channelOf(id);
    rig.notice("plugin.stateRejected", "warning", kStateRejected);
    rig.notice("plugin.nonFinite", "warning", kNonFinite);
    rig.notice("audio.channelRejected", "error", kChannelRejected);
    CHECK(rig.alerts().count() == 3);
    REQUIRE(rig.engine->removePlugin(id) == CommandResult::Ok);
    rig.refresh();
    REQUIRE(rig.engine->removeChannel(channel) == CommandResult::Ok);
    rig.refresh();
    CHECK(rig.active(engineAlertKey("plugin.stateRejected", kStateRejected)));
    CHECK(rig.active(engineAlertKey("plugin.nonFinite", kNonFinite)));
    CHECK(rig.active(engineAlertKey("audio.channelRejected", kChannelRejected)));
    CHECK(rig.alerts().state().look == AlertsLook::Red);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws257b widget not resolved when: it fails again, red and unseen, and needs to be seen again",
                 "[ws257b][widget]")
{
    // (f)
    Rig rig;
    const auto id = rig.plugins().at(0);
    const auto key = engineAlertKey("plugin.loadFailed", kLoadFailed, toString(id));
    rig.engine->setSlotInstance(id, SlotInstance::LoadFailed);
    rig.refresh();
    rig.notice("plugin.loadFailed", "error", kLoadFailed, id);
    rig.engine->setSlotInstance(id, SlotInstance::Ready);
    rig.refresh();
    REQUIRE_FALSE(rig.active(key));
    rig.shell->openAlertList(); // la fila resuelta, vista
    rig.refresh();
    rig.shell->closeAlertList();
    rig.refresh();
    REQUIRE(rig.row(key)->seen);
    // Segundo fallo del mismo plugin con OTRO texto: la misma fila (una sola), vigente, roja y sin ver.
    const std::string other =
        "No se pudo cargar Valhalla Room: el formato vst3 no está disponible aquí. Suena en seco.";
    rig.engine->setSlotInstance(id, SlotInstance::FormatUnavailable);
    rig.refresh();
    rig.notice("plugin.loadFailed", "error", other, id);
    {
        const auto* n = rig.row(key);
        REQUIRE(n != nullptr);
        CHECK(n->active);
        CHECK(n->affectsSound);
        CHECK_FALSE(n->seen);
        CHECK(n->text == other);
        CHECK(rig.alerts().state().look == AlertsLook::Red);
        CHECK(rig.alerts().count() == 1); // una fila, no dos
    }
    // Y vuelve a exigir verlo: ahora el plugin está `Ready` sin haberlo visto fallido otra vez -> se queda.
    rig.engine->setSlotInstance(id, SlotInstance::Ready);
    rig.refresh();
    CHECK_FALSE(rig.active(key)); // lo vio fallido (FormatUnavailable) y se recuperó
    // Tercer fallo cuando el estado aún no lo cuenta: no se apaga sola.
    rig.notice("plugin.loadFailed", "error", other, id);
    for (int i = 0; i < 3; ++i)
        rig.refresh();
    CHECK(rig.active(key));
}

TEST_CASE_METHOD(JuceFixture, "ws257b widget not resolved when: two plugins with the same name are two rows",
                 "[ws257b][widget]")
{
    Rig rig;
    const auto ids = rig.plugins();
    REQUIRE(ids.size() >= 2);
    rig.notice("plugin.stateRejected", "warning", kStateRejected, ids[0]);
    rig.notice("plugin.stateRejected", "warning", kStateRejected, ids[1]); // el mismo texto
    CHECK(rig.alerts().count() == 2);
    REQUIRE(rig.engine->removePlugin(ids[0]) == CommandResult::Ok);
    rig.refresh();
    CHECK_FALSE(rig.active(engineAlertKey("plugin.stateRejected", kStateRejected, toString(ids[0]))));
    CHECK(rig.active(engineAlertKey("plugin.stateRejected", kStateRejected, toString(ids[1]))));
}

TEST_CASE_METHOD(JuceFixture, "ws257b widget not resolved when: a replaced plugin resolves its row", "[ws257b][widget]")
{
    // El mismo id con otro `uid` (`plugin.replace`): la fila del plugin anterior se apaga.
    Rig rig;
    const auto id = rig.plugins().at(0);
    const auto key = engineAlertKey("plugin.stateRejected", kStateRejected, toString(id));
    rig.notice("plugin.stateRejected", "warning", kStateRejected, id);
    rig.refresh();
    REQUIRE(rig.active(key));
    PluginRef with;
    with.format = PluginFormatId::Clap;
    with.uid = "otro-plugin-uid";
    with.name = "Otro plugin";
    REQUIRE(rig.engine->replacePlugin(id, with) == CommandResult::Ok);
    rig.refresh();
    REQUIRE(rig.slot(id) != nullptr);
    CHECK_FALSE(rig.active(key));
}

TEST_CASE_METHOD(JuceFixture, "ws257b widget legacy: a loadFailed without nodeId still goes off by the plN of its text",
                 "[ws257b][widget]")
{
    // Respaldo (decisión 3): motor anterior, texto con `plN`. El resto de los códigos, sin sujeto, no se apaga.
    Rig rig;
    const auto id = rig.plugins().at(0);
    const auto text = "No se pudo cargar " + toString(id) + ": " + toString(id) +
                      " (Valhalla Room, vst3) no acepta 2 canales a 48000 Hz. Suena en seco.";
    const auto key = engineAlertKey("plugin.loadFailed", text);
    rig.engine->setSlotInstance(id, SlotInstance::LoadFailed);
    rig.refresh();
    rig.notice("plugin.loadFailed", "error", text);
    REQUIRE(rig.active(key));
    rig.engine->setSlotInstance(id, SlotInstance::Ready);
    rig.refresh();
    CHECK_FALSE(rig.active(key));
}

TEST_CASE_METHOD(JuceFixture, "ws257b widget both densities and themes: the resolved row looks the same",
                 "[ws257b][widget]")
{
    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto theme : {ThemeMode::Dark, ThemeMode::Light})
        {
            Rig rig(density, theme);
            const auto id = rig.plugins().at(0);
            const auto key = engineAlertKey("plugin.nonFinite", kNonFinite, toString(id));
            rig.notice("plugin.nonFinite", "warning", kNonFinite, id);
            CHECK(rig.alerts().state().look == AlertsLook::Red);
            REQUIRE(rig.engine->removePlugin(id) == CommandResult::Ok);
            rig.refresh();
            CHECK_FALSE(rig.active(key));
            CHECK(rig.alerts().state().look != AlertsLook::Red);
            CHECK_FALSE(rig.shell->alertListOpen());
        }
}

// ---- CA-b7: solo.cleared por causa ----------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws257b widget solo cleared: each cause says its text, the rest are generic",
                 "[ws257b][widget]")
{
    const std::vector<std::pair<std::string, std::string>> expected = {
        {"listenOutputsChanged", "Se han quitado los solos: la salida de escucha cambi\xC3\xB3 o se quit\xC3\xB3."},
        {"deviceChanged",
         "Se han quitado los solos: el dispositivo de audio cambi\xC3\xB3 o dej\xC3\xB3 de estar disponible."},
        {"", listen::soloClearedText()},
        {"listenChanged", listen::soloClearedText()},
        {"otra", listen::soloClearedText()}};
    for (const auto& [reason, text] : expected)
    {
        INFO(reason);
        Rig rig;
        rig.notice("solo.cleared", "warning", "texto del motor, no se usa", {}, {}, reason);
        REQUIRE(rig.alerts().count() == 1);
        const auto item = rig.alerts().queue().items().at(0);
        CHECK(item.key == "solo.cleared");
        CHECK(item.text == text);
        CHECK(item.sticky);
        CHECK(rig.alerts().state().look == AlertsLook::Amber);
        CHECK_FALSE(rig.shell->alertListOpen());
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws257b widget solo cleared: a second cause is the same row, with the new text and unseen",
                 "[ws257b][widget]")
{
    Rig rig;
    rig.notice("solo.cleared", "warning", "x", {}, {}, "listenOutputsChanged");
    rig.shell->openAlertList(); // vista
    rig.refresh();
    rig.shell->closeAlertList();
    rig.refresh();
    REQUIRE(rig.row("solo.cleared")->seen);
    std::this_thread::sleep_for(5ms);
    rig.notice("solo.cleared", "warning", "x", {}, {}, "deviceChanged");
    REQUIRE(rig.alerts().count() == 1); // una sola fila
    const auto* n = rig.row("solo.cleared");
    CHECK(n->text ==
          "Se han quitado los solos: el dispositivo de audio cambi\xC3\xB3 o dej\xC3\xB3 de estar disponible.");
    CHECK_FALSE(n->seen);
    CHECK(rig.alerts().state().look == AlertsLook::Amber);
    // El mismo texto otra vez no la duplica.
    rig.notice("solo.cleared", "warning", "x", {}, {}, "deviceChanged");
    CHECK(rig.alerts().count() == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws257b widget solo cleared: the button still goes to Channels Device",
                 "[ws257b][widget]")
{
    Rig rig;
    rig.notice("solo.cleared", "warning", "x", {}, {}, "deviceChanged");
    REQUIRE(rig.alerts().actionOf("solo.cleared") != nullptr);
    CHECK(rig.alerts().actionOf("solo.cleared")->getTitle().contains(juce::String::fromUTF8("Dispositivo")));
    CHECK_FALSE(rig.shell->rack().ioVisible());
    rig.alerts().actionOf("solo.cleared")->onClick();
    rig.refresh();
    CHECK(rig.shell->rack().ioVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws257b help: the solo cleared notice names both causes", "[ws257b][help][widget]")
{
    const auto* entry = help::find("notice.solo-cleared");
    REQUIRE(entry != nullptr);
    const std::string text(entry->text);
    CHECK(text.find("cambi\xC3\xB3 la salida de escucha o el dispositivo de audio") != std::string::npos);
    CHECK(text.find("Canales \xE2\x80\xBA Dispositivo") != std::string::npos);
}

// ---- WS-271 (c): el rótulo de la tarjeta en fallo y los tests de la interfaz que faltaban ---------------------------

namespace
{
PluginCardModel failedCard(CardState state = CardState::Failed)
{
    PluginCardModel m;
    m.name = "Dinamica voz";
    m.format = "VST3";
    m.vendor = "Acme";
    m.latencyMs = 0.6;
    m.state = state;
    m.family = PluginFamily::Dynamics;
    m.eye = EyeStatus::Closed;
    return m;
}

int metaWidth(const std::string& text, Density density)
{
    const auto font = FontRegistry::instance().consoleFont(ConsoleRole::Stat, density, TextScale::Normal);
    return juce::GlyphArrangement::getStringWidthInt(font, juce::String::fromUTF8(text.c_str()));
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws271 card status: the failed label never cuts a word", "[ws271][ws257b][widget]")
{
    const std::string full = "No se pudo cargar";
    const std::string mid = "Fall\xC3\xB3 la carga";
    const std::string shortest = "Fall\xC3\xB3";
    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto theme : {ThemeMode::Dark, ThemeMode::Light})
        {
            PluginCard card;
            card.setStyle(theme, density, TextScale::Normal);
            card.setModel(failedCard());
            int seenFull = 0, seenMid = 0, seenShort = 0;
            for (int width = 420; width >= 3 * card.metrics().ctl; --width)
            {
                card.setSize(width, card.metrics().cardFull);
                const auto& l = card.layout();
                INFO("ancho " << width << " meta '" << l.meta << "'");
                const int avail = l.text.getWidth();
                int rank = -1;
                if (l.meta == full)
                    rank = 0, ++seenFull;
                else if (l.meta == mid)
                    rank = 1, ++seenMid;
                else if (l.meta == shortest)
                    rank = 2, ++seenShort;
                REQUIRE(rank >= 0); // sólo las formas que ya existen (sin posición no hay «pos · …»)
                if (rank < 2)
                    CHECK(metaWidth(l.meta, density) <= avail); // la que se elige cabe entera
                // La más completa que cabe: la anterior no cabía.
                if (rank == 1)
                    CHECK(metaWidth(full, density) > avail);
                if (rank == 2)
                    CHECK(metaWidth(mid, density) > avail);
            }
            CHECK(seenFull > 0);
            CHECK(seenMid > 0);
            CHECK(seenShort > 0);
            CHECK(cardStatusText(card.model()) == full); // el texto completo no cambia
        }
}

TEST_CASE_METHOD(JuceFixture, "ws271 card status: position first, missing forms and a reason without short form",
                 "[ws271][ws257b][widget]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        PluginCard card;
        card.setStyle(ThemeMode::Dark, density, TextScale::Normal);
        // Con posición y sitio de sobra: «3 · No se pudo cargar».
        auto m = failedCard();
        m.position = 3;
        card.setModel(m);
        card.setSize(480, card.metrics().cardFull);
        CHECK(card.layout().meta == "3 \xC2\xB7 No se pudo cargar");
        // Falta el plugin: «Falta el plugin» y, al estrechar, «Falta».
        m = failedCard();
        m.missing = true;
        m.reason = "Falta el plugin";
        card.setModel(m);
        card.setSize(480, card.metrics().cardFull);
        CHECK(card.layout().meta == "Falta el plugin");
        bool seenShort = false;
        for (int width = 480; width >= 3 * card.metrics().ctl; --width)
        {
            card.setSize(width, card.metrics().cardFull);
            const auto& meta = card.layout().meta;
            CHECK((meta == "Falta el plugin" || meta == "Falta"));
            seenShort = seenShort || meta == "Falta";
        }
        CHECK(seenShort);
        // Un motivo propio no tiene forma corta: palabras enteras y «…», nunca una letra cortada.
        m = failedCard(CardState::Inactive);
        m.reason = "Bloqueado por la licencia de la edici\xC3\xB3n gratuita";
        card.setModel(m);
        bool ellipsised = false;
        for (int width = 480; width >= 3 * card.metrics().ctl; --width)
        {
            card.setSize(width, card.metrics().cardFull);
            const auto& l = card.layout();
            INFO("ancho " << width << " meta '" << l.meta << "'");
            if (l.meta == m.reason)
                continue;
            if (l.meta.size() < 3 || l.meta.compare(l.meta.size() - 3, 3, "\xE2\x80\xA6") != 0)
                continue; // una sola palabra que ni así cabe: la corta el pintado, sin cambiar el texto
            ellipsised = true;
            const auto stem = l.meta.substr(0, l.meta.size() - 3);
            CHECK(m.reason.compare(0, stem.size(), stem) == 0);
            CHECK((m.reason.size() == stem.size() || m.reason[stem.size()] == ' ')); // termina en palabra entera
            CHECK(metaWidth(l.meta, density) <= l.text.getWidth());
        }
        CHECK(ellipsised);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws271 widget: a replaced plugin resolves its loadFailed row", "[ws271][ws257b][widget]")
{
    Rig rig;
    const auto id = rig.plugins().at(0);
    const auto key = engineAlertKey("plugin.loadFailed", kLoadFailed, toString(id));
    rig.engine->setSlotInstance(id, SlotInstance::LoadFailed);
    rig.refresh();
    rig.notice("plugin.loadFailed", "error", kLoadFailed, id);
    REQUIRE(rig.active(key)); // visto fallido y vigente
    CHECK(rig.alerts().state().look == AlertsLook::Red);
    PluginRef with;
    with.format = PluginFormatId::Clap;
    with.uid = "otro-plugin-uid";
    with.name = "Otro plugin";
    REQUIRE(rig.engine->replacePlugin(id, with) == CommandResult::Ok);
    rig.refresh();
    REQUIRE(rig.slot(id) != nullptr);
    REQUIRE(rig.alerts().has(key)); // la fila sigue en la lista
    CHECK_FALSE(rig.active(key));
    CHECK(rig.alerts().state().look != AlertsLook::Red);
}

TEST_CASE_METHOD(JuceFixture, "ws271 widget: a missing plugin seen missing goes off when it is Ready without missing",
                 "[ws271][ws257b][widget]")
{
    Rig rig;
    const auto id = rig.plugins().at(0);
    const auto key = engineAlertKey("session.pluginMissing", kMissing, toString(id));
    rig.engine->setSlotMissing(id, true);
    rig.refresh();
    REQUIRE(rig.slot(id) != nullptr);
    REQUIRE(rig.slot(id)->missing);
    CHECK(rig.slot(id)->instance == SlotInstance::Ready); // `Ready` solo no lo apaga: falta `missing`
    rig.notice("session.pluginMissing", "warning", kMissing, id);
    REQUIRE(rig.active(key));
    for (int i = 0; i < 3; ++i)
        rig.refresh();
    CHECK(rig.active(key)); // sigue faltando: se queda
    CHECK(rig.alerts().state().look == AlertsLook::Red);
    rig.engine->setSlotMissing(id, false);
    rig.refresh();
    REQUIRE(rig.slot(id) != nullptr);
    CHECK_FALSE(rig.slot(id)->missing);
    REQUIRE(rig.alerts().has(key));
    CHECK_FALSE(rig.active(key));
    CHECK(rig.alerts().state().look != AlertsLook::Red);
}

// WS-320: el recorte por palabra de un motivo con « · » no deja un byte suelto (el «·» son dos bytes, C2 B7).
TEST_CASE_METHOD(JuceFixture, "ws320 card status: a reason with a middle dot is cut by whole UTF-8 characters",
                 "[ws320][ws257b][widget]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        PluginCard card;
        card.setStyle(ThemeMode::Dark, density, TextScale::Normal);
        auto m = failedCard(CardState::Inactive);
        m.reason = "Bloqueado \xC2\xB7 por la licencia de la edici\xC3\xB3n gratuita";
        card.setModel(m);
        bool cutAfterDot = false;
        for (int width = 480; width >= 3 * card.metrics().ctl; --width)
        {
            card.setSize(width, card.metrics().cardFull);
            const auto& meta = card.layout().meta;
            INFO("ancho " << width << " meta '" << meta << "'");
            CHECK(juce::CharPointer_UTF8::isValidString(meta.c_str(), static_cast<int>(meta.size())));
            CHECK(meta.find("\xC2\xB7\xE2\x80\xA6") == std::string::npos); // nunca «·…»
            CHECK(meta.find(" \xE2\x80\xA6") == std::string::npos);        // ni un espacio antes de «…»
            cutAfterDot = cutAfterDot || meta == "Bloqueado\xE2\x80\xA6";
        }
        CHECK(cutAfterDot); // el corte que cae justo tras «·» quita el signo entero
    }
}
