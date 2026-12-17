// WS-209 (b): capturas SIN ventana de la pantalla de plugin con la columna derecha del canal (niveles, fader y mute),
// Clásico oscuro, Normal y Táctil, 1366 x 768 y 1920 x 1080, con la fuente simulada (MockEngine), y guion de uso: abrir
// la pantalla, mover el fader y el mute de la columna y ver que son los del canal (Rack y Cadena), con SHOW. La vista
// se pinta en una imagen: no se crea ninguna ventana de escritorio, no se abre ningún dispositivo y no se simula
// ninguna entrada. Las ventanas nativas del editor no salen en un snapshot: el hueco se marca con una leyenda. Uso:
// backlinedsp-ws209b-capture <directorio-de-salida>. No es un test: se lanza a mano.

#include "CaptureSamples.h" // WS-328
#include "CaptureSession.h" // WS-333
#include "CaptureSource.h"  // WS-333
#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChannelColumn.h"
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
    Rig(Density d, int width, int height)
    {
        engine = backlinedsp::ui::capture_lang::makeMockEngine(session(), EditionLimits::unlimited());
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
        };
        rack->setSize(width, height);
        rack->setVisible(true); // sin ventana: sólo la marca
    }
    PluginScreen& open(std::uint32_t plugin)
    {
        rack->showPluginScreen(true, pl(plugin));
        return *rack->pluginScreen();
    }
    /// Deja los medidores a un nivel que se vea (el simulador los mueve con el tiempo) y la pantalla lo recoge.
    void feedMeters(PluginScreen& s)
    {
        for (const double t : {1.1, 1.4, 1.7})
        {
            engine->update(t);
            s.updateMeters();
        }
    }
    ChannelColumn* column(std::uint32_t channel)
    {
        const auto& chs = engine->state().channels;
        for (int i = 0; i < static_cast<int>(chs.size()); ++i)
            if (chs[static_cast<std::size_t>(i)].id == ch(channel))
                return rack->column(i);
        return nullptr;
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<backlinedsp::ui::capture_lang::CaptureSourceHolder>
        source; // WS-333: en inglés, parámetros y MIDI de ejemplo en inglés
    std::unique_ptr<RackView> rack;
};

/// La pantalla con una leyenda en el hueco (la ventana nativa del motor no sale en un snapshot).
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

std::string db(float v)
{
    return std::to_string(static_cast<int>(v)) + " dB";
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws209b-capture <directorio>\n";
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
                // Editor estrecho: cabe de sobra junto a la columna
                Rig r(density, w, h);
                r.engine->setHasEditor(pl(1), true);
                r.engine->setEditorNaturalSize(pl(1), 800, 536);
                auto& s = r.open(1);
                s.channelColumn().fader().setValueDb(-6.0f, true);
                r.feedMeters(s);
                const auto col = s.channelColumnBounds();
                std::cout << "columna " << col.getWidth() << " x " << col.getHeight() << " px; hueco "
                          << s.bodyBounds().getWidth() << " x " << s.bodyBounds().getHeight() << " px; fader "
                          << s.channelColumn().fader().getWidth() << " px de ancho; M "
                          << s.channelColumn().muteToggle().getWidth() << " x "
                          << s.channelColumn().muteToggle().getHeight() << " px\n";
                save(r, file("01-editor-estrecho"), legend);
            }
            {
                // Editor ancho que no deja sitio: el hueco ya está estrechado por la columna y el motor lo escala
                Rig r(density, w, h);
                r.engine->setHasEditor(pl(1), true);
                r.open(1); // sólo para medir el hueco
                const auto hole = r.rack->pluginScreen()->bodyBounds();
                r.rack->closeLayer();
                r.engine->setEditorNaturalSize(pl(1), hole.getWidth() + 140, hole.getHeight() - 40);
                auto& s = r.open(1);
                r.feedMeters(s);
                std::cout << "natural " << hole.getWidth() + 140 << " x " << hole.getHeight() - 40 << " en un hueco de "
                          << s.bodyBounds().getWidth() << " x " << s.bodyBounds().getHeight() << " -> ajuste "
                          << static_cast<int>(s.editorFit()) << "\n";
                save(r, file("02-editor-ancho"), legend);
            }
            {
                // Un bus: el medidor de entrada va atenuado con «—»
                Rig r(density, w, h);
                r.engine->setHasEditor(pl(4), true);
                r.engine->setEditorNaturalSize(pl(4), 800, 536);
                auto& s = r.open(4);
                r.feedMeters(s);
                expect(s.channelColumn().isBus() && s.channelColumn().inMeter().getAlpha() < 1.0f,
                       "el canal del plugin es un bus y su medidor de entrada va atenuado");
                save(r, file("03-bus"), legend);
            }
            {
                // SHOW: fader y M siguen vivos
                Rig r(density, w, h);
                r.engine->setHasEditor(pl(2), true);
                r.engine->setEditorNaturalSize(pl(2), 800, 536);
                r.engine->setShowMode(true);
                auto& s = r.open(2);
                s.channelColumn().fader().setValueDb(-3.0f, true);
                s.channelColumn().muteToggle().toggle();
                r.feedMeters(s);
                expect(s.channelColumn().fader().isEnabled() && r.engine->state().channels[0].mute &&
                           r.engine->state().channels[0].gainDb == -3.0f,
                       "con SHOW el fader y M de la columna mueven el canal");
                save(r, file("04-show"), legend);
            }
            {
                // Sin editor propio: lista genérica de respaldo; la columna sigue ahí
                Rig r(density, w, h);
                r.engine->setHasEditor(pl(3), false); // sin editor: la lista genérica es la vista
                auto& s = r.open(3);
                expect(s.showsFallback() && s.paramList().visibleControlCount() > 0,
                       "la lista genérica está a la vista con " + std::to_string(s.paramList().visibleControlCount()) +
                           " parámetros");
                r.feedMeters(s);
                save(r, file("05-lista-generica"));
            }
        }

    // ---- Guion de uso (08-funcionamiento) -------------------------------------------------------------------------
    std::cout << "\n== Guion de uso con la fuente simulada (Normal, 1366x768)\n";
    {
        Rig rig(Density::Normal, 1366, 768);
        rig.engine->setHasEditor(pl(1), true);
        rig.engine->setEditorNaturalSize(pl(1), 800, 536);
        std::cout << "1. Abrir la pantalla de plugin del canal 1 «Voz» (pl1) desde el Rack\n";
        auto& s = rig.open(1);
        auto& c = s.channelColumn();
        expect(c.isVisible() && c.channel() == ch(1), "la columna derecha es del canal 1; fader " +
                                                          db(c.fader().valueDb()) + ", M " +
                                                          (c.muteToggle().isActive() ? "activo" : "apagado"));
        std::cout << "2. Mover el fader de la columna a -6 dB:\n";
        c.fader().setValueDb(-6.0f, true);
        expect(rig.engine->state().channels[0].gainDb == -6.0f, "el canal 1 tiene -6 dB en el motor simulado");
        expect(rig.column(1)->fader().valueDb() == -6.0f, "la tira del Rack enseña -6 dB (el mismo valor)");
        rig.rack->showMode(Mode::Chain);
        rig.rack->chainView()->setChannel(ch(1));
        expect(rig.rack->chainView()->column().faderSlider().valueDb() == -6.0f,
               "la columna de la Cadena enseña -6 dB (el mismo valor)");
        rig.open(1);
        std::cout << "3. Pulsar M en la columna:\n";
        auto& c2 = rig.rack->pluginScreen()->channelColumn();
        c2.muteToggle().toggle();
        expect(rig.engine->state().channels[0].mute && rig.column(1)->muteToggle().isActive(),
               "el canal 1 queda en mute y la tira del Rack lo enseña");
        std::cout << "4. Mover el fader en la tira del Rack llega a la columna:\n";
        rig.column(1)->fader().setValueDb(-12.0f, true);
        expect(c2.fader().valueDb() == -12.0f, "la columna enseña -12 dB");
        c2.muteToggle().toggle();
        std::cout << "5. Medidores con la pantalla visible:\n";
        rig.feedMeters(*rig.rack->pluginScreen());
        const auto m = rig.engine->meters(ch(1));
        expect(c2.inMeter().levels().peakDb == m.in.peakDb && c2.outMeter().levels().peakDb == m.out.peakDb,
               "entrada " + std::to_string(m.in.peakDb) + " dB y salida " + std::to_string(m.out.peakDb) +
                   " dB (la salida va después del fader)");
        std::cout << "6. Con SHOW:\n";
        rig.engine->setShowMode(true);
        c2.fader().setValueDb(-9.0f, true);
        expect(rig.engine->state().channels[0].gainDb == -9.0f, "con SHOW el fader de la columna cambia el canal");
    }
    const int desktopAfter = juce::Desktop::getInstance().getNumComponents();
    std::cout << "ventanas de escritorio antes/despues: " << desktopBefore << "/" << desktopAfter << "\n";
    if (failures != 0)
        std::cout << "FALLOS: " << failures << "\n";
    return (desktopAfter == desktopBefore && failures == 0) ? 0 : 4;
}
