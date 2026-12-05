#pragma once

// WS-150: atenuación (`setAlpha`) sin capas de transparencia del tamaño de todo el recorte del padre.
//
// En JUCE 8 (`Component::paintComponentAndChildren`) un hijo con alfa < 1 se pinta SIN reducir el recorte a sus
// límites, y `paintEntireComponent` abre `beginTransparencyLayer` con el recorte entero del padre: un botón atenuado de
// 178x44 dentro de una vista de 1366x648 crea, borra y compone una imagen de 1366x648. Medido (WS-150): 5,3 ms por
// botón atenuado en ChannelsView; ocho atenuados son 18 de los 23 ms de un repintado completo de Canales.
//
// `ClippedAlphaImage` hace lo mismo que JUCE (la misma capa de transparencia con el mismo alfa y el mismo pintado del
// componente) pero reduce primero el recorte a los límites del componente, de modo que la capa mide lo que mide el
// botón. Se instala sólo mientras el alfa es < 1 (`setClippedAlpha`). Sólo se usa en controles cuyo resultado en
// pantalla se ha comprobado píxel a píxel: en algunos componentes
// (IconButton, filas con borde redondeado) cambia el redondeo de unos pocos píxeles de borde y NO se usa.
// @thread main

#include <juce_gui_basics/juce_gui_basics.h>

namespace backlinedsp::ui
{
class ClippedAlphaImage final : public juce::CachedComponentImage
{
public:
    explicit ClippedAlphaImage(juce::Component& owner) : owner_(owner)
    {
    }

    void paint(juce::Graphics& g) override
    {
        juce::Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(owner_.getLocalBounds());
        if (g.isClipEmpty() || owner_.getAlpha() <= 0.0f)
            return;
        g.beginTransparencyLayer(owner_.getAlpha());
        owner_.paintEntireComponent(g, true); // true: el alfa ya lo aplica la capa
        g.endTransparencyLayer();
    }

    // No guarda imagen: cada repintado vuelve a dibujar el componente, igual que antes.
    bool invalidateAll() override
    {
        return true;
    }
    bool invalidate(const juce::Rectangle<int>&) override
    {
        return true;
    }
    void releaseResources() override
    {
    }

private:
    juce::Component& owner_;
};

/// Como `Component::setAlpha`, pero con la capa recortada a los límites del componente mientras esté atenuado.
inline void setClippedAlpha(juce::Component& component, float alpha)
{
    const bool dimmed = alpha < 1.0f;
    if (dimmed && component.getCachedComponentImage() == nullptr)
        component.setCachedComponentImage(new ClippedAlphaImage(component));
    else if (!dimmed && component.getCachedComponentImage() != nullptr)
        component.setCachedComponentImage(nullptr);
    component.setAlpha(alpha);
}
} // namespace backlinedsp::ui
