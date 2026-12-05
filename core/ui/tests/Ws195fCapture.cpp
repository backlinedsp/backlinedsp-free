// WS-195 (f): capturas SIN ventana del aviso flotante «Esta sesión trae cosas de otra versión de BacklineDSP…» tal como
// lo enseña el escritorio (AppShell::showOutcome con un `notice`, el mismo camino que el aviso real del motor), con el
// texto de dos frases (hay piezas de ruteo) y con el de una (sin ellas), en Normal y Táctil a 1366 x 768, sobre el
// motor simulado (MockEngine). Escribe además cuánto texto cabe en el aviso: el aviso flotante pinta como mucho 2
// líneas en el ancho de la caja (sin acción) y JUCE sólo comprime el texto hasta el 70 % antes de truncarlo con puntos
// suspensivos. No se acorta nada. La vista se pinta en una imagen: no se crea ninguna ventana de escritorio, no se abre
// ningún dispositivo y no se simula ninguna entrada. Uso: backlinedsp-ws195f-capture <directorio-de-salida>. No es un
// test: se lanza a mano.

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/Density.h"
#include "backlinedsp/ui/Theme.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <iostream>
#include <string>

#ifndef BACKLINEDSP_RACK_FIXTURE
#define BACKLINEDSP_RACK_FIXTURE ""
#endif

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
const std::string kStart =
    "Esta sesi\xC3\xB3n trae cosas de otra versi\xC3\xB3n de BacklineDSP (m\xC3\xA1s nueva, o la Pro) que esta "
    "no usa: ";
const std::string kEnd = ". No se aplican, pero se guardan tal cual.";
const std::string kRouting = " Si cambias el ruteo de un canal que las tiene, las de ese canal se pierden.";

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

/// Ancho natural (una sola línea) de `text` con `font`, en px.
float textWidthOf(const juce::Font& font, const juce::String& text)
{
    juce::GlyphArrangement glyphs;
    glyphs.addLineOfText(font, text, 0.0f, 0.0f);
    return glyphs.getBoundingBox(0, -1, false).getWidth();
}

/// Qué le pasa a un texto de ancho natural `width` en 2 líneas de ancho total `capacity`.
std::string verdict(float width, float capacity)
{
    const float scale = capacity / width; // 1,0 = cabe sin comprimir; JUCE sólo comprime hasta 0,70
    const char* what = scale >= 1.0f   ? "cabe sin comprimir"
                       : scale >= 0.7f ? "JUCE lo comprime y se ve entero"
                                       : "SE TRUNCA con puntos suspensivos";
    return std::string(what) + " (escala necesaria " + std::to_string(static_cast<int>(100.0f * scale)) + " %)";
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws195f-capture <directorio-de-salida>\n";
        return 2;
    }
    juce::ScopedJuceInitialiser_GUI init;
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();

    std::unique_ptr<MockEngine> engine;
    std::string error;
    if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error))
    {
        std::cerr << "no se pudo cargar el fixture: " << error << "\n";
        return 1;
    }

    const std::string two = kStart + "2 asignaciones de control, 6 piezas de ruteo y otros ajustes" + kEnd + kRouting;
    const std::string one = kStart + "2 asignaciones de control y otros ajustes" + kEnd;
    const juce::String twoText = juce::String::fromUTF8(two.c_str());
    const juce::String oneText = juce::String::fromUTF8(one.c_str());

    int failures = 0;
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const std::string tag = density == Density::Touch ? "tactil" : "normal";
        AppShellOptions options;
        options.density = density;
        options.animate = false;
        options.autoRefresh = false;
        AppShell shell(*engine, options);
        shell.setSize(1366, 768);
        ShellInputs inputs{ConnectionStatus::Connected, true, {}};
        shell.setInputsProvider([&] { return inputs; });

        // Geometría del aviso (AppShell::layoutAll): caja de min(ancho - 2 márgenes, 560) y texto con margen a los
        // lados.
        const auto metrics = metricsFor(density);
        const int toastWidth = std::min(1366 - 2 * metrics.margin, 560);
        const int textWidth = toastWidth - 2 * metrics.margin;
        const float capacity = 2.0f * static_cast<float>(textWidth);
        const Theme theme(ThemeMode::Dark);
        const auto font = theme.uiFont(density);
        // Cuántos caracteres caben SIN comprimir (por ancho, 2 líneas).
        int lo = 0;
        int hi = twoText.length();
        while (lo < hi)
        {
            const int mid = (lo + hi + 1) / 2;
            if (textWidthOf(font, twoText.substring(0, mid)) <= capacity)
                lo = mid;
            else
                hi = mid - 1;
        }
        std::cout << "== " << tag << ": aviso de " << toastWidth << " px de ancho; texto de " << textWidth
                  << " px por línea (" << static_cast<int>(capacity) << " px en 2 líneas). Sin comprimir caben unos "
                  << lo << " caracteres. Dos frases: " << twoText.length() << " caracteres, "
                  << static_cast<int>(textWidthOf(font, twoText))
                  << " px naturales: " << verdict(textWidthOf(font, twoText), capacity)
                  << ". Una frase: " << oneText.length() << " caracteres, "
                  << static_cast<int>(textWidthOf(font, oneText))
                  << " px: " << verdict(textWidthOf(font, oneText), capacity) << ".\n";

        for (const auto& [name, text] :
             {std::pair<const char*, std::string>{"aviso-dos-frases", two}, {"aviso-una-frase", one}})
        {
            CommandOutcome outcome;
            outcome.type = "notice";
            outcome.result = CommandResult::NoChange;
            outcome.errorCode = "session.foreignDataKept";
            outcome.message = text;
            shell.showOutcome(outcome);
            shell.refresh(juce::Time::getMillisecondCounter());
            if (!shell.noticeVisible())
            {
                std::cout << "  [FALLO] el aviso no se ve\n";
                ++failures;
            }
            save(shell, out.getChildFile(juce::String(name) + "-" + tag + ".png"));
        }
    }
    if (juce::Desktop::getInstance().getNumComponents() != desktopBefore)
    {
        std::cout << "  [FALLO] ventana de escritorio nueva\n";
        ++failures;
    }
    std::cout << (failures == 0 ? "OK\n" : "HAY FALLOS\n");
    return failures == 0 ? 0 : 1;
}
