#pragma once

// WS-198 (c2): los cuatro avisos de «cuando la interfaz se cierra sola» (V1–V4 de la maqueta aprobada
// WS-223 v1, tema 3). Lógica pura y sin JUCE: la interfaz lee `engine.role`,
// `engine.uiLoss` y `welcome.engineVersion` del espejo de estado, y esta función decide qué avisos persistentes toca
// enseñar, con su texto exacto. Los textos viven AQUÍ, en un único sitio (irán a traducción en WS-221).
//
//  V1  La interfaz se cerró de forma inesperada a las HH:MM. El audio no se cortó.      (una vez por `uiLoss.id`)
//  V2  BacklineDSP ya estaba sonando sin ventana desde las HH:MM. Esta ventana se ha conectado a él.   (sólo al
//  adoptar) V3  La interfaz se cerró N veces seguidas; el audio siguió sonando. Si vuelve a pasar, guarda el informe de
//      diagnóstico.  + «Guardar informe»                                                 (relanzamiento agotado)
//  V4  El motor en marcha es la X y esta aplicación la Y.  + «Reiniciar el motor»         (sólo con versiones
//  distintas)
//
// Ninguno se va solo: se cierran con «✕». V1/V3 comparten clave (V3 sustituye a V1 cuando el motor se rindió).
// @thread main

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp::ui
{
/// `engine.uiLoss` del estado del motor (null = nunca perdió su interfaz). `wallTimeMs` = hora de reloj de la pérdida
/// (milisegundos desde 1970).
struct UiLossInfo
{
    std::uint64_t id = 0;
    std::int64_t wallTimeMs = 0;
    std::string cause; ///< "crash" | "killed" | "unknown"
    int relaunches = 0;
    bool gaveUp = false;
    friend bool operator==(const UiLossInfo&, const UiLossInfo&) = default;
};

/// Lo que la interfaz sabe del ciclo de vida del motor al que está conectada.
struct EngineLifecycle
{
    std::string role; ///< `engine.role`: "engine" | "headless" | "" (motor anterior a WS-198)
    std::optional<UiLossInfo> uiLoss;
    friend bool operator==(const EngineLifecycle&, const EngineLifecycle&) = default;
};

enum class EngineNoticeKind : std::uint8_t
{
    UiLost,          ///< V1
    AdoptedLive,     ///< V2
    UiLostGaveUp,    ///< V3
    VersionMismatch, ///< V4
    DataMigration,   ///< WS-230 (d): los datos de Workstage se movieron (o no) a BacklineDSP
    SessionImport,   ///< WS-230 (d): la sesión abierta es de Workstage (`.wstage`) y se guardará como `.backline`
    SoloCleared,     ///< WS-252 (c): el motor quitó los solos porque la salida de escucha cambió o ya no está
    Session          ///< WS-249 (b): fallos de sesión, sesión recuperada, archivo que no se pudo abrir, tecla perdida
};

struct EngineNoticePlan
{
    EngineNoticeKind kind = EngineNoticeKind::UiLost;
    std::string key;     ///< clave del aviso persistente ("ui.loss", "ui.adopted", "engine.version")
    bool warning = true; ///< false = informativo (V2)
    std::string text;
    std::string action;        ///< vacío = sin botón
    bool actionEnabled = true; ///< false = el botón sale atenuado (su motivo va en el texto)
};

/// Lo que la interfaz recuerda (en memoria, por ventana) para no repetir un aviso.
struct EngineNoticeMemory
{
    std::optional<std::uint64_t> lossShown; ///< último `uiLoss.id` enseñado (V1 o V3)
    bool adoptionHandled = false;           ///< V2 se evalúa una sola vez por conexión adoptada
    std::string versionsShown;              ///< «motor|aplicación» del último V4 enseñado
    std::string
        importShown; ///< WS-230 (d): «<sesión>|<origen>» de la última importación ya avisada (una vez por sesión)
    std::vector<std::string> dataShown; ///< WS-230 (d): códigos `data.*` ya enseñados en esta ventana
};

struct EngineNoticeInputs
{
    bool connected = false; ///< hay estado del motor (sin él no se sabe nada)
    EngineLifecycle lifecycle;
    std::string engineVersion; ///< `welcome.engineVersion`
    std::string appVersion;    ///< versión de esta aplicación
    bool adopted = false;      ///< esta ventana se conectó a un motor que ya estaba en marcha (no lo lanzó ella)
    bool restartable = true; ///< el motor es de la aplicación: sólo entonces se ofrece reiniciarlo (`decideOwnership`)
    bool showMode = false;   ///< modo SHOW activo: reiniciar el motor queda atenuado
    std::function<std::string(std::int64_t)> clockText; ///< «19:53» a partir de `wallTimeMs` (hora local)
};

/// Textos exactos (una sola fuente de verdad).
[[nodiscard]] std::string textUiLost(const std::string& clock);
[[nodiscard]] std::string textAdoptedLive(const std::string& clock);
[[nodiscard]] std::string textAdoptedHeadless();
[[nodiscard]] std::string textUiLostGaveUp(int times);
[[nodiscard]] std::string textVersionMismatch(const std::string& engineVersion, const std::string& appVersion);
[[nodiscard]] std::string textRestartConfirm();
/// V4 ya pulsado «Reiniciar el motor»: pide confirmación («Reiniciar el motor corta el audio unos segundos.»).
/// Mientras dura el reinicio («Reiniciando el motor…», sin botón) y si el motor no vuelve a tiempo.
[[nodiscard]] std::string textRestarting();
/// V4 con un motor que esta aplicación no lanzó ni es suyo (`--headless`): no se reinicia desde aquí.
[[nodiscard]] std::string textVersionMismatchForeign(const std::string& engineVersion, const std::string& appVersion);
/// V4 con SHOW activo: «Sal de SHOW para reiniciar el motor.» (el botón sale atenuado).
[[nodiscard]] std::string textLeaveShow();
[[nodiscard]] std::string textOtherWindow();    ///< otra ventana usa el motor: no se reinicia
[[nodiscard]] std::string textUnsavedChanges(); ///< cambios sin guardar que no se pueden guardar: no se reinicia
[[nodiscard]] std::string textRestartFailed();
inline constexpr const char* kActionSaveReport = "Guardar informe";
inline constexpr const char* kActionRestartEngine = "Reiniciar el motor";
inline constexpr const char* kActionConfirmRestart = "Confirmar reinicio";

// ---- WS-230 (d): los dos avisos que nombran a Workstage a propósito (maquetas 2 y 2 bis de la revisión v2) ----------
/// «Esta sesión es de Workstage. Al guardar se creará «<nombre>.backline». El archivo .wstage original no se modifica.»
/// `sessionPath` es `session.path` (ya con la extensión nueva); sólo se usa su nombre de archivo.
[[nodiscard]] std::string textSessionImported(const std::string& sessionPath);
inline constexpr const char* kKeyDataMigration = "data.migration";
inline constexpr const char* kKeySessionImport = "session.imported";
/// Aviso de la migración de datos a partir del `notice` `data.*` del motor (el texto de la migración vive en el motor,
/// que es quien sabe qué archivos se movieron). Cada código sale UNA vez por ventana aunque llegue por dos vías o el
/// motor lo repita al reconectar. Otro código (o sin texto): nullopt. WS-334 (4c): `args` del aviso compone el texto
/// en el idioma de la interfaz (vacío o ilegible: el del motor); la identidad sigue siendo el código.
[[nodiscard]] std::optional<EngineNoticePlan> planDataNotice(const std::string& code, const std::string& message,
                                                             bool warning, EngineNoticeMemory& memory,
                                                             std::string_view args = {});
/// Aviso de importación de una sesión antigua. Una vez por sesión abierta (`sessionId`); al guardar (importedFrom
/// vacío) la memoria se limpia y `clear` pide quitar el aviso. Devuelve el plan a enseñar, si toca.
struct SessionImportDecision
{
    std::optional<EngineNoticePlan> show;
    bool clear = false;
};
[[nodiscard]] SessionImportDecision planSessionImportNotice(const std::string& sessionId,
                                                            const std::string& importedFrom,
                                                            const std::string& sessionPath, EngineNoticeMemory& memory);

/// Dos versiones son «la misma» si sólo se diferencian en los metadatos de compilación tras «+» («0.10.0-beta.20» y
/// «0.10.0-beta.20+local»).
[[nodiscard]] bool sameVersion(const std::string& a, const std::string& b);

/// El aviso V4 tal como toca ahora (según versiones, propiedad del motor y SHOW), o nullopt si las versiones coinciden
/// o alguna no se conoce. La shell lo vuelve a pedir en cada vuelta mientras V4 está a la vista para que SHOW lo
/// atenúe.
[[nodiscard]] std::optional<EngineNoticePlan> planVersionNotice(const EngineNoticeInputs& in);

/// Qué avisos toca enseñar ahora y los anota en `memory` (cada uno sale una sola vez). Sin conexión: ninguno.
/// V1/V3: una vez por `uiLoss.id`, también si la aplicación se abre horas después de la caída (la memoria es de la
/// ventana, no del motor). V3 en vez de V1 si `gaveUp`. V2: sólo si esta ventana adoptó el motor, nunca junto a V1 o V3
/// (dicen lo mismo), y sólo con `uiLoss` (hora conocida) o con un motor `headless` (otro texto). V4: sólo con las dos
/// versiones conocidas y distintas.
[[nodiscard]] std::vector<EngineNoticePlan> planEngineNotices(const EngineNoticeInputs& in, EngineNoticeMemory& memory);
} // namespace backlinedsp::ui
