#include "session/RenameRetry.h"

#include <thread>

namespace fs = std::filesystem;

namespace backlinedsp::session_detail
{
bool isTransientRenameError(const std::error_code& ec)
{
#ifdef _WIN32
    // ERROR_ACCESS_DENIED = 5, ERROR_SHARING_VIOLATION = 32
    return ec && ec.category() == std::system_category() && (ec.value() == 5 || ec.value() == 32);
#else
    (void)ec;
    return false;
#endif
}

void renameWithRetry(const fs::path& from, const fs::path& to, std::error_code& ec, const RenameRetryHooks& hooks)
{
    const auto doRename = [&](std::error_code& e)
    {
        if (hooks.rename)
            hooks.rename(from, to, e);
        else
            fs::rename(from, to, e);
    };
    const auto transient = [&](const std::error_code& e)
    { return hooks.isTransient ? hooks.isTransient(e) : isTransientRenameError(e); };

    ec.clear();
    doRename(ec);
    for (const auto wait : kRenameRetryWaits)
    {
        if (!ec || !transient(ec))
            return;
        if (hooks.sleep)
            hooks.sleep(wait);
        else
            std::this_thread::sleep_for(wait);
        ec.clear();
        doRename(ec);
    }
}
} // namespace backlinedsp::session_detail
