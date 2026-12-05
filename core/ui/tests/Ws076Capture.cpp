// WS-076: capturas del arrastre en el Rack SIN ventana: monta RackView fuera del escritorio sobre MockEngine, fija el
// estado de un arrastre llamando a la API de JUCE (DragAndDropTarget) y guarda PNG con createComponentSnapshot. La
// tarjeta que sigue al puntero se compone sobre la captura. No roba el primer plano, no abre dispositivos ni simula
// entrada. No forma parte de ctest; se lanza a mano.
//
// Uso: backlinedsp-ws076-capture <directorio-de-salida>

#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <iostream>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
void savePng(const juce::Image& image, const juce::File& file)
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

std::unique_ptr<MockEngine> loadEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    EditionLimits limits;
    if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, limits, engine, error))
    {
        std::cerr << "No se pudo cargar el fixture: " << error << "\n";
        std::exit(2);
    }
    return engine;
}

juce::DragAndDropTarget::SourceDetails details(PluginId plugin, ChannelId from, juce::Point<int> where)
{
    return {CardZone::dragDescription(plugin, from), nullptr, where};
}

struct Shot
{
    Shot(Density d, int w, int h) : engine(loadEngine()), view(*engine, {d, ThemeMode::Dark, false})
    {
        view.setSize(w, h);
    }
    CardZone& zone(int i)
    {
        return view.column(i)->cards();
    }
    PluginId pluginAt(int channel, int slot)
    {
        return engine->state().channels[static_cast<std::size_t>(channel)].slots[static_cast<std::size_t>(slot)].id;
    }
    ChannelId channelId(int i)
    {
        return engine->state().channels[static_cast<std::size_t>(i)].id;
    }

    /// Captura la vista y pone encima la tarjeta arrastrada (semitransparente) en `where` (coordenadas de la vista).
    /// La imagen del arrastre se toma antes de marcar la tarjeta de origen como hueco, como hace la app.
    void grab(PluginId dragged)
    {
        for (int i = 0; i < view.columnCount(); ++i)
            if (auto* card = view.column(i)->cards().cardFor(dragged))
            {
                ghost_ = card->createComponentSnapshot(card->getLocalBounds(), true, 1.0f);
                ghost_.multiplyAllAlphas(0.75f);
            }
    }
    void save(const juce::File& file, PluginId dragged, juce::Point<int> where, bool ghost = true)
    {
        (void)dragged;
        auto image = view.createComponentSnapshot(view.getLocalBounds(), true, 1.0f);
        if (ghost && ghost_.isValid())
        {
            juce::Graphics g(image);
            g.drawImageAt(ghost_, where.x, where.y);
            // El puntero: un círculo en la esquina de agarre.
            g.setColour(juce::Colours::white);
            g.fillEllipse(static_cast<float>(where.x) + 12.0f, static_cast<float>(where.y) + 12.0f, 10.0f, 10.0f);
        }
        savePng(image, file);
    }
    juce::Image ghost_;

    /// Posición de la vista que corresponde a la coordenada `y` de la zona de una tira.
    juce::Point<int> viewPoint(int column, int zoneY, int dx = 30)
    {
        return view.getLocalPoint(&zone(column), juce::Point<int>(dx, zoneY));
    }

    std::unique_ptr<MockEngine> engine;
    RackView view;
};
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws076-capture <directorio>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    const auto file = [&](const juce::String& name) { return out.getChildFile("05-" + name + ".png"); };

    for (const Density d : {Density::Normal, Density::Touch})
    {
        const juce::String dn = d == Density::Touch ? "tactil" : "normal";
        const int w = d == Density::Touch ? 1920 : 1366, h = d == Density::Touch ? 1002 : 690;
        {
            // Mover: línea de inserción entre tarjetas de otra tira; la de origen queda como hueco de trazos.
            Shot s(d, w, h);
            const auto dragged = s.pluginAt(1, 0);
            s.grab(dragged);
            s.zone(1).setDraggedPlugin(dragged);
            auto& dest = s.zone(2);
            const int y = dest.cardSpans().at(0).bottom;
            dest.itemDragMove(details(dragged, s.channelId(1), {20, y}));
            s.save(file("arrastre-mover-" + dn), dragged, s.viewPoint(2, y + 20, 10));
        }
        {
            // Copiar con Ctrl/Alt: «Copiar aquí».
            Shot s(d, w, h);
            const auto dragged = s.pluginAt(1, 0);
            s.grab(dragged);
            s.zone(1).setDraggedPlugin(dragged);
            auto& dest = s.zone(2);
            dest.copyModifier = [] { return true; };
            const int y = dest.cardSpans().at(0).bottom;
            dest.itemDragMove(details(dragged, s.channelId(1), {20, y}));
            s.save(file("arrastre-copiar-" + dn), dragged, s.viewPoint(2, y + 20, 10));
        }
        {
            // Reemplazar: encima de una tarjeta.
            Shot s(d, w, h);
            const auto dragged = s.pluginAt(1, 0);
            s.grab(dragged);
            s.zone(1).setDraggedPlugin(dragged);
            auto& dest = s.zone(2);
            const auto span = dest.cardSpans().at(0);
            const int y = (span.top + span.bottom) / 2;
            dest.itemDragMove(details(dragged, s.channelId(1), {20, y}));
            s.save(file("arrastre-reemplazar-" + dn), dragged, s.viewPoint(2, y + 10, 10));
        }
        {
            // Confirmación en línea de reemplazar.
            Shot s(d, w, h);
            const auto dragged = s.pluginAt(1, 0);
            s.grab(dragged);
            auto& dest = s.zone(2);
            const auto span = dest.cardSpans().at(0);
            dest.itemDropped(details(dragged, s.channelId(1), {20, (span.top + span.bottom) / 2}));
            s.save(file("confirmar-reemplazar-" + dn), dragged, {0, 0}, false);
        }
        {
            // SHOW: destino no permitido con su motivo.
            Shot s(d, w, h);
            std::cout << s.view.runAction("show:1") << "\n";
            const auto dragged = s.pluginAt(1, 0);
            s.grab(dragged);
            auto& dest = s.zone(2);
            const int y = dest.cardSpans().at(0).bottom;
            dest.itemDragMove(details(dragged, s.channelId(1), {20, y}));
            s.save(file("arrastre-show-" + dn), dragged, s.viewPoint(2, y + 20, 10));
        }
    }
    {
        // Táctil: al soltar entre tiras, «Mover aquí / Copiar aquí».
        Shot s(Density::Touch, 1920, 1002);
        const auto dragged = s.pluginAt(1, 0);
        s.grab(dragged);
        s.zone(2).itemDropped(details(dragged, s.channelId(1), {20, 100000}));
        s.save(file("menu-mover-copiar-tactil"), dragged, {0, 0}, false);
    }
    {
        // Pulsación larga cumplida con el dedo: la tarjeta se marca (borde accent).
        Shot s(Density::Touch, 1920, 1002);
        const auto plugin = s.pluginAt(1, 0);
        auto* card = s.zone(1).cardFor(plugin);
        const auto now = juce::Time::getCurrentTime();
        card->mouseDown(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), juce::Point<float>(20, 20),
                                         juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, card,
                                         card, now, juce::Point<float>(20, 20), now, 1, false));
        juce::MessageManager::getInstance()->runDispatchLoopUntil(380);
        s.save(file("pulsacion-larga-tactil"), plugin, {0, 0}, false);
    }
    std::cout << "listo\n";
    return 0;
}
