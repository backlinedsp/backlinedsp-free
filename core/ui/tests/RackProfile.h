// WS-097: desglose del repintado del Rack, compartido por `backlinedsp-rack-measure --profile` y por los tests.
// Mide con el reloj de pared el tiempo medio de pintar cada hijo visible del Rack (y un nivel más: el contenido del
// viewport) sobre una imagen de SOFTWARE, y el de crear una imagen nativa. Sin ventana ni dispositivos.
#pragma once

#include "backlinedsp/ui/RackView.h"

#include <chrono>
#include <string>
#include <typeinfo>
#include <vector>

namespace backlinedsp::ui::profile
{
struct Row
{
    std::string name;
    double ms = 0.0;
    int depth = 0; ///< 0 = hijo directo del Rack; 1 = hijo del contenido del viewport
};

template <typename Fn> double averageMs(int frames, Fn&& fn)
{
    fn(); // calentamiento
    const auto t = std::chrono::steady_clock::now();
    for (int i = 0; i < frames; ++i)
        fn();
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count() / frames;
}

/// Pinta `c` (con sus hijos) en una imagen de software del tamaño de `parentBounds`, colocado donde está en su padre.
inline double paintChildMs(juce::Component& c, juce::Rectangle<int> parentBounds, int frames)
{
    juce::Image img(juce::Image::ARGB, std::max(1, parentBounds.getWidth()), std::max(1, parentBounds.getHeight()),
                    true, juce::SoftwareImageType());
    return averageMs(frames,
                     [&]
                     {
                         juce::Graphics g(img);
                         g.setOrigin(c.getPosition() - parentBounds.getPosition());
                         g.reduceClipRegion(c.getLocalBounds());
                         c.paintEntireComponent(g, false);
                     });
}

inline std::string shortName(const juce::Component& c)
{
    std::string n = typeid(c).name();
    for (const char* prefix : {"class ", "struct "})
        if (n.rfind(prefix, 0) == 0)
            n = n.substr(std::string(prefix).size());
    return n;
}

/// Un nivel de hijos directos y, bajo el viewport, los hijos de su contenido.
inline std::vector<Row> byComponent(RackView& rack, int frames)
{
    std::vector<Row> rows;
    for (auto* child : rack.getChildren())
    {
        if (!child->isVisible())
            continue;
        rows.push_back({shortName(*child), paintChildMs(*child, rack.getLocalBounds(), frames), 0});
        if (auto* vp = dynamic_cast<juce::Viewport*>(child))
            if (auto* content = vp->getViewedComponent())
                for (auto* g : content->getChildren())
                    if (g->isVisible())
                        rows.push_back({shortName(*g), paintChildMs(*g, content->getLocalBounds(), frames), 1});
    }
    return rows;
}

[[nodiscard]] inline double sumDirect(const std::vector<Row>& rows)
{
    double s = 0.0;
    for (const auto& r : rows)
        if (r.depth == 0)
            s += r.ms;
    return s;
}

/// Pinta el Rack entero (su fondo y todos los hijos) en una imagen de software ya creada.
inline double paintWholeMs(RackView& rack, int frames)
{
    juce::Image img(juce::Image::ARGB, rack.getWidth(), rack.getHeight(), true, juce::SoftwareImageType());
    return averageMs(frames,
                     [&]
                     {
                         juce::Graphics g(img);
                         rack.paintEntireComponent(g, true);
                     });
}

/// Crear una imagen NATIVA (Direct2D en Windows) del tamaño del Rack y un `Graphics` sobre ella, sin pintar nada.
inline double nativeImageCreationMs(juce::Rectangle<int> bounds, int frames)
{
    return averageMs(frames,
                     [&]
                     {
                         juce::Image im(juce::Image::ARGB, bounds.getWidth(), bounds.getHeight(), true);
                         juce::Graphics g(im);
                     });
}

/// El método histórico de `backlinedsp-rack-measure`: `createComponentSnapshot` con imagen nativa.
inline double nativeSnapshotMs(RackView& rack, int frames)
{
    return averageMs(frames, [&] { (void)rack.createComponentSnapshot(rack.getLocalBounds(), true, 1.0f); });
}
} // namespace backlinedsp::ui::profile
