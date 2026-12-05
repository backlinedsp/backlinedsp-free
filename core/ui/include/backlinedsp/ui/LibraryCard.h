#pragma once

#include "backlinedsp/ui/DesignComponent.h"
#include "backlinedsp/ui/PluginFamily.h"
#include "backlinedsp/ui/rack/CardLogic.h"

#include <functional>
#include <memory>
#include <string>

namespace backlinedsp::ui
{
struct LibraryCardModel
{
    std::string name;        ///< UTF-8
    std::string meta;        ///< «Fabricante · Familia»
    std::string format;      ///< «VST3», «CLAP», «AU»: se añade a la meta si cabe
    std::string vendor;      ///< para el glifo
    double latencyMs = -1.0; ///< < 0 = sin medir («?»)
    bool exceeds = false;    ///< la latencia, ella sola, supera el presupuesto
    bool favorite = false;
    bool selected = false;
    PluginFamily family = PluginFamily::Other;
    juce::Image thumbnail; ///< miniatura del catálogo (WS-086 b); nula = glifo
};

/// Tarjeta de la biblioteca de plugins (WS-078): la anatomía de la tarjeta llena (caja de identidad con glifo o
/// miniatura 4:3, nombre en `bodyStrong`, «fabricante · familia» en `caption`) con la latencia a la derecha y la
/// estrella de favorito. Alto = `cardFull`. La latencia que ella sola pasa del presupuesto va en `accentText` con la
/// palabra «excede» (no sólo en color).
///
/// Gestos: un toque selecciona (`onSelect`); un toque en la estrella (`onToggleFavorite`); arrastrar lleva el plugin a
/// una tira del Rack (`onDragStart`; ratón: 8 px; dedo o densidad Táctil: mantener 300 ms y arrastrar, antes de eso
/// mover es desplazar la lista). Enter o Espacio seleccionan. @thread main
class LibraryCard : public DesignComponent, private juce::Timer
{
public:
    static constexpr int kDragThreshold = 8;
    static constexpr int kArmMs = 300;

    LibraryCard() = default;
    ~LibraryCard() override
    {
        stopTimer();
    }

    void setModel(LibraryCardModel model);
    [[nodiscard]] const LibraryCardModel& model() const noexcept
    {
        return model_;
    }
    void setShowMode(bool show);
    [[nodiscard]] static int heightFor(const LayoutMetrics& m) noexcept
    {
        return m.cardFull;
    }

    struct Layout
    {
        juce::Rectangle<int> box, text, latency, star;
        bool thumbnail = false;
    };
    [[nodiscard]] Layout layout() const;

    [[nodiscard]] bool isInteractive() const override
    {
        return true;
    }
    [[nodiscard]] bool isArmed() const noexcept
    {
        return armed_;
    }
    void setDragging(bool dragging);

    std::function<void()> onSelect;
    std::function<void()> onToggleFavorite;
    std::function<void(const juce::MouseEvent&)> onDragStart;
    std::function<void()> onDragBlocked; ///< intento de arrastre con SHOW activo

    void paint(juce::Graphics&) override;
    void paintOverChildren(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress&) override;
    void focusGained(FocusChangeType) override
    {
        repaint();
    }
    void focusLost(FocusChangeType) override
    {
        repaint();
    }

protected:
    void styleChanged() override
    {
        repaint();
    }
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    void timerCallback() override;

    LibraryCardModel model_;
    bool showMode_ = false;
    bool pressed_ = false;
    bool armed_ = false;
    bool touchLike_ = false;
    bool dragStarted_ = false;
    bool onStar_ = false;
    bool dragging_ = false;
};
} // namespace backlinedsp::ui
