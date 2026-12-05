#pragma once

// Rol motor del ejecutable de cada edición (WS-017, ADR-0003): orquesta la sesión, el autosave, los límites de edición
// y el servidor del protocolo. Las apps (free/pro) solo inyectan EngineOptions y llaman a estas funciones desde
// `--engine` y `--headless`. WS-056: con EngineOptions::audio = Device el motor suena (dispositivo, grafo y plugins del
// catálogo); con Off (por defecto) sigue el "procesador nulo" de WS-017 sobre el modelo de sesión. Sin JUCE aquí.

#include "backlinedsp/Ids.h"               // WS-249 (a): LiveDirtyPass
#include "backlinedsp/audio/AudioEngine.h" // WS-022: EngineOptions::audioEngineFactory
#include "backlinedsp/control/MidiInput.h"
#include "backlinedsp/edition/EditionLimits.h"
#include "backlinedsp/edition/ModuleRegistry.h" // WS-260 (e2): EngineOptions::modules
#include "backlinedsp/engine/UiSupervision.h"   // WS-198: ProcessWatch, UiLauncher
#include "backlinedsp/plugins/EditorDisplay.h"  // WS-068: EngineOptions::editorDisplayProvider
#include "backlinedsp/plugins/PluginFormat.h"   // WS-056: EngineOptions::pluginFormats
#include "backlinedsp/plugins/PluginScanner.h"
#include "backlinedsp/protocol/Protocol.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iosfwd>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace backlinedsp
{
// --- WS-056 ---
/// Qué hace el motor con el audio. @thread any @owner valor @blocking rt
enum class EngineAudioMode : std::uint8_t
{
    Off,   ///< procesador nulo (WS-017): sin dispositivo, grafo ni plugins. Tests de protocolo y `--selftest`
    Device ///< AudioHost: abre el dispositivo de la sesión (o el del sistema), carga sus plugins y la hace sonar
};
// --- fin WS-056 ---

/// Rol pedido por la línea de comandos (WS-198: antes de EngineOptions, que lo lleva). @thread any @owner valor
/// @blocking no
enum class EngineRole : std::uint8_t
{
    Engine,    ///< `--engine`: motor lanzado por la UI
    Headless,  ///< `--headless`: motor sin UI
    SelfTest,  ///< `--headless --selftest`: arranca, se autoconecta, imprime OK y sale
    ScanWorker ///< `--scan-worker --scan-list=<archivo>`: proceso hijo del escáner de plugins (WS-013); sin motor
};

/// WS-249 (a, CA-a5): una pasada de la comprobación de `dirty` con carátula abierta: el estado de UN plugin con la
/// carátula abierta comparado con su referencia (EngineOptions::liveDirtyObserver). @thread main @owner valor
/// @blocking no
struct LiveDirtyPass
{
    PluginId plugin;
    double ms = 0.0;           ///< lo que ocupó main la pasada (getState del plugin + comparación)
    std::size_t bytes = 0;     ///< tamaño del estado entregado (0 si no lo entregó)
    bool failed = false;       ///< el plugin no entregó su estado: no cuenta como cambio
    bool armed = false;        ///< comparó con la referencia; false = aún esperando a que el estado se estabilice
    bool changed = false;      ///< difiere de la referencia (armed: la sesión pasa a `dirty`) o de la muestra anterior
    bool armedNow = false;     ///< esta pasada fijó la referencia (dos muestras seguidas iguales)
    std::int64_t nextInMs = 0; ///< cuándo toca la siguiente pasada de este plugin (espaciado adaptativo)
};

/// Lo que la app inyecta al motor. @thread main @owner valor @blocking no
struct EngineOptions
{
    EditionLimits limits = kFreeEditionLimits; ///< Free: kFreeEditionLimits; Pro sin licencia: ilimitado (WS-040)
    std::string product = "BacklineDSP";       ///< `welcome.product`; el motor no decide la edición
    std::string appVersion;                    ///< `welcome.engineVersion` y /api/health
    std::filesystem::path sessionFile;         ///< sesión a abrir; vacío = recuperar el autosave o empezar una nueva
    std::uint16_t firstPort = kDefaultPort;    ///< rango de puertos (ADR-0003 §c.3)
    std::uint16_t lastPort = kLastPort;
    bool autosave = true;
    /// WS-249 (a, ronda 4): cada cuántos segundos se autoguarda una sesión con cambios (ADR-0004 §7: 30). Sólo tests.
    std::chrono::seconds autosaveInterval{30};
    bool recoverAutosave = true;
    /// WS-249 (a, S2): sin `sessionFile` y sin autoguardado que recuperar, abre la primera sesión reciente que exista.
    bool reopenLastSession = true;
    /// WS-249 (a, CA-a5): para publicar `dirty` también por lo que se cambia sólo dentro de la carátula de un plugin,
    /// el motor compara de vez en cuando el estado de los plugins QUE TIENEN LA CARÁTULA ABIERTA con una referencia
    /// tomada cuando su estado se estabiliza tras abrirla (y renovada al guardar o aplicar un cue); nunca serializa la
    /// sesión. Sólo tests (no abren ventanas): si no está vacía, la lista de plugins con la carátula abierta sale de
    /// aquí y no del host de editores. Se llama en main.
    std::function<std::vector<PluginId>()> liveDirtyOpenEditors;
    /// WS-249 (a): sólo tests y medidas. Se llama en main tras cada pasada de esa comprobación.
    std::function<void(const LiveDirtyPass&)> liveDirtyObserver;
    std::function<void()> wakeMain; ///< llamado desde el hilo de red cuando hay trabajo para Engine::pump()
    /// Bandeja de mensajes MIDI del control externo (WS-018). nullptr = el motor crea la suya; una inyectada permite
    /// simular un dispositivo sin hardware (tests). El dispositivo real se abre igualmente si la sesión lo configura.
    std::shared_ptr<MidiInbox> midiInbox;
    /// Lista de dispositivos MIDI de entrada para `control.devices` y `control.setDevice` (WS-025). Vacía = los del
    /// sistema (listMidiInputs()). Los tests inyectan una lista fija sin hardware.
    std::function<std::vector<MidiDeviceInfo>()> midiDeviceLister;
    /// Fábrica del escáner de plugins (WS-013). Vacía = createPluginScanner() (el propio ejecutable con --scan-worker).
    /// Los tests inyectan uno que lanza un ejecutable hijo de prueba.
    std::function<std::unique_ptr<PluginScanner>(PluginCatalog&)> scannerFactory;
    // --- WS-037 ---
    /// Build del remoto web que sirve el motor por HTTP (`GET /`, `/assets/*`). nullopt = `<carpeta del ejecutable>/
    /// remote-ui`; una ruta vacía = no servir nada. Si la carpeta no existe, el motor sigue sin estáticos.
    std::optional<std::filesystem::path> remoteUiDirectory;
    // --- fin WS-037 ---
    // --- WS-022 ---
    /// AudioEngine para audio.listDevices y audio.describeDevice (se crea con el primer comando de audio). Vacía =
    /// createAudioEngine(); los tests inyectan uno simulado sin hardware. Abrir el dispositivo es de WS-056.
    std::function<std::unique_ptr<AudioEngine>()> audioEngineFactory;
    // --- fin WS-022 ---
    // --- WS-241 ---
    /// Trabajo previo a crear el AudioEngine de audio.listDevices/describeDevice. Corre en un hilo propio con la
    /// primera orden de audio; mientras tanto esas órdenes esperan en cola (main sigue atendiendo `ping` y el resto) y
    /// se contestan al terminar. Vacío = el del sistema cuando el AudioEngine sale de createAudioEngine() (macOS:
    /// servidor de CoreMIDI y HAL, que antes esperaban en main hasta 4,75 s; nada en Windows). No se usa con
    /// audio = Device (el AudioEngine ya existe). Los tests y `BACKLINEDSP_SIM_AUDIO_WARMUP_MS` inyectan uno lento.
    std::function<void()> audioWarmUp;
    // --- fin WS-241 ---
    // --- WS-056 ---
    /// Audio real. applyLaunch() pone Device en `--engine` y `--headless` (`--audio=off` lo apaga y
    /// `--audio=simulated` usa un dispositivo simulado sin hardware). Con Device, audioEngineFactory da el motor que
    /// abre el dispositivo y que también atiende audio.listDevices/describeDevice (uno por proceso).
    EngineAudioMode audio = EngineAudioMode::Off;
    /// Formatos de plugin con los que el motor instancia los plugins de la sesión. Vacía = createBuiltInPluginFormats()
    /// (VST3, CLAP y AU en macOS); los tests inyectan formatos de prueba. Sólo con audio = Device.
    std::function<std::vector<std::unique_ptr<PluginFormat>>()> pluginFormats;
    // --- fin WS-056 ---
    // --- WS-068 ---
    /// Pantallas con las que el host de editores coloca las ventanas (`display`, `fullscreen`). Vacío = las del
    /// escritorio. Los tests inyectan pantallas virtuales fuera del escritorio real. Sólo con audio = Device.
    EditorDisplayProvider editorDisplayProvider;
    // --- fin WS-068 ---
    // --- WS-110 ---
    /// Token de acceso a usar en este arranque (32 caracteres hex, como el que genera el motor). Vacío o mal formado =
    /// el motor genera uno nuevo (el segundo caso se avisa por stderr). La app lo pasa al relanzar un motor caído para
    /// que las tablets emparejadas sigan valiendo; applyLaunch() lo lee de BACKLINEDSP_ENGINE_TOKEN y lo limpia.
    std::string token;
    // --- fin WS-110 ---
    // --- WS-115 ---
    /// Medir en frío (sin ventana) el editor de cada plugin cuyo tamaño no está en la caché del catálogo, tras
    /// cargarlo, para publicar `plugins.<id>.editorSize` antes del primer editor.open. Desactivado: crear un editor
    /// sólo para medirlo pasa de 150 ms en plugins reales (TDR Nova, 267 ms la primera vez; evidencia de WS-115), así
    /// que el tamaño se lee al primer editor.open y se guarda en la caché (formato + uid + versión). Sólo con audio =
    /// Device.
    bool coldEditorMeasure = false;
    // --- fin WS-115 ---
    // --- WS-125 ---
    /// Guardián del primer plano: ninguna ventana del motor se activa ni se queda con el primer plano de otra
    /// aplicación sin `focus.bringToFront` ni un gesto del usuario (docs/protocol.md). Sólo Windows y con audio =
    /// Device. applyLaunch() lo apaga con BACKLINEDSP_NO_FOREGROUND_GUARDIAN=1 (por si molestara con algún plugin).
    bool foregroundGuardian = true;
    // --- fin WS-125 ---
    // --- WS-198 ---
    /// Rol del motor: se publica en `engine.json` y en `engine.role` ("engine" = de la aplicación, que cualquier
    /// interfaz cierra al salir; el resto = "headless", independiente). applyLaunch() lo pone según la línea de
    /// comandos.
    EngineRole role = EngineRole::Headless;
    /// Pid de la interfaz que lanzó este motor (`--ui-pid=<n>`); 0 = ninguna. El motor vigila ese proceso (si hay
    /// `processWatchFactory`) para saber si muere.
    std::int64_t uiPid = 0;
    /// Qué hace el motor si muere el proceso de su interfaz: relanzarla (On), sólo anotarlo (Log) o nada (Off).
    /// applyLaunch(): `--engine` = On, `--headless` = Off. Por defecto Off: un test que no lo pide nunca lanza nada.
    /// Con rol Headless el motor nunca relanza, pida lo que pida esta opción (Log aparte).
    UiRelaunchMode uiRelaunch = UiRelaunchMode::Off;
    /// Vigilante de procesos y lanzador de la interfaz (parte b: los del sistema). Vacías = sin vigilancia ni
    /// relanzamiento; los tests inyectan falsos y ningún test lanza ni mata procesos reales.
    std::function<std::unique_ptr<ProcessWatch>()> processWatchFactory;
    std::function<std::unique_ptr<UiLauncher>()> uiLauncherFactory;
    // --- fin WS-198 ---
    // --- WS-260 (e2, ADR-0015 I4) ---
    /// Módulos del motor que aporta la edición. Se llama una vez en cada start(), en main, tras abrir la
    /// sesión inicial. Vacía (la Free) = sin módulos: `welcome.modules` vacío, sin `modules` en el estado y toda orden
    /// `<módulo>.<orden>` es un tipo desconocido.
    std::function<std::vector<std::unique_ptr<EngineModule>>()> modules;
    // --- fin WS-260 (e2) ---
};

/// Resultado de Engine::start(). @thread main @owner valor @blocking no
struct EngineStartResult
{
    bool ok = false;
    std::uint16_t port = 0;     ///< WebSocket
    std::uint16_t httpPort = 0; ///< HTTP; igual a port (comparten puerto, ADR-0003 §c.3)
    std::string error;
};

/// Motor sin audio. Todo se llama desde main. @thread main @owner composition root de la app @blocking ver métodos
class Engine
{
public:
    virtual ~Engine() = default;

    /// Toma engine.lock, abre la sesión, arranca el servidor y publica engine.json. Rápido: no abre el dispositivo.
    /// @thread main @owner sin transferencia @blocking sí (disco, bind)
    virtual EngineStartResult start() = 0;

    /// Despacha lo recibido por el protocolo y hace el tick del autosave. Llamar al menos cada ~10 ms y cuando
    /// EngineOptions::wakeMain avise. @thread main @owner sin transferencia @blocking no (salvo comandos que leen
    /// disco)
    virtual void pump() = 0;

    /// Un cliente pidió `engine.shutdown`: la app debe llamar a stop() y salir. @thread main @owner sin transferencia
    /// @blocking no
    virtual bool shutdownRequested() const noexcept = 0;

    /// Marca cierre limpio, cierra conexiones, borra engine.json y suelta engine.lock. Idempotente.
    /// @thread main @owner sin transferencia @blocking sí
    virtual void stop() = 0;
};

/// Crea el motor (WS-017). @thread main @owner el llamante recibe la propiedad @blocking no
std::unique_ptr<Engine> createEngine(EngineOptions options);

struct EngineLaunch
{
    EngineRole role = EngineRole::Engine;
    std::filesystem::path sessionFile; ///< `--session=<ruta>`
    std::optional<std::uint16_t> port; ///< `--port=<n>`: primer puerto del rango
    std::filesystem::path scanList;    ///< `--scan-list=<ruta>` (solo con `--scan-worker`, WS-013)
    std::optional<std::filesystem::path>
        remoteUi;      ///< `--remote-ui=<carpeta>` (WS-037): build del remoto web; vacía = no servir
    std::string audio; ///< WS-056: `--audio=off|simulated`; vacío = el dispositivo de la sesión
    // --- WS-198 ---
    std::optional<std::int64_t> uiPid;        ///< `--ui-pid=<n>` (entero > 0; otro valor se ignora)
    std::optional<UiRelaunchMode> uiRelaunch; ///< `--ui-relaunch=on|off|log`; vacío = el valor por defecto del rol
    // --- fin WS-198 ---
};

/// Interpreta los argumentos (sin el nombre del ejecutable). nullopt = ningún rol de motor: arranca la UI.
/// @thread any @owner valor @blocking no
std::optional<EngineLaunch> parseEngineLaunch(std::span<const std::string> args);

/// Aplica a las opciones lo que pidió la línea de comandos (sesión, puerto, remoto y, desde WS-056, audio: Device en
/// `--engine`/`--headless` salvo `--audio=off`; `--audio=simulated` = dispositivo simulado). @thread any @owner valor
/// @blocking no
void applyLaunch(const EngineLaunch& launch, EngineOptions& options);

/// `--headless --selftest`: arranca un motor con su propia carpeta de datos temporal, se conecta con el mismo cliente
/// que backlinedsp-cli (health, state, set-param), imprime `OK` y el tiempo de arranque en `out` y devuelve 0; si algo
/// falla imprime el motivo y devuelve distinto de 0. @thread main @owner sin transferencia @blocking sí
int runSelfTest(EngineOptions options, std::ostream& out);

/// Ejecuta el motor dentro del bucle de mensajes JUCE de la app (`--engine` y `--headless`): crea el motor, lo bombea
/// con un temporizador y con `wakeMain`, y llama a `onFinished` cuando un cliente pide `engine.shutdown`. nullptr y
/// `error` relleno si no arranca. Destruir el runner hace stop(). @thread main @owner el llamante @blocking sí
class EngineRunner
{
public:
    virtual ~EngineRunner() = default;
    virtual std::uint16_t port() const noexcept = 0;
};

std::unique_ptr<EngineRunner> startEngineRunner(EngineOptions options, std::function<void()> onFinished,
                                                std::string& error);
} // namespace backlinedsp
