#pragma once

// Modelo de vista de la pantalla Cadena/Grafo (WS-044, ADR-0006 §6 y anexo E). Datos puros, sin JUCE: la vista sólo lee
// un ChainState y manda comandos por IRackSource. buildChainState() lo proyecta desde el SessionModel (lo usa hoy el
// MockEngine; con el motor real, en la entrega (b), se construirá igual a partir del estado del protocolo).

#include "backlinedsp/Ids.h"
#include "backlinedsp/graph/Rack.h"
#include "backlinedsp/session/SessionModel.h"
#include "backlinedsp/ui/DesignTokens.h"

#include <cstdint>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
/// Qué dibuja un nodo del lienzo.
enum class ChainNodeKind : std::uint8_t
{
    Input,    ///< entrada del canal (en un bus: la suma de los envíos que recibe)
    External, ///< fuente de otro canal: la entrada `chN.in` que alimenta una key, o un envío que llega a este bus
    Plugin,
    Sum,  ///< unión de ramas (nodo Host «⊕»)
    Send, ///< envío del canal (SendStrip) o nodo Send propio
    Pre,  ///< punto de suma antes del trim (toma de los pre-fader); en el lienzo de la Consola, el fin de canal
    Trim, ///< ganancia y mute del canal: toma de los envíos post-fader
    Output
};

/// Un nodo con su sitio en el lienzo (columna = orden topológico; fila = orden estable dentro de la columna).
struct ChainNodeView
{
    NodeId id;
    ChainNodeKind kind = ChainNodeKind::Plugin;
    std::string label;
    PluginId plugin;     ///< sólo Plugin
    ChannelId owner;     ///< canal al que pertenece; en External, el canal de origen
    int column = 0;      ///< 0 = fuentes
    int row = 0;         ///< desde 0 dentro de la columna
    bool bypass = false; ///< sólo Plugin: el bypass GUARDADO (el que leen el menú y las acciones)
    /// WS-220 (b): sólo Plugin: algún cliente mantiene «Escuchar sin plugin»; la pintura usa `shownBypass()`
    bool listenBypass = false;
    [[nodiscard]] bool shownBypass() const noexcept
    {
        return bypass || listenBypass;
    }
    bool missing = false; ///< sólo Plugin: sin binario en esta máquina
    bool sidechainable =
        true; ///< sólo Plugin: false si se sabe que no tiene bus de sidechain (no se dibuja su puerto key)
    /// WS-204: se SABE que el plugin tiene entrada de sidechain (`sidechainChannels` > 0): sólo entonces lleva la celda
    /// «KEY» y «Key desde…». Con el valor desconocido (nunca cargó, falló, falta) el módulo se ve como antes y el
    /// puerto key (`sidechainable`) se comporta como antes.
    bool keyKnown = false;
    int latencySamples = 0;
    float latencyMs = 0.0f;     ///< latencia propia del nodo (estimada en el mock)
    float pathLatencyMs = 0.0f; ///< latencia acumulada a la salida del nodo por la ruta más larga (estimada en el mock)
    std::string badge;          ///< "SC <- ch1" (con la flecha) en el plugin que recibe una key
    std::string badgeShort;     ///< WS-308: la forma corta de `badge` de la Entrada y la Salida (sin «no disponible»);
                                ///< vacía si no hay
    /// WS-204: de dónde viene la key, uno por origen y en el mismo orden que `badge`: «3 Bombo» (posición del Rack y
    /// nombre), un plugin o «unión». Vacío si no hay key.
    std::vector<std::string> keyOrigins;
    int inputs = 0; ///< Sum (WS-203) y, en el lienzo de la Consola (WS-163 a), Plugin y Pre: cables que llegan por su
                    ///< puerto principal
    // --- WS-080: identidad del nodo (la Cadena v2 la pinta; el estado crudo del motor no la trae toda) ---
    std::string format; ///< sólo Plugin: "VST3", "CLAP", "AU"
    std::string vendor; ///< sólo Plugin: fabricante; vacío = no se sabe
    PluginFamily family =
        PluginFamily::Other;      ///< sólo Plugin: color del glifo (por el nombre; `enrichChainNodes` usa el catálogo)
    std::uint32_t accentArgb = 0; ///< Send y External: color del canal destino / origen; 0 = ninguno
    std::uint64_t thumbnailRevision = 0; ///< sólo Plugin: `plugins.<id>.thumbnail.revision`; 0 = no hay miniatura
    // --- fin WS-080 ---

    friend bool operator==(const ChainNodeView&, const ChainNodeView&) = default;
};

/// Un cable. `fixed` = lo añade siempre el motor (pre -> trim -> salida, toma de un envío): no se puede quitar.
struct ChainEdgeView
{
    NodeId from;
    NodeId to;
    InputPort port = InputPort::Main;
    bool fixed = false;
    float latencyMs = 0.0f;  ///< latencia acumulada a la salida del origen (la ruta que llega hasta aquí)
    float pdcDelayMs = 0.0f; ///< retardo que el PDC insertaría en este cable para alinear las ramas

    friend bool operator==(const ChainEdgeView&, const ChainEdgeView&) = default;
};

/// Un envío del canal tal como lo edita el panel lateral.
struct SendView
{
    NodeId id;
    ChannelId toBus;
    PluginId toPlugin;       ///< destino key: este plugin
    std::string destination; ///< "Bus FX" o "SC Comp (ch3)"
    bool pre = false;
    float gainDb = 0.0f;
    bool mute = false;

    friend bool operator==(const SendView&, const SendView&) = default;
};

/// Cadena o grafo de un canal.
struct ChainState
{
    bool valid = false; ///< false si el canal no existe
    ChannelId channel;
    int position = 0; ///< 1-based, como se numera en el Rack
    std::string name;
    std::uint32_t colourArgb = 0;
    bool isBus = false;
    ChannelShape shape = ChannelShape::Linear;
    std::string shapeReason; ///< "" si es lineal
    bool freeForm = false;   ///< el canal guarda routing explícito (se está editando en Cadena)
    bool canReturnToLinear = false;
    std::vector<ChainNodeView> nodes;
    std::vector<ChainEdgeView> edges;
    std::vector<SendView> sends;
    int columnCount = 0;
    int rowCount = 0;
    /// false con el motor real mientras no publique la latencia por ruta ni el retardo PDC por cable (WS-056): los
    /// campos `pathLatencyMs`, `latencyMs` de cada cable y `pdcDelayMs` valen 0 y la vista no los enseña.
    bool pathLatencyKnown = true;
    /// WS-060 (a): los números de latencia salen del informe `latency` del motor (y no de la estimación del mock): los
    /// textos dicen "(motor)" en lugar de "(estimada)".
    bool latencyFromEngine = false;
    float totalLatencyMs = 0.0f; ///< latencia a la salida del canal (estimada en el mock, sin PDC entre canales)
    float compensationMs = 0.0f; ///< WS-060 (a): parte de la anterior que añade el PDC para alinear con otros canales

    [[nodiscard]] const ChainNodeView* findNode(NodeId id) const noexcept
    {
        for (const auto& n : nodes)
            if (n.id == id)
                return &n;
        return nullptr;
    }
    [[nodiscard]] const SendView* findSend(NodeId id) const noexcept
    {
        for (const auto& s : sends)
            if (s.id == id)
                return &s;
        return nullptr;
    }

    friend bool operator==(const ChainState&, const ChainState&) = default;
};

/// Destino de un envío nuevo: un canal bus o la key (sidechain) de un plugin. Exactamente uno es válido.
struct SendTarget
{
    ChannelId bus;
    PluginId sidechain;

    [[nodiscard]] static SendTarget toBus(ChannelId id) noexcept
    {
        return {id, PluginId{}};
    }
    [[nodiscard]] static SendTarget toSidechain(PluginId id) noexcept
    {
        return {ChannelId{}, id};
    }
    friend bool operator==(const SendTarget&, const SendTarget&) = default;
};

// WS-317 · HILOS. Todo lo que de aquí llega a la biblioteca de textos (`i18n::tr`) es SÓLO DEL HILO DE LA INTERFAZ:
// `shapeReasonText`, `sidechainBadge`, `sidechainOrigins`, `sidechainTargetName` y `buildChainState` con
// `ChainText::Compose`. `channelPosition` y `buildChainState(..., ChainText::Skip)` son DE CUALQUIER HILO, sin i18n.

/// "ramas paralelas", "sidechain", "nodos propios", "no es una cadena"; vacío si es lineal. SÓLO INTERFAZ.
[[nodiscard]] std::string shapeReasonText(ChannelShape shape);

/// Posición 1-based del canal en la sesión (0 si no existe): el "N" de "chN" que ve el usuario. DE CUALQUIER HILO.
[[nodiscard]] int channelPosition(const SessionModel& session, ChannelId channel);

/// "SC <- ch1" (con flecha) si el plugin recibe una key de otro canal por un envío o por routing; vacío si no. SÓLO
/// INTERFAZ.
[[nodiscard]] std::string sidechainBadge(const SessionModel& session, PluginId plugin);

/// WS-204: los orígenes de la key de `plugin` (sin el «KEY ←»), de uno en uno: «3 Bombo», el nombre de un plugin o
/// «unión». Vacío si no recibe key. `sidechainBadge` los une. SÓLO INTERFAZ.
[[nodiscard]] std::vector<std::string> sidechainOrigins(const SessionModel& session, PluginId plugin);

/// "SC Comp (ch3)": cómo se nombra una key en un envío. SÓLO INTERFAZ.
[[nodiscard]] std::string sidechainTargetName(const SessionModel& session, PluginId plugin);

/// WS-317: si `buildChainState` compone los textos traducidos (etiquetas de nodo, motivo de la forma, destino de los
/// envíos, rótulos de key) o los deja vacíos para que los complete quien llame desde el hilo de la interfaz.
enum class ChainText : std::uint8_t
{
    Compose, ///< todos los textos (hilo de la interfaz)
    Skip     ///< sin i18n: la estructura, las posiciones y las latencias; los textos traducidos quedan vacíos
};

/// Proyecta un canal. Un canal lineal se dibuja con su routing implícito (toFreeForm). Pura. Con `ChainText::Skip` es
/// DE CUALQUIER HILO (no llama a la biblioteca de textos); con `Compose`, SÓLO INTERFAZ.
[[nodiscard]] ChainState buildChainState(const SessionModel& session, ChannelId channel,
                                         ChainText text = ChainText::Compose);
} // namespace backlinedsp::ui
