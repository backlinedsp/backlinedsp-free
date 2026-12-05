// WS-180 (e, ronda 2): capturas SIN ventana de `ConfirmButton` en sus dos usos y en cada estado: el botón PÁNICO
// (aspecto v2 de la barra superior, sin doble toque: apagado, activo y activo con la pulsacion larga a mitad, que es su
// "armado": se apaga manteniendo 1 s) y "Borrar" de Cues (aspecto v1, sin doble toque: reposo y con la pulsacion larga
// a mitad; y, para completar, el estado armado real de un boton con doble toque). Normal y Táctil, oscuro y claro. Los
// gestos entran por `pressAt`/`releaseAt` con el reloj interno (como las pruebas): ninguna entrada simulada del
// sistema, ninguna ventana, ningún dispositivo. No es un test; se lanza a mano:
//   backlinedsp-ws180e-capture <directorio-de-salida>

#include "backlinedsp/ui/ConfirmButton.h"
#include "backlinedsp/ui/Theme.h"

#include <iostream>
#include <memory>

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

struct Sheet : juce::Component
{
    Theme theme;
    std::vector<std::unique_ptr<ConfirmButton>> buttons;
    void paint(juce::Graphics& g) override
    {
        g.fillAll(theme.background());
    }
};

std::int64_t nowMs()
{
    return static_cast<std::int64_t>(juce::Time::getMillisecondCounter());
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws180e-capture <directorio-de-salida>\n";
        return 2;
    }
    juce::ScopedJuceInitialiser_GUI init;
    const juce::File out(juce::String::fromUTF8(argv[1]));
    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto mode : {ThemeMode::Dark, ThemeMode::Light})
        {
            const auto m = metricsFor(density);
            const int w = 190, h = m.controlHeight, gap = 16;
            Sheet sheet;
            sheet.theme = Theme(mode);
            sheet.setSize(4 * w + 5 * gap, 2 * h + 3 * gap);
            sheet.setLookAndFeel(nullptr);

            const auto add =
                [&](int col, int row, ConfirmButton::Look look, bool design, bool doubleTap, const char* text)
            {
                auto b = std::make_unique<ConfirmButton>(juce::String::fromUTF8(text), doubleTap);
                b->setLook(look);
                if (design)
                    b->setDesignStyle(mode, density, TextScale::Normal);
                else
                    b->setStyle(Theme(mode), density);
                b->setBounds(gap + col * (w + gap), gap + row * (h + gap), w, h);
                sheet.addAndMakeVisible(*b);
                sheet.buttons.push_back(std::move(b));
                return sheet.buttons.back().get();
            };
            using Look = ConfirmButton::Look;
            // PÁNICO (fila 0, sin doble toque como en la barra superior): apagado | activo (enganchado) | activo y
            // manteniendo la pulsación larga a mitad (el «armado» de este botón: se apaga manteniendo 1 s)
            add(0, 0, Look::Panic, true, false, "P\xc3\x81NICO");
            const char* active = "P\xc3\x81NICO\nactivo \xc2\xb7 3 s";
            add(1, 0, Look::Panic, true, false, active)->setLatched(true);
            auto* holding = add(2, 0, Look::Panic, true, false, active);
            holding->setLatched(true);
            holding->pressAt(nowMs() - 500);
            // Borrar (fila 1, aspecto v1 y sin doble toque, como en Cues): reposo | manteniendo a mitad | y, para
            // completar, el estado ARMADO real (primer toque corto con doble toque permitido: borde de acento)
            add(0, 1, Look::Danger, false, false, "Borrar (mant\xc3\xa9n 1 s)");
            auto* hold = add(1, 1, Look::Danger, false, false, "Borrar (mant\xc3\xa9n 1 s)");
            hold->pressAt(nowMs() - 500);
            auto* armed = add(2, 1, Look::Danger, false, true, "Borrar (mant\xc3\xa9n 1 s)");
            armed->setArmedText("Toca otra vez");
            armed->pressAt(nowMs());
            armed->releaseAt(nowMs() + 20);
            const auto tag = juce::String(density == Density::Normal ? "normal" : "touch") + "-" +
                             (mode == ThemeMode::Dark ? "dark" : "light");
            save(sheet, out.getChildFile("confirm-" + tag + ".png"));
        }
    return 0;
}
