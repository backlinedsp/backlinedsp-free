#pragma once

// WS-344: reiniciar SÓLO la interfaz (para aplicar otro idioma) sin parar el motor ni cortar el audio (ADR-0003, S2 de
// la revisión de diseño).
//
// Orden de los hechos al pulsar «Confirmar / Confirm» (decisión del proyecto tras la revisión de diseño: ya NO pasa
// por el aviso de cambios sin guardar; el motor conserva la sesión, no se pierde nada y el aviso decía «Salir sin
// guardar»):
//  1. Se vuelve a comprobar el MODO SHOW (puede haberse activado después de elegir): si está activo, no se reinicia y
//  se
//     avisa. Igual si hay un guardado, «Abrir» o «Nuevo» en curso o un diálogo de sesión abierto (WS-345 b): se
//     reiniciaría en mitad de la operación; el aviso es de otro motivo y el usuario puede volver a confirmar después.
//  2. Se guarda el idioma en ui-prefs.json y se lanza la interfaz nueva con `--wait-pid=<pid de ésta>`. Si algo falla
//  se
//     deshace el idioma, se avisa y la aplicación sigue abierta (ningún panel queda a medias).
//  3. Sólo si el lanzamiento fue bien sale la interfaz vieja: `closeEngineForRestart` se despide con `bye` pero NO pide
//     `engine.shutdown` (el motor sigue sonando). La salida es la final (`quit()`): nada puede vetarla ni heredar un
//     reinicio.
//  4. La interfaz nueva espera en `main()` a que la vieja termine (el candado de instancia única no se suelta hasta
//     entonces), arranca con el idioma guardado y adopta el motor que sigue vivo.
//
// Sin ventanas ni diálogos. `UiRestart` no incluye JUCE: se prueba con ganchos.

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace juce
{
class File;
}

namespace backlinedsp::ui
{
class AppShell;

/// `--wait-pid=<pid>`: la interfaz nueva espera a que ese proceso termine antes de arrancar.
inline constexpr std::string_view kWaitPidOption = "--wait-pid=";
/// `--settings=<sección>`: la interfaz abre Ajustes en esa sección (el reinicio por idioma vuelve a «Idioma»).
inline constexpr std::string_view kSettingsOption = "--settings=";
/// Cuánto espera la interfaz nueva a la vieja. Esperar más no cuesta nada (la nueva no hace nada hasta entonces).
/// Pasado el plazo arranca igual; si la vieja siguiera viva, el candado de instancia única la hace salir sin ventana
/// (ver «No verificado» de WS-344: puede quedar el motor sonando sin interfaz).
inline constexpr std::chrono::milliseconds kWaitPreviousTimeout{60000};

/// Argumentos (sin el ejecutable) con los que la interfaz se relanza: `--wait-pid=<pid>` y `--settings=<sección>`.
/// NUNCA lleva `--lang=` (mandaría sobre el idioma recién guardado) ni hereda `--density`/`--theme` (valen las
/// preferencias). Lógica pura. @thread any
[[nodiscard]] std::vector<std::string> uiRestartArguments(std::int64_t previousPid, std::string_view settingsSection);

/// El pid de `--wait-pid=<pid>` si está y es válido (> 0). Lógica pura. @thread any
[[nodiscard]] std::optional<std::int64_t> waitPidFromArguments(std::span<const std::string> args);

/// Espera hasta `timeout` a que el proceso `pid` termine. true si terminó (o ya no existe), false si sigue vivo al
/// vencer el plazo o no se pudo abrir. Nunca mata nada. @thread any @blocking sí (hasta `timeout`)
bool waitForProcessExit(std::int64_t pid, std::chrono::milliseconds timeout);

/// Se llama al principio de `main()`, antes de crear la aplicación JUCE: si la línea de comandos trae `--wait-pid=`,
/// espera a esa interfaz (hasta `kWaitPreviousTimeout`). Sin la opción no hace nada. @thread main @blocking sí
void waitForPreviousInterface(int argc, const char* const* argv);

/// El ejecutable a lanzar como `juce::File`, con la ruta convertida de UTF-8 (nunca por la página ANSI: una ruta con
/// «ñ» o con letras fuera de la página ANSI no se rompe ni lanza). `error` dice por qué no se puede (con la ruta
/// exacta, en UTF-8). Nunca lanza excepciones. @thread main @blocking no (comprueba que existe)
[[nodiscard]] bool resolveInterfaceExecutable(const std::filesystem::path& executable, juce::File& out,
                                              std::string& error) noexcept;

/// Lanza `executable` con `args` como proceso independiente (no hijo atado a esta interfaz). true si se creó; si no,
/// `error` dice por qué. Nunca lanza excepciones (se llama desde un clic). @thread main @blocking no
bool launchInterface(const std::filesystem::path& executable, const std::vector<std::string>& args,
                     std::string& error) noexcept;

/// El reinicio de la interfaz como máquina de estados sin ventanas. @thread main @owner AppRoot
class UiRestart
{
public:
    enum class Failure : std::uint8_t
    {
        Show,   ///< MODO SHOW activo: no se reinicia en mitad de un show
        Busy,   ///< WS-345 (b): un guardado, «Abrir» o «Nuevo» en curso, o un diálogo de sesión abierto
        Save,   ///< no se pudo guardar el idioma
        Launch, ///< no se pudo lanzar la interfaz nueva
    };

    struct Hooks
    {
        /// ¿MODO SHOW activo ahora? Sin gancho = no.
        std::function<bool()> showMode;
        /// WS-345 (b): ¿hay un guardado, «Abrir» o «Nuevo» en curso o un diálogo de sesión abierto? Sin gancho = no.
        std::function<bool()> busy;
        /// Guarda el idioma elegido (ui-prefs.json); false si no se pudo.
        std::function<bool(const std::string& language)> savePreference;
        /// Deshace `savePreference` (el relanzamiento falló); false si tampoco se pudo.
        std::function<bool()> restorePreference;
        /// Lanza la interfaz nueva con estos argumentos; false si no se pudo (rellena `error`).
        std::function<bool(const std::vector<std::string>& args, std::string& error)> launch;
        /// Pid de esta interfaz.
        std::function<std::int64_t()> processId;
        /// Avisa al usuario de que el reinicio no se hizo (la aplicación sigue abierta y el idioma no cambió).
        std::function<void(Failure)> problem;
        /// La salida FINAL de la aplicación (`JUCEApplication::quit()`), sólo si todo fue bien.
        std::function<void()> quit;
    };

    void setHooks(Hooks hooks)
    {
        hooks_ = std::move(hooks);
    }

    /// El usuario confirmó `language`. true = la interfaz nueva está en camino y se pidió salir; false = no se hizo
    /// nada (ya se avisó).
    bool run(const std::string& language);

    /// Hay una interfaz nueva en camino: al salir NO se pide `engine.shutdown`. @thread main
    [[nodiscard]] bool restarting() const noexcept
    {
        return restarting_;
    }

private:
    Hooks hooks_;
    bool restarting_ = false;
};

/// Entorno del reinicio de producción (y de los tests, que sustituyen sólo lo que lanza y lo que sale).
struct UiRestartEnv
{
    std::filesystem::path uiPrefsDir; ///< carpeta de ui-prefs.json
    std::filesystem::path executable; ///< lo que se lanza
    std::function<bool()> showMode;   ///< ¿MODO SHOW?
    std::function<bool()> busy;       ///< WS-345 (b): ¿guardado, Abrir o Nuevo en curso o diálogo de sesión abierto?
    std::function<void(UiRestart::Failure)> problem;
    std::function<void()> quit;
    /// Sólo pruebas: sustituye al lanzamiento real. Vacío en producción.
    std::function<bool(const std::vector<std::string>& args, std::string& error)> launcherForTests;
};

/// Los ganchos del reinicio con el guardado real de `UiPrefs::language` y el lanzamiento real (o el de pruebas). Los
/// usa `AppRoot` y los mismos usan los tests. @thread main
[[nodiscard]] UiRestart::Hooks makeUiRestartHooks(UiRestartEnv env);

/// Conecta «Confirmar» del apartado Idioma (`AppShell::onLanguageChosen`) con `restart.run`. Lo usan `AppRoot` y los
/// tests: el cableado es uno solo. `restart` debe vivir más que la shell. @thread main
void wireLanguageRestart(AppShell& shell, UiRestart& restart);
} // namespace backlinedsp::ui
