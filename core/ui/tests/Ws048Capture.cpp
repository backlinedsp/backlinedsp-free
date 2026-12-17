// WS-048 (b): capturas de la latencia en la interfaz SIN ventana: monta las vistas fuera del escritorio y guarda PNG
// con createComponentSnapshot. No roba el primer plano, no manda entrada al sistema y no abre ningún dispositivo de
// audio. No forma parte de ctest; se lanza a mano.
//
// Uso: backlinedsp-ws048-capture <directorio-de-salida>

#include "CaptureLanguage.h"
#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/IoView.h"
#include "backlinedsp/ui/PluginLibraryView.h"
#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <iostream>

using namespace backlinedsp;
using namespace backlinedsp::ui;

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

std::unique_ptr<MockEngine> loadEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error))
    {
        std::cerr << "No se pudo cargar el fixture: " << error << "\n";
        std::exit(2);
    }
    return engine;
}

int rowOf(const PluginLibraryView& view, const std::string& name)
{
    for (int i = 0; i < view.rowCount(); ++i)
        if (const auto* p = view.rowPlugin(i); p != nullptr && p->ref.name == name)
            return i;
    return -1;
}

// WS-326: el texto del chip sale del catálogo en el idioma activo (`ui::tr`), no de un literal en español.
WsButton& chip(PluginLibraryView& view, const juce::String& text)
{
    auto* c = view.chipByText(text);
    if (c == nullptr)
    {
        std::cerr << "chip no encontrado: " << text.toStdString() << "\n";
        std::exit(3);
    }
    return *c;
}

const char* label(Density d)
{
    return d == Density::Touch ? "tactil" : "normal";
}

/// La biblioteca sola, conectada al motor simulado, con el tamaño de la ventana de la app.
struct Library
{
    Library(MockEngine& e, Density d) : engine(e), view(e, e, prefs)
    {
        view.setStyle(Theme(ThemeMode::Dark), d);
        view.setSize(1280, d == Density::Touch ? 900 : 800);
        engine.setLibraryListener([this] { view.refresh(); });
        engine.setListener([this](const RackChange&) { view.refresh(); });
        view.refresh();
    }
    ~Library()
    {
        engine.setLibraryListener({});
        engine.setListener({});
    }
    MockEngine& engine;
    LibraryPrefs prefs;
    PluginLibraryView view;
};
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    backlinedsp::ui::capture_lang::applyCaptureLanguage(); // WS-326: BACKLINEDSP_TEST_LANG; sin ella, español
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws048-capture <directorio>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    const auto file = [&](const juce::String& name) { return out.getChildFile(name + "-b.png"); };

    for (const auto d : {Density::Normal, Density::Touch})
    {
        // 1. Biblioteca ordenada por latencia, con un plugin elegido (detalle: muestras a la tasa actual y "varía con
        // el
        //    buffer") y la cuenta del canal frente al presupuesto de 5 ms.
        {
            auto engine = loadEngine();
            engine->setLatencyBudgetMs(5.0f);
            Library lib(*engine, d);
            chip(lib.view, ui::tr("app.library.chip.sortLatency")).onClick();
            lib.view.selectRow(rowOf(lib.view, "Ecualizador Gr\xC3\xA1"
                                               "fico"));
            save(lib.view, file(juce::String("05-biblioteca-latencia-") + label(d)));
        }
        // 2. Filtro "<= 3 ms": sólo los medidos y rápidos; el "?" se queda fuera.
        {
            auto engine = loadEngine();
            Library lib(*engine, d);
            // WS-308: el chip del tope dice «≤ 3,0 ms» desde WS-140; se pide al texto de la propia aplicación y no se
            // copia.
            chip(lib.view, juce::String::fromUTF8(latencyFilterText(3.0).c_str())).onClick();
            save(lib.view, file(juce::String("05-biblioteca-filtro-") + label(d)));
        }
        // 3. Aviso antes de insertar: el canal pasaría del presupuesto; el botón pide confirmar y hay "Cancelar".
        {
            auto engine = loadEngine();
            engine->setLatencyBudgetMs(5.0f);
            Library lib(*engine, d);
            lib.view.selectRow(rowOf(lib.view, "Afinador Vocal"));
            lib.view.chooseSelected();
            save(lib.view, file(juce::String("05-biblioteca-confirmar-") + label(d)));
        }
        // 4. Campo del presupuesto en I/O (valores fijos táctiles) con el presupuesto puesto.
        {
            auto engine = loadEngine();
            engine->setLatencyBudgetMs(5.0f);
            IoView view(*engine, nullptr);
            view.setStyle(Theme(ThemeMode::Dark), d);
            view.setSize(1280, d == Density::Touch ? 900 : 800);
            view.refresh();
            view.scrollLeftTo(100000);
            save(view, file(juce::String("05-io-presupuesto-") + label(d)));
        }
        // 5. Barra de presupuesto en Cadena: verde, ámbar y rojo (el mock suma 0,4 + 0,8 = 1,2 ms en el canal 1).
        for (const auto& [name, budget] : {std::pair{"verde", 5.0f}, std::pair{"ambar", 1.5f}, std::pair{"rojo", 1.0f}})
        {
            using namespace chain_test;
            MockEngine engine(makeSession(), EditionLimits::unlimited());
            engine.setLatencyBudgetMs(budget);
            ChainView view(engine);
            view.setStyle(Theme(ThemeMode::Dark), d);
            view.setSize(1280, d == Density::Touch ? 900 : 800);
            view.setChannel(ch(1));
            save(view, file(juce::String("05-cadena-presupuesto-") + name + "-" + label(d)));
        }
    }
    return 0;
}
