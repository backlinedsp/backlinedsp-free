// WS-034: herramienta de capturas de la pantalla I/O SIN ventana: monta RackView fuera del escritorio y guarda PNG con
// createComponentSnapshot. No roba el primer plano ni abre ningún dispositivo. Con --real los NOMBRES de tipos y
// dispositivos son los de esta máquina (AudioEngine::listDeviceNames, que no carga drivers); la descripción de cada
// par (canales, tasas, "desconectada") es simulada, porque describir un driver ASIO lo carga. No forma parte de ctest.
//
// Uso: backlinedsp-io-capture <directorio-de-salida> [--real] [--devices-log=ruta]  (capturas de la entrega (b), sufijo
// -b)
//      backlinedsp-io-capture <directorio-de-salida> --measure=<segundos>              (CPU con la pantalla abierta)

#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <chrono>
#include <condition_variable>
#include <fstream>
#include <functional>
#include <iostream>
#include <mutex>
#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
std::unique_ptr<MockEngine> makeEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error))
    {
        std::cerr << "No se pudo cargar el fixture: " << error << "\n";
        std::exit(2);
    }
    return engine;
}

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

/// Espera a que termine la enumeración (la UI la sondea con un temporizador que aquí no corre) y repinta.
void settle(RackView& rack)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (rack.busy() && std::chrono::steady_clock::now() < end)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (rack.ioView() != nullptr)
            rack.ioView()->refresh(); // lo que haría su temporizador, que aquí no corre
    }
    if (rack.ioView() != nullptr)
        rack.ioView()->refresh();
}

#ifdef _WIN32
double processCpuSeconds()
{
    FILETIME creation, exitTime, kernel, user;
    GetProcessTimes(GetCurrentProcess(), &creation, &exitTime, &kernel, &user);
    const auto toSeconds = [](const FILETIME& f)
    { return static_cast<double>((static_cast<unsigned long long>(f.dwHighDateTime) << 32) | f.dwLowDateTime) / 1e7; };
    return toSeconds(kernel) + toSeconds(user);
}
#else
double processCpuSeconds()
{
    return 0.0;
}
#endif

/// Mide la CPU del proceso con la pantalla I/O abierta y animada (temporizadores a 30 Hz del Rack y sondeo a 10 Hz),
/// SIN ventana: no hay pintado real, así que es el coste de la lógica. También mide cuánto tarda un repintado
/// completo de la pantalla. La medida con ventana real queda para cuando el escritorio esté libre.
int measure(const juce::File& logFile, int seconds)
{
    auto engine = makeEngine();
    RackViewOptions options;
    options.animate = true;
    RackView rack(*engine, options);
    rack.setSize(1280, 800);
    rack.runAction("view:io");
    auto& mm = *juce::MessageManager::getInstance();
    mm.runDispatchLoopUntil(6000); // calentamiento
    const auto cpu0 = processCpuSeconds();
    const auto t0 = std::chrono::steady_clock::now();
    mm.runDispatchLoopUntil(seconds * 1000);
    const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    const double cpu = processCpuSeconds() - cpu0;

    const int frames = 30;
    const auto timePaint = [&]
    {
        (void)rack.createComponentSnapshot(rack.getLocalBounds(), true, 1.0f); // calentamiento de fuentes
        const auto p0 = std::chrono::steady_clock::now();
        for (int i = 0; i < frames; ++i)
            (void)rack.createComponentSnapshot(rack.getLocalBounds(), true, 1.0f);
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - p0).count() / frames;
    };
    const double paintMs = timePaint();
    rack.runAction("view:snapshots");
    const double snapshotsMs = timePaint();
    rack.runAction("view:rack");
    const double rackMs = timePaint();

    const unsigned cores = std::max(1u, std::thread::hardware_concurrency());
    std::ofstream log(logFile.getFullPathName().toStdString(), std::ios::app);
    log << "pantalla I/O abierta, animada, sin ventana: ventana=" << static_cast<int>(wall) << "s cpu_s=" << cpu
        << " nucleos=" << cores << " cpu_un_nucleo=" << (100.0 * cpu / wall)
        << "% cpu_total_equipo=" << (100.0 * cpu / wall / cores) << "%" << std::endl;
    log << "repintado completo (createComponentSnapshot, 1280x800, Normal oscuro, media de " << frames << "): I/O "
        << paintMs << " ms, snapshots " << snapshotsMs << " ms, rack " << rackMs << " ms" << std::endl;
    std::cout << "medida escrita en " << logFile.getFullPathName() << std::endl;
    return 0;
}

/// Puerta para retener las descripciones y poder capturar el estado "Describiendo...".
struct Hold
{
    std::mutex m;
    std::condition_variable cv;
    bool open = true; ///< true = no retiene
    void close()
    {
        const std::lock_guard<std::mutex> lock(m);
        open = false;
    }
    void release()
    {
        {
            const std::lock_guard<std::mutex> lock(m);
            open = true;
        }
        cv.notify_all();
    }
    void wait()
    {
        std::unique_lock<std::mutex> lock(m);
        cv.wait(lock, [this] { return open; });
    }
};

/// Enumerador de las capturas: repite los NOMBRES de un catálogo ya leído (los reales de esta máquina con --real, o
/// unos de ejemplo) y SIMULA la descripción de cada par. Nunca abre ni carga nada.
class CaptureLister final : public IDeviceLister
{
public:
    CaptureLister(DeviceCatalog names, std::shared_ptr<Hold> hold) : names_(std::move(names)), hold_(std::move(hold))
    {
    }
    std::vector<std::string> listBackends() override
    {
        std::vector<std::string> out;
        for (const auto& e : names_.entries)
            out.push_back(e.backend);
        return out;
    }
    AudioBackendDevices listDeviceNames(std::string_view backend) override
    {
        AudioBackendDevices n;
        if (const auto* e = names_.find(backend))
        {
            n.backend = e->backend;
            n.separateInputsAndOutputs = e->separate;
            n.inputs = e->inputs;
            n.outputs = e->outputs;
            n.defaultInput = e->defaultInput;
            n.defaultOutput = e->defaultOutput;
        }
        return n;
    }
    AudioDeviceDescription describe(const AudioDeviceSetup& setup) override
    {
        hold_->wait();
        AudioDeviceDescription d;
        d.backend = setup.backend;
        d.inputDevice = setup.inputDevice;
        d.outputDevice = setup.outputDevice;
        // La interfaz de Universal Audio salía "sin dispositivo conectado" en esta máquina (WS-022): se simula igual.
        if (setup.inputDevice.find("Universal Audio") != std::string::npos ||
            setup.outputDevice.find("Universal Audio") != std::string::npos)
        {
            d.error = "No device is connected to the PC.";
            return d;
        }
        const int n = setup.backend == "ASIO" ? 8 : 2;
        for (int i = 1; i <= n && !setup.inputDevice.empty(); ++i)
            d.inputNames.push_back("Entrada " + std::to_string(i));
        for (int i = 1; i <= n && !setup.outputDevice.empty(); ++i)
            d.outputNames.push_back("Salida " + std::to_string(i));
        d.sampleRates = {44100.0, 48000.0, 96000.0};
        d.bufferSizes = {64, 128, 256, 480};
        d.defaultSampleRate = 48000.0;
        d.defaultBufferSize = 128;
        d.method = setup.backend == "ASIO" ? DescribeMethod::DriverQuery : DescribeMethod::DeviceObject;
        return d;
    }

private:
    DeviceCatalog names_;
    std::shared_ptr<Hold> hold_;
};

DeviceCatalog exampleNames()
{
    DeviceCatalog catalog;
    DeviceCatalog::Entry wasapi;
    wasapi.backend = "Windows Audio";
    wasapi.scanned = true;
    wasapi.separate = true;
    wasapi.inputs = {"Micr\xC3\xB3"
                     "fono (ejemplo)",
                     "L\xC3\xADnea (ejemplo)"};
    wasapi.outputs = {"Altavoces (ejemplo)", "Auriculares (ejemplo)"};
    wasapi.defaultInput = wasapi.inputs.front();
    wasapi.defaultOutput = wasapi.outputs.front();
    catalog.entries.push_back(wasapi);
    DeviceCatalog::Entry asio;
    asio.backend = "ASIO";
    asio.scanned = true;
    asio.inputs = {"Interfaz de ejemplo", "Universal Audio Volt"};
    asio.outputs = asio.inputs;
    catalog.entries.push_back(asio);
    return catalog;
}

/// Nombre de un dispositivo de ese tipo: de `devices` si el catálogo trae detalle; si no (el catálogo de nombres no lo
/// trae), el primero de las listas de entradas o salidas. Vacío si el tipo no tiene ninguno.
std::string firstDeviceName(const DeviceCatalog::Entry& entry)
{
    if (!entry.devices.empty())
        return entry.devices.front().name;
    if (!entry.inputs.empty())
        return entry.inputs.front();
    return entry.outputs.empty() ? std::string() : entry.outputs.front();
}

struct Shot
{
    Density density;
    ThemeMode theme;
    const char* name() const
    {
        static std::string s;
        s = std::string(densityName(density)) + "-" + (theme == ThemeMode::Dark ? "dark" : "light");
        return s.c_str();
    }
};
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-io-capture <directorio> [--real] [--devices-log=ruta] | --measure=<segundos>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    bool real = false;
    int measureSeconds = 0; // > 0: en vez de capturar, mide CPU con la pantalla I/O abierta y sale
    juce::File devicesLog;
    for (int i = 2; i < argc; ++i)
    {
        const juce::String a(argv[i]);
        if (a == "--real")
            real = true;
        else if (a.startsWith("--measure="))
            measureSeconds = a.fromFirstOccurrenceOf("=", false, false).getIntValue();
        else if (a.startsWith("--devices-log="))
            devicesLog = juce::File(a.fromFirstOccurrenceOf("=", false, false));
    }

    if (measureSeconds > 0)
        return measure(out.getChildFile("06-measure.log"), measureSeconds);

    // Los nombres se leen una sola vez: los de esta máquina (AudioEngine::listDeviceNames, sin cargar drivers) o unos
    // de ejemplo. Todas las capturas los repiten con la descripción simulada.
    DeviceCatalog names = exampleNames();
    if (real)
    {
        auto scanner = makeDeviceScanner();
        scanner->start();
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(60);
        while (scanner->scanning() && std::chrono::steady_clock::now() < end)
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        names = scanner->catalog();
        if (!names.error.empty() || names.entries.empty())
        {
            std::cerr << "no se pudo listar: " << names.error << "\n";
            return 3;
        }
    }
    if (devicesLog != juce::File())
    {
        std::ofstream log(devicesLog.getFullPathName().toStdString());
        log << "Nombres con AudioEngine::listDeviceNames (sin abrir dispositivos ni cargar drivers ASIO)\n";
        for (const auto& e : names.entries)
        {
            log << "Tipo: " << e.backend << (e.separate ? "  (entradas y salidas separadas)" : "  (duplex)") << "\n";
            if (e.separate)
            {
                for (const auto& n : e.inputs)
                    log << "  entrada: " << n << (n == e.defaultInput ? "   [del sistema]" : "") << "\n";
                for (const auto& n : e.outputs)
                    log << "  salida:  " << n << (n == e.defaultOutput ? "   [del sistema]" : "") << "\n";
            }
            else
                for (const auto& d : e.devices)
                    log << "  " << d.name << "\n";
        }
    }

    // Primer tipo con entradas y salidas separadas y primer tipo duplex (para elegir qué mostrar).
    std::string separateBackend, duplexBackend, uaDevice;
    for (const auto& e : names.entries)
    {
        if (e.separate && separateBackend.empty())
            separateBackend = e.backend;
        if (!e.separate && duplexBackend.empty())
            duplexBackend = e.backend;
        std::vector<std::string> candidates = e.inputs;
        candidates.insert(candidates.end(), e.outputs.begin(), e.outputs.end());
        for (const auto& d : e.devices)
            candidates.push_back(d.name);
        for (const auto& name : candidates)
            if (name.find("Universal Audio") != std::string::npos && uaDevice.empty())
                uaDevice = name;
    }
    const auto* separateEntry = names.find(separateBackend);

    const auto hold = std::make_shared<Hold>();
    const auto makeScanner = [&]
    {
        auto scanner = std::make_shared<DeviceScanner>([names, hold]() -> std::unique_ptr<IDeviceLister>
                                                       { return std::make_unique<CaptureLister>(names, hold); });
        return scanner;
    };
    const auto makeRack = [&](MockEngine& engine, Density d, ThemeMode t, std::shared_ptr<DeviceScanner> scanner,
                              std::unique_ptr<RackView>& rack)
    {
        RackViewOptions options;
        options.density = d;
        options.theme = t;
        options.animate = false;
        rack = std::make_unique<RackView>(engine, options);
        rack->setSize(1280, d == Density::Touch ? 900 : 800);
        rack->setDeviceScanner(std::move(scanner));
    };
    const auto openIo = [&](RackView& rack, const std::string& backend)
    {
        rack.runAction("view:io");
        settle(rack);
        if (!backend.empty())
            rack.runAction(juce::String("io:backend:") + backend);
        settle(rack);
    };
    const auto tag = [](Density d) { return d == Density::Touch ? juce::String("touch") : juce::String("normal"); };

    // 1. Pantalla completa en las cuatro combinaciones, con los nombres de la lista (tipo con entradas y salidas
    // separadas).
    for (const Shot shot : {Shot{Density::Normal, ThemeMode::Dark}, Shot{Density::Normal, ThemeMode::Light},
                            Shot{Density::Touch, ThemeMode::Dark}, Shot{Density::Touch, ThemeMode::Light}})
    {
        auto engine = makeEngine();
        std::unique_ptr<RackView> rack;
        makeRack(*engine, shot.density, shot.theme, makeScanner(), rack);
        openIo(*rack, separateBackend);
        save(*rack, out.getChildFile(juce::String("05-io-b-") + shot.name() + ".png"));
    }

    // 2. Entrada y salida elegidas por separado: las dos listas con "EN USO" y el bloque Dispositivo con cada lado.
    if (separateEntry != nullptr && !separateEntry->inputs.empty() && !separateEntry->outputs.empty())
        for (const Density d : {Density::Normal, Density::Touch})
        {
            auto engine = makeEngine();
            std::unique_ptr<RackView> rack;
            makeRack(*engine, d, ThemeMode::Dark, makeScanner(), rack);
            openIo(*rack, separateBackend);
            rack->runAction(juce::String("io:pickin:") + separateEntry->inputs.front());
            settle(*rack);
            rack->runAction(juce::String("io:pickout:") + separateEntry->outputs.back());
            settle(*rack);
            save(*rack, out.getChildFile("05-io-b-par-" + tag(d) + "-dark.png"));
            rack->runAction("io:scroll:560"); // las dos listas, cada una con su "EN USO"
            save(*rack, out.getChildFile("05-io-b-par-listas-" + tag(d) + "-dark.png"));
        }

    // 3. "Describiendo..." (la descripción retenida) y, tras soltarla, el par aplicado.
    if (separateEntry != nullptr && !separateEntry->outputs.empty())
    {
        auto engine = makeEngine();
        std::unique_ptr<RackView> rack;
        makeRack(*engine, Density::Normal, ThemeMode::Dark, makeScanner(), rack);
        openIo(*rack, separateBackend);
        hold->close();
        rack->runAction(juce::String("io:pickout:") + separateEntry->outputs.front());
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        rack->ioView()->refresh();
        save(*rack, out.getChildFile("05-io-b-describiendo-normal-dark.png"));
        hold->release();
        settle(*rack);
    }

    // 4. Tipo duplex con "Ver detalle": cada dispositivo descrito y el driver sin interfaz como "desconectada".
    if (!duplexBackend.empty())
    {
        auto engine = makeEngine();
        std::unique_ptr<RackView> rack;
        makeRack(*engine, Density::Normal, ThemeMode::Dark, makeScanner(), rack);
        openIo(*rack, duplexBackend);
        rack->runAction("io:detail");
        settle(*rack);
        rack->runAction("io:scroll:2000"); // hasta el final de la lista
        save(*rack, out.getChildFile("05-io-b-detalle-normal-dark.png"));

        // 5. Elegir la interfaz desconectada: el motivo, sin aplicar nada.
        if (!uaDevice.empty())
        {
            rack->runAction("io:scroll:0");
            rack->runAction(juce::String("io:pick:") + uaDevice);
            settle(*rack);
            rack->runAction("io:scroll:0");
            save(*rack, out.getChildFile("05-io-b-desconectada-normal-dark.png"));
        }
    }

    // 6. La descripción no contesta en el plazo (plazo corto para la captura). Antes tomaba `devices.front()` sin
    // comprobar: el catálogo de nombres no trae `devices` y el acceso inválido (WS-067) cerraba el proceso con 139.
    const std::string timeoutDevice =
        duplexBackend.empty() ? std::string() : firstDeviceName(*names.find(duplexBackend));
    if (!timeoutDevice.empty())
    {
        auto engine = makeEngine();
        std::unique_ptr<RackView> rack;
        auto scanner = makeScanner();
        scanner->setProbeTimeoutMs(300);
        makeRack(*engine, Density::Normal, ThemeMode::Dark, scanner, rack);
        openIo(*rack, duplexBackend);
        hold->close();
        rack->runAction(juce::String("io:pick:") + timeoutDevice);
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
        rack->ioView()->refresh();
        save(*rack, out.getChildFile("05-io-b-sin-respuesta-normal-dark.png"));
        hold->release();
        settle(*rack);
    }

    // 7. Modo SHOW: banner, listas atenuadas y mensaje al intentar cambiar de dispositivo.
    for (const Density d : {Density::Normal, Density::Touch})
    {
        auto engine = makeEngine();
        std::unique_ptr<RackView> rack;
        makeRack(*engine, d, ThemeMode::Dark, makeScanner(), rack);
        openIo(*rack, separateBackend);
        rack->runAction("show:1");
        if (separateEntry != nullptr && !separateEntry->outputs.empty())
            rack->runAction(juce::String("io:pickout:") + separateEntry->outputs.front());
        rack->ioView()->refresh();
        save(*rack, out.getChildFile("05-io-b-show-" + tag(d) + "-dark.png"));
    }

    // 8. WS-054 (b): prueba de loopback. Midiendo (con Cancelar), resultado con las tres cifras, sin señal, cancelada y
    // SHOW. Se baja hasta el bloque "Diagnóstico" para que se vea entero.
    for (const Density d : {Density::Normal, Density::Touch})
    {
        const auto shoot = [&](const char* name, const std::function<void(MockEngine&, RackView&)>& setup)
        {
            auto engine = makeEngine();
            std::unique_ptr<RackView> rack;
            makeRack(*engine, d, ThemeMode::Dark, makeScanner(), rack);
            openIo(*rack, separateBackend);
            setup(*engine, *rack);
            rack->runAction("io:scroll:2000");
            rack->ioView()->refresh();
            save(*rack, out.getChildFile(juce::String("05-io-loopback-") + name + "-" + tag(d) + "-dark.png"));
        };
        shoot("midiendo", [](MockEngine&, RackView& rack) { rack.runAction("io:loopback"); });
        shoot("resultado",
              [](MockEngine& engine, RackView& rack)
              {
                  rack.runAction("io:loopback");
                  engine.update(0.1);
              });
        shoot("sin-senal",
              [](MockEngine& engine, RackView&)
              {
                  LoopbackResult r;
                  r.phase = LoopbackPhase::NoSignal;
                  r.output = 3;
                  r.input = 3;
                  engine.injectLoopback(r);
              });
        shoot("cancelada",
              [](MockEngine&, RackView& rack)
              {
                  rack.runAction("io:loopback");
                  rack.ioView()->cancelLoopback();
              });
        shoot("show", [](MockEngine&, RackView& rack) { rack.runAction("show:1"); });
    }
    return 0;
}
