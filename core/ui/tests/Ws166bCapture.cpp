// WS-166 (b): capturas SIN ventana de los avisos y de la toma del envío: el aviso al quitar un grupo (quién sale por él
// y a dónde pasará), el aviso previo de latencia de «Va a», el menú «Toma» abierto desde el «⋯» de la fila de envío, la
// fila con su toma rotulada (y el cable del lienzo saliendo de ella) y la toma con SHOW (atenuada con su motivo).
// Clásico oscuro, 1366x768, Normal y Táctil. La vista se pinta en una imagen: no se crea ninguna ventana de escritorio,
// no se abre ningún dispositivo y no se simula ninguna entrada. Uso: backlinedsp-ws166b-capture <directorio-de-salida>.
// No es un test: se lanza a mano.

#include "CaptureSamples.h" // WS-328
#include "CaptureSession.h" // WS-333
#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/ChannelsView.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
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

/// 1 Voz (EQ de 1,3 ms), 2 Bombo, 3 Caja, 4 Reverb (bus de efecto), 5 Bateria (grupo, con un compresor de 2,7 ms), 6
/// Sala (grupo).
SessionModel drumSession()
{
    SessionModel s;
    s.name = backlinedsp::ui::capture_lang::sample("Directo", "Live"); // WS-328
    s.audio.sampleRate = 48000.0;
    auto voz = makeChannel(1, "Voz", 1, 0);
    voz.out = {1, 2};
    voz.chain = {PluginId{3}};
    auto bombo = makeChannel(2, "Bombo", 2, 0);
    bombo.out = {1, 2};
    auto caja = makeChannel(3, "Caja", 2, 0);
    caja.out = {1, 2};
    auto reverb = makeChannel(4, "Reverb", 0, 0);
    reverb.kind = ChannelKind::Bus;
    reverb.out = {1, 2};
    auto bateria = makeChannel(5,
                               "Bater\xC3\xAD"
                               "a",
                               0, 0);
    bateria.kind = ChannelKind::Bus;
    bateria.busRole = BusRole::Group;
    bateria.out = {1, 2};
    bateria.chain = {PluginId{4}};
    auto sala = makeChannel(6, "Sala", 0, 0);
    sala.kind = ChannelKind::Bus;
    sala.busRole = BusRole::Group;
    sala.out = {1, 2};
    s.channels = {voz, bombo, caja, reverb, bateria, sala};
    s.plugins = {makePlugin(3, "EQ voz"), makePlugin(4, "Comp bater\xC3\xAD"
                                                        "a")};
    s.nextId.ch = 7;
    s.nextId.pl = 5;
    return s;
}

struct Rig
{
    explicit Rig(Density d, bool longName = false)
    {
        auto session = drumSession();
        if (longName) // QA N8: un plugin de nombre muy largo en el rótulo «Toma: …»
            for (auto& p : session.plugins)
                if (p.id == PluginId{3})
                    p.label = p.ref.name = "EQ param\xC3\xA9trico lineal de fase con un nombre larg\xC3\xAD"
                                           "simo";
        engine = backlinedsp::ui::capture_lang::makeMockEngine(std::move(session), EditionLimits::unlimited());
        engine->simulateDevicePorts(2, 2);
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        options.theme = ThemeMode::Dark; // Clásico oscuro
        rack = std::make_unique<RackView>(*engine, options);
        rack->setSize(1366, 768);
        rack->setVisible(true); // sin ventana: sólo la marca
    }
    void toGroup(std::uint32_t channel, std::uint32_t group)
    {
        const auto entries = goesToEntries(engine->state(), ch(channel), false);
        for (const auto& e : entries)
            if (e.kind == RouteEntry::Kind::Group && e.group == ch(group))
                (void)applyGoesTo(*engine, ch(channel), e);
    }
    ChannelColumn* column(std::uint32_t channel) const
    {
        for (int i = 0; i < static_cast<int>(engine->state().channels.size()); ++i)
            if (engine->state().channels[static_cast<std::size_t>(i)].id == ch(channel))
                return rack->column(i);
        return nullptr;
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws166b-capture <directorio>\n";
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
            // 01: quitar el grupo «Batería» con Bombo y Caja dentro: el aviso dice quién sale por él y a dónde pasará
            Rig rig(density);
            rig.toGroup(2, 5);
            rig.toGroup(3, 5);
            rig.rack->openChannelMenu(ch(5));
            if (!rig.rack->chooseChannelMenuEntry("remove-channel") || !rig.rack->channelMenuOpen())
                ++failures;
            save(*rig.rack, file("01-aviso-al-quitar-un-grupo"));
            std::cout << "  aviso: \"" << rig.rack->channelMenuPanel()->message().toStdString() << "\"\n";
            // 02: tras confirmar, Bombo y Caja salen por la salida física del grupo (el pie dice «→ Sal 1-2»)
            if (!rig.rack->chooseChannelMenuEntry("remove-confirm"))
                ++failures;
            save(*rig.rack, file("02-canales-por-la-salida-fisica"));
        }
        {
            // 03: el aviso previo de latencia de «Va a»: «Voz» detrás de la Batería sube la salida 1-2 de 2,7 a 4,0 ms
            Rig rig(density);
            rig.rack->showMode(Mode::Chain);
            auto* chain = rig.rack->chainView();
            if (chain == nullptr)
            {
                ++failures;
                continue;
            }
            chain->setChannel(ch(1));
            chain->column().routeCell().onClick();
            if (!chain->chooseEntry("group:5") || !chain->routeLatencyWarningOpen())
                ++failures;
            save(*rig.rack, file("03-aviso-de-latencia-de-va-a"));
            std::cout << "  aviso: \"" << chain->choicePanel().message().toStdString() << "\"\n";
        }
        {
            Rig rig(density);
            (void)rig.engine->addSend(ch(1), SendTarget::toBus(ch(4)), false, -6.0f, false);
            rig.rack->showMode(Mode::Chain);
            auto* chain = rig.rack->chainView();
            if (chain == nullptr)
            {
                ++failures;
                continue;
            }
            chain->setChannel(ch(1));
            chain->refresh();
            auto* row = chain->column().rowFor(ch(4));
            if (row == nullptr)
            {
                ++failures;
                continue;
            }
            // 04: la fila de envío con su toma («Toma: Final del canal») y el «⋯»
            save(*rig.rack, file("04-fila-de-envio-con-su-toma"));
            // 05: el menú «Toma» abierto desde el «⋯»
            row->more.onClick();
            if (!chain->overlayOpen())
                ++failures;
            save(*rig.rack, file("05-menu-toma-abierto"));
            // 06: «Después de «EQ voz»»: la fila lo dice y el cable del lienzo sale del plugin
            if (!chain->chooseEntry("tap:pl:3"))
                ++failures;
            chain->refresh();
            save(*rig.rack, file("06-toma-despues-de-eq-voz"));
            std::cout << "  fila: \"" << chain->column().rowFor(ch(4))->data().tapText << "\"\n";
            // 07: «Entrada (seca)»
            chain->column().rowFor(ch(4))->more.onClick();
            if (!chain->chooseEntry("tap:in"))
                ++failures;
            chain->refresh();
            save(*rig.rack, file("07-toma-entrada-seca"));
            std::cout << "  fila: \"" << chain->column().rowFor(ch(4))->data().tapText << "\"\n";
            // 08/09: SHOW: la fila sigue diciendo de dónde sale y el menú sale atenuado con el motivo
            rig.engine->setShowMode(true);
            chain->refresh();
            save(*rig.rack, file("08-show-la-toma-se-lee"));
            chain->column().rowFor(ch(4))->more.onClick();
            if (!chain->overlayOpen())
                ++failures;
            save(*rig.rack, file("09-show-menu-toma-atenuado"));
        }
        {
            // 10: «Recibe de» de «Reverb» con la toma de cada envío
            Rig rig(density);
            (void)rig.engine->addSend(ch(1), SendTarget::toBus(ch(4)), false, -6.0f, false);
            rig.rack->showMode(Mode::Chain);
            auto* chain = rig.rack->chainView();
            if (chain == nullptr)
            {
                ++failures;
                continue;
            }
            chain->setChannel(ch(4));
            chain->openReceives();
            save(*rig.rack, file("10-recibe-de-con-la-toma"));
        }
        {
            // 11: QA N7/N8: dos envíos desde el mismo nodo (una marca con los dos destinos) y un plugin de nombre muy
            // largo en el rótulo «Toma: …» de la fila
            Rig rig(density, true);
            (void)rig.engine->addSend(ch(1), SendTarget::toBus(ch(4)), false, -6.0f, false);
            (void)rig.engine->addSend(ch(1), SendTarget::toBus(ch(5)), false, -9.0f, false);
            SendTap after;
            after.kind = SendTap::Kind::Plugin;
            after.plugin = PluginId{3};
            const auto sends = rig.engine->state().channels[0].sends; // copia: cada orden rehace el estado
            for (const auto& s : sends)
                (void)rig.engine->setSendTap(ch(1), s.id, after);
            rig.rack->showMode(Mode::Chain);
            auto* chain = rig.rack->chainView();
            if (chain == nullptr)
            {
                ++failures;
                continue;
            }
            chain->setChannel(ch(1));
            chain->refresh();
            save(*rig.rack, file("11-dos-envios-del-mismo-nodo-y-nombre-largo"));
        }
    }

    const int desktopAfter = juce::Desktop::getInstance().getNumComponents();
    std::cout << "ventanas de escritorio antes/despues: " << desktopBefore << "/" << desktopAfter << "\n";
    if (failures != 0)
        std::cout << "FALLOS: " << failures << "\n";
    return (desktopAfter == desktopBefore && failures == 0) ? 0 : 4;
}
