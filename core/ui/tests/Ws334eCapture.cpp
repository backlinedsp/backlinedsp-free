// WS-334 (2b): capturas SIN ventana de errores de órdenes del motor compuestos con `error.args` en el idioma de la
// interfaz (línea de motivo de la franja de modos). Monta AppShell fuera del escritorio sobre el motor simulado,
// entrega al shell un `CommandOutcome` como lo deja la fuente del protocolo (`errorCode`, `message` en español y
// `args` en JSON) y guarda PNG. No roba el primer plano, no abre dispositivos de audio ni simula entrada. No forma
// parte de ctest; se lanza a mano. Idioma: BACKLINEDSP_TEST_LANG (sin ella, español; con `en`, inglés).
//
// Uso: backlinedsp-ws334e-capture <directorio-de-salida>

#include "CaptureLanguage.h"
#include "CaptureSession.h"
#include "CaptureSource.h"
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

struct Sample
{
    const char* file;
    const char* type;
    CommandResult result;
    const char* code;
    const char* message; // el español que manda el motor (respaldo)
    const char* args;    // `error.args` (vacío = un motor anterior)
};

// Los `message` y `args` son los que produce el motor (core/src/protocol/EngineTexts.cpp, 2a1 y 2a2).
const Sample kSamples[] = {
    {"06-error-routing-cycle-output.png", "routing.connect", CommandResult::Invalid, "routing.cycle",
     "La salida a ch2 crearía un ciclo en el grafo", R"({"channel":"ch2","form":"output"})"},
    {"06-error-limit-remote-clients.png", "session.connect", CommandResult::LimitReached, "limit.remoteClients",
     "Has alcanzado el límite de 1 clientes remotos de esta edición.", R"({"max":1})"},
    {"06-error-show-locked.png", "routing.connect", CommandResult::Locked, "show.locked",
     "El modo SHOW está activo: desactívalo para cambiar el routing, cargar plugins, cambiar de dispositivo, tocar el "
     "control externo, medir la latencia (loopback) o borrar y actualizar snapshots",
     "{}"},
    {"06-error-not-found-blacklist.png", "scanner.unblacklist", CommandResult::NotFound, "notFound.blacklist",
     "El archivo no está en la lista negra: C:/Plugins/Roto.vst3", R"({"path":"C:/Plugins/Roto.vst3"})"},
    // El mismo error sin `args` (un motor anterior): se enseña el español del motor tal cual, también en inglés.
    {"06-error-fallback-no-args.png", "routing.connect", CommandResult::Invalid, "routing.cycle",
     "La conexión crearía un ciclo en el grafo del canal", ""},
};
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws334e-capture <directorio-de-salida>\n";
        return 2;
    }
    juce::ScopedJuceInitialiser_GUI init;
    backlinedsp::ui::capture_lang::applyCaptureLanguage();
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
    backlinedsp::ui::capture_lang::CaptureSourceHolder source(*engine);
    AppShell shell(source.get(), options);
    shell.setSize(1280, 760);

    ShellInputs inputs;
    inputs = {ConnectionStatus::Connected, true, {}};
    shell.setInputsProvider([&] { return inputs; });

    for (const auto& sample : kSamples)
    {
        CommandOutcome outcome;
        outcome.type = sample.type;
        outcome.result = sample.result;
        outcome.errorCode = sample.code;
        outcome.message = sample.message;
        outcome.args = sample.args;
        shell.showOutcome(outcome);
        shell.refresh(juce::Time::getMillisecondCounter());
        save(shell, out.getChildFile(sample.file));
    }
    return 0;
}
