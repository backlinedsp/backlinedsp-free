// WS-114 (c): capturas del modo Canales SIN ventana: monta RackView fuera del escritorio sobre MockEngine y guarda PNG
// con createComponentSnapshot. No roba el primer plano, no abre dispositivos ni simula entrada del sistema. No forma
// parte de ctest; se lanza a mano.
//
// Uso: backlinedsp-ws114c-capture <directorio-de-salida>
// Genera c-05-<estado>-<densidad>-<tema>.png (Normal 1366x768 y Táctil 1280x800, oscuro; la lista y la ficha también en
// claro y a 1024 px de ancho): lista y ficha, renombrando, color personalizado, patch, un bus, los límites de Free,
// el orden atenuado, la confirmación de quitar, Dispositivo y SHOW (lista y Dispositivo).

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

const char* densityTag(Density d)
{
    return d == Density::Touch ? "tactil" : "normal";
}
const char* themeTag(ThemeMode t)
{
    return t == ThemeMode::Dark ? "oscuro" : "claro";
}

struct Shot
{
    Shot(Density d, ThemeMode t, int w, int h, EditionLimits limits = EditionLimits::unlimited(),
         MockScenario scenario = MockScenario::Demo)
        : density(d), theme(t)
    {
        std::string error;
        if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, scenario, limits, engine, error))
        {
            std::cerr << "No se pudo cargar el fixture: " << error << "\n";
            std::exit(2);
        }
        view = std::make_unique<RackView>(*engine, RackViewOptions{d, t, false});
        view->setPluginLibrary(engine.get(), {});
        view->setSize(w, h);
        view->showMode(Mode::Channels);
        // Medidores con algo de señal
        for (int i = 1; i <= 12; ++i)
            view->runAction("channels:tick:1");
    }
    ChannelsView& channels()
    {
        return *view->channelsView();
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> view;
    Density density;
    ThemeMode theme;
};
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws114c-capture <directorio>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    const auto shoot = [&](Shot& s, const char* state, const char* suffix = "")
    {
        save(*s.view, out.getChildFile(juce::String("c-05-") + state + "-" + densityTag(s.density) + "-" +
                                       themeTag(s.theme) + suffix + ".png"));
    };

    for (const auto d : {Density::Normal, Density::Touch})
    {
        const int w = d == Density::Touch ? 1280 : 1366;
        const int h = d == Density::Touch ? 800 : 768;

        for (const auto theme : {ThemeMode::Dark, ThemeMode::Light})
        {
            Shot s(d, theme, w, h);
            shoot(s, "lista-y-ficha");
        }
        {
            Shot s(d, ThemeMode::Dark, 1024, 640);
            shoot(s, "lista-y-ficha", "-1024");
        }
        {
            // La ficha de un canal con envíos y de un bus
            Shot s(d, ThemeMode::Dark, w, h, EditionLimits::unlimited(), MockScenario::FixtureOnly);
            s.engine->addBus("Bus FX 2", 2);
            const auto bus = s.engine->state().channels.back().id;
            s.engine->addSend(s.engine->state().channels[1].id, SendTarget::toBus(bus), true);
            s.channels().refresh();
            s.channels().selectChannel(s.engine->state().channels[1].id);
            shoot(s, "ficha-con-envios");
            s.channels().selectChannel(bus);
            shoot(s, "ficha-de-bus");
        }
        {
            // Ficha desplazada hasta el final (en Táctil la ficha no cabe)
            Shot s(d, ThemeMode::Dark, w, h);
            s.channels().scrollCardTo(2000);
            shoot(s, "ficha-final");
        }
        {
            Shot s(d, ThemeMode::Dark, w, h);
            s.channels().renameButton().onClick();
            shoot(s, "renombrando");
            s.channels().entryPanel().setName("   ");
            s.channels().entryPanel().submit();
            shoot(s, "renombrando-error");
        }
        {
            Shot s(d, ThemeMode::Dark, w, h);
            s.channels().customColourButton().onClick();
            shoot(s, "color-personalizado");
            s.channels().entryPanel().setName("#102030");
            s.channels().entryPanel().submit();
            shoot(s, "color-cambiado");
        }
        {
            Shot s(d, ThemeMode::Dark, w, h);
            s.channels().setPatch(true, {3});
            s.channels().setPatch(false, {1, 2});
            shoot(s, "patch-cambiado");
        }
        {
            // Free: los 4 canales ya están; «+ Canal» y «+ Bus» atenuados con el motivo
            Shot s(d, ThemeMode::Dark, w, h, kReferenceLimits, MockScenario::FixtureOnly);
            s.channels().addChannelButton().onClick();
            shoot(s, "limite-free");
        }
        {
            // El orden, atenuado hasta WS-135, y con el soporte activo
            Shot s(d, ThemeMode::Dark, w, h);
            s.engine->setSupportsChannelMove(false);
            s.channels().refresh();
            s.channels().moveDownButton().onClick();
            s.channels().scrollCardTo(2000);
            shoot(s, "orden-atenuado");
        }
        {
            // Con soporte activo, en una vista nueva (sin el aviso de la variante atenuada)
            Shot s(d, ThemeMode::Dark, w, h);
            s.channels().scrollCardTo(2000);
            shoot(s, "orden-activo");
        }
        {
            Shot s(d, ThemeMode::Dark, w, h, EditionLimits::unlimited(), MockScenario::FixtureOnly);
            s.engine->addChannel("Extra");
            s.channels().refresh();
            s.channels().selectChannel(s.engine->state().channels.back().id);
            s.channels().removeButton().onClick();
            shoot(s, "quitar-confirmacion");
        }
        {
            Shot s(d, ThemeMode::Dark, w, h);
            s.channels().setTab(ChannelsTab::Device);
            shoot(s, "dispositivo");
            s.channels().deviceView()->scrollLeftTo(2000);
            shoot(s, "dispositivo-final");
        }
        {
            Shot s(d, ThemeMode::Light, w, h);
            s.channels().setTab(ChannelsTab::Device);
            shoot(s, "dispositivo");
        }
        {
            Shot s(d, ThemeMode::Dark, w, h);
            s.engine->setShowMode(true);
            s.channels().refresh();
            shoot(s, "show-lista");
            s.channels().setTab(ChannelsTab::Device);
            shoot(s, "show-dispositivo");
        }
        {
            Shot s(d, ThemeMode::Dark, w, h, EditionLimits::unlimited(), MockScenario::FixtureOnly);
            for (int i = 0; i < 4; ++i)
                s.engine->removeChannel(s.engine->state().channels.front().id);
            s.channels().refresh();
            shoot(s, "vacio");
        }
    }
    return 0;
}
