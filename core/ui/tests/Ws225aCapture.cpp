// WS-225 (a): capturas SIN ventana de los bancos de seis faders del Rack (barra a la izquierda): banco numerado, banco
// de grupo, «Buses», «Todos» y el Rack sin barra (4 canales), en Normal y Táctil a 1366 y 1920 (Táctil 1366 x 900, como
// en las demás capturas), Clásico oscuro, con la fuente simulada (MockEngine). Imprime también las medidas reales
// (ancho de tira, botones M/S/B, barra, salida) para el Reporte. La vista se pinta en una imagen: no se crea ninguna
// ventana de escritorio, no se abre ningún dispositivo y no se simula ninguna entrada. Uso: backlinedsp-ws225a-capture
// <directorio-de-salida>. No es un test: se lanza a mano.

#include "ChainTestSupport.h"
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

constexpr std::uint32_t kGroup = 14;
constexpr std::uint32_t kFx = 15;

/// 13 entradas de un directo (con una o dos tarjetas cada una), el grupo «Baterí" "a» (ch14: Bombo, Caja, Toms y
/// Aéreos) y un bus de efecto «Reverb» (ch15); o sólo cuatro canales.
SessionModel session(bool many)
{
    static const char* names[] = {"Voz",
                                  "Coro",
                                  "Bombo",
                                  "Caja",
                                  "Toms",
                                  "Bajo",
                                  "Guitarra",
                                  "Teclas",
                                  "A\xC3\xA9reos",
                                  "Viol\xC3\xAD"
                                  "n",
                                  "Viento",
                                  "Pad",
                                  "Efectos"};
    SessionModel s;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    const int count = many ? 13 : 4;
    std::uint32_t pluginId = 1;
    for (int i = 1; i <= count; ++i)
    {
        auto c = makeChannel(static_cast<std::uint32_t>(i), names[i - 1], i, 1);
        const int plugins = i % 3 == 0 ? 0 : (i % 2 == 0 ? 1 : 2);
        for (int p = 0; p < plugins; ++p)
        {
            const auto id = pluginId++;
            s.plugins.push_back(makePlugin(id, p == 0 ? "EQ" : "Comp"));
            c.chain.push_back(PluginId{id});
        }
        if (many && (i == 3 || i == 4 || i == 5 || i == 9))
            c.outBus = ChannelId{kGroup};
        s.channels.push_back(c);
    }
    if (many)
    {
        auto group = makeChannel(kGroup,
                                 "Bater\xC3\xAD"
                                 "a",
                                 0, 1);
        group.kind = ChannelKind::Bus;
        group.busRole = BusRole::Group;
        s.plugins.push_back(makePlugin(pluginId, "Comp"));
        group.chain.push_back(PluginId{pluginId++});
        s.channels.push_back(group);
        auto fx = makeChannel(kFx, "Reverb", 0, 1);
        fx.kind = ChannelKind::Bus;
        s.plugins.push_back(makePlugin(pluginId, "Reverb"));
        fx.chain.push_back(PluginId{pluginId++});
        s.channels.push_back(fx);
    }
    s.nextId.ch = 16;
    s.nextId.pl = pluginId;
    return s;
}

struct Rig
{
    Rig(Density d, int width, int height, bool many)
    {
        engine = std::make_unique<MockEngine>(session(many), EditionLimits::unlimited());
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        options.theme = ThemeMode::Dark; // Clásico oscuro
        rack = std::make_unique<RackView>(*engine, options);
        rack->setSize(width, height);
        rack->setVisible(true); // sin ventana: sólo la marca
    }
    void feed()
    {
        for (const double t : {1.1, 1.4, 1.9})
        {
            engine->update(t);
            for (int i = 0; i < rack->columnCount(); ++i)
                rack->column(i)->setMeters(engine->meters(rack->column(i)->channelId()));
            rack->updateBankActivity();
        }
        engine->update(2.3);
        for (int i = 0; i < rack->columnCount(); ++i)
            rack->column(i)->setMeters(engine->meters(rack->column(i)->channelId()));
        rack->updateBankActivity();
    }
    void save(const juce::File& file)
    {
        saveImage(rack->createComponentSnapshot(rack->getLocalBounds(), true, 1.0f), file);
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

/// Medidas reales de lo que se ve (una línea por captura).
void report(Rig& r, const std::string& tag)
{
    std::cout << "[medidas] " << tag << ": ";
    ChannelColumn* shown = nullptr;
    int count = 0;
    for (int i = 0; i < r.rack->columnCount(); ++i)
        if (r.rack->column(i)->isVisible())
        {
            ++count;
            if (shown == nullptr)
                shown = r.rack->column(i);
        }
    std::cout << "barra " << (r.rack->bankBarShown() ? "si" : "no");
    if (r.rack->bankBarShown())
        std::cout << " (" << r.rack->bankBar().getWidth() << " x " << r.rack->bankBar().getHeight() << " px)";
    std::cout << ", tiras visibles " << count;
    if (shown != nullptr)
        std::cout << ", tira " << shown->getWidth() << " x " << shown->getHeight() << " px, M "
                  << shown->muteToggle().getWidth() << " x " << shown->muteToggle().getHeight() << " px, fader "
                  << shown->fader().getWidth() << " x " << shown->fader().getHeight() << " px";
    std::cout << ", salida " << r.rack->outputSection().getWidth() << " px, filas " << r.rack->grid().rows << "\n";
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws225a-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();
    int failures = 0;

    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto size : {std::pair<int, int>{1366, 768}, std::pair<int, int>{1920, 1080}})
        {
            const bool touch = density == Density::Touch;
            const int w = size.first;
            const int h = touch && w == 1366 ? 900 : size.second;
            const std::string tag = std::string(touch ? "tactil" : "normal") + "-" + std::to_string(w);
            std::cout << "== " << tag << "\n";
            {
                Rig r(density, w, h, true);
                r.feed();
                if (!r.rack->bankBarShown() || !r.rack->bankMode())
                {
                    std::cout << "  [FALLO] 13 canales y un grupo deben llevar barra\n";
                    ++failures;
                }
                r.rack->selectBank("num:1");
                r.feed();
                report(r, "01 banco numerado " + tag);
                r.save(out.getChildFile(juce::String("01-banco-numerado-") + tag + ".png"));
                r.rack->selectBank("num:2");
                r.feed();
                report(r, "02 segundo banco " + tag);
                r.save(out.getChildFile(juce::String("02-segundo-banco-") + tag + ".png"));
                r.rack->selectBank("grp:14:1");
                r.feed();
                report(r, "03 banco de grupo " + tag);
                r.save(out.getChildFile(juce::String("03-banco-grupo-") + tag + ".png"));
                r.rack->selectBank("buses:1");
                r.feed();
                report(r, "04 buses " + tag);
                r.save(out.getChildFile(juce::String("04-banco-buses-") + tag + ".png"));
                r.rack->selectBank("all");
                r.feed();
                report(r, "05 vista general " + tag);
                r.save(out.getChildFile(juce::String("05-vista-general-") + tag + ".png"));
            }
            {
                Rig r(density, w, h, false);
                r.feed();
                if (r.rack->bankBarShown())
                {
                    std::cout << "  [FALLO] 4 canales no deben llevar barra\n";
                    ++failures;
                }
                report(r, "06 sin barra " + tag);
                r.save(out.getChildFile(juce::String("06-sin-barra-4-canales-") + tag + ".png"));
            }
        }
    if (juce::Desktop::getInstance().getNumComponents() != desktopBefore)
    {
        std::cout << "[FALLO] se creo una ventana de escritorio\n";
        ++failures;
    }
    std::cout << (failures == 0 ? "sin fallos\n" : "HAY FALLOS\n");
    return failures == 0 ? 0 : 1;
}
