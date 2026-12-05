// Registro de módulos opcionales (WS-016, ampliado en WS-260 e2): ModuleRegistry.h.

#include "backlinedsp/edition/ModuleRegistry.h"

#include <algorithm>
#include <exception>

namespace backlinedsp
{
namespace
{
constexpr std::size_t kMaxModuleIdLength = 64;

bool isLowerLetter(char c) noexcept
{
    return c >= 'a' && c <= 'z';
}

bool isLowerAlnum(char c) noexcept
{
    return isLowerLetter(c) || (c >= '0' && c <= '9');
}

/// "a" es prefijo de "b" a nivel de segmentos: b == a o b empieza por a + ".".
bool isSegmentPrefix(std::string_view a, std::string_view b) noexcept
{
    return b.size() > a.size() && b.substr(0, a.size()) == a && b[a.size()] == '.';
}
} // namespace

bool isValidModuleId(std::string_view id) noexcept
{
    if (id.empty() || id.size() > kMaxModuleIdLength)
        return false;
    std::size_t segments = 0;
    bool segmentStart = true;
    for (const char c : id)
    {
        if (c == '.')
        {
            if (segmentStart)
                return false; // punto inicial, doble o final
            segmentStart = true;
            continue;
        }
        if (segmentStart)
        {
            if (!isLowerLetter(c))
                return false;
            ++segments;
            segmentStart = false;
        }
        else if (!isLowerAlnum(c))
            return false;
    }
    return !segmentStart && segments >= 2;
}

bool ModuleRegistry::hasFailed(std::string_view id) const noexcept
{
    return std::any_of(failures_.begin(), failures_.end(), [&](const Failure& f) { return f.id == id; });
}

bool ModuleRegistry::add(std::unique_ptr<EngineModule> module)
{
    if (!module || started_ || !isValidModuleId(module->id()))
        return false;
    const auto id = module->id();
    for (const auto& other : modules_)
        if (other->id() == id || isSegmentPrefix(other->id(), id) || isSegmentPrefix(id, other->id()))
            return false;
    modules_.push_back(std::move(module));
    return true;
}

EngineModule* ModuleRegistry::find(std::string_view id) const noexcept
{
    for (const auto& module : modules_)
        if (module->id() == id)
            return module.get();
    return nullptr;
}

std::vector<std::string> ModuleRegistry::ids() const
{
    std::vector<std::string> result;
    for (const auto& module : modules_)
        if (!hasFailed(module->id()))
            result.emplace_back(module->id());
    return result;
}

std::vector<std::string> ModuleRegistry::startAll(const std::function<EngineModuleHost&(std::string_view id)>& hostFor)
{
    started_ = true;
    std::vector<std::string> failed;
    for (const auto& module : modules_)
    {
        const std::string id(module->id());
        std::string reason;
        try
        {
            if (module->start(hostFor(id)))
            {
                running_.push_back(id);
                continue;
            }
            reason = "start() devolvió false";
        }
        catch (const std::exception& error)
        {
            reason = error.what();
            if (reason.empty())
                reason = "start() lanzó una excepción";
        }
        catch (...)
        {
            reason = "start() lanzó una excepción";
        }
        failed.push_back(id);
        failures_.push_back({id, std::move(reason)});
    }
    return failed;
}

std::string ModuleRegistry::failureReason(std::string_view id) const
{
    for (const auto& failure : failures_)
        if (failure.id == id)
            return failure.reason;
    return {};
}

std::vector<std::string> ModuleRegistry::stopAll()
{
    std::vector<std::string> threw;
    for (auto it = modules_.rbegin(); it != modules_.rend(); ++it)
    {
        const auto id = (*it)->id();
        const auto running = std::find(running_.begin(), running_.end(), id);
        if (running == running_.end())
            continue;
        running_.erase(running); // pase lo que pase, un módulo se para una sola vez
        try
        {
            (*it)->stop();
        }
        catch (...)
        {
            threw.emplace_back(id);
        }
    }
    return threw;
}
} // namespace backlinedsp
