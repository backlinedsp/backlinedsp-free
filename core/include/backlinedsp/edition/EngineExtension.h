#pragma once

// Enchufe del motor (ADR-0015 I2 e I4 y enmienda 2026-11-26, WS-260): lo que el motor presta a cada módulo y las
// interfaces que un módulo puede implementar además de EngineModule (ProtocolExtension en e3; EngineObserver y
// RecallShaper en e4). La app los aporta en EngineOptions::modules (la Pro; la Free, ninguno) y el motor descubre sus
// interfaces con dynamic_cast sobre los módulos que arrancaron. Nada de esto corre en el hilo de audio.

#include "backlinedsp/Ids.h"               // SnapshotId (e4)
#include "backlinedsp/protocol/Messages.h" // JsonText, NoticeLevel
#include "backlinedsp/protocol/Protocol.h" // ClientKind
#include "backlinedsp/session/SessionModel.h"
#include "backlinedsp/snapshots/Snapshot.h" // RecallShaper (e4)

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace backlinedsp
{
/// Tope de `modules.<id>` (texto JSON compacto). @thread any @owner valor @blocking rt
inline constexpr std::size_t kMaxModuleStateBytes = 64 * 1024;
/// Un enganche que tarda más se anota en el registro del informe (`module.slow`). @thread any @owner valor @blocking rt
inline constexpr double kModuleHookSlowMs = 5.0;

/// Aviso de un módulo. @thread main @owner valor @blocking no
struct ModuleNotice
{
    NoticeLevel level = NoticeLevel::Info;
    std::string code;    ///< empieza por "<id>.": "<id>.trialEnding" (ejemplo; ningún módulo real existe aún)
    std::string message; ///< en español (idioma de referencia, ADR-0019 §9)
    /// Objeto JSON opcional (ADR-0019 §9, WS-334): pasa tal cual a `Notice::args`. Un objeto JSON plano; el motor no lo
    /// valida. La clave de un aviso de módulo vivirá en el catálogo del propio módulo (`pro.engine.…`, M4); hasta
    /// entonces el cliente no la encuentra y muestra `message`.
    JsonText args;
};

/// Lo que el motor presta a UN módulo (atado a su id). Vive desde antes de start() hasta después de destruir el
/// módulo. Un aviso emitido dentro de start() (aún no hay servidor) sólo llega al registro del informe de diagnóstico,
/// como los de la migración antes de tener clientes: lo que la interfaz deba ver al conectar, el módulo lo publica en
/// su estado (`publishState`). @owner EngineImpl @blocking no
class EngineModuleHost
{
public:
    virtual ~EngineModuleHost() = default;

    /// @thread any
    [[nodiscard]] virtual std::string_view moduleId() const noexcept = 0;

    /// Sesión actual; préstamo válido sólo durante la llamada en curso. @thread main
    [[nodiscard]] virtual const SessionModel& session() const = 0;

    /// Publica `modules.<id>` (texto JSON; vacío = quitar la clave); sale en el siguiente delta. false = rechazado (no
    /// es JSON, pasa de kMaxModuleStateBytes o el módulo ya paró). @thread main
    virtual bool publishState(JsonText json) = 0;

    /// Aviso a todos los clientes y al registro del informe. false = rechazado (código vacío o sin el prefijo
    /// "<id>.", mensaje vacío, o el módulo ya paró). @thread main
    virtual bool notice(ModuleNotice notice) = 0;

    /// @thread main
    [[nodiscard]] virtual bool showMode() const = 0;

    /// Carpeta de datos del motor (la de BACKLINEDSP_DATA_DIR en los tests), fijada al arrancar. @thread any
    [[nodiscard]] virtual std::filesystem::path userDataDirectory() const = 0;

    /// Reloj del motor en ms (el de `pong.clockMs`). @thread any
    [[nodiscard]] virtual std::uint64_t engineClockMs() const = 0;

    /// Encola `task` para main (un pump() posterior) y despierta a main. Desde cualquier hilo salvo el de audio; sólo
    /// un candado breve. Tras stop() del módulo se descarta. @thread any (nunca audio)
    virtual void postToMain(std::function<void()> task) = 0;
};

// --- WS-260 (e3): órdenes `<id>.<orden>` de los módulos (ADR-0015 I2 y enmienda 2026-11-26) ---

/// Quién manda una orden de módulo. @thread main @owner valor @blocking no
struct ExtensionCaller
{
    std::uint32_t clientId = 0;
    ClientKind kind = ClientKind::DesktopUi;
    bool localUi = false; ///< la interfaz local con el token de engine.json
};

/// Respuesta de ProtocolExtension::handle. @thread main @owner valor @blocking no
struct ExtensionResult
{
    bool ok = true;
    /// Si !ok: un código de core ("protocol.badMessage", "notFound.snapshot"…), uno propio con el prefijo del módulo
    /// ("<id>.busy") o "license.required". Vacío = "internal".
    std::string errorCode;
    std::string message;   ///< en español (idioma de referencia, ADR-0019 §9)
    JsonText errorDetails; ///< objeto JSON opcional: argumentos documentados del código (ADR-0019 §9)
    JsonText data;         ///< objeto JSON de `result.data`; vacío = sin `data`
};

/// Órdenes `<id>.<orden>` de un módulo; el prefijo es siempre id() + ".". El motor la descubre con dynamic_cast sobre
/// los módulos que arrancaron; un módulo que no la implementa no atiende órdenes (su prefijo es un tipo desconocido).
/// @thread main @owner el módulo
class ProtocolExtension
{
public:
    virtual ~ProtocolExtension() = default;

    /// ¿Se atiende con el modo SHOW activo? Si no, el motor responde `show.locked` sin llamar a handle(). La decide
    /// cada módulo (ShowMode.h no conoce las órdenes de módulo). Una excepción responde `internal` (T9; WS-260 e4: sin
    /// `noexcept`, que la convertiría en std::terminate). @thread main @blocking no
    [[nodiscard]] virtual bool allowedInShow(std::string_view type) const = 0;

    /// Atiende `type` (completo) con su `data` (objeto JSON) en menos de 1 ms; lo largo va a un hilo del módulo, que
    /// publica el resultado en su estado. Lo que publique o avise dentro sale en el delta de esta orden, antes del
    /// `result`. Una excepción responde `internal`. Una orden de módulo no marca la sesión como modificada.
    /// @thread main @blocking no
    virtual ExtensionResult handle(std::string_view type, std::string_view jsonData, const ExtensionCaller& caller) = 0;
};
// --- fin WS-260 (e3) ---

// --- WS-260 (e4): observadores y ajuste del recall (ADR-0015 I4 y enmienda 2026-11-26) ---

/// Lo que pasa en el motor, con la forma JSON de docs/protocol.md. Todo en main, después de aplicar el cambio y antes
/// de publicarlo; lo que el módulo publique dentro sale en ese delta o en uno propio. Una excepción queda en el
/// registro del informe (`module.failed`) y el motor sigue. El motor la descubre con dynamic_cast sobre los módulos que
/// arrancaron. @thread main @owner el módulo @blocking no
class EngineObserver
{
public:
    virtual ~EngineObserver() = default;
    /// La sesión se sustituyó: la inicial (una vez, tras start() de todos los módulos) y cada `session.load` correcto,
    /// `session.new` o `session.revert`. Nunca por una carga que falla.
    virtual void onSessionLoaded()
    {
    }
    /// Guardado explícito correcto (`session.save`, también al cerrar con `save`); el autoguardado no.
    virtual void onSessionSaved(const std::filesystem::path& file)
    {
        (void)file;
    }
    /// Recall correcto, venga de un cliente, de MIDI, de OSC o del paso de cue; `host.session().activeSnapshot == id`.
    virtual void onSnapshotRecalled(SnapshotId id)
    {
        (void)id;
    }
    /// El modo SHOW cambió (sólo si cambia).
    virtual void onShowMode(bool on)
    {
        (void)on;
    }
    /// Un corte nuevo del historial, como una entrada de `audio.xrunLog` (`type: "cut"`, con `topProcesses` si el
    /// monitor de procesos está activo). Sólo con audio real.
    virtual void onCut(std::string_view entryJson)
    {
        (void)entryJson;
    }
};

/// Ajusta un recall antes de aplicarlo (alcance, «safe»). Varios módulos ajustan en orden de registro, cada uno sobre
/// lo que dejó el anterior. @thread main @owner el módulo @blocking no
class RecallShaper
{
public:
    virtual ~RecallShaper() = default;
    /// `recall` es una copia del snapshot que se va a recallar: sólo se pueden QUITAR entradas (canales, envíos,
    /// plugins o parámetros), nunca añadir ni cambiar valores (tampoco el orden ni el resto de campos); si no, el motor
    /// recalla el original y lo anota (`module.recallShapeRejected`). Una excepción también da el recall completo
    /// (`module.failed`). El snapshot guardado no cambia. Limitación: el reenvío del recall a un plugin que se reinicia
    /// después usa el snapshot completo.
    virtual void shape(const SessionModel& session, Snapshot& recall) = 0;
};
// --- fin WS-260 (e4) ---
} // namespace backlinedsp
