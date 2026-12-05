// WS-269 (d2b): capturas SIN ventana de lo que la ventana presta a las extensiones: Ajustes con una sección aportada
// (Normal y Táctil, al ancho mínimo de la ventana, oscuro y claro, editable, en sólo lectura con SHOW y bloqueada) y la
// lista de avisos con un aviso de una extensión. Una extensión de demostración (core/ui no sabe de licencias). Nunca se
// crea una ventana de escritorio, no se abre ningún diálogo ni dispositivo y no se simula entrada.
// Uso: backlinedsp-ws269b-capture <directorio>.

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/RackBars.h"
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

class DemoSectionView final : public ext::ExtensionView
{
public:
    explicit DemoSectionView(bool editable) : editable_(editable)
    {
    }
    int layoutFor(int width) override
    {
        (void)width;
        return metrics().ctl * 5;
    }
    void paint(juce::Graphics& g) override
    {
        g.setColour(colour(tokens().surface2));
        g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(static_cast<float>(metrics().margin)),
                               static_cast<float>(metrics().radiusCard));
        g.setColour(colour(tokens().fg));
        g.setFont(font(TypeRole::BodyStrong));
        g.drawFittedText(ws("Sección aportada por una extensión"),
                         getLocalBounds().reduced(metrics().margin * 2).removeFromTop(metrics().ctl),
                         juce::Justification::centredLeft, 1);
        g.setColour(colour(tokens().fg2));
        g.setFont(font(TypeRole::Body));
        g.drawFittedText(ws(editable_ ? "Editable: Ajustes se puede cambiar." : "Sólo lectura (SHOW o bloqueada)."),
                         getLocalBounds().reduced(metrics().margin * 2).withTrimmedTop(metrics().ctl),
                         juce::Justification::topLeft, 2);
    }

private:
    bool editable_;
};

class DemoExtension final : public ext::UiExtension
{
public:
    explicit DemoExtension(ext::Availability state) : state_(state)
    {
    }
    [[nodiscard]] std::string_view id() const noexcept override
    {
        return "demo.sec";
    }
    [[nodiscard]] ext::Availability availability() const noexcept override
    {
        return state_;
    }
    [[nodiscard]] ext::LockInfo lockInfo() const override
    {
        return {};
    }
    std::vector<ext::SettingsContribution> settingsSections() override
    {
        ext::SettingsContribution section;
        section.id = "demo.sec";
        section.title = "Licencia";
        section.create = [](ext::ExtensionContext&, bool editable) -> std::unique_ptr<ext::ExtensionView>
        { return std::make_unique<DemoSectionView>(editable); };
        return {std::move(section)};
    }
    void attach(ext::ExtensionContext& context) override
    {
        context_ = &context;
    }
    ext::ExtensionContext* context() const noexcept
    {
        return context_;
    }

private:
    ext::Availability state_;
    ext::ExtensionContext* context_ = nullptr;
};

struct ShellRig
{
    ShellRig(Density d, ThemeMode theme, ext::Availability state, bool withExtension = true)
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
        {
            demo = std::make_shared<DemoExtension>(state);
            o.extensions.push_back(demo);
        }
        shell = std::make_unique<AppShell>(*engine, o);
        const auto minimum = minimumWindowSizeFor(d, TextScale::Normal);
        shell->setSize(minimum.width, minimum.height); // el ancho mínimo de la ventana
        shell->setTextFocusProbe([] { return false; });
        shell->setVisible(true);
        shell->refresh(now);
        tick();
    }
    void tick()
    {
        now += 100;
        shell->refresh(now);
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<AppShell> shell;
    std::shared_ptr<DemoExtension> demo;
    juce::uint32 now = 1000;
};
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws269b-capture <directorio>\n";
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

            // 1. Ajustes en «Datos y sesión»: el botón de la sección aportada tras las de core.
            {
                ShellRig rig(density, theme, ext::Availability::Available);
                rig.shell->openSettings(SettingsSection::Data);
                rig.tick();
                save(*rig.shell, file("30-ajustes-boton-de-seccion"));
            }
            // 2. La sección aportada elegida, editable.
            {
                ShellRig rig(density, theme, ext::Availability::Available);
                rig.shell->openSettings(std::string_view("demo.sec"));
                rig.tick();
                save(*rig.shell, file("31-ajustes-seccion-aportada"));
            }
            // 3. Con SHOW: la vista se vuelve a crear en sólo lectura.
            {
                ShellRig rig(density, theme, ext::Availability::Available);
                rig.shell->openSettings(std::string_view("demo.sec"));
                (void)rig.engine->setShowMode(true);
                rig.engine->update(0.1);
                rig.tick();
                rig.tick();
                save(*rig.shell, file("32-ajustes-seccion-con-show"));
            }
            // 4. Bloqueada: el botón atenuado y la vista en sólo lectura.
            {
                ShellRig rig(density, theme, ext::Availability::Locked);
                rig.shell->openSettings(std::string_view("demo.sec"));
                rig.tick();
                save(*rig.shell, file("33-ajustes-seccion-bloqueada"));
            }
            // 5. La lista de avisos con un aviso de la extensión (con botón), entre otros dos del motor.
            {
                ShellRig rig(density, theme, ext::Availability::Available);
                rig.shell->postAlert("ui.demo", "Un aviso del motor, para comparar.");
                ext::ExtensionAlert alert;
                alert.extensionId = "demo.sec";
                alert.key = "estado";
                alert.text = "Texto de un aviso de una extensión: ámbar, sin rojo, con su botón.";
                alert.actionLabel = "Abrir Ajustes";
                alert.actionId = "demo.abrir";
                rig.demo->context()->postAlert(alert);
                rig.tick();
                rig.shell->openAlertList();
                rig.tick();
                save(*rig.shell, file("40-lista-con-aviso-de-extension"));
            }
        }
    return 0;
}
