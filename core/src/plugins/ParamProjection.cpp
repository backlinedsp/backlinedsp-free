#include "plugins/ParamProjection.h"

#include <cstdio>
#include <exception>

namespace backlinedsp::plugins_detail
{
namespace
{
/// WS-264 (a): el texto de un parámetro cuyo plugin no lo dio; el mismo que escribe el editor de sesión sin plugin.
std::string fallbackText(float normalized)
{
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.3f", static_cast<double>(normalized));
    return buffer;
}

void noteFailure(ProjectionTextFailures* failures, const char* what)
{
    if (failures == nullptr)
        return;
    if (failures->count++ == 0)
        failures->firstError = what;
}
} // namespace

std::vector<ParamProjection> projectParameters(const ParameterModel& model, ProjectionTextFailures* failures)
{
    std::vector<ParamProjection> projection;
    projection.reserve(model.size());
    for (std::uint32_t i = 0; i < model.size(); ++i)
    {
        const ParamIndex index{i};
        const auto& info = model.info(index);
        if (!hasFlag(info.flags, ParamFlags::Automatable) || hasFlag(info.flags, ParamFlags::ReadOnly) ||
            hasFlag(info.flags, ParamFlags::Bypass))
            continue;
        ParamProjection param;
        param.id = info.id;
        param.name = info.name;
        param.value = model.value(index);
        try // WS-264 (a): el texto es código del plugin
        {
            param.text = model.valueToText(index, param.value);
        }
        catch (const std::exception& error)
        {
            param.text = fallbackText(param.value);
            noteFailure(failures, error.what());
        }
        catch (...)
        {
            param.text = fallbackText(param.value);
            noteFailure(failures, "excepción desconocida");
        }
        param.unit = info.unit; // WS-025 (b): metadatos que publica el estado
        param.defaultValue = info.defaultValue;
        param.numSteps = info.numSteps;
        param.flags = info.flags;
        projection.push_back(std::move(param));
    }
    return projection;
}
} // namespace backlinedsp::plugins_detail
