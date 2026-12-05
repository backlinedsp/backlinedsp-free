#pragma once

// WS-225 (a): barra de bancos a la izquierda del Rack. Un botón por banco (numerados, grupos, «Buses») con su punto de
// actividad y, abajo y fijo, «Todos». Si los botones no caben en alto, la lista se desplaza (con barra y con el dedo).
// Sólo pinta lo que le da RackView; la lógica (qué bancos hay, la actividad, la geometría) vive en `rack/BankLogic`.

#include "backlinedsp/ui/WsButton.h"
#include "backlinedsp/ui/rack/BankLogic.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
class BankButton : public WsButton
{
public:
    explicit BankButton(std::string id) : id_(std::move(id))
    {
    }
    [[nodiscard]] const std::string& bankId() const noexcept
    {
        return id_;
    }
    /// Punto de actividad y marca («S» o «M»); el punto sólo se pinta si `showDot`.
    void setIndicator(BankActivity activity, std::string glyph, bool showDot);
    [[nodiscard]] BankActivity activity() const noexcept
    {
        return activity_;
    }
    [[nodiscard]] const std::string& glyph() const noexcept
    {
        return glyph_;
    }
    void paint(juce::Graphics&) override;

private:
    std::string id_;
    BankActivity activity_ = BankActivity::Silent;
    std::string glyph_;
    bool showDot_ = true;
};

class BankBar : public WsComponent
{
public:
    BankBar();

    /// Reconstruye los botones si cambió la lista de bancos (mismos ids y etiquetas = no hace nada).
    void setBanks(const std::vector<Bank>& banks, const std::string& selectedId);
    void setSelected(const std::string& id);
    [[nodiscard]] const std::string& selected() const noexcept
    {
        return selected_;
    }
    /// WS-225 (b): el botón «Todos» (vista general) lleva el punto rojo mientras algún canal tenga el pico retenido.
    void setOverviewAlert(int saturated);
    /// Actualiza el punto y la marca de un banco y su nombre accesible (no reconstruye nada). false = no cambió.
    bool setIndicator(const Bank& bank, BankActivity activity, const BankMarks& marks);

    [[nodiscard]] int buttonCount() const noexcept
    {
        return static_cast<int>(buttons_.size());
    }
    [[nodiscard]] BankButton* button(int index) noexcept
    {
        return index >= 0 && index < buttonCount() ? buttons_[static_cast<std::size_t>(index)].get() : nullptr;
    }
    [[nodiscard]] BankButton* button(const std::string& id) noexcept;
    [[nodiscard]] juce::Viewport& listViewport() noexcept
    {
        return list_;
    }
    [[nodiscard]] const BankBarLayout& layout() const noexcept
    {
        return layout_;
    }

    /// Un toque en un banco (el id). No cambia nada por sí sola: la vista decide.
    std::function<void(const std::string&)> onSelect;

    void resized() override;
    void paint(juce::Graphics&) override
    {
    }

protected:
    void styleChanged() override;

private:
    void rebuildLayout();

    class Holder : public juce::Component
    {
    };

    std::vector<Bank> banks_;
    std::string selected_;
    int alert_ = 0;
    std::vector<std::unique_ptr<BankButton>> buttons_; ///< en el orden de `banks_`
    juce::Viewport list_;
    Holder holder_;
    BankBarLayout layout_;
};
} // namespace backlinedsp::ui
