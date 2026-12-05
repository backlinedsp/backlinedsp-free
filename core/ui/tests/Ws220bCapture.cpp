// WS-220 (b): capturas SIN ventana de las tres tarjetas del plugin 1 («EQ voz») mientras se escucha sin el plugin
// (`listenBypass` publicado, bypass guardado apagado): la tarjeta del Rack, el nodo de la Cadena y la tarjeta de la
// columna de la cadena de la pantalla de plugin, en reposo y escuchando, Normal y Táctil, Clásico oscuro, con la fuente
// simulada (MockEngine). Se pinta en una imagen: ninguna ventana de escritorio, ningún dispositivo, ninguna entrada
// simulada. Uso: backlinedsp-ws220b-capture <directorio-de-salida>. No es un test: se lanza a mano.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/CardLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/PanelSideLogic.h"

#include <iostream>
#include <memory>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace chain_test;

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

SessionModel session()
{
    SessionModel s;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    auto voz = makeChannel(1, "Voz", 1, 1);
    voz.chain = {PluginId{1}, PluginId{2}};
    auto bajo = makeChannel(2, "Bajo", 2, 2);
    bajo.chain = {PluginId{3}};
    s.channels = {voz, bajo};
    s.plugins = {makePlugin(1, "EQ voz"), makePlugin(2, "Comp voz"), makePlugin(3, "Comp bajo")};
    s.nextId.ch = 3;
    s.nextId.pl = 4;
    return s;
}

struct Rig
{
    Rig(Density d, int width, int height, bool published = true, const std::filesystem::path& prefs = {},
        int naturalW = 600, bool autoOpen = false)
    {
        engine = std::make_unique<MockEngine>(session(), EditionLimits::unlimited());
        engine->setStageGainsPublished(published);
        engine->setInputListenPublished(true);
        engine->setPluginListenPublished(true);
        for (std::uint32_t n = 1; n <= 3; ++n)
        {
            engine->setHasEditor(pl(n), true);
            engine->setEditorNaturalSize(pl(n), naturalW, 536);
        }
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        options.theme = ThemeMode::Dark; // Clásico oscuro
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        if (!prefs.empty())
            rack->setUiPrefsDirectory(prefs);
        rack->onPluginScreenCreated = [autoOpen](PluginScreen& s)
        {
            s.setForegroundRequests(false); // nunca pide el primer plano
            s.setDisplayOverride(0);
            s.setAutoOpenAllowed(autoOpen);
        };
        rack->floatingEditors().setAreasOverride({{0, 0, 1920, 1040}});
        rack->floatingEditors().setDisplayOverride(0);
        rack->setSize(width, height);
        rack->setVisible(true); // sin ventana: sólo la marca
    }
    ~Rig()
    {
        rack->floatingEditors().closeAll();
    }
    PluginScreen& open(std::uint32_t plugin)
    {
        rack->showPluginScreen(true, pl(plugin));
        return *rack->pluginScreen();
    }
    void feedMeters(PluginScreen& s)
    {
        for (const double t : {1.1, 1.4, 1.7})
        {
            engine->update(t);
            s.updateMeters();
        }
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

bool cardShown(Rig& r)
{
    return cardStateOf(r.engine->state().channels[0].slots[0], false) == CardState::Bypass;
}

bool nodeShown(Rig& r)
{
    for (const auto& n : r.engine->chainState(ch(1)).nodes)
        if (n.kind == ChainNodeKind::Plugin && n.plugin == pl(1))
            return n.shownBypass();
    return false;
}

bool buildSideCardsForCapture(Rig& r)
{
    return buildSideCards(r.engine->state(), pl(1), {})[0].shownBypass();
}

void save(Rig& rig, const juce::File& file)
{
    saveImage(rig.rack->createComponentSnapshot(rig.rack->getLocalBounds(), true, 1.0f), file);
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws220b-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();
    int failures = 0;
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const bool touch = density == Density::Touch;
        const int h = touch ? 900 : 768;
        const juce::String tag = touch ? "tactil-1366" : "normal-1366";
        // «escuchando-local»: la pulsación de ESTA pantalla (sólo se ve con la pantalla abierta: al cerrarla se
        // suelta); «otro-cliente»: lo mantiene otro cliente y se ven también el Rack y la Cadena.
        for (const char* state : {"reposo", "escuchando-local", "otro-cliente"})
        {
            const bool local = std::string(state) == "escuchando-local";
            const bool other = std::string(state) == "otro-cliente";
            const bool listening = local || other;
            Rig r(density, 1366, h);
            if (!local)
            {
                // 1. Rack: tarjeta del plugin en la tira del canal 1
                r.rack->showChain(false);
                if (other)
                    r.engine->setOtherClientListeningPlugin(pl(1), true);
                r.rack->setSize(1366, h);
                save(r, out.getChildFile("01-rack-" + juce::String(state) + "-" + tag + ".png"));
                // 2. Cadena: nodo del plugin
                r.rack->showChain(true, ch(1));
                save(r, out.getChildFile("02-cadena-" + juce::String(state) + "-" + tag + ".png"));
                r.rack->showChain(false);
            }
            // 3. Pantalla de plugin: botón de bypass, «Escuchar sin plugin», chip y tarjeta de la columna de la cadena
            auto& s = r.open(1);
            if (local)
            {
                if (!s.listenPress())
                {
                    std::cout << "  [FALLO] la pulsacion local no se acepto\n";
                    ++failures;
                }
            }
            s.refresh();
            const auto cards = buildSideCardsForCapture(r);
            std::cout << tag << " / " << state << ": tarjeta del Rack " << (cardShown(r) ? "BYP" : "ON") << ", nodo "
                      << (nodeShown(r) ? "BYP" : "ON") << ", columna " << (cards ? "BYP" : "ON")
                      << ", boton de bypass de la barra " << (s.bypassToggle().isToggled() ? "BYP" : "ON") << ", chip "
                      << (s.bypassChip().isVisible() ? s.bypassChip().text().toStdString() : "-")
                      << ", bypass guardado " << (r.engine->state().channels[0].slots[0].bypass ? "si" : "no") << "\n";
            if (cardShown(r) != listening || cards != listening || nodeShown(r) != listening ||
                s.bypassToggle().isToggled() != listening)
            {
                std::cout << "  [FALLO] las tarjetas y el boton de la barra deben pintar " << (listening ? "BYP" : "ON")
                          << "\n";
                ++failures;
            }
            save(r, out.getChildFile("03-pantalla-" + juce::String(state) + "-" + tag + ".png"));
            if (local)
                s.listenRelease();
        }
    }
    std::cout << "ventanas de escritorio antes/despues: " << desktopBefore << "/"
              << juce::Desktop::getInstance().getNumComponents() << "\n";
    return failures == 0 ? 0 : 1;
}
