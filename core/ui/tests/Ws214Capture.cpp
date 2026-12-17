// WS-214: capturas SIN ventana de la ganancia de entrada como fader vertical en el borde izquierdo de la pantalla de
// plugin (con su medidor, desplegada y plegada, con SHOW, de un bus y con un motor que no publica las claves) y de la
// Cadena (el fin de canal como selector de salida, la Entrada con su línea de lectura, la fila «Ganancia de entrada» de
// la columna derecha y la lista «Va a» abierta). Clásico oscuro, Normal y Táctil, 1366 x 768 y 1920 x 1080, con la
// fuente simulada (MockEngine); más el guion de uso: +6 dB de entrada desde la franja y desde la Cadena, una orden por
// gesto, el medidor de entrada tras la ganancia, SHOW vivo y la suscripción y la baja de los medidores de etapa. WS-215
// retiró la ganancia de salida de la cadena: ya no hay captura 10 ni paso 7 (el aviso con «Poner a 0 dB»). La vista se
// pinta en una imagen: no se crea ninguna ventana de escritorio, no se abre ningún dispositivo y no se simula ninguna
// entrada. Las ventanas nativas del editor no salen en un snapshot: el hueco se marca con una leyenda. Uso:
// backlinedsp-ws214-capture <directorio-de-salida>. No es un test: se lanza a mano.

#include "CaptureLanguage.h"
#include "CaptureSamples.h" // WS-328
#include "CaptureSession.h" // WS-333
#include "CaptureSource.h"  // WS-333
#include "ChainTestSupport.h"
#include "SliderTestSupport.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/StageGainLogic.h"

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

/// 1 «Voz» [pl1, pl2], 2 «Bajo» [pl3], 3 «Bus FX» (bus) [pl4], 4 «Vacio» sin plugins.
SessionModel session()
{
    SessionModel s;
    s.name = backlinedsp::ui::capture_lang::sample("Directo", "Live"); // WS-328
    s.audio.sampleRate = 48000.0;
    auto voz = makeChannel(1, "Voz", 1, 1);
    voz.chain = {PluginId{1}, PluginId{2}};
    auto bajo = makeChannel(2, "Bajo", 2, 2);
    bajo.chain = {PluginId{3}};
    auto bus = makeChannel(3, "Bus FX", 0, 1);
    bus.kind = ChannelKind::Bus;
    bus.chain = {PluginId{4}};
    auto vacio = makeChannel(4, "Vacio", 3, 3);
    s.channels = {voz, bajo, bus, vacio};
    s.plugins = {makePlugin(1, "EQ voz"), makePlugin(2, "Comp voz"), makePlugin(3, "Comp bajo"),
                 makePlugin(4, "Reverb")};
    s.nextId.ch = 5;
    s.nextId.pl = 5;
    return s;
}

struct Rig
{
    Rig(Density d, int width, int height, bool published = true)
    {
        engine = backlinedsp::ui::capture_lang::makeMockEngine(session(), EditionLimits::unlimited());
        engine->setStageGainsPublished(published); // por defecto el motor simulado no las publica
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        options.theme = ThemeMode::Dark; // Clásico oscuro
        source = std::make_unique<backlinedsp::ui::capture_lang::CaptureSourceHolder>(*engine);
        rack = std::make_unique<RackView>(source->get(), options);
        rack->setPluginLibrary(engine.get());
        rack->onPluginScreenCreated = [](PluginScreen& s)
        {
            s.setForegroundRequests(false); // nunca pide el primer plano
            s.setDisplayOverride(0);
            s.setAutoOpenAllowed(false);
        };
        rack->setSize(width, height);
        rack->setVisible(true); // sin ventana: sólo la marca
    }
    PluginScreen& open(std::uint32_t plugin)
    {
        rack->showPluginScreen(true, pl(plugin));
        return *rack->pluginScreen();
    }
    ChainView& chain(std::uint32_t channel, int zoom = 0, bool thumbs = false)
    {
        rack->showMode(Mode::Chain);
        auto* c = rack->chainView();
        c->setChannel(ch(channel));
        c->setChainThumbnails(thumbs);
        c->setZoomLevel(zoom);
        return *c;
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
    std::unique_ptr<backlinedsp::ui::capture_lang::CaptureSourceHolder>
        source; // WS-333: en inglés, parámetros y MIDI de ejemplo en inglés
    std::unique_ptr<RackView> rack;
};

void save(Rig& rig, const juce::File& file, const juce::String& legend = {})
{
    auto image = rig.rack->createComponentSnapshot(rig.rack->getLocalBounds(), true, 1.0f);
    auto* screen = rig.rack->pluginScreen();
    if (legend.isNotEmpty() && screen != nullptr && screen->isVisible() && screen->editorBodyActive() &&
        !screen->bodyBounds().isEmpty())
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

std::string text(float v)
{
    return formatStageGainUnit(v);
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    backlinedsp::ui::capture_lang::applyCaptureLanguage(); // WS-326: BACKLINEDSP_TEST_LANG; sin ella, español
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws214-capture <directorio>\n";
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
                // Pantalla de plugin: la franja de entrada a la izquierda, con su fader de -24 a +12 dB (WS-229 b) y su
                // medidor
                Rig r(density, w, h);
                r.engine->setHasEditor(pl(1), true);
                r.engine->setEditorNaturalSize(pl(1), 800, 536);
                r.engine->setInputGainDb(ch(1), 6.0f);
                auto& s = r.open(1);
                r.feedMeters(s);
                std::cout << "franja " << s.inputStripBounds().getWidth() << " x " << s.inputStripBounds().getHeight()
                          << " px; columna derecha " << s.channelColumnBounds().getWidth() << " px; hueco del editor "
                          << s.bodyBounds().getWidth() << " x " << s.bodyBounds().getHeight() << " px\n";
                expect(s.inputStripShown() && s.inputStrip().fader().valueText() == ws(formatDbUnitText(6.0)) &&
                           s.inputStrip().feedCount() > 0,
                       "la franja se ve con +6,0 dB y su medidor vivo");
                save(r, file("01-pantalla"), legend);
            }
            {
                // La franja con el valor tecleado a medias (campo abierto) y con un texto que no vale (el aviso)
                Rig r(density, w, h);
                r.engine->setHasEditor(pl(1), true);
                r.engine->setEditorNaturalSize(pl(1), 800, 536);
                r.engine->setInputGainDb(ch(1), 6.0f);
                auto& s = r.open(1);
                r.feedMeters(s);
                s.inputStrip().beginEdit();
                s.inputStrip().field().setText("30", false);
                s.inputStrip().commitText();
                expect(s.inputStrip().editing() && s.inputStrip().entryError() &&
                           r.engine->state().channels[0].inputGainDb == 6.0f,
                       "un valor fuera de rango no cambia nada y la franja lo marca");
                save(r, file("02-pantalla-teclear-aviso"), legend);
            }
            {
                // Con la cadena y la columna plegadas: la franja se pliega con la cadena y el hueco gana sitio
                Rig r(density, w, h);
                r.engine->setHasEditor(pl(1), true);
                r.engine->setEditorNaturalSize(pl(1), 800, 536);
                r.engine->setInputGainDb(ch(1), 6.0f);
                auto& s = r.open(1);
                s.setSideCollapsed(true);
                s.setChannelCollapsed(true);
                r.feedMeters(s);
                expect(!s.inputStripShown() && !r.engine->stageMetersWanted(),
                       "plegadas: sin franja y sin medidores de etapa; el hueco mide " +
                           std::to_string(s.bodyBounds().getWidth()) + " px");
                save(r, file("03-pantalla-plegada"), legend);
            }
            {
                // SHOW: la franja sigue viva (es mezcla), sin atenuar
                Rig r(density, w, h);
                r.engine->setHasEditor(pl(2), true);
                r.engine->setEditorNaturalSize(pl(2), 800, 536);
                r.engine->setInputGainDb(ch(1), -4.5f);
                r.engine->setShowMode(true);
                auto& s = r.open(2);
                r.feedMeters(s);
                s.inputStrip().captionButton().onClick();
                s.inputStrip().field().setText("+2,5", false);
                s.inputStrip().commitText();
                expect(r.engine->state().channels[0].inputGainDb == 2.5f && s.inputStrip().fader().isEnabled(),
                       "con SHOW la ganancia de entrada cambia el canal");
                save(r, file("04-pantalla-show"), legend);
            }
            {
                // Un bus: su franja con su medidor de entrada vivo
                Rig r(density, w, h);
                r.engine->setHasEditor(pl(4), true);
                r.engine->setEditorNaturalSize(pl(4), 800, 536);
                r.engine->setInputGainDb(ch(3), 3.0f);
                auto& s = r.open(4);
                r.feedMeters(s);
                expect(s.channelColumn().isBus() && s.inputStripShown(),
                       "el canal del plugin es un bus: con su franja");
                save(r, file("05-pantalla-bus"), legend);
            }
            {
                // Motor anterior que no publica las claves: ni franja ni hueco, el medidor de entrada sigue a la
                // derecha
                Rig r(density, w, h, false);
                r.engine->setHasEditor(pl(1), true);
                r.engine->setEditorNaturalSize(pl(1), 800, 536);
                auto& s = r.open(1);
                r.feedMeters(s);
                expect(!s.inputStripShown() && s.channelColumn().inputMeterShown(),
                       "sin las claves del motor no hay franja; el hueco mide " +
                           std::to_string(s.bodyBounds().getWidth()) + " px");
                save(r, file("06-pantalla-motor-anterior"), legend);
            }
            {
                // La Cadena de un canal: el fin de canal como selector, la Entrada con su línea y la fila de la columna
                Rig r(density, w, h);
                // «Bajo» (un plugin): la cadena cabe entera, con la Entrada y la Salida enteras y sin desplazar
                r.engine->setInputGainDb(ch(2), 6.0f);
                auto& c = r.chain(2);
                expect(c.canvas().routeCellFor(preNode(2)) != nullptr && c.canvas().inputGainLineShown() &&
                           c.column().gainRowShown(),
                       "Cadena: selector en el fin de canal, línea en la Entrada y fila de ganancia en la columna");
                save(r, file("07-cadena"));
            }
            {
                // La Cadena a 125 % y 150 % con miniaturas (el selector y la línea siguen en su sitio)
                for (const int zoom : {1, 2})
                {
                    Rig r(density, w, h);
                    r.engine->setInputGainDb(ch(1), -3.0f);
                    auto& c = r.chain(1, zoom, false);
                    const auto zoomText = std::to_string(zoom == 1 ? 125 : 150);
                    expect(c.canvas().routeCellFor(preNode(1)) != nullptr,
                           "Cadena a " + zoomText + " %: selector de salida");
                    save(r, file(("08-cadena-" + zoomText).c_str()));
                }
            }
            {
                // La lista «Va a» abierta desde el selector del fin de canal
                Rig r(density, w, h);
                auto& c = r.chain(2);
                c.canvas().routeCellFor(preNode(2))->onClick();
                expect(c.overlayOpen(), "tocar el selector del fin de canal abre «Va a»");
                save(r, file("09-cadena-va-a"));
            }
            {
                // La Cadena de un bus: la Entrada sin celda, y la fila de ganancia en la columna
                Rig r(density, w, h);
                r.engine->setInputGainDb(ch(3), -3.0f);
                auto& c = r.chain(3);
                expect(c.canvas().patchCellFor(inNode(3)) == nullptr && c.column().gainRowShown(),
                       "la Entrada de un bus no lleva celda; la fila de ganancia está en la columna");
                save(r, file("11-cadena-bus"));
            }
            {
                // La Cadena con SHOW: la fila sigue viva y el selector de salida atenuado
                Rig r(density, w, h);
                r.engine->setShowMode(true);
                r.engine->setInputGainDb(ch(1), 2.0f);
                auto& c = r.chain(1);
                auto* cell = c.canvas().routeCellFor(preNode(1));
                expect(cell != nullptr && cell->locked() && c.column().gainSlider().isEnabled(),
                       "con SHOW el selector de salida va atenuado y la fila de ganancia sigue viva");
                save(r, file("12-cadena-show"));
            }
        }

    // ---- Guion de uso (08-funcionamiento) -------------------------------------------------------------------------
    std::cout << "\n== Guion de uso con la fuente simulada (Normal, 1366x768)\n";
    {
        Rig rig(Density::Normal, 1366, 768);
        rig.engine->setHasEditor(pl(1), true);
        rig.engine->setEditorNaturalSize(pl(1), 800, 536);
        std::cout << "1. Abrir la pantalla de plugin del canal 1 «Voz» (pl1): se piden los medidores de etapa\n";
        auto& s = rig.open(1);
        s.updateMeters();
        auto& strip = s.inputStrip();
        expect(s.inputStripShown() && rig.engine->stageMetersWanted() && rig.engine->stageMeterSubscriptions() == 1,
               "franja a 0,0 dB; suscripciones de etapa " + std::to_string(rig.engine->stageMeterSubscriptions()) +
                   "; hueco del editor " + std::to_string(s.bodyBounds().getWidth()) + " px");
        rig.engine->update(1.0);
        s.updateMeters();
        const float before = rig.engine->meters(ch(1)).in.peakDb;
        std::cout << "2. +6 dB de entrada tecleados en la franja:\n";
        strip.captionButton().onClick();
        strip.field().setText("+6", false);
        strip.commitText();
        expect(rig.engine->state().channels[0].inputGainDb == 6.0f && rig.engine->stageGainOrders() == 1,
               "el canal 1 tiene +6 dB de entrada y salió UNA orden");
        rig.engine->update(1.0);
        s.updateMeters();
        expect(strip.meter().levels().peakDb == rig.engine->meters(ch(1)).in.peakDb &&
                   rig.engine->meters(ch(1)).in.peakDb > before + 5.9f &&
                   rig.engine->meters(ch(1)).in.peakDb < before + 6.1f,
               "el medidor de la franja mide tras la ganancia (" + std::to_string(before) + " -> " +
                   std::to_string(rig.engine->meters(ch(1)).in.peakDb) + " dB)");
        std::cout << "3. Arrastre en el fader de la franja (-3,0 y -7,5 dB) y teclear 0:\n";
        strip.fader().setValueDb(-3.0f, true);
        strip.fader().setValueDb(-7.5f, true);
        strip.fader().onGesture(false);
        expect(rig.engine->state().channels[0].inputGainDb == -7.5f && rig.engine->stageGainOrders() == 3,
               "dos valores distintos = dos órdenes (van TRES en total); soltar no repite");
        strip.captionButton().onClick();
        strip.field().setText("0", false);
        strip.commitText();
        expect(rig.engine->state().channels[0].inputGainDb == 0.0f && rig.engine->stageGainOrders() == 4,
               "teclear 0: UNA orden (van CUATRO)");
        std::cout << "4. La Cadena enseña el mismo valor y lo cambia desde su columna:\n";
        rig.rack->showPluginScreen(false);
        expect(!rig.engine->stageMetersWanted() && rig.engine->stageMeterReleases() == 1,
               "al cerrar la pantalla se sueltan los medidores de etapa (bajas " +
                   std::to_string(rig.engine->stageMeterReleases()) + ")");
        auto& chain = rig.chain(1);
        auto& col = chain.column();
        col.gainValueButton().onClick();
        chain.levelEntry().setName("-3,5");
        chain.levelEntry().submit();
        expect(rig.engine->state().channels[0].inputGainDb == -3.5f && rig.engine->stageGainOrders() == 5,
               "entrada tecleada a " + text(-3.5f) + " desde la fila de la Cadena: UNA orden (van CINCO)");
        expect(chain.selectedNode() == NodeId{} && !chain.sidePanelVisible(), "abrir el texto no seleccionó nada");
        chain.refresh();
        expect(chain.canvas().inputGainLineShown(), "la Entrada enseña la línea de lectura «" + text(-3.5f) + "»");
        std::cout << "5. El fin de canal es sólo un selector de salida:\n";
        auto* route = chain.canvas().routeCellFor(preNode(1));
        expect(route != nullptr && route->port().isNotEmpty(), "selector «" + route->port().toStdString() + "»");
        route->onClick();
        expect(chain.overlayOpen(), "tocarlo abre «Va a»");
        chain.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey));
        std::cout << "6. Con SHOW siguen vivas:\n";
        rig.engine->setShowMode(true);
        chain.refresh();
        dragSliderToX(col.gainSlider(), col.gainSlider().xForDb(0.0f));
        expect(rig.engine->state().channels[0].inputGainDb == 0.0f && rig.engine->stageGainOrders() == 6,
               "con SHOW la entrada vuelve a 0 dB con UNA orden (van SEIS)");
        std::cout << "8. El fader del canal no se tocó: " << text(rig.engine->state().channels[0].gainDb) << "\n";
    }
    const int desktopAfter = juce::Desktop::getInstance().getNumComponents();
    std::cout << "ventanas de escritorio antes/despues: " << desktopBefore << "/" << desktopAfter << "\n";
    if (failures != 0)
        std::cout << "FALLOS: " << failures << "\n";
    return (desktopAfter == desktopBefore && failures == 0) ? 0 : 4;
}
