// WS-269 (d2a): capturas SIN ventana de la paleta con una entrada bloqueada (atenuada, con el rótulo a la derecha), de
// su línea de motivo y de la pestaña que se atenúa en caliente cuando el motor cambia el estado de un módulo. Una
// extensión de demostración (core/ui no sabe de licencias) lee `engineModules()` en `handleChange`. Normal y Táctil,
// oscuro y claro. Nunca se crea una ventana de escritorio, no se abre ningún dispositivo de audio y no se simula
// entrada. Uso: backlinedsp-ws269a-capture <directorio>.

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/CortesPanel.h"
#include "backlinedsp/ui/extension/UiExtension.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
constexpr std::int64_t kNow = 1'800'000'000'000;

void save(juce::Component& c, const juce::File& file)
{
    const auto image = c.createComponentSnapshot(c.getLocalBounds(), true, 1.0f);
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto stream = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        png.writeImageToStream(image, *stream);
    }
    std::cout << "guardado " << file.getFullPathName() << "\n";
}

class DemoView final : public ext::ExtensionView
{
public:
    int layoutFor(int width) override
    {
        (void)width;
        return metrics().ctl * 6;
    }
    void paint(juce::Graphics& g) override
    {
        g.setColour(colour(tokens().surface2));
        g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(static_cast<float>(metrics().margin)),
                               static_cast<float>(metrics().radiusCard));
        g.setColour(colour(tokens().fg));
        g.setFont(font(TypeRole::Body));
        g.drawFittedText(ws("Vista de la función de demostración"), getLocalBounds().reduced(metrics().margin * 2),
                         juce::Justification::centred, 2);
    }
};

/// Sigue el módulo `demo.mod` del motor: «locked» en su estado la bloquea.
class DemoExtension final : public ext::UiExtension
{
public:
    [[nodiscard]] std::string_view id() const noexcept override
    {
        return "demo.hot";
    }
    [[nodiscard]] ext::Availability availability() const noexcept override
    {
        return current_;
    }
    [[nodiscard]] ext::LockInfo lockInfo() const override
    {
        ext::LockInfo info;
        info.title = "Función de BacklineDSP Pro";
        info.reason = "La prueba terminó el 14 dic 2026. Lo que esta sesión ya tiene programado se sigue aplicando.";
        info.actionLabel = "Cargar licencia…";
        info.actionId = "demo.cargar";
        info.line = "Función de BacklineDSP Pro: la prueba terminó el 14 dic 2026.";
        info.badge = "Pro · sin licencia";
        return info;
    }
    void handleChange(const RackChange&) override
    {
        if (context_ == nullptr)
            return;
        const auto& modules = context_->engineModules();
        const auto it = modules.state.find("demo.mod");
        current_ = it != modules.state.end() && it->second.find("locked") != std::string::npos
                       ? ext::Availability::Locked
                       : ext::Availability::Available;
    }
    void attach(ext::ExtensionContext& context) override
    {
        context_ = &context;
    }
    std::vector<ext::CutsTabContribution> cutsTabs() override
    {
        ext::CutsTabContribution tab;
        tab.id = "demo.tab";
        tab.title = "Procesos";
        tab.accessibleName = "Pestaña Procesos del equipo";
        tab.create = [](ext::ExtensionContext&) -> std::unique_ptr<ext::ExtensionView>
        { return std::make_unique<DemoView>(); };
        return {std::move(tab)};
    }
    std::vector<ext::PaletteContribution> paletteCommands() override
    {
        ext::PaletteContribution command;
        command.id = "demo.open";
        command.title = "Procesos del equipo (CPU y memoria)";
        command.alias = "procesos";
        command.run = [](ext::ExtensionContext& context) { context.openCutsPanel("demo.tab"); };
        return {std::move(command)};
    }

private:
    ext::ExtensionContext* context_ = nullptr;
    ext::Availability current_ = ext::Availability::Available;
};

EngineModules demoModule(const char* state)
{
    EngineModules modules;
    modules.active = {"demo.mod"};
    modules.state["demo.mod"] = state;
    return modules;
}

struct ShellRig
{
    ShellRig(Density d, ThemeMode theme, int width, int height, bool withExtension)
    {
        std::string error;
        if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine,
                                  error))
        {
            std::cerr << "No se pudo cargar el fixture: " << error << "\n";
            std::exit(2);
        }
        AppShellOptions o;
        o.density = d;
        o.theme = theme;
        o.animate = false;
        o.autoRefresh = false;
        if (withExtension)
            o.extensions.push_back(std::make_shared<DemoExtension>());
        shell = std::make_unique<AppShell>(*engine, o);
        shell->setSize(width, height);
        shell->setTextFocusProbe([] { return false; });
        shell->setVisible(true);
        shell->refresh(now);
        shell->rack().topBar().setClock([] { return kNow; });
        shell->rack().cutsPanel().setClock([] { return kNow; });
        tick();
    }
    void tick()
    {
        now += 100;
        shell->refresh(now);
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;
};
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws269a-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    for (const auto theme : {ThemeMode::Dark, ThemeMode::Light})
        for (const auto density : {Density::Normal, Density::Touch})
        {
            const std::string tag = std::string(density == Density::Touch ? "tactil" : "normal") +
                                    (theme == ThemeMode::Light ? "-claro" : "-oscuro");
            const auto file = [&](const char* name)
            { return out.getChildFile(juce::String(name) + "-" + tag + ".png"); };

            // 1. La paleta con la entrada bloqueada: lista completa y filtrada.
            {
                ShellRig rig(density, theme, 1366, 768, true);
                rig.engine->setEngineModules(demoModule("locked"));
                rig.shell->openPalette();
                // La entrada atenuada a la vista y sin elegir (la elegida pinta con los colores de la selección).
                auto& palette = rig.shell->palette();
                int mine = 0;
                for (std::size_t i = 0; i < palette.results().size(); ++i)
                    if (palette.results()[i].dimmed)
                        mine = static_cast<int>(i);
                palette.select(mine + 1 < static_cast<int>(palette.results().size()) ? mine + 1 : mine - 1);
                save(*rig.shell, file("10-paleta-bloqueada"));
                palette.setQuery("procesos");
                save(*rig.shell, file("11-paleta-bloqueada-elegida"));
                // 2. Al elegirla, el motivo sale en la línea de la franja de modos.
                (void)rig.shell->palette().runSelected();
                rig.tick();
                save(*rig.shell, file("12-linea-de-motivo"));
            }
            // 3. La paleta con la entrada disponible (referencia: sin atenuar).
            {
                ShellRig rig(density, theme, 1366, 768, true);
                rig.engine->setEngineModules(demoModule("available"));
                rig.shell->openPalette();
                rig.shell->palette().setQuery("procesos");
                save(*rig.shell, file("13-paleta-disponible"));
            }
            // 4. La pestaña que se atenúa y vuelve en caliente (el panel sigue abierto en ella).
            {
                ShellRig rig(density, theme, 1366, 768, true);
                rig.engine->setEngineModules(demoModule("available"));
                rig.shell->rack().openCutsPanelOn("demo.tab");
                rig.tick();
                save(*rig.shell, file("20-pestana-disponible"));
                rig.engine->setEngineModules(demoModule("locked"));
                rig.tick();
                save(*rig.shell, file("21-pestana-bloqueada-en-caliente"));
                rig.engine->setEngineModules(demoModule("available"));
                rig.tick();
                save(*rig.shell, file("22-pestana-disponible-de-vuelta"));
            }
        }
    return 0;
}
