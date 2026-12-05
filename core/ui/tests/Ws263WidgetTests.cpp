// WS-263: el reparto del ancho de las pestañas del panel de cortes. Con las tres pestañas de la Pro («Avisos»,
// «Historial de cortes» y una aportada) el último rótulo salía cortado en Normal. El panel no conoce «Procesos»: el
// test monta una extensión de prueba con un rótulo largo y comprueba que cada rótulo cabe en su botón (el texto en
// mayúsculas más el margen de `paintTab`) y que los botones caben en la tarjeta. Sin ventanas de escritorio. Nombres de
// TEST_CASE en ASCII.

#include "ExtTestSupport.h"
#include "backlinedsp/ui/CortesPanel.h"
#include "backlinedsp/ui/DesignComponent.h"
#include "backlinedsp/ui/RackBars.h"
#include "backlinedsp/ui/TypeScale.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

/// Mide un rótulo de pestaña con la misma fuente que `IconButton::paintTab`.
struct Probe : DesignComponent
{
    int labelWidth(const juce::String& text) const
    {
        return textWidth(consoleFont(ConsoleRole::ModeLabel), text.toUpperCase());
    }
};

class EmptyView final : public ext::ExtensionView
{
public:
    int layoutFor(int) override
    {
        return 80;
    }
};

/// Una extensión de prueba con una sola pestaña y el rótulo que se le diga.
class TitledExtension final : public ext::UiExtension
{
public:
    explicit TitledExtension(std::string title) : title_(std::move(title))
    {
    }
    [[nodiscard]] std::string_view id() const noexcept override
    {
        return "ws263.titled";
    }
    [[nodiscard]] ext::Availability availability() const noexcept override
    {
        return ext::Availability::Available;
    }
    [[nodiscard]] ext::LockInfo lockInfo() const override
    {
        return {};
    }
    void runAction(std::string_view, ext::ExtensionContext&) override
    {
    }
    std::vector<ext::CutsTabContribution> cutsTabs() override
    {
        ext::CutsTabContribution tab;
        tab.id = "ws263.tab";
        tab.title = title_;
        tab.accessibleName = title_;
        tab.create = [](ext::ExtensionContext&) -> std::unique_ptr<ext::ExtensionView>
        { return std::make_unique<EmptyView>(); };
        return {std::move(tab)};
    }

private:
    std::string title_;
};

struct Measured
{
    int cardWidth = 0;
    std::vector<std::string> fails;
    std::vector<juce::Rectangle<int>> bounds;
};

/// Abre el panel con «Avisos» + «Historial de cortes» + la pestaña de prueba y mide los botones.
Measured measure(Density density, int windowWidth, const std::string& title, bool withExtension = true)
{
    juce::Component root;
    root.setSize(windowWidth, 900);
    CortesPanel panel;
    root.addChildComponent(panel);
    panel.setBounds(root.getLocalBounds());
    panel.setStyle(ThemeMode::Dark, density, TextScale::Normal);
    panel.setAlertsPart(true);
    testing::NullExtensionContext context;
    TitledExtension extension(title);
    if (withExtension)
        panel.setExtensionTabs(testing::tabSpecsOf(extension, context));
    panel.open({windowWidth - 300, 4, 120, layoutFor(density, TextScale::Normal).ctl});

    Probe probe;
    probe.setStyle(ThemeMode::Dark, density, TextScale::Normal);
    const auto& m = layoutFor(density, TextScale::Normal);

    Measured out;
    std::vector<IconButton*> buttons{&panel.alertsTabButton(), panel.tabButtonFor("")};
    if (withExtension)
        buttons.push_back(panel.tabButtonFor("ws263.tab"));
    int right = 0;
    for (auto* b : buttons)
    {
        REQUIRE(b != nullptr);
        out.bounds.push_back(b->getBounds());
        const int need = m.gap + probe.labelWidth(b->text());
        if (b->getWidth() < need)
            out.fails.push_back(b->text().toStdString() + ": botón " + std::to_string(b->getWidth()) +
                                " px, rótulo pide " + std::to_string(need));
        right = std::max(right, b->getRight());
    }
    // La tarjeta es el padre de los botones.
    out.cardWidth = buttons.front()->getParentWidth();
    if (right > out.cardWidth)
        out.fails.push_back("los botones acaban en " + std::to_string(right) + " px y la tarjeta mide " +
                            std::to_string(out.cardWidth));
    return out;
}
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws263 the three tab labels fit their buttons in Normal and Touch at 1366 and the minimum width",
                 "[ws263]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const int minimum = minimumWindowSizeFor(density, TextScale::Normal).width;
        for (const int width : {1366, minimum})
        {
            for (const std::string title : {"Procesos", "Procesos PC"})
            {
                INFO("densidad " << (density == Density::Touch ? "Tactil" : "Normal") << ", ventana " << width
                                 << ", rotulo " << title);
                const auto r = measure(density, width, title);
                for (const auto& f : r.fails)
                    UNSCOPED_INFO(f);
                CHECK(r.fails.empty());
            }
        }
    }
}

TEST_CASE_METHOD(JuceFixture, "ws263 a label that cannot fit is detected by the check", "[ws263]")
{
    // Control del propio test: con un rótulo absurdo la comprobación tiene que fallar (si no, no mide nada).
    const auto r = measure(Density::Normal, 1366, std::string(80, 'W'));
    CHECK_FALSE(r.fails.empty());
}

TEST_CASE_METHOD(JuceFixture, "ws263 with only the two core tabs the widths are the ideal ones", "[ws263]")
{
    // Free: «Avisos» + «Historial de cortes» (sin pestaña aportada). Cada botón conserva su `idealWidth`.
    for (const auto density : {Density::Normal, Density::Touch})
    {
        juce::Component root;
        root.setSize(1366, 900);
        CortesPanel panel;
        root.addChildComponent(panel);
        panel.setBounds(root.getLocalBounds());
        panel.setStyle(ThemeMode::Dark, density, TextScale::Normal);
        panel.setAlertsPart(true);
        panel.open({1066, 4, 120, layoutFor(density, TextScale::Normal).ctl});
        // Sin extensiones no hay barra de pestañas: el panel de la Free con dos partes la tiene por `setAlertsPart`.
        REQUIRE(panel.hasTabBar());
        auto* alerts = &panel.alertsTabButton();
        auto* core = panel.tabButtonFor("");
        REQUIRE(core != nullptr);
        CHECK(alerts->getWidth() == alerts->idealWidth());
        CHECK(core->getWidth() == core->idealWidth());
    }
}
