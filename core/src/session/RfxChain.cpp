#include "backlinedsp/session/RfxChain.h"

#include "protocol/EngineTexts.h" // WS-334 (fase 4ab, L3)

#include "backlinedsp/session/ActiveSet.h"
#include "plugins/PluginUid.h"
#include "session/BlobCodec.h"

#include <algorithm>
#include <cctype>
#include <span>

namespace backlinedsp
{
namespace
{
constexpr std::size_t kBase64LineLength = 128;

// --- utilidades de texto ---------------------------------------------------------------------------------------

std::string trimmed(std::string_view text)
{
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t'))
        text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r'))
        text.remove_suffix(1);
    return std::string(text);
}

std::vector<std::string_view> splitLines(std::string_view text)
{
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF)
        text.remove_prefix(3);
    std::vector<std::string_view> lines;
    while (!text.empty())
    {
        const auto end = text.find('\n');
        auto line = text.substr(0, end);
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);
        lines.push_back(line);
        if (end == std::string_view::npos)
            break;
        text.remove_prefix(end + 1);
    }
    return lines;
}

/// Tokens separados por espacios; las comillas `"`, `'` y `` ` `` agrupan (como el parser de Reaper).
std::vector<std::string> tokenize(std::string_view line)
{
    std::vector<std::string> tokens;
    std::size_t i = 0;
    while (i < line.size())
    {
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t'))
            ++i;
        if (i >= line.size())
            break;
        std::string token;
        if (line[i] == '"' || line[i] == '\'' || line[i] == '`')
        {
            const char quoteChar = line[i++];
            while (i < line.size() && line[i] != quoteChar)
                token += line[i++];
            if (i < line.size())
                ++i;
        }
        else
        {
            while (i < line.size() && line[i] != ' ' && line[i] != '\t')
                token += line[i++];
        }
        tokens.push_back(std::move(token));
    }
    return tokens;
}

std::string quote(std::string text)
{
    char q = '"';
    if (text.find('"') != std::string::npos)
        q = text.find('\'') == std::string::npos ? '\'' : (text.find('`') == std::string::npos ? '`' : '\0');
    if (q == '\0')
    {
        std::replace(text.begin(), text.end(), '"', '\'');
        q = '"';
    }
    return std::string(1, q) + text + std::string(1, q);
}

bool isHex(std::string_view text)
{
    return !text.empty() && std::all_of(text.begin(), text.end(),
                                        [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; });
}

std::string upper(std::string text)
{
    for (auto& c : text)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return text;
}

// --- cabecera de estado (PROVISIONAL, no verificada con Reaper) --------------------------------------------------

std::uint32_t readU32(const std::vector<std::byte>& bytes, std::size_t offset)
{
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4; ++i)
        value |= static_cast<std::uint32_t>(std::to_integer<unsigned>(bytes[offset + i])) << (8 * i);
    return value;
}

void writeU32(std::vector<std::byte>& bytes, std::uint32_t value)
{
    for (int i = 0; i < 4; ++i)
        bytes.push_back(static_cast<std::byte>((value >> (8 * i)) & 0xFFu));
}

/// u32 LE tamaño del componente + u32 LE tamaño del controlador (0) + bytes. Sólo si los tamaños cuadran.
std::optional<std::vector<std::byte>> unwrapVst3State(const std::vector<std::byte>& raw)
{
    if (raw.size() <= 8)
        return std::nullopt;
    const auto component = readU32(raw, 0);
    const auto controller = readU32(raw, 4);
    if (controller != 0 || component == 0 || raw.size() != 8u + component)
        return std::nullopt;
    return std::vector<std::byte>(raw.begin() + 8, raw.end());
}

std::vector<std::byte> wrapVst3State(const std::vector<std::byte>& state)
{
    std::vector<std::byte> raw;
    raw.reserve(state.size() + 8);
    writeU32(raw, static_cast<std::uint32_t>(state.size()));
    writeU32(raw, 0);
    raw.insert(raw.end(), state.begin(), state.end());
    return raw;
}

// --- parser ----------------------------------------------------------------------------------------------------

/// "VST3: Nombre (Fabricante)" -> tipo, nombre, fabricante.
void splitDisplayName(const std::string& display, RfxChainPlugin& plugin)
{
    std::string rest = display;
    const auto colon = display.find(':');
    std::string type = colon == std::string::npos ? std::string{} : display.substr(0, colon);
    if (colon != std::string::npos)
        rest = trimmed(std::string_view(display).substr(colon + 1));
    if (type.size() > 1 && type.back() == 'i') // VSTi, VST3i, AUi, CLAPi
        type.pop_back();
    if (!type.empty())
        plugin.type = upper(type);
    if (!rest.empty() && rest.back() == ')')
    {
        const auto open = rest.rfind(" (");
        if (open != std::string::npos)
        {
            plugin.vendor = rest.substr(open + 2, rest.size() - open - 3);
            rest.resize(open);
        }
    }
    plugin.name = rest;
}

/// El token de identidad de un `<VST`: `1484571694{HEX}` (VST3), `1919247213<HEX>` o un número (VST2).
std::optional<engine_texts::Cause> readVstId(const std::string& token, RfxChainPlugin& plugin)
{
    const auto open = token.find('{');
    if (open != std::string::npos && plugin.type == "VST3")
    {
        const auto close = token.find('}', open);
        const auto hex = token.substr(open + 1, close == std::string::npos ? std::string::npos : close - open - 1);
        if (hex.size() == 32 && isHex(hex))
        {
            plugin.uid = upper(hex);
            return std::nullopt;
        }
        return engine_texts::causeChainParseBadClassId(plugin.name);
    }
    plugin.uid = token.substr(0, token.find('<')); // VST2: el número de identificador
    return std::nullopt;
}

class Parser
{
public:
    RfxParseResult run(std::string_view text)
    {
        const auto lines = splitLines(text);
        for (std::size_t n = 0; n < lines.size(); ++n)
        {
            line_ = static_cast<int>(n) + 1;
            const std::string line = trimmed(lines[n]);
            if (line.empty())
                continue;
            if (inPlugin_)
                pluginLine(line);
            else if (skipDepth_ > 0)
                skipLine(line);
            else
                topLine(line);
        }
        if (inPlugin_)
        {
            issue(IssueSeverity::Warning, engine_texts::causeChainParseUnclosed());
            finishPlugin();
        }

        RfxParseResult result;
        if (sawContent_ || !chain_.plugins.empty())
            result.chain = std::move(chain_);
        else
            issue(IssueSeverity::Error, engine_texts::causeChainParseNotAChain());
        result.issues = std::move(issues_);
        return result;
    }

private:
    void issue(IssueSeverity severity, const engine_texts::Cause& cause)
    {
        issues_.push_back({severity, engine_texts::causeMessage(cause), line_, engine_texts::causeToText(cause)});
    }

    void topLine(const std::string& line)
    {
        if (line[0] == '#')
        {
            commentLine(line);
            return;
        }
        if (line[0] == '>')
            return; // cierre de <FXCHAIN
        if (line[0] == '<')
        {
            blockStart(line);
            return;
        }
        const auto tokens = tokenize(line);
        if (tokens.empty())
            return;
        const auto& key = tokens[0];
        if (key == "BYPASS")
        {
            sawContent_ = true;
            pendingBypass_ = tokens.size() > 1 && tokens[1] == "1";
            pendingOffline_ = tokens.size() > 2 && tokens[2] == "1";
        }
        else if (key == "FXID")
        {
            if (!chain_.plugins.empty() && tokens.size() > 1)
                chain_.plugins.back().fxid = tokens[1];
        }
        // SHOW, LASTSEL, DOCKED, WNDRECT, FLOATPOS, WAK, PRESETNAME...: sin efecto en nuestro modelo.
    }

    void commentLine(const std::string& line)
    {
        const auto tokens = tokenize(line);
        if (tokens.size() >= 3 && tokens[0] == "#" && tokens[1] == "WS-AU-STATE")
        {
            auStateLine(tokens[2]);
            return;
        }
        if (tokens.size() < 6 || tokens[0] != "#" || tokens[1] != "WS-CLAP")
            return;
        RfxChainPlugin plugin;
        plugin.type = "CLAP";
        plugin.bypass = tokens[2] == "1";
        plugin.uid = tokens[3];
        plugin.name = tokens[4];
        plugin.vendor = tokens[5];
        if (tokens.size() > 6 && !tokens[6].empty()) // WS-099: campo final opcional con el estado en base64
        {
            if (auto bytes = session_detail::base64Decode(tokens[6]))
            {
                plugin.rawState = *bytes;
                plugin.state = std::move(*bytes);
                plugin.stateUnderstood = true;
            }
            else
                issue(IssueSeverity::Warning, engine_texts::causeChainParseBadState(plugin.name));
        }
        chain_.plugins.push_back(std::move(plugin));
        sawContent_ = true;
        pendingBypass_ = pendingOffline_ = false;
    }

    /// WS-099: `# WS-AU-STATE <base64>` tras un bloque `<AU`: estado de JUCE del mismo plugin (sólo lo leemos
    /// nosotros).
    void auStateLine(const std::string& encoded)
    {
        if (chain_.plugins.empty() || chain_.plugins.back().type != "AU")
            return;
        auto& plugin = chain_.plugins.back();
        if (auto bytes = session_detail::base64Decode(encoded))
        {
            plugin.state = std::move(*bytes);
            plugin.stateUnderstood = true;
        }
        else
            issue(IssueSeverity::Warning, engine_texts::causeChainParseBadState(plugin.name));
    }

    void blockStart(const std::string& line)
    {
        const auto tokens = tokenize(line);
        const auto kind = upper(tokens[0].substr(1));
        if (kind == "FXCHAIN")
        {
            sawContent_ = true;
            return;
        }
        if (kind == "VST" || kind == "AU" || kind == "CLAP")
        {
            sawContent_ = true;
            beginPlugin(kind, tokens);
            return;
        }
        issue(IssueSeverity::Warning, engine_texts::causeChainParseUnsupportedBlock(tokens[0]));
        skipDepth_ = 1;
    }

    void skipLine(const std::string& line)
    {
        if (line[0] == '<')
            ++skipDepth_;
        else if (line[0] == '>')
            --skipDepth_;
    }

    void beginPlugin(const std::string& kind, const std::vector<std::string>& tokens)
    {
        current_ = RfxChainPlugin{};
        current_.type = kind;
        current_.bypass = pendingBypass_;
        current_.offline = pendingOffline_;
        pendingBypass_ = pendingOffline_ = false;
        base64_.clear();
        if (tokens.size() < 2)
            issue(IssueSeverity::Warning, engine_texts::causeChainParseNoName());
        else
            splitDisplayName(tokens[1], current_);
        if (kind == "VST")
        {
            if (tokens.size() > 2)
                current_.file = tokens[2];
            if (tokens.size() > 4)
                current_.label = tokens[4];
            if (tokens.size() > 5)
                if (auto problem = readVstId(tokens[5], current_))
                    issue(IssueSeverity::Warning, std::move(*problem));
        }
        else if (kind == "CLAP" && tokens.size() > 2)
            current_.uid = tokens[2];
        if (current_.label == current_.name)
            current_.label.clear();
        inPlugin_ = true;
    }

    void pluginLine(const std::string& line)
    {
        if (line[0] == '>')
        {
            finishPlugin();
            return;
        }
        base64_ += line;
    }

    void finishPlugin()
    {
        inPlugin_ = false;
        if (!base64_.empty())
        {
            if (auto bytes = session_detail::base64Decode(base64_))
            {
                current_.rawState = std::move(*bytes);
                if (current_.type == "VST3")
                    if (auto payload = unwrapVst3State(current_.rawState))
                    {
                        current_.state = std::move(*payload);
                        current_.stateUnderstood = true;
                    }
            }
            else
                issue(IssueSeverity::Warning, engine_texts::causeChainParseBadState(current_.name));
        }
        chain_.plugins.push_back(std::move(current_));
        current_ = RfxChainPlugin{};
        base64_.clear();
    }

    RfxChain chain_;
    std::vector<RfxIssue> issues_;
    RfxChainPlugin current_;
    std::string base64_;
    int line_ = 0;
    int skipDepth_ = 0;
    bool inPlugin_ = false;
    bool sawContent_ = false;
    bool pendingBypass_ = false;
    bool pendingOffline_ = false;
};

// --- escritor --------------------------------------------------------------------------------------------------

std::string displayName(const RfxChainPlugin& plugin, const std::string& type)
{
    std::string text = type + ": " + plugin.name;
    if (!plugin.vendor.empty())
        text += " (" + plugin.vendor + ")";
    return text;
}

/// GUID determinista a partir de la identidad del plugin y su posición.
std::string syntheticGuid(const RfxChainPlugin& plugin, std::size_t index)
{
    const std::string seed =
        plugin.type + "|" + plugin.name + "|" + plugin.vendor + "|" + plugin.uid + "|" + std::to_string(index);
    const auto hex = upper(session_detail::sha256Hex(std::as_bytes(std::span(seed.data(), seed.size()))));
    return "{" + hex.substr(0, 8) + "-" + hex.substr(8, 4) + "-" + hex.substr(12, 4) + "-" + hex.substr(16, 4) + "-" +
           hex.substr(20, 12) + "}";
}

void writePluginBlock(std::string& out, const RfxChainPlugin& plugin, std::size_t index)
{
    out += "BYPASS " + std::string(plugin.bypass ? "1" : "0") + " " + (plugin.offline ? "1" : "0") + " 0\n";
    if (plugin.type == "CLAP")
    {
        // Forma de Reaper para CLAP no verificada: se escribe como comentario que sólo leemos nosotros.
        out += "# WS-CLAP " + std::string(plugin.bypass ? "1" : "0") + " " + quote(plugin.uid) + " " +
               quote(plugin.name) + " " + quote(plugin.vendor);
        // WS-099: estado de CLAP en base64 como campo final opcional (la lectura acepta la línea sin él).
        if (!plugin.state.empty())
            out += " " + session_detail::base64Encode(plugin.state);
        out += "\n";
    }
    else if (plugin.type == "AU")
    {
        out += "<AU " + quote(displayName(plugin, "AU")) + " " +
               quote((plugin.vendor.empty() ? std::string{} : plugin.vendor + ": ") + plugin.name) + " \"\"\n";
    }
    else
    {
        std::string id = plugin.uid.empty() ? "0" : plugin.uid;
        if (plugin.type == "VST3")
            if (const auto classId = plugins_detail::parseVst3ClassId(plugin.uid))
                id = std::to_string(plugins_detail::juceVst3UniqueId(*classId)) + "{" + plugin.uid + "}";
        out += "<VST " + quote(displayName(plugin, plugin.type)) + " " + quote(plugin.file) + " 0 " +
               quote(plugin.label) + " " + id + " \"\"\n";
    }
    if (plugin.type != "CLAP")
    {
        const auto encoded = session_detail::base64Encode(plugin.rawState);
        for (std::size_t pos = 0; pos < encoded.size(); pos += kBase64LineLength)
            out += encoded.substr(pos, kBase64LineLength) + "\n";
        out += ">\n";
    }
    // WS-099: el bloque de estado de AU en Reaper no se ha podido verificar, así que el estado de JUCE va en un
    // comentario propio y el bloque `<AU` queda vacío como hasta ahora.
    if (plugin.type == "AU" && !plugin.state.empty())
        out += "# WS-AU-STATE " + session_detail::base64Encode(plugin.state) + "\n";
    out += "FLOATPOS 0 0 0 0\n";
    out += "FXID " + (plugin.fxid.empty() ? syntheticGuid(plugin, index) : plugin.fxid) + "\n";
    out += "WAK 0 0\n";
}

// --- sesión ---------------------------------------------------------------------------------------------------

ChannelModel* findChannel(SessionModel& session, ChannelId id)
{
    const auto it = std::find_if(session.channels.begin(), session.channels.end(),
                                 [&](const ChannelModel& c) { return c.id == id; });
    return it == session.channels.end() ? nullptr : &*it;
}

std::string fileName(const std::string& path)
{
    const auto slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::optional<PluginFormatId> formatOf(const std::string& type)
{
    if (type == "VST3")
        return PluginFormatId::Vst3;
    if (type == "AU")
        return PluginFormatId::AudioUnit;
    if (type == "CLAP")
        return PluginFormatId::Clap;
    return std::nullopt; // VST2 u otro: este host no los carga
}

/// Códec del estado que produce cada formato (el mismo que PluginState::codec; ADR-0004 §5).
std::string_view stateCodecOf(PluginFormatId format)
{
    switch (format)
    {
    case PluginFormatId::Vst3:
        return "juce.vst3";
    case PluginFormatId::AudioUnit:
        return "juce.au";
    case PluginFormatId::Clap:
        return "clap.state";
    default:
        return {};
    }
}

std::string describe(const RfxChainPlugin& plugin)
{
    return plugin.vendor.empty() ? plugin.name : plugin.name + " (" + plugin.vendor + ")";
}

/// WS-334 (L3): un aviso con su causa: el español de siempre en `warnings` y la causa con forma en `causes`.
void addWarning(std::vector<std::string>& warnings, std::vector<std::string>& causes, const engine_texts::Cause& cause)
{
    warnings.push_back(engine_texts::causeMessage(cause));
    causes.push_back(engine_texts::causeToText(cause));
}
} // namespace

RfxParseResult parseRfxChain(std::string_view text)
{
    return Parser().run(text);
}

std::string writeRfxChain(const RfxChain& chain, const RfxWriteOptions& options)
{
    std::string out;
    if (options.fxchainWrapper)
        out += "<FXCHAIN\nSHOW 0\nLASTSEL 0\nDOCKED 0\n";
    for (std::size_t i = 0; i < chain.plugins.size(); ++i)
        writePluginBlock(out, chain.plugins[i], i);
    if (options.fxchainWrapper)
        out += ">\n";
    return out;
}

std::optional<RfxChain> exportChannelChain(const SessionModel& session, ChannelId channel, const PluginCatalog* catalog,
                                           const RfxExportOptions& options)
{
    const auto channelIt = std::find_if(session.channels.begin(), session.channels.end(),
                                        [&](const ChannelModel& c) { return c.id == channel; });
    if (channelIt == session.channels.end())
        return std::nullopt;
    const auto& model = *channelIt;

    RfxChain chain;
    if (!model.routing.empty())
        addWarning(chain.warnings, chain.warningCauses, engine_texts::causeChainExportFreeRouting(toString(channel)));

    for (const auto id : model.chain)
    {
        const auto it = std::find_if(session.plugins.begin(), session.plugins.end(),
                                     [&](const PluginModel& p) { return p.id == id; });
        if (it == session.plugins.end())
        {
            addWarning(chain.warnings, chain.warningCauses, engine_texts::causeChainExportPluginMissing(toString(id)));
            continue;
        }
        const auto& plugin = *it;
        RfxChainPlugin out;
        out.type = plugin.ref.format == PluginFormatId::AudioUnit ? "AU" : std::string(toString(plugin.ref.format));
        out.name = plugin.ref.name;
        out.vendor = plugin.ref.vendor;
        out.uid = plugin.ref.uid;
        out.bypass = plugin.bypass;
        if (plugin.label != plugin.ref.name && plugin.label != plugin.ref.uid)
            out.label = plugin.label;
        auto path = plugin.ref.path;
        if (path.empty() && catalog)
            if (const auto description = catalog->find(plugin.ref.format, plugin.ref.uid))
                path = description->ref.path;
        out.file = fileName(path);

        if (plugin.ref.format == PluginFormatId::Lv2)
        {
            addWarning(chain.warnings, chain.warningCauses, engine_texts::causeChainExportLv2(describe(out)));
            continue;
        }
        if (plugin.ref.format == PluginFormatId::Clap)
            addWarning(chain.warnings, chain.warningCauses, engine_texts::causeChainExportClap(describe(out)));

        if (options.embedState)
        {
            if (!plugin.state || plugin.state->data.empty())
                addWarning(chain.warnings, chain.warningCauses, engine_texts::causeChainExportNoState(describe(out)));
            else if (plugin.state->codec == stateCodecOf(plugin.ref.format))
            {
                out.state = plugin.state->data;
                out.stateUnderstood = true;
                if (plugin.ref.format == PluginFormatId::Vst3)
                    out.rawState = wrapVst3State(out.state);
            }
            else
                addWarning(chain.warnings, chain.warningCauses,
                           engine_texts::causeChainExportCodec(describe(out), plugin.state->codec));
        }
        chain.plugins.push_back(std::move(out));
    }
    return chain;
}

ImportReport importChainIntoChannel(SessionModel& session, ChannelId channel, const RfxChain& chain,
                                    const PluginCatalog* catalog, const EditionLimits* limits, std::optional<int> slot)
{
    ImportReport report;
    auto* target = findChannel(session, channel);
    if (!target)
    {
        report.status = ImportReport::Status::ChannelNotFound;
        return report;
    }
    if (limits)
    {
        const auto active = resolveActiveSet(session, *limits);
        if (std::find(active.activeChannels.begin(), active.activeChannels.end(), channel) ==
            active.activeChannels.end())
        {
            report.status = ImportReport::Status::ChannelInactive;
            return report;
        }
    }
    if (!target->routing.empty())
        addWarning(report.warnings, report.warningCauses, engine_texts::causeChainImportFreeRouting(toString(channel)));

    // Para deshacer si algo no cabe.
    const auto pluginsBefore = session.plugins.size();
    const auto chainBefore = target->chain.size();
    const auto nextBefore = session.nextId.pl;

    for (const auto& item : chain.plugins)
    {
        const auto format = formatOf(item.type);
        PluginRef want;
        want.format = format.value_or(PluginFormatId::Vst3);
        want.uid = item.uid;
        want.name = item.name;
        want.vendor = item.vendor;
        if (!item.file.empty())
            want.path = "$VST3/" + item.file;

        std::optional<PluginRef> resolved;
        bool substituted = false;
        if (catalog)
        {
            if (format && !item.uid.empty())
                if (const auto found = catalog->find(*format, item.uid))
                    resolved = found->ref;
            if (!resolved)
            {
                const auto candidates = catalog->substitutesFor(want);
                if (!candidates.empty())
                {
                    resolved = candidates.front().ref;
                    substituted = true;
                }
            }
        }

        // Un plugin faltante no consume cupo (ActiveSet); uno resuelto sí.
        if (resolved && limits)
            if (const auto limit = checkCanAddPlugin(session, *limits))
            {
                session.plugins.resize(pluginsBefore);
                target->chain.resize(chainBefore);
                session.nextId.pl = nextBefore;
                ImportReport failed;
                failed.status = ImportReport::Status::LimitReached;
                failed.limit = *limit;
                failed.warnings = std::move(report.warnings);
                failed.warningCauses = std::move(report.warningCauses);
                return failed;
            }

        PluginModel model;
        model.id = PluginId{session.nextId.pl++};
        model.bypass = item.bypass;
        model.ref = resolved ? *resolved : want;
        model.label = !item.label.empty() ? item.label : (item.name.empty() ? model.ref.uid : item.name);
        model.missing = !resolved;
        if (!format)
            addWarning(report.warnings, report.warningCauses,
                       engine_texts::causeChainImportFormat(describe(item), item.type));
        if (!resolved)
            report.missing.push_back(describe(item));
        if (substituted)
            report.substituted.push_back(describe(item) + " -> " + model.ref.name + " (" +
                                         std::string(toString(model.ref.format)) + ")");

        if (!item.rawState.empty() || item.stateUnderstood)
        {
            // El estado entendido es de JUCE/VST3 y sólo vale para la misma clase: ni sustituto ni otro formato.
            // Un AU no lleva uid en el archivo: se resuelve por nombre (sustituto), y si es el mismo nombre y formato
            // vale.
            const bool sameAu = substituted && format == PluginFormatId::AudioUnit && resolved &&
                                resolved->format == PluginFormatId::AudioUnit && resolved->name == item.name;
            const bool applicable = item.stateUnderstood && format && (!substituted || sameAu) &&
                                    (!resolved || resolved->format == *format);
            if (applicable)
                model.state = PluginState{std::string(stateCodecOf(*format)), item.state};
            else
            {
                model.state = PluginState{std::string(kReaperRawStateCodec), item.rawState};
                report.stateNotImported.push_back(describe(item));
            }
        }
        target->chain.push_back(model.id);
        session.plugins.push_back(std::move(model));
        ++report.imported;
    }
    // WS-099: `slot` = posición de inserción (0 = al principio); fuera de rango o ausente = al final.
    if (slot && *slot >= 0 && static_cast<std::size_t>(*slot) < chainBefore)
        std::rotate(target->chain.begin() + *slot, target->chain.begin() + static_cast<std::ptrdiff_t>(chainBefore),
                    target->chain.end());
    return report;
}
} // namespace backlinedsp
