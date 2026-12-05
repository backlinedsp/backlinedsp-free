// PluginFormatRegistry (WS-012): tabla de formatos del motor. Sin JUCE.

#include "backlinedsp/plugins/PluginFormat.h"

#include <algorithm>

namespace backlinedsp
{
void PluginFormatRegistry::add(std::unique_ptr<PluginFormat> format)
{
    if (format == nullptr)
        return;
    const auto id = format->id();
    const auto it = std::find_if(formats_.begin(), formats_.end(), [id](const auto& f) { return f->id() == id; });
    if (it != formats_.end())
        *it = std::move(format); // un módulo opcional envuelve al nativo con el mismo id
    else
        formats_.push_back(std::move(format));
}

PluginFormat* PluginFormatRegistry::find(PluginFormatId id) const noexcept
{
    for (const auto& format : formats_)
        if (format->id() == id)
            return format.get();
    return nullptr;
}

std::vector<PluginFormatId> PluginFormatRegistry::ids() const
{
    std::vector<PluginFormatId> result;
    result.reserve(formats_.size());
    for (const auto& format : formats_)
        result.push_back(format->id());
    return result;
}
} // namespace backlinedsp
