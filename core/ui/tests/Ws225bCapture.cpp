// WS-225 (b): capturas SIN ventana de la vista general de medidores («Todos») del Rack, en Normal y Táctil a 1366 y
// 1920 (Táctil 1366 x 900), Clásico oscuro, con la fuente simulada (MockEngine): 22 y 60 canales, con un pico retenido,
// y el salto de una ficha a su banco con la tira resaltada. Imprime las medidas reales (fichas por fila, tamaño de
// ficha). La vista se pinta en una imagen: no se crea ninguna ventana de escritorio, no se abre ningún dispositivo y no
// se simula ninguna entrada. Uso: backlinedsp-ws225b-capture <directorio-de-salida>. No es un test: se lanza a mano.

#include "CaptureLanguage.h"
#include "CaptureSamples.h"
#include "CaptureSession.h" // WS-333
#include "ChainTestSupport.h"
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

// WS-328: los nombres de ejemplo siguen el idioma de captura (español sin la variable, como siempre).
const char* S(const char* es, const char* en)
{
    return backlinedsp::ui::capture_lang::sample(es, en);
}

/// `inputs` entradas, el grupo «Batería» (ch inputs+1: Bombo, Caja, Toms y Aéreos) y un bus «Reverb» (inputs+2).
SessionModel session(int inputs)
{
    const char* const names[] = {S("Voz", "Lead Vox"),
                                 S("Coro", "BGV"),
                                 S("Bombo", "Kick"),
                                 S("Caja", "Snare"),
                                 "Toms",
                                 S("Bajo", "Bass DI"),
                                 "Gtr L",
                                 "Gtr R",
                                 S("A\xC3\xA9reos", "OH"),
                                 S("Teclas", "Keys"),
                                 "Sax",
                                 S("Tromp", "Trpt"),
                                 "Perc",
                                 "Pad",
                                 "Click",
                                 S("Voz 2", "Vox 2"),
                                 "FX ret",
                                 "Amb",
                                 "Piano",
                                 "Violin"};
    SessionModel s;
    s.name = S("Directo", "Live");
    s.audio.sampleRate = 48000.0;
    const auto group = static_cast<std::uint32_t>(inputs + 1);
    for (int i = 1; i <= inputs; ++i)
    {
        const std::string name =
            i <= 20 ? std::string(names[i - 1]) : std::string(S("Canal ", "Channel ")) + std::to_string(i);
        auto c = makeChannel(static_cast<std::uint32_t>(i), name.c_str(), i, 1);
        if (i == 3 || i == 4 || i == 5 || i == 9)
            c.outBus = ChannelId{group};
        s.channels.push_back(c);
    }
    auto g = makeChannel(group,
                         S("Bater\xC3\xAD"
                           "a",
                           "Drums"),
                         0, 1);
    g.kind = ChannelKind::Bus;
    g.busRole = BusRole::Group;
    s.channels.push_back(g);
    auto fx = makeChannel(group + 1, "Reverb", 0, 1);
    fx.kind = ChannelKind::Bus;
    s.channels.push_back(fx);
    s.nextId.ch = group + 2;
    s.nextId.pl = 1;
    return s;
}

struct Rig
{
    Rig(Density d, int width, int height, int inputs)
    {
        engine = backlinedsp::ui::capture_lang::makeMockEngine(session(inputs), EditionLimits::unlimited());
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        options.theme = ThemeMode::Dark; // Clásico oscuro
        rack = std::make_unique<RackView>(*engine, options);
        rack->setSize(width, height);
        rack->setVisible(true); // sin ventana: sólo la marca
    }
    void feed(bool saturateSeven)
    {
        if (saturateSeven)
            engine->setTrimDb(ChannelId{hot}, 12.0f);
        for (double t = 1.0; t < 6.0; t += 0.3)
        {
            engine->update(t);
            rack->updatePeakHolds();
            if (!saturateSeven || rack->peakHolds().held(ChannelId{hot}))
                break;
        }
        rack->updatePeakHolds();
        for (int i = 0; i < rack->columnCount(); ++i)
            rack->column(i)->setMeters(engine->meters(rack->column(i)->channelId()));
    }
    void save(const juce::File& file)
    {
        saveImage(rack->createComponentSnapshot(rack->getLocalBounds(), true, 1.0f), file);
    }
    std::uint32_t hot = 7; // canal que satura en las capturas con pico retenido
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

void report(Rig& r, const std::string& tag)
{
    auto& v = r.rack->overview();
    std::cout << "[medidas] " << tag << ": fichas " << v.tileCount() << ", ficha " << v.tileView(0)->getWidth() << " x "
              << v.tileView(0)->getHeight() << " px, " << v.layout().perRow << " por fila, desplaza "
              << (v.layout().scrolls ? "si" : "no") << ", cabecera \"" << v.heading().toStdString() << "\", retenidos "
              << r.rack->peakHolds().count(r.engine->state().channels) << ", vista " << v.getWidth() << " x "
              << v.getHeight() << " px\n";
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    backlinedsp::ui::capture_lang::applyCaptureLanguage(); // WS-328
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws225b-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();
    int failures = 0;
    const auto expect = [&](bool ok, const std::string& what)
    {
        std::cout << (ok ? "  [ok] " : "  [FALLO] ") << what << "\n";
        if (!ok)
            ++failures;
    };

    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto size : {std::pair<int, int>{1366, 768}, std::pair<int, int>{1920, 1080}})
        {
            const bool touch = density == Density::Touch;
            const int w = size.first;
            const int h = touch && w == 1366 ? 900 : size.second;
            const std::string tag = std::string(touch ? "tactil" : "normal") + "-" + std::to_string(w);
            std::cout << "== " << tag << "\n";
            for (const int inputs : {4, 20, 58}) // 6, 22 y 60 canales
            {
                if (inputs == 4 && w != 1366)
                    continue; // con 6 canales a 1920 las tiras caben en una fila: no hay barra ni vista general
                Rig r(density, w, h, inputs);
                r.hot = inputs >= 7 ? 7 : 2;
                r.rack->selectBank("all");
                expect(r.rack->overviewMode(), std::to_string(inputs + 2) + " canales: vista general abierta");
                r.engine->setMute(ChannelId{4}, true);
                r.feed(true);
                expect(r.rack->peakHolds().held(ChannelId{r.hot}),
                       "el canal " + std::to_string(r.hot) + " tiene el pico retenido");
                report(r, std::to_string(inputs + 2) + " canales " + tag);
                r.save(out.getChildFile(juce::String("01-vista-general-") + juce::String(inputs + 2) + "-canales-" +
                                        juce::String(tag) + ".png"));
            }
            {
                // Sin pico retenido y con «Borrar picos» pulsado
                Rig r(density, w, h, 20);
                r.rack->selectBank("all");
                r.engine->update(1.4);
                r.rack->updatePeakHolds();
                r.rack->clearPeaks();
                r.engine->update(1.6);
                report(r, "22 canales sin picos " + tag);
                r.save(out.getChildFile(juce::String("02-sin-picos-") + juce::String(tag) + ".png"));
            }
            {
                // Tocar una ficha: salta al banco numerado con la tira resaltada
                Rig r(density, w, h, 20);
                r.rack->selectBank("all");
                r.feed(false);
                r.rack->jumpToChannel(ChannelId{8});
                expect(r.rack->selectedBankId() == "num:2" && r.rack->highlightedChannel().value == 8,
                       "ficha 8 -> banco 7-12 con su tira resaltada");
                r.feed(false);
                r.save(out.getChildFile(juce::String("03-salto-a-banco-") + juce::String(tag) + ".png"));
            }
        }
    expect(juce::Desktop::getInstance().getNumComponents() == desktopBefore, "ninguna ventana de escritorio");
    std::cout << (failures == 0 ? "sin fallos\n" : "HAY FALLOS\n");
    return failures == 0 ? 0 : 1;
}
