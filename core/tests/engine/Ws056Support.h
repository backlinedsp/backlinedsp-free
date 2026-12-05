#pragma once

// WS-056: banco de pruebas del audio real del motor sin hardware. HostRig = AudioHost con un SimulatedAudioEngine en
// modo manual (el test hace de driver con renderBlocks()), el TestPlugin de WS-012 (VST3 de prueba) y un FakePlugin de
// WS-011 (formato LV2 de prueba: retardo puro o NaN) en un catálogo en memoria, y un reloj de main que avanza a mano.
// El hilo del test es main (ADR-0005) y crea el runtime de JUCE. Sin dispositivos reales ni ventanas.
// WS-060 (b): open()/close() corren en el hilo de dispositivos del host, así que esperar al dispositivo es bombear con
// plazo de reloj real (pumpUntil), no un número fijo de pump().

#include "../graph/FakePlugin.h"
#include "../plugins/TestPlugin.h"
#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/plugins/PluginScanner.h"
#include "engine/AudioHost.h"
#include "graph/AudioGraphImpl.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace backlinedsp::ws056
{
using Clock = std::chrono::steady_clock;

/// Catálogo en memoria (el del motor es una caché firmada en disco; aquí basta con find()).
class MemoryCatalog final : public PluginCatalog
{
public:
    std::vector<PluginDescription> entries;

    bool load() override
    {
        return true;
    }
    std::vector<PluginDescription> all() const override
    {
        return entries;
    }
    std::optional<PluginDescription> find(PluginFormatId format, std::string_view uid) const override
    {
        for (const auto& entry : entries)
            if (entry.ref.format == format && entry.ref.uid == uid)
                return entry;
        return std::nullopt;
    }
    std::vector<PluginDescription> substitutesFor(const PluginRef&) const override
    {
        return {};
    }
    bool isBlacklisted(const std::filesystem::path&) const override
    {
        return false;
    }
    std::vector<BlacklistedFile> blacklisted() const override
    {
        return {};
    }
    void unblacklist(const std::filesystem::path&) override
    {
    }
};

/// uids del formato falso (FakePlugin de WS-011 con el formato LV2 de prueba).
inline constexpr std::string_view kFakeDelay64 = "ws.fake.delay64";     ///< retardo puro de 64 muestras
inline constexpr std::string_view kFakeNaN = "ws.fake.nan";             ///< deja NaN e Inf en cada bloque
inline constexpr std::string_view kFakeSidechain = "ws.fake.sidechain"; ///< declara bus de sidechain estéreo

/// PluginFormat que crea FakePlugin por uid. Resuelve dentro de la llamada.
class FakeFormat final : public PluginFormat
{
public:
    PluginFormatId id() const noexcept override
    {
        return PluginFormatId::Lv2;
    }
    std::vector<std::filesystem::path> defaultSearchPaths() const override
    {
        return {};
    }
    std::vector<PluginDescription> describeFile(const std::filesystem::path&) override
    {
        return {};
    }
    void instantiate(const PluginDescription& description, const ProcessSetup&, InstantiateCallback done) override
    {
        test::FakePlugin::Config config;
        if (description.ref.uid == kFakeDelay64)
            config.latency = 64;
        else if (description.ref.uid == kFakeNaN)
            config.nonFinite = true;
        else if (description.ref.uid == kFakeSidechain)
            config.sidechainChannels = 2;
        else
        {
            done(nullptr, "uid desconocido para el formato falso");
            return;
        }
        ++created;
        done(std::make_unique<test::FakePlugin>(config), {});
    }
    int created = 0;
};

inline PluginDescription fakeDescription(std::string_view uid)
{
    PluginDescription d;
    d.ref.format = PluginFormatId::Lv2;
    d.ref.uid = std::string(uid);
    d.ref.name = "Fake " + std::string(uid);
    d.ref.vendor = "BacklineDSP";
    d.numInputs = 2;
    d.numOutputs = 2;
    d.sidechainChannels = uid == kFakeSidechain ? 2 : 0;
    return d;
}

/// Canal de entrada lineal. Ids de plugin como números de PluginId.
inline ChannelModel channel(std::uint32_t id, std::vector<int> in, std::vector<int> out,
                            std::vector<std::uint32_t> chain = {})
{
    ChannelModel c;
    c.id = ChannelId{id};
    c.name = "Canal " + std::to_string(id);
    c.color = "#E0A030";
    c.in = std::move(in);
    c.out = std::move(out);
    for (const auto plugin : chain)
        c.chain.push_back(PluginId{plugin});
    return c;
}

inline PluginModel pluginModel(std::uint32_t id, const PluginRef& ref)
{
    PluginModel p;
    p.id = PluginId{id};
    p.ref = ref;
    p.label = ref.name;
    return p;
}

inline PluginRef testPluginRef()
{
    return test::testPluginDescription().ref;
}

inline PluginRef fakeRef(std::string_view uid)
{
    return fakeDescription(uid).ref;
}

/// Entrada por defecto: rampa determinista distinta por canal (no se repite en 997 muestras), para comparar bit a bit.
inline float rampInput(int channel, std::int64_t sample)
{
    const auto step = static_cast<float>(sample % 997 + 1) * 0.0009f;
    return channel % 2 == 1 ? step : -step;
}

struct RigOptions
{
    test::TestPlugin::Options testPlugin;
    int inputs = 2;
    int outputs = 2;
    int bufferSize = 64;
    std::function<float(int, std::int64_t)> input = rampInput;
    bool openDevice = true;
    int openDelayMs = 0; ///< WS-060 (b): lo que tarda open() del simulado (en el hilo de dispositivos)
    std::chrono::milliseconds shutdownTimeout{kDeviceShutdownTimeoutMs}; ///< WS-060 (b)
    audio_detail::SimulatedLoopback loopback; ///< WS-054: cable salida -> entrada del simulado (apagado por defecto)
    EditorDisplayProvider displayProvider;    ///< WS-086 (b): pantallas virtuales para los editores (vacío = reales)
    std::filesystem::path thumbnailDirectory; ///< WS-086 (b): caché de miniaturas en disco (vacía = sólo memoria)
    bool foregroundGuardian = true;           ///< WS-125
    /// WS-159: procesos con más CPU que acompañan a cada corte (vacío = sin monitor de procesos)
    std::function<std::vector<std::pair<std::string, double>>()> topProcesses;
    std::shared_ptr<const UrgentPanic> urgentPanic; ///< WS-179 (c): pánico urgente que lee el grafo (vacío = sin atajo)
    /// WS-252 (a2): salidas del segundo dispositivo de salida simulado (kSimulatedDeviceB); 0 = no existe.
    int secondDeviceOutputs = 0;
};

class HostRig
{
public:
    explicit HostRig(RigOptions options = {}) : options_(options)
    {
        catalog.entries.push_back(test::testPluginDescription());
        catalog.entries.push_back(fakeDescription(kFakeDelay64));
        catalog.entries.push_back(fakeDescription(kFakeNaN));
        catalog.entries.push_back(fakeDescription(kFakeSidechain));
        session.id = "ws056-test";
        session.name = "WS-056";
        session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
        session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
        session.audio.bufferSize = options.bufferSize;
        now = Clock::time_point{} + std::chrono::hours(1);
    }

    ~HostRig()
    {
        host.reset(); // instancias (JUCE) antes que el runtime
    }

    HostRig(const HostRig&) = delete;
    HostRig& operator=(const HostRig&) = delete;

    /// Crea el AudioHost (sin begin()). Se puede cambiar la sesión antes.
    void create(EditionLimits limits = kReferenceLimits)
    {
        AudioHostOptions options;
        options.limits = limits;
        options.openDevice = options_.openDevice;
        options.clock = [this] { return now; };
        options.deviceShutdownTimeout = options_.shutdownTimeout;
        options.displayProvider = options_.displayProvider;       // WS-086 (b)
        options.thumbnailDirectory = options_.thumbnailDirectory; // WS-086 (b)
        options.foregroundGuardian = options_.foregroundGuardian; // WS-125
        options.topProcesses = options_.topProcesses;             // WS-159
        options.urgentPanic = options_.urgentPanic;               // WS-179 (c)
        options.engineFactory = [this]
        {
            audio_detail::SimulatedAudioOptions sim;
            sim.inputs = options_.inputs;
            sim.outputs = options_.outputs;
            sim.realtime = false;
            sim.input = options_.input;
            sim.openDelayMs = options_.openDelayMs;
            sim.loopback = options_.loopback;                       // WS-054
            sim.secondDeviceOutputs = options_.secondDeviceOutputs; // WS-252 (a2)
            auto engine = std::make_unique<audio_detail::SimulatedAudioEngine>(sim);
            this->sim = engine.get();
            return engine;
        };
        options.formatsFactory = [this]
        {
            std::vector<std::unique_ptr<PluginFormat>> formats;
            auto testFormatOwned = std::make_unique<test::TestPluginFormat>(PluginFormatId::Vst3, options_.testPlugin);
            testFormat = testFormatOwned.get();
            formats.push_back(std::move(testFormatOwned));
            auto fake = std::make_unique<FakeFormat>();
            fakeFormat = fake.get();
            formats.push_back(std::move(fake));
            for (auto& extra : extraFormats)
                formats.push_back(std::move(extra));
            extraFormats.clear();
            return formats;
        };
        host = std::make_unique<AudioHost>(std::move(options), catalog);
    }

    /// create() + begin() + pump hasta que el dispositivo simulado corre. false si no llega en `timeout` (WS-060 b:
    /// el open() va en el hilo de dispositivos).
    bool start(std::chrono::milliseconds timeout = std::chrono::seconds(10), EditionLimits limits = kReferenceLimits)
    {
        if (!host)
            create(limits);
        host->begin(session);
        return pumpUntil([this] { return running(); }, timeout);
    }

    /// WS-060 (b): pump() hasta que `done()` o hasta `timeout` de reloj real, con 1 ms entre vueltas (el hilo de
    /// dispositivos trabaja aparte). El reloj de main de las opciones no avanza.
    bool pumpUntil(const std::function<bool()>& done, std::chrono::milliseconds timeout = std::chrono::seconds(10))
    {
        const auto deadline = Clock::now() + timeout;
        while (true)
        {
            pump();
            if (done())
                return true;
            if (Clock::now() >= deadline)
                return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    [[nodiscard]] bool running() const
    {
        return host->runtime().status.state == EngineState::Running;
    }

    /// Un pump de main; los avisos quedan en `notices`.
    AudioPumpResult pump()
    {
        auto result = host->pump(session, soloed);
        notices.insert(notices.end(), result.notices.begin(), result.notices.end());
        return result;
    }

    /// Avanza el reloj de main `ms` y bombea (mantenimiento cada 20 ms, medidores cada 33 ms).
    AudioPumpResult tick(int ms = kGraphMaintenanceIntervalMs)
    {
        now += std::chrono::milliseconds(ms);
        return pump();
    }

    EditOutcome apply(const Command& command, ChangeSource source = ChangeSource::Client)
    {
        return host->applyEdit(session, command, source, soloed);
    }

    /// `blocks` bloques del driver simulado grabando la salida física `channel` (desde 1).
    std::vector<float> render(int blocks, int channel = 1)
    {
        sim->startCapture(static_cast<std::size_t>(blocks) * static_cast<std::size_t>(options_.bufferSize));
        sim->renderBlocks(blocks);
        return sim->captured(channel);
    }

    /// Lo mismo que render(), pero devuelve todas las salidas físicas abiertas (1..outputs).
    std::vector<std::vector<float>> renderAll(int blocks)
    {
        sim->startCapture(static_cast<std::size_t>(blocks) * static_cast<std::size_t>(options_.bufferSize));
        sim->renderBlocks(blocks);
        std::vector<std::vector<float>> out;
        for (int c = 1; c <= options_.outputs; ++c)
            out.push_back(sim->captured(c));
        return out;
    }

    [[nodiscard]] bool hasNotice(std::string_view code) const
    {
        return std::any_of(notices.begin(), notices.end(), [&](const Notice& n) { return n.code == code; });
    }

    [[nodiscard]] graph_detail::AudioGraphImpl& graphImpl() const
    {
        return dynamic_cast<graph_detail::AudioGraphImpl&>(host->graph());
    }

    [[nodiscard]] std::uint64_t generation() const
    {
        return host->graph().latencyReport().generation;
    }

    [[nodiscard]] const RigOptions& rigOptions() const noexcept
    {
        return options_;
    }

    audio_detail::ScopedJuceRuntime juce; ///< primero: el hilo del test es el de mensajes de JUCE
    MemoryCatalog catalog;
    std::vector<std::unique_ptr<PluginFormat>> extraFormats; ///< formatos reales que añade un test (CLAP, VST3)
    test::TestPluginFormat* testFormat = nullptr;
    FakeFormat* fakeFormat = nullptr;
    audio_detail::SimulatedAudioEngine* sim = nullptr;
    Clock::time_point now{};
    SessionModel session;
    std::vector<ChannelId> soloed;
    std::vector<Notice> notices;
    std::unique_ptr<AudioHost> host;

private:
    RigOptions options_;
};

/// Valor normalizado de la ganancia del TestPlugin (-60..+12 dB, lineal en dB) para `db`.
inline float testGainNormalized(float db)
{
    return (db + 60.0f) / 72.0f;
}

/// Mayor diferencia entre muestras consecutivas en [begin, end).
inline float maxStep(const std::vector<float>& signal, std::size_t begin, std::size_t end)
{
    float result = 0.0f;
    for (std::size_t i = std::max<std::size_t>(begin, 1); i < std::min(end, signal.size()); ++i)
        result = std::max(result, std::fabs(signal[i] - signal[i - 1]));
    return result;
}
} // namespace backlinedsp::ws056
