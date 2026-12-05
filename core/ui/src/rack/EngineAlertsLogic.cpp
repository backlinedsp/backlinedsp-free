#include "backlinedsp/ui/rack/EngineAlertsLogic.h"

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
    std::string_view fallback; ///< texto si el motor no mandó ninguno
};

// Los avisos que se enseñan. Ver WS-253 b (destino, vigencia y motivo de cada
// uno).
constexpr std::array<Row, 20> kRows{{
    // --- rojo mientras sigan vigentes (afectan al sonido) ---
    {"audio.deviceLost", true, false, Scope::Fixed, "Se perdió el dispositivo de audio. El motor lo reintenta."},
    {"audio.deviceFailed", true, false, Scope::Fixed, "No se pudo abrir el dispositivo de audio."},
    {"audio.deviceMissing", true, false, Scope::Fixed,
     "El dispositivo de audio de la sesión no existe en esta máquina: se usa otro."},
    {"audio.channelRejected", true, true, Scope::Instance, "Un canal no suena: no se pudo montar en el motor."},
    {"plugin.loadFailed", true, true, Scope::Instance, "Un plugin no se pudo cargar. Suena en seco."},
    {"plugin.notInCatalog", true, true, Scope::Instance, "Un plugin no está en el catálogo. Suena en seco."},
    {"session.pluginMissing", true, true, Scope::Instance, "Falta un plugin de la sesión. Suena en seco."},
    {"plugin.stateRejected", true, true, Scope::Instance,
     "Un plugin rechazó su estado guardado: arranca con sus valores por defecto."},
    {"plugin.nonFinite", true, true, Scope::Instance,
     "Un plugin entrega muestras NaN o infinitas: el motor las silencia."},
    {"license.overLimit", true, true, Scope::Fixed,
     "La sesión pasa de los límites de la edición: lo que sobra no suena."},
    // --- ámbar (no afectan al sonido: sucesos que conviene saber) ---
    {"plugin.latencyDiffers", false, true, Scope::Fixed, "La latencia real de un plugin difiere de la del catálogo."},
    {"plugin.noState", false, true, Scope::Instance, "Un plugin no entregó su estado: se conserva el último conocido."},
    {"channel.listenExpired", false, true, Scope::Instance,
     "«Escuchar entrada» se soltó: la interfaz dejó de confirmarlo."},
    {"plugin.listenExpired", false, true, Scope::Instance,
     "«Escuchar sin plugin» se soltó: la interfaz dejó de confirmarlo."},
    {"network.lanFailed", false, false, Scope::Fixed, "No se pudo abrir la red local."},
    {"listen.unavailable", false, false, Scope::Fixed, "La escucha no está disponible."},
    {"session.originalCopyFailed", false, true, Scope::Fixed,
     "No se pudo guardar una copia del archivo original; la sesión se guardó igualmente."},
    {"channel.chainOutGainRetired", false, true, Scope::Instance,
     "La ganancia de salida de la cadena ya no existe: ajusta el fader si hace falta."},
    // WS-264 (c2): el motor avisa de un error interno de un plugin (el texto nombra el plugin; el `reason`, la
    // operación: una fila por plugin y operación) o de una etapa del motor (habla del motor, no de la sesión: una sola
    // fila).
    {"plugin.exception", false, true, Scope::Instance, "Un plugin dio un error interno: el motor sigue."},
    {"engine.internalError", false, false, Scope::Fixed, "El motor tuvo un error interno y sigue funcionando."},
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
                                const std::string& subject, const std::string& reason)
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
    plan.text = message.empty() ? std::string(row->fallback) : message;
    plan.warning = level != "info";
    plan.affectsSound = row->affectsSound;
    plan.sessionScoped = row->sessionScoped;
    return plan;
}
} // namespace backlinedsp::ui
