// WS-075: medida de CPU de la vista Rack SIN ventana (no roba el primer plano ni abre dispositivos). Monta RackView
// sobre MockEngine, deja correr sus temporizadores a 30 Hz y mide el tiempo de CPU del proceso: es el coste de la
// lógica (medidores, estado, disposición). También mide cuánto tarda un repintado completo (createComponentSnapshot) y
// de ahí el techo de CPU si todo el Rack se repintara a 30 Hz. Se compila contra cualquier versión del Rack para poder
// comparar la v1 (beta.2) con la v2 con el MISMO método. No forma parte de ctest.
//
// Uso: backlinedsp-rack-measure <directorio-de-salida> [--label=texto] [--scenario=demo|stress]
// [--density=normal|touch|
//      compact] [--theme=dark|light] [--size=1366x768] [--seconds=20] [--panels]
//      [--view=rack|chain|cues|io|screen|channels|mapping] [--modeswitch]
// WS-187: --scenario=six (demo con 6 canales) y --scenario=big (16 canales y 40 plugins).
// WS-137: --view mide otra pantalla en lugar del Rack (misma API en la beta.4 y en la actual: las pantallas que una
// versión no tiene dan "no disponible" y no se miden); --modeswitch cronometra el cambio de modo (ms, con primera
// pintura). Escribe (añade) en <directorio>/06-measure.log.
// WS-150: --tree imprime el árbol de pintado (total y propio por componente, en ms de imagen de software) de la
// pantalla abierta; --phases desglosa el cambio de modo en fases (ocultar, mostrar, 1.a pintura, 2.a pintura);
// --capture=<png> guarda la pantalla (imagen de software, sin ventana, sin animación) para comparar píxel a píxel antes
// y después.

#include "RackProfile.h"
#include "backlinedsp/ui/BigFader.h"
#include "backlinedsp/ui/BigMeter.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/CardLogic.h"
#include "backlinedsp/ui/rack/KeyParamsLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <thread>
#include <typeinfo>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
#ifdef _WIN32
double processCpuSeconds()
{
    FILETIME creation, exitTime, kernel, user;
    GetProcessTimes(GetCurrentProcess(), &creation, &exitTime, &kernel, &user);
    const auto toSeconds = [](const FILETIME& f)
    { return static_cast<double>((static_cast<unsigned long long>(f.dwHighDateTime) << 32) | f.dwLowDateTime) / 1e7; };
    return toSeconds(kernel) + toSeconds(user);
}
#else
double processCpuSeconds()
{
    return 0.0;
}
#endif

// WS-137: abre una pantalla por la API pública común a la beta.4 y a la actual. Devuelve "ok" o el motivo.
std::string openView(RackView& rack, MockEngine& engine, const juce::String& name)
{
    if (name == "rack")
        rack.showView(RackView::MainView::Rack);
    else if (name == "chain")
        rack.showView(RackView::MainView::Chain);
    else if (name == "cues")
        rack.showView(RackView::MainView::Snapshots);
    else if (name == "io") // beta.4: pantalla I/O; actual: Canales > Dispositivo
        rack.showView(RackView::MainView::Io);
    else if (name == "channels")
    {
        if (rack.runAction("view:channels") != "ok")
            return "no disponible";
    }
    else if (name == "mapping")
    {
        if (rack.runAction("mode:mapping") != "ok")
            return "no disponible";
    }
    else if (name == "screen")
    {
        for (const auto& c : engine.state().channels)
            if (!c.slots.empty())
            {
                rack.showPluginScreen(true, c.slots.front().id);
                return rack.pluginScreenVisible() ? "ok" : "la pantalla de plugin no se abrió";
            }
        return "sin plugins";
    }
    else
        return "vista desconocida";
    return "ok";
}

// WS-150: pinta `c` (con sus hijos) en una imagen de software del tamaño de `root`, en su sitio dentro de `root`.
// La parte de `c` que se ve de verdad: su rectángulo recortado por todos sus ancestros hasta `root` (un contenido de
// Viewport mide más que lo que se ve, y pintarlo entero desde fuera del padre sobrestimaría su coste).
juce::Rectangle<int> visibleLocal(juce::Component& root, juce::Component& c)
{
    auto r = c.getLocalBounds();
    const juce::Component* p = &c;
    while (p != &root && p->getParentComponent() != nullptr)
    {
        auto* parent = p->getParentComponent();
        r = (r + p->getPosition()).getIntersection(parent->getLocalBounds());
        p = parent;
    }
    return r - root.getLocalPoint(&c, juce::Point<int>());
}

double paintInRootMs(juce::Component& root, juce::Component& c, juce::Image& img, int frames)
{
    const auto pos = root.getLocalPoint(&c, juce::Point<int>());
    const auto clip = visibleLocal(root, c);
    return profile::averageMs(frames,
                              [&]
                              {
                                  juce::Graphics g(img);
                                  g.setOrigin(pos);
                                  g.reduceClipRegion(clip);
                                  c.paintEntireComponent(g, false);
                              });
}

int countVisible(const juce::Component& c)
{
    int n = 1;
    for (auto* ch : c.getChildren())
        if (ch->isVisible())
            n += countVisible(*ch);
    return n;
}

// WS-150: árbol de pintado. `total` = pintar el componente con sus hijos; `propio` = total menos los totales de sus
// hijos visibles directos (su paint(), paintOverChildren y el recorte). Poda por debajo de `minMs`.
std::map<const juce::Component*, double> gContextCost; // coste de cada hijo DENTRO de su padre (dejando uno fuera)

double treeNode(juce::Component& root, juce::Component& c, juce::Image& img, int frames, int depth, int maxDepth,
                double minMs, std::string& out)
{
    const double total = paintInRootMs(root, c, img, frames);
    if (total < minMs)
        return total;
    for (auto* ch : c.getChildren()) // «ctx»: total del padre menos el total del padre sin este hijo
        if (ch->isVisible() && ch->getWidth() > 0 && ch->getHeight() > 0)
        {
            ch->setVisible(false);
            gContextCost[ch] = total - paintInRootMs(root, c, img, frames);
            ch->setVisible(true);
        }
    std::string childrenText;
    double childSum = 0.0;
    int visibleChildren = 0;
    for (auto* ch : c.getChildren())
        if (ch->isVisible() && ch->getWidth() > 0 && ch->getHeight() > 0)
        {
            ++visibleChildren;
            if (depth < maxDepth)
                childSum += treeNode(root, *ch, img, frames, depth + 1, maxDepth, minMs, childrenText);
            else
                childSum += paintInRootMs(root, *ch, img, frames);
        }
    // «solo»: el mismo componente con sus hijos ocultos (medida directa de su paint() y del recorte de hijos).
    double solo = 0.0;
    if (visibleChildren > 0)
    {
        std::vector<juce::Component*> hidden;
        for (auto* ch : c.getChildren())
            if (ch->isVisible())
            {
                ch->setVisible(false);
                hidden.push_back(ch);
            }
        solo = paintInRootMs(root, c, img, frames);
        for (auto* ch : hidden)
            ch->setVisible(true);
    }
    char l[320];
    const auto ctx = gContextCost.find(&c);
    std::snprintf(
        l, sizeof l, "%*s%-*s total=%7.3f ctx=%7.3f propio=%7.3f solo=%7.3f hijos=%d desc=%d alfa=%.2f %s %dx%d\n",
        depth * 2, "", std::max(1, 34 - depth * 2), profile::shortName(c).c_str(), total,
        ctx == gContextCost.end() ? 0.0 : ctx->second, total - childSum, solo, visibleChildren, countVisible(c) - 1,
        static_cast<double>(c.getAlpha()), c.getName().toRawUTF8(), c.getWidth(), c.getHeight());
    out += l;
    out += childrenText;
    return total;
}

void savePng(juce::Image& img, const juce::File& file)
{
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto stream = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        png.writeImageToStream(img, *stream);
    }
}

// WS-150 (experimento de la herramienta): pone alfa 1 a todo lo que esté atenuado y devuelve cuántos componentes eran.
int undimAll(juce::Component& c)
{
    int n = 0;
    if (c.getAlpha() < 1.0f)
    {
        c.setAlpha(1.0f);
        ++n;
    }
    for (auto* ch : c.getChildren())
        n += undimAll(*ch);
    return n;
}

int countDimmed(const juce::Component& c)
{
    int n = c.isVisible() && c.getAlpha() < 1.0f ? 1 : 0;
    for (auto* ch : c.getChildren())
        if (ch->isVisible())
            n += countDimmed(*ch);
    return n;
}

// WS-150 (experimento de la herramienta): la misma capa de transparencia que hace JUCE para un componente con alfa < 1,
// pero con el recorte ya reducido a los límites del componente (JUCE no recorta a los hijos con alfa y crea la capa del
// tamaño de todo el recorte del padre).
class ClippedAlphaImage final : public juce::CachedComponentImage
{
public:
    explicit ClippedAlphaImage(juce::Component& c) : owner(c)
    {
    }
    void paint(juce::Graphics& g) override
    {
        juce::Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(owner.getLocalBounds());
        if (g.isClipEmpty() || owner.getAlpha() <= 0.0f)
            return;
        g.beginTransparencyLayer(owner.getAlpha());
        owner.paintEntireComponent(g, true);
        g.endTransparencyLayer();
    }
    bool invalidateAll() override
    {
        return true;
    }
    bool invalidate(const juce::Rectangle<int>&) override
    {
        return true;
    }
    void releaseResources() override
    {
    }

private:
    juce::Component& owner;
};

int clipDimmed(juce::Component& c)
{
    int n = 0;
    if (c.getAlpha() < 1.0f)
    {
        c.setCachedComponentImage(new ClippedAlphaImage(c));
        ++n;
    }
    for (auto* ch : c.getChildren())
        n += clipDimmed(*ch);
    return n;
}

// WS-150 (experimento de la herramienta): `setBufferedToImage(true)` a todo componente atenuado.
int bufferDimmed(juce::Component& c)
{
    int n = 0;
    if (c.getAlpha() < 1.0f)
    {
        c.setBufferedToImage(true);
        ++n;
    }
    for (auto* ch : c.getChildren())
        n += bufferDimmed(*ch);
    return n;
}

double nowMs()
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// WS-180 (c): todos los BigMeter visibles bajo `c` (los de las tiras y los de la sección de salida).
void collectMeters(juce::Component& c, std::vector<BigMeter*>& out)
{
    if (auto* m = dynamic_cast<BigMeter*>(&c))
        out.push_back(m);
    for (auto* ch : c.getChildren())
        if (ch->isVisible())
            collectMeters(*ch, out);
}

// WS-180 (c): estados para las capturas: mute en el canal 2, solo en el 3 y bypass de cadena en el 1; niveles fijos en
// los medidores (verde, ámbar con pico, clip, bajo, bus) y en la salida. Sólo usa la API pública.
void applyCaptureStates(RackView& rack, MockEngine& engine)
{
    const auto& channels = engine.state().channels;
    if (channels.size() > 0)
        (void)engine.setChainBypass(channels[0].id, true);
    if (channels.size() > 1)
        (void)engine.setMute(channels[1].id, true);
    if (channels.size() > 2)
        (void)engine.setSolo(channels[2].id, true);
    const float levels[][2] = {{-18.0f, -24.0f}, {-7.0f, -10.0f}, {2.5f, -1.0f}, {-34.0f, -40.0f}, {-12.5f, -15.0f}};
    for (int i = 0; i < rack.columnCount(); ++i)
    {
        const auto& l = levels[static_cast<std::size_t>(i) % 5];
        ChannelMeters m;
        m.in = {l[0], l[1]};
        m.out = {l[0] - 2.0f, l[1] - 2.0f};
        rack.column(i)->setMeters(m);
    }
    rack.outputSection().setLevels(
        {{-9.0f, -12.0f}, {-1.0f, -3.0f}, {3.0f, -2.0f}, {-26.0f, -30.0f}, {-16.0f, -19.0f}, {-20.0f, -24.0f}},
        static_cast<std::int64_t>(juce::Time::getMillisecondCounter()));
}

double medianOf(std::vector<double> v)
{
    if (v.empty())
        return 0.0;
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}
} // namespace

struct Driver : juce::Timer
{
    Driver(RackView& r, MockEngine& e) : rack(r), engine(e), start(juce::Time::getMillisecondCounter())
    {
        startTimerHz(30);
    }
    ~Driver() override
    {
        stopTimer();
    }
    void timerCallback() override
    {
        const auto now = juce::Time::getMillisecondCounter();
        engine.update(static_cast<double>(now - start) / 1000.0);
        for (int i = 0; i < rack.columnCount(); ++i)
            rack.column(i)->setMeters(engine.meters(rack.column(i)->channelId()));
        rack.topBar().setCpuPercent(engine.cpuPercent());
    }
    RackView& rack;
    MockEngine& engine;
    juce::uint32 start;
};

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-rack-measure <directorio> [--label=] [--scenario=demo|stress] [--density=] "
                     "[--theme=] [--size=WxH] [--seconds=N] [--panels]\n";
        return 2;
    }
    const juce::File out(argv[1]);
    juce::String label = "rack";
    MockScenario scenario = MockScenario::Stress;
    Density density = Density::Normal;
    ThemeMode theme = ThemeMode::Dark;
    int width = 1366, height = 768, seconds = 20;
    bool panels = false;
    juce::String view = "rack"; // WS-137
    bool modeSwitch = false;
    bool animate = true;
    bool profile = false; // WS-097: desglose del repintado por componente
    bool tree = false;    // WS-150
    bool undim = false;
    bool bufferdim = false;
    bool clipdim = false;
    double treeMin = 0.05;
    bool phases = false;     // WS-150
    bool showOn = false;     // WS-180 (a): captura con el modo SHOW activo (la orden `show:1` del propio Rack)
    bool states = false;     // WS-180 (c): captura con mute/solo/bypass activos y niveles fijos en los medidores
    bool metersOnly = false; // WS-180 (c): repintado de sólo los medidores con señal en movimiento
    bool faders = false;     // WS-180 (c) ronda 3: hoja con faders estrechos y normales con el tirador en -60 y en 0 dB
    bool walk = false;    // WS-180 (c): recorrido de demostración de la tira (niveles, clip, fader, M/S/B, densidades)
    juce::String capture; // WS-150
    for (int i = 2; i < argc; ++i)
    {
        const juce::String a(argv[i]);
        const auto value = a.fromFirstOccurrenceOf("=", false, false);
        if (a.startsWith("--label="))
            label = value;
        else if (a == "--scenario=demo")
            scenario = MockScenario::Demo;
        else if (a == "--scenario=stress")
            scenario = MockScenario::Stress;
        else if (a == "--scenario=six")
            scenario = MockScenario::Six;
        else if (a == "--scenario=big")
            scenario = MockScenario::Big;
        else if (a.startsWith("--density="))
            density = value == "touch" ? Density::Touch : (value == "compact" ? Density::Compact : Density::Normal);
        else if (a.startsWith("--theme="))
            theme = value == "light" ? ThemeMode::Light : ThemeMode::Dark;
        else if (a.startsWith("--size="))
        {
            width = value.upToFirstOccurrenceOf("x", false, false).getIntValue();
            height = value.fromFirstOccurrenceOf("x", false, false).getIntValue();
        }
        else if (a.startsWith("--seconds="))
            seconds = std::max(1, value.getIntValue());
        else if (a == "--panels")
            panels = true;
        else if (a.startsWith("--view="))
            view = value;
        else if (a == "--modeswitch")
            modeSwitch = true;
        else if (a == "--no-animate")
            animate = false;
        else if (a == "--profile")
            profile = true;
        else if (a == "--tree")
            tree = true;
        else if (a.startsWith("--treemin="))
            treeMin = value.getDoubleValue();
        else if (a == "--clipdim")
            clipdim = true;
        else if (a == "--bufferdim")
            bufferdim = true;
        else if (a == "--undim")
            undim = true;
        else if (a == "--phases")
            phases = true;
        else if (a == "--show")
            showOn = true;
        else if (a == "--states")
            states = true;
        else if (a == "--meters")
            metersOnly = true;
        else if (a == "--walk")
            walk = true;
        else if (a == "--faders")
            faders = true;
        else if (a.startsWith("--capture="))
            capture = value;
    }

    EditionLimits limits = kFreeEditionLimits;
    if (scenario == MockScenario::Stress)
        limits.pluginInstances = EditionLimits::kUnlimited;
    std::unique_ptr<MockEngine> engine;
    std::string error;
    if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, scenario, limits, engine, error))
    {
        std::cerr << "No se pudo cargar el fixture: " << error << "\n";
        return 2;
    }
    RackViewOptions options;
    options.density = density;
    options.theme = theme;
    options.animate =
        false; // el Driver de abajo hace el mismo trabajo por la API pública (el timer del Rack cae en este montaje)
    RackView rack(*engine, options);
    rack.setSize(width, height);

    if (showOn)
        rack.runAction("show:1");
    std::string panelResult = "(sin mini-paneles)";
    if (view != "rack")
    {
        const auto r = openView(rack, *engine, view);
        panelResult = "(vista " + std::string(view.toRawUTF8()) + ": " + r + ")";
        if (r != "ok")
        {
            std::cout << panelResult << "\n";
            return 3;
        }
    }
    if (panels)
    {
        // v2: abre el mini-panel de la primera tarjeta de cada tira. En una versión que no lo conozca, no hace nada.
        panelResult = rack.runAction("panel:open");
    }

    auto& mm = *juce::MessageManager::getInstance();
    if (clipdim)
        std::cout << "EXPERIMENTO: --clipdim pone la capa recortada a " << clipDimmed(rack) << " componentes atenuados"
                  << std::endl;
    if (bufferdim)
        std::cout << "EXPERIMENTO: --bufferdim pone setBufferedToImage a " << bufferDimmed(rack)
                  << " componentes atenuados\n";
    if (capture.isNotEmpty() && !faders)
    {
        // WS-150: captura determinista (sin Driver ni animación): estado fijo del motor simulado, imagen de software.
        engine->update(0.5);
        engine->update(1.7);
        for (int i = 0; i < rack.columnCount(); ++i)
            rack.column(i)->setMeters(engine->meters(rack.column(i)->channelId()));
        if (states)
            applyCaptureStates(rack, *engine);
        mm.runDispatchLoopUntil(300);
        juce::Image shot(juce::Image::ARGB, std::max(1, width), std::max(1, height), true, juce::SoftwareImageType());
        {
            juce::Graphics g(shot);
            rack.paintEntireComponent(g, true);
        }
        savePng(shot, juce::File(capture));
        std::cout << "guardado " << capture << "\n";
        return 0;
    }
    if (faders)
    {
        // Hoja: por densidad (fila), fader estrecho (96 px) y normal (150 px) con el tirador en -60 dB y en 0 dB, y el
        // 0 y el -inf siguen identificables. Imagen de software, sin ventana.
        juce::Image sheet(juce::Image::ARGB, 4 * 170, 2 * 330, true, juce::SoftwareImageType());
        juce::Graphics g(sheet);
        g.fillAll(juce::Colour(theme == ThemeMode::Dark ? 0xff131519 : 0xffeceef0));
        int row = 0;
        for (const auto d : {Density::Normal, Density::Touch})
        {
            int col = 0;
            for (const int w : {96, 150})
                for (const float at : {kMinDb, 0.0f})
                {
                    BigFader f;
                    f.setStyle(theme, d, TextScale::Normal);
                    f.setSize(w, 300);
                    f.setValueDb(at);
                    juce::Graphics::ScopedSaveState state(g);
                    g.setOrigin(col * 170 + 10, row * 330 + 10);
                    f.paintEntireComponent(g, false);
                    ++col;
                }
            ++row;
        }
        savePng(sheet, juce::File(capture));
        std::cout << "guardado " << capture << "\n";
        return 0;
    }
    if (walk)
    {
        // WS-180 (c): demostración de uso de la tira. Para cada densidad monta un Rack nuevo (motor simulado, sin
        // ventana) y recorre: niveles en el medidor (segmentos, zona, retención, clip), el fader (valor, fila de cada
        // marca, gestos de teclado por la API del componente) y M / S / B (estado de la tira y del motor). Escribe lo
        // observado.
        std::string text;
        const auto line = [&](const std::string& l) { text += l + "\n"; };
        for (const auto d : {Density::Normal, Density::Touch})
        {
            std::unique_ptr<MockEngine> e2;
            std::string err;
            if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, scenario, limits, e2, err))
                return 2;
            RackViewOptions o;
            o.density = d;
            o.theme = theme;
            o.animate = false;
            RackView r(*e2, o);
            r.setSize(width, height);
            auto& col = *r.column(0);
            const auto id = col.channelId();
            const auto zoneName = [](MeterZone z)
            { return z == MeterZone::Red ? "rojo" : (z == MeterZone::Amber ? "ambar" : "verde"); };
            line(std::string("== Densidad ") + densityName(d) + " " + std::to_string(width) + "x" +
                 std::to_string(height) + ": tira 1 de " + std::to_string(r.columnCount()) + " (" +
                 std::to_string(col.getWidth()) + "x" + std::to_string(col.getHeight()) + "), cabecera hasta y=" +
                 std::to_string(col.cards().getY()) + ", nombre en x=" + std::to_string(col.titleBounds().getX()) +
                 " ancho " + std::to_string(col.titleBounds().getWidth()));
            const auto& m = col.inMeter();
            line("medidor IN: " + std::to_string(m.segments().count) + " segmentos de " +
                 std::to_string(m.segments().segPx) + " px + " + std::to_string(m.segments().gapPx) +
                 " px de hueco; verdes=" + std::to_string(m.segments().countIn(MeterZone::Green)) +
                 " ambar=" + std::to_string(m.segments().countIn(MeterZone::Amber)) +
                 " rojos=" + std::to_string(m.segments().countIn(MeterZone::Red)));
            for (const float level : {-60.0f, -30.0f, -18.0f, -12.5f, -6.0f, 0.0f, 3.0f, -30.0f})
            {
                const int before = col.inMeter().repaintRequests();
                ChannelMeters mm;
                mm.in = {level, level};
                mm.out = {level, level};
                col.setMeters(mm);
                const int lit = col.inMeter().segments().lit(level);
                char b[320];
                std::snprintf(
                    b, sizeof b,
                    "nivel %6.1f dB -> segmentos encendidos %3d/%d, el de arriba es %s; retencion %.1f dB; clip=%s; "
                    "pedidos de repintado +%d",
                    static_cast<double>(level), lit, col.inMeter().segments().count,
                    lit > 0 ? zoneName(col.inMeter().segments().zone(lit - 1)) : "(ninguno)",
                    static_cast<double>(col.inMeter().holdDb()), col.inMeter().clip() ? "si" : "no",
                    col.inMeter().repaintRequests() - before);
                line(b);
            }
            auto& f = col.fader();
            line("fader: " + std::to_string(f.getWidth()) + "x" + std::to_string(f.getHeight()) + ", tirador " +
                 std::to_string(f.thumbWidth()) + " px de ancho, escala con rotulos=" + (f.scaleFits() ? "si" : "no") +
                 ", recorrido " + std::to_string(static_cast<int>(f.trackBounds().getHeight())) + " px");
            for (const float db : {6.0f, 0.0f, -6.0f, -12.0f, -24.0f, -48.0f, -60.0f})
            {
                char b[160];
                std::snprintf(b, sizeof b, "  marca %+5.0f dB: fila %.1f (tirador con ese valor: centro %.1f)",
                              static_cast<double>(db), static_cast<double>(f.yForDb(db)),
                              static_cast<double>(f.thumbBounds(db).getCentreY()));
                line(b);
            }
            f.setValueDb(-12.0f, true);
            line("trim a -12 dB desde la tira: motor " + std::to_string(e2->state().channels[0].gainDb) +
                 " dB, lectura \"" + std::string(f.valueText().toRawUTF8()) + "\"");
            f.keyPressed(juce::KeyPress(juce::KeyPress::homeKey));
            line("tecla Inicio (0 dB): motor " + std::to_string(e2->state().channels[0].gainDb) + " dB, lectura \"" +
                 std::string(f.valueText().toRawUTF8()) + "\"");
            for (auto* t : {&col.muteToggle(), &col.soloToggle(), &col.bypassToggle()})
                t->toggle();
            const auto& ch = e2->state().channels[0];
            bool allBypassed = !ch.slots.empty();
            for (const auto& sl : ch.slots)
                allBypassed = allBypassed && sl.bypass;
            line(std::string("M / S / B encendidos: tira mute=") + (col.muteToggle().isActive() ? "si" : "no") +
                 " solo=" + (col.soloToggle().isActive() ? "si" : "no") + " bypass=" +
                 (col.bypassToggle().isActive() ? "si" : "no") + "; motor mute=" + (ch.mute ? "si" : "no") +
                 " solo=" + (ch.solo ? "si" : "no") + " todos los plugins en bypass=" + (allBypassed ? "si" : "no") +
                 " (tamano de cada boton " + std::to_string(col.muteToggle().getWidth()) + "x" +
                 std::to_string(col.muteToggle().getHeight()) + ")");
            (void)id;
            line("");
        }
        out.createDirectory();
        std::ofstream wlog(out.getChildFile("06-measure.log").getFullPathName().toStdString(), std::ios::app);
        wlog << text;
        std::cout << text;
        return 0;
    }
    if (metersOnly)
    {
        // WS-180 (c): 600 fotogramas (20 s a 30 Hz) con el motor simulado moviendo los niveles. Cada fotograma: entrega
        // de niveles a las tiras y a la salida (`setMeters`/`setLevels`) y pintado de TODOS los medidores en imagen de
        // software (cota superior: en la app JUCE sólo repinta los que cambian). Mediana y media por fotograma, en ms.
        std::vector<BigMeter*> meters;
        collectMeters(rack, meters);
        juce::Image img(juce::Image::ARGB, std::max(1, width), std::max(1, height), true, juce::SoftwareImageType());
        std::vector<double> feed, paint;
        for (int f = -30; f < 600; ++f) // los 30 primeros calientan fuentes y cachés
        {
            engine->update(2.0 + f / 30.0);
            const double t0 = nowMs();
            for (int i = 0; i < rack.columnCount(); ++i)
                rack.column(i)->setMeters(engine->meters(rack.column(i)->channelId()));
            rack.outputSection().setLevels(engine->outputMeters(),
                                           static_cast<std::int64_t>(juce::Time::getMillisecondCounter()));
            const double t1 = nowMs();
            for (auto* m : meters)
            {
                const auto pos = rack.getLocalPoint(m, juce::Point<int>());
                juce::Graphics g(img);
                g.setOrigin(pos);
                g.reduceClipRegion(m->getLocalBounds());
                m->paintEntireComponent(g, false);
            }
            const double t2 = nowMs();
            if (f >= 0)
            {
                feed.push_back(t1 - t0);
                paint.push_back(t2 - t1);
            }
        }
        double sf = 0.0, sp = 0.0;
        for (double v : feed)
            sf += v;
        for (double v : paint)
            sp += v;
        char l[400];
        std::snprintf(
            l, sizeof l,
            "%s: %s %s %dx%d medidores=%zu entrega(mediana/media)=%.4f/%.4f ms pintado_de_todos(mediana/media)="
            "%.3f/%.3f ms por fotograma\n",
            label.toRawUTF8(), densityName(density), theme == ThemeMode::Dark ? "oscuro" : "claro", width, height,
            meters.size(), medianOf(feed), sf / static_cast<double>(feed.size()), medianOf(paint),
            sp / static_cast<double>(paint.size()));
        out.createDirectory();
        std::ofstream mlog(out.getChildFile("06-measure.log").getFullPathName().toStdString(), std::ios::app);
        mlog << l;
        std::cout << l;
        return 0;
    }
    std::unique_ptr<Driver> driver;
    if (animate)
        driver = std::make_unique<Driver>(rack, *engine);
    for (int k = 0; k < 12; ++k)
        mm.runDispatchLoopUntil(500);
    if (tree)
    {
        // WS-150: árbol de pintado de la pantalla abierta (20 repintados por nodo, poda por debajo de 0,05 ms).
        juce::Image img(juce::Image::ARGB, std::max(1, width), std::max(1, height), true, juce::SoftwareImageType());
        std::string text;
        text += "componentes visibles atenuados (alfa < 1): " + std::to_string(countDimmed(rack)) + "\n";
        if (undim)
            text += "EXPERIMENTO: --undim pone alfa 1 a " + std::to_string(undimAll(rack)) + " componentes\n";
        treeNode(rack, rack, img, 20, 0, 12, treeMin, text);
        const std::string table = "arbol de pintado " + std::string(label.toRawUTF8()) +
                                  " (ms por repintado en imagen de software; propio = total - hijos visibles):\n" +
                                  text;
        out.createDirectory();
        std::ofstream tlog(out.getChildFile("06-measure.log").getFullPathName().toStdString(), std::ios::app);
        tlog << table;
        std::cout << table;
        return 0;
    }
    if (phases)
    {
        // WS-150: fases del cambio de modo partiendo del Rack. A = la secuencia de «ocultar» de showView, llamada a
        // llamada (parte del Rack, así que mide el coste fijo de cada showX(false)); B = showView(destino) entero
        // (incluye A); C = 1.a pintura completa; D = 2.a pintura inmediata. Mediana de 15.
        juce::Image softImage(juce::Image::ARGB, std::max(1, width), std::max(1, height), true,
                              juce::SoftwareImageType());
        const auto paintOnce = [&]
        {
            juce::Graphics g(softImage);
            rack.paintEntireComponent(g, true);
        };
        std::string table = "fases del cambio de modo " + std::string(label.toRawUTF8()) + " (ms, mediana de 15):\n";
        for (const char* v : {"chain", "cues", "io", "channels", "mapping"})
        {
            std::vector<double> a[6], b, c, d;
            std::string res = "ok";
            for (int i = 0; i < 15 && res == "ok"; ++i)
            {
                rack.showView(RackView::MainView::Rack);
                mm.runDispatchLoopUntil(100);
                double t = nowMs();
                const auto lap = [&](int k)
                {
                    const double n = nowMs();
                    a[k].push_back(n - t);
                    t = n;
                };
                rack.showPluginScreen(false);
                lap(0);
                rack.showChannels(false);
                lap(1);
                rack.showChain(false);
                lap(2);
                rack.showPlugins(false);
                lap(3);
                rack.showSnapshots(false);
                lap(4);
                rack.showMapping(false);
                lap(5);
                t = nowMs();
                res = openView(rack, *engine, v);
                b.push_back(nowMs() - t);
                t = nowMs();
                paintOnce();
                c.push_back(nowMs() - t);
                t = nowMs();
                paintOnce();
                d.push_back(nowMs() - t);
                mm.runDispatchLoopUntil(50);
            }
            char l[480];
            double aSum = 0.0;
            for (auto& x : a)
                aSum += medianOf(x);
            std::snprintf(l, sizeof l,
                          "  %-9s ocultar(A)=%.3f [pantallaPlugin=%.3f canales=%.3f cadena=%.3f biblioteca=%.3f "
                          "cues=%.3f mapping=%.3f] showView(B)=%.3f 1a_pintura(C)=%.3f 2a_pintura(D)=%.3f\n",
                          v, aSum, medianOf(a[0]), medianOf(a[1]), medianOf(a[2]), medianOf(a[3]), medianOf(a[4]),
                          medianOf(a[5]), medianOf(b), medianOf(c), medianOf(d));
            table += l;
        }
        // Dentro de showView: coste de `refresh()` (con la pantalla ya visible) y de `setVisible(true)` de Canales (la
        // subpestaña Dispositivo es la misma vista con otra pestaña).
        {
            std::vector<double> chRefresh, chShow, chTab, chDevRefresh, chDevScan;
            rack.showView(RackView::MainView::Channels);
            auto* cv = rack.channelsView();
            for (int i = 0; i < 15; ++i)
            {
                double t = nowMs();
                cv->refresh();
                chRefresh.push_back(nowMs() - t);
                cv->setVisible(false);
                t = nowMs();
                cv->setVisible(true);
                chShow.push_back(nowMs() - t);
                t = nowMs();
                cv->setTab(ChannelsTab::Device);
                chTab.push_back(nowMs() - t);
                t = nowMs();
                cv->refresh();
                chDevRefresh.push_back(nowMs() - t);
                t = nowMs();
                cv->ensureDevice().ensureScanned();
                chDevScan.push_back(nowMs() - t);
                cv->setTab(ChannelsTab::Channels);
            }
            rack.showView(RackView::MainView::Rack);
            char l[400];
            std::snprintf(l, sizeof l,
                          "  dentro de showView: Canales refresh=%.3f setVisible(true)=%.3f setTab(Dispositivo)=%.3f | "
                          "con Dispositivo: refresh=%.3f ensureScanned=%.3f\n",
                          medianOf(chRefresh), medianOf(chShow), medianOf(chTab), medianOf(chDevRefresh),
                          medianOf(chDevScan));
            table += l;
        }
        out.createDirectory();
        std::ofstream flog(out.getChildFile("06-measure.log").getFullPathName().toStdString(), std::ios::app);
        flog << table;
        std::cout << table;
        return 0;
    }
    if (modeSwitch)
    {
        // WS-137: cada cambio parte del Rack y cronometra openView + una primera pintura completa (en software).
        std::string table = "cambio de modo " + std::string(label.toRawUTF8()) + " (ms, mediana de 15):\n";
        juce::Image softImage(juce::Image::ARGB, std::max(1, width), std::max(1, height), true,
                              juce::SoftwareImageType());
        for (const char* v : {"chain", "cues", "io", "channels", "mapping", "screen"})
        {
            std::vector<double> ms;
            std::string res = "ok";
            for (int i = 0; i < 15 && res == "ok"; ++i)
            {
                openView(rack, *engine, "rack");
                mm.runDispatchLoopUntil(100);
                const auto t = std::chrono::steady_clock::now();
                res = openView(rack, *engine, v);
                {
                    juce::Graphics g(softImage); // primera pintura en imagen de software (sin crear imagen nativa)
                    rack.paintEntireComponent(g, true);
                }
                ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
                mm.runDispatchLoopUntil(50);
            }
            char l[160];
            if (res != "ok")
                std::snprintf(l, sizeof l, "  %-9s no disponible (%s)\n", v, res.c_str());
            else
            {
                const double first = ms.front();
                std::sort(ms.begin(), ms.end());
                std::snprintf(l, sizeof l, "  %-9s mediana=%.2f ms min=%.2f max=%.2f (la 1.a: %.2f)\n", v,
                              ms[ms.size() / 2], ms.front(), ms.back(), first);
            }
            table += l;
        }
        openView(rack, *engine, "rack");
        out.createDirectory();
        std::ofstream mlog(out.getChildFile("06-measure.log").getFullPathName().toStdString(), std::ios::app);
        mlog << table;
        std::cout << table;
        return 0;
    }
    const auto cpu0 = processCpuSeconds();
    const auto t0 = std::chrono::steady_clock::now();
    mm.runDispatchLoopUntil(seconds * 1000);
    const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    const double cpu = processCpuSeconds() - cpu0;

    constexpr int frames = 30;
    (void)rack.createComponentSnapshot(rack.getLocalBounds(), true, 1.0f); // calentamiento de fuentes
    const auto p0 = std::chrono::steady_clock::now();
    for (int i = 0; i < frames; ++i)
        (void)rack.createComponentSnapshot(rack.getLocalBounds(), true, 1.0f);
    const double paintMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - p0).count() / frames;

    if (profile)
    {
        // WS-097: desglose. El repintado histórico (imagen nativa) incluye crear la imagen; se separa del pintado.
        const double createMs = profile::nativeImageCreationMs(rack.getLocalBounds(), frames);
        const double softMs = profile::paintWholeMs(rack, frames);
        const auto rows = profile::byComponent(rack, frames);
        const double sum = profile::sumDirect(rows);
        std::string table = "desglose " + std::string(label.toRawUTF8()) +
                            " (ms por repintado en imagen de software):"
                            "\n";
        for (const auto& r : rows)
        {
            char l[256];
            std::snprintf(l, sizeof l,
                          "  %s%-28s %8.3f ms"
                          "\n",
                          r.depth == 0 ? "" : "    ", r.name.c_str(), r.ms);
            table += l;
        }
        char l[512];
        std::snprintf(
            l, sizeof l,
            "  suma de hijos directos=%.3f ms | Rack entero en software=%.3f ms | crear imagen nativa=%.3f ms "
            "| snapshot nativo (metodo historico)=%.3f ms"
            "\n",
            sum, softMs, createMs, paintMs);
        table += l;
        out.createDirectory();
        std::ofstream plog(out.getChildFile("06-measure.log").getFullPathName().toStdString(), std::ios::app);
        plog << table;
        std::cout << table;
    }

    // WS-187: cuántas tiras y plugins tiene la sesión y cuántas tiras caen dentro del Rack visible (el repintado sólo
    // recorre las que se ven): explica que 6 y 16 canales cuesten parecido.
    int visibleStrips = 0, slotCount = 0;
    for (int i = 0; i < rack.columnCount(); ++i)
    {
        const auto* column = rack.column(i);
        if (column != nullptr && column->isVisible() && rack.getLocalBounds().intersects(column->getBounds()))
            ++visibleStrips;
    }
    for (const auto& ch : engine->state().channels)
        slotCount += static_cast<int>(ch.slots.size());
    const std::string census = "tiras=" + std::to_string(rack.columnCount()) +
                               " visibles=" + std::to_string(visibleStrips) + " slots=" + std::to_string(slotCount);
    const unsigned cores = std::max(1u, std::thread::hardware_concurrency());
    char line[640];
    std::snprintf(line, sizeof line,
                  "%s: %s %s %dx%d, ventana=%ds cpu_s=%.3f nucleos=%u cpu_un_nucleo=%.2f%% cpu_total_equipo=%.3f%% | "
                  "repintado completo=%.2f ms (techo a 30 Hz=%.2f%% de un nucleo) | %s | %s",
                  label.toRawUTF8(), densityName(density), theme == ThemeMode::Dark ? "oscuro" : "claro", width, height,
                  static_cast<int>(wall), cpu, cores, 100.0 * cpu / wall, 100.0 * cpu / wall / cores, paintMs,
                  paintMs * 30.0 / 10.0, panelResult.c_str(), census.c_str());
    out.createDirectory();
    std::ofstream log(out.getChildFile("06-measure.log").getFullPathName().toStdString(), std::ios::app);
    log << line << std::endl;
    std::cout << line << std::endl;
    return 0;
}
