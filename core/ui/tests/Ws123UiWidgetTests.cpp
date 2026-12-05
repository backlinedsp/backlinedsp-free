// WS-123 (parte UI): el editor como ventana owned de la app, con widgets JUCE SIN ventana (nada en el escritorio) sobre
// MockEngine, que registra `editor.open|show` con `ownerWindow` y publica `placement.owner` como el motor real (sólo
// con la conexión local), y un doble de OwnedWindows que anota «soltar» y «recuperar». Cubre: `ownerWindow` en
// open/show; con dueña publicada, sin `placeBelow` ni sondeo y sin `editor.hide`/`editor.show` al minimizar; el
// respaldo con `owner == 0` o de otra app; la mitigación preventiva (soltar -> orden -> respuesta -> recuperar), la
// reactiva
// (`pong.busy` y silencio), el motor caído y la reapertura con dueño. Los casos con ventanas reales están en
// Ws123UiRealTests.cpp. Sólo Windows (el dueño no existe en otros sistemas). Nombres de TEST_CASE sólo ASCII.

#include "backlinedsp/ui/EditorOwnership.h"
#include "backlinedsp/ui/EditorWindowSync.h"
#include "backlinedsp/ui/FloatingEditors.h"
#include "backlinedsp/ui/OwnedWindows.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/PanicLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

std::unique_ptr<MockEngine> demoEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    const bool ok =
        MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error);
    INFO(error);
    REQUIRE(ok);
    return engine;
}

/// Doble de OwnedWindows: anota lo que se le pide y simula dos ventanas soltadas.
struct SpyWindows final : OwnedWindows
{
    int release(void*) override
    {
        log.push_back("release");
        releaseThread = std::this_thread::get_id();
        heldCount = 2;
        return 2;
    }
    Recovery recover(void*) override
    {
        log.push_back("recover");
        Recovery r;
        r.recovered = heldCount;
        heldCount = 0;
        return r;
    }
    [[nodiscard]] int held() const override
    {
        return heldCount;
    }
    void forget() override
    {
        log.push_back("forget");
        heldCount = 0;
    }
    [[nodiscard]] std::vector<std::uint64_t> heldHandles() const override
    {
        return {};
    }
    int count(const std::string& what) const
    {
        int n = 0;
        for (const auto& l : log)
            n += l == what ? 1 : 0;
        return n;
    }
    std::vector<std::string> log;
    std::thread::id releaseThread; ///< hilo desde el que se soltó por última vez
    int heldCount = 0;
};

struct SyncSpy final : EditorWindowSync
{
    bool placeBelow(std::int64_t editorWindow, void*) override
    {
        calls.push_back(editorWindow);
        return true;
    }
    std::vector<std::int64_t> calls;
};

using Kind = MockEngine::EditorCall::Kind;
constexpr std::int64_t kHandle = 4242;
constexpr std::uint64_t kAppHwnd = 0x1234; ///< una «ventana de la app» inventada: el doble nunca la usa de verdad

/// Panel del plugin sobre el mock, con dueño. `owner` = false deja la conexión como la de un remoto (sin dueños).
struct OwnedScreen
{
    explicit OwnedScreen(bool owner = true, std::uint32_t plugin = 3, bool attach = true)
        : engine(demoEngine()), windows(std::make_shared<SpyWindows>()), ownership(*engine, windows),
          sync(std::make_shared<SyncSpy>()), view(*engine), pluginId{plugin}
    {
        engine->setEditorOwnerSupport(owner);
        engine->setEditorHandleOnOpen(kHandle);
        now = steadyNowMs();
        ownership.setClock([this] { return now; });
        ownership.setAppWindowProvider([] { return reinterpret_cast<void*>(static_cast<std::uintptr_t>(kAppHwnd)); });
        root.addAndMakeVisible(view);
        root.setBounds(100, 50, 1280, 800);
        view.setStyle(Theme(ThemeMode::Dark), Density::Normal);
        view.setBounds(0, 0, root.getWidth(), root.getHeight());
        engine->setListener([this](const RackChange&) { view.refresh(); });
        view.setWindowSync(sync);
        if (attach)
            view.setEditorOwnership(&ownership);
        view.showPlugin(pluginId, true); // el gesto abre el editor del hueco
    }

    int count(Kind kind) const
    {
        int n = 0;
        for (const auto& c : engine->editorCalls())
            n += c.kind == kind ? 1 : 0;
        return n;
    }
    /// Órdenes de editor del plugin, en orden, como texto («open», «show», «hide», «close»).
    std::string sequence() const
    {
        std::string text;
        for (const auto& c : engine->editorCalls())
        {
            text += text.empty() ? "" : " ";
            text += c.kind == Kind::Open   ? "open"
                    : c.kind == Kind::Show ? "show"
                    : c.kind == Kind::Hide ? "hide"
                                           : "close";
        }
        return text;
    }
    const MockEngine::EditorCall* last(Kind kind) const
    {
        const MockEngine::EditorCall* found = nullptr;
        for (const auto& c : engine->editorCalls())
            if (c.kind == kind)
                found = &c;
        return found;
    }
    void advance(std::int64_t ms)
    {
        now += ms;
    }
    /// Un `pong` normal en el instante actual: el motor sigue vivo y libre.
    void heartbeat()
    {
        engine->simulatePong(false);
    }

    std::unique_ptr<MockEngine> engine;
    std::shared_ptr<SpyWindows> windows;
    EditorOwnership ownership;
    std::shared_ptr<SyncSpy> sync;
    juce::Component root;
    PluginScreen view;
    PluginId pluginId;
    std::int64_t now = 0;
};
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws123 ui widget: open lleva ownerWindow y con la duena publicada no hay placeBelow ni sondeo",
                 "[ws123][ui][widget]")
{
    OwnedScreen s;
    REQUIRE(s.count(Kind::Open) == 1);
    const auto* open = s.last(Kind::Open);
    CHECK(open->focus.ownerWindow == kAppHwnd);
    CHECK(s.engine->pluginDetail(s.pluginId).placement.owner == kAppHwnd);
    CHECK(s.view.editorDocked());
    CHECK(s.view.editorOwned());
    CHECK_FALSE(s.view.syncZOrder());
    CHECK(s.sync->calls.empty());   // ni al abrir, ni al ganar el foco, ni tras refrescar
    CHECK_FALSE(s.view.watching()); // sin sondeo de 250 ms
}

TEST_CASE_METHOD(JuceFixture, "ws123 ui widget: minimizar con dueno no manda hide ni show", "[ws123][ui][widget]")
{
    OwnedScreen s;
    REQUIRE(s.view.editorOwned());
    const auto before = s.sequence();
    s.view.windowMinimised(true);
    s.view.windowMinimised(false);
    s.view.flushFollow();
    CHECK(s.sequence() == before); // el SO oculta y muestra la ventana con la app
    CHECK(s.engine->pluginDetail(s.pluginId).editor == EditorStatus::Visible);
    CHECK(s.view.editorDocked());
}

TEST_CASE_METHOD(JuceFixture, "ws123 ui widget: el seguimiento al mover la ventana sigue igual con dueno",
                 "[ws123][ui][widget]")
{
    OwnedScreen s;
    REQUIRE(s.view.editorOwned());
    const auto shows = s.count(Kind::Show);
    s.root.setTopLeftPosition(300, 120);
    CHECK(s.view.followPending());
    s.view.flushFollow();
    REQUIRE(s.count(Kind::Show) == shows + 1);
    const auto* show = s.last(Kind::Show);
    CHECK(show->withPlacement);
    CHECK_FALSE(show->placement.fullscreen);
    CHECK(show->focus.ownerWindow == kAppHwnd); // con la ventana visible el motor lo ignora; no estorba
    CHECK_FALSE(show->focus.bringToFront);
    CHECK(s.sync->calls.empty());
}

TEST_CASE_METHOD(JuceFixture, "ws123 ui widget: con owner 0 o de otra ventana rige el respaldo de WS-092",
                 "[ws123][ui][widget]")
{
    for (const std::uint64_t owner : {std::uint64_t{0}, std::uint64_t{777}})
    {
        INFO("owner publicado " << owner);
        OwnedScreen s;
        REQUIRE(s.view.editorOwned());
        s.engine->setEditorOwner(s.pluginId, owner); // lo que publicaría un motor antiguo, o la app reiniciada
        s.view.refresh();
        CHECK_FALSE(s.view.editorOwned());
        CHECK(s.view.syncZOrder());
        CHECK(s.sync->calls.size() >= 1);
        CHECK(s.view.watching()); // vuelve el sondeo
        s.view.windowMinimised(true);
        CHECK(s.count(Kind::Hide) == 1); // el respaldo oculta y mostrará el editor
        CHECK(s.engine->pluginDetail(s.pluginId).editor == EditorStatus::Hidden);
        s.view.windowMinimised(false);
        CHECK(s.engine->pluginDetail(s.pluginId).editor == EditorStatus::Visible);
        CHECK(s.last(Kind::Show)->focus.ownerWindow == kAppHwnd); // oculta: ahí se vuelve a fijar el dueño
    }
}

TEST_CASE_METHOD(JuceFixture, "ws123 ui widget: sin ownership o con una conexion remota no se pide dueno",
                 "[ws123][ui][widget]")
{
    {
        OwnedScreen s(true, 3, false); // sin ownership: como antes de WS-123
        REQUIRE(s.count(Kind::Open) == 1);
        CHECK(s.last(Kind::Open)->focus.ownerWindow == 0);
        CHECK_FALSE(s.view.editorOwned());
        CHECK(s.view.watching());
    }
    {
        OwnedScreen s(false); // la conexión no es la local: el motor lo ignoraría, así que ni se manda
        REQUIRE(s.count(Kind::Open) == 1);
        CHECK(s.last(Kind::Open)->focus.ownerWindow == 0);
        CHECK(s.engine->pluginDetail(s.pluginId).placement.owner == 0);
        CHECK_FALSE(s.view.editorOwned());
        CHECK(s.view.watching());
        CHECK_FALSE(s.ownership.enabled());
    }
}

TEST_CASE_METHOD(JuceFixture, "ws123 ui widget: soltar, orden, respuesta y recuperar", "[ws123][ui][widget]")
{
    OwnedScreen s;
    REQUIRE(s.view.editorOwned());
    REQUIRE(s.windows->log.empty());

    s.engine->simulateCommandSending("plugin.load"); // antes de enviar plugin.load (añadir un plugin)
    REQUIRE(s.windows->log == std::vector<std::string>{"release"});
    CHECK(s.windows->releaseThread == std::this_thread::get_id()); // preventiva: en el hilo de la UI, antes de enviar
    CHECK(s.ownership.released());
    CHECK(s.ownership.stats().lastReleased == 2);
    // Mientras están sueltas: respaldo (orden Z y sondeo) y ningún dueño nuevo
    CHECK_FALSE(s.view.editorOwned());
    CHECK(s.view.watching());
    CHECK(s.sync->calls.size() >= 1); // se coloca ya bajo el editor al soltar
    s.root.setTopLeftPosition(320, 130);
    s.view.flushFollow();
    CHECK(s.last(Kind::Show)->focus.ownerWindow == 0);

    s.engine->simulateCommandFinished("plugin.load"); // la respuesta (o el error) del motor
    REQUIRE(s.windows->log == std::vector<std::string>{"release", "recover"});
    CHECK_FALSE(s.ownership.released());
    CHECK(s.view.editorOwned()); // el estado publicado sigue diciendo que la app es la dueña
    CHECK_FALSE(s.view.watching());
    s.root.setTopLeftPosition(340, 140);
    s.view.flushFollow();
    CHECK(s.last(Kind::Show)->focus.ownerWindow == kAppHwnd); // recuperada: vuelve a pedirse
}

TEST_CASE_METHOD(JuceFixture, "ws123 ui widget: cada orden de la lista suelta y las demas no", "[ws123][ui][widget]")
{
    OwnedScreen s;
    for (const char* type :
         {"plugin.load", "plugin.copy", "plugin.replace", "session.new", "session.load", "chain.importRfx"})
    {
        const auto releases = s.windows->count("release");
        s.engine->simulateCommandSending(type);
        CHECK(s.windows->count("release") == releases + 1);
        s.engine->simulateCommandFinished(type);
        CHECK_FALSE(s.ownership.released());
    }
    const auto releases = s.windows->count("release");
    for (const char* type : {"plugin.bypass", "param.set", "snapshot.recall", "editor.show", "plugin.move"})
    {
        s.engine->simulateCommandSending(type);
        s.engine->simulateCommandFinished(type);
    }
    CHECK(s.windows->count("release") == releases);
}

TEST_CASE_METHOD(JuceFixture, "ws123 ui widget: pong busy suelta y el pong normal siguiente recupera",
                 "[ws123][ui][widget]")
{
    OwnedScreen s;
    s.engine->simulatePong(false);
    CHECK(s.windows->log.empty());
    s.engine->simulatePong(true);
    s.ownership.waitBackground();
    CHECK(s.windows->log == std::vector<std::string>{"release"});
    CHECK(s.windows->releaseThread != std::this_thread::get_id()); // reactiva: desde un hilo auxiliar
    CHECK_FALSE(s.view.editorOwned());
    s.engine->simulatePong(true);
    CHECK(s.windows->count("release") == 1); // sigue ocupado: no se suelta dos veces
    s.engine->simulatePong(false);
    CHECK(s.windows->log == std::vector<std::string>{"release", "recover"});
    CHECK(s.view.editorOwned());
}

TEST_CASE_METHOD(JuceFixture, "ws123 ui widget: la ausencia de pong suelta y el siguiente pong recupera",
                 "[ws123][ui][widget]")
{
    OwnedScreen s;
    s.engine->simulatePong(false);
    s.advance(400);
    s.ownership.poll();
    CHECK(s.windows->log.empty()); // el latido normal llega cada 333 ms: 400 ms no es silencio
    s.advance(400);
    s.ownership.poll();
    s.ownership.waitBackground();
    CHECK(s.windows->log == std::vector<std::string>{"release"}); // 800 ms sin pong
    CHECK(s.windows->releaseThread != std::this_thread::get_id());
    CHECK(s.view.watching());
    s.advance(500);
    s.ownership.poll();
    CHECK(s.windows->count("release") == 1);
    s.engine->simulatePong(false);
    CHECK(s.windows->log == std::vector<std::string>{"release", "recover"});
    CHECK_FALSE(s.view.watching());
}

TEST_CASE_METHOD(JuceFixture, "ws123 ui widget: con el motor caido no se intenta nada y al volver se reabre con dueno",
                 "[ws123][ui][widget]")
{
    OwnedScreen s;
    REQUIRE(s.view.editorOwned());
    s.engine->simulateConnection(ConnectionStatus::Reconnecting);
    s.ownership.poll();
    CHECK(s.windows->log == std::vector<std::string>{"forget"}); // el SO ya las liberó: sólo se olvidan
    s.engine->simulateCommandSending("plugin.load");
    s.engine->simulatePong(true);
    s.advance(5000);
    s.ownership.poll();
    CHECK(s.windows->count("release") == 0); // nada que soltar ni que recuperar
    CHECK(s.windows->count("recover") == 0);
    CHECK_FALSE(s.ownership.released());

    // Vuelve el motor con la ventana sin dueño (el motor no cerró el editor): se cierra y se reabre con dueño
    s.engine->setEditorOwner(s.pluginId, 0);
    s.engine->simulateConnection(ConnectionStatus::Connected);
    s.ownership.poll();
    const auto opens = s.count(Kind::Open);
    s.advance(kOwnerVerifyGraceMs + 50);
    s.heartbeat();
    s.ownership.poll();
    CHECK(s.count(Kind::Close) == 1);
    CHECK(s.count(Kind::Open) == opens + 1);
    CHECK(s.last(Kind::Open)->focus.ownerWindow == kAppHwnd);
    CHECK(s.engine->pluginDetail(s.pluginId).placement.owner == kAppHwnd);
    CHECK(s.ownership.stats().reopens == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws123 ui widget: tras recuperar, el editor sin dueno publicado se cierra y se reabre",
                 "[ws123][ui][widget]")
{
    OwnedScreen s;
    s.engine->simulateCommandSending("session.load");
    s.engine->simulateCommandFinished("session.load");
    REQUIRE(s.windows->log == std::vector<std::string>{"release", "recover"});
    // El motor publica lo que ve el SO: pasado el margen, una ventana sin la app como dueña se reabre
    s.engine->setEditorOwner(s.pluginId, 0);
    s.advance(kOwnerVerifyGraceMs - 100);
    s.heartbeat();
    s.ownership.poll();
    CHECK(s.count(Kind::Close) == 0); // todavía dentro del margen
    s.advance(200);
    s.heartbeat();
    s.ownership.poll();
    CHECK(s.count(Kind::Close) == 1);
    CHECK(s.last(Kind::Open)->focus.ownerWindow == kAppHwnd);
    CHECK(s.view.editorOwned());
    // Y si el motor ya publicó a la app como dueña, no se toca nada
    s.engine->simulateCommandSending("plugin.copy");
    s.engine->simulateCommandFinished("plugin.copy");
    const auto closes = s.count(Kind::Close);
    s.advance(kOwnerVerifyGraceMs + 100);
    s.heartbeat();
    s.ownership.poll();
    CHECK(s.count(Kind::Close) == closes);
}

TEST_CASE_METHOD(JuceFixture, "ws123 ui widget: un editor visible con otro dueno se cierra y se abre con dueno",
                 "[ws123][ui][widget]")
{
    // La app se reinició y el motor siguió: la ventana visible tiene un dueño muerto
    auto engine = demoEngine();
    engine->setEditorOwnerSupport(true);
    engine->setEditorHandleOnOpen(kHandle);
    EditorFocus old;
    old.ownerWindow = 9999;
    EditorPlacement placement;
    placement.fullscreen = false;
    placement.frame = EditorFrame::None;
    REQUIRE(engine->openEditor(PluginId{3}, placement, old) == CommandResult::Ok);
    REQUIRE(engine->pluginDetail(PluginId{3}).placement.owner == 9999);

    auto windows = std::make_shared<SpyWindows>();
    EditorOwnership ownership(*engine, windows);
    ownership.setAppWindowProvider([] { return reinterpret_cast<void*>(static_cast<std::uintptr_t>(kAppHwnd)); });
    juce::Component root;
    PluginScreen view(*engine);
    root.addAndMakeVisible(view);
    root.setBounds(100, 50, 1280, 800);
    view.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    view.setBounds(0, 0, root.getWidth(), root.getHeight());
    engine->setListener([&](const RackChange&) { view.refresh(); });
    view.setEditorOwnership(&ownership);
    view.showPlugin(PluginId{3}, true);
    std::string sequence;
    for (const auto& c : engine->editorCalls())
        sequence += c.kind == Kind::Open ? "open " : c.kind == Kind::Close ? "close " : "otro ";
    CHECK(sequence == "open close open ");
    CHECK(engine->pluginDetail(PluginId{3}).placement.owner == kAppHwnd);
    CHECK(view.editorOwned());
}

TEST_CASE_METHOD(JuceFixture, "ws123 ui widget: ventanas flotantes con dueno y minimizar", "[ws123][ui][widget]")
{
    auto engine = demoEngine();
    engine->setEditorOwnerSupport(true);
    engine->setEditorHandleOnOpen(kHandle);
    auto windows = std::make_shared<SpyWindows>();
    EditorOwnership ownership(*engine, windows);
    ownership.setAppWindowProvider([] { return reinterpret_cast<void*>(static_cast<std::uintptr_t>(kAppHwnd)); });
    engine->setHasEditor(PluginId{4}, true);
    UiPrefs prefs; // en memoria: no escribe nada en el disco del usuario
    FloatingEditors floats(*engine);
    floats.setUiPrefs(&prefs);
    floats.setOwnership(&ownership);
    floats.setAreasOverride({FloatRect{5000, 100, 1600, 900}});
    floats.setDisplayOverride(0);
    engine->setListener([&](const RackChange&) { floats.refresh(); });

    REQUIRE(floats.open(PluginId{3}, false) == FloatingEditors::OpenResult::Opened);
    REQUIRE(floats.open(PluginId{4}, false) == FloatingEditors::OpenResult::Opened);
    const auto countOf = [&](Kind kind)
    {
        int n = 0;
        for (const auto& c : engine->editorCalls())
            n += c.kind == kind ? 1 : 0;
        return n;
    };
    for (const auto& c : engine->editorCalls())
        if (c.kind == Kind::Open)
            CHECK(c.focus.ownerWindow == kAppHwnd);
    CHECK(engine->pluginDetail(PluginId{3}).placement.owner == kAppHwnd);

    // Minimizar la app: el SO oculta las owned; ni hide ahora ni show al restaurar
    floats.windowMinimised(true);
    floats.windowMinimised(false);
    CHECK(countOf(Kind::Hide) == 0);
    CHECK(countOf(Kind::Show) == 0);
    CHECK(engine->pluginDetail(PluginId{3}).editor == EditorStatus::Visible);
    CHECK(floats.count() == 2);

    // Una sin dueña publicada (motor antiguo, soltada): respaldo de WS-113 (hide y show con ownerWindow)
    engine->setEditorOwner(PluginId{4}, 0);
    floats.windowMinimised(true);
    CHECK(countOf(Kind::Hide) == 1);
    floats.windowMinimised(false);
    CHECK(countOf(Kind::Show) == 1);
    CHECK(engine->pluginDetail(PluginId{4}).editor == EditorStatus::Visible);
    CHECK(floats.count() == 2);
    for (const auto& c : engine->editorCalls())
        if (c.kind == Kind::Show)
            CHECK(c.focus.ownerWindow == kAppHwnd);

    // Soltadas: ningún dueño nuevo en las órdenes; tras recuperar y sin dueña publicada, se reabre con dueño
    engine->simulateCommandSending("plugin.load");
    CHECK(ownership.released());
    CHECK(ownership.ownerWindowForCommand() == 0);
    engine->simulateCommandFinished("plugin.load");
    CHECK(ownership.ownerWindowForCommand() == kAppHwnd);
    engine->setEditorOwner(PluginId{4}, 0); // el SO no le devolvió la dueña a esa
    const auto later = steadyNowMs() + 10 * kOwnerVerifyGraceMs;
    ownership.setClock([later] { return later; });
    engine->simulatePong(false); // el motor sigue vivo: sin silencio que vuelva a soltar
    ownership.poll();
    const auto closes = countOf(Kind::Close);
    CHECK(closes == 1); // sólo la que no tenía dueña (la 5)
    CHECK(engine->pluginDetail(PluginId{4}).placement.owner == kAppHwnd);
    CHECK(floats.contains(PluginId{4}));
    CHECK(floats.count() == 2);
}

#endif // _WIN32
