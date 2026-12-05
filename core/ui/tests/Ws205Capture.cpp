// WS-205: capturas SIN ventana del pie de la tira del Rack: la ruta («→ Sal 1-2», «→ Sal 3 · no disponible», «Sin
// salida») y los envíos («↗ Reverb −12 · Delay −∞»), «Va a» abierto (con y sin SHOW), «Sal 2» elegido y la consola de
// doce canales (varias filas: sólo la ruta). La vista se pinta en una imagen: no se crea ninguna ventana de escritorio,
// no se abre ningún dispositivo y no se simula ninguna entrada. Escribe además, por la salida estándar, la geometría
// que se ve (anchos de celda frente a lo que pide el texto). Uso: backlinedsp-ws205-capture <directorio-de-salida>. No
// es un test: se lanza a mano.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChannelColumn.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <iostream>
#include <memory>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace chain_test;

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

/// Cinco tiras: 1 «Voz» sale por la 3 (el dispositivo tiene 2 salidas), 2 «Bajo DI» sale por 1-2 con dos envíos, 3
/// «Muchos» lleva ocho plugins, 4 «Reverb» y 5 «Delay» son buses.
SessionModel routeSession()
{
    SessionModel s;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    auto voz = makeChannel(1, "Voz", 1, 0);
    voz.out = {3};
    voz.chain = {PluginId{1}};
    auto bajo = makeChannel(2, "Bajo DI", 2, 0);
    bajo.out = {1, 2};
    bajo.chain = {PluginId{2}, PluginId{3}};
    auto muchos = makeChannel(3, "Muchos", 3, 0);
    muchos.out = {1, 2};
    for (std::uint32_t p = 10; p < 18; ++p)
        muchos.chain.push_back(PluginId{p});
    auto reverb = makeChannel(4, "Reverb", 0, 0);
    reverb.kind = ChannelKind::Bus;
    reverb.out = {1, 2};
    auto delay = makeChannel(5, "Delay", 0, 0);
    delay.kind = ChannelKind::Bus;
    delay.out = {1, 2};
    s.channels = {voz, bajo, muchos, reverb, delay};
    s.plugins = {makePlugin(1, "EQ voz"), makePlugin(2, "Comp bajo"), makePlugin(3, "EQ bajo")};
    for (std::uint32_t p = 10; p < 18; ++p)
        s.plugins.push_back(makePlugin(p, ("Plugin " + std::to_string(p)).c_str()));
    s.nextId.ch = 6;
    s.nextId.pl = 18;
    return s;
}

/// Doce canales de directo y un bus: el Rack parte en varias filas y baja el alto de cada una.
SessionModel crowdedSession()
{
    SessionModel s;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    std::uint32_t id = 1;
    for (const char* name : {"Voz", "Bajo DI", "Bombo", "Caja", "Tom 1", "Tom 2", "A\xC3\xA9reo L", "A\xC3\xA9reo R",
                             "Guitarra", "Teclas", "Coros R", "Coros L"})
    {
        auto c = makeChannel(id, name, static_cast<int>(id), 0);
        c.out = {1, 2};
        s.channels.push_back(c);
        ++id;
    }
    s.channels[1].chain = {PluginId{3}, PluginId{4}};
    auto bus = makeChannel(13, "Bus FX", 0, 0);
    bus.kind = ChannelKind::Bus;
    bus.out = {1, 2};
    s.channels.push_back(bus);
    s.plugins = {makePlugin(3, "Comp bajo"), makePlugin(4, "EQ bajo")};
    s.nextId.ch = 14;
    s.nextId.pl = 5;
    return s;
}

struct Rig
{
    Rig(SessionModel session, Density d, bool sends)
    {
        engine = std::make_unique<MockEngine>(std::move(session), EditionLimits::unlimited());
        engine->simulateDevicePorts(2, 2);
        if (sends)
        {
            engine->addSend(ch(2), SendTarget::toBus(ch(4)), false, -12.0f, false);
            engine->addSend(ch(2), SendTarget::toBus(ch(5)), false, kMinDb, false);
        }
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        options.theme = ThemeMode::Dark; // Clásico oscuro
        rack = std::make_unique<RackView>(*engine, options);
        rack->setSize(d == Density::Touch ? 1280 : 1366, d == Density::Touch ? 800 : 768);
        rack->setVisible(true); // sin ventana: sólo la marca
    }
    ChannelColumn* column(int index) const
    {
        return rack->column(index);
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

void describe(Rig& rig, const char* title, int count)
{
    std::cout << title << ": filas " << rig.rack->grid().rows << ", ancho de tira " << rig.rack->grid().stripWidth
              << " px\n";
    for (int i = 0; i < count; ++i)
    {
        auto* c = rig.column(i);
        std::cout << "  tira " << (i + 1) << " (" << c->getWidth() << "x" << c->getHeight() << "): ruta \""
                  << c->routeRow().text().toStdString() << "\" " << c->routeRow().getWidth() << "x"
                  << c->routeRow().getHeight() << " pide " << c->routeRow().idealWidth()
                  << " px, cabe=" << (c->routeRow().contentFits() ? "si" : "NO");
        if (c->sendsRow().isVisible())
            std::cout << "; envios \"" << c->sendsRow().text().toStdString() << "\" " << c->sendsRow().getWidth() << "x"
                      << c->sendsRow().getHeight() << " pide " << c->sendsRow().idealWidth()
                      << " px, cabe=" << (c->sendsRow().contentFits() ? "si" : "NO");
        std::cout << "\n";
    }
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws205-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();
    int failures = 0;

    for (const auto density : {Density::Normal, Density::Touch})
    {
        const juce::String tag = density == Density::Touch ? "tactil" : "normal";
        const auto file = [&](const char* name) { return out.getChildFile(juce::String(name) + "-" + tag + ".png"); };
        std::cout << "== " << tag << "\n";
        {
            Rig rig(routeSession(), density, true);
            describe(rig, "pie de cinco tiras", 5);
            // 01: el Rack con el pie: ruta en cada tira, «no disponible» en la 1, dos envíos en la 2, «+N» en la 3
            save(*rig.rack, file("01-pie-ruta-y-envios"));

            // 02: «Va a» abierto desde la ruta de «Bajo DI» (toque 1)
            rig.column(1)->routeRow().onClick();
            if (!rig.rack->routeMenuOpen())
                ++failures;
            save(*rig.rack, file("02-va-a-abierto"));

            // 03: «Sal 2» elegido (toque 2): la tira ya lo dice
            if (!rig.rack->chooseRouteMenuEntry("route:2"))
                ++failures;
            describe(rig, "tras elegir Sal 2", 5);
            save(*rig.rack, file("03-sal-2-elegido"));

            // 04: «Va a» del canal con la salida que no existe
            rig.column(0)->routeRow().onClick();
            save(*rig.rack, file("04-va-a-sal-3-no-disponible"));
            rig.rack->closeRouteMenu();

            // 05/06: SHOW: la ruta se lee y la lista sale atenuada con el motivo
            rig.engine->setShowMode(true);
            save(*rig.rack, file("05-show-la-ruta-se-lee"));
            rig.column(1)->routeRow().onClick();
            if (!rig.rack->routeMenuOpen())
                ++failures;
            save(*rig.rack, file("06-show-va-a-atenuado"));
            rig.rack->closeRouteMenu();
        }
        {
            // 07: la consola de doce canales: varias filas, sólo la ruta
            Rig rig(crowdedSession(), density, false);
            rig.engine->addSend(ch(2), SendTarget::toBus(ch(13)), false, -6.0f, false);
            describe(rig, "doce canales y un bus", 13);
            save(*rig.rack, file("07-consola-doce-canales"));
        }
    }

    const int desktopAfter = juce::Desktop::getInstance().getNumComponents();
    std::cout << "ventanas de escritorio antes/despues: " << desktopBefore << "/" << desktopAfter << "\n";
    if (failures != 0)
        std::cout << "FALLOS: " << failures << "\n";
    return (desktopAfter == desktopBefore && failures == 0) ? 0 : 4;
}
