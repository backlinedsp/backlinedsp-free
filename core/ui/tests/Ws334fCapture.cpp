// WS-334 (3b): capturas SIN ventana de los textos libres del ESTADO del motor compuestos con su causa en el idioma de
// la interfaz: pantalla E/S (aviso de «se restauró el dispositivo anterior», medida cancelada y descripción fallida de
// un dispositivo) y Ajustes (sección MIDI) y Mapping (cabecera) con `control.lastError`. Cada escena se pinta dos veces
// con el mismo binario: `-con-causa` (el motor 3a manda `…Code/…Args`) y `-sin-causa` (un motor anterior: sólo el
// texto). En español los dos PNG deben ser idénticos; en inglés el primero sale compuesto y el segundo conserva el
// español del motor (respaldo). Todo fuera del escritorio, sobre MockEngine y un enumerador falso: no roba el primer
// plano, no abre dispositivos de audio ni simula entrada. No forma parte de ctest; se lanza a mano. Idioma:
// BACKLINEDSP_TEST_LANG.
//
// Uso: backlinedsp-ws334f-capture <directorio-de-salida>

#include "CaptureLanguage.h"
#include "CaptureSession.h"
#include "CaptureSource.h"
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <chrono>
#include <iostream>
#include <thread>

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

const char* tagOf(bool withCause)
{
    return withCause ? "-con-causa.png" : "-sin-causa.png";
}

std::unique_ptr<MockEngine> loadMock()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    if (!backlinedsp::ui::capture_lang::loadMockEngine(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits,
                                                       engine, error))
    {
        std::cerr << "no se pudo cargar el fixture: " << error << "\n";
        std::exit(2);
    }
    return engine;
}

/// Enumerador falso: un tipo ASIO con dos interfaces; la primera falla al describirse como lo haría el motor 3a
/// (texto en español + causa con forma). Nunca abre ni carga nada.
class FailingLister final : public IDeviceLister
{
public:
    explicit FailingLister(bool withCause) : withCause_(withCause)
    {
    }
    std::vector<std::string> listBackends() override
    {
        return {"ASIO"};
    }
    AudioBackendDevices listDeviceNames(std::string_view backend) override
    {
        AudioBackendDevices n;
        n.backend = std::string(backend);
        n.inputs = {"Interfaz de ejemplo", "Otra interfaz"};
        n.outputs = n.inputs;
        return n;
    }
    AudioDeviceDescription describe(const AudioDeviceSetup& setup) override
    {
        AudioDeviceDescription d;
        d.backend = setup.backend;
        d.inputDevice = setup.inputDevice;
        d.outputDevice = setup.outputDevice;
        d.error = "no existe el driver ASIO 'Interfaz de ejemplo' en el registro";
        if (withCause_)
            d.errorCause = R"({"code":"asio.noDriver","args":{"name":"Interfaz de ejemplo"}})";
        return d;
    }

private:
    bool withCause_;
};

void settle(RackView& rack)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (rack.busy() && std::chrono::steady_clock::now() < end)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (rack.ioView() != nullptr)
            rack.ioView()->refresh();
    }
    if (rack.ioView() != nullptr)
        rack.ioView()->refresh();
}

const char* const kRateEs = "el dispositivo no admite 22050 Hz";
const char* const kRateCause = R"({"code":"device.rateUnsupported","args":{"rate":22050}})";
const char* const kMidiEs = "No se encontr\xC3\xB3 el dispositivo MIDI \"Volt MIDI\"";
const char* const kMidiCause = R"({"code":"control.midiNotFound","args":{"device":"Volt MIDI"}})";
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws334f-capture <directorio-de-salida>\n";
        return 2;
    }
    juce::ScopedJuceInitialiser_GUI init;
    backlinedsp::ui::capture_lang::applyCaptureLanguage();
    const juce::File out(juce::String::fromUTF8(argv[1]));

    for (const bool withCause : {true, false})
    {
        // 1. E/S: el último audio.setDevice falló y el motor siguió con el anterior («se restauró»).
        {
            auto engine = loadMock();
            RackViewOptions options;
            options.animate = false;
            backlinedsp::ui::capture_lang::CaptureSourceHolder source(*engine);
            RackView view(source.get(), options);
            view.setSize(1366, 768);
            view.runAction("view:io");
            engine->setIoLastError(kRateEs, withCause ? kRateCause : "");
            engine->update(0.1);
            save(view, out.getChildFile(juce::String("01-io-restaurado") + tagOf(withCause)));
        }
        // 2. E/S: medida de latencia cancelada.
        {
            auto engine = loadMock();
            RackViewOptions options;
            options.animate = false;
            backlinedsp::ui::capture_lang::CaptureSourceHolder source(*engine);
            RackView view(source.get(), options);
            view.setSize(1366, 768);
            view.runAction("view:io");
            LoopbackResult cancelled;
            cancelled.error = "medida cancelada";
            if (withCause)
                cancelled.errorCause = R"({"code":"loopback.cancelled"})";
            engine->injectLoopback(cancelled);
            view.runAction("io:scroll:2000");
            view.ioView()->refresh();
            save(view, out.getChildFile(juce::String("02-io-medida-cancelada") + tagOf(withCause)));
        }
        // 3. E/S: la descripción de una interfaz falla (driver ASIO que no existe).
        {
            auto engine = loadMock();
            RackViewOptions options;
            options.animate = false;
            backlinedsp::ui::capture_lang::CaptureSourceHolder source(*engine);
            RackView view(source.get(), options);
            view.setSize(1366, 768);
            view.setDeviceScanner(
                std::make_shared<DeviceScanner>([withCause]() -> std::unique_ptr<IDeviceLister>
                                                { return std::make_unique<FailingLister>(withCause); }));
            view.runAction("view:io");
            settle(view);
            view.runAction("io:backend:ASIO");
            settle(view);
            view.runAction("io:pick:Interfaz de ejemplo");
            settle(view);
            view.runAction("io:scroll:0");
            save(view, out.getChildFile(juce::String("03-io-descripcion-fallida") + tagOf(withCause)));
        }
        // 4. Ajustes (MIDI) y Mapping: `control.lastError`.
        {
            auto engine = loadMock();
            if (!engine->midiDevices().empty())
                engine->setMidiDevice(engine->midiDevices()[0].id);
            engine->setControlLastError(kMidiEs, withCause ? kMidiCause : "");
            AppShellOptions options;
            options.animate = false;
            options.autoRefresh = false;
            backlinedsp::ui::capture_lang::CaptureSourceHolder source(*engine);
            AppShell shell(source.get(), options);
            shell.setSize(1280, 760);
            shell.refresh(0);
            shell.openSettings(SettingsSection::Midi);
            shell.refresh(1000);
            save(shell, out.getChildFile(juce::String("04-ajustes-midi-error") + tagOf(withCause)));
            shell.rack().showMode(Mode::Mapping);
            shell.refresh(2000);
            save(shell, out.getChildFile(juce::String("05-mapping-error") + tagOf(withCause)));
        }
    }
    return 0;
}
