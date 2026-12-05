#pragma once

// WS-260 (e2): módulo de prueba `test.probe` del enchufe del motor. Configurable (resultado de start(), que lance, un
// hilo que encola tareas con postToMain) y con un registro compartido de cada enganche y del hilo que lo ejecutó. Lo
// amplían e3 (órdenes) y e4 (observadores y ajuste del recall: TestObserverModule y TestShaperModule, aparte, para que
// los módulos de e2 y e3 sigan sin esas interfaces). Sólo para tests y para backlinedsp-ws260-module-host.

#include "backlinedsp/edition/EngineExtension.h"
#include "backlinedsp/edition/ModuleRegistry.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace backlinedsp::testing
{
/// Un enganche ejecutado: módulo, enganche y el hilo en el que corrió. @thread any @owner valor
struct HookEntry
{
    std::string module;
    /// "start", "stop", "task", "handle", "allowedInShow" (e3); "sessionLoaded", "sessionSaved:<ruta>",
    /// "snapshotRecalled:<id>", "showMode:<0|1>", "cut", "shape" (e4)
    std::string hook;
    std::thread::id thread;
    int serial = 0;     ///< número de instancia del módulo (crece con cada módulo construido)
    std::string detail; ///< e4: `activeSnapshot` visto en snapshotRecalled, el JSON del corte en cut
};

/// Registro protegido, compartido por los módulos de un caso. @thread any @owner shared_ptr
class ProbeLog
{
public:
    void add(std::string module, std::string hook, int serial, std::string detail = {})
    {
        const std::lock_guard lock(mutex_);
        entries_.push_back({std::move(module), std::move(hook), std::this_thread::get_id(), serial, std::move(detail)});
    }

    /// e4: los enganches de `module` en orden, separados por ", " (sin `detail`).
    std::string hooks(const std::string& module) const
    {
        std::string text;
        for (const auto& entry : entries())
            if (entry.module == module)
                text += (text.empty() ? "" : ", ") + entry.hook;
        return text;
    }

    /// e4: «módulo:enganche» de todos los módulos en orden, separados por "; ".
    std::string allHooks() const
    {
        std::string text;
        for (const auto& entry : entries())
            text += (text.empty() ? "" : "; ") + entry.module + ":" + entry.hook;
        return text;
    }

    std::vector<HookEntry> entries() const
    {
        const std::lock_guard lock(mutex_);
        return entries_;
    }

    /// Los enganches `hook` de `module` (todos si `module` está vacío). Texto: «módulo:enganche» en orden.
    std::string sequence() const
    {
        std::string text;
        for (const auto& entry : entries())
            if (entry.hook == "start" || entry.hook == "stop")
                text += entry.hook + ":" + entry.module + ";";
        return text;
    }

    int count(const std::string& hook, const std::string& module = {}) const
    {
        int total = 0;
        for (const auto& entry : entries())
            if (entry.hook == hook && (module.empty() || entry.module == module))
                ++total;
        return total;
    }

    int nextSerial()
    {
        return ++serial_;
    }

    /// Lo que un módulo vio dentro de start(): el nombre de la sesión y si `engine.json` ya existía (aún no hay
    /// servidor). @thread any @owner valor
    struct StartInfo
    {
        std::string module;
        std::string sessionName;
        bool engineJson = true;
    };

    void addStartInfo(StartInfo info)
    {
        const std::lock_guard lock(mutex_);
        startInfos_.push_back(std::move(info));
    }

    std::vector<StartInfo> startInfos() const
    {
        const std::lock_guard lock(mutex_);
        return startInfos_;
    }

    /// El anfitrión de cada módulo (válido hasta que el motor se para; sólo para llamar a postToMain o, desde una
    /// tarea de main, al resto). nullptr si el módulo no arrancó nunca.
    void setHost(const std::string& module, EngineModuleHost* host)
    {
        const std::lock_guard lock(mutex_);
        hosts_[module] = host;
    }

    EngineModuleHost* host(const std::string& module) const
    {
        const std::lock_guard lock(mutex_);
        const auto found = hosts_.find(module);
        return found == hosts_.end() ? nullptr : found->second;
    }

private:
    mutable std::mutex mutex_;
    std::vector<HookEntry> entries_;
    std::vector<StartInfo> startInfos_;
    std::map<std::string, EngineModuleHost*> hosts_;
    std::atomic<int> serial_{0};
};

/// Cómo se comporta un módulo de prueba. @thread any @owner valor
struct ProbeOptions
{
    std::string id = "test.probe";
    bool startResult = true;       ///< lo que devuelve start()
    bool startThrows = false;      ///< start() lanza std::runtime_error("probe start")
    bool stopThrows = false;       ///< stop() lanza (después de anotarse)
    std::string initialState;      ///< si no está vacío, start() lo publica con publishState()
    int tickMs = 0;                ///< > 0: un hilo encola una tarea cada tickMs ms
    bool spam = false;             ///< true: el hilo encola sin pausa
    bool joinInDestructor = false; ///< el hilo se une en el destructor y no en stop() (comprueba el descarte tras stop)
    /// Se llama dentro de start() con el anfitrión (para publicar o avisar desde ahí).
    std::function<void(EngineModuleHost&)> onStart;
};

/// Módulo sin órdenes (no implementa ProtocolExtension): su prefijo no se atiende (WS-260 e3). @thread main
/// @owner ModuleRegistry @blocking no
class TestPlainModule final : public EngineModule
{
public:
    explicit TestPlainModule(std::string id) : id_(std::move(id))
    {
    }

    std::string_view id() const noexcept override
    {
        return id_;
    }

    bool start(EngineModuleHost&) override
    {
        return true;
    }

    void stop() override
    {
    }

private:
    std::string id_;
};

/// Módulo de prueba. Anota start(), stop() y las tareas que encola, y recuerda lo que vio al arrancar. Atiende las
/// órdenes `<id>.echo`, `.fail`, `.coreError`, `.noCode`, `.edit`, `.publish`, `.throw`, `.throwInt`, `.badData` y
/// `.badDetails` (WS-260 e3) y `.code` (e4: falla con el código que traiga `{"code":"…"}`); `allowedInShow` sólo
/// permite `.echo` y `.publish`, y lanza con `.showThrow` (e4).
/// @thread main (start/stop/órdenes) @owner ModuleRegistry @blocking sí (une su hilo)
class TestProbeModule : public EngineModule, public ProtocolExtension
{
public:
    TestProbeModule(ProbeOptions options, std::shared_ptr<ProbeLog> log)
        : options_(std::move(options)), log_(std::move(log)), serial_(log_->nextSerial())
    {
    }

    ~TestProbeModule() override
    {
        joinThread();
    }

    std::string_view id() const noexcept override
    {
        return options_.id;
    }

    bool start(EngineModuleHost& host) override
    {
        host_ = &host;
        log_->add(options_.id, "start", serial_);
        std::error_code ec;
        log_->addStartInfo(
            {options_.id, host.session().name, std::filesystem::exists(host.userDataDirectory() / "engine.json", ec)});
        log_->setHost(options_.id, &host);
        if (options_.startThrows)
            throw std::runtime_error("probe start");
        if (!options_.initialState.empty())
            host.publishState(options_.initialState);
        if (options_.onStart)
            options_.onStart(host);
        if (options_.startResult && (options_.tickMs > 0 || options_.spam))
            thread_ = std::thread(
                [this]
                {
                    while (!stopFlag_)
                    {
                        host_->postToMain([log = log_, id = options_.id, serial = serial_]
                                          { log->add(id, "task", serial); });
                        if (!options_.spam)
                            std::this_thread::sleep_for(std::chrono::milliseconds(options_.tickMs));
                        else
                            std::this_thread::sleep_for(std::chrono::microseconds(20));
                    }
                });
        return options_.startResult;
    }

    void stop() override
    {
        log_->add(options_.id, "stop", serial_);
        if (!options_.joinInDestructor)
            joinThread();
        if (options_.stopThrows)
            throw std::runtime_error("probe stop");
    }

    bool allowedInShow(std::string_view type) const override
    {
        log_->add(options_.id, "allowedInShow", serial_);
        if (type == options_.id + ".showThrow") // e4: el motor responde `internal` y anota `module.failed`
            throw std::runtime_error("probe allowedInShow");
        return type == options_.id + ".echo" || type == options_.id + ".publish";
    }

    ExtensionResult handle(std::string_view type, std::string_view jsonData, const ExtensionCaller& caller) override
    {
        log_->add(options_.id, "handle", serial_);
        const std::string command(type.substr(options_.id.size() + 1));
        ExtensionResult result;
        if (command == "echo")
        {
            result.data = "{\"caller\":{\"clientId\":" + std::to_string(caller.clientId) + ",\"kind\":\"" +
                          std::string(toString(caller.kind)) + "\",\"localUi\":" + (caller.localUi ? "true" : "false") +
                          "},\"data\":" + std::string(jsonData) + "}";
        }
        else if (command == "fail")
        {
            result.ok = false;
            result.errorCode = options_.id + ".failed";
            result.message = "La orden de prueba falla a propósito";
            result.errorDetails = "{\"reason\":\"demo\",\"n\":2}";
        }
        else if (command == "coreError")
        {
            result.ok = false;
            result.errorCode = "notFound.snapshot";
            result.message = "No existe el snapshot";
        }
        else if (command == "noCode")
            result.ok = false;
        else if (command == "publish")
            host_->publishState("{\"published\":" + std::to_string(++published_) + "}");
        else if (command == "throw")
            throw std::runtime_error("probe handle");
        else if (command == "throwInt")
            throw 42;
        else if (command == "badData")
            result.data = "[1,2]";
        else if (command == "badDetails")
        {
            result.ok = false;
            result.errorCode = options_.id + ".failed";
            result.errorDetails = "no es json";
        }
        else if (command == "code") // e4: `{"code":"<texto>"}` tal como lo deja el códec (compacto)
        {
            result.ok = false;
            result.errorCode = stringField(jsonData, "code");
            result.message = "Código de prueba";
        }
        return result;
    }

    /// Valor de texto de `"key":"…"` en un JSON compacto sin escapes (lo justo para el módulo de prueba).
    static std::string stringField(std::string_view jsonData, std::string_view key)
    {
        const std::string marker = "\"" + std::string(key) + "\":\"";
        const auto begin = jsonData.find(marker);
        if (begin == std::string_view::npos)
            return {};
        const auto from = begin + marker.size();
        const auto end = jsonData.find('"', from);
        return end == std::string_view::npos ? std::string{} : std::string(jsonData.substr(from, end - from));
    }

    EngineModuleHost* host() const noexcept
    {
        return host_;
    }

    int serial() const noexcept
    {
        return serial_;
    }

private:
    void joinThread()
    {
        stopFlag_ = true;
        if (thread_.joinable())
            thread_.join();
    }

    ProbeOptions options_;
    std::shared_ptr<ProbeLog> log_;
    int serial_ = 0;
    EngineModuleHost* host_ = nullptr;
    int published_ = 0; ///< sólo se toca en main (órdenes)
    std::atomic<bool> stopFlag_{false};
    std::thread thread_;

protected:
    /// Para los módulos de e4 que derivan de éste. @thread main
    ProbeLog& probeLog() const noexcept
    {
        return *log_;
    }
    const std::string& probeId() const noexcept
    {
        return options_.id;
    }
};

// --- WS-260 (e4): observadores y ajuste del recall ---

/// Texto UTF-8 de una ruta con barras normales (el mismo en el módulo y en el test). @thread any
inline std::string pathText(const std::filesystem::path& file)
{
    const auto text = file.generic_u8string();
    return {text.begin(), text.end()};
}

/// `test.probe` que además observa el motor: anota cada enganche de EngineObserver (con su hilo) en el registro.
/// @thread main @owner ModuleRegistry @blocking no
class TestObserverModule : public TestProbeModule, public EngineObserver
{
public:
    using TestProbeModule::TestProbeModule;

    void onSessionLoaded() override
    {
        probeLog().add(probeId(), "sessionLoaded", serial(), host() != nullptr ? host()->session().name : "");
    }

    void onSessionSaved(const std::filesystem::path& file) override
    {
        probeLog().add(probeId(), "sessionSaved:" + pathText(file), serial());
    }

    void onSnapshotRecalled(SnapshotId id) override
    {
        const auto& active = host()->session().activeSnapshot;
        probeLog().add(probeId(), "snapshotRecalled:" + toString(id), serial(), active ? toString(*active) : "none");
    }

    void onShowMode(bool on) override
    {
        probeLog().add(probeId(), std::string("showMode:") + (on ? "1" : "0"), serial());
    }

    void onCut(std::string_view entryJson) override
    {
        probeLog().add(probeId(), "cut", serial(), std::string(entryJson));
    }
};

/// Cómo ajusta los recalls TestShaperModule. @thread any @owner valor
struct ShapeOptions
{
    std::vector<ChannelId> dropChannels;
    std::vector<NodeId> dropSends;
    std::vector<PluginId> dropPlugins;
    std::vector<ParamAddress> dropParams;
    /// Lo que no se puede hacer (el motor recalla el original): añadir un canal, cambiar una ganancia o un parámetro,
    /// añadir un parámetro, cambiar el nombre, cambiar el orden de los canales o lanzar. Ronda 2 (hallazgo 1 del QA):
    /// uno por cada campo que compara isRecallSubset; cada uno cambia la PRIMERA entrada de su lista (la lista no puede
    /// estar vacía: si lo está, el ajuste no cambia nada y el test lo nota porque no hay rechazo).
    enum class Fault
    {
        None,
        AddChannel,
        ChangeGain,
        ChangeParam,
        AddParam,
        Rename,
        Reorder,
        Throw,
        // --- ronda 2 ---
        ChangeMute,               ///< `mute` del primer canal
        ChangeChannelUnknown,     ///< `unknown` del primer canal
        ChangeBypass,             ///< `bypass` del primer plugin
        ChangePluginUnknown,      ///< `unknown` del primer plugin
        AddSend,                  ///< un envío que el snapshot no tiene
        ChangeSendGain,           ///< `gainDb` del primer envío
        ChangeSendMute,           ///< `mute` del primer envío
        ChangeSendUnknown,        ///< `unknown` del primer envío
        ChangeColor,              ///< `color` del snapshot
        ChangeKeyTrigger,         ///< `keyTrigger` del snapshot
        ChangeTrigger,            ///< `trigger` (Program Change) del snapshot
        ChangeUnknown,            ///< `unknown` del snapshot
        ChangeUnknownScope,       ///< `unknownScope` del snapshot
        ChangeTriggerUnknown,     ///< `triggerUnknown` del snapshot
        ChangeTriggerMidiUnknown, ///< `triggerMidiUnknown` del snapshot
        ChangeTriggerForeignMidi  ///< `triggerForeignMidi` del snapshot
    } fault = Fault::None;
};

/// Otro texto (vacío <-> un objeto JSON pequeño): siempre distinto del de partida. @thread any
inline void toggleText(std::string& text)
{
    text = text.empty() ? std::string(R"({"x-ws260e4":1})") : std::string{};
}

/// `test.probe` que observa y además ajusta los recalls según ShapeOptions (anota "shape" con su hilo).
/// @thread main @owner ModuleRegistry @blocking no
class TestShaperModule : public TestObserverModule, public RecallShaper
{
public:
    TestShaperModule(ProbeOptions options, std::shared_ptr<ProbeLog> log, ShapeOptions shapeOptions)
        : TestObserverModule(std::move(options), std::move(log)), shape_(std::move(shapeOptions))
    {
    }

    void shape(const SessionModel& session, Snapshot& recall) override
    {
        (void)session;
        probeLog().add(probeId(), "shape", serial());
        const auto has = [](const auto& list, const auto& value)
        { return std::find(list.begin(), list.end(), value) != list.end(); };
        std::erase_if(recall.channels, [&](const SnapshotChannel& c) { return has(shape_.dropChannels, c.channel); });
        std::erase_if(recall.sends, [&](const SnapshotSend& s) { return has(shape_.dropSends, s.node); });
        std::erase_if(recall.plugins, [&](const SnapshotPlugin& p) { return has(shape_.dropPlugins, p.plugin); });
        for (auto& plugin : recall.plugins)
            std::erase_if(plugin.params, [&](const SnapshotParam& p)
                          { return has(shape_.dropParams, ParamAddress{plugin.plugin, p.id}); });
        switch (shape_.fault)
        {
        case ShapeOptions::Fault::None:
            break;
        case ShapeOptions::Fault::AddChannel:
            recall.channels.push_back({ChannelId{99}, -6.0f, false, {}});
            break;
        case ShapeOptions::Fault::ChangeGain:
            if (!recall.channels.empty())
                recall.channels.front().gainDb += 1.0f;
            break;
        case ShapeOptions::Fault::ChangeParam:
            for (auto& plugin : recall.plugins)
                if (!plugin.params.empty())
                {
                    plugin.params.front().value = plugin.params.front().value > 0.5f ? 0.0f : 1.0f;
                    break;
                }
            break;
        case ShapeOptions::Fault::AddParam:
            if (!recall.plugins.empty())
                recall.plugins.front().params.push_back({ParamId{424242}, 0.5f});
            break;
        case ShapeOptions::Fault::Rename:
            recall.name += " (ajustado)";
            break;
        case ShapeOptions::Fault::Reorder:
            std::reverse(recall.channels.begin(), recall.channels.end());
            break;
        case ShapeOptions::Fault::Throw:
            recall.channels.clear(); // a medias: el motor descarta la copia entera
            throw std::runtime_error("probe shape");
        // --- ronda 2: un campo cada vez ---
        case ShapeOptions::Fault::ChangeMute:
            if (!recall.channels.empty())
                recall.channels.front().mute = !recall.channels.front().mute;
            break;
        case ShapeOptions::Fault::ChangeChannelUnknown:
            if (!recall.channels.empty())
                toggleText(recall.channels.front().unknown);
            break;
        case ShapeOptions::Fault::ChangeBypass:
            if (!recall.plugins.empty())
                recall.plugins.front().bypass = !recall.plugins.front().bypass;
            break;
        case ShapeOptions::Fault::ChangePluginUnknown:
            if (!recall.plugins.empty())
                toggleText(recall.plugins.front().unknown);
            break;
        case ShapeOptions::Fault::AddSend:
            recall.sends.push_back({makeNodeId(NodeSpace::Host, 99), -3.0f, false, {}});
            break;
        case ShapeOptions::Fault::ChangeSendGain:
            if (!recall.sends.empty())
                recall.sends.front().gainDb += 1.0f;
            break;
        case ShapeOptions::Fault::ChangeSendMute:
            if (!recall.sends.empty())
                recall.sends.front().mute = !recall.sends.front().mute;
            break;
        case ShapeOptions::Fault::ChangeSendUnknown:
            if (!recall.sends.empty())
                toggleText(recall.sends.front().unknown);
            break;
        case ShapeOptions::Fault::ChangeColor:
            recall.color = recall.color.empty() ? "#123456" : "";
            break;
        case ShapeOptions::Fault::ChangeKeyTrigger:
            recall.keyTrigger = recall.keyTrigger.empty() ? "F9" : "";
            break;
        case ShapeOptions::Fault::ChangeTrigger:
            if (recall.trigger)
                recall.trigger->program = (recall.trigger->program + 1) % 128;
            else
                recall.trigger = MidiProgramChange{1, 5};
            break;
        case ShapeOptions::Fault::ChangeUnknown:
            toggleText(recall.unknown);
            break;
        case ShapeOptions::Fault::ChangeUnknownScope:
            if (recall.unknownScope)
                recall.unknownScope.reset();
            else
                recall.unknownScope = "ws260e4";
            break;
        case ShapeOptions::Fault::ChangeTriggerUnknown:
            toggleText(recall.triggerUnknown);
            break;
        case ShapeOptions::Fault::ChangeTriggerMidiUnknown:
            toggleText(recall.triggerMidiUnknown);
            break;
        case ShapeOptions::Fault::ChangeTriggerForeignMidi:
            toggleText(recall.triggerForeignMidi);
            break;
        }
    }

private:
    ShapeOptions shape_;
};
// --- fin WS-260 (e4) ---
} // namespace backlinedsp::testing
