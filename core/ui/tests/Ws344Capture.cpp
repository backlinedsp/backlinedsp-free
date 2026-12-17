// WS-344: capturas sin ventana real del apartado Ajustes › Idioma sobre el motor simulado (MockEngine): la fila con
// «Español» y «English», la confirmación bilingüe dentro del panel y el modo SHOW (fila atenuada), en Normal y Táctil,
// tema oscuro y claro, con la interfaz en español y en inglés. No roba el primer plano, no abre dispositivos, no simula
// entrada: las pulsaciones llaman a los mismos manejadores que un toque. No forma parte de ctest; se lanza a mano:
//
//   backlinedsp-ws344-capture <directorio-de-salida>
//
// Genera `idioma-<es|en>-<normal|touch>-<dark|light>.png`, `confirmar-...png` y `show-...png`.

#include "CaptureLanguage.h"
#include "backlinedsp/i18n/I18n.h"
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
    file.deleteFile(); // nuestro PNG de una pasada anterior (dentro del repositorio)
    if (auto stream = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        png.writeImageToStream(image, *stream);
    }
    std::cout << "guardado " << file.getFullPathName() << "\n";
}

struct Session
{
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<AppShell> shell;
};

Session open(Density density, ThemeMode theme, int w, int h)
{
    Session s;
    std::string error;
    if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, s.engine, error))
    {
        std::cerr << "no se pudo cargar el fixture: " << error << "\n";
        return s;
    }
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
    s.shell->setSettingsInfo(info);
    s.shell->refresh(0);
    return s;
}

void shoot(AppShell& shell, const juce::File& out, const juce::String& name)
{
    shell.refresh(1000);
    shell.settings().refresh(1100);
    save(shell, out.getChildFile(name));
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws344-capture <directorio-de-salida>\n";
        return 2;
    }
    const juce::File out = juce::File::getCurrentWorkingDirectory().getChildFile(argv[1]);

    for (const char* language : {"es", "en"})
        for (const auto density : {Density::Normal, Density::Touch})
            for (const auto theme : {ThemeMode::Dark, ThemeMode::Light})
            {
                i18n::resetForTests();
                backlinedsp::ui::capture_lang::applyCaptureLanguageValue(language);
                const bool touch = density == Density::Touch;
                const juce::String tag = juce::String(language) + "-" + (touch ? "touch" : "normal") + "-" +
                                         (theme == ThemeMode::Dark ? "dark" : "light");
                auto s = open(density, theme, touch ? 1024 : 1280, touch ? 768 : 760);
                if (!s.shell)
                    return 1;
                s.shell->openSettings(SettingsSection::Language);
                shoot(*s.shell, out, "idioma-" + tag + ".png");
                // Al elegir el otro idioma: la confirmación bilingüe dentro del panel.
                const char* other = std::string(language) == "es" ? "en" : "es";
                s.shell->settings().languageButton(other)->onClick();
                shoot(*s.shell, out, "confirmar-" + tag + ".png");
                s.shell->settings().languageCancelButton()->onClick();
                // Modo SHOW: la fila sale atenuada con el motivo de siempre.
                s.engine->setShowMode(true);
                shoot(*s.shell, out, "show-" + tag + ".png");
            }
    i18n::resetForTests();
    return 0;
}
