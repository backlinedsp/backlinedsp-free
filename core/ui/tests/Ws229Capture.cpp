// WS-229: capturas SIN ventana de (a) la biblioteca como lateral dentro de la pantalla de plugin (con plugin y con
// canal vacío) y de (c) «Escuchar entrada» y «Escuchar sin plugin» apagados y fijos; Clásico oscuro, Normal y Táctil,
// 1366 px, con la fuente simulada (MockEngine). La vista se pinta en una imagen: no se crea ninguna ventana de
// escritorio, no se abre ningún dispositivo y no se simula ninguna entrada (los botones se tocan por su API con un
// reloj inyectado). El editor nativo no se pinta aquí (es una ventana del motor): la leyenda marca dónde queda la
// carátula. Uso: backlinedsp-ws229-capture <directorio-de-salida>. No es un test: se lanza a mano.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/PluginLibraryView.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <iostream>
#include <memory>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace chain_test;

namespace
{
void saveImage(const juce::Image& image, const juce::File& file)
{
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto stream = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        png.writeImageToStream(image, *stream);
    }
    std::cout << "guardado " << file.getFullPathName() << "\n";
}

SessionModel session()
{
    SessionModel s;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    auto voz = makeChannel(1, "Voz", 1, 1);
    voz.chain = {PluginId{1}, PluginId{2}};
    auto bajo = makeChannel(2, "Bajo", 2, 2);
    bajo.chain = {PluginId{3}};
    auto vacio = makeChannel(3, "Coro", 3, 3);
    s.channels = {voz, bajo, vacio};
    s.plugins = {makePlugin(1, "EQ voz"), makePlugin(2, "Comp voz"), makePlugin(3, "Comp bajo")};
    s.nextId.ch = 4;
    s.nextId.pl = 4;
    return s;
}

struct FakeClock
{
    explicit FakeClock(HoldButton& b)
    {
        b.clock = [this] { return now; };
    }
    std::int64_t now = 1000;
};

juce::MouseEvent mouseAt(juce::Component& c, juce::Point<int> p)
{
    const auto pf = p.toFloat();
    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pf, juce::ModifierKeys(), 0.0f, 0.0f,
                            0.0f, 0.0f, 0.0f, &c, &c, juce::Time::getCurrentTime(), pf, juce::Time::getCurrentTime(), 1,
                            false);
}

/// Un toque corto de reloj inyectado: enciende y deja fijo.
void tap(HoldButton& b)
{
    FakeClock clock(b);
    b.mouseDown(mouseAt(b, {10, 10}));
    clock.now += 120;
    b.mouseUp(mouseAt(b, {10, 10}));
}

struct Rig
{
    Rig(Density d, int width, int height)
    {
        engine = std::make_unique<MockEngine>(session(), EditionLimits::unlimited());
        engine->setStageGainsPublished(true);
        engine->setInputListenPublished(true);
        engine->setPluginListenPublished(true);
        for (std::uint32_t n = 1; n <= 3; ++n)
        {
            engine->setHasEditor(pl(n), true);
            engine->setEditorNaturalSize(pl(n), 600, 536);
        }
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        options.theme = ThemeMode::Dark; // Clásico oscuro
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->onPluginScreenCreated = [](PluginScreen& s)
        {
            s.setForegroundRequests(false);
            s.setDisplayOverride(0);
            s.setAutoOpenAllowed(false);
        };
        rack->floatingEditors().setAreasOverride({{0, 0, 1920, 1040}});
        rack->floatingEditors().setDisplayOverride(0);
        rack->setSize(width, height);
        rack->setVisible(true);
    }
    ~Rig()
    {
        rack->floatingEditors().closeAll();
    }
    PluginScreen& open(std::uint32_t plugin)
    {
        rack->showPluginScreen(true, pl(plugin));
        return *rack->pluginScreen();
    }
    PluginScreen& openEmpty()
    {
        rack->showPluginScreen(true, PluginId{}, ch(3));
        return *rack->pluginScreen();
    }
    void feedMeters(PluginScreen& s)
    {
        for (const double t : {1.1, 1.4, 1.7})
        {
            engine->update(t);
            s.updateMeters();
        }
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

/// Guarda el Rack entero; con `legend` la escribe en la parte visible de la carátula (el editor nativo no se pinta).
juce::Image snapshot(Rig& rig, const juce::String& legend = {})
{
    auto image = rig.rack->createComponentSnapshot(rig.rack->getLocalBounds(), true, 1.0f);
    auto* screen = rig.rack->pluginScreen();
    if (legend.isNotEmpty() && screen != nullptr && screen->isVisible() && !screen->bodyBounds().isEmpty())
    {
        auto area = rig.rack->getLocalArea(screen, screen->bodyBounds());
        if (rig.rack->librarySideOpen())
            area.setRight(std::min(area.getRight(), rig.rack->pluginsView()->getX()));
        juce::Graphics g(image);
        g.setColour(juce::Colours::white.withAlpha(0.38f));
        g.setFont(15.0f);
        g.drawFittedText(legend, area.reduced(24), juce::Justification::centred, 3);
    }
    return image;
}

int failures = 0;
void expect(bool ok, const std::string& what)
{
    std::cout << (ok ? "  [ok] " : "  [FALLO] ") << what << "\n";
    if (!ok)
        ++failures;
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws229-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const bool touch = density == Density::Touch;
        const int h = touch ? 900 : 768;
        const juce::String tag = juce::String(touch ? "tactil" : "normal") + "-1366";
        std::cout << "== " << tag << "\n";
        {
            // (a) con plugin: «+ Plugin» abre la biblioteca como lateral; el editor se ve oculto (leyenda)
            Rig r(density, 1366, h);
            auto& s = r.open(1);
            r.feedMeters(s);
            saveImage(snapshot(r, juce::String::fromUTF8(
                                      "carátula del plugin (el editor nativo se oculta con el lateral abierto)")),
                      out.getChildFile("a-01-cerrado-con-plugin-" + tag + ".png"));
            s.chainColumn().addButton().onClick();
            expect(r.rack->librarySideOpen() && r.rack->pluginScreenVisible(),
                   "con plugin: lateral abierto y pantalla abierta");
            const auto drawer = r.rack->pluginsView()->getBounds() - s.getPosition();
            std::cout << "con plugin: lateral " << drawer.getWidth() << " px (x " << drawer.getX() << "-"
                      << drawer.getRight() << "), franja de entrada hasta x " << s.inputStripBounds().getRight()
                      << ", cadena hasta x " << s.chainColumnBounds().getRight() << ", caratula "
                      << s.bodyBounds().getWidth() << " px de los que quedan "
                      << (drawer.getX() - s.bodyBounds().getX()) << " px\n";
            expect(!drawer.intersects(s.inputStripBounds()) && !drawer.intersects(s.chainColumnBounds()),
                   "con plugin: el lateral no tapa la franja de entrada ni la cadena");
            saveImage(snapshot(r, juce::String::fromUTF8(
                                      "carátula del plugin (el editor nativo se oculta con el lateral abierto)")),
                      out.getChildFile("a-02-lateral-con-plugin-" + tag + ".png"));
        }
        {
            // (a) canal vacío
            Rig r(density, 1366, h);
            auto& s = r.openEmpty();
            saveImage(snapshot(r), out.getChildFile("a-03-canal-vacio-cerrado-" + tag + ".png"));
            s.addFirstButton().onClick();
            expect(r.rack->librarySideOpen() && s.emptyMode(),
                   "canal vacio: lateral abierto dentro de la pantalla vacia");
            saveImage(snapshot(r), out.getChildFile("a-04-lateral-canal-vacio-" + tag + ".png"));
        }
        {
            // (c) los dos botones apagados y fijos
            Rig r(density, 1366, h);
            r.engine->setInputGainDb(ch(1), 6.0f);
            auto& s = r.open(1);
            r.feedMeters(s);
            saveImage(snapshot(r), out.getChildFile("c-01-botones-apagados-" + tag + ".png"));
            tap(s.inputStrip().listenButton());
            tap(s.listenButton());
            s.refresh();
            r.feedMeters(s);
            expect(s.inputStrip().listenButton().latched() && s.listenButton().latched(),
                   "los dos botones quedan fijos tras un toque corto");
            expect(r.engine->state().channels[0].listenInput && s.listening(), "el estado publicado los enciende");
            std::cout << "ordenes: entrada " << r.engine->inputListenOrders().size() << ", sin plugin "
                      << r.engine->pluginListenOrders().size() << "\n";
            saveImage(snapshot(r), out.getChildFile("c-02-botones-fijos-" + tag + ".png"));
            tap(s.inputStrip().listenButton());
            tap(s.listenButton());
            expect(!s.inputStrip().listenButton().held() && !s.listening(), "otro toque los apaga");
        }
    }
    const int desktopAfter = juce::Desktop::getInstance().getNumComponents();
    std::cout << "ventanas de escritorio antes/despues: " << desktopBefore << "/" << desktopAfter << "\n";
    if (failures != 0)
        std::cout << "FALLOS: " << failures << "\n";
    return (desktopAfter == desktopBefore && failures == 0) ? 0 : 4;
}
