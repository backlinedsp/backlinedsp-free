// WS-141: capturas de las pantallas de la capa antigua (Canales, Mapping, Cues, Ajustes, Cadena, Biblioteca,
// Dispositivo y paleta de comandos) en los cinco temas, SIN ventana: AppShell fuera del escritorio sobre el motor
// simulado y createComponentSnapshot. No roba el primer plano, no abre dispositivos y no simula entrada. No es un test:
// se lanza a mano.
//
// Uso: backlinedsp-ws141-capture <directorio-de-salida> <prefijo> [normal|touch]      (prefijo: «antes» o «despues»)
// Genera 05-<prefijo>-<pantalla>-<tema>-<densidad>-<ancho>.png

#include "CaptureLanguage.h" // WS-328
#include "CaptureSession.h"  // WS-333
#include "CaptureSource.h"   // WS-333
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/ConfirmButton.h"
#include "backlinedsp/ui/FontRegistry.h"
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
    if (!backlinedsp::ui::capture_lang::loadMockEngine(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits,
                                                       engine, error))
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
    backlinedsp::ui::capture_lang::CaptureSourceHolder source{*engine}; // WS-333
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;

    Session(Density density, ThemeMode theme, int w, int h)
    {
        for (const char* name : {"Segundo tema", "Balada final", "Bis"})
            engine->saveSnapshot(backlinedsp::ui::capture_lang::sampleName(name)); // WS-333
        AppShellOptions options;
        options.density = density;
        options.theme = theme;
        options.animate = false;
        options.autoRefresh = false;
        shell = std::make_unique<AppShell>(source.get(), options);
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
} // namespace

int main(int argc, char** argv)
{
    if (argc < 3)
    {
        std::cerr << "uso: backlinedsp-ws141-capture <directorio> <antes|despues> [normal|touch]\n";
        return 2;
    }
    juce::ScopedJuceInitialiser_GUI juceInit;
    backlinedsp::ui::capture_lang::applyCaptureLanguage(); // WS-328: BACKLINEDSP_TEST_LANG (sin ella, español)
    if (argc > 2 && std::string(argv[2]) == "foco")        // foco de teclado frente a seleccionado, en los cinco temas
    {
        juce::Image image(juce::Image::RGB, 5 * 150, 130, true);
        {
            juce::Graphics g(image);
            int x = 0;
            for (const auto mode : kAllThemes)
            {
                const Theme t(mode);
                g.setColour(t.background());
                g.fillRect(x, 0, 150, 130);
                const auto tile = [&](int y, bool selected, bool focus, const char* label)
                {
                    const juce::Rectangle<float> r(static_cast<float>(x) + 10.0f, static_cast<float>(y), 130.0f, 34.0f);
                    g.setColour(selected ? t.selection() : t.surfaceRaised());
                    g.fillRoundedRectangle(r, 6.0f);
                    if (focus)
                        t.paintFocusRing(g, r, 6.0f);
                    g.setColour(selected ? t.stateText(ControlState::Selected) : t.textPrimary());
                    g.setFont(t.uiFont(Density::Normal, selected));
                    g.drawFittedText(label, r.toNearestInt(), juce::Justification::centred, 1);
                };
                tile(8, false, false, "reposo");
                tile(48, true, false, "seleccionado");
                tile(88, true, true, "selecc. + foco");
                x += 150;
            }
        }
        const juce::File f(juce::String::fromUTF8(argv[1]));
        f.getParentDirectory().createDirectory();
        f.deleteFile();
        if (auto stream = f.createOutputStream())
        {
            juce::PNGImageFormat png;
            png.writeImageToStream(image, *stream);
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "fuentes") // H11: muestra de tipografías con tildes
    {
        FontRegistry::instance().ensureLoaded();
        std::cout << "familia UI resuelta: " << Theme::resolvedUiFamily() << " | mono: " << Theme::resolvedMonoFamily()
                  << " | sans por defecto: " << juce::Font::getDefaultSansSerifFontName()
                  << " | mono por defecto: " << juce::Font::getDefaultMonospacedFontName()
                  << " | embebidas: " << FontRegistry::instance().embedded() << std::endl;
        juce::Image image(juce::Image::RGB, 760, 330, true);
        {
            juce::Graphics g(image);
            g.fillAll(juce::Colour(0xFF1C2026));
            g.setColour(juce::Colours::white);
            int y = 6;
            const auto line = [&](const juce::Font& font, const char* label)
            {
                g.setFont(font);
                g.drawText(juce::String(label) +
                               juce::String::fromUTF8(":  P\xc3\x81NICO  SHOW  Guardar sesi\xc3\xb3n  \xc3\x93RGANO"),
                           8, y, 740, 30, juce::Justification::centredLeft);
                y += 32;
            };
            auto& fonts = FontRegistry::instance();
            line(fonts.font(TypeRole::BodyStrong, Density::Normal, TextScale::Normal), "BodyStrong (registro)");
            line(fonts.font(TypeRole::Body, Density::Normal, TextScale::Normal), "Body (registro)");
            line(fonts.font(TypeRole::Title, Density::Normal, TextScale::Normal), "Title (registro)");
            line(Theme(ThemeMode::Dark).uiFont(Density::Normal, true), "Theme::uiFont negrita");
            line(Theme(ThemeMode::Dark).uiFont(Density::Normal, false), "Theme::uiFont");
            line(Theme(ThemeMode::Dark).monoFont(Density::Normal), "Theme::monoFont");
            line(Theme(ThemeMode::Dark).uiFont(Density::Normal, true).withHeight(20.0f),
                 "uiFont negrita .withHeight(20)");
            line(Theme(ThemeMode::Dark).uiFont(Density::Normal, true).withPointHeight(20.0f),
                 "uiFont negrita .withPointHeight(20)");
            line(Theme(ThemeMode::Dark).uiFont(Density::Normal, true).withHeight(20.0f).withTypefaceStyle("Bold"),
                 "withHeight + Bold");
        }
        {
            ConfirmButton panic(juce::String::fromUTF8("PÁNICO"), false), show("SHOW", true);
            panic.setLook(ConfirmButton::Look::Panic);
            for (auto* b : {&panic, &show})
            {
                b->setStyle(Theme(ThemeMode::Dark), Density::Normal);
                b->setDesignStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
                b->setSize(130, 44);
            }
            juce::Graphics g(image);
            g.drawImageAt(panic.createComponentSnapshot(panic.getLocalBounds(), true, 1.0f), 8, 270);
            g.drawImageAt(show.createComponentSnapshot(show.getLocalBounds(), true, 1.0f), 150, 270);
        }
        const juce::File f(juce::String::fromUTF8(argv[1]));
        f.getParentDirectory().createDirectory();
        f.deleteFile();
        if (auto stream = f.createOutputStream())
        {
            juce::PNGImageFormat png;
            png.writeImageToStream(image, *stream);
        }
        return 0;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const juce::String prefix = juce::String::fromUTF8(argv[2]);
    const bool touch = argc > 3 && std::string(argv[3]) == "touch";
    const auto density = touch ? Density::Touch : Density::Normal;
    const int w = argc > 4 ? std::atoi(argv[4]) : 1366;
    const int h = touch ? 900 : 768;

    for (const auto theme : kAllThemes)
    {
        const juce::String tag =
            juce::String(themeName(theme)).toLowerCase() + "-" + (touch ? "tactil" : "normal") + "-" + juce::String(w);
        const auto shot = [&](const char* screen, const auto& prepare)
        {
            Session s(density, theme, w, h);
            prepare(s);
            save(*s.shell, out.getChildFile("05-" + prefix + "-" + screen + "-" + tag + ".png"));
        };
        shot("canales", [](Session& s) { s.action("mode:channels"); });
        shot("mapping", [](Session& s) { s.action("mode:mapping"); });
        shot("cues", [](Session& s) { s.action("mode:cues"); });
        shot("dispositivo", [](Session& s) { s.action("view:io"); });
        shot("biblioteca", [](Session& s) { s.action("view:plugins"); });
        shot("cadena", [](Session& s) { s.action("view:chain"); });
        shot("ajustes",
             [](Session& s)
             {
                 s.shell->openSettings(SettingsSection::Appearance);
                 s.tick();
             });
        shot("paleta",
             [](Session& s)
             {
                 s.shell->openPalette();
                 s.tick();
             });
    }
    return 0;
}
