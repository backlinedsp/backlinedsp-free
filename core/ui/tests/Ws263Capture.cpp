// WS-263: capturas offscreen del panel de cortes con las tres pestañas (Avisos, Historial de cortes y una aportada
// llamada «Procesos») en Normal y Táctil, a 1366 px y al ancho mínimo de ventana. Sin ventanas de escritorio, sin
// dispositivo de audio y sin entrada simulada. Uso: backlinedsp-ws263-capture <directorio>.

#include "CaptureLanguage.h" // WS-328
#include "CaptureSamples.h"
#include "ExtTestSupport.h"
#include "backlinedsp/ui/CortesPanel.h"
#include "backlinedsp/ui/RackBars.h"

#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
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

void save(juce::Component& c, const juce::File& file)
{
    const auto image = c.createComponentSnapshot(c.getLocalBounds(), true, 1.0f);
    file.getParentDirectory().createDirectory();
    if (auto stream = file.createOutputStream())
    {
        stream->setPosition(0);
        stream->truncate();
        juce::PNGImageFormat png;
        png.writeImageToStream(image, *stream);
    }
    std::cout << "guardado " << file.getFullPathName() << '\n';
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    backlinedsp::ui::capture_lang::applyCaptureLanguage(); // WS-328: BACKLINEDSP_TEST_LANG (sin ella, español)
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws263-capture <directorio>" << std::endl;
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const std::string tag = density == Density::Touch ? "tactil" : "normal";
        for (const int width : {1366, minimumWindowSizeFor(density, TextScale::Normal).width})
        {
            juce::Component root;
            root.setSize(width, 420);
            CortesPanel panel;
            root.addChildComponent(panel);
            panel.setBounds(root.getLocalBounds());
            panel.setStyle(ThemeMode::Dark, density, TextScale::Normal);
            panel.setAlertsPart(true);
            testing::NullExtensionContext context;
            TitledExtension extension(backlinedsp::ui::capture_lang::sample(
                "Procesos", "Processes")); // WS-328: la pestaña es de la extensión de la maqueta
            panel.setExtensionTabs(testing::tabSpecsOf(extension, context));
            panel.open({width - 300, 4, 120, layoutFor(density, TextScale::Normal).ctl});
            panel.setTab("ws263.tab");
            for (auto* b : {&panel.alertsTabButton(), panel.tabButtonFor(""), panel.tabButtonFor("ws263.tab")})
                std::cout << tag << " " << width << " " << b->text() << ": ancho " << b->getWidth() << " (ideal "
                          << b->idealWidth() << ")\n";
            save(root, out.getChildFile("50-pestanas-" + juce::String(width) + "-" + tag + ".png"));
        }
    }
    return 0;
}
