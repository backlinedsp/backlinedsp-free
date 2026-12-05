// WS-146: capturas y medidas del Rack Táctil en una fila / con desplazamiento horizontal y del pozo de salida, SIN
// ventana (RackView fuera del escritorio sobre MockEngine; createComponentSnapshot). No roba el primer plano, no abre
// dispositivos ni simula entrada. No forma parte de ctest; se lanza a mano.
//
// Uso: backlinedsp-ws146-capture <directorio-de-salida> <prefijo>      (prefijo: «antes» o «despues»)
// Genera 05-<prefijo>-rack-<densidad>-<ancho>-<variante>.png y 06-measure-<prefijo>.log.

#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/RackGrid.h"

#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
void save(juce::Component& c, const juce::File& file)
{
    const auto image = c.createComponentSnapshot(c.getLocalBounds(), true, 1.0f);
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto stream = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        png.writeImageToStream(image, *stream);
    }
    std::cout << "guardado " << file.getFullPathName() << "\n";
}

std::unique_ptr<MockEngine> loadEngine(const std::vector<std::size_t>& keep)
{
    auto limits = kReferenceLimits;
    limits.pluginInstances = EditionLimits::kUnlimited;
    std::unique_ptr<MockEngine> engine;
    std::string error;
    if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Stress, limits, engine, error))
    {
        std::cerr << "No se pudo cargar el fixture: " << error << "\n";
        std::exit(2);
    }
    for (std::size_t c = 0; c < keep.size(); ++c)
    {
        const auto slots = engine->state().channels.at(c).slots;
        for (std::size_t i = keep[c]; i < slots.size(); ++i)
            (void)engine->removePlugin(slots[i].id);
    }
    return engine;
}

struct Shot
{
    Shot(Density d, int w, int h, const std::vector<std::size_t>& keep)
        : engine(loadEngine(keep)), view(*engine, {d, ThemeMode::Dark, false})
    {
        view.setPluginLibrary(engine.get(), {});
        view.setSize(w, h);
        engine->update(0.5);
        engine->update(1.7);
        for (int i = 0; i < view.columnCount(); ++i)
            view.column(i)->setMeters(engine->meters(view.column(i)->channelId()));
    }
    std::unique_ptr<MockEngine> engine;
    RackView view;
};

void logRack(std::ofstream& log, const juce::String& tag, Shot& s)
{
    auto& v = s.view;
    log << "# " << tag << "\n";
    log << "filas=" << v.grid().rows << " desplaza_horizontal=" << v.scrollsHorizontally()
        << " desplaza_vertical=" << v.scrollsVertically() << " ancho_tira_min=" << v.grid().stripWidth
        << " contenido_w=" << v.rackViewport().getViewedComponent()->getWidth()
        << " viewport_w=" << v.rackViewport().getMaximumVisibleWidth()
        << " viewport_h=" << v.rackViewport().getMaximumVisibleHeight() << "\n";
    const int offsetY = v.rackViewport().getY(); // y del contenido en la vista
    int stripWellTop = 0;
    int stripWellBottom = 0;
    for (int i = 0; i < v.columnCount(); ++i)
    {
        auto* c = v.column(i);
        const auto meter = c->outMeter().getBounds();
        const auto well = c->outMeter().wellBounds();
        stripWellTop = offsetY + c->getY() + meter.getY() + well.getY();
        stripWellBottom = offsetY + c->getY() + meter.getY() + well.getBottom();
        log << "col " << i + 1 << " plugins=" << c->view().slots.size() << " x=" << c->getX() << " y=" << c->getY()
            << " w=" << c->getWidth() << " h=" << c->getHeight()
            << " recorrido_fader_px=" << static_cast<int>(c->fader().trackBounds().getHeight())
            << " pozo_top=" << stripWellTop << " pozo_bottom=" << stripWellBottom
            << " MSB=" << c->muteToggle().getWidth() << "x" << c->muteToggle().getHeight() << "/"
            << c->soloToggle().getWidth() << "x" << c->soloToggle().getHeight() << "/" << c->bypassToggle().getWidth()
            << "x" << c->bypassToggle().getHeight() << " fader_w=" << c->fader().getWidth() << "\n";
    }
    auto& out = v.outputSection();
    const int outParentY = out.getParentComponent() == &v ? 0 : offsetY;
    for (int k = 0; k < out.meterCount(); ++k)
    {
        auto* m = out.meter(k);
        const auto well = m->wellBounds();
        log << "salida medidor " << k + 1 << " x=" << out.getX() << " y=" << out.getY() << " w=" << out.getWidth()
            << " h=" << out.getHeight() << " pozo_top=" << outParentY + out.getY() + m->getY() + well.getY()
            << " pozo_bottom=" << outParentY + out.getY() + m->getY() + well.getBottom()
            << " (tiras: pozo_top=" << stripWellTop << " pozo_bottom=" << stripWellBottom << ")\n";
    }
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 3)
    {
        std::cerr << "uso: backlinedsp-ws146-capture <directorio> <antes|despues>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    const juce::String prefix(argv[2]);
    std::ofstream log(out.getChildFile("06-measure-" + prefix + ".log").getFullPathName().toStdString(),
                      std::ios::trunc);
    log << "WS-146 medidas (" << prefix << "), MockEngine Stress recortado\n";
    log << "variante llena: col1=0, col2=2, col3..5=5 plugins; variante max2: 0,2,1,2,0 plugins\n";

    const std::vector<std::pair<std::string, std::vector<std::size_t>>> variants{{"llena", {0, 2, 5, 5, 5}},
                                                                                 {"max2", {0, 2, 1, 2, 0}}};
    for (const auto& [variant, keep] : variants)
        for (const Density d : {Density::Normal, Density::Touch})
            for (const int w : {1366, 1024})
            {
                Shot s(d, w, 768, keep);
                const juce::String tag =
                    juce::String(d == Density::Touch ? "tactil" : "normal") + "-" + juce::String(w) + "-" + variant;
                save(s.view, out.getChildFile("05-" + prefix + "-rack-" + tag + ".png"));
                logRack(log, tag, s);
            }
    std::cout << "listo\n";
    return 0;
}
