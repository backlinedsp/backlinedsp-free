// WS-166 (a): capturas SIN ventana de «Va a» con grupos: el pie de la tira del Rack («→ 5 Baterí" "a»), «Va a» abierto
// con las salidas físicas, los grupos y «+ Nuevo grupo…» (con y sin SHOW), el panel del nombre, la columna de la Cadena
// con «Hasta la PA» sumando el grupo, «Va a» de la Cadena, «Recibe de» de un grupo con «Salen por aquí» y el selector
// de Salida de Canales (con el menú dibujado y las filas «Grupo» / «Bus de efecto»). Clásico oscuro, 1366x768, Normal y
// Táctil. La vista se pinta en una imagen: no se crea ninguna ventana de escritorio, no se abre ningún dispositivo y no
// se simula ninguna entrada. Uso: backlinedsp-ws166a-capture <directorio-de-salida>. No es un test: se lanza a mano.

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

/// 1 Voz, 2 Bombo, 3 Caja, 4 Reverb (bus de efecto), 5 Baterí" "a y 6 Sala (grupos); la Voz lleva un EQ (1,3 ms) y la
/// Baterí" "a un compresor (2,7 ms), para que «Hasta la PA» tenga algo que sumar.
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
    bombo.chain = {PluginId{3 + 5}};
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
    s.plugins = {makePlugin(3, "EQ voz"),
                 makePlugin(4, "Comp bater\xC3\xAD"
                               "a"),
                 makePlugin(8, "Comp bombo")};
    s.nextId.ch = 7;
    s.nextId.pl = 9;
    return s;
}

struct Rig
{
    explicit Rig(Density d)
    {
        engine = backlinedsp::ui::capture_lang::makeMockEngine(drumSession(), EditionLimits::unlimited());
        engine->simulateDevicePorts(2, 2);
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        options.theme = ThemeMode::Dark; // Clásico oscuro
        rack = std::make_unique<RackView>(*engine, options);
        rack->setSize(1366, 768);
        rack->setVisible(true); // sin ventana: sólo la marca
    }
    ChannelColumn* column(std::uint32_t channel) const
    {
        for (int i = 0; i < static_cast<int>(engine->state().channels.size()); ++i)
            if (engine->state().channels[static_cast<std::size_t>(i)].id == ch(channel))
                return rack->column(i);
        return nullptr;
    }
    void toGroup(std::uint32_t channel, std::uint32_t group)
    {
        const auto entries = goesToEntries(engine->state(), ch(channel), false);
        for (const auto& e : entries)
            if (e.kind == RouteEntry::Kind::Group && e.group == ch(group))
                (void)applyGoesTo(*engine, ch(channel), e);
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
        std::cerr << "uso: backlinedsp-ws166a-capture <directorio>\n";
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
            Rig rig(density);
            // 01: el Rack antes: cada tira sale por «Sal 1-2»
            save(*rig.rack, file("01-rack-antes"));
            // 02: «Va a» de «Bombo» con las salidas físicas, los grupos y «+ Nuevo grupo…» (toque 1)
            rig.column(2)->routeRow().onClick();
            if (!rig.rack->routeMenuOpen())
                ++failures;
            save(*rig.rack, file("02-va-a-con-grupos"));
            // 03: «+ Nuevo grupo…» (toque 2): el panel propone «Grupo 3»
            if (!rig.rack->chooseRouteMenuEntry("group:new"))
                ++failures;
            if (rig.rack->templateEntryPanel() == nullptr || !rig.rack->templateEntryPanel()->isOpen())
                ++failures;
            else
                rig.rack->templateEntryPanel()->setName(juce::String::fromUTF8(
                    backlinedsp::ui::capture_lang::sampleName("Percusi\xC3\xB3n").c_str())) /* WS-333 */;
            save(*rig.rack, file("03-nuevo-grupo-nombre"));
            // 04: «Crear»: «Bombo» sale por el grupo nuevo (el pie dice «→ 7 Percusión»)
            if (rig.rack->templateEntryPanel() == nullptr || !rig.rack->templateEntryPanel()->submit())
                ++failures;
            save(*rig.rack, file("04-pie-del-rack-con-grupo-nuevo"));
        }
        {
            Rig rig(density);
            // 05: Bombo y Caja a «Baterí" "a»: el pie de las dos tiras dice «→ 5 Baterí" "a»
            rig.toGroup(2, 5);
            rig.toGroup(3, 5);
            save(*rig.rack, file("05-bombo-y-caja-en-bateria"));
            // 06: «Va a» de Caja con «→ 5 Baterí" "a» como vigente
            rig.column(3)->routeRow().onClick();
            save(*rig.rack, file("06-va-a-con-el-grupo-vigente"));
            rig.rack->closeRouteMenu();
            // 07/08: SHOW: la ruta se lee y la lista sale atenuada con el motivo
            rig.engine->setShowMode(true);
            save(*rig.rack, file("07-show-la-ruta-se-lee"));
            rig.column(2)->routeRow().onClick();
            if (!rig.rack->routeMenuOpen())
                ++failures;
            save(*rig.rack, file("08-show-va-a-atenuado"));
            rig.rack->closeRouteMenu();
        }
        {
            Rig rig(density);
            rig.toGroup(1, 5); // «Voz» por «Baterí" "a»: 1,3 ms de la Voz + 2,7 ms de la Baterí" "a
            rig.rack->showMode(Mode::Chain);
            auto* chain = rig.rack->chainView();
            if (chain == nullptr)
            {
                ++failures;
                continue;
            }
            chain->setChannel(ch(1));
            // 09: la columna de la Cadena: «Va a: 5 Baterí" "a» y «Hasta la PA» sumando el grupo
            save(*rig.rack, file("09-cadena-columna-con-grupo"));
            std::cout << "  columna: \"" << chain->column().data().route.toStdString() << "\" | \""
                      << chain->column().data().pa.toStdString() << "\" | \""
                      << chain->column().data().paDetail.toStdString() << "\"\n";
            // 10: «Va a» de la Cadena
            chain->column().routeCell().onClick();
            if (!chain->overlayOpen())
                ++failures;
            save(*rig.rack, file("10-cadena-va-a-con-grupos"));
            chain->closeOverlay();
            // 11: «Recibe de» de la Baterí" "a con «Salen por aquí»
            rig.toGroup(2, 5);
            chain->setChannel(ch(5));
            chain->openReceives();
            save(*rig.rack, file("11-cadena-recibe-de-un-grupo"));
            chain->closeReceives();
            // 12: SHOW en la Cadena: «Va a» atenuado
            chain->setChannel(ch(2));
            rig.engine->setShowMode(true);
            chain->refresh();
            chain->column().routeCell().onClick();
            save(*rig.rack, file("12-cadena-show-va-a-atenuado"));
            chain->closeOverlay();
        }
        {
            Rig rig(density);
            rig.toGroup(2, 5);
            rig.rack->showMode(Mode::Channels);
            auto* channels = rig.rack->channelsView();
            if (channels == nullptr)
            {
                ++failures;
                continue;
            }
            channels->selectChannel(ch(2));
            // 13: Canales: la ficha de «Bombo» con «Salida: → 5 Baterí" "a» y las filas «Grupo» / «Bus de efecto»
            save(*rig.rack, file("13-canales-salida-con-grupo"));
            // 14: el menú del selector de Salida (dibujado, sin abrir ningún menú del sistema)
            if (auto preview = channels->patchMenuPreview(false, 560))
            {
                preview->setLookAndFeel(&channels->getLookAndFeel());
                saveImage(preview->createComponentSnapshot(preview->getLocalBounds(), true, 1.0f),
                          file("14-canales-menu-de-salida"));
            }
            else
                ++failures;
            // 15: SHOW en Canales
            rig.engine->setShowMode(true);
            channels->refresh();
            save(*rig.rack, file("15-canales-show"));
        }
    }

    const int desktopAfter = juce::Desktop::getInstance().getNumComponents();
    std::cout << "ventanas de escritorio antes/despues: " << desktopBefore << "/" << desktopAfter << "\n";
    if (failures != 0)
        std::cout << "FALLOS: " << failures << "\n";
    return (desktopAfter == desktopBefore && failures == 0) ? 0 : 4;
}
