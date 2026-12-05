// WS-198 (a): política de supervisión de la interfaz (UiSupervisor, lógica pura con reloj inyectado), línea de comandos
// (`--ui-pid`, `--ui-relaunch`), `role` de engine.json y codec de `hello.pid` / `engine.shutdown {onlyIfLastUi}`.
// Ningún test lanza ni mata procesos reales: los «procesos» son números. Nombres de TEST_CASE en ASCII (ctest).

#include "../protocol/ProtocolTestSupport.h"
#include "backlinedsp/engine/Engine.h"
#include "backlinedsp/protocol/Codec.h"
#include "engine/UiSupervisor.h"

#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <optional>
#include <string>
#include <vector>

using namespace backlinedsp;

namespace
{
constexpr std::uint32_t kAccessViolation = 0xC0000005u;
constexpr std::uint32_t kFastFail = 0xC0000409u;
constexpr std::int64_t kWall = 1'700'000'000'000;

/// Una interfaz (cliente 1, pid 100) conectada a t = 0.
struct Rig
{
    explicit Rig(UiRelaunchMode mode = UiRelaunchMode::On) : s(mode)
    {
        s.watchProcess(100, 0);
        s.onDesktopConnected(1, 100, 0);
    }

    /// La interfaz del cliente `client` cae a `t`: cierra el socket sin `bye` y su proceso muere con `code`.
    void crash(std::uint32_t client, std::int64_t pid, std::int64_t t, std::optional<std::uint32_t> code = kFastFail)
    {
        s.onDesktopDisconnected(client, false, t);
        s.onProcessExited(pid, code, t, kWall);
    }

    UiSupervisor s;
};

std::vector<std::string> argv(std::initializer_list<const char*> items)
{
    return {items.begin(), items.end()};
}
} // namespace

TEST_CASE("ws198a supervisor: a crash without bye relaunches after 1 s and not before", "[ws198a][supervisor]")
{
    Rig r;
    r.crash(1, 100, 5000);
    CHECK_FALSE(r.s.shouldRelaunch(5000));
    CHECK_FALSE(r.s.shouldRelaunch(5000 + kUiRelaunchGraceMs - 1));
    REQUIRE(r.s.shouldRelaunch(5000 + kUiRelaunchGraceMs));
    CHECK_FALSE(r.s.shouldRelaunch(5000 + kUiRelaunchGraceMs)); // una vez por decisión
    CHECK_FALSE(r.s.shouldRelaunch(9000));

    const auto loss = r.s.lastLoss();
    REQUIRE(loss.has_value());
    CHECK(loss->id == 1);
    CHECK(loss->cause == UiLossCause::Crash);
    CHECK(loss->atMs == 5000);
    CHECK(loss->wallTimeMs == kWall);
    CHECK(loss->relaunches == 0); // aún no se avisó de que se relanzó
    r.s.onRelaunched(200, 6000);
    CHECK(r.s.lastLoss()->relaunches == 1);
    CHECK_FALSE(r.s.lastLoss()->gaveUp);
}

TEST_CASE("ws198a supervisor: a farewell with bye never relaunches and registers no loss", "[ws198a][supervisor]")
{
    Rig r;
    r.s.onDesktopDisconnected(1, true, 5000);
    r.s.onProcessExited(100, kFastFail, 5010, kWall); // incluso si cae al cerrar
    CHECK_FALSE(r.s.shouldRelaunch(5010 + kUiRelaunchGraceMs));
    CHECK_FALSE(r.s.shouldRelaunch(60000));
    CHECK_FALSE(r.s.lastLoss().has_value());
}

TEST_CASE("ws198a supervisor: exit code 0 is a normal exit", "[ws198a][supervisor]")
{
    Rig r;
    r.crash(1, 100, 5000, 0u);
    CHECK_FALSE(r.s.shouldRelaunch(7000));
    CHECK_FALSE(r.s.lastLoss().has_value());
}

TEST_CASE("ws198a supervisor: another live desktop UI cancels the relaunch but the loss is recorded",
          "[ws198a][supervisor]")
{
    Rig r;
    r.s.onDesktopConnected(2, 300, 1000); // segunda ventana
    r.crash(1, 100, 5000);
    CHECK_FALSE(r.s.shouldRelaunch(6000));
    REQUIRE(r.s.lastLoss().has_value());
    CHECK(r.s.lastLoss()->relaunches == 0);
    CHECK(r.s.liveDesktopClients() == 1);
}

TEST_CASE("ws198a supervisor: with no desktop UI left (a remote or a CLI do not count) it relaunches",
          "[ws198a][supervisor]")
{
    // El supervisor sólo conoce interfaces de escritorio: EngineImpl no le pasa remotos ni CLI (ver
    // Ws198aProtocolTests).
    Rig r;
    r.crash(1, 100, 5000);
    CHECK(r.s.shouldRelaunch(6000));
}

TEST_CASE(
    "ws198a supervisor: Off never relaunches (headless) but the loss is recorded; Log relaunches without a launcher",
    "[ws198a][supervisor]")
{
    Rig off(UiRelaunchMode::Off);
    off.crash(1, 100, 5000);
    CHECK_FALSE(off.s.shouldRelaunch(6000));
    REQUIRE(off.s.lastLoss().has_value());
    CHECK(off.s.lastLoss()->relaunches == 0);

    Rig log(UiRelaunchMode::Log);
    log.crash(1, 100, 5000);
    REQUIRE(log.s.shouldRelaunch(6000));
    log.s.onRelaunched(0, 6000);
    CHECK(log.s.lastLoss()->relaunches == 1);
    // En modo Log no se espera a ninguna interfaz: 25 s después no hay una segunda decisión.
    CHECK_FALSE(log.s.shouldRelaunch(31000));
}

TEST_CASE("ws198a supervisor: a socket that closes while the process lives (hung UI, network.set) does nothing",
          "[ws198a][supervisor]")
{
    Rig r;
    r.s.onDesktopDisconnected(1, false, 5000);
    CHECK_FALSE(r.s.shouldRelaunch(6000));
    CHECK_FALSE(r.s.shouldRelaunch(600000));
    CHECK_FALSE(r.s.lastLoss().has_value());
    // La misma interfaz reconecta (network.set) y su proceso muere mucho después con bye: nada.
    r.s.onDesktopConnected(7, 100, 7000);
    r.s.onDesktopDisconnected(7, true, 9000);
    r.s.onProcessExited(100, 0u, 9001, kWall);
    CHECK_FALSE(r.s.shouldRelaunch(20000));
    CHECK_FALSE(r.s.lastLoss().has_value());
}

TEST_CASE("ws198a supervisor: a death while the engine is stopping neither relaunches nor registers",
          "[ws198a][supervisor]")
{
    Rig r;
    r.s.onEngineStopping();
    r.crash(1, 100, 5000);
    CHECK_FALSE(r.s.shouldRelaunch(7000));
    CHECK_FALSE(r.s.lastLoss().has_value());

    // Y una decisión pendiente se cancela si el motor empieza a cerrarse en la gracia.
    Rig q;
    q.crash(1, 100, 5000);
    q.s.onEngineStopping();
    CHECK_FALSE(q.s.shouldRelaunch(7000));
}

TEST_CASE("ws198a supervisor: three relaunches in a row and the fourth is refused with gaveUp", "[ws198a][supervisor]")
{
    Rig r;
    std::int64_t t = 5000;
    std::int64_t pid = 100;
    std::uint32_t client = 1;
    for (int i = 1; i <= kUiMaxRelaunches; ++i)
    {
        r.crash(client, pid, t);
        REQUIRE(r.s.shouldRelaunch(t + kUiRelaunchGraceMs));
        r.s.onRelaunched(pid + 1, t + kUiRelaunchGraceMs);
        CHECK(r.s.lastLoss()->relaunches == i);
        CHECK_FALSE(r.s.lastLoss()->gaveUp);
        // el relanzado conecta y vuelve a caer a los 5 s: menos que kUiStableMs
        pid += 1;
        client += 1;
        t += 5000;
        r.s.watchProcess(pid, t);
        r.s.onDesktopConnected(client, pid, t);
        t += 5000;
    }
    r.crash(client, pid, t);
    CHECK_FALSE(r.s.shouldRelaunch(t + kUiRelaunchGraceMs));
    CHECK(r.s.lastLoss()->gaveUp);
    CHECK(r.s.lastLoss()->relaunches == kUiMaxRelaunches);
    CHECK(r.s.lastLoss()->id == static_cast<std::uint32_t>(kUiMaxRelaunches + 1));
    // y sigue sin relanzar aunque pase el tiempo
    CHECK_FALSE(r.s.shouldRelaunch(t + 10 * kUiStableMs));
}

TEST_CASE("ws198a supervisor: a relaunched UI that does not connect in 20 s counts as failed", "[ws198a][supervisor]")
{
    Rig r;
    r.crash(1, 100, 5000);
    REQUIRE(r.s.shouldRelaunch(6000));
    r.s.onRelaunched(200, 6000); // el vigilante no pudo seguir al 200: no hay forma de saber si vive
    CHECK_FALSE(r.s.shouldRelaunch(6000 + kUiConnectTimeoutMs - 1));
    // 20 s sin conexión: fallido, se decide de nuevo (segundo relanzamiento) sin esperar otra gracia
    REQUIRE(r.s.shouldRelaunch(6000 + kUiConnectTimeoutMs));
    r.s.onRelaunched(201, 6000 + kUiConnectTimeoutMs);
    CHECK(r.s.lastLoss()->relaunches == 2);

    // Tercer fallo y cuarto intento: agotado, y los 20 s sin conectar no se repiten sin fin.
    const auto t2 = 6000 + 2 * kUiConnectTimeoutMs;
    REQUIRE(r.s.shouldRelaunch(t2));
    r.s.onRelaunched(202, t2);
    CHECK(r.s.lastLoss()->relaunches == 3);
    CHECK_FALSE(r.s.shouldRelaunch(t2 + kUiConnectTimeoutMs));
    CHECK(r.s.lastLoss()->gaveUp);
}

TEST_CASE("ws198a supervisor: a relaunched UI that dies before connecting is a new loss", "[ws198a][supervisor]")
{
    Rig r;
    r.crash(1, 100, 5000);
    REQUIRE(r.s.shouldRelaunch(6000));
    r.s.onRelaunched(200, 6000);
    r.s.watchProcess(200, 6000);
    r.s.onProcessExited(200, kAccessViolation, 7000, kWall); // nunca llegó a conectar
    REQUIRE(r.s.shouldRelaunch(8000));
    CHECK(r.s.lastLoss()->id == 2);
    r.s.onRelaunched(201, 8000);
    CHECK(r.s.lastLoss()->relaunches == 2);
}

TEST_CASE("ws198a supervisor: a UI connected for 60 s resets the count", "[ws198a][supervisor]")
{
    Rig r;
    r.crash(1, 100, 5000);
    REQUIRE(r.s.shouldRelaunch(6000));
    r.s.onRelaunched(200, 6000);
    r.s.watchProcess(200, 6000);
    r.s.onDesktopConnected(2, 200, 8000);
    CHECK_FALSE(r.s.shouldRelaunch(8000 + kUiStableMs - 1000)); // aún no es estable
    CHECK_FALSE(r.s.shouldRelaunch(8000 + kUiStableMs));        // aquí se reinicia la cuenta
    r.crash(2, 200, 100000);
    REQUIRE(r.s.shouldRelaunch(101000));
    r.s.onRelaunched(300, 101000);
    CHECK(r.s.lastLoss()->id == 2);
    CHECK(r.s.lastLoss()->relaunches == 1); // serie nueva: no es el segundo
}

TEST_CASE("ws198a supervisor: after giving up, a stable UI re-enables relaunching", "[ws198a][supervisor]")
{
    Rig r;
    std::int64_t t = 5000;
    std::int64_t pid = 100;
    std::uint32_t client = 1;
    for (int i = 0; i < kUiMaxRelaunches; ++i)
    {
        r.crash(client, pid, t);
        REQUIRE(r.s.shouldRelaunch(t + kUiRelaunchGraceMs));
        r.s.onRelaunched(pid + 1, t + kUiRelaunchGraceMs);
        ++pid;
        ++client;
        t += 3000;
        r.s.watchProcess(pid, t);
        r.s.onDesktopConnected(client, pid, t);
        t += 3000;
    }
    r.crash(client, pid, t);
    CHECK_FALSE(r.s.shouldRelaunch(t + kUiRelaunchGraceMs));
    REQUIRE(r.s.lastLoss()->gaveUp);

    // El usuario abre la app a mano y aguanta un minuto
    ++pid;
    ++client;
    t += 10000;
    r.s.watchProcess(pid, t);
    r.s.onDesktopConnected(client, pid, t);
    CHECK_FALSE(r.s.shouldRelaunch(t + 1000));
    CHECK_FALSE(r.s.shouldRelaunch(t + kUiStableMs));
    r.crash(client, pid, t + kUiStableMs + 1000);
    CHECK(r.s.shouldRelaunch(t + kUiStableMs + 1000 + kUiRelaunchGraceMs));
}

TEST_CASE("ws198a supervisor: the order process-death then socket-close gives the same result", "[ws198a][supervisor]")
{
    // Muerte del proceso antes que el cierre del socket (sin bye): igual que al revés.
    Rig a;
    a.s.onProcessExited(100, kFastFail, 5000, kWall);
    a.s.onDesktopDisconnected(1, false, 5050);
    CHECK_FALSE(a.s.shouldRelaunch(5999));
    CHECK(a.s.shouldRelaunch(6000));
    CHECK(a.s.lastLoss()->cause == UiLossCause::Crash);

    // Si la despedida llega tarde (dentro de la gracia), no hay relanzamiento.
    Rig b;
    b.s.onProcessExited(100, kFastFail, 5000, kWall);
    b.s.onDesktopDisconnected(1, true, 5300);
    CHECK_FALSE(b.s.shouldRelaunch(6000));
    CHECK_FALSE(b.s.lastLoss().has_value());

    // La conexión de un proceso ya muerto no cuenta como interfaz viva para decidir.
    Rig c;
    c.s.onProcessExited(100, kFastFail, 5000, kWall);
    CHECK(c.s.liveDesktopClients() == 0);
    CHECK(c.s.shouldRelaunch(6000));
}

TEST_CASE("ws198a supervisor: the process of --ui-pid is watched even if it never connects", "[ws198a][supervisor]")
{
    UiSupervisor s(UiRelaunchMode::On);
    s.watchProcess(555, 0);
    CHECK(s.isWatching(555));
    s.onProcessExited(555, kAccessViolation, 3000, kWall); // murió en el arranque
    CHECK(s.shouldRelaunch(4000));
    CHECK(s.lastLoss()->id == 1);

    UiSupervisor unknown(UiRelaunchMode::On);
    unknown.onProcessExited(999, kFastFail, 3000, kWall); // un pid que nadie vigila se ignora
    CHECK_FALSE(unknown.shouldRelaunch(5000));
    CHECK_FALSE(unknown.lastLoss().has_value());
}

TEST_CASE("ws198a supervisor: exit code to cause", "[ws198a][supervisor]")
{
    CHECK(classifyExit(kFastFail) == UiLossCause::Crash);
    CHECK(classifyExit(kAccessViolation) == UiLossCause::Crash);
    CHECK(classifyExit(0xC0000000u) == UiLossCause::Crash);
    CHECK(classifyExit(3u) == UiLossCause::Crash);
    CHECK(classifyExit(1u) == UiLossCause::Killed);
    CHECK(classifyExit(2u) == UiLossCause::Unknown);
    CHECK(classifyExit(255u) == UiLossCause::Unknown);
    CHECK(classifyExit(std::nullopt) == UiLossCause::Unknown);
    CHECK(std::string(toString(UiLossCause::Crash)) == "crash");
    CHECK(std::string(toString(UiLossCause::Killed)) == "killed");
    CHECK(std::string(toString(UiLossCause::Unknown)) == "unknown");
}

TEST_CASE("ws198a supervisor: version changes only when the published loss changes", "[ws198a][supervisor]")
{
    Rig r;
    const auto v0 = r.s.version();
    r.crash(1, 100, 5000);
    CHECK(r.s.version() == v0);
    CHECK_FALSE(r.s.shouldRelaunch(5500));
    CHECK(r.s.version() == v0);
    REQUIRE(r.s.shouldRelaunch(6000));
    const auto v1 = r.s.version();
    CHECK(v1 > v0); // la pérdida se registró
    r.s.onRelaunched(200, 6000);
    CHECK(r.s.version() > v1);
}

// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE("ws198a launch: defaults per role, log in both, on ignored in headless", "[ws198a][launch]")
{
    const auto apply = [](std::vector<std::string> args)
    {
        const auto launch = parseEngineLaunch(args);
        REQUIRE(launch.has_value());
        EngineOptions options;
        applyLaunch(*launch, options);
        return options;
    };

    const auto engine = apply(argv({"--engine"}));
    CHECK(engine.role == EngineRole::Engine);
    CHECK(engine.uiRelaunch == UiRelaunchMode::On);
    CHECK(engine.uiPid == 0);

    const auto headless = apply(argv({"--headless"}));
    CHECK(headless.role == EngineRole::Headless);
    CHECK(headless.uiRelaunch == UiRelaunchMode::Off);

    CHECK(apply(argv({"--engine", "--ui-relaunch=log"})).uiRelaunch == UiRelaunchMode::Log);
    CHECK(apply(argv({"--headless", "--ui-relaunch=log"})).uiRelaunch == UiRelaunchMode::Log);
    CHECK(apply(argv({"--engine", "--ui-relaunch=off"})).uiRelaunch == UiRelaunchMode::Off);
    CHECK(apply(argv({"--engine", "--ui-relaunch=on"})).uiRelaunch == UiRelaunchMode::On);
    CHECK(apply(argv({"--headless", "--ui-relaunch=on"})).uiRelaunch == UiRelaunchMode::Off); // se ignora (y avisa)
    CHECK(apply(argv({"--headless", "--ui-relaunch=off"})).uiRelaunch == UiRelaunchMode::Off);
    // un valor desconocido se ignora: manda el defecto del rol
    CHECK(apply(argv({"--engine", "--ui-relaunch=maybe"})).uiRelaunch == UiRelaunchMode::On);
    CHECK(apply(argv({"--headless", "--ui-relaunch="})).uiRelaunch == UiRelaunchMode::Off);
}

TEST_CASE("ws198a launch: --ui-pid accepts a positive integer and ignores anything else", "[ws198a][launch]")
{
    const auto uiPid = [](const char* arg)
    {
        const auto launch = parseEngineLaunch(argv({"--engine", arg}));
        REQUIRE(launch.has_value());
        return launch->uiPid;
    };
    CHECK(uiPid("--ui-pid=4242") == std::optional<std::int64_t>(4242));
    CHECK(uiPid("--ui-pid=1") == std::optional<std::int64_t>(1));
    CHECK_FALSE(uiPid("--ui-pid=0").has_value());
    CHECK_FALSE(uiPid("--ui-pid=-7").has_value());
    CHECK_FALSE(uiPid("--ui-pid=").has_value());
    CHECK_FALSE(uiPid("--ui-pid=abc").has_value());
    CHECK_FALSE(uiPid("--ui-pid=12x").has_value());
    CHECK_FALSE(uiPid("--ui-pid=1 2").has_value());
    CHECK_FALSE(uiPid("--ui-pid=99999999999999999999").has_value());
    // el pid de Windows es un DWORD: 0xFFFFFFFF vale, 0x100000000 no
    CHECK(uiPid("--ui-pid=4294967295") == std::optional<std::int64_t>(4294967295LL));
    CHECK_FALSE(uiPid("--ui-pid=4294967296").has_value());
    CHECK_FALSE(uiPid("--ui-pid=4294967297").has_value());

    const auto launch = parseEngineLaunch(argv({"--engine", "--ui-pid=4242"}));
    EngineOptions options;
    applyLaunch(*launch, options);
    CHECK(options.uiPid == 4242);
    const auto bad = parseEngineLaunch(argv({"--engine", "--ui-pid=nope"}));
    EngineOptions untouched;
    applyLaunch(*bad, untouched);
    CHECK(untouched.uiPid == 0);
}

TEST_CASE("ws198a launch: EngineOptions defaults never relaunch and have no watcher", "[ws198a][launch]")
{
    const EngineOptions options;
    CHECK(options.uiRelaunch == UiRelaunchMode::Off);
    CHECK(options.uiPid == 0);
    CHECK(options.role == EngineRole::Headless);
    CHECK_FALSE(static_cast<bool>(options.processWatchFactory));
    CHECK_FALSE(static_cast<bool>(options.uiLauncherFactory));
}

// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE("ws198a discovery: engine.json keeps the role and an old file without role still reads",
          "[ws198a][discovery]")
{
    testing::DataDirGuard dir;
    EngineDiscoveryInfo info;
    info.pid = 4321;
    info.port = 29555;
    info.httpPort = 29555;
    info.token = "0123456789abcdef0123456789abcdef";
    info.instanceId = "inst-1";
    info.role = "engine";
    REQUIRE(writeDiscoveryFile(info));
    auto back = readDiscoveryFile();
    REQUIRE(back.has_value());
    REQUIRE(back->role.has_value());
    CHECK(*back->role == "engine");

    info.role = "headless";
    REQUIRE(writeDiscoveryFile(info));
    CHECK(*readDiscoveryFile()->role == "headless");

    // Un engine.json de un motor anterior a WS-198: sin `role`, sin fallo.
    info.role.reset();
    REQUIRE(writeDiscoveryFile(info));
    back = readDiscoveryFile();
    REQUIRE(back.has_value());
    CHECK_FALSE(back->role.has_value());
    CHECK(back->port == 29555);

    // Un `role` que no es texto se ignora
    {
        std::ofstream out(userDataDirectory() / "engine.json", std::ios::binary | std::ios::trunc);
        out << R"({"pid": 1, "port": 29556, "token": "t", "role": 7})";
    }
    back = readDiscoveryFile();
    REQUIRE(back.has_value());
    CHECK_FALSE(back->role.has_value());
}

// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE("ws198a codec: hello.pid round trips and bad values read as 0", "[ws198a][codec]")
{
    ErrorInfo error;
    Hello hello;
    hello.clientKind = ClientKind::DesktopUi;
    hello.clientName = "BacklineDSP Free";
    hello.token = "tok";
    hello.processId = 4321;
    const auto text = serialize(ClientMessage{hello});
    CHECK(text.find("\"pid\":4321") != std::string::npos);
    const auto parsed = parseClientMessage(text, error);
    REQUIRE(parsed.has_value());
    CHECK(std::get<Hello>(*parsed).processId == 4321);

    // sin pid no se escribe el campo (el mensaje de siempre)
    hello.processId = 0;
    CHECK(serialize(ClientMessage{hello}).find("pid") == std::string::npos);

    const auto raw = [&](const char* pid)
    {
        const std::string json =
            std::string(R"({"type":"hello","data":{"protocolVersion":"1.0","clientKind":"desktop",)") +
            R"("clientName":"x","token":"t")" + pid + "}}";
        const auto message = parseClientMessage(json, error);
        REQUIRE(message.has_value());
        return std::get<Hello>(*message).processId;
    };
    CHECK(raw("") == 0);
    CHECK(raw(R"(,"pid":77)") == 77);
    CHECK(raw(R"(,"pid":4294967295)") == 4294967295LL);
    CHECK(raw(R"(,"pid":4294967296)") == 0);
    CHECK(raw(R"(,"pid":4294967297)") == 0);
    CHECK(raw(R"(,"pid":"77")") == 0);
    CHECK(raw(R"(,"pid":-5)") == 0);
    CHECK(raw(R"(,"pid":0)") == 0);
    CHECK(raw(R"(,"pid":1.5)") == 0);
    CHECK(raw(R"(,"pid":null)") == 0);
}

TEST_CASE("ws198a codec: engine.shutdown onlyIfLastUi round trips and defaults to false", "[ws198a][codec]")
{
    ErrorInfo error;
    const auto roundTrip = [&](const EngineShutdown& command)
    {
        const auto text = serialize(ClientMessage{CommandEnvelope{7, command}});
        const auto parsed = parseClientMessage(text, error);
        REQUIRE(parsed.has_value());
        const auto& envelope = std::get<CommandEnvelope>(*parsed);
        REQUIRE(std::holds_alternative<EngineShutdown>(envelope.command));
        return std::pair{text, std::get<EngineShutdown>(envelope.command)};
    };
    const auto [textA, a] = roundTrip(EngineShutdown{true, true});
    CHECK(a.save);
    CHECK(a.onlyIfLastUi);
    CHECK(textA.find("\"onlyIfLastUi\":true") != std::string::npos);
    const auto [textB, b] = roundTrip(EngineShutdown{false, false});
    CHECK_FALSE(b.save);
    CHECK_FALSE(b.onlyIfLastUi);
    CHECK(textB.find("onlyIfLastUi") == std::string::npos); // el mensaje de siempre

    // sin el campo = parar como hoy
    const auto parsed = parseClientMessage(R"({"type":"engine.shutdown","id":3,"data":{"save":true}})", error);
    REQUIRE(parsed.has_value());
    CHECK_FALSE(std::get<EngineShutdown>(std::get<CommandEnvelope>(*parsed).command).onlyIfLastUi);
}

TEST_CASE("ws198a supervisor: a relaunched UI still alive after 20 s is waited for, not relaunched again",
          "[ws198a][supervisor]")
{
    Rig r;
    r.crash(1, 100, 5000);
    REQUIRE(r.s.shouldRelaunch(6000));
    r.s.onRelaunched(200, 6000);
    r.s.watchProcess(200, 6000); // el vigilante la sigue y está viva
    for (int i = 1; i <= 5; ++i) // muy por encima de 20 s: ninguna segunda ventana
        CHECK_FALSE(r.s.shouldRelaunch(6000 + i * kUiConnectTimeoutMs));
    CHECK(r.s.lastLoss()->relaunches == 1);
    // si muere sin haber conectado, cuenta como pérdida y se relanza
    r.s.onProcessExited(200, kAccessViolation, 120000, kWall);
    CHECK_FALSE(r.s.shouldRelaunch(120500));
    REQUIRE(r.s.shouldRelaunch(121000));
    CHECK(r.s.lastLoss()->id == 2);
    // y si conecta tarde, todo vuelve a la normalidad
    r.s.onRelaunched(201, 121000);
    r.s.watchProcess(201, 121000);
    r.s.onDesktopConnected(2, 201, 150000);
    CHECK_FALSE(r.s.shouldRelaunch(300000));
}

TEST_CASE("ws198a supervisor: a new UI that arrives with a pid that died before is alive and watched again",
          "[ws198a][supervisor]")
{
    Rig r;
    r.crash(1, 100, 5000);
    REQUIRE(r.s.shouldRelaunch(6000));
    r.s.onRelaunched(0, 6000);
    r.s.onDesktopConnected(2, 100, 8000); // el SO reutilizó el pid 100
    CHECK(r.s.liveDesktopClients() == 1);
    r.crash(2, 100, 9000);
    REQUIRE(r.s.shouldRelaunch(10000)); // su muerte no se descarta
    CHECK(r.s.lastLoss()->id == 2);
}
