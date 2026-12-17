#pragma once

// Composition root común de BacklineDSP Free y Pro (WS-039 b, ADR-0003): lanza el motor hijo (`--engine`), conecta
// ProtocolRackSource, abre una ventana con AppShell y cierra el motor al salir. la app de cada edición sólo pone el
// producto. Sin diálogos modales ni dispositivos de audio abiertos por la UI.

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/CloseFlow.h"
#include "backlinedsp/ui/EngineExit.h"
#include "backlinedsp/ui/EngineProcess.h"
#include "backlinedsp/ui/EngineRestart.h"
#include "backlinedsp/ui/UiRestart.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"

#include <filesystem>
#include <functional>
#include <iosfwd>
#include <memory>
#include <optional>
#include <string>

namespace backlinedsp::ui
{
struct AppRootOptions
{
    std::string product =
        "BacklineDSP";   ///< "BacklineDSP Free" / "BacklineDSP Pro": título hasta que el motor diga el suyo
    std::string version; ///< versión de la app para el título
    std::filesystem::path sessionFile; ///< `--session=` del motor; vacío = autosave o sesión nueva
    Density density = Density::Normal;
    /// WS-180 (e): en una instalación nueva el tema es «Clásico oscuro» (donde vive la dirección «Consola»; decisión
    /// del proyecto, pendiente de confirmar). Un `ui-prefs.json` existente manda siempre: quien ya tiene un tema
    /// guardado lo conserva (antes de WS-180 era Estudio, WS-116 b).
    ThemeMode theme = ThemeMode::Dark;
    TextScale textScale = TextScale::Normal; ///< WS-085
    /// WS-085: `--text-scale=normal|large|xlarge` (o 1.0|1.15|1.3) se pasó y manda sobre las preferencias.
    bool textScaleFromCommandLine = false;
    /// WS-061: `--density=` / `--theme=` se pasaron en la línea de comandos y mandan sobre las preferencias de Ajustes.
    bool densityFromCommandLine = false;
    bool themeFromCommandLine = false;
    /// WS-295 (d): `--lang=<código>` (p. ej. `en`, `qps-ploc`); manda sobre `language` de ui-prefs.json y el idioma del
    /// sistema. Sin fijar = no se pasó.
    std::optional<std::string> language;
    /// Carpeta de `ui-prefs.json` (densidad y tema elegidos en Ajustes); vacío = la de `libraryPrefsDir`, o la por
    /// defecto.
    std::filesystem::path uiPrefsDir;
    bool realDevices = true; ///< la pantalla I/O lista dispositivos reales (sólo lista)
    /// Donde se guarda una sesión nueva al "Guardar y salir"; vacío = la carpeta Documentos del usuario.
    std::filesystem::path documentsDir;
    /// Preferencias de la biblioteca de plugins (favoritos, recientes); vacío = la carpeta por defecto.
    std::filesystem::path libraryPrefsDir;
    /// Sólo pruebas (WS-198 c2): sustituye al lanzamiento del motor nuevo en «Reiniciar el motor» (recibe la sesión con
    /// la que arrancaría y devuelve si «lanzó»). Vacío en producción: se lanza el ejecutable de verdad.
    std::function<bool(const std::filesystem::path& session, std::string& error)> restartLauncherForTests;
    /// WS-344: `--settings=<sección>` (p. ej. `language`): Ajustes se abre en esa sección al arrancar (así vuelve la
    /// interfaz tras reiniciarse para cambiar de idioma). Sin fijar = no se abre.
    std::optional<SettingsSection> openSettings;
    /// Sólo pruebas (WS-344): sustituye al lanzamiento de la interfaz nueva en el reinicio por idioma (recibe sus
    /// argumentos y devuelve si «lanzó»). Vacío en producción: se lanza el ejecutable de verdad.
    std::function<bool(const std::vector<std::string>& args, std::string& error)> uiRestartLauncherForTests;
    /// WS-190 (b), enchufe de la interfaz (ADR-0015, I1): las extensiones que entrega la edición (la Pro mete aquí
    /// «Procesos», WS-261; la Free, ninguna). El AppRoot se las pasa a la ventana (`AppShellOptions::extensions`).
    /// Vacío = ninguna. @thread main
    ext::UiExtensions extensions;
    /// WS-261 (ADR-0015, D5): línea opcional de Ajustes › Datos y sesión › Versiones que aporta la edición; la Free
    /// dice ahí que existe la Pro. core/ui no contiene la frase. Vacío = nada.
    std::string editionNote;
    /// WS-347: clave del catálogo (`i18n/app`) de esa misma línea. Si no está vacía manda sobre `editionNote` y se
    /// traduce al idioma de la interfaz cada vez que se construye la información de Ajustes. @thread main
    std::string editionNoteKey;
};

class AppRoot final : private juce::Timer
{
public:
    /// `requestQuit` se llama cuando el usuario cierra la ventana (la app debe salir y destruir el AppRoot).
    AppRoot(AppRootOptions options, std::function<void()> requestQuit);
    ~AppRoot() override;

    AppRoot(const AppRoot&) = delete;
    AppRoot& operator=(const AppRoot&) = delete;

    /// Lanza el motor (si no hay uno vivo), empieza a conectar y abre la ventana. Vuelve enseguida.
    void start();
    /// Mata el motor propio si sigue (colgado) y lo vuelve a lanzar. Lo llama el botón "Relanzar motor"/"Reintentar".
    void relaunchEngine();
    /// WS-198 (c2): los pasos de «Reiniciar el motor» (aviso V4); la shell los ejecuta sin bloquear la ventana.
    RestartSteps restartSteps();
    /// Cierra la ventana, se despide (`bye`) y, si el motor es propio (lo lanzó esta app o es un motor `engine`
    /// adoptado), pide `engine.shutdown {onlyIfLastUi}`; uno independiente (`--headless`) no se toca. Idempotente.
    /// Guarda la sesión al cerrar el motor salvo que el usuario haya elegido "Salir sin guardar".
    void shutdown();
    /// El usuario pulsó cerrar la ventana: confirma si hace falta (sesión sucia, modo SHOW) y luego pide salir.
    void requestClose();
    /// Sólo pruebas.
    [[nodiscard]] UiRestart& uiRestart() noexcept
    {
        return uiRestart_;
    }
    /// WS-249 (b), S6: un archivo que entrega el sistema a la ventana ya abierta (doble clic, `anotherInstanceStarted`
    /// en Windows y macOS). Pregunta por los cambios y lo abre; con SHOW lo rechaza con un aviso. Si la ventana aún no
    /// está lista (el motor no ha conectado) lo recuerda y lo abre en cuanto lo esté. Vuelve a poner la ventana al
    /// frente. Ruta en UTF-8.
    void openExternalFile(const std::string& path);
    /// WS-249 (b), S6: la línea de comandos de una segunda instancia (o el archivo que macOS entrega): abre el archivo
    /// que lleve (`--session=ruta` o una ruta `.backline`/`.wstage`) o, sin él, sólo pone la ventana al frente.
    void handleSecondInstance(const juce::String& commandLine);
    /// Sólo pruebas: el archivo que espera a que la ventana esté lista ("" = ninguno).
    [[nodiscard]] const std::string& pendingExternalFile() const noexcept
    {
        return pendingExternal_;
    }

    AppShell* shell() noexcept
    {
        return shell_;
    }
    ProtocolRackSource& source() noexcept
    {
        return source_;
    }
    /// Esta app creó el proceso del motor (si lo encontró en marcha y lo adoptó, es false).
    bool launchedEngine() const noexcept
    {
        return launchedByUs_;
    }
    /// WS-198: el motor es de la aplicación (lanzado por ella o adoptado con rol `engine`); lee `engine.json`.
    bool ownsEngine() const
    {
        return currentEngineOwnership(launchedByUs_) != EngineOwnership::Foreign;
    }
    /// Lo que la shell pregunta en cada refresco: enlace, estado y motivo si el hijo no arrancó.
    ShellInputs inputs() const;

private:
    class Window;
    void timerCallback() override;
    /// `sessionOverride`: la sesión con la que arranca el motor (vacía = ninguna); por defecto, `options_.sessionFile`.
    bool launchEngine(const std::string& token = {},
                      const std::optional<std::filesystem::path>& sessionOverride =
                          {}); ///< WS-110: token no vacío = relanzado con la llave anterior
    SettingsInfo settingsInfo() const;

    AppRootOptions options_;
    std::function<void()> requestQuit_;
    EngineProcess process_;
    ProtocolRackSource source_;
    std::unique_ptr<Window> window_;
    AppShell* shell_ = nullptr; ///< propiedad de la ventana
    std::unique_ptr<CloseFlow> closeFlow_;
    UiRestart uiRestart_;    ///< WS-344: reinicio de la interfaz para cambiar de idioma
    bool saveOnExit_ = true; ///< false tras "Salir sin guardar"
    bool adoptedEngine_ =
        false;                  ///< WS-198 (c2): al arrancar ya había un motor en marcha y esta ventana se conectó a él
    bool launchedByUs_ = false; ///< WS-198: lo lancé yo (≠ «es propio»: un motor `engine` adoptado también lo es)
    bool started_ = false;
    std::string launchError_;
    std::string engineToken_; ///< WS-110: llave del motor propio (sólo en memoria) para conservarla al relanzarlo
    std::string shownTitle_;
    /// WS-085: mínimo de la ventana según la densidad; WS-253 (ronda 6, N10): y según el tamaño de letra (con la letra
    /// XL sube lo justo para que quepa la barra superior). Crece la ventana si hace falta; nunca la encoge.
    void applyWindowLimits(Density density, TextScale textScale);
    void saveWindowBounds();                         ///< WS-085: posición y tamaño a ui-prefs.json
    std::filesystem::path uiPrefsDir_;               ///< WS-061
    std::shared_ptr<juce::FileChooser> saveChooser_; ///< WS-051 (b): diálogo de "Guardar como…" mientras está abierto
    std::shared_ptr<juce::FileChooser> openChooser_; ///< WS-269 (d2b): diálogo de «abrir un archivo» de las extensiones
    std::shared_ptr<juce::FileChooser> sessionChooser_; ///< WS-249 (b): diálogo de Abrir / Guardar como de sesiones
    std::string pendingExternal_;                       ///< WS-249 (b): archivo entregado antes de que hubiera ventana
    SettingsInfo shownInfo_;                            ///< WS-061: lo último que se le dio a Ajustes
};

/// WS-249 (b), S6: ¿esta línea de comandos es la de una interfaz de usuario (que debe ser una sola por equipo) y no la
/// de un rol auxiliar (`--engine`, `--headless`, `--scan-worker`, `--selftest…`, demos, `--version`)? Los auxiliares
/// siguen pudiendo convivir con la interfaz: la aplicación sólo pide «una sola instancia» a las interfaces. Pura.
bool isUserInterfaceLaunch(const juce::String& commandLine);

/// WS-249 (b), S6: la ruta de sesión que lleva una línea de comandos: `--session=ruta` o una ruta suelta que termina en
/// `.backline` o `.wstage` (así la entrega el sistema al abrir con doble clic). UTF-8; vacía si no lleva ninguna. Pura.
std::string externalSessionFromCommandLine(const juce::String& commandLine);

/// WS-061: busca THIRD_PARTY_NOTICES.md junto al ejecutable, en `../Resources` (bundle macOS) o en una carpeta madre
/// (compilaciones de desarrollo). Vacío si no aparece. @thread main @blocking no (E/S de archivos)
std::filesystem::path findThirdPartyNotices(const std::filesystem::path& executableDir);

/// Opciones desde la línea de comandos de la app: `--session=ruta`, `--density=compact|normal|touch`,
/// `--theme=dark|light`, `--text-scale=normal|large|xlarge`, `--lang=<código>` (WS-295). El producto y la versión los
/// pone cada edición. @thread main @blocking no
AppRootOptions appRootOptionsFromCommandLine(const juce::String& commandLine, std::string product, std::string version);

/// `--selftest-app`: lo mismo que start() pero sin ventana y en una carpeta de datos temporal. Lanza el motor hijo,
/// conecta ProtocolRackSource, mide el tiempo hasta `Connected`, pide `engine.shutdown`, comprueba que el hijo terminó
/// y que engine.json desapareció. Imprime `OK ...` (con el pid del hijo, para buscar huérfanos) y devuelve 0; si algo
/// falla imprime `FAIL: motivo` y devuelve distinto de 0. @thread main @blocking sí
int runAppSelfTest(const AppRootOptions& options, std::ostream& out);

/// WS-278: base de las carpetas de trabajo de `--selftest-app`: `BACKLINEDSP_SCRATCH_DIR` si está definida y se puede
/// usar; si no, `systemTemp` (la carpeta temporal de JUCE: en macOS no es `TMPDIR`). Función pura de cara a los tests:
/// no abre ventanas.
/// @thread main @owner copia @blocking sí (disco)
std::filesystem::path selfTestBaseDirectory(const std::filesystem::path& systemTemp);

/// WS-278: conversiones explícitas y simétricas entre `juce::File` y `fs::path` (JUCE es UTF-8; `fs::path::string()` en
/// Windows es ANSI).
/// @thread any @owner copia @blocking no
std::filesystem::path pathFromJuceFile(const juce::File& file);
juce::File juceFileFromPath(const std::filesystem::path& path);
} // namespace backlinedsp::ui
