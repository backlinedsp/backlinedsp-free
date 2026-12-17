#pragma once

// WS-154: ayuda emergente de la interfaz y modo ayuda («?»).
//
// Una sola capa propia, hija del componente raíz (el Rack), que dibuja la burbuja de ayuda como componente de la propia
// ventana: no usa `juce::TooltipWindow` porque ésa crea una ventana de escritorio al mostrarse (roba el primer plano,
// no se puede capturar fuera de pantalla ni probar sin abrir ventanas) y no sirve con el dedo.
// La burbuja sólo existe en el modo ayuda (botón «?», WS-194): la capa cubre toda la ventana, se traga los toques (no
// ejecutan la acción del control) y enseña al instante la ayuda del control que hay bajo el puntero o el dedo, al pasar
// el ratón o al tocar; la burbuja se queda tras soltar. Fuera del modo no sale ninguna burbuja por dejar el ratón
// quieto. Se sale con otro toque en «?» o con Esc. Una franja de aviso (cómo salir) se ve hasta el primer toque.
// Un componente con ayuda puede implementar `help::PointHelpProvider` para explicar lo que hay bajo el puntero (la
// Cadena: el nodo o el cable señalado).
// La burbuja se aparta del hueco del editor de plugin acoplado (WS-128) para no quedar debajo de la ventana nativa.
// Mientras no hay burbuja ni modo ayuda la capa está oculta: no cambia el pintado ni el coste de nada.
// @thread main

#include "backlinedsp/ui/DesignComponent.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/IconButton.h"
#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/rack/HelpLogic.h"

#include <functional>
#include <optional>

namespace backlinedsp::ui
{
/// Botón «?» de la franja de modos: un IconButton con el signo de interrogación en lugar de un icono.
class HelpButton final : public IconButton
{
public:
    HelpButton()
    {
        setToggleable(false); // el estado lo decide `HelpLayer`, no el toque
        setAccessibleName(tr("app.shell.help.button"));
    }
    void paint(juce::Graphics& g) override;
};

/// Zona sin pintado que da ayuda a un texto pintado de una barra (CPU, xruns, contador...). Tocarla no hace nada.
class HelpZone final : public juce::Component
{
public:
    explicit HelpZone(std::string_view helpId)
    {
        help::set(*this, helpId);
        setAccessible(false);
    }
};

class HelpLayer final : public DesignComponent
{
public:
    /// `root`: el componente cuyos descendientes tienen ayuda. La capa se añade a `root` por el que la construye.
    explicit HelpLayer(juce::Component& root);
    ~HelpLayer() override;

    using DesignComponent::setStyle;

    /// El botón «?»: tocarlo en modo ayuda sale del modo; su estado se refleja con `setToggled`.
    void setHelpButton(HelpButton* button) noexcept
    {
        button_ = button;
    }
    /// Componente que sigue recibiendo los toques en modo ayuda (PÁNICO: debe funcionar siempre). La capa no lo cubre
    /// y no muestra burbuja sobre él.
    void setPassThrough(juce::Component* component) noexcept
    {
        passThrough_ = component;
    }
    /// WS-160: la capa de la ventana principal (AppShell) atiende todo el árbol, también el Rack; la del Rack queda
    /// «suprimida»: sigue llevando el estado del modo (botón «?», PÁNICO, Esc) pero no recoge toques, no pinta ni
    /// enseña burbujas.
    void setSuppressed(bool suppressed) noexcept
    {
        suppressed_ = suppressed;
        if (suppressed_)
            hide();
    }
    [[nodiscard]] bool suppressed() const noexcept
    {
        return suppressed_;
    }
    /// WS-160: qué hacer cuando, en modo ayuda, se toca el botón «?» (por defecto, salir del modo). La ventana
    /// principal lo redirige al Rack, que es quien lleva el estado.
    std::function<void()> onHelpButtonTapped;
    /// Hueco del editor de plugin acoplado en coordenadas de `root` (nullopt = ninguno).
    void setEditorGapProvider(std::function<std::optional<juce::Rectangle<int>>()> provider)
    {
        gapProvider_ = std::move(provider);
    }

    // ---- Modo ayuda
    void setMode(bool on);
    [[nodiscard]] bool mode() const noexcept
    {
        return mode_;
    }
    std::function<void(bool)> onModeChanged;

    // ---- Burbuja (también para pruebas: no abre ventanas)
    /// Muestra ya la ayuda de `target` (o la de su ascendiente con ayuda). Sin ayuda, quita la burbuja. `rootPoint`
    /// (coordenadas de `root`) es el punto señalado: si el propietario es un `help::PointHelpProvider`, la burbuja
    /// explica lo que hay ahí; sin punto, o sin nada bajo él, da el texto general del propietario.
    void showFor(juce::Component* target, std::optional<juce::Point<int>> rootPoint = std::nullopt);
    /// Quita la burbuja.
    void hide();
    [[nodiscard]] bool bubbleVisible() const noexcept
    {
        return !bubbleText_.isEmpty();
    }
    [[nodiscard]] const juce::String& bubbleText() const noexcept
    {
        return bubbleText_;
    }
    /// Rectángulo de la burbuja en coordenadas de `root`.
    [[nodiscard]] juce::Rectangle<int> bubbleBounds() const noexcept
    {
        return bubbleRect_;
    }
    /// El componente cuya ayuda enseña la burbuja.
    [[nodiscard]] juce::Component* bubbleOwner() const noexcept
    {
        return owner_.getComponent();
    }

    /// El raíz cambió de tamaño: la capa (en modo ayuda) o la burbuja se recolocan.
    void rootResized()
    {
        if (mode_ || bubbleVisible())
        {
            if (bubbleVisible() && owner_ != nullptr)
                layoutBubble(*owner_);
            applyBounds();
        }
    }

    // juce::Component
    void paint(juce::Graphics&) override;
    bool hitTest(int x, int y) override;
    /// WS-160 (H6): en modo ayuda la capa tiene el foco del teclado y se traga Intro, Espacio y Tab (sin
    /// modificadores): un control enfocado no ejecuta su acción. Esc y el atajo de PÁNICO (con modificador) siguen
    /// hasta la ventana.
    bool keyPressed(const juce::KeyPress&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

protected:
    void styleChanged() override;

private:
    /// Componente con ayuda (o sin ella) bajo `p` (coordenadas de `root`), sin contar a la propia capa.
    juce::Component* probe(juce::Point<int> p);
    void layoutBubble(juce::Component& owner);
    void applyBounds();
    [[nodiscard]] juce::Rectangle<int> modeHintRect() const;
    [[nodiscard]] bool isHelpButton(const juce::Component* c) const;
    /// WS-160: ¿`p` (coordenadas de `root`) cae sobre el botón «?»? Una capa de la ventana (paleta, emparejado) lo
    /// tapa: en modo ayuda el toque sobre su sitio sale igualmente del modo.
    [[nodiscard]] bool overHelpButton(juce::Point<int> p) const;
    /// WS-160 (H1): ¿se ve el botón «?» (él y todos sus ascendientes hasta `root`)? Sin él no hay salida táctil: la
    /// capa no puede recoger toques.
    [[nodiscard]] bool helpButtonReachable() const;

    juce::Component& root_;
    HelpButton* button_ = nullptr;
    juce::Component::SafePointer<juce::Component> passThrough_;
    std::function<std::optional<juce::Rectangle<int>>()> gapProvider_;
    bool mode_ = false;
    bool suppressed_ = false;
    bool probing_ = false;
    juce::Component::SafePointer<juce::Component> owner_; ///< propietario de la ayuda que se enseña
    juce::String bubbleText_;
    juce::Rectangle<int> bubbleRect_;  ///< en coordenadas de `root`
    juce::Rectangle<int> anchorLocal_; ///< lo señalado dentro del propietario (vacío = todo el propietario)
    juce::Rectangle<int> avoidLocal_;  ///< zona del propietario que la burbuja no debe tapar (vacío = ninguna)
};
} // namespace backlinedsp::ui
