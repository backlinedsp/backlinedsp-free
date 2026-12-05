// Interfaz común de las instancias del host (WS-014 b): ver HostedPluginInstance.h.

#include "plugins/HostedPluginInstance.h"

namespace backlinedsp::plugins_detail
{
void PluginEventListener::onPluginRestarted(PluginInstance&, std::uint64_t)
{
}

void PluginEventListener::onPluginLog(PluginInstance&, const PluginLogMessage&)
{
}

void PluginEventListener::onPluginException(PluginInstance&, const std::string&) // WS-264 (b)
{
}

HostedPluginInstance* asHostedPluginInstance(PluginInstance* instance) noexcept
{
    return dynamic_cast<HostedPluginInstance*>(instance);
}
} // namespace backlinedsp::plugins_detail
