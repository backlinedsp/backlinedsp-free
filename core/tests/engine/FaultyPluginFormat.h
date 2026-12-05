#pragma once

// WS-264 (a): plugin de prueba con fallos programables, sacado del ThrowingPlugin de WS-260 e4 (Ws260e4ObserverTests).
// Formato LV2 de prueba sin JUCE, inyectable con EngineOptions::pluginFormats y la caché del catálogo
// (writeFaultyCatalog, patrón de Ws179PanicMeasureTests.cpp). Un parámetro ("Nivel", id 1, 0,2 por defecto). Cada
// operación del plugin que el motor llama en main puede lanzar según el FaultPlan compartido; `find` es la costura del
// lado del host (el envoltorio, no el plugin) para probar la barrera por orden (capa 2). process() deja pasar el audio
// y sólo adopta los eventos del recall. Es una HostedPluginInstance para que el host de editores llegue a
// createEditorSurface sin abrir ninguna ventana (lanza antes de crear nada). Sólo para tests.
// WS-271 (a1): `latency` (lo que devuelve latencySamples()) y la llegada asíncrona de un AUv3 (`asyncInstantiate`,
// `asyncWithoutInstance` y FaultyFormat::deliverArrivals()). Todo apagado por defecto: sin armarlo, nada cambia.
// WS-274: `echoRecall` (el eco de un recall con origen Snapshot, como JucePluginInstance::applyRecall) y una segunda
// descripción, «Faulty B» (faultyDescriptionB), para sustituir un plugin por otro. También apagado por defecto.
// WS-275: `findCalls` cuenta las llamadas a ParameterModel::find (sólo cuenta; no cambia nada).
// WS-271 (b): `measureEditor` (medir el editor en frío; lanza o no mide), `getState` (lanza) y `getStateDelayMs`
// (tarda). También apagados por defecto.

#include "backlinedsp/params/ParameterModel.h"
#include "backlinedsp/plugins/PluginFormat.h"
#include "backlinedsp/plugins/PluginInstance.h"
#include "backlinedsp/plugins/PluginScanner.h" // PluginCatalog (FaultyCatalog, ronda 2)
#include "plugins/HostedPluginInstance.h"
#include "plugins/PluginCatalogImpl.h"
#include "plugins/ScanProtocol.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace backlinedsp::testing
{
inline constexpr std::string_view kFaultyUid = "ws264.faulty";
inline constexpr float kFaultyDefault = 0.2f; ///< valor por defecto del único parámetro
/// WS-271: error de una llegada asíncrona sin instancia, con el prefijo que pone el cargador de JUCE
/// (JucePluginFormats.cpp) y que el motor quita del texto.
inline constexpr std::string_view kFaultyAsyncError = "plugin.loadFailed: ws271 async";
inline constexpr std::string_view kFaultyUidB = "ws264.faulty.b"; ///< WS-274: «Faulty B», el mismo parámetro

/// Qué lanza el plugin de prueba. Cada contador: > 0 = lanza esas veces; < 0 = lanza siempre; 0 = no lanza. Lo
/// comparten el test y todas las instancias. @thread main (el test arma; el motor llama) salvo `processedValue` (audio)
struct FaultPlan
{
    std::atomic<int> valueToText{0};
    std::atomic<float> valueToTextOnly{-1.0f}; ///< sólo para este valor normalizado; < 0 = cualquiera
    std::atomic<int> setValue{0};
    std::atomic<int> setState{0};
    std::atomic<int> prepare{0};
    std::atomic<int> prepareSkips{0};        ///< ronda 2: prepare() deja pasar tantas llamadas antes de lanzar
    std::atomic<bool> prepareRejects{false}; ///< prepare() devuelve false (el fallo de siempre, para comparar)
    /// WS-268: prepare() devuelve false con esta frecuencia de muestreo (0 = ninguna): falla al abrir el dispositivo a
    /// esa tasa y vuelve a preparar con otra.
    std::atomic<double> rejectSampleRate{0.0};
    std::atomic<int> releaseThrows{0}; ///< WS-268: release() lanza (al soltar el renderer o al volver a preparar)
    std::atomic<int> instantiate{0};
    std::atomic<int> hasEditor{0};
    std::atomic<bool> editorPresent{false}; ///< lo que contesta hasEditor() si no lanza
    std::atomic<int> createEditor{0};       ///< createEditorSurface()
    std::atomic<int> events{0};             ///< dispatchPendingEvents()
    std::atomic<int> gesture{0};
    /// Parte b: costura del host. setEventListener(nullptr), que AudioHost::retire() llama al retirar la instancia,
    /// lanza (en una instancia real es código del envoltorio): retire() se corta con la instancia aún en el grafo.
    std::atomic<int> listenerThrows{0};
    /// Costura del host (capa 2): find() lanza tras dejar pasar `findSkips` llamadas desde que se arma.
    std::atomic<int> find{0};
    std::atomic<int> findSkips{0};
    // --- WS-271 (a1) ---
    std::atomic<int> latency{0}; ///< lo que devuelve latencySamples() (en muestras; 0 por defecto)
    /// instantiate() no llama a `done` dentro de la llamada: guarda la entrega y el test la hace en main con
    /// FaultyFormat::deliverArrivals(), después de que instantiate() haya vuelto (la llegada asíncrona de un AUv3).
    std::atomic<bool> asyncInstantiate{false};
    /// La entrega asíncrona llega sin instancia y con el error kFaultyAsyncError.
    std::atomic<bool> asyncWithoutInstance{false};
    // --- WS-274 ---
    /// process() deja el valor de cada evento de recall en un hueco atómico de la instancia y el siguiente
    /// takeUpdates() lo entrega con origen Snapshot: el eco que hace el envoltorio de un plugin real
    /// (JucePluginInstance::applyRecall, ClapPluginInstance) y que AudioHost::flushParamUpdates lee después.
    std::atomic<bool> echoRecall{false};
    /// WS-275: llamadas a find() de cualquier instancia (main). Para medir el trabajo del motor por pump.
    std::atomic<int> findCalls{0};
    // --- WS-271 (b) ---
    /// measureEditor() (medir el editor en frío, sin ventana) lanza: la operación `editor` de WS-264. Sin armar, no
    /// mide (nullopt con `stats.error`) y no crea ningún editor.
    std::atomic<int> measureEditor{0};
    std::atomic<int> getState{0}; ///< getState() lanza: el motor lo cuenta como «no entregó su estado»
    std::atomic<int> getStateDelayMs{
        0}; ///< getState() tarda esto (dormir en main) antes de devolver: `plugin.slowState`

    /// Cambio del propio plugin: el próximo takeUpdates() lo entrega con origen Plugin (y fija el valor).
    std::atomic<bool> pluginChangePending{false};
    std::atomic<float> pluginChangeValue{0.0f};

    // --- Observación ---
    std::atomic<float> processedValue{-1.0f}; ///< último valor adoptado en process() (hilo de audio)
    std::atomic<float> lastSetValue{-1.0f};   ///< ronda 2: último valor que setValue() aplicó (main)
    std::atomic<int> thrown{0};               ///< excepciones lanzadas en total
    std::atomic<int> instancesCreated{0};

    /// ¿Lanza esta vez? Consume una unidad si el contador es positivo. @thread any
    static bool take(std::atomic<int>& counter) noexcept
    {
        int current = counter.load();
        while (current != 0)
        {
            if (current < 0)
                return true;
            if (counter.compare_exchange_weak(current, current - 1))
                return true;
        }
        return false;
    }

    /// Lanza `what` si `counter` lo pide. @thread main
    void maybeThrow(std::atomic<int>& counter, const char* what)
    {
        if (take(counter))
        {
            thrown.fetch_add(1);
            throw std::runtime_error(what);
        }
    }
};

/// Texto que da el plugin cuando no lanza: "80 %" (distinto del de reserva del motor, "0.800").
inline std::string faultyText(float normalized)
{
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.0f %%", static_cast<double>(normalized) * 100.0);
    return buffer;
}

class FaultyParameterModel final : public ParameterModel
{
public:
    explicit FaultyParameterModel(std::shared_ptr<FaultPlan> plan) : plan_(std::move(plan))
    {
        info_.id = ParamId{1};
        info_.name = "Nivel";
        info_.defaultValue = kFaultyDefault;
        info_.flags = ParamFlags::Automatable; // sin esto no entra en la proyección ni en el recall
    }

    std::size_t size() const override
    {
        return 1;
    }
    const ParamInfo& info(ParamIndex) const override
    {
        return info_;
    }
    std::optional<ParamIndex> find(ParamId id) const override
    {
        plan_->findCalls.fetch_add(1, std::memory_order_relaxed); // WS-275
        if (plan_->find.load() != 0)
        {
            if (plan_->findSkips.load() > 0)
                plan_->findSkips.fetch_sub(1);
            else
                plan_->maybeThrow(plan_->find, "ws264 find (host)");
        }
        return id == info_.id ? std::optional<ParamIndex>(ParamIndex{0}) : std::nullopt;
    }
    float value(ParamIndex) const noexcept override
    {
        return value_.load(std::memory_order_relaxed);
    }
    void setValue(ParamIndex, float normalized, ChangeSource) override
    {
        plan_->maybeThrow(plan_->setValue, "ws264 setValue");
        value_.store(std::clamp(normalized, 0.0f, 1.0f), std::memory_order_relaxed);
        plan_->lastSetValue.store(std::clamp(normalized, 0.0f, 1.0f));
    }
    void gesture(ParamIndex, GesturePhase, ChangeSource) override
    {
        plan_->maybeThrow(plan_->gesture, "ws264 gesture");
    }
    std::string valueToText(ParamIndex, float normalized) const override
    {
        const float only = plan_->valueToTextOnly.load();
        if (only < 0.0f || normalized == only)
            plan_->maybeThrow(plan_->valueToText, "ws264 valueToText");
        return faultyText(normalized);
    }
    std::optional<float> textToValue(ParamIndex, std::string_view) const override
    {
        return std::nullopt;
    }
    std::size_t takeUpdates(std::span<ParamUpdate> out) override
    {
        std::size_t count = 0;
        // WS-274: primero el eco del recall que tomó el audio (origen Snapshot), después el cambio del propio plugin.
        if (count < out.size() && echoPending_.exchange(false, std::memory_order_acquire))
            out[count++] =
                ParamUpdate{ParamIndex{0}, echoValue_.load(std::memory_order_relaxed), ChangeSource::Snapshot, false};
        if (count < out.size() && plan_->pluginChangePending.exchange(false))
        {
            const float changed = plan_->pluginChangeValue.load();
            value_.store(changed, std::memory_order_relaxed);
            out[count++] = ParamUpdate{ParamIndex{0}, changed, ChangeSource::Plugin, false};
        }
        return count;
    }
    std::uint32_t layoutRevision() const noexcept override
    {
        return 0;
    }

    /// @thread audio (sin asignar ni bloquear)
    void adoptRecall(float normalized) noexcept
    {
        value_.store(normalized, std::memory_order_relaxed);
        plan_->processedValue.store(normalized, std::memory_order_relaxed);
    }

    /// WS-274: con `echoRecall`, el eco del valor de un evento de recall para el siguiente takeUpdates() (el último del
    /// bloque gana; sólo hay un parámetro). @thread audio (sólo atómicos, sin asignar ni bloquear)
    void echoRecall(float normalized) noexcept
    {
        echoValue_.store(normalized, std::memory_order_relaxed);
        echoPending_.store(true, std::memory_order_release);
    }

private:
    std::shared_ptr<FaultPlan> plan_;
    ParamInfo info_;
    std::atomic<float> value_{kFaultyDefault};
    std::atomic<float> echoValue_{0.0f};   ///< WS-274
    std::atomic<bool> echoPending_{false}; ///< WS-274
};

class FaultyPlugin final : public plugins_detail::HostedPluginInstance
{
public:
    FaultyPlugin(PluginDescription description, std::shared_ptr<FaultPlan> plan)
        : description_(std::move(description)), plan_(plan), parameters_(std::move(plan))
    {
    }

    // --- PluginInstance ---
    const PluginDescription& description() const noexcept override
    {
        return description_;
    }
    ParameterModel& parameters() noexcept override
    {
        return parameters_;
    }
    bool prepare(const ProcessSetup& setup) override
    {
        // `prepareSkips` deja pasar llamadas tanto a la excepción como al rechazo (WS-268: falla al abrir el
        // dispositivo y no al crear la instancia).
        if ((plan_->prepare.load() != 0 || plan_->prepareRejects.load()) && plan_->prepareSkips.load() > 0)
            plan_->prepareSkips.fetch_sub(1);
        else
        {
            plan_->maybeThrow(plan_->prepare, "ws264 prepare");
            if (plan_->prepareRejects.load())
                return false;
        }
        if (const double rejected = plan_->rejectSampleRate.load(); rejected > 0.0 && setup.sampleRate == rejected)
            return false;
        setup_ = setup;
        prepared_ = true;
        return true;
    }
    void release() override
    {
        plan_->maybeThrow(plan_->releaseThrows, "ws264 release");
        prepared_ = false;
    }
    void process(AudioBlock&, std::span<const ParamEvent> recallEvents) noexcept override
    {
        const bool echo = plan_->echoRecall.load(std::memory_order_relaxed); // WS-274
        for (const auto& event : recallEvents)
        {
            parameters_.adoptRecall(event.value);
            if (echo)
                parameters_.echoRecall(event.value);
        }
    }
    int latencySamples() const noexcept override
    {
        return plan_->latency.load(std::memory_order_relaxed); // WS-271: 0 salvo que el test la arme
    }
    /// El estado es el valor del parámetro en texto ("0.600000").
    std::optional<PluginState> getState() override
    {
        if (const int delay = plan_->getStateDelayMs.load(); delay > 0) // WS-271 (b)
            std::this_thread::sleep_for(std::chrono::milliseconds(delay));
        plan_->maybeThrow(plan_->getState, "ws271 getState");
        const auto text = std::to_string(parameters_.value(ParamIndex{0}));
        PluginState state;
        state.codec = "ws264";
        for (const char c : text)
            state.data.push_back(static_cast<std::byte>(c));
        return state;
    }
    bool setState(const PluginState& state) override
    {
        plan_->maybeThrow(plan_->setState, "ws264 setState");
        if (state.codec != "ws264")
            return false;
        std::string text;
        for (const auto b : state.data)
            text.push_back(static_cast<char>(b));
        parameters_.adoptRecall(std::stof(text));
        return true;
    }
    bool hasEditor() const override
    {
        plan_->maybeThrow(plan_->hasEditor, "ws264 hasEditor");
        return plan_->editorPresent.load();
    }

    // --- HostedPluginInstance ---
    double tailSeconds() const noexcept override
    {
        return 0.0;
    }
    void setEventListener(plugins_detail::PluginEventListener* listener) override
    {
        if (listener == nullptr)
            plan_->maybeThrow(plan_->listenerThrows, "ws264 setEventListener (host)");
    }
    void dispatchPendingEvents() override
    {
        plan_->maybeThrow(plan_->events, "ws264 events");
    }
    bool isPrepared() const noexcept override
    {
        return prepared_;
    }
    ProcessSetup currentSetup() const override
    {
        return setup_;
    }
    std::int64_t lastStateCallMicros() const noexcept override
    {
        return 0;
    }
    /// WS-271 (b): medir el editor en frío. Lanza si el test lo arma; si no, no mide (nunca crea un editor ni una
    /// ventana).
    std::optional<EditorSize> measureEditor(plugins_detail::EditorMeasureStats& stats) override
    {
        plan_->maybeThrow(plan_->measureEditor, "ws271 measureEditor");
        stats.error = "el plugin de prueba no tiene ventanas";
        return std::nullopt;
    }
    /// Nunca crea una ventana: lanza (si se pide) o contesta que no pudo, antes de crear nada.
    std::unique_ptr<plugins_detail::EditorSurface> createEditorSurface(const plugins_detail::EditorSurfaceOptions&,
                                                                       plugins_detail::EditorSurfaceClient&,
                                                                       std::string& error) override
    {
        plan_->maybeThrow(plan_->createEditor, "ws264 createEditorSurface");
        error = "el plugin de prueba no tiene ventanas";
        return nullptr;
    }

private:
    PluginDescription description_;
    std::shared_ptr<FaultPlan> plan_;
    FaultyParameterModel parameters_;
    ProcessSetup setup_;
    bool prepared_ = false;
};

class FaultyFormat final : public PluginFormat
{
public:
    explicit FaultyFormat(std::shared_ptr<FaultPlan> plan) : plan_(std::move(plan))
    {
    }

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
        plan_->maybeThrow(plan_->instantiate, "ws264 instantiate");
        if (plan_->asyncInstantiate.load()) // WS-271: la entrega llega después, con deliverArrivals()
        {
            pending_.push_back({description, std::move(done)});
            return;
        }
        plan_->instancesCreated.fetch_add(1);
        done(std::make_unique<FaultyPlugin>(description, plan_), {});
    }

    /// WS-271: entrega las creaciones guardadas en modo asíncrono (la instancia o, con `asyncWithoutInstance`, el error
    /// kFaultyAsyncError), como un AUv3 que resuelve más tarde. Devuelve cuántas entregó. @thread main
    std::size_t deliverArrivals()
    {
        auto pending = std::move(pending_);
        pending_.clear();
        for (auto& arrival : pending)
        {
            if (plan_->asyncWithoutInstance.load())
                arrival.done(nullptr, std::string(kFaultyAsyncError));
            else
            {
                plan_->instancesCreated.fetch_add(1);
                arrival.done(std::make_unique<FaultyPlugin>(arrival.description, plan_), {});
            }
        }
        return pending.size();
    }

private:
    struct PendingArrival
    {
        PluginDescription description;
        InstantiateCallback done;
    };

    std::shared_ptr<FaultPlan> plan_;
    std::vector<PendingArrival> pending_; ///< WS-271: entregas asíncronas aún sin hacer
};

inline PluginDescription faultyDescription()
{
    PluginDescription description;
    description.ref.format = PluginFormatId::Lv2;
    description.ref.uid = std::string(kFaultyUid);
    description.ref.name = "Faulty";
    description.ref.vendor = "BacklineDSP";
    description.numInputs = 2;
    description.numOutputs = 2;
    return description;
}

/// WS-274: otro plugin del mismo formato («Faulty B», otro uid) con la misma tabla de un parámetro: FaultyFormat crea
/// instancias de cualquier descripción. Para sustituir un plugin por otro (`plugin.replace`).
inline PluginDescription faultyDescriptionB()
{
    PluginDescription description = faultyDescription();
    description.ref.uid = std::string(kFaultyUidB);
    description.ref.name = "Faulty B";
    return description;
}

/// Ronda 2 (H3): catálogo en memoria para un AudioHost de prueba con una costura del host. Armado con armAfterNext(),
/// find() lanza una vez en la primera consulta que llega DESPUÉS de que el formato cree la siguiente instancia: en un
/// `plugin.load` es la de AudioHost::annotatePluginLoad, con la sesión ya cambiada (instantiate() consulta el catálogo
/// antes de crear la instancia y reconcile() no lo vuelve a consultar). @thread main
class FaultyCatalog final : public PluginCatalog
{
public:
    explicit FaultyCatalog(std::shared_ptr<FaultPlan> plan) : plan_(std::move(plan))
    {
    }

    void armAfterNext()
    {
        armedAt_ = plan_->instancesCreated.load();
    }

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
        if (armedAt_ >= 0 && plan_->instancesCreated.load() > armedAt_)
        {
            armedAt_ = -1;
            ++threw;
            throw std::runtime_error("ws264 catalog find (host)");
        }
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

    std::vector<PluginDescription> entries;
    mutable int threw = 0;

private:
    std::shared_ptr<FaultPlan> plan_;
    mutable int armedAt_ = -1;
};

/// La caché del catálogo en `<datos>/plugins` con el plugin de prueba (sin escanear nada).
inline void writeFaultyCatalog(const std::filesystem::path& data)
{
    scan_detail::CatalogImpl catalog(data / "plugins");
    REQUIRE(catalog.load());
    const auto file = data / "fake-plugins" / "ws264.lv2";
    std::filesystem::create_directories(file.parent_path());
    std::ofstream(file) << "ws264";
    catalog.store(file, scan_detail::fileSignature(file), {faultyDescription()});
    REQUIRE(catalog.save());
}

/// El modelo de sesión del plugin de prueba con id `id` y el parámetro a `value`.
inline PluginModel faultyPluginModel(std::uint32_t id, float value = kFaultyDefault)
{
    PluginModel plugin;
    plugin.id = PluginId{id};
    plugin.ref = faultyDescription().ref;
    plugin.label = "Faulty";
    ParamProjection level;
    level.id = ParamId{1};
    level.name = "Nivel";
    level.value = value;
    level.text = faultyText(value);
    plugin.params = {level};
    return plugin;
}
} // namespace backlinedsp::testing
