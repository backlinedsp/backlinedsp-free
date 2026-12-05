// WS-087: carpetas de escaneo en Ajustes > Plugins y el acceso "Carpetas..." de la biblioteca, dentro de AppShell sobre
// el motor simulado (MockEngine) y una biblioteca de mentira. El diálogo nativo de carpeta no se abre nunca: el
// selector se sustituye por una ruta inyectada. Sin ventanas reales, sin plugins del usuario (sólo carpetas temporales
// propias) y sin entrada simulada: las pulsaciones llaman a los mismos manejadores que un toque. Nombres de TEST_CASE
// sólo ASCII.

#include "Ws087Support.h"

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp;
using namespace backlinedsp::ui;
namespace fs = std::filesystem;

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
    REQUIRE(MockEngine::loadFile(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline",
                                 MockScenario::Demo, kReferenceLimits, engine, error));
    return engine;
}

struct Rig
{
    ws087::TempDir tmp;
    std::unique_ptr<MockEngine> mock = makeMock();
    ws087::StubLibrary library;
    AppShell shell;
    juce::uint32 now = 1000;
    int pickerCalls = 0;
    std::string pickerAnswer; ///< ruta que "elige" el usuario en el diálogo; vacía = cancela

    static AppShellOptions options(Density density)
    {
        AppShellOptions o;
        o.density = density;
        o.animate = false;
        o.autoRefresh = false;
        return o;
    }

    explicit Rig(Density density = Density::Normal, int w = 1280, int h = 760) : shell(*mock, options(density))
    {
        shell.setSize(w, h);
        shell.rack().setPluginLibrary(&library, tmp.path / "datos");
        shell.settings().onPickFolder = [this](std::function<void(const std::string&)> chosen)
        {
            ++pickerCalls;
            chosen(pickerAnswer); // "" = cancelado (el selector siempre responde: la guarda de diálogos se suelta)
        };
        shell.refresh(now);
    }

    void tick()
    {
        now += 100;
        shell.refresh(now);
    }

    SettingsView& openPlugins()
    {
        shell.openSettings(SettingsSection::Plugins);
        tick();
        return shell.settings();
    }

    /// Lo que quedó escrito en disco (lo que vería el próximo arranque).
    LibraryPrefs saved() const
    {
        LibraryPrefs prefs(tmp.path / "datos");
        prefs.load();
        return prefs;
    }
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws087 widgets: Settings has a Plugins section that lists standard folders read only",
                 "[ws087][widgets]")
{
    Rig rig;
    rig.shell.openSettings();
    REQUIRE(rig.shell.settings().sectionButton(SettingsSection::Plugins) != nullptr);
    CHECK(rig.shell.settings().sectionButton(SettingsSection::Plugins)->text() == "Plugins");

    auto& settings = rig.openPlugins();
    CHECK(settings.section() == SettingsSection::Plugins);
    CHECK(settings.folderRows().empty());
    REQUIRE(settings.addFolderButton() != nullptr);
    CHECK(settings.addFolderButton()->isEnabled());
    CHECK(settings.addFolderButton()->text().toStdString().find("Añadir carpeta") == 0);
    CHECK(settings.removeFolderButton(0) == nullptr); // aún no hay carpetas propias
    CHECK(rig.pickerCalls == 0);                      // abrir la sección no abre ningún diálogo
    CHECK(rig.library.extra.empty());
}

TEST_CASE_METHOD(JuceFixture, "ws087 widgets: Add folder asks the picker only from the click and persists the folder",
                 "[ws087][widgets]")
{
    Rig rig;
    auto& settings = rig.openPlugins();
    const auto disk = rig.tmp.folder("DiscoD/Plugins");

    // Cancelar el diálogo no cambia nada.
    rig.pickerAnswer.clear();
    settings.addFolderButton()->onClick();
    CHECK(rig.pickerCalls == 1);
    rig.tick();
    CHECK(settings.folderRows().empty());

    rig.pickerAnswer = disk;
    settings.addFolderButton()->onClick();
    CHECK(rig.pickerCalls == 2);
    rig.tick();
    REQUIRE(settings.folderRows().size() == 1);
    CHECK(settings.folderRows()[0].path == disk);
    CHECK(settings.folderRows()[0].status == FolderStatus::Ok);
    CHECK(settings.folderMessage().find("Carpeta añadida") == 0);
    CHECK(settings.offersScan());

    // Persiste (plugin-library.json) y se le dice a la biblioteca para el próximo escaneo.
    CHECK(rig.saved().scanFolders() == std::vector<std::string>{disk});
    CHECK(rig.library.extra == std::vector<std::string>{disk});
    CHECK(rig.library.scanCalls == 0); // añadir no escanea solo
}

TEST_CASE_METHOD(JuceFixture, "ws087 widgets: Scan now sends the folders with the scan and Remove drops them",
                 "[ws087][widgets]")
{
    Rig rig;
    auto& settings = rig.openPlugins();
    const auto a = rig.tmp.folder("A");
    const auto b = rig.tmp.folder("B");
    CHECK(settings.addScanFolder(a) == AddFolderResult::Added);
    CHECK(settings.addScanFolder(b) == AddFolderResult::Added);
    rig.tick();
    REQUIRE(settings.folderRows().size() == 2);
    REQUIRE(settings.scanNowButton() != nullptr);
    CHECK(settings.scanNowButton()->isEnabled());

    settings.scanNowButton()->onClick();
    CHECK(rig.library.scanCalls == 1);
    CHECK(rig.library.extraAtScan == std::vector<std::string>{a, b});
    CHECK_FALSE(rig.library.lastRescanAll);
    CHECK_FALSE(settings.offersScan());

    REQUIRE(settings.removeFolderButton(0) != nullptr);
    settings.removeFolderButton(0)->onClick();
    rig.tick();
    REQUIRE(settings.folderRows().size() == 1);
    CHECK(settings.folderRows()[0].path == b);
    CHECK(rig.saved().scanFolders() == std::vector<std::string>{b});
    CHECK(rig.library.extra == std::vector<std::string>{b});
    CHECK(settings.folderMessage().find("Carpeta quitada") == 0);
    CHECK(settings.removeFolderButton(1) == nullptr);
}

TEST_CASE_METHOD(JuceFixture, "ws087 widgets: duplicates, missing folders and files explain why they were not added",
                 "[ws087][widgets]")
{
    Rig rig;
    auto& settings = rig.openPlugins();
    const auto a = rig.tmp.folder("A");
    REQUIRE(settings.addScanFolder(a) == AddFolderResult::Added);

    CHECK(settings.addScanFolder(a + "/") == AddFolderResult::Duplicate);
    CHECK(settings.folderMessage() == "Esa carpeta ya está en la lista");

    CHECK(settings.addScanFolder((rig.tmp.path / "nada").generic_string()) == AddFolderResult::Missing);
    CHECK(settings.folderMessage() == "La carpeta no existe");
    CHECK_FALSE(settings.offersScan());

    const auto file = rig.tmp.path / "x.txt";
    std::ofstream(file) << "x";
    CHECK(settings.addScanFolder(file.generic_string()) == AddFolderResult::NotAFolder);
    rig.tick();
    CHECK(settings.folderRows().size() == 1);
    CHECK(rig.saved().scanFolders().size() == 1);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws087 widgets: a saved folder that is gone shows amber with the reason and is not scanned",
                 "[ws087][widgets]")
{
    Rig rig;
    const auto here = rig.tmp.folder("aqui");
    const auto gone = rig.tmp.folder("disco-usb");
    {
        LibraryPrefs prefs(rig.tmp.path / "datos");
        REQUIRE(prefs.addScanFolder(gone) == AddFolderResult::Added);
        REQUIRE(prefs.addScanFolder(here) == AddFolderResult::Added);
    }
    fs::remove_all(gone);                                                    // desconectan el disco antes de arrancar
    rig.shell.rack().setPluginLibrary(&rig.library, rig.tmp.path / "datos"); // la app relee el perfil al arrancar

    auto& settings = rig.openPlugins();
    REQUIRE(settings.folderRows().size() == 2);
    CHECK(settings.folderRows()[0].path == gone);
    CHECK(settings.folderRows()[0].status == FolderStatus::Missing);
    CHECK(settings.folderRows()[1].status == FolderStatus::Ok);
    CHECK(settings.removeFolderButton(0)->isEnabled()); // se puede quitar aunque no exista

    settings.scanNowButton()->onClick();
    CHECK(rig.library.extraAtScan == std::vector<std::string>{here}); // la ausente se omite

    // El disco vuelve: tras la comprobación periódica (3 s) la fila pasa a normal y entra en el escaneo.
    fs::create_directories(gone);
    rig.now += 3500;
    rig.shell.refresh(rig.now);
    CHECK(settings.folderRows()[0].status == FolderStatus::Ok);
}

TEST_CASE_METHOD(JuceFixture, "ws087 widgets: each folder shows what the scan found in it", "[ws087][widgets]")
{
    Rig rig;
    auto& settings = rig.openPlugins();
    const auto disk = rig.tmp.folder("Plugins");
    REQUIRE(settings.addScanFolder(disk) == AddFolderResult::Added);
    rig.tick();
    CHECK(settings.folderRows()[0].found.empty()); // todavía nada

    for (const auto* name : {"Uno", "Dos", "Tres"})
        rig.library.addPlugin(disk + "/Sub", name, PluginFormatId::Vst3);
    rig.library.addPlugin(disk, "Claro", PluginFormatId::Clap);
    rig.library.addPlugin("C:/Otra/Parte", "Ajeno", PluginFormatId::Vst3);
    rig.tick();
    CHECK(settings.folderRows()[0].found == "3 VST3 · 1 CLAP");
}

TEST_CASE_METHOD(JuceFixture, "ws087 widgets: dropped folders are added, files are ignored", "[ws087][widgets]")
{
    Rig rig;
    auto& settings = rig.openPlugins();
    const auto a = rig.tmp.folder("A");
    const auto b = rig.tmp.folder("B");
    const auto file = rig.tmp.path / "suelto.vst3";
    std::ofstream(file) << "x";

    CHECK_FALSE(settings.isInterestedInFileDrag(juce::StringArray(file.generic_string())));
    juce::StringArray both;
    both.add(a);
    both.add(file.generic_string());
    both.add(b);
    CHECK(settings.isInterestedInFileDrag(both));

    settings.filesDropped(both, 10, 10);
    REQUIRE(settings.folderRows().size() == 2);
    CHECK(settings.folderRows()[0].path == a);
    CHECK(settings.folderRows()[1].path == b);
    CHECK(settings.folderMessage() == "2 carpetas añadidas");
    CHECK(rig.saved().scanFolders() == std::vector<std::string>{a, b});
    CHECK(rig.pickerCalls == 0); // arrastrar no usa el diálogo

    // Otra sección no acepta soltar carpetas.
    settings.setSection(SettingsSection::Midi);
    CHECK_FALSE(settings.isInterestedInFileDrag(both));
}

TEST_CASE_METHOD(JuceFixture, "ws087 widgets: SHOW leaves the folders read only", "[ws087][widgets][show]")
{
    Rig rig;
    auto& settings = rig.openPlugins();
    const auto a = rig.tmp.folder("A");
    const auto b = rig.tmp.folder("B");
    REQUIRE(settings.addScanFolder(a) == AddFolderResult::Added);
    rig.tick();

    REQUIRE(rig.mock->setShowMode(true) == CommandResult::Ok);
    rig.tick();
    REQUIRE(settings.addFolderButton() != nullptr);
    CHECK_FALSE(settings.addFolderButton()->isEnabled());
    CHECK_FALSE(settings.scanNowButton()->isEnabled());
    REQUIRE(settings.removeFolderButton(0) != nullptr);
    CHECK_FALSE(settings.removeFolderButton(0)->isEnabled());

    // Aunque se les llame (o se suelte una carpeta), no cambia nada.
    settings.addFolderButton()->onClick();
    settings.removeFolderButton(0)->onClick();
    settings.scanNowButton()->onClick();
    CHECK(settings.addScanFolder(b) == AddFolderResult::Empty);
    CHECK_FALSE(settings.removeScanFolder(a));
    CHECK(settings.dropFolders({b}) == 0);
    CHECK_FALSE(settings.isInterestedInFileDrag(juce::StringArray(b)));
    rig.tick();
    CHECK(rig.pickerCalls == 0);
    CHECK(rig.library.scanCalls == 0);
    CHECK(settings.folderRows().size() == 1);
    CHECK(rig.saved().scanFolders() == std::vector<std::string>{a});
}

TEST_CASE_METHOD(JuceFixture, "ws087 widgets: the library scan bar has a Folders button that opens Settings > Plugins",
                 "[ws087][widgets]")
{
    Rig rig;
    rig.shell.rack().showPlugins(true);
    auto* plugins = rig.shell.rack().pluginsView();
    REQUIRE(plugins != nullptr);
    CHECK(plugins->foldersButton().getWidth() > 0);
    CHECK(plugins->foldersButton().text().toStdString().find("Carpetas") == 0);
    CHECK_FALSE(rig.shell.settingsVisible());

    plugins->foldersButton().onClick();
    REQUIRE(rig.shell.settingsVisible());
    CHECK(rig.shell.settings().section() == SettingsSection::Plugins);

    // Y el escaneo desde la propia biblioteca lleva las carpetas válidas.
    const auto a = rig.tmp.folder("A");
    REQUIRE(rig.shell.settings().addScanFolder(a) == AddFolderResult::Added);
    rig.library.extra.clear(); // como si la biblioteca no se hubiera enterado
    plugins->scanButton().onClick();
    CHECK(rig.library.scanCalls == 1);
    CHECK(rig.library.extraAtScan == std::vector<std::string>{a});
    plugins->scanAllButton().onClick();
    CHECK(rig.library.scanCalls == 2);
    CHECK(rig.library.lastRescanAll);
    CHECK(rig.library.extraAtScan == std::vector<std::string>{a});
}

TEST_CASE_METHOD(JuceFixture, "ws087 widgets: every button of the Plugins section meets the touch target",
                 "[ws087][widgets][touch]")
{
    struct Case
    {
        Density density;
        int w, h;
    };
    for (const auto& c :
         {Case{Density::Normal, 1280, 760}, Case{Density::Touch, 1024, 768}, Case{Density::Touch, 820, 600}})
    {
        Rig rig(c.density, c.w, c.h);
        auto& settings = rig.openPlugins();
        REQUIRE(settings.addScanFolder(rig.tmp.folder("Disco con un nombre bastante largo/Plugins VST3")) ==
                AddFolderResult::Added);
        REQUIRE(settings.addScanFolder(rig.tmp.folder("Otro")) == AddFolderResult::Added);
        settings.addScanFolder((rig.tmp.path / "falta").generic_string()); // un aviso también se audita
        rig.tick();
        const int minimum = minTouchTarget(c.density);
        const auto buttons = settings.allButtons();
        REQUIRE(buttons.size() >= 10);
        for (auto* b : buttons)
        {
            INFO("densidad " << static_cast<int>(c.density) << " boton " << b->text().toStdString());
            CHECK(b->getHeight() >= minimum);
            CHECK(b->getWidth() >= minimum);
        }
        // Los botones de la sección caben en el contenido (nada fuera del ancho visible).
        for (auto* b : {settings.addFolderButton(), settings.scanNowButton(), settings.removeFolderButton(0)})
        {
            REQUIRE(b != nullptr);
            CHECK(b->getRight() <= settings.getWidth());
        }
    }
}
