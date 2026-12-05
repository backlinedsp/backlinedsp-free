#include "engine/RfxCommands.h"

#include "backlinedsp/session/RfxChain.h"
#include "session/AtomicFile.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace backlinedsp
{
namespace
{
using json = nlohmann::json;

std::filesystem::path pathOf(const std::string& utf8)
{
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

EditOutcome fail(ErrorCode code, std::string message)
{
    EditOutcome outcome;
    outcome.error = makeError(code, std::move(message));
    return outcome;
}

std::string dumpJson(const json& value)
{
    return value.dump(-1, ' ', false, json::error_handler_t::replace);
}
} // namespace

EditOutcome runChainExportRfx(const SessionModel& session, const PluginCatalog* catalog, const ChainExportRfx& command)
{
    RfxExportOptions options;
    options.embedState = command.includeState;
    const auto chain = exportChannelChain(session, command.channelId, catalog, options);
    if (!chain)
        return fail(ErrorCode::NotFoundChannel, "No existe el canal " + toString(command.channelId));

    const auto written =
        session_detail::writeFileAtomic(pathOf(command.path), writeRfxChain(*chain), /*keepBackup=*/false);
    if (!written.ok)
        return fail(ErrorCode::SessionIo, "No se pudo escribir la cadena: " + written.error);

    EditOutcome outcome;
    outcome.modifiesSession = false; // WS-101: exportar no cambia la sesión
    outcome.data =
        dumpJson({{"exported", chain->plugins.size()}, {"path", command.path}, {"warnings", chain->warnings}});
    return outcome;
}

EditOutcome runChainExportRfxLive(SessionModel& session, AudioHost* host, const PluginCatalog* catalog,
                                  const ChainExportRfx& command)
{
    StateCaptureResult captured;
    if (host != nullptr && command.includeState)
    {
        const auto channel = std::find_if(session.channels.begin(), session.channels.end(),
                                          [&](const ChannelModel& c) { return c.id == command.channelId; });
        if (channel != session.channels.end())
        {
            // Sólo los plugins de este canal; cada llamada la cronometra el host y avisa con plugin.slowState.
            const std::vector<PluginId> plugins = channel->chain;
            host->flushParamUpdates(session);
            captured = host->captureStates(session, plugins);
        }
    }
    auto outcome = runChainExportRfx(session, catalog, command);
    if (!outcome.ok())
        return outcome;
    // WS-101: la sesión sólo cambia si algún blob cambió; los plugins sin estado vivo se anotan en `warnings`.
    outcome.modifiesSession = captured.changed;
    if (!captured.failed.empty() && !outcome.data.empty())
    {
        auto data = json::parse(outcome.data, nullptr, false);
        if (data.is_object())
        {
            for (const PluginId id : captured.failed)
            {
                const auto it = std::find_if(session.plugins.begin(), session.plugins.end(),
                                             [&](const PluginModel& p) { return p.id == id; });
                // Sin blob previo, runChainExportRfx ya anotó plugin.noState: no se repite.
                if (it == session.plugins.end() || !it->state || it->state->data.empty())
                    continue;
                const std::string name = toString(id) + " (" + (!it->label.empty() ? it->label : it->ref.name) + ")";
                data["warnings"].push_back("plugin.noState: " + name +
                                           " no entregó su estado vivo, se exporta el último conocido");
            }
            outcome.data = dumpJson(data);
        }
    }
    return outcome;
}

EditOutcome runChainImportRfx(SessionModel& session, const PluginCatalog* catalog, const EditionLimits& limits,
                              const ChainImportRfx& command)
{
    std::ifstream file(pathOf(command.path), std::ios::binary);
    if (!file)
        return fail(ErrorCode::SessionIo, "No se pudo abrir " + command.path);
    const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());

    const auto parsed = parseRfxChain(text);
    if (!parsed.chain)
        return fail(ErrorCode::SessionIo, "El archivo no es una cadena de Reaper (.RfxChain): " + command.path);

    const auto report =
        importChainIntoChannel(session, command.channelId, *parsed.chain, catalog, &limits, command.slot);
    switch (report.status)
    {
    case ImportReport::Status::ChannelNotFound:
        return fail(ErrorCode::NotFoundChannel, "No existe el canal " + toString(command.channelId));
    case ImportReport::Status::ChannelInactive:
        return fail(ErrorCode::LimitChannels,
                    "El canal " + toString(command.channelId) + " está fuera de la edición y no se puede editar");
    case ImportReport::Status::LimitReached:
    {
        EditOutcome outcome;
        outcome.error =
            makeLimitError(report.limit->code, report.limit->used, report.limit->max, report.limit->message);
        return outcome;
    }
    case ImportReport::Status::Ok:
        break;
    }

    json warnings = json::array();
    for (const auto& issue : parsed.issues)
        warnings.push_back(issue.message);
    for (const auto& warning : report.warnings)
        warnings.push_back(warning);
    EditOutcome outcome;
    outcome.data = dumpJson({{"imported", report.imported},
                             {"missing", report.missing},
                             {"stateNotImported", report.stateNotImported},
                             {"substituted", report.substituted},
                             {"warnings", warnings}});
    return outcome;
}
} // namespace backlinedsp
