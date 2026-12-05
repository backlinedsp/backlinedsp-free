// WS-061: capturas sin ventana real de la pantalla Ajustes (AppShell sobre el motor simulado). Guarda PNG con
// createComponentSnapshot: no roba el primer plano, no abre dispositivos MIDI ni de audio, no toca el portapapeles ni
// simula entrada. "Ver avisos de terceros" no se pulsa nunca. No forma parte de ctest; se lanza a mano:
//
//   backlinedsp-settings-capture <directorio-de-salida>
//
// Genera `05-ajustes-<seccion>-<normal|touch>-<dark|light>.png` (cuatro secciones),
// `05-midi-learn-<paso>-<normal|touch>.png` (esperando el Program Change, asignado) y
// `05-ajustes-show-<normal|touch>.png` (modo SHOW: sólo lectura).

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

std::unique_ptr<MockEngine> loadMock()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error))
        std::cerr << "no se pudo cargar el fixture: " << error << "\n";
    return engine;
}

const char* densityTag(Density d)
{
    return d == Density::Touch ? "touch" : "normal";
}

/// Cuatro snapshots: el de la sesión (con su disparador), uno con Program Change aprendido, uno sin asignar y uno más.
void prepare(MockEngine& engine, bool pickDevice)
{
    for (const char* name : {"Segundo tema", "Balada final", "Bis"})
        engine.saveSnapshot(name);
    const auto& snapshots = engine.state().snapshots;
    if (snapshots.size() >= 2)
    {
        engine.learnSnapshot(snapshots[1].id);
        engine.update(0.1);
        engine.update(0.2); // el simulado "recibe" el Program Change
    }
    if (pickDevice && !engine.midiDevices().empty())
        engine.setMidiDevice(engine.midiDevices()[0].id);
}

struct Session
{
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<AppShell> shell;
};

Session open(Density density, ThemeMode theme, int w, int h, bool pickDevice = true)
{
    Session s;
    s.engine = loadMock();
    if (!s.engine)
        return s;
    prepare(*s.engine, pickDevice);
    AppShellOptions options;
    options.density = density;
    options.theme = theme;
    options.animate = false;
    options.autoRefresh = false;
    s.shell = std::make_unique<AppShell>(*s.engine, options);
    s.shell->setSize(w, h);
    SettingsInfo info;
    info.dataDir = "C:/Users/tecnico/AppData/Local/BacklineDSP";
    info.appVersion = "0.1.0";
    info.engineVersion = "0.1.0";
    info.noticesPath = "C:/Program Files/BacklineDSP/THIRD_PARTY_NOTICES.md";
    s.shell->setSettingsInfo(info);
    NetworkInfo net;
    net.lan = true;
    net.port = 9470;
    net.addresses = {"192.168.1.20"};
    s.engine->setNetwork(net);
    s.shell->refresh(0);
    return s;
}

void shoot(AppShell& shell, SettingsSection section, const juce::File& out, const juce::String& name)
{
    shell.openSettings(section);
    shell.refresh(1000);
    save(shell, out.getChildFile(name));
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-settings-capture <directorio-de-salida>\n";
        return 2;
    }
    const juce::File out = juce::File::getCurrentWorkingDirectory().getChildFile(argv[1]);

    struct Section
    {
        SettingsSection section;
        const char* tag;
    };
    const Section sections[] = {{SettingsSection::Midi, "midi"},
                                {SettingsSection::Tablet, "tablet"},
                                {SettingsSection::Appearance, "apariencia"},
                                {SettingsSection::Data, "datos"}};

    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto theme : {ThemeMode::Dark, ThemeMode::Light})
        {
            const bool touch = density == Density::Touch;
            auto s = open(density, theme, touch ? 1024 : 1280, touch ? 768 : 760);
            if (!s.shell)
                return 1;
            for (const auto& sec : sections)
                shoot(*s.shell, sec.section, out,
                      juce::String("05-ajustes-") + sec.tag + "-" + densityTag(density) + "-" +
                          (theme == ThemeMode::Dark ? "dark" : "light") + ".png");
        }

    // MIDI learn paso a paso en el modo Mapping (antes Ajustes > MIDI, WS-114 d), tema oscuro.
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const bool touch = density == Density::Touch;
        auto s = open(density, ThemeMode::Dark, touch ? 1024 : 1280, touch ? 768 : 760);
        if (!s.shell)
            return 1;
        s.shell->rack().showMode(Mode::Mapping);
        s.shell->refresh(1000);
        save(*s.shell, out.getChildFile(juce::String("05-midi-learn-0-antes-") + densityTag(density) + ".png"));
        const auto row = "mapping:learn:sn" + std::to_string(s.engine->state().snapshots[2].id.value) + ":pc";
        s.shell->rack().runAction(row); // el tercer snapshot, sin asignar
        s.shell->refresh(1100);
        save(*s.shell, out.getChildFile(juce::String("05-midi-learn-1-esperando-") + densityTag(density) + ".png"));
        s.engine->update(0.3);
        s.engine->update(0.4);
        s.shell->refresh(1200);
        save(*s.shell, out.getChildFile(juce::String("05-midi-learn-2-asignado-") + densityTag(density) + ".png"));
    }

    // Sin dispositivo elegido (aviso de "sin dispositivo") y modo SHOW (sólo lectura).
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const bool touch = density == Density::Touch;
        auto s = open(density, ThemeMode::Dark, touch ? 1024 : 1280, touch ? 768 : 760, /*pickDevice*/ false);
        if (!s.shell)
            return 1;
        shoot(*s.shell, SettingsSection::Midi, out,
              juce::String("05-midi-sin-dispositivo-") + densityTag(density) + ".png");
        s.engine->setMidiDevice(s.engine->midiDevices()[0].id);
        s.engine->setShowMode(true);
        s.shell->refresh(2000);
        shoot(*s.shell, SettingsSection::Midi, out, juce::String("05-ajustes-show-") + densityTag(density) + ".png");
        shoot(*s.shell, SettingsSection::Appearance, out,
              juce::String("05-ajustes-show-apariencia-") + densityTag(density) + ".png");
    }
    return 0;
}
