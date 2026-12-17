// WS-289: tests de motor que faltan para los cues por MIDI (huecos de WS-287). Motor real (EngineImpl) con el MIDI
// inyectado en la cola (`midiInbox`, sin puerto físico), audio simulado y sin ventanas ni plugins reales:
//   CA-1  un Program Change que llega durante una pérdida del dispositivo de audio se aplica una vez y el cue queda
//   activo; CA-2  una ráfaga de Program Change distintos deja activo el último cue, sin mezcla de estados intermedios;
//   CA-3  un mensaje no asignado, o asignado pero de otro canal MIDI, no cambia el cue activo ni ningún parámetro.
// Nombres de TEST_CASE sólo ASCII; etiqueta [ws289].

#include "../protocol/Ws025Support.h"
#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/control/ControlMap.h"
#include "backlinedsp/engine/Engine.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using json = nlohmann::json;
using namespace std::chrono_literals;

namespace
{
/// AudioEngine que delega en el simulado y, cuando el test lo pide, informa `DeviceLost`.
///  - `releaseRenderer = true`: además suelta el renderer (variante 1; el simulado libera y vuelve a preparar el grafo
///  en
///    cada pérdida, algo que la pérdida real NO hace).
///  - `releaseRenderer = false`: sólo cambia el estado publicado; quien lo use deja de pedir bloques durante la
///  pérdida,
///    como `handleDeviceLost` (JuceAudioEngine): para el stream y conserva el renderer y el grafo (variante 2, fiel).
/// @thread test (el listener lo avisa desde cualquier hilo, como un driver)
class LossyEngine final : public AudioEngine
{
public:
    LossyEngine(std::unique_ptr<AudioEngine> inner, bool releaseRenderer)
        : inner_(std::move(inner)), releaseRenderer_(releaseRenderer)
    {
    }

    void setLost(bool lost)
    {
        lost_ = lost;
        if (releaseRenderer_)
            inner_->setRenderer(lost ? nullptr : renderer_);
        if (listener_ != nullptr)
            listener_->audioEngineStatusChanged(status());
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
        renderer_ = renderer;
        inner_->setRenderer(lost_ && releaseRenderer_ ? nullptr : renderer);
    }
    AudioEngineStatus status() const override
    {
        auto status = inner_->status();
        if (lost_)
        {
            status.state = EngineState::DeviceLost;
            status.lastError = "ws289 el dispositivo se perdio";
        }
        return status;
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
        listener_ = listener;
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
    AudioEngineListener* listener_ = nullptr;
    AudioRenderer* renderer_ = nullptr;
    std::atomic<bool> lost_{false};
    bool releaseRenderer_;
};

/// Ganancias y mutes de cada cue: todos distintos, para que un estado mezclado se note.
struct CueValues
{
    float gain1;
    float gain2;
    bool mute2;
};
constexpr CueValues kCues[] = {
    {-1.0f, -11.0f, false}, {-2.0f, -12.0f, true}, {-3.0f, -13.0f, false}, {-4.0f, -14.0f, true}};

/// Dos canales (1 -> 1 y 2 -> 2), cuatro cues con Program Change 1..4 en el canal MIDI 1 y un CC 7 (canal 1) que
/// alterna el mute del canal 1. Audio simulado.
SessionModel cueSession()
{
    SessionModel session = routingSession();
    session.audio.sampleRate = 48000.0;
    session.audio.bufferSize = 64;
    session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
    session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
    session.plugins.clear();
    session.snapshots.clear();
    session.channels.resize(2);
    for (auto& channel : session.channels)
    {
        channel.sends.clear();
        channel.chain.clear();
    }
    session.channels[0].in = {1};
    session.channels[0].out = {1};
    session.channels[1].in = {2};
    session.channels[1].out = {2};
    session.nextId.pl = 1;
    session.nextId.ch = 3;

    for (int i = 0; i < 4; ++i)
    {
        Snapshot cue;
        cue.id = SnapshotId{static_cast<std::uint32_t>(i + 1)};
        cue.name = "Cue " + std::to_string(i + 1);
        cue.trigger = MidiProgramChange{1, i + 1}; // PC 1..4 en el canal MIDI 1
        SnapshotChannel one;
        one.channel = ChannelId{1};
        one.gainDb = kCues[i].gain1;
        SnapshotChannel two;
        two.channel = ChannelId{2};
        two.gainDb = kCues[i].gain2;
        two.mute = kCues[i].mute2;
        cue.channels = {one, two};
        session.snapshots.push_back(cue);
    }
    session.nextId.sn = 5;
    session.activeSnapshot = SnapshotId{1};

    ControlAction mute;
    mute.kind = ControlActionKind::SetMute;
    mute.channel = ChannelId{1};
    session.control.midiDevice.clear();
    session.control.bindings = {{1, *parseMidiSource("cc:1:7"), mute, "Mute canal 1"}};
    session.control.nextBindingId = 2;
    session.control.osc.enabled = false;
    return session;
}

/// Motor real con el simulado envuelto por LossyEngine y el MIDI inyectable.
struct CueRig
{
    /// `faithful = false`: simulado en tiempo real y la pérdida suelta el renderer (variante 1).
    /// `faithful = true`: simulado manual; un hilo del test hace de audio (pide bloques) y durante la pérdida deja de
    /// pedirlos sin soltar el renderer (variante 2, como `handleDeviceLost`).
    explicit CueRig(bool faithful = false)
        : faithful_(faithful),
          engine(std::make_unique<TestEngine>(
              cueSession(),
              [this](EngineOptions& options)
              {
                  options.audio = EngineAudioMode::Device;
                  options.audioEngineFactory = [this]
                  {
                      audio_detail::SimulatedAudioOptions simulated;
                      simulated.realtime = !faithful_;
                      auto simulator = std::make_unique<audio_detail::SimulatedAudioEngine>(simulated);
                      sim = simulator.get();
                      auto lossyEngine = std::make_unique<LossyEngine>(std::move(simulator), !faithful_);
                      lossy = lossyEngine.get();
                      return std::unique_ptr<AudioEngine>(std::move(lossyEngine));
                  };
                  options.pluginFormats = [] { return std::vector<std::unique_ptr<PluginFormat>>{}; };
              }))
    {
        if (faithful_)
            audioThread = std::thread(
                [this]
                {
                    // `parked` es el acuse del hilo: sólo vale true cuando ha visto la pausa FUERA de renderBlocks(),
                    // así que ya no entrega ni entregará bloques hasta que se reanude.
                    while (!stopAudio)
                    {
                        if (paused)
                        {
                            parked = true;
                        }
                        else
                        {
                            parked = false;
                            blocks += sim->renderBlocks(1);
                        }
                        std::this_thread::sleep_for(1ms);
                    }
                });
    }

    ~CueRig()
    {
        // El join no puede quedarse colgado: el hilo comprueba `stopAudio` en cada vuelta y renderBlocks() del simulado
        // vuelve siempre (entrega un bloque como mucho y, si open()/close()/setRenderer() tienen el candado, no espera:
        // usa try_lock, SimulatedAudioEngine.h). Sin `detach`.
        stopAudio = true;
        if (audioThread.joinable())
            audioThread.join();
    }

    CueRig(const CueRig&) = delete;
    CueRig& operator=(const CueRig&) = delete;

    /// Pierde el dispositivo: en la variante fiel deja de pedir bloques antes de avisar.
    void lose()
    {
        if (faithful_)
        {
            paused = true;
            // Espera el acuse del hilo de audio (con límite): al volver `parked` ya no hay bloque en curso ni vendrá
            // otro.
            REQUIRE(waitFlag(parked, true));
        }
        lossy->setLost(true);
    }

    /// Vuelve el dispositivo: avisa y, en la variante fiel, reanuda los bloques.
    void restore()
    {
        lossy->setLost(false);
        paused = false;
        if (faithful_)
            REQUIRE(waitFlag(parked, false)); // el hilo ha vuelto a entregar bloques
    }

    /// Espera con límite a que `flag` valga `value`.
    static bool waitFlag(const std::atomic<bool>& flag, bool value, std::chrono::milliseconds limit = 5s)
    {
        const auto deadline = std::chrono::steady_clock::now() + limit;
        while (flag.load() != value && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(1ms);
        return flag.load() == value;
    }

    /// Recibe mensajes durante `duration` y guarda los avisos y los deltas de origen MIDI.
    void drain(std::chrono::milliseconds duration)
    {
        const auto deadline = std::chrono::steady_clock::now() + duration;
        while (std::chrono::steady_clock::now() < deadline)
            collect(engine->client.receive(25ms));
    }

    /// Recibe hasta que `done()` sea verdadero o pasen `timeout`.
    bool drainUntil(const std::function<bool()>& done, std::chrono::milliseconds timeout = 8s)
    {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < deadline)
        {
            if (done())
                return true;
            collect(engine->client.receive(25ms));
        }
        return done();
    }

    [[nodiscard]] std::size_t noticeCount(const std::string& code) const
    {
        return static_cast<std::size_t>(
            std::count_if(notices.begin(), notices.end(), [&](const std::string& c) { return c == code; }));
    }

    /// Deltas MIDI con algún cambio que no sea el indicador de actividad `/control/...` (último mensaje recibido).
    [[nodiscard]] std::size_t effectiveDeltas() const
    {
        return static_cast<std::size_t>(
            std::count_if(midiDeltas.begin(), midiDeltas.end(),
                          [](const Delta& delta)
                          {
                              return std::any_of(delta.ops.begin(), delta.ops.end(),
                                                 [](const DeltaOp& op) { return op.path.rfind("/control/", 0) != 0; });
                          }));
    }

    /// Deltas MIDI que cambian `/activeSnapshot`, en orden.
    [[nodiscard]] std::vector<std::string> activeChanges() const
    {
        std::vector<std::string> out;
        for (const auto& delta : midiDeltas)
            for (const auto& op : delta.ops)
                if (op.path == "/activeSnapshot")
                    out.push_back(json::parse(op.value).get<std::string>());
        return out;
    }

    void inject(MidiKind kind, int channel, int data1, int data2)
    {
        REQUIRE(engine->inbox->push({kind, static_cast<std::uint8_t>(channel), static_cast<std::uint8_t>(data1),
                                     static_cast<std::uint8_t>(data2)}));
    }

    /// Estado de los canales publicado por el motor: {gain1, gain2, mute1, mute2}.
    struct Channels
    {
        float gain1 = 0.0f;
        float gain2 = 0.0f;
        bool mute1 = false;
        bool mute2 = false;
        std::string active;
        bool operator==(const Channels&) const = default;
    };
    Channels channels()
    {
        // state.get con los mensajes que lleguen mientras tanto (deltas y avisos) guardados, para no perder ninguno.
        std::vector<ServerMessage> seen;
        engine->call(StateGet{}, &seen);
        json state;
        for (const auto& message : seen)
        {
            if (const auto* full = std::get_if<StateFull>(&message))
                state = json::parse(full->state);
            else
                collect(message);
        }
        REQUIRE_FALSE(state.is_null());
        Channels c;
        c.gain1 = state.at("channels").at("ch1").at("gainDb").get<float>();
        c.gain2 = state.at("channels").at("ch2").at("gainDb").get<float>();
        c.mute1 = state.at("channels").at("ch1").at("mute").get<bool>();
        c.mute2 = state.at("channels").at("ch2").at("mute").get<bool>();
        c.active =
            state.at("activeSnapshot").is_string() ? state.at("activeSnapshot").get<std::string>() : std::string{};
        return c;
    }

    [[nodiscard]] static Channels expected(int cue)
    {
        const auto& v = kCues[cue - 1];
        return {v.gain1, v.gain2, false, v.mute2, "sn" + std::to_string(cue)};
    }

    bool faithful_;
    audio_detail::ScopedJuceRuntime juce; // el último en destruirse (tras el motor)
    LossyEngine* lossy = nullptr;
    audio_detail::SimulatedAudioEngine* sim = nullptr;
    std::unique_ptr<TestEngine> engine;
    std::atomic<bool> paused{false};
    std::atomic<bool> stopAudio{false};
    std::atomic<bool> parked{false};      ///< acuse del hilo de audio: ve la pausa fuera de renderBlocks()
    std::atomic<std::uint64_t> blocks{0}; ///< bloques entregados al renderer (variante fiel)
    std::thread audioThread;
    std::vector<std::string> notices;
    std::vector<Delta> midiDeltas;

private:
    void collect(const std::optional<ServerMessage>& message)
    {
        if (!message)
            return;
        if (const auto* notice = std::get_if<Notice>(&*message))
            notices.push_back(notice->code);
        else if (const auto* delta = std::get_if<Delta>(&*message);
                 delta && delta->cause && delta->cause->source == "midi")
            midiDeltas.push_back(*delta);
    }
};

/// El escenario de CA-1 con la pérdida de `rig`. En la variante fiel comprueba también que durante la pérdida no se
/// entregó ningún bloque y que al volver se reanudan.
void lossScenario(CueRig& rig)
{
    REQUIRE(rig.lossy != nullptr);
    REQUIRE(rig.channels().active == "sn1");
    if (rig.faithful_)
        REQUIRE(
            rig.drainUntil([&] { return rig.blocks.load() > 20; })); // el audio de prueba funciona antes de perderse

    // La pérdida: el estado pasa a DeviceLost y el listener avisa.
    rig.lose();
    REQUIRE(rig.drainUntil([&] { return rig.noticeCount("audio.deviceLost") > 0; }));
    const auto blocksAtLoss = rig.blocks.load();

    // PC 3 durante la pérdida: el cue 3 queda activo y su estado publicado es el suyo, sin esperar a que vuelva el
    // audio.
    rig.inject(MidiKind::ProgramChange, 1, 3, 0);
    REQUIRE(rig.drainUntil([&] { return !rig.activeChanges().empty(); }));
    CHECK(rig.activeChanges() == std::vector<std::string>{"sn3"});
    CHECK(rig.channels() == CueRig::expected(3));

    // Siguen en pérdida un rato: ningún efecto doble.
    rig.drain(300ms);
    CHECK(rig.channels() == CueRig::expected(3));
    if (rig.faithful_)
        CHECK(rig.blocks.load() == blocksAtLoss); // sin bloques durante toda la pérdida (el renderer sigue puesto)

    // Vuelve el dispositivo: el cue activo y el estado aplicado siguen siendo los del PC y no se aplica una segunda
    // vez.
    rig.restore();
    REQUIRE(rig.drainUntil([&] { return rig.noticeCount("audio.deviceRestored") > 0; }));
    rig.drain(600ms);
    if (rig.faithful_)
        CHECK(rig.blocks.load() > blocksAtLoss); // el audio se reanudó con el mismo renderer
    CHECK(rig.noticeCount("audio.deviceLost") == 1);
    CHECK(rig.noticeCount("audio.deviceRestored") == 1);
    CHECK(rig.activeChanges() == std::vector<std::string>{"sn3"}); // un solo recall por MIDI en todo el test
    CHECK(rig.midiDeltas.size() == 1);
    CHECK(rig.channels() == CueRig::expected(3));

    // Y el motor sigue atendiendo MIDI con normalidad tras la pérdida.
    rig.inject(MidiKind::ProgramChange, 1, 1, 0);
    REQUIRE(rig.drainUntil([&] { return rig.activeChanges().size() == 2; }));
    CHECK(rig.activeChanges().back() == "sn1");
    CHECK(rig.channels() == CueRig::expected(1));
}
} // namespace

TEST_CASE("ws289 a Program Change during a device loss recalls its cue once and stays after the device returns",
          "[ws289][midi][engine][audio]")
{
    CueRig rig; // variante 1: la pérdida suelta el renderer
    lossScenario(rig);
}

TEST_CASE("ws289 a Program Change during a loss that keeps the renderer and stops the blocks recalls its cue once",
          "[ws289][midi][engine][audio]")
{
    CueRig rig(true); // variante 2, como handleDeviceLost: sin bloques, renderer y grafo conservados
    lossScenario(rig);
}

TEST_CASE("ws289 a burst of different Program Changes leaves the last cue and its exact state", "[ws289][midi][engine]")
{
    CueRig rig;
    REQUIRE(rig.channels().active == "sn1");

    // Tanda 1: tres PC distintos seguidos, sin pausa (el mismo bloque de la cola y el siguiente).
    rig.inject(MidiKind::ProgramChange, 1, 2, 0);
    rig.inject(MidiKind::ProgramChange, 1, 3, 0);
    rig.inject(MidiKind::ProgramChange, 1, 4, 0);
    REQUIRE(rig.drainUntil([&] { return !rig.activeChanges().empty() && rig.activeChanges().back() == "sn4"; }));
    rig.drain(300ms);
    CHECK(rig.activeChanges().back() == "sn4");
    CHECK(rig.channels() == CueRig::expected(4));

    // Tanda 2: cuatro PC en bloques consecutivos (unos milisegundos entre ellos), con uno repetido y el último
    // distinto.
    const std::size_t before = rig.activeChanges().size();
    for (const int program : {2, 3, 2, 1})
    {
        rig.inject(MidiKind::ProgramChange, 1, program, 0);
        std::this_thread::sleep_for(3ms);
    }
    REQUIRE(rig.drainUntil([&] { return rig.activeChanges().size() > before && rig.activeChanges().back() == "sn1"; }));
    rig.drain(300ms);
    CHECK(rig.activeChanges().back() == "sn1");
    CHECK(rig.channels() == CueRig::expected(1));

    // Ningún delta mezcla estados: cada uno que cambia el cue activo trae las ganancias de ESE cue y de ningún otro.
    int checkedDeltas = 0;
    int checkedOps = 0;
    for (const auto& delta : rig.midiDeltas)
    {
        std::string active;
        for (const auto& op : delta.ops)
            if (op.path == "/activeSnapshot")
                active = json::parse(op.value).get<std::string>();
        if (active.empty())
            continue;
        const auto want = CueRig::expected(std::stoi(active.substr(2)));
        int opsHere = 0;
        for (const auto& op : delta.ops)
        {
            INFO("delta con cue " << active << ", op " << op.path << " = " << op.value);
            if (op.path == "/channels/ch1/gainDb")
            {
                CHECK(json::parse(op.value).get<float>() == want.gain1);
                ++opsHere;
            }
            if (op.path == "/channels/ch2/gainDb")
            {
                CHECK(json::parse(op.value).get<float>() == want.gain2);
                ++opsHere;
            }
            if (op.path == "/channels/ch2/mute")
            {
                CHECK(json::parse(op.value).get<bool>() == want.mute2);
                ++opsHere;
            }
        }
        if (opsHere > 0)
            ++checkedDeltas;
        checkedOps += opsHere;
    }
    // La comprobación no puede pasar en vacío: al menos un delta con ganancias por tanda (dos) y cuatro ops
    // comprobadas.
    CHECK(checkedDeltas >= 2);
    CHECK(checkedOps >= 4);
}

TEST_CASE("ws289 unassigned messages and messages on another MIDI channel change nothing in the engine",
          "[ws289][midi][engine]")
{
    CueRig rig;
    const auto start = rig.channels(); // estado de partida (sn1 activo, sin recall previo)
    REQUIRE(start.active == "sn1");
    REQUIRE_FALSE(start.mute1);

    // PC sin asignar (programa 99), PC asignado pero de otro canal MIDI (el programa 2 existe en el canal 1; aquí llega
    // por el 2 y por el 16), CC sin asignar (CC 8), CC asignado (CC 7) pero de otro canal (el binding es del canal 1) y
    // una nota sin binding.
    rig.inject(MidiKind::ProgramChange, 1, 99, 0);
    rig.inject(MidiKind::ProgramChange, 2, 2, 0);
    rig.inject(MidiKind::ProgramChange, 16, 3, 0);
    rig.inject(MidiKind::ControlChange, 1, 8, 127);
    rig.inject(MidiKind::ControlChange, 5, 7, 127);
    rig.inject(MidiKind::Note, 1, 60, 100);
    rig.drain(500ms); // el motor vacía la cola cada vuelta (1 ms): de sobra para que se hayan procesado todos

    CHECK(rig.effectiveDeltas() == 0); // ninguno cambió nada publicado (sólo el indicador de último mensaje)
    CHECK(rig.channels() == start);    // ni cue activo, ni ganancias, ni mutes

    // Control positivo: el motor sigue atendiendo la cola. Un PC válido cambia el cue y un CC asignado en su canal
    // actúa.
    rig.inject(MidiKind::ProgramChange, 1, 2, 0);
    REQUIRE(rig.drainUntil([&] { return rig.activeChanges().size() == 1; }));
    CHECK(rig.activeChanges() == std::vector<std::string>{"sn2"});
    CHECK(rig.channels() == CueRig::expected(2));

    rig.inject(MidiKind::ControlChange, 1, 7, 127);
    REQUIRE(rig.drainUntil([&] { return rig.effectiveDeltas() == 2; }));
    CHECK(rig.channels().mute1);
}
