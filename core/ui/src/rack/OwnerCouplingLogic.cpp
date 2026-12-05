#include "backlinedsp/ui/rack/OwnerCouplingLogic.h"

namespace backlinedsp::ui
{
bool OwnerCoupling::releasesFor(std::string_view commandType) noexcept
{
    return commandType == "plugin.load" || commandType == "plugin.add" || commandType == "plugin.copy" ||
           commandType == "plugin.replace" || commandType == "session.new" || commandType == "session.load" ||
           commandType == "chain.importRfx";
}

OwnerCoupling::Action OwnerCoupling::evaluate(bool preventive) noexcept
{
    const bool wanted = engineUp_ && (pending_ > 0 || busy_ || silent_);
    if (wanted && !released_)
    {
        released_ = true;
        return preventive ? Action::Release : Action::ReleaseBackground;
    }
    if (!wanted && released_)
    {
        released_ = false;
        return Action::Recover;
    }
    return Action::None;
}

OwnerCoupling::Action OwnerCoupling::commandSent(std::string_view commandType, std::int64_t nowMs) noexcept
{
    if (!engineUp_ || !releasesFor(commandType))
        return Action::None;
    ++pending_;
    lastSentMs_ = nowMs;
    return evaluate(true);
}

OwnerCoupling::Action OwnerCoupling::commandFinished(std::string_view commandType) noexcept
{
    if (!releasesFor(commandType) || pending_ == 0)
        return Action::None;
    --pending_;
    return evaluate(false);
}

OwnerCoupling::Action OwnerCoupling::pong(bool busy, std::int64_t nowMs) noexcept
{
    if (!engineUp_)
        return Action::None;
    lastPongMs_ = nowMs;
    silent_ = false;
    busy_ = busy;
    return evaluate(false);
}

OwnerCoupling::Action OwnerCoupling::tick(std::int64_t nowMs) noexcept
{
    if (!engineUp_)
        return Action::None;
    silent_ = nowMs - lastPongMs_ > silenceLimitMs_;
    // Una respuesta perdida no puede dejar las ventanas sueltas para siempre: con el latido normal y la orden más vieja
    // que el tope, se olvida.
    if (pending_ > 0 && !silent_ && !busy_ && nowMs - lastSentMs_ > kReleasePendingMaxMs)
        pending_ = 0;
    return evaluate(false);
}

OwnerCoupling::Action OwnerCoupling::engineConnected(bool connected, std::int64_t nowMs) noexcept
{
    if (connected == engineUp_)
        return Action::None;
    engineUp_ = connected;
    pending_ = 0;
    busy_ = false;
    silent_ = false;
    released_ = false; // el SO ya liberó las ventanas con el motor caído: no hay nada que recuperar
    if (!connected)
        return Action::None;
    lastPongMs_ = nowMs;
    const bool again = everUp_;
    everUp_ = true;
    return again ? Action::ReopenAll : Action::None;
}
} // namespace backlinedsp::ui
