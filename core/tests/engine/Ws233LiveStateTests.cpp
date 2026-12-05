// Tests de WS-233 (segunda parte): al cerrar, el motor guarda tambien los cambios que NADIE notifico (el estado interno
// de un plugin tras elegir un preset en su caratula) comparando el estado vivo con el de la sesion; y no escribe nada
// si no cambio nada. Motor real con audio simulado y el TestPlugin; el test es main (bombea) y el cliente corre en su
// hilo. Las sesiones se cargan siempre desde una carpeta temporal propia. Nombres de TEST_CASE en ASCII.

#include "../plugins/TestPlugin.h"
#include "../protocol/ProtocolTestSupport.h"
#include "../support/ScopedTestThread.h"
#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/engine/Engine.h"
#include "backlinedsp/protocol/Codec.h"
#include "backlinedsp/session/SessionIo.h"
#include "plugins/PluginCatalogImpl.h"
#include "plugins/ScanProtocol.h"
#include "protocol/EngineClient.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <thread>

using namespace backlinedsp;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

namespace
{
std::string readBytes(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

struct TempDir
{
    TempDir()
    {
        path =
            fs::temp_directory_path() / ("ws233live-" + std::to_string(std::rand()) + "-" + std::to_string(counter++));
        fs::create_directories(path);
    }
    ~TempDir()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    fs::path path;
    static inline int counter = 0;
};

bool fileExists(const fs::path& file)
{
    std::error_code ec;
    return fs::exists(file, ec);
}

/// Motor real (EngineImpl) con audio simulado y el TestPlugin sobre `file`. El hilo del test es main.
class LiveEngine
{
public:
    explicit LiveEngine(const fs::path& file, bool autosave = false)
    {
        {
            scan_detail::CatalogImpl catalog(dataDir_.path / "plugins");
            REQUIRE(catalog.load());
            const auto plugin = dataDir_.path / "fake-plugins" / "WS TestPlugin.vst3";
            fs::create_directories(plugin.parent_path());
            std::ofstream(plugin) << "ws233";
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
        options.autosave = autosave;
        options.midiInbox = inbox;
        options.limits = EditionLimits{};
        options.remoteUiDirectory = fs::path{};
        options.audio = EngineAudioMode::Device;
        options.audioEngineFactory = []
        {
            audio_detail::SimulatedAudioOptions sim;
            sim.inputs = 2;
            sim.outputs = 2;
            sim.realtime = true;
            return audio_detail::createSimulatedAudioEngine(sim);
        };
        options.pluginFormats = [this]
        {
            std::vector<std::unique_ptr<PluginFormat>> formats;
            auto format = std::make_unique<test::TestPluginFormat>(PluginFormatId::Vst3, test::TestPlugin::Options{});
            format_ = format.get();
            formats.push_back(std::move(format));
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

    ~LiveEngine()
    {
        if (engine)
            engine->stop();
    }

    LiveEngine(const LiveEngine&) = delete;
    LiveEngine& operator=(const LiveEngine&) = delete;

    /// Bombea main hasta que `script` acabe en su hilo (o `limit`).
    void run(const std::function<void()>& script, std::chrono::seconds limit = 40s)
    {
        std::atomic<bool> done{false};
        test::ScopedTestThread client(
            [&]
            {
                script();
                done = true;
            });
        const auto deadline = std::chrono::steady_clock::now() + limit;
        while (!done && std::chrono::steady_clock::now() < deadline)
        {
            engine->pump();
            juce.runFor(1);
        }
    }

    /// El plugin vivo (prestado por el formato de prueba), o null.
    test::TestPlugin* plugin() const
    {
        return format_ != nullptr ? format_->lastCreated : nullptr;
    }

    /// Carpeta de datos del motor (el autoguardado vive en `Autosave/`).
    const fs::path& dataPath() const
    {
        return dataDir_.path;
    }

    audio_detail::ScopedJuceRuntime juce;

private:
    testing::DataDirGuard dataDir_;
    test::TestPluginFormat* format_ = nullptr;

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
    o.name = "ws233-live";
    return client.connect(o, 5s);
}

bool call(EngineClient& client, const Command& command)
{
    const auto id = client.sendCommand(command);
    const auto result = client.waitForResult(id, nullptr, 10s);
    return result.has_value() && result->ok;
}

/// Espera (en el hilo del cliente) a que el TestPlugin exista y lleve un rato listo.
bool waitPluginReady(const LiveEngine& e)
{
    const auto deadline = std::chrono::steady_clock::now() + 15s;
    while (e.plugin() == nullptr && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(20ms);
    std::this_thread::sleep_for(700ms); // pasa a Ready y entrega sus primeros parametros
    return e.plugin() != nullptr;
}

/// Archivo de partida: una sesion con un canal y el TestPlugin cargado, guardada a mano (con el estado capturado).
void makeSessionWithPlugin(const fs::path& file)
{
    SessionModel session;
    session.id = "ws233-live";
    session.name = "WS-233";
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
    LiveEngine e(file);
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
    REQUIRE(fileExists(file));
    // El `.bak` de este guardado de partida no cuenta: se borra para ver si el cierre escribe.
    std::error_code ec;
    fs::remove(file.string() + ".bak", ec);
}

double gLastShutdownMs = 0.0; ///< lo que tardo el ultimo engine.shutdown (incluye la captura del estado vivo)

/// Un ciclo abrir -> `body` -> cerrar con engine.shutdown {save: true} (el camino de la aplicacion).
bool cycle(const fs::path& file, const std::function<void(LiveEngine&)>& body = {})
{
    LiveEngine e(file);
    bool ok = false;
    e.run(
        [&]
        {
            EngineClient client;
            if (!connect(client, e) || !waitPluginReady(e))
                return;
            if (body)
                body(e);
            EngineShutdown shutdown;
            shutdown.save = true;
            const auto start = std::chrono::steady_clock::now();
            ok = call(client, shutdown);
            gLastShutdownMs =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        });
    return ok;
}
} // namespace

TEST_CASE("ws233 live: an unchanged session with a plugin is left byte for byte on close", "[ws233][live]")
{
    TempDir dir;
    const auto file = dir.path / "plugin.wstage";
    makeSessionWithPlugin(file);
    const auto before = readBytes(file);
    REQUIRE(cycle(file));
    std::cout << "[ws233] engine.shutdown sin cambios (captura del estado vivo de 1 plugin incluida): "
              << gLastShutdownMs << " ms" << std::endl;
    CHECK(readBytes(file) == before);
    CHECK_FALSE(fileExists(file.string() + ".bak"));
}

TEST_CASE("ws233 live: a plugin state changed without telling the host is saved on close", "[ws233][live]")
{
    TempDir dir;
    const auto file = dir.path / "plugin.wstage";
    makeSessionWithPlugin(file);
    const auto before = readBytes(file);
    // Como elegir un preset en la caratula del plugin: cambia `notes` (estado que no es un parametro) y nadie avisa.
    REQUIRE(cycle(file, [](LiveEngine& e) { e.plugin()->notes = "preset elegido en la caratula"; }));
    CHECK(readBytes(file) != before);
    CHECK(fileExists(file.string() + ".bak"));
    CHECK(readBytes(file.string() + ".bak") == before);
}

TEST_CASE("ws233 live: a plugin that cannot deliver its state is saved as before", "[ws233][live]")
{
    TempDir dir;
    const auto file = dir.path / "plugin.wstage";
    makeSessionWithPlugin(file);
    struct Restore
    {
        ~Restore()
        {
            test::TestPlugin::setStateFailure(false);
        }
    } restore;
    REQUIRE(cycle(file, [](LiveEngine&) { test::TestPlugin::setStateFailure(true); }));
    CHECK(fileExists(file.string() + ".bak")); // en la duda se guarda: el archivo se reescribio
}

TEST_CASE("ws233 live: a loaded session with notices and a silent state change keeps the original copy",
          "[ws233][live]")
{
    TempDir dir;
    const auto file = dir.path / "plugin.wstage";
    makeSessionWithPlugin(file);
    // Una correccion de carga (fader por encima del tope) en el archivo guardado
    auto doc = nlohmann::json::parse(readBytes(file));
    doc["channels"][0]["gainDb"] = 30.0;
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out << doc.dump(2) << "\n";
    }
    const auto original = readBytes(file);
    REQUIRE(cycle(file, [](LiveEngine& e) { e.plugin()->notes = "otro preset"; }));
    CHECK(readBytes(file) != original);
    std::size_t copies = 0;
    for (const auto& entry : fs::directory_iterator(dir.path))
        if (entry.path().filename().string().find(".original-") != std::string::npos)
        {
            ++copies;
            CHECK(readBytes(entry.path()) == original);
        }
    CHECK(copies == 1);
}

TEST_CASE("ws233 live: parameters a plugin re-declares in memory without any dirty mark are saved on close",
          "[ws233][live]")
{
    // F1 de la QA: un cambio que YA esta en la sesion viva sin markDirty() (AudioHost `layoutChanged` sustituye los
    // `params` del modelo) no se veia comparando la sesion consigo misma; se compara con la linea base tomada al
    // cargar.
    TempDir dir;
    const auto file = dir.path / "plugin.wstage";
    makeSessionWithPlugin(file);
    const auto before = readBytes(file);
    REQUIRE(cycle(file,
                  [](LiveEngine& e)
                  {
                      e.plugin()->renameDrive("Otro nombre"); // parameterInfoChanged: layoutChanged en el host
                      std::this_thread::sleep_for(700ms);     // el pump lo aplica a la sesion sin marcarla
                  }));
    CHECK(readBytes(file) != before);
    CHECK(fileExists(file.string() + ".bak"));
}

TEST_CASE("ws236 live: a silent plugin change in a read only session is kept in the final autosave", "[ws236][live]")
{
    TempDir dir;
    const auto file = dir.path / "plugin.wstage";
    makeSessionWithPlugin(file);
    auto doc = nlohmann::json::parse(readBytes(file));
    doc["schemaVersion"] = 2; // de una version mas nueva: se abre en sólo lectura
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out << doc.dump(2) << std::endl;
    }
    const auto original = readBytes(file);
    const auto originalState = loadSessionFile(file).session->plugins.at(0).state->data;
    {
        LiveEngine e(file, true);
        bool ok = false;
        e.run(
            [&]
            {
                EngineClient client;
                if (!connect(client, e) || !waitPluginReady(e))
                    return;
                e.plugin()->notes = "preset elegido en la caratula"; // sin avisar al host
                EngineShutdown shutdown;
                shutdown.save = true;
                ok = call(client, shutdown);
            });
        REQUIRE(ok);
        e.engine->stop(); // el autoguardado final debe sobrevivir a la parada
        CHECK(readBytes(file) == original);
        const auto autosave = e.dataPath() / "Autosave";
        std::size_t found = 0;
        for (const auto& entry : fs::directory_iterator(autosave))
            if (entry.path().extension() == ".backline")
            {
                ++found;
                const auto saved = loadSessionFile(entry.path());
                REQUIRE(saved.session.has_value());
                CHECK(saved.session->plugins.at(0).state->data != originalState);
            }
        CHECK(found == 1);
    }
}
