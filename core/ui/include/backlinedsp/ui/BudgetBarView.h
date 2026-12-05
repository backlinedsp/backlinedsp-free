#pragma once

#include "backlinedsp/ui/DesignComponent.h"
#include "backlinedsp/ui/rack/PluginLibraryLogic.h"

namespace backlinedsp::ui
{
/// Barra de presupuesto de latencia de la v2 (WS-048 b): la latencia propia del canal frente al presupuesto.
/// Verde hasta el 70 %, ámbar hasta el 100 % y rojo por encima, siempre con el número y una palabra («1,2 / 5 ms ·
/// dentro»), un icono y color de texto propio; el color nunca va solo. Sin presupuesto no dibuja nada. La lógica
/// (umbrales, textos) es `budgetBar()` de PluginLibraryLogic.h; este componente sólo la pinta.
///
/// API: `setBudget(budgetMs, usedMs)`; `preferredHeight()`. Informativa: no recibe toques.
/// @thread main
class BudgetBarView : public DesignComponent
{
public:
    void setBudget(float budgetMs, double usedMs);
    [[nodiscard]] const BudgetBar& bar() const noexcept
    {
        return bar_;
    }
    [[nodiscard]] int preferredHeight() const;
    [[nodiscard]] int idealWidth() const;
    [[nodiscard]] bool contentFits() const override
    {
        return bar_.level == BudgetLevel::None || getWidth() >= idealWidth();
    }

    void paint(juce::Graphics&) override;

protected:
    void styleChanged() override
    {
        repaint();
    }

private:
    BudgetBar bar_;
};
} // namespace backlinedsp::ui
