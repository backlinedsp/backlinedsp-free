// WS-039 (b): capturas de la ventana principal sin ventana real. Monta AppShell fuera del escritorio sobre el motor
// simulado y guarda PNG con createComponentSnapshot. No roba el primer plano, no abre dispositivos de audio ni simula
// entrada. No forma parte de ctest; se lanza a mano.
//
// Uso: backlinedsp-appshell-capture <directorio-de-salida>

#include "CaptureLanguage.h" // WS-328
#include "CaptureSession.h"  // WS-333
#include "CaptureSource.h"   // WS-333
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <iostream>

#ifndef BACKLINEDSP_RACK_FIXTURE
#define BACKLINEDSP_RACK_FIXTURE ""
#endif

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
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-appshell-capture <directorio-de-salida>\n";
        return 2;
    }
    juce::ScopedJuceInitialiser_GUI init;
    backlinedsp::ui::capture_lang::applyCaptureLanguage(); // WS-328: BACKLINEDSP_TEST_LANG (sin ella, español)
    const juce::File out(juce::String::fromUTF8(argv[1]));

    std::unique_ptr<MockEngine> engine;
    std::string error;
    if (!backlinedsp::ui::capture_lang::loadMockEngine(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits,
                                                       engine, error))
    {
        std::cerr << "no se pudo cargar el fixture: " << error << "\n";
        return 1;
    }

    AppShellOptions options;
    options.animate = false;
    options.autoRefresh = false;
    backlinedsp::ui::capture_lang::CaptureSourceHolder source(*engine); // WS-333
    AppShell shell(source.get(), options);
    shell.setSize(1280, 760);

    ShellInputs inputs;
    shell.setInputsProvider([&] { return inputs; });

    const auto shoot = [&](const char* name)
    {
        shell.refresh(juce::Time::getMillisecondCounter());
        save(shell, out.getChildFile(name));
    };

    inputs = {ConnectionStatus::Connected, true, {}};
    shoot("05-appshell-connected.png");

    inputs = {ConnectionStatus::Reconnecting, true, {}};
    shoot("05-appshell-reconnecting.png");

    inputs = {ConnectionStatus::Lost, true, {}};
    shoot("05-appshell-lost.png");

    inputs = {ConnectionStatus::Reconnecting, false, {}};
    shoot("05-appshell-starting.png");

    // WS-328: la primera frase es la del producto (`AppRoot` usa esta misma clave); la cola «FAIL: …» imita la última
    // línea del registro del motor, que hoy sólo sale en español (el motor no tiene catálogo en inglés).
    inputs = {ConnectionStatus::Reconnecting, false,
              backlinedsp::i18n::tr("app.shell.engine.exited", {{"code", 2}}) + " FAIL: no se pudo abrir la sesión"};
    shoot("05-appshell-failed.png");

    inputs = {ConnectionStatus::Connected, true, {}};
    CommandOutcome outcome;
    outcome.type = "routing.connect";
    outcome.result = CommandResult::Invalid;
    outcome.errorCode = "routing.cycle";
    outcome.message = "Esa conexión cerraría un ciclo en el canal 1";
    shell.showOutcome(outcome);
    shoot("05-appshell-notice.png");
    return 0;
}
