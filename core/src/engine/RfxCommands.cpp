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

/// WS-334 (L3): `warningCauses` paralelo a `warnings`, sólo si alguna causa tiene forma y los tamaños coinciden.
void putWarningCauses(json& data, const std::vector<std::string>& causes, std::size_t warnings)
{
    if (causes.size() != warnings ||
        std::none_of(causes.begin(), causes.end(), [](const std::string& c) { return !c.empty(); }))
        return;
    json list = json::array();
    for (const auto& text : causes)
    {
        auto cause = engine_texts::causeFromText(text);
        list.push_back(cause.is_object() ? std::move(cause) : json(nullptr));
    }
    data["warningCauses"] = std::move(list);
}

/// WS-334: el error con el texto y los `args` de una forma de EngineTexts.
EditOutcome fail(ErrorCode code, const engine_texts::EngineText& text)
{
    EditOutcome outcome;
    outcome.error = makeError(code, text);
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
        return fail(ErrorCode::NotFoundChannel, engine_texts::notFoundChannel(toString(command.channelId)));

    const auto written =
        session_detail::writeFileAtomic(pathOf(command.path), writeRfxChain(*chain), /*keepBackup=*/false);
    if (!written.ok)
        return fail(ErrorCode::SessionIo, engine_texts::sessionIoChainWrite(engine_texts::causeIo(
                                              written.causeCode, written.causeDetail, written.error)));

    EditOutcome outcome;
    outcome.modifiesSession = false; // WS-101: exportar no cambia la sesión
    json data{{"exported", chain->plugins.size()}, {"path", command.path}, {"warnings", chain->warnings}};
    putWarningCauses(data, chain->warningCauses, chain->warnings.size());
    outcome.data = dumpJson(data);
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
                const auto cause = engine_texts::causeChainExportLiveState(name);
                // `warningCauses` sigue paralelo a `warnings`: si antes no había ninguna causa, se rellena con `null`.
                if (!data.contains("warningCauses"))
                    data["warningCauses"] = json(data["warnings"].size(), json(nullptr));
                data["warnings"].push_back(engine_texts::causeMessage(cause));
                data["warningCauses"].push_back(cause);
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
        return fail(ErrorCode::SessionIo, engine_texts::sessionIoFileOpenFailed(command.path));
    const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());

    const auto parsed = parseRfxChain(text);
    if (!parsed.chain)
        return fail(ErrorCode::SessionIo, engine_texts::sessionIoNotRfxChain(command.path));

    const auto report =
        importChainIntoChannel(session, command.channelId, *parsed.chain, catalog, &limits, command.slot);
    switch (report.status)
    {
    case ImportReport::Status::ChannelNotFound:
        return fail(ErrorCode::NotFoundChannel, engine_texts::notFoundChannel(toString(command.channelId)));
    case ImportReport::Status::ChannelInactive:
        return fail(ErrorCode::LimitChannels, engine_texts::limitChannelInactive(toString(command.channelId)));
    case ImportReport::Status::LimitReached:
    {
        EditOutcome outcome;
        outcome.error = makeLimitError(*report.limit);
        return outcome;
    }
    case ImportReport::Status::Ok:
        break;
    }

    json warnings = json::array();
    std::vector<std::string> causes; // WS-334 (L3): paralela a `warnings`
    for (const auto& issue : parsed.issues)
    {
        warnings.push_back(issue.message);
        causes.push_back(issue.args);
    }
    for (std::size_t i = 0; i < report.warnings.size(); ++i)
    {
        warnings.push_back(report.warnings[i]);
        causes.push_back(i < report.warningCauses.size() ? report.warningCauses[i] : std::string());
    }
    json data{{"imported", report.imported},
              {"missing", report.missing},
              {"stateNotImported", report.stateNotImported},
              {"substituted", report.substituted},
              {"warnings", warnings}};
    putWarningCauses(data, causes, warnings.size());
    EditOutcome outcome;
    outcome.data = dumpJson(data);
    return outcome;
}
} // namespace backlinedsp
