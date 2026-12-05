// WS-179 (c): medida de la latencia del pánico, desde que un cliente envía `panic.set {on: true}` (o el pedal MIDI
// llega a la bandeja) hasta que el hilo de audio lo aplica, en tres escenarios: main libre, cola de órdenes larga o
// llena, y main ocupado en una carga en frío de plugin. Oculto ([.][ws179-measure]): se lanza a mano y su salida va a
// el informe de WS-179 c, antes y después del cambio, con el mismo código.
//  - Nivel A (servidor del protocolo con un handler de mentira, como WS-112): cuándo despacha main la orden.
//  - Nivel B (motor real con el dispositivo simulado en tiempo real, 64 muestras a 48 kHz, y el TestPlugin a -60 dB con
//    entrada constante 0,5): cuándo sale por la salida física el seco del pánico. Un renderer sonda envuelve al del
//    motor y anota, en el hilo de audio y sin asignar, el primer bloque cuyo pico pasa de 0,05 (el seco vale 0,5; el
//    procesado, 0,0005). El primer bloque con el pánico ya lleva la rampa de 5 ms a 64/240 = 0,27 del seco.
// Sin hardware, sin ventanas y sin plugins reales (TestPlugin de WS-012 con carga en frío de 1,5 s, como WS-112). El
// hilo del test es main (ADR-0005) en el nivel B. Nombres de TEST_CASE en ASCII (ctest en Windows).

#include "../plugins/TestPlugin.h"
#include "../protocol/ProtocolTestSupport.h"
#include "../support/ScopedTestThread.h"
#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/control/ControlMap.h"
#include "backlinedsp/control/MidiInput.h"
#include "backlinedsp/engine/Engine.h"
#include "backlinedsp/protocol/Codec.h"
#include "backlinedsp/session/SessionIo.h"
#include "plugins/PluginCatalogImpl.h"
#include "plugins/ScanProtocol.h"
#include "protocol/EngineClient.h"
#include "protocol/ProtocolServerImpl.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace std::chrono_literals;
using json = nlohmann::json;

namespace
{
using Clock = std::chrono::steady_clock;

std::int64_t nowNs()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
}

double msSince(std::int64_t fromNs, std::int64_t toNs)
{
    return static_cast<double>(toNs - fromNs) / 1.0e6;
}

void spinFor(std::chrono::microseconds duration)
{
    const auto end = Clock::now() + duration;
    while (Clock::now() < end)
    {
    }
}

/// Resumen de una serie de latencias en ms (las que no llegaron cuentan aparte).
struct Series
{
    std::vector<double> values;
    int missing = 0;

    void add(std::optional<double> value)
    {
        if (value)
            values.push_back(*value);
        else
            ++missing;
    }

    [[nodiscard]] std::string text() const
    {
        std::ostringstream out;
        out << std::fixed << std::setprecision(2);
        if (values.empty())
            out << "sin datos";
        else
        {
            auto sorted = values;
            std::sort(sorted.begin(), sorted.end());
            const auto at = [&](double p) { return sorted[static_cast<std::size_t>(p * (sorted.size() - 1))]; };
            out << "n=" << sorted.size() << " min " << sorted.front() << " p50 " << at(0.5) << " p95 " << at(0.95)
                << " max " << sorted.back() << " ms";
        }
        if (missing > 0)
            out << " (" << missing << " sin llegar)";
        return out.str();
    }
};

// =====================================================================================================================
// Nivel A: servidor del protocolo con un handler de mentira (coste de cada orden con espera activa)

constexpr const char* kToken = "tok-ws179-0123456789";
constexpr std::uint32_t kBusyNode = 77; ///< param.set a este nodo: main "carga un plugin" declarándolo (setMainBusy)

class PanicTimingHandler : public CommandHandler
{
public:
    std::variant<Welcome, ErrorInfo> onHello(const ClientInfo&, const Hello&) override
    {
        Welcome welcome;
        welcome.engineVersion = "test";
        welcome.product = "Ws179";
        welcome.instanceId = "ws179";
        welcome.limits = kReferenceLimits;
        return welcome;
    }

    Pong makePong(std::uint64_t seq) override
    {
        return Pong{seq, 40, 0, 1000};
    }

    StateFull makeStateFull() override
    {
        return StateFull{40, "{}"};
    }

    void onCommand(const ClientInfo&, const CommandEnvelope& envelope, ReplyFn reply) override
    {
        if (const auto* set = std::get_if<ParamSet>(&envelope.command))
        {
            if (set->nodeId == PluginId{kBusyNode})
            {
                server->setMainBusy(true);
                spinFor(blockFor);
                server->setMainBusy(false);
            }
            else
                spinFor(costPerCommand);
        }
        else if (const auto* panic = std::get_if<PanicSet>(&envelope.command))
        {
            if (panic->on)
                panicOnAtNs.store(nowNs());
        }
        Result result;
        result.requestId = envelope.requestId;
        result.ok = true;
        result.revision = 40;
        reply(std::move(result));
    }

    void onDisconnected(const ClientInfo&, bool) override
    {
    }

    ProtocolServerImpl* server = nullptr;
    std::atomic<std::int64_t> panicOnAtNs{0};
    std::chrono::microseconds costPerCommand{0};
    std::chrono::microseconds blockFor{1500ms};
};

struct ServerFixture
{
    ServerFixture()
    {
        handler.server = &server;
        ServerConfig config;
        config.firstPort = testing::testPort();
        config.lastPort = static_cast<std::uint16_t>(config.firstPort + 4);
        config.localToken = kToken;
        config.instanceId = "ws179";
        config.engineVersion = "test";
        // WS-179 (c), medida «después»: cuándo pide el hilo de red el pánico al audio (el atajo). Antes no existía.
        config.urgentPanic = [this] { urgentAtNs.store(nowNs()); };
        config.urgentPanicDone = [] {};
        const auto started = server.start(config, handler);
        REQUIRE(started.ok);
        port = started.port;
        pumper = std::make_unique<testing::PumpThread>([this] { server.pump(); });
    }

    ~ServerFixture()
    {
        pumper.reset();
        server.stop();
    }

    EngineClient::Options options() const
    {
        EngineClient::Options o;
        o.port = port;
        o.token = kToken;
        o.name = "ws179";
        return o;
    }

    PanicTimingHandler handler;
    ProtocolServerImpl server;
    std::unique_ptr<testing::PumpThread> pumper;
    std::uint16_t port = 0;
    std::atomic<std::int64_t> urgentAtNs{0};
};

/// Lo que pasó con un `panic.set {on: true}` medido en el nivel A.
struct ServerPanic
{
    std::optional<double> dispatchMs; ///< hasta que main lo despachó (handler)
    std::optional<double> resultMs;   ///< hasta que el cliente recibió su `result`
    std::string resultCode;           ///< "ok" o el código de error
    std::optional<double> urgentMs;   ///< hasta que el hilo de red pidió el pánico al audio (sólo «después»)
};

/// Envía `panic.set {on: true}` (ya con lo que haya en la cola por delante) y espera su result y su despacho.
ServerPanic sendServerPanic(ServerFixture& f, EngineClient& client, std::chrono::milliseconds timeout = 5s)
{
    ServerPanic out;
    f.handler.panicOnAtNs = 0;
    f.urgentAtNs = 0;
    const auto t0 = nowNs();
    const auto id = client.sendCommand(PanicSet{true});
    const auto deadline = Clock::now() + timeout;
    bool gotResult = false;
    while (Clock::now() < deadline && (!gotResult || f.handler.panicOnAtNs.load() == 0))
    {
        if (auto message = client.receive(1ms))
            if (const auto* result = std::get_if<Result>(&*message); result && result->requestId == id)
            {
                gotResult = true;
                out.resultMs = msSince(t0, nowNs());
                out.resultCode = result->ok ? "ok" : std::string(toString(result->error->code));
                if (!result->ok)
                    break; // rechazado: main no lo verá nunca
            }
    }
    if (const auto at = f.handler.panicOnAtNs.load(); at != 0)
        out.dispatchMs = msSince(t0, at);
    if (const auto at = f.urgentAtNs.load(); at != 0)
        out.urgentMs = msSince(t0, at);
    return out;
}

/// Recibe todo lo que llegue durante `duration`.
void drainFor(EngineClient& client, std::chrono::milliseconds duration)
{
    const auto end = Clock::now() + duration;
    while (Clock::now() < end)
        (void)client.receive(5ms);
}

// =====================================================================================================================
// Nivel B: motor real con un renderer sonda

constexpr float kLoudThreshold = 0.05f;
constexpr float kInputLevel = 0.5f;

/// Envuelve al renderer del motor: tras cada bloque mira el pico de la salida física 1 y anota el primer bloque fuerte
/// desde que se armó. @thread render(): audio; el resto, main o el hilo de dispositivos; arm()/loud(): el cliente
class ProbeRenderer final : public AudioRenderer
{
public:
    void prepareToRender(const RenderSpec& spec) override
    {
        if (inner != nullptr)
            inner->prepareToRender(spec);
    }

    void render(const DeviceBlock& block) noexcept override
    {
        if (inner != nullptr)
            inner->render(block);
        float peak = 0.0f;
        if (block.numOutputs > 0 && block.outputs[0] != nullptr)
            for (int i = 0; i < block.numSamples; ++i)
                peak = std::max(peak, std::fabs(block.outputs[0][i]));
        lastPeak.store(peak, std::memory_order_relaxed);
        blocks.fetch_add(1, std::memory_order_relaxed);
        if (peak > kLoudThreshold)
        {
            std::int64_t expected = 0;
            if (armed.load(std::memory_order_acquire))
                firstLoudNs.compare_exchange_strong(expected, nowNs(), std::memory_order_acq_rel);
        }
        else
            lastQuietNs.store(nowNs(), std::memory_order_relaxed);
    }

    void releaseRender() override
    {
        if (inner != nullptr)
            inner->releaseRender();
    }

    void arm()
    {
        firstLoudNs.store(0, std::memory_order_release);
        armed.store(true, std::memory_order_release);
    }

    AudioRenderer* inner = nullptr;
    std::atomic<bool> armed{false};
    std::atomic<std::int64_t> firstLoudNs{0};
    std::atomic<std::int64_t> lastQuietNs{0};
    std::atomic<float> lastPeak{0.0f};
    std::atomic<std::uint64_t> blocks{0};
};

/// AudioEngine que delega en un SimulatedAudioEngine y mete ProbeRenderer entre el motor y el renderer.
class ProbeAudioEngine final : public AudioEngine
{
public:
    ProbeAudioEngine(std::unique_ptr<AudioEngine> inner, ProbeRenderer& probe) : inner_(std::move(inner)), probe_(probe)
    {
    }

    std::vector<std::string> listBackends() override
    {
        return inner_->listBackends();
    }
    std::vector<AudioDeviceInfo> listDevices(std::string_view backend) override
    {
        return inner_->listDevices(backend);
    }
    AudioBackendDevices listDeviceNames(std::string_view backend) override
    {
        return inner_->listDeviceNames(backend);
    }
    AudioDeviceDescription describeDevice(const AudioDeviceSetup& setup) override
    {
        return inner_->describeDevice(setup);
    }
    ProbeId probeAsync(const AudioDeviceSetup& setup, DeviceProbeCallback callback) override
    {
        return inner_->probeAsync(setup, std::move(callback));
    }
    bool cancelProbe(ProbeId id) override
    {
        return inner_->cancelProbe(id);
    }
    std::size_t pumpProbes() override
    {
        return inner_->pumpProbes();
    }
    OpenResult open(const AudioDeviceSetup& setup) override
    {
        return inner_->open(setup);
    }
    void close() override
    {
        inner_->close();
    }
    void setRenderer(AudioRenderer* renderer) override
    {
        if (renderer != nullptr)
        {
            probe_.inner = renderer;
            inner_->setRenderer(&probe_);
        }
        else
        {
            inner_->setRenderer(nullptr);
            probe_.inner = nullptr;
        }
    }
    AudioEngineStatus status() const override
    {
        return inner_->status();
    }
    void resetCounters() override
    {
        inner_->resetCounters();
    }
    std::size_t takeXrunCuts(std::vector<XrunCut>& out) override
    {
        return inner_->takeXrunCuts(out);
    }
    void setListener(AudioEngineListener* listener) override
    {
        inner_->setListener(listener);
    }
    MeterSource& physicalMeters() override
    {
        return inner_->physicalMeters();
    }
    bool hasControlPanel() const override
    {
        return inner_->hasControlPanel();
    }
    void showControlPanel() override
    {
        inner_->showControlPanel();
    }

private:
    std::unique_ptr<AudioEngine> inner_;
    ProbeRenderer& probe_;
};

/// Lo que pasó con un pánico medido en el nivel B.
struct EnginePanic
{
    std::optional<double> audioMs;  ///< hasta el primer bloque con el seco en la salida
    std::optional<double> resultMs; ///< hasta el `result` (sólo panic.set)
    std::optional<double> noticeMs; ///< hasta el `notice` panic.on (main ya lo aplicó y lo publicó)
    std::string resultCode;
};

/// Lo que el cliente del nivel B deja para imprimir y comprobar tras join() (sin aserciones en su hilo).
struct EngineReport
{
    bool connected = false;
    bool setupOk = false;
    std::string setupError;
    Series freeAudio, freeResult, freeNotice;
    Series midiFreeAudio, midiFreeNotice;
    Series busyAudio, busyResult, busyNotice;
    Series midiBusyAudio, midiBusyNotice;
    std::vector<std::string> busyCodes;
    std::vector<std::string> fullCodes;
    Series fullAudio, fullNotice;
    double loadMs = 0.0;
};

class EngineScript
{
public:
    EngineScript(EngineClient& client, ProbeRenderer& probe, MidiInbox& inbox)
        : client_(client), probe_(probe), inbox_(inbox)
    {
    }

    /// Espera el result de `id` atendiendo lo demás (avisos). nullopt si no llega.
    std::optional<Result> waitResult(std::uint64_t id, std::chrono::milliseconds timeout = 10s)
    {
        if (const auto seen = results_.find(id); seen != results_.end()) // ya llegó mientras se esperaba otra cosa
            return seen->second;
        const auto deadline = Clock::now() + timeout;
        while (Clock::now() < deadline)
            if (auto message = client_.receive(2ms))
            {
                noteMessage(*message);
                if (const auto* result = std::get_if<Result>(&*message); result && result->requestId == id)
                    return *result;
            }
        return std::nullopt;
    }

    /// Espera el pico por debajo del umbral durante `quietFor`.
    bool waitQuiet(std::chrono::milliseconds quietFor = 30ms, std::chrono::milliseconds timeout = 5s)
    {
        const auto deadline = Clock::now() + timeout;
        auto quietSince = Clock::now();
        while (Clock::now() < deadline)
        {
            if (auto message = client_.receive(1ms))
                noteMessage(*message);
            if (probe_.lastPeak.load() > kLoudThreshold)
                quietSince = Clock::now();
            else if (Clock::now() - quietSince >= quietFor)
                return true;
        }
        return false;
    }

    /// Mide un pánico ya enviado en t0: audio, result de `id` (0 = sin result) y notice panic.on.
    EnginePanic measure(std::int64_t t0, std::uint64_t id, std::chrono::milliseconds timeout)
    {
        EnginePanic out;
        const auto deadline = Clock::now() + timeout;
        bool resultDone = id == 0;
        while (Clock::now() < deadline && (!out.audioMs || !resultDone || !out.noticeMs))
        {
            if (auto message = client_.receive(1ms))
            {
                const auto at = nowNs();
                noteMessage(*message);
                if (const auto* result = std::get_if<Result>(&*message); result && result->requestId == id)
                {
                    resultDone = true;
                    out.resultMs = msSince(t0, at);
                    out.resultCode = result->ok ? "ok" : std::string(toString(result->error->code));
                }
                else if (const auto* notice = std::get_if<Notice>(&*message); notice && notice->code == "panic.on")
                    out.noticeMs = msSince(t0, at);
            }
            if (!out.audioMs)
                if (const auto loud = probe_.firstLoudNs.load(); loud != 0)
                    out.audioMs = msSince(t0, loud);
            if (!out.resultCode.empty() && out.resultCode != "ok" && nowNs() - t0 > 3'000'000'000LL)
                break; // rechazado y sin audio en 3 s: no llegará
        }
        probe_.armed = false;
        return out;
    }

    EnginePanic panicByCommand(std::chrono::milliseconds timeout = 5s)
    {
        probe_.arm();
        const auto t0 = nowNs();
        const auto id = client_.sendCommand(PanicSet{true});
        return measure(t0, id, timeout);
    }

    EnginePanic panicByMidi(std::chrono::milliseconds timeout = 5s)
    {
        probe_.arm();
        const auto t0 = nowNs();
        (void)inbox_.push({MidiKind::Note, 1, 40, 100});
        return measure(t0, 0, timeout);
    }

    bool panicOff()
    {
        const auto result = waitResult(client_.sendCommand(PanicSet{false}));
        return result && result->ok && waitQuiet();
    }

    bool midiOff()
    {
        (void)inbox_.push({MidiKind::NoteOff, 1, 40, 0});
        return waitQuiet();
    }

    /// plugin.load de un TestPlugin (carga en frío) sin esperar al result. Devuelve su id de petición.
    std::uint64_t startColdLoad()
    {
        PluginRef ref;
        ref.format = PluginFormatId::Vst3;
        ref.uid = std::string(test::kTestPluginUid);
        return client_.sendCommand(PluginLoad{ChannelId{1}, std::nullopt, ref});
    }

    /// Espera el result de una carga y quita el plugin cargado (para que la cadena no crezca).
    bool finishColdLoad(std::uint64_t loadId)
    {
        const auto loaded = waitResult(loadId, 15s);
        if (!loaded || !loaded->ok)
            return false;
        const auto data = json::parse(loaded->data, nullptr, false);
        if (!data.is_object() || !data.contains("nodeId"))
            return false;
        const auto node = parsePluginId(data.at("nodeId").get<std::string>());
        if (!node)
            return false;
        const auto removed = waitResult(client_.sendCommand(PluginRemove{*node}));
        return removed && removed->ok;
    }

private:
    /// Guarda cada `result`: el de una carga puede llegar mientras se espera el del pánico.
    void noteMessage(const ServerMessage& message)
    {
        if (const auto* result = std::get_if<Result>(&message))
            results_[result->requestId] = *result;
    }

    std::map<std::uint64_t, Result> results_;

    EngineClient& client_;
    ProbeRenderer& probe_;
    MidiInbox& inbox_;
};

/// Conecta un cliente remoto. @thread el del cliente
bool connectRemote(EngineClient& client, std::uint16_t port, const std::string& token)
{
    EngineClient::Options o;
    o.port = port;
    o.token = token;
    o.kind = ClientKind::Remote;
    o.name = "ws179-measure";
    return client.connect(o, 5s);
}

/// Preparación: el TestPlugin en ch1 a -60 dB (carga en frío) y el pedal (nota 40, canal 1) aprendido. Vacío = bien;
/// si no, el motivo. `loadMs` = lo que tardó la carga. @thread el del cliente
std::string prepareQuietChannel(EngineClient& client, EngineScript& script, double& loadMs)
{
    const auto loadStart = nowNs();
    PluginRef ref;
    ref.format = PluginFormatId::Vst3;
    ref.uid = std::string(test::kTestPluginUid);
    const auto loaded = script.waitResult(client.sendCommand(PluginLoad{ChannelId{1}, std::nullopt, ref}), 15s);
    loadMs = msSince(loadStart, nowNs());
    if (!loaded || !loaded->ok)
        return "plugin.load falló";
    const auto gain = script.waitResult(client.sendCommand(ParamSet{PluginId{1}, ParamId{1001}, 0.0f}));
    if (!gain || !gain->ok)
        return "param.set de la ganancia falló";
    ControlAction panic;
    panic.kind = ControlActionKind::Panic;
    const auto bound =
        script.waitResult(client.sendCommand(ControlBindingAdd{*parseMidiSource("note:1:40"), panic, "Pedal"}));
    if (!bound || !bound->ok)
        return "control.binding.add falló";
    if (!script.waitQuiet(100ms))
        return "la salida no quedó a -60 dB";
    return {};
}

void runEngineScript(std::uint16_t port, const std::string& token, ProbeRenderer& probe, MidiInbox& inbox,
                     EngineReport& report)
{
    EngineClient client;
    report.connected = connectRemote(client, port, token);
    if (!report.connected)
        return;
    EngineScript script(client, probe, inbox);
    report.setupError = prepareQuietChannel(client, script, report.loadMs);
    if (!report.setupError.empty())
        return;
    report.setupOk = true;

    // B1: main libre, panic.set.
    for (int i = 0; i < 20; ++i)
    {
        const auto p = script.panicByCommand();
        report.freeAudio.add(p.audioMs);
        report.freeResult.add(p.resultMs);
        report.freeNotice.add(p.noticeMs);
        (void)script.panicOff();
    }
    // B5: main libre, pedal MIDI (Note On; el Note Off lo quita).
    for (int i = 0; i < 20; ++i)
    {
        const auto p = script.panicByMidi();
        report.midiFreeAudio.add(p.audioMs);
        report.midiFreeNotice.add(p.noticeMs);
        (void)script.midiOff();
    }
    // B4: main ocupado en una carga en frío (1,5 s, declarada con setMainBusy); el pánico a los 300 ms.
    for (int i = 0; i < 4; ++i)
    {
        const auto loadId = script.startColdLoad();
        std::this_thread::sleep_for(300ms);
        const auto p = script.panicByCommand(5s);
        report.busyAudio.add(p.audioMs);
        report.busyResult.add(p.resultMs);
        report.busyNotice.add(p.noticeMs);
        report.busyCodes.push_back(p.resultCode);
        (void)script.finishColdLoad(loadId);
        (void)script.panicOff();
    }
    // B6: lo mismo con el pedal MIDI.
    for (int i = 0; i < 4; ++i)
    {
        const auto loadId = script.startColdLoad();
        std::this_thread::sleep_for(300ms);
        const auto p = script.panicByMidi(5s);
        report.midiBusyAudio.add(p.audioMs);
        report.midiBusyNotice.add(p.noticeMs);
        (void)script.finishColdLoad(loadId);
        (void)script.midiOff();
    }
    // B3: cola llena del mismo cliente durante la carga: 300 param.set (tope 256 por cliente) y luego el pánico.
    for (int i = 0; i < 2; ++i)
    {
        const auto loadId = script.startColdLoad();
        std::this_thread::sleep_for(300ms);
        for (int k = 0; k < 300; ++k)
            (void)client.sendCommand(ParamSet{PluginId{1}, ParamId{1001}, 0.0f});
        const auto p = script.panicByCommand(5s);
        report.fullAudio.add(p.audioMs);
        report.fullNotice.add(p.noticeMs);
        report.fullCodes.push_back(p.resultCode);
        (void)script.finishColdLoad(loadId);
        drainFor(client, 500ms);
        (void)script.panicOff();
    }
}
/// Motor real (EngineImpl) con el simulado en tiempo real envuelto por la sonda, el TestPlugin con carga en frío de
/// `coldLoadMs` y una bandeja MIDI propia. El hilo del test es main: run() bombea mientras el guion del cliente corre
/// en su hilo. @thread main
class ProbedEngine
{
public:
    explicit ProbedEngine(int coldLoadMs)
    {
        {
            scan_detail::CatalogImpl catalog(dataDir_.path / "plugins");
            REQUIRE(catalog.load());
            const auto file = dataDir_.path / "fake-plugins" / "WS TestPlugin.vst3";
            std::filesystem::create_directories(file.parent_path());
            std::ofstream(file) << "ws179";
            catalog.store(file, scan_detail::fileSignature(file), {test::testPluginDescription()});
            REQUIRE(catalog.save());
        }
        SessionModel session;
        session.id = "ws179-measure";
        session.name = "WS-179";
        session.audio.sampleRate = 48000.0;
        session.audio.bufferSize = 64;
        session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
        session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
        ChannelModel ch;
        ch.id = ChannelId{1};
        ch.name = "Canal 1";
        ch.color = "#E0A030";
        ch.in = {1};
        ch.out = {1};
        session.channels = {ch};
        session.nextId = {2, 1, 1, 1};
        const auto file = dataDir_.path / "ws179.wstage";
        REQUIRE(saveSessionFile(file, session, false).ok);

        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = file;
        options.firstPort = testing::testPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.recoverAutosave = false;
        options.autosave = false;
        options.midiInbox = inbox;
        options.limits = EditionLimits{};
        options.remoteUiDirectory = std::filesystem::path{};
        options.audio = EngineAudioMode::Device;
        options.audioEngineFactory = [this]
        {
            audio_detail::SimulatedAudioOptions sim;
            sim.inputs = 2;
            sim.outputs = 2;
            sim.realtime = true;
            sim.input = [](int, std::int64_t) { return kInputLevel; };
            return std::make_unique<ProbeAudioEngine>(audio_detail::createSimulatedAudioEngine(sim), probe);
        };
        options.pluginFormats = [coldLoadMs]
        {
            test::TestPlugin::Options plugin;
            plugin.instantiateDelayMs = coldLoadMs; // carga en frío (WS-107: 1,1 s con Pro-Q 4)
            std::vector<std::unique_ptr<PluginFormat>> formats;
            formats.push_back(std::make_unique<test::TestPluginFormat>(PluginFormatId::Vst3, plugin));
            return formats;
        };
        engine = createEngine(options);
        const auto started = engine->start();
        REQUIRE(started.ok);
        port = started.port;
        const auto discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());
        token = discovery->token;
    }

    ~ProbedEngine()
    {
        if (engine)
            engine->stop();
    }

    ProbedEngine(const ProbedEngine&) = delete;
    ProbedEngine& operator=(const ProbedEngine&) = delete;

    /// Bombea main hasta que `script` acabe en su hilo (o `limit`; entonces espera a que acabe solo: sus esperas tienen
    /// tope).
    void run(const std::function<void()>& script, std::chrono::seconds limit)
    {
        std::atomic<bool> done{false};
        test::ScopedTestThread client(
            [&]
            {
                script();
                done = true;
            });
        const auto deadline = Clock::now() + limit;
        while (!done && Clock::now() < deadline)
        {
            engine->pump();
            juce.runFor(1);
        }
    }

    audio_detail::ScopedJuceRuntime juce; ///< primero: el último en destruirse

private:
    testing::DataDirGuard dataDir_;

public:
    ProbeRenderer probe; ///< antes que el motor: el motor lo usa hasta que se destruye
    std::shared_ptr<MidiInbox> inbox = std::make_shared<MidiInbox>(64);
    std::unique_ptr<Engine> engine;
    std::uint16_t port = 0;
    std::string token;
};
} // namespace

TEST_CASE("ws179 engine: during a cold plugin load panic.set and the pedal reach the audio before main returns",
          "[ws179][engine][busy]")
{
    // Motor real con audio en tiempo real (simulado): main se bloquea 800 ms instanciando un plugin (declarado con
    // setMainBusy, como WS-112) y a los 200 ms llega el pánico. Antes de WS-179 el audio esperaba a que main volviera
    // (~600 ms aquí; 1 202 ms con la carga de 1,5 s del nivel B de la medida).
    ProbedEngine e(800);
    struct Seen
    {
        bool connected = false;
        std::string setupError = "sin preparar";
        EnginePanic command;
        EnginePanic pedal;
        bool firstLoad = false;
        bool secondLoad = false;
    } seen;
    e.run(
        [&]
        {
            EngineClient client;
            seen.connected = connectRemote(client, e.port, e.token);
            if (!seen.connected)
                return;
            EngineScript script(client, e.probe, *e.inbox);
            double loadMs = 0.0;
            seen.setupError = prepareQuietChannel(client, script, loadMs);
            if (!seen.setupError.empty())
                return;
            auto loadId = script.startColdLoad();
            std::this_thread::sleep_for(200ms);
            seen.command = script.panicByCommand(5s);
            seen.firstLoad = script.finishColdLoad(loadId);
            (void)script.panicOff();
            loadId = script.startColdLoad();
            std::this_thread::sleep_for(200ms);
            seen.pedal = script.panicByMidi(5s);
            seen.secondLoad = script.finishColdLoad(loadId);
            (void)script.midiOff();
        },
        60s);
    REQUIRE(seen.connected);
    INFO(seen.setupError);
    REQUIRE(seen.setupError.empty());
    CHECK(seen.firstLoad);
    CHECK(seen.secondLoad);
    // panic.set: el audio en milisegundos; el `result` y el aviso, cuando main vuelve de la carga.
    REQUIRE(seen.command.audioMs.has_value());
    CHECK(*seen.command.audioMs < 100.0);
    REQUIRE(seen.command.resultMs.has_value());
    CHECK(seen.command.resultCode == "ok");
    CHECK(*seen.command.resultMs > *seen.command.audioMs + 300.0);
    CHECK(seen.command.noticeMs.has_value());
    // El pedal: igual, sin esperar a main.
    REQUIRE(seen.pedal.audioMs.has_value());
    CHECK(*seen.pedal.audioMs < 100.0);
    REQUIRE(seen.pedal.noticeMs.has_value());
    CHECK(*seen.pedal.noticeMs > *seen.pedal.audioMs + 300.0);
    std::cout << "[ws179] carga en frío de 800 ms, pánico a los 200 ms: panic.set audio " << *seen.command.audioMs
              << " ms, result " << *seen.command.resultMs << " ms; pedal audio " << *seen.pedal.audioMs
              << " ms, notice " << *seen.pedal.noticeMs << " ms" << std::endl;
}

TEST_CASE("ws179 measure: panic latency at the protocol server (free, long queue, full queue, busy main)",
          "[.][ws179-measure]")
{
    std::cout << "[ws179] NIVEL A: servidor del protocolo + handler de mentira (pump cada 1 ms, presupuesto "
              << kPumpCommandBudgetMs << " ms)" << std::endl;
    {
        ServerFixture f;
        EngineClient client;
        REQUIRE(client.connect(f.options()));
        Series dispatch, result, urgent;
        for (int i = 0; i < 30; ++i)
        {
            const auto p = sendServerPanic(f, client);
            dispatch.add(p.dispatchMs);
            result.add(p.resultMs);
            urgent.add(p.urgentMs);
        }
        std::cout << "[ws179] A1 main libre: despacho " << dispatch.text() << "; result " << result.text()
                  << "; atajo del hilo de red " << urgent.text() << std::endl;
    }
    {
        ServerFixture f;
        f.handler.costPerCommand = 1ms;
        EngineClient client;
        REQUIRE(client.connect(f.options()));
        Series dispatch, result, urgent;
        for (int i = 0; i < 3; ++i)
        {
            for (int k = 0; k < 200; ++k)
                (void)client.sendCommand(ParamSet{PluginId{1}, ParamId{1001}, 0.5f});
            const auto p = sendServerPanic(f, client);
            dispatch.add(p.dispatchMs);
            result.add(p.resultMs);
            urgent.add(p.urgentMs);
            drainFor(client, 400ms);
        }
        std::cout << "[ws179] A2 cola de 200 órdenes de 1 ms por delante: despacho " << dispatch.text() << "; result "
                  << result.text() << "; atajo del hilo de red " << urgent.text() << std::endl;
    }
    {
        ServerFixture f;
        f.handler.blockFor = 1500ms;
        EngineClient client;
        REQUIRE(client.connect(f.options()));
        Series dispatch, result, urgent;
        for (int i = 0; i < 3; ++i)
        {
            (void)client.sendCommand(ParamSet{PluginId{kBusyNode}, ParamId{1}, 0.5f});
            std::this_thread::sleep_for(300ms);
            const auto p = sendServerPanic(f, client);
            dispatch.add(p.dispatchMs);
            result.add(p.resultMs);
            urgent.add(p.urgentMs);
            drainFor(client, 300ms);
        }
        std::cout << "[ws179] A4 main ocupado 1,5 s (setMainBusy), pánico a los 300 ms: despacho " << dispatch.text()
                  << "; result " << result.text() << "; atajo del hilo de red " << urgent.text() << std::endl;
    }
    {
        ServerFixture f;
        f.handler.blockFor = 1500ms;
        EngineClient client;
        REQUIRE(client.connect(f.options()));
        for (int i = 0; i < 2; ++i)
        {
            (void)client.sendCommand(ParamSet{PluginId{kBusyNode}, ParamId{1}, 0.5f});
            std::this_thread::sleep_for(300ms);
            for (int k = 0; k < static_cast<int>(kMaxPendingCommandsPerClient); ++k)
                (void)client.sendCommand(ParamSet{PluginId{1}, ParamId{1001}, 0.5f});
            const auto p = sendServerPanic(f, client);
            std::cout << "[ws179] A3 cola llena (" << kMaxPendingCommandsPerClient
                      << " órdenes del mismo cliente) con main ocupado: result " << p.resultCode << " en "
                      << (p.resultMs ? std::to_string(*p.resultMs) : std::string("-")) << " ms; despacho "
                      << (p.dispatchMs ? std::to_string(*p.dispatchMs) + " ms" : std::string("nunca"))
                      << "; atajo del hilo de red "
                      << (p.urgentMs ? std::to_string(*p.urgentMs) + " ms" : std::string("no")) << std::endl;
            drainFor(client, 2000ms);
        }
    }
}

TEST_CASE("ws179 measure: panic latency to the audio output with the real engine (free, busy, full queue, MIDI)",
          "[.][ws179-measure]")
{
    ProbedEngine e(1500);
    EngineReport report;
    e.run([&] { runEngineScript(e.port, e.token, e.probe, *e.inbox, report); }, 180s);

    REQUIRE(report.connected);
    INFO(report.setupError);
    REQUIRE(report.setupOk);
    const auto codes = [](const std::vector<std::string>& list)
    {
        std::string text;
        for (const auto& code : list)
            text += (text.empty() ? "" : ",") + code;
        return text;
    };
    std::cout << "[ws179] NIVEL B: motor real, simulado en tiempo real 64 muestras a 48 kHz (1,33 ms por bloque), "
                 "TestPlugin a -60 dB, carga en frío de 1,5 s (preparación: "
              << static_cast<int>(report.loadMs) << " ms)" << std::endl;
    std::cout << "[ws179] B1 main libre, panic.set: audio " << report.freeAudio.text() << "; result "
              << report.freeResult.text() << "; notice panic.on " << report.freeNotice.text() << std::endl;
    std::cout << "[ws179] B5 main libre, pedal MIDI (Note On): audio " << report.midiFreeAudio.text()
              << "; notice panic.on " << report.midiFreeNotice.text() << std::endl;
    std::cout << "[ws179] B4 main ocupado (carga en frío), panic.set a los 300 ms: audio " << report.busyAudio.text()
              << "; result " << report.busyResult.text() << " [" << codes(report.busyCodes) << "]; notice panic.on "
              << report.busyNotice.text() << std::endl;
    std::cout << "[ws179] B6 main ocupado (carga en frío), pedal MIDI a los 300 ms: audio "
              << report.midiBusyAudio.text() << "; notice panic.on " << report.midiBusyNotice.text() << std::endl;
    std::cout << "[ws179] B3 main ocupado y cola llena del mismo cliente (300 param.set), panic.set: audio "
              << report.fullAudio.text() << " [" << codes(report.fullCodes) << "]; notice panic.on "
              << report.fullNotice.text() << std::endl;
}
