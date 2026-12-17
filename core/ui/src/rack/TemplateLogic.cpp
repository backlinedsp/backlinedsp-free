#include "backlinedsp/ui/rack/TemplateLogic.h"
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/DesignText.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iterator>
#include <system_error>

namespace fs = std::filesystem;

namespace backlinedsp::ui
{
namespace
{
using json = nlohmann::json;

/// WS-334 (4c): `warningCauses`, lista paralela a `warnings`. Un objeto se guarda como su texto JSON; `null` u otro
/// valor, como vacío. Si no es una lista o su tamaño no coincide con `expected`, se descarta entera (se enseñan los
/// textos del motor). No traduce nada: es la capa de respuestas.
std::vector<std::string> causeList(const json& object, const char* key, std::size_t expected)
{
    std::vector<std::string> out;
    if (!object.contains(key) || !object[key].is_array() || object[key].size() != expected)
        return out;
    for (const auto& item : object[key])
        out.push_back(item.is_object() ? item.dump(-1, ' ', false, json::error_handler_t::replace) : std::string{});
    return out;
}

std::vector<std::string> stringList(const json& object, const char* key)
{
    std::vector<std::string> out;
    if (const auto it = object.find(key); it != object.end() && it->is_array())
        for (const auto& item : *it)
            if (item.is_string())
                out.push_back(item.get<std::string>());
    return out;
}

std::string trimmed(const std::string& text)
{
    const auto isSpace = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && isSpace(text[begin]))
        ++begin;
    while (end > begin && isSpace(text[end - 1]))
        --end;
    return text.substr(begin, end - begin);
}

std::size_t utf8Chars(const std::string& text)
{
    std::size_t n = 0;
    for (const unsigned char c : text)
        if ((c & 0xC0) != 0x80)
            ++n;
    return n;
}

long tenths(double ms)
{
    return std::lround(ms * 10.0);
}

fs::path pathFromUtf8(const std::string& text)
{
    return fs::path(std::u8string(text.begin(), text.end()));
}

std::string utf8Of(const fs::path& path)
{
    const auto u8 = path.generic_u8string();
    return std::string(u8.begin(), u8.end());
}

/// Nombre de archivo válido en Windows y macOS: sin `<>:"/\|?*` ni controles, sin punto o espacio al final y sin los
/// nombres reservados de Windows.
std::string sanitizeFileStem(const std::string& name)
{
    std::string out;
    for (const unsigned char c : name)
    {
        if (c < 0x20 || c == '<' || c == '>' || c == ':' || c == '"' || c == '/' || c == '\\' || c == '|' || c == '?' ||
            c == '*')
            out += '_';
        else
            out += static_cast<char>(c);
    }
    while (!out.empty() && (out.back() == '.' || out.back() == ' '))
        out.pop_back();
    std::size_t start = 0;
    while (start < out.size() && out[start] == ' ')
        ++start;
    out = out.substr(start);
    if (out.empty())
        out = i18n::tr("app.default.template");
    std::string upper = out.substr(0, out.find('.'));
    for (auto& ch : upper)
        if (ch >= 'a' && ch <= 'z')
            ch = static_cast<char>(ch - 'a' + 'A');
    static const char* const reserved[] = {"CON",  "PRN",  "AUX",  "NUL",  "COM1", "COM2", "COM3", "COM4",
                                           "COM5", "COM6", "COM7", "COM8", "COM9", "LPT1", "LPT2", "LPT3",
                                           "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
    for (const auto* r : reserved)
        if (upper == r)
            return i18n::tr("app.default.template") + " " + out;
    if (out.size() > 120)
        out.resize(120);
    return out;
}

std::string kHzText(double sampleRate)
{
    return formatSampleRateText(sampleRate); // WS-140
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Respuestas del motor
// ---------------------------------------------------------------------------------------------------------------------
bool parseChainTransfer(std::string_view text, ChainTransferResult& out)
{
    const auto doc = json::parse(text, nullptr, false);
    if (doc.is_discarded() || !doc.is_object())
        return false;
    out.warnings = stringList(doc, "warnings");
    out.warningCauses = causeList(doc, "warningCauses", out.warnings.size()); // WS-334 (4c)
    if (out.kind == ChainTransferResult::Kind::Export)
    {
        if (!doc.contains("exported") || !doc["exported"].is_number_integer())
            return false;
        out.count = doc["exported"].get<int>();
        if (doc.contains("path") && doc["path"].is_string())
            out.path = doc["path"].get<std::string>();
        return true;
    }
    if (!doc.contains("imported") || !doc["imported"].is_number_integer())
        return false;
    out.count = doc["imported"].get<int>();
    out.missing = stringList(doc, "missing");
    out.stateNotImported = stringList(doc, "stateNotImported");
    out.substituted = stringList(doc, "substituted");
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Plan de copiar / aplicar
// ---------------------------------------------------------------------------------------------------------------------
namespace
{
const ChannelView* viewOf(const RackState& rack, ChannelId id)
{
    for (const auto& c : rack.channels)
        if (c.id == id)
            return &c;
    return nullptr;
}
} // namespace

double chainLatencyMs(const ChannelView& channel)
{
    double ms = 0.0;
    for (const auto& s : channel.slots)
        if (s.active && !s.bypass)
            ms += static_cast<double>(s.latencyMs);
    return ms;
}

std::vector<std::string> transferSummaryPieces(int pluginCount, double latencyMs, double sampleRate)
{
    std::vector<std::string> pieces;
    pieces.push_back(i18n::tr("app.templates.summary.plugins", {{"count", pluginCount}}));
    if (latencyMs >= 0.0)
    {
        const std::string ms = formatMs(latencyMs);
        const std::string rate = kHzText(sampleRate);
        pieces.push_back(i18n::tr("app.templates.summary.latency",
                                  {{"ms", std::string_view(ms)}, {"rate", std::string_view(rate)}}));
    }
    return pieces;
}

std::string transferSummary(int pluginCount, double latencyMs, double sampleRate)
{
    // Piezas autónomas unidas con « · ».
    std::string out;
    for (const auto& piece : transferSummaryPieces(pluginCount, latencyMs, sampleRate))
        out += (out.empty() ? "" : " · ") + piece;
    return out;
}

std::string fitWords(const std::string& text, float maxWidth, const TextMeasure& measure)
{
    if (measure(text) <= maxWidth)
        return text;
    // Palabras separadas por espacios; el «…» va pegado a la última que quede.
    std::vector<std::string> words;
    std::size_t pos = 0;
    while (pos < text.size())
    {
        const auto end = text.find(' ', pos);
        const auto stop = end == std::string::npos ? text.size() : end;
        if (stop > pos)
            words.push_back(text.substr(pos, stop - pos));
        pos = stop + 1;
    }
    while (!words.empty())
    {
        std::string candidate;
        for (const auto& w : words)
            candidate += (candidate.empty() ? "" : " ") + w;
        candidate += "…"; // ellipsis
        if (measure(candidate) <= maxWidth)
            return candidate;
        words.pop_back();
    }
    return {};
}

std::string fitTitleWithName(const std::string& prefix, const std::string& name, const std::string& suffix,
                             const std::string& fallback, float maxWidth, const TextMeasure& measure)
{
    const auto whole = prefix + name + suffix;
    if (measure(whole) <= maxWidth)
        return whole;
    const float room = maxWidth - measure(prefix) - measure(suffix);
    const auto fitted = room > 0.0f ? fitWords(name, room, measure) : std::string{};
    return fitted.empty() ? fallback : prefix + fitted + suffix;
}

std::string fitTitleWithName(const std::function<std::string(const std::string&)>& make, const std::string& name,
                             const std::string& fallback, float maxWidth, const TextMeasure& measure)
{
    const auto whole = make(name);
    if (measure(whole) <= maxWidth)
        return whole;
    // El nombre pierde palabras y acaba en «…» (el título entero se mide con cada candidato).
    std::vector<std::string> words;
    std::size_t pos = 0;
    while (pos < name.size())
    {
        const auto end = name.find(' ', pos);
        const auto stop = end == std::string::npos ? name.size() : end;
        if (stop > pos)
            words.push_back(name.substr(pos, stop - pos));
        pos = stop + 1;
    }
    while (!words.empty())
    {
        std::string candidate;
        for (const auto& w : words)
            candidate += (candidate.empty() ? "" : " ") + w;
        candidate += "…"; // ellipsis
        const auto title = make(candidate);
        if (measure(title) <= maxWidth)
            return title;
        words.pop_back();
    }
    return fallback;
}

std::string fitTemplateRow(const std::string& name, const std::string& summary, const std::string& date, float maxWidth,
                           const TextMeasure& measure)
{
    // Texto ya compuesto (sólo lo usan las pruebas y quien no tenga las piezas): se parte por « · ».
    std::vector<std::string> pieces;
    const std::string pieceSep = " \xC2\xB7 ";
    for (std::size_t pos = 0; pos <= summary.size();)
    {
        const auto end = summary.find(pieceSep, pos);
        const auto stop = end == std::string::npos ? summary.size() : end;
        if (stop > pos)
            pieces.push_back(summary.substr(pos, stop - pos));
        if (end == std::string::npos)
            break;
        pos = end + pieceSep.size();
    }
    return fitTemplateRow(name, pieces, date, maxWidth, measure);
}

std::string fitTemplateRow(const std::string& name, const std::vector<std::string>& pieces, const std::string& date,
                           float maxWidth, const TextMeasure& measure)
{
    const std::string sep = "  \xC2\xB7  "; // «  ·  »
    const std::string pieceSep = " \xC2\xB7 ";
    const std::string tail = date.empty() ? std::string{} : sep + date;
    const float room = maxWidth - measure(tail);
    // 1) Todo el resumen; 2) el resumen sin sus últimas piezas; 3) sólo el nombre, recortado por palabra.
    for (std::size_t count = pieces.size(); count > 0; --count)
    {
        std::string left = name;
        for (std::size_t i = 0; i < count; ++i)
            left += (i == 0 ? sep : pieceSep) + pieces[i];
        if (measure(left) <= room)
            return left + tail;
    }
    if (measure(name) <= room)
        return name + tail;
    auto fitted = fitWords(name, room, measure);
    if (fitted.empty())
        fitted = "…";
    return fitted + tail;
}

std::optional<TransferSource> chainSource(const RackState& rack, ChannelId channel)
{
    const auto* view = viewOf(rack, channel);
    if (view == nullptr)
        return std::nullopt;
    TransferSource source;
    source.pluginCount = static_cast<int>(view->slots.size());
    source.latencyMs = chainLatencyMs(*view);
    source.channel = channel;
    return source;
}

std::string channelDisplayName(const RackState& rack, ChannelId channel)
{
    for (std::size_t i = 0; i < rack.channels.size(); ++i)
        if (rack.channels[i].id == channel)
        {
            auto text = std::to_string(i + 1);
            if (!rack.channels[i].name.empty())
                text += " · " + rack.channels[i].name;
            return text;
        }
    return {};
}

std::vector<ChannelId> transferTargets(const RackState& rack, ChannelId source)
{
    std::vector<ChannelId> out;
    for (const auto& c : rack.channels)
        if (c.id != source)
            out.push_back(c.id);
    return out;
}

TransferPlan planTransfer(const RackState& rack, const TransferSource& source, ChannelId destination, TransferMode mode)
{
    TransferPlan plan;
    plan.destination = destination;
    plan.mode = mode;
    plan.incoming = source.pluginCount;
    plan.limit = rack.usage.pluginInstances.max;
    const auto* dst = viewOf(rack, destination);
    if (dst == nullptr)
    {
        plan.block = TransferBlock::NotFound;
        plan.blockReason = i18n::tr("app.templates.block.notFound");
        return plan;
    }
    plan.destinationName = channelDisplayName(rack, destination);
    plan.destinationCount = static_cast<int>(dst->slots.size());
    plan.needsChoice = plan.destinationCount > 0;
    const int quota = source.quotaCount >= 0 ? source.quotaCount : source.pluginCount;
    plan.usedAfter =
        rack.usage.pluginInstances.used + quota - (mode == TransferMode::Replace ? plan.destinationCount : 0);

    plan.budgetMs = rack.latencyBudgetMs > 0.0f ? static_cast<double>(rack.latencyBudgetMs) : 0.0;
    plan.destinationMs = mode == TransferMode::Replace ? 0.0 : chainLatencyMs(*dst);
    plan.latencyKnown = source.latencyMs >= 0.0;
    plan.totalMs = plan.destinationMs + std::max(0.0, source.latencyMs);
    if (plan.latencyKnown && plan.budgetMs > 0.0 && tenths(plan.totalMs) > tenths(plan.budgetMs))
    {
        plan.exceedsBudget = true;
        plan.budgetWarning =
            i18n::tr("app.library.insert.warning", {{"budget", std::string_view(formatMs(plan.budgetMs))},
                                                    {"total", std::string_view(formatMs(plan.totalMs))}});
    }

    if (source.channel.isValid() && source.channel == destination)
    {
        plan.block = TransferBlock::SameChannel;
        plan.blockReason = i18n::tr("app.templates.block.sameChannel");
    }
    else if (source.pluginCount <= 0)
    {
        plan.block = TransferBlock::Empty;
        plan.blockReason = i18n::tr("app.templates.block.empty");
    }
    else if (rack.showMode)
    {
        plan.block = TransferBlock::ShowMode;
        plan.blockReason = i18n::tr("app.templates.block.showMode");
    }
    else if (!dst->active)
    {
        plan.block = TransferBlock::Inactive;
        plan.blockReason = i18n::tr("app.templates.block.inactive");
    }
    else if (dst->shape != ChannelShape::Linear)
    {
        plan.block = TransferBlock::NotLinear;
        plan.blockReason = i18n::tr("app.templates.block.notLinear");
    }
    else if (!isUnlimited(plan.limit) && plan.usedAfter > plan.limit)
    {
        plan.block = TransferBlock::Limit;
        plan.blockReason = i18n::tr("app.templates.block.limit", {{"limit", plan.limit}, {"after", plan.usedAfter}});
    }
    else
        plan.block = TransferBlock::None;
    return plan;
}

// ---------------------------------------------------------------------------------------------------------------------
// Copiar la cadena plugin a plugin
// ---------------------------------------------------------------------------------------------------------------------
ChainCopyJob::ChainCopyJob(std::vector<PluginId> sources, ChannelId destination, const RackState& state)
    : sources_(std::move(sources)), destination_(destination)
{
    for (const auto& c : state.channels)
    {
        for (const auto& s : c.slots)
            before_.push_back(s.id);
        if (c.id == destination)
            startCount_ = c.slots.size();
    }
    if (sources_.empty())
        phase_ = Phase::Done;
}

ChainCopyJob::Phase ChainCopyJob::step(IRackSource& source, std::int64_t nowMs)
{
    if (phase_ != Phase::Running)
        return phase_;
    if (lastProgressMs_ < 0)
        lastProgressMs_ = nowMs;
    // Con una fuente síncrona, cada copia aterriza al enviarla: se sigue en el mismo paso.
    for (int guard = 0; guard < 4096 && phase_ == Phase::Running; ++guard)
    {
        std::size_t inDestination = 0;
        for (const auto& c : source.state().channels)
            if (c.id == destination_)
                inDestination = c.slots.size();
        const std::size_t seen = inDestination > startCount_ ? inDestination - startCount_ : 0;
        if (seen > landed_)
        {
            landed_ = std::min(seen, sent_);
            lastProgressMs_ = nowMs;
        }
        if (landed_ >= sources_.size())
        {
            phase_ = Phase::Done;
            break;
        }
        if (landed_ < sent_)
        {
            // Hay una copia en vuelo: esperar a que llegue su delta (o al plazo).
            if (nowMs - lastProgressMs_ > kStallMs)
            {
                phase_ = Phase::Failed;
                failure_ = CommandResult::Invalid;
            }
            break;
        }
        const auto r = source.copyPlugin(sources_[sent_], destination_, static_cast<int>(startCount_ + sent_));
        if (r != CommandResult::Ok)
        {
            phase_ = Phase::Failed;
            failure_ = r;
            break;
        }
        ++sent_;
        lastProgressMs_ = nowMs;
    }
    return phase_;
}

// ---------------------------------------------------------------------------------------------------------------------
// Plantillas guardadas
// ---------------------------------------------------------------------------------------------------------------------
std::string describeTemplateResult(TemplateResult result)
{
    switch (result)
    {
    case TemplateResult::Empty:
        return i18n::tr("app.templates.result.empty");
    case TemplateResult::Duplicate:
        return i18n::tr("app.templates.result.duplicate");
    case TemplateResult::TooLong:
        return i18n::tr("app.templates.result.tooLong", {{"max", kMaxTemplateNameChars}});
    case TemplateResult::NotFound:
        return i18n::tr("app.templates.result.notFound");
    case TemplateResult::IoError:
        return i18n::tr("app.templates.result.ioError");
    case TemplateResult::NotAChain:
        return i18n::tr("app.templates.result.notAChain");
    case TemplateResult::Ok:
    case TemplateResult::NoChange:
        break;
    }
    return {};
}

TemplateStore::TemplateStore(fs::path dataDirectory) : dataDirectory_(std::move(dataDirectory))
{
}

fs::path TemplateStore::folder() const
{
    return dataDirectory_.empty() ? fs::path{} : dataDirectory_ / kFolderName;
}

fs::path TemplateStore::indexFile() const
{
    return dataDirectory_.empty() ? fs::path{} : dataDirectory_ / kIndexName;
}

fs::path TemplateStore::fileOf(const TemplateInfo& info) const
{
    return folder() / pathFromUtf8(info.file);
}

std::string TemplateStore::pathOf(const TemplateInfo& info) const
{
    return utf8Of(fileOf(info));
}

const TemplateInfo* TemplateStore::find(const std::string& name) const
{
    const auto folded = foldText(trimmed(name));
    for (const auto& t : templates_)
        if (foldText(t.name) == folded)
            return &t;
    return nullptr;
}

bool TemplateStore::load()
{
    templates_.clear();
    if (dataDirectory_.empty())
        return false;
    std::ifstream in(indexFile(), std::ios::binary);
    if (!in)
        return false;
    try
    {
        const auto doc = json::parse(in);
        if (!doc.is_object() || doc.value("version", 0) != kIndexVersion || !doc.contains("templates") ||
            !doc["templates"].is_array())
            return false;
        for (const auto& item : doc["templates"])
        {
            if (!item.is_object() || !item.contains("name") || !item["name"].is_string() || !item.contains("file") ||
                !item["file"].is_string())
                continue;
            TemplateInfo info;
            info.name = trimmed(item["name"].get<std::string>());
            info.file = item["file"].get<std::string>();
            if (info.name.empty() || info.file.empty() || find(info.name) != nullptr)
                continue;
            info.description = item.value("description", std::string{});
            info.created = item.value("created", std::string{});
            info.latencyMs = item.value("latencyMs", -1.0);
            info.sampleRate = item.value("sampleRate", 48000.0);
            if (item.contains("plugins") && item["plugins"].is_array())
                for (const auto& p : item["plugins"])
                {
                    if (!p.is_object())
                        continue;
                    TemplatePlugin plugin;
                    plugin.name = p.value("name", std::string{});
                    plugin.known = p.contains("format") && p["format"].is_string() && p.contains("uid");
                    if (plugin.known)
                    {
                        const auto format = parsePluginFormat(p["format"].get<std::string>());
                        if (!format || !p["uid"].is_string())
                            plugin.known = false;
                        else
                            plugin.key = PluginKey{*format, p["uid"].get<std::string>()};
                    }
                    info.plugins.push_back(std::move(plugin));
                }
            templates_.push_back(std::move(info));
        }
        return true;
    }
    catch (const json::exception&)
    {
        templates_.clear();
        return false;
    }
}

bool TemplateStore::save() const
{
    if (dataDirectory_.empty())
        return true;
    auto list = json::array();
    for (const auto& t : templates_)
    {
        auto plugins = json::array();
        for (const auto& p : t.plugins)
        {
            json entry = {{"name", p.name}};
            if (p.known)
            {
                entry["format"] = std::string(toString(p.key.format));
                entry["uid"] = p.key.uid;
            }
            plugins.push_back(std::move(entry));
        }
        list.push_back({{"name", t.name},
                        {"description", t.description},
                        {"file", t.file},
                        {"created", t.created},
                        {"plugins", std::move(plugins)},
                        {"latencyMs", t.latencyMs},
                        {"sampleRate", t.sampleRate}});
    }
    const json doc = {{"version", kIndexVersion}, {"templates", std::move(list)}};
    std::error_code ec;
    fs::create_directories(dataDirectory_, ec);
    const auto target = indexFile();
    auto temp = target;
    temp += ".tmp";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out)
            return false;
        out << doc.dump(2);
        if (!out.good())
            return false;
    }
    fs::rename(temp, target, ec);
    if (ec)
    {
        fs::remove(temp, ec);
        return false;
    }
    return true;
}

TemplateResult TemplateStore::checkName(const std::string& name, const std::string& ignore) const
{
    const auto clean = trimmed(name);
    if (clean.empty())
        return TemplateResult::Empty;
    if (utf8Chars(clean) > kMaxTemplateNameChars)
        return TemplateResult::TooLong;
    const auto folded = foldText(clean);
    const auto ignored = foldText(trimmed(ignore));
    for (const auto& t : templates_)
    {
        const auto other = foldText(t.name);
        if (other == folded && other != ignored)
            return TemplateResult::Duplicate;
    }
    return TemplateResult::Ok;
}

std::string TemplateStore::suggestName(const std::string& channelName, const std::string& date) const
{
    std::string base = channelName.empty() ? i18n::tr("app.default.channelWord") : channelName;
    base += " · " + date;
    if (utf8Chars(base) > kMaxTemplateNameChars - 4)
    {
        // Se recorta el nombre del canal, no la fecha.
        const auto suffix = " · " + date;
        std::string name = channelName;
        while (!name.empty() && utf8Chars(name + suffix) > kMaxTemplateNameChars - 4)
        {
            do
                name.pop_back();
            while (!name.empty() && (static_cast<unsigned char>(name.back()) & 0xC0) == 0x80);
        }
        base = name + suffix;
    }
    if (checkName(base) == TemplateResult::Ok)
        return base;
    for (int n = 2; n < 1000; ++n)
    {
        const auto candidate = base + " (" + std::to_string(n) + ")";
        if (checkName(candidate) == TemplateResult::Ok)
            return candidate;
    }
    return base;
}

std::string TemplateStore::freeFileName(const std::string& name) const
{
    const auto stem = sanitizeFileStem(trimmed(name));
    const auto taken = [&](const std::string& candidate)
    {
        const auto folded = foldText(candidate);
        for (const auto& t : templates_)
            if (foldText(t.file) == folded)
                return true;
        std::error_code ec;
        return !dataDirectory_.empty() && fs::exists(folder() / pathFromUtf8(candidate), ec);
    };
    auto candidate = stem + kExtension;
    for (int n = 2; taken(candidate) && n < 1000; ++n)
        candidate = stem + " (" + std::to_string(n) + ")" + kExtension;
    return candidate;
}

bool TemplateStore::ensureFolder() const
{
    if (dataDirectory_.empty())
        return true;
    std::error_code ec;
    fs::create_directories(folder(), ec);
    return !ec;
}

TemplateResult TemplateStore::add(TemplateInfo info)
{
    info.name = trimmed(info.name);
    if (const auto check = checkName(info.name); check != TemplateResult::Ok)
        return check;
    if (info.file.empty())
        return TemplateResult::IoError;
    if (persistent())
    {
        std::error_code ec;
        if (!fs::exists(fileOf(info), ec))
            return TemplateResult::IoError; // el motor no llegó a escribirla
    }
    templates_.push_back(std::move(info));
    return save() ? TemplateResult::Ok : TemplateResult::IoError;
}

TemplateResult TemplateStore::rename(const std::string& name, const std::string& newName)
{
    const auto folded = foldText(trimmed(name));
    const auto it = std::find_if(templates_.begin(), templates_.end(),
                                 [&](const TemplateInfo& t) { return foldText(t.name) == folded; });
    if (it == templates_.end())
        return TemplateResult::NotFound;
    const auto clean = trimmed(newName);
    if (clean == it->name)
        return TemplateResult::NoChange;
    if (const auto check = checkName(clean, it->name); check != TemplateResult::Ok)
        return check;
    it->name = clean; // el archivo conserva su nombre
    return save() ? TemplateResult::Ok : TemplateResult::IoError;
}

TemplateResult TemplateStore::setDescription(const std::string& name, const std::string& description)
{
    const auto folded = foldText(trimmed(name));
    const auto it = std::find_if(templates_.begin(), templates_.end(),
                                 [&](const TemplateInfo& t) { return foldText(t.name) == folded; });
    if (it == templates_.end())
        return TemplateResult::NotFound;
    if (it->description == description)
        return TemplateResult::NoChange;
    it->description = description;
    return save() ? TemplateResult::Ok : TemplateResult::IoError;
}

TemplateResult TemplateStore::remove(const std::string& name)
{
    const auto folded = foldText(trimmed(name));
    const auto it = std::find_if(templates_.begin(), templates_.end(),
                                 [&](const TemplateInfo& t) { return foldText(t.name) == folded; });
    if (it == templates_.end())
        return TemplateResult::NotFound;
    if (persistent())
    {
        std::error_code ec;
        fs::remove(fileOf(*it), ec);
    }
    templates_.erase(it);
    return save() ? TemplateResult::Ok : TemplateResult::IoError;
}

TemplateResult TemplateStore::importFile(const fs::path& source, const std::string& name, std::string created,
                                         std::string* nameOut)
{
    std::error_code ec;
    if (!fs::is_regular_file(source, ec))
        return TemplateResult::NotFound;
    std::ifstream in(source, std::ios::binary);
    if (!in)
        return TemplateResult::IoError;
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const auto names = pluginNamesInRfxChain(text);
    if (names.empty())
        return TemplateResult::NotAChain;
    auto chosen = trimmed(name);
    if (chosen.empty())
    {
        const auto u8 = source.stem().u8string();
        chosen = std::string(u8.begin(), u8.end());
    }
    if (nameOut != nullptr)
        *nameOut = chosen;
    if (const auto check = checkName(chosen); check != TemplateResult::Ok)
        return check;
    TemplateInfo info;
    info.name = chosen;
    info.file = freeFileName(chosen);
    info.created = std::move(created);
    info.latencyMs = -1.0;
    for (const auto& n : names)
    {
        TemplatePlugin p;
        p.name = n;
        p.known = false;
        info.plugins.push_back(std::move(p));
    }
    if (persistent())
    {
        if (!ensureFolder())
            return TemplateResult::IoError;
        fs::copy_file(source, fileOf(info), fs::copy_options::overwrite_existing, ec);
        if (ec)
            return TemplateResult::IoError;
    }
    return add(std::move(info));
}

std::vector<std::string> missingTemplatePlugins(const TemplateInfo& info, const std::vector<PluginDescription>& catalog)
{
    std::vector<std::string> out;
    for (const auto& p : info.plugins)
    {
        if (!p.known)
            continue;
        const bool present = std::any_of(catalog.begin(), catalog.end(),
                                         [&](const PluginDescription& d) { return keyOf(d.ref) == p.key; });
        if (!present)
            out.push_back(p.name.empty() ? p.key.uid : p.name);
    }
    return out;
}

TransferSource templateSource(const TemplateInfo& info)
{
    TransferSource source;
    source.pluginCount = static_cast<int>(info.plugins.size());
    source.latencyMs = info.latencyMs;
    return source;
}

std::vector<std::string> pluginNamesInRfxChain(std::string_view text)
{
    std::vector<std::string> out;
    std::size_t pos = 0;
    while (pos < text.size())
    {
        auto end = text.find('\n', pos);
        if (end == std::string_view::npos)
            end = text.size();
        auto line = text.substr(pos, end - pos);
        pos = end + 1;
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t'))
            line.remove_prefix(1);
        const bool plugin = line.rfind("<VST", 0) == 0 || line.rfind("<AU", 0) == 0 || line.rfind("<CLAP", 0) == 0 ||
                            line.rfind("<JS", 0) == 0;
        if (!plugin)
            continue;
        const auto open = line.find('"');
        const auto close = open == std::string_view::npos ? std::string_view::npos : line.find('"', open + 1);
        if (open != std::string_view::npos && close != std::string_view::npos)
            out.emplace_back(line.substr(open + 1, close - open - 1));
        else
            out.emplace_back(
                line.substr(1, line.find(' ') == std::string_view::npos ? line.size() : line.find(' ') - 1));
    }
    return out;
}

namespace
{
std::string timeText(const char* format)
{
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char buffer[32] = {};
    std::strftime(buffer, sizeof buffer, format, &local);
    return buffer;
}
} // namespace

std::string currentDateTimeText()
{
    return timeText("%Y-%m-%d %H:%M");
}

std::string currentDateText()
{
    return timeText("%Y-%m-%d");
}
} // namespace backlinedsp::ui
