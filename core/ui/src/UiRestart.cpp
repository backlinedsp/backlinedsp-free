#include "backlinedsp/ui/UiRestart.h"

#include "backlinedsp/ui/AppRoot.h" // juceFileFromPath
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/EngineProcess.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"

#include <juce_core/juce_core.h>

#if JUCE_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <sys/types.h>
#include <thread>
#endif

#include <cstdlib>
#include <memory>

namespace backlinedsp::ui
{
std::vector<std::string> uiRestartArguments(std::int64_t previousPid, std::string_view settingsSection)
{
    std::vector<std::string> args;
    args.push_back(std::string(kWaitPidOption) + std::to_string(previousPid));
    if (!settingsSection.empty())
        args.push_back(std::string(kSettingsOption) + std::string(settingsSection));
    return args;
}

std::optional<std::int64_t> waitPidFromArguments(std::span<const std::string> args)
{
    for (const auto& arg : args)
    {
        if (arg.rfind(kWaitPidOption, 0) != 0)
            continue;
        const auto text = arg.substr(kWaitPidOption.size());
        if (text.empty() || text.find_first_not_of("0123456789") != std::string::npos || text.size() > 18)
            return std::nullopt;
        const auto pid = static_cast<std::int64_t>(std::strtoll(text.c_str(), nullptr, 10));
        if (pid > 0)
            return pid;
        return std::nullopt;
    }
    return std::nullopt;
}

bool waitForProcessExit(std::int64_t pid, std::chrono::milliseconds timeout)
{
    if (pid <= 0)
        return true;
#if JUCE_WINDOWS
    HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
    if (process == nullptr)
        return GetLastError() == ERROR_INVALID_PARAMETER; // ese pid ya no existe: no hay nada que esperar
    const auto result = WaitForSingleObject(process, static_cast<DWORD>(timeout.count()));
    CloseHandle(process);
    return result == WAIT_OBJECT_0;
#else
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    for (;;)
    {
        if (kill(static_cast<pid_t>(pid), 0) != 0 && errno == ESRCH)
            return true;
        if (std::chrono::steady_clock::now() >= deadline)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
#endif
}

void waitForPreviousInterface(int argc, const char* const* argv)
{
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i)
        args.emplace_back(argv[i]);
    if (const auto pid = waitPidFromArguments(args))
        waitForProcessExit(*pid, kWaitPreviousTimeout);
}

bool resolveInterfaceExecutable(const std::filesystem::path& executable, juce::File& out, std::string& error) noexcept
{
    try
    {
        out = juceFileFromPath(executable); // UTF-8, nunca por la página ANSI
        if (!out.existsAsFile())
        {
            error = "no existe el ejecutable " + out.getFullPathName().toStdString();
            return false;
        }
        return true;
    }
    catch (...)
    {
        error = "la ruta del ejecutable no es válida";
        return false;
    }
}

bool launchInterface(const std::filesystem::path& executable, const std::vector<std::string>& args,
                     std::string& error) noexcept
{
    try
    {
        juce::File exe;
        if (!resolveInterfaceExecutable(executable, exe, error))
            return false;
#if JUCE_WINDOWS
        // ShellExecute: proceso independiente, sin tuberías heredadas de esta interfaz (que va a terminar).
        juce::String parameters;
        for (const auto& arg : args)
            parameters << (parameters.isEmpty() ? "" : " ") << juce::String::fromUTF8(arg.c_str());
        if (!exe.startAsProcess(parameters))
        {
            error = "no se pudo crear el proceso";
            return false;
        }
        return true;
#else
        juce::StringArray command;
        command.add(exe.getFullPathName());
        for (const auto& arg : args)
            command.add(juce::String::fromUTF8(arg.c_str()));
        juce::ChildProcess child; // el hijo sobrevive a esta interfaz (no se espera ni se mata)
        if (!child.start(command, 0))
        {
            error = "no se pudo crear el proceso";
            return false;
        }
        return true;
#endif
    }
    catch (...)
    {
        error = "no se pudo lanzar la interfaz nueva";
        return false;
    }
}

bool UiRestart::run(const std::string& language)
{
    if (restarting_ || language.empty())
        return false;
    const auto fail = [this](Failure why)
    {
        if (hooks_.problem)
            hooks_.problem(why);
        return false;
    };
    if (hooks_.showMode && hooks_.showMode())
        return fail(Failure::Show);
    if (hooks_.busy && hooks_.busy())
        return fail(Failure::Busy);
    if (!hooks_.savePreference || !hooks_.launch || !hooks_.processId)
        return fail(Failure::Launch);
    if (!hooks_.savePreference(language))
        return fail(Failure::Save);
    std::string error;
    bool launched = false;
    try
    {
        launched = hooks_.launch(uiRestartArguments(hooks_.processId(), "language"), error);
    }
    catch (...)
    {
        launched = false;
    }
    if (!launched)
    {
        if (hooks_.restorePreference)
            hooks_.restorePreference();
        return fail(Failure::Launch);
    }
    restarting_ = true;
    if (hooks_.quit)
        hooks_.quit();
    return true;
}

UiRestart::Hooks makeUiRestartHooks(UiRestartEnv env)
{
    UiRestart::Hooks hooks;
    hooks.showMode = env.showMode;
    hooks.busy = env.busy;
    const auto before = std::make_shared<std::optional<std::string>>();
    const auto dir = env.uiPrefsDir;
    hooks.savePreference = [dir, before](const std::string& language)
    {
        UiPrefs saved(dir);
        saved.load(); // conserva lo que no se toque
        *before = saved.language;
        saved.language = language;
        return saved.save();
    };
    hooks.restorePreference = [dir, before]
    {
        UiPrefs saved(dir);
        saved.load();
        saved.language = *before;
        return saved.save();
    };
    hooks.launch =
        [exe = env.executable, test = env.launcherForTests](const std::vector<std::string>& args, std::string& error)
    {
        if (test)
            return test(args, error);
        return launchInterface(exe, args, error);
    };
    hooks.processId = [] { return currentProcessId(); };
    hooks.problem = env.problem;
    hooks.quit = env.quit;
    return hooks;
}

void wireLanguageRestart(AppShell& shell, UiRestart& restart)
{
    shell.onLanguageChosen = [&restart](const std::string& language) { restart.run(language); };
}
} // namespace backlinedsp::ui
