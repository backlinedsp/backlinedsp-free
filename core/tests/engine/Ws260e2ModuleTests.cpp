// WS-260 (e2): modulos del motor y su anfitrion (EngineOptions::modules, EngineModuleHost, avisos, modules.<id> y
// postToMain). Un motor real sin audio con modulos `test.probe` (Ws260TestModule.h). Dos modos: Manual (el hilo del
// test hace de main y llama a pump(); sin cliente) y Threaded (un hilo hace de main y un cliente real habla por el
// protocolo). Las carpetas de datos viven en `build/tmp-ws-260/`. Nombres de TEST_CASE en ASCII; sin audio, sin
// plugins.

#include "../protocol/Ws025Support.h"
#include "Ws260TestModule.h"
#include "backlinedsp/edition/EngineExtension.h"
#include "protocol/Env.h"

#include <catch2/catch_test_macros.hpp>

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
               ("e2-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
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

ProbeOptions opts(const std::string& id)
{
    ProbeOptions options;
    options.id = id;
    return options;
}

/// Fabrica que da un TestProbeModule nuevo por cada opcion en cada llamada; cuenta las llamadas.
Factory probes(const std::shared_ptr<ProbeLog>& log, std::vector<ProbeOptions> list,
               const std::shared_ptr<std::atomic<int>>& calls = nullptr)
{
    return [log, list = std::move(list), calls]
    {
        if (calls)
            ++*calls;
        std::vector<std::unique_ptr<EngineModule>> modules;
        for (const auto& options : list)
            modules.push_back(std::make_unique<TestProbeModule>(options, log));
        return modules;
    };
}

enum class Mode
{
    Manual,  ///< el hilo del test es main (pump() a mano); sin cliente
    Threaded ///< un hilo hace de main; cliente conectado
};

/// Motor real sin audio, con la sesion del fixture y los modulos de `factory` (vacia = la Free).
class ModuleEngine
{
public:
    ModuleEngine(const Factory& factory, Mode mode)
    {
        const auto file = scratch.path / "ws260e2.backline";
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
        if (mode == Mode::Threaded)
        {
            pumper = std::make_unique<PumpThread>([this] { engine->pump(); });
            discovery = readDiscoveryFile();
            REQUIRE(discovery.has_value());
            connect(client);
        }
    }

    ~ModuleEngine()
    {
        stop();
    }

    ModuleEngine(const ModuleEngine&) = delete;
    ModuleEngine& operator=(const ModuleEngine&) = delete;

    void connect(EngineClient& target) const
    {
        EngineClient::Options options;
        options.port = started.port;
        options.token = discovery->token;
        REQUIRE(target.connect(options));
    }

    void stop()
    {
        client.close();
        pumper.reset();
        engine->stop();
    }

    void restart()
    {
        engine->stop();
        started = engine->start();
        REQUIRE(started.ok);
    }

    /// pump() en el hilo del test durante `duration` (modo Manual).
    void pumpFor(std::chrono::milliseconds duration) const
    {
        const auto end = std::chrono::steady_clock::now() + duration;
        while (std::chrono::steady_clock::now() < end)
        {
            engine->pump();
            std::this_thread::sleep_for(1ms);
        }
    }

    Result call(const Command& command, std::vector<ServerMessage>* seen = nullptr)
    {
        const auto id = client.sendCommand(command);
        const auto result = client.waitForResult(id, seen);
        REQUIRE(result.has_value());
        return *result;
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

/// El siguiente delta con alguna operacion cuyo path empieza por `prefix`.
std::optional<Delta> waitDeltaOn(EngineClient& client, const std::string& prefix,
                                 std::chrono::milliseconds timeout = 2s)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline)
    {
        const auto message = client.receive(50ms);
        if (!message)
            continue;
        if (const auto* delta = std::get_if<Delta>(&*message))
            for (const auto& op : delta->ops)
                if (op.path.rfind(prefix, 0) == 0)
                    return *delta;
    }
    return std::nullopt;
}

/// Todos los avisos que llegan al cliente en `window`.
std::vector<Notice> collectNotices(EngineClient& client, std::chrono::milliseconds window)
{
    std::vector<Notice> notices;
    const auto deadline = std::chrono::steady_clock::now() + window;
    while (std::chrono::steady_clock::now() < deadline)
        if (const auto message = client.receive(50ms))
            if (const auto* notice = std::get_if<Notice>(&*message))
                notices.push_back(*notice);
    return notices;
}

int countCode(const json& notices, const std::string& code)
{
    int total = 0;
    for (const auto& notice : notices)
        if (notice["code"] == code)
            ++total;
    return total;
}
} // namespace

TEST_CASE("ws260e2 free: without modules welcome.modules is empty and the state has no modules key", "[ws260e2]")
{
    ModuleEngine e({}, Mode::Threaded); // la Free: EngineOptions::modules vacio
    REQUIRE(e.client.welcome().has_value());
    CHECK(e.client.welcome()->modules.empty());
    REQUIRE(e.client.lastStateFull().has_value());
    CHECK_FALSE(json::parse(e.client.lastStateFull()->state).contains("modules"));
    CHECK_FALSE(e.state().contains("modules"));
    for (const auto& notice : collectNotices(e.client, 300ms))
        CHECK(notice.code != "engine.moduleUnavailable");
    CHECK(countCode(e.diagnosticsNotices(), "engine.moduleUnavailable") == 0);
}

TEST_CASE("ws260e2 order: start in registration order after the initial session and before the server, stop reversed",
          "[ws260e2]")
{
    auto log = std::make_shared<ProbeLog>();
    ModuleEngine e(probes(log, {opts("test.alpha"), opts("test.beta")}), Mode::Threaded);

    CHECK(log->sequence() == "start:test.alpha;start:test.beta;");
    // Con la sesion inicial ya abierta (nombre de la fixture) y sin servidor: engine.json aun no existe.
    const auto infos = log->startInfos();
    REQUIRE(infos.size() == 2);
    const auto fixtureName = routingSession().name;
    REQUIRE_FALSE(fixtureName.empty());
    for (const auto& info : infos)
    {
        CHECK(info.sessionName == fixtureName);
        CHECK_FALSE(info.engineJson);
    }
    CHECK(e.client.welcome()->modules == std::vector<std::string>{"test.alpha", "test.beta"});
    CHECK(fs::exists(e.scratch.path / "engine.json")); // ya con el servidor en marcha

    e.stop();
    CHECK(log->sequence() == "start:test.alpha;start:test.beta;stop:test.beta;stop:test.alpha;");
    e.stop(); // idempotente: nada se para dos veces
    CHECK(log->count("stop") == 2);
}

TEST_CASE("ws260e2 failures: a start that returns false or throws and invalid ids give engine.moduleUnavailable",
          "[ws260e2]")
{
    auto log = std::make_shared<ProbeLog>();
    ProbeOptions falsy = opts("test.falsy");
    falsy.startResult = false;
    ProbeOptions thrower = opts("test.thrower");
    thrower.startThrows = true;
    std::vector<ProbeOptions> list{falsy,
                                   thrower,
                                   opts("test.good"),
                                   opts("Pro.x"),          // mayuscula
                                   opts("pro"),            // un solo segmento
                                   opts("param.extra"),    // espacio de nombres de core
                                   opts("test.good"),      // repetido
                                   opts("test.good.sub")}; // el id de otro mas un punto
    ModuleEngine e(probes(log, list), Mode::Threaded);

    // Sólo arrancan los tres primeros, en orden; los rechazados ni se arrancan.
    CHECK(log->sequence() == "start:test.falsy;start:test.thrower;start:test.good;");
    CHECK(e.client.welcome()->modules == std::vector<std::string>{"test.good"});
    CHECK(e.state().contains("channels")); // el motor sigue

    const auto inReport = e.diagnosticsNotices();
    CHECK(countCode(inReport, "engine.moduleUnavailable") == 7);

    // Un cliente que conecta despues recibe los mismos avisos.
    EngineClient later;
    e.connect(later);
    int received = 0;
    std::vector<std::string> reasons;
    for (const auto& notice : collectNotices(later, 400ms))
        if (notice.code == "engine.moduleUnavailable")
        {
            ++received;
            CHECK(notice.level == NoticeLevel::Warning);
            CHECK(notice.message.find("no se pudo arrancar") != std::string::npos);
            reasons.push_back(notice.reason);
        }
    CHECK(received == 7);
    CHECK(std::count(reasons.begin(), reasons.end(), "start() devolvi\xC3\xB3 false") == 1);
    CHECK(std::count(reasons.begin(), reasons.end(), "probe start") == 1);

    e.stop();
    // Los que no arrancaron no se paran; el que si, una vez.
    CHECK(log->count("stop") == 1);
    CHECK(log->count("stop", "test.good") == 1);
}

TEST_CASE(
    "ws260e2 state: publishState goes to state.full and to a delta without cause; invalid or oversized is refused",
    "[ws260e2]")
{
    auto log = std::make_shared<ProbeLog>();
    ProbeOptions probe = opts("test.probe");
    probe.initialState = R"({"ready":true})";
    ModuleEngine e(probes(log, {probe}), Mode::Threaded);
    auto* host = log->host("test.probe");
    REQUIRE(host != nullptr);

    // Lo publicado en start() ya va en el state.full inicial.
    REQUIRE(e.client.lastStateFull().has_value());
    CHECK(json::parse(e.client.lastStateFull()->state)["modules"] == json::parse(R"({"test.probe":{"ready":true}})"));

    bool ok = false;
    REQUIRE(runOnMain(*host, [&] { ok = host->publishState(R"({"n":1})"); }));
    CHECK(ok);
    const auto delta = waitDeltaOn(e.client, "/modules");
    REQUIRE(delta.has_value());
    CHECK_FALSE(delta->cause.has_value()); // vino de postToMain, no de un comando
    CHECK(e.state()["modules"]["test.probe"] == json::parse(R"({"n":1})"));

    // JSON no valido y mas de 64 KiB: false y nada publicado.
    bool badJson = true;
    bool badJson2 = true;
    bool tooBig = true;
    REQUIRE(runOnMain(*host,
                      [&]
                      {
                          badJson = host->publishState("{bad");
                          badJson2 = host->publishState(R"({"a":1)");
                          tooBig = host->publishState("\"" + std::string(kMaxModuleStateBytes, 'x') + "\"");
                      }));
    CHECK_FALSE(badJson);
    CHECK_FALSE(badJson2);
    CHECK_FALSE(tooBig);
    CHECK_FALSE(waitDeltaOn(e.client, "/modules", 300ms).has_value());
    CHECK(e.state()["modules"]["test.probe"] == json::parse(R"({"n":1})"));

    // Vacio = quitar la clave; sin ninguna, desaparece `modules`.
    REQUIRE(runOnMain(*host, [&] { ok = host->publishState({}); }));
    CHECK(ok);
    const auto removal = waitDeltaOn(e.client, "/modules");
    REQUIRE(removal.has_value());
    CHECK_FALSE(e.state().contains("modules"));
}

TEST_CASE("ws260e2 state: two modules cannot write each other's key", "[ws260e2]")
{
    auto log = std::make_shared<ProbeLog>();
    ProbeOptions a = opts("test.alpha");
    a.initialState = R"({"a":1})";
    ProbeOptions b = opts("test.beta");
    b.initialState = R"({"b":2})";
    ModuleEngine e(probes(log, {a, b}), Mode::Threaded);
    auto* hostA = log->host("test.alpha");
    REQUIRE(hostA != nullptr);

    CHECK(e.state()["modules"] == json::parse(R"({"test.alpha":{"a":1},"test.beta":{"b":2}})"));

    // El anfitrion no tiene forma de nombrar otra clave: publishState escribe siempre en la del propio id.
    bool ok = false;
    REQUIRE(runOnMain(*hostA, [&] { ok = hostA->publishState(R"({"a":9})"); }));
    CHECK(ok);
    CHECK(e.state()["modules"] == json::parse(R"({"test.alpha":{"a":9},"test.beta":{"b":2}})"));

    REQUIRE(runOnMain(*hostA, [&] { ok = hostA->publishState({}); }));
    CHECK(e.state()["modules"] == json::parse(R"({"test.beta":{"b":2}})"));
}

TEST_CASE("ws260e2 notices: only with the module's own prefix and a message, and they reach the clients", "[ws260e2]")
{
    auto log = std::make_shared<ProbeLog>();
    ModuleEngine e(probes(log, {opts("test.probe"), opts("test.other")}), Mode::Threaded);
    auto* host = log->host("test.probe");
    REQUIRE(host != nullptr);

    bool own = false;
    bool noPrefix = true;
    bool otherModule = true;
    bool prefixOnly = true;
    bool noDot = true;
    bool similar = true;
    bool noMessage = true;
    REQUIRE(runOnMain(*host,
                      [&]
                      {
                          own = host->notice({NoticeLevel::Warning, "test.probe.hello", "Hola desde el modulo", {}});
                          noPrefix = host->notice({NoticeLevel::Info, "hello", "x", {}});
                          otherModule = host->notice({NoticeLevel::Info, "test.other.hello", "x", {}});
                          prefixOnly = host->notice({NoticeLevel::Info, "test.probe.", "x", {}});
                          noDot = host->notice({NoticeLevel::Info, "test.probe", "x", {}});
                          similar = host->notice({NoticeLevel::Info, "test.probex.hello", "x", {}});
                          noMessage = host->notice({NoticeLevel::Info, "test.probe.empty", "", {}});
                      }));
    CHECK(own);
    CHECK_FALSE(noPrefix);
    CHECK_FALSE(otherModule);
    CHECK_FALSE(prefixOnly);
    CHECK_FALSE(noDot);
    CHECK_FALSE(similar);
    CHECK_FALSE(noMessage);

    const auto notices = collectNotices(e.client, 500ms);
    REQUIRE(notices.size() == 1);
    CHECK(notices[0].code == "test.probe.hello");
    CHECK(notices[0].level == NoticeLevel::Warning);
    CHECK(notices[0].message == "Hola desde el modulo");
    CHECK(countCode(e.diagnosticsNotices(), "test.probe.hello") == 1); // tambien al registro del informe
}

TEST_CASE("ws260e2 threads: start, stop and posted tasks run on main, and a task runs in a later pump", "[ws260e2]")
{
    auto log = std::make_shared<ProbeLog>();
    ProbeOptions probe = opts("test.probe");
    probe.tickMs = 1;
    ModuleEngine e(probes(log, {probe}), Mode::Manual); // el hilo del test es main

    // Aunque el hilo del modulo ya encolo, nada corre hasta un pump().
    std::this_thread::sleep_for(40ms);
    CHECK(log->count("task") == 0);

    const auto deadline = std::chrono::steady_clock::now() + 3s;
    while (log->count("task") < 3 && std::chrono::steady_clock::now() < deadline)
    {
        e.engine->pump();
        std::this_thread::sleep_for(1ms);
    }
    CHECK(log->count("task") >= 3);
    e.stop();

    const auto self = std::this_thread::get_id();
    int checked = 0;
    for (const auto& entry : log->entries())
    {
        CHECK(entry.thread == self); // start, stop y las tareas: todas en main
        ++checked;
    }
    CHECK(checked >= 5); // start + stop + >= 3 tareas
    CHECK(log->count("start") == 1);
    CHECK(log->count("stop") == 1);
}

TEST_CASE("ws260e2 postToMain spam: a thread that posts without pause until stop breaks nothing", "[ws260e2][spam]")
{
    auto log = std::make_shared<ProbeLog>();
    ProbeOptions probe = opts("test.probe");
    probe.spam = true;
    probe.joinInDestructor = true; // sigue encolando despues de stop(): todo eso se descarta
    ModuleEngine e(probes(log, {probe}), Mode::Manual);

    e.pumpFor(15ms);
    e.engine->stop(); // el destructor del modulo (dentro de stop()) une el hilo
    const int ran = log->count("task", "test.probe");
    CHECK(ran > 0);

    // Un start() nuevo: modulo nuevo (serial 2); nada de lo que dejo el viejo llega a correr.
    e.restart();
    e.pumpFor(30ms);
    int oldAfter = 0;
    for (const auto& entry : log->entries())
        if (entry.hook == "task" && entry.serial == 1)
            ++oldAfter;
    CHECK(oldAfter == ran);
    CHECK(log->count("start") == 2);
}

TEST_CASE("ws260e2 hooks: a task that throws leaves module.failed and a slow task leaves module.slow", "[ws260e2]")
{
    auto log = std::make_shared<ProbeLog>();
    ModuleEngine e(probes(log, {opts("test.probe")}), Mode::Threaded);
    auto* host = log->host("test.probe");
    REQUIRE(host != nullptr);

    std::atomic<int> ran{0};
    host->postToMain(
        [&ran]
        {
            ++ran;
            throw std::runtime_error("boom");
        });
    host->postToMain(
        [&ran]
        {
            std::this_thread::sleep_for(20ms);
            ++ran;
        });
    host->postToMain([&ran] { ++ran; }); // el motor sigue y ejecuta la siguiente
    const auto deadline = std::chrono::steady_clock::now() + 3s;
    while (ran < 3 && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(5ms);
    REQUIRE(ran == 3);

    const auto notices = e.diagnosticsNotices();
    bool failed = false;
    bool slow = false;
    for (const auto& notice : notices)
    {
        if (notice["code"] == "module.failed")
        {
            failed = true;
            CHECK(notice["source"] == "module");
            CHECK(notice["reason"] == "boom");
            CHECK(notice["message"].get<std::string>().find("test.probe") != std::string::npos);
        }
        if (notice["code"] == "module.slow")
        {
            slow = true;
            CHECK(notice["source"] == "module");
        }
    }
    CHECK(failed);
    CHECK(slow);
    // Nunca avisa a los clientes por ello.
    for (const auto& notice : collectNotices(e.client, 200ms))
        CHECK(notice.code.rfind("module.", 0) != 0);
    CHECK(e.state().contains("channels"));
}

TEST_CASE("ws260e2 restart: start, stop, start asks the factory twice for new modules", "[ws260e2]")
{
    auto log = std::make_shared<ProbeLog>();
    auto calls = std::make_shared<std::atomic<int>>(0);
    ModuleEngine e(probes(log, {opts("test.probe")}, calls), Mode::Manual);
    CHECK(*calls == 1);
    e.restart();
    CHECK(*calls == 2);
    e.engine->stop();

    CHECK(log->sequence() == "start:test.probe;stop:test.probe;start:test.probe;stop:test.probe;");
    std::vector<int> serials;
    for (const auto& entry : log->entries())
        if (entry.hook == "start")
            serials.push_back(entry.serial);
    CHECK(serials == std::vector<int>{1, 2}); // instancias distintas
}

TEST_CASE("ws260e2 stop: a stop that throws does not stop the others", "[ws260e2]")
{
    auto log = std::make_shared<ProbeLog>();
    ProbeOptions thrower = opts("test.beta");
    thrower.stopThrows = true;
    ModuleEngine e(probes(log, {opts("test.alpha"), thrower}), Mode::Threaded);
    e.stop();
    CHECK(log->sequence() == "start:test.alpha;start:test.beta;stop:test.beta;stop:test.alpha;");
}
