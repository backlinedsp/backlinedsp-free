#include "backlinedsp/audio/AudioEngine.h" // WS-023
#include "backlinedsp/core/Version.h"
#include "backlinedsp/edition/EditionLimits.h"
// --- WS-017 ---
#include "backlinedsp/engine/Engine.h"
#include "backlinedsp/plugins/ScanWorker.h"     // WS-013
#include "backlinedsp/protocol/DataMigration.h" // WS-230 (b)
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>
// --- fin WS-017 ---

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_gui_basics/juce_gui_basics.h>

#if JUCE_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h> // WS-132: AttachConsole / GetStdHandle
#endif

#include "EditionNote.h"            // WS-261
#include "backlinedsp/ui/AppRoot.h" // WS-039 (b)
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/Gallery.h"
#include "backlinedsp/ui/RackDemo.h"
#include "backlinedsp/ui/SystemQuit.h" // WS-324
#include "backlinedsp/ui/UiRestart.h"  // WS-344

#include <iostream>

namespace
{
// --- WS-016: límites de la edición Free, inyectados al motor (WS-017). WS-187: sin tope de canales ni de plugins; un
// solo cliente remoto. ---
constexpr backlinedsp::EditionLimits kEditionLimits = backlinedsp::kFreeEditionLimits;
static_assert(backlinedsp::isUnlimited(kEditionLimits.channels) &&
                  backlinedsp::isUnlimited(kEditionLimits.pluginInstances) && kEditionLimits.remoteClients == 1,
              "Free: canales y plugins sin tope, 1 cliente remoto");
// --- fin WS-016 ---

// Ventana de la galería de widgets (WS-030): `backlinedsp-free --ui-gallery [--density=compact|normal|touch]
// [--theme=dark|light] [--screenshot=ruta.png] [--quit-after=segundos] [--no-animation]`.
class GalleryWindow final : public juce::DocumentWindow
{
public:
    explicit GalleryWindow(backlinedsp::ui::GalleryOptions options)
        : juce::DocumentWindow(juce::String::fromUTF8("BacklineDSP - Galer\xc3\xad"
                                                      "a de widgets"),
                               juce::Colours::black, juce::DocumentWindow::allButtons)
    {
        setUsingNativeTitleBar(true);
        auto* gallery = new backlinedsp::ui::Gallery(std::move(options));
        gallery->onFinished = [] { juce::JUCEApplication::getInstance()->systemRequestedQuit(); };
        setContentOwned(gallery, true);
        setResizable(true, true);
        centreWithSize(gallery->getWidth(), gallery->getHeight());
        setVisible(true);
    }

    void closeButtonPressed() override
    {
        juce::JUCEApplication::getInstance()->systemRequestedQuit();
    }
};

backlinedsp::ui::GalleryOptions parseGalleryOptions(const juce::String& commandLine)
{
    backlinedsp::ui::GalleryOptions options;
    const auto value = [&](const juce::String& key) -> juce::String
    {
        for (const auto& token : juce::StringArray::fromTokens(commandLine, true))
            if (token.startsWith("--" + key + "="))
                return token.fromFirstOccurrenceOf("=", false, false).unquoted();
        return {};
    };
    if (const auto d = backlinedsp::ui::densityFromName(value("density").toStdString()))
        options.density = *d;
    if (const auto theme = backlinedsp::ui::themeFromName(value("theme").toStdString()))
        options.theme = *theme;
    if (const auto path = value("screenshot"); path.isNotEmpty())
    {
        options.screenshotPath = path;
        options.screenshotAfterMs = 1500;
    }
    options.quitAfterSeconds = value("quit-after").getIntValue();
    options.animate = !commandLine.contains("--no-animation");
    return options;
}

// --- WS-031: vista Rack con motor simulado (flag temporal hasta WS-017) ---
// `backlinedsp-free --rack-demo [--density=compact|normal|touch] [--theme=dark|light] [--screenshot=antes.png]
// [--screenshot-after=despues.png] [--actions="bypass:pl1,mute:ch2"] [--scenario=demo|fixture|stress]
// [--session=ruta.backline] [--quit-after=segundos] [--no-animation]`.
// Las acciones se aplican por el mismo camino que los widgets; no se simula entrada del SO.
class RackWindow final : public juce::DocumentWindow
{
public:
    explicit RackWindow(backlinedsp::ui::RackDemoOptions options)
        : juce::DocumentWindow("BacklineDSP - Rack (motor simulado)", juce::Colours::black,
                               juce::DocumentWindow::allButtons)
    {
        setUsingNativeTitleBar(true);
        auto* demo = new backlinedsp::ui::RackDemo(std::move(options));
        demo->onFinished = [] { juce::JUCEApplication::getInstance()->systemRequestedQuit(); };
        setContentOwned(demo, true);
        setResizable(true, true);
        centreWithSize(demo->getWidth(), demo->getHeight());
        setVisible(true);
    }

    void closeButtonPressed() override
    {
        juce::JUCEApplication::getInstance()->systemRequestedQuit();
    }
};

backlinedsp::ui::RackDemoOptions parseRackDemoOptions(const juce::String& commandLine)
{
    backlinedsp::ui::RackDemoOptions options;
    const auto value = [&](const juce::String& key) -> juce::String
    {
        for (const auto& token : juce::StringArray::fromTokens(commandLine, true))
            if (token.startsWith("--" + key + "="))
                return token.fromFirstOccurrenceOf("=", false, false).unquoted();
        return {};
    };
    if (const auto d = backlinedsp::ui::densityFromName(value("density").toStdString()))
        options.density = *d;
    if (const auto theme = backlinedsp::ui::themeFromName(value("theme").toStdString()))
        options.theme = *theme;
    if (value("scenario") == "fixture")
        options.scenario = backlinedsp::ui::MockScenario::FixtureOnly;
    else if (value("scenario") == "stress")
        options.scenario = backlinedsp::ui::MockScenario::Stress;
    options.sessionPath = value("session");
    if (const auto path = value("screenshot"); path.isNotEmpty())
    {
        options.screenshotPath = path;
        options.screenshotAfterMs = 1500;
    }
    options.afterScreenshotPath = value("screenshot-after");
    options.actions = juce::StringArray::fromTokens(value("actions"), ",", "");
    options.actions.removeEmptyStrings();
    options.quitAfterSeconds = value("quit-after").getIntValue();
    options.animate = !commandLine.contains("--no-animation");
    return options;
}
// --- fin WS-031 ---

class BacklineDSPApp final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override
    {
        return "BacklineDSP Free";
    }

    const juce::String getApplicationVersion() override
    {
        return juce::String(backlinedsp::core::versionString().data());
    }

    void initialise(const juce::String& commandLine) override
    {
        // --- WS-039 (b): `--selftest-app` lanza el motor hijo, conecta, cierra y sale, sin ventana ---
        if (commandLine.contains("--selftest-app"))
        {
            setApplicationReturnValue(backlinedsp::ui::runAppSelfTest(appRootOptions(commandLine), std::cout));
            quit();
            return;
        }
        // --- fin WS-039 (b) ---

        // --- WS-230 (b): la carpeta de datos de Workstage se mueve a la de BacklineDSP ANTES de leer nada de ella (la
        // licencia, las preferencias, engine.json). Motor y aplicación llaman a lo mismo; el segundo en
        // llegar encuentra la carpeta ya movida. Los autotests y el proceso del escáner no la tocan. ---
        if (!commandLine.contains("--selftest") && !commandLine.contains("--scan-worker"))
            backlinedsp::migrateUserData();
        // --- fin WS-230 (b) ---

        // --- WS-017: roles de motor (--engine, --headless, --headless --selftest) ---
        if (launchEngineRole(commandLine))
            return;
        // --- fin WS-017 ---

        if (commandLine.contains("--list-audio-devices"))
        {
            listAudioDevices();
            setApplicationReturnValue(0);
            quit();
            return;
        }

        if (commandLine.contains("--ui-gallery"))
        {
            galleryWindow = std::make_unique<GalleryWindow>(parseGalleryOptions(commandLine));
            return;
        }

        // WS-031
        if (commandLine.contains("--rack-demo"))
        {
            rackWindow = std::make_unique<RackWindow>(parseRackDemoOptions(commandLine));
            return;
        }

        // WS-039 (b): composition root. Lanza el motor hijo, conecta y abre la ventana principal.
        // WS-324: AppRoot recibe la salida FINAL (SystemQuit::finalQuit); systemRequestedQuit() pasa antes por el
        // aviso.
        root = std::make_unique<backlinedsp::ui::AppRoot>(appRootOptions(commandLine), systemQuit.finalQuit());
        root->start();
        // WS-249 (b), S6: un archivo que el sistema entregó antes de que existiera la ventana (macOS, apertura en
        // frío).
        if (pendingSecondInstance.isNotEmpty())
        {
            root->handleSecondInstance(pendingSecondInstance);
            pendingSecondInstance.clear();
        }
    }

    void shutdown() override
    {
        engineRunner.reset(); // WS-017
        galleryWindow.reset();
        rackWindow.reset();
        root.reset(); // WS-039 (b): cierra la ventana y pide engine.shutdown al motor hijo
        backlinedsp::ui::FontRegistry::instance().release(); // WS-240 2a: fuentes fuera antes del cierre de JUCE
    }

    // WS-249 (b), S6: la interfaz es única. Con la aplicación abierta, abrir un `.backline`/`.wstage` (doble clic)
    // lanza un segundo proceso que entrega su línea de comandos a la ventana existente (`anotherInstanceStarted`) y
    // sale; ya no aparece una segunda ventana. Los roles auxiliares (motor, escáner, autotests, demos) siguen pudiendo
    // convivir con la interfaz: sólo las interfaces piden «una sola instancia». En macOS el sistema entrega el archivo
    // por el mismo camino, también con la aplicación cerrada (sin compilar ni probar en macOS).
    bool moreThanOneInstanceAllowed() override
    {
        return !backlinedsp::ui::isUserInterfaceLaunch(juce::JUCEApplicationBase::getCommandLineParameters());
    }

    void anotherInstanceStarted(const juce::String& commandLine) override
    {
        if (root != nullptr)
            root->handleSecondInstance(commandLine);
        else
            pendingSecondInstance = commandLine;
    }

    // WS-324: ⌘Q / Dock (macOS) y cierre de sesión o apagado (Windows) pasan por el mismo flujo que Archivo › Salir;
    // sin interfaz (roles de motor, demos) se cierra directamente.
    void systemRequestedQuit() override
    {
        systemQuit.requested(root.get());
    }

private:
    // --- WS-017: roles de motor. Free/Pro solo inyectan límites y producto; el resto vive en core/engine. ---
    bool launchEngineRole(const juce::String& commandLine)
    {
        std::vector<std::string> args;
        for (const auto& token : juce::StringArray::fromTokens(commandLine, true))
            args.push_back(token.unquoted().toStdString());
        const auto launch = backlinedsp::parseEngineLaunch(args);
        if (!launch)
            return false;

        // WS-013: proceso hijo del escáner de plugins. Carga plugins; el motor nunca lo hace en su proceso.
        if (launch->role == backlinedsp::EngineRole::ScanWorker)
        {
            setApplicationReturnValue(backlinedsp::runScanWorker(launch->scanList, std::cout));
            quit();
            return true;
        }

        backlinedsp::EngineOptions options;
        options.limits = kEditionLimits;
        options.product = "BacklineDSP Free";
        options.appVersion = std::string(backlinedsp::core::versionString());
        backlinedsp::applyLaunch(*launch, options);

        if (launch->role == backlinedsp::EngineRole::SelfTest)
        {
            setApplicationReturnValue(backlinedsp::runSelfTest(options, std::cout));
            quit();
            return true;
        }
        std::string error;
        engineRunner = backlinedsp::startEngineRunner(options, [this] { quit(); }, error);
        if (!engineRunner)
        {
            std::cerr << "FAIL: " << error << std::endl;
            setApplicationReturnValue(2);
            quit();
        }
        return true;
    }

    std::unique_ptr<backlinedsp::EngineRunner> engineRunner;
    // --- fin WS-017 ---

    // WS-023: lista backends y dispositivos con el AudioEngine de core (WS-010) y sale. Antes usaba AudioDeviceManager
    // directamente porque free y core compilaban copias distintas de JUCE; ahora comparten backlinedsp-juce.
    static void listAudioDevices()
    {
        const auto engine = backlinedsp::createAudioEngine();
        for (const auto& backend : engine->listBackends())
        {
            std::cout << "Tipo: " << backend << "\n";
            for (const auto& device : engine->listDevices(backend))
            {
                if (!device.outputNames.empty())
                    std::cout << "  [salida]  " << device.name << "  (" << device.outputNames.size() << " can.)\n";
                if (!device.inputNames.empty())
                    std::cout << "  [entrada] " << device.name << "  (" << device.inputNames.size() << " can.)\n";
            }
        }
        std::cout.flush();
    }

    static backlinedsp::ui::AppRootOptions appRootOptions(const juce::String& commandLine)
    {
        auto options = backlinedsp::ui::appRootOptionsFromCommandLine(commandLine, "BacklineDSP Free",
                                                                      std::string(backlinedsp::core::versionString()));
        // WS-261 (parte c de WS-190, ADR-0015 D1 y D5): la Free ya no tiene «Procesos» (es de la Pro) y sólo menciona
        // que la Pro existe, con una línea en Ajustes › Datos y sesión › Versiones.
        options.editionNote = std::string(backlinedsp::free_app::kProEditionNote);
        options.editionNoteKey = std::string(backlinedsp::free_app::kProEditionNoteKey);
        return options;
    }

    // WS-324: la salida final debe ser quit(), nunca systemRequestedQuit() (bucle). Antes que `root`: se destruye
    // después.
    backlinedsp::ui::SystemQuit systemQuit{[this] { quit(); }}; // WS-324
    std::unique_ptr<backlinedsp::ui::AppRoot> root;             // WS-039 (b)
    juce::String pendingSecondInstance;                         // WS-249 (b)
    std::unique_ptr<GalleryWindow> galleryWindow;
    std::unique_ptr<RackWindow> rackWindow;
};
} // namespace

// --- WS-132: `--version` y `--help` se atienden antes de crear la app JUCE (sin ventana ni motor hijo) ---
namespace
{
#ifndef BACKLINEDSP_GIT_COMMIT
#define BACKLINEDSP_GIT_COMMIT "desconocido"
#endif

// Texto en UTF-8 con escapes (el proyecto no compila con /utf-8); los literales se parten tras cada escape para que
// el siguiente carácter no se lea como parte de la secuencia hexadecimal.
constexpr const char* kHelpText =
    "Uso: backlinedsp-free [opciones]\n"
    "  --version               imprime la versi\xc3\xb3n y sale\n"
    "  --help                  imprime esta ayuda y sale\n"
    "  --headless              motor sin ventana (con --selftest hace una autocomprobaci\xc3\xb3n y sale)\n"
    "  --engine                motor como proceso hijo de la aplicaci\xc3\xb3n\n"
    "  --list-audio-devices    lista backends y dispositivos de audio y sale\n"
    "  --ui-gallery            galer\xc3\xad"
    "a de widgets\n"
    "  --lang=<idioma>         idioma de la interfaz (p. ej. es, en); manda sobre las preferencias y el sistema\n"
    "Sin opciones abre la aplicaci\xc3\xb3n.\n";

/// Escribe en la consola o tubería de salida. En Windows la app es de subsistema GUI: usa la salida estándar si
/// existe (tubería o archivo) y, si no, se adjunta a la consola del proceso padre.
void writeToConsole(const std::string& text)
{
#if JUCE_WINDOWS
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out == nullptr || out == INVALID_HANDLE_VALUE || GetFileType(out) == FILE_TYPE_UNKNOWN)
    {
        out = INVALID_HANDLE_VALUE;
        if (AttachConsole(ATTACH_PARENT_PROCESS) != 0)
            out = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    }
    if (out != INVALID_HANDLE_VALUE && out != nullptr)
    {
        DWORD written = 0;
        WriteFile(out, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
    }
#else
    std::fwrite(text.data(), 1, text.size(), stdout);
    std::fflush(stdout);
#endif
}

/// Devuelve true (y rellena `exitCode`) si los argumentos piden `--version` o `--help`.
bool handleInfoFlags(int argc, const char* const* argv, int& exitCode)
{
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--version")
        {
            writeToConsole(std::string("BacklineDSP Free ") + std::string(backlinedsp::core::versionString()) + " (" +
                           BACKLINEDSP_GIT_COMMIT + ")\n");
            exitCode = 0;
            return true;
        }
        if (arg == "--help" || arg == "-h")
        {
            writeToConsole(kHelpText);
            exitCode = 0;
            return true;
        }
    }
    return false;
}
} // namespace

JUCE_CREATE_APPLICATION_DEFINE(BacklineDSPApp)

JUCE_MAIN_FUNCTION
{
#if JUCE_WINDOWS && !defined(_CONSOLE)
    const int argc = __argc;
    const char* const* argv = __argv;
#endif
    int exitCode = 0;
    if (handleInfoFlags(argc, argv, exitCode))
        return exitCode;
    // WS-344: la interfaz que se reinicia para cambiar de idioma espera aquí a que la anterior termine (el candado de
    // instancia única no se suelta antes); sin `--wait-pid=` no hace nada.
    backlinedsp::ui::waitForPreviousInterface(argc, argv);
    juce::JUCEApplicationBase::createInstance = &juce_CreateApplication;
    return juce::JUCEApplicationBase::main(JUCE_MAIN_FUNCTION_ARGS);
}
// --- fin WS-132 ---
