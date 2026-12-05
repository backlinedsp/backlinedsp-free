// WS-219 (b3): capturas SIN ventana del botón «Escuchar entrada» bajo el fader de entrada de la pantalla de plugin, en
// reposo, pulsado (encendido con el estado publicado) y encendido por otro cliente; Clásico oscuro, Normal y Táctil,
// 1366 px, con el tamaño de serie y con el grande de la parte a, con la fuente simulada (MockEngine). La vista se pinta
// en una imagen: no se crea ninguna ventana de escritorio, no se abre ningún dispositivo y no se simula ninguna entrada
// (el botón se pulsa por su API). Uso: backlinedsp-ws219b3-capture <directorio-de-salida>. No es un test: se lanza a
// mano.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/PanelSideLogic.h"

#include <filesystem>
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
    s.channels = {voz, bajo};
    s.plugins = {makePlugin(1, "EQ voz"), makePlugin(2, "Comp voz"), makePlugin(3, "Comp bajo")};
    s.nextId.ch = 3;
    s.nextId.pl = 4;
    return s;
}

struct Rig
{
    Rig(Density d, int width, int height, bool published = true, const std::filesystem::path& prefs = {},
        int naturalW = 600, bool autoOpen = false)
    {
        engine = std::make_unique<MockEngine>(session(), EditionLimits::unlimited());
        engine->setStageGainsPublished(published);
        engine->setInputListenPublished(true);
        for (std::uint32_t n = 1; n <= 3; ++n)
        {
            engine->setHasEditor(pl(n), true);
            engine->setEditorNaturalSize(pl(n), naturalW, 536);
        }
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        options.theme = ThemeMode::Dark; // Clásico oscuro
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        if (!prefs.empty())
            rack->setUiPrefsDirectory(prefs);
        rack->onPluginScreenCreated = [autoOpen](PluginScreen& s)
        {
            s.setForegroundRequests(false); // nunca pide el primer plano
            s.setDisplayOverride(0);
            s.setAutoOpenAllowed(autoOpen);
        };
        rack->floatingEditors().setAreasOverride({{0, 0, 1920, 1040}});
        rack->floatingEditors().setDisplayOverride(0);
        rack->setSize(width, height);
        rack->setVisible(true); // sin ventana: sólo la marca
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

void save(Rig& rig, const juce::File& file, const juce::String& legend = {})
{
    auto image = rig.rack->createComponentSnapshot(rig.rack->getLocalBounds(), true, 1.0f);
    auto* screen = rig.rack->pluginScreen();
    if (legend.isNotEmpty() && screen != nullptr && screen->isVisible() && !screen->bodyBounds().isEmpty())
    {
        juce::Graphics g(image);
        g.setColour(juce::Colours::white.withAlpha(0.38f));
        g.setFont(15.0f);
        g.drawFittedText(legend, rig.rack->getLocalArea(screen, screen->bodyBounds()).reduced(24),
                         juce::Justification::centred, 3);
    }
    saveImage(image, file);
}

int failures = 0;
void expect(bool ok, const std::string& what)
{
    std::cout << (ok ? "  [ok] " : "  [FALLO] ") << what << "\n";
    if (!ok)
        ++failures;
}

juce::MouseEvent eventAt(juce::Component& c, int screenX, int clicks, bool dragged)
{
    const auto local =
        c.getLocalPoint(nullptr, juce::Point<int>(screenX, c.localPointToGlobal(juce::Point<int>(0, 60)).y));
    const auto pf = local.toFloat();
    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pf, juce::ModifierKeys(), 0.0f, 0.0f,
                            0.0f, 0.0f, 0.0f, &c, &c, juce::Time::getCurrentTime(), pf, juce::Time::getCurrentTime(),
                            clicks, dragged);
}

int borderX(juce::Component& edge, int local)
{
    return edge.localPointToGlobal(juce::Point<int>(local, 60)).x;
}

std::string widths(PluginScreen& s)
{
    return "franja " + std::to_string(s.inputStripBounds().getWidth()) + " px, columna derecha " +
           std::to_string(s.channelColumnBounds().getWidth()) + " px, hueco del editor " +
           std::to_string(s.bodyBounds().getWidth()) + " x " + std::to_string(s.bodyBounds().getHeight()) + " px";
}

void drag(PluginScreen& s, juce::Component& edge, int local, int dx)
{
    const int x0 = borderX(edge, local);
    edge.mouseDown(eventAt(edge, x0, 1, false));
    edge.mouseDrag(eventAt(edge, x0 + dx, 1, true));
    edge.mouseUp(eventAt(edge, x0 + dx, 1, true));
    (void)s;
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws219b3-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const bool touch = density == Density::Touch;
        const int h = touch ? 900 : 768;
        const std::string tag = std::string(touch ? "tactil" : "normal") + "-1366";
        std::cout << "== " << tag << "\n";
        for (const int fs : {0, 2})
        {
            const std::string sz = fs == 0 ? "serie" : "grande";
            for (const char* state : {"reposo", "pulsado", "otro-cliente"})
            {
                Rig r(density, 1366, h);
                r.engine->setInputGainDb(ch(1), 6.0f);
                auto& s = r.open(1);
                s.setFaderSizes(fs, fs);
                const bool pressed = std::string(state) == "pulsado";
                const bool other = std::string(state) == "otro-cliente";
                if (pressed)
                    s.inputStrip().listenButton().press();
                if (other)
                {
                    r.engine->setOtherClientListening(ch(1), true);
                    s.refresh();
                }
                r.feedMeters(s);
                auto& b = s.inputStrip().listenButton();
                std::cout << sz << " / " << state << ": boton " << b.getWidth() << " x " << b.getHeight()
                          << " px, columnas de " << s.inputStripBounds().getWidth() << " px, hueco del editor "
                          << s.bodyBounds().getWidth() << " px, ordenes " << r.engine->inputListenOrders().size()
                          << ", encendido " << (r.engine->state().channels[0].listenInput ? "si" : "no") << "\n";
                expect(s.inputStrip().listenShown() && b.getHeight() == s.channelColumn().muteToggle().getHeight(),
                       "el boton esta bajo el fader y mide lo que la M");
                expect(r.engine->state().channels[0].listenInput == (pressed || other),
                       "solo se enciende con el estado publicado");
                save(r, out.getChildFile("01-boton-" + juce::String(state) + "-" + juce::String(sz) + "-" +
                                         juce::String(tag) + ".png"));
                if (pressed)
                    b.release();
            }
        }
    }
    const int desktopAfter = juce::Desktop::getInstance().getNumComponents();
    std::cout << "ventanas de escritorio antes/despues: " << desktopBefore << "/" << desktopAfter << "\n";
    if (failures != 0)
        std::cout << "FALLOS: " << failures << "\n";
    return (desktopAfter == desktopBefore && failures == 0) ? 0 : 4;
}
