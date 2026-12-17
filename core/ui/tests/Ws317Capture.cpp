// WS-317: las capturas de la pantalla Snapshots (lista de canales y plugins de cada cue) con el arnés de
// `Ws081Capture.cpp`, pero con el idioma de la variable BACKLINEDSP_TEST_LANG (p. ej. `en`) fijado ANTES de construir
// las vistas. No edita el arnés existente: lo incluye con su `main` renombrado. Sin la variable queda en español. No
// forma parte de ctest; se lanza a mano. Offscreen: ninguna ventana en el escritorio, ningún dispositivo de audio.
//
// Uso: BACKLINEDSP_TEST_LANG=en backlinedsp-ws317-capture <directorio-de-salida>

#include "backlinedsp/i18n/I18n.h"

#include <iostream>
#include <string>

#define main snapshotsCaptureMainOriginal
#include "Ws081Capture.cpp"
#undef main

int main(int argc, char** argv)
{
    const std::string language =
        juce::SystemStats::getEnvironmentVariable("BACKLINEDSP_TEST_LANG", juce::String()).toStdString();
    if (!language.empty() && !backlinedsp::i18n::setLanguage(language))
    {
        std::cerr << "BACKLINEDSP_TEST_LANG=" << language << ": sin catalogo\n";
        return 2;
    }
    return snapshotsCaptureMainOriginal(argc, argv);
}
