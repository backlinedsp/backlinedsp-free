// WS-260 (e3): ordenes de los modulos (`<id>.<orden>`): ProtocolExtension, ExtensionCaller, ExtensionResult, prefijos
// al servidor, SHOW, errores y dispatchExtension. Un motor real sin audio con modulos `test.probe` (Ws260TestModule.h)
// y un cliente real por el protocolo. Las carpetas de datos viven en `build/tmp-ws-260/`. Nombres de TEST_CASE en
// ASCII; sin audio, sin plugins.

#include "../protocol/Ws025Support.h"
#include "Ws260TestModule.h"
#include "backlinedsp/edition/EngineExtension.h"
#include "protocol/Env.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <future>
#include <string>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

namespace
{
using Factory = std::function<std::vector<std::unique_ptr<EngineModule>>()>;

/// Carpeta de datos propia del caso, dentro de `build/tmp-ws-260/`; BACKLINEDSP_DATA_DIR apunta a ella mientras viva.
class Scratch
{
public:
    Scratch()
    {
        static std::atomic<int> counter{0};
        path = fs::path(BACKLINEDSP_TEST_SCRATCH_260) /
               ("e3-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
                std::to_string(counter++));
        fs::create_directories(path);
        previous_ = getEnv("BACKLINEDSP_DATA_DIR");
        setEnv("BACKLINEDSP_DATA_DIR", path.string());
    }

    ~Scratch()
    {
        if (previous_.empty())
            unsetEnv("BACKLINEDSP_DATA_DIR");
        else
            setEnv("BACKLINEDSP_DATA_DIR", previous_);
        std::error_code ec;
        fs::remove_all(path, ec); // la creo yo, dentro de build/tmp-ws-260/
    }

    Scratch(const Scratch&) = delete;
    Scratch& operator=(const Scratch&) = delete;

    fs::path path;

private:
    std::string previous_;
};

/// Fabrica con un `test.probe` (y los modulos extra que se pidan).
Factory probes(const std::shared_ptr<ProbeLog>& log, std::vector<ProbeOptions> list = {ProbeOptions{}},
               std::vector<std::string> plainIds = {})
{
    return [log, list = std::move(list), plainIds = std::move(plainIds)]
    {
        std::vector<std::unique_ptr<EngineModule>> modules;
        for (const auto& options : list)
            modules.push_back(std::make_unique<TestProbeModule>(options, log));
        for (const auto& id : plainIds)
            modules.push_back(std::make_unique<TestPlainModule>(id));
        return modules;
    };
}

/// Motor real sin audio con la sesion del fixture, los modulos de `factory` y un cliente `cli` local conectado.
class CommandEngine
{
public:
    explicit CommandEngine(const Factory& factory)
    {
        const auto file = scratch.path / "ws260e3.backline";
        REQUIRE(saveSessionFile(file, routingSession(), false).ok);
        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = file;
        options.firstPort = testPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.recoverAutosave = false;
        options.reopenLastSession = false;
        options.autosave = false;
        options.audio = EngineAudioMode::Off;
        options.limits = EditionLimits{};
        options.modules = factory;
        engine = createEngine(options);
        started = engine->start();
        REQUIRE(started.ok);
        pumper = std::make_unique<PumpThread>([this] { engine->pump(); });
        discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());
        connect(client, ClientKind::Cli);
    }

    ~CommandEngine()
    {
        client.close();
        pumper.reset();
        engine->stop();
    }

    CommandEngine(const CommandEngine&) = delete;
    CommandEngine& operator=(const CommandEngine&) = delete;

    void connect(EngineClient& target, ClientKind kind) const
    {
        EngineClient::Options options;
        options.port = started.port;
        options.token = discovery->token;
        options.kind = kind;
        REQUIRE(target.connect(options));
    }

    Result call(const Command& command, std::vector<ServerMessage>* seen = nullptr)
    {
        return call(client, command, seen);
    }

    static Result call(EngineClient& who, const Command& command, std::vector<ServerMessage>* seen = nullptr)
    {
        const auto id = who.sendCommand(command);
        const auto result = who.waitForResult(id, seen);
        REQUIRE(result.has_value());
        return *result;
    }

    Result ext(const std::string& type, const std::string& data = "{}", std::vector<ServerMessage>* seen = nullptr)
    {
        return call(Command{ExtensionCommand{type, data}}, seen);
    }

    /// Documento de estado actual (state.get).
    json state()
    {
        std::vector<ServerMessage> seen;
        call(StateGet{}, &seen);
        for (const auto& message : seen)
            if (const auto* full = std::get_if<StateFull>(&message))
                return json::parse(full->state);
        FAIL("state.get no devolvio state.full");
        return {};
    }

    /// Los avisos del informe de diagnostico (el anillo del motor).
    json diagnosticsNotices()
    {
        const auto result = call(DiagnosticsReport{"json", true});
        REQUIRE(result.ok);
        const auto report = json::parse(json::parse(result.data)["text"].get<std::string>());
        return report["notices"];
    }

    Scratch scratch;
    std::unique_ptr<Engine> engine;
    EngineStartResult started;
    std::optional<EngineDiscoveryInfo> discovery;
    std::unique_ptr<PumpThread> pumper;
    EngineClient client;
};

/// Ejecuta `fn` en main (via postToMain del anfitrion) y espera a que termine.
bool runOnMain(EngineModuleHost& host, std::function<void()> fn)
{
    auto done = std::make_shared<std::promise<void>>();
    auto finished = done->get_future();
    host.postToMain(
        [fn = std::move(fn), done]
        {
            fn();
            done->set_value();
        });
    return finished.wait_for(3s) == std::future_status::ready;
}

int countCode(const json& notices, const std::string& code)
{
    int total = 0;
    for (const auto& notice : notices)
        if (notice["code"] == code)
            ++total;
    return total;
}

void checkUnknownType(const Result& result, const std::string& type)
{
    CHECK_FALSE(result.ok);
    CHECK(result.revision == 0); // lo contesta el hilo de red, sin llegar a main
    REQUIRE(result.error.has_value());
    CHECK(result.error->code == ErrorCode::ProtocolUnknownType);
    CHECK(result.error->message == "tipo de mensaje desconocido: " + type);
}
} // namespace

TEST_CASE("ws260e3 echo: data comes back and the caller is the right client (desktop local and cli)", "[ws260e3]")
{
    auto log = std::make_shared<ProbeLog>();
    CommandEngine e(probes(log));

    const auto viaCli = e.ext("test.probe.echo", R"({"x":1})");
    REQUIRE(viaCli.ok);
    REQUIRE_FALSE(viaCli.data.empty());
    const auto cli = json::parse(viaCli.data);
    CHECK(cli["data"] == json::parse(R"({"x":1})"));
    CHECK(cli["caller"]["clientId"] == e.client.clientId());
    CHECK(cli["caller"]["kind"] == "cli");
    CHECK(cli["caller"]["localUi"] == true);

    EngineClient desktop;
    e.connect(desktop, ClientKind::DesktopUi);
    const auto viaDesktop =
        CommandEngine::call(desktop, Command{ExtensionCommand{"test.probe.echo", R"({"y":[1,2]})"}});
    REQUIRE(viaDesktop.ok);
    const auto ui = json::parse(viaDesktop.data);
    CHECK(ui["data"] == json::parse(R"({"y":[1,2]})"));
    CHECK(ui["caller"]["clientId"] == desktop.clientId());
    CHECK(ui["caller"]["clientId"] != cli["caller"]["clientId"]);
    CHECK(ui["caller"]["kind"] == "desktop");
    CHECK(ui["caller"]["localUi"] == true);
    desktop.close();
}

TEST_CASE("ws260e3 errors: a module code, a core code and a failure without code", "[ws260e3]")
{
    auto log = std::make_shared<ProbeLog>();
    CommandEngine e(probes(log));

    const auto failed = e.ext("test.probe.fail");
    CHECK_FALSE(failed.ok);
    REQUIRE(failed.error.has_value());
    CHECK(failed.error->code == ErrorCode::Internal);
    CHECK(failed.error->moduleCode == "test.probe.failed");
    CHECK(json::parse(failed.error->details) == json::parse(R"({"n":2,"reason":"demo"})"));
    CHECK_FALSE(failed.error->message.empty());

    const auto core = e.ext("test.probe.coreError");
    CHECK_FALSE(core.ok);
    REQUIRE(core.error.has_value());
    CHECK(core.error->code == ErrorCode::NotFoundSnapshot);
    CHECK(core.error->moduleCode.empty());

    const auto noCode = e.ext("test.probe.noCode");
    CHECK_FALSE(noCode.ok);
    REQUIRE(noCode.error.has_value());
    CHECK(noCode.error->code == ErrorCode::Internal);
    CHECK(noCode.error->moduleCode.empty());
    CHECK_FALSE(noCode.error->message.empty());

    // Los errores quedan en el informe de diagnostico como el resto de ordenes.
    const auto notices = e.diagnosticsNotices();
    CHECK(countCode(notices, "test.probe.failed") == 1);
    CHECK(countCode(notices, "notFound.snapshot") == 1);
}

TEST_CASE("ws260e3 show: the module decides, and handle is not called when it refuses", "[ws260e3]")
{
    auto log = std::make_shared<ProbeLog>();
    CommandEngine e(probes(log));

    REQUIRE(e.call(ShowSet{true}).ok);
    const int handledBefore = log->count("handle");

    const auto edit = e.ext("test.probe.edit");
    CHECK_FALSE(edit.ok);
    REQUIRE(edit.error.has_value());
    CHECK(edit.error->code == ErrorCode::ShowLocked);
    CHECK(edit.error->message.find("test.probe.edit") != std::string::npos);
    CHECK(log->count("handle") == handledBefore); // sin llamar a handle
    CHECK(log->count("allowedInShow") == 1);

    const auto echo = e.ext("test.probe.echo", R"({"a":1})"); // permitida en SHOW
    CHECK(echo.ok);
    CHECK(log->count("handle") == handledBefore + 1);

    REQUIRE(e.call(ShowSet{false}).ok);
    const auto editAgain = e.ext("test.probe.edit");
    CHECK(editAgain.ok);
    CHECK(log->count("handle") == handledBefore + 2);
    CHECK(log->count("allowedInShow") == 2); // sólo se pregunta con SHOW activo
}

TEST_CASE("ws260e3 prefix: failed, command-less and unknown modules get unknownType from the network thread",
          "[ws260e3]")
{
    auto log = std::make_shared<ProbeLog>();
    ProbeOptions dead;
    dead.id = "test.dead";
    dead.startResult = false;
    CommandEngine e(probes(log, {ProbeOptions{}, dead}, {"test.plain"}));

    const int handledBefore = log->count("handle");
    for (const std::string type : {"test.dead.echo", "test.plain.echo", "other.mod.echo", "test.probex.echo"})
        checkUnknownType(e.ext(type), type);
    CHECK(log->count("handle") == handledBefore);
    CHECK(log->count("allowedInShow") == 0);

    // El modulo que si atiende sigue funcionando y sale en welcome.
    CHECK(e.ext("test.probe.echo").ok);
    REQUIRE(e.client.welcome().has_value());
    const auto& ids = e.client.welcome()->modules;
    CHECK(std::find(ids.begin(), ids.end(), "test.plain") != ids.end());
    CHECK(std::find(ids.begin(), ids.end(), "test.dead") == ids.end());
}

TEST_CASE("ws260e3 failures: a throwing module or a bad data/details answers internal and the engine goes on",
          "[ws260e3]")
{
    auto log = std::make_shared<ProbeLog>();
    CommandEngine e(probes(log));

    for (const std::string command : {"throw", "throwInt", "badData", "badDetails"})
    {
        const auto result = e.ext("test.probe." + command);
        CAPTURE(command);
        CHECK_FALSE(result.ok);
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::Internal);
        CHECK(result.error->moduleCode.empty());
        CHECK(result.error->message.find("test.probe." + command) != std::string::npos);
        CHECK(result.data.empty());
        // El motor atiende la orden siguiente.
        CHECK(e.ext("test.probe.echo", R"({"after":1})").ok);
    }

    const auto notices = e.diagnosticsNotices();
    CHECK(countCode(notices, "module.failed") == 2); // throw y throwInt
    CHECK(countCode(notices, "module.badResult") == 2);
    CHECK(countCode(notices, "internal") == 4);
}

TEST_CASE("ws260e3 order: the delta of what a module publishes arrives before the result, with the cause", "[ws260e3]")
{
    auto log = std::make_shared<ProbeLog>();
    CommandEngine e(probes(log));

    const auto id = e.client.sendCommand(Command{ExtensionCommand{"test.probe.publish", "{}"}});
    std::vector<ServerMessage> seen;
    const auto result = e.client.waitForResult(id, &seen);
    REQUIRE(result.has_value());
    CHECK(result->ok);

    // `seen` guarda en orden de llegada lo que precede al result.
    const Delta* found = nullptr;
    for (const auto& message : seen)
        if (const auto* delta = std::get_if<Delta>(&message))
            for (const auto& op : delta->ops)
                if (op.path.rfind("/modules", 0) == 0)
                    found = delta;
    REQUIRE(found != nullptr);
    REQUIRE(found->cause.has_value());
    CHECK(found->cause->clientId == e.client.clientId());
    CHECK(found->cause->requestId == id);
    CHECK(e.state()["modules"]["test.probe"] == json::parse(R"({"published":1})"));
    // `revision` del result ya incluye ese delta.
    CHECK(result->revision >= found->revision);
}

TEST_CASE("ws260e3 session: a module command leaves session.dirty alone and runs on main", "[ws260e3]")
{
    auto log = std::make_shared<ProbeLog>();
    CommandEngine e(probes(log));
    auto* host = log->host("test.probe");
    REQUIRE(host != nullptr);

    const auto dirtyBefore = e.state()["session"]["dirty"];
    CHECK(e.ext("test.probe.publish").ok);
    CHECK(e.ext("test.probe.edit").ok);
    CHECK(e.state()["session"]["dirty"] == dirtyBefore);

    REQUIRE(e.call(ShowSet{true}).ok);
    CHECK(e.ext("test.probe.edit").error->code == ErrorCode::ShowLocked);
    REQUIRE(e.call(ShowSet{false}).ok);

    std::thread::id mainThread;
    REQUIRE(runOnMain(*host, [&] { mainThread = std::this_thread::get_id(); }));
    const auto entries = log->entries();
    int checked = 0;
    for (const auto& entry : entries)
        if (entry.hook == "handle" || entry.hook == "allowedInShow")
        {
            CHECK(entry.thread == mainThread);
            CHECK(entry.thread != std::this_thread::get_id()); // ni el hilo del test (cliente)
            ++checked;
        }
    CHECK(checked >= 3);
}

TEST_CASE("ws260e3 factory throws non-std: the engine starts without modules and records module.failed", "[ws260e3]")
{
    CommandEngine e(
        []() -> std::vector<std::unique_ptr<EngineModule>>
        {
            throw 7; // no es std::exception
        });
    REQUIRE(e.client.welcome().has_value());
    CHECK(e.client.welcome()->modules.empty());
    CHECK(countCode(e.diagnosticsNotices(), "module.failed") == 1);
    checkUnknownType(e.ext("test.probe.echo"), "test.probe.echo");
}

TEST_CASE("ws260e3 state limit: exactly kMaxModuleStateBytes is accepted and one more is not", "[ws260e3]")
{
    auto log = std::make_shared<ProbeLog>();
    CommandEngine e(probes(log));
    auto* host = log->host("test.probe");
    REQUIRE(host != nullptr);

    const std::string exact = "\"" + std::string(kMaxModuleStateBytes - 2, 'x') + "\"";
    const std::string over = "\"" + std::string(kMaxModuleStateBytes - 1, 'x') + "\"";
    REQUIRE(exact.size() == kMaxModuleStateBytes);
    REQUIRE(over.size() == kMaxModuleStateBytes + 1);
    bool exactOk = false;
    bool overOk = true;
    REQUIRE(runOnMain(*host,
                      [&]
                      {
                          overOk = host->publishState(over);
                          exactOk = host->publishState(exact);
                      }));
    CHECK(exactOk);
    CHECK_FALSE(overOk);
    CHECK(e.state()["modules"]["test.probe"].get<std::string>().size() == kMaxModuleStateBytes - 2);
}
