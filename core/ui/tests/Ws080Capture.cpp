// WS-080: capturas de la Cadena v2 SIN ventana: monta ChainView fuera del escritorio sobre el motor simulado y guarda
// PNG con createComponentSnapshot. No roba el primer plano, no abre dispositivos ni simula entrada. No forma parte de
// ctest; se lanza a mano.
//
// Uso: backlinedsp-ws080-capture <directorio-de-salida>

#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChainView.h"

#include <iostream>

using namespace chain_test;

namespace
{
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
    s.plugins[0].label = "EQ voz";
    s.plugins[0].ref.format = PluginFormatId::Vst3;
    s.plugins[1].label = "Din\xC3\xA1mica voz";
    s.plugins[1].ref.format = PluginFormatId::Clap;
    s.plugins[2].label = "Comp bajo";
    s.plugins[3].label = "EQ bajo";
    s.plugins[4].label = "Reverb sala";
    return s;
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

/// Motor simulado + vista Cadena con niveles vivos y miniaturas del mock.
struct Rig
{
    Rig(Density d, ThemeMode t, int width = 1280, int height = 720) : view(engineHolder())
    {
        view.setStyle(Theme(t), d);
        view.setSize(width, height);
        engine->setListener([this](const RackChange&) { view.refresh(); });
        view.onStatus = [this](const juce::String& s, NoticeClass) { status = s; };
    }
    ~Rig()
    {
        engine->setListener({});
    }
    /// Fija un instante de la animacion de los medidores y sondea.
    void animate(double seconds)
    {
        engine->update(seconds);
        engine->update(seconds + 0.033);
        (void)view.pollMeters();
    }

    std::unique_ptr<MockEngine> engine;
    ChainView view;
    juce::String status;

private:
    MockEngine& engineHolder()
    {
        engine = std::make_unique<MockEngine>(demoSession(), EditionLimits::unlimited());
        return *engine;
    }
};
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws080-capture <directorio>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    const auto file = [&](const juce::String& name) { return out.getChildFile(name + ".png"); };

    for (const auto& v : kAll)
    {
        // 1. Cadena corta (Voz): miniatura del motor en el primer plugin, el segundo en bypass, dos envios (al bus de
        //    color y a la key de otro canal), medidores vivos y el boton "..." con su icono.
        {
            Rig r(v.density, v.theme);
            r.engine->setThumbnail(pl(1), true);
            r.engine->setBypass(pl(2), true);
            r.engine->addSend(ch(1), SendTarget::toBus(ch(3)), false);
            r.engine->addSend(ch(1), SendTarget::toSidechain(pl(3)), true);
            r.view.setChannel(ch(1));
            r.view.syncThumbnails();
            r.animate(3.1);
            save(r.view, file("05-cadena-corta-" + v.name()));
        }

        // 2. Paralelo con sidechain (Bajo): salida armada, destinos validos con la zona de agarre y puertos atenuados.
        {
            Rig r(v.density, v.theme);
            auto s = demoSession();
            r.engine->disconnect(ch(2), epPlugin(3), epPlugin(4), InputPort::Main);
            r.engine->connect(ch(2), epIn(), epPlugin(4), InputPort::Main);
            r.engine->connect(ch(2), epPlugin(3), epPre(), InputPort::Main);
            r.engine->connect(ch(2), epOther(1), epPlugin(3), InputPort::Sidechain);
            r.view.setChannel(ch(2));
            r.animate(1.7);
            r.view.tapOutPort(plNode(3));
            save(r.view, file("05-cadena-armada-" + v.name()));
        }

        // 3. Cadena larga (Guitarra con nueve plugins): el lienzo se desplaza; dos tomas, inicio y final.
        {
            Rig r(v.density, v.theme);
            for (const char* name :
                 {"Gate", "EQ guitarra", "Saturador", "Chorus", "Delay", "Reverb hall", "Pitch", "Limiter", "Utilidad"})
                r.engine->addPlugin(ch(4), name);
            r.view.setChannel(ch(4));
            r.animate(2.2);
            save(r.view, file("05-cadena-larga-inicio-" + v.name()));
            r.view.scrollTo(100000, 0);
            save(r.view, file("05-cadena-larga-final-" + v.name()));
        }

        // 4. Bus FX: la entrada del bus recibe los envios (fuentes externas con el color de su canal).
        {
            Rig r(v.density, v.theme);
            r.engine->addSend(ch(1), SendTarget::toBus(ch(3)), false);
            r.engine->addSend(ch(2), SendTarget::toBus(ch(3)), true);
            r.view.setChannel(ch(3));
            r.animate(0.9);
            save(r.view, file("05-cadena-bus-" + v.name()));
        }
    }

    // 5. Vista general (cadena larga que no cabe a 100 %) y modo SHOW (routing bloqueado con motivo).
    {
        Rig r(Density::Touch, ThemeMode::Dark, 900, 500);
        for (int i = 0; i < 9; ++i)
            r.engine->addPlugin(ch(4), "Plugin " + std::to_string(i + 1));
        r.view.setChannel(ch(4));
        r.view.fitToScreen();
        save(r.view, file("05-cadena-vista-general-touch-dark"));
    }
    {
        Rig r(Density::Normal, ThemeMode::Dark);
        r.view.setChannel(ch(1));
        r.engine->setShowMode(true);
        r.view.tapOutPort(plNode(2));
        r.animate(2.4);
        save(r.view, file("05-cadena-show-normal-dark"));
    }
    return 0;
}
