// WS-219 (a): capturas SIN ventana de las columnas de fader de ancho ajustable en la pantalla de plugin (franja de
// entrada a la izquierda y columna del canal a la derecha, con su borde de arrastre): los tres tamaños (de serie, medio
// y grande), Clásico oscuro, Normal y Táctil, 1366 x 768 (Táctil 1366 x 900) y 1920 x 1080, con la fuente simulada
// (MockEngine); más el arrastre del borde en curso (la columna siguiendo al puntero), el motor que no publica las
// claves (sólo la columna derecha, con su borde), SHOW, y el guion de uso: arrastrar, soltar, doble toque, persistencia
// por densidad y plegado automático. La vista se pinta en una imagen: no se crea ninguna ventana de escritorio, no se
// abre ningún dispositivo y no se simula ninguna entrada (los eventos de ratón se envían al componente por su API). Las
// ventanas nativas del editor no salen en un snapshot: el hueco se marca con una leyenda. Uso:
// backlinedsp-ws219a-capture <directorio-de-salida>. No es un test: se lanza a mano.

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
        std::cerr << "uso: backlinedsp-ws219a-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();
    const juce::String legend; // sin leyenda: el marcador tapaba tarjetas de parámetros
    const char* sizeName[3] = {"serie", "medio", "grande"};

    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto size : {std::pair<int, int>{1366, 768}, std::pair<int, int>{1920, 1080}})
        {
            const bool touch = density == Density::Touch;
            const int w = size.first;
            const int h = touch && w == 1366 ? 900 : size.second;
            const std::string tag = std::string(touch ? "tactil" : "normal") + "-" + std::to_string(w);
            std::cout << "== " << tag << "\n";
            for (int fs = 0; fs < 3; ++fs)
            {
                Rig r(density, w, h);
                r.engine->setInputGainDb(ch(1), 6.0f);
                auto& s = r.open(1);
                s.setFaderSizes(fs, fs);
                r.feedMeters(s);
                std::cout << "tamaño " << sizeName[fs] << ": " << widths(s) << "\n";
                expect(s.faderSize() == fs && s.inputStripBounds().getWidth() == s.channelColumnBounds().getWidth(),
                       "las dos columnas del mismo ancho con el tamaño " + std::string(sizeName[fs]));
                save(r,
                     out.getChildFile("01-pantalla-" + juce::String(fs) + "-" + juce::String(sizeName[fs]) + "-" +
                                      juce::String(tag) + ".png"),
                     legend);
            }
            {
                // Arrastre en curso: la columna sigue al puntero (entre dos tamaños), aún sin soltar
                Rig r(density, w, h);
                r.engine->setInputGainDb(ch(1), 6.0f);
                auto& s = r.open(1);
                r.feedMeters(s);
                auto& e = s.stripEdge();
                const int x0 = borderX(e, e.borderX());
                e.mouseDown(eventAt(e, x0, 1, false));
                e.mouseDrag(eventAt(e, x0 + 48, 1, true));
                std::cout << "arrastrando +48 px: " << widths(s) << "\n";
                expect(e.dragging() && s.inputStripBounds().getWidth() == s.channelColumnBounds().getWidth(),
                       "mientras se arrastra, la columna sigue al puntero y la otra la acompaña");
                save(r, out.getChildFile("02-arrastrando-" + juce::String(tag) + ".png"), legend);
                e.mouseUp(eventAt(e, x0 + 48, 1, true));
                expect(s.faderSize() == 2, "al soltar encaja en el más cercano (grande)");
            }
            {
                // Motor que no publica las claves: sólo la columna derecha, con su borde y el medidor de entrada
                Rig r(density, w, h, false);
                auto& s = r.open(1);
                s.setFaderSizes(2, 2);
                r.feedMeters(s);
                std::cout << "motor sin claves, tamaño grande: " << widths(s) << "\n";
                expect(!s.stripEdge().isVisible() && s.channelEdge().isVisible(),
                       "sin las claves del motor no hay franja y el borde de la columna derecha sí está");
                save(r, out.getChildFile("03-sin-claves-grande-" + juce::String(tag) + ".png"), legend);
            }
            {
                // SHOW: el borde funciona (no es routing)
                Rig r(density, w, h);
                r.engine->setShowMode(true);
                auto& s = r.open(1);
                s.setFaderSizes(1, 1);
                r.feedMeters(s);
                save(r, out.getChildFile("04-show-medio-" + juce::String(tag) + ".png"), legend);
            }
        }

    // ---- guion de uso (08-funcionamiento): arrastrar, soltar, doble toque, persistencia y plegado automático
    // ----------
    std::cout << "== guion de uso\n";
    const auto prefs = std::filesystem::temp_directory_path() / "ws219a-capture-prefs";
    std::error_code ec;
    std::filesystem::remove_all(prefs, ec);
    std::filesystem::create_directories(prefs, ec);
    {
        Rig r(Density::Normal, 1366, 768, true, prefs);
        auto& s = r.open(1);
        std::cout << "1. De serie: " << widths(s) << "\n";
        expect(s.inputStripBounds().getWidth() == 68 && s.bodyBounds().getWidth() == 962, "68 px y hueco de 962 px");
        drag(s, s.stripEdge(), s.stripEdge().borderX(), 30);
        std::cout << "2. Arrastro el borde de la franja +30 px y suelto: " << widths(s) << "\n";
        expect(s.faderSize() == 1 && s.inputStripBounds().getWidth() == 96 && s.channelColumnBounds().getWidth() == 96,
               "encaja en el medio: las dos columnas a 96 px");
        drag(s, s.channelEdge(), s.channelEdge().borderX(), -50);
        std::cout << "3. Arrastro el borde de la columna del canal -50 px y suelto: " << widths(s) << "\n";
        expect(s.faderSize() == 2 && s.inputStripBounds().getWidth() == 128 &&
                   s.channelColumnBounds().getWidth() == 128,
               "encaja en el grande: 128 px las dos");
        auto& e = s.stripEdge();
        const int x = borderX(e, e.borderX());
        e.mouseDown(eventAt(e, x, 1, false));
        e.mouseUp(eventAt(e, x, 1, false));
        e.mouseDown(eventAt(e, x, 2, false));
        e.mouseUp(eventAt(e, x, 2, false));
        e.mouseDoubleClick(eventAt(e, x, 2, false));
        std::cout << "4. Doble toque en el borde: " << widths(s) << "\n";
        expect(s.faderSize() == 0 && s.inputStripBounds().getWidth() == 68, "vuelve al tamaño de serie");
        drag(s, s.stripEdge(), s.stripEdge().borderX(), 60);
    }
    {
        UiPrefs saved(prefs);
        saved.load();
        std::cout << "5. ui-prefs.json guarda normal=" << saved.pluginFaderSizeNormal.value_or(-1)
                  << " touch=" << saved.pluginFaderSizeTouch.value_or(-1) << " (-1 = sin fijar)\n";
        expect(saved.pluginFaderSizeNormal.value_or(-1) == 2 && !saved.pluginFaderSizeTouch.has_value(),
               "se guarda sólo la densidad Normal");
        Rig again(Density::Normal, 1366, 768, true, prefs);
        auto& s = again.open(1);
        std::cout << "6. Nueva sesión en Normal: " << widths(s) << "\n";
        expect(s.faderSize() == 2 && s.inputStripBounds().getWidth() == 128, "el tamaño se recuerda");
        Rig touch(Density::Touch, 1366, 900, true, prefs);
        auto& t = touch.open(1);
        std::cout << "7. Nueva sesión en Táctil: " << widths(t) << "\n";
        expect(t.faderSize() == 0 && t.inputStripBounds().getWidth() == 82, "Táctil va por separado: de serie");
    }
    {
        // plegado automático: un editor de 900 px no cabe con el tamaño grande; se pliega la cadena, no los faders
        Rig r(Density::Normal, 1366, 768, true, prefs, 900, true);
        auto& s = r.open(1);
        r.engine->completeDeferredEditorShows();
        s.flushFollow();
        std::cout << "8. Editor de 900 px con el tamaño grande: " << widths(s) << "\n";
        expect(s.foldDecision().left == SideFold::Collapsed && s.foldDecision().leftReason == SideFoldReason::Auto &&
                   s.faderSize() == 2 && s.channelColumnBounds().getWidth() == 128,
               "se pliega sola la cadena; los faders siguen a 128 px y la preferencia no cambia");
        r.feedMeters(s);
        save(r, out.getChildFile("05-plegado-automatico-grande-normal-1366.png"), legend);
        UiPrefs saved(prefs);
        saved.load();
        expect(saved.pluginFaderSizeNormal.value_or(-1) == 2, "ui-prefs.json sigue con normal=2");
    }
    std::filesystem::remove_all(prefs, ec);

    const int desktopAfter = juce::Desktop::getInstance().getNumComponents();
    std::cout << "ventanas de escritorio antes/despues: " << desktopBefore << "/" << desktopAfter << "\n";
    if (failures != 0)
        std::cout << "FALLOS: " << failures << "\n";
    return (desktopAfter == desktopBefore && failures == 0) ? 0 : 4;
}
