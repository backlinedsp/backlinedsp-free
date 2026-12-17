#include "backlinedsp/ui/rack/PluginScreenV2Logic.h"

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/PluginLibraryLogic.h"

#include <algorithm>
#include <cmath>

namespace backlinedsp::ui
{
KeyGrid keyGrid(int width, int cardCount, const LayoutMetrics& m) noexcept
{
    KeyGrid g;
    if (cardCount <= 0 || width <= 0)
        return g;
    const int slot = keyCardMinWidth(m) + m.gap;
    int columns = std::clamp((width + m.gap) / std::max(1, slot), kKeyColumnsMin, kKeyColumnsMax);
    columns = std::max(1, std::min(columns, cardCount));
    g.columns = columns;
    g.cardWidth = (width - (columns - 1) * m.gap) / columns;
    g.rows = (cardCount + columns - 1) / columns;
    return g;
}

std::string normalizeSearch(std::string_view utf8)
{
    std::string folded = foldText(utf8);
    const auto isSpace = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
    while (!folded.empty() && isSpace(folded.back()))
        folded.pop_back();
    std::size_t start = 0;
    while (start < folded.size() && isSpace(folded[start]))
        ++start;
    return folded.substr(start);
}

bool paramMatches(const ParamRow& row, std::string_view normalizedQuery)
{
    if (normalizedQuery.empty())
        return true;
    return foldText(row.displayName).find(normalizedQuery) != std::string::npos;
}

bool GroupOpenState::isOpen(const std::string& group, bool defaultOpen) const
{
    const auto it = explicit_.find(group);
    return it == explicit_.end() ? defaultOpen : it->second;
}

void GroupOpenState::set(const std::string& group, bool open)
{
    explicit_[group] = open;
}

bool GroupOpenState::toggle(const std::string& group, bool defaultOpen)
{
    const bool next = !isOpen(group, defaultOpen);
    explicit_[group] = next;
    return next;
}

void GroupOpenState::setAll(const std::vector<std::string>& groups, bool open)
{
    for (const auto& g : groups)
        explicit_[g] = open;
}

void GroupOpenState::clear()
{
    explicit_.clear();
}

bool abParticipates(const ParamView& param) noexcept
{
    return param.automatable && !param.readOnly;
}

AbState::Values AbState::capture(const std::vector<ParamView>& live)
{
    Values out;
    for (const auto& p : live)
        if (abParticipates(p))
            out[p.id.value] = p.value;
    return out;
}

std::vector<ParamChange> AbState::diff(const Values& target, const std::vector<ParamView>& live)
{
    std::vector<ParamChange> out;
    for (const auto& p : live)
    {
        if (!abParticipates(p))
            continue;
        const auto it = target.find(p.id.value);
        if (it == target.end())
            continue;
        if (std::fabs(it->second - p.value) > kEpsilon)
            out.push_back({p.id, it->second});
    }
    return out;
}

std::vector<ParamChange> AbState::switchTo(AbSlot target, const std::vector<ParamView>& live)
{
    if (target == active_)
        return {};
    slot(active_) = capture(live);
    std::vector<ParamChange> changes;
    if (target == AbSlot::B)
        hasB_ = true;
    if (slot(target).empty()) // primera vez: el otro juego parte de lo que suena ahora
        slot(target) = slot(active_);
    else
        changes = diff(slot(target), live);
    active_ = target;
    return changes;
}

std::vector<ParamChange> AbState::copyAToB(const std::vector<ParamView>& live)
{
    std::vector<ParamChange> changes;
    if (active_ == AbSlot::A)
    {
        a_ = capture(live);
        b_ = a_;
    }
    else
    {
        b_ = a_; // B pasa a ser A; el vivo (B) se descarta y suena A
        changes = diff(a_, live);
    }
    hasB_ = true;
    return changes;
}

std::vector<ParamChange> AbState::diffAgainst(AbSlot s, const std::vector<ParamView>& live) const
{
    return diff(slot(s), live);
}

int AbState::differences(const std::vector<ParamView>& live) const
{
    if (!hasB_)
        return 0;
    const Values current = capture(live);
    const Values& other = active_ == AbSlot::A ? b_ : a_;
    int count = 0;
    for (const auto& [id, value] : current)
    {
        const auto it = other.find(id);
        if (it != other.end() && std::fabs(it->second - value) > kEpsilon)
            ++count;
    }
    return count;
}

void AbState::reset()
{
    *this = AbState{};
}

std::string abDifferenceText(int differences)
{
    if (differences <= 0)
        return i18n::tr("app.plugin.ab.same");
    return i18n::tr("app.plugin.ab.differ", {{"count", differences}});
}

HoldBypass::Action HoldBypass::press(bool currentlyBypassed) noexcept
{
    if (held_)
        return Action::None;
    held_ = true;
    if (currentlyBypassed)
        return Action::None;
    pendingEngage_ = true;
    return Action::Engage;
}

void HoldBypass::confirm(bool accepted) noexcept
{
    if (pendingEngage_)
        engaged_ = accepted;
    pendingEngage_ = false;
}

HoldBypass::Action HoldBypass::release() noexcept
{
    const bool wasEngaged = engaged_;
    held_ = false;
    engaged_ = false;
    pendingEngage_ = false;
    return wasEngaged ? Action::Release : Action::None;
}
} // namespace backlinedsp::ui
