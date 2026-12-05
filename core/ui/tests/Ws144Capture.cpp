// WS-144: capturas y medidas de Canales (patch por menú desplegable) y de Mapping (densidad y lista de «Añadir
// asignación») SIN ventana: AppShell fuera del escritorio sobre el motor simulado y createComponentSnapshot. No roba el
// primer plano, no abre dispositivos ni simula entrada; el menú de patch se dibuja con `PatchMenuPreview` (no abre
// ninguna ventana de menú). No es un test: se lanza a mano.
//
// Uso: backlinedsp-ws144-capture <directorio-de-salida> <prefijo> [normal|touch] [ancho]     (prefijo: «antes» o
// «despues») Genera 05-<prefijo>-<pantalla>-<densidad>-<ancho>.png y escribe en la salida estándar las medidas («MEDIDA
// ...») que se pegan en 06-measure.log.

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/MappingPanels.h"
#include "backlinedsp/ui/Theme.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <cstdlib>
#include <iostream>
#include <string>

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

std::unique_ptr<MockEngine> loadMock()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error))
    {
        std::cerr << "no se pudo cargar el fixture: " << error << "\n";
        std::exit(2);
    }
    engine->setHasEditor(PluginId{2}, true);
    return engine;
}

struct Session
{
    std::unique_ptr<MockEngine> engine = loadMock();
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;

    Session(Density density, int w, int h)
    {
        for (const char* name : {"Segundo tema", "Balada final", "Bis"})
            engine->saveSnapshot(name);
        AppShellOptions options;
        options.density = density;
        options.theme = ThemeMode::Dark;
        options.animate = false;
        options.autoRefresh = false;
        shell = std::make_unique<AppShell>(*engine, options);
        shell->setSize(w, h);
        SettingsInfo info;
        info.dataDir = "C:/Users/tecnico/AppData/Local/BacklineDSP";
        info.appVersion = "0.10.0";
        info.engineVersion = "0.10.0";
        shell->setSettingsInfo(info);
        tick();
    }
    void tick()
    {
        now += 100;
        shell->refresh(now);
    }
    void action(const char* a)
    {
        shell->rack().runAction(a);
        tick();
    }
    /// Un dispositivo simulado de 32 entradas y 32 salidas (WS-144, CA2).
    void use32()
    {
        AudioDeviceDescription d;
        d.backend = "Simulado";
        d.inputDevice = d.outputDevice = "Interfaz simulada de 32 canales";
        for (int i = 1; i <= 32; ++i)
        {
            d.inputNames.push_back("Input " + std::to_string(i));
            d.outputNames.push_back("Output " + std::to_string(i));
        }
        d.sampleRates = {48000.0};
        d.bufferSizes = {64};
        d.defaultSampleRate = 48000.0;
        d.defaultBufferSize = 64;
        if (engine->selectAudioDevices(d) != CommandResult::Ok)
        {
            std::cerr << "no se pudo simular el dispositivo de 32 canales\n";
            std::exit(3);
        }
        tick();
    }
};

int yInShell(Session& s, juce::Component& c, int localY)
{
    return s.shell->getLocalPoint(&c, juce::Point<int>(0, localY)).getY();
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 3)
    {
        std::cerr << "uso: backlinedsp-ws144-capture <directorio> <antes|despues> [normal|touch] [ancho]\n";
        return 2;
    }
    juce::ScopedJuceInitialiser_GUI juceInit;
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const juce::String prefix = juce::String::fromUTF8(argv[2]);
    const bool touch = argc > 3 && std::string(argv[3]) == "touch";
    const auto density = touch ? Density::Touch : Density::Normal;
    const int w = argc > 4 ? std::atoi(argv[4]) : 1366;
    const int h = touch ? 900 : 768;
    const juce::String tag = juce::String(touch ? "tactil" : "normal") + "-" + juce::String(w);
    const auto file = [&](const char* screen)
    { return out.getChildFile("05-" + prefix + "-" + screen + "-" + tag + ".png"); };

    // Canales: lista y ficha
    {
        Session s(density, w, h);
        s.action("mode:channels");
        auto& cv = *s.shell->rack().channelsView();
        save(*s.shell, file("canales"));
        std::cout << "MEDIDA canales " << tag << ": alto de la ficha=" << cv.cardContentHeight()
                  << " visor=" << cv.cardViewportHeight()
                  << " (si la ficha es mayor que el visor hay desplazamiento)\n";
    }
    // Canales con 32 entradas y salidas: el selector y el menú desplegado (dibujado fuera de pantalla)
    {
        Session s(density, w, h);
        s.use32();
        s.action("mode:channels");
        auto& cv = *s.shell->rack().channelsView();
        cv.refresh();
        save(*s.shell, file("canales-32"));
        for (const bool input : {true, false})
        {
            auto preview = cv.patchMenuPreview(input, h - 16);
            if (preview == nullptr)
                continue;
            auto& select = input ? cv.inputSelect() : cv.outputSelect();
            const auto topLeft = s.shell->getLocalPoint(&select, juce::Point<int>(0, 0));
            preview->setTopLeftPosition(std::min(topLeft.getX(), w - preview->getWidth() - 8), 8);
            s.shell->addAndMakeVisible(*preview);
            save(*s.shell, file(input ? "canales-32-menu-entrada" : "canales-32-menu-salida"));
            std::cout << "MEDIDA menu " << (input ? "entrada" : "salida") << " " << tag << ": "
                      << cv.inputOptions().size() << " opciones, " << preview->columns() << " columnas, "
                      << preview->getWidth() << "x" << preview->getHeight() << " px\n";
            s.shell->removeChildComponent(preview.get());
        }
    }
    // Mapping
    {
        Session s(density, w, h);
        s.action("mode:mapping");
        auto& mv = *s.shell->rack().mappingView();
        save(*s.shell, file("mapping"));
        const int y = yInShell(s, mv, mv.tableTop());
        std::cout << "MEDIDA mapping " << tag << ": primera fila de la tabla y=" << y
                  << " filas enteras visibles=" << mv.visibleRowCount() << " filas totales=" << mv.rowCount() << "\n";
    }
    // Mapping: «Añadir asignación», paso de parámetros
    {
        Session s(density, w, h);
        s.action("mode:mapping");
        auto& mv = *s.shell->rack().mappingView();
        mv.openAdd();
        if (auto* p = mv.addPanel())
        {
            const auto& st = s.engine->state();
            p->chooseAction(MapAction::Param);
            p->chooseChannel(st.channels.front().id);
            p->choosePlugin(st.channels.front().slots.front().id);
            s.tick();
            save(*s.shell, file("anadir-parametro"));
            std::cout << "MEDIDA anadir " << tag << ": filas enteras visibles=" << p->visibleEntryRows()
                      << " entradas=" << p->entryCount() << "\n";
        }
    }
    return 0;
}
