#pragma once

#include "backlinedsp/ui/DesignComponent.h"
#include "backlinedsp/ui/IconButton.h"

#include <functional>
#include <memory>
#include <vector>

namespace backlinedsp::ui
{
enum class ParamKind
{
    Continuous, ///< arrastre horizontal relativo
    Toggle,     ///< booleano: se alterna con un toque
    Choice      ///< lista de hasta 4 opciones: avanza con un toque
};

struct ParamModel
{
    std::string name;      ///< UTF-8
    std::string valueText; ///< el texto que manda el motor (`params[].text`), con su unidad
    float norm = 0.0f;     ///< 0..1
    float defaultNorm = 0.0f;
    bool bipolar = false;  ///< la franja nace del centro
    bool available = true; ///< false: plugin no listo, se enseña «—» y no responde
    ParamKind kind = ParamKind::Continuous;
    int choiceCount = 2; ///< sólo `Choice`
};

/// Barra de parámetro: alto `ctl`, ancho mínimo `paramMin`, fondo `surface3`, el nombre
/// a la izquierda (`caption` `fg2`, con elipsis) y el valor a la derecha (`valueSmall` Mono `fg`). El relleno es una
/// franja de 4 px `accent` en el borde inferior, nunca bajo el texto; en los bipolares nace del centro.
///
/// Interacción: arrastrar en horizontal es relativo (todo el ancho recorre el rango; Mayús lo hace 10 veces más fino);
/// un toque sin arrastre no cambia nada; doble toque = valor por defecto; ← → mueven un 1 % (Mayús 0,1 %); un
/// booleano se alterna con un toque y una lista avanza con un toque. Arrastrando lleva borde de 2 px `accent`.
///
/// API: `setParam`, `onNormChanged(norm)`, `onGesture(begin)`. @thread main
class ParamBar : public DesignComponent
{
public:
    ParamBar()
    {
        setWantsKeyboardFocus(true);
    }

    void setParam(ParamModel param);
    [[nodiscard]] const ParamModel& param() const noexcept
    {
        return param_;
    }
    [[nodiscard]] bool dragging() const noexcept
    {
        return dragging_;
    }
    /// ¿El valor (tal como se pinta, con la unidad recortada si hace falta) cabe en los 3/5 del ancho que se le dan?
    [[nodiscard]] bool valueFits() const;

    [[nodiscard]] bool isInteractive() const override
    {
        return true;
    }

    std::function<void(float)> onNormChanged;
    std::function<void(bool)> onGesture;

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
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
    void change(float norm);
    void advanceDiscrete();
    [[nodiscard]] float stepNorm() const;

    struct Shown
    {
        juce::String text;
        TypeRole role;
    };
    [[nodiscard]] Shown shown() const;
    [[nodiscard]] juce::String valueFor(TypeRole role) const;
    [[nodiscard]] int valueBudget() const;

    ParamModel param_;
    bool dragging_ = false;
    bool moved_ = false;
    float lastX_ = 0.0f;
};

/// Mini-panel de parámetros clave: se despliega en línea bajo su tarjeta y del mismo ancho, con fondo
/// `surface`, borde superior `line` y relleno `stripPad`. De 2 a 8 barras de parámetro en 1 o 2 columnas (2 si
/// `ancho − 2·stripPad >= 2·paramMin + gap`), filas de `ctl` con `cardGap` entre ellas, y una última fila de acciones:
/// «⋯ Más» (sólo si la cabecera de la tarjeta no muestra «⋯») y «Abrir todo ›», que lleva a la pantalla de plugin por
/// la sección Clave. Se abre y se cierra sin animación. Cuántos parámetros caben lo decide la disposición de la tira
/// (WS-073); aquí se acota a 2..8.
///
/// API: `setParams`, `setShowMoreButton`, `onParamChanged(index, norm)`, `onParamGesture(index, begin)`, `onMore`,
/// `onOpenAll`; `heightFor(...)` para dimensionarlo. @thread main
class MiniPanel : public DesignComponent
{
public:
    static constexpr int minParams = 2;
    static constexpr int maxParams = 8;

    MiniPanel();

    void setParams(std::vector<ParamModel> params);
    void setShowMoreButton(bool show);
    [[nodiscard]] int paramCount() const noexcept
    {
        return static_cast<int>(bars_.size());
    }
    [[nodiscard]] ParamBar& bar(int index)
    {
        return *bars_[static_cast<std::size_t>(index)];
    }
    [[nodiscard]] const IconButton& openAllButton() const noexcept
    {
        return openAll_;
    }
    [[nodiscard]] const IconButton& moreButton() const noexcept
    {
        return more_;
    }

    /// Columnas que caben en `width` (1 o 2).
    [[nodiscard]] static int columnsFor(int width, const LayoutMetrics& m) noexcept;
    /// Alto del panel con `params` parámetros (acotado a 2..8) en `columns` columnas: borde de 1 px, relleno,
    /// las filas de parámetros y la fila de acciones.
    [[nodiscard]] static int heightFor(int params, int columns, const LayoutMetrics& m) noexcept;
    [[nodiscard]] int preferredHeight() const;

    std::function<void(int, float)> onParamChanged;
    std::function<void(int, bool)> onParamGesture;
    std::function<void()> onMore;
    std::function<void()> onOpenAll;

    void paint(juce::Graphics&) override;
    void resized() override;

protected:
    void styleChanged() override;

private:
    std::vector<std::unique_ptr<ParamBar>> bars_;
    IconButton more_, openAll_;
    bool showMore_ = true;
};
} // namespace backlinedsp::ui
