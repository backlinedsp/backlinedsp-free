#include "backlinedsp/ui/rack/DiagnosticsLogic.h"

#include "backlinedsp/i18n/I18n.h"

#include <nlohmann/json.hpp>

#include <cstdio>

namespace backlinedsp::ui
{
std::string diagnosticsPrivacyNotice()
{
    return i18n::tr("app.settings.diagnostics.privacy");
}

std::string diagnosticsExportLabel()
{
    return i18n::tr("app.settings.diagnostics.export");
}

std::string diagnosticsSaveAsLabel()
{
    return i18n::tr("app.settings.diagnostics.saveAs");
}

std::string diagnosticsOpenFolderLabel()
{
    return i18n::tr("app.settings.diagnostics.openFolder");
}

std::string suggestedDiagnosticsFileName(const std::tm& when, bool json)
{
    char buffer[48];
    std::snprintf(buffer, sizeof buffer, "backlinedsp-%04d%02d%02d-%02d%02d%02d%s", when.tm_year + 1900,
                  when.tm_mon + 1, when.tm_mday, when.tm_hour, when.tm_min, when.tm_sec, json ? ".json" : ".md");
    return buffer;
}

std::string diagnosticsFolderOf(const std::string& path)
{
    const auto cut = path.find_last_of("/\\");
    if (cut == std::string::npos || cut == 0)
        return cut == 0 ? std::string("/") : std::string{};
    return path.substr(0, cut);
}

std::string describeDiagnosticsSaved(const DiagnosticsState& state)
{
    return i18n::tr("app.settings.diagnostics.saved", {{"path", std::string_view(state.path)}});
}

std::string describeDiagnosticsFailure(const DiagnosticsState& state)
{
    if (state.error.empty())
        return i18n::tr("app.settings.diagnostics.failedUnknown");
    return i18n::tr("app.settings.diagnostics.failed", {{"error", std::string_view(state.error)}});
}

namespace
{
std::string stringOf(const nlohmann::json& doc, const char* key)
{
    const auto it = doc.find(key);
    return it != doc.end() && it->is_string() ? it->get<std::string>() : std::string{};
}
} // namespace

bool parseDiagnosticsSaved(std::string_view json, DiagnosticsState& out)
{
    const auto doc = nlohmann::json::parse(json, nullptr, false);
    if (!doc.is_object())
        return false;
    auto path = stringOf(doc, "path");
    if (path.empty())
        return false;
    out.path = std::move(path);
    out.format = stringOf(doc, "format");
    const auto it = doc.find("bytes");
    out.bytes = it != doc.end() && it->is_number_unsigned() ? it->get<std::uint64_t>() : 0;
    return true;
}

bool parseDiagnosticsReport(std::string_view json, DiagnosticsState& out)
{
    const auto doc = nlohmann::json::parse(json, nullptr, false);
    if (!doc.is_object() || !doc.contains("text") || !doc["text"].is_string())
        return false;
    out.text = doc["text"].get<std::string>();
    out.format = stringOf(doc, "format");
    return true;
}
} // namespace backlinedsp::ui
