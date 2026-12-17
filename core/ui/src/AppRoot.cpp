#include "backlinedsp/ui/AppRoot.h"

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/protocol/Protocol.h"
#include "backlinedsp/protocol/ProtocolServer.h"
#include "backlinedsp/ui/EngineRestart.h"
#include "backlinedsp/ui/Theme.h"
#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/UiCrashHandler.h"
#include "backlinedsp/ui/rack/PluginLibraryLogic.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"
#include "backlinedsp/ui/rack/WindowLogic.h"
#include "protocol/Env.h"      // WS-230 (b): getAppEnv
#include "protocol/PathText.h" // WS-278
#include "protocol/Scratch.h"  // WS-278: scratchDirectory

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <thread>
#include <vector>

// WS-198 (c1): NO activar JUCE_CATCH_UNHANDLED_EXCEPTIONS sin revisar esto. Con 1, una excepción que escapa de un
// manejador de ratón o teclado sale del bucle de mensajes y JUCE llama después a `shutdownApp()`: el cierre normal, que
// apaga el motor propio y CORTA EL AUDIO. Hoy la interfaz que cae deja el motor sonando y el motor la relanza
// (ADR-0003, enmienda de WS-198, pregunta 6). El motivo de la caída se anota con `installUiCrashHandler`
// (std::set_terminate).
// La comprobación de abajo nació en WS-198: sin ella un cambio de configuración de JUCE volvería a cortar el audio.
static_assert(JUCE_CATCH_UNHANDLED_EXCEPTIONS == 0,
              "JUCE_CATCH_UNHANDLED_EXCEPTIONS=1 convierte una caida de la interfaz en un cierre normal que apaga "
              "el motor y corta el audio; ver el comentario en AppRoot.cpp y ADR-0003");

namespace backlinedsp::ui
{
namespace
{
using Clock = std::chrono::steady_clock;

juce::File currentExecutable()
{
    return juce::File::getSpecialLocation(juce::File::currentExecutableFile);
}

void setDataDirEnv(const std::filesystem::path& value)
{
    // WS-230 (b): nombre nuevo; vacío = borra la variable (y su alias antiguo). El motor hijo hereda el entorno.
    // WS-278: la ruta viaja sin pérdida (UTF-16 en Windows).
    if (value.empty())
        unsetAppEnv(kDataDirEnvVar);
    else
        setEnvPath(kDataDirEnvVar, value);
}

std::filesystem::path currentDataDirEnv()
{
    return getAppEnvPath(kDataDirEnvVar);
}

/// WS-295 (d): idiomas del sistema tal como los da JUCE («es-ES» o «es_ES»; la biblioteca normaliza ambos).
std::vector<std::string> systemLanguages()
{
    std::vector<std::string> out;
    for (const auto& text : {juce::SystemStats::getUserLanguage(), juce::SystemStats::getDisplayLanguage()})
        if (text.isNotEmpty())
            out.push_back(text.toStdString());
    return out;
}

/// WS-295 (d): fija el idioma de la biblioteca de textos con la regla de ADR-0019 §14. Hoy sólo hay catálogo `es`, así
/// que todo arranca en `es` salvo `--lang=qps-ploc`; sin cambio visible.
void applyStartupLanguage(const AppRootOptions& options, const UiPrefs& prefs)
{
    // WS-308 (de WS-313/WS-317): los avisos de la biblioteca (catálogo dañado, clave sin texto, llamada desde otro
    // hilo) van al log de la aplicación y no a stderr; se fija antes de cualquier otra llamada y de arrancar los hilos.
    i18n::setWarningHandler(
        [](std::string_view message)
        {
            juce::Logger::writeToLog("i18n: " +
                                     juce::String::fromUTF8(message.data(), static_cast<int>(message.size())));
        });
    i18n::setUserDirectory(userDataDirectory() / "i18n");
    std::optional<std::string_view> commandLine;
    if (options.language)
        commandLine = std::string_view(*options.language);
    const auto system = systemLanguages();
    i18n::setLanguage(resolveStartupLanguage(commandLine, prefs, system));
}

/// Última línea útil de la salida del hijo, para el motivo de un fallo.
std::string lastLine(const std::string& output)
{
    const auto end = output.find_last_not_of("\r\n \t");
    if (end == std::string::npos)
        return {};
    const auto newline = output.find_last_of('\n', end);
    const auto begin = newline == std::string::npos ? 0 : newline + 1;
    return output.substr(begin, end - begin + 1);
}
} // namespace

// Ventana nativa de la app: sin diálogos; cerrar pide salir y el AppRoot hace el resto en shutdown().
class AppRoot::Window final : public juce::DocumentWindow
{
public:
    Window(const juce::String& title, std::function<void()> onClose)
        : juce::DocumentWindow(title, Theme(ThemeMode::Dark).background(), juce::DocumentWindow::allButtons),
          onClose_(std::move(onClose))
    {
        setUsingNativeTitleBar(true);
    }

    void closeButtonPressed() override
    {
        if (onClose_)
            onClose_();
    }

private:
    std::function<void()> onClose_;
};

AppRoot::AppRoot(AppRootOptions options, std::function<void()> requestQuit)
    : options_(std::move(options)), requestQuit_(std::move(requestQuit))
{
}

AppRoot::~AppRoot()
{
    shutdown();
}

bool AppRoot::launchEngine(const std::string& token, const std::optional<std::filesystem::path>& sessionOverride)
{
    launchError_.clear();
    // ADR-0003 (c): si ya hay un motor vivo (lock tomado) se conecta a él. WS-198: al salir se cierra si su rol es
    // `engine` (es el de la aplicación) y se deja si es independiente; ver closeEngineOnExit.
    if (isEngineLockHeld())
    {
        launchedByUs_ = false;
        adoptedEngine_ = true; // WS-198 (c2): V2 avisa de que esta ventana se conectó a un motor que ya sonaba
        if (shell_ != nullptr)
            shell_->setEngineAdopted(true);
        return true;
    }
    std::string error;
    const auto& session = sessionOverride ? *sessionOverride : options_.sessionFile;
    if (!process_.launch(currentExecutable(), session, error, token))
    {
        launchError_ = error;
        return false;
    }
    launchedByUs_ = true;
    adoptedEngine_ = false;
    if (shell_ != nullptr)
        shell_->setEngineAdopted(false);
    engineToken_ = token; // WS-110: vacío = motor nuevo, el token se lee de engine.json cuando conecte
    return true;
}

void AppRoot::start()
{
    if (started_)
        return;
    started_ = true;
    installUiCrashHandler(userDataDirectory() / "logs"); // WS-198 (c1): el motivo de una caída queda en logs/
    // WS-317: el idioma (y la carpeta de catálogos del usuario) se fijan ANTES de arrancar cualquier hilo: el motor
    // propio (`launchEngine`, cuyo texto de fallo ya sale en el idioma elegido) y la conexión de red. La biblioteca de
    // textos es de un solo hilo (ADR-0019 §2) y el hilo de red de `ProtocolRackSource` sólo entrega datos.
    // WS-061: densidad y tema: la línea de comandos manda; si no, lo último elegido en Ajustes; si no, los de por
    // defecto.
    uiPrefsDir_ = !options_.uiPrefsDir.empty()        ? options_.uiPrefsDir
                  : !options_.libraryPrefsDir.empty() ? options_.libraryPrefsDir
                                                      : defaultLibraryPrefsDirectory();
    UiPrefs prefs(uiPrefsDir_);
    prefs.load();
    applyStartupLanguage(options_, prefs); // WS-295 (d): antes de construir las vistas y, WS-317, antes de los hilos
    launchEngine();

    source_.connectToDiscovered();

    window_ = std::make_unique<Window>(juce::String(windowTitle(options_.product, options_.version)),
                                       [this] { requestClose(); });
    AppearanceRequest commandLine;
    if (options_.densityFromCommandLine)
        commandLine.density = options_.density;
    if (options_.themeFromCommandLine)
        commandLine.theme = options_.theme;
    if (options_.textScaleFromCommandLine)
        commandLine.textScale = options_.textScale;
    const auto appearance =
        resolveAppearance(commandLine, prefs,
                          {options_.density,
                           // WS-180 (e): «Clásico oscuro» sólo sin archivo de preferencias (instalación nueva); con
                           // archivo sin tema (o dañado) se mantiene el de antes.
                           defaultThemeFor(prefs, options_.theme), options_.textScale});

    window_->setBackgroundColour(Theme(appearance.theme).background()); // WS-180 (e): sigue al tema (no fijo en oscuro)
    AppShellOptions shellOptions;
    shellOptions.density = appearance.density;
    shellOptions.theme = appearance.theme;
    shellOptions.textScale = appearance.textScale;
    shellOptions.showThumbnails = appearance.showThumbnails; // WS-073
    shellOptions.reduceMotion = appearance.reduceMotion;     // WS-093
    shellOptions.compactModeBar = appearance.compactModeBar; // WS-114 (b)
    shellOptions.uiPrefsDir = uiPrefsDir_;                   // WS-075
    shellOptions.realDevices = options_.realDevices;
    shellOptions.extensions = options_.extensions; // WS-190 (b)
    auto shell = std::make_unique<AppShell>(source_, shellOptions);
    shell_ = shell.get();
    shell_->setInputsProvider([this] { return inputs(); });
    shell_->onRetry = [this] { relaunchEngine(); };
    shell_->setEngineAdopted(adoptedEngine_);                     // WS-198 (c2): V2 sólo si adoptó el motor
    shell_->makeRestartSteps = [this] { return restartSteps(); }; // WS-198 (c2): «Reiniciar el motor» (V4)
    // WS-039 (c): cerrar con confirmación y la biblioteca de plugins del motor en el botón Plugins.
    const auto documents = options_.documentsDir.empty()
                               ? juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                               : juce::File(juce::String(options_.documentsDir.generic_string()));
    closeFlow_ = std::make_unique<CloseFlow>(
        source_, *shell_,
        [this](bool saveEngine)
        {
            saveOnExit_ = saveEngine;
            if (requestQuit_)
                requestQuit_();
        },
        documents.getFullPathName().replaceCharacter('\\', '/').toStdString());
    shell_->onSaveRequested = [this]
    {
        if (closeFlow_ != nullptr)
            closeFlow_->save();
    };
    // --- WS-344: cambio de idioma = reiniciar sólo la interfaz (el motor sigue). «Confirmar» no pasa por el aviso de
    // cambios sin guardar (el motor conserva la sesión); la salida es la FINAL y sólo si la interfaz nueva se lanzó.
    {
        UiRestartEnv env;
        env.uiPrefsDir = uiPrefsDir_;
        env.executable = pathFromJuceFile(currentExecutable());
        env.showMode = [this] { return source_.hasState() && source_.state().showMode; };
        // WS-345 (b): no se reinicia con un guardado, «Abrir» o «Nuevo» en curso ni con un diálogo de sesión abierto.
        env.busy = [this]
        {
            return (closeFlow_ != nullptr && closeFlow_->blocksRestart()) || saveChooser_ != nullptr ||
                   sessionChooser_ != nullptr;
        };
        env.problem = [this](UiRestart::Failure why)
        {
            if (shell_ == nullptr)
                return;
            if (why == UiRestart::Failure::Show)
                shell_->showSessionProblem(i18n::tr("app.shell.language.blockedShow"));
            else if (why == UiRestart::Failure::Busy)
                shell_->showSessionProblem(i18n::tr("app.shell.language.blockedBusy"));
            else
                shell_->showSessionProblem(i18n::tr("app.shell.language.restartFailed"));
        };
        env.quit = [this]
        {
            if (requestQuit_)
                requestQuit_();
        };
        env.launcherForTests = options_.uiRestartLauncherForTests;
        uiRestart_.setHooks(makeUiRestartHooks(std::move(env)));
        wireLanguageRestart(*shell_, uiRestart_);
    }
    // --- fin WS-344
    shell_->onCloseAction = [this](CloseAction action)
    {
        if (closeFlow_ != nullptr)
            closeFlow_->handle(action);
    };
    // WS-249 (b): Nueva, Abrir…, Abrir reciente, Guardar como…, Volver a la versión guardada y «Mostrar en el
    // explorador». Los diálogos del sistema son SIEMPRE asíncronos (nunca un bucle modal) y sólo nacen de una elección
    // del usuario; los tests y las capturas inyectan los suyos y nunca abren uno.
    {
        CloseFlow::Dialogs dialogs;
        const auto spec = sessionFileDialogSpec(documents.getFullPathName().replaceCharacter('\\', '/').toStdString());
        // `CloseFlow` ya no pide un diálogo con otro de sesión abierto; el del informe de diagnóstico es de la shell, y
        // si está abierto un diálogo de sesión se toma como cancelado (nunca dos diálogos del sistema a la vez).
        dialogs.chooseOpen = [this, spec](const std::string& startDir, std::function<void(const std::string&)> chosen)
        {
            if (saveChooser_ != nullptr || sessionChooser_ != nullptr)
            {
                chosen({});
                return;
            }
            auto chooser = std::make_shared<juce::FileChooser>(tr("app.shell.dialog.openSession"),
                                                               juce::File(juce::String::fromUTF8(startDir.c_str())),
                                                               juce::String::fromUTF8(spec.openFilters.c_str()));
            sessionChooser_ = chooser;
            chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                 [this, chooser, chosen = std::move(chosen)](const juce::FileChooser& fc)
                                 {
                                     const auto file = fc.getResult();
                                     if (sessionChooser_ == chooser)
                                         sessionChooser_.reset();
                                     chosen(file == juce::File()
                                                ? std::string{}
                                                : file.getFullPathName().replaceCharacter('\\', '/').toStdString());
                                 });
        };
        dialogs.chooseSave = [this, spec](const std::string& suggested, std::function<void(const std::string&)> chosen)
        {
            if (saveChooser_ != nullptr || sessionChooser_ != nullptr)
            {
                chosen({});
                return;
            }
            auto chooser = std::make_shared<juce::FileChooser>(tr("app.shell.dialog.saveSession"),
                                                               juce::File(juce::String::fromUTF8(suggested.c_str())),
                                                               juce::String::fromUTF8(spec.saveFilters.c_str()));
            sessionChooser_ = chooser;
            chooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles |
                                     juce::FileBrowserComponent::warnAboutOverwriting,
                                 [this, chooser, chosen = std::move(chosen)](const juce::FileChooser& fc)
                                 {
                                     const auto file = fc.getResult();
                                     if (sessionChooser_ == chooser)
                                         sessionChooser_.reset();
                                     chosen(file == juce::File()
                                                ? std::string{}
                                                : file.getFullPathName().replaceCharacter('\\', '/').toStdString());
                                 });
        };
        closeFlow_->setDialogs(std::move(dialogs));
    }
    shell_->onSessionRequest = [this](const SessionRequest& request)
    {
        if (closeFlow_ != nullptr)
            closeFlow_->request(request);
    };
    shell_->onRevealInExplorer = [](const std::string& path)
    {
        if (!path.empty())
            juce::File(juce::String::fromUTF8(path.c_str())).revealToUser(); // abre el explorador: sólo desde un clic
    };
#if JUCE_MAC
    shell_->useNativeMenuBar(
        true); // WS-249 (b), M1: en macOS la barra de menús es la del sistema (sin compilar en Mac)
#endif
    // WS-037 (b): emparejar tablets. El token es el de engine.json (el motor lo genera en cada arranque) y la LAN se
    // abre o cierra con network.set; el panel no guarda el token al cerrarse.
    shell_->setPairingTokenProvider(
        []
        {
            const auto info = readDiscoveryFile();
            return info ? info->token : std::string{};
        });
    shell_->onSetLan = [this](bool allow) { return source_.setLan(allow); };
    // WS-061: Ajustes. Lo que se elige se guarda (escritura atómica); "Ver avisos de terceros" sólo actúa con un clic.
    shell_->onAppearanceChanged = [this, dir = uiPrefsDir_](Appearance chosen)
    {
        UiPrefs saved(dir);
        saved.load(); // conserva lo que no se toque
        saved.density = chosen.density;
        saved.theme = chosen.theme;
        saved.textScale = chosen.textScale;
        saved.showThumbnails = chosen.showThumbnails; // WS-073
        saved.reduceMotion = chosen.reduceMotion;     // WS-093
        saved.compactModeBar = chosen.compactModeBar; // WS-114 (b)
        saved.save();
        if (window_ != nullptr) // WS-180 (e): el fondo nativo de la ventana sigue al tema
            window_->setBackgroundColour(Theme(chosen.theme).background());
        applyWindowLimits(chosen.density, chosen.textScale); // WS-085: Táctil y la letra XL exigen una ventana mayor
    };
    shell_->onOpenNotices = [this]
    {
        if (!shownInfo_.noticesPath.empty())
            juce::File(juce::String::fromUTF8(shownInfo_.noticesPath.c_str())).startAsProcess();
    };
    // WS-051 (b): informe de diagnóstico. Ambas acciones nacen de un clic en un botón (Guardar como… / Abrir carpeta);
    // nada las lanza solo. Los tests y las capturas usan AppShell sin AppRoot y le inyectan sus propias funciones.
    shell_->onOpenFolder = [](const std::string& folder)
    {
        if (!folder.empty())
            juce::File(juce::String::fromUTF8(folder.c_str())).startAsProcess();
    };
    // WS-269 (d2b): «elegir un archivo que abrir» para las extensiones. Sólo nace de un clic;
    // la guarda única de diálogos de la shell manda: con otro diálogo abierto `chosen` recibe la ruta vacía, y se llama
    // una sola vez. Tests y capturas inyectan el suyo y nunca abren uno.
    shell_->onChooseOpenFile =
        [this](const std::string& title, const std::string& patterns, std::function<void(const std::string&)> chosen)
    {
        const auto gate = shell_->dialogGate();
        if (!gate->acquire())
        {
            chosen({});
            return;
        }
        auto chooser = std::make_shared<juce::FileChooser>(juce::String::fromUTF8(title.c_str()), juce::File(),
                                                           juce::String::fromUTF8(patterns.c_str()));
        openChooser_ = chooser;
        chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                             [this, chooser, gate, chosen = std::move(chosen)](const juce::FileChooser& fc)
                             {
                                 const auto file = fc.getResult();
                                 if (openChooser_ == chooser)
                                     openChooser_.reset();
                                 chosen(file == juce::File()
                                            ? std::string{}
                                            : file.getFullPathName().replaceCharacter('\\', '/').toStdString());
                                 gate->release();
                             });
    };
    shell_->onChooseSavePath = [this](const std::string& suggested, std::function<void(const std::string&)> chosen)
    {
        // La guarda única de la shell (sesiones, informe y Ajustes): con un diálogo del sistema abierto no se abre
        // otro.
        const auto gate = shell_->dialogGate();
        if (!gate->acquire())
            return;
        const auto start = juce::File(juce::String::fromUTF8(suggested.c_str()));
        auto chooser = std::make_shared<juce::FileChooser>(tr("app.shell.dialog.saveReport"), start, "*.md;*.json");
        saveChooser_ = chooser;
        chooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles |
                                 juce::FileBrowserComponent::warnAboutOverwriting,
                             [this, chooser, gate, chosen = std::move(chosen)](const juce::FileChooser& fc)
                             {
                                 const auto file = fc.getResult();
                                 if (saveChooser_ == chooser)
                                     saveChooser_.reset();
                                 if (file != juce::File())
                                     chosen(file.getFullPathName().replaceCharacter('\\', '/').toStdString());
                                 gate->release(); // avisa de un cierre de ventana que esperaba a este diálogo
                             });
    };
    shownInfo_ = settingsInfo();
    shell_->setSettingsInfo(shownInfo_);
    shell_->rack().setPluginLibrary(&source_, options_.libraryPrefsDir.empty() ? defaultLibraryPrefsDirectory()
                                                                               : options_.libraryPrefsDir);
    source_.setOutcomeListener(
        [this](const CommandOutcome& outcome)
        {
            if (closeFlow_ != nullptr && closeFlow_->handleOutcome(outcome))
                return;
            if (shell_ != nullptr)
                shell_->showOutcome(outcome);
        });
    shell->setSize(kDefaultWindowSize.width, kDefaultWindowSize.height);
    window_->setContentOwned(shell.release(), true);
    window_->setResizable(true, true);
    // WS-085: tamaño inicial y posición. Se calcula con lógica pura sobre las áreas útiles de los monitores y se aplica
    // antes de que la ventana sea visible (no se recrea ni se roba el primer plano). Si lo guardado ya no es visible
    // (monitor desconectado), se centra en el principal; si la pantalla es pequeña, se ajusta al área útil.
    {
        constexpr int kFrameWidth = 16, kFrameHeight = 48; // margen para bordes y barra de título nativa
        std::vector<WindowRect> areas;
        const auto primary = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
        const auto toRect = [&](const juce::Rectangle<int>& r)
        { return WindowRect{r.getX(), r.getY(), r.getWidth() - kFrameWidth, r.getHeight() - kFrameHeight}; };
        if (primary != nullptr)
            areas.push_back(toRect(primary->userArea));
        for (const auto& display : juce::Desktop::getInstance().getDisplays().displays)
            if (primary == nullptr || &display != primary)
                areas.push_back(toRect(display.userArea));
        // WS-253 (ronda 6, N10): una ventana guardada más estrecha que el mínimo de la letra se abre a ese mínimo.
        const auto placed = placeWindow(prefs.window, areas, appearance.density,
                                        minimumWindowSizeFor(appearance.density, appearance.textScale).width);
        window_->setBounds(placed.x, placed.y, placed.width, placed.height);
    }
    applyWindowLimits(appearance.density, appearance.textScale);
    window_->setVisible(true);
    if (options_.openSettings) // WS-344: tras reiniciar para cambiar de idioma, vuelve a Ajustes › Idioma
        shell_->openSettings(*options_.openSettings);
    shell_->grabKeyboardFocus(); // WS-059: los atajos llegan a la shell aunque ningún control tenga el foco
    startTimerHz(4);
}

void AppRoot::applyWindowLimits(Density density, TextScale textScale)
{
    if (window_ == nullptr)
        return;
    // WS-253 (ronda 6, N10): el ancho mínimo depende de la letra (con XL la barra superior pide más).
    auto minimum = minimumWindowSizeFor(density, textScale);
    // WS-249 (b): la barra de menús (24 px; ninguna en Táctil ni en macOS, donde es la del sistema) se suma al alto
    // mínimo de la ventana para que el Rack conserve el alto de siempre.
#if !JUCE_MAC
    minimum.height += AppShell::menuBarHeightFor(density, textScale);
#endif
    // En una pantalla menor que el mínimo manda el área útil (nunca una ventana que no cabe).
    const auto& displays = juce::Desktop::getInstance().getDisplays();
    const auto* display = displays.getDisplayForRect(window_->getBounds());
    if (display == nullptr)
        display = displays.getPrimaryDisplay();
    const auto area = display != nullptr ? display->userArea : juce::Rectangle<int>(0, 0, 32767, 32767);
    const int minW = juce::jmin(minimum.width, juce::jmax(320, area.getWidth() - 16));
    const int minH = juce::jmin(minimum.height, juce::jmax(240, area.getHeight() - 48));
    window_->setResizeLimits(minW, minH, 32767, 32767);
    if (window_->getWidth() < minW || window_->getHeight() < minH)
        window_->setSize(juce::jmax(window_->getWidth(), minW), juce::jmax(window_->getHeight(), minH));
}

void AppRoot::saveWindowBounds()
{
    if (window_ == nullptr || uiPrefsDir_.empty() || window_->isMinimised() || window_->isFullScreen())
        return;
    const auto b = window_->getBounds();
    if (b.getWidth() <= 0 || b.getHeight() <= 0)
        return;
    UiPrefs saved(uiPrefsDir_);
    saved.load(); // conserva densidad, tema y tamaño de texto
    saved.window = SavedWindow{b.getX(), b.getY(), b.getWidth(), b.getHeight()};
    saved.save();
}

void AppRoot::requestClose()
{
    if (shell_ != nullptr)
        shell_->requestClose();
    else if (requestQuit_)
        requestQuit_();
}

void AppRoot::openExternalFile(const std::string& path)
{
    if (path.empty())
        return;
    if (window_ != nullptr) // un doble clic con la aplicación abierta la trae al frente (nunca otra ventana)
    {
        if (window_->isMinimised())
            window_->setMinimised(false);
        window_->toFront(true);
    }
    if (closeFlow_ == nullptr || !source_.hasState() || source_.state().connection != ConnectionStatus::Connected)
    {
        pendingExternal_ = path; // se abre en cuanto el motor conecte
        return;
    }
    closeFlow_->openExternal(path);
}

void AppRoot::handleSecondInstance(const juce::String& commandLine)
{
    const auto path = externalSessionFromCommandLine(commandLine);
    if (!path.empty())
    {
        openExternalFile(path);
        return;
    }
    if (window_ != nullptr)
    {
        if (window_->isMinimised())
            window_->setMinimised(false);
        window_->toFront(true);
    }
}

void AppRoot::relaunchEngine()
{
    // WS-110: si el motor era nuestro y ya conocíamos su llave, el relanzado la conserva y las tablets emparejadas
    // siguen valiendo. Sin llave conocida (primer arranque fallido) se genera una nueva, como siempre.
    const auto token = (launchedByUs_ || process_.launched()) ? engineToken_ : std::string{};
    if (launchedByUs_ || process_.launched())
        process_.kill();
    launchEngine(token);
}

RestartSteps AppRoot::restartSteps()
{
    ProductionRestartHooks hooks;
    // La sesión ABIERTA ahora (no la de arranque): el motor nuevo la abre tras guardarla el viejo.
    hooks.openSession = [this] { return std::filesystem::path(source_.state().sessionPath); };
    hooks.disconnect = [this] { source_.disconnect(); };
    hooks.reconnect = [this] { source_.connectToDiscovered(); };
    hooks.launch = [this](const std::filesystem::path& session, std::string& error)
    {
        if (options_.restartLauncherForTests) // pruebas: ni se mata ni se lanza ningún proceso
        {
            options_.sessionFile = session;
            return options_.restartLauncherForTests(session, error);
        }
        if (process_.launched())
            process_.kill();            // el hijo viejo ya terminó (soltó el lock): se libera su handle
        options_.sessionFile = session; // un «Reintentar» posterior abre también la sesión de ahora
        if (!launchEngine({}, session)) // llave nueva: es otro motor
        {
            error = launchError_;
            return false;
        }
        return true;
    };
    return makeProductionRestartSteps(std::move(hooks));
}

SettingsInfo AppRoot::settingsInfo() const
{
    SettingsInfo info;
    const auto dir = options_.libraryPrefsDir.empty() ? defaultLibraryPrefsDirectory() : options_.libraryPrefsDir;
    info.dataDir = dir.string();
    info.appVersion = options_.version;
    info.engineVersion = source_.engineVersion();
    // La clave la pone la edición (`AppRootOptions::editionNoteKey`).
    // i18n-keys: app.edition.proNote
    info.editionNote =
        options_.editionNoteKey.empty()
            ? options_.editionNote
            : i18n::tr(options_.editionNoteKey); // WS-261: la línea que aporta la edición (la Free habla de la Pro)
    info.noticesPath = shownInfo_.noticesPath;
    if (info.noticesPath.empty())
        info.noticesPath =
            findThirdPartyNotices(
                std::filesystem::path(currentExecutable().getParentDirectory().getFullPathName().toStdString()))
                .string();
    return info;
}

std::filesystem::path findThirdPartyNotices(const std::filesystem::path& executableDir)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    std::vector<fs::path> candidates{executableDir / "THIRD_PARTY_NOTICES.md",
                                     executableDir / ".." / "Resources" / "THIRD_PARTY_NOTICES.md"};
    auto dir = executableDir;
    for (int i = 0; i < 6 && dir.has_parent_path() && dir.parent_path() != dir; ++i)
    {
        dir = dir.parent_path();
        candidates.push_back(dir / "THIRD_PARTY_NOTICES.md");
    }
    for (const auto& candidate : candidates)
        if (fs::is_regular_file(candidate, ec))
            return fs::weakly_canonical(candidate, ec);
    return {};
}

ShellInputs AppRoot::inputs() const
{
    ShellInputs in;
    in.connection = source_.state().connection;
    in.hasState = source_.hasState();
    if (in.connection != ConnectionStatus::Connected)
    {
        if (!launchError_.empty())
        {
            in.launchError = launchError_;
        }
        else if (launchedByUs_ && process_.launched() && !process_.running())
        {
            in.launchError = i18n::tr("app.shell.engine.exited", {{"code", process_.exitCode()}});
            if (const auto line = lastLine(process_.recentOutput()); !line.empty())
                in.launchError += " " + line;
        }
    }
    return in;
}

void AppRoot::timerCallback()
{
    // El motor dice cómo se llama (welcome.product); hasta entonces vale el de la app.
    if (window_ == nullptr)
        return;
    // WS-110: la llave del motor propio se anota una vez, cuando ya conectó (engine.json es el suyo).
    if (launchedByUs_ && engineToken_.empty() && process_.running() &&
        source_.state().connection == ConnectionStatus::Connected)
        if (const auto discovered = readDiscoveryFile())
            engineToken_ = discovered->token;
    if (!pendingExternal_.empty() && closeFlow_ != nullptr && source_.hasState() &&
        source_.state().connection == ConnectionStatus::Connected)
    {
        const auto path = std::move(pendingExternal_); // el archivo que llegó antes de que la ventana estuviera lista
        pendingExternal_.clear();
        closeFlow_->openExternal(path);
    }
    if (shell_ != nullptr)
    {
        const auto info = settingsInfo();
        if (info.engineVersion != shownInfo_.engineVersion || info.dataDir != shownInfo_.dataDir)
        {
            shownInfo_ = info;
            shell_->setSettingsInfo(shownInfo_);
        }
    }
    const auto product = source_.product().empty() ? options_.product : source_.product();
    // WS-249 (b): «<nombre> ● — BacklineDSP Free» cuando ya hay estado (el punto = cambios sin guardar); antes, el
    // título de siempre con la versión.
    const auto& state = source_.state();
    const auto title =
        source_.hasState() && !state.showName.empty()
            ? sessionWindowTitle(shownSessionName(state.showName, state.sessionPath), state.sessionDirty, product)
            : windowTitle(product, options_.version);
    if (title != shownTitle_)
    {
        shownTitle_ = title;
        window_->setName(juce::String::fromUTF8(title.c_str()));
    }
}

void AppRoot::shutdown()
{
    if (!started_)
        return;
    started_ = false;
    stopTimer();
    source_.setOutcomeListener({});
    closeFlow_.reset();
    shell_ = nullptr;
    saveWindowBounds(); // WS-085
    window_.reset();    // destruye la shell antes que la fuente
    // WS-198: `bye`, y `engine.shutdown {onlyIfLastUi}` si el motor es de la app (lanzado o adoptado con rol `engine`).
    if (uiRestart_.restarting())
    {
        // WS-344: reinicio de la interfaz por un cambio de idioma: `bye` y NADA de `engine.shutdown`; el hijo propio se
        // abandona. El motor sigue y el audio no se corta.
        closeEngineForRestart(source_, process_);
        return;
    }
    ExitOptions exitOptions;
    exitOptions.save = saveOnExit_;
    closeEngineOnExit(source_, process_, currentEngineOwnership(launchedByUs_), exitOptions);
}

bool isUserInterfaceLaunch(const juce::String& commandLine)
{
    for (const auto& token : juce::StringArray::fromTokens(commandLine, true))
    {
        const auto word = token.unquoted();
        if (word.startsWith("--selftest")) // --selftest, --selftest-app
            return false;
        for (const auto* role : {"--engine", "--headless", "--scan-worker", "--list-audio-devices", "--ui-gallery",
                                 "--rack-demo", "--version", "--help"})
            if (word == role || word.startsWith(juce::String(role) + "="))
                return false;
    }
    return true;
}

std::string externalSessionFromCommandLine(const juce::String& commandLine)
{
    const auto isSession = [](const juce::String& text)
    { return text.endsWithIgnoreCase(".backline") || text.endsWithIgnoreCase(".wstage"); };
    for (const auto& token : juce::StringArray::fromTokens(commandLine, true))
    {
        const auto word = token.unquoted();
        if (word.startsWith("--session="))
            return word.fromFirstOccurrenceOf("=", false, false).unquoted().toStdString();
        if (!word.startsWith("-") && isSession(word))
            return word.toStdString();
    }
    return {};
}

AppRootOptions appRootOptionsFromCommandLine(const juce::String& commandLine, std::string product, std::string version)
{
    AppRootOptions options;
    options.product = std::move(product);
    options.version = std::move(version);
    const auto value = [&](const juce::String& key) -> juce::String
    {
        for (const auto& token : juce::StringArray::fromTokens(commandLine, true))
            if (token.startsWith("--" + key + "="))
                return token.fromFirstOccurrenceOf("=", false, false).unquoted();
        return {};
    };
    if (const auto session = value("session"); session.isNotEmpty())
    {
        const auto text = session.toStdString(); // UTF-8 (WS-249 a): la ruta con tildes llega entera
        options.sessionFile = std::filesystem::path(std::u8string(text.begin(), text.end()));
    }
    if (const auto lang = value("lang"); lang.isNotEmpty())
        options.language = lang.toStdString(); // WS-295 (d)
    if (const auto settings = value("settings"); settings.isNotEmpty())
        options.openSettings = settingsSectionFromName(settings.toStdString()); // WS-344
    if (const auto density = densityFromName(value("density").toStdString()))
    {
        options.density = *density;
        options.densityFromCommandLine = true;
    }
    if (const auto theme = themeFromName(value("theme").toStdString()))
    {
        options.theme = *theme;
        options.themeFromCommandLine = true;
    }
    if (const auto scale = textScaleFromName(value("text-scale").toStdString()))
    {
        options.textScale = *scale;
        options.textScaleFromCommandLine = true;
    }
    return options;
}

std::filesystem::path selfTestBaseDirectory(const std::filesystem::path& systemTemp)
{
    return backlinedsp::scratchDirectory(nullptr, systemTemp);
}

std::filesystem::path pathFromJuceFile(const juce::File& file)
{
    return backlinedsp::pathFromUtf8(file.getFullPathName().toStdString()); // toStdString() de JUCE es UTF-8
}

juce::File juceFileFromPath(const std::filesystem::path& path)
{
    return juce::File(juce::String::fromUTF8(backlinedsp::pathToUtf8(path).c_str()));
}

int runAppSelfTest(const AppRootOptions& options, std::ostream& out)
{
    const auto fail = [&](const std::string& why)
    {
        out << "FAIL: " << why << std::endl;
        return 1;
    };

    // Carpeta de datos propia: no pisa ni se mezcla con el motor del usuario.
    // WS-278: BACKLINEDSP_SCRATCH_DIR manda; sin ella, la carpeta temporal de JUCE de siempre. Las conversiones JUCE
    // <-> fs::path son explícitas y simétricas (UTF-8), nunca `string()`/`toStdString()` mezclados.
    const auto juceTemp = juce::File::getSpecialLocation(juce::File::tempDirectory);
    const auto base = selfTestBaseDirectory(pathFromJuceFile(juceTemp));
    const auto dir = juceFileFromPath(base).getChildFile("backlinedsp-selftest-app-" +
                                                         juce::String(juce::Time::getMillisecondCounter()));
    dir.createDirectory();
    const auto previousEnv = currentDataDirEnv();
    setDataDirEnv(pathFromJuceFile(dir));

    int code = 0;
    {
        EngineProcess process;
        ProtocolRackSource source;
        const auto t0 = Clock::now();
        std::string error;
        if (!process.launch(currentExecutable(), options.sessionFile, error, {}, false)) // WS-198: nunca relanza la app
        {
            code = fail(error);
        }
        else
        {
            source.connectToDiscovered();
            const auto deadline = t0 + std::chrono::milliseconds(backlinedsp::kEngineStartTimeoutMs);
            bool connected = false;
            while (Clock::now() < deadline)
            {
                source.update(0.0);
                if (source.hasState() && source.state().connection == ConnectionStatus::Connected)
                {
                    connected = true;
                    break;
                }
                if (!process.running())
                    break;
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            const auto connectedMs = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count();

            if (!connected)
            {
                code = fail(process.running()
                                ? "el motor no llego a Connected a tiempo"
                                : "el motor hijo termino antes de conectar (codigo " +
                                      std::to_string(process.exitCode()) + "): " + lastLine(process.recentOutput()));
            }
            else
            {
                const auto info = readDiscoveryFile();
                const auto product = source.product();
                const auto limits = source.state().limits;
                source.disconnect();
                const auto t1 = Clock::now();
                const bool ended = process.shutdown();
                const auto shutdownMs =
                    std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t1).count();
                const bool discoveryGone = !readDiscoveryFile().has_value();
                if (!ended)
                    code = fail("el motor no termino tras engine.shutdown (hubo que matarlo)");
                else if (process.running())
                    code = fail("el proceso hijo sigue vivo");
                else if (!product.empty() && product != options.product)
                    code = fail("producto inesperado: " + product);
                else
                {
                    out << "OK connected_ms=" << connectedMs << " shutdown_ms=" << shutdownMs
                        << " engine_pid=" << (info ? info->pid : 0) << " exit_code=" << process.exitCode()
                        << " discovery_removed=" << (discoveryGone ? 1 : 0) << " product=\"" << product
                        << "\" limits=" << limits.channels << "/" << limits.pluginInstances << std::endl;
                }
            }
        }
    } // EngineProcess mata al hijo si algo quedó vivo; ProtocolRackSource para su hilo

    setDataDirEnv(previousEnv);
    dir.deleteRecursively();
    return code;
}
} // namespace backlinedsp::ui
