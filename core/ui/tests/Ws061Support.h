#pragma once

// WS-061: banco de pruebas de Ajustes sobre el motor real con audio simulado, en el propio proceso, con el MIDI
// inyectado por la cola del motor (`EngineOptions::midiInbox`) y una lista fija de dispositivos (`midiDeviceLister`).
// Nunca se abre un dispositivo MIDI real: la lista es de mentira y los mensajes entran por `inbox->push()`. Mismo
// patrón que SimRig (Ws060aSupport.h): el hilo del test hace de main del motor y de hilo de mensajes de JUCE. Sin
// hardware, sin ventanas y sin entrada simulada del SO.

#include "Ws060aSupport.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"

namespace backlinedsp::ws061
{
inline std::vector<MidiDeviceInfo> fakeMidiDevices()
{
    return {{"dev-1", "Controlador de prueba"}, {"dev-2", "Pedalera de prueba"}};
}

struct MidiRig
{
    MidiRig()
    {
        auto session = ws060a::simulatedSession();
        const auto file = dataDir.path / "ws061.wstage";
        REQUIRE(saveSessionFile(file, session, false).ok);
        inbox = std::make_shared<MidiInbox>(256);

        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = file;
        options.firstPort = ws060a::nextPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.recoverAutosave = false;
        options.autosave = false;
        options.limits = EditionLimits{};
        options.remoteUiDirectory = std::filesystem::path{};
        options.midiInbox = inbox;
        options.midiDeviceLister = [] { return fakeMidiDevices(); };
        options.audio = EngineAudioMode::Device;
        options.audioEngineFactory = []() -> std::unique_ptr<AudioEngine>
        { return std::make_unique<audio_detail::SimulatedAudioEngine>(); };
        engine = createEngine(options);
        started = engine->start();
        REQUIRE(started.ok);
        discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());

        source.setOutcomeListener([this](const ui::CommandOutcome& outcome) { outcomes.push_back(outcome); });
        source.connect("127.0.0.1", started.port, discovery->token);
        REQUIRE(
            waitFor([&] { return source.hasState() && source.state().connection == ui::ConnectionStatus::Connected; }));
    }

    ~MidiRig()
    {
        source.disconnect();
        engine->stop();
        engine.reset();
    }

    MidiRig(const MidiRig&) = delete;
    MidiRig& operator=(const MidiRig&) = delete;

    void pumpOnce()
    {
        engine->pump();
        juce.runFor(1);
        clock += 0.01;
        source.update(clock);
    }

    template <typename Pred> bool waitFor(Pred done, std::chrono::milliseconds timeout = std::chrono::seconds(8))
    {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < deadline)
        {
            pumpOnce();
            if (done())
                return true;
        }
        return false;
    }

    /// Deja pasar un rato de bombeo (para comprobar que algo NO ocurre).
    void settle(std::chrono::milliseconds time = std::chrono::milliseconds(300))
    {
        waitFor([] { return false; }, time);
    }

    /// Un Program Change entrando por la cola del motor, como si lo mandara un controlador.
    void sendProgramChange(int program, int channel = 1)
    {
        REQUIRE(inbox->push(
            {MidiKind::ProgramChange, static_cast<std::uint8_t>(channel), static_cast<std::uint8_t>(program), 0}));
    }

    const ui::CommandOutcome* outcomeOf(const std::string& type) const
    {
        for (auto it = outcomes.rbegin(); it != outcomes.rend(); ++it)
            if (it->type == type)
                return &*it;
        return nullptr;
    }

    [[nodiscard]] std::optional<SnapshotId> activeSnapshot() const
    {
        const auto& st = source.state();
        if (st.activeSnapshotIndex < 0 || static_cast<std::size_t>(st.activeSnapshotIndex) >= st.snapshots.size())
            return std::nullopt;
        return st.snapshots[static_cast<std::size_t>(st.activeSnapshotIndex)].id;
    }

    /// Crea un segundo snapshot y espera a verlo. Devuelve su id.
    SnapshotId addSnapshot(const std::string& name)
    {
        const auto before = source.state().snapshots.size();
        REQUIRE(source.saveSnapshot(name) == ui::CommandResult::Ok);
        REQUIRE(waitFor([&] { return source.state().snapshots.size() == before + 1; }));
        return source.state().snapshots.back().id;
    }

    [[nodiscard]] std::vector<ui::SnapshotBindingRow> rows() const
    {
        return ui::snapshotBindingRows(source.state());
    }

    audio_detail::ScopedJuceRuntime juce; ///< primero: el último en destruirse
    testing::DataDirGuard dataDir;
    std::shared_ptr<MidiInbox> inbox;
    std::unique_ptr<Engine> engine;
    EngineStartResult started;
    std::optional<EngineDiscoveryInfo> discovery;
    ui::ProtocolRackSource source;
    double clock = 0.0;
    std::vector<ui::CommandOutcome> outcomes;
};
} // namespace backlinedsp::ws061
