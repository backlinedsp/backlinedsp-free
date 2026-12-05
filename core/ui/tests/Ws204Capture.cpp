// WS-204: capturas SIN ventana de «Key desde…»: el compresor sin key, la lista abierta, el compresor con «KEY ← 3
// Bombo», el rótulo largo («12 Coros L»), SHOW (con y sin key) y el menú del slot del Rack (vista previa, no el menú
// emergente) con su lista. La vista se pinta en una imagen: no se crea ninguna ventana de escritorio, no se abre ningún
// dispositivo y no se simula ninguna entrada. Uso: backlinedsp-ws204-capture <directorio-de-salida>. No es un test: se
// lanza a mano.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"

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

/// Doce canales de directo y un bus; «Comp bajo» (pl3) y «EQ bajo» (pl4) en el canal 2.
SessionModel liveSession()
{
    SessionModel s;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    const char* names[] = {"Voz",      "Bajo",   "Bombo",          "Caja",
                           "Tom 1",    "Tom 2",  "A\xC3\xA9reo L", "A\xC3\xA9reo R",
                           "Guitarra", "Teclas", "Coros R",        "Coros L"};
    std::uint32_t id = 1;
    for (const char* name : names)
    {
        s.channels.push_back(makeChannel(id, name, static_cast<int>(id), static_cast<int>(id)));
        ++id;
    }
    s.channels[1].chain = {PluginId{3}, PluginId{4}};
    ChannelModel bus = makeChannel(13, "Bus FX", 0, 1);
    bus.kind = ChannelKind::Bus;
    s.channels.push_back(bus);
    s.plugins = {makePlugin(3, "Comp bajo"), makePlugin(4, "EQ bajo")};
    s.plugins[0].sidechainChannels = 2; // con bus de key: lleva celda «KEY»
    s.plugins[1].sidechainChannels = 0; // sin bus de key: sin celda, con su miniatura y su línea de estado
    s.nextId.ch = 14;
    s.nextId.pl = 5;
    return s;
}

struct Rig
{
    explicit Rig(Density d)
    {
        engine = std::make_unique<MockEngine>(liveSession(), EditionLimits::unlimited());
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        options.theme = ThemeMode::Dark; // Clásico oscuro
        rack = std::make_unique<RackView>(*engine, options);
        rack->setSize(d == Density::Touch ? 1280 : 1366, d == Density::Touch ? 800 : 768);
        rack->setVisible(true); // sin ventana: sólo la marca
        rack->showMode(Mode::Chain);
        chain = rack->chainView();
        chain->setChannel(ch(2));
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
    ChainView* chain = nullptr;
};

void describe(Rig& rig, const char* title)
{
    auto* cell = rig.chain->canvas().keyCellFor(plNode(3));
    const auto* box = rig.chain->geometry().find(plNode(3));
    std::cout << title << ": celda \"" << (cell != nullptr ? cell->displayText().toStdString() : "<ninguna>") << "\"";
    if (box != nullptr)
        std::cout << " " << box->keyCell.w << "x" << box->keyCell.h << " px";
    std::cout << "\n";
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws204-capture <directorio>\n";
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
        Rig rig(density);

        // 01: el compresor sin key (celda «KEY») y «EQ bajo» sin celda
        describe(rig, "sin key");
        save(*rig.rack, file("01-sin-key"));

        // 02: la lista abierta desde la celda
        auto* cell = rig.chain->canvas().keyCellFor(plNode(3));
        if (cell == nullptr)
        {
            ++failures;
            continue;
        }
        cell->onClick();
        save(*rig.rack, file("02-lista"));

        // 03: «3 Bombo» elegido
        if (!rig.chain->chooseEntry("key:3"))
            ++failures;
        describe(rig, "con 3 Bombo");
        save(*rig.rack, file("03-con-key"));

        // 04: el rótulo más largo de una consola de 12 canales
        applyKeySource(*rig.engine, pl(3), ch(12));
        rig.chain->refresh();
        describe(rig, "con 12 Coros L");
        save(*rig.rack, file("04-key-larga"));
        applyKeySource(*rig.engine, pl(3), ch(3));
        rig.chain->refresh();

        // 06 y 07: SHOW con key y la lista atenuada con el motivo; 05: SHOW sin key
        rig.engine->setShowMode(true);
        rig.chain->refresh();
        describe(rig, "SHOW con key");
        save(*rig.rack, file("06-show-con-key"));
        rig.chain->canvas().keyCellFor(plNode(3))->onClick();
        save(*rig.rack, file("07-show-lista"));
        rig.chain->closeOverlay();
        rig.engine->setShowMode(false);
        applyKeySource(*rig.engine, pl(3), ChannelId{});
        rig.engine->setShowMode(true);
        rig.chain->refresh();
        describe(rig, "SHOW sin key");
        save(*rig.rack, file("05-show-sin-key"));
        rig.engine->setShowMode(false);
        rig.chain->refresh();

        // 08: el Rack con el menú del slot (vista previa): «Key desde…» entre «Reemplazar» y «Quitar»
        rig.rack->showMode(Mode::Rack);
        if (rig.rack->runAction("menu:pl3") != "ok")
            ++failures;
        save(*rig.rack, file("08-menu-slot-rack"));
        rig.rack->runAction("menu:off");

        // 09: la lista de «Key desde…» del Rack
        rig.rack->openKeyMenu(pl(3));
        if (!rig.rack->keyMenuOpen())
            ++failures;
        save(*rig.rack, file("09-lista-rack"));
        rig.rack->closeKeyMenu();
    }
    // 10: módulos con celda «KEY» en cada estado no normal (hoja de estados, sin motor): el estado se lee en la línea
    // de meta y la celda no lo tapa
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const juce::String tag = density == Density::Touch ? "tactil" : "normal";
        ChainState st;
        st.valid = true;
        st.channel = ch(1);
        st.freeForm = true;
        st.columnCount = 3;
        st.rowCount = 2;
        const auto plug = [](std::uint32_t n, const char* label, int col, int row)
        {
            ChainNodeView v;
            v.id = plNode(n);
            v.kind = ChainNodeKind::Plugin;
            v.plugin = pl(n);
            v.label = label;
            v.column = col;
            v.row = row;
            v.format = "VST3";
            v.keyKnown = true;
            return v;
        };
        auto bypass = plug(1, "Bypass", 0, 0);
        bypass.bypass = true;
        auto loading = plug(2, "Cargando", 1, 0);
        auto failed = plug(3, "Fallido", 2, 0);
        auto missing = plug(4, "Ausente", 0, 1);
        missing.missing = true;
        auto limit = plug(5, "Limite", 1, 1);
        auto keyed = plug(6, "Con key", 2, 1);
        keyed.keyOrigins = {"3 Bombo"};
        keyed.badge = "KEY \xE2\x86\x90 3 Bombo";
        st.nodes = {bypass, loading, failed, missing, limit, keyed};
        ChainCanvas canvas;
        canvas.setStyle(Theme(ThemeMode::Dark), density);
        canvas.stateLookup = [](const ChainNodeView& n) -> CardState
        {
            if (n.plugin == pl(2))
                return CardState::Loading;
            if (n.plugin == pl(3) || n.plugin == pl(4))
                return CardState::Failed;
            if (n.plugin == pl(5))
                return CardState::Inactive;
            return CardState::Active;
        };
        canvas.setState(st);
        canvas.setSize(canvas.contentWidth(), canvas.contentHeight());
        save(canvas, out.getChildFile("10-estados-con-key-" + tag + ".png"));
    }

    const int desktopAfter = juce::Desktop::getInstance().getNumComponents();
    std::cout << "ventanas de escritorio antes/despues: " << desktopBefore << "/" << desktopAfter << "\n";
    if (failures != 0)
        std::cout << "FALLOS: " << failures << "\n";
    return (desktopAfter == desktopBefore && failures == 0) ? 0 : 4;
}
