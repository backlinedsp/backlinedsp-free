// WS-022: catálogo de dispositivos sobre backends simulados (sin hardware), resolución con aviso (ADR-0004), canales
// por defecto, compatibilidad del modelo (sesiones y AudioEngine anteriores) y funciones puras de la sonda ASIO.
// Nombres de TEST_CASE en ASCII: ctest en Windows no encuentra los que llevan tildes.

#include "FakeAudioEngine.h"
#include "audio/AsioProbe.h"
#include "audio/DeviceCatalog.h"
#include "backlinedsp/session/SessionIo.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <stdexcept>
#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::audio_detail;

namespace
{
struct FakeDevice
{
    std::vector<std::string> inputs;
    std::vector<std::string> outputs;
    std::vector<double> rates;
    std::vector<int> buffers;
    std::string error;
};

class FakeBackend final : public DeviceBackend
{
public:
    FakeBackend(std::string name, bool separate) : name_(std::move(name))
    {
        names.backend = name_;
        names.separateInputsAndOutputs = separate;
    }

    std::string name() const override
    {
        return name_;
    }

    AudioBackendDevices scan() override
    {
        ++scans;
        return names;
    }

    AudioBackendDevices peek() const override
    {
        ++peeks;
        return names;
    }

    AudioDeviceDescription describe(const std::string& input, const std::string& output) override
    {
        ++describes;
        lastInput = input;
        lastOutput = output;
        if (onDescribe)
            onDescribe();
        AudioDeviceDescription d;
        d.method = DescribeMethod::DeviceObject;
        const auto side = [&](const std::string& n) { return n.empty() ? nullptr : &devices.at(n); };
        const auto* in = side(input);
        const auto* out = side(output);
        std::vector<double> rates;
        if (in != nullptr)
        {
            d.inputNames = in->inputs;
            rates = in->rates;
            d.bufferSizes = in->buffers;
            d.error = in->error;
        }
        if (out != nullptr)
        {
            d.outputNames = out->outputs;
            if (in == nullptr)
            {
                rates = out->rates;
                d.bufferSizes = out->buffers;
            }
            else
                std::erase_if(rates, [&](double r)
                              { return std::find(out->rates.begin(), out->rates.end(), r) == out->rates.end(); });
            if (d.error.empty())
                d.error = out->error;
        }
        d.sampleRates = rates;
        if (!d.error.empty())
            d.method = DescribeMethod::None;
        return d;
    }

    AudioBackendDevices names;
    std::map<std::string, FakeDevice> devices;
    std::function<void()> onDescribe;
    int scans = 0;
    mutable int peeks = 0;
    int describes = 0;
    std::string lastInput;
    std::string lastOutput;

private:
    std::string name_;
};

/// "Windows Audio" (el del sistema: separa entradas y salidas y tiene defectos) y "ASIO" (dúplex, sin defectos).
struct FakeMachine
{
    FakeMachine()
        : wasapi("Windows Audio", true), asio("ASIO", false),
          catalog([this] { return std::vector<DeviceBackend*>{&wasapi, &asio}; })
    {
        wasapi.names.inputs = {"Mic (Realtek)", "Mic (USB)"};
        wasapi.names.outputs = {"Speakers (Realtek)", "Headphones (USB)"};
        wasapi.names.defaultInput = "Mic (Realtek)";
        wasapi.names.defaultOutput = "Speakers (Realtek)";
        wasapi.devices["Mic (Realtek)"] = {{"Mic 1", "Mic 2"}, {}, {44100, 48000}, {480}, {}};
        wasapi.devices["Mic (USB)"] = {{"Mono in"}, {}, {48000, 96000}, {480}, {}};
        wasapi.devices["Speakers (Realtek)"] = {{}, {"L", "R", "C", "LFE"}, {44100, 48000, 96000}, {480}, {}};
        wasapi.devices["Headphones (USB)"] = {{}, {"L", "R"}, {48000}, {480}, {}};
        asio.names.inputs = {"Volt", "Unplugged"};
        asio.names.outputs = {"Volt", "Unplugged"};
        asio.devices["Volt"] = {{"In 1", "In 2"}, {"Out 1", "Out 2"}, {44100, 48000, 96000}, {32, 64, 128}, {}};
        asio.devices["Unplugged"] = {{}, {}, {}, {}, "el driver no se inicializa (interfaz desconectada)"};
    }

    FakeBackend wasapi;
    FakeBackend asio;
    DeviceCatalog catalog;
};

AudioDeviceSetup setup(std::string backend, std::string input, std::string output)
{
    AudioDeviceSetup s;
    s.backend = std::move(backend);
    s.inputDevice = std::move(input);
    s.outputDevice = std::move(output);
    return s;
}

bool mentions(const std::vector<std::string>& warnings, const std::string& text)
{
    return std::any_of(warnings.begin(), warnings.end(),
                       [&](const std::string& w) { return w.find(text) != std::string::npos; });
}

using Ints = std::vector<int>;
using Names = std::vector<std::string>;
} // namespace

TEST_CASE("audio ws022: default channels are the first two, one when mono, none without channels", "[audio][ws022]")
{
    CHECK(defaultChannels(0).empty());
    CHECK(defaultChannels(1) == Ints{1});
    CHECK(defaultChannels(2) == Ints{1, 2});
    CHECK(defaultChannels(64) == Ints{1, 2}); // la Realtek en WASAPI compartido anuncia 64 salidas

    CHECK(pickDefaultSampleRate({44100.0, 96000.0}) == 44100.0);
    CHECK(pickDefaultSampleRate({96000.0, 48000.0}) == 48000.0);
    CHECK(pickDefaultSampleRate({22050.0, 96000.0}) == 96000.0);
    CHECK(pickDefaultSampleRate({22050.0}) == 22050.0);
    CHECK(pickDefaultSampleRate({}) == 0.0);
}

TEST_CASE("audio ws022: describe on a simulated duplex backend gives names rates buffers and default channels",
          "[audio][ws022]")
{
    FakeMachine m;
    const auto d = m.catalog.describe(setup("ASIO", "Volt", "Volt"));
    CHECK(d.error.empty());
    CHECK(d.backend == "ASIO");
    CHECK(d.inputDevice == "Volt");
    CHECK(d.outputDevice == "Volt");
    CHECK(d.inputNames == Names{"In 1", "In 2"});
    CHECK(d.outputNames == Names{"Out 1", "Out 2"});
    CHECK(d.sampleRates == std::vector<double>{44100, 48000, 96000});
    CHECK(d.bufferSizes == Ints{32, 64, 128});
    CHECK(d.defaultSampleRate == 48000.0);
    CHECK(d.defaultInputChannels == Ints{1, 2});
    CHECK(d.defaultOutputChannels == Ints{1, 2});
    CHECK(d.warnings.empty());
    CHECK(d.method == DescribeMethod::DeviceObject);
    CHECK(d.elapsedMs >= 0.0);
    CHECK(m.asio.lastInput == "Volt");
    CHECK(m.asio.lastOutput == "Volt");

    // En un backend dúplex entrada y salida distintas no tienen sentido: error, sin tocar el driver.
    const int before = m.asio.describes;
    const auto mixed = m.catalog.describe(setup("ASIO", "Volt", "Unplugged"));
    CHECK_FALSE(mixed.error.empty());
    CHECK(m.asio.describes == before);
}

TEST_CASE("audio ws022: separate input and output devices are described per side", "[audio][ws022]")
{
    FakeMachine m;
    const auto d = m.catalog.describe(setup("Windows Audio", "Mic (USB)", "Headphones (USB)"));
    CHECK(d.error.empty());
    CHECK(d.inputNames == Names{"Mono in"});
    CHECK(d.outputNames == Names{"L", "R"});
    CHECK(d.defaultInputChannels == Ints{1});
    CHECK(d.defaultOutputChannels == Ints{1, 2});
    CHECK(d.sampleRates == std::vector<double>{48000});
    CHECK(m.wasapi.lastInput == "Mic (USB)");
    CHECK(m.wasapi.lastOutput == "Headphones (USB)");

    const auto outputOnly = m.catalog.describe(setup("Windows Audio", "", "Speakers (Realtek)"));
    CHECK(outputOnly.inputDevice.empty());
    CHECK(outputOnly.inputNames.empty());
    CHECK(outputOnly.defaultInputChannels.empty());
    CHECK(outputOnly.outputNames.size() == 4);
    CHECK(outputOnly.defaultOutputChannels == Ints{1, 2});

    const auto nothing = m.catalog.describe(setup("Windows Audio", "", ""));
    CHECK_FALSE(nothing.error.empty());
}

TEST_CASE("audio ws022: a missing output falls back to the system device with a warning", "[audio][ws022]")
{
    FakeMachine m;
    const auto d = m.catalog.describe(setup("Windows Audio", "Mic (Realtek)", "Volt Out"));
    CHECK(d.error.empty());
    CHECK(d.backend == "Windows Audio");
    CHECK(d.inputDevice == "Mic (Realtek)");
    CHECK(d.outputDevice == "Speakers (Realtek)");
    REQUIRE(d.warnings.size() == 1);
    CHECK(mentions(d.warnings, "Volt Out"));
    CHECK(mentions(d.warnings, "Speakers (Realtek)"));

    const auto both = m.catalog.describe(setup("Windows Audio", "Gone In", "Gone Out"));
    CHECK(both.inputDevice == "Mic (Realtek)");
    CHECK(both.outputDevice == "Speakers (Realtek)");
    CHECK(both.warnings.size() == 2);
}

TEST_CASE("audio ws022: a missing ASIO driver falls back to the system backend with a warning", "[audio][ws022]")
{
    FakeMachine m;
    const auto d = m.catalog.describe(setup("ASIO", "Babyface", "Babyface"));
    CHECK(d.error.empty());
    CHECK(d.backend == "Windows Audio");
    CHECK(d.inputDevice == "Mic (Realtek)");
    CHECK(d.outputDevice == "Speakers (Realtek)");
    CHECK(mentions(d.warnings, "Babyface"));
    CHECK(mentions(d.warnings, "ASIO"));
    CHECK(m.asio.describes == 0); // no se cargó ningún driver ASIO
    CHECK(d.defaultOutputChannels == Ints{1, 2});
}

TEST_CASE("audio ws022: a missing backend falls back to the system backend with a warning", "[audio][ws022]")
{
    FakeMachine m;
    const auto d = m.catalog.describe(setup("CoreAudio", "", "MacBook Speakers"));
    CHECK(d.backend == "Windows Audio");
    CHECK(d.inputDevice.empty()); // no se pidió entrada: sigue sin entrada
    CHECK(d.outputDevice == "Speakers (Realtek)");
    CHECK(mentions(d.warnings, "CoreAudio"));
}

TEST_CASE("audio ws022: a driver that cannot be described reports the error without throwing", "[audio][ws022]")
{
    FakeMachine m;
    const auto d = m.catalog.describe(setup("ASIO", "Unplugged", "Unplugged"));
    CHECK_FALSE(d.error.empty());
    CHECK(d.method == DescribeMethod::None);
    CHECK(d.defaultInputChannels.empty());
    CHECK(d.defaultOutputChannels.empty());

    m.asio.onDescribe = [] { throw std::runtime_error("driver roto"); };
    const auto thrown = m.catalog.describe(setup("ASIO", "Volt", "Volt"));
    CHECK(thrown.error.find("driver roto") != std::string::npos);
    CHECK(thrown.backend == "ASIO");
}

TEST_CASE("audio ws022: listDevices marks each side and keeps the old order", "[audio][ws022]")
{
    FakeMachine m;
    const auto list = m.catalog.listDevices("Windows Audio");
    REQUIRE(list.size() == 4);
    CHECK(list[0].name == "Speakers (Realtek)");
    CHECK(list[1].name == "Headphones (USB)");
    CHECK(list[2].name == "Mic (Realtek)");
    CHECK(list[3].name == "Mic (USB)");
    CHECK(list[0].isOutput);
    CHECK_FALSE(list[0].isInput);
    CHECK(list[0].outputNames.size() == 4);
    CHECK(list[0].inputNames.empty());
    CHECK(list[2].isInput);
    CHECK_FALSE(list[2].isOutput);
    CHECK(list[2].inputNames == Names{"Mic 1", "Mic 2"});
    CHECK(list[2].defaultSampleRate == 48000.0);
    CHECK(list[0].backend == "Windows Audio");

    const auto asio = m.catalog.listDevices("ASIO");
    REQUIRE(asio.size() == 2);
    CHECK(asio[0].isInput);
    CHECK(asio[0].isOutput);
    CHECK(asio[0].error.empty());
    CHECK_FALSE(asio[1].error.empty());

    CHECK(m.catalog.listDevices("Nope").empty());
    CHECK(m.catalog.names("Nope").backend.empty());
    CHECK(m.catalog.names("ASIO").inputs == Names{"Volt", "Unplugged"});
    CHECK(m.catalog.backendNames() == Names{"Windows Audio", "ASIO"});
}

TEST_CASE("audio ws022: the open device is described from the cache without loading the driver again", "[audio][ws022]")
{
    FakeMachine m;
    AudioDeviceDescription open;
    open.backend = "ASIO";
    open.inputDevice = "Volt";
    open.outputDevice = "Volt";
    open.inputNames = {"A", "B", "C"};
    open.outputNames = {"X", "Y"};
    open.sampleRates = {48000};
    open.bufferSizes = {64};
    m.catalog.setOpenDevice(open);

    const int before = m.asio.describes;
    const auto d = m.catalog.describe(setup("ASIO", "Volt", "Volt"));
    CHECK(d.method == DescribeMethod::OpenDevice);
    CHECK(d.inputNames == Names{"A", "B", "C"});
    CHECK(d.defaultInputChannels == Ints{1, 2});
    CHECK(m.asio.describes == before);

    const auto list = m.catalog.listDevices("ASIO");
    REQUIRE(list.size() == 2);
    CHECK(list[0].inputNames.size() == 3); // Volt, desde la caché
    CHECK(m.asio.describes == before + 1); // sólo Unplugged pasó por el driver

    m.catalog.clearOpenDevice();
    CHECK(m.catalog.describe(setup("ASIO", "Volt", "Volt")).method == DescribeMethod::DeviceObject);
}

TEST_CASE("audio ws022: a session preference with a single device name maps to the side where it exists",
          "[audio][ws022]")
{
    FakeMachine m;
    const auto headphones = setupFromPreference("Windows Audio", "Headphones (USB)", 44100.0, 128, m.wasapi.names);
    CHECK(headphones.outputDevice == "Headphones (USB)");
    CHECK(headphones.inputDevice == "Mic (Realtek)"); // la entrada del sistema, sin aviso
    CHECK(headphones.sampleRate == 44100.0);
    CHECK(headphones.bufferSize == 128);
    CHECK(m.catalog.describe(headphones).warnings.empty());

    const auto mic = setupFromPreference("Windows Audio", "Mic (USB)", 48000.0, 64, m.wasapi.names);
    CHECK(mic.inputDevice == "Mic (USB)");
    CHECK(mic.outputDevice == "Speakers (Realtek)");

    const auto volt = setupFromPreference("ASIO", "Volt", 48000.0, 64, m.asio.names);
    CHECK(volt.inputDevice == "Volt");
    CHECK(volt.outputDevice == "Volt");

    const auto gone = setupFromPreference("Windows Audio", "Gone", 48000.0, 64, m.wasapi.names);
    const auto described = m.catalog.describe(gone);
    CHECK(described.outputDevice == "Speakers (Realtek)");
    CHECK(mentions(described.warnings, "Gone"));
}

TEST_CASE("audio ws022: sessions saved before WS-022 load and resolve on this machine", "[audio][ws022]")
{
    const auto loaded =
        loadSessionFile(std::filesystem::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline");
    REQUIRE(loaded.session.has_value());
    const auto& audio = loaded.session->audio;
    CHECK(audio.deviceType == "Windows Audio (Exclusive Mode)");
    CHECK(audio.deviceName == "Universal Audio Volt");

    // Esta máquina simulada no tiene ni el backend ni la Volt: el del sistema, con aviso, y la tasa de la sesión.
    FakeMachine m;
    const auto wanted = setupFromPreference(audio.deviceType, audio.deviceName, audio.sampleRate, audio.bufferSize,
                                            m.catalog.names(audio.deviceType));
    CHECK(wanted.sampleRate == audio.sampleRate);
    const auto d = m.catalog.describe(wanted);
    CHECK(d.error.empty());
    CHECK(d.backend == "Windows Audio");
    CHECK(d.outputDevice == "Speakers (Realtek)");
    CHECK(d.inputDevice == "Mic (Realtek)");
    CHECK(mentions(d.warnings, "Windows Audio (Exclusive Mode)"));
}

TEST_CASE("audio ws022: AudioDeviceInfo and engines written before WS-022 keep working", "[audio][ws022]")
{
    // AudioDeviceInfo con los ocho campos de WS-010: los nuevos quedan a su valor neutro.
    const AudioDeviceInfo old{"ASIO", "Volt", {"In 1"}, {"Out 1", "Out 2"}, {48000.0}, {64}, 48000.0, 64};
    CHECK_FALSE(old.isInput);
    CHECK_FALSE(old.isOutput);
    CHECK(old.error.empty());
    const AudioDeviceSetup oldSetup{"ASIO", "Volt", "Volt", 48000.0, 64, {}, {}};
    CHECK(oldSetup.inputChannels.empty());

    // Un AudioEngine que sólo implementa lo de WS-010 compila y responde con las implementaciones por defecto.
    testing::MinimalAudioEngine engine;
    const auto wasapi = engine.listDeviceNames("Windows Audio");
    CHECK(wasapi.backend == "Windows Audio");
    CHECK(wasapi.outputs == Names{"Speakers"});
    CHECK(wasapi.inputs == Names{"Mic"});
    CHECK(wasapi.separateInputsAndOutputs);
    const auto asio = engine.listDeviceNames("ASIO");
    CHECK(asio.inputs == Names{"Volt"});
    CHECK_FALSE(asio.separateInputsAndOutputs);
    CHECK(engine.listDeviceNames("Nope").backend.empty());
    CHECK_FALSE(engine.describeDevice(setup("ASIO", "Volt", "Volt")).error.empty());
    bool called = false;
    CHECK(engine.probeAsync(setup("ASIO", "Volt", "Volt"), [&](const DeviceProbeResult&) { called = true; }) == 0);
    CHECK_FALSE(engine.cancelProbe(1));
    CHECK(engine.pumpProbes() == 0);
    CHECK_FALSE(called);
}

TEST_CASE("audio ws022: enumerations from two catalogs and two threads never overlap", "[audio][ws022]")
{
    std::atomic<int> active{0};
    std::atomic<int> maxActive{0};
    std::atomic<int> total{0};
    const auto track = [&]
    {
        const int now = ++active;
        int seen = maxActive.load();
        while (now > seen && !maxActive.compare_exchange_weak(seen, now))
        {
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        ++total;
        --active;
    };
    FakeMachine a;
    FakeMachine b;
    a.wasapi.onDescribe = a.asio.onDescribe = b.wasapi.onDescribe = b.asio.onDescribe = track;

    std::thread first(
        [&]
        {
            for (int i = 0; i < 10; ++i)
            {
                (void)a.catalog.describe(setup("ASIO", "Volt", "Volt"));
                (void)a.catalog.listDevices("Windows Audio");
            }
        });
    std::thread second(
        [&]
        {
            for (int i = 0; i < 10; ++i)
            {
                (void)b.catalog.describe(setup("Windows Audio", "Mic (USB)", ""));
                (void)b.catalog.listDevices("ASIO");
            }
        });
    first.join();
    second.join();
    CHECK(maxActive.load() == 1);
    CHECK(total.load() == 10 * (1 + 4) + 10 * (1 + 2));
}

TEST_CASE("audio ws022: listing names never waits for a describe running on another thread", "[audio][ws022]")
{
    // El latido da el motor por colgado en ~1 s: main no puede esperar a una sonda de WASAPI exclusivo (~2,5 s).
    FakeMachine m;
    std::atomic<bool> holding{false};
    std::atomic<bool> release{false};
    m.asio.onDescribe = [&]
    {
        holding = true;
        while (!release)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    };
    std::thread prober([&] { (void)m.catalog.describe(setup("ASIO", "Volt", "Volt")); });
    while (!holding)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));

    const int scansBefore = m.wasapi.scans;
    const auto t0 = std::chrono::steady_clock::now();
    const auto names = m.catalog.names("Windows Audio");
    const auto backends = m.catalog.backendNames();
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    release = true;
    prober.join();

    CHECK(ms < 50.0);
    CHECK(names.outputs == Names{"Speakers (Realtek)", "Headphones (USB)"});
    CHECK(backends == Names{"Windows Audio", "ASIO"});
    CHECK(m.wasapi.scans == scansBefore); // no reescaneó con el candado ocupado: leyó la última lista
    CHECK(m.wasapi.peeks == 1);

    // Con el candado libre, sí reescanea.
    (void)m.catalog.names("Windows Audio");
    CHECK(m.wasapi.scans == scansBefore + 1);
}

TEST_CASE("audio ws022: asio buffer sizes follow the JUCE rules", "[audio][ws022][asio]")
{
    CHECK(asioBufferSizes(480, 480, 480, 0) == Ints{480}); // Steinberg built-in en esta máquina
    CHECK(asioBufferSizes(64, 2048, 256, -1) == Ints{64, 128, 256, 512, 1024, 2048});
    CHECK(asioBufferSizes(32, 256, 100, 32) == Ints{32, 64, 96, 100, 128, 160, 192, 224, 256});
    CHECK(asioBufferSizes(64, 2048, 512, 8).size() == 125); // ASIO4ALL: los 125 tamaños que lista JUCE
}

TEST_CASE("audio ws022: asio channel names are trimmed and duplicates get numbers", "[audio][ws022][asio]")
{
    CHECK(asioChannelNames({" Out ", "Out", "In", "Out"}) == Names{"Out (1)", "Out (2)", "In", "Out (3)"});
    CHECK(asioChannelNames({"In 1", "In 2"}) == Names{"In 1", "In 2"});
    CHECK(asioChannelNames({}).empty());
}

TEST_CASE("audio ws022: asio candidate sample rates are the JUCE list", "[audio][ws022][asio]")
{
    const auto& rates = asioCandidateSampleRates();
    CHECK(rates.size() == 21);
    CHECK(std::is_sorted(rates.begin(), rates.end()));
    CHECK(rates.front() == 8000.0);
    CHECK(rates.back() == 768000.0);
    for (const double r : {44100.0, 48000.0, 88200.0, 96000.0, 192000.0})
        CHECK(std::find(rates.begin(), rates.end(), r) != rates.end());
}
