// WS-209 (a): capturas SIN ventana del botón de acceso rápido a la pantalla de plugin en la cabecera de la tira del
// Rack (Clásico oscuro, 1366 x 768, Normal y Táctil) y guion de uso con la fuente simulada (MockEngine): tocar un
// plugin en la Cadena, volver al Rack y pulsar el botón; canal vacío; SHOW. La vista se pinta en una imagen: no se crea
// ninguna ventana de escritorio, no se abre ningún dispositivo y no se simula ninguna entrada. Uso:
// backlinedsp-ws209a-capture <directorio-de-salida>. No es un test: se lanza a mano.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChannelColumn.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <iostream>
#include <memory>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace chain_test;

namespace
{
void save(juce::Component& c, const juce::Rectangle<int>& area, const juce::File& file, float scale = 1.0f)
{
    const auto image = c.createComponentSnapshot(area, true, scale);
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
    voz.chain = {PluginId{1}, PluginId{2}, PluginId{3}};
    auto bajo = makeChannel(2, "Bajo con un nombre de canal muy largo", 2, 2);
    bajo.chain = {PluginId{4}, PluginId{5}};
    auto vacio = makeChannel(3, "Vacio", 3, 3);
    auto multi = makeChannel(4, "Multi (ramas)", 4, 4);
    for (std::uint32_t n = 6; n < 8; ++n)
    {
        multi.chain.push_back(PluginId{n});
        multi.routing.push_back(link(epIn(), epPlugin(n)));
        multi.routing.push_back(link(epPlugin(n), epPre()));
    }
    s.channels = {voz, bajo, vacio, multi};
    s.plugins = {makePlugin(1, "EQ voz"),  makePlugin(2, "Comp voz"),  makePlugin(3, "Gate"),
                 makePlugin(4, "EQ bajo"), makePlugin(5, "Comp bajo"), makePlugin(6, "Rama A"),
                 makePlugin(7, "Rama B")};
    s.nextId.ch = 5;
    s.nextId.pl = 8;
    return s;
}

struct Rig
{
    explicit Rig(Density d)
    {
        engine = std::make_unique<MockEngine>(session(), EditionLimits::unlimited());
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        options.theme = ThemeMode::Dark; // Clásico oscuro
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->onPluginScreenCreated = [](PluginScreen& s)
        {
            s.setForegroundRequests(false);
            s.setDisplayOverride(0);
            s.setAutoOpenAllowed(false);
        };
        rack->setSize(1366, 768);
        rack->setVisible(true); // sin ventana: sólo la marca
    }
    ChannelColumn* column(std::uint32_t channel)
    {
        const auto& chs = engine->state().channels;
        for (int i = 0; i < static_cast<int>(chs.size()); ++i)
            if (chs[static_cast<std::size_t>(i)].id == ch(channel))
                return rack->column(i);
        return nullptr;
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

int failures = 0;
void expect(bool ok, const std::string& what)
{
    std::cout << (ok ? "  [ok] " : "  [FALLO] ") << what << "\n";
    if (!ok)
        ++failures;
}

/// Cabeceras de todas las tiras, a 2x, para ver el botón y cómo se recorta el título.
void saveHeaders(Rig& rig, const juce::File& file)
{
    auto* first = rig.column(1);
    const int h = first->metrics().channelBar + first->metrics().ctl + first->metrics().stripPad;
    juce::Rectangle<int> area;
    for (int i = 0; i < rig.rack->columnCount(); ++i)
    {
        auto* c = rig.rack->column(i);
        area = area.getUnion(rig.rack->getLocalArea(c, juce::Rectangle<int>(0, 0, c->getWidth(), h)));
    }
    save(*rig.rack, area, file, 2.0f);
}

std::string name(PluginId id)
{
    return id.isValid() ? "pl" + std::to_string(id.value) : "ninguno";
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws209a-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();

    for (const auto density : {Density::Normal, Density::Touch})
    {
        const std::string tag = density == Density::Touch ? "tactil" : "normal";
        std::cout << "== " << tag << " 1366x768\n";
        const auto file = [&](const char* n) { return out.getChildFile(juce::String(n) + "-" + tag + "-1366.png"); };

        {
            Rig rig(density);
            auto* voz = rig.column(1);
            std::cout << "ctl=" << voz->metrics().ctl << " px; ancho de tira " << voz->getWidth() << " px; botón "
                      << voz->nameButton().getWidth() << "x" << voz->nameButton().getHeight() << "; título 'Voz' "
                      << voz->titleBounds().getWidth() << " px; título largo "
                      << rig.column(2)->titleBounds().getWidth() << " px; con ramas (grafo "
                      << (rig.column(4)->graphIcon().isVisible() ? "visible" : "oculto") << ") "
                      << rig.column(4)->titleBounds().getWidth() << " px\n";
            save(*rig.rack, rig.rack->getLocalBounds(), file("01-rack-boton"));
            saveHeaders(rig, file("02-cabeceras-x2"));
        }
        {
            // SHOW: el botón sigue vivo
            Rig rig(density);
            rig.engine->setShowMode(true);
            save(*rig.rack, rig.rack->getLocalBounds(), file("03-show"));
            saveHeaders(rig, file("04-cabeceras-show-x2"));
        }
        {
            // La pantalla abierta desde el botón (en el último plugin tocado)
            Rig rig(density);
            rig.rack->showPluginScreen(true, pl(3));
            rig.rack->closeLayer();
            rig.column(1)->nameButton().onClick();
            expect(rig.rack->pluginScreenVisible() && rig.rack->pluginScreen()->plugin() == pl(3),
                   "la pantalla de plugin abierta desde el botón muestra pl3");
            save(*rig.rack, rig.rack->getLocalBounds(), file("05-pantalla-desde-boton"));
        }
    }

    // ---- Guion de uso (08-funcionamiento) -------------------------------------------------------------------------
    std::cout << "\n== Guion de uso con la fuente simulada (Normal, 1366x768)\n";
    {
        Rig rig(Density::Normal);
        std::cout << "1. Rack con la sesión de prueba; canal 1 'Voz' con pl1, pl2, pl3; canal 3 vacío\n";
        std::cout << "2. Pulsar el botón del canal 1 sin haber tocado nada:\n";
        rig.column(1)->nameButton().onClick();
        expect(rig.rack->pluginScreenVisible() && rig.rack->pluginScreen()->plugin() == pl(1),
               "abre pl1 (el primero); pantalla visible: " + name(rig.rack->pluginScreen()->plugin()));
        rig.rack->closeLayer();
        expect(!rig.rack->pluginScreenVisible() && rig.rack->rackVisible(), "Atrás vuelve al Rack");

        std::cout << "3. Ir a la Cadena del canal 1, seleccionar 'Gate' (pl3) y volver al Rack:\n";
        rig.rack->showMode(Mode::Chain);
        rig.rack->chainView()->setChannel(ch(1));
        rig.rack->chainView()->selectNode(plNode(3));
        rig.rack->showMode(Mode::Rack);
        std::cout << "   último tocado del canal 1: "
                  << (rig.rack->lastTouched().lastFor(ch(1)) ? name(*rig.rack->lastTouched().lastFor(ch(1)))
                                                             : "ninguno")
                  << "\n";
        std::cout << "4. Pulsar el botón del canal 1:\n";
        rig.column(1)->nameButton().onClick();
        expect(rig.rack->pluginScreenVisible() && rig.rack->pluginScreen()->plugin() == pl(3),
               "abre pl3 (el último tocado); nav origen Rack: " +
                   std::string(rig.rack->currentMode() == Mode::Rack ? "sí" : "no"));
        std::cout << "5. En la pantalla pasar con ◀ a pl2, Atrás y pulsar el botón otra vez:\n";
        rig.rack->pluginScreen()->goPrevious();
        rig.rack->closeLayer();
        rig.column(1)->nameButton().onClick();
        expect(rig.rack->pluginScreen()->plugin() == pl(2), "abre pl2");
        rig.rack->closeLayer();

        std::cout
            << "6. Canal vacío (3): el botón abre la biblioteca; Elegir entra en la pantalla del plugin añadido:\n";
        rig.column(3)->nameButton().onClick();
        expect(rig.rack->pluginsVisible() && rig.rack->pluginsView()->pickTarget().has_value() &&
                   rig.rack->pluginsView()->pickTarget()->channel == ch(3),
               "biblioteca abierta para el canal 3 (toque 1)");
        rig.rack->pluginsView()->selectRow(0);
        rig.rack->pluginsView()->chooseSelected();
        const auto& added = rig.engine->state().channels[2].slots;
        expect(added.size() == 1 && rig.rack->pluginScreenVisible() &&
                   rig.rack->pluginScreen()->plugin() == added[0].id,
               "el plugin añadido se muestra en su pantalla (toque 2)");
        rig.rack->closeLayer();

        std::cout << "7. Con SHOW: canal con plugins abre la pantalla; canal vacío sólo explica el bloqueo:\n";
        rig.engine->setShowMode(true);
        rig.column(1)->nameButton().onClick();
        expect(rig.rack->pluginScreenVisible(), "con SHOW el botón abre la pantalla del canal 1");
        rig.rack->closeLayer();
    }
    {
        Rig show(Density::Normal);
        show.engine->setShowMode(true);
        show.column(3)->nameButton().onClick();
        expect(!show.rack->pluginsVisible() && !show.rack->pluginScreenVisible() &&
                   show.engine->state().channels[2].slots.empty(),
               "con SHOW el canal vacío no abre biblioteca ni pantalla y no cambia nada (sólo explica el bloqueo)");
    }
    const int desktopAfter = juce::Desktop::getInstance().getNumComponents();
    std::cout << "ventanas de escritorio antes/despues: " << desktopBefore << "/" << desktopAfter << "\n";
    if (failures != 0)
        std::cout << "FALLOS: " << failures << "\n";
    return (desktopAfter == desktopBefore && failures == 0) ? 0 : 4;
}
