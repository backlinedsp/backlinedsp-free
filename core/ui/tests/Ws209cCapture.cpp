// WS-209 (c): capturas SIN ventana de la pantalla de plugin con la columna izquierda (la cadena en tarjetas), Clásico
// oscuro, Normal y Táctil, 1366 x 768 y 1920 x 1080, con la fuente simulada (MockEngine), y guion de uso: cambiar de
// plugin por tarjeta, ON/BYP desde la tarjeta, plegar y desplegar a mano (órdenes `editor.show` contadas) y «+ Plugin».
// La vista se pinta en una imagen: no se crea ninguna ventana de escritorio, no se abre ningún dispositivo y no se
// simula ninguna entrada. Las ventanas nativas del editor no salen en un snapshot: el hueco lleva una leyenda. Uso:
// backlinedsp-ws209c-capture <directorio-de-salida>. No es un test: se lanza a mano.

#include "CaptureSamples.h" // WS-328
#include "CaptureSession.h" // WS-333
#include "CaptureSource.h"  // WS-333
#include "ChainTestSupport.h"
#include "backlinedsp/ui/PanelSideColumns.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <iostream>
#include <memory>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace chain_test;
using Kind = MockEngine::EditorCall::Kind;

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
    s.name = backlinedsp::ui::capture_lang::sample("Directo", "Live"); // WS-328
    s.audio.sampleRate = 48000.0;
    auto voz = makeChannel(1, "Voz", 1, 1);
    voz.chain = {PluginId{1}, PluginId{2}, PluginId{3}};
    auto bajo = makeChannel(2, "Bajo", 2, 2);
    bajo.chain = {PluginId{4}};
    auto vacio = makeChannel(3, "Vacio", 3, 3);
    s.channels = {voz, bajo, vacio};
    s.plugins = {makePlugin(1, "EQ voz"), makePlugin(2, "Comp voz"), makePlugin(3, "Gate"), makePlugin(4, "Comp bajo")};
    s.nextId.ch = 4;
    s.nextId.pl = 5;
    return s;
}

struct Rig
{
    Rig(Density d, int width, int height, bool thumbnails = true)
    {
        engine = backlinedsp::ui::capture_lang::makeMockEngine(session(), EditionLimits::unlimited());
        for (std::uint32_t n = 1; n <= 4; ++n)
        {
            engine->setHasEditor(pl(n), true);
            engine->setEditorNaturalSize(pl(n), 800, 536);
        }
        if (thumbnails)
            for (const std::uint32_t n : {1u, 2u, 3u})
                engine->setThumbnail(pl(n), true);
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        options.theme = ThemeMode::Dark; // Clásico oscuro
        source = std::make_unique<backlinedsp::ui::capture_lang::CaptureSourceHolder>(*engine);
        rack = std::make_unique<RackView>(source->get(), options);
        rack->setPluginLibrary(engine.get());
        rack->setShowThumbnails(thumbnails);
        rack->onPluginScreenCreated = [](PluginScreen& s)
        {
            s.setForegroundRequests(false); // nunca pide el primer plano
            s.setDisplayOverride(0);
        };
        rack->floatingEditors().setAreasOverride({{0, 0, 1920, 1040}});
        rack->floatingEditors().setDisplayOverride(0);
        rack->setSize(width, height);
        rack->setVisible(true); // sin ventana: sólo la marca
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
    int count(Kind kind) const
    {
        int n = 0;
        for (const auto& c : engine->editorCalls())
            n += c.kind == kind ? 1 : 0;
        return n;
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<backlinedsp::ui::capture_lang::CaptureSourceHolder>
        source; // WS-333: en inglés, parámetros y MIDI de ejemplo en inglés
    std::unique_ptr<RackView> rack;
};

void save(Rig& rig, const juce::File& file, const juce::String& legend = {})
{
    auto image = rig.rack->createComponentSnapshot(rig.rack->getLocalBounds(), true, 1.0f);
    auto* screen = rig.rack->pluginScreen();
    if (legend.isNotEmpty() && screen != nullptr && screen->editorBodyActive() && !screen->bodyBounds().isEmpty())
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
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws209c-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();
    const juce::String legend = juce::String::fromUTF8(backlinedsp::ui::capture_lang::sample(
        "Aquí va la ventana nativa del editor (la pone el motor)",
        "The editor's native window goes here (the engine provides it)")); // WS-328: leyenda del hueco, texto del arnés

    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto size : {std::pair<int, int>{1366, 768}, std::pair<int, int>{1920, 1080}})
        {
            const std::string tag =
                std::string(density == Density::Touch ? "tactil" : "normal") + "-" + std::to_string(size.first);
            std::cout << "== " << tag << "\n";
            const auto file = [&](const char* n) { return out.getChildFile(juce::String(n) + "-" + tag + ".png"); };
            const auto w = size.first;
            const auto h = size.second;
            {
                // Desplegada, con las miniaturas del mock
                Rig r(density, w, h);
                auto& s = r.open(2);
                r.feedMeters(s);
                std::cout << "columna " << s.chainColumnBounds().getWidth() << " x "
                          << s.chainColumnBounds().getHeight() << " px; tarjeta "
                          << s.chainColumn().cardComponent(0)->getWidth() << " x "
                          << s.chainColumn().cardComponent(0)->getHeight() << " px; hueco " << s.bodyBounds().getWidth()
                          << " x " << s.bodyBounds().getHeight() << " px\n";
                save(r, file("01-desplegada-miniaturas"), legend);
            }
            {
                // Desplegada sin miniaturas: el dibujo de trazo de la familia
                Rig r(density, w, h, false);
                auto& s = r.open(2);
                r.feedMeters(s);
                save(r, file("02-desplegada-sin-miniaturas"), legend);
            }
            {
                // Plegada a mano: franja de iniciales
                Rig r(density, w, h);
                auto& s = r.open(2);
                s.toggleSideFold();
                r.feedMeters(s);
                std::cout << "plegada: columna " << s.chainColumnBounds().getWidth() << " px; hueco "
                          << s.bodyBounds().getWidth() << " x " << s.bodyBounds().getHeight() << " px\n";
                save(r, file("03-plegada"), legend);
            }
            {
                // Ocho plugins: la lista se desplaza y la tarjeta que se edita se ve
                Rig r(density, w, h);
                for (int i = 0; i < 5; ++i)
                    r.engine->addPlugin(ch(1), backlinedsp::ui::capture_lang::sample("Plugin nuevo", "New plugin"));
                auto& s = r.open(1);
                s.switchToPlugin(s.chainColumn().cards()[6].plugin);
                r.feedMeters(s);
                expect(s.chainColumn().viewport().isVerticalScrollBarShown() &&
                           !s.chainColumn().cardBounds(6).isEmpty(),
                       "con 8 plugins la lista se desplaza y la tarjeta 7 (la que se edita) se ve");
                save(r, file("04-ocho-plugins"), legend);
            }
            {
                // Plegado automático de la cadena (el editor no cabe con todo desplegado): punto `accent` en «›»
                Rig r(density, w, h);
                const bool touch = density == Density::Touch;
                const int expandedHole = w - 2 * (touch ? 16 : 12) - (touch ? 280 + 124 + 24 : 220 + 96 + 16);
                r.engine->setEditorNaturalSize(pl(1), expandedHole + 40, 400); // cabe con la cadena plegada
                auto& s = r.open(1);
                r.feedMeters(s);
                expect(s.foldDecision().leftReason == SideFoldReason::Auto && s.chainColumn().autoFolded(),
                       "plegado automático de la cadena con el punto accent");
                save(r, file("06-plegado-automatico-punto"), legend);
            }
            {
                // Editor ancho: las dos columnas plegadas, hueco máximo
                Rig r(density, w, h);
                r.engine->setEditorNaturalSize(pl(1), w, 400);
                auto& s = r.open(1);
                r.feedMeters(s);
                expect(s.foldDecision().left == SideFold::Collapsed && s.foldDecision().right == SideFold::Collapsed,
                       "editor ancho: las dos columnas plegadas");
                std::cout << "dos plegadas: hueco " << s.bodyBounds().getWidth() << " x " << s.bodyBounds().getHeight()
                          << " px\n";
                save(r, file("07-dos-plegadas-editor-ancho"), legend);
            }
            {
                // Columna del canal plegada a mano
                Rig r(density, w, h);
                auto& s = r.open(1);
                s.toggleChannelFold();
                r.feedMeters(s);
                save(r, file("08-derecha-plegada-a-mano"), legend);
            }
            {
                // SHOW: navegar y ON/BYP vivos; «+ Plugin» atenuado
                Rig r(density, w, h);
                r.engine->setShowMode(true);
                auto& s = r.open(2);
                s.chainColumn().tapBypass(0);
                r.feedMeters(s);
                expect(r.engine->state().channels[0].slots[0].bypass && s.chainColumn().addButton().getAlpha() < 1.0f,
                       "con SHOW ON/BYP de la tarjeta manda el bypass y «+ Plugin» sale atenuado");
                save(r, file("05-show"), legend);
            }
        }

    // ---- Guion de uso (08-funcionamiento) -------------------------------------------------------------------------
    std::cout << "\n== Guion de uso con la fuente simulada (Normal, 1366x768)\n";
    {
        Rig rig(Density::Normal, 1366, 768);
        rig.rack->onPluginScreenCreated = [](PluginScreen& s)
        {
            s.setForegroundRequests(false);
            s.setDisplayOverride(0);
        };
        std::cout << "1. Abrir la pantalla de plugin del canal 1 «Voz» en pl2 (Comp voz)\n";
        auto& s = rig.open(2);
        auto& c = s.chainColumn();
        expect(c.cardCount() == 3 && c.cards()[1].current && !c.collapsed(),
               "la columna lleva 3 tarjetas y la de pl2 es la que se edita");
        std::cout << "2. Tocar la tarjeta de Gate (pl3):\n";
        const auto before = rig.engine->editorCalls().size();
        c.tapCard(2);
        const auto& calls = rig.engine->editorCalls();
        expect(s.plugin() == pl(3) && calls.size() == before + 2 && calls[before].kind == Kind::Hide &&
                   calls[before + 1].kind == Kind::Open && rig.count(Kind::Close) == 0,
               "se pasa a pl3 con editor.hide + editor.open y sin editor.close");
        std::cout << "3. ON/BYP de la tarjeta de EQ voz (pl1):\n";
        c.tapBypass(0);
        expect(rig.engine->state().channels[0].slots[0].bypass && c.cards()[0].bypass,
               "pl1 queda en bypass (tarjeta rayada)");
        c.tapBypass(0);
        std::cout << "4. Plegar a mano con «‹» y desplegar con «›»:\n";
        rig.engine->completeDeferredEditorShows();
        s.flushFollow();
        const int shows = rig.count(Kind::Show);
        const int hole = s.bodyBounds().getWidth();
        c.foldButton().onClick();
        expect(s.sideCollapsed() && rig.count(Kind::Show) == shows + 1 && s.bodyBounds().getWidth() == hole + 220 - 52,
               "plegada: un solo editor.show y el hueco gana 168 px");
        c.foldButton().onClick();
        expect(!s.sideCollapsed() && rig.count(Kind::Show) == shows + 2 && s.bodyBounds().getWidth() == hole,
               "desplegada: un solo editor.show más y el hueco vuelve a su ancho");
        std::cout << "5. Plegado automático con un editor ancho (pl1 pasa a 1300 x 500):\n";
        {
            rig.engine->setEditorNaturalSize(pl(1), 1300, 500);
            rig.rack->closeLayer();
            const auto opens = rig.count(Kind::Open);
            const auto shows2 = rig.count(Kind::Show);
            auto& again = rig.open(1);
            expect(again.foldDecision().left == SideFold::Collapsed &&
                       again.foldDecision().right == SideFold::Collapsed &&
                       again.bodyBounds().getWidth() == 1342 - 52 - 52 - 16,
                   "las dos columnas se pliegan solas y el hueco mide 1222 px");
            expect(rig.count(Kind::Open) == opens + 1 && rig.count(Kind::Show) == shows2,
                   "un solo editor.open (ya con el hueco final) y ningún editor.show");
            expect(!again.sideCollapsed() && !again.channelCollapsed(), "las preferencias guardadas no cambian");
            again.chainColumn().foldButton().onClick();
            expect(again.foldDecision().left == SideFold::Expanded && !again.sideCollapsed(),
                   "«›» sobre la plegada sola la despliega sólo para este plugin (no se guarda)");
            rig.rack->closeLayer();
        }
        std::cout << "6. «+ Plugin»:\n";
        c.addButton().onClick();
        expect(rig.rack->pluginsVisible(), "se abre la biblioteca para añadir detrás del activo");
        rig.rack->closeLayer();
        rig.rack->floatingEditors().closeAll();
    }
    const int desktopAfter = juce::Desktop::getInstance().getNumComponents();
    std::cout << "ventanas de escritorio antes/despues: " << desktopBefore << "/" << desktopAfter << "\n";
    if (failures != 0)
        std::cout << "FALLOS: " << failures << "\n";
    return (desktopAfter == desktopBefore && failures == 0) ? 0 : 4;
}
