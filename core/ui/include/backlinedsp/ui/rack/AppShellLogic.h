#pragma once

// Lógica pura (sin JUCE) de la ventana principal de la app (WS-039 b): qué muestra la shell según el enlace con el
// motor, y cómo se traduce el resultado de un comando en un aviso no modal. Probada sin ventanas.

#include "backlinedsp/ui/rack/RackState.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
/// Fase de la app respecto al motor.
enum class ShellPhase
{
    Starting,     ///< conectando por primera vez (el motor hijo está arrancando)
    Running,      ///< hay enlace y estado
    Reconnecting, ///< el enlace cayó pero hay estado que mostrar ("el audio sigue")
    Lost,         ///< lleva demasiado sin motor (kEngineStartTimeoutMs)
    Failed        ///< el motor hijo no arrancó o se cerró: hay un motivo que mostrar
};

/// Lo que la shell sabe del motor en cada tick. Lo rellena quien la monta (AppRoot) o la prueba.
struct ShellInputs
{
    ConnectionStatus connection = ConnectionStatus::Connected;
    bool hasState = true;    ///< ya se recibió algún estado (el Rack tiene algo que pintar)
    std::string launchError; ///< motivo si el motor hijo no arrancó o murió; vacío si no hay
};

enum class NoticeKind
{
    Info,
    Warning,
    Error
};

/// Qué se ve. Nunca modal: el panel y la franja son componentes de la propia ventana.
struct ShellView
{
    ShellPhase phase = ShellPhase::Running;
    bool showRack = true;    ///< el Rack es visible (hay estado)
    bool showPanel = false;  ///< panel central a pantalla completa (no hay estado que mostrar)
    bool showBanner = false; ///< franja bajo el borde superior, con el Rack debajo
    NoticeKind kind = NoticeKind::Info;
    std::string title;
    std::string detail;
    std::string actionLabel; ///< vacío = sin botón
};

/// Decide la vista. Con enlace vivo (Connected) ignora un error de arranque viejo. Pura.
ShellView describeShell(const ShellInputs& inputs);

/// Aviso para el resultado de un comando. nullopt si fue bien o no cambió nada. `message` es el texto del motor (puede
/// estar vacío: entonces se usa el texto estándar de describeResult). Pura.
struct ShellNotice
{
    NoticeKind kind = NoticeKind::Warning;
    std::string text;
};
std::optional<ShellNotice> noticeForOutcome(CommandResult result, const std::string& message);

// ---- Cerrar la ventana (WS-039 c, ADR-0003) -------------------------------------------------------------------------

/// Qué elige el usuario al cerrar. Quit = salir sin preguntar (nada que guardar ni show en marcha).
enum class CloseAction
{
    Quit,
    SaveAndQuit,
    DiscardAndQuit,
    Cancel
};

/// Lo que decide si hay que preguntar al cerrar. Lo rellena la shell con el estado del motor.
struct CloseInputs
{
    bool hasState = true;
    ConnectionStatus connection = ConnectionStatus::Connected;
    bool dirty = false;    ///< `session.dirty`: hay cambios sin guardar
    bool showMode = false; ///< modo SHOW activo: cerrar corta el audio de un show en marcha
    bool hasPath = true;   ///< la sesión ya tiene archivo; si no, "Guardar" pregunta nombre y carpeta (WS-249 b)
    std::string sessionName;
    bool readOnly = false; ///< WS-249 (b): de una versión más nueva: "Guardar" pregunta un nombre nuevo
};

struct CloseChoice
{
    CloseAction action = CloseAction::Cancel;
    std::string label;
    std::string helpId; ///< WS-249 (b): ayuda propia del botón (vacío = la de su acción: close.save, close.discard…)
};

/// Panel de confirmación, propio de la ventana (nunca un diálogo modal del sistema).
struct CloseView
{
    bool confirm = false; ///< false: se cierra sin preguntar (Quit)
    NoticeKind kind = NoticeKind::Warning;
    std::string title;
    std::string detail;
    std::vector<CloseChoice> choices; ///< de izquierda a derecha; la última siempre es Cancelar
    std::size_t focus = 0;            ///< opción resaltada: la más segura (Cancelar en SHOW)
};

/// Sesión sucia: Guardar y salir / Salir sin guardar / Cancelar. En SHOW pregunta siempre, y destaca Cancelar. Sin
/// estado, con el motor perdido o sin nada que guardar fuera de SHOW no pregunta. Si el enlace está caído no ofrece
/// guardar (no hay a quién pedírselo). Pura.
CloseView describeClose(const CloseInputs& inputs);

/// Mientras el motor guarda (sin botones: la respuesta cierra o devuelve el error). `closing` = guarda para salir; si
/// no (WS-249 b: guarda antes de abrir otra sesión) el texto dice que después sigue lo pedido. Pura.
CloseView describeSaving(bool closing = true);

/// El motor no pudo guardar: motivo y Reintentar / Salir sin guardar / Cancelar. `discardLabel` rotula la segunda
/// opción (WS-249 b: «No guardar» cuando el guardado era previo a abrir otra sesión). Pura.
CloseView describeSaveFailure(const std::string& message, const std::string& discardLabel = "Salir sin guardar");

/// Dónde guarda una sesión que aún no tiene archivo: `<documentos>/BacklineDSP/<nombre>.backline`, sin caracteres que
/// Windows no admita en un nombre. Pura.
std::string defaultSessionFilePath(const std::string& documentsDir, const std::string& sessionName);

/// WS-230 (d): lo que piden los diálogos de abrir y guardar sesión. Abrir ofrece `.backline` primero (filtro por
/// defecto) y también `.wstage` (sesiones de Workstage, que se importan); guardar propone `.backline` y nada más. La
/// carpeta por defecto es `<documentos>/BacklineDSP`. Pura.
struct SessionFileDialogSpec
{
    std::string startDir;       ///< `<documentos>/BacklineDSP` (sin barra final)
    std::string openFilters;    ///< "*.backline;*.wstage": el primero es el que se elige por defecto
    std::string saveFilters;    ///< "*.backline"
    std::string saveExtension;  ///< ".backline": la que se añade si el usuario no escribe ninguna
    std::string openFilterName; ///< rótulo del filtro por defecto
};
SessionFileDialogSpec sessionFileDialogSpec(const std::string& documentsDir);

/// "BacklineDSP Free 0.1.0". Sin versión devuelve sólo el producto; sin producto, "BacklineDSP". Pura.
std::string windowTitle(const std::string& product, const std::string& version);
} // namespace backlinedsp::ui
