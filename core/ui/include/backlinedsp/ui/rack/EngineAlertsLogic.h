#pragma once

// WS-253 (b), CA-b4: qué hace la interfaz con cada código de aviso del motor (`notice`). Es la tabla única (la
// documenta WS-253 b): `planEngineAlert` decide si el aviso entra en la lista,
// con qué clave, si pone el indicador en rojo (`affectsSound`: «mientras siga vigente»), de qué sesión es y qué avisos
// anteriores apaga. Los códigos con tratamiento propio (`session.*` con carga, `data.migrat*`, `solo.cleared`,
// `session.openFailed`, `session.recoveryKept`) no pasan por aquí: los trata `AppShell::showOutcome`. Lógica pura, sin
// JUCE.
// @thread main

#include "backlinedsp/ui/rack/RackState.h"

#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp::ui
{
struct EngineAlertPlan
{
    bool show = false; ///< false = fuera (no se enseña en ningún sitio)
    std::string key;   ///< clave de la entrada de la lista (el mismo suceso no se duplica)
    std::string text;  ///< texto en español para la fila
    bool warning = true;
    bool affectsSound = false;         ///< rojo mientras siga vigente
    bool sessionScoped = true;         ///< se va al abrir otra sesión (apaga el rojo de lo que era de la sesión)
    std::vector<std::string> resolves; ///< claves de avisos que este deja de mantener vigentes (apagan su rojo)
    /// WS-257 (b): plugin («pl3») o canal («ch2») cuyo fallo sigue la fila para apagarla al quitarlo o recuperarse;
    /// vacío = la fila no se apaga sola (código sin seguimiento o aviso sin sujeto).
    std::string trackedSubject;
};

/// Códigos que `ProtocolRackSource` reenvía a la interfaz además de los de carga y de la migración de datos: todos los
/// que `planEngineAlert` enseña o que apagan a otro (`audio.deviceRestored`).
[[nodiscard]] bool isForwardedEngineCode(const std::string& code) noexcept;

/// `level`: "info" | "warning" | "error". `message`: el texto del motor (en español, de respaldo). WS-334 (1b): `args`
/// = los argumentos del aviso (JSON, vacío si el motor no los manda): con ellos el texto se compone en el idioma de la
/// interfaz (`composeEngineText`); sin ellos, o si falta algo, es `message`. Con `message` vacío y sin composición se
/// usa la reserva `app.notice.engine.<código>`. La identidad (clave, deduplicación) sigue usando `message`. Un código
/// desconocido o que se deja fuera da `show == false` y sin `resolves`. WS-257 (b): `subject` = «pl3» o «ch2» (el
/// `nodeId` o el `channelId` del aviso; vacío = un motor anterior no lo manda) y `reason` = el motivo del aviso (en
/// `plugin.exception`, la operación): entran en la clave de las filas por instancia.
[[nodiscard]] EngineAlertPlan planEngineAlert(const std::string& code, const std::string& level,
                                              const std::string& message, const std::string& subject = {},
                                              const std::string& reason = {}, std::string_view args = {});

/// Clave de la entrada de un código. Por instancia con sujeto: `engine.notice.<código>|<sujeto>` (más `|<motivo>` si lo
/// trae: una fila por plugin y operación), de modo que el mismo plugin que falla dos veces con textos distintos es UNA
/// fila y dos plugins con el mismo nombre son DOS. Por instancia sin sujeto (motor anterior): incluye el texto. Los
/// códigos fijos ignoran el sujeto.
[[nodiscard]] std::string engineAlertKey(const std::string& code, const std::string& message,
                                         const std::string& subject = {}, const std::string& reason = {});

/// WS-264 (c2): identificador del plugin («pl3») que nombra un aviso `plugin.loadFailed` de un motor ANTERIOR a WS-257
/// («No se pudo cargar pl3: …»). Respaldo para los avisos sin `nodeId`: vacío si el texto no lo lleva (los textos de
/// hoy ya no llevan `plN`), y entonces esa fila no se apaga sola.
[[nodiscard]] std::string pluginIdOfLoadFailedText(const std::string& text);

/// WS-257 (b): el código tiene seguimiento: su fila roja se apaga cuando, ya visto el fallo, el plugin o el canal se
/// quita o se sustituye (y, según el código, cuando se recupera).
[[nodiscard]] bool isSubjectTrackedCode(const std::string& code) noexcept;

/// WS-257 (b), tabla de §2.4.3: lo que el estado dice del sujeto de un aviso (`subject` = «pl3» o «ch2»).
struct SubjectStatus
{
    bool present = false;   ///< el plugin o el canal sigue en el estado (el plugin, en cualquier canal)
    bool failing = false;   ///< el fallo está a la vista: lo que hace que la fila se dé por «vista»
    bool recovered = false; ///< ya no falla (sólo los códigos que se apagan al recuperarse: carga y catálogo)
    std::string identity;   ///< plugin: `formato|uid` (otro valor = lo sustituyeron); canal: vacío
};
[[nodiscard]] SubjectStatus subjectStatus(const std::string& code, const RackState& state, const std::string& subject);

/// WS-257 (b): una fila con seguimiento. `seen` y `identity` los lleva quien la guarda (se reinician cada vez que la
/// fila pasa a vigente). Devuelve true si la fila debe apagarse ahora.
struct SubjectWatch
{
    bool seen = false;
    std::string identity;
};
[[nodiscard]] bool advanceSubjectWatch(SubjectWatch& watch, const std::string& code, const RackState& state,
                                       const std::string& subject);

/// Claves fijas que otros puntos de la interfaz apagan por estado (el audio vuelve a estar en marcha).
inline constexpr const char* kKeyDeviceLost = "engine.notice.audio.deviceLost";
inline constexpr const char* kKeyDeviceFailed = "engine.notice.audio.deviceFailed";
inline constexpr const char* kKeyDeviceMissing = "engine.notice.audio.deviceMissing";
} // namespace backlinedsp::ui
