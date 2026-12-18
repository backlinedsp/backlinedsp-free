// WS-039 (b): la ventana principal de la app. Lógica pura (qué se ve según el enlace), widgets sobre MockEngine sin
// ventana y la shell sobre ProtocolRackSource contra el motor real en proceso (carpeta de datos y puertos propios).
// Ni ventanas reales, ni dispositivos de audio, ni entrada simulada. Nombres de caso sólo ASCII (ctest/Windows).

#include "OutcomeSupport.h"
#include "TestTmp.h" // WS-250
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/plugins/PluginFormat.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/EngineProcess.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/RackLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <random>
#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

std::unique_ptr<MockEngine> makeMock(EditionLimits limits = kReferenceLimits)
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(MockEngine::loadFile(std::filesystem::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline",
                                 MockScenario::Demo, limits, engine, error));
    return engine;
}

AppShellOptions staticOptions()
{
    AppShellOptions options;
    options.animate = false;
    options.autoRefresh = false;
    return options;
}

bool modalOpen()
{
    return juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0;
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------
// Lógica pura
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE("ws039b logic: a live link shows only the rack", "[ws039b][logic]")
{
    const auto view = describeShell({ConnectionStatus::Connected, true, {}});
    CHECK(view.phase == ShellPhase::Running);
    CHECK(view.showRack);
    CHECK_FALSE(view.showPanel);
    CHECK_FALSE(view.showBanner);
    CHECK(view.actionLabel.empty());
}

TEST_CASE("ws039b logic: before the first state there is a start panel and no rack", "[ws039b][logic]")
{
    const auto view = describeShell({ConnectionStatus::Reconnecting, false, {}});
    CHECK(view.phase == ShellPhase::Starting);
    CHECK(view.showPanel);
    CHECK_FALSE(view.showRack);
    CHECK_FALSE(view.showBanner);
    CHECK(view.actionLabel.empty());
}

TEST_CASE("ws039b logic: a dropped link keeps the rack and warns that the audio goes on", "[ws039b][logic]")
{
    const auto view = describeShell({ConnectionStatus::Reconnecting, true, {}});
    CHECK(view.phase == ShellPhase::Reconnecting);
    CHECK(view.showRack);
    CHECK(view.showBanner);
    CHECK_FALSE(view.showPanel);
    CHECK(view.title == "Reconectando, el audio sigue");
    CHECK(view.kind == NoticeKind::Warning);
    CHECK(view.actionLabel.empty());
}

TEST_CASE("ws039b logic: a lost engine offers to relaunch it", "[ws039b][logic]")
{
    const auto withState = describeShell({ConnectionStatus::Lost, true, {}});
    CHECK(withState.phase == ShellPhase::Lost);
    CHECK(withState.showBanner);
    CHECK(withState.showRack);
    CHECK(withState.title == "Motor perdido");
    CHECK(withState.actionLabel == "Reiniciar motor");
    CHECK(withState.kind == NoticeKind::Error);

    const auto noState = describeShell({ConnectionStatus::Lost, false, {}});
    CHECK(noState.showPanel);
    CHECK_FALSE(noState.showRack);
    CHECK(noState.actionLabel == "Reintentar");
}

TEST_CASE("ws039b logic: a startup error is shown on screen with its reason and a retry", "[ws039b][logic]")
{
    const auto view = describeShell({ConnectionStatus::Reconnecting, false, "El motor se cerro (codigo 2)."});
    CHECK(view.phase == ShellPhase::Failed);
    CHECK(view.showPanel);
    CHECK_FALSE(view.showRack);
    CHECK(view.detail == "El motor se cerro (codigo 2).");
    CHECK(view.actionLabel == "Reintentar");

    const auto later = describeShell({ConnectionStatus::Reconnecting, true, "El motor se cerro (codigo 2)."});
    CHECK(later.phase == ShellPhase::Failed);
    CHECK(later.showBanner);
    CHECK(later.showRack);
    CHECK(later.actionLabel == "Reiniciar motor");
}

TEST_CASE("ws039b logic: an old launch error is ignored once the engine answers", "[ws039b][logic]")
{
    const auto view = describeShell({ConnectionStatus::Connected, true, "viejo"});
    CHECK(view.phase == ShellPhase::Running);
    CHECK_FALSE(view.showBanner);
}

TEST_CASE("ws039b logic: command results become notices with the engine text first", "[ws039b][logic]")
{
    CHECK_FALSE(noticeForOutcome(CommandResult::Ok, "").has_value());
    CHECK_FALSE(noticeForOutcome(CommandResult::NoChange, "").has_value());

    const auto engineText = noticeForOutcome(CommandResult::Invalid, "El grafo tendria un ciclo");
    REQUIRE(engineText.has_value());
    CHECK(engineText->text == "El grafo tendria un ciclo");
    CHECK(engineText->kind == NoticeKind::Error);

    const auto fallback = noticeForOutcome(CommandResult::Locked, "");
    REQUIRE(fallback.has_value());
    CHECK(fallback->text == describeResult(CommandResult::Locked));
    CHECK(fallback->kind == NoticeKind::Warning);

    CHECK(noticeForOutcome(CommandResult::LimitReached, "")->kind == NoticeKind::Warning);
}

TEST_CASE("ws039b logic: window title is product plus version", "[ws039b][logic]")
{
    CHECK(windowTitle("BacklineDSP Free", "0.1.0") == "BacklineDSP Free 0.1.0");
    CHECK(windowTitle("BacklineDSP Pro", "") == "BacklineDSP Pro");
    CHECK(windowTitle("", "0.1.0") == "BacklineDSP 0.1.0");
}

// ---------------------------------------------------------------------------------------------------------------
// Widgets sobre el motor simulado
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws039b shell: running shows the rack with no banner, panel or notice", "[ws039b][shell]")
{
    auto mock = makeMock();
    AppShell shell(*mock, staticOptions());
    shell.setSize(1280, 760);
    shell.refresh(0);
    CHECK(shell.rack().isVisible());
    CHECK(shell.rack().columnCount() > 0);
    CHECK_FALSE(shell.bannerVisible());
    CHECK_FALSE(shell.panelVisible());
    CHECK_FALSE(shell.noticeVisible());
    // WS-249 (b): la barra de menús ocupa la franja de arriba y el Rack el resto de la ventana.
    CHECK(shell.menuBarHeight() >= 24);
    CHECK(shell.rack().getBounds() == shell.getLocalBounds().withTrimmedTop(shell.menuBarHeight()));
}

TEST_CASE_METHOD(JuceFixture, "ws039b shell: a dropped link shows a banner above the rack, not a dialog",
                 "[ws039b][shell]")
{
    auto mock = makeMock();
    AppShell shell(*mock, staticOptions());
    shell.setSize(1280, 760);
    ShellInputs inputs;
    shell.setInputsProvider([&] { return inputs; });

    inputs.connection = ConnectionStatus::Reconnecting;
    shell.refresh(0);
    CHECK(shell.bannerVisible());
    CHECK(shell.rack().isVisible());
    CHECK_FALSE(shell.actionVisible());
    CHECK(shell.rack().getY() > 0); // el Rack queda debajo de la franja
    CHECK(shell.rack().getBottom() == shell.getHeight());
    CHECK_FALSE(modalOpen());

    inputs.connection = ConnectionStatus::Connected;
    shell.refresh(100);
    CHECK_FALSE(shell.bannerVisible());
    CHECK(shell.rack().getY() == shell.menuBarHeight()); // WS-249 (b): debajo de la barra de menús
}

TEST_CASE_METHOD(JuceFixture, "ws039b shell: a lost engine shows the relaunch button and it calls onRetry",
                 "[ws039b][shell]")
{
    auto mock = makeMock();
    AppShell shell(*mock, staticOptions());
    shell.setSize(1280, 760);
    ShellInputs inputs{ConnectionStatus::Lost, true, {}};
    shell.setInputsProvider([&] { return inputs; });
    int retries = 0;
    shell.onRetry = [&] { ++retries; };

    shell.refresh(0);
    REQUIRE(shell.bannerVisible());
    REQUIRE(shell.actionVisible());
    CHECK(shell.actionButton().text() == "Reiniciar motor");
    CHECK(shell.actionButton().getBounds().getY() >= 0);
    CHECK(shell.actionButton().getBottom() <= shell.rack().getY()); // dentro de la franja
    shell.actionButton().onClick();                                 // el mismo camino que el clic, sin entrada del SO
    CHECK(retries == 1);
    CHECK_FALSE(modalOpen());
}

TEST_CASE_METHOD(JuceFixture, "ws039b shell: a startup error replaces the rack with a panel showing the reason",
                 "[ws039b][shell]")
{
    auto mock = makeMock();
    AppShell shell(*mock, staticOptions());
    shell.setSize(1280, 760);
    ShellInputs inputs{ConnectionStatus::Reconnecting, false, "No se pudo lanzar el motor."};
    shell.setInputsProvider([&] { return inputs; });
    shell.refresh(0);

    CHECK(shell.panelVisible());
    CHECK_FALSE(shell.rack().isVisible());
    CHECK_FALSE(shell.bannerVisible());
    REQUIRE(shell.actionVisible());
    CHECK(shell.actionButton().text() == "Reintentar");
    CHECK(shell.view().detail == "No se pudo lanzar el motor.");
    CHECK(shell.actionButton().getBounds().getCentreY() < shell.getHeight());
    CHECK_FALSE(modalOpen());

    // El retry arregla el arranque: llega el estado y vuelve el Rack.
    inputs = {ConnectionStatus::Connected, true, {}};
    shell.refresh(50);
    CHECK_FALSE(shell.panelVisible());
    CHECK(shell.rack().isVisible());
    CHECK_FALSE(shell.actionVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws039b shell: a failed command shows a timed notice with the engine text",
                 "[ws039b][shell]")
{
    auto mock = makeMock();
    AppShell shell(*mock, staticOptions());
    shell.setSize(1280, 760);
    shell.refresh(0);

    CommandOutcome ok;
    ok.result = CommandResult::Ok;
    shell.showOutcome(ok);
    CHECK_FALSE(shell.noticeVisible());

    CommandOutcome bad;
    bad.type = "routing.connect";
    bad.result = CommandResult::Invalid;
    bad.errorCode = "routing.cycle";
    bad.message = "Esa conexion crearia un ciclo";
    shell.showOutcome(bad);
    REQUIRE(shell.noticeVisible());
    CHECK(shell.noticeText() == "Esa conexion crearia un ciclo");
    CHECK(shell.getLocalBounds().contains(shell.rack().getBounds()));
    CHECK_FALSE(modalOpen());

    shell.refresh(juce::Time::getMillisecondCounter() + AppShell::noticeMs + 100);
    CHECK_FALSE(shell.noticeVisible());
    CHECK(shell.noticeText().isEmpty());
}

TEST_CASE_METHOD(JuceFixture, "ws039b shell: the notice never takes mouse clicks from the rack", "[ws039b][shell]")
{
    auto mock = makeMock();
    AppShell shell(*mock, staticOptions());
    shell.setSize(1280, 760);
    shell.setInputsProvider([] { return ShellInputs{ConnectionStatus::Connected, true, {}}; });
    shell.showNotice({NoticeKind::Warning, "Bloqueado por modo show"});
    REQUIRE(shell.noticeVisible());
    // El aviso flota sobre la parte baja del Rack: ningun punto de esa franja lo devuelve como destino del raton.
    for (int y = shell.getHeight() / 2; y < shell.getHeight(); y += 4)
    {
        auto* hit = shell.getComponentAt(shell.getWidth() / 2, y);
        const bool belongsToRack = hit == nullptr || hit == &shell.rack() || shell.rack().isParentOf(hit);
        CHECK(belongsToRack);
    }
    // y la acción de la shell sigue sin ser modal
    CHECK_FALSE(modalOpen());
}

TEST_CASE_METHOD(JuceFixture, "ws039b shell: snapshots, io and chain open from the rack bar", "[ws039b][shell]")
{
    auto mock = makeMock();
    AppShell shell(*mock, staticOptions());
    shell.setSize(1280, 760);
    shell.refresh(0);
    shell.rack().runAction("view:snapshots");
    CHECK(shell.rack().snapshotsVisible());
    shell.rack().runAction("view:io");
    CHECK(shell.rack().ioVisible());
    shell.rack().runAction("view:chain");
    CHECK(shell.rack().chainVisible());
    CHECK_FALSE(modalOpen());
}

// ---------------------------------------------------------------------------------------------------------------
// La shell sobre ProtocolRackSource y el motor real en proceso
// ---------------------------------------------------------------------------------------------------------------

namespace
{
struct RealRig
{
    explicit RealRig(EditionLimits limits)
        : engine(routingSession(),
                 [&](EngineOptions& options)
                 {
                     options.firstPort = nextPort();
                     options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
                     options.limits = limits;
                     options.product = limits == kReferenceLimits ? "BacklineDSP Free" : "BacklineDSP Pro";
                 })
    {
    }

    void connect()
    {
        source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
    }

    template <typename Pred> bool waitFor(Pred done, std::chrono::milliseconds timeout = 10000ms)
    {
        return backlinedsp::testing::waitUntil(
                   done,
                   [&]
                   {
                       clock += 0.01;
                       source.update(clock);
                   },
                   timeout)
            .ok;
    }

    ShellInputs inputs() const
    {
        return {source.state().connection, source.hasState(), {}};
    }

    TestEngine engine;
    ProtocolRackSource source;
    double clock = 0.0;
};
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws039b real engine: the shell goes from the start panel to the rack and shows Free limits",
                 "[ws039b][real]")
{
    RealRig rig(kReferenceLimits);
    AppShell shell(rig.source, staticOptions());
    shell.setSize(1280, 760);
    shell.setInputsProvider([&] { return rig.inputs(); });

    // Antes de conectar: panel de arranque, sin Rack.
    shell.refresh(0);
    CHECK(shell.panelVisible());
    CHECK_FALSE(shell.rack().isVisible());

    rig.connect();
    REQUIRE(rig.waitFor(
        [&] { return rig.source.hasState() && rig.source.state().connection == ConnectionStatus::Connected; }));
    shell.refresh(100);
    CHECK_FALSE(shell.panelVisible());
    CHECK(shell.rack().isVisible());

    // Los limites son los del motor: límites de referencia (4/5/1), y el indicador los dice.
    const auto& state = rig.source.state();
    CHECK(state.limits == kReferenceLimits);
    CHECK(state.isFreeEdition);
    CHECK(state.limits.channels == 4);
    CHECK(state.limits.pluginInstances == 5);
    CHECK(state.usage.channels.max == 4);
    CHECK(state.usage.pluginInstances.max == 5);
    const auto text = freeIndicatorText(state);
    CHECK(text.find("/4 canales") != std::string::npos);
    CHECK(text.find("/5 plugins (Free)") != std::string::npos);
    CHECK(rig.source.product() == "BacklineDSP Free");
    CHECK(shell.rack().columnCount() == static_cast<int>(state.channels.size()));
    CHECK_FALSE(modalOpen());
}

TEST_CASE_METHOD(JuceFixture, "ws039b real engine: an unlimited engine shows no Free indicator", "[ws039b][real]")
{
    RealRig rig(EditionLimits::unlimited());
    rig.connect();
    REQUIRE(rig.waitFor(
        [&] { return rig.source.hasState() && rig.source.state().connection == ConnectionStatus::Connected; }));
    const auto& state = rig.source.state();
    CHECK_FALSE(state.isFreeEdition);
    CHECK(isUnlimited(state.limits.channels));
    CHECK(isUnlimited(state.limits.pluginInstances));
    CHECK(freeIndicatorText(state).empty());
    CHECK(rig.source.product() == "BacklineDSP Pro");
}

TEST_CASE_METHOD(JuceFixture, "ws039b real engine: an engine refusal reaches the shell as a notice", "[ws039b][real]")
{
    RealRig rig(kReferenceLimits);
    std::vector<CommandOutcome> outcomes;
    rig.source.setOutcomeListener([&](const CommandOutcome& outcome) { outcomes.push_back(outcome); });
    AppShell shell(rig.source, staticOptions());
    shell.setSize(1280, 760);
    shell.setInputsProvider([&] { return rig.inputs(); });
    rig.connect();
    REQUIRE(rig.waitFor(
        [&] { return rig.source.hasState() && rig.source.state().connection == ConnectionStatus::Connected; }));

    // pl2 -> pl1 cierra un ciclo: la fuente lo da por bueno y el motor lo rechaza (routing.cycle).
    REQUIRE(rig.source.connect(ChannelId{1}, {EndpointKind::Plugin, 2}, {EndpointKind::Plugin, 1}, InputPort::Main) ==
            CommandResult::Ok);
    // WS-316: la respuesta de SU orden (`routing.connect`), no «la primera» ni «la última» de la lista.
    const bool answered =
        rig.waitFor([&] { return backlinedsp::testing::findOutcome(outcomes, "routing.connect") != nullptr; });
    CAPTURE(backlinedsp::testing::describeOutcomes(outcomes));
    REQUIRE(answered);
    const auto answer = *backlinedsp::testing::findOutcome(outcomes, "routing.connect");
    shell.showOutcome(answer);
    CHECK(shell.noticeVisible());
    CHECK(shell.noticeText().isNotEmpty());
    CHECK(answer.errorCode == "routing.cycle");
}

TEST_CASE("ws039b process: launching a missing executable fails with a reason and leaves no child", "[ws039b][process]")
{
    EngineProcess process;
    std::string error;
    const backlinedsp::testing::ScratchDir scratch("ws039b"); // WS-250: dentro de build/, no en la carpeta del sistema
    const auto missing =
        juce::File(juce::String::fromUTF8(scratch.path().string().c_str())).getChildFile("no-existe-ws039b.exe");
    CHECK_FALSE(process.launch(missing, {}, error, {}, false)); // WS-198: nunca con relanzamiento en pruebas
    CHECK_FALSE(error.empty());
    CHECK_FALSE(process.running());
    CHECK_FALSE(process.launched());
    CHECK(process.shutdown()); // sin hijo no hay nada que cerrar
}

// ---------------------------------------------------------------------------------------------------------------
// WS-271 (c): un aviso del motor con `nodeId` llega a su fila de la lista y se apaga al quitar el plugin
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws271 real engine: a notice with nodeId reaches its row and goes off when the plugin is removed",
                 "[ws271][real]")
{
    // Motor real con audio simulado en el propio proceso y un catálogo VACÍO (sin `scanner.start`, sin ventanas, sin
    // dispositivos): un plugin que se añade no está en el catálogo y el motor avisa `plugin.notInCatalog` con su
    // `nodeId`. Los avisos de los plugins de la sesión de prueba salen antes de que la fuente se conecte y no cuentan.
    audio_detail::ScopedJuceRuntime runtime;
    auto session = routingSession();
    session.audio.sampleRate = 48000.0;
    session.audio.bufferSize = 64;
    session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
    session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
    TestEngine engine(session,
                      [](EngineOptions& options)
                      {
                          options.firstPort = nextPort();
                          options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
                          options.autosave = false;
                          options.audio = EngineAudioMode::Device;
                          options.audioEngineFactory = []
                          { return std::make_unique<audio_detail::SimulatedAudioEngine>(); };
                          options.pluginFormats = [] { return std::vector<std::unique_ptr<PluginFormat>>{}; };
                      });
    ProtocolRackSource source;
    double clock = 0.0;
    const auto waitFor = [&](const std::function<bool()>& done)
    {
        return backlinedsp::testing::waitUntil(
                   done,
                   [&]
                   {
                       clock += 0.01;
                       source.update(clock);
                   },
                   10000ms)
            .ok;
    };
    AppShell shell(source, staticOptions());
    shell.setSize(1280, 760);
    shell.setInputsProvider([&] { return ShellInputs{source.state().connection, source.hasState(), {}}; });
    source.setOutcomeListener([&](const CommandOutcome& outcome) { shell.showOutcome(outcome); });
    source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
    REQUIRE(waitFor([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }));
    shell.refresh(100);

    const auto channel = source.state().channels.at(0).id;
    const auto pluginIds = [&]
    {
        std::vector<PluginId> ids;
        for (const auto& c : source.state().channels)
            for (const auto& s : c.slots)
                ids.push_back(s.id);
        return ids;
    };
    const auto before = pluginIds();
    PluginRef absent;
    absent.format = PluginFormatId::Vst3;
    absent.uid = "ws271-fuera-del-catalogo";
    absent.name = "Plugin ausente";
    REQUIRE(source.addPlugin(channel, absent, 0) == CommandResult::Ok);
    PluginId added;
    REQUIRE(waitFor(
        [&]
        {
            for (const auto id : pluginIds())
                if (std::find(before.begin(), before.end(), id) == before.end())
                    added = id;
            return added.isValid();
        }));

    // El aviso llega con su sujeto: una fila `engine.notice.plugin.notInCatalog|plN`, vigente y en rojo.
    const std::string suffix = "|" + toString(added);
    const std::string key = "engine.notice.plugin.notInCatalog" + suffix;
    std::uint32_t now = 200;
    REQUIRE(waitFor(
        [&]
        {
            shell.refresh(now += 100);
            return shell.noticeCenter().find(key) != nullptr;
        }));
    {
        const auto* row = shell.noticeCenter().find(key);
        REQUIRE(row != nullptr);
        CHECK(row->active);
        CHECK(row->affectsSound);
        CHECK(shell.noticeCenter().hasActiveFailure());
        CHECK(row->text.find("Plugin ausente") != std::string::npos);
        CHECK(row->text.find(toString(added)) == std::string::npos); // el nombre, nunca el plN
    }
    // Vigente mientras el plugin siga ahí (el motor ya publicó el estado de fallo: la fila se vio fallida).
    REQUIRE(waitFor(
        [&]
        {
            for (const auto& c : source.state().channels)
                for (const auto& s : c.slots)
                    if (s.id == added)
                        return s.instance == SlotInstance::NotInCatalog;
            return false;
        }));
    for (int i = 0; i < 5; ++i)
        shell.refresh(now += 100);
    CHECK(shell.noticeCenter().find(key)->active);

    // Quitar el plugin apaga la fila (queda en la lista, sin rojo).
    REQUIRE(source.removePlugin(added) == CommandResult::Ok);
    REQUIRE(waitFor(
        [&]
        {
            shell.refresh(now += 100);
            const auto* row = shell.noticeCenter().find(key);
            return row != nullptr && !row->active;
        }));
    CHECK(shell.noticeCenter().find(key) != nullptr);
    CHECK_FALSE(shell.noticeCenter().find(key)->active);
    CHECK_FALSE(shell.noticeCenter().hasActiveFailure());
    CHECK_FALSE(modalOpen());
    source.setOutcomeListener({});
    source.disconnect();
}
