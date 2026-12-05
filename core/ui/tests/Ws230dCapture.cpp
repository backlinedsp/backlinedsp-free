// WS-230 (d): capturas SIN ventana de (1) la marca de la barra superior «BACKLINE» + «DSP» atenuado a los anchos
// mínimos de Escritorio (1024 x 640) y de Táctil (1180 x 720), en los temas oscuro y claro, con y sin SHOW, y (2) los
// avisos nuevos (migración: movida, parcial y pospuesta; importación de una sesión .wstage) en Normal y Táctil. Sobre
// el motor simulado (MockEngine); la vista se pinta en una imagen: no se crea ninguna ventana de escritorio, no se abre
// ningún dispositivo y no se simula ninguna entrada.
//
// «Antes (simulado)»: la barra real de ahora con la marca sustituida por la palabra antigua «WORKSTAGE» (misma fuente y
// color `fg`, mismo sitio) para comparar anchos; el nombre del show NO se recoloca como habría hecho el reparto
// antiguo. Uso: backlinedsp-ws230d-capture <directorio-de-salida>. No es un test: se lanza a mano.

#include "AlertsProbe.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/Density.h"
#include "backlinedsp/ui/RackBars.h"
#include "backlinedsp/ui/Theme.h"
#include "backlinedsp/ui/rack/EngineNotices.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/WindowLogic.h"

#include <iostream>
#include <string>

#ifndef BACKLINEDSP_RACK_FIXTURE
#define BACKLINEDSP_RACK_FIXTURE ""
#endif

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
/// Da acceso a la fuente de la marca para medir la palabra antigua.
struct BarProbe : RackTopBar
{
    int oldBrandWidth() const
    {
        return textWidth(consoleFont(ConsoleRole::Brand), "WORKSTAGE") + 2;
    }
    juce::Font brandFont() const
    {
        return consoleFont(ConsoleRole::Brand);
    }
};

void savePng(const juce::Image& image, const juce::File& file)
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

std::unique_ptr<MockEngine> makeEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error))
    {
        std::cerr << "no se pudo cargar el fixture: " << error << "\n";
        std::exit(1);
    }
    return engine;
}

const char* modeName(ThemeMode m)
{
    return m == ThemeMode::Dark ? "oscuro" : "claro";
}

const std::string kMoved = "Tus ajustes, plugins y plantillas de Workstage se han movido a BacklineDSP. Workstage ya "
                           "no los encontrar\xC3\xA1.";
const std::string kPartial =
    "Tus ajustes, plugins y plantillas de Workstage se han movido a BacklineDSP, menos: plugin-library.json, "
    "templates.json. Siguen en Workstage; se reintentar\xC3\xA1 al abrir BacklineDSP.";
const std::string kPostponed =
    "Workstage sigue abierto: ci\xC3\xA9rralo y vuelve a abrir BacklineDSP para traer tus ajustes.";
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws230d-capture <directorio-de-salida>\n";
        return 2;
    }
    juce::ScopedJuceInitialiser_GUI init;
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();
    int failures = 0;

    // ---- 1. La marca a los anchos mínimos
    // -------------------------------------------------------------------------------
    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto theme : {ThemeMode::Dark, ThemeMode::Light})
            for (const bool show : {false, true})
            {
                auto engine = makeEngine();
                (void)engine->setShowMode(show);
                AppShellOptions options;
                options.density = density;
                options.theme = theme;
                options.animate = false;
                options.autoRefresh = false;
                AppShell shell(*engine, options);
                const auto minimum = minimumWindowSize(density);
                shell.setSize(minimum.width, minimum.height);
                shell.setInputsProvider([] { return ShellInputs{ConnectionStatus::Connected, true, {}}; });
                shell.refresh(juce::Time::getMillisecondCounter());

                auto& bar = shell.rack().topBar();
                const auto brand = shell.getLocalArea(&bar, bar.titleGeometry().brand);
                const auto measure = bar.measureBrand();
                const int barH = bar.getHeight();
                const std::string tag = std::string(density == Density::Touch ? "tactil" : "normal") + "-" +
                                        modeName(theme) + (show ? "-show" : "");
                std::cout << "== " << tag << " ventana " << minimum.width << " x " << minimum.height << ": marca "
                          << brand.getWidth() << " px (BACKLINE " << measure.light << " + DSP " << measure.dim
                          << " + 2), titleArea " << bar.titleArea().getWidth() << " px, nombre "
                          << bar.titleGeometry().name.getWidth() << " px, insignia "
                          << bar.titleGeometry().badge.getWidth() << " px\n";
                if (brand.isEmpty() || brand.getWidth() != measure.total())
                {
                    std::cout << "  [FALLO] la marca no esta entera\n";
                    ++failures;
                }

                const auto band = juce::Rectangle<int>(0, 0, minimum.width, barH);
                const auto after = shell.createComponentSnapshot(band, true, 1.0f);
                // Antes (simulado): la palabra antigua en el mismo sitio.
                auto before = after.createCopy();
                {
                    BarProbe probe;
                    probe.setStyle(Theme(theme), density);
                    const auto tokens = tokensFor(theme);
                    juce::Graphics g(before);
                    g.setColour(juce::Colour(tokens.surface));
                    g.fillRect(brand.withWidth(std::max(brand.getWidth(), probe.oldBrandWidth())));
                    g.setColour(juce::Colour(tokens.fg));
                    g.setFont(probe.brandFont());
                    g.drawText("WORKSTAGE", brand.withWidth(probe.oldBrandWidth()), juce::Justification::centredLeft,
                               false);
                    std::cout << "   palabra antigua WORKSTAGE: " << probe.oldBrandWidth() << " px; nueva "
                              << measure.total() << " px\n";
                }
                juce::Image sheet(juce::Image::ARGB, minimum.width, barH * 2 + 8, true);
                {
                    juce::Graphics g(sheet);
                    g.fillAll(juce::Colour(0xff808080));
                    g.drawImageAt(before, 0, 0);
                    g.drawImageAt(after, 0, barH + 8);
                }
                savePng(sheet, out.getChildFile("05-barra-antes-despues-" + juce::String(tag) + ".png"));
                // Ampliación de la marca (x3) de la barra real.
                const auto zoomArea = brand.expanded(10, 4).getIntersection(band);
                const auto zoom = shell.createComponentSnapshot(zoomArea, true, 3.0f);
                savePng(zoom, out.getChildFile("05-marca-ampliada-" + juce::String(tag) + ".png"));
            }

    // ---- 1 bis. Desde qué ancho de ventana se ve el nombre del show (la marca nueva es más ancha; el reparto sigue
    // cediendo primero el nombre). El ancho que la palabra antigua exigía era el de ahora MENOS la diferencia de las
    // dos marcas. ----
    for (const auto density : {Density::Normal, Density::Touch})
    {
        auto engine = makeEngine();
        const int minimum = minimumWindowSize(density).width;
        int firstWithName = -1;
        for (int width = minimum - 200; width <= minimum + 400 && firstWithName < 0; ++width)
        {
            RackTopBar bar;
            bar.setStyle(Theme(ThemeMode::Dark), density);
            bar.setSize(width, RackTopBar::preferredHeight(density));
            bar.setState(engine->state());
            if (!bar.titleGeometry().name.isEmpty())
                firstWithName = width;
        }
        BarProbe probe;
        probe.setStyle(Theme(ThemeMode::Dark), density);
        const int diff = probe.measureBrand().total() - probe.oldBrandWidth();
        std::cout << "== nombre del show (" << (density == Density::Touch ? "tactil" : "normal")
                  << "): con la marca nueva se ve desde " << firstWithName
                  << " px de ventana; con la antigua se veia desde " << firstWithName - diff
                  << " px (diferencia de marca " << diff << " px); ancho minimo de la ventana " << minimum << " px\n";
    }

    // ---- 2. Los avisos nuevos
    // --------------------------------------------------------------------------------------------
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const std::string dtag = density == Density::Touch ? "tactil" : "normal";
        struct Case
        {
            const char* name;
            const char* code;
            const std::string* text;
            const char* level;
            bool show;
        };
        const Case cases[] = {{"migracion", "data.migrated", &kMoved, "info", false},
                              {"migracion-parcial", "data.migrationPartial", &kPartial, "warning", false},
                              {"migracion-pospuesta", "data.migrationPostponed", &kPostponed, "warning", false},
                              {"migracion-en-show", "data.migrated", &kMoved, "info", true}};
        for (const auto& c : cases)
        {
            auto engine = makeEngine();
            (void)engine->setShowMode(c.show);
            AppShellOptions options;
            options.density = density;
            options.animate = false;
            options.autoRefresh = false;
            AppShell shell(*engine, options);
            shell.setSize(1366, 768);
            shell.setInputsProvider([] { return ShellInputs{ConnectionStatus::Connected, true, {}}; });
            shell.refresh(juce::Time::getMillisecondCounter());
            CommandOutcome outcome;
            outcome.type = "notice";
            outcome.result = CommandResult::NoChange;
            outcome.errorCode = c.code;
            outcome.message = *c.text;
            outcome.level = c.level;
            shell.showOutcome(outcome);
            shell.refresh(juce::Time::getMillisecondCounter() + 100);
            const bool shown = alertsprobe::AlertsProbe(shell).count() == 1;
            std::cout << "== aviso " << c.name << " (" << dtag << "): " << (shown ? "visible" : "NO visible") << "\n";
            if (!shown)
                ++failures;
            savePng(shell.createComponentSnapshot(shell.getLocalBounds(), true, 1.0f),
                    out.getChildFile("05-aviso-" + juce::String(c.name) + "-" + juce::String(dtag) + ".png"));
        }
        // Importación de una sesión .wstage.
        {
            auto engine = makeEngine();
            AppShellOptions options;
            options.density = density;
            options.animate = false;
            options.autoRefresh = false;
            AppShell shell(*engine, options);
            shell.setSize(1366, 768);
            shell.setInputsProvider([] { return ShellInputs{ConnectionStatus::Connected, true, {}}; });
            engine->setSessionInfo(false, "C:/Users/tecnico/Documents/BacklineDSP/Gira oto\xC3\xB1o.backline", false);
            engine->setSessionImportedFrom("C:/Users/tecnico/Documents/Workstage/Gira oto\xC3\xB1o.wstage");
            shell.refresh(juce::Time::getMillisecondCounter());
            shell.refresh(juce::Time::getMillisecondCounter() + 100);
            const bool shown = alertsprobe::AlertsProbe(shell).count() == 1;
            std::cout << "== aviso importacion (" << dtag << "): " << (shown ? "visible" : "NO visible")
                      << "\n   texto: "
                      << (shown ? alertsprobe::AlertsProbe(shell).queue().items().at(0).text : std::string{}) << "\n";
            if (!shown)
                ++failures;
            savePng(shell.createComponentSnapshot(shell.getLocalBounds(), true, 1.0f),
                    out.getChildFile("05-aviso-importacion-" + juce::String(dtag) + ".png"));
        }
    }

    if (juce::Desktop::getInstance().getNumComponents() != desktopBefore)
    {
        std::cout << "  [FALLO] ventana de escritorio nueva\n";
        ++failures;
    }
    std::cout << (failures == 0 ? "OK\n" : "HAY FALLOS\n");
    return failures == 0 ? 0 : 1;
}
