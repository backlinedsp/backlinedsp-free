// WS-314 (k2 + i3): las capturas de la biblioteca de plugins (`PluginLibraryCapture.cpp`) con el idioma de la variable
// BACKLINEDSP_TEST_LANG (p. ej. `en`, `qps-ploc`) fijado ANTES de construir las vistas. No edita el arnés existente: lo
// incluye con su `main` renombrado. Sin la variable queda en español y sale igual que el original. No forma parte de
// ctest; se lanza a mano. Offscreen: ninguna ventana en el escritorio, ningún dispositivo de audio ni MIDI, ningún
// escaneo real (catálogo simulado).
//
// Uso: BACKLINEDSP_TEST_LANG=qps-ploc backlinedsp-ws314-capture <directorio-de-salida>

#include "backlinedsp/i18n/I18n.h"

#include <iostream>
#include <string>

#define main captureMainOriginal
#include "PluginLibraryCapture.cpp"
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
    return captureMainOriginal(argc, argv);
}
