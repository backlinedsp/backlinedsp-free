// WS-226: capturas SIN ventana de los tres ajustes tras la beta.19: nodos de la Cadena (selector dentro de ENTRADA y
// SALIDA; módulo alto con «ON» de alto completo y «...» y el ojo a partes iguales), números de dB en los faders
// estrechos (franja de entrada y columna de salida de la pantalla de plugin, tira del Rack) y la pantalla de
// un canal sin plugins. Clásico oscuro, Normal y Táctil, 1366 x 768. La vista se pinta en una imagen: no se crea
// ninguna ventana de escritorio, no se abre ningún dispositivo y no se simula ninguna entrada. Además escribe en la
// salida estándar las medidas que pide la tarea (selector frente al nodo, anchos de fader, rótulos). Uso:
// backlinedsp-ws226-capture <directorio-de-salida>. No es un test: se lanza a mano.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/BigFader.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/ChannelColumn.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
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

/// 1 «Voz» [pl1, pl2], 2 «Bajo» [pl3 con key], 3 «Bus FX» (bus) [pl4], 4 «Coro» sin plugins.
SessionModel session()
{
    SessionModel s;
    s.name = "Prueba";
    s.audio.sampleRate = 48000.0;
    auto voz = makeChannel(1, "Voz", 1, 1);
    voz.chain = {PluginId{1}, PluginId{2}};
    auto bajo = makeChannel(2, "Bajo", 2, 2);
    bajo.chain = {PluginId{3}};
    auto bus = makeChannel(3, "Bus FX", 0, 1);
    bus.kind = ChannelKind::Bus;
    bus.chain = {PluginId{4}};
    auto coro = makeChannel(4, "Coro", 3, 3);
    s.channels = {voz, bajo, bus, coro};
    s.plugins = {makePlugin(1, "EQ voz"), makePlugin(2, "Comp voz"), makePlugin(3, "Graillon 3"),
                 makePlugin(4, "Reverb")};
    s.nextId.ch = 5;
    s.nextId.pl = 5;
    return s;
}

struct Rig
{
    Rig(Density d, int width, int height, bool bank = false, bool branches = false)
    {
        auto model = session();
        if (branches) // «Bajo» con dos ramas en paralelo que acaban en el fin de canal
        {
            model = makeSession();
            model.channels[1].routing = {link(epIn(), epPlugin(3)), link(epIn(), epPlugin(4)),
                                         link(epPlugin(3), epPre()), link(epPlugin(4), epPre())};
        }
        if (bank) // 13 canales: el Rack pasa a bancos (6 en Normal, 5 en Táctil a 1366)
        {
            model.channels.clear();
            for (int i = 1; i <= 13; ++i)
                model.channels.push_back(
                    makeChannel(static_cast<std::uint32_t>(i), ("Canal " + std::to_string(i)).c_str(), i, 1));
            model.plugins.clear();
            model.nextId.ch = 14;
            model.nextId.pl = 1;
        }
        engine = std::make_unique<MockEngine>(std::move(model), EditionLimits::unlimited());
        engine->setStageGainsPublished(true);
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        options.theme = ThemeMode::Dark;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->onPluginScreenCreated = [](PluginScreen& s)
        {
            s.setForegroundRequests(false);
            s.setDisplayOverride(0);
            s.setAutoOpenAllowed(false);
        };
        rack->setSize(width, height);
        rack->setVisible(true);
    }
    ChainView& chain(std::uint32_t channel, int zoom, bool thumbs)
    {
        rack->showMode(Mode::Chain);
        auto* c = rack->chainView();
        c->setChannel(ch(channel));
        c->setChainThumbnails(thumbs);
        c->setZoomLevel(zoom);
        return *c;
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

void save(Rig& rig, const juce::File& file)
{
    saveImage(rig.rack->createComponentSnapshot(rig.rack->getLocalBounds(), true, 1.0f), file);
}

std::string margins(const ChainNodeBox& b, const IRect& c)
{
    const int head = b.ctl * 2 / 3 + 1;
    return std::to_string(c.x - b.rect.x) + "/" + std::to_string(b.rect.right() - c.right()) + "/" +
           std::to_string(c.y - (b.rect.y + head)) + "/" + std::to_string(b.rect.bottom() - c.bottom());
}

void measureFader(const char* what, BigFader& f)
{
    int labelled = 0;
    bool zero = false;
    for (const auto& m : f.scaleMarks())
    {
        labelled += m.label ? 1 : 0;
        zero = zero || (m.db == 0.0f && m.label);
    }
    std::cout << "  fader " << what << ": ancho " << f.getWidth() << " px, alto " << f.getHeight() << " px, tirador "
              << f.thumbWidth() << " px, rotulos con sitio=" << (f.scaleFits() ? "si" : "no") << ", rotulos pintados "
              << labelled << ", el 0 dB " << (zero ? "lleva rotulo" : "SIN rotulo") << "\n";
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws226-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const std::string tag = density == Density::Touch ? "tactil" : "normal";
        const int ctl = controlHeight(density);
        const int w = 1366, h = density == Density::Touch ? 900 : 768;
        std::cout << "== " << tag << " (ctl " << ctl << ", pad " << nodePad(ctl) << ")\n";
        const auto file = [&](const char* n) { return out.getChildFile(juce::String(n) + "-" + tag + ".png"); };

        // 1. Cadena: el caso de la captura del informe (Normal, 100 %, «Miniaturas» encendido) y sin miniaturas
        for (const bool thumbs : {true, false})
            for (const std::uint32_t channel : {2u, 3u})
            {
                Rig r(density, w, h);
                r.engine->setInputGainDb(ch(2), 6.0f);
                auto& chain = r.chain(channel, 0, thumbs);
                (void)chain;
                const auto st = consoleCanvas(r.engine->chainState(ch(channel)));
                const auto g = computeChainGeometry(st, density, 1.0, thumbs, channel == 2);
                for (const auto& b : g.boxes)
                    if (b.kind == ChainNodeKind::Input || b.kind == ChainNodeKind::Pre)
                        std::cout << "  nodo " << (b.kind == ChainNodeKind::Input ? "ENTRADA" : "SALIDA") << " canal "
                                  << channel << " miniaturas=" << thumbs << ": caja " << b.rect.w << " x " << b.rect.h
                                  << " px, selector "
                                  << (b.kind == ChainNodeKind::Input ? b.patchCell.w : b.routeCell.w) << " x "
                                  << (b.kind == ChainNodeKind::Input ? b.patchCell.h : b.routeCell.h)
                                  << " px, margen izq/der/arriba/abajo "
                                  << margins(b, b.kind == ChainNodeKind::Input ? b.patchCell : b.routeCell) << "\n";
                save(r,
                     file(thumbs ? (channel == 2 ? "01-cadena-miniaturas-bajo" : "02-cadena-miniaturas-bus")
                                 : (channel == 2 ? "03-cadena-sin-miniaturas-bajo" : "04-cadena-sin-miniaturas-bus")));
            }

        // 1b. Fin de canal con ramas en paralelo: la línea «N ramas · PDC …» en la cabecera (V2, decisión D4)
        for (const bool thumbs : {false, true})
        {
            Rig r(density, density == Density::Touch ? 1920 : w, density == Density::Touch ? 1080 : h, false,
                  true); // Táctil a 1920: a 1366 el panel lateral recorta SALIDA (ya pasaba antes)
            r.chain(2, 0, thumbs);
            const auto st = consoleCanvas(r.engine->chainState(ch(2)));
            const auto g = computeChainGeometry(st, density, 1.0, thumbs, false);
            for (const auto& b : g.boxes)
                if (b.kind == ChainNodeKind::Pre)
                    std::cout << "  ramas " << "V2" << " miniaturas=" << thumbs << ": nodo " << b.rect.w << " x "
                              << b.rect.h << " px, selector " << b.routeCell.w << " x " << b.routeCell.h
                              << " px, margen izq/der/arriba/abajo " << margins(b, b.routeCell)
                              << ", celda de la cabecera " << b.captionCell.w << " x " << b.captionCell.h << " px\n";
            save(r, file((std::string("05-ramas-") + "v2" + (thumbs ? "-miniaturas" : "-sin-miniaturas")).c_str()));
        }

        // 1c. Ganancia de entrada en la cabecera a 100, 125 y 150 % con -24,0 dB
        for (const int zoomLevel : {0, 1, 2})
        {
            Rig r(density, w, h);
            r.engine->setInputGainDb(ch(2), -24.0f);
            r.chain(2, zoomLevel, false);
            save(r, file((std::string("06-ganancia-cabecera-zoom") + std::to_string(zoomLevel)).c_str()));
        }

        // 2. Faders con números: pantalla de plugin (franja de entrada y columna del canal) y tira del Rack
        {
            Rig r(density, w, h);
            r.engine->setHasEditor(pl(1), true);
            r.engine->setEditorNaturalSize(pl(1), 800, 536);
            r.engine->setInputGainDb(ch(1), 6.0f);
            r.rack->showPluginScreen(true, pl(1));
            auto& s = *r.rack->pluginScreen();
            if (s.inputStripShown())
                measureFader("franja de entrada (+/-24)", s.inputStrip().fader());
            measureFader("columna del canal", s.channelColumn().fader());
            save(r, file("10-fader-pantalla-plugin"));
        }
        {
            Rig r(density, w, h, true); // 12 (Normal, 6 tiras de 175 px) y 13 (Táctil, 5 tiras de 195 px): bancos
            r.rack->showMode(Mode::Rack);
            for (int i = 0; i < r.rack->columnCount(); ++i)
                if (auto* c = r.rack->column(i); c != nullptr && c->isVisible())
                {
                    measureFader("tira de banco", c->fader());
                    break;
                }
            save(r, out.getChildFile(density == Density::Touch ? "13-fader-banco-5-tactil.png"
                                                               : "12-fader-banco-6-normal.png"));
        }
        {
            Rig r(density, w, h);
            r.rack->showMode(Mode::Rack);
            if (auto* c = r.rack->column(0))
                measureFader("tira del Rack", c->fader());
            save(r, file("11-fader-rack"));
        }

        // 3. Canal sin plugins en la pantalla de plugin
        {
            Rig r(density, w, h);
            r.rack->showPluginScreen(true, pl(1));
            auto& s = *r.rack->pluginScreen();
            s.switchToChannel(ch(4));
            std::cout << "  vacio: emptyMode=" << s.emptyMode() << " boton centro " << s.addFirstButton().getWidth()
                      << " x " << s.addFirstButton().getHeight() << " px\n";
            save(r, file("20-vacio"));
        }
        {
            Rig r(density, w, h);
            r.engine->setShowMode(true);
            r.rack->showPluginScreen(true, PluginId{}, ch(4));
            save(r, file("21-vacio-show"));
        }
    }
    return 0;
}
