// WS-044: capturas de la vista Cadena y del Rack con canales "grafo" SIN ventana: monta RackView fuera del escritorio y
// guarda PNG con createComponentSnapshot. No roba el primer plano ni abre ningun dispositivo de audio. No forma parte
// de ctest; se lanza a mano.
//
// Uso: backlinedsp-chain-capture <directorio-de-salida>

#include "ChainTestSupport.h"
#include "backlinedsp/ui/RackView.h"

#include <iostream>

using namespace chain_test;

namespace
{
/// Sesion de demostracion: 4 canales, un bus, plugins con nombre y colores de canal.
SessionModel demoSession()
{
    auto s = makeSession();
    s.name = "Directo sala A";
    s.channels[0].name = "Voz principal";
    s.channels[0].color = "#4C8DFF";
    s.channels[1].name = "Bajo DI";
    s.channels[1].color = "#3DDC84";
    s.channels[2].name = "Bus FX";
    s.channels[2].color = "#F59E42";
    s.channels[3].name = "Guitarra";
    s.channels[3].color = "#E06AA8";
    s.channels[3].chain = {PluginId{6}};
    s.plugins[0].label = "EQ voz";
    s.plugins[1].label = "Din\xC3\xA1mica voz";
    s.plugins[2].label = "Comp bajo";
    s.plugins[3].label = "EQ bajo";
    s.plugins[4].label = "Reverb sala";
    s.plugins.push_back(makePlugin(6, "Delay"));
    s.nextId.pl = 7;
    return s;
}

/// Deja el escenario del dibujo: ch2 en paralelo con la key de ch1, y envios de ch1 y ch2 al bus y a la key.
void buildScenario(MockEngine& e)
{
    // ch2: in -> Comp bajo -> pre  e  in -> EQ bajo -> pre, y la entrada de ch1 como key del compresor.
    e.disconnect(ch(2), epPlugin(3), epPlugin(4), InputPort::Main);
    e.connect(ch(2), epIn(), epPlugin(4), InputPort::Main);
    e.connect(ch(2), epPlugin(3), epPre(), InputPort::Main);
    e.connect(ch(2), epOther(1), epPlugin(3), InputPort::Sidechain);
    // Envios: ch1 -> bus (post, -6 dB), ch1 -> key de Comp bajo, ch2 -> bus (pre).
    e.addSend(ch(1), SendTarget::toBus(ch(3)), false);
    e.addSend(ch(1), SendTarget::toSidechain(pl(3)), false);
    e.addSend(ch(2), SendTarget::toBus(ch(3)), true);
    const auto sends = e.chainState(ch(1)).sends;
    if (!sends.empty())
        e.setSendLevel(ch(1), sends.front().id, -6.0f, false);
}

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

struct Rig
{
    Rig(Density d, ThemeMode t, bool scenario = true) : density(d), theme(t)
    {
        engine = std::make_unique<MockEngine>(demoSession(), EditionLimits::unlimited());
        if (scenario)
            buildScenario(*engine);
        RackViewOptions options;
        options.density = d;
        options.theme = t;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setSize(1280, d == Density::Touch ? 900 : 800);
    }
    ChainView& chain() const
    {
        return *rack->chainView();
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
    Density density;
    ThemeMode theme;
};

struct Variant
{
    Density density;
    ThemeMode theme;
    juce::String name() const
    {
        return juce::String(densityName(density)) + "-" + (theme == ThemeMode::Dark ? "dark" : "light");
    }
};

const Variant kAll[] = {{Density::Normal, ThemeMode::Dark},
                        {Density::Touch, ThemeMode::Dark},
                        {Density::Normal, ThemeMode::Light},
                        {Density::Touch, ThemeMode::Light}};
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-chain-capture <directorio>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    const auto file = [&](const juce::String& name) { return out.getChildFile(name + ".png"); };

    // 1. Canal lineal (Voz principal, con sus dos envios) en las cuatro combinaciones.
    for (const auto& v : kAll)
    {
        Rig r(v.density, v.theme, false);
        r.rack->runAction("view:chain:ch4"); // Guitarra: un solo plugin, sin envios
        save(*r.rack, file("05-chain-lineal-" + v.name()));
    }

    // 2. Paralelo con sidechain (ch2) en las cuatro combinaciones: PDC visible en el cable de la rama corta.
    for (const auto& v : kAll)
    {
        Rig r(v.density, v.theme);
        r.rack->runAction("view:chain:ch2");
        save(*r.rack, file("05-chain-paralelo-sidechain-" + v.name()));
    }

    // 3. Canal con envios (ch1) y su panel; bus con los envios que recibe.
    for (const Density d : {Density::Normal, Density::Touch})
    {
        const juce::String tag = d == Density::Touch ? "touch" : "normal";
        Rig r(d, ThemeMode::Dark);
        r.rack->runAction("view:chain:ch1");
        r.chain().selectNode(r.engine->chainState(ch(1)).sends.front().id);
        save(*r.rack, file("05-chain-panel-envio-" + tag + "-dark"));
        r.rack->runAction("view:chain:ch3");
        save(*r.rack, file("05-chain-bus-envios-" + tag + "-dark"));
    }

    // 4. Nodo seleccionado con su menu "..." (Normal y Tactil).
    for (const Density d : {Density::Normal, Density::Touch})
    {
        Rig r(d, ThemeMode::Dark);
        r.rack->runAction("view:chain:ch2");
        r.rack->runAction("chain:menu:pl3");
        save(*r.rack, file(juce::String("05-chain-menu-") + (d == Density::Touch ? "touch" : "normal") + "-dark"));
    }

    // 4b. WS-163 (b): el selector de destino del envio ya no existe; la columna «Salida y envios» lleva una fila por
    // bus.
    {
        Rig r(Density::Normal, ThemeMode::Dark);
        r.rack->runAction("view:chain:ch4");
        save(*r.rack, file("05-chain-columna-envios-normal-dark"));
    }

    // 5. Conectar en dos toques, antes y despues (Normal y Tactil). Se parte de ch2 con un cable quitado: el EQ queda
    //    suelto y se vuelve a conectar tocando su salida y luego la entrada de destino.
    for (const Density d : {Density::Normal, Density::Touch})
    {
        const juce::String tag = d == Density::Touch ? "touch" : "normal";
        Rig r(d, ThemeMode::Dark, false);
        r.engine->disconnect(ch(2), epPlugin(3), epPlugin(4), InputPort::Main);
        r.rack->runAction("view:chain:ch2");
        r.rack->runAction("chain:out:pl3"); // primer toque: la salida de Comp bajo
        save(*r.rack, file("05-chain-conectar-before-" + tag + "-dark"));
        r.rack->runAction("chain:in:pl4"); // segundo toque: la entrada principal de EQ bajo
        save(*r.rack, file("05-chain-conectar-after-" + tag + "-dark"));
    }

    // 6. Cable seleccionado con su panel.
    {
        Rig r(Density::Normal, ThemeMode::Dark);
        r.rack->runAction("view:chain:ch2");
        const auto st = r.chain().state();
        for (std::size_t i = 0; i < st.edges.size(); ++i)
            if (st.edges[i].from == plNode(3) && st.edges[i].to == preNode(2))
                r.chain().selectEdge(static_cast<int>(i));
        save(*r.rack, file("05-chain-panel-cable-normal-dark"));
    }

    // 7. Modo SHOW activo: comandos de routing atenuados; el nivel del envio sigue operativo.
    for (const Density d : {Density::Normal, Density::Touch})
    {
        Rig r(d, ThemeMode::Dark);
        r.rack->runAction("view:chain:ch1");
        r.chain().selectNode(r.engine->chainState(ch(1)).sends.front().id);
        r.rack->runAction("show:1");
        r.rack->runAction("chain:out:in");
        r.rack->runAction("chain:in:pl2"); // intento de conectar: el motor responde "Bloqueado por modo show"
        r.chain().selectNode(r.engine->chainState(ch(1)).sends.front().id); // el nivel del envio sigue operativo
        r.rack->runAction("chain:scroll:900:0");
        save(*r.rack, file(juce::String("05-chain-show-") + (d == Density::Touch ? "touch" : "normal") + "-dark"));
    }

    // 8. Zoom 150 %.
    {
        Rig r(Density::Normal, ThemeMode::Dark);
        r.rack->runAction("view:chain:ch2");
        r.rack->runAction("chain:zoom:2");
        save(*r.rack, file("05-chain-zoom-150-normal-dark"));
    }

    // 9. Rack con canales grafo: icono, cadena de solo lectura con el motivo, envio a sidechain en el origen e insignia
    //    en el destino (cuatro combinaciones).
    for (const auto& v : kAll)
    {
        Rig r(v.density, v.theme);
        save(*r.rack, file("05-rack-grafo-" + v.name()));
    }
    return 0;
}
