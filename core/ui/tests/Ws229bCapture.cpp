// WS-229 (b): capturas SIN ventana del fader de la ganancia de entrada con el rango nuevo, de -24 a +12 dB, en la
// pantalla de plugin (la franja de entrada a la izquierda): rótulos +12, +6, 0, -6, -12, -18, -24 con el 0 a dos
// tercios del recorrido, y la fila «Ganancia de entrada» de la Cadena. Clásico oscuro, Normal y Táctil, 1366 x 768, con
// la fuente simulada (MockEngine). La vista se pinta en una imagen: no se crea ninguna ventana de escritorio, no se
// abre ningún dispositivo y no se simula ninguna entrada. Escribe además las cifras (posición del 0, valor en los
// extremos). Uso: backlinedsp-ws229b-capture <directorio-de-salida>. No es un test: se lanza a mano.

#include "ChainTestSupport.h"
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

SessionModel session()
{
    SessionModel s;
    s.name = "Prueba";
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
    Rig(Density d, int width, int height)
    {
        engine = std::make_unique<MockEngine>(session(), EditionLimits::unlimited());
        engine->setStageGainsPublished(true);
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        options.theme = ThemeMode::Dark;
        rack = std::make_unique<RackView>(*engine, options);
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
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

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
        std::cerr << "uso: backlinedsp-ws229b-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();

    for (const auto density : {Density::Normal, Density::Touch})
    {
        const std::string tag = density == Density::Touch ? "tactil" : "normal";
        std::cout << "== " << tag << " 1366 x 768\n";
        const auto file = [&](const char* n) { return out.getChildFile(juce::String(n) + "-" + tag + ".png"); };
        for (const float value : {12.0f, -6.0f, 0.0f, -24.0f})
        {
            Rig r(density, 1366, 768);
            r.engine->setInputGainDb(ch(1), value);
            auto& s = r.open(1);
            auto& f = s.inputStrip().fader();
            const auto track = f.trackBounds();
            const float yZero = f.yForDb(0.0f);
            const float fromBottom =
                (static_cast<float>(track.getBottom()) - yZero) / static_cast<float>(track.getHeight());
            std::cout << "valor " << formatStageGainUnit(value) << ": recorrido " << track.getHeight()
                      << " px; el 0 dB a " << fromBottom << " del recorrido (dos tercios = 0,667); texto «"
                      << f.valueText() << "»; franja " << s.inputStripBounds().getWidth() << " x "
                      << s.inputStripBounds().getHeight() << " px\n";
            expect(std::abs(fromBottom - 2.0f / 3.0f) < 0.01f, "el 0 dB está a dos tercios del recorrido");
            expect(r.engine->state().channels[0].inputGainDb == value, "el valor llega al motor simulado");
            std::string marks;
            for (const auto& m : f.scaleMarks())
                marks += formatStageGain(m.db) + (m.label ? "* " : " ");
            std::cout << "marcas (* = con rótulo): " << marks << "\n";
            const std::string name = value == 12.0f   ? "fader-entrada-12db"
                                     : value == -6.0f ? "fader-entrada-menos6db"
                                     : value == 0.0f  ? "fader-entrada-0db"
                                                      : "fader-entrada-menos24db";
            auto image = r.rack->createComponentSnapshot(r.rack->getLocalBounds(), true, 1.0f);
            saveImage(image, file(("01-" + name + "-pantalla").c_str()));
            // El recorte de la franja de entrada, a 2x para verla de cerca
            const auto strip = r.rack->getLocalArea(&s, s.inputStripBounds());
            auto crop = r.rack->createComponentSnapshot(strip, true, 2.0f);
            saveImage(crop, file(("02-" + name + "-franja").c_str()));
        }
        {
            // El mando de más allá del tope no existe: +24 satura a +12
            Rig r(density, 1366, 768);
            auto& s = r.open(1);
            s.inputStrip().fader().setValueDb(24.0f, true);
            expect(r.engine->state().channels[0].inputGainDb == 12.0f, "+24 satura a +12 dB");
        }
    }
    expect(juce::Desktop::getInstance().getNumComponents() == desktopBefore, "ninguna ventana de escritorio nueva");
    std::cout << (failures == 0 ? "OK\n" : "HAY FALLOS\n");
    return failures == 0 ? 0 : 1;
}
