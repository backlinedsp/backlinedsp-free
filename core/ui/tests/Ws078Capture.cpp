// WS-078: capturas de la biblioteca como cajón SIN ventana: monta el RackView fuera del escritorio sobre MockEngine y
// guarda PNG con createComponentSnapshot. No roba el primer plano, no abre dispositivos ni simula entrada: el arrastre
// se muestra llamando a la API de destino (itemDragMove) y componiendo la tarjeta que se arrastra sobre la imagen. No
// forma parte de ctest; se lanza a mano.
//
// Uso: backlinedsp-ws078-capture <directorio-de-salida>
// Genera 05-cajon-<densidad>-<tema>-<ancho>.png (cajón abierto sobre el Rack, Normal y Tactil, oscuro y claro, 1366),
// la vista previa desplegada, el arrastre con la línea de inserción, sobre una tarjeta (reemplazar) y no permitido, los
// filtros («Filtros (n)» y el panel), el presupuesto con «excede» y el modo elegir. Catálogo de demostración: ninguna
// ruta de usuario en pantalla.

#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <iostream>

using namespace backlinedsp;
using namespace backlinedsp::ui;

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

std::unique_ptr<MockEngine> loadEngine(MockScenario scenario = MockScenario::Demo)
{
    auto limits = kReferenceLimits;
    limits.pluginInstances = EditionLimits::kUnlimited;
    std::unique_ptr<MockEngine> engine;
    std::string error;
    if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, scenario, limits, engine, error))
    {
        std::cerr << "No se pudo cargar el fixture: " << error << "\n";
        std::exit(2);
    }
    return engine;
}

/// Medidores en un instante fijo (la vista no anima en las capturas): reproducible.
void feedMeters(RackView& view, MockEngine& engine)
{
    engine.update(0.5);
    engine.update(1.7);
    const auto now = static_cast<std::int64_t>(juce::Time::getMillisecondCounter());
    for (int i = 0; i < view.columnCount(); ++i)
        view.column(i)->setMeters(engine.meters(view.column(i)->channelId()));
    view.outputSection().setLevels(engine.outputMeters(), now);
}

struct Shot
{
    // Táctil a 1366x768 con cuatro canales (FixtureOnly): una sola fila. El escenario Demo trae un quinto canal
    // inactivo que ya pasaba a dos filas con la v1 (hallazgo 2 de WS-075).
    Shot(Density d, ThemeMode t, int w, int h, MockScenario scenario = MockScenario::Demo)
        : engine(loadEngine(d == Density::Touch ? MockScenario::FixtureOnly : scenario)), view(*engine, {d, t, false})
    {
        view.setPluginLibrary(engine.get(), {});
        // Miniaturas de catálogo en unos cuantos plugins: el resto enseña el glifo.
        const auto& catalog = engine->catalog();
        for (std::size_t i = 0; i < catalog.size(); i += 3)
            engine->setCatalogThumbnail(catalog[i].ref, true);
        view.setSize(w, h);
        feedMeters(view, *engine);
    }
    PluginLibraryView& open()
    {
        view.showPlugins(true);
        auto* library = view.pluginsView();
        library->refresh();
        return *library;
    }
    std::unique_ptr<MockEngine> engine;
    RackView view;
};

const char* densityTag(Density d)
{
    return d == Density::Touch ? "tactil" : "normal";
}

const char* themeTag(ThemeMode t)
{
    return t == ThemeMode::Dark ? "oscuro" : "claro";
}

int rowOf(PluginLibraryView& library, const std::string& name)
{
    for (int i = 0; i < library.rowCount(); ++i)
        if (library.rowPlugin(i)->ref.name == name)
            return i;
    return 0;
}

/// La tarjeta arrastrada, compuesta sobre la imagen del Rack con el cursor en `where` (coordenadas del RackView).
juce::Image withGhost(RackView& view, PluginLibraryView& library, int row, juce::Point<int> where)
{
    auto image = view.createComponentSnapshot(view.getLocalBounds(), true, 1.0f);
    if (auto* card = library.cardAt(row))
    {
        auto ghost = card->createComponentSnapshot(card->getLocalBounds(), true, 1.0f);
        juce::Graphics g(image);
        g.setOpacity(0.75f);
        g.drawImageAt(ghost, where.x - ghost.getWidth() / 2, where.y - ghost.getHeight() / 2);
    }
    return image;
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws078-capture <directorio>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    const auto file = [&](const juce::String& name) { return out.getChildFile("05-" + name + ".png"); };

    // Alto de cliente de 1366x768 (Windows 11) y de 1920x1080 al 100 %, anexo C del ADR-0010.
    for (const Density d : {Density::Normal, Density::Touch})
        for (const ThemeMode t : {ThemeMode::Dark, ThemeMode::Light})
        {
            Shot s(d, t, 1366, 690);
            s.open();
            save(s.view, file(juce::String("cajon-") + densityTag(d) + "-" + themeTag(t) + "-1366"));
        }
    {
        Shot s(Density::Normal, ThemeMode::Dark, 1920, 1002);
        s.open();
        save(s.view, file("cajon-normal-oscuro-1920"));
    }

    // Vista previa desplegada bajo la tarjeta seleccionada (sin perfil de claves y con él).
    for (const Density d : {Density::Normal, Density::Touch})
        for (const ThemeMode t : {ThemeMode::Dark, ThemeMode::Light})
        {
            Shot s(d, t, 1366, 690);
            auto& library = s.open();
            library.selectRow(1);
            save(s.view, file(juce::String("cajon-vista-previa-") + densityTag(d) + "-" + themeTag(t) + "-1366"));
        }
    {
        Shot s(Density::Normal, ThemeMode::Dark, 1366, 690);
        auto& library = s.open();
        s.view.libraryPrefs()->setKeyParams(keyOf(library.rowPlugin(2)->ref),
                                            {ParamId{1}, ParamId{2}, ParamId{3}, ParamId{4}});
        library.selectRow(2);
        save(s.view, file("cajon-vista-previa-con-claves-normal-oscuro-1366"));
    }

    // Presupuesto de latencia: «excede» en la tarjeta y la vista previa que pide confirmar.
    {
        Shot s(Density::Normal, ThemeMode::Dark, 1366, 690);
        s.engine->setLatencyBudgetMs(5.0f);
        auto& library = s.open();
        const int slow = rowOf(library, "Afinador Vocal");
        library.selectRow(slow);
        library.addToChannel(ChannelId{1}); // primera pulsación: avisa y pide confirmar
        library.listViewport().setViewPosition(0,
                                               library.rowBounds(slow).getY()); // tarjeta arriba, vista previa debajo
        save(s.view, file("cajon-presupuesto-excede-normal-oscuro-1366"));
    }

    // Arrastre en curso: línea de inserción en un hueco, encima de una tarjeta (reemplazar) y no permitido (SHOW).
    for (const ThemeMode t : {ThemeMode::Dark, ThemeMode::Light})
    {
        Shot s(Density::Normal, t, 1366, 690);
        auto& library = s.open();
        auto& zone = s.view.column(1)->cards();
        const auto spans = zone.cardSpans();
        const int row = rowOf(library, "Armonizador");
        const auto desc = library.dragDescriptionFor(row);
        const auto toRack = [&](juce::Point<int> inZone) { return s.view.getLocalPoint(&zone, inZone); };
        const juce::Point<int> gap{10, spans[0].bottom + 2};
        zone.itemDragMove({desc, nullptr, gap});
        saveImage(withGhost(s.view, library, row, toRack(gap)),
                  file(juce::String("cajon-arrastre-hueco-normal-") + themeTag(t) + "-1366"));
        if (t == ThemeMode::Dark)
        {
            const juce::Point<int> over{10, (spans[1].top + spans[1].bottom) / 2};
            zone.itemDragMove({desc, nullptr, over});
            saveImage(withGhost(s.view, library, row, toRack(over)),
                      file("cajon-arrastre-reemplazar-normal-oscuro-1366"));
            const juce::Point<int> end{10, 100000};
            zone.itemDragMove({desc, nullptr, end});
            saveImage(withGhost(s.view, library, row, toRack({10, zone.getHeight() - 8})),
                      file("cajon-arrastre-al-final-normal-oscuro-1366"));
            zone.itemDragExit({desc, nullptr, end});
        }
    }
    {
        Shot s(Density::Normal, ThemeMode::Dark, 1366, 690);
        auto& library = s.open();
        s.engine->setShowMode(true);
        library.refresh();
        auto& zone = s.view.column(1)->cards();
        const auto spans = zone.cardSpans();
        const int row = rowOf(library, "Armonizador");
        const juce::Point<int> gap{10, spans[0].bottom + 2};
        zone.itemDragMove({library.dragDescriptionFor(row), nullptr, gap});
        saveImage(withGhost(s.view, library, row, s.view.getLocalPoint(&zone, gap)),
                  file("cajon-arrastre-no-permitido-show-normal-oscuro-1366"));
    }
    {
        Shot s(Density::Touch, ThemeMode::Dark, 1366, 690);
        auto& library = s.open();
        auto& zone = s.view.column(0)->cards(); // con FixtureOnly sólo el canal 1 trae plugins
        const auto spans = zone.cardSpans();
        if (spans.empty())
        {
            std::cerr << "la tira del canal 2 no tiene tarjetas visibles" << std::endl;
            return 3;
        }
        const int row = rowOf(library, "Armonizador");
        const juce::Point<int> gap{10, spans[0].bottom + 2};
        zone.itemDragMove({library.dragDescriptionFor(row), nullptr, gap});
        saveImage(withGhost(s.view, library, row, s.view.getLocalPoint(&zone, gap)),
                  file("cajon-arrastre-hueco-tactil-oscuro-1366"));
    }

    // Filtros compactos: sin filtros, con filtros («Filtros (n)») y el panel desplegado dentro del cajón.
    for (const Density d : {Density::Normal, Density::Touch})
    {
        Shot s(d, ThemeMode::Dark, 1366, 690);
        auto& library = s.open();
        save(s.view, file(juce::String("cajon-filtros-sin-filtros-") + densityTag(d) + "-oscuro-1366"));
        library.setMaxLatency(3.0);
        library.toggleFormat(PluginFormatId::Vst3);
        save(s.view, file(juce::String("cajon-filtros-n-") + densityTag(d) + "-oscuro-1366"));
        library.setFiltersOpen(true);
        save(s.view, file(juce::String("cajon-filtros-panel-") + densityTag(d) + "-oscuro-1366"));
    }

    // Modo elegir (desde «+» de una tira) y pestaña «Fallaron».
    {
        Shot s(Density::Normal, ThemeMode::Dark, 1366, 690);
        s.view.column(1)->addZone().onClick();
        s.view.pluginsView()->selectRow(3);
        save(s.view, file("cajon-modo-elegir-normal-oscuro-1366"));
    }
    {
        Shot s(Density::Normal, ThemeMode::Dark, 1366, 690);
        auto& library = s.open();
        library.showTab(PluginLibraryView::Tab::Failed);
        save(s.view, file("cajon-fallaron-normal-oscuro-1366"));
    }
    return 0;
}
