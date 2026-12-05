// WS-142: capturas y medidas de la vista Cadena con el lenguaje visual v3 SIN ventana (ChainView fuera del escritorio
// sobre MockEngine; createComponentSnapshot). No roba el primer plano, no abre dispositivos ni simula entrada. No forma
// parte de ctest; se lanza a mano.
//
// Uso: backlinedsp-ws142-capture <directorio-de-salida> <prefijo>      (prefijo: «antes» o «despues»)
// Genera 05-<prefijo>-cadena-<variante>.png y 06-measure-<prefijo>.log.
// El alto de la vista es el del escritorio menos las dos barras del shell (barra superior y de modos), que no cambian.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChainView.h"

#include <fstream>
#include <iostream>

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

bool g_parallel = false; // canal 2 en paralelo (modo foco: aparece «Volver a cadena»)

SessionModel demoSession()
{
    auto s = makeSession();
    if (g_parallel)
        makeParallel(s.channels[1]);
    s.name = "Directo sala A";
    s.channels[0].name = "Voz principal";
    s.channels[1].name = "Bajo DI";
    s.channels[2].name = "Bus FX";
    s.channels[3].name = "Guitarra";
    s.plugins[0].label = "EQ voz";
    s.plugins[1].label = "Din\xC3\xA1mica voz";
    s.plugins[2].label = "Comp bajo";
    s.plugins[3].label = "EQ bajo";
    s.plugins[4].label = "Reverb sala";
    return s;
}

struct Rig
{
    Rig(Density d, int w, int h)
        : density(d), engine(std::make_unique<MockEngine>(demoSession(), EditionLimits::unlimited())), view(*engine)
    {
        view.setStyle(Theme(ThemeMode::Dark), d);
        view.setSize(w, h);
        engine->setListener([this](const RackChange&) { view.refresh(); });
    }
    ~Rig()
    {
        engine->setListener({});
    }
    Density density;
    std::unique_ptr<MockEngine> engine;
    ChainView view;
};

void measure(std::ofstream& log, const juce::String& tag, Rig& r, int shellBars)
{
    auto& v = r.view;
    const auto b = v.bandsHeight();
    log << "# " << tag << "\n";
    log << "vista=" << v.getWidth() << "x" << v.getHeight() << " banda_propia=" << b << " barras_shell=" << shellBars
        << " cromo_total=" << (b + shellBars) << "\n";
    log << "titulo=\"" << v.titleString().toStdString() << "\" titulo_w=" << v.titleBounds().getWidth()
        << " ruta_w=" << v.infoBounds().getWidth() << " zoom_w=" << v.zoomBounds().getWidth()
        << " presupuesto_w=" << v.budgetBounds().getWidth() << "\n";
    int minSide = 9999;
    for (auto* btn :
         {&v.closeButton(), &v.previousButton(), &v.nextButton(), &v.toLinearButton(), &v.zoomOutButton(),
          &v.zoomInButton(), &v.addPluginButton(), &v.fitButton(), &v.removeChannelButton(), &v.helpButton()})
    {
        if (!btn->isVisible())
            continue;
        minSide = std::min({minSide, btn->getWidth(), btn->getHeight()});
        log << "  boton x=" << btn->getX() << " w=" << btn->getWidth() << " h=" << btn->getHeight() << " texto=\""
            << btn->text().toStdString() << "\"\n";
    }
    log << "lado_minimo_boton=" << minSide << "\n";
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 3)
    {
        std::cerr << "uso: backlinedsp-ws142-capture <directorio> <antes|despues>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    const juce::String prefix(argv[2]);
    std::ofstream log(out.getChildFile("06-measure-" + prefix + ".log").getFullPathName().toStdString());
    const auto file = [&](const juce::String& name)
    { return out.getChildFile("05-" + prefix + "-cadena-" + name + ".png"); };

    struct Config
    {
        Density d;
        int w, h, shellBars;
        const char* tag;
    };
    // Barras del shell: 2 x (control + 2 x gap) = 120 (Normal) y 2 x 72 = 144 (Táctil, ctl + 2 x barPad).
    const Config configs[] = {{Density::Normal, 1366, 648, 120, "normal-1366"},
                              {Density::Touch, 1366, 624, 144, "tactil-1366"},
                              {Density::Normal, 1024, 648, 120, "normal-1024"}};
    for (const auto& c : configs)
    {
        {
            Rig r(c.d, c.w, c.h);
            r.view.setChannel(ch(4));
            save(r.view, file(juce::String("lineal-") + c.tag));
            measure(log, juce::String("lineal ") + c.tag, r, c.shellBars);
        }
        {
            Rig r(c.d, c.w, c.h);
            r.view.setChannel(ch(2)); // paralelo
            r.view.selectNode(r.view.state().nodes.front().id);
            for (const auto& n : r.view.state().nodes)
                if (n.kind == ChainNodeKind::Plugin)
                {
                    r.view.selectNode(n.id);
                    break;
                }
            save(r.view, file(juce::String("paralelo-inspector-") + c.tag));
            measure(log, juce::String("paralelo ") + c.tag, r, c.shellBars);
        }
        {
            g_parallel = false;
            Rig r(c.d, c.w, c.h);
            // Modo foco: quitar y volver a poner un cable deja el canal lineal pero en forma libre.
            r.engine->disconnect(ch(2), epIn(), epPlugin(3), InputPort::Main);
            r.engine->connect(ch(2), epIn(), epPlugin(3), InputPort::Main);
            r.view.setChannel(ch(2));
            save(r.view, file(juce::String("foco-") + c.tag));
            measure(log, juce::String("foco ") + c.tag, r, c.shellBars);
        }
        {
            Rig r(c.d, c.w, c.h);
            r.engine->setLatencyBudgetMs(5.0f);
            r.view.setChannel(ch(1));
            save(r.view, file(juce::String("presupuesto-") + c.tag));
            measure(log, juce::String("presupuesto ") + c.tag, r, c.shellBars);
        }
    }
    return 0;
}
