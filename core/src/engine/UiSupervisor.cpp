// Política de supervisión de la interfaz (WS-198 a). Ver UiSupervisor.h.

#include "engine/UiSupervisor.h"

#include <algorithm>

namespace backlinedsp
{
const char* toString(UiLossCause cause) noexcept
{
    switch (cause)
    {
    case UiLossCause::Crash:
        return "crash";
    case UiLossCause::Killed:
        return "killed";
    case UiLossCause::Unknown:
        break;
    }
    return "unknown";
}

UiLossCause classifyExit(const std::optional<std::uint32_t>& exitCode) noexcept
{
    if (!exitCode)
        return UiLossCause::Unknown;
    if (*exitCode >= 0xC0000000u || *exitCode == 3u)
        return UiLossCause::Crash;
    if (*exitCode == 1u)
        return UiLossCause::Killed;
    return UiLossCause::Unknown;
}

UiSupervisor::UiSupervisor(UiRelaunchMode mode) : mode_(mode)
{
}

UiSupervisor::Proc* UiSupervisor::find(std::int64_t pid)
{
    const auto found = std::find_if(procs_.begin(), procs_.end(), [&](const Proc& p) { return p.pid == pid; });
    return found == procs_.end() ? nullptr : &*found;
}

const UiSupervisor::Proc* UiSupervisor::find(std::int64_t pid) const
{
    const auto found = std::find_if(procs_.begin(), procs_.end(), [&](const Proc& p) { return p.pid == pid; });
    return found == procs_.end() ? nullptr : &*found;
}

UiSupervisor::Proc& UiSupervisor::findOrAdd(std::int64_t pid)
{
    if (auto* proc = find(pid))
        return *proc;
    Proc fresh;
    fresh.pid = pid;
    procs_.push_back(fresh);
    return procs_.back();
}

bool UiSupervisor::clientAlive(const Client& client) const
{
    if (client.pid == 0)
        return true; // no dice su pid: se da por viva mientras siga conectada
    const auto* proc = find(client.pid);
    return proc == nullptr || !proc->exited;
}

std::size_t UiSupervisor::liveDesktopClients() const
{
    return static_cast<std::size_t>(
        std::count_if(clients_.begin(), clients_.end(), [&](const Client& c) { return clientAlive(c); }));
}

bool UiSupervisor::isWatching(std::int64_t pid) const
{
    const auto* proc = find(pid);
    return proc != nullptr && !proc->exited;
}

void UiSupervisor::bump()
{
    ++version_;
}

std::optional<UiLossInfo> UiSupervisor::lastLoss() const
{
    return loss_;
}

void UiSupervisor::watchProcess(std::int64_t pid, std::int64_t)
{
    if (pid <= 0)
        return;
    if (auto* existing = find(pid))
    {
        if (existing->exited) // el sistema reutilizó el pid: es otro proceso
            *existing = Proc{pid};
        return;
    }
    findOrAdd(pid);
}

void UiSupervisor::onDesktopConnected(std::uint32_t clientId, std::int64_t pid, std::int64_t now)
{
    std::erase_if(clients_, [&](const Client& c) { return c.id == clientId; });
    if (pid < 0)
        pid = 0;
    clients_.push_back({clientId, pid});
    if (pid != 0)
    {
        auto& proc = findOrAdd(pid);
        if (proc.exited) // el sistema reutilizó un pid que ya murió: es otro proceso
            proc = Proc{pid};
        proc.saidBye = false;
        proc.abandoned = false;
    }
    awaitingUntilMs_ = 0;    // una interfaz conectó: el relanzamiento (si lo hubo) funcionó
    relaunchWanted_ = false; // y no hace falta otra
    if (stableSinceMs_ < 0 && liveDesktopClients() > 0)
        stableSinceMs_ = now;
}

void UiSupervisor::onDesktopDisconnected(std::uint32_t clientId, bool saidBye, std::int64_t)
{
    const auto found =
        std::find_if(clients_.begin(), clients_.end(), [&](const Client& c) { return c.id == clientId; });
    if (found == clients_.end())
        return;
    const auto pid = found->pid;
    clients_.erase(found);
    if (pid != 0)
        if (auto* proc = find(pid))
            proc->saidBye = saidBye;
    if (liveDesktopClients() == 0)
        stableSinceMs_ = -1;
}

void UiSupervisor::onProcessExited(std::int64_t pid, std::optional<std::uint32_t> exitCode, std::int64_t now,
                                   std::int64_t wallMs)
{
    auto* proc = find(pid);
    if (proc == nullptr || proc->exited)
        return;
    proc->exited = true;
    proc->exitCode = exitCode;
    if (pid == awaitingPid_)
        awaitingUntilMs_ = 0; // el relanzado murió antes de conectar: se trata como una pérdida más
    if (liveDesktopClients() == 0)
        stableSinceMs_ = -1;
    if (stopping_ || proc->abandoned || proc->saidBye)
        return;
    if (exitCode && *exitCode == 0u)
        return; // salida normal
    proc->lossPending = true;
    proc->lossDueMs = now + kUiRelaunchGraceMs;
    proc->exitAtMs = now;
    proc->exitWallMs = wallMs;
}

void UiSupervisor::onEngineStopping()
{
    stopping_ = true;
    relaunchWanted_ = false;
    awaitingUntilMs_ = 0;
    for (auto& proc : procs_)
        proc.lossPending = false;
}

bool UiSupervisor::shouldRelaunch(std::int64_t now)
{
    if (stopping_)
        return false;

    // Estabilidad: con una interfaz viva el tiempo suficiente, la cuenta de relanzamientos vuelve a cero.
    if (liveDesktopClients() > 0)
    {
        if (stableSinceMs_ < 0)
            stableSinceMs_ = now;
        if (now - stableSinceMs_ >= kUiStableMs)
        {
            relaunchCount_ = 0;
            gaveUp_ = false;
        }
    }
    else
        stableSinceMs_ = -1;

    // Pérdidas cuya gracia venció: se registran salvo que la despedida llegara tarde.
    for (auto& proc : procs_)
    {
        if (!proc.lossPending || now < proc.lossDueMs)
            continue;
        proc.lossPending = false;
        if (proc.saidBye)
            continue;
        UiLossInfo info;
        info.id = nextLossId_++;
        info.atMs = proc.exitAtMs;
        info.wallTimeMs = proc.exitWallMs;
        info.cause = classifyExit(proc.exitCode);
        info.relaunches = relaunchCount_;
        info.gaveUp = gaveUp_;
        loss_ = info;
        bump();
        if (mode_ != UiRelaunchMode::Off)
            relaunchWanted_ = true;
    }

    // Un relanzado que no conecta a tiempo cuenta como fallido.
    if (awaitingUntilMs_ > 0 && liveDesktopClients() == 0 && now >= awaitingUntilMs_)
    {
        auto* proc = find(awaitingPid_);
        if (proc != nullptr && !proc->exited)
        {
            // El relanzado sigue vivo (según el vigilante): tarda en conectar, no ha fallado. Se espera; si muere sin
            // conectar, onProcessExited() lo cuenta como pérdida. Así no se abre una segunda ventana.
            awaitingUntilMs_ = now + kUiConnectTimeoutMs;
        }
        else
        {
            awaitingUntilMs_ = 0;
            awaitingPid_ = 0;
            if (mode_ != UiRelaunchMode::Off)
                relaunchWanted_ = true;
        }
    }

    if (!relaunchWanted_)
        return false;
    if (liveDesktopClients() > 0) // hay otra interfaz: nada que relanzar
    {
        relaunchWanted_ = false;
        return false;
    }
    relaunchWanted_ = false;
    if (gaveUp_ || relaunchCount_ >= kUiMaxRelaunches)
    {
        gaveUp_ = true;
        if (loss_ && !loss_->gaveUp)
        {
            loss_->gaveUp = true;
            bump();
        }
        return false;
    }
    return true;
}

void UiSupervisor::onRelaunched(std::int64_t pid, std::int64_t now)
{
    ++relaunchCount_;
    if (loss_)
    {
        loss_->relaunches = relaunchCount_;
        bump();
    }
    if (mode_ == UiRelaunchMode::On)
    {
        awaitingUntilMs_ = now + kUiConnectTimeoutMs;
        awaitingPid_ = pid > 0 ? pid : 0;
    }
}
} // namespace backlinedsp
