// WS-116 (b): capturas de los cinco temas SIN ventana: monta AppShell y la galería fuera del escritorio sobre el motor
// simulado y guarda PNG con createComponentSnapshot. No roba el primer plano, no abre dispositivos ni ventanas de
// editor y no simula entrada. No forma parte de ctest; se lanza a mano.
//
// Uso: backlinedsp-ws116-capture <directorio-de-salida> [medidas]
//   Sin segundo argumento: 05-<estado>-<tema>-<normal|touch>.png para Estudio, Escenario y Consola con los estados
//   rack (tarjeta y mini-panel abiertos), panel (plugin con pestañas), cues, ajustes y galería de temas.
//   `medidas`: sólo escribe las líneas "[06]" (cambio de tema en caliente y contraste por tema) y las muestra por
//   pantalla. `caliente`: la secuencia 08-* (Ajustes → Estudio → Escenario → Consola con el Rack debajo) y sus tiempos.

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/DesignGallery.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <chrono>
#include <cstdio>
#include <iomanip>
#include <iostream>
#include <string>

#ifndef BACKLINEDSP_RACK_FIXTURE
#define BACKLINEDSP_RACK_FIXTURE ""
#endif

using namespace backlinedsp;
using namespace backlinedsp::ui;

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

void save(juce::Component& c, const juce::File& file)
{
    saveImage(c.createComponentSnapshot(c.getLocalBounds(), true, 1.0f), file);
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

    Session(Density density, ThemeMode theme, int w, int h)
    {
        for (const char* name : {"Segundo tema", "Balada final", "Bis"})
            engine->saveSnapshot(name);
        AppShellOptions options;
        options.density = density;
        options.theme = theme;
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
};

const char* densityTag(Density d)
{
    return d == Density::Touch ? "touch" : "normal";
}

void states(const juce::File& out)
{
    for (const auto theme : {ThemeMode::Estudio, ThemeMode::Escenario, ThemeMode::Consola})
        for (const auto density : {Density::Normal, Density::Touch})
        {
            const bool touch = density == Density::Touch;
            const int w = touch ? 1280 : 1280;
            const int h = touch ? 900 : 760;
            const juce::String tag = juce::String(themeName(theme)) + "-" + densityTag(density);
            {
                Session s(density, theme, w, h);
                s.action("panel:open"); // mini-panel de la primera tarjeta de cada tira
                save(*s.shell, out.getChildFile("05-rack-" + tag + ".png"));
            }
            {
                Session s(density, theme, w, h);
                s.action("plugin:pl2");
                save(*s.shell, out.getChildFile("05-panel-plugin-" + tag + ".png"));
            }
            {
                Session s(density, theme, w, h);
                s.action("mode:cues");
                save(*s.shell, out.getChildFile("05-cues-" + tag + ".png"));
            }
            {
                Session s(density, theme, w, h);
                s.shell->openSettings(SettingsSection::Appearance);
                s.tick();
                save(*s.shell, out.getChildFile("05-ajustes-apariencia-" + tag + ".png"));
            }
        }
    for (const auto density : {Density::Normal, Density::Touch})
    {
        DesignGallery gallery;
        gallery.setStyle(ThemeMode::Estudio, density, TextScale::Normal);
        gallery.setPage(DesignPage::Themes);
        gallery.setSize(1280, 2000);
        gallery.setSize(1280, std::max(gallery.contentHeight(), 200));
        save(gallery, out.getChildFile(juce::String("05-galeria-temas-") + densityTag(density) + ".png"));
    }
}

/// Ajustes → Estudio → Escenario → Consola en la propia app, con el Rack debajo (el cambio lo hace el botón de
/// Ajustes).
void hot(const juce::File& out)
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const bool touch = density == Density::Touch;
        Session s(density, ThemeMode::Dark, 1280, touch ? 900 : 760);
        s.action("panel:open");
        s.shell->openSettings(SettingsSection::Appearance);
        s.tick();
        int n = 0;
        save(*s.shell, out.getChildFile(juce::String("08-") + juce::String(++n).paddedLeft('0', 2) +
                                        "-ajustes-clasico-" + densityTag(density) + ".png"));
        for (const auto mode : {ThemeMode::Estudio, ThemeMode::Escenario, ThemeMode::Consola})
        {
            s.shell->settings().themeButton(mode)->onClick();
            s.tick();
            const juce::String tag = juce::String(themeName(mode)) + "-" + densityTag(density);
            save(*s.shell, out.getChildFile(juce::String("08-") + juce::String(++n).paddedLeft('0', 2) + "-ajustes-" +
                                            tag + ".png"));
            // El mismo cambio visto en el Rack (Ajustes cerrado), sin recrear nada
            s.shell->closeSettings();
            s.tick();
            save(*s.shell, out.getChildFile(juce::String("08-") + juce::String(++n).paddedLeft('0', 2) + "-rack-" +
                                            tag + ".png"));
            s.shell->openSettings(SettingsSection::Appearance);
            s.tick();
        }
    }
}

void measure()
{
    // Cambio de tema en caliente: ms de aplicar (restilado de toda la app), de pintar la primera imagen y de las dos
    // juntas
    for (const auto density : {Density::Normal, Density::Touch})
    {
        Session s(density, ThemeMode::Estudio, 1280, density == Density::Touch ? 900 : 760);
        s.action("panel:open");
        s.shell->openSettings(SettingsSection::Appearance);
        s.tick();
        for (const auto mode : kAllThemes) // calentamiento: fuentes y cachés
            s.shell->settings().themeButton(mode)->onClick();
        double worstApply = 0.0, sumApply = 0.0, worstPaint = 0.0, sumPaint = 0.0;
        int count = 0;
        for (int round = 0; round < 5; ++round)
            for (const auto mode : kAllThemes)
            {
                const auto t0 = std::chrono::steady_clock::now();
                s.shell->settings().themeButton(mode)->onClick();
                s.tick();
                const auto t1 = std::chrono::steady_clock::now();
                const auto img = s.shell->createComponentSnapshot(s.shell->getLocalBounds(), true, 1.0f);
                const auto t2 = std::chrono::steady_clock::now();
                const double apply = std::chrono::duration<double, std::milli>(t1 - t0).count();
                const double paint = std::chrono::duration<double, std::milli>(t2 - t1).count();
                worstApply = std::max(worstApply, apply);
                worstPaint = std::max(worstPaint, paint);
                sumApply += apply;
                sumPaint += paint;
                ++count;
                (void)img;
            }
        std::cout << "[06] cambio de tema en caliente, " << densityTag(density) << " (" << count
                  << " cambios entre los cinco temas, 1280 px): aplicar+refrescar media " << std::fixed
                  << std::setprecision(1) << sumApply / count << " ms, maximo " << worstApply
                  << " ms; pintar un fotograma completo media " << sumPaint / count << " ms, maximo " << worstPaint
                  << " ms\n";
    }
    // Contraste por tema
    std::cout
        << "[06] contraste WCAG por tema (contrastPairs de DesignTokens.h: texto 4,5; bordes, foco y medidor 3,0)\n";
    std::cout << "[06] tema        pares  fallos  minimo texto(par)                          minimo 3:1 (par)\n";
    int allFails = 0;
    for (const auto mode : kAllThemes)
    {
        const auto list = contrastPairs(mode);
        int fails = 0;
        double minText = 99.0, minOther = 99.0;
        const char *minTextName = "", *minOtherName = "";
        for (std::size_t i = 0; i < list.count; ++i)
        {
            const auto& p = list.items[i];
            const double r = contrastRatio(p.fg, p.bg);
            if (r < p.minimum)
                ++fails;
            if (p.minimum >= 4.5 && r < minText)
            {
                minText = r;
                minTextName = p.name;
            }
            if (p.minimum < 4.5 && r < minOther)
            {
                minOther = r;
                minOtherName = p.name;
            }
        }
        allFails += fails;
        char line[256];
        std::snprintf(line, sizeof line, "[06] %-11s %5zu  %6d  %5.2f (%-34s) %5.2f (%s)\n", themeName(mode),
                      list.count, fails, minText, minTextName, minOther, minOtherName);
        std::cout << line;
    }
    std::cout << "[06] fallos de contraste en total: " << allFails << "\n";
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws116-capture <directorio-de-salida> [medidas|caliente]\n";
        return 2;
    }
    const juce::File out = juce::File::getCurrentWorkingDirectory().getChildFile(argv[1]);
    const std::string mode = argc >= 3 ? argv[2] : "";
    if (mode == "medidas")
        measure();
    else if (mode == "caliente")
        hot(out);
    else
        states(out);
    return 0;
}
