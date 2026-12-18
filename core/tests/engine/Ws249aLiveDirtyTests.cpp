// Tests de WS-249 (a), CA-a5: `session.dirty` tambien para lo que se cambia SOLO dentro de la caratula de un plugin
// (su estado interno: un preset, una muestra) y que nadie notifica al motor. Motor real con audio simulado y el
// TestPlugin, sin ventanas: la opcion `liveDirtyOpenEditors` hace de host de editores (dice que plugins tienen la
// caratula «abierta») y `liveDirtyObserver` deja ver cada pasada de la comprobacion. Todo lo que toca al plugin de
// prueba corre en main (`onMain`), nunca en el hilo del guion. La carpeta de datos y las sesiones viven DENTRO de
// build/tmp-ws-249a. Nombres de TEST_CASE en ASCII.

#include "../plugins/TestPlugin.h"
#include "../protocol/ProtocolTestSupport.h"
#include "../support/ScopedTestThread.h"
#include "Ws056Support.h"
#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/engine/Engine.h"
#include "backlinedsp/protocol/Codec.h"
#include "backlinedsp/session/SessionIo.h"
#include "plugins/PluginCatalogImpl.h"
#include "plugins/ScanProtocol.h"
#include "protocol/EngineClient.h"
#include "protocol/Env.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

namespace
{
using SteadyClock = std::chrono::steady_clock;

struct Scratch
{
    Scratch()
    {
        static std::atomic<int> counter{0};
        path = fs::path(BACKLINEDSP_TEST_SCRATCH_249A) /
               ("d" + std::to_string(SteadyClock::now().time_since_epoch().count()) + "-" + std::to_string(counter++));
        fs::create_directories(path / "data");
        previous = getEnv("BACKLINEDSP_DATA_DIR");
        setEnv("BACKLINEDSP_DATA_DIR", (path / "data").string());
    }
    ~Scratch()
    {
        if (previous.empty())
            unsetEnv("BACKLINEDSP_DATA_DIR");
        else
            setEnv("BACKLINEDSP_DATA_DIR", previous);
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    Scratch(const Scratch&) = delete;
    Scratch& operator=(const Scratch&) = delete;
    std::string previous;
    fs::path path;
};

/// Motor real (EngineImpl) con audio simulado y el TestPlugin sobre `file`. El hilo del test es main. Con
/// `fakeEditors`, la lista de caratulas abiertas la da el propio test (`openEditor`/`closeEditors`); sin el, la del
/// host de editores (vacia: los tests no abren ventanas). `configure` (WS-254) retoca las opciones antes de crear el
/// motor (p. ej. el autoguardado).
class LiveEngine
{
public:
    LiveEngine(const Scratch& scratch, const fs::path& file, bool fakeEditors,
               const test::TestPlugin::Options& pluginOptions = {}, int deviceChannels = 2,
               const std::function<void(EngineOptions&)>& configure = {})
        : pluginOptions_(pluginOptions)
    {
        {
            scan_detail::CatalogImpl catalog(scratch.path / "data" / "plugins");
            REQUIRE(catalog.load());
            const auto plugin = scratch.path / "fake-plugins" / "WS TestPlugin.vst3";
            fs::create_directories(plugin.parent_path());
            std::ofstream(plugin) << "ws249a";
            catalog.store(plugin, scan_detail::fileSignature(plugin), {test::testPluginDescription()});
            REQUIRE(catalog.save());
        }
        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = file;
        options.firstPort = testing::testPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.recoverAutosave = false;
        options.reopenLastSession = false;
        options.autosave = false;
        if (fakeEditors)
            options.liveDirtyOpenEditors = [this] { return openEditors_; }; // main
        options.liveDirtyObserver = [this](const LiveDirtyPass& pass)       // main
        {
            std::lock_guard lock(passesMutex_);
            passes_.push_back({pass, SteadyClock::now()});
        };
        options.midiInbox = inbox;
        options.limits = EditionLimits{};
        options.remoteUiDirectory = fs::path{};
        options.audio = EngineAudioMode::Device;
        options.audioEngineFactory = [deviceChannels]
        {
            audio_detail::SimulatedAudioOptions sim;
            sim.inputs = deviceChannels;
            sim.outputs = deviceChannels;
            sim.realtime = true;
            return audio_detail::createSimulatedAudioEngine(sim);
        };
        options.pluginFormats = [this]
        {
            std::vector<std::unique_ptr<PluginFormat>> formats;
            auto format = std::make_unique<test::TestPluginFormat>(PluginFormatId::Vst3, pluginOptions_);
            format_ = format.get();
            formats.push_back(std::move(format));
            return formats;
        };
        if (configure)
            configure(options);
        engine = createEngine(options);
        const auto started = engine->start();
        REQUIRE(started.ok);
        port = started.port;
        const auto discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());
        token = discovery->token;
    }

    ~LiveEngine()
    {
        if (engine)
            engine->stop();
    }
    LiveEngine(const LiveEngine&) = delete;
    LiveEngine& operator=(const LiveEngine&) = delete;

    /// Bombea main (y sus tareas) hasta que `script` acabe en su hilo (o `limit`).
    void run(const std::function<void()>& script, std::chrono::seconds limit = 40s)
    {
        std::atomic<bool> done{false};
        test::ScopedTestThread client(
            [&]
            {
                script();
                done = true;
            });
        const auto deadline = SteadyClock::now() + limit;
        while (!done && SteadyClock::now() < deadline)
        {
            if (pumpSamples != nullptr) // coste de cada vuelta de main (medida del coste de la comprobacion)
            {
                const auto before = SteadyClock::now();
                engine->pump();
                const auto after = SteadyClock::now();
                pumpSamples->push_back({before, std::chrono::duration<double, std::milli>(after - before).count()});
            }
            else
                engine->pump();
            drainMainTasks();
            juce.runFor(1);
        }
    }

    /// Desde el hilo del guion: ejecuta `task` en main (entre dos vueltas de pump) y espera a que acabe.
    bool onMain(std::function<void()> task)
    {
        auto done = std::make_shared<std::promise<void>>();
        auto future = done->get_future();
        {
            std::lock_guard lock(tasksMutex_);
            tasks_.push_back(
                [task = std::move(task), done]
                {
                    task();
                    done->set_value();
                });
        }
        return future.wait_for(10s) == std::future_status::ready;
    }

    /// Desde el hilo del guion: «abre» la caratula de `id`; `onOpen` corre en main en el mismo momento (lo que el
    /// plugin hace al abrirla).
    bool openEditor(PluginId id, std::function<void(test::TestPlugin&)> onOpen = {})
    {
        return onMain(
            [this, id, onOpen]
            {
                openEditors_.push_back(id);
                if (onOpen && plugin() != nullptr)
                    onOpen(*plugin());
            });
    }

    /// Desde el hilo del guion: «cierra» todas las caratulas (WS-254); con `onClose`, que corre en main justo antes, lo
    /// ultimo que se toca en ella.
    bool closeEditors(std::function<void(test::TestPlugin&)> onClose = {})
    {
        return onMain(
            [this, onClose]
            {
                if (onClose && plugin() != nullptr)
                    onClose(*plugin());
                openEditors_.clear();
            });
    }

    /// Desde el hilo del guion: cambia el estado interno del plugin (en main), como un preset elegido en su caratula.
    bool setNotes(const std::string& text)
    {
        return onMain(
            [this, text]
            {
                if (plugin() != nullptr)
                    plugin()->notes = text;
            });
    }

    test::TestPlugin* plugin() const
    {
        return format_ != nullptr ? format_->lastCreated : nullptr;
    }

    struct Recorded
    {
        LiveDirtyPass pass;
        SteadyClock::time_point at;
    };

    /// Pasadas de la comprobacion hasta ahora (cualquier hilo).
    std::vector<Recorded> passes() const
    {
        std::lock_guard lock(passesMutex_);
        return passes_;
    }

    /// Espera (hilo del guion) a que la caratula de `id` tenga referencia; false si no llega en `limit`.
    bool waitArmed(PluginId id, std::chrono::milliseconds limit = 8000ms) const
    {
        const auto deadline = SteadyClock::now() + limit;
        while (SteadyClock::now() < deadline)
        {
            for (const auto& r : passes())
                if (r.pass.plugin == id && r.pass.armedNow)
                    return true;
            std::this_thread::sleep_for(50ms);
        }
        return false;
    }

    audio_detail::ScopedJuceRuntime juce;

    /// Una vuelta de `engine->pump()` (hilo de main) y lo que tardo.
    struct PumpSample
    {
        SteadyClock::time_point at;
        double ms = 0.0;
    };
    std::vector<PumpSample>* pumpSamples = nullptr; ///< si no es nulo, `run` anota cada vuelta

private:
    void drainMainTasks()
    {
        std::vector<std::function<void()>> tasks;
        {
            std::lock_guard lock(tasksMutex_);
            tasks.swap(tasks_);
        }
        for (auto& task : tasks)
            task();
    }

    test::TestPlugin::Options pluginOptions_;
    test::TestPluginFormat* format_ = nullptr;
    std::vector<PluginId> openEditors_; ///< sólo main
    mutable std::mutex passesMutex_;
    std::vector<Recorded> passes_;
    std::mutex tasksMutex_;
    std::vector<std::function<void()>> tasks_;

public:
    std::shared_ptr<MidiInbox> inbox = std::make_shared<MidiInbox>(64);
    std::unique_ptr<Engine> engine;
    std::uint16_t port = 0;
    std::string token;
};

bool connect(EngineClient& client, const LiveEngine& e)
{
    EngineClient::Options o;
    o.port = e.port;
    o.token = e.token;
    o.kind = ClientKind::Remote;
    o.name = "ws249a-live";
    return client.connect(o, 5s);
}

bool call(EngineClient& client, const Command& command)
{
    const auto id = client.sendCommand(command);
    const auto result = client.waitForResult(id, nullptr, 10s);
    return result.has_value() && result->ok;
}

/// `state.session.dirty` ahora.
bool dirtyNow(EngineClient& client)
{
    std::vector<ServerMessage> seen;
    const auto id = client.sendCommand(StateGet{});
    if (!client.waitForResult(id, &seen, 10s))
        return false;
    for (const auto& message : seen)
        if (const auto* full = std::get_if<StateFull>(&message))
            return nlohmann::json::parse(full->state).at("session").at("dirty").get<bool>();
    return false;
}

/// Segundos hasta que `dirty` pasa a true (mirando cada 100 ms), o -1 si no pasa en `limit`.
double secondsUntilDirty(EngineClient& client, std::chrono::seconds limit = 6s)
{
    const auto start = SteadyClock::now();
    while (SteadyClock::now() - start < limit)
    {
        if (dirtyNow(client))
            return std::chrono::duration<double>(SteadyClock::now() - start).count();
        std::this_thread::sleep_for(100ms);
    }
    return -1.0;
}

/// ¿Sigue limpia durante `span`? (mirando cada 150 ms)
bool staysClean(EngineClient& client, std::chrono::seconds span)
{
    const auto start = SteadyClock::now();
    while (SteadyClock::now() - start < span)
    {
        if (dirtyNow(client))
            return false;
        std::this_thread::sleep_for(150ms);
    }
    return true;
}

bool waitPluginReady(const LiveEngine& e)
{
    const auto deadline = SteadyClock::now() + 15s;
    while (e.plugin() == nullptr && SteadyClock::now() < deadline)
        std::this_thread::sleep_for(20ms);
    std::this_thread::sleep_for(700ms);
    return e.plugin() != nullptr;
}

/// Sesion de partida: un canal con el TestPlugin cargado, guardada a mano (con el estado capturado).
void makeSessionWithPlugin(const Scratch& scratch, const fs::path& file)
{
    SessionModel session;
    session.id = "ws249a-live";
    session.name = "WS-249";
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
    REQUIRE(saveSessionFile(file, session, false).ok);
    LiveEngine e(scratch, file, false);
    bool ok = false;
    e.run(
        [&]
        {
            EngineClient client;
            if (!connect(client, e))
                return;
            ok = call(client, PluginLoad{ChannelId{1}, std::nullopt, test::testPluginDescription().ref}) &&
                 waitPluginReady(e) && call(client, SessionSave{});
        });
    REQUIRE(ok);
}

constexpr PluginId kPlugin{1};
} // namespace

TEST_CASE("ws249a live dirty: a change made only inside a plugin's own editor makes the session dirty",
          "[ws249a][live][dirty]")
{
    Scratch scratch;
    const auto file = scratch.path / "con plugin.backline";
    makeSessionWithPlugin(scratch, file);
    LiveEngine e(scratch, file, true);
    bool cleanBefore = false;
    bool armed = false;
    double armedAfter = -1.0;
    double seconds = -1.0;
    e.run(
        [&]
        {
            EngineClient client;
            if (!connect(client, e) || !waitPluginReady(e))
                return;
            cleanBefore = !dirtyNow(client);
            const auto opened = SteadyClock::now();
            if (!e.openEditor(kPlugin))
                return;
            armed = e.waitArmed(kPlugin);
            armedAfter = std::chrono::duration<double>(SteadyClock::now() - opened).count();
            // Como elegir un preset en la caratula: cambia `notes` (estado que no es un parametro) y nadie avisa.
            if (armed && e.setNotes("preset elegido en la caratula"))
                seconds = secondsUntilDirty(client);
        });
    CHECK(cleanBefore); // recien abierta, sin tocar: limpia
    std::cout << "[ws249a] referencia fijada " << armedAfter << " s despues de abrir la caratula; dirty tras un cambio "
              << "silencioso dentro de la caratula: " << seconds << " s" << std::endl;
    CHECK(armed);
    CHECK(armedAfter < 4.0);
    CHECK(seconds >= 0.0);
    CHECK(seconds < 3.0);
}

TEST_CASE("ws249a live dirty: an untouched session with an open editor stays clean", "[ws249a][live][dirty]")
{
    Scratch scratch;
    const auto file = scratch.path / "con plugin.backline";
    makeSessionWithPlugin(scratch, file);
    LiveEngine e(scratch, file, true);
    bool stayedClean = false;
    e.run(
        [&]
        {
            EngineClient client;
            if (!connect(client, e) || !waitPluginReady(e) || !e.openEditor(kPlugin))
                return;
            stayedClean = staysClean(client, 5s);
        });
    CHECK(stayedClean);
    const auto passes = e.passes();
    CHECK(passes.size() >= 3); // la comprobacion corrio (1 s tras abrir y despues cada ~1 s)
    CHECK(std::all_of(passes.begin(), passes.end(),
                      [](const LiveEngine::Recorded& r) { return r.pass.plugin == kPlugin && !r.pass.failed; }));
}

TEST_CASE("ws249a live dirty: without an open editor the engine does not compare plugin states",
          "[ws249a][live][dirty]")
{
    Scratch scratch;
    const auto file = scratch.path / "con plugin.backline";
    makeSessionWithPlugin(scratch, file);
    LiveEngine e(scratch, file, false); // la lista real del host de editores: ninguna caratula abierta
    bool cleanBefore = false;
    double seconds = 0.0;
    e.run(
        [&]
        {
            EngineClient client;
            if (!connect(client, e) || !waitPluginReady(e))
                return;
            cleanBefore = !dirtyNow(client);
            if (e.setNotes("preset elegido en la caratula"))
                seconds = secondsUntilDirty(client, 5s);
        });
    CHECK(cleanBefore);
    CHECK(seconds < 0.0);      // sin caratula abierta no hay comprobacion periodica (el cierre sigue: WS-233)
    CHECK(e.passes().empty()); // ni un solo getState de la comprobacion
}

TEST_CASE("ws249a live dirty: a plugin that changes its state when its editor opens leaves a clean session clean",
          "[ws249a][live][dirty]")
{
    Scratch scratch;
    const auto file = scratch.path / "con plugin.backline";
    makeSessionWithPlugin(scratch, file);
    LiveEngine e(scratch, file, true);
    bool stayedClean = false;
    double seconds = -1.0;
    e.run(
        [&]
        {
            EngineClient client;
            if (!connect(client, e) || !waitPluginReady(e) || dirtyNow(client))
                return;
            // Como algunos plugins reales: al abrir la caratula guardan en su estado la pestana o el tamano, y poco
            // despues (un temporizador suyo) algo mas. Nadie lo notifica.
            if (!e.openEditor(kPlugin, [](test::TestPlugin& p) { p.notes = "caratula abierta: pestana EQ"; }))
                return;
            std::this_thread::sleep_for(400ms);
            e.setNotes("caratula abierta: pestana EQ, 1200x800");
            std::this_thread::sleep_for(1200ms); // despues de la primera muestra (1 s tras verla abierta)
            e.setNotes("caratula abierta: pestana EQ, 1200x800, analizador listo");
            stayedClean = staysClean(client, 5s);
            // Y despues un cambio de verdad (el usuario elige un preset) si la ensucia.
            if (stayedClean && e.setNotes("preset elegido en la caratula"))
                seconds = secondsUntilDirty(client);
        });
    CHECK(stayedClean);
    const auto passes = e.passes();
    // La comprobacion vio el estado moverse mientras esperaba a que se estabilizara, y no lo conto como cambio.
    CHECK(std::any_of(passes.begin(), passes.end(),
                      [](const LiveEngine::Recorded& r) { return !r.pass.armed && r.pass.changed; }));
    CHECK(std::any_of(passes.begin(), passes.end(), [](const LiveEngine::Recorded& r) { return r.pass.armedNow; }));
    std::cout << "[ws249a] plugin que cambia su estado al abrir la caratula: sigue limpia " << stayedClean
              << "; despues, un cambio de verdad pone dirty en " << seconds << " s" << std::endl;
    CHECK(seconds >= 0.0);
    CHECK(seconds < 3.0);
}

TEST_CASE("ws249a live dirty: the reference is renewed after saving", "[ws249a][live][dirty]")
{
    Scratch scratch;
    const auto file = scratch.path / "con plugin.backline";
    makeSessionWithPlugin(scratch, file);
    LiveEngine e(scratch, file, true);
    double first = -1.0;
    bool savedClean = false;
    bool stayedClean = false;
    double second = -1.0;
    std::string stoppedAt; // WS-366: dónde se cortó el recorrido, para que un fallo diga por qué
    e.run(
        [&]
        {
            EngineClient client;
            if (!connect(client, e))
                return void(stoppedAt = "no se pudo conectar el cliente al motor");
            if (!waitPluginReady(e) || !e.openEditor(kPlugin) || !e.waitArmed(kPlugin))
                return void(stoppedAt = "el plugin no llegó a estar listo con la carátula abierta");
            if (!e.setNotes("cambio 1"))
                return void(stoppedAt = "no se pudo aplicar «cambio 1»");
            first = secondsUntilDirty(client);
            if (first < 0.0)
                return void(stoppedAt = "la sesión no se marcó como modificada tras «cambio 1» (6 s)");
            if (!call(client, SessionSave{}))
                return void(stoppedAt = "el guardado (session.save) falló o no respondió");
            savedClean = !dirtyNow(client);
            // Con la referencia vieja (la de antes de «cambio 1») la siguiente pasada la volveria a ensuciar.
            stayedClean = staysClean(client, 4s);
            if (!e.setNotes("cambio 2"))
                return void(stoppedAt = "no se pudo aplicar «cambio 2»");
            second = secondsUntilDirty(client);
        },
        60s);
    if (!stoppedAt.empty())
        std::cout << "[ws249a] recorrido interrumpido: " << stoppedAt << std::endl;
    INFO("recorrido interrumpido: " << (stoppedAt.empty() ? "no" : stoppedAt));
    std::cout << "[ws249a] referencia tras guardar: dirty en " << first << " s; guardada y limpia " << savedClean
              << "; 4 s despues sigue limpia " << stayedClean << "; otro cambio, dirty en " << second << " s"
              << std::endl;
    CHECK(first >= 0.0);
    CHECK(first < 3.0);
    CHECK(savedClean);
    CHECK(stayedClean);
    CHECK(second >= 0.0);
    CHECK(second < 3.0);
}

// --- coste de la comprobacion (condicion 5 de la QA; acotado por el audio-engineer) ----------------------------------
//
// Mide, con el motor real y audio simulado, lo que ocupa main cada pasada de la comprobacion (el observador da lo que
// tardo: getState del plugin con la caratula abierta + comparacion) con UNA caratula abierta, y la vuelta de `pump()`
// por ventanas de 1,5 s CON la caratula abierta y SIN ninguna (para comparar con la medida de antes, que tomaba el
// maximo de `pump()` por ventana). Presupuesto: mediana <= 2 ms y maximo <= 10 ms por pasada. Los cortes de audio del
// historial (`audio.xrunLog`) se situan respecto a las pasadas para ver si alguno coincide con una. Solo con
// WS_249A_COST=1 (dura unos minutos).

namespace
{
struct CostRun
{
    std::vector<double> windowMaxMs; ///< maximo de `pump()` en cada ventana de 1,5 s
    std::vector<double> allMs;
    std::vector<double> passMs; ///< lo que tardo cada pasada de la comprobacion
    std::size_t passBytes = 0;
    std::int64_t nextInMs = 0;
    std::size_t dirtyPasses = 0;
    std::uint64_t xrunsBefore = 0;
    std::uint64_t xrunsAfter = 0;
    bool dirtyBefore = true;
    bool dirtyAfter = true;
    std::uintmax_t sessionBytes = 0;
    double pumpsPerSecond = 0.0;
    double totalMsPerSecond = 0.0; ///< tiempo de main dentro de `pump()` por segundo
    double passMsPerSecond = 0.0;  ///< tiempo de main en pasadas de la comprobacion por segundo
    std::vector<std::pair<double, double>>
        topSpikes; ///< (ms desde el inicio, duracion en ms) de las 8 vueltas mas largas
    /// Un corte de audio (`audio.xrunLog`) dentro de la medida y su distancia a la pasada mas cercana.
    struct Cut
    {
        double atMs = 0.0; ///< desde el inicio de la medida
        std::string kind;
        double valueMs = 0.0;
        double nearestPassMs = -1.0; ///< -1 = no hubo pasadas
    };
    std::vector<Cut> cuts;
    std::size_t cutsNearPass = 0; ///< cortes a <= kNearPassMs de una pasada (contando lo que duro la pasada)
    bool clockAligned = false;    ///< se pudo situar el reloj del motor (pong.clockMs) en el de este proceso
};

/// Margen para decir que un corte de audio coincide con una pasada: el error al alinear los relojes (un ping) y la
/// resolucion de `atMs` (1 ms).
constexpr double kNearPassMs = 3.0;

/// Cero del reloj del motor (el de `pong.clockMs` y `atMs` de los cortes) en el reloj de este proceso: un ping.
std::optional<SteadyClock::time_point> engineClockZero(EngineClient& client)
{
    constexpr std::uint64_t seq = 249;
    const auto sent = SteadyClock::now();
    if (!client.send(Ping{seq}))
        return std::nullopt;
    while (SteadyClock::now() - sent < 5s)
        if (auto message = client.receive(1s))
            if (const auto* pong = std::get_if<Pong>(&*message); pong != nullptr && pong->seq == seq)
            {
                const auto received = SteadyClock::now();
                return sent + (received - sent) / 2 - std::chrono::milliseconds(pong->clockMs);
            }
    return std::nullopt;
}

/// Entradas del historial de cortes de audio (`audio.xrunLog` desde el principio).
nlohmann::json xrunLogNow(EngineClient& client)
{
    const auto id = client.sendCommand(AudioXrunLog{0});
    const auto result = client.waitForResult(id, nullptr, 10s);
    if (!result || !result->ok || result->data.empty())
        return nlohmann::json::array();
    return nlohmann::json::parse(result->data).value("entries", nlohmann::json::array());
}

double median(std::vector<double> values)
{
    if (values.empty())
        return 0.0;
    std::sort(values.begin(), values.end());
    const auto n = values.size();
    return n % 2 == 1 ? values[n / 2] : (values[n / 2 - 1] + values[n / 2]) / 2.0;
}

double maxOf(const std::vector<double>& values)
{
    return values.empty() ? 0.0 : *std::max_element(values.begin(), values.end());
}

std::uint64_t xrunTotalNow(EngineClient& client)
{
    std::vector<ServerMessage> seen;
    const auto id = client.sendCommand(StateGet{});
    if (!client.waitForResult(id, &seen, 10s))
        return 0;
    for (const auto& message : seen)
        if (const auto* full = std::get_if<StateFull>(&message))
            return nlohmann::json::parse(full->state)
                .at("engine")
                .at("audio")
                .at("xruns")
                .at("total")
                .get<std::uint64_t>();
    return 0;
}

bool allPluginsReady(EngineClient& client, int count)
{
    const auto deadline = SteadyClock::now() + 90s;
    while (SteadyClock::now() < deadline)
    {
        std::vector<ServerMessage> seen;
        const auto id = client.sendCommand(StateGet{});
        if (client.waitForResult(id, &seen, 10s))
            for (const auto& message : seen)
                if (const auto* full = std::get_if<StateFull>(&message))
                {
                    const auto doc = nlohmann::json::parse(full->state);
                    int ready = 0;
                    for (const auto& item : doc.at("plugins").items())
                        if (item.value().value("instance", "") == "ready")
                            ++ready;
                    if (ready == count)
                        return true;
                }
        std::this_thread::sleep_for(250ms);
    }
    return false;
}

/// `channels` canales x `perChannel` plugins de prueba, sin estado guardado.
void writeBigSession(const fs::path& file, int channels, int perChannel)
{
    SessionModel session;
    session.id = "ws249a-cost";
    session.name = "WS-249 coste";
    session.audio.sampleRate = 48000.0;
    session.audio.bufferSize = 64;
    session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
    session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
    const auto ref = test::testPluginDescription().ref;
    std::uint32_t plugin = 0;
    for (std::uint32_t ch = 1; ch <= static_cast<std::uint32_t>(channels); ++ch)
    {
        std::vector<std::uint32_t> chain;
        for (int k = 0; k < perChannel; ++k)
        {
            chain.push_back(++plugin);
            session.plugins.push_back(ws056::pluginModel(plugin, ref));
        }
        session.channels.push_back(ws056::channel(ch, {static_cast<int>(ch)}, {static_cast<int>(ch)}, chain));
    }
    session.nextId = {static_cast<std::uint32_t>(channels) + 1, plugin + 1, 1, 1};
    REQUIRE(saveSessionFile(file, session, false).ok);
}

struct CostConfig
{
    const char* label;
    int channels = 16;
    int perChannel = 4;
    test::TestPlugin::Options plugin;
    std::chrono::seconds withEditor{90};
    std::chrono::seconds withoutEditor{30}; ///< 0 = no se mide SIN caratula
    bool budget = true;                     ///< afirmar el presupuesto (mediana <= 2 ms, maximo <= 10 ms)
    bool dirtyFirst = false; ///< WS-254: modificar la sesion (nombre del canal 1) antes de abrir la caratula
};

/// Abre la sesion una vez y la guarda para que lleve el estado de cada plugin (linea base limpia).
void primeBigSession(const Scratch& scratch, const fs::path& file, const CostConfig& config)
{
    writeBigSession(file, config.channels, config.perChannel);
    LiveEngine e(scratch, file, false, config.plugin, 16);
    bool ok = false;
    e.run(
        [&]
        {
            EngineClient client;
            ok = connect(client, e) && allPluginsReady(client, config.channels * config.perChannel) &&
                 call(client, SessionSave{});
        },
        150s);
    REQUIRE(ok);
}

CostRun measureCost(const Scratch& scratch, const fs::path& file, bool editorOpen, const CostConfig& config,
                    std::chrono::seconds duration)
{
    CostRun run;
    run.sessionBytes = fs::file_size(file);
    LiveEngine e(scratch, file, true, config.plugin, 16);
    std::vector<LiveEngine::PumpSample> samples;
    e.pumpSamples = &samples;
    SteadyClock::time_point begin{};
    SteadyClock::time_point end{};
    std::optional<SteadyClock::time_point> engineZero;
    nlohmann::json cutLog = nlohmann::json::array();
    e.run(
        [&]
        {
            EngineClient client;
            if (!connect(client, e) || !allPluginsReady(client, config.channels * config.perChannel))
                return;
            std::this_thread::sleep_for(3s); // que acabe de cargar todo
            if (config.dirtyFirst)           // WS-254: la sesion ya modificada por otra via (no toca ningun plugin)
            {
                ChannelSet rename;
                rename.channelId = ChannelId{1};
                rename.name = "Canal 1 renombrado";
                if (!call(client, rename))
                    return;
            }
            run.dirtyBefore = dirtyNow(client);
            run.xrunsBefore = xrunTotalNow(client);
            if (editorOpen && !e.openEditor(kPlugin)) // UNA caratula abierta: la del primer plugin
                return;
            begin = SteadyClock::now();
            engineZero = engineClockZero(client);
            std::this_thread::sleep_for(duration);
            end = SteadyClock::now();
            run.xrunsAfter = xrunTotalNow(client);
            run.dirtyAfter = dirtyNow(client);
            cutLog = xrunLogNow(client);
        },
        duration + 200s);
    const auto windowMs = 1500.0;
    std::vector<double> maxima(static_cast<std::size_t>(static_cast<double>(duration.count()) * 1000.0 / windowMs),
                               0.0);
    std::size_t inside = 0;
    std::vector<std::pair<double, double>> all;
    double total = 0.0;
    for (const auto& sample : samples)
    {
        if (sample.at < begin || sample.at >= end)
            continue;
        ++inside;
        run.allMs.push_back(sample.ms);
        const auto index =
            static_cast<std::size_t>(std::chrono::duration<double, std::milli>(sample.at - begin).count() / windowMs);
        if (index < maxima.size())
            maxima[index] = std::max(maxima[index], sample.ms);
        all.emplace_back(std::chrono::duration<double, std::milli>(sample.at - begin).count(), sample.ms);
        total += sample.ms;
    }
    run.windowMaxMs = maxima;
    std::sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    all.resize(std::min<std::size_t>(all.size(), 8));
    run.topSpikes = all;
    run.totalMsPerSecond = total / static_cast<double>(duration.count());
    run.pumpsPerSecond = static_cast<double>(inside) / static_cast<double>(duration.count());
    double passTotal = 0.0;
    std::vector<std::pair<double, double>> passSpans; ///< (inicio, fin) de cada pasada, en ms desde `begin`
    const auto sinceBegin = [&](SteadyClock::time_point t)
    { return std::chrono::duration<double, std::milli>(t - begin).count(); };
    for (const auto& r : e.passes())
        if (r.at >= begin && r.at < end)
        {
            run.passMs.push_back(r.pass.ms);
            passTotal += r.pass.ms;
            run.passBytes = std::max(run.passBytes, r.pass.bytes);
            run.nextInMs = r.pass.nextInMs;
            if (r.pass.armed && r.pass.changed)
                ++run.dirtyPasses;
            passSpans.emplace_back(sinceBegin(r.at) - r.pass.ms, sinceBegin(r.at));
        }
    run.passMsPerSecond = passTotal / static_cast<double>(duration.count());
    // Cortes de audio dentro de la medida, situados respecto a las pasadas (¿coincide alguno con una?).
    run.clockAligned = engineZero.has_value();
    if (engineZero)
        for (const auto& entry : cutLog)
        {
            if (entry.value("type", "") != "cut")
                continue;
            const auto at = *engineZero + std::chrono::milliseconds(entry.value("atMs", std::uint64_t{0}));
            if (at < begin || at >= end)
                continue;
            CostRun::Cut cut;
            cut.atMs = sinceBegin(at);
            cut.kind = entry.value("kind", "");
            cut.valueMs = entry.value("valueMs", 0.0);
            for (const auto& [from, to] : passSpans)
            {
                const double distance = cut.atMs < from ? from - cut.atMs : (cut.atMs > to ? cut.atMs - to : 0.0);
                if (cut.nearestPassMs < 0.0 || distance < cut.nearestPassMs)
                    cut.nearestPassMs = distance;
            }
            if (cut.nearestPassMs >= 0.0 && cut.nearestPassMs <= kNearPassMs)
                ++run.cutsNearPass;
            run.cuts.push_back(cut);
        }
    return run;
}

void printCost(const std::string& label, const CostRun& run)
{
    std::cout << "[ws249a cost] " << label << ": sesion " << run.sessionBytes
              << " bytes; ventanas de 1,5 s: " << run.windowMaxMs.size() << "; pump() maximo por ventana: mediana "
              << median(run.windowMaxMs) << " ms, maximo " << maxOf(run.windowMaxMs)
              << " ms; pump() tipico (mediana de todas las vueltas) " << median(run.allMs) << " ms ("
              << run.pumpsPerSecond << " vueltas/s); main dentro de pump(): " << run.totalMsPerSecond
              << " ms por segundo; PASADAS de la comprobacion: " << run.passMs.size() << ", mediana "
              << median(run.passMs) << " ms, maximo " << maxOf(run.passMs) << " ms, estado del plugin " << run.passBytes
              << " bytes, siguiente pasada a los " << run.nextInMs << " ms, main en pasadas " << run.passMsPerSecond
              << " ms por segundo; dirty antes/despues " << run.dirtyBefore << "/" << run.dirtyAfter << "; xruns "
              << run.xrunsBefore << " -> " << run.xrunsAfter << "; las 8 vueltas mas largas (t en ms, duracion en ms):";
    for (const auto& spike : run.topSpikes)
        std::cout << " (" << static_cast<long>(spike.first) << ", " << spike.second << ")";
    std::cout << std::endl;
    std::cout << "[ws249a cost] " << label << ": cortes de audio en la medida: " << run.cuts.size()
              << (run.clockAligned ? "" : " (sin alinear el reloj del motor)") << "; a <= " << kNearPassMs
              << " ms de una pasada: " << run.cutsNearPass << "; detalle (t en ms, tipo, duracion en ms, distancia a "
              << "la pasada mas cercana en ms; -1 = sin pasadas):";
    for (const auto& cut : run.cuts)
        std::cout << " (" << static_cast<long>(cut.atMs) << ", " << cut.kind << ", " << cut.valueMs << ", "
                  << cut.nearestPassMs << ")";
    std::cout << std::endl;
}
} // namespace

TEST_CASE("ws249a cost: the live check with one editor open on 16 channels x 4 plugins", "[ws249a][cost]")
{
    if (getEnv("WS_249A_COST") != "1")
        SKIP("WS_249A_COST != 1: medida del coste desactivada");
    std::vector<CostConfig> configs;
    configs.push_back({"estado pequeno (parametros por defecto)"});
    {
        CostConfig big{"estado medio (1100 parametros extra por plugin; la sesion de 9,3 MB)"};
        big.plugin.extraParams = 1100;
        configs.push_back(big);
    }
    {
        CostConfig slow{"plugin lento (getState de 30 ms)"};
        slow.plugin.stateDelayMs = 30;
        slow.withEditor = 45s;
        slow.withoutEditor = 0s;
        slow.budget = false; // una pasada = un getState: no se puede partir; se afirma el espaciado
        configs.push_back(slow);
    }
    {
        CostConfig heavy{"estado grande (8 MB por plugin; 1 canal x 2 plugins)"};
        heavy.channels = 1;
        heavy.perChannel = 2;
        heavy.plugin.stateExtraBytes = 8 * 1024 * 1024;
        heavy.withEditor = 45s;
        heavy.withoutEditor = 0s;
        heavy.budget = false;
        configs.push_back(heavy);
    }
    for (const auto& config : configs)
    {
        Scratch scratch;
        const auto file = scratch.path / "grande.backline";
        primeBigSession(scratch, file, config);
        CostRun without;
        if (config.withoutEditor.count() > 0)
        {
            without = measureCost(scratch, file, false, config, config.withoutEditor);
            printCost(std::string(config.label) + " SIN caratula abierta", without);
            CHECK(without.passMs.empty()); // sin caratula, ni una pasada
        }
        const auto with = measureCost(scratch, file, true, config, config.withEditor);
        printCost(std::string(config.label) + " CON una caratula abierta", with);
        if (config.withoutEditor.count() > 0)
            std::cout << "[ws249a cost] " << config.label
                      << ": mediana CON - mediana SIN del maximo de pump() por ventana = "
                      << median(with.windowMaxMs) - median(without.windowMaxMs)
                      << " ms; main dentro de pump() (CON - SIN) = " << with.totalMsPerSecond - without.totalMsPerSecond
                      << " ms por segundo" << std::endl;
        INFO(config.label);
        CHECK_FALSE(with.dirtyBefore);
        CHECK_FALSE(with.dirtyAfter); // nadie toco nada: la comprobacion no debe ensuciar la sesion
        CHECK(with.dirtyPasses == 0);
        // El hilo de audio no se entera: en este portátil el audio simulado (64 muestras, 1,3 ms) tiene cortes sueltos
        // también SIN ninguna carátula abierta (ruido del equipo), así que no se exige cero cortes, sino que ninguno
        // coincida con una pasada de la comprobación.
        CHECK(with.clockAligned);
        CHECK(with.cutsNearPass == 0);
        CHECK(with.passMsPerSecond < 15.0); // < 1,5 % de main, sea cual sea el plugin
        if (config.budget)
        {
            CHECK(with.passMs.size() >= static_cast<std::size_t>(config.withEditor.count() * 8 / 10));
            CHECK(median(with.passMs) <= 2.0);
            CHECK(maxOf(with.passMs) <= 10.0);
        }
        else
        {
            CHECK_FALSE(with.passMs.empty());
            CHECK(with.nextInMs >= 1000);
        }
    }
}

// --- WS-254: lo cambiado SOLO en la caratula llega al autoguardado tambien con la sesion ya modificada --------------
//
// Antes, con `session.dirty` ya en true la comprobacion de la caratula dejaba de correr y el autoguardado solo pedia su
// estado a los plugins marcados, asi que un cambio posterior hecho solo dentro de la caratula no llegaba al
// autoguardado (se perdia en una recuperacion tras un cierre forzado). Motor real con audio simulado, el TestPlugin,
// caratulas «abiertas» por la opcion `liveDirtyOpenEditors` y el autoguardado de verdad cada segundo en la carpeta de
// datos del test (dentro de build/tmp-ws-249a).

namespace
{
/// Estado del plugin `kPlugin` (sus bytes) en el autoguardado mas reciente de la carpeta de datos; nullopt si aun no
/// hay ninguno legible. Solo `<id>.backline` y `<id>.activo.backline` (ni `.descartado` ni `.meta.json`).
std::optional<std::string> autosavedPluginState(const Scratch& scratch)
{
    const auto dir = scratch.path / "data" / "Autosave";
    std::error_code ec;
    std::optional<fs::path> newest;
    fs::file_time_type newestTime{};
    for (const auto& entry : fs::directory_iterator(dir, ec))
    {
        if (!entry.is_regular_file(ec) || entry.path().extension() != ".backline")
            continue;
        const auto time = fs::last_write_time(entry.path(), ec);
        if (!newest || time > newestTime)
        {
            newest = entry.path();
            newestTime = time;
        }
    }
    if (!newest)
        return std::nullopt;
    const auto loaded = loadSessionFile(*newest);
    if (!loaded.session)
        return std::nullopt; // lo esta escribiendo el hilo Disk: se vuelve a mirar
    for (const auto& plugin : loaded.session->plugins)
        if (plugin.id == kPlugin && plugin.state)
            return std::string(reinterpret_cast<const char*>(plugin.state->data.data()), plugin.state->data.size());
    return std::string();
}

/// Nombre del canal 1 en el autoguardado mas reciente ("" si no hay).
std::string autosavedChannelName(const Scratch& scratch)
{
    const auto dir = scratch.path / "data" / "Autosave";
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(dir, ec))
        if (entry.is_regular_file(ec) && entry.path().extension() == ".backline")
            if (const auto loaded = loadSessionFile(entry.path()); loaded.session && !loaded.session->channels.empty())
                return loaded.session->channels.front().name;
    return {};
}

/// Segundos hasta que el autoguardado lleva `text` en el estado del plugin (mirando cada 100 ms), o -1.
double secondsUntilAutosaveHas(const Scratch& scratch, const std::string& text, std::chrono::seconds limit)
{
    const auto start = SteadyClock::now();
    while (SteadyClock::now() - start < limit)
    {
        if (const auto blob = autosavedPluginState(scratch); blob && blob->find(text) != std::string::npos)
            return std::chrono::duration<double>(SteadyClock::now() - start).count();
        std::this_thread::sleep_for(100ms);
    }
    return -1.0;
}

/// La sesion pasa a modificada por una via que no toca ningun plugin (el nombre del canal), y el autoguardado lo
/// recoge. false si algo no llega.
bool dirtyByRenameAndAutosaved(EngineClient& client, const Scratch& scratch, const std::string& name)
{
    ChannelSet rename;
    rename.channelId = ChannelId{1};
    rename.name = name;
    if (!call(client, rename) || !dirtyNow(client))
        return false;
    const auto deadline = SteadyClock::now() + 8s;
    while (SteadyClock::now() < deadline)
    {
        if (autosavedChannelName(scratch) == name)
            return true;
        std::this_thread::sleep_for(100ms);
    }
    return false;
}

void withAutosaveEverySecond(EngineOptions& options)
{
    options.autosave = true;
    options.autosaveInterval = 1s;
}
} // namespace

TEST_CASE("ws254 autosave: a change made only inside an open editor reaches the autosave when the session is dirty",
          "[ws254][live][autosave]")
{
    Scratch scratch;
    const auto file = scratch.path / "con plugin.backline";
    makeSessionWithPlugin(scratch, file);
    LiveEngine e(scratch, file, true, {}, 2, withAutosaveEverySecond);
    bool armed = false;
    bool dirtyFirst = false;
    double seconds = -1.0;
    bool sessionStillHasIt = false;
    e.run(
        [&]
        {
            EngineClient client;
            if (!connect(client, e) || !waitPluginReady(e) || dirtyNow(client))
                return;
            if (!e.openEditor(kPlugin))
                return;
            armed = e.waitArmed(kPlugin);
            // 1) La sesion ya esta modificada (otra via) y ese cambio ya esta en el autoguardado.
            dirtyFirst = armed && dirtyByRenameAndAutosaved(client, scratch, "Voz principal");
            if (!dirtyFirst)
                return;
            // 2) Despues, un cambio hecho SOLO dentro de la caratula (un preset): nadie lo notifica.
            if (!e.setNotes("preset elegido con la sesion ya modificada"))
                return;
            seconds = secondsUntilAutosaveHas(scratch, "preset elegido con la sesion ya modificada", 8s);
            sessionStillHasIt = dirtyNow(client);
        },
        60s);
    std::cout << "[ws254] sesion ya modificada (canal renombrado y autoguardado); cambio solo en la caratula -> en el "
              << "autoguardado a los " << seconds << " s (-1 = no llego en 8 s)" << std::endl;
    CHECK(armed);
    CHECK(dirtyFirst);
    CHECK(sessionStillHasIt);
    CHECK(seconds >= 0.0); // antes de WS-254: -1 (el autoguardado nunca lo recogia)
    CHECK(seconds < 4.0);  // deteccion (~1 s) + intervalo del autoguardado del test (1 s) + escritura
}

TEST_CASE("ws254 autosave: what changes while an editor settles on a dirty session reaches the autosave",
          "[ws254][live][autosave]")
{
    Scratch scratch;
    const auto file = scratch.path / "con plugin.backline";
    makeSessionWithPlugin(scratch, file);
    LiveEngine e(scratch, file, true, {}, 2, withAutosaveEverySecond);
    bool dirtyFirst = false;
    double seconds = -1.0;
    e.run(
        [&]
        {
            EngineClient client;
            if (!connect(client, e) || !waitPluginReady(e) || dirtyNow(client))
                return;
            dirtyFirst = dirtyByRenameAndAutosaved(client, scratch, "Coros");
            if (!dirtyFirst || !e.openEditor(kPlugin))
                return;
            // Un preset elegido nada mas abrir la caratula, antes de que la comprobacion fije su referencia: no se
            // distingue de lo que el plugin cambia al abrirla, pero con la sesion modificada el autoguardado lo
            // recoge cuando el estado se estabiliza.
            std::this_thread::sleep_for(300ms);
            if (!e.setNotes("preset elegido al abrir la caratula"))
                return;
            seconds = secondsUntilAutosaveHas(scratch, "preset elegido al abrir la caratula", 10s);
        },
        60s);
    std::cout << "[ws254] cambio durante la estabilizacion con la sesion modificada -> en el autoguardado a los "
              << seconds << " s" << std::endl;
    CHECK(dirtyFirst);
    CHECK(seconds >= 0.0);
    CHECK(seconds < 6.0); // ~2 s hasta fijar la referencia + intervalo del autoguardado + escritura
}

TEST_CASE("ws254 autosave: what was touched in an editor while the session was clean reaches the first autosave",
          "[ws254][live][autosave]")
{
    Scratch scratch;
    const auto file = scratch.path / "con plugin.backline";
    makeSessionWithPlugin(scratch, file);
    LiveEngine e(scratch, file, true, {}, 2, withAutosaveEverySecond);
    bool stayedClean = false;
    bool dirtyAfter = false;
    double seconds = -1.0;
    e.run(
        [&]
        {
            EngineClient client;
            if (!connect(client, e) || !waitPluginReady(e) || dirtyNow(client))
                return;
            // Un preset elegido nada mas abrir la caratula, con la sesion LIMPIA: no se distingue de lo que el plugin
            // cambia al abrirla y no pone `dirty` (limite conocido de WS-249 a).
            if (!e.openEditor(kPlugin))
                return;
            std::this_thread::sleep_for(300ms);
            if (!e.setNotes("preset elegido con la sesion limpia"))
                return;
            stayedClean = e.waitArmed(kPlugin) && !dirtyNow(client);
            // Despues la sesion pasa a modificada por otra via: el primer autoguardado ya lleva aquel preset.
            ChannelSet rename;
            rename.channelId = ChannelId{1};
            rename.name = "Bajo";
            dirtyAfter = call(client, rename) && dirtyNow(client);
            seconds = secondsUntilAutosaveHas(scratch, "preset elegido con la sesion limpia", 8s);
        },
        60s);
    std::cout
        << "[ws254] cambio en la caratula con la sesion limpia y despues otro cambio -> en el primer autoguardado "
        << "a los " << seconds << " s" << std::endl;
    CHECK(stayedClean);
    CHECK(dirtyAfter);
    CHECK(seconds >= 0.0);
    CHECK(seconds < 4.0);
}

TEST_CASE("ws254 autosave: the last change made just before closing an editor reaches the autosave",
          "[ws254][live][autosave]")
{
    Scratch scratch;
    const auto file = scratch.path / "con plugin.backline";
    makeSessionWithPlugin(scratch, file);
    LiveEngine e(scratch, file, true, {}, 2, withAutosaveEverySecond);
    bool dirtyFirst = false;
    double seconds = -1.0;
    e.run(
        [&]
        {
            EngineClient client;
            if (!connect(client, e) || !waitPluginReady(e) || dirtyNow(client))
                return;
            if (!e.openEditor(kPlugin) || !e.waitArmed(kPlugin))
                return;
            dirtyFirst = dirtyByRenameAndAutosaved(client, scratch, "Teclados");
            if (!dirtyFirst)
                return;
            // El ultimo cambio y el cierre de la caratula en la misma vuelta de main: ninguna pasada lo ve.
            if (!e.closeEditors([](test::TestPlugin& p) { p.notes = "preset elegido justo antes de cerrar"; }))
                return;
            seconds = secondsUntilAutosaveHas(scratch, "preset elegido justo antes de cerrar", 8s);
        },
        60s);
    std::cout << "[ws254] cambio justo antes de cerrar la caratula, con la sesion modificada -> en el autoguardado a "
              << "los " << seconds << " s" << std::endl;
    CHECK(dirtyFirst);
    CHECK(seconds >= 0.0);
    CHECK(seconds < 4.0);
}

TEST_CASE("ws254 autosave: a clean session with an open editor writes no autosave", "[ws254][live][autosave]")
{
    Scratch scratch;
    const auto file = scratch.path / "con plugin.backline";
    makeSessionWithPlugin(scratch, file);
    LiveEngine e(scratch, file, true, {}, 2, withAutosaveEverySecond);
    bool stayedClean = false;
    e.run(
        [&]
        {
            EngineClient client;
            if (!connect(client, e) || !waitPluginReady(e) || dirtyNow(client))
                return;
            // El plugin cambia su estado al abrir la caratula y poco despues (como algunos reales): ni dirty ni
            // autoguardado.
            if (!e.openEditor(kPlugin, [](test::TestPlugin& p) { p.notes = "caratula abierta: pestana EQ"; }))
                return;
            std::this_thread::sleep_for(500ms);
            e.setNotes("caratula abierta: pestana EQ, analizador listo");
            stayedClean = staysClean(client, 5s);
        },
        60s);
    CHECK(stayedClean);
    CHECK_FALSE(autosavedPluginState(scratch).has_value()); // ni un autoguardado de una sesion limpia
}

TEST_CASE("ws254 cost: the live check keeps its budget when the session is already dirty", "[ws254][cost]")
{
    if (getEnv("WS_254_COST") != "1")
        SKIP("WS_254_COST != 1: medida del coste desactivada");
    // La sesion grande de la medida de WS-249 (16 canales x 4 plugins, 1100 parametros extra: 9,3 MB) con UNA caratula
    // abierta, limpia y ya modificada. Antes de WS-254, con la sesion modificada no habia ninguna pasada.
    CostConfig clean{"sesion de 9,3 MB, LIMPIA"};
    clean.plugin.extraParams = 1100;
    clean.withEditor = 45s;
    CostConfig dirty = clean;
    dirty.label = "sesion de 9,3 MB, YA MODIFICADA (canal renombrado)";
    dirty.dirtyFirst = true;
    Scratch scratch;
    const auto file = scratch.path / "grande.backline";
    primeBigSession(scratch, file, clean);
    const auto cleanRun = measureCost(scratch, file, true, clean, clean.withEditor);
    printCost(std::string(clean.label) + " CON una caratula abierta", cleanRun);
    const auto dirtyRun = measureCost(scratch, file, true, dirty, dirty.withEditor);
    printCost(std::string(dirty.label) + " CON una caratula abierta", dirtyRun);
    CHECK_FALSE(cleanRun.dirtyBefore);
    CHECK(dirtyRun.dirtyBefore);
    for (const auto* run : {&cleanRun, &dirtyRun})
    {
        CHECK(run->dirtyPasses == 0); // nadie toco la caratula
        CHECK(run->clockAligned);
        CHECK(run->cutsNearPass == 0);
        CHECK(run->passMs.size() >= 36); // ~1 pasada por segundo durante 45 s
        CHECK(median(run->passMs) <= 2.0);
        CHECK(maxOf(run->passMs) <= 10.0);
    }
}
