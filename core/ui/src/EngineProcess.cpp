#include "backlinedsp/ui/EngineProcess.h"

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/protocol/Commands.h"
#include "backlinedsp/protocol/ProtocolServer.h"
#include "protocol/EngineClient.h"
#include "protocol/Env.h"

#include <algorithm>
#include <cctype>
#include <thread>

#if defined(_WIN32)
extern "C" __declspec(dllimport) unsigned long __stdcall GetCurrentProcessId();
#else
#include <unistd.h> // getpid, access
#endif

namespace backlinedsp::ui
{
namespace
{
constexpr std::size_t kMaxOutput = 4096; ///< sólo la cola: es un motivo, no un registro

} // namespace

std::int64_t currentProcessId()
{
#if defined(_WIN32)
    return static_cast<std::int64_t>(GetCurrentProcessId());
#else
    return static_cast<std::int64_t>(getpid());
#endif
}

std::vector<std::string> engineLaunchArguments(const std::filesystem::path& sessionFile, bool relaunchUi,
                                               std::int64_t uiPid)
{
    std::vector<std::string> args{"--engine",
                                  "--ui-pid=" + std::to_string(uiPid)}; // WS-198: el motor vigila a su interfaz
    if (!relaunchUi)
        args.push_back("--ui-relaunch=off"); // WS-198 (H7): pruebas y demos nunca dejan que el motor abra la app
    if (!sessionFile.empty())
    {
        // WS-249 (a): los argumentos viajan en UTF-8 (juce::String los lee así); `generic_string()` usaría la página
        // ANSI y estropearía las tildes de la ruta.
        const auto text = sessionFile.generic_u8string();
        args.push_back("--session=" + std::string(reinterpret_cast<const char*>(text.data()), text.size()));
    }
    return args;
}

// Lee sin parar la salida del hijo (si nadie la leyera, la tubería se llenaría y el motor se bloquearía al escribir).
class EngineProcess::Drain final : public juce::Thread
{
public:
    explicit Drain(juce::ChildProcess& process) : juce::Thread("BacklineDSP engine output"), process_(process)
    {
    }

    ~Drain() override
    {
        stopThread(2000);
    }

    std::string text() const
    {
        const std::scoped_lock lock(mutex_);
        return text_;
    }

    void run() override
    {
        char buffer[512];
        while (!threadShouldExit())
        {
            const int n = process_.readProcessOutput(buffer, static_cast<int>(sizeof buffer));
            if (n <= 0)
                break; // el hijo terminó o cerró la tubería
            const std::scoped_lock lock(mutex_);
            text_.append(buffer, static_cast<std::size_t>(n));
            if (text_.size() > kMaxOutput)
                text_.erase(0, text_.size() - kMaxOutput);
        }
    }

private:
    juce::ChildProcess& process_;
    mutable std::mutex mutex_;
    std::string text_;
};

EngineProcess::EngineProcess() = default;

EngineProcess::~EngineProcess()
{
    if (abandoned_)
    {
        // WS-198: el motor sigue a propósito. Destruir el lector bloquearía hasta 2 s (el hijo vivo no cierra la
        // tubería) y destruir el proceso sólo cierra sus handles; se sueltan sin destruir: la app termina justo
        // después.
        (void)drain_.release();
        (void)process_.release();
        return;
    }
    kill();
}

bool EngineProcess::launch(const juce::File& executable, const std::filesystem::path& sessionFile, std::string& error,
                           const std::string& token, bool relaunchUi)
{
    kill(); // un reintento sustituye al hijo anterior
    const auto path = executable.getFullPathName().toStdString();
#if !defined(_WIN32)
    // WS-240: en POSIX juce::ChildProcess::start hace fork + exec y devuelve true aunque el exec falle (el hijo sale
    // con 255 al instante): un ejecutable que no existe o no se puede ejecutar se rechaza aquí, con el mismo motivo que
    // en Windows (allí CreateProcess falla y start devuelve false).
    if (!executable.existsAsFile() || ::access(executable.getFullPathName().toRawUTF8(), X_OK) != 0)
    {
        error = i18n::tr("app.shell.engine.launchFailed", {{"path", std::string_view(path)}});
        return false;
    }
#endif
    juce::StringArray args;
    args.add(executable.getFullPathName());
    for (const auto& arg : engineLaunchArguments(sessionFile, relaunchUi, currentProcessId()))
        args.add(juce::String(arg));

    process_ = std::make_unique<juce::ChildProcess>();
    // WS-110: el hijo hereda el entorno; la variable sólo existe en la app durante la creación del proceso.
    if (!token.empty())
        setEnv("BACKLINEDSP_ENGINE_TOKEN", token); // WS-230 (b): nombre nuevo; el motor acepta también el antiguo
    const bool started = process_->start(args, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr);
    if (!token.empty())
        unsetAppEnv("BACKLINEDSP_ENGINE_TOKEN");
    if (!started)
    {
        process_.reset();
        error = i18n::tr("app.shell.engine.launchFailed", {{"path", std::string_view(path)}});
        return false;
    }
    drain_ = std::make_unique<Drain>(*process_);
    drain_->startThread();
    launched_ = true;
    return true;
}

bool EngineProcess::running() const
{
    return process_ != nullptr && process_->isRunning();
}

int EngineProcess::exitCode() const
{
    if (process_ == nullptr || process_->isRunning())
        return -1;
    return static_cast<int>(process_->getExitCode());
}

std::string EngineProcess::recentOutput() const
{
    return drain_ ? drain_->text() : std::string{};
}

void EngineProcess::kill()
{
    if (process_ != nullptr)
    {
        if (process_->isRunning())
            process_->kill();
        process_->waitForProcessToFinish(1000);
    }
    drain_.reset(); // antes que el proceso: el hilo lo usa
    process_.reset();
}

bool EngineProcess::shutdown(std::chrono::milliseconds wait, bool save)
{
    if (process_ == nullptr || !process_->isRunning())
        return true;
    requestEngineShutdown(save);
    return waitThenKill(wait);
}

bool EngineProcess::waitThenKill(std::chrono::milliseconds wait)
{
    if (process_ == nullptr || !process_->isRunning())
        return true;
    const bool ended = process_->waitForProcessToFinish(static_cast<int>(wait.count()));
    if (!ended)
        process_->kill();
    process_->waitForProcessToFinish(1000);
    return ended;
}

ShutdownReply requestEngineShutdown(bool save, bool onlyIfLastUi)
{
    const auto info = readDiscoveryFile();
    if (!info)
        return ShutdownReply::NoEngine;
    EngineClient::Options options;
    options.port = info->port;
    options.token = info->token;
    options.kind = ClientKind::DesktopUi;
    options.name = "BacklineDSP UI (cierre)"; // WS-230 (b)
    EngineClient client;
    if (!client.connect(options, std::chrono::milliseconds(1500)))
        return ShutdownReply::NoEngine;
    EngineShutdown command;
    command.save = save;
    command.onlyIfLastUi = onlyIfLastUi;
    const auto id = client.sendCommand(command);
    const auto result = client.waitForResult(id, nullptr, std::chrono::milliseconds(2000));
    if (!result.has_value() || !result->ok)
        return ShutdownReply::Failed;
    // `data.kept` sólo aparece (true) cuando queda otra interfaz de escritorio.
    std::string data = result->data;
    data.erase(std::remove_if(data.begin(), data.end(), [](unsigned char c) { return std::isspace(c) != 0; }),
               data.end());
    return data.find("\"kept\":true") != std::string::npos ? ShutdownReply::Kept : ShutdownReply::Stopped;
}
} // namespace backlinedsp::ui
