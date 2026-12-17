#include "backlinedsp/ui/rack/ChainLogic.h"

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/DesignText.h"
#include "backlinedsp/ui/PluginFamily.h"
#include "backlinedsp/ui/rack/ChannelsLogic.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <map>
#include <numeric>

namespace backlinedsp::ui
{
namespace
{
int scaled(int value, double zoom) noexcept
{
    return static_cast<int>(std::lround(static_cast<double>(value) * zoom));
}

bool reaches(const ChainState& state, NodeId from, NodeId target)
{
    std::vector<NodeId> stack{from};
    std::vector<NodeId> seen;
    while (!stack.empty())
    {
        const NodeId current = stack.back();
        stack.pop_back();
        if (current == target)
            return true;
        if (std::find(seen.begin(), seen.end(), current) != seen.end())
            continue;
        seen.push_back(current);
        for (const auto& e : state.edges)
            if (e.from == current)
                stack.push_back(e.to);
    }
    return false;
}

ChoiceEntry entry(std::string id, const std::string& text, bool locked)
{
    ChoiceEntry e;
    e.id = std::move(id);
    e.text = locked ? i18n::tr("app.chain.menu.locked", {{"text", text}}) : text;
    e.dimmed = locked;
    return e;
}
} // namespace

std::string joinText(const std::string& a, const std::string& b)
{
    return i18n::tr("app.chain.join", {{"a", a}, {"b", b}});
}

namespace
{
/// «1-2», «1, 3», «3-4, 7» (ordenados, sin repetir): las puertas físicas sin el prefijo «Sal » del Rack.
std::string portsRangeText(std::vector<int> v)
{
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
    std::string out;
    for (std::size_t i = 0; i < v.size();)
    {
        std::size_t j = i;
        while (j + 1 < v.size() && v[j + 1] == v[j] + 1)
            ++j;
        out += (out.empty() ? "" : ", ") + std::to_string(v[i]);
        if (j > i)
            out += "-" + std::to_string(v[j]);
        i = j + 1;
    }
    return out;
}
} // namespace

bool hasConnectableOutput(ChainNodeKind kind) noexcept
{
    return kind == ChainNodeKind::Input || kind == ChainNodeKind::External || kind == ChainNodeKind::Plugin ||
           kind == ChainNodeKind::Sum;
}

bool acceptsConnection(const ChainNodeView& node, InputPort port) noexcept
{
    switch (node.kind)
    {
    case ChainNodeKind::Plugin:
        return port == InputPort::Main || node.sidechainable;
    case ChainNodeKind::Sum:
    case ChainNodeKind::Pre:
        return port == InputPort::Main;
    default:
        return false;
    }
}

bool hasNodeMenu(ChainNodeKind kind) noexcept
{
    // WS-163 (a, b): el fin de canal (Pre) y el fader (Trim) ya no tienen menú: los envíos se crean en la columna.
    return kind == ChainNodeKind::Plugin || kind == ChainNodeKind::Sum || kind == ChainNodeKind::Send;
}

int nodeBoxWidth(ChainNodeKind kind, int ctl) noexcept
{
    switch (kind)
    {
    case ChainNodeKind::Sum:
        return 2 * ctl;
    case ChainNodeKind::Pre:
        return 5 * ctl;
    default:
        return 6 * ctl; // WS-080: 6 x ctl (antes 5) para la caja de identidad
    }
}

int nodeBoxHeight(ChainNodeKind kind, int ctl, bool tall) noexcept
{
    if (kind == ChainNodeKind::Sum)
        return ctl;
    return tall && kind == ChainNodeKind::Plugin ? 4 * ctl : 2 * ctl; // WS-210: módulo alto con miniatura
}

int nodePad(int ctl) noexcept
{
    // lo que sobra en un nodo de 2 x ctl tras la banda del tipo y un selector de `ctl`, repartido arriba y abajo
    return std::max((ctl - (ctl * 2 / 3 + 1)) / 2, 1);
}

ChainGeometry computeChainGeometry(const ChainState& state, Density density, double zoom, bool tallModules,
                                   bool inputGainLine)
{
    const int ctl = controlHeight(density);
    zoom = std::clamp(zoom, kMinOverviewZoom, 2.0);
    // WS-210: los módulos altos sólo existen a 100 % o más (la vista general no lleva celdas ni miniaturas). Todas las
    // filas miden lo mismo (4 x ctl) para que los cables sigan rectos entre centros.
    const bool tall = tallModules && zoom >= 1.0;
    const int rowH = scaled((tall ? 4 : 2) * ctl, zoom);
    const int unit = std::max(scaled(2 * ctl, zoom) / 2, 1);
    // WS-226: la banda del tipo y el margen de los nodos con selector. El nodo mide lo de siempre (2 x ctl): `nodePad`
    // se define para que banda + margen + selector (un objetivo táctil) + margen quepan justo en él a 100 %.
    const int headBand = ctl * 2 / 3 + 1;
    const int pad = nodePad(ctl);
    const int colGap = scaled(ctl * 3 / 2, zoom);
    const int rowGap = scaled(ctl / 2, zoom);
    const int margin = ctl;

    // WS-163 (a): cada columna mide lo que su nodo más ancho (una unión ⊕ o un fin de canal no gastan 6 x ctl); las
    // columnas sin nodos conservan el ancho de un módulo.
    const int columns = std::max(state.columnCount, 0);
    std::vector<int> colW(static_cast<std::size_t>(columns), 0);
    for (const auto& n : state.nodes)
        if (n.column >= 0 && n.column < columns)
        {
            auto& w = colW[static_cast<std::size_t>(n.column)];
            w = std::max(w, scaled(nodeBoxWidth(n.kind, ctl), zoom));
        }
    for (auto& w : colW)
        if (w == 0)
            w = scaled(nodeBoxWidth(ChainNodeKind::Plugin, ctl), zoom);
    std::vector<int> colX(static_cast<std::size_t>(columns), margin);
    int cursor = margin;
    for (std::size_t c = 0; c < colW.size(); ++c)
    {
        colX[c] = cursor;
        cursor += colW[c] + colGap;
    }

    ChainGeometry g;
    g.zoom = zoom;
    g.width = 2 * margin + std::accumulate(colW.begin(), colW.end(), 0) + std::max(columns - 1, 0) * colGap;
    g.height = 2 * margin + state.rowCount * rowH + std::max(state.rowCount - 1, 0) * rowGap;
    for (const auto& n : state.nodes)
    {
        ChainNodeBox b;
        b.id = n.id;
        b.kind = n.kind;
        const int w = scaled(nodeBoxWidth(n.kind, ctl), zoom);
        const bool tallNode = tall && n.kind == ChainNodeKind::Plugin;
        const int h = scaled(nodeBoxHeight(n.kind, ctl, tallNode), zoom);
        const bool known = n.column >= 0 && n.column < columns;
        const int colLeft = known
                                ? colX[static_cast<std::size_t>(n.column)]
                                : margin + n.column * (scaled(nodeBoxWidth(ChainNodeKind::Plugin, ctl), zoom) + colGap);
        const int colWidth = known ? colW[static_cast<std::size_t>(n.column)] : w;
        const int x = colLeft + (colWidth - w) / 2;
        const int y = margin + n.row * (rowH + rowGap) + (rowH - h) / 2;
        b.rect = {x, y, w, h};
        b.ctl = ctl;
        b.pad = pad;
        b.tall = tallNode;
        b.unit = unit;
        // La unión ⊕ es un punto: no lleva «...» (sus opciones están en el panel del nodo).
        if (hasNodeMenu(n.kind) && n.kind != ChainNodeKind::Sum)
        {
            // WS-226: con zoom >= 100 % «...» y el ojo se reparten el alto del módulo a partes iguales (con miniatura
            // el módulo mide 4 x ctl: dos botones grandes, no uno arriba y hueco debajo); en 100 % sin miniatura sigue
            // siendo `ctl` (el módulo mide 2 x ctl). Con la vista general, el de siempre.
            const int menuH = (zoom >= 1.0 && n.kind == ChainNodeKind::Plugin) ? std::max(h / 2, ctl) : ctl;
            b.menuButton = {x + w - ctl - ctl / 2, y, ctl, menuH};
        }
        if (n.kind != ChainNodeKind::Output)
            b.outPoint = {x + w, y + h / 2};
        if (hasConnectableOutput(n.kind))
            b.outZone = {x + w - ctl / 2, y, ctl, h};
        const bool hasKey = n.kind == ChainNodeKind::Plugin && n.sidechainable;
        if (n.kind != ChainNodeKind::External) // la entrada de un bus recibe los envios (cable fijo, sin zona tactil)
        {
            b.inMainPoint = {x, y + (hasKey ? h / 4 : h / 2)};
            if (acceptsConnection(n, InputPort::Main))
                b.inMainZone = {x - ctl / 2, y, ctl, hasKey ? h / 2 : h};
        }
        if (hasKey)
        {
            b.inKeyPoint = {x, y + h * 3 / 4};
            b.inKeyZone = {x - ctl / 2, y + h / 2, ctl, h - h / 2};
            if (zoom >= 1.0 && n.keyKnown) // WS-204: la celda «KEY» (en la vista general no hay celdas)
            {
                const int left = x + ctl / 2 + ctl;      // tras el carril del puerto y la celda del bypass
                const int right = x + w - ctl - ctl / 2; // hasta la columna de «...» y el ojo
                // Abajo en la celda del nombre y de un objetivo táctil de alto (con módulo alto, `h / 2` serían dos).
                b.keyCell = {left, y + h - unit, std::max(right - left, 1), unit};
                if (tall &&
                    tallNode) // WS-210: con módulo alto el puerto key va al centro de la celda «KEY», no en su borde
                    b.inKeyPoint = {x, b.keyCell.y + b.keyCell.h / 2};
            }
        }
        if (zoom >= 1.0 && n.kind == ChainNodeKind::Input && !state.isBus)
        {
            // WS-163 (a) + WS-226: el selector de la Entrada es un objetivo táctil de alto, entre los carriles de los
            // puertos (el de salida es la zona `outZone`), con el mismo margen arriba (bajo la banda del tipo) que
            // abajo. Es el mismo con y sin la línea de ganancia (WS-214): el nodo no crece, así que ya no hay sitio
            // para la línea debajo del selector con sus dos márgenes.
            const int margin2 = std::max((h - headBand - unit) / 2, pad);
            b.patchCell = {x + ctl / 2, y + headBand + margin2, std::max(w - ctl, 1), unit};
        }
        if (inputGainLine && zoom >= 1.0 && n.kind == ChainNodeKind::Input)
        {
            // WS-214 + WS-226: la línea de la ganancia de entrada va a la derecha de la banda del tipo (antes, bajo el
            // selector cuando cabía). Tocarla lleva el foco a la fila «Ganancia de entrada».
            const int gw = std::min(2 * ctl, std::max(w - ctl - ctl / 2, 1));
            b.gainCell = {x + w - ctl / 2 - gw, y, gw, headBand};
        }
        if (zoom >= 1.0 && n.kind == ChainNodeKind::Pre)
        {
            // WS-214 + WS-226: el selector de la salida del canal en el fin de canal («Va a: Sal 1-2 ▾»), de un
            // objetivo táctil de alto y con margen arriba y abajo; con ramas en paralelo, la línea «2 ramas · PDC ...»
            // va en la cabecera (`captionCell`). Sin celda de ganancia y con el ancho de siempre.
            const int rest = std::max(h - headBand - unit, 0);
            const int top = std::max(rest / 2, pad);
            b.routeCell = {x + ctl / 2, y + headBand + top, std::max(w - ctl, 1), unit};
            {
                // WS-228: la latencia del canal en la mitad derecha de la cabecera, tras el rótulo «SALIDA»
                const int x0 = x + w * 11 / 20;
                const int x1 = x + w - ctl / 2 - 6;
                b.captionCell = {x0, y, std::max(x1 - x0, 1), headBand};
            }
        }
        g.boxes.push_back(b);
    }
    return g;
}

FitResult fitZoom(const ChainState& state, Density density, int viewWidth, int viewHeight, bool tallModules)
{
    const auto fitsAt = [&](double zoom)
    {
        const auto g = computeChainGeometry(state, density, zoom, tallModules);
        return g.width <= viewWidth && g.height <= viewHeight;
    };
    constexpr int levels = static_cast<int>(std::size(kZoomLevels));
    for (int level = levels - 1; level >= 0; --level)
        if (fitsAt(kZoomLevels[level]))
            return {level, kZoomLevels[level], false, true};
    // Vista general: el mayor zoom por debajo de 100 % que cabe (el tamaño crece con el zoom, así que sirve bisecar).
    if (!fitsAt(kMinOverviewZoom))
        return {0, kMinOverviewZoom, true, false};
    double lo = kMinOverviewZoom, hi = kZoomLevels[0];
    for (int i = 0; i < 24; ++i)
    {
        const double mid = (lo + hi) / 2.0;
        (fitsAt(mid) ? lo : hi) = mid;
    }
    return {0, std::floor(lo * 1000.0) / 1000.0, true, true};
}

IPoint edgeStart(const ChainGeometry& geometry, const ChainEdgeView& edge)
{
    const auto* b = geometry.find(edge.from);
    return b != nullptr ? b->outPoint : IPoint{};
}

IPoint edgeEnd(const ChainGeometry& geometry, const ChainEdgeView& edge)
{
    const auto* b = geometry.find(edge.to);
    if (b == nullptr)
        return {};
    return (edge.port == InputPort::Sidechain && !b->inKeyZone.empty()) ? b->inKeyPoint : b->inMainPoint;
}

Bezier edgeCurve(IPoint start, IPoint end) noexcept
{
    const int dx = std::max(48, std::abs(end.x - start.x) / 2);
    return {start, {start.x + dx, start.y}, {end.x - dx, end.y}, end};
}

IPoint bezierAt(const Bezier& c, double t) noexcept
{
    const double u = 1.0 - t;
    const double b0 = u * u * u, b1 = 3 * u * u * t, b2 = 3 * u * t * t, b3 = t * t * t;
    return {static_cast<int>(std::lround(b0 * c.p0.x + b1 * c.c1.x + b2 * c.c2.x + b3 * c.p3.x)),
            static_cast<int>(std::lround(b0 * c.p0.y + b1 * c.c1.y + b2 * c.c2.y + b3 * c.p3.y))};
}

double distanceToCurve(const Bezier& curve, IPoint p) noexcept
{
    constexpr int segments = 32;
    double best = 1e18;
    IPoint a = curve.p0;
    for (int i = 1; i <= segments; ++i)
    {
        const IPoint b = bezierAt(curve, static_cast<double>(i) / segments);
        const double abx = b.x - a.x, aby = b.y - a.y;
        const double len2 = abx * abx + aby * aby;
        double t = len2 > 0.0 ? ((p.x - a.x) * abx + (p.y - a.y) * aby) / len2 : 0.0;
        t = std::clamp(t, 0.0, 1.0);
        const double dx = p.x - (a.x + t * abx), dy = p.y - (a.y + t * aby);
        best = std::min(best, std::sqrt(dx * dx + dy * dy));
        a = b;
    }
    return best;
}

Hit hitTest(const ChainState& state, const ChainGeometry& geometry, IPoint p, int edgeTolerance)
{
    for (const auto& b : geometry.boxes)
        if (b.menuButton.contains(p))
            return {HitKind::MenuButton, b.id, -1};
    for (const auto& b : geometry.boxes)
        if (b.outZone.contains(p))
            return {HitKind::OutPort, b.id, -1};
    for (const auto& b : geometry.boxes)
        if (b.inKeyZone.contains(p))
            return {HitKind::InPortKey, b.id, -1};
    for (const auto& b : geometry.boxes)
        if (b.keyCell.contains(p))
            return {HitKind::KeyCell, b.id, -1};
    for (const auto& b : geometry.boxes)
        if (b.patchCell.contains(p))
            return {HitKind::PatchCell, b.id, -1}; // WS-163 (a)
    for (const auto& b : geometry.boxes)
        if (b.gainCell.contains(p))
            return {HitKind::GainCell, b.id, -1}; // WS-214
    for (const auto& b : geometry.boxes)
        if (b.routeCell.contains(p))
            return {HitKind::RouteCell, b.id, -1}; // WS-214
    for (const auto& b : geometry.boxes)
        if (b.inMainZone.contains(p))
            return {HitKind::InPortMain, b.id, -1};
    for (const auto& b : geometry.boxes)
        if (b.rect.contains(p))
            return {HitKind::Node, b.id, -1};
    int best = -1;
    double bestDistance = static_cast<double>(edgeTolerance) + 1.0;
    for (std::size_t i = 0; i < state.edges.size(); ++i)
    {
        const auto& e = state.edges[i];
        if (geometry.find(e.from) == nullptr || geometry.find(e.to) == nullptr)
            continue;
        const double d = distanceToCurve(edgeCurve(edgeStart(geometry, e), edgeEnd(geometry, e)), p);
        if (d <= static_cast<double>(edgeTolerance) && d < bestDistance)
        {
            best = static_cast<int>(i);
            bestDistance = d;
        }
    }
    if (best >= 0)
        return {HitKind::Edge, NodeId{}, best};
    return {};
}

ConnectDraft::Outcome ConnectDraft::tapOutput(NodeId node)
{
    if (!node.value)
        return Outcome::Ignored;
    if (source_ == node)
    {
        source_ = NodeId{};
        return Outcome::Cancelled;
    }
    const bool replaced = active();
    source_ = node;
    return replaced ? Outcome::Replaced : Outcome::Started;
}

ConnectDraft::Outcome ConnectDraft::tapInput(NodeId node, InputPort port, ConnectRequest& request)
{
    if (!active() || source_ == node)
        return Outcome::Ignored;
    request = {source_, node, port};
    source_ = NodeId{};
    return Outcome::Ready;
}

bool canConnect(const ChainState& state, NodeId from, NodeId to, InputPort port)
{
    const auto* a = state.findNode(from);
    const auto* b = state.findNode(to);
    if (a == nullptr || b == nullptr || from == to)
        return false;
    if (!hasConnectableOutput(a->kind) || !acceptsConnection(*b, port))
        return false;
    for (const auto& e : state.edges)
        if (e.from == from && e.to == to && e.port == port)
            return false;
    return !reaches(state, to, from);
}

CellTap cellTapFor(const ChainState& state, bool drafting, NodeId source, NodeId node)
{
    if (!drafting)
        return CellTap::Act;
    const auto* n = state.findNode(node);
    if (n != nullptr && acceptsConnection(*n, InputPort::Main) && node != source)
        return CellTap::Connect;
    return CellTap::SelectNode;
}

std::optional<Endpoint> endpointOf(const ChainState& state, NodeId node)
{
    const auto* n = state.findNode(node);
    if (n == nullptr)
        return std::nullopt;
    switch (n->kind)
    {
    case ChainNodeKind::Input:
        return Endpoint{EndpointKind::In, 0};
    case ChainNodeKind::External:
        if (nodeSpace(node) == NodeSpace::ChannelInput)
            return Endpoint{EndpointKind::OtherIn, nodeNumber(node)};
        return std::nullopt; // un envío que llega a este bus: no es un extremo de routing
    case ChainNodeKind::Plugin:
        return Endpoint{EndpointKind::Plugin, nodeNumber(node)};
    case ChainNodeKind::Sum:
        return Endpoint{EndpointKind::Node, nodeNumber(node)};
    case ChainNodeKind::Pre:
        return Endpoint{EndpointKind::Pre, 0};
    case ChainNodeKind::Trim:
        return Endpoint{EndpointKind::Trim, 0};
    case ChainNodeKind::Send:
    case ChainNodeKind::Output:
        return std::nullopt;
    }
    return std::nullopt;
}

std::optional<EdgeEndpoints> endpointsOf(const ChainState& state, const ChainEdgeView& edge)
{
    const auto from = endpointOf(state, edge.from);
    const auto to = endpointOf(state, edge.to);
    if (!from || !to)
        return std::nullopt;
    return EdgeEndpoints{*from, *to, edge.port};
}

std::vector<ChoiceEntry> nodeMenuEntries(const ChainNodeView& node, bool showMode, bool bypassAllowed)
{
    std::vector<ChoiceEntry> e;
    switch (node.kind)
    {
    case ChainNodeKind::Plugin:
    {
        ChoiceEntry bypass;
        bypass.id = "bypass";
        bypass.text = i18n::tr(node.bypass ? "app.chain.menu.unbypass"
                                           : "app.chain.bypass"); // el bypass sigue operativo con SHOW
        if (bypassAllowed)
            e.push_back(bypass);
        e.push_back(entry("parallel-with", i18n::tr("app.chain.menu.parallel"), showMode));
        e.push_back(entry("plugin-after", i18n::tr("app.chain.menu.pluginAfter"), showMode));
        ChoiceEntry sep;
        sep.separator = true;
        e.push_back(sep);
        e.push_back(entry("remove-plugin", i18n::tr("app.chain.menu.removePlugin"), showMode));
        break;
    }
    case ChainNodeKind::Sum:
        // WS-203: la unión se deshace sola al quitar una rama; con dos o más entradas no se ofrece quitarla.
        e.push_back(entry("plugin-after", i18n::tr("app.chain.menu.pluginAfter"), showMode));
        if (node.inputs < 2)
            e.push_back(entry("remove-sum", i18n::tr("app.chain.menu.removeSum"), showMode));
        break;
    case ChainNodeKind::Send:
        e.push_back(entry("remove-send", i18n::tr("app.chain.menu.removeSend"), showMode));
        break;
    default: // WS-163 (b): el fin de canal y el fader no tienen menú; los envíos se crean en la columna
        break;
    }
    return e;
}

namespace
{
const ChannelView* viewById(const RackState& rack, ChannelId id)
{
    for (const auto& c : rack.channels)
        if (c.id == id)
            return &c;
    return nullptr;
}

/// Canal al que lleva un envío: el bus, o el dueño del plugin cuya key alimenta.
ChannelId destinationChannelOf(const RackState& rack, const SendLine& send)
{
    if (send.toBus.isValid())
        return send.toBus;
    if (send.toSidechain.isValid())
        for (const auto& c : rack.channels)
            for (const auto& s : c.slots)
                if (s.id == send.toSidechain)
                    return c.id;
    return ChannelId{};
}

/// ¿Llega `start` a `target` siguiendo envíos (a buses o a keys)?
bool channelReaches(const RackState& rack, ChannelId start, ChannelId target)
{
    std::vector<ChannelId> stack{start};
    std::vector<ChannelId> seen;
    while (!stack.empty())
    {
        const ChannelId current = stack.back();
        stack.pop_back();
        if (current == target)
            return true;
        if (std::find(seen.begin(), seen.end(), current) != seen.end())
            continue;
        seen.push_back(current);
        if (const auto* view = viewById(rack, current))
        {
            for (const auto& s : view->sends)
                if (const auto next = destinationChannelOf(rack, s); next.isValid())
                    stack.push_back(next);
            if (view->outBus.isValid()) // WS-166 (a): la salida a un grupo también lleva la señal
                stack.push_back(view->outBus);
        }
    }
    return false;
}

std::string loopReason(const RackState& rack, ChannelId from, ChannelId destinationChannel)
{
    const auto* a = viewById(rack, from);
    const auto* b = viewById(rack, destinationChannel);
    return i18n::tr("app.chain.loop", {{"to", b != nullptr ? b->name : std::string("?")},
                                       {"from", a != nullptr ? a->name : std::string("?")}});
}
} // namespace

bool sendWouldLoop(const RackState& rack, ChannelId from, ChannelId destinationChannel)
{
    return destinationChannel == from || channelReaches(rack, destinationChannel, from);
}

// ---- WS-204: la key se elige en el plugin que la recibe ------------------------------------------------------------

namespace
{
struct SlotLocation
{
    const ChannelView* channel = nullptr;
    const SlotView* slot = nullptr;
};

SlotLocation locateSlot(const RackState& rack, PluginId plugin)
{
    for (const auto& c : rack.channels)
        for (const auto& s : c.slots)
            if (s.id == plugin)
                return {&c, &s};
    return {};
}

std::string rackLabel(const RackState& rack, std::size_t index)
{
    const auto& name = rack.channels[index].name;
    return std::to_string(index + 1) + (name.empty() ? std::string() : " " + name);
}
} // namespace

std::string keyShowReason()
{
    return i18n::tr("app.rack.strip.routeLocked");
}

std::string keySourceEntryId(const KeySourceEntry& entry)
{
    return entry.channel.isValid() ? "key:" + std::to_string(entry.channel.value) : std::string(kKeyNoneId);
}

std::vector<KeySourceEntry> keySourceEntries(const RackState& rack, PluginId target, bool showMode)
{
    std::vector<KeySourceEntry> out;
    const auto where = locateSlot(rack, target);
    if (where.channel == nullptr || !where.slot->keyKnown)
        return out;
    const ChannelId owner = where.channel->id;

    std::vector<ChannelId> current;
    for (const auto& c : rack.channels)
        for (const auto& s : c.sends)
            if (s.toSidechain == target)
                current.push_back(c.id);
    const bool viaCable = current.empty() && !where.slot->scBadge.empty();

    const std::string cableReason = i18n::tr("app.chain.key.viaCable");
    if (viaCable)
    {
        KeySourceEntry e;
        e.text = i18n::tr("app.chain.key.cableEntry");
        e.cable = true;
        e.current = true;
        e.dimmed = true;
        e.reason = cableReason;
        out.push_back(std::move(e));
    }
    else
    {
        KeySourceEntry e;
        e.text = "\xE2\x80\x94";
        e.none = true;
        e.current = current.empty();
        out.push_back(std::move(e));
    }
    for (std::size_t i = 0; i < rack.channels.size(); ++i)
    {
        const auto& c = rack.channels[i];
        if (c.id == owner)
            continue;
        KeySourceEntry e;
        e.channel = c.id;
        e.text = rackLabel(rack, i);
        e.current = std::find(current.begin(), current.end(), c.id) != current.end();
        if (viaCable)
        {
            e.dimmed = true;
            e.reason = cableReason;
        }
        else if (!e.current && sendWouldLoop(rack, c.id, owner))
        {
            e.dimmed = true;
            e.reason = loopReason(rack, c.id, owner);
        }
        out.push_back(std::move(e));
    }
    if (showMode)
        for (auto& e : out)
        {
            e.dimmed = true;
            e.reason = keyShowReason();
        }
    return out;
}

std::vector<ChoiceEntry> keySourceChoices(const std::vector<KeySourceEntry>& entries)
{
    std::vector<ChoiceEntry> out;
    for (const auto& e : entries)
    {
        ChoiceEntry c;
        c.id = keySourceEntryId(e);
        c.text = e.current && !e.cable ? i18n::tr("app.rack.route.current", {{"text", e.text}})
                                       : e.text; // la actual lleva una marca en texto
        c.current = e.current;
        c.dimmed = e.dimmed;
        c.enabled = !e.dimmed;
        c.reason = e.reason;
        out.push_back(std::move(c));
    }
    return out;
}

CommandResult applyKeySourceWith(const RackState& rack, const KeySendOps& ops, PluginId target, ChannelId from)
{
    if (rack.showMode)
        return CommandResult::Locked;
    const auto where = locateSlot(rack, target);
    if (where.channel == nullptr)
        return CommandResult::NotFound;
    if (!where.slot->keyKnown)
        return CommandResult::Invalid;
    struct Existing
    {
        ChannelId channel;
        SendLine line;
    };
    std::vector<Existing> existing;
    for (const auto& c : rack.channels)
        for (const auto& s : c.sends)
            if (s.toSidechain == target)
                existing.push_back({c.id, s});
    if (from.isValid() && sendWouldLoop(rack, from, where.channel->id))
        return CommandResult::Invalid;

    // Primero se quitan los envíos que sobran y después se crea el nuevo: así nunca hay dos a la misma key. Si algo
    // falla se devuelve lo quitado (un envío igual al anterior) y el error.
    const bool keep = from.isValid() && std::any_of(existing.begin(), existing.end(),
                                                    [from](const Existing& e) { return e.channel == from; });
    std::vector<Existing> removed;
    const auto restore = [&]
    {
        for (const auto& e : removed)
            (void)ops.add(e.channel, SendTarget::toSidechain(target), e.line.pre, e.line.gainDb, e.line.mute);
    };
    bool keptOne = false;
    for (const auto& e : existing)
    {
        if (keep && e.channel == from && !keptOne)
        {
            keptOne = true;
            continue;
        }
        const auto r = ops.remove(e.channel, e.line.id);
        if (r == CommandResult::Ok)
            removed.push_back(e);
        else if (r != CommandResult::NoChange)
        {
            restore();
            return r;
        }
    }
    bool added = false;
    if (from.isValid() && !keep)
    {
        if (const auto r = ops.add(from, SendTarget::toSidechain(target), true, 0.0f, false); r != CommandResult::Ok)
        {
            restore();
            return r;
        }
        added = true;
    }
    return added || !removed.empty() ? CommandResult::Ok : CommandResult::NoChange;
}

CommandResult applyKeySource(IRackSource& source, PluginId target, ChannelId from)
{
    KeySendOps ops;
    ops.add = [&source](ChannelId channel, SendTarget to, bool pre, float gainDb, bool mute)
    { return source.addSend(channel, to, pre, gainDb, mute); };
    ops.remove = [&source](ChannelId channel, NodeId send) { return source.removeSend(channel, send); };
    return applyKeySourceWith(source.state(), ops, target, from);
}

std::string keyCellText(const std::vector<std::string>& origins, int maxWidth,
                        const std::function<int(const std::string&)>& measure)
{
    if (origins.empty())
        return i18n::tr("app.chain.key.label");
    const auto cell = [](const std::string& sources)
    { return i18n::tr("app.chain.key.badge", {{"sources", sources}}); };
    const auto fits = [&](const std::string& text) { return measure(text) <= maxWidth; };
    std::string joined;
    for (std::size_t i = 0; i < origins.size(); ++i)
        joined += (i > 0 ? ", " : "") + origins[i];
    if (fits(cell(joined)))
        return cell(joined);
    // «+N»: cuántos orígenes más hay detrás del primero (plantilla completa, no un trozo pegado).
    const auto withExtra = [&](const std::string& names)
    {
        return origins.size() > 1 ? i18n::tr("app.chain.key.more", {{"names", names}, {"count", origins.size() - 1}})
                                  : names;
    };
    const std::string& first = origins.front();
    if (fits(cell(withExtra(first))))
        return cell(withExtra(first));

    // Se acorta el nombre del canal, nunca su número («12 Coros L» -> «12 Coro…»).
    std::size_t split = 0;
    if (!first.empty() && first[0] >= '0' && first[0] <= '9')
        if (const auto space = first.find(' '); space != std::string::npos)
            split = space + 1;
    const std::string head = first.substr(0, split);
    const std::string name = first.substr(split);
    std::vector<std::size_t> cuts; // desplazamientos donde empieza cada carácter UTF-8 del nombre
    for (std::size_t i = 0; i < name.size(); ++i)
        if ((static_cast<unsigned char>(name[i]) & 0xC0) != 0x80)
            cuts.push_back(i);
    const std::size_t floorChars = head.empty() ? 1 : 0;
    std::string best = cell(withExtra(head + "\xE2\x80\xA6"));
    for (std::size_t keepChars = cuts.size(); keepChars-- > floorChars;)
    {
        const std::size_t end = keepChars < cuts.size() ? cuts[keepChars] : name.size();
        const std::string candidate = cell(withExtra(head + name.substr(0, end) + "\xE2\x80\xA6"));
        best = candidate;
        if (fits(candidate))
            return candidate;
    }
    return best;
}

std::string proposedBusName(const RackState& rack, PluginFamily family, const std::string& pluginName)
{
    const std::string base = family == PluginFamily::Reverb ? "Reverb" : (pluginName.empty() ? "Bus" : pluginName);
    auto taken = [&](const std::string& name)
    {
        return std::any_of(rack.channels.begin(), rack.channels.end(),
                           [&](const ChannelView& c) { return c.name == name; });
    };
    if (!taken(base))
        return base;
    for (int n = 2;; ++n)
        if (auto candidate = base + " " + std::to_string(n); !taken(candidate))
            return candidate;
}

// ---- El lienzo de la Consola (WS-163 a)
// ---------------------------------------------------------------------------------------------------

std::string endOfChannelLabel()
{
    return i18n::tr("app.chain.node.endOfChannel"); // «Fader ▸»
}

ChainState consoleCanvas(const ChainState& full)
{
    ChainState out = full;
    if (!full.valid)
        return out;
    NodeId preId, trimId;
    std::string outBadge;
    std::vector<NodeId> removed;
    for (const auto& n : full.nodes)
    {
        if (n.kind == ChainNodeKind::Pre)
            preId = n.id;
        if (n.kind == ChainNodeKind::Trim)
            trimId = n.id;
        if (n.kind == ChainNodeKind::Output)
            outBadge = n.badge;
        const bool stripSend = n.kind == ChainNodeKind::Send && full.findSend(n.id) != nullptr;
        // WS-163 (c): los envíos que llegan a un bus (nodos «Envío de Voz (post)») ya no son bloques: se leen en
        // «RECIBE DE» de la Entrada del bus. Las entradas de otro canal que alimentan una key (espacio de entrada) se
        // quedan.
        const bool incomingSend = n.kind == ChainNodeKind::External && nodeSpace(n.id) != NodeSpace::ChannelInput;
        if (n.kind == ChainNodeKind::Trim || n.kind == ChainNodeKind::Output || stripSend || incomingSend)
            removed.push_back(n.id);
    }
    const auto isRemoved = [&removed](NodeId id)
    { return std::find(removed.begin(), removed.end(), id) != removed.end(); };
    out.nodes.clear();
    for (const auto& n : full.nodes)
        if (!isRemoved(n.id))
            out.nodes.push_back(n);
    out.edges.clear();
    for (auto e : full.edges)
    {
        if (isRemoved(e.from))
            continue;
        if (e.to == trimId && trimId.value != 0)
        {
            // El cable fijo fin de canal -> fader desaparece con el fader; un cable que llegaba directo al fader desde
            // otro nodo llega ahora al fin de canal.
            if (preId.value == 0 || e.fixed || e.from == preId)
                continue;
            e.to = preId;
        }
        else if (isRemoved(e.to))
            continue;
        const bool dup = std::any_of(out.edges.begin(), out.edges.end(), [&e](const ChainEdgeView& o)
                                     { return o.from == e.from && o.to == e.to && o.port == e.port; });
        if (!dup)
            out.edges.push_back(e);
    }
    // WS-163 (c): sin los envíos que llegan a un bus, su Entrada era la columna 1 y la 0 queda vacía: se corre a la
    // izquierda.
    if (!out.nodes.empty())
    {
        const int minColumn =
            std::min_element(out.nodes.begin(), out.nodes.end(),
                             [](const ChainNodeView& a, const ChainNodeView& b) { return a.column < b.column; })
                ->column;
        if (minColumn > 0)
            for (auto& n : out.nodes)
                n.column -= minColumn;
    }
    int maxColumn = 0, maxRow = 0;
    for (auto& n : out.nodes)
    {
        if (n.kind == ChainNodeKind::Pre)
        {
            n.label = endOfChannelLabel();
            if (n.badge.empty())
                n.badge = outBadge;
        }
        if (n.kind == ChainNodeKind::Plugin || n.kind == ChainNodeKind::Sum || n.kind == ChainNodeKind::Pre)
        {
            n.inputs = static_cast<int>(std::count_if(out.edges.begin(), out.edges.end(), [&n](const ChainEdgeView& e)
                                                      { return e.to == n.id && e.port == InputPort::Main; }));
            if (n.kind == ChainNodeKind::Sum)
                n.label = i18n::tr("app.chain.node.sum", {{"count", n.inputs}});
        }
        maxColumn = std::max(maxColumn, n.column);
        maxRow = std::max(maxRow, n.row);
    }
    out.columnCount = out.nodes.empty() ? 0 : maxColumn + 1;
    out.rowCount = out.nodes.empty() ? 0 : maxRow + 1;
    return out;
}

bool hasJoin(const ChainNodeView& node) noexcept
{
    if (node.kind == ChainNodeKind::Sum)
        return true;
    return (node.kind == ChainNodeKind::Plugin || node.kind == ChainNodeKind::Pre) && node.inputs >= 2;
}

std::string joinCaption(const ChainState& state, const ChainNodeView& node)
{
    if (!hasJoin(node))
        return {};
    std::string text = i18n::tr("app.chain.join.branches", {{"count", node.inputs}});
    float pdc = 0.0f;
    for (const auto& e : state.edges)
        if (e.to == node.id && e.port == InputPort::Main)
            pdc = std::max(pdc, e.pdcDelayMs);
    if (pdc >= 0.05f)
        text = i18n::tr("app.chain.join.pdc",
                        {{"text", text}, {"pdc", formatNumberText(static_cast<double>(pdc), 1, true)}});
    return text;
}

IRect joinLabelRect(const ChainState& state, const ChainNodeBox& box, int height, bool overview) noexcept
{
    if (overview || height <= 0)
        return {};
    const auto* node = state.findNode(box.id);
    // El fin de canal lo dice dentro de su caja (línea de estado): arriba chocaría con la etiqueta del PDC del cable.
    if (node == nullptr || !hasJoin(*node) || node->kind == ChainNodeKind::Pre)
        return {};
    const int ctl = box.ctl > 0 ? box.ctl : std::max(box.rect.h / 2, 1);
    const int baseH = nodeBoxHeight(box.kind, ctl, box.tall); // WS-210: con módulo alto el alto base es 4 x ctl
    const double zoom = baseH > 0 ? static_cast<double>(box.rect.h) / baseH : 1.0;
    const int gap = static_cast<int>(std::lround(ctl * 1.5 * zoom)); // el hueco entre columnas
    const int top = box.rect.y - height - 1;
    if (top < 0)
        return {};
    if (box.kind == ChainNodeKind::Sum)
    {
        // Centrado sobre el punto y sin salir de su columna y los huecos a los lados (ahí no hay cajas).
        const int w = box.rect.w + 2 * gap - 8;
        return {box.rect.x + box.rect.w / 2 - w / 2, top, w, height};
    }
    return {box.rect.x, top, box.rect.w, height};
}

std::vector<bool> chooseCableLabels(const std::vector<CableLabelCandidate>& candidates,
                                    const std::vector<IRect>& obstacles)
{
    const auto clash = [](const IRect& a, const IRect& b)
    { return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h; };
    std::vector<std::size_t> order(candidates.size());
    for (std::size_t i = 0; i < order.size(); ++i)
        order[i] = i;
    std::stable_sort(order.begin(), order.end(),
                     [&](std::size_t a, std::size_t b) { return candidates[a].priority > candidates[b].priority; });
    std::vector<bool> keep(candidates.size(), false);
    std::vector<IRect> taken = obstacles;
    for (const auto i : order)
    {
        const auto& rect = candidates[i].rect;
        if (rect.w <= 0 || rect.h <= 0)
            continue;
        if (std::any_of(taken.begin(), taken.end(), [&](const IRect& other) { return clash(rect, other); }))
            continue;
        keep[i] = true;
        taken.push_back(rect);
    }
    return keep;
}

std::string inputSelectorText(const ChainNodeView& input)
{
    return input.badge.empty() ? i18n::tr("app.chain.node.input") : input.badge;
}

std::vector<std::string> inputSelectorForms(const ChainNodeView& input)
{
    std::vector<std::string> forms{inputSelectorText(input)};
    if (!input.badgeShort.empty() && input.badgeShort != forms.front())
        forms.push_back(input.badgeShort);
    return forms;
}

std::string routingShowReason()
{
    return keyShowReason();
}

std::vector<ChoiceEntry> inputPatchChoices(const RackState& rack, ChannelId channel, bool showMode)
{
    std::vector<ChoiceEntry> out;
    const auto* view = viewById(rack, channel);
    if (view == nullptr || view->bus)
        return out;
    const auto options = patchOptions(rack, *view, true);
    for (std::size_t i = 0; i < options.size(); ++i)
    {
        ChoiceEntry e;
        e.id = "patch:" + std::to_string(i);
        e.current = options[i].current;
        e.text = e.current ? i18n::tr("app.rack.route.current", {{"text", options[i].menuText}})
                           : options[i].menuText; // la vigente lleva marca
        if (showMode)
        {
            e.dimmed = true;
            e.reason = routingShowReason();
        }
        out.push_back(std::move(e));
    }
    return out;
}

std::optional<std::vector<int>> inputPatchPorts(const RackState& rack, ChannelId channel, const std::string& id)
{
    const auto* view = viewById(rack, channel);
    if (view == nullptr || view->bus || id.rfind("patch:", 0) != 0)
        return std::nullopt;
    const std::string number = id.substr(6);
    if (number.empty() || number.size() > 4 ||
        !std::all_of(number.begin(), number.end(), [](char ch) { return ch >= '0' && ch <= '9'; }))
        return std::nullopt;
    const auto options = patchOptions(rack, *view, true);
    const auto index = static_cast<std::size_t>(std::stoul(number));
    if (index >= options.size())
        return std::nullopt;
    return options[index].ports;
}

namespace
{
int widthOfInputs(std::vector<int> ports)
{
    ports.erase(std::remove_if(ports.begin(), ports.end(), [](int p) { return p < 1; }), ports.end());
    std::sort(ports.begin(), ports.end());
    ports.erase(std::unique(ports.begin(), ports.end()), ports.end());
    return ports.empty() ? 2 : static_cast<int>(ports.size()); // como `channelWidth` del motor: sin entradas, estéreo
}
} // namespace

std::string pluginsRestartNotice(int plugins, const std::string& channelName)
{
    const std::string name = channelName.empty() ? i18n::tr("app.chain.thisChannel") : channelName;
    return i18n::tr("app.chain.restart", {{"count", plugins}, {"name", name}});
}

InputWidthChange inputWidthChange(const RackState& rack, ChannelId channel, const std::vector<int>& ports)
{
    InputWidthChange r;
    const auto* view = viewById(rack, channel);
    if (view == nullptr || view->bus)
        return r;
    r.fromWidth = widthOfInputs(view->in);
    r.toWidth = widthOfInputs(ports);
    r.widthChanges = r.fromWidth != r.toWidth;
    r.plugins = static_cast<int>(view->slots.size());
    if (r.widthChanges && r.plugins > 0)
        r.notice = pluginsRestartNotice(r.plugins, view->name);
    return r;
}

// ---- La columna «Salida y envíos» (WS-163 b) ------------------------------------------------------------------------

std::string sendMissingShowReason()
{
    return i18n::tr("app.chain.send.missingShow");
}

std::string sendNeedsFaderNotice()
{
    return i18n::tr("app.chain.send.needsFader");
}

std::vector<SendRow> channelSendRows(const RackState& rack, ChannelId channel, bool showMode)
{
    std::vector<SendRow> rows;
    const auto* self = viewById(rack, channel);
    if (self == nullptr)
        return rows;
    for (std::size_t i = 0; i < rack.channels.size(); ++i)
    {
        const auto& bus = rack.channels[i];
        if (!bus.bus || bus.id == channel)
            continue; // nunca el propio canal
        // WS-166 (a): los grupos se eligen en «Va a», no con un fader de envío; pero un envío que ya suena nunca se
        // esconde (ADR-0013 decisión 7).
        if (bus.busRole == BusRole::Group && std::none_of(self->sends.begin(), self->sends.end(),
                                                          [&bus](const SendLine& s) { return s.toBus == bus.id; }))
            continue;
        SendRow row;
        row.bus = bus.id;
        row.position = static_cast<int>(i) + 1;
        row.busName = rackLabel(rack, i);
        row.from = channel;
        for (std::size_t k = 0; k < rack.channels.size(); ++k)
            if (rack.channels[k].id == channel)
                row.fromName = rackLabel(rack, k);
        const auto it = std::find_if(self->sends.begin(), self->sends.end(),
                                     [&bus](const SendLine& s) { return s.toBus == bus.id; });
        if (it != self->sends.end())
        {
            // Un envío que ya existe nunca se bloquea: su fader y su M son mezcla (valen con SHOW) y un bucle que ya
            // está creado no se esconde.
            row.send = it->id;
            row.gainDb = it->gainDb;
            row.mute = it->mute;
            row.pre = it->pre;
            row.tap = it->tap; // WS-166 (b): la toma publicada, no deducida de `pre`
        }
        else if (showMode)
        {
            row.locked = true;
            row.lockedReason = sendMissingShowReason();
        }
        else if (sendWouldLoop(rack, channel, bus.id))
        {
            row.locked = true;
            row.lockedReason = loopReason(rack, channel, bus.id);
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

BusReceives busReceives(const RackState& rack, ChannelId bus)
{
    BusReceives out;
    const auto* target = viewById(rack, bus);
    if (target == nullptr || !target->bus)
        return out;
    std::vector<std::string> parts;
    for (std::size_t i = 0; i < rack.channels.size(); ++i)
    {
        const auto& c = rack.channels[i];
        if (c.id == bus)
            continue;
        const auto it =
            std::find_if(c.sends.begin(), c.sends.end(), [bus](const SendLine& s) { return s.toBus == bus; });
        // WS-166 (a): en un grupo también cuentan los canales que salen por él (su nivel es su fader).
        const bool outTo = c.outBus == bus;
        if (it == c.sends.end() && !outTo)
            continue;
        ++out.channels;
        // «1 Voz −12» (sin ceros sobrantes) y «−∞» si el envío está cerrado.
        const double db = static_cast<double>(it != c.sends.end() ? it->gainDb : c.gainDb);
        parts.push_back(rackLabel(rack, i) + " " +
                        (db <= -60.0 ? std::string(kInfinityText) : formatNumberTrimText(db, 1)));
    }
    if (out.channels == 0)
    {
        out.title = i18n::tr("app.chain.receives.none");
        out.summary = i18n::tr("app.chain.receives.tapToSend");
        return out;
    }
    out.title = i18n::tr("app.chain.receives.title", {{"count", out.channels}});
    constexpr std::size_t kShown = 2;
    for (std::size_t i = 0; i < parts.size() && i < kShown; ++i)
        out.summary = i == 0 ? parts[i] : joinText(out.summary, parts[i]);
    if (parts.size() > kShown)
        out.summary = i18n::tr("app.chain.receives.more", {{"text", out.summary}, {"count", parts.size() - kShown}});
    return out;
}

std::vector<SendRow> busReceiveRows(const RackState& rack, ChannelId bus, bool showMode)
{
    std::vector<SendRow> rows;
    const auto* target = viewById(rack, bus);
    if (target == nullptr || !target->bus)
        return rows;
    for (const auto& c : rack.channels)
    {
        if (c.id == bus)
            continue;
        for (auto& row : channelSendRows(rack, c.id, showMode))
            if (row.bus == bus)
            {
                rows.push_back(std::move(row));
                break;
            }
    }
    return rows;
}

// ---- WS-166 (a): «Va a» con grupos
// ----------------------------------------------------------------------------------------

std::vector<RouteEntry> goesToEntries(const RackState& rack, ChannelId channel, bool showMode)
{
    auto entries = routeEntries(rack, channel, showMode);
    const auto* self = viewById(rack, channel);
    if (entries.empty() || self == nullptr)
        return entries;
    // Saliendo sólo por un grupo, «Sin salida» (patch vacío) no es la opción vigente: lo vigente es el grupo.
    const bool onGroup = self->outBus.isValid() && viewById(rack, self->outBus) != nullptr;
    if (onGroup && self->out.empty())
        for (auto& e : entries)
            e.current = false;
    bool first = true;
    for (std::size_t i = 0; i < rack.channels.size(); ++i)
    {
        const auto& bus = rack.channels[i];
        if (!bus.bus || bus.id == channel)
            continue;
        const bool current = self->outBus == bus.id;
        if (bus.busRole != BusRole::Group && !current)
            continue; // los buses de efecto se alimentan con envíos; el que suena nunca se esconde
        RouteEntry e;
        e.kind = RouteEntry::Kind::Group;
        e.group = bus.id;
        e.id = "group:" + std::to_string(bus.id.value);
        e.text = "\xE2\x86\x92 " + rackLabel(rack, i); // «→ 6 Batería»
        e.current = current;
        e.separatorBefore = first;
        first = false;
        if (showMode)
        {
            e.dimmed = true;
            e.reason = routeShowReason();
        }
        else if (!current && sendWouldLoop(rack, channel, bus.id))
        {
            e.dimmed = true;
            e.reason = loopReason(rack, channel, bus.id);
        }
        entries.push_back(std::move(e));
    }
    RouteEntry created;
    created.kind = RouteEntry::Kind::NewGroup;
    created.id = "group:new";
    created.text = i18n::tr("app.chain.route.newGroup");
    created.separatorBefore = first;
    if (showMode)
    {
        created.dimmed = true;
        created.reason = routeShowReason();
    }
    else if (!canAddOne(rack.limits.channels, static_cast<int>(rack.channels.size())))
    {
        created.dimmed = true;
        created.reason =
            i18n::tr("app.chain.route.freeLimit", {{"used", rack.channels.size()}, {"max", rack.limits.channels}});
    }
    entries.push_back(std::move(created));
    return entries;
}

CommandResult applyGoesTo(IRackSource& source, ChannelId channel, const RouteEntry& entry,
                          const std::string& newGroupName)
{
    switch (entry.kind)
    {
    case RouteEntry::Kind::Physical:
        return applyRoute(source, channel, entry.ports);
    case RouteEntry::Kind::Group:
    {
        const auto& rack = source.state();
        const auto* self = viewById(rack, channel);
        if (self == nullptr)
            return CommandResult::NotFound;
        if (self->outBus == entry.group && self->out.empty())
            return CommandResult::NoChange; // ya sale sólo por ese grupo
        return source.setChannelOutBus(channel, entry.group);
    }
    case RouteEntry::Kind::NewGroup:
        return source.addGroupFrom(channel, newGroupName);
    }
    return CommandResult::Invalid;
}

std::string proposedGroupName(const RackState& rack)
{
    int n = 1;
    for (const auto& c : rack.channels)
        if (c.bus && c.busRole == BusRole::Group)
            ++n;
    const auto taken = [&](const std::string& name)
    {
        return std::any_of(rack.channels.begin(), rack.channels.end(),
                           [&](const ChannelView& c) { return c.name == name; });
    };
    const auto nameFor = [](int number) { return i18n::tr("app.default.group", {{"n", number}}); };
    while (taken(nameFor(n)))
        ++n;
    return nameFor(n);
}

std::string groupNameProblem(const RackState& rack, const std::string& name)
{
    if (auto problem = channelNameProblem(name); !problem.empty()) // vacío, más de 40 caracteres, control
        return problem;
    const auto first = name.find_first_not_of(" \t");
    const auto last = name.find_last_not_of(" \t");
    const auto trimmed = name.substr(first, last - first + 1);
    if (std::any_of(rack.channels.begin(), rack.channels.end(),
                    [&](const ChannelView& c) { return c.name == trimmed; }))
        return i18n::tr("app.chain.group.exists", {{"name", trimmed}});
    return {};
}

std::vector<GroupMember> groupMembers(const RackState& rack, ChannelId bus)
{
    std::vector<GroupMember> out;
    for (std::size_t i = 0; i < rack.channels.size(); ++i)
    {
        const auto& c = rack.channels[i];
        if (c.id == bus || c.outBus != bus)
            continue;
        out.push_back({c.id, rackLabel(rack, i), c.gainDb});
    }
    return out;
}

std::string groupMembersText(const RackState& rack, ChannelId bus)
{
    const auto members = groupMembers(rack, bus);
    if (members.empty())
        return {};
    std::string list;
    for (std::size_t i = 0; i < members.size(); ++i)
    {
        const std::string item = members[i].label + " " + formatDbUnitText(static_cast<double>(members[i].gainDb));
        list = i == 0 ? item : joinText(list, item);
    }
    return i18n::tr("app.chain.group.members", {{"members", list}});
}

PaLatency paLatencyWithGroups(const ChainState& state, const std::vector<LatencyHop>& groups)
{
    PaLatency out;
    if (groups.empty() || (!state.pathLatencyKnown && state.totalLatencyMs <= 0.0f))
    {
        out.text = paLatencyText(state);
        return out;
    }
    float total = state.totalLatencyMs;
    out.detail = state.name + " " + formatMsValueText(static_cast<double>(state.totalLatencyMs));
    for (const auto& hop : groups)
    {
        total += hop.ms;
        out.detail += " + " + hop.name + " " + formatMsValueText(static_cast<double>(hop.ms));
    }
    out.detail += " = " + formatMsValueText(static_cast<double>(total));
    out.text = i18n::tr("app.chain.toPa", {{"latency", latencyTextFor(state, total)}});
    return out;
}

void applyBusReceives(ChainState& state, const BusReceives& receives)
{
    if (!state.valid || !state.isBus)
        return;
    for (auto& n : state.nodes)
        if (n.kind == ChainNodeKind::Input)
        {
            n.label = receives.title;
            n.badge = receives.summary;
        }
}

BusWithPluginRequest effectBusRequest(const RackState& rack, ChannelId from, const PluginDescription& plugin)
{
    BusWithPluginRequest request;
    request.name = proposedBusName(rack, pluginFamily(plugin.category, plugin.ref.name), plugin.ref.name);
    request.width = 2;
    request.plugin = plugin.ref;
    request.from = from;
    request.createSend = false; // ADR-0013 decisión 2: el envío nace al soltar el fader de la fila del bus nuevo
    request.pre = false;
    request.gainDb = kNewSendClosedDb;
    request.mute = false;
    return request;
}

std::string effectBusButtonText()
{
    return i18n::tr("app.chain.effectBus.button");
}

std::string effectBusShowReason()
{
    return i18n::tr("app.chain.effectBus.showLocked");
}

std::string effectBusCreatedText(const std::string& busName)
{
    return i18n::tr("app.chain.effectBus.created", {{"name", busName}});
}

std::vector<KeyRow> channelKeyRows(const RackState& rack, ChannelId channel)
{
    std::vector<KeyRow> rows;
    const auto* self = viewById(rack, channel);
    if (self == nullptr)
        return rows;
    for (const auto& send : self->sends)
    {
        if (!send.toSidechain.isValid())
            continue;
        std::string plugin = "?";
        std::string owner;
        for (std::size_t i = 0; i < rack.channels.size(); ++i)
            for (const auto& slot : rack.channels[i].slots)
                if (slot.id == send.toSidechain)
                {
                    plugin = slot.label;
                    owner = rackLabel(rack, i);
                }
        KeyRow row;
        row.send = send.id;
        row.plugin = send.toSidechain;
        row.text = owner.empty() ? i18n::tr("app.chain.key.rowTarget", {{"plugin", plugin}})
                                 : i18n::tr("app.chain.key.rowTargetIn", {{"plugin", plugin}, {"owner", owner}});
        rows.push_back(std::move(row));
    }
    return rows;
}

std::string paLatencyText(const ChainState& state)
{
    if (!state.pathLatencyKnown && state.totalLatencyMs <= 0.0f)
        return i18n::tr("app.chain.toPa.noData");
    return i18n::tr("app.chain.toPa", {{"latency", latencyTextFor(state, state.totalLatencyMs)}});
}

std::string routeCellValue(const ChainState& state)
{
    for (const auto& n : state.nodes)
        if (n.kind == ChainNodeKind::Pre)
            return n.badge.empty() ? std::string("\xE2\x80\x94") : n.badge;
    return "\xE2\x80\x94";
}

std::string routeCellText(const ChainState& state)
{
    return i18n::tr("app.chain.route.cell", {{"route", routeCellValue(state)}});
}

std::optional<float> parseLevelText(const std::string& text)
{
    std::string t;
    for (std::size_t i = 0; i < text.size();)
    {
        const auto c = static_cast<unsigned char>(text[i]);
        if (text.compare(i, 3, "\xE2\x88\x92") == 0) // «−» (signo menos)
        {
            t += '-';
            i += 3;
        }
        else if (text.compare(i, 3, "\xE2\x88\x9E") == 0) // «∞»
        {
            t += "inf";
            i += 3;
        }
        else if (c == ',')
        {
            t += '.';
            ++i;
        }
        else if (std::isspace(c) != 0)
            ++i;
        else
        {
            t += static_cast<char>(std::tolower(c));
            ++i;
        }
    }
    if (t.size() >= 2 && t.compare(t.size() - 2, 2, "db") == 0)
        t.erase(t.size() - 2);
    if (t == "-inf")
        return kMinDb;
    if (t.empty())
        return std::nullopt;
    std::size_t digits = 0, dots = 0;
    for (std::size_t i = 0; i < t.size(); ++i)
    {
        const char c = t[i];
        if (c >= '0' && c <= '9')
            ++digits;
        else if (c == '.')
            ++dots;
        else if (!((c == '-' || c == '+') && i == 0))
            return std::nullopt;
    }
    if (digits == 0 || dots > 1)
        return std::nullopt;
    const double value = std::strtod(t.c_str(), nullptr);
    if (!(value == value) || value < static_cast<double>(kMinDb) - 0.05 || value > static_cast<double>(kMaxDb) + 0.05)
        return std::nullopt;
    return clampDb(static_cast<float>(value));
}

std::string levelEntryHelpText()
{
    return i18n::tr("app.chain.level.help");
}

int chainSideWidth(Density density) noexcept
{
    return density == Density::Touch ? 360 : 300;
}

int minCanvasWidth(Density density) noexcept
{
    const int ctl = controlHeight(density);
    // Lo que mide `computeChainGeometry` con dos columnas de plugin: dos márgenes, dos cajas y un hueco entre columnas.
    return 2 * ctl + 2 * nodeBoxWidth(ChainNodeKind::Plugin, ctl) + ctl * 3 / 2;
}

ChainWidthSplit splitChainWidth(int totalWidth, Density density, bool panelOpen)
{
    const int gap = metricsFor(density).gap;
    ChainWidthSplit split;
    split.column = chainSideWidth(density) + gap;
    split.panel = panelOpen ? chainSideWidth(density) + gap : 0;
    const int both = totalWidth - split.column - split.panel;
    if (panelOpen && both < minCanvasWidth(density))
    {
        split.coversColumn = true; // el panel de selección tapa la columna mientras está abierto
        split.canvas = std::max(0, totalWidth - split.column);
    }
    else
        split.canvas = std::max(0, both);
    return split;
}

std::string chainTitle(const ChainState& state)
{
    // WS-142 (decisión del proyecto, 2026-11-11): el formato de la pestaña del canal activo del panel de plugin, «2 ·
    // Bajo DI» (numero del Rack + nombre), sin «Canal»/«Bus», sin id de sesion y sin el motivo del grafo (que pasa al
    // inspector, `chainShapeNote`).
    return joinText(std::to_string(state.position), state.name);
}

std::string chainDiagnosticTitle(const ChainState& state)
{
    // WS-044 (b): el id de sesion del canal ("ch3"), el mismo que ve el protocolo; sólo para el informe de diagnostico.
    // Informe de diagnóstico: sólo español (ADR-0019 §11); lo lee el soporte, no sigue el idioma de la interfaz.
    std::string t =
        std::string(state.isBus ? "Bus ch" : "ch") + std::to_string(state.channel.value) + " \xC2\xB7 " + state.name;
    if (state.shape != ChannelShape::Linear)
        t += " \xC2\xB7 forma: " + state.shapeReason;
    return t;
}

std::string chainShapeNote(const ChainState& state)
{
    if (state.shape == ChannelShape::Linear)
        return {};
    // WS-200: sin jerga («grafo», «nodos propios», «no es una cadena»); dice qué tiene el canal y dónde se edita.
    return i18n::tr("app.chain.shapeNote", {{"shape", state.shapeReason}});
}

std::string gainText(float db)
{
    return formatDbUnitText(static_cast<double>(db)); // WS-140
}

std::string latencyEstimateText(float ms)
{
    return i18n::tr("app.chain.latency.estimated", {{"ms", formatMsValueText(static_cast<double>(ms))}});
}

std::string latencyReportedText(float ms)
{
    return i18n::tr("app.chain.latency.engine", {{"ms", formatMsValueText(static_cast<double>(ms))}});
}

std::string latencyTextFor(const ChainState& state, float ms)
{
    return state.latencyFromEngine ? latencyReportedText(ms) : latencyEstimateText(ms);
}

std::string outputLatencyCaption(const ChainState& state)
{
    // LA cifra de la latencia del canal (la usan la cabecera del nodo de salida y el rótulo de la esquina): con la
    // latencia por ruta conocida, el total del canal; sin ella, sólo si el motor informa de algo; si no, no hay dato.
    if (!state.pathLatencyKnown && !(state.totalLatencyMs > 0.0f))
        return {};
    return formatMsValueText(static_cast<double>(state.totalLatencyMs));
}

std::string outputLatencyQualifier(const ChainState& state)
{
    if (outputLatencyCaption(state).empty())
        return {};
    if (!state.pathLatencyKnown)
        return i18n::tr("app.chain.latency.qualifier.engine");
    return i18n::tr(state.latencyFromEngine ? "app.chain.latency.qualifier.engine"
                                            : "app.chain.latency.qualifier.estimated");
}

std::string outputLatencyWithQualifier(const ChainState& state)
{
    const auto figure = outputLatencyCaption(state);
    if (figure.empty())
        return {};
    const bool engine = !state.pathLatencyKnown || state.latencyFromEngine;
    return i18n::tr(engine ? "app.chain.latency.engine" : "app.chain.latency.estimated", {{"ms", figure}});
}

std::string LabelValueText::text() const
{
    if (!hasLabel())
        return value;
    return label + colon + " " + value + (note.empty() ? std::string() : " " + note);
}

LabelValueText routeLatencyLine(const ChainState& state, NodeId selected)
{
    const auto line = [](std::string label, std::string value, std::string note = {})
    {
        LabelValueText out;
        out.label = std::move(label);
        out.colon = i18n::tr("app.chain.labelSep");
        out.value = std::move(value);
        out.note = std::move(note);
        return out;
    };
    const auto qualifier = [](bool fromEngine)
    { return i18n::tr(fromEngine ? "app.chain.latency.qualifier.engine" : "app.chain.latency.qualifier.estimated"); };
    // WS-060 (a): con el informe `latency` del motor se enseña la ruta acumulada y, en el canal, el PDC que se le
    // añade.
    const auto hasPdc = [&] { return state.latencyFromEngine && state.compensationMs >= 0.05f; };
    if (const auto* n = state.findNode(selected))
    {
        if (state.pathLatencyKnown)
            return line(i18n::tr("app.chain.latency.label.route", {{"name", n->label}}),
                        formatMsValueText(static_cast<double>(n->pathLatencyMs)), qualifier(state.latencyFromEngine));
        // El motor aún no publica la latencia por ruta (WS-056): sólo se enseña lo que sí informa.
        if (n->kind == ChainNodeKind::Plugin && n->latencySamples > 0)
            return line(i18n::tr("app.chain.latency.label.node", {{"name", n->label}}),
                        formatMsValueText(static_cast<double>(n->latencyMs)), qualifier(true));
        return line(i18n::tr("app.chain.latency.label.routeNoData"), i18n::tr("app.chain.latency.noData"));
    }
    // la cifra es la de `outputLatencyCaption`; aquí sólo se le compone el calificativo y el PDC
    const auto figure = outputLatencyCaption(state);
    const auto label = i18n::tr("app.chain.latency.label.channel");
    if (figure.empty())
        return line(label, i18n::tr("app.chain.latency.noData"));
    const auto note = outputLatencyQualifier(state);
    if (state.pathLatencyKnown && hasPdc())
        return line(label, figure,
                    i18n::tr("app.chain.latency.pdcNote",
                             {{"qualifier", note},
                              {"pdc", formatNumberText(static_cast<double>(state.compensationMs), 1, true)}}));
    return line(label, figure, note);
}

std::string routeLatencyText(const ChainState& state, NodeId selected)
{
    return routeLatencyLine(state, selected).text();
}

std::string tapText(bool pre)
{
    return i18n::tr(pre ? "app.chain.tap.pre" : "app.chain.tap.post");
}

std::string kindText(ChainNodeKind kind)
{
    switch (kind)
    {
    case ChainNodeKind::Input:
        return i18n::tr("app.chain.kind.input");
    case ChainNodeKind::External:
        return i18n::tr("app.chain.kind.external");
    case ChainNodeKind::Plugin:
        return i18n::tr("app.chain.kind.plugin");
    case ChainNodeKind::Sum:
        return i18n::tr("app.chain.kind.sum");
    case ChainNodeKind::Send:
        return i18n::tr("app.chain.kind.send");
    case ChainNodeKind::Pre:
        return i18n::tr("app.chain.kind.output"); // WS-163 (a): el fin de canal («Fader ▸»); antes «PRE»; WS-214:
                                                  // «SALIDA» (antes «FIN»)
    case ChainNodeKind::Trim:
        return i18n::tr("app.chain.kind.fader");
    case ChainNodeKind::Output:
        return i18n::tr("app.chain.kind.output");
    }
    return {};
}

// ---- Cadena v2 (WS-080) ---------------------------------------------------------------------------------------------

NodeVisual nodeVisual(ChainNodeKind kind) noexcept
{
    switch (kind)
    {
    case ChainNodeKind::Input:
    case ChainNodeKind::Output:
        return {Icon::Io, true};
    case ChainNodeKind::External:
    case ChainNodeKind::Send:
        return {Icon::Send, true};
    case ChainNodeKind::Sum:
        return {Icon::Sum, true};
    case ChainNodeKind::Pre:
        return {Icon::Io, true}; // WS-163 (a): el fin de canal lleva el icono de entrada/salida
    case ChainNodeKind::Trim:
        return {Icon::GenericUi, true};
    case ChainNodeKind::Plugin:
        break;
    }
    return {Icon::Plugins, false};
}

namespace
{
/// Objetivo táctil (sin zoom) de un nodo: el que guarda la geometría, o la mitad del alto si no lo trae.
int controlOf(const ChainNodeBox& box) noexcept
{
    return box.ctl > 0 ? box.ctl : std::max(box.rect.h / 2, 1);
}

/// Objetivo táctil con el zoom aplicado (WS-210): el que guarda la geometría o, sin él, la mitad del alto como antes.
/// Con módulos altos la mitad del alto serían dos objetivos, por eso la geometría lo rellena.
int unitOf(const ChainNodeBox& box) noexcept
{
    return box.unit > 0 ? box.unit : std::max(box.rect.h / 2, 1);
}
} // namespace

IRect nodeBypassRect(const ChainNodeBox& box, bool overview) noexcept
{
    if (overview || box.kind != ChainNodeKind::Plugin)
        return {};
    const int ctl = controlOf(box);
    // Justo tras el carril del puerto de entrada (media zona de `ctl`): no solapa su zona táctil.
    return {box.rect.x + ctl / 2, box.rect.y, ctl, box.rect.h};
}

IRect nodeKeyRect(const ChainNodeBox& box, bool overview) noexcept
{
    if (overview || box.kind != ChainNodeKind::Plugin)
        return {};
    return box.keyCell;
}

IRect nodeEyeRect(const ChainNodeBox& box, bool overview) noexcept
{
    if (overview || box.kind != ChainNodeKind::Plugin || box.menuButton.empty())
        return {};
    // Columna derecha del módulo: «...» arriba y el ojo debajo, hasta el borde inferior del nodo.
    const IRect m = box.menuButton;
    // WS-226: «...» y el ojo se reparten el alto (también con módulo alto): el ojo llega hasta el borde inferior.
    return {m.x, m.y + m.h, m.w, std::max(box.rect.bottom() - (m.y + m.h), 0)};
}

ChainNodeParts nodeParts(const ChainNodeBox& box, bool overview) noexcept
{
    ChainNodeParts p;
    if (box.kind == ChainNodeKind::Sum)
        return p; // WS-163 (a): la unión ⊕ es un punto: sin banda, título ni detalle (su rótulo lo da `joinLabelRect`)
    const IRect r = box.rect;
    const int ctl = controlOf(box);
    const int u = unitOf(box);                   // el objetivo táctil de la densidad, ya con el zoom
    const int inset = u / 2 + 4;                 // la media zona de entrada
    const int rightEdge = r.right() - u / 2 - 2; // la media zona de salida
    if (overview)
    {
        const int ox = r.x + 8;
        const int quarter = std::max(r.h / 2, 1);
        p.title = {ox, r.y + 2, std::max(rightEdge - ox, 10), quarter - 2};
        p.meta = {ox, r.y + quarter, std::max(rightEdge - ox, 10), quarter - 2};
        return p;
    }
    (void)inset;
    // WS-210: con módulo alto el alto es el doble pero los textos y el medidor miden lo de siempre (`hh` = alto de un
    // módulo normal con este zoom).
    const int hh = box.tall ? 2 * u : r.h;
    const int bar = std::max(hh / 22, 3); // medidor: 4 px en Normal
    const int titleH = std::max(hh / 4, 16);
    const int metaH = std::max(hh * 3 / 16, 13);
    if (box.kind == ChainNodeKind::Plugin)
    {
        const IRect byp = nodeBypassRect(box, false);
        const IRect eye = nodeEyeRect(box, false);
        const int railR = ctl / 2;
        p.module = {byp.x, r.y, r.right() - railR - byp.x, r.h};
        p.bypass = byp;
        const int menuX = box.menuButton.empty() ? r.right() - railR : box.menuButton.x;
        p.name = {byp.right(), r.y, std::max(menuX - byp.right(), 1), r.h};
        p.eye = eye;
        const int pad = std::max(ctl / 5, 6);
        const int tx = p.name.x + pad;
        const int tw = std::max(p.name.w - 2 * pad, 10);
        p.meter = {p.name.x + 1, r.bottom() - bar - 2, std::max(p.name.w - 2, 1), bar};
        p.key = nodeKeyRect(box, false);
        if (box.tall)
        {
            // WS-210: módulo alto. De arriba abajo: título, meta, la miniatura (o el dibujo de familia), la línea de
            // estado (sólo sin celda «KEY»: la key ya la dice la celda), el medidor y, abajo, la celda «KEY». Nada se
            // solapa: la miniatura llega hasta donde empieza lo de debajo.
            p.title = {tx, r.y + std::max(hh / 9, 6), tw, titleH};
            p.meta = {tx, p.title.bottom() + 1, tw, metaH};
            int floor = r.bottom();
            if (!p.key.empty())
            {
                p.meter = {p.name.x + 1, p.key.y - bar, std::max(p.name.w - 2, 1), bar};
                floor = p.meter.y;
            }
            else
            {
                const int statusH = std::max(metaH, 12);
                p.status = {tx, p.meter.y - 2 - statusH, tw, statusH};
                floor = p.status.y;
            }
            const int top = p.meta.bottom() + 4;
            p.identity = {tx, top, tw, std::max(floor - 3 - top, 12)};
            return p;
        }
        if (!p.key.empty())
        {
            // WS-204: con la celda «KEY» abajo (un objetivo táctil de alto), el nombre y la meta ocupan la mitad de
            // arriba y el medidor pasa a su borde superior (la celda lo taparía); no hay sitio para la miniatura ni la
            // línea de estado (el estado ya lo dicen la celda ON/BYP y la meta, y la key la propia celda).
            p.title = {tx, r.y + 1, tw, titleH};
            p.meta = {tx, p.title.bottom() + 1, tw, metaH};
            p.meter = {p.name.x + 1, p.key.y - bar, std::max(p.name.w - 2, 1), bar};
            return p;
        }
        p.title = {tx, r.y + std::max(r.h / 9, 6), tw, titleH};
        p.meta = {tx, p.title.bottom() + 1, tw, metaH};
        // La miniatura de trazo va abajo a la derecha de la celda del nombre; el estado, a su izquierda.
        const int sw = std::min(ctl, tw / 2);
        const int sy = p.meta.bottom() + 3;
        const int sh = std::clamp(p.meter.y - 4 - sy, 12, std::max(sw * 3 / 5, 12));
        p.identity = {tx + tw - sw, sy, sw, sh};
        p.status = {tx, p.meta.bottom() + 2, std::max(tw - sw - 4, 10), std::max(metaH, 12)};
        return p;
    }
    // Resto de nodos: banda con el símbolo y el tipo, y debajo el nombre y el detalle.
    const int headH = ctl * 2 / 3 + 1;
    const int headRight = box.menuButton.empty() ? r.right() : box.menuButton.x;
    p.header = {r.x, r.y, std::max(headRight - r.x, 1), headH};
    const int pad = ctl / 2 + 4; // tras la media zona de entrada: ni el símbolo ni el texto pisan el puerto
    const int side = std::max(headH * 11 / 20, 14);
    p.identity = {r.x + pad, r.y + (headH - side) / 2, side, side};
    const int textRight = (box.menuButton.empty() ? r.right() - ctl / 2 : box.menuButton.x) - 6;
    p.kind = {p.identity.right() + 6, r.y, std::max(textRight - p.identity.right() - 6, 1), headH};
    const int tw = std::max(textRight - (r.x + pad), 10);
    p.title = {r.x + pad, r.y + headH + 4, tw, titleH};
    p.meta = {r.x + pad, p.title.bottom() + 1, tw, metaH};
    p.status = {r.x + pad, p.meta.bottom(), tw, std::max(r.bottom() - 2 - p.meta.bottom(), 10)};
    return p;
}

CableKind cableKindFor(const ChainState& state, const ChainEdgeView& edge)
{
    if (edge.port == InputPort::Sidechain)
        return CableKind::Key;
    for (const NodeId id : {edge.from, edge.to})
        if (const auto* n = state.findNode(id); n != nullptr && n->kind == ChainNodeKind::Plugin && n->shownBypass())
            return CableKind::Bypassed;
    return edge.fixed ? CableKind::Fixed : CableKind::Main;
}

CableStroke cableStrokeFor(CableKind kind, bool selected) noexcept
{
    CableStroke s;
    switch (kind)
    {
    case CableKind::Main:
        s.width = 3.0f;
        break;
    case CableKind::Fixed:
        s.width = 2.0f;
        break;
    case CableKind::Key:
        s.width = 3.0f;
        s.dashed = true;
        s.dash = 9.0f;
        s.gap = 6.0f;
        break;
    case CableKind::Bypassed:
        s.width = 3.0f;
        s.dashed = true;
        s.dash = 6.0f;
        s.gap = 5.0f;
        break;
    }
    if (selected)
    {
        s.width += 2.0f;
        if (kind == CableKind::Bypassed) // seleccionado en bypass: continuo, para no confundirlo con el cable en bypass
            s.dashed = false;
    }
    return s;
}

NodeStatus nodeStatus(const ChainState& state, const ChainNodeView& node)
{
    NodeStatus s;
    const auto add = [&](const std::string& text, NodeChip chip, bool ledWord = false)
    {
        s.text = s.text.empty() ? text : joinText(s.text, text);
        if (!ledWord) // BYPASS y FALTA ya los dicen el LED y el nombre tachado
            s.detail = s.detail.empty() ? text : joinText(s.detail, text);
        if (s.chip == NodeChip::None || s.chip == NodeChip::Sidechain || s.chip == NodeChip::SidechainIn)
            s.chip = chip;
    };
    if (node.kind == ChainNodeKind::Plugin)
    {
        if (node.missing)
            add(i18n::tr("app.chain.status.missing"), NodeChip::Missing, true);
        if (node.shownBypass())
            add(i18n::tr("app.chain.slot.bypassLabel"), NodeChip::Bypass, true);
        if (!node.badge.empty())
            add(node.badge, NodeChip::SidechainIn);
        // WS-200: sin chip «SC» cuando no hay key conectada («admite key» no es «tiene key»); con key, el distintivo
        // «KEY <- 3 Bombo» dice de dónde viene.
    }
    else if (node.kind == ChainNodeKind::Send)
    {
        if (const auto* send = state.findSend(node.id); send != nullptr && send->mute)
            add(i18n::tr("app.chain.status.mute"), NodeChip::SendMute);
    }
    else if (node.kind == ChainNodeKind::Pre)
    {
        // WS-163 (a): el fin de canal con dos o más ramas dice «2 ramas · PDC +1,4 ms» en su línea de estado.
        if (const auto caption = joinCaption(state, node); !caption.empty())
            add(caption, NodeChip::None);
    }
    return s;
}

NodeMeta nodeMeta(const ChainState& state, const ChainNodeView& node)
{
    NodeMeta m;
    switch (node.kind)
    {
    case ChainNodeKind::Plugin:
    {
        const std::string base = node.format.empty() ? kindText(node.kind) : node.format;
        const std::string latency = formatMsValueText(static_cast<double>(node.latencyMs)); // WS-140
        std::string latencyNoUnit = latency;
        if (latencyNoUnit.size() > 3 && latencyNoUnit.compare(latencyNoUnit.size() - 3, 3, " ms") == 0)
            latencyNoUnit.resize(latencyNoUnit.size() - 3);
        m.withoutRoute = joinText(base, latency);
        m.withoutUnit = joinText(base, latencyNoUnit);
        m.full = m.withoutRoute;
        m.detail = node.format.empty() ? latency : m.withoutRoute;
        if (state.latencyFromEngine && state.pathLatencyKnown) // WS-060 (a): la ruta acumulada que da el motor
        {
            const std::string path =
                i18n::tr("app.chain.meta.path", {{"ms", formatMsValueText(static_cast<double>(node.pathLatencyMs))}});
            m.full = joinText(m.withoutRoute, path);
            m.detail = node.format.empty() ? joinText(latency, path) : m.full;
        }
        return m;
    }
    case ChainNodeKind::Send:
        m.full = kindText(node.kind);
        if (const auto* send = state.findSend(node.id))
        {
            m.detail = joinText(tapText(send->pre), gainText(send->gainDb));
            m.full = joinText(m.full, m.detail);
        }
        break;
    case ChainNodeKind::Input:
    case ChainNodeKind::Output:
    case ChainNodeKind::Pre: // WS-163 (a): el fin de canal dice por qué puerto sale el canal
        // WS-200: el puerto a la vista («Ent 2», «Sal 1-2», con «no disponible» si el dispositivo no lo tiene).
        m.full = node.badge.empty() ? kindText(node.kind) : joinText(kindText(node.kind), node.badge);
        m.detail = node.badge;
        break;
    default:
        m.full = kindText(node.kind);
        break;
    }
    m.withoutRoute = m.withoutUnit = m.full;
    return m;
}

std::string nodeMetaText(const ChainState& state, const ChainNodeView& node)
{
    return nodeMeta(state, node).full;
}

std::string nodeGlyph(const ChainNodeView& node)
{
    return glyphText(node.label, node.vendor);
}

void enrichChainNodes(ChainState& state, std::span<const PluginDescription> catalog, const ChannelView* channel,
                      int inputsAvailable, int outputsAvailable)
{
    if (channel == nullptr)
        return;
    for (auto& node : state.nodes)
    {
        // WS-200: la entrada y la salida del canal dicen su puerto (lectura; cambiarlo es WS-163), con el rótulo «no
        // disponible» de WS-196 si el dispositivo no lo tiene. Se reutilizan los textos del Rack y de Canales.
        if (node.kind == ChainNodeKind::Input)
        {
            node.badge = sourceCaption(*channel, inputsAvailable);
            node.badgeShort = sourceCaption(*channel); // sin el «no disponible» (WS-308: una forma por clave)
            continue;
        }
        if (node.kind == ChainNodeKind::Output)
        {
            node.badge = outputCaption(channel->out);
            node.badgeShort = node.badge;
            if (const auto missing = unavailableText(channel->out, outputsAvailable); !missing.empty())
                node.badge = joinText(node.badge, missing);
            continue;
        }
        if (node.kind != ChainNodeKind::Plugin)
            continue;
        for (const auto& slot : channel->slots)
        {
            if (slot.id != node.plugin)
                continue;
            node.thumbnailRevision = slot.thumbnail.revision;
            if (node.vendor.empty())
                node.vendor = slot.vendor;
            if (node.format.empty())
                node.format = slot.format;
            if (!slot.uid.empty())
                for (const auto& entry : catalog)
                    if (entry.ref.uid == slot.uid && toString(entry.ref.format) == slot.format)
                    {
                        node.family =
                            pluginFamily(entry.category, entry.ref.name.empty() ? node.label : entry.ref.name);
                        break;
                    }
            break;
        }
    }
}

std::string armedBarText(const ChainState& state, NodeId source)
{
    const auto* n = state.findNode(source);
    const std::string name = n != nullptr ? n->label : i18n::tr("app.chain.armed.output");
    return i18n::tr("app.chain.armed.bar", {{"name", name}});
}

std::string armedText(const ChainState& state, NodeId source)
{
    const auto* n = state.findNode(source);
    const std::string name = n != nullptr ? n->label : i18n::tr("app.chain.armed.output");
    return i18n::tr("app.chain.armed.text", {{"name", name}});
}

int pinchSteps(double& accumulated, double factor) noexcept
{
    if (!(factor > 0.0) || !std::isfinite(factor))
        return 0;
    accumulated *= factor;
    if (accumulated >= kPinchStep)
    {
        accumulated = 1.0;
        return +1;
    }
    if (accumulated <= 1.0 / kPinchStep)
    {
        accumulated = 1.0;
        return -1;
    }
    return 0;
}

// ---- WS-166 (b): toma del envío
// ----------------------------------------------------------------------------------------------

std::string sendTapShowReason()
{
    return routingShowReason();
}

std::string sendTapText(const ChainState& chain, const SendTap& tap)
{
    switch (tap.kind)
    {
    case SendTap::Kind::Trim:
        return i18n::tr("app.chain.tap.end");
    case SendTap::Kind::Pre:
        return i18n::tr("app.chain.tap.endPre");
    case SendTap::Kind::Input:
        return i18n::tr("app.chain.tap.input");
    case SendTap::Kind::Plugin:
        for (const auto& n : chain.nodes)
            if (n.kind == ChainNodeKind::Plugin && n.plugin == tap.plugin)
                return i18n::tr("app.chain.tap.afterPlugin", {{"name", n.label}});
        return i18n::tr("app.chain.tap.afterPluginGone");
    case SendTap::Kind::Node:
        if (const auto* n = chain.findNode(tap.node); n != nullptr && n->kind == ChainNodeKind::Sum)
            return i18n::tr("app.chain.tap.afterNode", {{"name", n->label}});
        return i18n::tr("app.chain.tap.afterNodeGone");
    }
    return {};
}

std::vector<ChoiceEntry> sendTapEntries(const ChainState& chain, const SendTap& current, bool showMode)
{
    std::vector<ChoiceEntry> out;
    const auto add = [&](std::string id, std::string text, bool isCurrent, std::string why)
    {
        ChoiceEntry e;
        e.id = std::move(id);
        e.text = std::move(text);
        e.current = isCurrent;
        if (showMode)
        {
            e.dimmed = true; // la toma es routing: con SHOW se ve atenuada y tocarla explica por qué
            e.reason = sendTapShowReason();
        }
        else if (!why.empty())
        {
            e.dimmed = true;
            e.reason = std::move(why);
        }
        out.push_back(std::move(e));
    };
    add("tap:out", i18n::tr("app.chain.tap.end"), current.classic(), {});
    // De la salida hacia la entrada: las uniones y los plugins por columna descendente (a igual columna, por fila).
    std::vector<const ChainNodeView*> nodes;
    for (const auto& n : chain.nodes)
        if (n.kind == ChainNodeKind::Plugin || n.kind == ChainNodeKind::Sum)
            nodes.push_back(&n);
    std::stable_sort(nodes.begin(), nodes.end(), [](const ChainNodeView* a, const ChainNodeView* b)
                     { return a->column != b->column ? a->column > b->column : a->row < b->row; });
    for (const auto* n : nodes)
    {
        if (n->kind == ChainNodeKind::Sum)
            add("tap:nd:" + std::to_string(nodeNumber(n->id)),
                i18n::tr("app.chain.tap.afterNode", {{"name", n->label}}),
                current.kind == SendTap::Kind::Node && current.node == n->id, {});
        else
            add("tap:pl:" + std::to_string(n->plugin.value),
                i18n::tr("app.chain.tap.afterPlugin", {{"name", n->label}}),
                current.kind == SendTap::Kind::Plugin && current.plugin == n->plugin,
                n->missing ? i18n::tr("app.chain.tap.pluginMissing") : std::string());
    }
    add("tap:in", i18n::tr("app.chain.tap.input"), current.kind == SendTap::Kind::Input, {});
    return out;
}

std::optional<SendTap> sendTapFromId(const std::string& id)
{
    SendTap tap;
    if (id == "tap:out")
        return tap;
    if (id == "tap:in")
    {
        tap.kind = SendTap::Kind::Input;
        return tap;
    }
    const auto number = [&id](std::size_t prefix) -> std::optional<std::uint32_t>
    {
        if (id.size() <= prefix)
            return std::nullopt;
        std::uint32_t value = 0;
        for (std::size_t i = prefix; i < id.size(); ++i)
        {
            if (id[i] < '0' || id[i] > '9')
                return std::nullopt;
            value = value * 10 + static_cast<std::uint32_t>(id[i] - '0');
        }
        return value == 0 ? std::nullopt : std::optional<std::uint32_t>(value);
    };
    if (id.rfind("tap:pl:", 0) == 0)
        if (const auto n = number(7))
        {
            tap.kind = SendTap::Kind::Plugin;
            tap.plugin = PluginId{*n};
            return tap;
        }
    if (id.rfind("tap:nd:", 0) == 0)
        if (const auto n = number(7))
        {
            tap.kind = SendTap::Kind::Node;
            tap.node = makeNodeId(NodeSpace::Host, *n);
            return tap;
        }
    return std::nullopt;
}

CommandResult applySendTap(IRackSource& source, ChannelId channel, NodeId send, const std::string& id)
{
    const auto tap = sendTapFromId(id);
    if (!tap)
        return CommandResult::Invalid;
    return source.setSendTap(channel, send, *tap);
}

void fillSendTapTexts(std::vector<SendRow>& rows, const std::function<ChainState(ChannelId)>& chainOf)
{
    std::map<std::uint32_t, ChainState> cache; // una cadena por canal que manda, no una por fila
    for (auto& row : rows)
    {
        if (!row.exists())
        {
            row.tapText.clear();
            continue;
        }
        auto it = cache.find(row.from.value);
        if (it == cache.end())
            it = cache.emplace(row.from.value, chainOf(row.from)).first;
        row.tapText = sendTapText(it->second, row.tap);
    }
}

std::vector<TapMarkerSpec> tapMarkersFor(const RackState& rack, const ChainState& canvas)
{
    std::vector<TapMarkerSpec> out;
    const auto* self = viewById(rack, canvas.channel);
    if (!canvas.valid || self == nullptr)
        return out;
    for (const auto& send : self->sends)
    {
        NodeId node;
        switch (send.tap.kind)
        {
        case SendTap::Kind::Trim:
        case SendTap::Kind::Pre:
            continue;
        case SendTap::Kind::Input:
            for (const auto& n : canvas.nodes)
                if (n.kind == ChainNodeKind::Input && n.owner == canvas.channel)
                    node = n.id;
            break;
        case SendTap::Kind::Plugin:
            for (const auto& n : canvas.nodes)
                if (n.kind == ChainNodeKind::Plugin && n.plugin == send.tap.plugin)
                    node = n.id;
            break;
        case SendTap::Kind::Node:
            if (const auto* n = canvas.findNode(send.tap.node); n != nullptr && n->kind == ChainNodeKind::Sum)
                node = n->id;
            break;
        }
        if (node.value == 0)
            continue;
        const auto it = std::find_if(out.begin(), out.end(), [node](const TapMarkerSpec& m) { return m.node == node; });
        if (it == out.end())
            out.push_back({node, send.text});
        else
            it->text = joinText(it->text, send.text);
    }
    return out;
}

std::string sendTapMenuTitle(const SendRow& row, bool fromSide)
{
    return fromSide ? i18n::tr("app.chain.tap.menuTitleFrom", {{"from", row.fromName}, {"bus", row.busName}})
                    : i18n::tr("app.chain.tap.menuTitleTo", {{"bus", row.busName}});
}

// ---- WS-166 (b): aviso previo de latencia
// -------------------------------------------------------------------------------------------

namespace
{
/// Salidas físicas por las que acaba saliendo el canal: las suyas y las de cada grupo por el que pasa (sin vueltas).
std::vector<int> effectiveOutputs(const std::vector<ChannelView>& channels, const ChannelView& channel)
{
    std::vector<int> ports;
    std::vector<ChannelId> seen;
    const ChannelView* at = &channel;
    while (at != nullptr)
    {
        if (std::find(seen.begin(), seen.end(), at->id) != seen.end())
            break;
        seen.push_back(at->id);
        ports.insert(ports.end(), at->out.begin(), at->out.end());
        const ChannelView* next = nullptr;
        if (at->outBus.isValid())
            for (const auto& c : channels)
                if (c.id == at->outBus)
                    next = &c;
        at = next;
    }
    std::sort(ports.begin(), ports.end());
    ports.erase(std::unique(ports.begin(), ports.end()), ports.end());
    return ports;
}

float pathLatencyMs(const std::vector<ChannelView>& channels, const ChannelView& channel,
                    const ChannelLatencyFn& latencyOf)
{
    float ms = latencyOf(channel.id);
    std::vector<ChannelId> seen{channel.id};
    for (auto next = channel.outBus; next.isValid() && std::find(seen.begin(), seen.end(), next) == seen.end();)
    {
        seen.push_back(next);
        const ChannelView* bus = nullptr;
        for (const auto& c : channels)
            if (c.id == next)
                bus = &c;
        if (bus == nullptr)
            break;
        ms += latencyOf(bus->id);
        next = bus->outBus;
    }
    return ms;
}

struct PortGroup
{
    float ms = 0.0f;
    int others = 0; ///< canales del grupo que no son el que cambia
};

/// Por cada canal físico de salida, el grupo de salidas al que pertenece (canales unidos por salidas compartidas).
std::map<int, PortGroup> outputGroups(const std::vector<ChannelView>& channels, ChannelId moved,
                                      const ChannelLatencyFn& latencyOf)
{
    struct Member
    {
        ChannelId id;
        std::vector<int> ports;
        float ms = 0.0f;
    };
    std::vector<Member> members;
    for (const auto& c : channels)
    {
        if (!c.active)
            continue;
        Member m{c.id, effectiveOutputs(channels, c), pathLatencyMs(channels, c, latencyOf)};
        if (!m.ports.empty())
            members.push_back(std::move(m));
    }
    std::map<int, int> parent; // unión de puertos
    const auto find = [&parent](int x)
    {
        while (parent[x] != x)
            x = parent[x] = parent[parent[x]];
        return x;
    };
    for (const auto& m : members)
        for (const int p : m.ports)
            parent.emplace(p, p);
    for (const auto& m : members)
        for (std::size_t i = 1; i < m.ports.size(); ++i)
            parent[find(m.ports[i])] = find(m.ports[0]);
    std::map<int, PortGroup> byRoot;
    for (const auto& m : members)
    {
        auto& g = byRoot[find(m.ports[0])];
        g.ms = std::max(g.ms, m.ms);
        if (m.id != moved)
            ++g.others;
    }
    std::map<int, PortGroup> out;
    for (const auto& [port, unused] : parent)
        out[port] = byRoot[find(port)];
    return out;
}
} // namespace

ChannelLatencyFn channelLatencyFrom(const IRackSource& source)
{
    return [&source](ChannelId id)
    {
        const auto state = source.chainState(id);
        if (!state.valid || (!state.pathLatencyKnown && state.totalLatencyMs <= 0.0f))
            return 0.0f;
        return state.totalLatencyMs;
    };
}

std::vector<OutputLatencyChange> routeLatencyChanges(const RackState& rack, ChannelId channel, const RouteEntry& entry,
                                                     const ChannelLatencyFn& latencyOf)
{
    std::vector<OutputLatencyChange> changes;
    if (entry.kind == RouteEntry::Kind::NewGroup || !latencyOf)
        return changes; // el grupo nuevo hereda las salidas del canal: ninguna cambia
    const auto* self = viewById(rack, channel);
    if (self == nullptr)
        return changes;
    auto after = rack.channels;
    for (auto& c : after)
        if (c.id == channel)
        {
            if (entry.kind == RouteEntry::Kind::Group)
            {
                c.out.clear();
                c.outBus = entry.group;
            }
            else
            {
                c.out = entry.ports;
                c.outBus = ChannelId{};
            }
        }
    const auto groupsBefore = outputGroups(rack.channels, channel, latencyOf);
    const auto groupsAfter = outputGroups(after, channel, latencyOf);
    std::vector<int> ports;
    for (const auto& [p, g] : groupsBefore)
        ports.push_back(p);
    for (const auto& [p, g] : groupsAfter)
        ports.push_back(p);
    std::sort(ports.begin(), ports.end());
    ports.erase(std::unique(ports.begin(), ports.end()), ports.end());
    constexpr float kMinChangeMs = 0.05f;
    for (const int port : ports)
    {
        const auto b = groupsBefore.find(port);
        const auto a = groupsAfter.find(port);
        const PortGroup none;
        const auto& gb = b != groupsBefore.end() ? b->second : none;
        const auto& ga = a != groupsAfter.end() ? a->second : none;
        if (gb.others == 0 && ga.others == 0)
            continue; // nadie más sale por ahí: no hay a quién retrasar
        if (std::fabs(ga.ms - gb.ms) < kMinChangeMs)
            continue;
        if (!changes.empty() && changes.back().ports.back() + 1 == port &&
            std::fabs(changes.back().beforeMs - gb.ms) < kMinChangeMs &&
            std::fabs(changes.back().afterMs - ga.ms) < kMinChangeMs)
        {
            changes.back().ports.push_back(port);
            continue;
        }
        OutputLatencyChange c;
        c.ports = {port};
        c.beforeMs = gb.ms;
        c.afterMs = ga.ms;
        changes.push_back(std::move(c));
    }
    for (auto& c : changes)
    {
        c.name = i18n::tr("app.chain.routeLatency.output", {{"ports", portsRangeText(c.ports)}});
    }
    return changes;
}

std::string routeLatencyWarningText(const std::vector<OutputLatencyChange>& changes)
{
    std::string text;
    for (const auto& c : changes)
    {
        const std::string change =
            i18n::tr("app.chain.routeLatency.change", {{"name", c.name},
                                                       {"before", formatNumberText(static_cast<double>(c.beforeMs), 1)},
                                                       {"after", formatMsValueText(static_cast<double>(c.afterMs))}});
        text = text.empty() ? change : i18n::tr("app.chain.routeLatency.join", {{"a", text}, {"b", change}});
    }
    if (text.empty())
        return text;
    text[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(text[0])));
    return i18n::tr("app.chain.routeLatency.warning", {{"changes", text}});
}

std::string routeLatencyWarningTitle(const std::string& channelName)
{
    return i18n::tr("app.chain.routeLatency.title", {{"name", channelName}});
}

std::vector<ChoiceEntry> routeLatencyWarningEntries()
{
    ChoiceEntry keep;
    keep.id = "route-latency-keep";
    keep.text = i18n::tr("app.chain.routeLatency.keep"); // el panel ya trae su propio «Cancelar»; las dos salidas dejan
                                                         // la salida como estaba
    ChoiceEntry yes;
    yes.id = "route-latency-apply";
    yes.text = i18n::tr("app.chain.routeLatency.apply");
    return {keep, yes};
}
} // namespace backlinedsp::ui
