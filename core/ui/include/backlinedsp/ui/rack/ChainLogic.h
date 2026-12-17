#pragma once

// Lógica pura de la vista Cadena (WS-044): geometría del lienzo (nodos, zonas táctiles, cables), pruebas de impacto, el
// borrador de conexión en dos toques, los menús del nodo y los textos. Sin JUCE: se prueba con Catch2.

#include "backlinedsp/plugins/PluginTypes.h"
#include "backlinedsp/session/SessionModel.h"
#include "backlinedsp/ui/Density.h"
#include "backlinedsp/ui/IconData.h"
#include "backlinedsp/ui/rack/ChainState.h"
#include "backlinedsp/ui/rack/RackState.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp::ui
{
struct IPoint
{
    int x = 0;
    int y = 0;
    friend bool operator==(const IPoint&, const IPoint&) = default;
};

struct IRect
{
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;

    [[nodiscard]] bool empty() const noexcept
    {
        return w <= 0 || h <= 0;
    }
    [[nodiscard]] bool contains(IPoint p) const noexcept
    {
        return !empty() && p.x >= x && p.x < x + w && p.y >= y && p.y < y + h;
    }
    [[nodiscard]] int right() const noexcept
    {
        return x + w;
    }
    [[nodiscard]] int bottom() const noexcept
    {
        return y + h;
    }
    friend bool operator==(const IRect&, const IRect&) = default;
};

// ---- Capacidades de un nodo -----------------------------------------------------------------------------------------

/// ¿Se puede arrancar un cable desde la salida de este tipo de nodo? (Pre, Trim, Send y Salida no.)
[[nodiscard]] bool hasConnectableOutput(ChainNodeKind kind) noexcept;
/// ¿Admite un cable en este puerto? Plugin: Main y, si tiene bus, Sidechain; Sum y Pre: Main.
[[nodiscard]] bool acceptsConnection(const ChainNodeView& node, InputPort port) noexcept;
/// ¿Tiene botón "..." con menú?
[[nodiscard]] bool hasNodeMenu(ChainNodeKind kind) noexcept;

// ---- Geometría
// ----------------------------------------------------------------------------------------------------------

/// Zonas de un nodo en coordenadas del lienzo. Las zonas táctiles de los puertos miden al menos un objetivo táctil de
/// la densidad (44 px Normal, 56 px Táctil) y no se solapan con las de los nodos vecinos.
struct ChainNodeBox
{
    NodeId id;
    ChainNodeKind kind = ChainNodeKind::Plugin;
    IRect rect;
    IRect menuButton; ///< vacío si el nodo no tiene menú
    IRect outZone;    ///< vacío si no admite arrancar un cable
    IRect inMainZone; ///< vacío si no admite entrada Main
    IRect inKeyZone;  ///< vacío si no tiene puerto key
    IRect keyCell;    ///< WS-204: celda «KEY» del módulo (plugin con key, zoom >= 100 %); vacía si no
    IRect patchCell;  ///< WS-163 (a): selector «Ent 2 ▾» de la Entrada de un canal (no bus, zoom >= 100 %); vacío si no
    IPoint outPoint;  ///< dónde nace un cable
    IPoint inMainPoint;
    IPoint inKeyPoint;
    int ctl = 0;       ///< WS-180 (d): objetivo táctil de la densidad (44 / 56 px), sin el zoom; 0 = deducirlo del alto
    bool tall = false; ///< WS-210: módulo alto con miniatura (sólo Plugin con `tallModules` y zoom >= 100 %)
    int unit = 0; ///< WS-210: objetivo táctil con el zoom aplicado; 0 = deducirlo del alto (`rect.h / 2`) como antes
    /// WS-214: zona de la línea de sólo lectura con la ganancia de entrada, en la banda de la Entrada; vacía sin
    /// ganancia ≠ 0 dB o en la vista general (zoom < 100 %). Al final del struct: no cambia ningún campo anterior.
    IRect gainCell;
    /// WS-214: selector de la salida del canal en el fin de canal («Va a: Sal 1-2 ▾»); vacío en la vista general (zoom
    /// < 100 %). Al final del struct: no cambia ningún campo anterior.
    IRect routeCell;
    /// WS-226: margen interior de los nodos con selector (`nodePad(ctl)`); 0 = geometría antigua. Al final del struct.
    int pad = 0;
    /// WS-228: celda de la cabecera del fin de canal (a la derecha del rótulo «SALIDA») que enseña la latencia del
    /// canal
    /// (`outputLatencyCaption`); vacía en los demás nodos y en la vista general. Al final del struct.
    IRect captionCell;
};

struct ChainGeometry
{
    std::vector<ChainNodeBox> boxes;
    int width = 0;
    int height = 0;
    double zoom = 1.0;

    [[nodiscard]] const ChainNodeBox* find(NodeId id) const noexcept
    {
        for (const auto& b : boxes)
            if (b.id == id)
                return &b;
        return nullptr;
    }
};

/// Niveles de zoom de los botones (no hay menos de 100 %: los objetivos táctiles no deben encogerse).
inline constexpr double kZoomLevels[] = {1.0, 1.25, 1.5};

/// Ancho de la caja de un nodo, a zoom 100 % (WS-163 a): 6 x ctl el módulo o bloque, 2 x ctl la unión ⊕ (un punto con
/// su zona de toque en medio y los puertos a los lados) y 5 x ctl el fin de canal. `ctl` = objetivo táctil de la
/// densidad.
[[nodiscard]] int nodeBoxWidth(ChainNodeKind kind, int ctl) noexcept;
/// Alto de la caja de un nodo a zoom 100 %: 2 x ctl, o `ctl` la unión ⊕. WS-210: con `tall` el módulo de un plugin mide
/// 4 x ctl (miniatura del editor debajo del nombre); los demás nodos no cambian.
[[nodiscard]] int nodeBoxHeight(ChainNodeKind kind, int ctl, bool tall = false) noexcept;
/// WS-226: margen interior de un nodo con selector (arriba bajo la banda, abajo y, junto a los carriles de los puertos,
/// a los lados): `(ctl - banda) / 2` = 7 px en Normal y 9 en Táctil (con eso banda + margen + selector + margen miden
/// justo 2 x ctl a 100 %: el nodo no crece). Sin zoom, como la banda del tipo.
[[nodiscard]] int nodePad(int ctl) noexcept;

/// La geometría ordena por columnas, cada una con el ancho de su nodo más ancho (WS-163 a: una unión o un fin de canal
/// no gastan 6 x ctl). WS-210: con `tallModules` y zoom >= 100 % los plugins miden 4 x ctl de alto y TODAS las filas
/// 4 x ctl (los demás nodos conservan 2 x ctl, o ctl la unión, centrados en su fila: los cables siguen rectos entre
/// centros). En la vista general (zoom < 100 %) `tallModules` se ignora. Apagado (por defecto) es idéntica a antes.
/// WS-214: con `inputGainLine` (la ganancia de entrada del canal no es 0 dB) la Entrada reserva en su banda la zona de
/// la línea «+6,0 dB»; ningún ancho ni sitio cambia, y apagado es idéntica a antes. Sólo a zoom >= 100 %.
[[nodiscard]] ChainGeometry computeChainGeometry(const ChainState& state, Density density, double zoom,
                                                 bool tallModules = false, bool inputGainLine = false);

/// Zoom mínimo de la "vista general" (WS-044 b): por debajo de 100 % los objetivos táctiles se encogen, así que ese
/// zoom sólo sirve para ver el grafo entero y tocar un nodo (que vuelve a 100 % centrado en él). Sin puertos ni menús.
inline constexpr double kMinOverviewZoom = 0.35;

/// "Ajustar a pantalla" (WS-044 b): el mayor zoom con el que el grafo cabe entero en `viewWidth` x `viewHeight`.
/// Primero prueba los niveles de `kZoomLevels` (de mayor a menor); si ni a 100 % cabe, busca un zoom de vista general
/// entre `kMinOverviewZoom` y 100 % (`overview` = true, `level` = 0). Si ni así cabe, devuelve el mínimo con
/// `fits` = false (hay que desplazarlo).
struct FitResult
{
    int level = 0;     ///< índice en `kZoomLevels`; 0 en la vista general
    double zoom = 1.0; ///< factor real aplicado
    bool overview = false;
    bool fits = true;
};
[[nodiscard]] FitResult fitZoom(const ChainState& state, Density density, int viewWidth, int viewHeight,
                                bool tallModules = false);

[[nodiscard]] IPoint edgeStart(const ChainGeometry& geometry, const ChainEdgeView& edge);
[[nodiscard]] IPoint edgeEnd(const ChainGeometry& geometry, const ChainEdgeView& edge);

struct Bezier
{
    IPoint p0, c1, c2, p3;
};
/// Cúbica de un cable: sale horizontal del origen y llega horizontal al destino.
[[nodiscard]] Bezier edgeCurve(IPoint start, IPoint end) noexcept;
[[nodiscard]] IPoint bezierAt(const Bezier& curve, double t) noexcept;
/// Distancia mínima del punto a la curva (muestreada en 32 tramos).
[[nodiscard]] double distanceToCurve(const Bezier& curve, IPoint p) noexcept;

enum class HitKind : std::uint8_t
{
    None,
    MenuButton,
    OutPort,
    InPortMain,
    InPortKey,
    KeyCell,   ///< WS-204: la celda «KEY» de un plugin que admite key: abre «Key desde…»
    PatchCell, ///< WS-163 (a): el selector «Ent 2 ▾» de la Entrada: abre las entradas del dispositivo
    Node,
    Edge,
    GainCell, ///< WS-214: la línea de ganancia de la Entrada
    RouteCell ///< WS-214: el selector de la salida del canal en el fin de canal (al final del enum)
};

struct Hit
{
    HitKind kind = HitKind::None;
    NodeId node;
    int edge = -1; ///< índice en ChainState::edges si kind == Edge
};

/// Qué hay bajo `p`: botón del menú, puertos, cuerpo del nodo o cable (a menos de `edgeTolerance` px), por ese orden.
[[nodiscard]] Hit hitTest(const ChainState& state, const ChainGeometry& geometry, IPoint p, int edgeTolerance);

// ---- Conexión en dos toques -----------------------------------------------------------------------------------------

struct ConnectRequest
{
    NodeId from;
    NodeId to;
    InputPort port = InputPort::Main;
};

/// Borrador de la conexión en dos toques: tocar una salida y luego una entrada. Cancelar con Esc o tocando vacío.
class ConnectDraft
{
public:
    enum class Outcome : std::uint8_t
    {
        Ignored,   ///< no había borrador (entrada sin salida previa)
        Started,   ///< ya hay una salida elegida
        Replaced,  ///< se cambió la salida elegida por otra
        Cancelled, ///< se tocó la misma salida: se anula
        Ready      ///< hay salida y entrada: `request` está relleno
    };

    Outcome tapOutput(NodeId node);
    Outcome tapInput(NodeId node, InputPort port, ConnectRequest& request);
    void cancel() noexcept
    {
        source_ = NodeId{};
    }
    [[nodiscard]] bool active() const noexcept
    {
        return source_.value != 0;
    }
    [[nodiscard]] NodeId source() const noexcept
    {
        return source_;
    }

private:
    NodeId source_;
};

/// ¿Es válido un cable de `from` a `to` por `port` según lo que se ve? No mira el motor: descarta lo evidente para
/// resaltar sólo los destinos posibles (mismo nodo, ya existe, ciclo, entrada que no admite).
[[nodiscard]] bool canConnect(const ChainState& state, NodeId from, NodeId to, InputPort port);

/// WS-180 (d): que hace un toque en la celda ON/BYP o en el ojo de un nodo Plugin. Sin conexion armada, la celda actua
/// (`Act`). Con una armada no actua y vale como el cuerpo del nodo antes de la parte d: `Connect` si el nodo admite
/// entrada principal y no es el origen; si no, `SelectNode` (cancela el borrador y selecciona).
enum class CellTap : std::uint8_t
{
    Act,
    Connect,
    SelectNode
};
[[nodiscard]] CellTap cellTapFor(const ChainState& state, bool drafting, NodeId source, NodeId node);

/// Extremo de routing de un nodo del lienzo (nullopt si no se puede conectar: envíos, trim, salida).
[[nodiscard]] std::optional<Endpoint> endpointOf(const ChainState& state, NodeId node);

/// Cable del lienzo expresado como extremos de routing (nullopt si alguno no existe en el routing).
struct EdgeEndpoints
{
    Endpoint from;
    Endpoint to;
    InputPort port = InputPort::Main;
};
[[nodiscard]] std::optional<EdgeEndpoints> endpointsOf(const ChainState& state, const ChainEdgeView& edge);

// ---- Menús
// ----------------------------------------------------------------------------------------------------------------

struct ChoiceEntry
{
    std::string id;
    std::string text;
    bool enabled = true;
    bool current = false; ///< WS-204: la opción vigente: la lista se desplaza para dejarla a la vista al abrir
    bool dimmed = false;  ///< bloqueado por el modo SHOW: se ve atenuado pero se puede tocar y explica el bloqueo
    bool separator = false;
    std::string reason; ///< WS-162: por qué no se puede elegir (bucle, Free sin cupo, SHOW); vacío si se puede

    friend bool operator==(const ChoiceEntry&, const ChoiceEntry&) = default;
};

/// Entradas del menú "..." de un nodo. Ids: "bypass", "parallel-with", "plugin-after", "remove-plugin", "remove-sum",
/// "remove-send" (WS-163 b: «send-pre» y «send-post» ya no existen: los envíos se crean en la columna «Salida y
/// envíos»). Con `showMode` el bypass sigue operativo y el resto se atenúa con
/// "(bloqueado)". WS-180 (d): `bypassAllowed` = false quita Bypass (plugin cargando, fallido, faltante o inactivo: la
/// celda ON/BYP esta apagada y el menu dice lo mismo).
[[nodiscard]] std::vector<ChoiceEntry> nodeMenuEntries(const ChainNodeView& node, bool showMode,
                                                       bool bypassAllowed = true);

// ---- Cadena con routing libre, fase 1 (WS-162)
// ------------------------------------------------------------------------ Funciones puras sobre el `RackState` (envíos
// con destino, nivel y mute de todos los canales). Sin motor ni JUCE: la vista de WS-163 sólo las pinta. El motor sigue
// validando (los bucles que sólo él ve, p. ej. por cables de key, responden `routing.cycle`).

/// ¿Cerraría un bucle un envío de `from` hacia el canal `destinationChannel` (el bus, o el dueño de la key)? Sí si es
/// el propio canal o si ya llega a `from` por envíos (A→B→A).
[[nodiscard]] bool sendWouldLoop(const RackState& rack, ChannelId from, ChannelId destinationChannel);

// ---- La key se elige en el plugin que la recibe (WS-204, ADR-0013 decisión 3)
// -----------------------------------------

/// Una opción de «Key desde…»: un canal que puede dar la key a un plugin.
struct KeySourceEntry
{
    ChannelId channel;    ///< canal de origen; sin valor en «—» y en la entrada del cable
    std::string text;     ///< «3 Bombo» (posición del Rack y nombre); «—» = sin key
    bool none = false;    ///< la entrada «—»: quita la key
    bool cable = false;   ///< la key llega por un cable de la Cadena: se cambia allí, no desde aquí
    bool current = false; ///< es el origen actual
    bool dimmed = false;  ///< no se puede elegir ahora (bucle, SHOW, cable)
    std::string reason;   ///< por qué está atenuada; vacío si se puede elegir

    friend bool operator==(const KeySourceEntry&, const KeySourceEntry&) = default;
};

inline constexpr const char* kKeyNoneId = "key:none";
/// Ids de las opciones: «key:none» para «—» y «key:<id del canal>».
[[nodiscard]] std::string keySourceEntryId(const KeySourceEntry& entry);
/// Motivo de las opciones cuando SHOW está activo.
[[nodiscard]] std::string keyShowReason();

/// Canales que pueden dar la key a `target`: primero «—» (sin key) y después todos menos el dueño del plugin, en el
/// orden del Rack y con «N Nombre». Marca el origen actual (el canal con un envío a la key); atenúa con el motivo los
/// que cerrarían un bucle y, con `showMode`, todos (la key es routing). Si el plugin recibe la key por un cable de la
/// Cadena (hay `scBadge` pero ningún envío), la primera entrada lo dice («Por un cable de la Cadena») y todo queda
/// atenuado: se cambia quitando el cable en la Cadena. Vacía si el plugin no existe o no admite key. Pura.
[[nodiscard]] std::vector<KeySourceEntry> keySourceEntries(const RackState& rack, PluginId target, bool showMode);

/// Las mismas opciones como entradas de menú (`ChoiceEntry`), con los ids de `keySourceEntryId`.
[[nodiscard]] std::vector<ChoiceEntry> keySourceChoices(const std::vector<KeySourceEntry>& entries);

/// Pone la key de `target` en `from` (canal sin valor = sin key): quita los envíos que ya la alimentan y, si hay
/// origen, crea uno pre-fader a 0 dB (la key nace abierta: es un envío pedido a propósito, ADR-0013 decisión 3).
/// Devuelve el primer resultado que no sea Ok; NoChange si ya estaba así. No toca nada si el origen cerraría un bucle o
/// con SHOW.
[[nodiscard]] CommandResult applyKeySource(IRackSource& source, PluginId target, ChannelId from);

/// Las dos órdenes que usa `applyKeySource`, para poder probar los fallos sin un motor.
struct KeySendOps
{
    std::function<CommandResult(ChannelId, SendTarget, bool pre, float gainDb, bool mute)> add;
    std::function<CommandResult(ChannelId, NodeId)> remove;
};
/// Como `applyKeySource` sobre el estado `rack` y con las órdenes `ops`. Quita primero los envíos que sobran y luego
/// crea el nuevo, así nunca hay dos a la misma key: si algo falla se devuelve lo quitado y el error.
[[nodiscard]] CommandResult applyKeySourceWith(const RackState& rack, const KeySendOps& ops, PluginId target,
                                               ChannelId from);

/// Rótulo de la celda «KEY»: «KEY» sin key; con key, «KEY ← 3 Bombo» (varios: «KEY ← 3 Bombo, 4 Caja», o «… +1»).
/// Si no cabe en `maxWidth` según `measure`, acorta el nombre del canal con «…» pero nunca su número ni el «KEY ←».
[[nodiscard]] std::string keyCellText(const std::vector<std::string>& origins, int maxWidth,
                                      const std::function<int(const std::string&)>& measure);

/// Nombre propuesto para un bus nuevo con ese plugin: «Reverb» si es de la familia reverb; si no, el nombre del plugin
/// («Bus» si no lo tiene). Si ya hay un canal con ese nombre añade « 2», « 3»…
[[nodiscard]] std::string proposedBusName(const RackState& rack, PluginFamily family, const std::string& pluginName);

// ---- El lienzo de la Consola (WS-163 a, ADR-0013 decisión 1)
// -------------------------------------------------------------------- La Cadena se lee como una tira de mesa puesta
// de lado: el lienzo enseña sólo lo de dentro del canal (Entrada -> plugins y ramas -> fin de canal). El fader, la
// salida y los envíos salen del lienzo (la columna «Salida y envíos» es la parte b).

/// Rótulo del fin de canal: «Fader ▸».
[[nodiscard]] std::string endOfChannelLabel();

/// Proyección del lienzo de la Consola. Pura, sin JUCE, sobre un `ChainState` ya construido (que sigue sirviendo a la
/// latencia, al informe y a los envíos): quita los nodos Fader (Trim), Salida y los envíos del canal, con sus cables
/// fijos; el nodo Pre pasa a ser el **fin de canal** («Fader ▸», con el puerto de salida del canal en `badge`); un
/// cable que llegaba directo al Fader llega al fin de canal. Cuenta en `inputs` los cables principales de cada plugin,
/// unión y fin de canal y recalcula columnas y filas. `sends`, la latencia y todo lo demás se conservan (lo que ya no
/// es un nodo sigue en `sends` para el panel). No toca la entrada de un bus ni los envíos que le llegan (parte c).
[[nodiscard]] ChainState consoleCanvas(const ChainState& full);

/// ¿Lleva el nodo un ⊕? Toda entrada principal a la que llegan dos o más cables (`inputs` >= 2), sea una unión, un
/// plugin o el fin de canal.
[[nodiscard]] bool hasJoin(const ChainNodeView& node) noexcept;
/// «2 ramas» y, si el PDC retrasa algún cable que llega, « · PDC +1,4 ms»; vacío si no hay ⊕.
[[nodiscard]] std::string joinCaption(const ChainState& state, const ChainNodeView& node);
/// Dónde va el rótulo del ⊕ de una unión o de un plugin: encima de la caja, sin entrar en ninguna otra (la fila de
/// arriba deja `rowGap` px). `height` es el alto del rótulo; vacío si el nodo no lleva ⊕, no hay sitio o es el fin de
/// canal (que lo dice dentro de su caja, en `nodeStatus`).
[[nodiscard]] IRect joinLabelRect(const ChainState& state, const ChainNodeBox& box, int height, bool overview) noexcept;

/// Un rótulo de cable candidato (WS-217, D4): su rectángulo ya colocado y su prioridad (mayor = más importante).
struct CableLabelCandidate
{
    IRect rect;
    int priority = 0;
};
/// Qué rótulos de cable se dibujan: por prioridad decreciente (a igual prioridad, el de menor índice) se queda cada
/// uno que no pisa ni a otro ya elegido ni a un `obstacles` (los rótulos «N ramas · PDC» de las uniones); el resto se
/// omite. Es la regla de las marcas del fader (lo importante primero, lo que choca se omite). Devuelve un `bool` por
/// candidato: `true` = se dibuja. Los rectángulos vacíos nunca se dibujan. Pura.
[[nodiscard]] std::vector<bool> chooseCableLabels(const std::vector<CableLabelCandidate>& candidates,
                                                  const std::vector<IRect>& obstacles);

/// Texto del selector de la Entrada («Ent 2»; con el puerto que el dispositivo no tiene, «Ent 3 · no disponible»).
[[nodiscard]] std::string inputSelectorText(const ChainNodeView& input);
/// WS-308 (X5): las formas del rótulo del selector de la Entrada, de la más completa a la más corta («Ent 3 · no
/// disponible», «Ent 3»); cada una sale de su clave, la celda elige la primera que cabe sin recortar ninguna.
[[nodiscard]] std::vector<std::string> inputSelectorForms(const ChainNodeView& input);

/// Motivo de lo atenuado por el modo SHOW en la Cadena (el mismo de la key y de «Va a»).
[[nodiscard]] std::string routingShowReason();

/// Las opciones del selector de Entrada de un canal, con ids «patch:<n>» (n desde 0, en el orden de `patchOptions`):
/// las del menú de Canales («Sin entrada», canales sueltos, pares). La vigente va con `current`; con `showMode` todas
/// atenuadas con `routingShowReason()`. Vacía si el canal es un bus, no existe o no hay dispositivo.
[[nodiscard]] std::vector<ChoiceEntry> inputPatchChoices(const RackState& rack, ChannelId channel, bool showMode);
/// Los canales físicos de una opción de `inputPatchChoices` (desde 1; vacío = «Sin entrada»); nullopt si el id no es
/// de una opción de ese canal.
[[nodiscard]] std::optional<std::vector<int>> inputPatchPorts(const RackState& rack, ChannelId channel,
                                                              const std::string& id);

/// Lo que cambia en un canal al cambiar su entrada: el ancho (1 = mono, 2 = estéreo; sin entradas, estéreo, como el
/// motor) y cuántos plugins tienen que reiniciarse por ello.
struct InputWidthChange
{
    bool widthChanges = false;
    int fromWidth = 0;
    int toWidth = 0;
    int plugins = 0;    ///< plugins del canal (los que se reinician)
    std::string notice; ///< «Los 2 plugins de Voz se reiniciarán»; vacío si no hay nada que avisar

    friend bool operator==(const InputWidthChange&, const InputWidthChange&) = default;
};
[[nodiscard]] InputWidthChange inputWidthChange(const RackState& rack, ChannelId channel,
                                                const std::vector<int>& ports);
/// «El plugin de Voz se reiniciará» / «Los 2 plugins de Voz se reiniciarán».
[[nodiscard]] std::string pluginsRestartNotice(int plugins, const std::string& channelName);

// ---- La columna «Salida y envíos» (WS-163 b, ADR-0013 decisión 1)
// ---------------------------------------------------------------------- A la derecha del lienzo, fija: «Va a», «Hasta
// la PA», el fader del canal, una fila de envío por cada bus y las keys que manda el canal. Todo lo que sigue es puro
// (sin JUCE): la vista sólo lo pinta y manda las órdenes de siempre por `IRackSource`.

/// Una fila de envío de la columna: un bus al que este canal puede mandar, tenga ya el envío o no. Sin envío la fila
/// está a −∞ y el envío no existe en el motor: se crea al soltar el fader de la fila, con el nivel en el que se suelta
/// (ADR-0013 decisión 2; nunca se crean envíos cerrados por adelantado: el PDC alinearía el bus con el canal más
/// lento).
struct SendRow
{
    ChannelId bus;
    int position = 0;      ///< posición del bus en el Rack, desde 1
    std::string busName;   ///< «5 Reverb» (posición y nombre, como en el Rack)
    ChannelId from;        ///< WS-163 (c): el canal que manda (el de la Cadena en la columna; cada fila en «Recibe de»)
    std::string fromName;  ///< WS-163 (c): «1 Voz» (posición y nombre del que manda)
    NodeId send;           ///< sin valor = el envío aún no existe (fila a −∞)
    float gainDb = kMinDb; ///< −60 (−∞) sin envío
    bool mute = false;     ///< sólo con envío
    bool pre = false;      ///< toma pre-fader; sin envío, post
    bool locked =
        false; ///< no se puede crear desde aquí (SHOW o cerraría un bucle); un envío que ya existe no se bloquea
    std::string lockedReason; ///< por qué, para decirlo sin pulsar y al tocar; vacío si no está bloqueada
    // --- WS-166 (b): la toma del envío (al final del struct) ---
    SendTap tap; ///< la toma PUBLICADA (`sends[].from`): se lee, no se deduce de `pre`; sin envío, la clásica
    std::string
        tapText; ///< «Final del canal», «Después de «EQ voz»»…; lo rellena quien tiene la cadena (`sendTapText`)
    // --- fin WS-166 (b) ---

    [[nodiscard]] bool exists() const noexcept
    {
        return send.value != 0;
    }
    friend bool operator==(const SendRow&, const SendRow&) = default;
};

/// Una fila por bus del Rack menos el propio canal, en el orden del Rack. WS-166 (a): los grupos (`busRole == Group`)
/// no salen (se eligen en «Va a») salvo que el canal ya les envíe: un envío que suena nunca se esconde. Con el envío,
/// su nivel, mute y toma; sin él, −∞. Una fila sin envío queda bloqueada con SHOW («Este envío aún no existe: créalo
/// fuera del SHOW») o si crearla cerraría un bucle (`sendWouldLoop`, con su motivo). Las que ya tienen envío nunca se
/// bloquean aquí: en SHOW su fader y su M siguen vivos (mezcla, no routing). Un canal que no existe no da filas.
[[nodiscard]] std::vector<SendRow> channelSendRows(const RackState& rack, ChannelId channel, bool showMode);

// ---- WS-166 (b): toma del envío (ADR-0013 decisión 6, D2 = «ahora»)
// ---------------------------------------------------------------------- El usuario decide de dónde sale cada envío:
// el final del canal (la toma de siempre), tras una unión, tras un plugin de la cadena o la entrada (señal seca). Se
// elige en el «⋯» de la fila de envío (`send.set {from}`, WS-165). La interfaz LEE la toma publicada (`SendLine::tap`).

/// Cómo se dice una toma: «Final del canal» (clásica tras el fader), «Final del canal, antes del fader» (clásica pre),
/// «Entrada (seca)», «Después de «EQ voz»» y «Después de ⊕ 2 ramas». Si el plugin o la unión ya no están, lo dice.
[[nodiscard]] std::string sendTapText(const ChainState& chain, const SendTap& tap);
/// Las tomas que ofrece el menú «Toma» de un envío del canal de `chain`, de la salida hacia la entrada: «Final del
/// canal» (id «tap:out»), cada unión y cada plugin (de la última columna a la primera: «tap:nd:<n>», «tap:pl:<n>») y
/// «Entrada (seca)» («tap:in»). `current` marca la vigente; un plugin que falta (no se puede tomar tras él) y todas con
/// SHOW (routing) van atenuadas con su motivo.
[[nodiscard]] std::vector<ChoiceEntry> sendTapEntries(const ChainState& chain, const SendTap& current, bool showMode);
/// La toma que nombra un id de `sendTapEntries`; nullopt si no es una.
[[nodiscard]] std::optional<SendTap> sendTapFromId(const std::string& id);
/// Aplica una opción de `sendTapEntries`: UNA orden `send.set {from}`. La vigente no manda nada (`NoChange`).
[[nodiscard]] CommandResult applySendTap(IRackSource& source, ChannelId channel, NodeId send, const std::string& id);
/// El nodo del lienzo del que sale cada envío del canal con toma intermedia (la Entrada, un plugin o una unión) y el
/// texto de sus destinos («→ Reverb», varios con « · »). La clásica no lleva marca (sale del fin de canal). Vacío si el
/// canal no tiene envíos con toma intermedia o el nodo no está en el lienzo.
struct TapMarkerSpec
{
    NodeId node;
    std::string text;
    friend bool operator==(const TapMarkerSpec&, const TapMarkerSpec&) = default;
};
[[nodiscard]] std::vector<TapMarkerSpec> tapMarkersFor(const RackState& rack, const ChainState& canvas);
/// Pone `tapText` en cada fila con envío con la cadena del canal que lo manda (`chainOf(from)`).
void fillSendTapTexts(std::vector<SendRow>& rows, const std::function<ChainState(ChannelId)>& chainOf);
/// Título del menú: «Toma del envío a 5 Reverb» (o «…de 1 Voz a 5 Reverb» desde el panel «Recibe de»).
[[nodiscard]] std::string sendTapMenuTitle(const SendRow& row, bool fromSide);
/// Con SHOW la toma no cambia: motivo (el del routing).
[[nodiscard]] std::string sendTapShowReason();

// ---- WS-166 (b): aviso previo de latencia al cambiar «Va a»
// ------------------------------------------------------------------- El PDC alinea las salidas que comparten canal
// físico (ADR-0006 §4): un canal que entra o sale de un grupo de salidas puede cambiar la latencia de todos los demás.

/// Un grupo de salidas cuya latencia cambia al aplicar la opción de «Va a».
struct OutputLatencyChange
{
    std::vector<int> ports; ///< canales físicos de salida (desde 1), seguidos y con el mismo cambio
    std::string name;       ///< «la salida 1-2»
    float beforeMs = 0.0f;
    float afterMs = 0.0f;
    friend bool operator==(const OutputLatencyChange&, const OutputLatencyChange&) = default;
};
/// Latencia propia de un canal (su ruta hasta la salida del canal, sin PDC entre canales); 0 si no se sabe.
using ChannelLatencyFn = std::function<float(ChannelId)>;
/// La latencia de cada canal tal como la dice la fuente (`chainState(canal).totalLatencyMs`); 0 si no la sabe (no se
/// inventa). Úsala sólo mientras `source` viva: guarda una referencia.
[[nodiscard]] ChannelLatencyFn channelLatencyFrom(const IRackSource& source);
/// Qué grupos de salidas cambian de latencia si `channel` aplica `entry`. La latencia de un canal es la suya más la de
/// cada grupo (bus) por el que sale; un grupo de salidas es el conjunto de canales unidos por salidas físicas
/// compartidas y su latencia es la mayor de sus canales. Sólo cuenta si en el grupo hay OTROS canales (los que se
/// retrasan o se adelantan) y el cambio es de al menos 0,05 ms. «+ Nuevo grupo…» no cambia salidas. Vacío si nada
/// cambia. Pura.
[[nodiscard]] std::vector<OutputLatencyChange> routeLatencyChanges(const RackState& rack, ChannelId channel,
                                                                   const RouteEntry& entry,
                                                                   const ChannelLatencyFn& latencyOf);
/// «La salida 1-2 pasará de 5,5 ms a 8,2 ms; la salida 3-4 pasará de …»: lo que se avisa antes de aplicar; vacío si no
/// hay cambios.
[[nodiscard]] std::string routeLatencyWarningText(const std::vector<OutputLatencyChange>& changes);
/// «¿Cambiar la salida de «Voz»?» y las dos opciones del aviso: «route-latency-keep» (No cambiar) y
/// «route-latency-apply» (Cambiar); el panel añade su «Cancelar», que tampoco cambia nada.
[[nodiscard]] std::string routeLatencyWarningTitle(const std::string& channelName);
[[nodiscard]] std::vector<ChoiceEntry> routeLatencyWarningEntries();

// ---- WS-166 (a): «Va a» con grupos (ADR-0013 decisiones 6 y 7)
// ---------------------------------------------------------- Un GRUPO es un bus que junta canales (Bombo + Caja ->
// «Batería»), como un subgrupo de mesa; un bus de efecto es el de la reverb. «Va a» ofrece las salidas físicas y,
// debajo, los grupos y «+ Nuevo grupo…». UNA función pura para las tres vistas (columna de la Cadena, pie de la tira
// del Rack y selector de Salida de Canales).

/// Las opciones de «Va a» del canal: las salidas físicas de `routeEntries` y, tras ellas, un `RouteEntry::Kind::Group`
/// por cada bus con `busRole == Group` («→ 6 Batería»; sin el propio canal y con el motivo, atenuados, los que
/// cerrarían un bucle: `sendWouldLoop`) y «+ Nuevo grupo…». Nunca se esconde el grupo por el que ya sale el canal
/// (aunque su papel sea de efecto). Con `showMode` todas atenuadas con el motivo del SHOW; «+ Nuevo grupo…» también sin
/// cupo de canales. Una opción física no figura como vigente si el canal sale sólo por un grupo. Vacío en lo mismo que
/// `routeEntries`.
[[nodiscard]] std::vector<RouteEntry> goesToEntries(const RackState& rack, ChannelId channel, bool showMode);
/// Aplica una opción de `goesToEntries` con UNA orden: salida física (`applyRoute`), grupo (`setChannelOutBus`) o grupo
/// nuevo (`addGroupFrom` con `newGroupName`). La opción vigente no manda nada (`NoChange`).
[[nodiscard]] CommandResult applyGoesTo(IRackSource& source, ChannelId channel, const RouteEntry& entry,
                                        const std::string& newGroupName = {});
/// «Grupo 1», «Grupo 2»…: el primero que ningún canal usa (empieza por los grupos que ya hay más uno).
[[nodiscard]] std::string proposedGroupName(const RackState& rack);
/// Motivo por el que `name` no vale para un grupo nuevo; vacío si vale (no vacío y sin repetir otro canal).
[[nodiscard]] std::string groupNameProblem(const RackState& rack, const std::string& name);
/// «Salen por aquí» de un grupo: cada canal que sale por él, con su nivel (su fader).
struct GroupMember
{
    ChannelId channel;
    std::string label; ///< «3 Bombo»
    float gainDb = 0.0f;
    friend bool operator==(const GroupMember&, const GroupMember&) = default;
};
[[nodiscard]] std::vector<GroupMember> groupMembers(const RackState& rack, ChannelId bus);
/// «Salen por aquí: 3 Bombo −3,0 dB · 4 Caja 0,0 dB»; vacío si nadie sale por ese bus.
[[nodiscard]] std::string groupMembersText(const RackState& rack, ChannelId bus);

/// «Hasta la PA» sumando la latencia de los grupos por los que sale el canal («Voz 5,5 ms + Batería 1,3 ms = 6,8 ms»,
/// WS-156 §1.6). `text` es la línea de siempre con el total; `detail` el desglose (vacío sin grupos).
struct LatencyHop
{
    std::string name; ///< «Batería»
    float ms = 0.0f;
};
struct PaLatency
{
    std::string text;
    std::string detail;
    friend bool operator==(const PaLatency&, const PaLatency&) = default;
};
[[nodiscard]] PaLatency paLatencyWithGroups(const ChainState& state, const std::vector<LatencyHop>& groups);

/// WS-163 (c): lo que enseña la Cadena de un bus en «RECIBE DE». `channels` cuenta los canales que YA le mandan un
/// envío (no los que podrían); `title` es «RECIBE DE · 3 canales» (singular con uno, «RECIBE DE · ningún canal» sin
/// ninguno); `summary` es «1 Voz −12 · 2 Bajo −15 · +1» (los dos primeros en orden de canal y «+N» por el resto;
/// «Toca para enviarle un canal» si nadie le manda).
struct BusReceives
{
    int channels = 0;
    std::string title;
    std::string summary;
    friend bool operator==(const BusReceives&, const BusReceives&) = default;
};
[[nodiscard]] BusReceives busReceives(const RackState& rack, ChannelId bus);

/// WS-163 (c): las filas del panel «Recibe de» de `bus`: la MISMA fila que la columna de cada canal (`channelSendRows`
/// de ese canal, la del bus `bus`), una por canal que no es el propio bus y en orden de canal; `from` y `fromName`
/// dicen quién manda. Sin envío, −∞ y el envío se crea al soltar su fader. Vacío si `bus` no existe o no es un bus.
[[nodiscard]] std::vector<SendRow> busReceiveRows(const RackState& rack, ChannelId bus, bool showMode);

/// WS-163 (c): ajusta lo que el lienzo dice de la Entrada de un bus: «RECIBE DE · N canales» y el resumen. No hace nada
/// en un canal normal.
void applyBusReceives(ChainState& state, const BusReceives& receives);

/// WS-163 (c): la petición de «+ Bus de efecto» desde `from` con el plugin elegido: nombre por familia
/// (`proposedBusName`), estéreo y SIN envío (`createSend` = false, ADR-0013 decisión 2): el bus y su plugin nacen en
/// una orden; su fila en la columna de `from` está a −∞ como cualquier fila sin envío y el envío se crea al soltar su
/// fader. La salida del bus es la de `from`.
[[nodiscard]] BusWithPluginRequest effectBusRequest(const RackState& rack, ChannelId from,
                                                    const PluginDescription& plugin);
/// «+ Bus de efecto».
[[nodiscard]] std::string effectBusButtonText();
/// «Con SHOW no se crean buses: el routing está bloqueado».
[[nodiscard]] std::string effectBusShowReason();
/// Una vez creado: «Bus «Reverb» creado: sube su fila para enviarle».
[[nodiscard]] std::string effectBusCreatedText(const std::string& busName);

/// Una key que manda este canal (un envío suyo a la entrada key de un plugin de otro canal).
struct KeyRow
{
    NodeId send;
    PluginId plugin;
    std::string text; ///< «KEY → Comp bajo · 2 Bajo DI»

    friend bool operator==(const KeyRow&, const KeyRow&) = default;
};
/// Las keys que manda `channel`, en el orden de sus envíos. Un envío cuyo plugin ya no existe se cuenta igual con «?».
[[nodiscard]] std::vector<KeyRow> channelKeyRows(const RackState& rack, ChannelId channel);

/// Textos de la columna. «Este envío aún no existe: créalo fuera del SHOW».
[[nodiscard]] std::string sendMissingShowReason();
/// «Sube el fader para crear el envío» (M o Post/Pre en una fila que aún no tiene envío).
[[nodiscard]] std::string sendNeedsFaderNotice();
/// «Hasta la PA 2,7 ms (motor)»; sin dato, «Hasta la PA: sin dato del motor».
[[nodiscard]] std::string paLatencyText(const ChainState& state);
/// «Va a: Sal 1-2» (el puerto de salida del canal, que lleva el fin de canal en `badge`); vacío en `badge` = «Va a: —».
[[nodiscard]] std::string routeCellText(const ChainState& state);

/// Qué nivel escribe el usuario en el campo del valor del fader: «−12», «-12,5», «−12 dB», «0», «+3», «-inf» o «−∞»
/// (= −60, el fondo del fader). nullopt si no es un número o queda fuera de −60…+6 dB.
[[nodiscard]] std::optional<float> parseLevelText(const std::string& text);
/// «Escribe un nivel entre −60 y +6 dB (o −∞)».
[[nodiscard]] std::string levelEntryHelpText();

/// Reparto del ancho de la Cadena entre el lienzo, la columna fija «Salida y envíos» y el panel lateral de la
/// selección (los dos con 300 px en Normal y 360 en Táctil, más el hueco `gap`). Si con el panel abierto el lienzo
/// quedara por debajo de dos columnas de nodo, el panel **tapa la columna** mientras está abierto (ADR-0013,
/// consecuencias): el lienzo conserva `total - columna` y el panel ocupa el sitio de la columna. Con la suma exacta:
/// `canvas + column + (coversColumn ? 0 : panel) == total` (si cabe; con un `total` diminuto el lienzo se queda en 0).
struct ChainWidthSplit
{
    int canvas = 0;
    int column = 0;            ///< ancho de la columna (con su hueco), también cuando la tapa el panel
    int panel = 0;             ///< ancho del panel de selección (con su hueco); 0 si no hay panel
    bool coversColumn = false; ///< el panel está sobre la columna, no a su lado
    [[nodiscard]] bool columnVisible() const noexcept
    {
        return !coversColumn;
    }
    friend bool operator==(const ChainWidthSplit&, const ChainWidthSplit&) = default;
};
[[nodiscard]] ChainWidthSplit splitChainWidth(int totalWidth, Density density, bool panelOpen);
/// Ancho mínimo del lienzo para que el panel lateral no tape la columna: dos columnas de nodo a 100 % (los márgenes y
/// el hueco entre columnas de `computeChainGeometry`).
[[nodiscard]] int minCanvasWidth(Density density) noexcept;
/// Ancho de la columna «Salida y envíos» (y del panel de selección): 300 px en Normal, 360 en Táctil.
[[nodiscard]] int chainSideWidth(Density density) noexcept;

// ---- Textos
// -----------------------------------------------------------------------------------------------------------------

/// WS-142: "2 · Bajo DI" (posición del Rack + nombre, como la pestaña del panel de plugin); sin «Canal»/«Bus», id de
/// sesión ni motivo del grafo.
[[nodiscard]] std::string chainTitle(const ChainState& state);
/// "ch3 · Bajo DI · grafo: ramas paralelas" (id de sesión de WS-044 b): sólo para el informe de diagnóstico.
[[nodiscard]] std::string chainDiagnosticTitle(const ChainState& state);
/// "Cadena en forma de grafo: ramas paralelas" (vacío si es lineal): va al inspector y a la descripción accesible.
[[nodiscard]] std::string chainShapeNote(const ChainState& state);
/// "+0.0 dB".
[[nodiscard]] std::string gainText(float db);
/// "1.3 ms (estimada)".
[[nodiscard]] std::string latencyEstimateText(float ms);
/// "1.3 ms (motor)": valor que informa el motor, no una estimación.
[[nodiscard]] std::string latencyReportedText(float ms);
/// "x.x ms (motor)" si `state.latencyFromEngine`, "x.x ms (estimada)" si no (WS-060 a).
[[nodiscard]] std::string latencyTextFor(const ChainState& state, float ms);
/// WS-228: la cifra de la latencia del canal que enseña la cabecera del nodo de salida: la MISMA fuente que el rótulo
/// «Latencia del canal» de la esquina (`routeLatencyText` sin nodo elegido), sin el sufijo «(estimada)» / «(motor)»:
/// «2,7 ms», «0,0 ms» con latencia cero (idéntico al rótulo de la esquina); vacía si el motor no da el dato (nunca un
/// número inventado).
[[nodiscard]] std::string outputLatencyCaption(const ChainState& state);
/// WS-228: el calificativo que el rótulo de la esquina pone tras esa cifra: «(estimada)» o «(motor)»; vacío sin dato.
[[nodiscard]] std::string outputLatencyQualifier(const ChainState& state);
/// Latencia de la ruta que llega al nodo seleccionado, o la del canal si no hay selección. Si el motor no publica la
/// latencia por ruta (`pathLatencyKnown == false`) sólo da lo que sí informa y dice "sin dato del motor" en lo demás.
[[nodiscard]] std::string routeLatencyText(const ChainState& state, NodeId selected);
/// WS-308 (X5): «rótulo: valor (aclaración)» con las piezas por separado, cada una de su clave, para que la vista pinte
/// el rótulo y la aclaración en la fuente de la interfaz y el valor en la monoespaciada sin buscar «: » ni « (» en un
/// texto ya traducido. Sin `label` es una frase llana (todo en `value`).
struct LabelValueText
{
    std::string label; ///< sin los dos puntos
    std::string colon; ///< el signo que separa rótulo y valor en el idioma («:»); el espacio lo pone el código
    std::string value;
    std::string note; ///< «(motor)», «(estimada)»…, con lo que le siga; vacía si no hay

    [[nodiscard]] bool hasLabel() const noexcept
    {
        return !label.empty();
    }
    /// La frase entera: «rótulo: valor aclaración» (o sólo `value` sin rótulo).
    [[nodiscard]] std::string text() const;
};
/// `routeLatencyText` por piezas (`routeLatencyText(...) == routeLatencyLine(...).text()`).
[[nodiscard]] LabelValueText routeLatencyLine(const ChainState& state, NodeId selected);
/// "pre-fader" o "post-fader".
[[nodiscard]] std::string tapText(bool pre);
/// Nombre de tipo de nodo para la segunda línea: "ENTRADA", "PLUGIN", "UNION", "ENVIO", "PRE", "FADER", "SALIDA".
[[nodiscard]] std::string kindText(ChainNodeKind kind);

/// WS-301: une dos trozos de texto con la plantilla `app.chain.join` («{a} · {b}» en es). Es la única forma de pegar
/// textos de la Cadena (X5): el traductor controla el separador.
[[nodiscard]] std::string joinText(const std::string& a, const std::string& b);

// ---- Cadena v2 (WS-080) ---------------------------------------------------------------------------------------------

/// Icono (anexo D de ADR-0010) y tipo visual de un nodo. Un plugin se identifica por su caja de identidad (miniatura o
/// glifo de familia), no por el icono; el resto son utilidades con icono propio. No hay iconos de entrada ni de salida
/// en el anexo D: ambos usan `io` y se distinguen por la etiqueta.
struct NodeVisual
{
    Icon icon = Icon::Plugins;
    bool utility = false;
};
[[nodiscard]] NodeVisual nodeVisual(ChainNodeKind kind) noexcept;

/// Zonas internas de un nodo, en coordenadas del lienzo, todas dentro de `box.rect`. Dejan libres la media zona de
/// entrada (izquierda), la de salida (derecha) y el botón "...". En la vista general (zoom < 100 %) no hay caja de
/// identidad, estado ni medidor: sólo título y una línea de detalle.
///
/// WS-180 (d), nodo de plugin = el módulo de la dirección A (mismo lenguaje que el del Rack): dentro de los carriles de
/// los puertos, `bypass` (LED + «ON»/«BYP», un objetivo táctil de ancho y todo el alto) | `name` (nombre, meta, estado
/// y la miniatura de trazo) | columna derecha con «...» arriba y el `eye` (ojo) debajo. Los demás nodos (Entrada,
/// Salida, Suma, Envío, Pre, Trim, bus) llevan una `header` con su símbolo y el tipo en mayúsculas espaciadas, y debajo
/// el nombre y el detalle.
///
/// WS-210, módulo alto (`box.tall`): en la celda del nombre, de arriba abajo, título, meta, `identity` (la miniatura
/// del editor o el dibujo de familia, a todo el ancho de la celda menos el relleno), `status` (sólo sin celda «KEY»),
/// `meter` y, abajo, `key` (de un objetivo táctil de alto). `identity` llega hasta la primera de las tres últimas.
struct ChainNodeParts
{
    IRect identity; ///< plugin: miniatura de trazo o placa de iniciales; otros: el símbolo del tipo en la cabecera
    IRect title;
    IRect meta;
    IRect status;
    IRect meter;  ///< sólo en un plugin; vacía si no hay sitio
    IRect module; ///< sólo plugin: el módulo (dentro de los carriles de los puertos)
    IRect bypass; ///< sólo plugin: celda del bypass (LED + «ON»/«BYP»)
    IRect name;   ///< sólo plugin: celda del nombre
    IRect eye;    ///< sólo plugin: celda del ojo (= `nodeEyeRect`)
    IRect key;    ///< WS-204: sólo plugin que admite key: celda «KEY» (= `nodeKeyRect`), abajo en la celda del nombre
    IRect header; ///< sólo nodos que no son plugin: banda con el símbolo y el tipo
    IRect kind;   ///< sólo nodos que no son plugin: el rótulo del tipo en la banda
};
[[nodiscard]] ChainNodeParts nodeParts(const ChainNodeBox& box, bool overview) noexcept;

/// WS-180 (d): celda del bypass (LED + «ON»/«BYP») de un nodo Plugin: un objetivo táctil de ancho y todo el alto del
/// nodo, justo tras el carril del puerto de entrada (no lo solapa). Vacía en los demás nodos y en la vista general.
[[nodiscard]] IRect nodeBypassRect(const ChainNodeBox& box, bool overview) noexcept;

/// WS-204: celda «KEY» de un nodo Plugin que admite key: la mitad inferior de la celda del nombre, de un objetivo
/// táctil de alto (44 / 56 px a 100 %) y todo el ancho de la celda. Vacía si el plugin no admite key y en la vista
/// general.
[[nodiscard]] IRect nodeKeyRect(const ChainNodeBox& box, bool overview) noexcept;

/// WS-155 / WS-180 (d): zona del ojo («ver en ventana flotante») de un nodo Plugin: un objetivo táctil de ancho justo
/// debajo de «...» (columna derecha del módulo, todo el alto restante). No toca los puertos (quedan en los carriles) ni
/// el nombre. Vacía en los demás nodos y en la vista general (zoom < 100 %), donde no se ofrecen controles.
[[nodiscard]] IRect nodeEyeRect(const ChainNodeBox& box, bool overview) noexcept;

/// WS-180 (d): radio del dibujo de un puerto (el círculo de la maqueta mide 14 px en Normal y 16 en Táctil; la zona
/// táctil es el objetivo de la densidad).
[[nodiscard]] constexpr int portRadius(Density density) noexcept
{
    return density == Density::Touch ? 8 : 7;
}

/// WS-180 (d): qué clase de cable es, por lo que se ve. La clase decide el color y también el trazo, así que ninguna
/// clase depende sólo del color.
enum class CableKind : std::uint8_t
{
    Main,    ///< cable normal
    Fixed,   ///< cable fijo que añade siempre el motor (pre -> trim -> salida, toma de un envío): fino
    Key,     ///< entrada key (sidechain): a trazos largos
    Bypassed ///< toca un plugin en bypass: ámbar a trazos cortos
};
[[nodiscard]] CableKind cableKindFor(const ChainState& state, const ChainEdgeView& edge);

struct CableStroke
{
    float width = 3.0f;
    bool dashed = false;
    float dash = 0.0f; ///< largo del trazo
    float gap = 0.0f;  ///< hueco
};
/// Grosor y trazo de un cable; seleccionado, siempre más grueso que sin seleccionar (y con el mismo trazo).
[[nodiscard]] CableStroke cableStrokeFor(CableKind kind, bool selected) noexcept;

enum class NodeChip : std::uint8_t
{
    None,
    Sidechain,   ///< el plugin tiene puerto key (informativo)
    SidechainIn, ///< recibe una key de otro canal
    Bypass,
    Missing,
    SendMute
};
struct NodeStatus
{
    NodeChip chip = NodeChip::None;
    std::string text; ///< "BYPASS · FALTA · SC <- ch1"; vacío si no hay nada que decir
    /// WS-301: lo mismo sin BYPASS ni FALTA (que ya dicen el LED y el nombre tachado): la insignia de la key, MUTE, las
    /// ramas. Se construye por piezas, sin trocear `text`.
    std::string detail;
};
/// Estado en texto de un nodo; el color lo elige quien pinta según `chip` (la palabra va siempre: el color nunca es el
/// único canal).
[[nodiscard]] NodeStatus nodeStatus(const ChainState& state, const ChainNodeView& node);
/// Segunda línea del nodo: "VST3 · 1.3 ms" (+ " · ruta 2.1 ms" con la ruta del motor) en un plugin; "ENVIO · post-fader
/// · +0.0 dB" en un envío; el tipo en el resto.
[[nodiscard]] std::string nodeMetaText(const ChainState& state, const ChainNodeView& node);
/// WS-301: la meta del nodo por piezas, para que la vista no trocee texto ya traducido. `full` es `nodeMetaText`;
/// `withoutRoute` y `withoutUnit` son las variantes más cortas de un plugin («VST3 · 1,3 ms», «VST3 · 1,3»; iguales a
/// `full` en el resto); `detail` es la meta sin la palabra del tipo (la banda ya la lleva).
struct NodeMeta
{
    std::string full, withoutRoute, withoutUnit, detail;
};
[[nodiscard]] NodeMeta nodeMeta(const ChainState& state, const ChainNodeView& node);
/// Latencia del canal con su calificativo, «2,7 ms (motor)»; vacío sin dato.
[[nodiscard]] std::string outputLatencyWithQualifier(const ChainState& state);
/// El valor de la celda «Va a: …» sin el rótulo («Sal 1-2», «—»).
[[nodiscard]] std::string routeCellValue(const ChainState& state);
/// Dos letras del glifo de un plugin (`glyphText`).
[[nodiscard]] std::string nodeGlyph(const ChainNodeView& node);

/// Completa los nodos Plugin con lo que sólo saben el catálogo (familia por categoría, unida por formato + uid) y el
/// canal del Rack (revisión de la miniatura del slot). Sin catálogo o sin slot no cambia nada.
/// WS-200: la Entrada y la Salida llevan en `badge` su puerto en lectura («Ent 2», «Sal 1-2»; «· no disponible» si el
/// dispositivo no lo tiene; `inputsAvailable`/`outputsAvailable` = -1 si no se sabe cuántos puertos hay).
void enrichChainNodes(ChainState& state, std::span<const PluginDescription> catalog, const ChannelView* channel,
                      int inputsAvailable = -1, int outputsAvailable = -1);

/// Texto de la barra con una salida armada: "«Comp bajo» armada · toca una entrada (Esc o tocar fuera cancela)".
[[nodiscard]] std::string armedText(const ChainState& state, NodeId source);
/// Versión corta para la banda de herramientas, donde el ancho es poco: "«Comp bajo» armada · toca una entrada".
[[nodiscard]] std::string armedBarText(const ChainState& state, NodeId source);

/// Pellizco: acumula el factor de escala de los eventos de magnificación y devuelve cuántos niveles de zoom hay que
/// mover (+1 acercar, -1 alejar, 0 aún nada). Cada paso consume el acumulado. `kPinchStep` = 25 %.
inline constexpr double kPinchStep = 1.25;
[[nodiscard]] int pinchSteps(double& accumulated, double factor) noexcept;
} // namespace backlinedsp::ui
