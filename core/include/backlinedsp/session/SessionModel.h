#pragma once

// Modelo en memoria de una sesión `.backline` v1 (ADR-0004 §3-§6). Datos puros: lo lee y escribe sólo el motor, en main
// (ADR-0003). El JSON lo producen y consumen las funciones de SessionIo.h.

#include "backlinedsp/Ids.h"
#include "backlinedsp/control/ControlMap.h"
#include "backlinedsp/graph/Rack.h"
#include "backlinedsp/params/ParamTypes.h"
#include "backlinedsp/plugins/PluginTypes.h"
#include "backlinedsp/snapshots/Snapshot.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp
{
/// Versión de esquema que escribe este build (ADR-0004 §2).
inline constexpr int kSessionSchemaVersion = 1;

/// Valor de la clave raíz `format` que se ESCRIBE siempre (WS-230 b: antes `workstage.session`).
inline constexpr std::string_view kSessionFormat = "backlinedsp.session";
/// Valor antiguo de `format`: se LEE como importación (el motor avisa y «Guardar» escribe un `.backline` nuevo).
inline constexpr std::string_view kLegacySessionFormat = "workstage.session";
/// Extensión de un archivo de sesión (WS-230 b) y la antigua, que sólo se importa.
inline constexpr std::string_view kSessionExtension = ".backline";
inline constexpr std::string_view kLegacySessionExtension = ".wstage";
/// ¿Es un valor de `format` que esta versión sabe leer (el actual o el antiguo)? Pura.
[[nodiscard]] constexpr bool isReadableSessionFormat(std::string_view format) noexcept
{
    return format == kSessionFormat || format == kLegacySessionFormat;
}

/// Claves desconocidas de un objeto JSON, guardadas como texto JSON (un objeto) y reescritas tal cual al guardar
/// (ADR-0004 §2). Vacío = ninguna. @thread any @owner valor @blocking no
using UnknownKeys = std::string;

/// `savedWith`: qué app guardó la sesión. @thread any @owner valor @blocking no
struct SavedWith
{
    std::string app;
    std::string version;
    std::string os;
};

/// `audio`: preferencia de dispositivo; si no existe en esta máquina se usa el de la máquina y se avisa.
/// @thread any @owner valor @blocking no
struct AudioPreference
{
    double sampleRate = 48000.0;
    int bufferSize = 64;
    std::string deviceType; ///< `deviceHint.type` (backend)
    std::string deviceName; ///< `deviceHint.name`
    // --- WS-056 (enmienda de ADR-0004 trasladada de WS-022): WASAPI y DirectSound separan entrada y salida ---
    std::string inputDevice;  ///< `deviceHint.input`; vacío = deducirlo de `name` (sesiones anteriores)
    std::string outputDevice; ///< `deviceHint.output`; vacío = deducirlo de `name`
    // --- fin WS-056 ---
    // --- WS-195 (ADR-0004, enmienda propuesta): claves de una versión posterior; sólo en main, nunca en el audio ---
    UnknownKeys unknown;           ///< WS-195: claves desconocidas de `audio`
    UnknownKeys deviceHintUnknown; ///< WS-195: claves desconocidas de `audio.deviceHint`
    // --- fin WS-195 ---
};

/// Extremo de una conexión de `routing` (ADR-0006 anexo E). En JSON: "in", "pre", "trim" (del propio canal), "chN.in"
/// (entrada de otro canal), "plN" y "ndN". @thread any @owner valor @blocking rt
enum class EndpointKind : std::uint8_t
{
    In,      ///< entrada del propio canal
    Pre,     ///< pre del propio canal
    Trim,    ///< trim del propio canal
    OtherIn, ///< entrada de otro canal; `number` = ChannelId::value
    Plugin,  ///< `number` = PluginId::value
    Node     ///< nodo Host del canal; `number` = número "nd" (nodeNumber())
};

/// Extremo de conexión. @thread any @owner valor @blocking rt
struct Endpoint
{
    EndpointKind kind = EndpointKind::In;
    std::uint32_t number = 0; ///< 0 para In, Pre y Trim

    friend constexpr bool operator==(const Endpoint&, const Endpoint&) noexcept = default;
};

/// Conexión de `routing`: de la salida de `from` al puerto `port` de `to`. @thread any @owner valor @blocking rt
struct ConnectionModel
{
    Endpoint from;
    Endpoint to;
    InputPort port = InputPort::Main;

    friend constexpr bool operator==(const ConnectionModel&, const ConnectionModel&) noexcept = default;
};

/// Envío de un canal (`sends[]`): del pre o del trim a la entrada de un bus o a la key de un plugin. Espeja SendStrip.
/// @thread any @owner valor @blocking rt
struct SendModel
{
    NodeId id;            ///< espacio Host; en JSON "nd7"
    ChannelId toBus;      ///< destino bus (excluyente con toSidechain); en JSON "ch4"
    PluginId toSidechain; ///< destino key de un plugin (excluyente con toBus); en JSON "pl9:sidechain"
    bool pre = false;     ///< true: sale del pre (antes del trim)
    float gainDb = 0.0f;
    bool mute = false;
    /// WS-164 (ADR-0013 dec. 6, D2): toma intermedia del PROPIO canal: su entrada (`In`), un plugin de su cadena
    /// (`Plugin`) o uno de sus nodos Sum (`Node`); en JSON "in", "pl3", "nd5". Sin valor = toma clásica: el pre si
    /// `pre` (la toma «tras la cadena») y el trim si no. Con toma intermedia, `pre == false` = sigue el fader, el mute
    /// y el solo del canal (lo publica main, effectiveSendControl) y `pre == true` = independiente del canal. `Pre` y
    /// `Trim` aquí equivalen a la toma clásica (la sesión los normaliza al leer).
    std::optional<Endpoint> from;

    friend constexpr bool operator==(const SendModel&, const SendModel&) noexcept = default;
};

/// Tipo de un nodo propio del canal. @thread any @owner valor @blocking rt
enum class HostNodeKind : std::uint8_t
{
    Sum,
    Send
};

/// Nodo Host del canal (`nodes[]`). @thread any @owner valor @blocking rt
struct HostNodeModel
{
    NodeId id; ///< espacio Host; en JSON "nd5"
    HostNodeKind kind = HostNodeKind::Sum;

    friend constexpr bool operator==(const HostNodeModel&, const HostNodeModel&) noexcept = default;
};

/// WS-164 (ADR-0013 dec. 7): papel de un bus, guardado en la sesión. No cambia el grafo ni el audio: dice a la
/// interfaz dónde ofrecerlo («Va a» ofrece los grupos; las filas de envío, los buses de efecto).
/// @thread any @owner valor @blocking rt
enum class BusRole : std::uint8_t
{
    Fx,   ///< bus de efecto (por defecto, y todo bus que ya existía); en JSON se omite
    Group ///< grupo (subgrupo de mesa); en JSON "busRole": "group"
};

/// WS-195: lo que esta versión no entiende del ruteo de un canal. Sólo lo leen y escriben SessionIo y las órdenes que
/// sustituyen una clave (send.set {from}); no se publica ni llega al grafo. @thread main @owner ChannelModel @blocking
/// no
struct ForeignRouting
{
    /// Claves desconocidas (y textos desconocidos, como un `from`) de cada elemento conocido, por identidad: "nd7"
    /// (envío o nodo) o "from>to" / "from>to#sidechain" (conexión). Se escriben mientras el elemento exista.
    std::map<std::string, UnknownKeys, std::less<>> keys;
    std::vector<std::string> sends;   ///< envíos enteros desconocidos (JSON tal cual), en su orden
    std::vector<std::string> nodes;   ///< nodos enteros desconocidos
    std::vector<std::string> routing; ///< conexiones enteras desconocidas
    /// Niveles de cue de los envíos y nodos desconocidos: "sn3" -> objeto JSON {"nd9": {...}}.
    std::map<std::string, std::string, std::less<>> cueLevels;
    /// Huella de la topología conocida al cargar (cadena, nodos, conexiones, id y destino de los envíos); vacía si no
    /// hay elementos desconocidos. Lo desconocido se escribe sólo si la huella sigue igual (D2).
    std::string topology;

    friend bool operator==(const ForeignRouting&, const ForeignRouting&) = default;
};

/// Un canal (`channels[]`). Los campos de routing libre (`kind` bus, `sends`, `nodes`, `routing`) son aditivos: con sus
/// valores por defecto el canal se escribe igual que en WS-015 (ADR-0004 enmienda 2026-10-28).
/// @thread main @owner SessionModel @blocking no
struct ChannelModel
{
    ChannelId id;
    std::string name;
    std::string color; ///< "#RRGGBB"
    std::vector<int> in;
    std::vector<int> out;
    float gainDb = 0.0f;
    bool mute = false;
    std::vector<PluginId> chain;
    UnknownKeys unknown;
    // Routing libre (WS-024). Van al final para no romper la inicialización posicional de los campos de WS-015.
    ChannelKind kind = ChannelKind::Input;
    int busWidth = 2; ///< sólo Bus (1 o 2); un bus no tiene `in`
    std::vector<SendModel> sends;
    std::vector<HostNodeModel> nodes;
    std::vector<ConnectionModel> routing; ///< vacío = forma lineal
    // --- WS-164 (ADR-0013 dec. 6 y 7): al final, igual que los de WS-024 ---
    /// Salida a bus: además de `out`, la salida del canal (tras el fader) entra en este canal Bus, como un subgrupo de
    /// mesa. Sin nivel propio y el pánico no la calla. Inválido = ninguno; en JSON "outBus": "ch5", omitido si no hay.
    ChannelId outBus;
    BusRole busRole = BusRole::Fx; ///< sólo Bus; en JSON sólo se escribe "group"
    // --- fin WS-164 ---
    // --- WS-211 (ADR-0017): al final, después de lo de WS-164 ---
    /// Ganancia de entrada del canal en dB (−24..+12, sin suelo): antes del primer plugin. En JSON "inputGainDb", sólo
    /// si no vale 0 (una sesión sin ella se reescribe byte a byte). No va en los snapshots (P1 de WS-211).
    float inputGainDb = 0.0f;
    // --- fin WS-211 ---
    ForeignRouting foreign; ///< WS-195: ruteo desconocido del canal (sólo main; no llega al grafo ni al audio)
    // WS-215: la ganancia de salida de la cadena se retiró. Un "chainOutGainDb" guardado por la beta.17 o la beta.18 no
    // se aplica: al cargar se avisa una vez por sesión y la clave se descarta, así que no se vuelve a escribir al
    // guardar.

    friend bool operator==(const ChannelModel&, const ChannelModel&) = default;
};

/// Parámetro proyectado en claro para diff, sustitución y recall selectivo; el blob manda (ADR-0004 §5).
/// @thread any @owner valor @blocking no
struct ParamProjection
{
    ParamId id;
    std::string name;
    float value = 0.0f; ///< normalizado 0..1
    std::string text;
    // Metadatos del plugin (WS-025 b): sólo en ejecución, no van en la sesión. Los rellena quien proyecta los
    // parámetros de una instancia real (projectParameters); los valores por defecto son los de un parámetro genérico.
    std::string unit;          ///< "dB", "Hz"…; vacío = sin unidad
    float defaultValue = 0.0f; ///< normalizado 0..1
    int numSteps = 0;          ///< 0 = continuo
    ParamFlags flags = ParamFlags::Automatable;
};

/// Un plugin (`plugins[]`). @thread main @owner SessionModel @blocking no
struct PluginModel
{
    PluginId id;
    std::string label;
    bool bypass = false;
    PluginRef ref;
    std::optional<PluginState> state;    ///< sin valor si faltaba o si su sha256 no cuadraba
    std::vector<ParamProjection> params; ///< se regenera al guardar
    bool missing = false;                ///< runtime: sin binario en esta máquina; conserva blob y params al guardar
    UnknownKeys unknown;
    std::optional<int>
        sidechainChannels;  ///< WS-024: ancho del bus de sidechain si se conoce (0 = sin bus); sin valor = no se sabe
    UnknownKeys refUnknown; ///< WS-195: claves desconocidas de `ref`; plugin.replace las vacía
};

/// `nextId`: siguiente número libre por tipo; los ids no se reutilizan (ADR-0004 §3). @thread main @owner valor
/// @blocking rt
struct NextIds
{
    std::uint32_t ch = 1;
    std::uint32_t pl = 1;
    std::uint32_t sn = 1;
    std::uint32_t nd = 1; ///< nodos Host (envíos y nodos de canal); se omite en JSON mientras valga 1
};

/// `listen` (WS-252 b, enmienda de ADR-0004): bus de escucha por el que suenan los solos. Salidas físicas desde 1
/// (una, mono, o un par), punto de la toma ("pfl" antes del fader, "afl" después) y nivel en dB. Sin salidas = sin
/// escucha designada: entonces la sesión no escribe la clave `listen` y se reescribe igual que antes de WS-252.
/// @thread main @owner valor @blocking no
struct ListenModel
{
    std::vector<int> outputs; ///< vacío = sin escucha
    bool afl = false;         ///< false = PFL (por defecto, E2)
    float levelDb = -10.0f;   ///< nivel de la escucha; nace en -10 dB (protección de oídos)
    UnknownKeys unknown;      ///< WS-195: claves desconocidas de `listen`

    friend bool operator==(const ListenModel&, const ListenModel&) = default;
};

/// Sesión completa. Free guarda todos los canales y plugins aunque no procese los que pasan de sus límites (ADR-0004
/// §8). @thread main @owner el motor (una sesión abierta por proceso) @blocking no
struct SessionModel
{
    std::string id; ///< UUID
    std::string name;
    SavedWith savedWith;
    AudioPreference audio;
    std::vector<ChannelModel> channels;
    std::vector<PluginModel> plugins;
    std::vector<Snapshot> snapshots;
    std::optional<SnapshotId> activeSnapshot;
    ControlMap control;           ///< clave `control`: bindings MIDI, dispositivo y OSC (WS-018)
    float latencyBudgetMs = 0.0f; ///< WS-048: presupuesto de latencia por canal en ms; 0 = sin presupuesto
    ListenModel listen;           ///< WS-252 (b): clave `listen`; sin salidas no se escribe
    NextIds nextId;
    UnknownKeys unknown;
    UnknownKeys nextIdUnknown; ///< WS-195: claves desconocidas de `nextId`
};
} // namespace backlinedsp
