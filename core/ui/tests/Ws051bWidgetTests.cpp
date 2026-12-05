// WS-051 (b): exportar el informe de diagnóstico desde I/O y Ajustes dentro de AppShell, sobre el motor simulado
// (MockEngine). Sin ventanas reales, sin explorador de archivos ni diálogo nativo (las dos acciones se inyectan), sin
// dispositivos ni entrada simulada: las pulsaciones llaman a los mismos manejadores que un toque. Nombres de TEST_CASE
// sólo ASCII (ctest/Windows).

#include "AlertsProbe.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/rack/DiagnosticsLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

std::unique_ptr<MockEngine> makeMock()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(MockEngine::loadFile(std::filesystem::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline",
                                 MockScenario::Demo, kReferenceLimits, engine, error));
    return engine;
}

AppShellOptions options(Density density)
{
    AppShellOptions o;
    o.density = density;
    o.animate = false;
    o.autoRefresh = false;
    return o;
}

constexpr const char* kFolder = "C:/Users/tecnico/AppData/Local/BacklineDSP/diagnostics";

struct Rig
{
    std::unique_ptr<MockEngine> mock = makeMock();
    AppShell shell;
    std::vector<std::string> openedFolders;  ///< lo que recibió la acción inyectada de "Abrir carpeta"
    std::vector<std::string> suggestions;    ///< rutas sugeridas al diálogo inyectado
    std::optional<std::string> dialogAnswer; ///< ruta que "elige" el usuario en el diálogo inyectado
    juce::uint32 now = 1000;

    explicit Rig(Density density = Density::Normal, int w = 1280, int h = 760) : shell(*mock, options(density))
    {
        mock->setDiagnosticsFolder(kFolder);
        shell.setSize(w, h);
        SettingsInfo info;
        info.dataDir = "C:/Users/tecnico/AppData/Local/BacklineDSP";
        shell.setSettingsInfo(info);
        shell.onOpenFolder = [this](const std::string& folder) { openedFolders.push_back(folder); };
        shell.onChooseSavePath = [this](const std::string& suggested, std::function<void(const std::string&)> chosen)
        {
            suggestions.push_back(suggested);
            if (dialogAnswer)
                chosen(*dialogAnswer);
        };
        shell.refresh(now);
    }

    void tick()
    {
        now += 100;
        shell.refresh(now);
    }

    /// La lista de avisos (WS-253 a): el informe guardado es una entrada con «Abrir carpeta».
    alertsprobe::AlertsProbe alerts()
    {
        return alertsprobe::AlertsProbe(shell);
    }

    IoView& openIo()
    {
        shell.rack().runAction("view:io");
        REQUIRE(shell.rack().ioVisible());
        return *shell.rack().ioView();
    }
};
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws051b widgets: I/O exports with the default path, no dialog, and the list entry offers the folder",
                 "[ws051b][widgets]")
{
    Rig rig;
    auto& io = rig.openIo();
    CHECK(io.exportButton().getHeight() > 0); // está colocado en la columna izquierda

    CHECK_FALSE(rig.shell.noticeVisible());
    io.exportButton().onClick();
    CHECK(rig.mock->diagnosticsSaveCalls() == std::vector<std::string>{""}); // ruta por defecto, nada que elegir
    CHECK(rig.suggestions.empty());                                          // ningún diálogo
    rig.tick();

    // WS-253 (a), N2: «Informe guardado en…» es la única confirmación que se conserva y va a la LISTA (no flota).
    CHECK_FALSE(rig.shell.noticeVisible());
    CHECK_FALSE(rig.shell.alertListOpen()); // nunca se abre sola
    REQUIRE(rig.alerts().has("diagnostics.saved"));
    CHECK(rig.alerts().textOf("diagnostics.saved") ==
          std::string("Informe guardado en ") + kFolder + "/backlinedsp-20261029-120000.md");
    CHECK(rig.shell.reportFolder() == kFolder);
    auto* openFolder = rig.alerts().actionOf("diagnostics.saved");
    REQUIRE(openFolder != nullptr);
    CHECK(openFolder->text().toStdString() == "Abrir carpeta");
    CHECK(rig.openedFolders.empty()); // nada abre el explorador por sí solo (ni abrir la lista)

    openFolder->onClick(); // el clic real
    CHECK(rig.openedFolders == std::vector<std::string>{kFolder});
    rig.tick();
    CHECK(rig.openedFolders.size() == 1);
    CHECK(rig.mock->diagnosticsSaveCalls().size() == 1); // refrescar no vuelve a guardar ni a avisar
}

TEST_CASE_METHOD(JuceFixture, "ws051b widgets: without an injected action the Open folder button does nothing",
                 "[ws051b][widgets]")
{
    Rig rig;
    rig.shell.onOpenFolder = nullptr;
    rig.openIo().exportButton().onClick();
    rig.tick();
    REQUIRE(rig.alerts().actionOf("diagnostics.saved") != nullptr);
    rig.alerts().actionOf("diagnostics.saved")->onClick();
    CHECK(rig.openedFolders.empty());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws051b widgets: Save as asks the dialog only from the click, saves there and a cancel does nothing",
                 "[ws051b][widgets]")
{
    Rig rig;
    auto& io = rig.openIo();
    CHECK(rig.suggestions.empty()); // abrir la pantalla no abre ningún diálogo

    // Cancelar: el diálogo no llama a `chosen`.
    rig.dialogAnswer = std::nullopt;
    io.exportAsButton().onClick();
    REQUIRE(rig.suggestions.size() == 1);
    CHECK(rig.suggestions[0].rfind("C:/Users/tecnico/AppData/Local/BacklineDSP/diagnostics/backlinedsp-", 0) == 0);
    CHECK(rig.suggestions[0].size() > 20);
    CHECK(rig.suggestions[0].substr(rig.suggestions[0].size() - 3) == ".md");
    CHECK(rig.mock->diagnosticsSaveCalls().empty());
    rig.tick();
    CHECK_FALSE(rig.shell.noticeVisible());

    // Elegir una ruta: se guarda ahí y la entrada de la lista lleva su carpeta.
    rig.dialogAnswer = std::string("D:/Bolo/informes/caida.md");
    io.exportAsButton().onClick();
    CHECK(rig.mock->diagnosticsSaveCalls() == std::vector<std::string>{"D:/Bolo/informes/caida.md"});
    rig.tick();
    REQUIRE(rig.alerts().actionOf("diagnostics.saved") != nullptr);
    CHECK(rig.shell.reportFolder() == "D:/Bolo/informes");
    CHECK(rig.alerts().textOf("diagnostics.saved") == "Informe guardado en D:/Bolo/informes/caida.md");
}

TEST_CASE_METHOD(JuceFixture, "ws051b widgets: Save as without a dialog says it is unavailable", "[ws051b][widgets]")
{
    Rig rig;
    rig.shell.onChooseSavePath = nullptr;
    rig.openIo().exportAsButton().onClick();
    REQUIRE(rig.shell.noticeVisible()); // un «no se pudo» sale en la línea de motivo
    CHECK(rig.shell.noticeText().contains("no está disponible"));
    CHECK_FALSE(rig.alerts().has("diagnostics.saved"));
    CHECK(rig.mock->diagnosticsSaveCalls().empty());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws051b widgets: Settings Data and session exports too, also in SHOW, with the privacy notice",
                 "[ws051b][widgets]")
{
    Rig rig;
    rig.shell.openSettings(SettingsSection::Data);
    auto& settings = rig.shell.settings();
    REQUIRE(settings.exportButton() != nullptr);
    REQUIRE(settings.exportAsButton() != nullptr);
    CHECK(settings.exportButton()->text().toStdString() == diagnosticsExportLabel());
    CHECK(settings.exportAsButton()->text().toStdString() == diagnosticsSaveAsLabel());

    settings.exportButton()->onClick();
    rig.tick();
    REQUIRE(rig.alerts().has("diagnostics.saved"));
    CHECK(rig.shell.settingsVisible()); // el informe guardado no cierra Ajustes (la entrada va a la lista)
    auto* open = rig.alerts().actionOf("diagnostics.saved"); // abre la lista encima de Ajustes, sin cerrarla
    REQUIRE(open != nullptr);
    CHECK(rig.shell.settingsVisible());
    CHECK(rig.shell.getLocalBounds().contains(
        rig.shell.getLocalArea(&rig.shell.rack().cutsPanel(), rig.shell.rack().cutsPanel().cardBounds())));
    rig.shell.closeAlertList();

    // El modo SHOW deja la pantalla en sólo lectura, pero el informe sólo lee: sigue disponible.
    REQUIRE(rig.mock->setShowMode(true) == CommandResult::Ok);
    rig.tick();
    settings.setSection(SettingsSection::Data);
    rig.tick();
    REQUIRE(settings.exportButton() != nullptr);
    CHECK(settings.exportButton()->isEnabled());
    CHECK(settings.exportAsButton()->isEnabled());
    settings.exportButton()->onClick();
    CHECK(rig.mock->diagnosticsSaveCalls().size() == 2);

    rig.dialogAnswer = std::string("E:/pendrive/informe.md");
    settings.exportAsButton()->onClick();
    CHECK(rig.mock->diagnosticsSaveCalls().back() == "E:/pendrive/informe.md");
}

TEST_CASE_METHOD(JuceFixture,
                 "ws051b widgets: a failed export shows the engine reason as an error, with no folder button",
                 "[ws051b][widgets]")
{
    Rig rig;
    rig.mock->failNextDiagnostics("El disco está lleno");
    rig.openIo().exportButton().onClick();
    rig.tick();
    REQUIRE(rig.shell.noticeVisible()); // un fallo de una orden sale en la línea de motivo
    CHECK(rig.shell.noticeText().toStdString() == "No se pudo exportar el informe: El disco está lleno");
    CHECK_FALSE(rig.alerts().has("diagnostics.saved"));
}

TEST_CASE_METHOD(JuceFixture,
                 "ws051b widgets: the folder entry stays in the list: another notice or the time do not remove it, a "
                 "new report replaces it",
                 "[ws051b][widgets]")
{
    // WS-253 (a): ya no hay aviso flotante que caduque o que otro sustituya; la entrada vive en la lista hasta cambiar
    // de sesión. Un informe nuevo reemplaza al anterior (misma clave: no se acumulan) con su carpeta.
    Rig rig;
    rig.openIo().exportButton().onClick();
    rig.tick();
    REQUIRE(rig.alerts().has("diagnostics.saved"));

    rig.shell.showNotice({NoticeKind::Info, "Otro aviso"}); // una confirmación: no se muestra y no toca la lista
    CHECK(rig.alerts().has("diagnostics.saved"));
    rig.shell.showNotice({NoticeKind::Error, "Un motivo cualquiera"}); // un motivo va a la línea, no a la lista
    CHECK(rig.alerts().has("diagnostics.saved"));
    CHECK(rig.alerts().count() == 1);

    rig.shell.refresh(juce::Time::getMillisecondCounter() + 3'600'000); // pasa una hora
    CHECK_FALSE(rig.shell.noticeVisible());                             // la línea de motivo se borró sola...
    CHECK(rig.alerts().has("diagnostics.saved"));                       // ...la entrada de la lista, no
    CHECK(rig.shell.reportFolder() == kFolder);

    rig.openIo().exportButton().onClick();
    rig.tick();
    CHECK(rig.alerts().count() == 1); // el informe nuevo reemplaza al anterior: una sola entrada
    CHECK(rig.mock->diagnosticsSaveCalls().size() == 2);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws051b widgets: every export button and the folder button meet the touch target of the density",
                 "[ws051b][widgets][touch]")
{
    struct Case
    {
        Density density;
        int w, h;
    };
    for (const auto c :
         {Case{Density::Normal, 1280, 760}, Case{Density::Touch, 1024, 768}, Case{Density::Touch, 820, 600}})
    {
        Rig rig(c.density, c.w, c.h);
        const int minimum = minTouchTarget(c.density);
        INFO("densidad " << static_cast<int>(c.density) << " " << c.w << "x" << c.h);

        auto& io = rig.openIo();
        for (auto* b : {&io.exportButton(), &io.exportAsButton()})
        {
            CHECK(b->getHeight() >= minimum);
            CHECK(b->getWidth() >= minimum);
            REQUIRE(b->getParentComponent() != nullptr);
            CHECK(b->getRight() <= b->getParentComponent()->getWidth()); // cabe en la columna, sin salirse
        }
        io.exportButton().onClick();
        rig.tick();
        auto* openButton = rig.alerts().actionOf("diagnostics.saved");
        REQUIRE(openButton != nullptr);
        auto& open = *openButton;
        CHECK(open.getHeight() >= minimum);
        CHECK(open.getWidth() >= minimum);
        CHECK(rig.shell.getLocalBounds().contains(
            rig.shell.getLocalArea(&rig.shell.rack().cutsPanel(), rig.shell.rack().cutsPanel().cardBounds())));
        rig.shell.closeAlertList();

        rig.shell.openSettings(SettingsSection::Data);
        for (auto* b : rig.shell.settings().allButtons())
        {
            CHECK(b->getHeight() >= minimum);
            CHECK(b->getWidth() >= minimum);
        }
    }
}
