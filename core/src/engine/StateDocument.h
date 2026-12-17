#pragma once

// Documento de estado del protocolo (docs/protocol.md, sección 3) construido desde el modelo de sesión (WS-017).
// No es API pública: vive en core/src. nlohmann/json solo se ve aquí y en los .cpp del motor.

#include "backlinedsp/audio/AudioDevice.h" // WS-022
#include "backlinedsp/edition/EditionLimits.h"
#include "backlinedsp/protocol/ProtocolServer.h"
#include "backlinedsp/session/SessionModel.h"
#include "engine/Listen.h" // WS-252 (b)

#include <nlohmann/json.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace backlinedsp
{
struct AudioRuntime; // WS-056: engine/AudioHost.h

/// Gestos abiertos: (plugin, parámetro) -> clientId que arrastra el control. @thread main
using GestureMap = std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t>;

/// Estado de ejecución del control externo (WS-018) que no está en la sesión. @thread main
struct ControlRuntime
{
    bool learnArmed = false;
    bool midiOpen = false;
    bool oscOpen = false;
    std::uint16_t oscPort = 0;  ///< puerto UDP realmente enlazado; 0 = cerrado
    std::uint64_t dropped = 0;  ///< mensajes de control descartados por cola llena
    std::string lastError;      ///< vacío = sin error
    std::string lastErrorCause; ///< WS-334 (3a): `lastError` con forma (JSON de la causa); vacío = sin forma

    /// Último mensaje MIDI recibido (WS-062), ya coalescido por el motor. `ageMs` es la edad al publicarlo.
    struct LastMessage
    {
        std::string kind; ///< "programChange" | "controlChange" | "note"
        int channel = 1;
        int number = 0;
        int value = 0;
        std::uint64_t ageMs = 0;
    };
    std::optional<LastMessage> lastMessage;
};

/// Estado del escáner de plugins (WS-013) para `state.full.scanner`. @thread main
struct ScannerRuntime
{
    bool running = false;
    int filesDone = 0;
    int filesTotal = 0;
    std::string currentFile;    ///< vacío = ninguno
    nlohmann::json lastSummary; ///< null = aún no hubo escaneo; si no, {found, fromCache, failures, cancelled}
    /// WS-089: carpetas estándar que escanea el motor, `[{format, path}]`.
    nlohmann::json roots = nlohmann::json::array();
};

/// Escucha de red del motor (WS-037) para `state.full.network`. @thread main
struct NetworkRuntime
{
    bool lan = false;                   ///< el servidor escucha en 0.0.0.0
    std::uint16_t port = 0;             ///< puerto real (HTTP y WebSocket)
    std::vector<std::string> addresses; ///< IPv4 de la máquina, para mostrar la URL del remoto
};

/// WS-252 (b): lo que el audio aporta al estado de la escucha (`listen` y `solo.routing`); sin audio, la disponibilidad
/// sale sólo de la sesión (listenAvailability() sin dispositivo). @thread main
struct ListenRuntime
{
    ListenStatus status;                        ///< disponibilidad y motivo
    SoloRouting routing = SoloRouting::InPlace; ///< por dónde suenan los solos ahora
    std::vector<int> freeOutputs; ///< salidas del dispositivo que no usa ningún canal: las que se pueden ofrecer
};

/// WS-249 (a): una sesión reciente tal como se publica en `session.recent`. @thread main @owner valor
struct RecentView
{
    std::string path;    ///< UTF-8
    std::string name;    ///< nombre del archivo sin extensión
    bool exists = false; ///< el archivo está en el disco ahora («no se encuentra» si no)
    std::string usedAt;  ///< ISO 8601 UTC de la última vez que se abrió o guardó; vacío = sin fecha (no se publica)
};

/// WS-249 (a): la sesión viene de un autoguardado (`session.recovered`). @thread main @owner valor
struct RecoveredView
{
    std::int64_t atUnixMs = 0; ///< cuándo se escribió el autoguardado
    std::string originalPath;  ///< archivo guardado al que corresponde; vacío = la sesión nunca se guardó
};

struct StateInputs
{
    const SessionModel& session;
    EditionLimits limits;
    std::string sessionPath; ///< vacío si la sesión nunca se guardó
    bool dirty = false;
    bool readOnly = false;
    std::vector<ClientInfo> clients;
    GestureMap gestures;
    ControlRuntime control;
    ScannerRuntime scanner;
    bool showMode = false;  ///< modo SHOW del motor (WS-025): `engine.showLocked`
    NetworkRuntime network; ///< WS-037
    /// WS-022: descripción del dispositivo configurado (`engine.audio.device`); nullptr = ninguno (null). La rellenará
    /// WS-056 al abrir el dispositivo desde el motor.
    const AudioDeviceDescription* audioDevice = nullptr;
    std::vector<ChannelId>
        soloed; ///< WS-025 (b): canales en solo (estado de ejecución, no se guarda): `channels.<id>.solo`
    /// WS-219 (b2): canales con «Escuchar entrada» mantenida por algún cliente (estado de ejecución, no se guarda):
    /// `channels.<id>.listenInput`
    std::vector<ChannelId> listenInput;
    ListenRuntime listen; ///< WS-252 (b): `listen` y `solo.routing`
    /// WS-220 (a): plugins con «Escuchar sin plugin» mantenida por algún cliente (estado de ejecución, no se guarda):
    /// `plugins.<id>.listenBypass`, aparte de `bypass`
    std::vector<PluginId> listenBypass;
    /// WS-056: lo que aporta el audio real (engine.audio, latencias, editores); nullptr = procesador nulo.
    const AudioRuntime* audioRuntime = nullptr;
    // --- WS-050 (a) ---
    bool panic = false;                        ///< `engine.panic.on`
    std::optional<std::uint64_t> panicSinceMs; ///< `engine.panic.since`: reloj del motor (pong.clockMs); null si off
    // --- fin WS-050 (a) ---
    std::string sessionImportedFrom; ///< WS-230 (b): `session.importedFrom` (vacío = null): archivo antiguo importado
    // --- WS-198 ---
    std::string engineRole = "headless"; ///< `engine.role`: "engine" (de la aplicación) o "headless" (independiente)
    nlohmann::json uiLoss = nullptr;     ///< `engine.uiLoss`: null = nunca se perdió la interfaz; si no, un objeto
    // --- fin WS-198 ---
    /// WS-249 (a): `session.name` = nombre del archivo sin extensión; vacío = usar el de la sesión («Sin título»)
    std::string sessionName;
    std::vector<RecentView> recent;         ///< WS-249 (a): `session.recent`, la más reciente primero
    std::optional<RecoveredView> recovered; ///< WS-249 (a): `session.recovered`; nullopt = null
    /// WS-260 (e2): estado de los módulos (objeto id -> valor, la clave `modules`). nullptr o vacío = la clave no sale.
    const nlohmann::json* modules = nullptr;
};

// --- WS-107: partes del documento que crecen con los parámetros (las compara StatePublisher a nivel de modelo) ---
/// Qué construye buildStateDocument(). `Light` omite `plugins.<id>.params`, `plugins.<id>.paramOrder` y
/// `snapshots.<id>.plugins`: con plugins reales son casi todo el documento (Saturn 2 expone 949 parámetros).
/// @thread any @owner valor @blocking rt
enum class StateDetail : std::uint8_t
{
    Full,
    Light
};

/// Escribe `paramOrder` y `params` de `plugin` en el objeto `target`, igual que el documento completo.
/// @thread main @owner sin transferencia @blocking no (asigna)
void writePluginParams(nlohmann::json& target, const PluginModel& plugin, const GestureMap& gestures);

/// `gesture` de un parámetro: null o {source: "client", clientId}. @thread main @owner devuelve una copia
/// @blocking no (asigna)
nlohmann::json paramGestureJson(std::optional<std::uint32_t> clientId);

/// `flags` de un parámetro: lista de nombres. @thread any @owner devuelve una copia @blocking no (asigna)
nlohmann::json paramFlagsJson(ParamFlags flags);

/// `snapshots.<id>.plugins`: valores guardados por plugin (bypass y parámetros), igual que el documento completo.
/// @thread main @owner devuelve una copia @blocking no (asigna)
nlohmann::json snapshotPluginsJson(const Snapshot& snapshot);

/// Número del documento para un float: la forma decimal más corta que vuelve al mismo float; no finito = 0.
/// @thread any @owner devuelve una copia @blocking no
nlohmann::json stateFloat(float value);
// --- fin WS-107 ---

/// Construye el objeto `state` de `state.full`. Pura. WS-107: con `StateDetail::Light` sin la parte que crece con los
/// parámetros (ver StateDetail). @thread main @owner devuelve una copia @blocking no (CPU)
nlohmann::json buildStateDocument(const StateInputs& inputs, StateDetail detail = StateDetail::Full);
} // namespace backlinedsp
