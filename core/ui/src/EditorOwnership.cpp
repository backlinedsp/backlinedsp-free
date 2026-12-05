#include "backlinedsp/ui/EditorOwnership.h"

#include "backlinedsp/ui/rack/PanicLogic.h"

#include <algorithm>
#include <chrono>

namespace backlinedsp::ui
{
namespace
{
double elapsedMs(std::chrono::steady_clock::time_point from)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
}
} // namespace

EditorOwnership::EditorOwnership(IRackSource& source, std::shared_ptr<OwnedWindows> windows)
    : source_(source), windows_(windows ? std::move(windows) : OwnedWindows::createNative())
{
    lastUp_ = source_.state().connection == ConnectionStatus::Connected;
    logic_.engineConnected(lastUp_, now());
    source_.setLinkObserver([this](const LinkEvent& event) { onLink(event); });
}

EditorOwnership::~EditorOwnership()
{
    source_.setLinkObserver({}); // la fuente puede sobrevivir a esta clase
    waitBackground();
}

void EditorOwnership::waitBackground()
{
    if (!releaseThread_.joinable())
        return;
    releaseThread_.join();
    stats_.lastReleased = backgroundReleased_.load();
    stats_.lastReleaseMs = backgroundReleaseMs_.load();
}

void EditorOwnership::releaseInBackground(void* app)
{
    waitBackground(); // como mucho una a la vez
    releaseThread_ = std::thread(
        [this, app]
        {
            const auto start = std::chrono::steady_clock::now();
            backgroundReleased_ = windows_->release(app);
            backgroundReleaseMs_ = elapsedMs(start);
        });
}

void EditorOwnership::setAppWindowProvider(std::function<void*()> provider)
{
    appProvider_ = std::move(provider);
}

void EditorOwnership::setClock(std::function<std::int64_t()> clock)
{
    clock_ = std::move(clock);
}

std::int64_t EditorOwnership::now() const
{
    return clock_ ? clock_() : steadyNowMs();
}

void EditorOwnership::addListener(Listener* listener)
{
    if (listener != nullptr && std::find(listeners_.begin(), listeners_.end(), listener) == listeners_.end())
        listeners_.push_back(listener);
}

void EditorOwnership::removeListener(Listener* listener)
{
    listeners_.erase(std::remove(listeners_.begin(), listeners_.end(), listener), listeners_.end());
}

bool EditorOwnership::enabled() const
{
#if defined(_WIN32)
    return source_.supportsEditorOwner() && appProvider_ && appProvider_() != nullptr;
#else
    return false; // macOS: `addChildWindow:` queda anotado para WS-042
#endif
}

std::uint64_t EditorOwnership::appWindowNumber() const
{
    if (!enabled())
        return 0;
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(appProvider_()));
}

std::uint64_t EditorOwnership::ownerWindowForCommand() const
{
    return logic_.released() ? 0 : appWindowNumber();
}

bool EditorOwnership::ownsEditor(const EditorWindowInfo& published) const
{
    const auto app = appWindowNumber();
    return app != 0 && published.owner == app;
}

bool EditorOwnership::coupledFor(const EditorWindowInfo& published) const
{
    return !logic_.released() && ownsEditor(published);
}

void EditorOwnership::onLink(const LinkEvent& event)
{
    if (!mitigation_)
        return;
    const auto at = clock_ || event.atMs == 0 ? now() : event.atMs; // con reloj de prueba, el suyo manda
    switch (event.kind)
    {
    case LinkEvent::Kind::CommandSending:
        apply(logic_.commandSent(event.type, at), at);
        break;
    case LinkEvent::Kind::CommandFinished:
        apply(logic_.commandFinished(event.type), at);
        break;
    case LinkEvent::Kind::Pong:
        apply(logic_.pong(event.busy, at), at);
        break;
    }
}

void EditorOwnership::poll()
{
    if (!mitigation_)
        return;
    const auto at = now();
    const bool up = source_.state().connection == ConnectionStatus::Connected;
    if (up != lastUp_)
    {
        lastUp_ = up;
        if (!up)
        {
            waitBackground();
            windows_->forget(); // el SO ya las liberó o las destruyó con el motor caído
        }
        apply(logic_.engineConnected(up, at), at);
    }
    apply(logic_.tick(at), at);
    if (verifyAtMs_ != 0 && at >= verifyAtMs_ && !logic_.released() && logic_.engineUp())
    {
        verifyAtMs_ = 0;
        verifyOwners();
    }
}

void EditorOwnership::apply(OwnerCoupling::Action action, std::int64_t at)
{
    switch (action)
    {
    case OwnerCoupling::Action::None:
        return;
    case OwnerCoupling::Action::Release:
    {
        waitBackground();
        const auto start = std::chrono::steady_clock::now();
        void* app = appProvider_ ? appProvider_() : nullptr;
        stats_.lastReleased = enabled() ? windows_->release(app) : 0;
        stats_.lastReleaseMs = elapsedMs(start);
        ++stats_.releases;
        break;
    }
    case OwnerCoupling::Action::ReleaseBackground:
    {
        // El motor ya está ocupado: soltar desde un hilo auxiliar, sin esperar (ADR-0009, anexo D)
        if (enabled())
            releaseInBackground(appProvider_());
        ++stats_.releases;
        break;
    }
    case OwnerCoupling::Action::Recover:
    {
        waitBackground(); // la suelta en curso termina antes de volver a acoplar
        const auto start = std::chrono::steady_clock::now();
        void* app = appProvider_ ? appProvider_() : nullptr;
        const auto result = windows_->recover(app);
        stats_.lastRecoverMs = elapsedMs(start);
        stats_.lastRecovered = result.recovered;
        ++stats_.recoveries;
        // Comprobar que el motor publica a la app como dueña; si el SO no aceptó alguna, ya.
        verifyAtMs_ = result.failed > 0 ? at : at + kOwnerVerifyGraceMs;
        break;
    }
    case OwnerCoupling::Action::ReopenAll:
        waitBackground();
        windows_->forget();
        verifyAtMs_ = at + kOwnerVerifyGraceMs;
        break;
    }
    notifyChanged();
}

void EditorOwnership::notifyChanged()
{
    const auto copy = listeners_;
    for (auto* l : copy)
        l->ownershipChanged();
}

void EditorOwnership::verifyOwners()
{
    const auto app = appWindowNumber();
    if (app == 0)
        return;
    std::vector<PluginId> mismatched;
    for (const auto& channel : source_.state().channels)
        for (const auto& slot : channel.slots)
        {
            const auto detail = source_.pluginDetail(slot.id);
            if (detail.known && detail.editor != EditorStatus::Closed && detail.placement.owner != app)
                mismatched.push_back(slot.id);
        }
    const auto copy = listeners_;
    for (const auto id : mismatched)
        for (auto* l : copy)
            if (l->reopenOwned(id))
            {
                ++stats_.reopens;
                break;
            }
}
} // namespace backlinedsp::ui
