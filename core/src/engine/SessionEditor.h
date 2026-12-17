#pragma once

// Edición del modelo de sesión por comandos del protocolo (WS-017): valida, aplica límites de edición (WS-016) y
// devuelve el resultado tipado. Sin audio ni plugins: el "procesador nulo" acepta cualquier PluginRef y guarda los
// valores en el modelo; WS-011/012 sustituirán esta capa por el grafo y las instancias reales. Todo corre en main.
// No es API pública: vive en core/src.

#include "backlinedsp/audio/AudioDevice.h"
#include "backlinedsp/edition/EditionLimits.h"
#include "backlinedsp/edition/LimitChecks.h"
#include "backlinedsp/protocol/Commands.h"
#include "backlinedsp/protocol/Messages.h"
#include "backlinedsp/session/SessionModel.h"
#include "protocol/EngineTexts.h"

#include <optional>
#include <string_view>

namespace backlinedsp
{
/// Resultado de aplicar un comando al modelo. @thread main
struct EditOutcome
{
    std::optional<ErrorInfo> error; ///< sin valor = aplicado
    JsonText data;                  ///< `result.data` ({"nodeId": "pl3"}); vacío si no hay
    bool handled = true;            ///< false: el comando no edita el modelo (lo resuelve el motor)
    bool modifiesSession = true;    ///< WS-101: false = ok pero no ensucia la sesión (p. ej. exportar una cadena)

    [[nodiscard]] bool ok() const noexcept
    {
        return !error.has_value();
    }
};

/// Construye un ErrorInfo con `details` opcional {"used", "max"}. @thread any
ErrorInfo makeError(ErrorCode code, std::string message);
/// WS-334: el error con el texto y los `args` de una forma de EngineTexts.
ErrorInfo makeError(ErrorCode code, const engine_texts::EngineText& text);
/// El error de un límite de edición, con su `details` {"used", "max"} y los `args` del propio `LimitError` (R2 de 2a1:
/// no hay forma de pasar el texto sin sus `args`). @thread any
ErrorInfo makeLimitError(const LimitError& limit);

/// WS-252 (b): `routing.listenOverlap` si alguna salida de `out` (la de un canal o bus) es una salida de la escucha
/// designada de la sesión; nullopt = no hay solape (o no hay escucha). Pura. @thread any @owner devuelve una copia
/// @blocking no
std::optional<ErrorInfo> checkOutAgainstListen(const SessionModel& session, const std::vector<int>& out);

/// ¿Es la acción de control coherente con la sesión? (snapshot, plugin, parámetro o canal existentes, rangos). nullopt
/// = sí. Pura. @thread any @owner devuelve una copia @blocking no
std::optional<ErrorInfo> validateControlAction(const SessionModel& session, const ControlAction& action);

/// WS-188: ¿acepta el editor este `gainDb` de una orden (`channel.set`, `send.add`, `send.set`,
/// `channel.addBus.sendFrom`)? nullopt = sí (o la orden no lo trae). Si no es finito o pasa del máximo del fader y de
/// los envíos (+6 dB, graph_detail::kMaxGainDb), `protocol.badMessage` (el protocolo no tiene un código de rango) y la
/// orden no cambia nada. Por abajo no hay tope: -60 dB o menos es silencio (WS-186). Pura.
/// @thread any @owner devuelve una copia @blocking no
std::optional<ErrorInfo> validateGainDb(const std::optional<float>& gainDb);

/// WS-211 (ADR-0017): ¿acepta el editor esta ganancia de entrada (`channel.set {inputGainDb}`)? `field` es el nombre
/// del campo para el mensaje. nullopt = sí (o no viene). Fuera de [−24, +12] dB o no finita: `protocol.badMessage` con
/// el rango y el valor recibido, y la orden no cambia nada. Pura.
/// @thread any @owner devuelve una copia @blocking no
std::optional<ErrorInfo> validateStageGainDb(const std::optional<float>& gainDb, std::string_view field);

/// WS-195: la preferencia de audio de la sesión tras abrir `setup` (`audio.setDevice`). Con otro backend, otra entrada
/// u otra salida se vacían las claves desconocidas de `audio` y `audio.deviceHint`; con el mismo dispositivo y sólo
/// otra frecuencia o bloque, se conservan. @thread main @owner modifica `audio` @blocking no
void applyAudioDeviceSetup(AudioPreference& audio, const AudioDeviceSetup& setup);

class SessionEditor
{
public:
    SessionEditor(SessionModel& session, const EditionLimits& limits) : session_(session), limits_(limits)
    {
    }

    /// Aplica un comando que edita el modelo (param.set, plugin.*, channel.*, snapshot.*, routing.*, send.*,
    /// control.binding.*). Los demás devuelven `handled = false`. El modo SHOW lo aplica el motor antes de llamar aquí.
    /// @thread main
    EditOutcome apply(const Command& command);

private:
    SessionModel& session_;
    EditionLimits
        limits_; ///< por valor: un `EditionLimits{}` temporal pasado al constructor no deja una referencia colgante
};
} // namespace backlinedsp
