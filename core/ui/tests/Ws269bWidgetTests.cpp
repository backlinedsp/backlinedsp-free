// WS-269 (d2b): lo que la ventana presta a las extensiones, sobre AppShell y MockEngine, sin ventanas de escritorio ni
// entrada simulada: avisos en la lista (ámbar, no de la sesión, con su botón), «Reiniciar el motor» sin la pregunta
// (con pasos de reinicio falsos que sólo cuentan), el diálogo de archivo (sólo por la función inyectada) y las
// secciones de Ajustes aportadas. Una extensión FALSA: core/ui no sabe de licencias. Nombres de TEST_CASE sólo ASCII.

#include "AlertsProbe.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/HelpLayer.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/extension/ExtensionRegistry.h"
#include "backlinedsp/ui/rack/EngineNotices.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <iostream>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <typeinfo>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

constexpr Density kDensities[] = {Density::Normal, Density::Touch};

/// La vista de la sección falsa de Ajustes: un botón con ayuda, y lo que pasó con ella.
struct SectionLog
{
    int created = 0;
    int destroyed = 0;
    int ticks = 0;
    std::vector<bool> editable; ///< el `editable` de cada creación
    std::vector<bool> shown;
    int layouts = 0;
    bool helpForButton = true; ///< false: la vista no marca su botón con ayuda (mutación del recorrido de cobertura)
};

class FakeSectionView final : public ext::ExtensionView
{
public:
    FakeSectionView(std::shared_ptr<SectionLog> log, bool editableView) : log_(std::move(log))
    {
        ++log_->created;
        log_->editable.push_back(editableView);
        button_.setButtonText("Acción falsa");
        if (log_->helpForButton)
            help::set(button_, "ws269b.btn");
        button_.setEnabled(editableView);
        addAndMakeVisible(button_);
    }
    ~FakeSectionView() override
    {
        ++log_->destroyed;
    }
    int layoutFor(int width) override
    {
        ++log_->layouts;
        button_.setBounds(8, 8, juce::jmin(width - 16, 240), 56);
        return 100;
    }
    void shownChanged(bool shown) override
    {
        log_->shown.push_back(shown);
    }
    void tick(std::int64_t) override
    {
        ++log_->ticks;
    }
    juce::TextButton& button() noexcept
    {
        return button_;
    }

private:
    std::shared_ptr<SectionLog> log_;
    juce::TextButton button_;
};

/// La extensión falsa: una sección de Ajustes, y avisos que pone por el contexto.
class ShellFake final : public ext::UiExtension
{
public:
    explicit ShellFake(std::string extensionId = "ws269b.fake") : id_(std::move(extensionId))
    {
    }
    [[nodiscard]] std::string_view id() const noexcept override
    {
        return id_;
    }
    [[nodiscard]] ext::Availability availability() const noexcept override
    {
        return state;
    }
    [[nodiscard]] ext::LockInfo lockInfo() const override
    {
        ext::LockInfo info;
        info.title = "Bloqueada";
        info.reason = "Motivo de prueba.";
        return info;
    }
    void attach(ext::ExtensionContext& ctx) override
    {
        ++attaches;
        context = &ctx;
    }
    void detach() override
    {
        ++detaches;
        context = nullptr;
    }
    void runAction(std::string_view actionId, ext::ExtensionContext& ctx) override
    {
        actions.emplace_back(actionId);
        if (reentrant)
        {
            // Dentro del clic del botón de la fila: quita su propio aviso y pone otro. No debe destruir el botón que se
            // está ejecutando (la lista retira las filas con diferido).
            ctx.removeAlert(id_, "a");
            ext::ExtensionAlert other;
            other.extensionId = id_;
            other.key = "b";
            other.text = "Otro aviso desde dentro del clic.";
            other.actionLabel = "Otra acción";
            other.actionId = "ws269b.otra";
            ctx.postAlert(other);
        }
    }
    std::vector<ext::SettingsContribution> settingsSections() override
    {
        ext::SettingsContribution section;
        section.id = sectionId;
        section.title = "Sección falsa";
        section.helpId = "ws269b.sec";
        section.create = [log = log](ext::ExtensionContext&, bool editable) -> std::unique_ptr<ext::ExtensionView>
        { return std::make_unique<FakeSectionView>(log, editable); };
        return {std::move(section)};
    }
    [[nodiscard]] std::vector<help::Entry> helpEntries() const override
    {
        if (!forcedHelp.empty()) // un id de ayuda que ya tiene otra (la prueba del rechazo al re-adjuntar)
            return {{forcedHelp, "Ayuda repetida."}};
        if (id_ == "ws269b.fake")
            return {{"ws269b.sec", "Sección falsa de Ajustes."}, {"ws269b.btn", "Botón de la vista falsa."}};
        return {{"ws269b.other", "Otra ayuda."}};
    }
    std::vector<ext::CutsTabContribution> cutsTabs() override
    {
        ext::CutsTabContribution tab;
        tab.id = id_ + ".tab";
        tab.title = "Falsa";
        tab.accessibleName = "Pestaña falsa";
        tab.create = [this](ext::ExtensionContext&) -> std::unique_ptr<ext::ExtensionView>
        {
            ++tabViews;
            attachesAtTabView = attaches;
            helpAtTabView = help::find(id_ == "ws269b.fake" ? "ws269b.sec" : "ws269b.other") != nullptr;
            return std::make_unique<FakeSectionView>(log, true);
        };
        return {std::move(tab)};
    }

    ext::Availability state = ext::Availability::Available;
    std::string sectionId = "ws269b.sec";
    std::string forcedHelp;
    bool reentrant = false;
    std::shared_ptr<SectionLog> log = std::make_shared<SectionLog>();
    ext::ExtensionContext* context = nullptr;
    std::vector<std::string> actions;
    int attaches = 0;
    int detaches = 0;
    int tabViews = 0;
    int attachesAtTabView = -1;
    bool helpAtTabView = false;

private:
    std::string id_;
};

ext::UiExtensions only(std::shared_ptr<ext::UiExtension> extension)
{
    ext::UiExtensions list;
    list.push_back(std::move(extension));
    return list;
}

/// Los pasos del reinicio, falsos: sólo cuentan y se pueden retener.
struct FakeRestart
{
    std::atomic<bool> release{true};
    std::atomic<int> shutdowns{0};
    std::atomic<int> launches{0};
    int made = 0; ///< veces que la shell pidió los pasos (hilo de mensajes)

    RestartSteps steps()
    {
        ++made;
        RestartSteps s;
        s.requestShutdown = [this]
        {
            ++shutdowns;
            while (!release)
                std::this_thread::sleep_for(1ms);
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

struct ShellRig
{
    explicit ShellRig(ext::UiExtensions extensions = {}, Density d = Density::Normal, int width = 1366,
                      int height = 900)
    {
        std::string error;
        REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine,
                                     error));
        AppShellOptions o;
        o.animate = false;
        o.autoRefresh = false;
        o.density = d;
        o.extensions = std::move(extensions);
        shell = std::make_unique<AppShell>(*engine, o);
        shell->setSize(width, height);
        shell->setTextFocusProbe([] { return false; });
        shell->setInputsProvider([this] { return ShellInputs{ConnectionStatus::Connected, true, {}}; });
        shell->engineClockText = [](std::int64_t) { return std::string("19:53"); };
        shell->setVisible(true); // sin ventana: sólo la marca
        tick();
    }
    void tick()
    {
        now += 100;
        shell->refresh(now);
    }
    alertsprobe::AlertsProbe alerts()
    {
        return alertsprobe::AlertsProbe(*shell);
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;
};

ext::ExtensionAlert alertOf(const std::string& key, const std::string& text, const std::string& label = {},
                            const std::string& action = {}, const std::string& extensionId = "ws269b.fake")
{
    ext::ExtensionAlert alert;
    alert.extensionId = extensionId;
    alert.key = key;
    alert.text = text;
    alert.actionLabel = label;
    alert.actionId = action;
    return alert;
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// CA-b1
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws269b extension alerts go to the list", "[ws269b][ws269b-alerts]")
{
    auto fake = std::make_shared<ShellFake>();
    ShellRig rig(only(fake));
    REQUIRE(fake->context == rig.shell.get());
    auto& ctx = *fake->context;
    const std::string key = "ext:ws269b.fake:a";

    // Una entrada en ámbar: nunca roja, no afecta al sonido, y la lista no se abre sola.
    ctx.postAlert(alertOf("a", "Algo que mencionar.", "Hazlo", "ws269b.hazlo"));
    REQUIRE(rig.alerts().has(key));
    const auto* notice = rig.shell->noticeCenter().find(key);
    REQUIRE(notice != nullptr);
    CHECK(notice->warning);
    CHECK_FALSE(notice->affectsSound);
    CHECK(notice->text == "Algo que mencionar.");
    CHECK(rig.alerts().state().look == AlertsLook::Amber);
    CHECK_FALSE(rig.shell->alertListOpen());
    std::cout << "ws269b entrada=" << key << " ambar=" << (rig.alerts().state().look == AlertsLook::Amber)
              << " lista_abierta=" << rig.shell->alertListOpen() << "\n";

    // La misma clave la sustituye; con el texto igual no se marca como nueva.
    rig.shell->openAlertList();
    rig.shell->closeAlertList(); // vista
    CHECK(rig.shell->noticeCenter().unseenCount() == 0);
    ctx.postAlert(alertOf("a", "Algo que mencionar.", "Hazlo", "ws269b.hazlo"));
    CHECK(rig.shell->noticeCenter().unseenCount() == 0);
    CHECK(rig.alerts().count() == 1);
    ctx.postAlert(alertOf("a", "Texto nuevo.", "Hazlo", "ws269b.hazlo"));
    CHECK(rig.alerts().count() == 1);
    CHECK(rig.alerts().textOf(key) == "Texto nuevo.");
    CHECK(rig.shell->noticeCenter().unseenCount() == 1);

    // Sobrevive a `session.new` (no es de la sesión).
    REQUIRE(rig.engine->newSession() == CommandResult::Ok);
    rig.tick();
    rig.tick();
    CHECK(rig.alerts().has(key));

    // El botón de la fila llama a `runAction(actionId)` de esa extensión.
    auto* button = rig.alerts().actionOf(key);
    REQUIRE(button != nullptr);
    CHECK(button->text() == "Hazlo");
    button->onClick();
    REQUIRE(fake->actions.size() == 1);
    CHECK(fake->actions.front() == "ws269b.hazlo");

    // Sin botón: sin `actionLabel` no hay botón y no hay acción.
    ctx.postAlert(alertOf("sin", "Sin botón."));
    CHECK(rig.alerts().actionOf("ext:ws269b.fake:sin") == nullptr);

    // `removeAlert` la quita; quitar la que no existe no es un error.
    ctx.removeAlert("ws269b.fake", "a");
    CHECK_FALSE(rig.alerts().has(key));
    ctx.removeAlert("ws269b.fake", "a");
    ctx.removeAlert("ws269b.fake", "no-existe");
    CHECK(rig.alerts().has("ext:ws269b.fake:sin"));
}

TEST_CASE_METHOD(JuceFixture, "ws269b a row button may post and remove alerts from inside its own click",
                 "[ws269b][ws269b-alerts]")
{
    // Hallazgo 3 de la QA de d2a: la lista retira las filas con diferido, así que el botón que se está ejecutando no se
    // destruye aunque la acción quite su aviso y ponga otro (la fila nueva sale igual).
    auto fake = std::make_shared<ShellFake>();
    fake->reentrant = true;
    ShellRig rig(only(fake));
    fake->context->postAlert(alertOf("a", "Primero.", "Haz", "ws269b.haz"));
    auto* button = rig.alerts().actionOf("ext:ws269b.fake:a");
    REQUIRE(button != nullptr);
    button->onClick(); // runAction -> removeAlert("a") + postAlert("b") mientras el botón de "a" sigue ejecutándose
    REQUIRE(fake->actions.size() == 1);
    CHECK_FALSE(rig.alerts().has("ext:ws269b.fake:a"));
    REQUIRE(rig.alerts().has("ext:ws269b.fake:b"));
    auto* next = rig.alerts().actionOf("ext:ws269b.fake:b");
    REQUIRE(next != nullptr);
    next->onClick();
    REQUIRE(fake->actions.size() == 2);
    CHECK(fake->actions.back() == "ws269b.otra");
}

// ---------------------------------------------------------------------------------------------------------------------
// CA-b2
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws269b restart without the confirmation", "[ws269b][ws269b-restart]")
{
    auto fake = std::make_shared<ShellFake>();
    ShellRig rig(only(fake));
    FakeRestart restart;
    restart.release = false; // `engine.shutdown` tarda: el reinicio queda «en curso»
    Release guard(restart);
    rig.shell->makeRestartSteps = [&] { return restart.steps(); };
    auto& ctx = *fake->context;

    // Los motivos son los mismos textos que el aviso V4.
    CHECK(ctx.engineRestartBlockedReason().empty());
    REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok);
    rig.engine->update(0.1);
    rig.tick();
    CHECK(ctx.engineRestartBlockedReason() == textLeaveShow());
    CHECK(ctx.requestEngineRestart() == textLeaveShow());
    CHECK(restart.made == 0); // con impedimento no se llama a nada
    REQUIRE(rig.engine->setShowMode(false) == CommandResult::Ok);
    rig.engine->update(0.1);
    rig.tick();

    rig.engine->setSessionInfo(true, "", false); // cambios sin guardar y sin sitio donde guardarlos
    rig.tick();
    CHECK(ctx.engineRestartBlockedReason() == textUnsavedChanges());
    CHECK(ctx.requestEngineRestart() == textUnsavedChanges());
    CHECK(restart.made == 0);
    rig.engine->setSessionInfo(false, "", false);
    rig.tick();

    rig.shell->setEngineAdopted(true); // un motor independiente: no es de esta aplicación
    rig.engine->setEngineLifecycle({"headless", std::nullopt});
    rig.tick();
    CHECK(ctx.engineRestartBlockedReason() == "Reinícialo desde donde lo lanzaste.");
    CHECK(ctx.requestEngineRestart() == "Reinícialo desde donde lo lanzaste.");
    CHECK(restart.made == 0);
    rig.shell->setEngineAdopted(false);
    rig.engine->setEngineLifecycle({"engine", std::nullopt});
    rig.tick();
    CHECK(ctx.engineRestartBlockedReason().empty());

    // Sin impedimento: una sola llamada a `makeRestartSteps`, «Reiniciando el motor…» en la lista y SIN la pregunta.
    CHECK(ctx.requestEngineRestart().empty());
    CHECK(restart.made == 1);
    CHECK(rig.alerts().textOf("engine.version") == "Reiniciando el motor…");
    CHECK_FALSE(rig.shell->closePanelVisible()); // ni el panel «¿Reiniciar el motor?»
    CHECK(rig.alerts().actionOf("engine.version") == nullptr);
    std::cout << "ws269b reinicio: pasos=" << restart.made << " aviso='" << rig.alerts().textOf("engine.version")
              << "' panel=" << rig.shell->closePanelVisible() << "\n";

    // Dos llamadas seguidas no lanzan dos reinicios: la segunda dice por qué no.
    CHECK_FALSE(ctx.engineRestartBlockedReason().empty());
    CHECK(ctx.requestEngineRestart() == textRestarting());
    CHECK(restart.made == 1);
    for (int i = 0; i < 200 && restart.shutdowns == 0; ++i)
        std::this_thread::sleep_for(5ms);
    CHECK(restart.shutdowns == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws269b without restart steps the extension is told it cannot restart",
                 "[ws269b][ws269b-restart]")
{
    auto fake = std::make_shared<ShellFake>();
    ShellRig rig(only(fake)); // sin `makeRestartSteps` (demos con motor simulado)
    CHECK(fake->context->engineRestartBlockedReason() == "No se puede reiniciar el motor desde aquí.");
    CHECK(fake->context->requestEngineRestart() == "No se puede reiniciar el motor desde aquí.");
    CHECK_FALSE(rig.alerts().has("engine.version"));
}

// ---------------------------------------------------------------------------------------------------------------------
// CA-b3
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws269b file chooser only through the shell", "[ws269b][ws269b-chooser]")
{
    auto fake = std::make_shared<ShellFake>();
    ShellRig rig(only(fake));
    auto& ctx = *fake->context;

    // Sin `onChooseOpenFile` no hay diálogo: false y `chosen` no se llama.
    int calls = 0;
    CHECK_FALSE(ctx.chooseFileToOpen("Cargar", "*.json", [&](const std::filesystem::path&) { ++calls; }));
    CHECK(calls == 0);

    // Inyectado: recibe título y filtros, y `chosen` recibe la ruta una sola vez.
    std::string seenTitle, seenPatterns;
    std::function<void(const std::string&)> pending;
    rig.shell->onChooseOpenFile =
        [&](const std::string& title, const std::string& patterns, std::function<void(const std::string&)> chosen)
    {
        seenTitle = title;
        seenPatterns = patterns;
        pending = std::move(chosen);
    };
    std::vector<std::filesystem::path> got;
    REQUIRE(ctx.chooseFileToOpen("Cargar una licencia", "*.json;*.lic",
                                 [&](const std::filesystem::path& p) { got.push_back(p); }));
    CHECK(seenTitle == "Cargar una licencia");
    CHECK(seenPatterns == "*.json;*.lic");
    CHECK(got.empty()); // asíncrono: nada hasta que el diálogo termina
    REQUIRE(pending);
    pending("C:/Datos/licencia.json");
    pending("C:/Datos/otra.json"); // una segunda respuesta se ignora
    REQUIRE(got.size() == 1);
    CHECK(got.front() == std::filesystem::path(u8"C:/Datos/licencia.json"));

    // Cancelado (o la guarda ocupada): ruta vacía, una vez.
    got.clear();
    REQUIRE(ctx.chooseFileToOpen("Cargar", "*.json", [&](const std::filesystem::path& p) { got.push_back(p); }));
    pending({});
    REQUIRE(got.size() == 1);
    CHECK(got.front().empty());
}

// ---------------------------------------------------------------------------------------------------------------------
// CA-b4 y CA-b5
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws269b settings sections from extensions", "[ws269b][ws269b-settings]")
{
    for (const auto density : kDensities)
    {
        auto fake = std::make_shared<ShellFake>();
        ShellRig rig(only(fake), density, 1024, 900);
        auto& settings = rig.shell->settings();
        rig.shell->openSettings(SettingsSection::Data);
        rig.tick();
        REQUIRE(rig.shell->settingsVisible());

        // El botón sale tras «Datos y sesión»: debajo en el lateral (Normal), a su derecha en la fila (Táctil).
        auto* button = settings.extensionSectionButton("ws269b.sec");
        REQUIRE(button != nullptr);
        auto* data = settings.sectionButton(SettingsSection::Data);
        REQUIRE(data != nullptr);
        if (settings.sidebarLayout())
        {
            CHECK(button->getY() > data->getY());
            CHECK(button->getX() == data->getX());
        }
        else
        {
            CHECK(button->getY() == data->getY());
            CHECK(button->getX() > data->getX());
        }
        CHECK(button->getHeight() >= (density == Density::Touch ? 56 : 44));
        CHECK(button->getRight() <= settings.getWidth()); // el rótulo cabe en la fila
        CHECK(help::idOf(*button) == "ws269b.sec");
        CHECK(help::textFor(button).isNotEmpty());
        CHECK(settings.extensionSection().empty());
        CHECK(settings.extensionView() == nullptr);

        // Elegirla crea su vista con `editable` = el de Ajustes; la de core deja de estar elegida.
        button->onClick();
        rig.tick();
        CHECK(settings.extensionSection() == "ws269b.sec");
        REQUIRE(settings.extensionView() != nullptr);
        REQUIRE(fake->log->created == 1);
        CHECK(fake->log->editable.back());
        CHECK_FALSE(data->isSelected());
        auto* view = settings.extensionView();
        const auto createdBefore = fake->log->created;

        // Sigue siendo la misma vista mientras nada cambia, y recibe el reloj de Ajustes.
        const auto ticks = fake->log->ticks;
        rig.tick();
        rig.tick();
        CHECK(settings.extensionView() == view);
        CHECK(fake->log->created == createdBefore);
        CHECK(fake->log->ticks >= ticks + 2);

        // Con SHOW se vuelve a crear en sólo lectura.
        REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok);
        rig.engine->update(0.1);
        rig.tick();
        rig.tick();
        REQUIRE(fake->log->created == createdBefore + 1);
        CHECK_FALSE(fake->log->editable.back());
        CHECK(settings.extensionSection() == "ws269b.sec");
        REQUIRE(rig.engine->setShowMode(false) == CommandResult::Ok);
        rig.engine->update(0.1);
        rig.tick();
        rig.tick();
        CHECK(fake->log->editable.back());

        // `openSettings("<id>")` la abre; un id que no existe abre Ajustes como siempre.
        rig.shell->closeSettings();
        rig.shell->openSettings(std::string_view("ws269b.sec"));
        REQUIRE(rig.shell->settingsVisible());
        CHECK(settings.extensionSection() == "ws269b.sec");
        rig.shell->closeSettings();
        rig.shell->openSettings(std::string_view("no.existe"));
        REQUIRE(rig.shell->settingsVisible());
        CHECK(settings.extensionSection().empty());
        CHECK(settings.section() == SettingsSection::Midi);
        CHECK(settings.extensionView() == nullptr);

        // Volver a una de core quita la vista aportada.
        settings.showExtensionSection("ws269b.sec");
        settings.setSection(SettingsSection::Appearance);
        CHECK(settings.extensionView() == nullptr);
        CHECK_FALSE(settings.showExtensionSection("no.existe"));
        CHECK(settings.section() == SettingsSection::Appearance);
        rig.shell->closeSettings();
    }
}

TEST_CASE_METHOD(JuceFixture, "ws269b settings sections: a Hidden extension has no button, Locked is dimmed read-only",
                 "[ws269b][ws269b-settings]")
{
    {
        auto fake = std::make_shared<ShellFake>();
        fake->state = ext::Availability::Hidden;
        ShellRig rig(only(fake));
        rig.shell->openSettings(SettingsSection::Data);
        CHECK(rig.shell->settings().extensionSectionButton("ws269b.sec") == nullptr);
        CHECK(fake->attaches == 0);
    }
    {
        auto fake = std::make_shared<ShellFake>();
        fake->state = ext::Availability::Locked;
        ShellRig rig(only(fake));
        rig.shell->openSettings(std::string_view("ws269b.sec"));
        auto* button = rig.shell->settings().extensionSectionButton("ws269b.sec");
        REQUIRE(button != nullptr);
        CHECK(button->getAlpha() < 1.0f);
        REQUIRE(rig.shell->settings().extensionView() != nullptr);
        CHECK_FALSE(fake->log->editable.back()); // sólo lectura aunque Ajustes sea editable
    }
}

TEST_CASE_METHOD(JuceFixture, "ws269b a change of availability rebuilds the sections without losing the shown one",
                 "[ws269b][ws269b-settings]")
{
    auto fake = std::make_shared<ShellFake>();
    ShellRig rig(only(fake));
    rig.shell->openSettings(std::string_view("ws269b.sec"));
    auto& settings = rig.shell->settings();
    REQUIRE(settings.extensionSection() == "ws269b.sec");
    const auto created = fake->log->created;

    // Sin cambio visible, ni se toca la vista ni se recrean los botones.
    auto* button = settings.extensionSectionButton("ws269b.sec");
    rig.shell->rack().onExtensionsChanged();
    CHECK(settings.extensionSectionButton("ws269b.sec") == button);
    CHECK(fake->log->created == created);

    // Un cambio visible (ahora Locked): la sección sigue elegida y su vista pasa a sólo lectura.
    fake->state = ext::Availability::Locked;
    rig.shell->rack().refreshExtensions();
    rig.shell->rack().onExtensionsChanged();
    rig.tick();
    CHECK(settings.extensionSection() == "ws269b.sec");
    REQUIRE(fake->log->created == created + 1);
    CHECK_FALSE(fake->log->editable.back());

    // La sección desaparece (otra extensión con otro id de sección): vuelve a una de core.
    fake->sectionId = "ws269b.otra";
    rig.shell->rack().onExtensionsChanged();
    rig.tick();
    CHECK(settings.extensionSection().empty());
    CHECK(settings.extensionView() == nullptr);
    CHECK(settings.extensionSectionButton("ws269b.sec") == nullptr);
    CHECK(settings.extensionSectionButton("ws269b.otra") != nullptr);
}

namespace
{
// El recorrido de cobertura de ayuda de `ws160` (Ws154WidgetTests.cpp: `visibleIn`, `isControl`, `walk`, `Coverage`),
// copiado aquí porque vive en el espacio anónimo de ese archivo y los tests existentes no se editan.
juce::Rectangle<int> visibleIn(juce::Component& root, juce::Component& c)
{
    auto r = c.getLocalBounds();
    const juce::Component* p = &c;
    while (p != &root)
    {
        if (!p->isVisible() || p->getParentComponent() == nullptr)
            return {};
        auto* parent = p->getParentComponent();
        r = (r + p->getPosition()).getIntersection(parent->getLocalBounds());
        p = parent;
    }
    return r;
}

bool isControl(juce::Component& c)
{
    if (dynamic_cast<HelpLayer*>(&c) != nullptr || dynamic_cast<HelpZone*>(&c) != nullptr)
        return false;
    if (dynamic_cast<juce::ScrollBar*>(&c) != nullptr || dynamic_cast<juce::Viewport*>(&c) != nullptr)
        return false;
    if (dynamic_cast<juce::TextEditor*>(&c) != nullptr || dynamic_cast<juce::Button*>(&c) != nullptr ||
        dynamic_cast<juce::Slider*>(&c) != nullptr || dynamic_cast<juce::ComboBox*>(&c) != nullptr)
        return true;
    if (auto* d = dynamic_cast<DesignComponent*>(&c); d != nullptr && d->isInteractive())
        return true;
    if (dynamic_cast<WsButton*>(&c) != nullptr || dynamic_cast<StateToggle*>(&c) != nullptr ||
        dynamic_cast<ConfirmButton*>(&c) != nullptr || dynamic_cast<NumberStepper*>(&c) != nullptr)
        return true;
    if (c.getWantsKeyboardFocus() && c.getNumChildComponents() == 0)
        return true;
    if (c.isAccessible())
        if (auto* h = c.getAccessibilityHandler())
        {
            using R = juce::AccessibilityRole;
            switch (h->getRole())
            {
            case R::button:
            case R::toggleButton:
            case R::radioButton:
            case R::slider:
            case R::comboBox:
            case R::editableText:
            case R::menuItem:
                return true;
            default:
                break;
            }
        }
    return false;
}

struct Coverage
{
    int controls = 0;
    int withHelp = 0;
    std::vector<std::string> missing;
    std::set<std::string> ids;
    std::set<std::string> inherited; ///< sin ayuda propia, con la de un ascendiente
};

void walk(juce::Component& root, juce::Component& c, Coverage& out)
{
    for (auto* child : c.getChildren())
    {
        if (!child->isVisible())
            continue;
        walk(root, *child, out);
        if (visibleIn(root, *child).isEmpty() || !isControl(*child))
            continue;
        ++out.controls;
        if (help::textFor(child).isEmpty())
        {
            out.missing.push_back(std::string(typeid(*child).name()) + " \"" + child->getTitle().toStdString() + "\"");
            continue;
        }
        ++out.withHelp;
        auto* owner = help::ownerOf(child);
        out.ids.insert(help::idOf(*owner).toStdString());
        if (owner != child)
            out.inherited.insert(std::string(typeid(*child).name()) + " -> " + help::idOf(*owner).toStdString());
    }
}

Coverage measureUnder(AppShell& shell, juce::Component& layer)
{
    Coverage out;
    walk(shell, layer, out);
    return out;
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws269b help coverage with an extension section", "[ws269b][ws269b-help][ws160]")
{
    // El recorrido de ws160 sobre el ARBOL de componentes de Ajustes con la sección falsa elegida (y con una de core
    // para comparar): Normal y Táctil, con y sin SHOW. Mismo criterio: todo control visible lleva ayuda PROPIA
    // registrada.
    for (const auto density : kDensities)
    {
        auto fake = std::make_shared<ShellFake>();
        ShellRig rig(only(fake), density, 1400, 3000);
        for (const bool show : {false, true})
        {
            REQUIRE((rig.engine->setShowMode(show) != CommandResult::Invalid));
            rig.engine->update(0.1);
            rig.tick();
            for (const bool aportada : {false, true})
            {
                if (aportada)
                    rig.shell->openSettings(std::string_view("ws269b.sec"));
                else
                    rig.shell->openSettings(SettingsSection::Data);
                rig.tick();
                auto& settings = rig.shell->settings();
                REQUIRE(settings.extensionSection().empty() != aportada);
                const auto cov = measureUnder(*rig.shell, settings);
                INFO(std::string(density == Density::Touch ? "tactil" : "normal")
                     << (show ? " con SHOW" : "") << (aportada ? " aportada" : " core"));
                std::string list;
                for (const auto& m : cov.missing)
                    list += "\n  sin ayuda: " + m;
                for (const auto& m : cov.inherited)
                    list += "\n  hereda: " + m;
                INFO(list);
                CHECK(cov.missing.empty());
                CHECK(cov.inherited.empty());
                CHECK(cov.controls >=
                      (aportada ? 8 : 10)); // cerrar, seis secciones y la vista, o el contenido de Datos
                for (const auto& id : cov.ids)
                    CHECK(help::find(id) != nullptr);
                if (aportada)
                {
                    auto* view = dynamic_cast<FakeSectionView*>(settings.extensionView());
                    REQUIRE(view != nullptr);
                    CHECK(cov.ids.count("ws269b.btn") == 1); // el botón de la vista salió en el recorrido, con su ayuda
                    CHECK(cov.ids.count("ws269b.sec") == 1); // y el botón de la sección
                    CHECK(view->button().isEnabled() == !show);
                }
                std::cout << "ws269b cobertura " << (density == Density::Touch ? "tactil" : "normal")
                          << (show ? " SHOW" : "") << (aportada ? " aportada" : " core") << ": " << cov.withHelp
                          << " de " << cov.controls << " controles con ayuda propia\n";
            }
            rig.shell->closeSettings();
        }
    }
}

TEST_CASE_METHOD(JuceFixture, "ws269b help coverage fails when the section does not register a control's help",
                 "[ws269b][ws269b-help][ws160]")
{
    // El recorrido de árbol detecta un control sin ayuda aunque no esté en ninguna lista: la vista falsa no marca su
    // botón.
    for (const auto density : kDensities)
    {
        auto fake = std::make_shared<ShellFake>();
        fake->log->helpForButton = false;
        ShellRig rig(only(fake), density, 1400, 3000);
        rig.shell->openSettings(std::string_view("ws269b.sec"));
        rig.tick();
        const auto cov = measureUnder(*rig.shell, rig.shell->settings());
        REQUIRE(cov.missing.size() == 1);
        std::cout << "ws269b cobertura (mutacion de la extension falsa): " << cov.missing.front() << "\n";
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// CA-b9 (condición C1 de la QA de d2a): `refreshExtensions` cumple el contrato de attach/detach
// ---------------------------------------------------------------------------------------------------------------------

namespace
{
struct RackRig
{
    explicit RackRig(ext::UiExtensions extensions)
    {
        std::string error;
        REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine,
                                     error));
        RackViewOptions options;
        options.animate = false;
        options.extensions = std::move(extensions);
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->setSize(1366, 768);
        rack->setVisible(true);
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws269b refresh keeps the attach contract", "[ws269b][ws269b-refresh]")
{
    auto late = std::make_shared<ShellFake>("ws269b.fake"); // oculta al adjuntar, luego visible, oculta, visible
    late->state = ext::Availability::Hidden;
    auto steady = std::make_shared<ShellFake>("ws269b.steady"); // siempre visible
    ext::UiExtensions list;
    list.push_back(late);
    list.push_back(steady);
    auto rig = std::make_unique<RackRig>(std::move(list));
    auto& rack = *rig->rack;

    // Oculta al adjuntar: ni `attach`, ni ayuda, ni pestaña. La otra, adjuntada una vez.
    CHECK(late->attaches == 0);
    CHECK(help::find("ws269b.sec") == nullptr);
    CHECK(steady->attaches == 1);
    CHECK(help::find("ws269b.other") != nullptr);
    CHECK(rack.cutsPanel().tabButtonFor("ws269b.fake.tab") == nullptr);

    // Pasa a visible y la app lo avisa: recibe `attach` y su ayuda ANTES de que se cree ninguna vista suya.
    late->state = ext::Availability::Available;
    rack.refreshExtensions();
    CHECK(late->attaches == 1);
    CHECK(help::find("ws269b.sec") != nullptr);
    CHECK(late->context != nullptr);
    CHECK(steady->attaches == 1); // la que no cambió no se toca
    REQUIRE(rack.cutsPanel().tabButtonFor("ws269b.fake.tab") != nullptr);
    rack.cutsPanel().setClock([] { return std::int64_t{1'800'000'000'000}; });
    rig->engine->setCutsNow(1'800'000'000'000, "2026-11-12T21:30:00.000+01:00");
    auto& counter = rack.topBar().cutsCounter();
    REQUIRE(counter.onClick);
    counter.onClick(); // abre el panel de cortes: ahora la vista de la pestaña puede crearse
    rack.cutsPanel().setTab("ws269b.fake.tab");
    REQUIRE(late->tabViews == 1);
    CHECK(late->attachesAtTabView == 1); // cuando se creó la vista, `attach` ya se había llamado
    CHECK(late->helpAtTabView);          // y la ayuda ya estaba registrada
    std::cout << "ws269b refresh: attaches=" << late->attaches << " detaches=" << late->detaches
              << " ayuda=" << (help::find("ws269b.sec") != nullptr) << " atTabView=" << late->attachesAtTabView << "\n";

    // Una adjuntada que pasa a oculta recibe `detach` y retira su ayuda.
    late->state = ext::Availability::Hidden;
    rack.refreshExtensions();
    CHECK(late->detaches == 1);
    CHECK(late->context == nullptr);
    CHECK(help::find("ws269b.sec") == nullptr);
    CHECK(rack.cutsPanel().tabButtonFor("ws269b.fake.tab") == nullptr);
    rack.refreshExtensions(); // otra vez sin cambio: ni otro `detach`
    CHECK(late->detaches == 1);

    // Y vuelve: segundo `attach` con su ayuda otra vez.
    late->state = ext::Availability::Available;
    rack.refreshExtensions();
    CHECK(late->attaches == 2);
    CHECK(help::find("ws269b.sec") != nullptr);

    // `detach()` del registro: una sola vez a cada adjuntada, ninguna a la que no lo está.
    rack.extensions().detach();
    CHECK(late->detaches == 2);
    CHECK(steady->detaches == 1);
    CHECK(help::find("ws269b.sec") == nullptr);
    CHECK(help::find("ws269b.other") == nullptr);
    rack.extensions().detach(); // idempotente
    CHECK(late->detaches == 2);
    CHECK(steady->detaches == 1);
    rig.reset(); // el destructor del registro vuelve a llamar a `detach()`: nada se repite
    CHECK(late->detaches == 2);
    CHECK(steady->detaches == 1);

    // Si al soltar el Rack está oculta, tampoco recibe `detach` (ya lo recibió al ocultarse).
    auto only1 = std::make_shared<ShellFake>("ws269b.fake");
    auto rig2 = std::make_unique<RackRig>(only(only1));
    CHECK(only1->attaches == 1);
    only1->state = ext::Availability::Hidden;
    rig2->rack->refreshExtensions();
    CHECK(only1->detaches == 1);
    rig2.reset();
    CHECK(only1->detaches == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws269b refresh with a rejected help still attaches and notes it",
                 "[ws269b][ws269b-refresh]")
{
    // Hallazgo 4 de la QA: al re-adjuntar una extensión cuya ayuda choca con otra, `registerEntries` rechaza el lote
    // entero; el registro lo anota en `rejected()` y adjunta igual (como el primer `attach`).
    auto owner = std::make_shared<ShellFake>("ws269b.owner"); // ya tiene «ws269b.dup»
    owner->forcedHelp = "ws269b.dup";
    auto late = std::make_shared<ShellFake>("ws269b.late"); // oculta al adjuntar; su ayuda choca
    late->forcedHelp = "ws269b.dup";
    late->state = ext::Availability::Hidden;
    ext::UiExtensions list;
    list.push_back(owner);
    list.push_back(late);
    RackRig rig(std::move(list));
    auto& registry = rig.rack->extensions();
    CHECK(registry.rejected().empty());
    late->state = ext::Availability::Available;
    rig.rack->refreshExtensions();
    CHECK(late->attaches == 1); // adjunta igual
    bool noted = false;
    for (const auto& m : registry.rejected())
        noted = noted || m.find("ayuda rechazada") != std::string::npos;
    CHECK(noted);
    // Al ocultarla de nuevo no retira nada ajeno: la ayuda de la dueña sigue.
    late->state = ext::Availability::Hidden;
    rig.rack->refreshExtensions();
    CHECK(late->detaches == 1);
    CHECK(help::find("ws269b.dup") != nullptr);
}
