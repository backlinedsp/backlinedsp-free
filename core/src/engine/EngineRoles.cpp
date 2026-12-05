// Roles --engine, --headless y --headless --selftest (WS-017, ADR-0003). Ver Engine.h.

#include "backlinedsp/engine/Engine.h"

#include "audio/SimulatedAudioEngine.h" // WS-056: --audio=simulated
#include "audio/SystemAudioWarmUp.h"    // WS-241: BACKLINEDSP_SIM_AUDIO_WARMUP_MS
#include "backlinedsp/protocol/ProtocolServer.h"
#include "protocol/EngineClient.h"
#include "protocol/Env.h"
#include "protocol/Scratch.h" // WS-278

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream> // WS-153: aviso de BACKLINEDSP_SIM_FAULTS no válido
#include <ostream>
#include <random>
#include <thread>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace backlinedsp
{
namespace
{
using json = nlohmann::json;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

const Clock::time_point kStaticInit = Clock::now();

/// Milisegundos desde que el SO creó el proceso (Windows); en otras plataformas, desde que se cargó el ejecutable.
double processUptimeMs()
{
#if defined(_WIN32)
    FILETIME creation{}, exit{}, kernel{}, user{};
    if (GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user))
    {
        FILETIME now{};
        GetSystemTimeAsFileTime(&now);
        const auto toTicks = [](const FILETIME& t)
        { return (static_cast<std::uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
        return static_cast<double>(toTicks(now) - toTicks(creation)) / 10000.0; // unidades de 100 ns
    }
#endif
    return std::chrono::duration<double, std::milli>(Clock::now() - kStaticInit).count();
}

/// WS-198: entero decimal entre 1 y 0xFFFFFFFF, sin signo ni espacios; nullopt si el texto no lo es.
std::optional<std::int64_t> parsePositiveInt(const std::string& text)
{
    if (text.empty() || text.size() > 10 || // el pid de Windows es un DWORD: nunca más de 0xFFFFFFFF
        !std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; }))
        return std::nullopt;
    const auto value = std::stoll(text);
    if (value <= 0 || value > 0xFFFFFFFFLL)
        return std::nullopt;
    return value;
}

/// Resultado de la parte cliente del selftest.
struct ClientCheck
{
    bool ok = false;
    std::string detail;
    double elapsedMs = 0.0;
};

/// Lo mismo que hacen `backlinedsp-cli health`, `state` y un comando, contra el motor que acaba de arrancar.
ClientCheck runClientChecks(std::uint16_t port, const std::string& token, const std::string& instanceId)
{
    const auto t0 = Clock::now();
    ClientCheck check;
    const auto health = httpGet("127.0.0.1", port, "/api/health");
    const auto healthJson = json::parse(health.body, nullptr, false);
    if (health.status != 200 || !healthJson.is_object() || !healthJson.value("ok", false) ||
        healthJson.value("instanceId", "") != instanceId)
    {
        check.detail = "health falló (status " + std::to_string(health.status) + "): " + health.body;
        return check;
    }

    EngineClient client;
    EngineClient::Options options;
    options.port = port;
    options.token = token;
    options.name = "selftest";
    if (!client.connect(options))
    {
        check.detail = "no se pudo hacer el handshake con el motor";
        return check;
    }
    const auto state = json::parse(client.lastStateFull() ? client.lastStateFull()->state : "{}", nullptr, false);
    if (!state.is_object() || !state.contains("session") || !state.contains("limits"))
    {
        check.detail = "state.full no tiene la forma esperada";
        return check;
    }

    const auto id = client.sendCommand(ChannelAdd{"selftest", {1}, {1}});
    const auto result = client.waitForResult(id);
    if (!result || !result->ok)
    {
        check.detail = "channel.add no se confirmó";
        return check;
    }
    check.ok = true;
    check.elapsedMs = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    return check;
}
} // namespace

std::optional<EngineLaunch> parseEngineLaunch(std::span<const std::string> args)
{
    bool engine = false;
    bool headless = false;
    bool selftest = false;
    bool scanWorker = false;
    EngineLaunch launch;
    for (std::size_t i = 0; i < args.size(); ++i)
    {
        const auto& arg = args[i];
        if (arg == "--engine")
            engine = true;
        else if (arg == "--headless")
            headless = true;
        else if (arg == "--selftest")
            selftest = true;
        else if (arg == "--scan-worker")
            scanWorker = true;
        else if (arg.rfind("--audio=", 0) == 0) // WS-056
            launch.audio = arg.substr(8);
        else if (arg.rfind("--remote-ui=", 0) == 0) // WS-037
            launch.remoteUi = fs::path(std::u8string(arg.begin() + 12, arg.end()));
        else if (arg.rfind("--scan-list=", 0) == 0)
            launch.scanList = fs::path(std::u8string(arg.begin() + 12, arg.end()));
        else if (arg.rfind("--session=", 0) == 0)
            launch.sessionFile = fs::path(std::u8string(arg.begin() + 10, arg.end())); // WS-249 (a): argv es UTF-8
        else if (arg == "--session" && i + 1 < args.size())
        {
            const auto& value = args[++i];
            launch.sessionFile = fs::path(std::u8string(value.begin(), value.end()));
        }
        else if (arg.rfind("--ui-pid=", 0) == 0) // WS-198
        {
            if (const auto pid = parsePositiveInt(arg.substr(9)))
                launch.uiPid = *pid;
        }
        else if (arg.rfind("--ui-relaunch=", 0) == 0) // WS-198
        {
            const auto value = arg.substr(14);
            if (value == "on")
                launch.uiRelaunch = UiRelaunchMode::On;
            else if (value == "off")
                launch.uiRelaunch = UiRelaunchMode::Off;
            else if (value == "log")
                launch.uiRelaunch = UiRelaunchMode::Log;
        }
        else if (arg.rfind("--port=", 0) == 0)
        {
            const auto value = std::atoi(arg.c_str() + 7);
            if (value > 0 && value <= 65535)
                launch.port = static_cast<std::uint16_t>(value);
        }
    }
    if (scanWorker)
        launch.role = EngineRole::ScanWorker;
    else if (selftest)
        launch.role = EngineRole::SelfTest;
    else if (headless)
        launch.role = EngineRole::Headless;
    else if (engine)
        launch.role = EngineRole::Engine;
    else
        return std::nullopt;
    return launch;
}

void applyLaunch(const EngineLaunch& launch, EngineOptions& options)
{
    // --- WS-110: la llave llega por el entorno (nunca por la línea de comandos) y se limpia tras leerla ---
    if (const auto token = getAppEnv("BACKLINEDSP_ENGINE_TOKEN"); !token.empty())
    {
        options.token = token;
        unsetAppEnv("BACKLINEDSP_ENGINE_TOKEN"); // el nombre nuevo y el antiguo (WS-230 b)
    }
    // --- fin WS-110 ---
    if (getAppEnv("BACKLINEDSP_NO_FOREGROUND_GUARDIAN") == "1") // WS-125
        options.foregroundGuardian = false;
    if (!launch.sessionFile.empty())
        options.sessionFile = launch.sessionFile;
    if (launch.remoteUi) // WS-037
        options.remoteUiDirectory = *launch.remoteUi;
    if (launch.port)
    {
        options.firstPort = *launch.port;
        options.lastPort = std::max<std::uint16_t>(options.lastPort, *launch.port);
    }
    // --- WS-198: rol, interfaz vigilada y política de relanzamiento ---
    options.role = launch.role;
    if (launch.role == EngineRole::Engine || launch.role == EngineRole::Headless)
    {
        options.uiPid = launch.uiPid.value_or(0);
        const bool headless = launch.role == EngineRole::Headless;
        options.uiRelaunch = headless ? UiRelaunchMode::Off : UiRelaunchMode::On;
        if (launch.uiRelaunch)
        {
            if (headless && *launch.uiRelaunch == UiRelaunchMode::On)
                std::cerr << "[motor] --ui-relaunch=on se ignora en --headless: un motor sin interfaz nunca relanza\n";
            else
                options.uiRelaunch = *launch.uiRelaunch;
        }
    }
    // --- fin WS-198 ---
    // --- WS-056: el motor de la app suena; el selftest y `--audio=off` no abren nada ---
    if (launch.role == EngineRole::Engine || launch.role == EngineRole::Headless)
    {
        options.audio = launch.audio == "off" ? EngineAudioMode::Off : EngineAudioMode::Device;
        // --- WS-153: fallos provocados en el simulado (BACKLINEDSP_SIM_FAULTS; sólo con --audio=simulated*) ---
        std::vector<audio_detail::SimulatedFault> faults;
        if (const auto text = getAppEnv("BACKLINEDSP_SIM_FAULTS"); !text.empty())
        {
            if (const auto parsed = audio_detail::parseSimulatedFaults(text))
                faults = *parsed;
            else
                std::cerr << "BACKLINEDSP_SIM_FAULTS no válido (se ignora): " << text << "\n";
        }
        // --- fin WS-153 ---
        if (launch.audio == "simulated")
            options.audioEngineFactory = [faults]
            {
                audio_detail::SimulatedAudioOptions sim;
                sim.faults = faults; // WS-153
                return audio_detail::createSimulatedAudioEngine(sim);
            };
        // --- WS-054: dispositivo simulado con un cable salida -> entrada (medida de loopback sin hardware) ---
        if (const auto loop = audio_detail::parseSimulatedLoopback(launch.audio))
            options.audioEngineFactory = [loop = *loop, faults]
            {
                audio_detail::SimulatedAudioOptions sim;
                sim.loopback = loop;
                sim.faults = faults; // WS-153
                return audio_detail::createSimulatedAudioEngine(sim);
            };
        // --- fin WS-054 ---
        // --- WS-241: calentamiento lento provocado (sólo pruebas: demuestra que main sigue contestando mientras las
        // órdenes de audio esperan). Duerme N ms y después hace el calentamiento real del sistema. ---
        if (const auto text = getAppEnv("BACKLINEDSP_SIM_AUDIO_WARMUP_MS"); !text.empty())
        {
            const auto ms = parsePositiveInt(text);
            if (ms && *ms <= 60000)
                options.audioWarmUp = [ms = *ms]
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
                    audio_detail::warmUpSystemAudio();
                };
            else
                std::cerr << "BACKLINEDSP_SIM_AUDIO_WARMUP_MS no válido (1-60000; se ignora): " << text << "\n";
        }
        // --- fin WS-241 ---
    }
    // --- fin WS-056 ---
}

int runSelfTest(EngineOptions options, std::ostream& out)
{
    const auto startedAt = Clock::now();
    const fs::path previous = getAppEnvPath(kDataDirEnvVar); // WS-278: rutas sin pérdida (UTF-16 en Windows)

    // Carpeta de datos propia: el selftest no debe pisar el engine.json ni el lock de un motor real.
    std::random_device device;
    const auto dir = scratchDirectory() / ("backlinedsp-selftest-" + std::to_string(device()));
    std::error_code ec;
    fs::create_directories(dir, ec);
    setEnvPath(kDataDirEnvVar, dir);
    const auto cleanup = [&]
    {
        if (previous.empty())
            unsetAppEnv(kDataDirEnvVar);
        else
            setEnvPath(kDataDirEnvVar, previous);
        std::error_code ignored;
        fs::remove_all(dir, ignored);
    };

    options.autosave = false;
    options.recoverAutosave = false;
    options.reopenLastSession = false; // WS-249 (a)
    auto engine = createEngine(options);
    const auto started = engine->start();
    if (!started.ok)
    {
        out << "FAIL: " << started.error << std::endl;
        cleanup();
        return 2;
    }
    // Arranque = de la entrada del selftest a "servidor escuchando". El tiempo desde la creacion del proceso (JUCE,
    // DLL) se informa aparte; 06-measure.log mide ademas el proceso completo desde fuera.
    const double startupMs = std::chrono::duration<double, std::milli>(Clock::now() - startedAt).count();
    const double processMs = processUptimeMs();

    const auto info = readDiscoveryFile();
    if (!info)
    {
        out << "FAIL: engine.json no se pudo leer" << std::endl;
        engine->stop();
        cleanup();
        return 2;
    }

    // El cliente corre en otro hilo; este hilo hace de main del motor y bombea.
    std::atomic<bool> done{false};
    ClientCheck check;
    std::thread clientThread(
        [&]
        {
            check = runClientChecks(started.port, info->token, info->instanceId);
            done = true;
        });
    const auto deadline = Clock::now() + std::chrono::seconds(10);
    while (!done && Clock::now() < deadline)
    {
        engine->pump();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (!done)
        check.detail = "tiempo agotado esperando al cliente";
    // Si venció el plazo, el cliente puede seguir colgado: parar el motor lo desbloquea.
    engine->stop();
    clientThread.join();
    cleanup();

    const double totalMs = std::chrono::duration<double, std::milli>(Clock::now() - startedAt).count();
    if (!check.ok)
    {
        out << "FAIL: " << check.detail << std::endl;
        return 3;
    }
    if (startupMs >= 3000.0)
    {
        out << "FAIL: arranque lento: " << startupMs << " ms (objetivo < 3000 ms)" << std::endl;
        return 4;
    }
    out << "OK arranque=" << static_cast<long long>(startupMs) << "ms proceso=" << static_cast<long long>(processMs)
        << "ms puerto=" << started.port << " http=" << started.httpPort
        << " cliente=" << static_cast<long long>(check.elapsedMs) << "ms total=" << static_cast<long long>(totalMs)
        << "ms" << std::endl;
    return 0;
}
} // namespace backlinedsp
