// WS-218: capturas SIN ventana para la guía de nodos: una imagen por ficha N1-N12 y
// sus variantes, y las escenas de usos e interconexiones (serie, paralelo, tres ramas, key por envío y por cable,
// envíos post, pre y con toma, canal a grupo, el menú del nodo, la conexión armada y dos «no se puede» con su motivo).
// Clásico oscuro, Normal, 1920x1080, con la fuente simulada (MockEngine) y recortadas al nodo, a la escena o a la
// columna. La vista se pinta en una imagen: no se crea ninguna ventana de escritorio, no se abre ningún dispositivo y
// no se simula ninguna entrada. Uso: backlinedsp-ws218-capture <directorio-de-salida>. No es un test: se lanza a mano.
// Escribe una línea «IMG<tab>nombre<tab>lo que enseña» por imagen.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <algorithm>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace chain_test;

namespace
{
juce::File outDir;
int failures = 0;
int imageCount = 0;

void expect(bool ok, const std::string& what)
{
    if (!ok)
    {
        ++failures;
        std::cout << "  [FALLO] " << what << "\n";
    }
}

NodeId hostNode(std::uint32_t n)
{
    return makeNodeId(NodeSpace::Host, n);
}

juce::Rectangle<int> toJuce(const IRect& r)
{
    return {r.x, r.y, r.w, r.h};
}

/// «Voz» mono con EQ y compresor; «Bajo» con un compresor con key; «Bombo» con una puerta con key; «Caja»; «Reverb»
/// (bus de efecto); «Bateria» y «Sala» (grupos); «Teclas» estéreo.
SessionModel mesa()
{
    SessionModel s;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    auto voz = makeChannel(1, "Voz", 1, 0);
    voz.out = {1, 2};
    voz.chain = {PluginId{1}, PluginId{2}};
    auto bajo = makeChannel(2, "Bajo", 2, 0);
    bajo.out = {1, 2};
    bajo.chain = {PluginId{3}};
    auto bombo = makeChannel(3, "Bombo", 3, 0);
    bombo.out = {1, 2};
    bombo.chain = {PluginId{4}};
    auto caja = makeChannel(4, "Caja", 4, 0);
    caja.out = {1, 2};
    auto reverb = makeChannel(5, "Reverb", 0, 0);
    reverb.kind = ChannelKind::Bus;
    reverb.out = {1, 2};
    reverb.chain = {PluginId{5}};
    auto bateria = makeChannel(6,
                               "Bater\xC3\xAD"
                               "a",
                               0, 0);
    bateria.kind = ChannelKind::Bus;
    bateria.busRole = BusRole::Group;
    bateria.out = {1, 2};
    bateria.chain = {PluginId{6}};
    auto sala = makeChannel(7, "Sala", 0, 0);
    sala.kind = ChannelKind::Bus;
    sala.busRole = BusRole::Group;
    sala.out = {1, 2};
    auto teclas = makeChannel(8, "Teclas", 5, 0);
    teclas.in = {5, 6};
    teclas.out = {1, 2};
    s.channels = {voz, bajo, bombo, caja, reverb, bateria, sala, teclas};
    s.plugins = {makePlugin(1, "EQ voz"),
                 makePlugin(2, "Comp voz"),
                 makePlugin(3, "Comp bajo"),
                 makePlugin(4, "Puerta bombo"),
                 makePlugin(5, "Reverb sala"),
                 makePlugin(6, "Comp bater\xC3\xAD"
                               "a"),
                 makePlugin(7, "Comp paralelo"),
                 makePlugin(8, "Saturador")};
    s.plugins[2].sidechainChannels = 2; // «Comp bajo» y «Puerta bombo» admiten key
    s.plugins[3].sidechainChannels = 2;
    s.nextId.ch = 9;
    s.nextId.pl = 9;
    s.nextId.nd = 1;
    return s;
}

ChannelModel& channelOf(SessionModel& s, std::uint32_t id)
{
    for (auto& c : s.channels)
        if (c.id == ChannelId{id})
            return c;
    return s.channels.front();
}

SendModel makeSend(std::uint32_t nd, ChannelId bus, bool pre, float db = 0.0f)
{
    SendModel s;
    s.id = hostNode(nd);
    s.toBus = bus;
    s.pre = pre;
    s.gainDb = db;
    return s;
}

SendModel makeKeySend(std::uint32_t nd, PluginId plugin)
{
    SendModel s;
    s.id = hostNode(nd);
    s.toSidechain = plugin;
    s.pre = true;
    return s;
}

/// Voz en paralelo: pl1 (EQ) y pl7 (Comp paralelo) desde la entrada, unidos en nd1 que sigue a pl2. Con `three`, una
/// tercera rama pl8.
void parallelVoz(SessionModel& s, bool three)
{
    auto& voz = channelOf(s, 1);
    voz.chain = {PluginId{1}, PluginId{2}, PluginId{7}};
    voz.nodes = {HostNodeModel{hostNode(1), HostNodeKind::Sum}};
    voz.routing = {link(epIn(), epPlugin(1)),    link(epIn(), epPlugin(7)),    link(epPlugin(1), epNode(1)),
                   link(epPlugin(7), epNode(1)), link(epNode(1), epPlugin(2)), link(epPlugin(2), epPre())};
    if (three)
    {
        voz.chain.push_back(PluginId{8});
        voz.routing.push_back(link(epIn(), epPlugin(8)));
        voz.routing.push_back(link(epPlugin(8), epNode(1)));
    }
    s.nextId.nd = 2;
}

struct Rig
{
    explicit Rig(SessionModel session, int width = 1920, int height = 1080)
    {
        engine = std::make_unique<MockEngine>(std::move(session), EditionLimits::unlimited());
        engine->setStageGainsPublished(true);
        engine->simulateDevicePorts(8, 4);
        RackViewOptions options;
        options.density = Density::Normal;
        options.animate = false;
        options.theme = ThemeMode::Dark; // Clásico oscuro
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->setSize(width, height);
        rack->setVisible(true); // sin ventana: sólo la marca
    }
    ChainView& chain(std::uint32_t channel)
    {
        rack->showMode(Mode::Chain);
        auto* c = rack->chainView();
        c->setChannel(ch(channel));
        c->setChainThumbnails(false);
        c->setZoomLevel(0);
        c->clearSelection();
        c->refresh();
        return *c;
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

/// Rectángulo (coordenadas del Rack) que cubre los nodos pedidos con lo que cuelga de ellos (rótulo ⊕, marca de toma).
juce::Rectangle<int> nodesArea(Rig& r, ChainView& v, std::initializer_list<NodeId> ids)
{
    juce::Rectangle<int> total;
    bool first = true;
    for (const auto id : ids)
    {
        const auto* box = v.geometry().find(id);
        if (box == nullptr)
        {
            expect(false, "nodo ausente de la geometría");
            continue;
        }
        auto a = toJuce(box->rect);
        const auto join = toJuce(v.canvas().joinLabelOf(id));
        const auto tap = toJuce(v.canvas().tapMarkerRectOf(id));
        if (!join.isEmpty())
            a = a.getUnion(join);
        if (!tap.isEmpty())
            a = a.getUnion(tap);
        total = first ? a : total.getUnion(a);
        first = false;
    }
    return r.rack->getLocalArea(&v.canvas(), total);
}

juce::Rectangle<int> areaOf(Rig& r, juce::Component& c)
{
    return r.rack->getLocalArea(&c, c.getLocalBounds());
}

/// La columna «Salida y envíos» sin el hueco vacío de abajo.
juce::Rectangle<int> columnArea(Rig& r, ChainView& v, int cap = 480)
{
    auto a = areaOf(r, v.column());
    a.setHeight(std::min(a.getHeight(), cap));
    return a;
}

void shot(Rig& r, const char* name, juce::Rectangle<int> area, int margin, const char* what, float scale = 2.0f)
{
    area = area.expanded(margin).getIntersection(r.rack->getLocalBounds());
    const auto image = r.rack->createComponentSnapshot(area, true, scale);
    const auto file = outDir.getChildFile(juce::String(name) + ".png");
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto stream = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        png.writeImageToStream(image, *stream);
    }
    ++imageCount;
    std::cout << "IMG\t" << name << "\t" << what << "\t" << image.getWidth() << "x" << image.getHeight() << "\n";
}

/// Porcentaje de píxeles de la imagen que son el fondo del lienzo (`bg`, con una tolerancia pequeña).
double emptyPercent(const juce::Image& image, juce::Colour bg)
{
    long long empty = 0;
    const long long total = static_cast<long long>(image.getWidth()) * image.getHeight();
    for (int y = 0; y < image.getHeight(); ++y)
        for (int x = 0; x < image.getWidth(); ++x)
        {
            const auto c = image.getPixelAt(x, y);
            const int d = std::abs(c.getRed() - bg.getRed()) + std::abs(c.getGreen() - bg.getGreen()) +
                          std::abs(c.getBlue() - bg.getBlue());
            empty += d <= 14 ? 1 : 0;
        }
    return total > 0 ? 100.0 * static_cast<double>(empty) / static_cast<double>(total) : 0.0;
}

bool inList(const std::string& name, std::initializer_list<const char*> names)
{
    for (const auto* n : names)
        if (name == n)
            return true;
    return false;
}

double worstEmpty[3] = {0.0, 0.0, 0.0};
std::string worstName[3];

/// Recorta la escena a lo que enseña: los nodos, el menú, la lista o el panel abierto, el aviso inferior y, si la
/// imagen la explica, la columna derecha. Prueba varios recortes (todo, nodos + lo abierto, sólo lo abierto o la
/// columna) y se queda con el primero que deja menos de un 40 % de fondo vacío (de más a menos contenido); si ninguno,
/// con el de menos.
void shotScene(Rig& r, ChainView& v, const char* name, const char* what)
{
    const std::string key(name);
    const bool withColumn =
        inList(key, {"n05d-key-columna-del-que-manda", "n10-canal-sale-por-un-grupo", "n10b-el-grupo",
                     "uso-05-envio-post-a-bus-de-efecto", "uso-05b-el-bus-recibe", "uso-06-envio-pre",
                     "uso-07-envio-con-toma-tras-un-plugin", "uso-08-canal-a-grupo", "uso-09-grupo-con-plugin"});
    const bool withToast =
        inList(key, {"no-01b-bucle-motivo", "no-02b-bucle-key-motivo", "no-03-show-bloquea-el-routing"});

    // lo que se ve de los nodos (todos los de la geometría con lo que cuelga de ellos)
    juce::Rectangle<int> nodes;
    bool firstNode = true;
    for (const auto& box : v.geometry().boxes)
    {
        const auto a = nodesArea(r, v, {box.id});
        nodes = firstNode ? a : nodes.getUnion(a);
        firstNode = false;
    }
    auto visible = areaOf(r, v.canvas());
    visible.setRight(std::min(visible.getRight(), areaOf(r, v.column()).getX() - 4));
    nodes = nodes.getIntersection(visible);

    juce::Rectangle<int> open;
    bool hasOpen = false;
    const auto add = [&open, &hasOpen](juce::Rectangle<int> a)
    {
        open = hasOpen ? open.getUnion(a) : a;
        hasOpen = true;
    };
    if (v.overlayOpen())
        add(r.rack->getLocalArea(&v.choicePanel(), v.choicePanel().boxBounds()));
    if (v.sidePanelVisible())
        add(areaOf(r, v.sidePanel()));
    if (v.receives().isOpen())
        add(r.rack->getLocalArea(&v.receives(), v.receives().boxBounds()));
    if (withToast)
    {
        const auto c = areaOf(r, v);
        add({c.getCentreX() - 250, c.getBottom() - 118, 500, 112});
    }
    if (key == "uso-11-conectar-puerto-de-salida")
        hasOpen = false; // lo que se enseña es el resalte de los destinos en los nodos, no el panel
    const auto column = columnArea(r, v, key == "n05d-key-columna-del-que-manda" ? 640 : 480);

    std::vector<juce::Rectangle<int>> candidates; // de más a menos contenido
    auto all = nodes;
    if (hasOpen)
        all = all.getUnion(open);
    if (withColumn)
        all = all.getUnion(column);
    candidates.push_back(all);
    if (hasOpen)
    {
        candidates.push_back(nodes.getUnion(open));
        candidates.push_back(open.reduced(10)); // con el margen de abajo, 6 px
    }
    if (withColumn)
        candidates.push_back(column);

    // el fondo del lienzo: un punto vacío del propio lienzo en esta misma imagen (con la lista abierta va oscurecido)
    const auto full = r.rack->createComponentSnapshot(r.rack->getLocalBounds(), true, 1.0f);
    const auto probe = areaOf(r, v.canvas());
    const auto bg = full.getPixelAt(probe.getX() + 8, probe.getBottom() - 8);

    if (withColumn)
        candidates.resize(1); // nodos + columna juntas: exentas del límite de fondo vacío
    int best = 0;
    double bestEmpty = 1000.0;
    bool chosen = false;
    for (int i = 0; i < static_cast<int>(candidates.size()); ++i)
    {
        auto rect = candidates[static_cast<std::size_t>(i)].expanded(16).getIntersection(r.rack->getLocalBounds());
        const double e = emptyPercent(full.getClippedImage(rect), bg);
        if (e <= (withToast ? 60.0 : 40.0) && !chosen)
        {
            best = i;
            bestEmpty = e;
            chosen = true;
        }
        else if (!chosen && e < bestEmpty)
        {
            best = i;
            bestEmpty = e;
        }
    }
    const auto rect = candidates[static_cast<std::size_t>(best)].expanded(16).getIntersection(r.rack->getLocalBounds());
    shot(r, name, rect, 0, what, rect.getWidth() <= 1000 ? 1.5f : 1.0f);
    std::cout << "VACIO\t" << name << "\t" << static_cast<int>(bestEmpty + 0.5) << "\t" << rect.getWidth() << "x"
              << rect.getHeight() << "\n";
    for (int k = 0; k < 3; ++k)
        if (bestEmpty > worstEmpty[k])
        {
            for (int m = 2; m > k; --m)
            {
                worstEmpty[m] = worstEmpty[m - 1];
                worstName[m] = worstName[m - 1];
            }
            worstEmpty[k] = bestEmpty;
            worstName[k] = key;
            break;
        }
}

void shotChain(Rig& r, ChainView& v, const char* name, const char* what)
{
    shotScene(r, v, name, what);
}

void shotCanvas(Rig& r, ChainView& v, const char* name, const char* what)
{
    shotScene(r, v, name, what);
}

} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws218-capture <directorio>\n";
        return 2;
    }
    outDir = juce::File(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();

    // ---- N1 · Entrada de un canal ----------------------------------------------------------------------------------
    {
        Rig r(mesa());
        r.engine->setInputGainDb(ch(1), 6.0f);
        auto& v = r.chain(1);
        expect(v.canvas().patchCellFor(inNode(1)) != nullptr && v.canvas().inputGainLineShown(), "N1 celda y línea");
        shot(r, "n01-entrada", nodesArea(r, v, {inNode(1)}), 14,
             "Entrada de «Voz»: selector «Ent 1» y línea de lectura de la ganancia de entrada (+6,0 dB)");
    }
    {
        Rig r(mesa());
        auto& v = r.chain(8);
        shot(r, "n01b-entrada-estereo", nodesArea(r, v, {inNode(8)}), 14,
             "Entrada estéreo de «Teclas»: selector «Ent 5-6», sin línea de ganancia (0 dB)");
    }
    // ---- N2 · Entrada de un bus ------------------------------------------------------------------------------------
    {
        auto s = mesa();
        channelOf(s, 1).sends = {makeSend(1, ChannelId{5}, false, -6.0f)};
        channelOf(s, 2).sends = {makeSend(2, ChannelId{5}, false, -12.0f)};
        channelOf(s, 4).sends = {makeSend(3, ChannelId{5}, true, -3.0f)};
        s.nextId.nd = 4;
        Rig r(s);
        auto& v = r.chain(5);
        shot(r, "n02-entrada-de-bus", nodesArea(r, v, {inNode(5)}), 14,
             "Entrada del bus «Reverb»: «RECIBE DE · 3 canales» con el resumen de quién le manda");
        v.openReceives();
        expect(v.receives().isOpen(), "N2 recibe de");
        shotChain(r, v, "n02b-recibe-de", "Panel «Recibe de» del bus «Reverb»: una fila por canal que le manda");
        v.closeReceives();
    }
    // ---- N3 · Plugin -----------------------------------------------------------------------------------------------
    {
        Rig r(mesa());
        auto& v = r.chain(1);
        shot(r, "n03-plugin", nodesArea(r, v, {plNode(1)}), 14,
             "Plugin «EQ voz» activo: ON, nombre y ruta, medidor, ojo, «⋯» y puertos");
        r.engine->setBypass(pl(1), true);
        v.refresh();
        shot(r, "n03b-plugin-bypass", nodesArea(r, v, {plNode(1)}), 14, "El mismo plugin en BYPASS");
        r.engine->setBypass(pl(1), false);
        r.engine->setSlotInstance(pl(1), SlotInstance::NotInCatalog);
        v.refresh();
        shot(r, "n03g-plugin-fallo", nodesArea(r, v, {plNode(1)}), 14,
             "Plugin que no está en el catálogo o falló al cargar: «FALLO», sin bypass");
        r.engine->setSlotInstance(pl(1), SlotInstance::Ready);
        v.refresh();
        v.openMenu(plNode(2));
        expect(v.overlayOpen(), "N3 menú");
        shotChain(r, v, "n03d-menu-del-plugin",
                  "Menú «⋯» de un plugin: Bypass, «+ Rama en paralelo», «+ Plugin detrás» y «Quitar plugin»");
        v.closeOverlay();
        v.selectNode(plNode(2));
        shotChain(r, v, "n03e-plugin-seleccionado",
                  "Plugin seleccionado: panel con Abrir, Conectar desde aquí y Opciones");
        v.clearSelection();
        r.engine->setShowMode(true);
        v.refresh();
        shot(r, "n03f-plugin-show", nodesArea(r, v, {plNode(1), plNode(2)}), 14,
             "Con SHOW: los plugins siguen igual (el routing queda bloqueado, el bypass vivo)");
    }
    {
        auto s = mesa();
        s.plugins[0].missing = true; // sin binario en esta máquina
        Rig r(s);
        auto& v = r.chain(1);
        shot(r, "n03c-plugin-ausente", nodesArea(r, v, {plNode(1)}), 14,
             "Plugin ausente (sin binario en esta máquina): «FALTA», sin bypass; el audio pasa en seco");
    }
    // ---- N4 · Unión ⊕ ----------------------------------------------------------------------------------------------
    {
        auto s = mesa();
        parallelVoz(s, false);
        Rig r(s, 1920, 1080);
        auto& v = r.chain(1);
        shotCanvas(r, v, "n04-union", "Unión ⊕ con dos ramas y su rótulo «2 ramas · PDC»");
        v.selectNode(hostNode(1));
        shotChain(r, v, "n04b-union-seleccionada", "Unión seleccionada: panel con Conectar desde aquí y Opciones");
        v.openMenu(hostNode(1));
        shotChain(r, v, "n04c-menu-union", "Menú de la unión con dos ramas: «+ Plugin detrás» (sin «Quitar unión»)");
        v.closeOverlay();
    }
    {
        auto s = mesa();
        channelOf(s, 1).chain = {PluginId{1}, PluginId{2}};
        auto& voz = channelOf(s, 1);
        voz.routing = {link(epIn(), epPlugin(1)), link(epIn(), epPlugin(2)), link(epPlugin(1), epPre()),
                       link(epPlugin(2), epPre())};
        Rig r(s, 1920, 1080);
        auto& v = r.chain(1);
        shotCanvas(r, v, "n04d-union-implicita",
                   "⊕ implícito: dos cables llegan al mismo puerto (SALIDA) y se suman ahí, sin nodo");
    }
    // ---- N5 · Key
    // ----------------------------------------------------------------------------------------------------
    {
        Rig r(mesa());
        auto& v = r.chain(2);
        shot(r, "n05-key-sin-origen", nodesArea(r, v, {plNode(3)}), 14, "Compresor con celda «KEY» sin origen");
        v.openKeyPicker(pl(3));
        expect(v.overlayOpen(), "N5 lista");
        shotChain(r, v, "n05b-key-lista", "«Key desde…»: la lista de canales; el vigente va marcado");
        v.closeOverlay();
    }
    {
        auto s = mesa();
        channelOf(s, 3).sends = {makeKeySend(1, PluginId{3})};
        s.nextId.nd = 2;
        Rig r(s, 1650, 860);
        auto& v = r.chain(2);
        shot(r, "n05c-key-con-origen", nodesArea(r, v, {plNode(3)}), 14,
             "El mismo compresor con «KEY ← 3 Bombo»: el cable de key va a trazos al puerto key");
        auto& w = r.chain(3);
        shotChain(r, w, "n05d-key-columna-del-que-manda",
                  "Columna de «Bombo»: «Keys que manda» con «KEY → Comp bajo» y «Quitar»");
    }
    // ---- N6 · Envío
    // ----------------------------------------------------------------------------------------------------
    {
        auto s = mesa();
        channelOf(s, 1).sends = {makeSend(1, ChannelId{5}, false, -6.0f)};
        s.nextId.nd = 2;
        Rig r(s);
        auto& v = r.chain(1);
        expect(v.column().rowFor(ch(5)) != nullptr, "N6 fila");
        shot(r, "n06-envio-en-la-columna", columnArea(r, v), 0,
             "Columna de «Voz»: fila del envío a «Reverb» (Post, −6 dB, M, →, ⋯, ×)");
    }
    {
        auto s = mesa();
        auto send = makeSend(1, ChannelId{5}, false, -6.0f);
        send.from = epPlugin(1);
        channelOf(s, 1).sends = {send};
        s.nextId.nd = 2;
        Rig r(s);
        auto& v = r.chain(1);
        shot(r, "n06b-envio-con-toma", nodesArea(r, v, {plNode(1)}), 18,
             "Envío con toma tras «EQ voz»: el nodo lleva la marca «→ Reverb» bajo él");
        v.column().rowFor(ch(5))->more.onClick();
        expect(v.overlayOpen(), "N6 menú toma");
        shotChain(r, v, "n06c-menu-toma", "Menú «Toma» del envío: entrada, después de cada plugin o final del canal");
        v.closeOverlay();
    }
    {
        auto s = mesa();
        channelOf(s, 1).sends = {makeSend(1, ChannelId{5}, true, -9.0f)};
        s.nextId.nd = 2;
        Rig r(s);
        auto& v = r.chain(1);
        shot(r, "n06d-envio-pre", columnArea(r, v), 0, "Envío pre-fader: la fila dice «Pre»");
    }
    {
        Rig r(mesa());
        auto& v = r.chain(1);
        r.engine->setShowMode(true);
        v.refresh();
        shot(r, "n06e-envio-show", columnArea(r, v), 0,
             "Con SHOW: la fila sin envío y «+ Bus de efecto» salen atenuadas; el resto sigue vivo");
    }
    // ---- N7 · SALIDA (fin de canal)
    // --------------------------------------------------------------------------------------
    {
        Rig r(mesa());
        auto& v = r.chain(1);
        expect(v.canvas().routeCellFor(preNode(1)) != nullptr, "N7 selector");
        shot(r, "n07-salida", nodesArea(r, v, {preNode(1)}), 14, "Nodo SALIDA de «Voz»: selector «Va a: Sal 1-2»");
        v.canvas().routeCellFor(preNode(1))->onClick();
        expect(v.overlayOpen(), "N7 lista");
        shotChain(r, v, "n07b-salida-va-a",
                  "Tocar el selector de SALIDA abre «Va a»: salidas del dispositivo y grupos");
        v.closeOverlay();
    }
    {
        auto s = mesa();
        auto& bombo = channelOf(s, 3);
        bombo.outBus = ChannelId{6};
        bombo.out.clear();
        Rig r(s);
        auto& v = r.chain(3);
        shot(r, "n07c-salida-a-grupo", nodesArea(r, v, {preNode(3)}), 14,
             "SALIDA de «Bombo» saliendo por el grupo «Batería»");
    }
    {
        auto s = mesa();
        parallelVoz(s, false);
        Rig r(s);
        auto& v = r.chain(1);
        shot(r, "n07d-salida-con-ramas", nodesArea(r, v, {preNode(1), plNode(2)}), 14,
             "SALIDA recibe las ramas ya unidas: el selector no cambia");
    }
    // ---- N8 · Fader y N9 · Salida física
    // -------------------------------------------------------------------------------
    {
        Rig r(mesa());
        auto& v = r.chain(1);
        shot(r, "n08-fader", columnArea(r, v), 0,
             "Columna de «Voz»: ganancia de entrada, fader del canal con su valor, «Va a» y «Hasta la PA»");
    }
    {
        auto s = mesa();
        auto& bombo = channelOf(s, 3);
        bombo.outBus = ChannelId{6};
        bombo.out.clear();
        Rig r(s);
        auto& v = r.chain(3);
        v.openRoutePicker();
        expect(v.overlayOpen(), "N9 lista");
        shotChain(r, v, "n09-va-a-lista", "«Va a» de «Bombo»: Sal 1-2, Sal 3-4 y los grupos («Batería» es el vigente)");
        v.closeOverlay();
        shot(r, "n09b-hasta-la-pa", columnArea(r, v), 0,
             "Columna de «Bombo» saliendo por un grupo: «Va a» y «Hasta la PA»");
    }
    // ---- N10 · Salida a grupo
    // -----------------------------------------------------------------------------------------------
    {
        auto s = mesa();
        for (const auto id : {3u, 4u})
        {
            auto& c = channelOf(s, id);
            c.outBus = ChannelId{6};
            c.out.clear();
        }
        Rig r(s, 1650, 860);
        auto& v = r.chain(3);
        shotChain(r, v, "n10-canal-sale-por-un-grupo",
                  "«Bombo» sale por «Batería»: SALIDA dice «→ Batería» y «Va a» también");
        auto& g = r.chain(6);
        shotChain(r, g, "n10b-el-grupo",
                  "El grupo «Batería»: «RECIBE DE · 2 canales» (3 Bombo, 4 Caja), su plugin y su fader");
    }
    {
        auto s = mesa();
        for (const auto id : {3u, 4u})
        {
            auto& c = channelOf(s, id);
            c.outBus = ChannelId{6};
            c.out.clear();
        }
        Rig r(s);
        auto& g = r.chain(6);
        g.openReceives();
        expect(g.receives().isOpen(), "N10 recibe de del grupo");
        shotChain(r, g, "n10c-grupo-salen-por-aqui",
                  "Panel «Recibe de» del grupo «Batería»: «Salen por aquí: 3 Bombo, 4 Caja» con su nivel");
    }
    // ---- N11 · Otro canal
    // -----------------------------------------------------------------------------------------------
    {
        auto s = mesa();
        auto& bajo = channelOf(s, 2);
        bajo.routing = {link(epIn(), epPlugin(3)), link(epOther(3), epPlugin(3), InputPort::Sidechain),
                        link(epPlugin(3), epPre())};
        Rig r(s, 1920, 1080);
        auto& v = r.chain(2);
        bool found = false;
        NodeId external;
        for (const auto& n : v.state().nodes)
            if (n.kind == ChainNodeKind::External)
            {
                found = true;
                external = n.id;
            }
        expect(found, "N11 nodo externo");
        if (found)
            shot(r, "n11-otro-canal", nodesArea(r, v, {external}), 14,
                 "«Entrada de 3 Bombo»: la señal cruda de otro canal, nodo con el color de ese canal");
        shotCanvas(r, v, "n11b-key-por-cable",
                   "Key por cable: «Entrada de 3 Bombo» llega al puerto key del compresor de «Bajo»");
    }
    // ---- N12 · Nodo Send propio (heredado)
    // ------------------------------------------------------------------------------------
    {
        auto s = mesa();
        auto& caja = channelOf(s, 4);
        caja.nodes = {HostNodeModel{hostNode(1), HostNodeKind::Send}};
        caja.routing = {link(epIn(), epNode(1)), link(epNode(1), epPre())};
        s.nextId.nd = 2;
        Rig r(s, 1920, 1080);
        auto& v = r.chain(4);
        shotCanvas(r, v, "n12-nodo-send-propio",
                   "Nodo «Envío 1» heredado de una sesión antigua entre la Entrada y SALIDA");
    }

    // ---- Usos e interconexiones
    // ---------------------------------------------------------------------------------------------------
    {
        Rig r(mesa(), 1920, 1080);
        auto& v = r.chain(1);
        shotCanvas(r, v, "uso-01-serie",
                   "Serie: Entrada, «EQ voz», «Comp voz» y SALIDA; el canal queda en forma lineal");
    }
    {
        auto s = mesa();
        parallelVoz(s, false);
        Rig r(s, 1920, 1080);
        auto& v = r.chain(1);
        shotCanvas(r, v, "uso-02-paralelo-con-union",
                   "Paralelo: «EQ voz» y «Comp paralelo» desde la entrada, unidos en ⊕, luego «Comp voz»");
    }
    {
        auto s = mesa();
        parallelVoz(s, true);
        // Las tres ramas son ecualizadores (misma latencia): sin PDC, así los rótulos de los cables no se pisan
        // (la latencia simulada sale del número del plugin: 11 y 16 valen lo mismo que el 1)
        s.plugins.push_back(makePlugin(11, "EQ paralelo A"));
        s.plugins.push_back(makePlugin(16, "EQ paralelo B"));
        auto& voz3 = channelOf(s, 1);
        for (auto& id : voz3.chain)
            id = id == PluginId{7} ? PluginId{11} : (id == PluginId{8} ? PluginId{16} : id);
        for (auto& c : voz3.routing)
            for (auto* e : {&c.from, &c.to})
                if (e->kind == EndpointKind::Plugin)
                    e->number = e->number == 7 ? 11 : (e->number == 8 ? 16 : e->number);
        s.nextId.pl = 17;
        Rig r(s, 1920, 1080);
        auto& v = r.chain(1);
        shotCanvas(r, v, "uso-03-tres-ramas", "Tres ramas en paralelo unidas en un ⊕ («3 ramas»)");
    }
    {
        auto s = mesa();
        channelOf(s, 3).sends = {makeKeySend(1, PluginId{3})};
        s.nextId.nd = 2;
        Rig r(s);
        auto& v = r.chain(2);
        shotChain(r, v, "uso-04-key-desde-otro-canal",
                  "Key desde otro canal: el compresor de «Bajo» escucha a «Bombo» («KEY ← 3 Bombo»)");
    }
    {
        auto s = mesa();
        channelOf(s, 1).sends = {makeSend(1, ChannelId{5}, false, -6.0f)};
        channelOf(s, 2).sends = {makeSend(2, ChannelId{5}, false, -12.0f)};
        s.nextId.nd = 3;
        Rig r(s, 1650, 860);
        auto& v = r.chain(1);
        shotChain(r, v, "uso-05-envio-post-a-bus-de-efecto",
                  "Envío post-fader de «Voz» a la reverb compartida «Reverb» (−6 dB)");
        auto& b = r.chain(5);
        shotChain(r, b, "uso-05b-el-bus-recibe",
                  "El bus «Reverb» recibe de «Voz» y «Bajo»: su entrada suma los envíos");
    }
    {
        auto s = mesa();
        channelOf(s, 1).sends = {makeSend(1, ChannelId{5}, true, -9.0f)};
        s.nextId.nd = 2;
        Rig r(s, 1650, 860);
        auto& v = r.chain(1);
        shotChain(r, v, "uso-06-envio-pre", "Envío pre-fader: sigue sonando aunque se baje el fader del canal");
    }
    {
        auto s = mesa();
        auto send = makeSend(1, ChannelId{5}, false, -6.0f);
        send.from = epPlugin(1);
        channelOf(s, 1).sends = {send};
        s.nextId.nd = 2;
        Rig r(s, 1650, 860);
        auto& v = r.chain(1);
        shotChain(r, v, "uso-07-envio-con-toma-tras-un-plugin",
                  "Envío con toma tras «EQ voz»: la reverb recibe la voz ya ecualizada, sin el compresor");
    }
    {
        auto s = mesa();
        for (const auto id : {3u, 4u})
        {
            auto& c = channelOf(s, id);
            c.outBus = ChannelId{6};
            c.out.clear();
        }
        Rig r(s, 1650, 860);
        auto& v = r.chain(4);
        shotChain(r, v, "uso-08-canal-a-grupo", "Canal a grupo: «Caja» sale por «Batería» (con «Bombo»)");
        auto& g = r.chain(6);
        shotChain(r, g, "uso-09-grupo-con-plugin",
                  "El grupo «Batería» procesa a todos con un compresor y lleva su fader");
    }
    {
        Rig r(mesa());
        auto& v = r.chain(2);
        v.openMenu(plNode(3));
        shotChain(r, v, "uso-10-menu-del-nodo",
                  "Lo que ofrece el menú de un plugin: «+ Rama en paralelo», «+ Plugin detrás», «Quitar plugin»");
        v.closeOverlay();
    }
    {
        auto s = mesa();
        (void)s;
        Rig r(s, 1920, 1080);
        auto& v = r.chain(2);
        v.tapOutPort(inNode(2));
        expect(v.connecting(), "conexión armada");
        shotChain(
            r, v, "uso-11-conectar-puerto-de-salida",
            "Tocar el puerto de salida de la Entrada arma la conexión: se resaltan los destinos y el estado lo dice");
        v.cancelConnect();
    }
    {
        Rig r(mesa());
        auto& v = r.chain(2);
        v.tapInPort(plNode(3), InputPort::Sidechain);
        expect(v.overlayOpen(), "puerto key abre la lista");
        shotChain(r, v, "uso-12-tocar-el-puerto-key",
                  "Tocar el puerto key del compresor sin conexión armada abre «Key desde…»");
        v.closeOverlay();
    }
    // ---- Lo que no se puede
    // ----------------------------------------------------------------------------------------------------------
    {
        auto s = mesa();
        channelOf(s, 6).outBus = ChannelId{7}; // «Batería» sale por «Sala»
        channelOf(s, 6).out.clear();
        channelOf(s, 7).chain = {PluginId{9}}; // «Sala» lleva un plugin: la Cadena no enseña el texto de canal vacío
        s.plugins.push_back(makePlugin(9, "Comp sala"));
        s.nextId.pl = 10;
        {
            Rig r(s);
            auto& v = r.chain(7);
            v.openRoutePicker();
            expect(v.overlayOpen(), "no-1 lista");
            bool dimmed = false;
            for (const auto& e : v.overlayEntries())
                dimmed = dimmed || e.dimmed;
            expect(dimmed, "no-1 hay una opción atenuada");
            shotChain(
                r, v, "no-01-bucle-en-va-a",
                "No se puede: «Sala» no puede salir por «Batería» (ya sale por «Sala»): la opción sale atenuada con "
                "su motivo");
        }
        {
            Rig r(s, 1366, 400); // baja: el aviso inferior queda junto a los nodos
            auto& v = r.chain(7);
            v.openRoutePicker();
            (void)v.chooseEntry("group:6");
            shotChain(r, v, "no-01b-bucle-motivo",
                      "Tocar la opción atenuada no cambia nada y la interfaz dice el motivo");
        }
    }
    {
        auto s = mesa();
        channelOf(s, 3).sends = {makeKeySend(1, PluginId{3})}; // «Bombo» alimenta la key de «Comp bajo»
        s.nextId.nd = 2;
        {
            Rig r(s);
            auto& v = r.chain(3);
            v.openKeyPicker(pl(4));
            expect(v.overlayOpen(), "no-2 lista");
            bool dimmed = false;
            for (const auto& e : v.overlayEntries())
                dimmed = dimmed || e.dimmed;
            expect(dimmed, "no-2 hay una opción atenuada");
            shotChain(
                r, v, "no-02-bucle-en-key",
                "No se puede: la puerta de «Bombo» no puede escuchar a «Bajo» (que ya escucha a «Bombo»): atenuada "
                "con su motivo");
        }
        {
            Rig r(s, 1366, 400);
            auto& v = r.chain(3);
            v.openKeyPicker(pl(4));
            (void)v.chooseEntry("key:2");
            shotChain(r, v, "no-02b-bucle-key-motivo",
                      "Tocar «2 Bajo» atenuada no cambia nada y la interfaz dice el motivo");
        }
    }
    {
        auto s = mesa();
        channelOf(s, 3).sends = {makeKeySend(1, PluginId{3})};
        s.nextId.nd = 2;
        {
            Rig r(s, 1366, 480);
            auto& v = r.chain(2);
            r.engine->setShowMode(true);
            v.refresh();
            v.tapOutPort(inNode(2));
            shotChain(r, v, "no-03-show-bloquea-el-routing",
                      "No se puede con SHOW: tocar un puerto de salida no arma nada y el estado dice «el routing está "
                      "bloqueado»");
        }
        {
            Rig r(s);
            auto& v = r.chain(2);
            r.engine->setShowMode(true);
            v.refresh();
            v.openKeyPicker(pl(3));
            shotChain(r, v, "no-03b-show-lista-de-key",
                      "Con SHOW la lista «Key desde…» sale atenuada con el motivo arriba");
        }
    }

    const int desktopAfter = juce::Desktop::getInstance().getNumComponents();
    std::cout << "imagenes: " << imageCount << "\n";
    std::cout << "ventanas de escritorio antes/despues: " << desktopBefore << "/" << desktopAfter << "\n";
    if (failures != 0)
        std::cout << "FALLOS: " << failures << "\n";
    for (int k = 0; k < 3; ++k)
        std::cout << "PEOR" << (k + 1) << "\t" << worstName[k] << "\t" << static_cast<int>(worstEmpty[k] + 0.5)
                  << " %\n";
    return (desktopAfter == desktopBefore && failures == 0) ? 0 : 4;
}
