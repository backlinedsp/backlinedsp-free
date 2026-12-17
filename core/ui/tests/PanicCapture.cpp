// WS-050 (b): capturas del botón de pánico en la barra superior de la app y de la fila "Pánico" de Ajustes › MIDI, sin
// ventana real (createComponentSnapshot sobre un AppShell fuera del escritorio) y sobre el motor simulado. Normal y
// Táctil, oscuro y claro, con el pánico apagado y activo (con segundos contando), en modo SHOW y en Ajustes. No roba el
// primer plano, no abre dispositivos y no simula entrada. No forma parte de ctest; se lanza a mano.
//
// Uso: backlinedsp-panic-capture <directorio-de-salida>

#include "CaptureLanguage.h" // WS-328
#include "CaptureSamples.h"
#include "CaptureSession.h" // WS-333
#include "CaptureSource.h"  // WS-333
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <iostream>

#ifndef BACKLINEDSP_RACK_FIXTURE
#define BACKLINEDSP_RACK_FIXTURE ""
#endif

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
    return d == Density::Touch ? "touch" : "normal";
}
const char* themeTag(ThemeMode t)
{
    return t == ThemeMode::Dark ? "dark" : "light";
}

struct Session
{
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<backlinedsp::ui::capture_lang::CaptureSourceHolder> source; // WS-333
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;

    void tick()
    {
        now += 100;
        engine->update(static_cast<double>(now) / 1000.0);
        shell->refresh(now);
        // Sin bucle de mensajes el temporizador de la vista no corre: se refresca el botón a mano.
        shell->rack().topBar().setPanic(engine->state().panic, steadyNowMs());
    }
};

Session open(Density density, ThemeMode theme, int w, int h)
{
    Session s;
    std::string error;
    if (!backlinedsp::ui::capture_lang::loadMockEngine(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits,
                                                       s.engine, error))
    {
        std::cerr << "no se pudo cargar el fixture: " << error << "\n";
        return s;
    }
    AppShellOptions options;
    options.density = density;
    options.theme = theme;
    options.animate = false;
    options.autoRefresh = false;
    s.source = std::make_unique<backlinedsp::ui::capture_lang::CaptureSourceHolder>(*s.engine);
    s.shell = std::make_unique<AppShell>(s.source->get(), options);
    s.shell->setSize(w, h);
    s.tick();
    return s;
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-panic-capture <directorio-de-salida>\n";
        return 2;
    }
    juce::ScopedJuceInitialiser_GUI init;
    backlinedsp::ui::capture_lang::applyCaptureLanguage(); // WS-328: BACKLINEDSP_TEST_LANG (sin ella, español)
    const juce::File out(juce::String::fromUTF8(argv[1]));

    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto theme : {ThemeMode::Dark, ThemeMode::Light})
        {
            const int w = density == Density::Touch ? 1280 : 1280;
            const int h = density == Density::Touch ? 800 : 760;
            auto s = open(density, theme, w, h);
            if (!s.shell)
                return 1;
            const auto name = [&](const char* state)
            { return juce::String("05-panic-") + densityTag(density) + "-" + themeTag(theme) + "-" + state + ".png"; };
            save(*s.shell, out.getChildFile(name("off")));

            s.engine->setPanic(true);
            juce::Thread::sleep(3200); // segundos contando en el botón: "activo · 3 s"
            s.tick();
            save(*s.shell, out.getChildFile(name("on")));

            if (density == Density::Normal)
            {
                // Barra ajustada: 1024 px es la ventana más estrecha prevista.
                s.shell->setSize(1024, 700);
                s.tick();
                save(*s.shell, out.getChildFile(name("on-1024")));
            }
        }

    // Modo SHOW (barra naranja) con el pánico activo, Táctil oscuro.
    {
        auto s = open(Density::Touch, ThemeMode::Dark, 1280, 800);
        if (!s.shell)
            return 1;
        s.engine->setShowMode(true);
        s.tick();
        save(*s.shell, out.getChildFile("05-panic-touch-dark-show-off.png"));
        s.engine->setPanic(true);
        juce::Thread::sleep(3200);
        s.tick();
        save(*s.shell, out.getChildFile("05-panic-touch-dark-show-on.png"));
    }

    // Mapping (antes Ajustes › MIDI, WS-114 d): la fila "Pánico" sin asignar, aprendiendo, asignada y bloqueada en
    // SHOW.
    for (const auto density : {Density::Normal, Density::Touch})
    {
        auto s = open(density, ThemeMode::Dark, 1280, 800);
        if (!s.shell)
            return 1;
        s.engine->setMidiDevice(s.engine->midiDevices()[0].id);
        s.shell->rack().showMode(Mode::Mapping);
        s.tick();
        const auto shot = [&](const char* state)
        {
            save(*s.shell,
                 out.getChildFile(juce::String("05-panic-mapping-") + densityTag(density) + "-" + state + ".png"));
        };
        shot("unassigned");
        s.shell->rack().runAction("mapping:learn:panic");
        s.tick();
        shot("learning");
        s.engine->update(1.0);
        s.engine->update(2.0);
        s.tick();
        s.tick();
        shot("assigned");
        s.engine->setShowMode(true);
        s.tick();
        shot("show");
    }

    // Paleta de comandos con el pánico.
    {
        auto s = open(Density::Normal, ThemeMode::Dark, 1280, 760);
        if (!s.shell)
            return 1;
        s.shell->openPalette();
        s.shell->palette().setQuery(
            backlinedsp::ui::capture_lang::sample("panico", "panic")); // WS-328: lo que se teclea en el idioma
        s.tick();
        save(*s.shell, out.getChildFile("05-panic-palette-normal-dark.png"));
    }
    return 0;
}
