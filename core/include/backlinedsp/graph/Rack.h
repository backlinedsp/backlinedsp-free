#pragma once

// Descripción del grafo que se edita en main (nodos + conexiones) y su forma estructurada por canales (RackLayout), que
// alimenta la vista Rack (canales lineales) y la vista Cadena (canales con routing libre). Modelo y reglas: ADR-0006.

#include "backlinedsp/Ids.h"

#include <cstdint>
#include <vector>

namespace backlinedsp
{
/// Nodo del grafo de audio. Los 8 bits altos son su NodeSpace y los 24 bajos su número: los nodos derivados (plugin y
/// entrada, pre, trim y salida de canal) tienen el mismo id en cada describeRack() y una transición sólo funde lo que
/// cambió (ADR-0006 §2). Sólo vive en memoria; la sesión guarda los nodos Host como "nd<número>" (ADR-0006 §7).
/// @thread any @owner valor @blocking rt
using NodeId = EntityId<struct NodeTag>;

/// De dónde sale el número de un NodeId. @thread any @owner valor @blocking rt
enum class NodeSpace : std::uint8_t
{
    Invalid = 0,
    Host = 1,          ///< nodo creado por el usuario en la vista Cadena (Sum, Send): número persistente propio
    Plugin = 2,        ///< número = PluginId::value
    ChannelInput = 3,  ///< número = ChannelId::value: PhysicalInput (canal Input) o Sum (canal Bus)
    ChannelPre = 4,    ///< Sum antes del trim: une las ramas del canal y es la toma de los envíos pre-fader
    ChannelTrim = 5,   ///< ChannelTrim del canal: toma de los envíos post-fader
    ChannelOutput = 6, ///< PhysicalOutput del canal
    /// WS-252: toma (nodo Send) de un canal o bus en solo hacia el bus de escucha; número = ChannelId::value del canal
    /// de origen. Estado de ejecución del motor: nunca se guarda en la sesión.
    Listen = 7
};

/// Máscara del número dentro de un NodeId (24 bits: 16,7 millones de ids por espacio).
inline constexpr std::uint32_t kNodeNumberMask = 0x00FF'FFFFu;

/// WS-252: canal interno del bus de escucha (los solos por los auriculares del técnico). Lo crea el motor al describir
/// el grafo: no está en la sesión, no cuenta como canal y sus nodos derivados (entrada, pre, trim y salida) usan este
/// número, que no choca con el de ningún canal (los ids de la sesión crecen desde 1). El compilador lo trata aparte
/// (ADR-0006, enmienda de WS-252): nunca cambia la latencia, las líneas ni el pánico de la PA.
/// @thread any @owner valor @blocking rt
inline constexpr ChannelId kListenChannelId{kNodeNumberMask};

/// NodeId de `number` en `space`; los bits de `number` por encima de kNodeNumberMask se descartan.
/// @thread any @owner valor @blocking rt
[[nodiscard]] constexpr NodeId makeNodeId(NodeSpace space, std::uint32_t number) noexcept
{
    return NodeId{(static_cast<std::uint32_t>(space) << 24) | (number & kNodeNumberMask)};
}

/// Espacio de un NodeId (un valor fuera del enum indica un id mal formado). @thread any @owner valor @blocking rt
[[nodiscard]] constexpr NodeSpace nodeSpace(NodeId id) noexcept
{
    return static_cast<NodeSpace>(id.value >> 24);
}

/// Número de un NodeId dentro de su espacio. @thread any @owner valor @blocking rt
[[nodiscard]] constexpr std::uint32_t nodeNumber(NodeId id) noexcept
{
    return id.value & kNodeNumberMask;
}

/// Tipo de nodo. Los retardos de PDC no se describen: el compilador del grafo los inserta en las conexiones.
/// @thread any @owner valor @blocking rt
enum class NodeKind : std::uint8_t
{
    PhysicalInput,  ///< lee canales físicos del dispositivo; sin puertos de entrada
    PhysicalOutput, ///< suma en canales físicos del dispositivo; sin salida; destino de la alineación de salidas
    ChannelTrim,    ///< ganancia y mute del canal (ChannelControl), con rampa corta para evitar clics
    Plugin,         ///< procesa una PluginInstance; puertos Main y Sidechain; bypass = retardo igual a su latencia
    Sum,            ///< punto de suma explícito (entrada de bus, pre del canal, unión de paralelos); latencia 0
    Send            ///< ganancia y mute de un envío (SendControl), con rampa corta; latencia 0
};

/// Puerto de entrada de un nodo. Todo nodo con entrada tiene Main; Sidechain sólo existe en los Plugin cuyo plugin se
/// preparó con bus de sidechain (ADR-0006 §3). @thread any @owner valor @blocking rt
enum class InputPort : std::uint8_t
{
    Main,
    Sidechain
};

/// Nodo de una GraphDescription. @thread main @owner valor @blocking no
struct NodeDesc
{
    NodeId id;
    NodeKind kind = NodeKind::Plugin;
    std::uint32_t owner = 0;           ///< ChannelId::value (ChannelTrim) o PluginId::value (Plugin); si no, 0
    std::vector<int> physicalChannels; ///< PhysicalInput/PhysicalOutput: canales físicos desde 1
    int numChannels = 2;               ///< ancho de audio del nodo (1 o 2 en v1)
    ChannelId channel;                 ///< canal al que pertenece (latencia por canal, proyección); 0 = ninguno

    friend bool operator==(const NodeDesc&, const NodeDesc&) = default;
};

/// Conexión de todas las líneas de audio de la salida de `from` al puerto `toPort` de `to`. Una salida puede ir a
/// varios destinos sin copia y un puerto con varias conexiones las suma. Anchos distintos: 1 -> 2 duplica y 2 -> 1
/// promedia (L+R)/2 (ADR-0006 §3). @thread main @owner valor @blocking no
struct Connection
{
    NodeId from;
    NodeId to;
    InputPort toPort = InputPort::Main;

    friend constexpr bool operator==(const Connection&, const Connection&) noexcept = default;
};

/// Grafo dirigido acíclico a compilar. @thread main @owner valor @blocking no
struct GraphDescription
{
    std::vector<NodeDesc> nodes;
    std::vector<Connection> connections;

    friend bool operator==(const GraphDescription&, const GraphDescription&) = default;
};

/// Tipo de canal. Un bus no tiene entradas físicas: su entrada (un Sum) suma los envíos que recibe. Cuenta como canal
/// en EditionLimits. @thread any @owner valor @blocking rt
enum class ChannelKind : std::uint8_t
{
    Input,
    Bus
};

/// Envío de un canal: toma la señal del pre (pre-fader) o del trim (post-fader), le aplica su ganancia y la lleva a la
/// entrada de un canal Bus o al puerto Sidechain de un plugin. No quita la forma lineal a ninguno de los dos canales
/// (ADR-0006 §6). @thread main @owner valor @blocking no
struct SendStrip
{
    NodeId id;             ///< NodeSpace::Host, persistente
    ChannelId toBus;       ///< destino: canal Bus (excluyente con toSidechain)
    PluginId toSidechain;  ///< destino: puerto Sidechain de este plugin (excluyente con toBus)
    bool preFader = false; ///< true: toma del pre (antes del trim); false: toma del trim
    float gainDb = 0.0f;
    bool mute = false;
    /// WS-164 (ADR-0013 dec. 6): toma intermedia del propio canal (su entrada, un Plugin o un nodo Host). Inválido, o
    /// un nodo que describeRack() no describe en este canal (plugin inactivo o faltante en forma lineal): toma clásica,
    /// el pre si `preFader` y el trim si no. No cambia el audio: es otro origen para la conexión hacia el Send.
    NodeId tap;

    friend bool operator==(const SendStrip&, const SendStrip&) = default;
};

/// Un canal (proyección de la sesión con lo que necesita el audio). Dos formas (ADR-0006 §6):
///  - lineal (`routing` vacío): entrada -> chain[0] -> ... -> pre -> trim -> salida. Es lo que dibuja la vista Rack.
///  - libre (`routing` no vacío): `routing` une la entrada, los plugins de `chain`, los nodos de `nodes` y el pre del
///    canal, y puede tomar señal de nodos de otros canales (p. ej. una key). El Rack lo muestra como "grafo".
/// En las dos formas los envíos de `sends` salen del pre o del trim (o de su toma, WS-164), y pre -> trim -> salida los
/// añade describeRack(). @thread main @owner valor @blocking no
struct ChannelStrip
{
    ChannelId id;
    std::vector<int> inputs;  ///< entradas físicas desde 1 (ADR-0004); su número fija el ancho (1 o 2). Vacío en Bus
    std::vector<int> outputs; ///< salidas físicas desde 1
    std::vector<PluginId>
        chain; ///< lineal: orden de proceso. Libre: plugins del canal, en el orden del cupo de edición
    float gainDb = 0.0f;
    bool mute = false;
    bool active = true; ///< false: por encima de EditionLimits::channels; no procesa ni genera nodos
    ChannelKind kind = ChannelKind::Input;
    int busWidth = 2; ///< ancho de un canal Bus (1 o 2); se ignora en Input
    std::vector<SendStrip> sends;
    std::vector<NodeDesc> nodes;     ///< forma libre: nodos Host del canal (Sum, Send); vacío en forma lineal
    std::vector<Connection> routing; ///< forma libre: conexiones cuyo destino es un nodo del canal; vacío = lineal
    /// WS-164 (ADR-0013 dec. 6): salida a bus. Además de trim -> salida física, trim -> entrada de este canal Bus (si
    /// está activo). Sin nodo ni nivel propio: manda el fader del canal y el pánico no la calla. Inválido = ninguno.
    ChannelId outBus;
    // --- WS-211 (ADR-0017): al final, después de lo de WS-164 ---
    /// Ganancia de entrada del canal en dB (−24..+12): en la salida de su entrada, antes del primer plugin. Como
    /// `gainDb`, no la usa describeRack(): es un control de host (ChannelStageControl), no cambia el grafo.
    float inputGainDb = 0.0f;
    // --- fin WS-211 --- (WS-215 retiró la ganancia de salida de la cadena)

    friend bool operator==(const ChannelStrip&, const ChannelStrip&) = default;
};

/// Todos los canales, en orden de sesión. @thread main @owner valor @blocking no
struct RackLayout
{
    std::vector<ChannelStrip> channels;

    friend bool operator==(const RackLayout&, const RackLayout&) = default;
};

/// Ganancia y mute de un canal: control continuo, se cambia sin recompilar. @thread any @owner valor @blocking no
struct ChannelControl
{
    ChannelId channel;
    float gainDb = 0.0f;
    bool mute = false;
};

/// Bypass de host de un plugin: se cambia sin recompilar. @thread any @owner valor @blocking no
struct PluginControl
{
    PluginId plugin;
    bool bypass = false;
};

/// Ganancia y mute de un envío (nodo Send): control continuo, se cambia sin recompilar.
/// @thread any @owner valor @blocking no
struct SendControl
{
    NodeId send;
    float gainDb = 0.0f;
    bool mute = false;
    /// WS-164: `gainDb` es la suma del nivel del envío y del fader del canal (toma intermedia post-fader, la calcula
    /// main con effectiveSendControl). Al publicarse, su tope es el de dos controles en serie (2 × el de un control de
    /// host, como trim × envío en un envío clásico post) en vez del de un control. El fondo (silencio) es el mismo.
    bool followsChannel = false;
};

// --- WS-211 (ADR-0017) ---
/// Ganancia de entrada de un canal (el mando INPUT de un rack): control continuo, se cambia sin recompilar, con la
/// misma rampa que el fader. Suena en la salida de la entrada del canal (la ven la cadena, una key tomada de su
/// entrada, la toma `from: "in"` y el seco del pánico). Rango −24..+12 dB, sin suelo de silencio. No la guardan ni la
/// recuerdan los snapshots (P1 de WS-211). WS-215 retiró la ganancia de salida de la cadena (la hace el fader).
/// @thread any @owner valor @blocking no
struct ChannelStageControl
{
    ChannelId channel;
    float inputGainDb = 0.0f;
};
// --- fin WS-211 ---

/// Valores actuales de los controles de host (lo que captura un snapshot además de los parámetros).
/// @thread main @owner valor @blocking no
struct HostControls
{
    std::vector<ChannelControl> channels;
    std::vector<PluginControl> plugins;
    std::vector<SendControl> sends;
    /// WS-211: ganancia de entrada por canal (al final; un snapshot no la captura, P1).
    std::vector<ChannelStageControl> stages;
};

/// Expande el layout: por canal activo, sus nodos derivados (entrada, plugins, pre, trim y salida, con ids de
/// makeNodeId()), sus nodos Host y sus envíos, y las conexiones de su forma (ADR-0006 §2 y §6). Los canales que
/// comparten salida física se suman en ella y el PDC los alinea. Un plugin que está en `routing` pero no en `chain`
/// (inactivo por límite o faltante) se describe como Sum de paso con su mismo NodeId; las conexiones hacia o desde un
/// canal inactivo se omiten. WS-164: `outBus` añade trim -> entrada del bus (si el bus está activo; un `outBus` igual
/// al propio canal se describe tal cual para que hasCycle() lo vea) y cada envío sale de su `tap` si es un nodo
/// descrito del propio canal anterior a su pre (entrada, plugin, Sum de paso o nodo Host) o, si no, de su toma clásica.
/// Pura. Implementa WS-011. @thread any @owner devuelve una copia @blocking no
GraphDescription describeRack(const RackLayout& rack);

/// ¿La descripción del grafo tiene un ciclo? (algoritmo de Kahn; las conexiones con un extremo que no es un nodo de
/// `graph` no cuentan). WS-164: viene de core/src/engine/RoutingEditor.h para que la lectura de sesiones valide los
/// `outBus` y las tomas. Pura. @thread any @owner valor @blocking no
bool hasCycle(const GraphDescription& graph);

/// Forma de un canal para la vista Rack (ADR-0006 §6). Se evalúan las reglas en este orden y gana la primera que falla.
/// @thread any @owner valor @blocking rt
enum class ChannelShape : std::uint8_t
{
    Linear,           ///< routing vacío, o routing que es exactamente la cadena entrada -> plugins -> pre
    HostNodes,        ///< L1: el canal tiene nodos Host propios (Sum, o Send fuera de `sends`)
    SidechainRouting, ///< L2: algún plugin del canal recibe sidechain por `routing` (no por un SendStrip)
    Parallel,         ///< L3: algún nodo con varias conexiones de salida o algún puerto con varias de entrada
    NotAChain         ///< L4: el routing no recorre entrada -> cada plugin de `chain` una vez -> pre
};

/// Clasifica un canal para la vista Rack. Pura. Implementa WS-011. @thread any @owner valor @blocking no
ChannelShape classifyChannel(const ChannelStrip& strip);

/// Canal libre cuyo routing es una cadena (classifyChannel() == Linear) en forma lineal: `chain` en el orden del
/// routing, `routing` y `nodes` vacíos. Cualquier otro canal se devuelve igual. Pura. Implementa WS-011.
/// @thread any @owner devuelve una copia @blocking no
ChannelStrip toLinearForm(const ChannelStrip& strip);

/// Forma libre equivalente de un canal lineal (routing explícito entrada -> chain -> pre), para empezar a editarlo en
/// la vista Cadena; un canal ya libre se devuelve igual. toLinearForm(toFreeForm(s)) == s para todo canal lineal.
/// Pura. Implementa WS-011. @thread any @owner devuelve una copia @blocking no
ChannelStrip toFreeForm(const ChannelStrip& strip);
} // namespace backlinedsp
