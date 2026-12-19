#include "backlinedsp/ui/rack/MockEngine.h"

#include "backlinedsp/edition/LimitChecks.h"
#include "backlinedsp/i18n/I18n.h"         // WS-328: datos de ejemplo en el idioma de captura
#include "backlinedsp/protocol/Commands.h" // WS-269: isExtensionCommandType
#include "backlinedsp/session/PluginPlacement.h"
#include "backlinedsp/session/RecentSessions.h" // WS-249 (a): toIsoUtc
#include "backlinedsp/session/RfxChain.h"
#include "backlinedsp/session/SessionIo.h"
#include "backlinedsp/session/StripBridge.h"
#include "backlinedsp/ui/ThemeTokens.h"
#include "backlinedsp/ui/rack/ChannelsLogic.h" // WS-196: newChannelPatch
#include "backlinedsp/ui/rack/MappingLogic.h"
#include "backlinedsp/ui/rack/PanicLogic.h"
#include "backlinedsp/ui/rack/PluginScreenState.h"
#include "backlinedsp/ui/rack/RackLogic.h"
#include "backlinedsp/ui/rack/SnapshotLogic.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <utility>

#include <nlohmann/json.hpp> // WS-269

namespace backlinedsp::ui
{
namespace
{
/// WS-328: nombres de ejemplo del dispositivo simulado en el idioma de captura. Sólo en inglés cambian; en el resto de
/// idiomas (también el pseudo-idioma `qps-ploc`) se conservan los de siempre. Imitan lo que el driver informaría, no
/// son texto de la interfaz.
bool englishSamples()
{
    return backlinedsp::i18n::language() == "en";
}
std::string samplePort(const char* es, const char* en, int n)
{
    return std::string(englishSamples() ? en : es) + " " + std::to_string(n);
}

PluginModel makePlugin(SessionModel& s, const char* label, PluginFormatId format, const char* vendor)
{
    PluginModel p;
    p.id = PluginId{s.nextId.pl++};
    p.label = label;
    p.ref.format = format;
    p.ref.name = label;
    p.ref.vendor = vendor;
    p.ref.uid = std::string("demo.") + label;
    return p;
}

void addToChain(SessionModel& s, ChannelModel& ch, const char* label, PluginFormatId format = PluginFormatId::Vst3,
                const char* vendor = "Demo")
{
    auto p = makePlugin(s, label, format, vendor);
    ch.chain.push_back(p.id);
    s.plugins.push_back(std::move(p));
}

ChannelModel& ensureChannel(SessionModel& s, std::size_t index, const char* name, const char* colour)
{
    while (s.channels.size() <= index)
    {
        ChannelModel c;
        c.id = ChannelId{s.nextId.ch++};
        c.name = name;
        c.color = colour;
        const int n = static_cast<int>(s.channels.size()) + 1;
        c.in = {n};
        c.out = {n};
        s.channels.push_back(std::move(c));
    }
    return s.channels[index];
}

Snapshot makeSnapshot(SessionModel& s, const char* name, float gainOffsetDb, bool bypassSecond, int program)
{
    Snapshot sn;
    sn.id = SnapshotId{s.nextId.sn++};
    sn.name = name;
    sn.trigger = MidiProgramChange{1, program};
    for (const auto& ch : s.channels)
        sn.channels.push_back({ch.id, ch.gainDb + gainOffsetDb, ch.mute});
    bool second = false;
    for (const auto& p : s.plugins)
    {
        sn.plugins.push_back({p.id, second && bypassSecond, {}});
        second = !second;
    }
    return sn;
}
} // namespace

void MockEngine::applyScenario(SessionModel& s, MockScenario scenario)
{
    if (scenario == MockScenario::FixtureOnly)
        return;

    if (scenario == MockScenario::Six)
    {
        // WS-187: la demo con un 6.º canal (en la Free sin tope los seis están activos).
        applyScenario(s, MockScenario::Demo);
        auto& extra = ensureChannel(s, 5, "Efectos", "#60C0A0");
        addToChain(s, extra, "Chorus");
        addToChain(s, extra, "Limitador", PluginFormatId::Clap);
        return;
    }

    // Colores de canal: datos de sesión (no tokens de tema), los mismos del fixture.
    ensureChannel(s, 4, "Ambiente", "#E06080");

    if (scenario == MockScenario::Demo)
    {
        addToChain(s, s.channels[1], "Gate");
        addToChain(s, s.channels[1], "Comp");
        addToChain(s, s.channels[2], "Comp bajo");
        addToChain(s, s.channels[2], "EQ bajo");
        addToChain(s, s.channels[3], "Reverb", PluginFormatId::Clap);
        addToChain(s, s.channels[4], "Delay", PluginFormatId::Clap);
        s.snapshots.push_back(makeSnapshot(s, "Canci\xC3\xB3n 2 - rock", -1.5f, false, 1));
        s.snapshots.push_back(makeSnapshot(s, "Canci\xC3\xB3n 3 - cierre", 1.0f, true, 2));
    }
    else if (scenario == MockScenario::Big)
    {
        // WS-187: 16 canales y 40 plugins en total, repartidos por igual (la Free ya no tiene tope).
        static constexpr const char* names[] = {"Tuner", "Gate", "Comp", "EQ", "Reverb"};
        while (s.channels.size() < 16)
        {
            const auto n = s.channels.size() + 1;
            const std::string name =
                std::string(englishSamples() ? "Channel " : "Canal ") + std::to_string(n); // WS-347
            ensureChannel(s, s.channels.size(), name.c_str(), "#6088E0");
        }
        std::size_t i = 0;
        while (s.plugins.size() < 40)
        {
            addToChain(s, s.channels[i % s.channels.size()], names[s.plugins.size() % 5]);
            ++i;
        }
    }
    else // Stress: 5 slots en cada canal
    {
        static constexpr const char* names[] = {"Tuner", "Gate", "Comp", "EQ", "Reverb"};
        for (auto& ch : s.channels)
            while (ch.chain.size() < 5)
                addToChain(s, ch, names[ch.chain.size() % 5]);
    }
}

MockEngine::MockEngine(SessionModel session, EditionLimits limits) : session_(std::move(session)), limits_(limits)
{
    // Colores por defecto de los snapshots que ya trae la sesión: la paleta en orden.
    for (std::size_t i = 0; i < session_.snapshots.size(); ++i)
        snapshotColours_[session_.snapshots[i].id.value] = kSnapshotColours[i % std::size(kSnapshotColours)];
    io_.engine = EngineState::Running;
    io_.backend = englishSamples() ? "Simulated" : "Simulado";
    io_.deviceName = englishSamples() ? "Simulated device" : "Dispositivo simulado";
    io_.inputDevice = io_.outputDevice = io_.deviceName;
    for (int i = 1; i <= 8; ++i)
    {
        io_.inputNames.push_back(samplePort("Entrada", "Input", i));
        io_.outputNames.push_back(samplePort("Salida", "Output", i));
    }
    io_.sampleRates = {44100.0, 48000.0, 96000.0};
    io_.bufferSizes = {32, 64, 128, 256, 512};
    io_.reportedLatencyMs = 2.0f;
    control_.known = true;
    state_ = buildRackState(session_, limits_, soloed_, showMode_);
    state_.io = io_;
    state_.control = control_;
    fillListen(state_);
    for (auto& sv : state_.snapshots)
        sv.colourArgb = snapshotColours_[sv.id.value];
    for (const auto& ch : session_.channels)
        meters_[ch.id.value] = {};
}

bool MockEngine::loadFile(const std::filesystem::path& file, MockScenario scenario, EditionLimits limits,
                          std::unique_ptr<MockEngine>& out, std::string& error)
{
    auto result = loadSessionFile(file);
    if (!result.session)
    {
        error = "No se pudo cargar " + file.string();
        for (const auto& issue : result.issues)
            if (issue.severity == IssueSeverity::Error)
                error += ": " + issue.message;
        return false;
    }
    applyScenario(*result.session, scenario);
    out = std::make_unique<MockEngine>(std::move(*result.session), limits);
    return true;
}

ChannelMeters MockEngine::meters(ChannelId channel) const
{
    const auto it = meters_.find(channel.value);
    return it == meters_.end() ? ChannelMeters{} : it->second;
}

std::optional<MeterLevels> MockEngine::pluginMeter(PluginId plugin) const
{
    // Simulado: el nivel del canal que lo contiene, 3 dB menos por cada plugin anterior en la cadena. Un plugin sin
    // binario no suena y no tiene medidor.
    for (const auto& ch : state_.channels)
        for (std::size_t i = 0; i < ch.slots.size(); ++i)
            if (ch.slots[i].id == plugin)
            {
                if (ch.slots[i].missing)
                    return std::nullopt;
                const auto it = meters_.find(ch.id.value);
                if (it == meters_.end())
                    return MeterLevels{};
                const float drop = 3.0f * static_cast<float>(i);
                return MeterLevels{clampDb(it->second.out.peakDb - drop), clampDb(it->second.out.rmsDb - drop)};
            }
    return std::nullopt;
}

std::optional<MeterLevels> MockEngine::listenMeter() const
{
    // Simulado: con la escucha designada, el nivel más alto entre los canales en solo más el nivel de la escucha (en
    // silencio sin solos o sin escucha disponible). Sin escucha designada no hay medidor, como en el motor.
    if (!listenPublished_ || listen_.outputs.empty())
        return std::nullopt;
    MeterLevels level;
    if (state_.listen.available)
        for (const auto& id : soloed_)
        {
            const auto it = meters_.find(id.value);
            if (it == meters_.end())
                continue;
            level.peakDb = std::max(level.peakDb, clampDb(it->second.out.peakDb + listen_.levelDb));
            level.rmsDb = std::max(level.rmsDb, clampDb(it->second.out.rmsDb + listen_.levelDb));
        }
    return level;
}

std::vector<MeterLevels> MockEngine::outputMeters() const
{
    return outMeters_;
}

void MockEngine::update(double seconds)
{
    // WS-269: las respuestas de las órdenes de módulo salen una vez, aquí (como en ProtocolRackSource). Un callback
    // puede mandar otra orden: se trabaja sobre una copia y lo nuevo sale en el siguiente update().
    if (!pendingReplies_.empty())
    {
        auto ready = std::move(pendingReplies_);
        pendingReplies_.clear();
        for (auto& [reply, callback] : ready)
            if (callback)
                callback(reply);
    }
    const float dt = static_cast<float>(std::clamp(seconds - lastSeconds_, 0.0, 0.25));
    lastSeconds_ = seconds;
    const float t = static_cast<float>(seconds);
    // WS-252 (c): con la escucha disponible el solo suena por los auriculares y la PA no cambia: nadie se calla.
    const bool anySolo = !soloed_.empty() && !(listenPublished_ && state_.listen.available);

    for (std::size_t i = 0; i < state_.channels.size(); ++i)
    {
        const auto& ch = state_.channels[i];
        ChannelMeters m{};
        if (ch.active)
        {
            const float fi = static_cast<float>(i);
            const float env = 0.5f + 0.5f * std::sin(t * (0.9f + 0.11f * fi) + fi * 1.3f);
            const float flutter = 0.5f + 0.5f * std::sin(t * 7.3f + fi * 2.1f);
            const float rmsIn = -44.0f + 36.0f * env + 3.0f * flutter;
            float& hold = peakHold_[ch.id.value];
            hold = std::max(rmsIn + 4.0f + 3.0f * flutter, hold - 20.0f * dt);
            m.in = {hold, rmsIn};
            // WS-211 (c): con los medidores de etapa pedidos, la entrada se mide tras su ganancia; sin ellos `in`
            // son las entradas físicas, como antes. WS-215: sin ganancia de salida de la cadena.
            const float afterIn = ch.stageGainsKnown ? ch.inputGainDb : 0.0f;
            if (stageMetersWanted_ && ch.stageGainsKnown)
            {
                m.in = {clampDb(hold + afterIn), clampDb(rmsIn + afterIn)};
                m.inAfterGain = true;
            }
            const bool silenced = ch.mute || (anySolo && !ch.solo);
            if (!silenced)
                m.out = {clampDb(hold + afterIn + ch.gainDb), clampDb(rmsIn + afterIn + ch.gainDb)};
        }
        meters_[ch.id.value] = m;
    }
    // WS-075: cada salida física lleva el mayor nivel de los canales que van a ella (la suma real la hace el motor).
    outMeters_.assign(2, MeterLevels{});
    for (const auto& ch : state_.channels)
    {
        if (!ch.active)
            continue;
        const auto it = meters_.find(ch.id.value);
        if (it == meters_.end())
            continue;
        const std::vector<int> targets = ch.out.empty() ? std::vector<int>{1, 2} : ch.out;
        for (const int physical : targets)
        {
            if (physical < 1)
                continue;
            if (outMeters_.size() < static_cast<std::size_t>(physical))
                outMeters_.resize(static_cast<std::size_t>(physical));
            auto& level = outMeters_[static_cast<std::size_t>(physical) - 1];
            level.peakDb = std::max(level.peakDb, it->second.out.peakDb);
            level.rmsDb = std::max(level.rmsDb, it->second.out.rmsDb);
        }
    }
    if (io_.loopback.phase == LoopbackPhase::Measuring)
    {
        io_.loopback.phase = LoopbackPhase::Done;
        io_.loopback.latencyMs = 5.3f;
        io_.loopback.latencySamples = static_cast<int>(std::lround(5.3 * state_.sampleRate / 1000.0));
        // WS-054 (b): desglose de ejemplo (el driver declara 4,0 ms; el host añade el resto).
        io_.loopback.detailed = true;
        io_.loopback.reportedMs = 4.0f;
        io_.loopback.hostAddedSamples =
            io_.loopback.latencySamples - static_cast<int>(std::lround(4.0 * state_.sampleRate / 1000.0));
        io_.loopback.confidenceDb = 38.0f;
        io_.loopback.output = 1;
        io_.loopback.input = 1;
        state_.io = io_;
        RackChange change;
        change.io = true;
        notify(change);
    }
    // WS-050 (b): reloj del motor simulado = reloj local; sin notificar (sólo cuenta el tiempo del botón).
    state_.panic.clockMs = static_cast<std::uint64_t>(steadyNowMs());
    state_.panic.clockLocalMs = steadyNowMs();
    panic_.clockMs = state_.panic.clockMs;
    panic_.clockLocalMs = state_.panic.clockLocalMs;
    if (learnPanic_ && ++learnTicks_ >= 2)
    {
        // WS-050 (b): el MIDI learn "recibe" una nota (momentánea); sustituye al binding de pánico anterior.
        learnPanic_ = false;
        learnTicks_ = 0;
        control_.learnArmed = false;
        std::erase_if(control_.bindings, [](const Binding& b) { return b.action.kind == ControlActionKind::Panic; });
        Binding binding;
        binding.id = nextBindingId_++;
        binding.source = MidiSource{MidiSourceKind::Note, 10, 36, std::nullopt};
        binding.action.kind = ControlActionKind::Panic;
        binding.label = englishSamples() ? "Panic" : "P\xC3\xA1nico"; // WS-347: como `learnPanic` de la fuente real
        control_.bindings.push_back(std::move(binding));
        refresh(true);
    }
    if (learnTarget_ && ++learnTicks_ >= 2)
    {
        // WS-061: el MIDI learn "recibe" un Program Change. Sustituye bindings y trigger del snapshot.
        const auto target = *learnTarget_;
        learnTarget_.reset();
        learnTicks_ = 0;
        control_.learnArmed = false;
        std::erase_if(control_.bindings, [&](const Binding& b)
                      { return b.action.kind == ControlActionKind::RecallSnapshot && b.action.snapshot == target; });
        if (auto* sn = findSnapshot(target))
        {
            sn->trigger.reset();
            int program = 0;
            const auto taken = [&](int p)
            {
                for (const auto& b : control_.bindings)
                    if (b.source.kind == MidiSourceKind::ProgramChange && b.source.number == p)
                        return true;
                for (const auto& other : session_.snapshots)
                    if (other.trigger && other.trigger->program == p)
                        return true;
                return false;
            };
            while (taken(program))
                ++program;
            Binding binding;
            binding.id = nextBindingId_++;
            binding.source = MidiSource{MidiSourceKind::ProgramChange, 1, program, std::nullopt};
            binding.action.kind = ControlActionKind::RecallSnapshot;
            binding.action.snapshot = target;
            binding.label = sn->name;
            control_.bindings.push_back(std::move(binding));
        }
        refresh(true);
    }
    if (learnAction_ && ++learnTicks_ >= 2)
        finishGenericLearn(); // WS-114 (d)
    library_.advance(static_cast<double>(dt));
    cpu_ = 6.0f + 3.0f * std::sin(t * 0.3f) + 0.3f * static_cast<float>(state_.usage.pluginInstances.used);
}

void MockEngine::notify(const RackChange& change)
{
    if (listener_)
        listener_(change);
}

void MockEngine::refresh(bool top)
{
    ++commandCount_;
    RackState next = buildRackState(session_, limits_, soloed_, showMode_);
    next.io = io_;
    next.network = network_; // WS-037 (b)
    next.control = control_; // WS-061
    next.panic = panic_;     // WS-050 (b)
    fillListen(next);        // WS-252 (b)
    next.lifecycle = lifecycle_;
    next.sessionImportedFrom = sessionImportedFrom_; // WS-230 (d)
    next.recentSessions = recent_;                   // WS-249 (a)
    for (auto& entry : next.recentSessions)
        entry.exists = fileExists(entry.path);
    next.sessionRecovered = sessionRecovered_;
    next.sessionRecoveredAtMs = sessionRecoveredAtMs_;
    next.sessionRecoveredOriginal = sessionRecoveredOriginal_;
    if (sessionInfoSet_) // WS-198 (c2)
    {
        next.sessionDirty = sessionDirty_;
        next.sessionPath = sessionPath_;
        next.sessionReadOnly = sessionReadOnly_;
    } // WS-198 (c2)
    for (auto& sv : next.snapshots)
        sv.colourArgb = snapshotColours_[sv.id.value];
    for (auto& channel : next.channels)
        channel.stageGainsKnown = stageGainsPublished_; // WS-211 (c)
    for (auto& channel : next.channels)                 // WS-219 (b3)
    {
        const auto has = [&](const std::vector<ChannelId>& v)
        { return std::find(v.begin(), v.end(), channel.id) != v.end(); };
        channel.listenInputKnown = inputListenPublished_;
        channel.listenInput = inputListenPublished_ && (has(inputListenMine_) || has(inputListenOther_));
    }
    const auto hasPlugin = [](const std::vector<PluginId>& v, PluginId id)
    { return std::find(v.begin(), v.end(), id) != v.end(); };
    for (auto& channel : next.channels) // WS-073: estado de instancia y miniatura simulados
        for (auto& slot : channel.slots)
        {
            slot.listenBypassKnown = pluginListenPublished_; // WS-220 (b)
            slot.listenBypass = pluginListenPublished_ &&
                                (hasPlugin(pluginListenMine_, slot.id) || hasPlugin(pluginListenOther_, slot.id));
            if (const auto it = instances_.find(slot.id.value); it != instances_.end())
                slot.instance = it->second;
            if (const auto it = nonFinite_.find(slot.id.value); it != nonFinite_.end())
                slot.nonFiniteBlocks = it->second;
            if (const auto it = thumbRevisions_.find(slot.id.value); it != thumbRevisions_.end() && it->second != 0)
                slot.thumbnail = {it->second, 128, 96, true};
        }
    RackChange change;
    change.top = top;
    change.snapshots = next.snapshots != state_.snapshots || next.activeSnapshotIndex != state_.activeSnapshotIndex;
    change.io = next.io != state_.io;
    change.control = next.control != state_.control;
    change.listen = next.listen != state_.listen; // WS-252 (b)
    change.top = change.top || next.panic.on != state_.panic.on || next.panic.sinceMs != state_.panic.sinceMs;
    change.usage = next.usage.channels.used != state_.usage.channels.used ||
                   next.usage.pluginInstances.used != state_.usage.pluginInstances.used ||
                   next.latencyMs != state_.latencyMs || next.latencyBudgetMs != state_.latencyBudgetMs;
    const bool sameShape = next.channels.size() == state_.channels.size();
    for (std::size_t i = 0; i < next.channels.size(); ++i)
        if (!sameShape || !(next.channels[i] == state_.channels[i]))
            change.channels.push_back(next.channels[i].id);
    change.chains = change.channels;
    for (const auto id : pendingChains_)
        if (std::find(change.chains.begin(), change.chains.end(), id) == change.chains.end())
            change.chains.push_back(id);
    pendingChains_.clear();
    if (poisonReplaced_)
    {
        retiredChannels_.push_back(std::move(state_.channels)); // el búfer antiguo sigue vivo y estable
        for (auto& old : retiredChannels_.back())
        {
            old.id = ChannelId{0xDEADu};
            old.name = "VENENO";
            old.listenInputKnown = false;
            old.listenInput = false;
        }
    }
    state_ = std::move(next);
    for (const auto& ch : state_.channels)
        meters_.try_emplace(ch.id.value);
    notify(change);
}

CommandResult MockEngine::setBypass(PluginId plugin, bool bypass)
{
    bypassOrders_.emplace_back(plugin, bypass); // WS-220 (b): para comprobar que «Escuchar sin plugin» ya no lo manda
    if (blocked(RackCommand::SetBypass))
        return CommandResult::Locked;
    auto* p = findPlugin(session_, plugin);
    if (p == nullptr)
        return CommandResult::NotFound;
    if (p->bypass == bypass)
        return CommandResult::NoChange;
    p->bypass = bypass;
    refresh(false);
    return CommandResult::Ok;
}

CommandResult MockEngine::setChainBypass(ChannelId channel, bool bypass)
{
    if (blocked(RackCommand::SetChainBypass))
        return CommandResult::Locked;
    auto* ch = findChannel(session_, channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    bool changed = false;
    for (const auto pid : ch->chain)
        if (auto* p = findPlugin(session_, pid); p != nullptr && p->bypass != bypass)
        {
            p->bypass = bypass;
            changed = true;
        }
    if (!changed)
        return CommandResult::NoChange;
    refresh(false);
    return CommandResult::Ok;
}

CommandResult MockEngine::setMute(ChannelId channel, bool mute)
{
    if (blocked(RackCommand::SetMute))
        return CommandResult::Locked;
    auto* ch = findChannel(session_, channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    if (ch->mute == mute)
        return CommandResult::NoChange;
    ch->mute = mute;
    refresh(false);
    return CommandResult::Ok;
}

CommandResult MockEngine::setSolo(ChannelId channel, bool solo)
{
    if (failSolo_ != CommandResult::Ok)
        return std::exchange(failSolo_, CommandResult::Ok);
    if (blocked(RackCommand::SetSolo))
        return CommandResult::Locked;
    if (findChannel(session_, channel) == nullptr)
        return CommandResult::NotFound;
    const auto it = std::find(soloed_.begin(), soloed_.end(), channel);
    if (solo == (it != soloed_.end()))
        return CommandResult::NoChange;
    if (solo)
        soloed_.push_back(channel);
    else
        soloed_.erase(it);
    refresh(false);
    return CommandResult::Ok;
}

void MockEngine::setListenPublished(bool published)
{
    listenPublished_ = published;
    refresh(false);
}

void MockEngine::fillListen(RackState& state) const
{
    auto& info = state.listen;
    info = {};
    if (!listenPublished_)
        return;
    info.known = true;
    info.designated = !listen_.outputs.empty();
    info.outputs = listen_.outputs;
    info.afl = listen_.afl;
    info.levelDb = listen_.levelDb;
    info.soloActive = soloed_;
    const int deviceOutputs = static_cast<int>(io_.outputNames.size());
    std::vector<int> used;
    for (const auto& channel : session_.channels)
    {
        used.insert(used.end(), channel.out.begin(), channel.out.end());
        const bool shares = std::any_of(
            channel.out.begin(), channel.out.end(), [&](int ch)
            { return std::find(listen_.outputs.begin(), listen_.outputs.end(), ch) != listen_.outputs.end(); });
        if (shares)
            info.overlapping.push_back(channel.id);
    }
    for (int ch = 1; ch <= deviceOutputs; ++ch)
        if (std::find(used.begin(), used.end(), ch) == used.end())
            info.freeOutputs.push_back(ch);
    for (const int ch : listen_.outputs)
        if (ch > deviceOutputs)
            info.missing.push_back(ch);
    if (!info.designated)
        info.reason = "none";
    else if (!info.overlapping.empty())
        info.reason = "overlap";
    else if (!info.missing.empty())
        info.reason = "missingChannels";
    else
        info.reason = "ok";
    info.available = info.reason == "ok";
    info.soloOnListen = info.available;
}

CommandResult MockEngine::setListen(const ListenRequest& request)
{
    if (!listenPublished_)
        return CommandResult::Unsupported;
    if (request.outputs && blocked(RackCommand::SetListenOutputs))
        return CommandResult::Locked;
    ListenModel next = listen_;
    if (request.outputs)
    {
        const auto& out = *request.outputs;
        const bool valid = !out.empty() && out.size() <= 2 &&
                           std::all_of(out.begin(), out.end(), [](int ch) { return ch >= 1; }) &&
                           (out.size() < 2 || out[0] != out[1]);
        if (!valid)
            return CommandResult::Invalid;
        for (const auto& channel : session_.channels)
            for (const int ch : channel.out)
                if (std::find(out.begin(), out.end(), ch) != out.end())
                    return CommandResult::Invalid; // el motor: routing.listenOverlap
        if (next.outputs.empty())
            next = ListenModel{};
        next.outputs = out;
    }
    else if (next.outputs.empty())
        return CommandResult::Invalid; // punto y nivel piden una escucha ya designada
    if (request.afl)
        next.afl = *request.afl;
    if (request.levelDb)
        next.levelDb = std::min(*request.levelDb, 6.0f);
    if (next == listen_)
        return CommandResult::NoChange;
    if (next.outputs != listen_.outputs)
        soloed_.clear(); // el destino de los solos cambia: se quitan (el motor avisa `solo.cleared`)
    listen_ = std::move(next);
    refresh(false);
    return CommandResult::Ok;
}

CommandResult MockEngine::clearListen()
{
    if (!listenPublished_)
        return CommandResult::Unsupported;
    if (blocked(RackCommand::ClearListen))
        return CommandResult::Locked;
    if (listen_.outputs.empty())
        return CommandResult::NoChange;
    listen_ = {};
    soloed_.clear();
    refresh(false);
    return CommandResult::Ok;
}

CommandResult MockEngine::setTrimDb(ChannelId channel, float gainDb)
{
    if (blocked(RackCommand::SetTrim))
        return CommandResult::Locked;
    auto* ch = findChannel(session_, channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    gainDb = clampDb(gainDb);
    if (ch->gainDb == gainDb)
        return CommandResult::NoChange;
    if (deferChannelSet_)
    {
        deferredTrims_.emplace_back(channel, gainDb); // la respuesta del motor llega después
        return CommandResult::Ok;
    }
    ch->gainDb = gainDb;
    refresh(false);
    return CommandResult::Ok;
}

CommandResult MockEngine::setInputGainDb(ChannelId channel, float gainDb)
{
    // Mezcla, como el fader: ninguna política de SHOW la bloquea (decisión P2 de WS-211).
    auto* ch = findChannel(session_, channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    if (!stageGainsPublished_)
        return CommandResult::Unsupported;
    gainDb = clampStageDb(gainDb);
    if (ch->inputGainDb == gainDb)
        return CommandResult::NoChange;
    ch->inputGainDb = gainDb;
    ++stageGainOrders_;
    refresh(false);
    return CommandResult::Ok;
}

CommandResult MockEngine::setInputListen(ChannelId channel, bool on)
{
    // Control continuo: ninguna política de SHOW la bloquea
    if (findChannel(session_, channel) == nullptr)
        return CommandResult::NotFound;
    if (!inputListenPublished_)
        return CommandResult::Unsupported;
    const auto isMine = std::find(inputListenMine_.begin(), inputListenMine_.end(), channel);
    inputListenOrders_.emplace_back(channel, on);
    // Como el motor real: acepta la orden y la rechaza por un resultado posterior (`channel.inputNotAudible`); no
    // cambia nada y `inputListenRefused` lo dice
    if (on && std::find(inputNotAudible_.begin(), inputNotAudible_.end(), channel) != inputNotAudible_.end())
        return CommandResult::Ok;
    if (on && isMine == inputListenMine_.end())
        inputListenMine_.push_back(channel);
    else if (!on && isMine != inputListenMine_.end())
        inputListenMine_.erase(isMine);
    else
        return CommandResult::NoChange; // repetir `on: true` es la renovación; soltar sin retención no cambia nada
    refresh(false);
    return CommandResult::Ok;
}

bool MockEngine::inputListenRefused(ChannelId channel) const
{
    return std::find(inputNotAudible_.begin(), inputNotAudible_.end(), channel) != inputNotAudible_.end();
}

void MockEngine::setInputListenPublished(bool published)
{
    inputListenPublished_ = published;
    refresh(false);
}

void MockEngine::setOtherClientListening(ChannelId channel, bool on)
{
    const auto it = std::find(inputListenOther_.begin(), inputListenOther_.end(), channel);
    if (on && it == inputListenOther_.end())
        inputListenOther_.push_back(channel);
    else if (!on && it != inputListenOther_.end())
        inputListenOther_.erase(it);
    refresh(false);
}

void MockEngine::setInputNotAudible(ChannelId channel, bool notAudible)
{
    const auto it = std::find(inputNotAudible_.begin(), inputNotAudible_.end(), channel);
    if (notAudible && it == inputNotAudible_.end())
        inputNotAudible_.push_back(channel);
    else if (!notAudible && it != inputNotAudible_.end())
        inputNotAudible_.erase(it);
}

bool MockEngine::inputListenHeld(ChannelId channel) const
{
    return std::find(inputListenMine_.begin(), inputListenMine_.end(), channel) != inputListenMine_.end();
}

CommandResult MockEngine::setPluginListen(PluginId plugin, bool on)
{
    // Orden momentánea: ninguna política de SHOW la bloquea y NO toca `bypass` de la sesión
    if (findPlugin(session_, plugin) == nullptr)
        return CommandResult::NotFound;
    if (!pluginListenPublished_)
        return CommandResult::Unsupported;
    const auto mine = std::find(pluginListenMine_.begin(), pluginListenMine_.end(), plugin);
    pluginListenOrders_.emplace_back(plugin, on);
    if (on && mine == pluginListenMine_.end())
        pluginListenMine_.push_back(plugin);
    else if (!on && mine != pluginListenMine_.end())
        pluginListenMine_.erase(mine);
    else
        return CommandResult::NoChange; // repetir `on: true` es la renovación; soltar sin retención no cambia nada
    refresh(false);
    return CommandResult::Ok;
}

void MockEngine::setPluginListenPublished(bool published)
{
    pluginListenPublished_ = published;
    refresh(false);
}

void MockEngine::setOtherClientListeningPlugin(PluginId plugin, bool on)
{
    const auto it = std::find(pluginListenOther_.begin(), pluginListenOther_.end(), plugin);
    if (on && it == pluginListenOther_.end())
        pluginListenOther_.push_back(plugin);
    else if (!on && it != pluginListenOther_.end())
        pluginListenOther_.erase(it);
    refresh(false);
}

void MockEngine::expirePluginListen(PluginId plugin)
{
    // Como la caducidad del motor (2 s sin renovar): suelta la retención propia sin que la pantalla lo pida
    const auto it = std::find(pluginListenMine_.begin(), pluginListenMine_.end(), plugin);
    if (it == pluginListenMine_.end())
        return;
    pluginListenMine_.erase(it);
    refresh(false);
}

void MockEngine::simulateReconnect()
{
    ++epoch_;
    pluginListenMine_.clear();
    inputListenMine_.clear();
    refresh(false);
}

bool MockEngine::pluginListenHeld(PluginId plugin) const
{
    return std::find(pluginListenMine_.begin(), pluginListenMine_.end(), plugin) != pluginListenMine_.end();
}

void MockEngine::setStageMetersWanted(bool wanted)
{
    if (wanted == stageMetersWanted_)
        return;
    stageMetersWanted_ = wanted;
    if (wanted)
        ++stageSubscriptions_;
    else
        ++stageReleases_;
}

void MockEngine::setStageGainsPublished(bool published)
{
    if (stageGainsPublished_ == published)
        return;
    stageGainsPublished_ = published;
    refresh(false);
}

void MockEngine::completeDeferredChannelSets()
{
    const auto pending = std::move(deferredTrims_);
    deferredTrims_.clear();
    for (const auto& [id, db] : pending)
        if (auto* ch = findChannel(session_, id))
            ch->gainDb = db;
    if (!pending.empty())
        refresh(false);
}

CommandResult MockEngine::movePlugin(PluginId plugin, ChannelId destination, int gapIndex)
{
    if (blocked(RackCommand::MovePlugin))
        return CommandResult::Locked;
    if (const auto* src = findChannelOfPlugin(session_, plugin); src != nullptr)
        if (!prepareForRack(src->id) || (findChannel(session_, destination) != nullptr && !prepareForRack(destination)))
            return CommandResult::Invalid;
    const auto r = movePluginInSession(session_, plugin, destination, gapIndex);
    if (r == CommandResult::Ok)
        refresh(false);
    return r;
}

CommandResult MockEngine::copyPlugin(PluginId plugin, ChannelId destination, int gapIndex)
{
    if (blocked(RackCommand::CopyPlugin))
        return CommandResult::Locked;
    if (copyFailure_ != CommandResult::Ok)
    {
        if (copyOkBudget_ <= 0)
            return copyFailure_; // WS-320
        --copyOkBudget_;
    }
    if (findChannel(session_, destination) != nullptr && !prepareForRack(destination))
        return CommandResult::Invalid;
    const auto r = copyPluginInSession(session_, limits_, plugin, destination, gapIndex);
    if (r == CommandResult::Ok)
        refresh(false);
    return r;
}

CommandResult MockEngine::removePlugin(PluginId plugin)
{
    if (blocked(RackCommand::RemovePlugin))
        return CommandResult::Locked;
    if (deferPluginRemoval_)
        return CommandResult::Ok; // WS-320: aceptada, sin efecto
    const auto r = removePluginFromSession(session_, plugin);
    if (r == CommandResult::Ok)
        refresh(false);
    return r;
}

CommandResult MockEngine::addPlugin(ChannelId channel, const std::string& label)
{
    if (blocked(RackCommand::AddPlugin))
        return CommandResult::Locked;
    // Un canal libre cuyo routing es una cadena se normaliza para que el plugin nuevo quede al final; en un grafo el
    // plugin nuevo queda sin conectar (se conecta en la vista Cadena).
    if (auto* ch = findChannel(session_, channel); ch != nullptr && !ch->routing.empty())
    {
        const auto strip = toStripDescription(*ch, session_);
        if (classifyChannel(strip) == ChannelShape::Linear)
            *ch = applyStrip(*ch, toLinearForm(strip));
    }
    markChain(channel);
    const auto r = addPluginToSession(session_, limits_, channel, label);
    if (r == CommandResult::Ok)
        refresh(false);
    return r;
}

CommandResult MockEngine::addPlugin(ChannelId channel, const PluginRef& plugin, int gapIndex)
{
    if (blocked(RackCommand::AddPlugin))
        return CommandResult::Locked;
    auto* ch = findChannel(session_, channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    if (gapIndex < 0 || gapIndex > static_cast<int>(ch->chain.size()))
        return CommandResult::Invalid;
    if (!ch->routing.empty())
    {
        const auto strip = toStripDescription(*ch, session_);
        if (classifyChannel(strip) == ChannelShape::Linear)
            *ch = applyStrip(*ch, toLinearForm(strip));
    }
    std::optional<int> sidechain;
    if (const auto* known = library_.find(plugin.format, plugin.uid); known != nullptr)
        sidechain = known->sidechainChannels;
    markChain(channel);
    const auto r = addPluginToSession(session_, limits_, channel, plugin, gapIndex, sidechain);
    if (r == CommandResult::Ok)
        refresh(false);
    return r;
}

CommandResult MockEngine::addPluginPlaced(ChannelId channel, const PluginRef& plugin, const PluginPlace& place)
{
    if (blocked(RackCommand::AddPlugin))
        return CommandResult::Locked;
    auto* ch = findChannel(session_, channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    // Como el motor (WS-202): un canal libre que es una cadena vuelve a forma lineal antes de insertar y el plugin
    // queda conectado según `place` en una sola operación; si falla no cambia nada.
    const ChannelModel before = *ch;
    if (!ch->routing.empty())
    {
        const auto strip = toStripDescription(*ch, session_);
        if (classifyChannel(strip) == ChannelShape::Linear)
            *ch = applyStrip(*ch, toLinearForm(strip));
    }
    std::optional<int> sidechain;
    if (const auto* known = library_.find(plugin.format, plugin.uid); known != nullptr)
        sidechain = known->sidechainChannels;
    markChain(channel);
    const auto r = addPluginPlacedToSession(session_, limits_, channel, plugin, static_cast<int>(ch->chain.size()),
                                            place, sidechain);
    if (r != CommandResult::Ok)
    {
        *findChannel(session_, channel) = before;
        return r;
    }
    refresh(false);
    return r;
}

void MockEngine::replaceSession(SessionModel session, bool notify)
{
    session_ = std::move(session);
    meters_.clear();
    peakHold_.clear();
    for (const auto& ch : session_.channels)
        meters_[ch.id.value] = {};
    if (notify)
    {
        refresh(true);
        return;
    }
    auto saved = std::move(listener_);
    listener_ = {};
    refresh(false);
    listener_ = std::move(saved);
}

// ---- Sesiones simuladas (WS-249 a) -------------------------------------------------------------------------------

bool MockEngine::fileExists(const std::string& path) const
{
    if (std::find(existingFiles_.begin(), existingFiles_.end(), path) != existingFiles_.end())
        return true;
    std::error_code ec;
    return std::filesystem::is_regular_file(std::filesystem::path(std::u8string(path.begin(), path.end())), ec);
}

void MockEngine::noteRecent(const std::string& path)
{
    std::erase_if(recent_, [&](const RecentSession& r) { return r.path == path; });
    const auto file = std::filesystem::path(std::u8string(path.begin(), path.end()));
    const auto stem = file.stem().u8string();
    recent_.insert(recent_.begin(), RecentSession{path, std::string(stem.begin(), stem.end()), true,
                                                  RecentSessions::toIsoUtc(std::chrono::system_clock::now())});
    if (recent_.size() > 8)
        recent_.resize(8);
}

/// Pone `path` como ruta de la sesión (limpia, sin recuperación) y el nombre del archivo como nombre de la sesión.
void MockEngine::adoptSessionFile(const std::string& path)
{
    const auto file = std::filesystem::path(std::u8string(path.begin(), path.end()));
    const auto stem = file.stem().u8string();
    session_.name = std::string(stem.begin(), stem.end());
    sessionInfoSet_ = true;
    sessionPath_ = path;
    sessionDirty_ = false;
    sessionReadOnly_ = false;
    sessionRecovered_ = false;
    sessionRecoveredOriginal_.clear();
    noteRecent(path);
}

CommandResult MockEngine::newSession()
{
    if (showMode_)
        return CommandResult::Locked;
    SessionModel fresh;
    fresh.id = session_.id + "-n"; // otro id: la interfaz se reinicia como con el motor real
    fresh.name = "Sin título";
    replaceSession(std::move(fresh), false);
    sessionInfoSet_ = true;
    sessionPath_.clear();
    sessionDirty_ = false;
    sessionReadOnly_ = false;
    sessionRecovered_ = false;
    sessionRecoveredOriginal_.clear();
    refresh(true);
    return CommandResult::Ok;
}

CommandResult MockEngine::loadSession(const std::string& path)
{
    if (showMode_)
        return CommandResult::Locked;
    if (path.empty())
        return CommandResult::Invalid;
    if (!fileExists(path))
        return CommandResult::NotFound; // el motor real: `session.io`
    const auto file = std::filesystem::path(std::u8string(path.begin(), path.end()));
    std::error_code ec;
    if (std::filesystem::is_regular_file(file, ec))
    {
        auto loaded = loadSessionFile(file);
        if (!loaded.session)
            return CommandResult::Invalid;
        replaceSession(std::move(*loaded.session), false);
    }
    adoptSessionFile(path);
    refresh(true);
    return CommandResult::Ok;
}

CommandResult MockEngine::saveSessionAs(const std::string& path)
{
    if (path.empty())
        return CommandResult::Invalid;
    if (sessionReadOnly_ && path == sessionPath_)
        return CommandResult::Invalid; // el motor real: `session.readOnly`
    existingFiles_.push_back(path);
    lastSavedAs_ = path;
    adoptSessionFile(path);
    refresh(false);
    return CommandResult::Ok;
}

CommandResult MockEngine::saveSession(const std::string& path)
{
    if (!path.empty())
        return saveSessionAs(path);
    if (sessionPath_.empty() || sessionReadOnly_)
        return CommandResult::Invalid; // el motor real: `session.noPath` / `session.readOnly`
    sessionInfoSet_ = true;
    sessionDirty_ = false;
    sessionRecovered_ = false;
    sessionRecoveredOriginal_.clear();
    ++saveCount_;
    refresh(false);
    return CommandResult::Ok;
}

CommandResult MockEngine::revertSession()
{
    if (showMode_)
        return CommandResult::Locked;
    if (!sessionRecovered_)
        return CommandResult::NoChange;
    const auto original = sessionRecoveredOriginal_;
    if (original.empty())
        return newSession();
    return loadSession(original);
}

CommandResult MockEngine::removeRecentSession(const std::string& path)
{
    const auto before = recent_.size();
    std::erase_if(recent_, [&](const RecentSession& r) { return r.path == path; });
    if (recent_.size() == before)
        return CommandResult::NoChange;
    refresh(false);
    return CommandResult::Ok;
}

// --- WS-269 (d2a): módulos del motor simulados ---
void MockEngine::setEngineModules(EngineModules modules)
{
    if (modules == engineModules_)
        return;
    engineModules_ = std::move(modules);
    RackChange change;
    change.modules = true;
    notify(change);
}

const EngineModules& MockEngine::engineModules() const
{
    return engineModules_;
}

CommandResult MockEngine::sendExtensionCommand(std::string type, std::string jsonData,
                                               std::function<void(const ExtensionReply&)> onReply)
{
    if (!isExtensionCommandType(type))
        return CommandResult::Invalid;
    if (!jsonData.empty())
    {
        const auto document = nlohmann::json::parse(jsonData, nullptr, false);
        if (!document.is_object())
            return CommandResult::Invalid;
    }
    const auto& active = engineModules_.active;
    const bool isActive =
        std::any_of(active.begin(), active.end(), [&](const std::string& id)
                    { return type.size() > id.size() + 1 && type.compare(0, id.size() + 1, id + ".") == 0; });
    if (!isActive)
        return CommandResult::Unsupported;
    ExtensionReply reply;
    reply.ok = true;
    if (const auto it = extensionReplies_.find(type); it != extensionReplies_.end())
        reply = it->second;
    extensionCommands_.emplace_back(type, std::move(jsonData));
    pendingReplies_.emplace_back(std::move(reply), std::move(onReply));
    return CommandResult::Ok;
}

void MockEngine::setExtensionReply(std::string type, ExtensionReply reply)
{
    extensionReplies_[std::move(type)] = std::move(reply);
}
// --- fin WS-269 (d2a) ---

CommandResult MockEngine::clearRecentSessions()
{
    if (recent_.empty())
        return CommandResult::NoChange;
    recent_.clear();
    refresh(false);
    return CommandResult::Ok;
}

void MockEngine::simulateRecovered(std::string originalPath, std::int64_t atUnixMs)
{
    sessionInfoSet_ = true;
    sessionDirty_ = true;
    sessionRecovered_ = true;
    sessionRecoveredAtMs_ = atUnixMs;
    sessionRecoveredOriginal_ = std::move(originalPath);
    refresh(false);
}

void MockEngine::setRecentSessions(std::vector<RecentSession> recent)
{
    recent_ = std::move(recent);
    refresh(false);
}

void MockEngine::setExistingSessionFiles(std::vector<std::string> files)
{
    existingFiles_ = std::move(files);
    refresh(false);
}

CommandResult MockEngine::addChannel(const std::string& name)
{
    if (blocked(RackCommand::AddChannel))
        return CommandResult::Locked;
    if (name.empty())
        return CommandResult::Invalid;
    if (checkCanAddChannel(session_, limits_))
        return CommandResult::LimitReached;
    ChannelModel c;
    c.id = ChannelId{session_.nextId.ch++};
    c.name = name;
    auto patch = newChannelPatch(state_); // WS-196: como ProtocolRackSource (nunca «la del mismo número»)
    c.in = std::move(patch.in);
    c.out = std::move(patch.out);
    session_.channels.push_back(std::move(c));
    refresh(true);
    return CommandResult::Ok;
}

// WS-039 (c): como `channel.remove` del motor: el canal se lleva sus plugins y nadie queda apuntándole (envíos a un
// bus, cables desde su entrada, su parte de cada snapshot).
CommandResult MockEngine::removeChannel(ChannelId channel)
{
    if (blocked(RackCommand::RemoveChannel))
        return CommandResult::Locked;
    const auto* found = findChannel(session_, channel);
    if (found == nullptr)
        return CommandResult::NotFound;
    const auto chain = found->chain; // copia: quitar plugins modifica las cadenas
    // WS-166 (b), D8 (como el motor, WS-164): quien salía por el bus que se quita sale por donde salía el bus: su grupo
    // y, si no tenía salida física, las salidas físicas del bus. Ningún destino se pierde.
    const auto heirOut = found->out;
    const auto heirOutBus = found->outBus;
    for (const auto plugin : chain)
        removePluginFromSession(session_, plugin);
    std::erase_if(session_.channels, [channel](const ChannelModel& c) { return c.id == channel; });
    for (auto& c : session_.channels)
    {
        std::erase_if(c.sends, [channel](const SendModel& s) { return s.toBus == channel; });
        std::erase_if(c.routing, [channel](const ConnectionModel& k)
                      { return k.from.kind == EndpointKind::OtherIn && k.from.number == channel.value; });
        if (c.outBus == channel)
        {
            c.outBus = heirOutBus == c.id ? ChannelId{} : heirOutBus;
            if (c.out.empty())
                c.out = heirOut;
        }
    }
    for (auto& snapshot : session_.snapshots)
        std::erase_if(snapshot.channels, [channel](const SnapshotChannel& sc) { return sc.channel == channel; });
    std::erase(soloed_, channel);
    refresh(true);
    return CommandResult::Ok;
}

// WS-114 (c): como `channel.set {name}` y `channel.set {color}`; el modo SHOW no los bloquea.
CommandResult MockEngine::renameChannel(ChannelId channel, const std::string& name)
{
    auto* ch = findChannel(session_, channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    if (name.empty())
        return CommandResult::Invalid;
    if (ch->name == name)
        return CommandResult::NoChange;
    ch->name = name;
    refresh(false);
    return CommandResult::Ok;
}

CommandResult MockEngine::setChannelColour(ChannelId channel, std::uint32_t argb)
{
    auto* ch = findChannel(session_, channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    if (argb == 0)
        return CommandResult::Invalid; // el motor exige #RRGGBB: no hay forma de quitar el color
    char hex[16];
    std::snprintf(hex, sizeof hex, "#%06X", static_cast<unsigned>(argb & 0x00FFFFFFu));
    if (ch->color == hex)
        return CommandResult::NoChange;
    ch->color = hex;
    refresh(false);
    return CommandResult::Ok;
}

// WS-114 (c) / WS-135: como `channel.move` (anexo A de ADR-0012): index 0 = primero; fuera de rango, al final.
CommandResult MockEngine::moveChannel(ChannelId channel, int index)
{
    if (!moveSupported_)
        return CommandResult::Unsupported;
    if (blocked(RackCommand::MoveChannel))
        return CommandResult::Locked;
    const auto it = std::find_if(session_.channels.begin(), session_.channels.end(),
                                 [channel](const ChannelModel& c) { return c.id == channel; });
    if (it == session_.channels.end())
        return CommandResult::NotFound;
    const int count = static_cast<int>(session_.channels.size());
    const int target = index < 0 || index >= count ? count - 1 : index;
    const int from = static_cast<int>(it - session_.channels.begin());
    if (target == from)
        return CommandResult::NoChange;
    ChannelModel moved = std::move(*it);
    session_.channels.erase(it);
    session_.channels.insert(session_.channels.begin() + target, std::move(moved));
    refresh(true);
    return CommandResult::Ok;
}

CommandResult MockEngine::changeDevice(const std::string& deviceName)
{
    if (blocked(RackCommand::ChangeDevice))
        return CommandResult::Locked;
    if (deviceName.empty())
        return CommandResult::Invalid;
    if (session_.audio.deviceName == deviceName)
        return CommandResult::NoChange;
    session_.audio.deviceName = deviceName;
    refresh(true);
    return CommandResult::Ok;
}

CommandResult MockEngine::selectAudioDevice(const AudioDeviceInfo& device)
{
    if (blocked(RackCommand::ChangeDevice))
        return CommandResult::Locked;
    if (device.name.empty() || device.sampleRates.empty() || device.bufferSizes.empty())
        return CommandResult::Invalid;
    AudioDeviceDescription d;
    d.backend = device.backend;
    d.inputDevice = device.inputNames.empty() ? std::string() : device.name;
    d.outputDevice = device.outputNames.empty() ? std::string() : device.name;
    d.inputNames = device.inputNames;
    d.outputNames = device.outputNames;
    d.sampleRates = device.sampleRates;
    d.bufferSizes = device.bufferSizes;
    d.defaultSampleRate = device.defaultSampleRate;
    d.defaultBufferSize = device.defaultBufferSize;
    return selectAudioDevices(d);
}

CommandResult MockEngine::selectAudioDevices(const AudioDeviceDescription& device)
{
    if (blocked(RackCommand::ChangeDevice))
        return CommandResult::Locked;
    if (!device.error.empty() || (device.inputDevice.empty() && device.outputDevice.empty()) ||
        device.sampleRates.empty() || device.bufferSizes.empty())
        return CommandResult::Invalid;
    const std::string name = device.outputDevice.empty() ? device.inputDevice : device.outputDevice;
    io_.engine = EngineState::Running;
    io_.backend = device.backend;
    io_.deviceName = name;
    io_.inputDevice = device.inputDevice;
    io_.outputDevice = device.outputDevice;
    io_.inputNames = device.inputNames;
    io_.outputNames = device.outputNames;
    io_.sampleRates = device.sampleRates;
    io_.bufferSizes = device.bufferSizes;
    io_.warnings = device.warnings;
    io_.warningCauses = device.warningCauses; // WS-334 (4c)
    io_.loopback = {};
    session_.audio.deviceType = device.backend;
    session_.audio.deviceName = name;
    const auto hasRate = [&](double r)
    { return std::find(io_.sampleRates.begin(), io_.sampleRates.end(), r) != io_.sampleRates.end(); };
    const auto hasBuffer = [&](int b)
    { return std::find(io_.bufferSizes.begin(), io_.bufferSizes.end(), b) != io_.bufferSizes.end(); };
    if (!hasRate(session_.audio.sampleRate))
        session_.audio.sampleRate = device.defaultSampleRate > 0.0 ? device.defaultSampleRate : io_.sampleRates.front();
    if (!hasBuffer(session_.audio.bufferSize))
        session_.audio.bufferSize = device.defaultBufferSize > 0 ? device.defaultBufferSize : io_.bufferSizes.front();
    // Recorta el patch a los canales físicos que existan.
    const auto nIn = static_cast<int>(io_.inputNames.size());
    const auto nOut = static_cast<int>(io_.outputNames.size());
    for (auto& ch : session_.channels)
    {
        std::erase_if(ch.in, [&](int p) { return p < 1 || p > nIn; });
        std::erase_if(ch.out, [&](int p) { return p < 1 || p > nOut; });
    }
    refresh(true);
    return CommandResult::Ok;
}

CommandResult MockEngine::setSampleRate(double rate)
{
    if (blocked(RackCommand::ChangeSampleRate))
        return CommandResult::Locked;
    if (std::find(io_.sampleRates.begin(), io_.sampleRates.end(), rate) == io_.sampleRates.end())
        return CommandResult::Invalid;
    if (session_.audio.sampleRate == rate)
        return CommandResult::NoChange;
    session_.audio.sampleRate = rate;
    refresh(true);
    return CommandResult::Ok;
}

CommandResult MockEngine::setBufferSize(int frames)
{
    if (blocked(RackCommand::ChangeBufferSize))
        return CommandResult::Locked;
    if (std::find(io_.bufferSizes.begin(), io_.bufferSizes.end(), frames) == io_.bufferSizes.end())
        return CommandResult::Invalid;
    if (session_.audio.bufferSize == frames)
        return CommandResult::NoChange;
    session_.audio.bufferSize = frames;
    refresh(true);
    return CommandResult::Ok;
}

CommandResult MockEngine::setPatch(ChannelId channel, int physical, bool assigned, bool input)
{
    if (blocked(RackCommand::SetPatch))
        return CommandResult::Locked;
    auto* ch = findChannel(session_, channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    const auto available = static_cast<int>(input ? io_.inputNames.size() : io_.outputNames.size());
    if (physical < 1 || physical > available)
        return CommandResult::Invalid;
    auto& list = input ? ch->in : ch->out;
    const auto it = std::find(list.begin(), list.end(), physical);
    if (assigned == (it != list.end()))
        return CommandResult::NoChange;
    if (assigned)
        list.push_back(physical);
    else
        list.erase(it);
    refresh(false);
    return CommandResult::Ok;
}

CommandResult MockEngine::setPatchInput(ChannelId channel, int physical, bool assigned)
{
    return setPatch(channel, physical, assigned, true);
}

CommandResult MockEngine::setPatchOutput(ChannelId channel, int physical, bool assigned)
{
    return setPatch(channel, physical, assigned, false);
}

namespace
{
/// WS-148: lista de puertos válida para un lado (sin repetidos ni < 1, dentro de lo que ofrece el dispositivo).
bool validPortList(const std::vector<int>& ports, int available)
{
    std::vector<int> sorted = ports;
    std::sort(sorted.begin(), sorted.end());
    for (std::size_t k = 0; k < sorted.size(); ++k)
        if (sorted[k] < 1 || sorted[k] > available || (k > 0 && sorted[k] == sorted[k - 1]))
            return false;
    return true;
}

bool wouldCycle(const SessionModel& session, const ChannelModel& modified); // más abajo (WS-166: `outBus`)
} // namespace

CommandResult MockEngine::setChannelPatch(ChannelId channel, bool input, const std::vector<int>& ports)
{
    if (blocked(RackCommand::SetPatch))
        return CommandResult::Locked;
    auto* ch = findChannel(session_, channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    if (input && (ch->kind == ChannelKind::Bus || ports.size() > 2))
        return CommandResult::Invalid;
    if (!validPortList(ports, static_cast<int>(input ? io_.inputNames.size() : io_.outputNames.size())))
        return CommandResult::Invalid;
    auto& list = input ? ch->in : ch->out;
    const bool inFlight = std::any_of(deferredPatches_.begin(), deferredPatches_.end(),
                                      [&](const DeferredPatch& p) { return p.channel == channel && p.input == input; });
    if (list == ports && !inFlight)
        return CommandResult::NoChange;
    if (deferPatch_)
    {
        deferredPatches_.push_back({channel, input, ports}); // la respuesta del motor llega después
        return CommandResult::Ok;
    }
    list = ports; // de una vez: nunca existe la unión de la lista vieja y la nueva
    refresh(false);
    return CommandResult::Ok;
}

// WS-166 (a): `channel.set {outBus, out}` en una orden (WS-165). Se valida todo antes de tocar la sesión, como el
// motor.
CommandResult MockEngine::setChannelOutBus(ChannelId channel, ChannelId bus,
                                           const std::optional<std::vector<int>>& ports)
{
    if (blocked(RackCommand::SetPatch))
        return CommandResult::Locked;
    const auto* ch = findChannel(session_, channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    if (ports.has_value() && !validPortList(*ports, static_cast<int>(io_.outputNames.size())))
        return CommandResult::Invalid;
    ChannelModel candidate = *ch;
    if (bus.isValid())
    {
        const auto* target = findChannel(session_, bus);
        if (target == nullptr)
            return CommandResult::NotFound;
        if (target->kind != ChannelKind::Bus || bus == channel)
            return CommandResult::Invalid; // routing.badEndpoint / routing.cycle
        candidate.outBus = bus;
        candidate.out.clear(); // un grupo: el canal sale sólo por él
        if (wouldCycle(session_, candidate))
            return CommandResult::Invalid; // routing.cycle
    }
    else
    {
        candidate.outBus = ChannelId{};
        if (ports.has_value())
            candidate.out = *ports;
    }
    if (candidate.outBus == ch->outBus && candidate.out == ch->out)
        return CommandResult::NoChange;
    if (deferPatch_) // la respuesta del motor llega después (pruebas de rechazo tardío)
    {
        deferredPatches_.push_back({channel, false, candidate.out, candidate.outBus});
        return CommandResult::Ok;
    }
    *findChannel(session_, channel) = std::move(candidate);
    markChain(channel);
    refresh(false);
    return CommandResult::Ok;
}

// WS-166 (a): `channel.addBus {busRole: "group", outFrom}`: el grupo hereda la salida del canal y el canal sale sólo
// por él.
CommandResult MockEngine::addGroupFrom(ChannelId channel, const std::string& name)
{
    if (blocked(RackCommand::AddBus))
        return CommandResult::Locked;
    if (name.empty())
        return CommandResult::Invalid;
    if (findChannel(session_, channel) == nullptr)
        return CommandResult::NotFound;
    if (checkCanAddChannel(session_, limits_))
        return CommandResult::LimitReached;
    ChannelModel group;
    group.id = ChannelId{session_.nextId.ch++};
    group.name = name;
    group.kind = ChannelKind::Bus;
    group.busWidth = 2;
    group.busRole = BusRole::Group;
    auto* origin = findChannel(session_, channel);
    group.out = std::move(origin->out);
    group.outBus = origin->outBus;
    origin->out.clear();
    origin->outBus = group.id;
    const auto groupId = group.id;
    session_.channels.push_back(std::move(group)); // invalida `origin`
    markChain(groupId);
    markChain(channel);
    refresh(true);
    return CommandResult::Ok;
}

void MockEngine::completeDeferredPatches()
{
    const auto pending = std::move(deferredPatches_);
    deferredPatches_.clear();
    bool changed = false;
    for (const auto& p : pending)
        if (auto* ch = findChannel(session_, p.channel))
        {
            (p.input ? ch->in : ch->out) = p.ports;
            if (p.outBus.has_value())
                ch->outBus = *p.outBus;
            changed = true;
        }
    if (changed)
        refresh(false);
}

void MockEngine::rejectDeferredPatches(CommandResult result, const std::string& message)
{
    const auto pending = std::move(deferredPatches_);
    deferredPatches_.clear();
    if (patchRejected_)
        for (const auto& p : pending)
            patchRejected_({p.channel, p.input, result, message});
}

CommandResult MockEngine::resetXruns()
{
    if (blocked(RackCommand::ResetXruns))
        return CommandResult::Locked;
    if (!cuts::resetEnabled(io_.cuts))
        return CommandResult::NoChange;
    io_.xruns = 0;
    auto& c = io_.cuts;
    c.total = c.overload = c.late = c.driver = c.startup = c.interruptions = 0;
    if (c.known) // como el motor: «desde» pasa a ahora y el historial gana una marca de reinicio
    {
        CutsSince since;
        since.wallTimeMs = cutsNowMs_;
        since.wallTime = cutsNowText_;
        since.reason = SinceReason::User;
        c.since = since;
        CutEntry mark;
        mark.seq = std::max(c.lastSeq, cutsServer_.empty() ? std::uint64_t{0} : cutsServer_.back().seq) + 1;
        mark.type = CutEntryType::Reset;
        mark.reason = "user";
        mark.wallTimeMs = cutsNowMs_;
        mark.wallTime = cutsNowText_;
        cutsServer_.push_back(mark);
        c.lastSeq = mark.seq;
    }
    refresh(false);
    return CommandResult::Ok;
}

// WS-153: `audio.xrunLog`. Responde al instante con las entradas «del motor» posteriores a `sinceSeq`.
CommandResult MockEngine::requestXrunLog(std::uint64_t sinceSeq)
{
    ++xrunLogRequests_;
    lastXrunLogSince_ = sinceSeq;
    if (failXrunLog_)
    {
        failXrunLog_ = false;
        cuts::failLog(cutsLog_, "No se pudo leer el historial");
    }
    else
    {
        CutsLogReply reply;
        for (const auto& e : cutsServer_)
            if (e.seq > sinceSeq)
                reply.entries.push_back(e);
        reply.lastSeq = cutsServer_.empty() ? 0 : cutsServer_.back().seq;
        reply.since = io_.cuts.since;
        cuts::mergeLog(cutsLog_, reply);
    }
    RackChange change;
    change.xrunLog = true;
    notify(change);
    return CommandResult::Ok;
}

// WS-159: `system.processes`. Responde al instante como el motor: la lista ordenada y recortada según `sort` y `top`,
// `warmingUp` en las primeras respuestas y `supported: false` si el sistema no deja ver los procesos. No toca nada.
CommandResult MockEngine::requestProcesses(int top, ProcessSort sort)
{
    ++processRequests_;
    lastProcessTop_ = top;
    lastProcessSort_ = sort;
    ProcessesSnapshot next = processesReply_;
    next.seq = processesReply_.seq + 1;
    if (failProcesses_)
    {
        failProcesses_ = false;
        next.ok = false;
        next.error = "No se pudo leer la lista de procesos";
    }
    else
    {
        next.ok = true;
        next.error.clear();
        next.loaded = true;
        next.sort = sort;
        next.supported = processesSupported_;
        next.warmingUp = processesSupported_ && processWarmUp_ > 0;
        if (next.warmingUp)
            --processWarmUp_;
        next.processes.clear();
        next.cpuTotalPercent = -1.0;
        next.wallTime.clear();
        if (next.supported && !next.warmingUp)
        {
            auto list = processList_;
            std::stable_sort(list.begin(), list.end(),
                             [sort](const ProcessInfo& a, const ProcessInfo& b)
                             {
                                 if (sort == ProcessSort::Memory && a.memoryMb != b.memoryMb)
                                     return a.memoryMb > b.memoryMb;
                                 return a.cpuPercent > b.cpuPercent;
                             });
            if (static_cast<int>(list.size()) > std::clamp(top, 1, 50))
                list.resize(static_cast<std::size_t>(std::clamp(top, 1, 50)));
            next.processes = std::move(list);
            next.cpuTotalPercent = processCpuTotal_;
            next.wallTime = processWallTime_;
        }
    }
    processesReply_ = std::move(next);
    RackChange change;
    change.processes = true;
    notify(change);
    return CommandResult::Ok;
}

// WS-051 (b): como `diagnostics.save` / `diagnostics.report` del motor, pero sin disco. Valen en SHOW (sólo leen).
CommandResult MockEngine::saveDiagnostics(const std::optional<std::string>& path)
{
    if (path && path->empty())
        return CommandResult::Invalid;
    diagnosticsSaves_.push_back(path ? *path : std::string{});
    DiagnosticsState next;
    next.seq = diagnostics_.seq + 1;
    next.kind = DiagnosticsState::Kind::Save;
    next.format = "markdown";
    if (!diagnosticsFailure_.empty())
    {
        next.error = diagnosticsFailure_;
        diagnosticsFailure_.clear();
    }
    else
    {
        next.ok = true;
        next.path = path ? *path : diagnosticsFolder_ + "/backlinedsp-20261029-120000.md";
        next.bytes = 4096;
    }
    diagnostics_ = std::move(next);
    RackChange change;
    change.diagnostics = true;
    notify(change);
    return CommandResult::Ok;
}

CommandResult MockEngine::diagnosticsReport()
{
    DiagnosticsState next;
    next.seq = diagnostics_.seq + 1;
    next.kind = DiagnosticsState::Kind::Report;
    next.ok = true;
    next.format = "markdown";
    next.text = "# Informe de diagnóstico de BacklineDSP (simulado)\n";
    diagnostics_ = std::move(next);
    RackChange change;
    change.diagnostics = true;
    notify(change);
    return CommandResult::Ok;
}

// WS-083: como `chain.exportRfx` / `chain.importRfx` del motor, con el mismo escritor y lector de `.RfxChain`.
CommandResult MockEngine::exportChain(ChannelId channel, const std::string& path, bool includeState)
{
    if (path.empty())
        return CommandResult::Invalid;
    RfxExportOptions options;
    options.embedState = includeState;
    const auto chain = exportChannelChain(session_, channel, nullptr, options);
    if (!chain)
        return CommandResult::NotFound;
    ChainTransferResult next;
    next.seq = chainTransfer_.seq + 1;
    next.kind = ChainTransferResult::Kind::Export;
    next.channel = channel;
    next.path = path;
    const auto text = writeRfxChain(*chain);
    std::ofstream out(std::filesystem::path(std::u8string(path.begin(), path.end())),
                      std::ios::binary | std::ios::trunc);
    if (out && (out << text) && out.good())
    {
        next.ok = true;
        next.count = static_cast<int>(chain->plugins.size());
        next.warnings = chain->warnings;
        if (chainWarningCausesPublished_ &&
            chain->warningCauses.size() == chain->warnings.size()) // WS-334 (4c): como `causeList` del protocolo
            next.warningCauses = chain->warningCauses;
    }
    else
    {
        next.errorCode = "session.io";
        next.error = "No se pudo escribir la cadena: " + path;
    }
    chainTransfer_ = std::move(next);
    RackChange change;
    change.chainTransfer = true;
    notify(change);
    return CommandResult::Ok;
}

CommandResult MockEngine::importChain(ChannelId channel, const std::string& path)
{
    if (blocked(RackCommand::AddPlugin))
        return CommandResult::Locked;
    if (path.empty())
        return CommandResult::Invalid;
    if (findChannel(session_, channel) == nullptr)
        return CommandResult::NotFound;
    if (!prepareForRack(channel))
        return CommandResult::Invalid;
    if (deferChainImport_)
        return CommandResult::Ok; // WS-320: el motor no contesta
    ChainTransferResult next;
    next.seq = chainTransfer_.seq + 1;
    next.kind = ChainTransferResult::Kind::Import;
    next.channel = channel;
    next.path = path;
    std::ifstream in(std::filesystem::path(std::u8string(path.begin(), path.end())), std::ios::binary);
    bool changed = false;
    if (failImport_)
    {
        failImport_ = false; // WS-320
        next.errorCode = failImportCode_;
        next.error = failImportError_;
    }
    else if (!in)
    {
        next.errorCode = "session.io";
        next.error = "No se pudo abrir " + path;
    }
    else
    {
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const auto parsed = parseRfxChain(text);
        if (!parsed.chain)
        {
            next.errorCode = "session.io";
            next.error = "El archivo no es una cadena de Reaper (.RfxChain): " + path;
        }
        else
        {
            const auto report = importChainIntoChannel(session_, channel, *parsed.chain, nullptr, &limits_);
            if (report.status == ImportReport::Status::LimitReached)
            {
                next.errorCode = "limit.pluginInstances";
                next.error = report.limit ? report.limit->message : std::string("No caben más plugins");
            }
            else if (report.status != ImportReport::Status::Ok)
            {
                next.errorCode = "notFound.channel";
                next.error = "No existe el canal";
            }
            else
            {
                next.ok = true;
                next.count = report.imported;
                next.missing = report.missing;
                next.stateNotImported = report.stateNotImported;
                next.substituted = report.substituted;
                next.warnings = report.warnings;
                if (chainWarningCausesPublished_ &&
                    report.warningCauses.size() == report.warnings.size()) // WS-334 (4c)
                    next.warningCauses = report.warningCauses;
                changed = report.imported > 0;
            }
        }
    }
    chainTransfer_ = std::move(next);
    if (changed)
        refresh(false);
    RackChange change;
    change.chainTransfer = true;
    notify(change);
    return CommandResult::Ok;
}

// WS-048 (b): como `session.set {latencyBudgetMs}` del motor: rango 0 a 1000, bloqueado en SHOW.
CommandResult MockEngine::setLatencyBudgetMs(float ms)
{
    if (blocked(RackCommand::SetLatencyBudget))
        return CommandResult::Locked;
    if (!(ms >= 0.0f && ms <= 1000.0f))
        return CommandResult::Invalid;
    if (session_.latencyBudgetMs == ms)
        return CommandResult::NoChange;
    session_.latencyBudgetMs = ms;
    refresh(false);
    return CommandResult::Ok;
}

CommandResult MockEngine::cancelLoopback()
{
    if (io_.loopback.phase != LoopbackPhase::Measuring)
        return CommandResult::NoChange;
    io_.loopback = {};
    io_.loopback.error = "medida cancelada";
    io_.loopback.errorCause = R"({"code":"loopback.cancelled"})"; // WS-334 (3b): como el motor real (3a)
    refresh(false);
    return CommandResult::Ok;
}

CommandResult MockEngine::startLoopback()
{
    if (blocked(RackCommand::RunLoopback))
        return CommandResult::Locked;
    io_.loopback = {};
    io_.loopback.phase = LoopbackPhase::Measuring;
    refresh(false);
    return CommandResult::Ok;
}

void MockEngine::applySnapshotAt(std::size_t index)
{
    const auto& sn = session_.snapshots[index];
    for (const auto& c : sn.channels)
        if (auto* ch = findChannel(session_, c.channel))
        {
            ch->gainDb = c.gainDb;
            ch->mute = c.mute;
        }
    for (const auto& p : sn.plugins)
        if (auto* pm = findPlugin(session_, p.plugin))
            pm->bypass = p.bypass;
    session_.activeSnapshot = sn.id;
    refresh(true);
}

CommandResult MockEngine::stepSnapshot(int delta)
{
    if (blocked(RackCommand::RecallSnapshot))
        return CommandResult::Locked;
    if (session_.snapshots.empty())
        return CommandResult::NotFound;
    int current = state_.activeSnapshotIndex;
    const int last = static_cast<int>(session_.snapshots.size()) - 1;
    const int target = std::clamp(current < 0 ? (delta > 0 ? 0 : last) : current + delta, 0, last);
    if (target == current)
        return CommandResult::NoChange;
    applySnapshotAt(static_cast<std::size_t>(target));
    return CommandResult::Ok;
}

Snapshot* MockEngine::findSnapshot(SnapshotId id)
{
    for (auto& sn : session_.snapshots)
        if (sn.id == id)
            return &sn;
    return nullptr;
}

void MockEngine::captureInto(Snapshot& sn) const
{
    sn.channels.clear();
    sn.plugins.clear();
    for (const auto& ch : session_.channels)
        sn.channels.push_back({ch.id, ch.gainDb, ch.mute});
    for (const auto& p : session_.plugins)
        sn.plugins.push_back({p.id, p.bypass, {}});
}

std::uint32_t MockEngine::nextSnapshotColour() const
{
    return kSnapshotColours[session_.snapshots.size() % std::size(kSnapshotColours)];
}

CommandResult MockEngine::saveSnapshot(const std::string& name)
{
    if (blocked(RackCommand::SaveSnapshot))
        return CommandResult::Locked;
    Snapshot sn;
    sn.id = SnapshotId{session_.nextId.sn++};
    sn.name = name.empty() ? nextSnapshotName(state_) : name;
    captureInto(sn);
    snapshotColours_[sn.id.value] = nextSnapshotColour();
    session_.activeSnapshot = sn.id;
    session_.snapshots.push_back(std::move(sn));
    refresh(true);
    return CommandResult::Ok;
}

CommandResult MockEngine::updateSnapshot(SnapshotId id)
{
    if (blocked(RackCommand::UpdateSnapshot))
        return CommandResult::Locked;
    auto* sn = findSnapshot(id);
    if (sn == nullptr)
        return CommandResult::NotFound;
    captureInto(*sn);
    session_.activeSnapshot = id; // el estado vivo es ahora, por definición, el de ese snapshot
    refresh(true);
    return CommandResult::Ok;
}

CommandResult MockEngine::recallSnapshot(SnapshotId id)
{
    if (blocked(RackCommand::RecallSnapshot))
        return CommandResult::Locked;
    const int index = indexOfSnapshot(state_, id);
    if (index < 0)
        return CommandResult::NotFound;
    applySnapshotAt(static_cast<std::size_t>(index));
    return CommandResult::Ok;
}

CommandResult MockEngine::renameSnapshot(SnapshotId id, const std::string& name)
{
    if (blocked(RackCommand::RenameSnapshot))
        return CommandResult::Locked;
    auto* sn = findSnapshot(id);
    if (sn == nullptr)
        return CommandResult::NotFound;
    if (name.empty())
        return CommandResult::Invalid;
    if (sn->name == name)
        return CommandResult::NoChange;
    sn->name = name;
    refresh(true);
    return CommandResult::Ok;
}

CommandResult MockEngine::setSnapshotKeyTrigger(SnapshotId id, const std::string& keyTrigger)
{
    if (blocked(RackCommand::SetSnapshotKeyTrigger)) // WS-103: en directo la tecla de disparo se queda como está
        return CommandResult::Locked;
    auto* sn = findSnapshot(id);
    if (sn == nullptr)
        return CommandResult::NotFound;
    if (sn->keyTrigger == keyTrigger)
        return CommandResult::NoChange;
    sn->keyTrigger = keyTrigger;
    refresh(true);
    return CommandResult::Ok;
}

CommandResult MockEngine::setSnapshotColour(SnapshotId id, std::uint32_t argb)
{
    if (blocked(RackCommand::SetSnapshotColour))
        return CommandResult::Locked;
    if (findSnapshot(id) == nullptr)
        return CommandResult::NotFound;
    if (argb != 0 &&
        snapshotColourIndex(argb) >= static_cast<int>(std::size(kSnapshotColours))) // 0 = sin color (WS-103)
        return CommandResult::Invalid;
    if (snapshotColours_[id.value] == argb)
        return CommandResult::NoChange;
    snapshotColours_[id.value] = argb;
    refresh(true);
    return CommandResult::Ok;
}

CommandResult MockEngine::setSnapshotTrigger(SnapshotId id, std::optional<MidiProgramChange> trigger)
{
    if (blocked(RackCommand::SetSnapshotTrigger))
        return CommandResult::Locked;
    auto* sn = findSnapshot(id);
    if (sn == nullptr)
        return CommandResult::NotFound;
    if (trigger && !isValidProgramChange(*trigger))
        return CommandResult::Invalid;
    if (sn->trigger == trigger)
        return CommandResult::NoChange;
    sn->trigger = trigger;
    refresh(true);
    return CommandResult::Ok;
}

// ---- Control MIDI simulado (WS-061) ---------------------------------------------------------------------------------

CommandResult MockEngine::refreshMidiDevices()
{
    return CommandResult::Ok;
}

CommandResult MockEngine::setMidiDevice(const std::string& id)
{
    if (blocked(RackCommand::SetMidiDevice))
        return CommandResult::Locked;
    if (!id.empty() &&
        std::none_of(midiDevices_.begin(), midiDevices_.end(), [&](const MidiDeviceInfo& d) { return d.id == id; }))
        return CommandResult::NotFound;
    if (control_.midiDevice == id)
        return CommandResult::NoChange;
    control_.midiDevice = id;
    control_.midiOpen = !id.empty();
    refresh(false);
    return CommandResult::Ok;
}

CommandResult MockEngine::setPanic(bool on)
{
    if (blocked(RackCommand::SetPanic))
        return CommandResult::Locked;
    if (panic_.on == on)
        return CommandResult::NoChange;
    const auto now = steadyNowMs();
    panic_.on = on;
    panic_.sinceMs = on ? std::optional<std::uint64_t>(static_cast<std::uint64_t>(now)) : std::nullopt;
    panic_.clockMs = static_cast<std::uint64_t>(now);
    panic_.clockLocalMs = now;
    refresh(true);
    return CommandResult::Ok;
}

CommandResult MockEngine::learnPanic()
{
    if (blocked(RackCommand::MidiLearn))
        return CommandResult::Locked;
    learnTarget_.reset();
    learnAction_.reset();
    learnPanic_ = true;
    learnTicks_ = 0;
    control_.learnArmed = true;
    refresh(false);
    return CommandResult::Ok;
}

CommandResult MockEngine::removePanicBinding()
{
    if (blocked(RackCommand::RemoveBinding))
        return CommandResult::Locked;
    const auto before = control_.bindings.size();
    std::erase_if(control_.bindings, [](const Binding& b) { return b.action.kind == ControlActionKind::Panic; });
    if (before == control_.bindings.size())
        return CommandResult::NoChange;
    refresh(true);
    return CommandResult::Ok;
}

CommandResult MockEngine::learnSnapshot(SnapshotId id)
{
    if (blocked(RackCommand::MidiLearn))
        return CommandResult::Locked;
    if (findSnapshot(id) == nullptr)
        return CommandResult::NotFound;
    learnPanic_ = false;
    learnAction_.reset();
    learnTarget_ = id;
    learnTicks_ = 0;
    control_.learnArmed = true;
    refresh(false);
    return CommandResult::Ok;
}

namespace
{
bool actionTargetExists(const RackState& state, const ControlAction& a)
{
    const auto plugin = [&](PluginId id)
    {
        for (const auto& c : state.channels)
            for (const auto& s : c.slots)
                if (s.id == id)
                    return true;
        return false;
    };
    switch (a.kind)
    {
    case ControlActionKind::RecallSnapshot:
        return indexOfSnapshot(state, a.snapshot) >= 0;
    case ControlActionKind::SetParam:
        return plugin(a.param.plugin);
    case ControlActionKind::SetBypass:
        return plugin(a.plugin);
    case ControlActionKind::SetMute:
        return std::any_of(state.channels.begin(), state.channels.end(),
                           [&](const ChannelView& c) { return c.id == a.channel; });
    case ControlActionKind::StepSnapshot:
    case ControlActionKind::Panic:
        return true;
    }
    return false;
}
} // namespace

CommandResult MockEngine::learnBinding(const ControlAction& action, const std::string& label,
                                       std::optional<std::uint32_t> replaceBinding)
{
    if (blocked(RackCommand::MidiLearn))
        return CommandResult::Locked;
    if (!isValidBindingAction(action))
        return CommandResult::Invalid;
    if (!actionTargetExists(state_, action))
        return CommandResult::NotFound;
    if (replaceBinding && std::none_of(control_.bindings.begin(), control_.bindings.end(),
                                       [&](const Binding& b) { return b.id == *replaceBinding; }))
        return CommandResult::NotFound;
    learnTarget_.reset();
    learnPanic_ = false;
    learnAction_ = action;
    learnLabel_ = label;
    learnReplace_ = replaceBinding;
    learnTicks_ = 0;
    control_.learnArmed = true;
    refresh(false);
    return CommandResult::Ok;
}

void MockEngine::finishGenericLearn()
{
    const auto action = *learnAction_;
    const auto label = learnLabel_;
    const auto replace = learnReplace_;
    learnAction_.reset();
    learnReplace_.reset();
    learnTicks_ = 0;
    control_.learnArmed = false;
    MidiSource source;
    switch (action.kind)
    {
    case ControlActionKind::RecallSnapshot:
        source = MidiSource{MidiSourceKind::ProgramChange, 1, 0, std::nullopt};
        break;
    case ControlActionKind::SetParam:
    case ControlActionKind::SetBypass:
    case ControlActionKind::SetMute:
        source = MidiSource{MidiSourceKind::ControlChange, 1, 20, std::nullopt};
        break;
    default:
        source = MidiSource{MidiSourceKind::Note, 10, 36, std::nullopt};
        break;
    }
    const auto taken = [&](const MidiSource& candidate)
    {
        return std::any_of(control_.bindings.begin(), control_.bindings.end(),
                           [&](const Binding& b)
                           {
                               return b.source.kind == candidate.kind && b.source.number == candidate.number &&
                                      b.source.channel == candidate.channel && (!replace || b.id != *replace);
                           });
    };
    while (taken(source) && source.number < 127)
        ++source.number;
    if (replace)
        std::erase_if(control_.bindings, [&](const Binding& b) { return b.id == *replace; });
    Binding binding;
    binding.id = nextBindingId_++;
    binding.source = source;
    binding.action = action;
    binding.label = label;
    control_.bindings.push_back(std::move(binding));
    refresh(true);
}

CommandResult MockEngine::addBinding(const MidiSource& source, const ControlAction& action, const std::string& label)
{
    if (blocked(RackCommand::AddBinding))
        return CommandResult::Locked;
    if (!isValidMidiSource(source) || !isValidBindingAction(action))
        return CommandResult::Invalid;
    if (!actionTargetExists(state_, action))
        return CommandResult::NotFound;
    Binding binding;
    binding.id = nextBindingId_++;
    binding.source = source;
    binding.action = action;
    binding.label = label;
    control_.bindings.push_back(std::move(binding));
    refresh(true);
    return CommandResult::Ok;
}

CommandResult MockEngine::updateBinding(std::uint32_t bindingId, const std::optional<MidiSource>& source,
                                        const std::optional<ControlAction>& action,
                                        const std::optional<std::string>& label)
{
    if (blocked(RackCommand::UpdateBinding))
        return CommandResult::Locked;
    const auto it = std::find_if(control_.bindings.begin(), control_.bindings.end(),
                                 [&](const Binding& b) { return b.id == bindingId; });
    if (it == control_.bindings.end())
        return CommandResult::NotFound;
    if ((source && !isValidMidiSource(*source)) || (action && !isValidBindingAction(*action)))
        return CommandResult::Invalid;
    if (action && !actionTargetExists(state_, *action))
        return CommandResult::NotFound;
    Binding next = *it;
    if (source)
        next.source = *source;
    if (action)
        next.action = *action;
    if (label)
        next.label = *label;
    if (next == *it)
        return CommandResult::NoChange;
    *it = std::move(next);
    refresh(true);
    return CommandResult::Ok;
}

CommandResult MockEngine::removeBinding(std::uint32_t bindingId)
{
    if (blocked(RackCommand::RemoveBinding))
        return CommandResult::Locked;
    const auto before = control_.bindings.size();
    std::erase_if(control_.bindings, [&](const Binding& b) { return b.id == bindingId; });
    if (before == control_.bindings.size())
        return CommandResult::NotFound;
    refresh(true);
    return CommandResult::Ok;
}

void MockEngine::simulateMidi(const MidiActivity& message)
{
    control_.lastMessage = message;
    const auto bindings = control_.bindings;
    for (const auto& b : bindings)
    {
        if (b.source.kind != message.kind || b.source.number != message.number ||
            (b.source.channel != 0 && b.source.channel != message.channel))
            continue;
        const bool isCc = message.kind == MidiSourceKind::ControlChange;
        switch (b.action.kind)
        {
        case ControlActionKind::SetParam:
        {
            float v = message.kind == MidiSourceKind::ProgramChange ? 1.0f : static_cast<float>(message.value) / 127.0f;
            if (b.action.inverted)
                v = 1.0f - v;
            (void)setParam(b.action.param, std::clamp(b.action.min + (b.action.max - b.action.min) * v, 0.0f, 1.0f));
            break;
        }
        case ControlActionKind::SetBypass:
        {
            std::optional<bool> current; // se copia antes de mandar: la orden reconstruye `state_`
            for (const auto& c : state_.channels)
                for (const auto& s : c.slots)
                    if (s.id == b.action.plugin)
                        current = s.bypass;
            if (current)
                (void)setBypass(b.action.plugin, isCc ? message.value >= 64 : !*current);
            break;
        }
        case ControlActionKind::SetMute:
        {
            std::optional<bool> current;
            for (const auto& c : state_.channels)
                if (c.id == b.action.channel)
                    current = c.mute;
            if (current)
                (void)setMute(b.action.channel, isCc ? message.value >= 64 : !*current);
            break;
        }
        default:
            break;
        }
    }
    refresh(false);
}

CommandResult MockEngine::cancelLearn()
{
    if (!learnTarget_ && !learnPanic_ && !learnAction_ && !control_.learnArmed)
        return CommandResult::NoChange;
    learnTarget_.reset();
    learnPanic_ = false;
    learnAction_.reset();
    learnReplace_.reset();
    learnTicks_ = 0;
    control_.learnArmed = false;
    refresh(false);
    return CommandResult::Ok;
}

CommandResult MockEngine::removeSnapshotBinding(SnapshotId id)
{
    if (blocked(RackCommand::RemoveBinding))
        return CommandResult::Locked;
    auto* sn = findSnapshot(id);
    if (sn == nullptr)
        return CommandResult::NotFound;
    const auto before = control_.bindings.size();
    std::erase_if(control_.bindings, [&](const Binding& b)
                  { return b.action.kind == ControlActionKind::RecallSnapshot && b.action.snapshot == id; });
    const bool hadTrigger = sn->trigger.has_value();
    sn->trigger.reset();
    if (before == control_.bindings.size() && !hadTrigger)
        return CommandResult::NoChange;
    refresh(true);
    return CommandResult::Ok;
}

CommandResult MockEngine::deleteSnapshot(SnapshotId id)
{
    if (blocked(RackCommand::DeleteSnapshot))
        return CommandResult::Locked;
    const int index = indexOfSnapshot(state_, id);
    if (index < 0)
        return CommandResult::NotFound;
    session_.snapshots.erase(session_.snapshots.begin() + index);
    snapshotColours_.erase(id.value);
    std::erase_if(control_.bindings, [&](const Binding& b)
                  { return b.action.kind == ControlActionKind::RecallSnapshot && b.action.snapshot == id; }); // WS-061
    if (learnTarget_ && *learnTarget_ == id)
    {
        learnTarget_.reset();
        control_.learnArmed = false;
    }
    if (session_.activeSnapshot == id)
        session_.activeSnapshot.reset();
    refresh(true);
    return CommandResult::Ok;
}

CommandResult MockEngine::setShowMode(bool on)
{
    if (blocked(RackCommand::SetShowMode))
        return CommandResult::Locked;
    if (showMode_ == on)
        return CommandResult::NoChange;
    showMode_ = on;
    refresh(true);
    return CommandResult::Ok;
}

// ---------------------------------------------------------------------------------------------------------------------
// Cadena / grafo (WS-044)
// ---------------------------------------------------------------------------------------------------------------------
namespace
{
bool endpointExists(const SessionModel& session, const ChannelModel& ch, const Endpoint& e)
{
    switch (e.kind)
    {
    case EndpointKind::In:
    case EndpointKind::Pre:
    case EndpointKind::Trim:
        return true;
    case EndpointKind::OtherIn:
        return e.number != ch.id.value && findChannel(session, ChannelId{e.number}) != nullptr;
    case EndpointKind::Plugin:
        return std::find(ch.chain.begin(), ch.chain.end(), PluginId{e.number}) != ch.chain.end();
    case EndpointKind::Node:
        return std::any_of(ch.nodes.begin(), ch.nodes.end(),
                           [&](const HostNodeModel& n) { return nodeNumber(n.id) == e.number; });
    }
    return false;
}

bool isSource(const Endpoint& e) noexcept
{
    return e.kind != EndpointKind::Pre && e.kind != EndpointKind::Trim;
}

bool isSink(const Endpoint& e) noexcept
{
    return e.kind == EndpointKind::Pre || e.kind == EndpointKind::Plugin || e.kind == EndpointKind::Node;
}

/// ¿Tendría la sesión un ciclo si `modified` sustituyera a su canal? Usa el grafo global (describeRack): también
/// detecta los ciclos que pasan por envíos o keys de otros canales.
bool wouldCycle(const SessionModel& session, const ChannelModel& modified)
{
    RackLayout layout;
    for (const auto& ch : session.channels)
        layout.channels.push_back(toStripDescription(ch.id == modified.id ? modified : ch, session));
    const GraphDescription desc = describeRack(layout);
    std::map<std::uint32_t, int> indegree;
    std::multimap<std::uint32_t, std::uint32_t> successors;
    for (const auto& n : desc.nodes)
        indegree[n.id.value] = 0;
    for (const auto& c : desc.connections)
    {
        successors.emplace(c.from.value, c.to.value);
        ++indegree[c.to.value];
    }
    std::vector<std::uint32_t> ready;
    for (const auto& [id, deg] : indegree)
        if (deg == 0)
            ready.push_back(id);
    std::size_t visited = 0;
    while (!ready.empty())
    {
        const auto id = ready.back();
        ready.pop_back();
        ++visited;
        const auto range = successors.equal_range(id);
        for (auto it = range.first; it != range.second; ++it)
            if (--indegree[it->second] == 0)
                ready.push_back(it->second);
    }
    return visited != indegree.size();
}

/// El canal en forma libre (routing explícito) para editarlo en Cadena.
ChannelModel freeFormOf(const SessionModel& session, const ChannelModel& ch)
{
    return applyStrip(ch, toFreeForm(toStripDescription(ch, session)));
}
} // namespace

ChainState MockEngine::chainState(ChannelId channel) const
{
    auto st = buildChainState(session_, channel);
    for (auto& node : st.nodes) // WS-220 (b): la escucha se pinta como bypass; `bypass` sigue siendo el guardado
        if (node.kind == ChainNodeKind::Plugin && pluginListenPublished_ &&
            (pluginListenHeld(node.plugin) ||
             std::find(pluginListenOther_.begin(), pluginListenOther_.end(), node.plugin) != pluginListenOther_.end()))
            node.listenBypass = true;
    return st;
}

void MockEngine::markChain(ChannelId channel)
{
    if (std::find(pendingChains_.begin(), pendingChains_.end(), channel) == pendingChains_.end())
        pendingChains_.push_back(channel);
}

bool MockEngine::prepareForRack(ChannelId channel)
{
    auto* ch = findChannel(session_, channel);
    if (ch == nullptr)
        return true;
    if (ch->routing.empty())
        return true;
    const auto strip = toStripDescription(*ch, session_);
    if (classifyChannel(strip) != ChannelShape::Linear)
        return false;
    *ch = applyStrip(*ch, toLinearForm(strip));
    markChain(channel);
    return true;
}

CommandResult MockEngine::connect(ChannelId channel, Endpoint from, Endpoint to, InputPort port)
{
    if (blocked(RackCommand::Connect))
        return CommandResult::Locked;
    auto* ch = findChannel(session_, channel);
    if (ch == nullptr || !endpointExists(session_, *ch, from) || !endpointExists(session_, *ch, to))
        return CommandResult::NotFound;
    if (!isSource(from) || !isSink(to) || from == to)
        return CommandResult::Invalid;
    if (port == InputPort::Sidechain)
    {
        if (to.kind != EndpointKind::Plugin)
            return CommandResult::Invalid;
        if (const auto* pm = findPlugin(session_, PluginId{to.number});
            pm != nullptr && pm->sidechainChannels.has_value() && *pm->sidechainChannels == 0)
            return CommandResult::Invalid;
    }
    ChannelModel work = freeFormOf(session_, *ch);
    const ConnectionModel c{from, to, port};
    if (std::find(work.routing.begin(), work.routing.end(), c) != work.routing.end())
        return CommandResult::NoChange;
    work.routing.push_back(c);
    if (wouldCycle(session_, work))
        return CommandResult::Invalid;
    *ch = std::move(work);
    markChain(channel);
    refresh(false);
    return CommandResult::Ok;
}

CommandResult MockEngine::disconnect(ChannelId channel, Endpoint from, Endpoint to, InputPort port)
{
    if (blocked(RackCommand::Disconnect))
        return CommandResult::Locked;
    auto* ch = findChannel(session_, channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    ChannelModel work = freeFormOf(session_, *ch);
    const auto it = std::find(work.routing.begin(), work.routing.end(), ConnectionModel{from, to, port});
    if (it == work.routing.end())
        return CommandResult::NotFound;
    work.routing.erase(it);
    // Un routing vacío significa "forma lineal" (ADR-0006 §6): quitar la última conexión no deja un canal sin cables
    // sino otra cosa. Se rechaza igual que lo hará el protocolo (routing.badEndpoint, WS-025).
    if (work.routing.empty())
        return CommandResult::Invalid;
    *ch = std::move(work);
    markChain(channel);
    refresh(false);
    return CommandResult::Ok;
}

CommandResult MockEngine::addSumNode(ChannelId channel)
{
    if (blocked(RackCommand::AddSumNode))
        return CommandResult::Locked;
    auto* ch = findChannel(session_, channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    ChannelModel work = freeFormOf(session_, *ch);
    work.nodes.push_back({makeNodeId(NodeSpace::Host, session_.nextId.nd++), HostNodeKind::Sum});
    *ch = std::move(work);
    markChain(channel);
    refresh(false);
    return CommandResult::Ok;
}

CommandResult MockEngine::removeHostNode(ChannelId channel, NodeId node)
{
    if (blocked(RackCommand::RemoveHostNode))
        return CommandResult::Locked;
    auto* ch = findChannel(session_, channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    // WS-217: la misma función que el motor real (puentea la unión de una entrada, rechaza la de varias y devuelve a la
    // toma clásica los envíos que tomaban de ella).
    ChannelModel work = *ch;
    switch (removeHostNodeBridged(work, node))
    {
    case NodeRemoval::NotFound:
        return CommandResult::NotFound;
    case NodeRemoval::HasBranches:
        return CommandResult::Invalid;
    case NodeRemoval::Removed:
        break;
    }
    *ch = std::move(work);
    markChain(channel);
    refresh(false);
    return CommandResult::Ok;
}

namespace
{
/// WS-162: valida el destino de un envío como `send.add`/`send.set {to}` del motor y lo escribe en `send`.
CommandResult applySendTarget(SessionModel& session, const ChannelModel& from, const SendTarget& target,
                              SendModel& send)
{
    if (target.bus.isValid() == target.sidechain.isValid())
        return CommandResult::Invalid; // exactamente un destino
    if (target.bus.isValid())
    {
        const auto* bus = findChannel(session, target.bus);
        if (bus == nullptr)
            return CommandResult::NotFound;
        if (bus->kind != ChannelKind::Bus || bus->id == from.id)
            return CommandResult::Invalid;
        send.toBus = target.bus;
        send.toSidechain = PluginId{};
        return CommandResult::Ok;
    }
    const auto* pm = findPlugin(session, target.sidechain);
    if (pm == nullptr)
        return CommandResult::NotFound;
    if (pm->sidechainChannels.has_value() && *pm->sidechainChannels == 0)
        return CommandResult::Invalid;
    send.toBus = ChannelId{};
    send.toSidechain = target.sidechain;
    return CommandResult::Ok;
}
} // namespace

CommandResult MockEngine::addSend(ChannelId channel, SendTarget target, bool pre, std::optional<float> gainDb,
                                  std::optional<bool> mute)
{
    if (blocked(RackCommand::AddSend))
        return CommandResult::Locked;
    auto* ch = findChannel(session_, channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    if (gainDb.has_value() && !std::isfinite(*gainDb))
        return CommandResult::Invalid;
    SendModel send;
    send.pre = pre;
    if (const auto r = applySendTarget(session_, *ch, target, send); r != CommandResult::Ok)
        return r;
    if (gainDb.has_value())
        send.gainDb = clampDb(*gainDb);
    send.mute = mute.value_or(false);
    ChannelModel work = *ch;
    send.id = makeNodeId(NodeSpace::Host, session_.nextId.nd);
    work.sends.push_back(send);
    if (wouldCycle(session_, work))
        return CommandResult::Invalid;
    ++session_.nextId.nd;
    *ch = std::move(work);
    markChain(channel);
    if (target.bus.isValid())
        markChain(target.bus);
    refresh(false);
    return CommandResult::Ok;
}

// WS-162: como `send.set {to}` del motor: conserva id, nivel, mute y toma; todo o nada.
CommandResult MockEngine::setSendTarget(ChannelId channel, NodeId send, SendTarget target)
{
    if (blocked(RackCommand::SetSendTarget))
        return CommandResult::Locked;
    auto* ch = findChannel(session_, channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    const auto it =
        std::find_if(ch->sends.begin(), ch->sends.end(), [send](const SendModel& s) { return s.id == send; });
    if (it == ch->sends.end())
        return CommandResult::NotFound;
    SendModel changed = *it;
    if (const auto r = applySendTarget(session_, *ch, target, changed); r != CommandResult::Ok)
        return r;
    if (changed == *it)
        return CommandResult::NoChange;
    ChannelModel work = *ch;
    *(work.sends.begin() + (it - ch->sends.begin())) = changed;
    if (wouldCycle(session_, work))
        return CommandResult::Invalid;
    const auto oldBus = it->toBus;
    *ch = std::move(work);
    markChain(channel);
    if (oldBus.isValid())
        markChain(oldBus);
    if (target.bus.isValid())
        markChain(target.bus);
    refresh(false);
    return CommandResult::Ok;
}

CommandResult MockEngine::removeSend(ChannelId channel, NodeId send)
{
    if (blocked(RackCommand::RemoveSend))
        return CommandResult::Locked;
    auto* ch = findChannel(session_, channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    const auto it =
        std::find_if(ch->sends.begin(), ch->sends.end(), [send](const SendModel& s) { return s.id == send; });
    if (it == ch->sends.end())
        return CommandResult::NotFound;
    const auto bus = it->toBus;
    ch->sends.erase(it);
    markChain(channel);
    if (bus.isValid())
        markChain(bus);
    refresh(false);
    return CommandResult::Ok;
}

CommandResult MockEngine::setSendLevel(ChannelId channel, NodeId send, float gainDb, bool mute)
{
    if (blocked(RackCommand::SetSendLevel))
        return CommandResult::Locked;
    auto* ch = findChannel(session_, channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    const auto it =
        std::find_if(ch->sends.begin(), ch->sends.end(), [send](const SendModel& s) { return s.id == send; });
    if (it == ch->sends.end())
        return CommandResult::NotFound;
    gainDb = clampDb(gainDb);
    if (it->gainDb == gainDb && it->mute == mute)
        return CommandResult::NoChange;
    it->gainDb = gainDb;
    it->mute = mute;
    markChain(channel);
    refresh(false);
    return CommandResult::Ok;
}

CommandResult MockEngine::setSendPre(ChannelId channel, NodeId send, bool pre)
{
    if (blocked(RackCommand::SetSendPre))
        return CommandResult::Locked;
    auto* ch = findChannel(session_, channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    const auto it =
        std::find_if(ch->sends.begin(), ch->sends.end(), [send](const SendModel& s) { return s.id == send; });
    if (it == ch->sends.end())
        return CommandResult::NotFound;
    if (it->pre == pre)
        return CommandResult::NoChange;
    it->pre = pre;
    markChain(channel);
    refresh(false);
    return CommandResult::Ok;
}

// WS-166 (b): como `send.set {from}` del motor (WS-165): todo o nada; conserva id, nivel, mute y los valores de los
// snapshots. Una toma clásica (`Trim`/`Pre`) es `from: null`: el envío vuelve a la que diga `pre`.
CommandResult MockEngine::setSendTap(ChannelId channel, NodeId send, const SendTap& tap)
{
    if (blocked(RackCommand::SetSendTarget))
        return CommandResult::Locked;
    auto* ch = findChannel(session_, channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    const auto it =
        std::find_if(ch->sends.begin(), ch->sends.end(), [send](const SendModel& s) { return s.id == send; });
    if (it == ch->sends.end())
        return CommandResult::NotFound;
    std::optional<Endpoint> from;
    switch (tap.kind)
    {
    case SendTap::Kind::Trim:
    case SendTap::Kind::Pre:
        break; // clásica
    case SendTap::Kind::Input:
        from = Endpoint{EndpointKind::In, 0};
        break;
    case SendTap::Kind::Plugin:
        if (findPlugin(session_, tap.plugin) == nullptr)
            return CommandResult::NotFound;
        if (std::find(ch->chain.begin(), ch->chain.end(), tap.plugin) == ch->chain.end())
            return CommandResult::Invalid; // de otro canal: la toma es siempre del propio
        from = Endpoint{EndpointKind::Plugin, tap.plugin.value};
        break;
    case SendTap::Kind::Node:
    {
        const auto node = std::find_if(ch->nodes.begin(), ch->nodes.end(),
                                       [&tap](const HostNodeModel& n) { return n.id == tap.node; });
        if (node == ch->nodes.end())
            return CommandResult::NotFound;
        if (node->kind != HostNodeKind::Sum)
            return CommandResult::Invalid; // un nodo Send no es toma
        from = Endpoint{EndpointKind::Node, nodeNumber(tap.node)};
        break;
    }
    }
    if (it->from == from)
        return CommandResult::NoChange;
    ChannelModel work = *ch;
    (work.sends.begin() + (it - ch->sends.begin()))->from = from;
    if (wouldCycle(session_, work))
        return CommandResult::Invalid;
    *ch = std::move(work);
    markChain(channel);
    refresh(false);
    return CommandResult::Ok;
}

CommandResult MockEngine::addBus(const std::string& name, int width)
{
    if (blocked(RackCommand::AddBus))
        return CommandResult::Locked;
    if (name.empty() || (width != 1 && width != 2))
        return CommandResult::Invalid;
    if (checkCanAddChannel(session_, limits_))
        return CommandResult::LimitReached;
    ChannelModel c;
    c.id = ChannelId{session_.nextId.ch++};
    c.name = name;
    c.kind = ChannelKind::Bus;
    c.busWidth = width;
    for (int i = 1; i <= width; ++i)
        c.out.push_back(i);
    session_.channels.push_back(std::move(c));
    markChain(session_.channels.back().id);
    refresh(true);
    return CommandResult::Ok;
}

// WS-162: `channel.addBus {plugin, sendFrom}`: bus, plugin y envio en una orden, sobre una copia de la sesion (todo o
// nada). La salida del bus es la del canal que envia.
CommandResult MockEngine::addBusWithPlugin(const BusWithPluginRequest& request)
{
    if (blocked(RackCommand::AddBus))
        return CommandResult::Locked;
    if (request.name.empty() || (request.width != 1 && request.width != 2) || !std::isfinite(request.gainDb))
        return CommandResult::Invalid;
    const auto* from = findChannel(session_, request.from);
    if (from == nullptr)
        return CommandResult::NotFound;
    SessionModel work = session_;
    if (checkCanAddChannel(work, limits_))
        return CommandResult::LimitReached;
    ChannelModel bus;
    bus.id = ChannelId{work.nextId.ch++};
    bus.name = request.name;
    bus.kind = ChannelKind::Bus;
    bus.busWidth = request.width;
    bus.out = from->out;
    const auto busId = bus.id;
    work.channels.push_back(std::move(bus));
    if (request.plugin.has_value())
    {
        std::optional<int> sidechain;
        if (const auto* known = library_.find(request.plugin->format, request.plugin->uid); known != nullptr)
            sidechain = known->sidechainChannels;
        const auto r = addPluginToSession(work, limits_, busId, *request.plugin, 0, sidechain);
        if (r != CommandResult::Ok)
            return r;
    }
    if (request.createSend)
    {
        auto* sender = findChannel(work, request.from);
        SendModel send;
        send.id = makeNodeId(NodeSpace::Host, work.nextId.nd++);
        send.toBus = busId;
        send.pre = request.pre;
        send.gainDb = clampDb(request.gainDb);
        send.mute = request.mute;
        ChannelModel candidate = *sender;
        candidate.sends.push_back(send);
        if (wouldCycle(work, candidate))
            return CommandResult::Invalid;
        *sender = std::move(candidate);
    }
    session_ = std::move(work);
    markChain(busId);
    if (request.createSend)
        markChain(request.from);
    refresh(true);
    return CommandResult::Ok;
}

CommandResult MockEngine::toLinear(ChannelId channel)
{
    if (blocked(RackCommand::ToLinear))
        return CommandResult::Locked;
    auto* ch = findChannel(session_, channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    if (ch->routing.empty())
        return CommandResult::NoChange;
    const auto strip = toStripDescription(*ch, session_);
    if (classifyChannel(strip) != ChannelShape::Linear)
        return CommandResult::Invalid;
    *ch = applyStrip(*ch, toLinearForm(strip));
    markChain(channel);
    refresh(false);
    return CommandResult::Ok;
}
// ---- Pantalla del plugin (WS-032 a) -------------------------------------------------------------------------------
namespace
{
enum MockParamKind : int
{
    kGain,
    kFreq,
    kPercent,
    kTime,
    kToggle,
    kMode,
    kMeter
};

std::string mockParamText(int kind, float v)
{
    char buf[40];
    switch (kind)
    {
    case kGain:
        std::snprintf(buf, sizeof buf, "%+.1f dB",              // texto de plugin simulado (WS-140: excluido)
                      static_cast<double>(-24.0f + 48.0f * v)); // texto de plugin simulado (WS-140: excluido)
        break;
    case kFreq:
    {
        const double hz = 20.0 * std::pow(1000.0, static_cast<double>(v));
        if (hz >= 1000.0)
            std::snprintf(buf, sizeof buf, "%.2f kHz", hz / 1000.0); // texto de plugin simulado (WS-140: excluido)
        else
            std::snprintf(buf, sizeof buf, "%.0f Hz", hz); // texto de plugin simulado (WS-140: excluido)
        break;
    }
    case kTime:
        std::snprintf(buf, sizeof buf, "%.1f ms",              // texto de plugin simulado (WS-140: excluido)
                      static_cast<double>(1.0f + 199.0f * v)); // texto de plugin simulado (WS-140: excluido)
        break;
    case kToggle:
        return v >= 0.5f ? "Encendido" : "Apagado";
    case kMode:
    {
        static const char* const names[] = {"Suave", "Medio", "Duro", "Limitador"};
        return names[std::clamp(static_cast<int>(std::lround(v * 3.0f)), 0, 3)];
    }
    case kMeter:
        std::snprintf(buf, sizeof buf, "-%.1f dB",     // texto de plugin simulado (WS-140: excluido)
                      static_cast<double>(v * 18.0f)); // texto de plugin simulado (WS-140: excluido)
        break;
    default:
        std::snprintf(buf, sizeof buf, "%d %%", static_cast<int>(std::lround(v * 100.0f)));
        break;
    }
    return buf;
}

const char* mockParamUnit(int kind)
{
    switch (kind)
    {
    case kGain:
    case kMeter:
        return "dB";
    case kFreq:
        return "Hz";
    case kTime:
        return "ms";
    case kPercent:
        return "%";
    default:
        return "";
    }
}
} // namespace

std::vector<MockEngine::MockParam>& MockEngine::paramsOf(PluginId plugin) const
{
    auto it = params_.find(plugin.value);
    if (it != params_.end())
        return it->second;
    // 8, 20 o 32 parámetros según el id (por bandas de 4), más modo, activo, uno oculto y un medidor de reducción.
    const int bands = static_cast<int>(plugin.value % 3) * 3 + 1;
    std::vector<MockParam> list;
    std::uint32_t nextId = 1000;
    const auto add = [&](const std::string& name, int kind, int steps, float def, bool readOnly, bool hidden)
    {
        MockParam p;
        p.kind = kind;
        p.view.id = ParamId{nextId++};
        p.view.name = name;
        p.view.unit = mockParamUnit(kind);
        p.view.steps = steps;
        p.view.defaultValue = def;
        const float seed = static_cast<float>(std::fmod(
            0.15 + 0.37 * static_cast<double>(p.view.id.value % 17) + 0.11 * static_cast<double>(plugin.value), 0.7));
        p.view.value = steps > 0 ? def : (readOnly ? 0.2f : 0.15f + seed);
        p.view.value = std::clamp(p.view.value, 0.0f, 1.0f);
        p.view.readOnly = readOnly;
        p.view.hidden = hidden;
        p.view.automatable = !readOnly;
        p.view.text = mockParamText(kind, p.view.value);
        list.push_back(std::move(p));
    };
    add("Entrada", kGain, 0, 0.5f, false, false);
    add("Salida", kGain, 0, 0.5f, false, false);
    for (int b = 1; b <= bands; ++b)
    {
        const std::string g = "Banda " + std::to_string(b) + "|";
        add(g + "Frecuencia", kFreq, 0, 0.5f, false, false);
        add(g + "Ganancia", kGain, 0, 0.5f, false, false);
        add(g + "Q", kPercent, 0, 0.5f, false, false);
        add(g + "Ataque", kTime, 0, 0.25f, false, false);
    }
    add("Modo", kMode, 4, 0.0f, false, false);
    add("Activo", kToggle, 2, 1.0f, false, false);
    add("Interno", kPercent, 0, 0.5f, false, true);
    add("Reducci\xC3\xB3n", kMeter, 0, 0.0f, true, false);
    return params_.emplace(plugin.value, std::move(list)).first->second;
}

bool MockEngine::hasEditorFor(const PluginModel& plugin) const
{
    if (const auto it = editorOverride_.find(plugin.id.value); it != editorOverride_.end())
        return it->second;
    if (const auto* known = library_.find(plugin.ref.format, plugin.ref.uid); known != nullptr)
        return known->hasEditor;
    return plugin.id.value % 2 == 1;
}

EditorStatus MockEngine::editorStatus(PluginId plugin) const
{
    const auto it = editors_.find(plugin.value);
    return it == editors_.end() ? EditorStatus::Closed : it->second;
}

void MockEngine::notifyPlugin(PluginId plugin)
{
    ++commandCount_;
    RackChange change;
    change.plugins.push_back(plugin);
    notify(change);
}

void MockEngine::applyOwner(PluginId plugin, const EditorFocus& focus)
{
    // WS-123: como el motor, sólo con la conexión local, con una petición y sin la ventana visible
    if (!ownerSupport_ || focus.ownerWindow == 0 || editorStatus(plugin) == EditorStatus::Visible)
        return;
    editorOwners_[plugin.value] = focus.ownerWindow;
}

void MockEngine::setEditorOwner(PluginId plugin, std::uint64_t owner)
{
    if (owner == 0)
        editorOwners_.erase(plugin.value);
    else
        editorOwners_[plugin.value] = owner;
    notifyPlugin(plugin);
}

void MockEngine::simulateConnection(ConnectionStatus status)
{
    state_.connection = status;
    RackChange change;
    change.top = true;
    notify(change);
}

void MockEngine::simulateLinkEvent(LinkEvent event)
{
    if (event.atMs == 0)
        event.atMs = steadyNowMs();
    if (linkObserver_)
        linkObserver_(event);
}

void MockEngine::setHasEditor(PluginId plugin, bool hasEditor)
{
    editorOverride_[plugin.value] = hasEditor;
    notifyPlugin(plugin);
}

void MockEngine::setIoLastError(const std::string& text, const std::string& cause)
{
    io_.lastError = text;
    io_.lastErrorCause = text.empty() ? std::string() : cause;
    refresh(false);
    RackChange change;
    change.io = true;
    notify(change);
}

void MockEngine::setControlLastError(const std::string& text, const std::string& cause)
{
    control_.lastError = text;
    control_.lastErrorCause = text.empty() ? std::string() : cause;
    refresh(false);
    RackChange change;
    change.control = true;
    notify(change);
}

void MockEngine::simulateOscEnabled(bool enabled, int port)
{
    control_.oscEnabled = enabled;
    control_.oscOpen = enabled;
    control_.oscPort = enabled ? port : 0;
    refresh(false);
    RackChange change;
    change.control = true;
    notify(change);
}

void MockEngine::simulateDevicePorts(int inputs, int outputs)
{
    io_.inputNames.clear();
    io_.outputNames.clear();
    for (int i = 1; i <= inputs; ++i)
        io_.inputNames.push_back(samplePort("Entrada", "Input", i));
    for (int i = 1; i <= outputs; ++i)
        io_.outputNames.push_back(samplePort("Salida", "Output", i));
    refresh(true); // el patch de la sesión no se toca (WS-196)
}

void MockEngine::setRejectEditorClose(PluginId plugin, bool reject)
{
    if (reject)
        closeRejects_.insert(plugin.value);
    else
        closeRejects_.erase(plugin.value);
}

void MockEngine::setRejectEditorOpen(PluginId plugin, const std::string& text, const std::string& code)
{
    editorRejectCodes_.erase(plugin.value);
    if (text.empty())
        editorRejects_.erase(plugin.value);
    else
    {
        editorRejects_[plugin.value] = text;
        if (!code.empty())
            editorRejectCodes_[plugin.value] = code;
    }
}

void MockEngine::setEditorError(PluginId plugin, const std::string& text, const std::string& code)
{
    editorErrorCodes_.erase(plugin.value);
    if (text.empty())
        editorErrors_.erase(plugin.value);
    else
    {
        editorErrors_[plugin.value] = text;
        if (!code.empty())
            editorErrorCodes_[plugin.value] = code;
    }
    notifyPlugin(plugin);
}

PluginDetail MockEngine::pluginDetail(PluginId plugin) const
{
    PluginDetail d;
    const auto it = std::find_if(session_.plugins.begin(), session_.plugins.end(),
                                 [plugin](const PluginModel& p) { return p.id == plugin; });
    if (it == session_.plugins.end())
        return d;
    d.known = true;
    d.hasEditor = hasEditorFor(*it);
    d.editor = d.hasEditor ? editorStatus(plugin) : EditorStatus::Closed;
    if (const auto e = editorErrors_.find(plugin.value); e != editorErrors_.end())
    {
        d.editorError = e->second;
        if (const auto c = editorErrorCodes_.find(plugin.value); c != editorErrorCodes_.end())
            d.editorErrorCode = c->second;
    }
    if (const auto size = editorSizes_.find(plugin.value); size != editorSizes_.end())
        d.editorSize = hiddenEditorSizes_.count(plugin.value) != 0 ? EditorSizeInfo{} : size->second;
    if (d.editor != EditorStatus::Closed)
    {
        if (const auto at = editorPlacements_.find(plugin.value); at != editorPlacements_.end())
        {
            d.placement.x = at->second.x;
            d.placement.y = at->second.y;
            d.placement.width = at->second.width;
            if (const auto w = publishedWidths_.find(plugin.value); w != publishedWidths_.end() && w->second > 0)
                d.placement.width = w->second;
            d.placement.height = at->second.height;
            d.placement.display = at->second.display;
            d.placement.fullscreen = at->second.fullscreen;
            d.placement.frame = at->second.frame == EditorFrame::None ? "none" : "native"; // WS-092
            d.placement.scale = at->second.scale;                                          // WS-113
            d.placement.clipped = at->second.clipped;
        }
        if (const auto h = editorHandles_.find(plugin.value); h != editorHandles_.end())
            d.editorWindow = h->second;
        if (const auto o = editorOwners_.find(plugin.value); o != editorOwners_.end())
            d.placement.owner = o->second; // WS-123
    }
    for (const auto& p : paramsOf(plugin))
    {
        auto v = p.view;
        if (std::any_of(gestures_.begin(), gestures_.end(),
                        [&](const ParamAddress& a) { return a.plugin == plugin && a.param == v.id; }))
            v.gestureSource = "client";
        d.params.push_back(std::move(v));
    }
    return d;
}

CommandResult MockEngine::setParam(ParamAddress address, float normalized)
{
    if (!std::isfinite(normalized))
        return CommandResult::Invalid;
    if (findPlugin(session_, address.plugin) == nullptr)
        return CommandResult::NotFound;
    auto& list = paramsOf(address.plugin);
    const auto it =
        std::find_if(list.begin(), list.end(), [&](const MockParam& p) { return p.view.id == address.param; });
    if (it == list.end())
        return CommandResult::NotFound;
    if (it->view.readOnly)
        return CommandResult::Invalid;
    const float value = snapParamValue(it->view, normalized);
    if (value == it->view.value)
        return CommandResult::NoChange;
    it->view.value = value;
    it->view.text = mockParamText(it->kind, value);
    notifyPlugin(address.plugin);
    return CommandResult::Ok;
}

CommandResult MockEngine::paramGesture(ParamAddress address, GesturePhase phase)
{
    if (findPlugin(session_, address.plugin) == nullptr)
        return CommandResult::NotFound;
    const auto& list = paramsOf(address.plugin);
    if (std::none_of(list.begin(), list.end(), [&](const MockParam& p) { return p.view.id == address.param; }))
        return CommandResult::NotFound;
    const auto it = std::find(gestures_.begin(), gestures_.end(), address);
    if (phase == GesturePhase::Begin)
    {
        if (it != gestures_.end())
            return CommandResult::NoChange;
        gestures_.push_back(address);
    }
    else
    {
        if (it == gestures_.end())
            return CommandResult::NoChange;
        gestures_.erase(it);
    }
    notifyPlugin(address.plugin);
    return CommandResult::Ok;
}

CommandResult MockEngine::openEditor(PluginId plugin, const EditorPlacement& placement, const EditorFocus& focus)
{
    const auto* p = findPlugin(session_, plugin);
    if (p == nullptr)
        return CommandResult::NotFound;
    if (p->missing || !hasEditorFor(*p))
        return CommandResult::Invalid;
    editorCalls_.push_back({EditorCall::Kind::Open, plugin, placement, focus});
    if (const auto reject = editorRejects_.find(plugin.value); reject != editorRejects_.end())
    {
        editorErrors_[plugin.value] = reject->second; // WS-092: como el motor real, el rechazo llega como editorError
        editorErrorCodes_.erase(plugin.value);
        if (const auto c = editorRejectCodes_.find(plugin.value); c != editorRejectCodes_.end())
            editorErrorCodes_[plugin.value] = c->second;
        notifyPlugin(plugin);
        return CommandResult::Invalid;
    }
    editorErrors_.erase(plugin.value); // como el motor real: una orden que sale bien borra el rechazo anterior
    editorErrorCodes_.erase(plugin.value);
    applyOwner(plugin, focus); // WS-123: antes de pasar a Visible (con la ventana visible no cambia de dueño)
    editors_[plugin.value] = EditorStatus::Visible;
    editorPlacements_[plugin.value] = fitted(plugin, placement);
    if (handleOnOpen_ != 0)
        editorHandles_[plugin.value] = handleOnOpen_;
    notifyPlugin(plugin);
    return CommandResult::Ok;
}

void MockEngine::setEditorNaturalSize(PluginId plugin, int width, int height, bool resizable, bool scalable)
{
    EditorSizeInfo info;
    info.known = true;
    info.width = width;
    info.height = height;
    info.resizable = resizable;
    info.minWidth = resizable ? width / 2 : width;
    info.minHeight = resizable ? height / 2 : height;
    info.maxWidth = resizable ? 0 : width;
    info.maxHeight = resizable ? 0 : height;
    info.scalable = scalable;
    editorSizes_[plugin.value] = info;
    notifyPlugin(plugin);
}

void MockEngine::setEditorPublishedWidth(PluginId plugin, int width)
{
    publishedWidths_[plugin.value] = width;
    notifyPlugin(plugin);
}

void MockEngine::setEditorSizePublished(PluginId plugin, bool published)
{
    if (published)
        hiddenEditorSizes_.erase(plugin.value);
    else
        hiddenEditorSizes_[plugin.value] = true;
    notifyPlugin(plugin);
}

void MockEngine::simulateEditorMoved(PluginId plugin, int x, int y)
{
    const auto at = editorPlacements_.find(plugin.value);
    if (at == editorPlacements_.end())
        return;
    at->second.x = x;
    at->second.y = y;
    notifyPlugin(plugin);
}

void MockEngine::completeDeferredEditorHides()
{
    const auto pending = std::move(deferredHides_);
    deferredHides_.clear();
    for (const auto id : pending)
        if (editorStatus(id) == EditorStatus::Visible)
        {
            editors_[id.value] = EditorStatus::Hidden;
            notifyPlugin(id);
        }
}

void MockEngine::setRejectEditorHide(PluginId plugin, bool reject)
{
    if (reject)
        rejectHide_.insert(plugin.value);
    else
        rejectHide_.erase(plugin.value);
}

void MockEngine::setIgnoreEditorHide(PluginId plugin, bool ignore)
{
    if (ignore)
        ignoreHide_.insert(plugin.value);
    else
        ignoreHide_.erase(plugin.value);
}

void MockEngine::setIgnoreEditorPlacement(PluginId plugin, bool ignore)
{
    if (ignore)
        ignorePlacement_.insert(plugin.value);
    else
        ignorePlacement_.erase(plugin.value);
}

void MockEngine::simulateEditorResized(PluginId plugin, int width, int height)
{
    const auto at = editorPlacements_.find(plugin.value);
    if (at == editorPlacements_.end())
        return;
    at->second.width = width;
    at->second.height = height;
    notifyPlugin(plugin);
}

void MockEngine::completeDeferredEditorShows()
{
    const auto pending = std::move(deferredShows_);
    deferredShows_.clear();
    for (const auto id : pending)
    {
        editors_[id.value] = EditorStatus::Visible;
        notifyPlugin(id);
    }
}

void MockEngine::simulateEditorClosedByUser(PluginId plugin, bool close)
{
    if (close)
    {
        editors_.erase(plugin.value);
        editorPlacements_.erase(plugin.value);
        editorHandles_.erase(plugin.value);
        editorOwners_.erase(plugin.value);
    }
    else if (editorStatus(plugin) == EditorStatus::Visible)
        editors_[plugin.value] = EditorStatus::Hidden;
    notifyPlugin(plugin);
}

EditorPlacement MockEngine::fitted(PluginId plugin, const EditorPlacement& asked) const
{
    auto out = asked;
    out.scale = 1.0;
    out.clipped = false;
    const auto it = editorSizes_.find(plugin.value);
    if (it == editorSizes_.end() || !it->second.known)
        return out;
    const auto& nat = it->second;
    if (asked.width <= 0 || asked.height <= 0)
    {
        out.width = nat.width; // tamaño propio: sólo se coloca
        out.height = nat.height;
        return out;
    }
    if (asked.fit == EditorFit::None || (nat.width <= asked.width && nat.height <= asked.height))
        return out; // cabe, o se pidió el tamaño propio
    if (nat.resizable)
        return out; // se adapta al área
    double scale =
        std::min(static_cast<double>(asked.width) / nat.width, static_cast<double>(asked.height) / nat.height);
    if (nat.scalable && scale >= kEditorMinContentScale)
    {
        out.scale = std::floor(scale / kEditorContentScaleStep) * kEditorContentScaleStep;
        return out;
    }
    out.clipped = true; // ni redimensiona ni escala lo bastante: recorte con barras
    if (nat.scalable)
        out.scale = kEditorMinContentScale;
    return out;
}

CommandResult MockEngine::showEditor(PluginId plugin, const EditorFocus& focus)
{
    if (findPlugin(session_, plugin) == nullptr)
        return CommandResult::NotFound;
    const auto status = editorStatus(plugin);
    if (status == EditorStatus::Closed)
        return CommandResult::Invalid; // sólo se muestra uno oculto; para crearlo está openEditor
    editorCalls_.push_back({EditorCall::Kind::Show, plugin, {}, focus});
    if (status == EditorStatus::Visible)
        return CommandResult::NoChange;
    if (deferEditorShow_)
    {
        deferredShows_.push_back(plugin);
        return CommandResult::Ok;
    }
    applyOwner(plugin, focus);
    editors_[plugin.value] = EditorStatus::Visible;
    notifyPlugin(plugin);
    return CommandResult::Ok;
}

CommandResult MockEngine::showEditorAt(PluginId plugin, const EditorPlacement& placement, const EditorFocus& focus)
{
    if (findPlugin(session_, plugin) == nullptr)
        return CommandResult::NotFound;
    if (editorStatus(plugin) == EditorStatus::Closed)
        return CommandResult::Invalid;
    editorCalls_.push_back({EditorCall::Kind::Show, plugin, placement, focus, true});
    if (ignorePlacement_.count(plugin.value) != 0)
        return CommandResult::Ok; // WS-179 (b): responde Ok y no mueve la ventana
    auto applied = fitted(plugin, placement);
    if (const auto at = editorPlacements_.find(plugin.value); at != editorPlacements_.end())
        applied.frame = at->second.frame; // el marco se decide al crear la ventana
    editorPlacements_[plugin.value] = applied;
    if (handleOnOpen_ != 0)
        editorHandles_[plugin.value] = handleOnOpen_;
    applyOwner(plugin, focus);
    editors_[plugin.value] = EditorStatus::Visible;
    notifyPlugin(plugin);
    return CommandResult::Ok;
}

CommandResult MockEngine::hideEditor(PluginId plugin)
{
    if (findPlugin(session_, plugin) == nullptr)
        return CommandResult::NotFound;
    editorCalls_.push_back({EditorCall::Kind::Hide, plugin, {}, {}});
    if (rejectHide_.count(plugin.value) != 0)
        return CommandResult::Invalid; // WS-179 (b): rechazo simulado; la ventana sigue a la vista
    if (ignoreHide_.count(plugin.value) != 0)
        return CommandResult::Ok; // WS-179 (b): lo acepta y no oculta nada
    if (deferEditorHide_ && editorStatus(plugin) == EditorStatus::Visible)
    {
        deferredHides_.push_back(plugin); // WS-179 (b): lo acepta y publica `Hidden` más tarde
        return CommandResult::Ok;
    }
    if (editorStatus(plugin) != EditorStatus::Visible)
        return CommandResult::NoChange;
    editors_[plugin.value] = EditorStatus::Hidden;
    notifyPlugin(plugin);
    return CommandResult::Ok;
}

CommandResult MockEngine::closeEditor(PluginId plugin)
{
    if (findPlugin(session_, plugin) == nullptr)
        return CommandResult::NotFound;
    editorCalls_.push_back({EditorCall::Kind::Close, plugin, {}, {}});
    if (closeRejects_.count(plugin.value) != 0)
        return CommandResult::Invalid; // WS-155: rechazo simulado; la ventana sigue como estaba
    if (editorStatus(plugin) == EditorStatus::Closed)
        return CommandResult::NoChange;
    editors_.erase(plugin.value);
    editorPlacements_.erase(plugin.value);
    editorHandles_.erase(plugin.value);
    editorOwners_.erase(plugin.value);
    notifyPlugin(plugin);
    return CommandResult::Ok;
}

CommandResult MockEngine::replacePlugin(PluginId plugin, const PluginRef& with)
{
    if (blocked(RackCommand::AddPlugin))
        return CommandResult::Locked;
    auto* p = findPlugin(session_, plugin);
    if (p == nullptr)
        return CommandResult::NotFound;
    if (with.uid.empty())
        return CommandResult::Invalid;
    if (!p->missing && p->ref.format == with.format && p->ref.uid == with.uid)
        return CommandResult::NoChange;
    // Misma instancia lógica (id, hueco, cables y bypass); cambia el binario y se pierde el estado y los parámetros.
    p->label = with.name;
    p->ref = with;
    p->state.reset();
    p->params.clear();
    p->missing = false;
    p->sidechainChannels.reset();
    if (const auto* known = library_.find(with.format, with.uid); known != nullptr)
        p->sidechainChannels = known->sidechainChannels;
    if (const auto* owner = findChannelOfPlugin(session_, plugin); owner != nullptr)
        markChain(owner->id);
    params_.erase(plugin.value);
    editors_.erase(plugin.value);
    editorOverride_.erase(plugin.value);
    gestures_.erase(std::remove_if(gestures_.begin(), gestures_.end(),
                                   [plugin](const ParamAddress& a) { return a.plugin == plugin; }),
                    gestures_.end());
    refresh(false);
    notifyPlugin(plugin);
    return CommandResult::Ok;
}
} // namespace backlinedsp::ui

// ---- Miniaturas e instancia (WS-073) -------------------------------------------------------------------------------

namespace backlinedsp::ui
{
namespace
{
/// Imagen de ejemplo 4:3 en RGBA crudo, determinista por (plugin, revisión): degradado diagonal, una caja oscura y
/// cinco "perillas". Sin recursos de terceros ni códec.
std::vector<std::uint8_t> sampleRgba(std::uint32_t plugin, std::uint64_t revision, int width, int height)
{
    std::vector<std::uint8_t> out(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4U);
    const double hue = std::fmod(static_cast<double>(plugin) * 0.17 + static_cast<double>(revision % 7) * 0.05, 1.0);
    const auto channel = [&](double phase) { return 0.25 + 0.55 * (0.5 + 0.5 * std::sin(6.2831853 * (hue + phase))); };
    const double r0 = channel(0.0), g0 = channel(0.33), b0 = channel(0.66);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
        {
            const double t = (static_cast<double>(x) / width + static_cast<double>(y) / height) * 0.5;
            double r = r0 * (1.0 - t) + 0.12 * t, g = g0 * (1.0 - t) + 0.14 * t, b = b0 * (1.0 - t) + 0.2 * t;
            const bool inBox = x > width / 10 && x < width * 9 / 10 && y > height / 6 && y < height * 5 / 6;
            if (inBox)
            {
                r = 0.08;
                g = 0.09;
                b = 0.11;
                const int knob = (x - width / 10) * 5 / std::max(1, width * 8 / 10);
                const int cx = width / 10 + (knob * 2 + 1) * width * 8 / 100;
                const int cy = height / 2 + ((knob * 7) % 3 - 1) * height / 10;
                if ((x - cx) * (x - cx) + (y - cy) * (y - cy) < (height / 11 + 1) * (height / 11 + 1))
                {
                    r = 0.92;
                    g = 0.92;
                    b = 0.9;
                }
            }
            auto* p =
                &out[(static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) *
                     4U];
            p[0] = static_cast<std::uint8_t>(std::clamp(r, 0.0, 1.0) * 255.0);
            p[1] = static_cast<std::uint8_t>(std::clamp(g, 0.0, 1.0) * 255.0);
            p[2] = static_cast<std::uint8_t>(std::clamp(b, 0.0, 1.0) * 255.0);
            p[3] = 255;
        }
    return out;
}
} // namespace

CommandResult MockEngine::requestThumbnail(PluginId plugin, int maxWidth)
{
    if (findPlugin(session_, plugin) == nullptr)
        return CommandResult::NotFound;
    ++thumbnailRequests_;
    thumbnailRequestedPlugins_.push_back(plugin);
    lastThumbnailWidth_ = maxWidth;
    auto payload = std::make_shared<ThumbnailPayload>();
    payload->maxWidth = maxWidth;
    const auto it = thumbRevisions_.find(plugin.value);
    if (it == thumbRevisions_.end() || it->second == 0)
        payload->none = true;
    else
    {
        payload->revision = it->second;
        payload->width = std::clamp(maxWidth, 32, 128);
        payload->height = payload->width * 3 / 4;
        payload->live = true;
        payload->mime = ThumbnailPayload::kMimeRgba;
        payload->bytes = sampleRgba(plugin.value, it->second, payload->width, payload->height);
    }
    thumbPayloads_[plugin.value] = std::move(payload);
    RackChange change;
    change.thumbnails.push_back(plugin);
    notify(change);
    return CommandResult::Ok;
}

std::shared_ptr<const ThumbnailPayload> MockEngine::thumbnailPayload(PluginId plugin) const
{
    const auto it = thumbPayloads_.find(plugin.value);
    return it == thumbPayloads_.end() ? nullptr : it->second;
}

void MockEngine::setThumbnail(PluginId plugin, bool present)
{
    thumbRevisions_[plugin.value] = present ? ++nextThumbRevision_ : 0;
    refresh(false);
}

namespace
{
std::string catalogKey(const PluginRef& plugin)
{
    return std::string(toString(plugin.format)) + ":" + plugin.uid;
}
} // namespace

std::uint64_t MockEngine::catalogThumbnailRevision(const PluginRef& plugin) const
{
    const auto it = catalogThumbRevisions_.find(catalogKey(plugin));
    return it == catalogThumbRevisions_.end() ? 0 : it->second;
}

CommandResult MockEngine::requestCatalogThumbnail(const PluginRef& plugin, int maxWidth)
{
    if (library_.find(plugin.format, plugin.uid) == nullptr)
        return CommandResult::NotFound;
    const auto key = catalogKey(plugin);
    ++catalogThumbRequests_;
    ++catalogThumbRequestsByKey_[key];
    auto payload = std::make_shared<ThumbnailPayload>();
    payload->maxWidth = maxWidth;
    const auto revision = catalogThumbnailRevision(plugin);
    if (revision == 0)
        payload->none = true;
    else
    {
        payload->revision = revision;
        payload->width = std::clamp(maxWidth, 32, 128);
        payload->height = payload->width * 3 / 4;
        payload->live = false;
        payload->mime = ThumbnailPayload::kMimeRgba;
        payload->bytes = sampleRgba(static_cast<std::uint32_t>(std::hash<std::string>{}(key) % 997U), revision,
                                    payload->width, payload->height);
    }
    catalogThumbPayloads_[key] = std::move(payload);
    library_.notifyChanged();
    return CommandResult::Ok;
}

std::shared_ptr<const ThumbnailPayload> MockEngine::catalogThumbnail(const PluginRef& plugin) const
{
    const auto it = catalogThumbPayloads_.find(catalogKey(plugin));
    return it == catalogThumbPayloads_.end() ? nullptr : it->second;
}

void MockEngine::setCatalogThumbnail(const PluginRef& plugin, bool present)
{
    catalogThumbRevisions_[catalogKey(plugin)] = present ? ++nextThumbRevision_ : 0;
    library_.notifyChanged();
}

int MockEngine::catalogThumbnailRequestsFor(const PluginRef& plugin) const
{
    const auto it = catalogThumbRequestsByKey_.find(catalogKey(plugin));
    return it == catalogThumbRequestsByKey_.end() ? 0 : it->second;
}

void MockEngine::setSlotInstance(PluginId plugin, SlotInstance instance)
{
    instances_[plugin.value] = instance;
    refresh(false);
}

void MockEngine::setSlotMissing(PluginId plugin, bool missing)
{
    if (auto* p = findPlugin(session_, plugin); p != nullptr)
    {
        p->missing = missing;
        if (const auto* owner = findChannelOfPlugin(session_, plugin); owner != nullptr)
            markChain(owner->id);
    }
    refresh(false);
}

void MockEngine::setNonFiniteBlocks(PluginId plugin, int blocks)
{
    nonFinite_[plugin.value] = std::max(0, blocks);
    refresh(false);
}
} // namespace backlinedsp::ui
