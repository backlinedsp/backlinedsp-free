// WS-143: capturas y medidas del reparto vertical del Rack y de la tarjeta vacía de Directo, SIN ventana (RackView
// fuera del escritorio sobre MockEngine; createComponentSnapshot). No roba el primer plano, no abre dispositivos ni
// simula entrada. No forma parte de ctest; se lanza a mano.
//
// Uso: backlinedsp-ws143-capture <directorio-de-salida> <prefijo>      (prefijo: «antes» o «despues»)
// Escenario: «Stress» con límites sin tope y tres canales recortados a 0, 2 y 5 plugins (los otros dos quedan a 5), de
// modo que una sola captura enseña los tres casos de los criterios. Genera:
//   05-<prefijo>-rack-<densidad>-<tema>-<ancho>.png   y   05-<prefijo>-directo-<densidad>-<tema>-<ancho>.png
// y escribe en <directorio>/06-geometria-<prefijo>.log la geometría de cada tira (px reales de los componentes).

#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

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

std::unique_ptr<MockEngine> loadEngine(const std::vector<std::size_t>& keep = {0, 2, 5, 5, 5})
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
    // Canal 1: 0 plugins; canal 2: 2 plugins; el resto conserva los 5 del escenario.
    const auto trim = [&](std::size_t channelIndex, std::size_t count)
    {
        const auto slots = engine->state().channels.at(channelIndex).slots;
        for (std::size_t i = count; i < slots.size(); ++i)
            (void)engine->removePlugin(slots[i].id);
    };
    for (std::size_t i = 0; i < keep.size(); ++i)
        trim(i, keep[i]);
    return engine;
}

const char* densityTag(Density d)
{
    return d == Density::Touch ? "tactil" : "normal";
}

struct Shot
{
    Shot(Density d, ThemeMode t, int w, int h, const std::vector<std::size_t>& keep = {0, 2, 5, 5, 5})
        : engine(loadEngine(keep)), view(*engine, {d, t, false})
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
    log << "# rack " << tag << "\n";
    for (int i = 0; i < s.view.columnCount(); ++i)
    {
        auto* c = s.view.column(i);
        const int h = c->getHeight();
        const auto cards = c->cards().getBounds();
        int lastBottom = cards.getBottom();
        if (c->addZone().isVisible())
            lastBottom = std::max(lastBottom, c->addZone().getBottom());
        if (c->sendsRow().isVisible())
            lastBottom = std::max(lastBottom, c->sendsRow().getBottom());
        const auto fader = c->fader().getBounds();
        const auto track = c->fader().trackBounds();
        const auto meter = c->outMeter().getBounds();
        log << "col " << i + 1 << " plugins=" << c->view().slots.size() << " tira_h=" << h
            << " cards_y=" << cards.getY() << " ultimo_elemento_bottom=" << lastBottom
            << " medidor_top=" << meter.getY() << " medidor_h=" << meter.getHeight()
            << " hueco=" << meter.getY() - lastBottom << " fader_band_h=" << fader.getHeight()
            << " recorrido_px=" << static_cast<int>(track.getHeight())
            << " recorrido_pct_tira=" << (100.0 * track.getHeight() / h)
            << " band_pct_tira=" << (100.0 * fader.getHeight() / h) << " fader_y=" << fader.getY()
            << " in_y=" << c->inMeter().getY() << " out_y=" << meter.getY() << " bypass_y=" << c->bypassToggle().getY()
            << "\n";
    }
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 3)
    {
        std::cerr << "uso: backlinedsp-ws143-capture <directorio> <antes|despues>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    const juce::String prefix(argv[2]);
    std::ofstream log((out.getChildFile("06-geometria-" + prefix + ".log")).getFullPathName().toStdString(),
                      std::ios::trunc);
    log << "WS-143 geometria (" << prefix << "), MockEngine Stress recortado: col1=0, col2=2, col3..5=5 plugins\n";

    struct Screen
    {
        int w, h;
        const char* tag;
    };
    // 1366x768 de ventana completa (la medida de la auditoría H6: tira de ~630 px), 1024 px de ancho con el mismo alto
    // y 1366x690 (alto de cliente de Windows 11 con barra de tareas, anexo C del ADR-0010).
    const Screen screens[] = {{1366, 768, "1366"}, {1024, 768, "1024"}, {1366, 690, "1366x690"}};
    for (const Density d : {Density::Normal, Density::Touch})
        for (const ThemeMode t : {ThemeMode::Dark, ThemeMode::Light})
            for (const auto& sc : screens)
            {
                // El tema claro sólo a 1366x768: basta para revisar contraste; 1366x690 sólo Normal oscuro.
                if (t == ThemeMode::Light && std::string(sc.tag) != "1366")
                    continue;
                if (std::string(sc.tag) == "1366x690" && !(d == Density::Normal && t == ThemeMode::Dark))
                    continue;
                Shot s(d, t, sc.w, sc.h);
                const juce::String tag =
                    juce::String(densityTag(d)) + "-" + (t == ThemeMode::Dark ? "oscuro" : "claro") + "-" + sc.tag;
                save(s.view, out.getChildFile("05-" + prefix + "-rack-" + tag + ".png"));
                if (t == ThemeMode::Dark)
                    logRack(log, tag, s);
            }
    // Filas con el canal más lleno de 2 plugins y de 0: el control del fader sigue ocupando >= 55 % de la tira.
    const std::vector<std::pair<std::string, std::vector<std::size_t>>> variants{{"max2", {0, 2, 1, 2, 0}},
                                                                                 {"max0", {0, 0, 0, 0, 0}}};
    for (const auto& [tag, keep] : variants)
    {
        Shot s(Density::Normal, ThemeMode::Dark, 1366, 768, keep);
        const juce::String name = juce::String("normal-oscuro-1366-") + tag;
        save(s.view, out.getChildFile("05-" + prefix + "-rack-" + name + ".png"));
        logRack(log, name, s);
    }
    std::cout << "listo\n";
    return 0;
}
