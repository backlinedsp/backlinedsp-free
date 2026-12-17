#include "backlinedsp/ui/rack/EngineAlertsLogic.h"

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/EngineText.h"

#include <algorithm>
#include <array>
#include <string_view>

namespace backlinedsp::ui
{
namespace
{
enum class Scope : unsigned char
{
    Fixed,   ///< una sola entrada por código (el aviso nuevo sustituye al anterior)
    Instance ///< una por instancia (plugin, canal): el texto nombra cuál
};

struct Row
{
    std::string_view code;
    bool affectsSound;
    bool sessionScoped;
    Scope scope;
};

// Los avisos que se enseñan. Ver WS-253 b (destino, vigencia y motivo de cada
// uno).
constexpr std::array<Row, 20> kRows{{
    // --- rojo mientras sigan vigentes (afectan al sonido) ---
    {"audio.deviceLost", true, false, Scope::Fixed},
    {"audio.deviceFailed", true, false, Scope::Fixed},
    {"audio.deviceMissing", true, false, Scope::Fixed},
    {"audio.channelRejected", true, true, Scope::Instance},
    {"plugin.loadFailed", true, true, Scope::Instance},
    {"plugin.notInCatalog", true, true, Scope::Instance},
    {"session.pluginMissing", true, true, Scope::Instance},
    {"plugin.stateRejected", true, true, Scope::Instance},
    {"plugin.nonFinite", true, true, Scope::Instance},
    {"license.overLimit", true, true, Scope::Fixed},
    // --- ámbar (no afectan al sonido: sucesos que conviene saber) ---
    {"plugin.latencyDiffers", false, true, Scope::Fixed},
    {"plugin.noState", false, true, Scope::Instance},
    {"channel.listenExpired", false, true, Scope::Instance},
    {"plugin.listenExpired", false, true, Scope::Instance},
    {"network.lanFailed", false, false, Scope::Fixed},
    {"listen.unavailable", false, false, Scope::Fixed},
    {"session.originalCopyFailed", false, true, Scope::Fixed},
    {"channel.chainOutGainRetired", false, true, Scope::Instance},
    // WS-264 (c2): el motor avisa de un error interno de un plugin (el texto nombra el plugin; el `reason`, la
    // operación: una fila por plugin y operación) o de una etapa del motor (habla del motor, no de la sesión: una sola
    // fila).
    {"plugin.exception", false, true, Scope::Instance},
    {"engine.internalError", false, false, Scope::Fixed},
}};

const Row* find(const std::string& code)
{
    for (const auto& row : kRows)
        if (row.code == code)
            return &row;
    return nullptr;
}
} // namespace

bool isForwardedEngineCode(const std::string& code) noexcept
{
    // `session.recoveryKept` (no se pudo apartar un autoguardado) no lleva `loadId` y la fuente nunca lo reenviaba:
    // `AppShell::showOutcome` ya lo trata aparte (lista, ámbar), sólo faltaba que llegara.
    return code == "audio.deviceRestored" || code == "session.recoveryKept" || find(code) != nullptr;
}

std::string engineAlertKey(const std::string& code, const std::string& message, const std::string& subject,
                           const std::string& reason)
{
    const auto* row = find(code);
    std::string key = "engine.notice." + code;
    if (row == nullptr || row->scope != Scope::Instance)
        return key;
    if (!subject.empty()) // WS-257 (b): una fila por plugin o canal (y operación), diga lo que diga el texto
    {
        key += "|" + subject;
        if (!reason.empty())
            key += "|" + reason;
    }
    else if (!message.empty()) // motor anterior: el texto nombra cuál
        key += "|" + message;
    return key;
}

std::string pluginIdOfLoadFailedText(const std::string& text)
{
    constexpr std::string_view prefix = "No se pudo cargar ";
    if (text.compare(0, prefix.size(), prefix) != 0)
        return {};
    std::size_t pos = prefix.size();
    // `pl` + una o más cifras, y a continuación algo que no sea alfanumérico (fin, «:», «,», espacio, «(»).
    if (pos + 2 >= text.size() || text[pos] != 'p' || text[pos + 1] != 'l')
        return {};
    std::size_t end = pos + 2;
    while (end < text.size() && text[end] >= '0' && text[end] <= '9')
        ++end;
    if (end == pos + 2)
        return {};
    if (end < text.size())
    {
        const auto c = static_cast<unsigned char>(text[end]);
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_')
            return {};
    }
    return text.substr(pos, end - pos);
}

bool isSubjectTrackedCode(const std::string& code) noexcept
{
    return code == "plugin.loadFailed" || code == "plugin.notInCatalog" || code == "session.pluginMissing" ||
           code == "plugin.stateRejected" || code == "plugin.nonFinite" || code == "audio.channelRejected";
}

namespace
{
const SlotView* findSlot(const RackState& state, const std::string& subject)
{
    for (const auto& channel : state.channels)
        for (const auto& slot : channel.slots)
            if (toString(slot.id) == subject)
                return &slot;
    return nullptr;
}
} // namespace

SubjectStatus subjectStatus(const std::string& code, const RackState& state, const std::string& subject)
{
    SubjectStatus status;
    if (code == "audio.channelRejected") // un canal rechazado no se publica: sólo se sabe si sigue ahí
    {
        for (const auto& channel : state.channels)
            if (toString(channel.id) == subject)
            {
                status.present = true;
                status.failing = true;
                break;
            }
        return status;
    }
    const auto* slot = findSlot(state, subject);
    if (slot == nullptr)
        return status;
    status.present = true;
    status.identity = slot->format + "|" + slot->uid;
    if (code == "plugin.loadFailed")
    {
        status.failing = slot->instance == SlotInstance::LoadFailed ||
                         slot->instance == SlotInstance::LayoutUnsupported ||
                         slot->instance == SlotInstance::FormatUnavailable;
        status.recovered = slot->instance == SlotInstance::Ready;
    }
    else if (code == "plugin.notInCatalog" || code == "session.pluginMissing")
    {
        status.failing = slot->instance == SlotInstance::NotInCatalog || slot->missing;
        status.recovered = slot->instance == SlotInstance::Ready && !slot->missing;
    }
    else // plugin.stateRejected, plugin.nonFinite: no se publica un estado de fallo; sólo se apagan al quitarlos
        status.failing = true;
    return status;
}

bool advanceSubjectWatch(SubjectWatch& watch, const std::string& code, const RackState& state,
                         const std::string& subject)
{
    const auto status = subjectStatus(code, state, subject);
    if (!watch.seen)
    {
        // Sólo se apaga tras haberlo visto fallido: el aviso puede llegar antes que el estado que lo cuenta.
        if (status.failing)
        {
            watch.seen = true;
            watch.identity = status.identity;
        }
        return false;
    }
    // Visto: quitado, sustituido por otro plugin (mismo id, otro formato o uid) o recuperado = resuelto. Cualquier otro
    // estado (`Loading`, `NotInCatalog` tras `LoadFailed`…) sigue su curso.
    const bool replaced = status.present && !status.identity.empty() && status.identity != watch.identity;
    if (!status.present || replaced || status.recovered)
    {
        watch = {};
        return true;
    }
    return false;
}

EngineAlertPlan planEngineAlert(const std::string& code, const std::string& level, const std::string& message,
                                const std::string& subject, const std::string& reason, std::string_view args)
{
    EngineAlertPlan plan;
    if (code == "audio.deviceRestored")
    {
        // No es una fila: apaga el rojo del dispositivo perdido o que no se abrió (quedan en la lista, ya no vigentes).
        plan.resolves = {kKeyDeviceLost, kKeyDeviceFailed, kKeyDeviceMissing};
        return plan;
    }
    const auto* row = find(code);
    if (row == nullptr)
        return plan;
    plan.show = true;
    plan.key = engineAlertKey(code, message, subject, reason);
    if (isSubjectTrackedCode(code))
        plan.trackedSubject = subject;
    // WS-334 (1b): el texto sale compuesto con el catálogo del motor si llegaron `args`; si no, `message`. Sólo si ni
    // uno ni otro dan texto se usa la reserva de la interfaz (`app.notice.engine.<código>`, el mismo español de antes).
    plan.text = composeEngineText(EngineTextKind::Notice, code, args, message);
    if (plan.text.empty())
        plan.text = i18n::tr("app.notice.engine." + code); // i18n-keys: app.notice.engine.*
    plan.warning = level != "info";
    plan.affectsSound = row->affectsSound;
    plan.sessionScoped = row->sessionScoped;
    return plan;
}
} // namespace backlinedsp::ui
