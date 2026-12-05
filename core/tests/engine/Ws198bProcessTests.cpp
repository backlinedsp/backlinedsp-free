// WS-198 (b): el vigilante de procesos y el lanzador de la interfaz DEL SISTEMA con procesos reales (Windows).
//
// Reglas de estas pruebas (WS-198, «Prohibido»):
//  - El «proceso de interfaz» es siempre el señuelo `backlinedsp-ui-stub` (consola, sin ventana; WS198_UI_STUB_EXE). La
//    interfaz real nunca se ejecuta: el comando que la lanzaría se comprueba sin lanzarlo.
//  - El motor fuera de proceso es `backlinedsp-free --headless --audio=simulated --port=<29800+> --remote-ui=` con
//    BACKLINEDSP_DATA_DIR temporal y `--ui-relaunch=log` u off. Nunca `--ui-relaunch=on`, nunca el puerto 9470-9479,
//    nunca sin --headless, nunca audio real ni `scanner.start`.
//  - En proceso, el modo On sólo con el lanzador del sistema apuntado al señuelo (inyectado), nunca el propio
//  ejecutable.
//  - Cada proceso lanzado tiene un tope (el señuelo sale solo a los 120 s; el motor se cierra con engine.shutdown y, si
//  no,
//    se mata por su handle). Sólo se mata lo que lanzó la prueba: por handle o, para los señuelos relanzados por el
//    motor, abriendo el pid y comprobando antes que su imagen es backlinedsp-ui-stub.exe y que nació después de empezar
//    la prueba.
// Nombres de TEST_CASE en ASCII (ctest en Windows).

#include "../protocol/ProtocolTestSupport.h"
#include "../support/ScopedTestThread.h"
#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/protocol/Codec.h"
#include "backlinedsp/session/SessionIo.h"
#include "engine/SystemProcess.h"
#include "protocol/EngineClient.h"
#include "protocol/Env.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <csignal>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace backlinedsp;
using json = nlohmann::json;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

namespace
{
const fs::path kStubExe = WS198_UI_STUB_EXE;

double msSince(Clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

/// Fija una variable de entorno mientras vive y deja la anterior al salir.
class ScopedEnv
{
public:
    ScopedEnv(const char* name, const std::string& value) : name_(name), previous_(getEnv(name))
    {
        setEnv(name, value);
    }
    ~ScopedEnv()
    {
        if (previous_.empty())
            unsetEnv(name_);
        else
            setEnv(name_, previous_);
    }
    ScopedEnv(const ScopedEnv&) = delete;
    ScopedEnv& operator=(const ScopedEnv&) = delete;

private:
    const char* name_;
    std::string previous_;
};

/// Archivo key=value del señuelo (vacío si aún no existe).
std::map<std::string, std::string> readStubReport(const fs::path& file)
{
    std::map<std::string, std::string> values;
    std::ifstream in(file);
    std::string line;
    while (std::getline(in, line))
        if (const auto eq = line.find('='); eq != std::string::npos)
            values[line.substr(0, eq)] = line.substr(eq + 1);
    return values;
}

/// Espera hasta `timeout` a que el señuelo termine de escribir su informe (línea `end=1`).
std::map<std::string, std::string> waitStubReport(const fs::path& file, std::chrono::milliseconds timeout)
{
    const auto deadline = Clock::now() + timeout;
    auto values = readStubReport(file);
    while (Clock::now() < deadline && values.count("end") == 0)
    {
        std::this_thread::sleep_for(20ms);
        values = readStubReport(file);
    }
    return values;
}

#if defined(_WIN32)
const fs::path kEngineExe = WS_SCAN_WORKER_APP; // backlinedsp-free
constexpr const char* kLogLine = "[motor] relanzar interfaz (modo log)";

std::string readWholeFile(const fs::path& file)
{
    // El motor lo tiene abierto para escribir: se lee compartido.
    const HANDLE handle =
        CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return {};
    std::string text;
    char buffer[4096];
    DWORD read = 0;
    while (ReadFile(handle, buffer, sizeof(buffer), &read, nullptr) && read > 0)
        text.append(buffer, read);
    CloseHandle(handle);
    return text;
}

SessionModel oneChannelSession()
{
    SessionModel s;
    s.id = "ws198b";
    s.name = "WS-198 b";
    s.audio.sampleRate = 48000.0;
    s.audio.bufferSize = 64;
    s.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
    s.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
    ChannelModel ch1;
    ch1.id = ChannelId{1};
    ch1.name = "Voz";
    ch1.color = "#E0A030";
    ch1.in = {1};
    ch1.out = {1};
    s.channels = {ch1};
    s.nextId = {2, 1, 1, 1};
    return s;
}

std::unique_ptr<EngineClient> connectClient(std::uint16_t port, const std::string& token, ClientKind kind,
                                            std::int64_t pid, const std::string& name)
{
    auto client = std::make_unique<EngineClient>();
    EngineClient::Options options;
    options.port = port;
    options.token = token;
    options.kind = kind;
    options.name = name;
    options.processId = pid;
    if (!client->connect(options, 5s))
        return nullptr;
    return client;
}

/// Cliente que mira el estado y los medidores de un motor fuera de proceso (no bombea nada: el motor se bombea solo).
struct Observer
{
    std::unique_ptr<EngineClient> client;
    std::uint64_t metersSeq = 0;
    std::size_t meterFrames = 0;

    void absorb(const ServerMessage& message)
    {
        if (const auto* frame = std::get_if<MetersFrame>(&message))
        {
            metersSeq = std::max(metersSeq, frame->seq);
            ++meterFrames;
        }
    }

    void drain()
    {
        while (auto message = client->receive(0ms))
            absorb(*message);
    }

    std::optional<Result> call(const Command& command)
    {
        std::vector<ServerMessage> seen;
        const auto id = client->sendCommand(command);
        auto result = client->waitForResult(id, &seen, 5s);
        for (const auto& message : seen)
            absorb(message);
        return result;
    }

    json state()
    {
        std::vector<ServerMessage> seen;
        const auto id = client->sendCommand(StateGet{});
        const auto result = client->waitForResult(id, &seen, 5s);
        for (const auto& message : seen)
            absorb(message);
        for (auto it = seen.rbegin(); it != seen.rend(); ++it)
            if (const auto* full = std::get_if<StateFull>(&*it))
                return json::parse(full->state);
        return json{};
    }
};

/// `ping` y espera su `pong` (otros mensajes se descartan). Devuelve si llegó a tiempo.
bool pingPong(EngineClient& client, std::uint64_t seq, std::chrono::milliseconds timeout)
{
    client.send(ClientMessage{Ping{seq}});
    const auto deadline = Clock::now() + timeout;
    while (Clock::now() < deadline)
        if (auto message = client.receive(20ms))
            if (const auto* pong = std::get_if<Pong>(&*message); pong && pong->seq == seq)
                return true;
    return false;
}

std::uint64_t ticksOf(const FILETIME& t)
{
    return (static_cast<std::uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime;
}

std::uint64_t nowTicks()
{
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    return ticksOf(now);
}

/// Proceso lanzado por la prueba: sin ventana ni consola, con su handle. Se cierra por handle; el destructor lo mata si
/// sigue vivo (tope de cada prueba).
class TestProcess
{
public:
    TestProcess() = default;
    TestProcess(const TestProcess&) = delete;
    TestProcess& operator=(const TestProcess&) = delete;

    ~TestProcess()
    {
        if (handle_ != nullptr)
        {
            if (running())
            {
                TerminateProcess(handle_, 1);
                WaitForSingleObject(handle_, 5000);
            }
            CloseHandle(handle_);
        }
    }

    /// `args` ya con comillas donde haga falta. `output` no vacío = stdout y stderr a ese archivo (sólo ese handle se
    /// hereda).
    bool start(const fs::path& exe, const std::vector<std::wstring>& args, const fs::path& output = {})
    {
        std::wstring commandLine = L"\"" + exe.wstring() + L"\"";
        for (const auto& arg : args)
            commandLine += L" " + arg;
        STARTUPINFOEXW startup{};
        startup.StartupInfo.cb = sizeof(startup);
        DWORD flags = CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP; // ni consola ni ventana para el señuelo
        BOOL inherit = FALSE;
        HANDLE out = INVALID_HANDLE_VALUE;
        std::vector<char> attributeBuffer;
        LPPROC_THREAD_ATTRIBUTE_LIST attributes = nullptr;
        if (!output.empty())
        {
            SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
            out = CreateFileW(output.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              &security, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (out == INVALID_HANDLE_VALUE)
                return false;
            startup.StartupInfo.dwFlags |= STARTF_USESTDHANDLES;
            startup.StartupInfo.hStdOutput = out;
            startup.StartupInfo.hStdError = out;
            SIZE_T size = 0;
            InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
            attributeBuffer.resize(size);
            attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeBuffer.data());
            InitializeProcThreadAttributeList(attributes, 1, 0, &size);
            UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &out, sizeof(HANDLE), nullptr,
                                      nullptr);
            startup.lpAttributeList = attributes;
            inherit = TRUE;
            flags |= EXTENDED_STARTUPINFO_PRESENT;
        }
        PROCESS_INFORMATION info{};
        const BOOL ok = CreateProcessW(exe.c_str(), commandLine.data(), nullptr, nullptr, inherit, flags, nullptr,
                                       nullptr, &startup.StartupInfo, &info);
        if (attributes != nullptr)
            DeleteProcThreadAttributeList(attributes);
        if (out != INVALID_HANDLE_VALUE)
            CloseHandle(out);
        if (!ok)
            return false;
        CloseHandle(info.hThread);
        handle_ = info.hProcess;
        pid_ = static_cast<std::int64_t>(info.dwProcessId);
        return true;
    }

    bool running() const
    {
        return handle_ != nullptr && WaitForSingleObject(handle_, 0) == WAIT_TIMEOUT;
    }

    /// Código de salida si terminó dentro de `timeout`.
    std::optional<std::uint32_t> waitExit(std::chrono::milliseconds timeout) const
    {
        if (handle_ == nullptr || WaitForSingleObject(handle_, static_cast<DWORD>(timeout.count())) != WAIT_OBJECT_0)
            return std::nullopt;
        DWORD code = 0;
        GetExitCodeProcess(handle_, &code);
        return static_cast<std::uint32_t>(code);
    }

    /// Termina el proceso por su handle con `code` (1 = lo que deja «Finalizar tarea»).
    void kill(std::uint32_t code) const
    {
        if (handle_ != nullptr)
            TerminateProcess(handle_, code);
    }

    std::int64_t pid() const noexcept
    {
        return pid_;
    }

private:
    HANDLE handle_ = nullptr;
    std::int64_t pid_ = 0;
};

/// Termina un señuelo que lanzó el motor (no la prueba), sólo si es de verdad un señuelo nacido después de `notBefore`.
/// Devuelve si lo terminó.
bool killRelaunchedStub(std::int64_t pid, std::uint64_t notBefore, std::uint32_t code)
{
    const HANDLE handle = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                                      static_cast<DWORD>(pid));
    if (handle == nullptr)
        return false;
    bool killed = false;
    wchar_t image[MAX_PATH * 2];
    DWORD length = MAX_PATH * 2;
    FILETIME creation{}, exit{}, kernel{}, user{};
    if (QueryFullProcessImageNameW(handle, 0, image, &length) &&
        fs::path(std::wstring(image, length)).filename() == kStubExe.filename() &&
        GetProcessTimes(handle, &creation, &exit, &kernel, &user) && ticksOf(creation) >= notBefore &&
        WaitForSingleObject(handle, 0) == WAIT_TIMEOUT)
    {
        killed = TerminateProcess(handle, code) != 0;
        WaitForSingleObject(handle, 5000);
    }
    CloseHandle(handle);
    return killed;
}

/// Lanza un señuelo (sin ventana) con los argumentos dados.
std::unique_ptr<TestProcess> launchStub(const std::vector<std::wstring>& args = {})
{
    auto stub = std::make_unique<TestProcess>();
    if (!stub->start(kStubExe, args))
        return nullptr;
    return stub;
}

/// Motor `backlinedsp-free --headless --audio=simulated` fuera de proceso, con carpeta de datos temporal, su sesión de
/// un canal y la salida (stdout + stderr) en un archivo de esa carpeta.
struct OutOfProcessEngine
{
    testing::DataDirGuard dataDir; ///< primero: se borra el último (con el motor ya cerrado)
    std::unique_ptr<TestProcess> process = std::make_unique<TestProcess>();
    fs::path log;
    std::uint16_t port = 0;
    std::optional<EngineDiscoveryInfo> discovery;
    std::wstring commandLine; ///< para la narración del 08

    bool start(const std::vector<std::wstring>& extra)
    {
        const auto session = dataDir.path / "ws198b.wstage";
        if (!saveSessionFile(session, oneChannelSession(), false).ok)
            return false;
        log = dataDir.path / "engine.log";
        for (int attempt = 0; attempt < 6; ++attempt)
        {
            // Puertos propios (29800-29989), nunca 9470-9479; si está ocupado el motor sale y se prueba otro.
            port = static_cast<std::uint16_t>(29800 + (GetCurrentProcessId() * 7 + attempt * 31 +
                                                       static_cast<unsigned>(Clock::now().time_since_epoch().count())) %
                                                          190);
            std::vector<std::wstring> args{L"--headless", L"--audio=simulated", L"--port=" + std::to_wstring(port),
                                           L"--remote-ui=", L"\"--session=" + session.wstring() + L"\""};
            args.insert(args.end(), extra.begin(), extra.end());
            commandLine.clear();
            for (const auto& arg : args)
                commandLine += arg + L" ";
            process = std::make_unique<TestProcess>(); // el intento anterior (si lo hubo) ya salió
            if (!process->start(kEngineExe, args, log))
                return false;
            const auto deadline = Clock::now() + 20s;
            while (Clock::now() < deadline && process->running())
            {
                if (auto info = readDiscoveryFile(); info && info->pid == process->pid() && !info->token.empty())
                {
                    discovery = info;
                    return true;
                }
                std::this_thread::sleep_for(20ms);
            }
            if (process->running())
                return false; // ni engine.json ni salida en 20 s: el destructor lo mata
        }
        return false;
    }

    /// `engine.shutdown` (sin guardar) y espera su salida; si no termina en 10 s, lo mata por su handle.
    std::optional<std::uint32_t> shutdown(EngineClient& client)
    {
        EngineShutdown request;
        request.save = false;
        client.sendCommand(request);
        if (auto code = process->waitExit(10s))
            return code;
        process->kill(1);
        process->waitExit(5s);
        return std::nullopt;
    }

    std::string output() const
    {
        return readWholeFile(log);
    }
};

/// Motor real EN PROCESO con un JUCE propio; el hilo del test lo bombea (hace de hilo de mensajes).
class InProcessRig
{
public:
    explicit InProcessRig(const std::function<void(EngineOptions&)>& configure)
    {
        const auto file = dataDir.path / "ws198b.wstage";
        REQUIRE(saveSessionFile(file, oneChannelSession(), false).ok);
        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = file;
        options.recoverAutosave = false;
        options.autosave = false;
        options.limits = EditionLimits{};
        options.remoteUiDirectory = fs::path{};
        configure(options);
        options.firstPort = testing::testPort(); // después de configure(): applyLaunch no los toca así
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.sessionFile = file;
        engine = createEngine(options);
        started = engine->start();
        REQUIRE(started.ok);
        discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());
    }

    ~InProcessRig()
    {
        for (auto& client : clients)
            client->close();
        if (engine)
            engine->stop();
        engine.reset();
    }

    InProcessRig(const InProcessRig&) = delete;
    InProcessRig& operator=(const InProcessRig&) = delete;

    void pumpOnce()
    {
        engine->pump();
        juce.runFor(1);
    }

    void pumpFor(std::chrono::milliseconds duration)
    {
        const auto deadline = Clock::now() + duration;
        while (Clock::now() < deadline)
            pumpOnce();
    }

    bool pumpUntil(const std::function<bool()>& done, std::chrono::milliseconds timeout)
    {
        const auto deadline = Clock::now() + timeout;
        while (Clock::now() < deadline)
        {
            if (done())
                return true;
            pumpOnce();
        }
        return done();
    }

    EngineClient* connect(ClientKind kind, std::int64_t pid, const std::string& name)
    {
        std::unique_ptr<EngineClient> client;
        std::atomic<bool> done{false};
        {
            test::ScopedTestThread connector(
                [&]
                {
                    client = connectClient(started.port, discovery->token, kind, pid, name);
                    done = true;
                });
            while (!done)
                pumpOnce();
            connector.join();
        }
        if (!client)
            return nullptr;
        clients.push_back(std::move(client));
        return clients.back().get();
    }

    json state(EngineClient& client)
    {
        const auto id = client.sendCommand(StateGet{});
        const auto deadline = Clock::now() + 10s;
        std::optional<json> full;
        while (Clock::now() < deadline)
        {
            pumpOnce();
            while (auto message = client.receive(0ms))
            {
                if (const auto* state = std::get_if<StateFull>(&*message))
                    full = json::parse(state->state);
                if (const auto* result = std::get_if<Result>(&*message); result && result->requestId == id)
                    return full.value_or(json{});
            }
        }
        return json{};
    }

    audio_detail::ScopedJuceRuntime juce; ///< primero: el último en destruirse
    testing::DataDirGuard dataDir;
    std::unique_ptr<Engine> engine;
    EngineStartResult started;
    std::optional<EngineDiscoveryInfo> discovery;
    std::vector<std::unique_ptr<EngineClient>> clients;
};

/// Vigilante del sistema envuelto: mide cada poll() y anota en qué hilo corre (b-CA5).
struct PollProbe
{
    std::mutex mutex;
    std::vector<std::thread::id> threads;
    std::vector<double> pollUs;
    std::atomic<bool> polledThisTurn{false};
};

class ProbedWatch final : public ProcessWatch
{
public:
    ProbedWatch(std::unique_ptr<ProcessWatch> inner, std::shared_ptr<PollProbe> probe)
        : inner_(std::move(inner)), probe_(std::move(probe))
    {
    }
    bool watch(std::int64_t pid) override
    {
        return inner_->watch(pid);
    }
    std::vector<ProcessExit> poll() override
    {
        const auto start = Clock::now();
        auto exits = inner_->poll();
        const auto us = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
        std::lock_guard lock(probe_->mutex);
        probe_->threads.push_back(std::this_thread::get_id());
        probe_->pollUs.push_back(us);
        probe_->polledThisTurn = true;
        return exits;
    }

private:
    std::unique_ptr<ProcessWatch> inner_;
    std::shared_ptr<PollProbe> probe_;
};

double percentile(std::vector<double> values, double p)
{
    if (values.empty())
        return 0.0;
    std::sort(values.begin(), values.end());
    const auto index = static_cast<std::size_t>(p * static_cast<double>(values.size() - 1) + 0.5);
    return values[std::min(index, values.size() - 1)];
}

std::string narrow(const std::wstring& text)
{
    const int bytes =
        WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(bytes > 0 ? bytes : 0), '\0');
    if (bytes > 0)
        WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), bytes, nullptr,
                            nullptr);
    return out;
}
#endif // _WIN32
} // namespace

// --- b-CA4: valores por defecto de createEngine() (lógica pura)
// --------------------------------------------------------

TEST_CASE("ws198b defaults: watcher and launcher only where the role and mode ask for them", "[ws198b][defaults]")
{
    using R = EngineRole;
    using M = UiRelaunchMode;
    struct Row
    {
        R role;
        std::int64_t uiPid;
        M mode;
        bool watch;
        bool launcher;
    };
    const Row rows[] = {
        {R::Engine, 0, M::On, true, true},      {R::Engine, 42, M::On, true, true},
        {R::Engine, 0, M::Off, false, false},   {R::Engine, 42, M::Off, true, false},
        {R::Engine, 0, M::Log, true, false},    {R::Engine, 42, M::Log, true, false},
        {R::Headless, 0, M::Off, false, false}, {R::Headless, 42, M::Off, true, false},
        {R::Headless, 0, M::Log, true, false},  {R::Headless, 0, M::On, false, false}, // On no vale en headless
        {R::Headless, 42, M::On, true, false},  {R::SelfTest, 0, M::Off, false, false},
        {R::SelfTest, 42, M::On, false, false}, {R::ScanWorker, 42, M::On, false, false},
    };
    for (const auto& row : rows)
    {
        INFO("rol " << static_cast<int>(row.role) << " uiPid " << row.uiPid << " modo " << static_cast<int>(row.mode));
        const auto decided = decideUiSupervisionDefaults(row.role, row.uiPid, row.mode);
        CHECK(decided.watch == row.watch);
        CHECK(decided.launcher == row.launcher);
    }

    // Lo que pone applyLaunch() por rol, pasado por applyUiSupervisionDefaults().
    const auto fromArgs = [](std::vector<std::string> args)
    {
        EngineOptions options;
        const auto launch = parseEngineLaunch(args);
        REQUIRE(launch.has_value());
        applyLaunch(*launch, options);
        applyUiSupervisionDefaults(options);
        return options;
    };
    const auto engine = fromArgs({"--engine", "--audio=off"});
    CHECK(engine.processWatchFactory);
    CHECK(engine.uiLauncherFactory);
    const auto headless = fromArgs({"--headless", "--audio=off"});
    CHECK_FALSE(headless.processWatchFactory);
    CHECK_FALSE(headless.uiLauncherFactory);
    const auto headlessPid = fromArgs({"--headless", "--audio=off", "--ui-pid=1234"});
    CHECK(headlessPid.processWatchFactory);
    CHECK_FALSE(headlessPid.uiLauncherFactory);
    const auto headlessLog = fromArgs({"--headless", "--audio=off", "--ui-relaunch=log"});
    CHECK(headlessLog.processWatchFactory);
    CHECK_FALSE(headlessLog.uiLauncherFactory);
    const auto engineOff = fromArgs({"--engine", "--audio=off", "--ui-relaunch=off"});
    CHECK_FALSE(engineOff.processWatchFactory);
    CHECK_FALSE(engineOff.uiLauncherFactory);
    const auto selfTest = fromArgs({"--headless", "--selftest"});
    CHECK_FALSE(selfTest.processWatchFactory);
    CHECK_FALSE(selfTest.uiLauncherFactory);
}

TEST_CASE("ws198b defaults: injected factories are never replaced", "[ws198b][defaults]")
{
    EngineOptions options;
    options.role = EngineRole::Engine;
    options.uiRelaunch = UiRelaunchMode::On;
    int watchCalls = 0;
    int launcherCalls = 0;
    options.processWatchFactory = [&]
    {
        ++watchCalls;
        return std::unique_ptr<ProcessWatch>{};
    };
    options.uiLauncherFactory = [&]
    {
        ++launcherCalls;
        return std::unique_ptr<UiLauncher>{};
    };
    applyUiSupervisionDefaults(options);
    REQUIRE(options.processWatchFactory);
    REQUIRE(options.uiLauncherFactory);
    CHECK(options.processWatchFactory() == nullptr); // la fábrica es la del test
    CHECK(options.uiLauncherFactory() == nullptr);
    CHECK(watchCalls == 1);
    CHECK(launcherCalls == 1);
}

TEST_CASE("ws198b posix: the engine roles ignore SIGPIPE (no-op on Windows)", "[ws198b][posix]")
{
    ignoreBrokenPipeSignal(); // en Windows no hace nada; que exista y no falle
#if !defined(_WIN32)
    struct sigaction current{};
    REQUIRE(::sigaction(SIGPIPE, nullptr, &current) == 0);
    CHECK(current.sa_handler == SIG_IGN);
#else
    SUCCEED("Windows no tiene SIGPIPE: la escritura en una tubería sin lector falla sin matar al motor");
#endif
}

// --- b-CA4 (guardián): ningún archivo de pruebas, demos ni herramientas arranca un `--engine` real sin
// `--ui-relaunch=off|log` --------------------------------------------------------------------------------------------
//
// Desde WS-198 b un `--engine` relanza la interfaz (su propio ejecutable, con ventana) si muere el proceso que vigila.
// Si una prueba lanza un `--engine` real y su proceso muere (ctest lo mata por tiempo, un fallo), el motor abriría la
// app en el escritorio del usuario. Regla: en los tests de cada edición y en `tools/`, cada
// `--engine` lleva `--ui-relaunch=off` (o `log`) en la misma orden (esa línea o las 3 siguientes). No cuentan los
// comentarios, las líneas que sólo interpretan argumentos (parseEngineLaunch/applyLaunch cerca, o helpers de prueba
// como `apply(argv(`, `options({`, `parse({`, `fromArgs({`, `.find(`) ni las marcadas con `ws198-guard: sin proceso`.

namespace
{
// Se componen para que este archivo (que también se escanea) no contenga la bandera ni la marca literalmente.
const std::string kEngineFlag = std::string("--") + "engine";
const std::string kGuardMarker = std::string("ws198-guard: ") + "sin proceso";
// Se componen como las anteriores: este archivo se escanea y no debe contener estos textos literalmente.
const std::string kProcessClassName = std::string("Engine") + "Process";
const std::vector<std::string> kLaunchCalls = {std::string(".la") + "unch(", std::string("->la") + "unch("};

struct EngineFlagScan
{
    std::vector<std::string> unguarded; ///< `ruta:línea: texto` sin `--ui-relaunch=off|log`
    std::vector<std::string> guarded;   ///< lanzamientos con `--ui-relaunch=off|log`
    std::vector<std::string> parseOnly; ///< sólo interpretan argumentos (o marcados)
    /// WS-198 (c1): llamadas a `EngineProcess::launch` (vía nueva de lanzar el motor) sin `false` como último argumento
    /// (`relaunchUi`): con el valor por defecto (true) el motor lanzado abriría la app si su interfaz muriera.
    std::vector<std::string> unguardedProcessLaunches;
    std::size_t filesScanned = 0;
};

bool containsAny(const std::string& text, std::initializer_list<const char*> needles)
{
    return std::any_of(needles.begin(), needles.end(),
                       [&](const char* needle) { return text.find(needle) != std::string::npos; });
}

/// `--engine` como bandera (no `--engine-exe` ni `--engineX`).
bool hasEngineFlag(const std::string& text)
{
    for (auto at = text.find(kEngineFlag); at != std::string::npos; at = text.find(kEngineFlag, at + 1))
    {
        const auto next = at + kEngineFlag.size();
        if (next >= text.size())
            return true;
        const auto c = static_cast<unsigned char>(text[next]);
        if (!(std::isalnum(c) || c == '-' || c == '_'))
            return true;
    }
    return false;
}

bool isCppLike(const fs::path& file)
{
    const auto ext = file.extension().string();
    return ext == ".cpp" || ext == ".h" || ext == ".hpp" || ext == ".cc";
}

bool isScannedFile(const fs::path& file)
{
    const auto ext = file.extension().string();
    return isCppLike(file) || ext == ".py" || ext == ".sh" || ext == ".ps1" || ext == ".cmake" ||
           file.filename() == "CMakeLists.txt";
}

void scanFile(const fs::path& file, const std::string& relative, EngineFlagScan& out)
{
    std::ifstream in(file, std::ios::binary);
    std::vector<std::string> raw;
    std::string line;
    while (std::getline(in, line))
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        raw.push_back(line);
    }
    ++out.filesScanned;
    const bool cpp = isCppLike(file);
    std::vector<std::string> code; // sin comentarios de línea (`//` en C++, `#` en scripts y CMake)
    for (const auto& text : raw)
    {
        const auto at = text.find(cpp ? "//" : "#");
        code.push_back(at == std::string::npos ? text : text.substr(0, at));
    }
    const auto window = [&](std::size_t from, std::size_t to)
    {
        std::string joined;
        for (auto i = from; i <= to && i < code.size(); ++i)
            joined += code[i] + "\n";
        return joined;
    };
    for (std::size_t i = 0; i < code.size(); ++i)
    {
        if (!hasEngineFlag(code[i]))
            continue;
        const auto where = relative + ":" + std::to_string(i + 1) + ": " + raw[i];
        if (raw[i].find(kGuardMarker) != std::string::npos ||
            containsAny(window(i >= 3 ? i - 3 : 0, i + 3), {"parseEngineLaunch(", "applyLaunch("}) ||
            containsAny(code[i], {"apply(argv(", "options({", "parse({", "fromArgs({", ".find("}))
            out.parseOnly.push_back(where);
        else if (containsAny(window(i, i + 3), {"--ui-relaunch=off", "--ui-relaunch=log"}))
            out.guarded.push_back(where);
        else
            out.unguarded.push_back(where);
    }

    // --- WS-198 (c1): `EngineProcess::launch` debe pasar `relaunchUi = false` (último argumento) en pruebas y demos
    // ---
    if (!cpp || window(0, code.size()).find(kProcessClassName) == std::string::npos)
        return;
    for (std::size_t i = 0; i < code.size(); ++i)
    {
        for (const auto& call : kLaunchCalls)
        {
            const auto at = code[i].find(call);
            if (at == std::string::npos)
                continue;
            // La orden termina en `;` (puede ocupar varias líneas); se compara sin espacios.
            std::string statement = code[i].substr(at);
            for (auto j = i; statement.find(';') == std::string::npos && j + 1 < code.size() && j < i + 6;)
                statement += code[++j];
            statement = statement.substr(0, statement.find(';'));
            statement.erase(std::remove_if(statement.begin(), statement.end(),
                                           [](unsigned char c) { return std::isspace(c) != 0; }),
                            statement.end());
            if (statement.find(",false)") == std::string::npos && statement.find("relaunchUi") == std::string::npos)
                out.unguardedProcessLaunches.push_back(relative + ":" + std::to_string(i + 1) + ": " + raw[i]);
        }
    }
}

/// Escanea las pruebas de `core`, `free` y `pro` (sólo carpetas `tests`) y `tools` entero, bajo `root`.
EngineFlagScan scanEngineLaunches(const fs::path& root)
{
    EngineFlagScan out;
    for (const std::string top : {"core", "free", "pro", "tools"})
    {
        const auto base = root / top;
        std::error_code ec;
        if (!fs::is_directory(base, ec))
            continue;
        auto it = fs::recursive_directory_iterator(base, fs::directory_options::skip_permission_denied, ec);
        for (; !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
        {
            const auto name = it->path().filename().string();
            if (it->is_directory(ec))
            {
                if (name == "build" || name == "node_modules" || name == "__pycache__" || name.rfind('.', 0) == 0)
                    it.disable_recursion_pending();
                continue;
            }
            if (!isScannedFile(it->path()))
                continue;
            const auto relative = fs::relative(it->path(), root, ec).generic_string();
            if (top != "tools" && relative.find("/tests/") == std::string::npos)
                continue;
            scanFile(it->path(), relative, out);
        }
    }
    return out;
}

fs::path repositoryRoot()
{
    return fs::path(WS_PROTOCOL_DOC).parent_path().parent_path(); // <repo>/docs/protocol.md
}
} // namespace

TEST_CASE("ws198b guard: the scanner tells real engine launches from parsing and comments", "[ws198b][guard]")
{
    testing::DataDirGuard dir; // una carpeta temporal cualquiera hace de raíz del repositorio
    const auto write = [&](const std::string& relative, const std::string& text)
    {
        const auto file = dir.path / relative;
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << text;
    };
    const auto flag = kEngineFlag;
    write("tools/launch.py", "cmd = [exe, \"" + flag + "\", \"--audio=simulated\"]\n");            // sin off: falla
    write("tools/launch-ok.py", "cmd = [exe, \"" + flag + "\",\n       \"--ui-relaunch=off\"]\n"); // off en la orden
    write("tools/launch-on.sh", "\"$EXE\" " + flag + " --ui-relaunch=on &\n");                     // on: falla
    write("core/tests/a/Parse.cpp", "CHECK(parse({\"" + flag + "\"})->role == EngineRole::Engine);\n"); // sólo parsea
    write("core/tests/a/Comment.cpp", "// arranca `backlinedsp-free " + flag + "` en otro proceso\n");  // comentario
    write("core/ui/tests/Marked.cpp", "run(\"" + flag + "\"); // " + kGuardMarker + "\n");              // marcado
    write("core/ui/tests/Wide.cpp", "const std::wstring a = L\"" + flag + " --port=1\";\n"); // sin off: falla
    write("core/src/Product.cpp", "args.add(\"" + flag + "\");\n");                          // producto: no se escanea
    write("free/tests/Exe.cpp", "start(L\"" + flag + "-exe\");\n");                          // otra bandera: no cuenta
    // WS-198 (c1): el lanzamiento del proceso del motor sin `false` falla; con `false` (aunque ocupe varias líneas)
    // pasa
    const auto proc = kProcessClassName;
    const auto call = std::string(".la") + "unch(";
    write("core/ui/tests/LaunchBad.cpp",
          "#include \"" + proc + ".h\"\n" + proc + " p;\np" + call + "exe, {}, error);\n");
    write("core/ui/tests/LaunchTokenBad.cpp", proc + " p;\np" + call + "exe, {}, error, token);\n");
    write("core/ui/tests/LaunchOk.cpp", proc + " p;\nREQUIRE(p" + call + "exe,\n   {}, error, token,\n   false));\n");
    write("core/ui/tests/LaunchOther.cpp", "UiLauncher l;\nl" + call + ");\n"); // sin el proceso del motor: no cuenta

    const auto scan = scanEngineLaunches(dir.path);
    INFO("sin guardar: " << scan.unguarded.size() << ", guardados: " << scan.guarded.size()
                         << ", sólo parsean: " << scan.parseOnly.size());
    REQUIRE(scan.unguarded.size() == 3);
    CHECK(scan.unguarded[0].rfind("core/ui/tests/Wide.cpp:1:", 0) == 0);
    CHECK(std::any_of(scan.unguarded.begin(), scan.unguarded.end(),
                      [](const std::string& f) { return f.rfind("tools/launch.py:1:", 0) == 0; }));
    CHECK(std::any_of(scan.unguarded.begin(), scan.unguarded.end(),
                      [](const std::string& f) { return f.rfind("tools/launch-on.sh:1:", 0) == 0; }));
    REQUIRE(scan.guarded.size() == 1);
    CHECK(scan.guarded[0].rfind("tools/launch-ok.py:1:", 0) == 0);
    CHECK(scan.parseOnly.size() == 2); // Parse.cpp y Marked.cpp; Comment.cpp ni cuenta
    // WS-198 (c1): las dos llamadas sin `false` se detectan; la que lo lleva (en varias líneas) y la ajena, no
    REQUIRE(scan.unguardedProcessLaunches.size() == 2);
    CHECK(std::any_of(scan.unguardedProcessLaunches.begin(), scan.unguardedProcessLaunches.end(),
                      [](const std::string& f) { return f.rfind("core/ui/tests/LaunchBad.cpp:3:", 0) == 0; }));
    CHECK(std::any_of(scan.unguardedProcessLaunches.begin(), scan.unguardedProcessLaunches.end(),
                      [](const std::string& f) { return f.rfind("core/ui/tests/LaunchTokenBad.cpp:2:", 0) == 0; }));
}

TEST_CASE("ws198b guard: no test demo or tool starts a real engine without --ui-relaunch=off", "[ws198b][guard]")
{
    const auto root = repositoryRoot();
    REQUIRE(fs::is_directory(root / "core" / "tests"));
    const auto scan = scanEngineLaunches(root);
    std::string list;
    for (const auto& finding : scan.unguarded)
        list += "\n  " + finding;
    INFO("archivos escaneados: " << scan.filesScanned << "; lanzamientos guardados: " << scan.guarded.size());
    INFO("Cada `" << kEngineFlag
                  << "` real de una prueba, demo o herramienta lleva la bandera de relanzamiento a off "
                     "(o log) en la misma orden; si la línea no lanza ningún proceso, márcala con `// "
                  << kGuardMarker << "`. Sin guardar:" << list);
    CHECK(scan.unguarded.empty());
    CHECK(scan.filesScanned > 100);
    CHECK(scan.guarded.size() >= 3); // soak.py y los dos demos de WS-123: el escáner los ve
}

TEST_CASE("ws198c guard: no test or demo launches the engine from the UI with the relaunch left on",
          "[ws198b][ws198c][guard]")
{
    const auto scan = scanEngineLaunches(repositoryRoot());
    std::string list;
    for (const auto& finding : scan.unguardedProcessLaunches)
        list += "\n  " + finding;
    INFO("La interfaz lanza el motor con `--ui-pid`; con relaunchUi = true (el valor por defecto) el motor abriría la "
         "aplicacion con ventana si el proceso de la prueba muriera. Cada llamada de una prueba o demo pasa `false` "
         "como "
         "ultimo argumento. Sin `false`:"
         << list);
    CHECK(scan.unguardedProcessLaunches.empty());
}

TEST_CASE("ws198b guard list: every engine flag in tests demos and tools", "[.][ws198b-guard-list]")
{
    // WS198_GUARD_ROOT: escanear otra copia del árbol (la evidencia lo usa con los archivos de antes de la corrección).
    const auto other = getEnv("WS198_GUARD_ROOT");
    const auto root = other.empty() ? repositoryRoot() : fs::path(other);
    const auto scan = scanEngineLaunches(root);
    std::cout << "Raíz: " << root.generic_string() << "\n";
    std::cout << "Archivos escaneados (los tests de cada edición y tools/): " << scan.filesScanned << "\n";
    std::cout << "\n== Lanzan un " << kEngineFlag << " real SIN relanzamiento off|log (" << scan.unguarded.size()
              << ") ==\n";
    for (const auto& f : scan.unguarded)
        std::cout << "  " << f << "\n";
    std::cout << "\n== Lanzan un " << kEngineFlag << " real CON relanzamiento off|log (" << scan.guarded.size()
              << ") ==\n";
    for (const auto& f : scan.guarded)
        std::cout << "  " << f << "\n";
    std::cout << "\n== Sólo interpretan argumentos, sin proceso (" << scan.parseOnly.size() << ") ==\n";
    for (const auto& f : scan.parseOnly)
        std::cout << "  " << f << "\n";
    std::cout << "\n== WS-198 c1: lanzan el proceso del motor desde la interfaz SIN relaunchUi = false ("
              << scan.unguardedProcessLaunches.size() << ") ==\n";
    for (const auto& f : scan.unguardedProcessLaunches)
        std::cout << "  " << f << "\n";
    CHECK(scan.unguarded.empty());
    CHECK(scan.unguardedProcessLaunches.empty());
}

// --- b-CA3: comando del relanzamiento (sin lanzar nada)
// ---------------------------------------------------------------

TEST_CASE("ws198b launcher: the real UI command is the own executable with no arguments and no token",
          "[ws198b][launcher]")
{
    const auto own = currentExecutablePath();
    REQUIRE_FALSE(own.empty());
    CHECK(fs::exists(own));
    const auto command = uiLaunchCommand(); // lo que lanzaría el motor real: su propio ejecutable
    CHECK(command.executable == own);
    CHECK(command.args.empty()); // sin --engine ni --headless: arranca como interfaz y adopta el motor
    CHECK(command.workingDirectory == own.parent_path());
    CHECK(command.takeFocus == kRelaunchedUiTakesFocus);
    CHECK_FALSE(kRelaunchedUiTakesFocus);            // D2 (a), recomendada
    REQUIRE(command.removedEnvironment.size() == 2); // WS-230 (b): el nombre nuevo y el alias antiguo
    CHECK(command.removedEnvironment[0] == "BACKLINEDSP_ENGINE_TOKEN");
    CHECK(command.removedEnvironment[1] == "WORKSTAGE_ENGINE_TOKEN");
    const auto injected = uiLaunchCommand(kStubExe);
    CHECK(injected.executable == kStubExe);
    CHECK(injected.args.empty());
#if defined(_WIN32)
    CHECK(windowsCommandLine(command) == L"\"" + own.wstring() + L"\"");
    CHECK(windowsShowCommand(command) == SW_SHOWNOACTIVATE);
    UiLaunchCommand focused = command;
    focused.takeFocus = true;
    CHECK(windowsShowCommand(focused) == SW_SHOWNORMAL);
#endif
}

#if defined(_WIN32)

// --- b-CA1: vigilante de Windows con procesos reales
// ------------------------------------------------------------------

TEST_CASE("ws198b watch: a stub killed by the test shows up in poll within 500 ms with code 1", "[ws198b][watch]")
{
    REQUIRE(fs::exists(kStubExe));
    auto stub = launchStub();
    REQUIRE(stub != nullptr);
    auto watch = createSystemProcessWatch();
    REQUIRE(watch->watch(stub->pid()));
    CHECK(watch->poll().empty()); // vivo: nada

    const auto killedAt = Clock::now();
    stub->kill(1); // lo que deja «Finalizar tarea»
    std::vector<ProcessExit> exits;
    while (exits.empty() && msSince(killedAt) < 2000.0)
    {
        exits = watch->poll();
        if (exits.empty())
            std::this_thread::sleep_for(5ms);
    }
    const auto elapsed = msSince(killedAt);
    INFO("detectado a los " << elapsed << " ms");
    REQUIRE(exits.size() == 1);
    CHECK(elapsed <= 500.0);
    CHECK(exits[0].pid == stub->pid());
    REQUIRE(exits[0].exitCode.has_value());
    CHECK(*exits[0].exitCode == 1u);
    CHECK(watch->poll().empty()); // cada salida, una sola vez
}

TEST_CASE("ws198b watch: a stub that exits by itself reports its own code", "[ws198b][watch]")
{
    REQUIRE(fs::exists(kStubExe));
    for (const std::uint32_t code : {7u, 0u, 0xC0000409u})
    {
        INFO("código " << code);
        auto stub = launchStub({L"--exit-after-ms=300", L"--exit-code=" + std::to_wstring(code)});
        REQUIRE(stub != nullptr);
        auto watch = createSystemProcessWatch();
        REQUIRE(watch->watch(stub->pid()));
        std::vector<ProcessExit> exits;
        const auto start = Clock::now();
        while (exits.empty() && msSince(start) < 5000.0)
        {
            exits = watch->poll();
            std::this_thread::sleep_for(10ms);
        }
        REQUIRE(exits.size() == 1);
        REQUIRE(exits[0].exitCode.has_value());
        CHECK(*exits[0].exitCode == code);
    }
}

TEST_CASE("ws198b watch: a pid that does not exist or already exited is refused", "[ws198b][watch]")
{
    auto watch = createSystemProcessWatch();
    CHECK_FALSE(watch->watch(0));
    CHECK_FALSE(watch->watch(-5));
    CHECK_FALSE(watch->watch(0x1'0000'0000LL)); // más que un DWORD
    CHECK_FALSE(watch->watch(0x7FFFFFF0LL));    // nadie tiene ese pid

    auto stub = launchStub({L"--exit-after-ms=0"});
    REQUIRE(stub != nullptr);
    REQUIRE(stub->waitExit(5s).has_value());
    // Terminó, pero la prueba aún tiene su handle (el pid no se reutiliza): watch() lo abre, ve que ya terminó y dice
    // no.
    CHECK_FALSE(watch->watch(stub->pid()));
    CHECK(watch->poll().empty());
}

TEST_CASE("ws198b watch: the --ui-pid process must be older than the engine", "[ws198b][watch]")
{
    REQUIRE(fs::exists(kStubExe));
    auto stub = launchStub(); // nace después que este proceso, que hace de motor
    REQUIRE(stub != nullptr);

    SystemProcessWatchOptions asLauncher;
    asLauncher.launcherPid = stub->pid();
    auto strict = createSystemProcessWatch(asLauncher);
    CHECK_FALSE(strict->watch(stub->pid())); // un proceso más nuevo que el motor no es la interfaz que lo lanzó

    auto normal = createSystemProcessWatch(); // hello.pid o un relanzado: sin esa condición
    CHECK(normal->watch(stub->pid()));

    SystemProcessWatchOptions self;
    self.launcherPid = static_cast<std::int64_t>(GetCurrentProcessId());
    auto older = createSystemProcessWatch(self);
    CHECK(older->watch(self.launcherPid)); // nació a la vez que el «motor»: se acepta
}

TEST_CASE("ws198b watch: watching the same pid twice opens one handle and reports one exit", "[ws198b][watch]")
{
    REQUIRE(fs::exists(kStubExe));
    auto stub = launchStub();
    REQUIRE(stub != nullptr);
    const auto before = systemProcessCounters();
    auto watch = createSystemProcessWatch();
    REQUIRE(watch->watch(stub->pid()));
    REQUIRE(watch->watch(stub->pid())); // la interfaz se reconecta y vuelve a decir su pid
    CHECK(systemProcessCounters().processesOpened - before.processesOpened == 1);
    stub->kill(1);
    REQUIRE(stub->waitExit(5s).has_value());
    const auto exits = watch->poll();
    CHECK(exits.size() == 1);
    CHECK(watch->poll().empty());
}

// --- b-CA3: el lanzador del sistema con el señuelo como ejecutable ---------------------------------------------------

TEST_CASE("ws198b launcher: the stub launched by the system launcher has no role args no focus no engine pipe and "
          "no token",
          "[ws198b][launcher]")
{
    REQUIRE(fs::exists(kStubExe));
    testing::DataDirGuard dir;
    const auto report = dir.path / "stub-launch.txt";
    const std::uint64_t testStart = nowTicks();
    std::int64_t pid = 0;
    {
        // El motor real tiene la llave de WS-110 en su entorno sólo un instante; aquí se pone a propósito para ver que
        // el lanzador no la pasa. La salida estándar de este proceso, bajo ctest, es una tubería.
        ScopedEnv token("BACKLINEDSP_ENGINE_TOKEN", "0123456789abcdef0123456789abcdef");
        ScopedEnv out("WS198_STUB_OUT", report.string());
        ScopedEnv life("WS198_STUB_EXIT_AFTER_MS", "15000"); // tope propio por si la prueba fallara antes de matarlo
        auto launcher = createSystemUiLauncher(kStubExe);
        const auto before = systemProcessCounters();
        const auto launched = launcher->launch();
        REQUIRE(launched.has_value());
        pid = *launched;
        CHECK(systemProcessCounters().launches - before.launches == 1);
    }
    auto values = waitStubReport(report, 10s);
    const bool killed = killRelaunchedStub(pid, testStart, 0);
    REQUIRE(values.count("end") == 1);
    INFO(readWholeFile(report));
    CHECK(values["pid"] == std::to_string(pid));
    CHECK(values["argc"] == "0"); // sin argumentos de rol
    CHECK(values["args"].empty());
    CHECK(values["useShowWindow"] == "1"); // STARTF_USESHOWWINDOW
    CHECK(values["showWindow"] == std::to_string(SW_SHOWNOACTIVATE));
    CHECK(values["stdout"] != "pipe"); // ni la tubería del motor ni ninguna otra
    CHECK(values["stderr"] != "pipe");
    CHECK(values["console"] == "0"); // DETACHED_PROCESS: ni consola ni ventana
    CHECK(values["token"] == "(ninguno)");
    CHECK(killed);
}

TEST_CASE("ws198b handoff: the launcher hands its process handle to the watcher", "[ws198b][watch][launcher]")
{
    REQUIRE(fs::exists(kStubExe));
    const std::uint64_t testStart = nowTicks();
    auto handoff = std::make_shared<LaunchHandoff>();
    auto watch = createSystemProcessWatch(SystemProcessWatchOptions{0, handoff});
    auto launcher = createSystemUiLauncher(kStubExe, handoff);

    std::optional<std::int64_t> pid;
    {
        ScopedEnv life("WS198_STUB_EXIT_AFTER_MS", "15000"); // tope propio del señuelo
        pid = launcher->launch();
    }
    REQUIRE(pid.has_value());
    CHECK(handoff->pending() == 1); // el handle de CreateProcessW sigue abierto: el pid no se puede reutilizar
    const auto before = systemProcessCounters();
    REQUIRE(watch->watch(*pid));
    const auto after = systemProcessCounters();
    CHECK(handoff->pending() == 0);
    CHECK(after.handoffsTaken - before.handoffsTaken == 1); // sin OpenProcess
    CHECK(watch->poll().empty());
    REQUIRE(killRelaunchedStub(*pid, testStart, 1));
    std::vector<ProcessExit> exits;
    for (int i = 0; i < 200 && exits.empty(); ++i)
    {
        exits = watch->poll();
        if (exits.empty())
            std::this_thread::sleep_for(5ms);
    }
    REQUIRE(exits.size() == 1);
    CHECK(exits[0].pid == *pid);
    CHECK(exits[0].exitCode == std::optional<std::uint32_t>(1u));

    // Uno que ya terminó antes de vigilarlo: como cualquier pid terminado, watch() dice no y no queda nada pendiente.
    std::optional<std::int64_t> quick;
    {
        ScopedEnv life("WS198_STUB_EXIT_AFTER_MS", "0");
        quick = launcher->launch();
    }
    REQUIRE(quick.has_value());
    std::this_thread::sleep_for(500ms);
    CHECK_FALSE(watch->watch(*quick));
    CHECK(handoff->pending() == 0);

    // Lo que nadie recoge no se acumula sin fin: como mucho kMaxPending (y se cierra al destruir la entrega).
    {
        ScopedEnv life("WS198_STUB_EXIT_AFTER_MS", "0");
        for (std::size_t i = 0; i < LaunchHandoff::kMaxPending + 2; ++i)
            REQUIRE(launcher->launch().has_value());
    }
    CHECK(handoff->pending() == LaunchHandoff::kMaxPending);
}

TEST_CASE("ws198b launcher: a missing executable gives no pid", "[ws198b][launcher]")
{
    const auto before = systemProcessCounters();
    auto launcher = createSystemUiLauncher(fs::temp_directory_path() / "ws198b-no-existe" / "nada.exe");
    CHECK_FALSE(launcher->launch().has_value());
    CHECK(systemProcessCounters().launches == before.launches);
}

// --- b-CA4: --headless sin --ui-pid no abre ningún handle de proceso -------------------------------------------------

TEST_CASE("ws198b defaults: a headless engine without --ui-pid opens no process handle but with --ui-pid it watches",
          "[ws198b][defaults][engine]")
{
    REQUIRE(fs::exists(kStubExe));
    auto uiStub = launchStub();
    auto helloStub = launchStub();
    REQUIRE((uiStub != nullptr && helloStub != nullptr));
    const auto headless = [](std::vector<std::string> args)
    {
        return [args](EngineOptions& options)
        {
            const auto launch = parseEngineLaunch(args);
            REQUIRE(launch.has_value());
            applyLaunch(*launch, options); // lo mismo que el ejecutable con esos argumentos
        };
    };

    {
        const auto before = systemProcessCounters();
        InProcessRig rig(headless({"--headless", "--audio=off"}));
        // Una interfaz de escritorio que declara un pid real: sin vigilante, nadie lo abre.
        REQUIRE(rig.connect(ClientKind::DesktopUi, helloStub->pid(), "ui") != nullptr);
        rig.pumpFor(700ms);
        const auto after = systemProcessCounters();
        CHECK(after.watchesCreated == before.watchesCreated);
        CHECK(after.processesOpened == before.processesOpened);
        CHECK(after.launches == before.launches);
    }
    {
        const auto before = systemProcessCounters();
        InProcessRig rig(headless({"--headless", "--audio=off", "--ui-pid=" + std::to_string(uiStub->pid())}));
        REQUIRE(rig.connect(ClientKind::DesktopUi, helloStub->pid(), "ui") != nullptr);
        rig.pumpFor(700ms);
        const auto after = systemProcessCounters();
        CHECK(after.watchesCreated - before.watchesCreated == 1);
        // --ui-pid nació después que este proceso (el «motor»): se rechaza; el pid de hello sí se abre.
        CHECK(after.processesOpened - before.processesOpened == 1);
        CHECK(after.launches == before.launches); // headless: nunca un lanzador
    }
}

// --- política + vigilante + lanzador del sistema (apuntado al señuelo) en un motor en proceso
// -------------------------

TEST_CASE("ws198b engine: the system watcher and a launcher pointed at the stub relaunch three times and then give up",
          "[ws198b][engine]")
{
    REQUIRE(fs::exists(kStubExe));
    const std::uint64_t testStart = nowTicks();
    auto firstUi = launchStub(); // antes de WS198_STUB_OUT_DIR: en la carpeta sólo escriben los que relanza el motor
    REQUIRE(firstUi != nullptr);
    testing::DataDirGuard outDir;
    ScopedEnv out("WS198_STUB_OUT_DIR", outDir.path.string());

    const auto before = systemProcessCounters();
    InProcessRig rig(
        [](EngineOptions& options)
        {
            options.role = EngineRole::Engine;
            options.uiRelaunch = UiRelaunchMode::On;
            // Vigilante y lanzador del sistema con la entrega de handles compartida (como los pone createEngine), pero
            // el lanzador apunta al SEÑUELO (nunca a este ejecutable).
            auto handoff = std::make_shared<LaunchHandoff>();
            options.processWatchFactory = [handoff]
            { return createSystemProcessWatch(SystemProcessWatchOptions{0, handoff}); };
            options.uiLauncherFactory = [handoff] { return createSystemUiLauncher(kStubExe, handoff); };
        });
    auto* ui = rig.connect(ClientKind::DesktopUi, firstUi->pid(), "ui");
    auto* cli = rig.connect(ClientKind::Cli, 0, "observer");
    REQUIRE((ui != nullptr && cli != nullptr));
    CHECK(systemProcessCounters().watchesCreated - before.watchesCreated == 1);

    // La interfaz cae: su proceso muere (código 1) y su socket se cierra sin bye.
    firstUi->kill(1);
    ui->close();

    std::vector<std::int64_t> relaunched;
    const auto readNewStubs = [&]
    {
        std::vector<std::int64_t> fresh;
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator(outDir.path, ec))
        {
            if (entry.path().extension() != ".txt")
                continue;
            auto values = readStubReport(entry.path());
            if (values.count("end") == 0)
                continue;
            const auto pid = std::stoll(values["pid"]);
            if (std::find(relaunched.begin(), relaunched.end(), pid) != relaunched.end())
                continue;
            CHECK(values["argc"] == "0");
            CHECK(values["showWindow"] == std::to_string(SW_SHOWNOACTIVATE));
            CHECK(values["console"] == "0");
            fresh.push_back(pid);
        }
        return fresh;
    };

    for (int round = 1; round <= 3; ++round)
    {
        INFO("relanzamiento " << round);
        std::vector<std::int64_t> fresh;
        REQUIRE(rig.pumpUntil(
            [&]
            {
                fresh = readNewStubs();
                return !fresh.empty();
            },
            10s));
        REQUIRE(fresh.size() == 1);
        relaunched.push_back(fresh[0]);
        rig.pumpFor(300ms); // el motor ya lo vigila (watch() justo después de lanzarlo)
        // El relanzado también cae (antes de conectar): cuenta como otra pérdida.
        CHECK(killRelaunchedStub(fresh[0], testStart, 1));
    }

    // El cuarto no se lanza: gaveUp.
    REQUIRE(rig.pumpUntil(
        [&]
        {
            const auto state = rig.state(*cli);
            return state["engine"]["uiLoss"].is_object() && state["engine"]["uiLoss"]["gaveUp"] == true;
        },
        10s));
    rig.pumpFor(2500ms);
    CHECK(readNewStubs().empty());
    const auto state = rig.state(*cli);
    INFO(state["engine"]["uiLoss"].dump());
    CHECK(state["engine"]["uiLoss"]["relaunches"] == 3);
    CHECK(state["engine"]["uiLoss"]["id"] == 4);
    CHECK(systemProcessCounters().launches - before.launches == 3);
    CHECK(systemProcessCounters().handoffsTaken - before.handoffsTaken == 3); // cada relanzado, con el handle entregado
    CHECK_FALSE(rig.engine->shutdownRequested()); // el motor sigue: nunca se apaga solo (D1 A)
    for (const auto pid : relaunched)
        killRelaunchedStub(pid, testStart, 1); // por si alguno siguiera vivo
}

// --- b-CA5: coste del sondeo y en qué hilo corre
// ----------------------------------------------------------------------

TEST_CASE("ws198b cost: poll with two watched processes runs on the pump thread and costs under 50 us",
          "[ws198b][cost]")
{
    REQUIRE(fs::exists(kStubExe));
    auto a = launchStub();
    auto b = launchStub();
    REQUIRE((a != nullptr && b != nullptr));

    // 1) El vigilante solo, con dos procesos vivos.
    {
        auto watch = createSystemProcessWatch();
        REQUIRE(watch->watch(a->pid()));
        REQUIRE(watch->watch(b->pid()));
        std::vector<double> us;
        us.reserve(2000);
        for (int i = 0; i < 2000; ++i)
        {
            const auto start = Clock::now();
            const auto exits = watch->poll();
            us.push_back(std::chrono::duration<double, std::micro>(Clock::now() - start).count());
            REQUIRE(exits.empty());
        }
        INFO("poll(): mediana " << percentile(us, 0.5) << " us, p99 " << percentile(us, 0.99) << " us");
        CHECK(percentile(us, 0.5) <= 50.0);
    }

    // 2) En el motor, con el audio simulado en marcha: poll() sólo desde el hilo que bombea.
    auto probe = std::make_shared<PollProbe>();
    InProcessRig rig(
        [probe](EngineOptions& options)
        {
            options.role = EngineRole::Headless;
            options.uiRelaunch = UiRelaunchMode::Log;
            options.audio = EngineAudioMode::Device;
            options.audioEngineFactory = []
            {
                audio_detail::SimulatedAudioOptions simulated;
                return audio_detail::createSimulatedAudioEngine(simulated);
            };
            options.pluginFormats = [] { return std::vector<std::unique_ptr<PluginFormat>>{}; };
            options.processWatchFactory = [probe]
            { return std::make_unique<ProbedWatch>(createSystemProcessWatch(), probe); };
        });
    REQUIRE(rig.connect(ClientKind::DesktopUi, a->pid(), "ui-a") != nullptr);
    REQUIRE(rig.connect(ClientKind::DesktopUi, b->pid(), "ui-b") != nullptr);
    rig.pumpFor(1500ms);
    std::lock_guard lock(probe->mutex);
    REQUIRE(probe->threads.size() >= 4);
    const auto pumpThread = std::this_thread::get_id();
    CHECK(std::all_of(probe->threads.begin(), probe->threads.end(),
                      [&](const std::thread::id& id) { return id == pumpThread; }));
}

// Medida de WS-198 b (oculta: no corre en ctest). Criterio fijado ANTES de medir (WS-198, b-CA5): con
// dos procesos vigilados, (1) ProcessWatch::poll() p99 <= 50 us; (2) una vuelta de Engine::pump() que incluye el
// sondeo, con el motor sin audio, mediana <= 50 us; (3) todas las llamadas a poll() en el hilo que bombea (nunca en el
// de audio).
TEST_CASE("ws198b measure: cost of the system watcher with two processes", "[.][ws198b-measure]")
{
    REQUIRE(fs::exists(kStubExe));
    auto a = launchStub();
    auto b = launchStub();
    REQUIRE((a != nullptr && b != nullptr));
    std::cout
        << "Criterio (fijado antes de medir): poll() p99 <= 50 us; vuelta de pump() con sondeo (sin audio) mediana "
           "<= 50 us; poll() siempre en el hilo de pump()\n";

    {
        auto watch = createSystemProcessWatch();
        REQUIRE(watch->watch(a->pid()));
        REQUIRE(watch->watch(b->pid()));
        std::vector<double> us;
        us.reserve(10000);
        for (int i = 0; i < 10000; ++i)
        {
            const auto start = Clock::now();
            const auto exits = watch->poll();
            us.push_back(std::chrono::duration<double, std::micro>(Clock::now() - start).count());
            REQUIRE(exits.empty());
        }
        std::cout << std::fixed << std::setprecision(2) << "(1) poll() con 2 procesos vivos, 10000 llamadas: mediana "
                  << percentile(us, 0.5) << " us, p99 " << percentile(us, 0.99) << " us, max " << percentile(us, 1.0)
                  << " us -> " << (percentile(us, 0.99) <= 50.0 ? "CUMPLE" : "NO CUMPLE") << "\n";
    }

    for (const bool audio : {false, true})
    {
        auto probe = std::make_shared<PollProbe>();
        InProcessRig rig(
            [probe, audio](EngineOptions& options)
            {
                options.role = EngineRole::Headless;
                options.uiRelaunch = UiRelaunchMode::Log;
                if (audio)
                {
                    options.audio = EngineAudioMode::Device;
                    options.audioEngineFactory = []
                    {
                        audio_detail::SimulatedAudioOptions simulated;
                        return audio_detail::createSimulatedAudioEngine(simulated);
                    };
                    options.pluginFormats = [] { return std::vector<std::unique_ptr<PluginFormat>>{}; };
                }
                options.processWatchFactory = [probe]
                { return std::make_unique<ProbedWatch>(createSystemProcessWatch(), probe); };
            });
        REQUIRE(rig.connect(ClientKind::DesktopUi, a->pid(), "ui-a") != nullptr);
        REQUIRE(rig.connect(ClientKind::DesktopUi, b->pid(), "ui-b") != nullptr);
        rig.pumpFor(1000ms); // arranque (con audio: abre el simulado)
        std::vector<double> withPoll;
        std::vector<double> withoutPoll;
        const auto end = Clock::now() + (audio ? 10s : 30s); // sin audio, 30 s: ~120 vueltas con sondeo
        while (Clock::now() < end)
        {
            probe->polledThisTurn = false;
            const auto start = Clock::now();
            rig.engine->pump();
            const auto us = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
            (probe->polledThisTurn ? withPoll : withoutPoll).push_back(us);
            rig.juce.runFor(1);
        }
        std::lock_guard lock(probe->mutex);
        const auto pumpThread = std::this_thread::get_id();
        const bool sameThread = std::all_of(probe->threads.begin(), probe->threads.end(),
                                            [&](const std::thread::id& id) { return id == pumpThread; });
        std::cout << std::fixed << std::setprecision(2) << "(" << (audio ? "3" : "2") << ") pump() "
                  << (audio ? "con audio simulado, 10 s" : "sin audio, 30 s")
                  << ": vueltas con sondeo n=" << withPoll.size() << " mediana " << percentile(withPoll, 0.5)
                  << " us p99 " << percentile(withPoll, 0.99) << " us max " << percentile(withPoll, 1.0)
                  << " us | sin sondeo n=" << withoutPoll.size() << " mediana " << percentile(withoutPoll, 0.5)
                  << " us p99 " << percentile(withoutPoll, 0.99)
                  << " us | poll() dentro del motor: n=" << probe->pollUs.size() << " mediana "
                  << percentile(probe->pollUs, 0.5) << " us max " << percentile(probe->pollUs, 1.0)
                  << " us | poll() siempre en el hilo de pump(): " << (sameThread ? "sí" : "NO");
        if (!audio)
            std::cout << " -> " << (percentile(withPoll, 0.5) <= 50.0 ? "CUMPLE" : "NO CUMPLE");
        std::cout << "\n";
        CHECK(sameThread);
    }
}

#endif // _WIN32

#if !defined(_WIN32)
// --- POSIX (macOS/Linux): ESCRITAS SIN COMPILAR NI EJECUTAR en la máquina de desarrollo (blocked (mac))
// -------------------

namespace
{
/// Mata por pid un señuelo lanzado por la prueba (es hijo nuestro: el pid no puede ser de otro hasta recogerlo).
void killChildStub(std::int64_t pid)
{
    ::kill(static_cast<pid_t>(pid), SIGKILL);
    int status = 0;
    ::waitpid(static_cast<pid_t>(pid), &status, 0);
}
} // namespace

TEST_CASE("ws198b posix launcher: the stub runs with no args and stdio on dev null in its own session without token",
          "[ws198b][launcher][posix]")
{
    REQUIRE(fs::exists(kStubExe));
    testing::DataDirGuard dir;
    const auto report = dir.path / "stub-launch.txt";
    std::int64_t pid = 0;
    {
        ScopedEnv token("BACKLINEDSP_ENGINE_TOKEN", "0123456789abcdef0123456789abcdef");
        ScopedEnv out("WS198_STUB_OUT", report.string());
        ScopedEnv life("WS198_STUB_EXIT_AFTER_MS", "15000");
        const auto launched = createSystemUiLauncher(kStubExe)->launch();
        REQUIRE(launched.has_value());
        pid = *launched;
    }
    auto values = waitStubReport(report, 10s);
    killChildStub(pid);
    REQUIRE(values.count("end") == 1);
    CHECK(values["pid"] == std::to_string(pid));
    CHECK(values["argc"] == "0");
    CHECK(values["stdout"] == "char"); // /dev/null
    CHECK(values["stderr"] == "char");
    CHECK(values["sid"] == std::to_string(pid)); // nueva sesión: líder de su propia sesión
    CHECK(values["token"] == "(ninguno)");
}

TEST_CASE("ws198b posix watch: a launched stub killed by the test shows up in poll and is reaped",
          "[ws198b][watch][posix]")
{
    REQUIRE(fs::exists(kStubExe));
    ScopedEnv life("WS198_STUB_EXIT_AFTER_MS", "15000");
    const auto launched = createSystemUiLauncher(kStubExe)->launch();
    REQUIRE(launched.has_value());
    auto watch = createSystemProcessWatch();
    REQUIRE(watch->watch(*launched));
    CHECK(watch->poll().empty());
    const auto killedAt = Clock::now();
    ::kill(static_cast<pid_t>(*launched), SIGKILL);
    std::vector<ProcessExit> exits;
    while (exits.empty() && msSince(killedAt) < 2000.0)
    {
        exits = watch->poll();
        if (exits.empty())
            std::this_thread::sleep_for(5ms);
    }
    INFO("detectado a los " << msSince(killedAt) << " ms");
    REQUIRE(exits.size() == 1);
    CHECK(msSince(killedAt) <= 500.0);
    CHECK_FALSE(exits[0].exitCode.has_value()); // muerto por una señal: sin código
    int status = 0;
    CHECK(::waitpid(static_cast<pid_t>(*launched), &status, WNOHANG) == -1); // ya recogido: sin zombi
}

TEST_CASE("ws198b posix watch: the exit code of a launched child that exits by itself", "[ws198b][watch][posix]")
{
    REQUIRE(fs::exists(kStubExe));
    ScopedEnv life("WS198_STUB_EXIT_AFTER_MS", "200");
    const auto launched = createSystemUiLauncher(kStubExe)->launch(); // sale con 0 a los 200 ms
    REQUIRE(launched.has_value());
    auto watch = createSystemProcessWatch();
    REQUIRE(watch->watch(*launched));
    std::vector<ProcessExit> exits;
    const auto start = Clock::now();
    while (exits.empty() && msSince(start) < 5000.0)
    {
        exits = watch->poll();
        std::this_thread::sleep_for(10ms);
    }
    REQUIRE(exits.size() == 1);
    REQUIRE(exits[0].exitCode.has_value());
    CHECK(*exits[0].exitCode == 0u);
}
#endif // !_WIN32

// --- b-CA2: motor FUERA de proceso (backlinedsp-free --headless) y señuelo
// ------------------------------------------------

#if defined(_WIN32)
namespace
{
/// Preparación común de b-CA2: señuelo vivo, motor con `--ui-pid` del señuelo, interfaz de escritorio que declara ese
/// pid y un observador CLI con los medidores suscritos.
struct Ca2Rig
{
    std::unique_ptr<TestProcess> stub;
    OutOfProcessEngine engine;
    std::unique_ptr<EngineClient> ui;
    Observer observer;

    void start(const std::vector<std::wstring>& relaunchArgs)
    {
        REQUIRE(fs::exists(kStubExe));
        INFO("hace falta backlinedsp-free compilado con este arbol: " << kEngineExe.string());
        REQUIRE(fs::exists(kEngineExe));
        stub = launchStub();
        REQUIRE(stub != nullptr);
        std::vector<std::wstring> args{L"--ui-pid=" + std::to_wstring(stub->pid())};
        args.insert(args.end(), relaunchArgs.begin(), relaunchArgs.end());
        REQUIRE(engine.start(args));
        ui = connectClient(engine.port, engine.discovery->token, ClientKind::DesktopUi, stub->pid(), "ui-stub");
        REQUIRE(ui != nullptr);
        observer.client = connectClient(engine.port, engine.discovery->token, ClientKind::Cli, 0, "observer");
        REQUIRE(observer.client != nullptr);
        const auto subscribed = observer.call(MetersSubscribe{});
        REQUIRE(subscribed.has_value());
        REQUIRE(subscribed->ok);
        const auto state = observer.state();
        CHECK(state["engine"]["role"] == "headless");
        CHECK(state["engine"]["uiLoss"].is_null());
    }

    /// Espera hasta `timeout` a que `engine.uiLoss` cumpla `done`; devuelve el último estado visto.
    json waitLoss(const std::function<bool(const json&)>& done, std::chrono::milliseconds timeout)
    {
        const auto deadline = Clock::now() + timeout;
        json loss;
        while (Clock::now() < deadline)
        {
            loss = observer.state()["engine"]["uiLoss"];
            if (done(loss))
                return loss;
            std::this_thread::sleep_for(50ms);
        }
        return loss;
    }

    void close()
    {
        if (ui)
            ui->close();
        const auto code = engine.shutdown(*observer.client);
        observer.client->close();
        CHECK(code == std::optional<std::uint32_t>(0u)); // salió con engine.shutdown y código 0, sin matarlo
    }
};
} // namespace

TEST_CASE("ws198b process: killing the stub makes the engine record uiLoss with relaunches 1 within 2 s and the audio "
          "keeps running",
          "[ws198b][process]")
{
    Ca2Rig rig;
    rig.start({L"--ui-relaunch=log"});

    // Antes: el audio pasa (los medidores llegan con seq creciente).
    rig.observer.drain();
    std::this_thread::sleep_for(500ms);
    rig.observer.drain();
    const auto seqBefore = rig.observer.metersSeq;
    CHECK(seqBefore > 0);

    const auto killedAt = Clock::now();
    rig.stub->kill(1); // «Finalizar tarea» sobre la interfaz
    rig.ui->close();   // su socket se cierra sin bye
    const auto loss = rig.waitLoss([](const json& l) { return l.is_object() && l["relaunches"] == 1; },
                                   std::chrono::milliseconds(4000));
    const auto elapsed = msSince(killedAt);
    INFO("uiLoss: " << loss.dump() << " a los " << elapsed << " ms");
    REQUIRE(loss.is_object());
    CHECK(loss["relaunches"] == 1);
    CHECK(loss["cause"] == "killed");
    CHECK(loss["gaveUp"] == false);
    CHECK(elapsed <= 2000.0);

    // La línea de log del modo Log (stderr del motor).
    const auto logDeadline = Clock::now() + 3s;
    while (Clock::now() < logDeadline && rig.engine.output().find(kLogLine) == std::string::npos)
        std::this_thread::sleep_for(50ms);
    INFO(rig.engine.output());
    CHECK(rig.engine.output().find(kLogLine) != std::string::npos);

    // Los 5 s siguientes: el motor contesta pong y el audio sigue (los medidores avanzan). pong.audioBlocks vale 0 en
    // este motor (EngineImpl::makePong); el contador que avanza es `meters.seq`, que publica el callback de audio.
    auto heartbeat = connectClient(rig.engine.port, rig.engine.discovery->token, ClientKind::Cli, 0, "heartbeat");
    REQUIRE(heartbeat != nullptr);
    const auto windowStart = Clock::now();
    std::uint64_t seq = 0;
    int pongs = 0;
    int lost = 0;
    std::uint64_t lastMeters = rig.observer.metersSeq;
    int meterSteps = 0;
    while (msSince(windowStart) < 5000.0)
    {
        if (pingPong(*heartbeat, ++seq, 1000ms))
            ++pongs;
        else
            ++lost;
        rig.observer.drain();
        if (rig.observer.metersSeq > lastMeters)
        {
            ++meterSteps;
            lastMeters = rig.observer.metersSeq;
        }
        std::this_thread::sleep_for(200ms);
    }
    heartbeat->close();
    INFO("pongs " << pongs << ", perdidos " << lost << ", meters.seq " << seqBefore << " -> " << lastMeters);
    CHECK(lost == 0);
    CHECK(pongs >= 15);
    CHECK(lastMeters > seqBefore);
    CHECK(meterSteps >= 15); // avanza en cada vuelta de 5 s, no sólo al final
    CHECK(rig.engine.process->running());

    rig.close();
}

TEST_CASE("ws198b process: bye and exit 0 of the stub leave uiLoss null after 3 s", "[ws198b][process]")
{
    Ca2Rig rig;
    rig.start({L"--ui-relaunch=log"});
    rig.ui->send(ClientMessage{Bye{"ui-closed"}});
    std::this_thread::sleep_for(100ms);
    rig.ui->close();
    rig.stub->kill(0); // salida normal (código 0)
    REQUIRE(rig.stub->waitExit(5s) == std::optional<std::uint32_t>(0u));
    std::this_thread::sleep_for(3s);
    const auto state = rig.observer.state();
    CHECK(state["engine"]["uiLoss"].is_null());
    CHECK(rig.engine.output().find(kLogLine) == std::string::npos);
    rig.close();
}

TEST_CASE("ws198b process: without --ui-relaunch the loss is recorded with relaunches 0", "[ws198b][process]")
{
    Ca2Rig rig;
    rig.start({}); // --headless sin --ui-relaunch = off (el vigilante existe porque hay --ui-pid)
    rig.stub->kill(1);
    rig.ui->close();
    const auto loss = rig.waitLoss([](const json& l) { return l.is_object(); }, 4000ms);
    INFO(loss.dump());
    REQUIRE(loss.is_object());
    CHECK(loss["relaunches"] == 0);
    CHECK(loss["cause"] == "killed");
    std::this_thread::sleep_for(1500ms);
    CHECK(rig.observer.state()["engine"]["uiLoss"]["relaunches"] == 0);
    CHECK(rig.engine.output().find(kLogLine) == std::string::npos);
    rig.close();
}
#else
TEST_CASE("ws198b process: out-of-process tests need Windows", "[ws198b][process]")
{
    SKIP("blocked (mac): falta el guion de prueba para macOS");
}
#endif // _WIN32

// --- 08-funcionamiento: la historia completa contada paso a paso (oculto; lo ejecuta 08-funcionamiento.sh) -----------

#if defined(_WIN32)
TEST_CASE("ws198b demo: real processes step by step", "[.][ws198b-demo]")
{
    const auto t0 = Clock::now();
    const auto say = [&](const std::string& text)
    { std::cout << "[" << std::fixed << std::setprecision(0) << msSince(t0) << " ms] " << text << std::endl; };
    REQUIRE(fs::exists(kStubExe));
    REQUIRE(fs::exists(kEngineExe));

    say("1. Lanzo el señuelo de interfaz S1 (consola, sin ventana): " + kStubExe.filename().string());
    auto s1 = launchStub();
    REQUIRE(s1 != nullptr);
    say("   S1 pid=" + std::to_string(s1->pid()));

    OutOfProcessEngine engine;
    say("2. Lanzo el motor con BACKLINEDSP_DATA_DIR temporal (" + engine.dataDir.path.string() + ")");
    REQUIRE(engine.start({L"--ui-pid=" + std::to_wstring(s1->pid()), L"--ui-relaunch=log"}));
    std::cout << "   $ backlinedsp-free.exe " << narrow(engine.commandLine) << std::endl;
    say("   motor pid=" + std::to_string(engine.process->pid()) + " puerto=" + std::to_string(engine.port) +
        " engine.json role=" + engine.discovery->role.value_or("(sin rol)"));

    auto ui = connectClient(engine.port, engine.discovery->token, ClientKind::DesktopUi, s1->pid(), "ui-s1");
    REQUIRE(ui != nullptr);
    Observer observer;
    observer.client = connectClient(engine.port, engine.discovery->token, ClientKind::Cli, 0, "observer");
    REQUIRE(observer.client != nullptr);
    REQUIRE(observer.call(MetersSubscribe{}).has_value());
    auto state = observer.state();
    say("3. Conectado como interfaz de escritorio con hello.pid=" + std::to_string(s1->pid()) +
        "; engine.role=" + state["engine"]["role"].dump() + " engine.uiLoss=" + state["engine"]["uiLoss"].dump() +
        " audio=" + state["engine"]["audio"]["state"].dump());
    std::this_thread::sleep_for(500ms);
    observer.drain();
    const auto seqBefore = observer.metersSeq;
    say("   meters.seq=" + std::to_string(seqBefore) + " (el audio simulado suena)");

    say("4. Mato S1 por su handle con código 1 (como «Finalizar tarea») y cierro su socket sin bye");
    const auto killedAt = Clock::now();
    s1->kill(1);
    ui->close();
    json loss;
    while (msSince(killedAt) < 4000.0)
    {
        loss = observer.state()["engine"]["uiLoss"];
        if (loss.is_object() && loss["relaunches"] == 1)
            break;
        std::this_thread::sleep_for(50ms);
    }
    say("   a los " + std::to_string(static_cast<int>(msSince(killedAt))) + " ms: engine.uiLoss=" + loss.dump());
    REQUIRE(loss.is_object());
    std::this_thread::sleep_for(200ms);
    const auto output = engine.output();
    say(std::string("   línea de log en el stderr del motor: ") +
        (output.find(kLogLine) != std::string::npos ? "SÍ («" + std::string(kLogLine) + "»)" : "NO"));

    say("5. Durante 5 s: ping/pong y medidores");
    auto heartbeat = connectClient(engine.port, engine.discovery->token, ClientKind::Cli, 0, "heartbeat");
    REQUIRE(heartbeat != nullptr);
    int pongs = 0;
    int lost = 0;
    std::uint64_t seq = 0;
    const auto window = Clock::now();
    while (msSince(window) < 5000.0)
    {
        (pingPong(*heartbeat, ++seq, 1000ms) ? pongs : lost)++;
        std::this_thread::sleep_for(200ms);
    }
    heartbeat->close();
    observer.drain();
    say("   pongs=" + std::to_string(pongs) + " perdidos=" + std::to_string(lost) + " meters.seq " +
        std::to_string(seqBefore) + " -> " + std::to_string(observer.metersSeq) +
        " (pong.audioBlocks vale 0 en este motor; el contador que avanza es meters.seq)");

    say("6. Segundo arranque con el motor huérfano en marcha (§5): otro motor con la misma carpeta de datos");
    {
        TestProcess second;
        const auto secondLog = engine.dataDir.path / "second.log";
        REQUIRE(second.start(
            kEngineExe,
            {L"--headless", L"--audio=simulated", L"--port=" + std::to_wstring(engine.port + 1), L"--remote-ui="},
            secondLog));
        const auto code = second.waitExit(20s);
        auto text = readWholeFile(secondLog);
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
            text.pop_back();
        say("   segundo motor pid=" + std::to_string(second.pid()) + " salió con código " +
            (code ? std::to_string(*code) : std::string("(no salió)")) + ": " + text);
        const auto still = readDiscoveryFile();
        say("   engine.json sigue siendo del primero: pid=" + std::to_string(still ? still->pid : 0) +
            " (motor vivo: " + (engine.process->running() ? "sí" : "no") + ")");
    }
    say("   Una interfaz nueva (señuelo S2) adopta el motor: lee engine.json y conecta con su pid");
    auto s2 = launchStub();
    REQUIRE(s2 != nullptr);
    auto ui2 = connectClient(engine.port, engine.discovery->token, ClientKind::DesktopUi, s2->pid(), "ui-s2");
    REQUIRE(ui2 != nullptr);
    state = observer.state();
    say("   S2 pid=" + std::to_string(s2->pid()) + " conectada; ve engine.uiLoss=" + state["engine"]["uiLoss"].dump() +
        " (el aviso de la parte c2 sale de aquí)");

    say("7. Cierre normal de S2: bye y salida con código 0");
    ui2->send(ClientMessage{Bye{"ui-closed"}});
    std::this_thread::sleep_for(100ms);
    ui2->close();
    s2->kill(0);
    s2->waitExit(5s);
    std::this_thread::sleep_for(3s);
    state = observer.state();
    say("   3 s después: engine.uiLoss=" + state["engine"]["uiLoss"].dump() + " (sin pérdida nueva: id sigue en " +
        state["engine"]["uiLoss"]["id"].dump() + ")");

    say("8. engine.shutdown desde el observador");
    const auto code = engine.shutdown(*observer.client);
    observer.client->close();
    say("   motor terminó con código " + (code ? std::to_string(*code) : std::string("(no terminó: matado)")) +
        "; engine.json " + (fs::exists(engine.dataDir.path / "engine.json") ? "sigue" : "borrado"));
    std::cout << "PIDS stub1=" << s1->pid() << " stub2=" << s2->pid() << " engine=" << engine.process->pid()
              << std::endl;
    CHECK(code == std::optional<std::uint32_t>(0u));
}
#endif
