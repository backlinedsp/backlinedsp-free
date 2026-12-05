#include "backlinedsp/ui/rack/ReasonLine.h"

namespace backlinedsp::ui
{
ReasonPost ReasonLine::post(const std::string& text, ReasonKind kind, std::int64_t nowMs)
{
    if (text.empty())
        return ReasonPost::Renewed;
    const bool same = active() && text_ == text;
    text_ = text;
    kind_ = kind;
    untilMs_ = nowMs + kShowMs;
    flashUntilMs_ = nowMs + kFlashMs;
    if (same)
        return ReasonPost::Renewed;
    ++appearances_;
    return ReasonPost::Appeared;
}

bool ReasonLine::tick(std::int64_t nowMs)
{
    if (active() && nowMs >= untilMs_)
    {
        clear();
        return true;
    }
    return false;
}

void ReasonLine::clear() noexcept
{
    text_.clear();
    untilMs_ = 0;
}
} // namespace backlinedsp::ui
