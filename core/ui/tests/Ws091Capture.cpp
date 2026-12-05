// WS-091: capturas de las barras v2 SIN ventana: monta los componentes fuera del escritorio sobre MockEngine y guarda
// PNG con createComponentSnapshot. No roba el primer plano, no abre dispositivos ni simula entrada. No forma parte de
// ctest; se lanza a mano.
//
// Uso: backlinedsp-ws091-capture <directorio-de-salida>
// Genera 05-rack-<densidad>-<tema>-<ancho>.png (Normal y Tactil, oscuro y claro, 1366 y 1920), la barra superior a 860
// y 1024 px (recorte ordenado), la barra inferior a 860 px (sólo iconos), la pantalla de plugin con su barra, un aviso
// flotante, uno de error y la barra superior con xruns y en modo SHOW.

#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <iostream>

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

std::unique_ptr<MockEngine> loadEngine(EditionLimits limits = kReferenceLimits,
                                       MockScenario scenario = MockScenario::Demo)
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, scenario, limits, engine, error))
    {
        std::cerr << "No se pudo cargar el fixture: " << error << "\n";
        std::exit(2);
    }
    return engine;
}

/// Medidores en un instante fijo (la vista no anima en las capturas): reproducible.
void feedMeters(RackView& view, MockEngine& engine)
{
    engine.update(0.5);
    engine.update(1.7);
    const auto now = static_cast<std::int64_t>(juce::Time::getMillisecondCounter());
    for (int i = 0; i < view.columnCount(); ++i)
        view.column(i)->setMeters(engine.meters(view.column(i)->channelId()));
    view.outputSection().setLevels(engine.outputMeters(), now);
}

struct Shot
{
    Shot(Density d, ThemeMode t, int w, int h, MockScenario scenario = MockScenario::Demo,
         EditionLimits limits = kReferenceLimits)
        : engine(loadEngine(limits, scenario)), view(*engine, {d, t, false})
    {
        view.setPluginLibrary(engine.get(), {});
        view.setSize(w, h);
        feedMeters(view, *engine);
    }
    std::unique_ptr<MockEngine> engine;
    RackView view;
};

const char* densityTag(Density d)
{
    return d == Density::Touch ? "tactil" : "normal";
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws091-capture <directorio>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    const auto file = [&](const juce::String& name) { return out.getChildFile("05-" + name + ".png"); };

    // Alto de cliente de 1366x768 (Windows 11) y de 1920x1080 al 100 %, anexo C del ADR-0010.
    struct Screen
    {
        int w, h;
        const char* tag;
    };
    const Screen screens[] = {{1366, 690, "1366"}, {1920, 1002, "1920"}};
    for (const Density d : {Density::Normal, Density::Touch})
        for (const ThemeMode t : {ThemeMode::Dark, ThemeMode::Light})
            for (const auto& sc : screens)
            {
                Shot s(d, t, sc.w, sc.h);
                save(s.view, file(juce::String("rack-") + densityTag(d) + "-" +
                                  (t == ThemeMode::Dark ? "oscuro" : "claro") + "-" + sc.tag));
            }

    // Rack con cuatro tarjetas llenas por tira a 1366x768 y ocho a 1920x1080 (escenario con muchos plugins, sin
    // limite).
    {
        auto limits = kReferenceLimits;
        limits.pluginInstances = EditionLimits::kUnlimited;
        for (const auto& sc : screens)
        {
            Shot s(Density::Normal, ThemeMode::Dark, sc.w, sc.h, MockScenario::Stress, limits);
            if (sc.w == 1366) // cuatro plugins por tira: las cuatro tarjetas llenas que caben a 1366x768
            {
                const auto channels = s.engine->state().channels; // copia: quitar plugins cambia el estado
                for (const auto& channel : channels)
                    if (channel.slots.size() > 4)
                        s.engine->removePlugin(channel.slots.back().id);
            }
            s.view.setSize(sc.w, sc.h);
            feedMeters(s.view, *s.engine);
            save(s.view, file(juce::String("rack-normal-oscuro-") + sc.tag + "-muchas-tarjetas"));
        }
    }

    // Tactil a 1366x768 con cuatro canales: una sola fila (el escenario Demo trae un quinto canal inactivo, que ya
    // pasaba a dos filas con la v1: hallazgo 2 de WS-075).
    {
        Shot s(Density::Touch, ThemeMode::Dark, 1366, 690, MockScenario::FixtureOnly);
        save(s.view, file("rack-tactil-oscuro-1366-4-canales"));
    }

    // La barra superior en una ventana estrecha: 860 y 1024 px, Normal y Tactil, con xruns para ver el estado completo.
    {
        auto engine = loadEngine();
        engine->injectXruns(3);
        for (const Density d : {Density::Normal, Density::Touch})
            for (const int width : {860, 1024, 1366, 1920})
            {
                RackTopBar bar;
                bar.setStyle(Theme(ThemeMode::Dark), d);
                bar.setSize(width, RackTopBar::preferredHeight(d));
                bar.setState(engine->state());
                bar.setCpuPercent(23.0f);
                save(bar, file(juce::String("barra-superior-") + densityTag(d) + "-" + juce::String(width)));
            }
        // En modo SHOW (insignia con candado y franja `lock`).
        engine->setShowMode(true);
        RackTopBar bar;
        bar.setStyle(Theme(ThemeMode::Dark), Density::Normal);
        bar.setSize(1366, RackTopBar::preferredHeight(Density::Normal));
        bar.setState(engine->state());
        bar.setCpuPercent(23.0f);
        save(bar, file("barra-superior-show-1366"));
        RackTopBar narrow;
        narrow.setStyle(Theme(ThemeMode::Dark), Density::Normal);
        narrow.setSize(860, RackTopBar::preferredHeight(Density::Normal));
        narrow.setState(engine->state());
        save(narrow, file("barra-superior-show-860"));
    }

    // La barra inferior: con rótulos (1366) y sólo con iconos (860).
    {
        auto engine = loadEngine();
        for (const int width : {1366, 860})
        {
            RackModeBar bar;
            bar.setStyle(Theme(ThemeMode::Dark), Density::Normal);
            bar.setSize(width, RackModeBar::preferredHeight(Density::Normal));
            bar.setState(engine->state());
            bar.setActiveMode(Mode::Cues);
            save(bar, file("barra-inferior-" + juce::String(width)));
        }
    }

    // La pantalla de plugin con su barra v2: Normal y Tactil, oscuro y claro.
    for (const Density d : {Density::Normal, Density::Touch})
        for (const ThemeMode t : {ThemeMode::Dark, ThemeMode::Light})
        {
            auto engine = loadEngine(EditionLimits::unlimited());
            PluginScreen screen(*engine);
            screen.setStyle(Theme(t), d);
            screen.setSize(1280, d == Density::Touch ? 900 : 800);
            screen.showPlugin(PluginId{3});
            save(screen, file(juce::String("pantalla-plugin-") + densityTag(d) + "-" +
                              (t == ThemeMode::Dark ? "oscuro" : "claro")));
        }
    {
        auto engine = loadEngine(EditionLimits::unlimited());
        PluginScreen screen(*engine);
        screen.setStyle(Theme(ThemeMode::Dark), Density::Normal);
        screen.setSize(860, 800);
        screen.showPlugin(PluginId{3});
        save(screen, file("pantalla-plugin-normal-oscuro-860"));
    }

    // Avisos flotantes: uno informativo con otro encima y uno de error.
    {
        Shot s(Density::Normal, ThemeMode::Dark, 1366, 690);
        s.view.topBar().showSwitch().onActivate(); // «Modo SHOW: routing y plugins bloqueados»
        save(s.view, file("aviso-flotante-1366"));
    }
    {
        Shot s(Density::Normal, ThemeMode::Dark, 1366, 690);
        s.view.topBar().showSwitch().onActivate();
        s.view.runAction("move:pl1:ch2:0"); // rechazado por SHOW: aviso de error
        save(s.view, file("aviso-error-1366"));
    }
    {
        Shot s(Density::Touch, ThemeMode::Light, 1366, 690);
        // WS-253 (a): ya no hay avisos con acción flotantes; queda la línea de motivo de la franja de modos.
        s.view.showReason(juce::String::fromUTF8("Bloqueado por modo show"));
        s.view.runAction("view:rack");
        s.view.setSize(1366, 691);
        save(s.view, file("linea-de-motivo-tactil-claro-1366"));
    }
    return 0;
}
