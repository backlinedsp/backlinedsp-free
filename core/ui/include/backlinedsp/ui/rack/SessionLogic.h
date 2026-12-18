#pragma once

// WS-249 (b): lógica pura (sin JUCE) de las sesiones en la interfaz y de la barra de menús. Decide qué entradas lleva
// cada menú y cuáles se atenúan (con su motivo en la propia entrada, no en un aviso flotante), qué pasa al pedir
// Nueva / Abrir / Volver a la versión guardada (bloqueada en SHOW, pregunta por los cambios o se ejecuta), cómo se
// rotula la sesión (nombre y punto «●» de cambios sin guardar) y los textos de lo que sí se avisa (fallos, sesión
// recuperada). Probada sin ventanas ni motor.

#include "backlinedsp/ui/rack/AppShellLogic.h"
#include "backlinedsp/ui/rack/KeyMap.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp::ui
{
// ---- Rótulos --------------------------------------------------------------------------------------------------------

/// WS-347: el nombre de la sesión tal como se muestra. El motor publica «Sin título» (en español, sin `args`) para una
/// sesión sin ruta; ese caso, y sólo ése, se devuelve vacío para que `sessionLabel` lo ponga en el idioma de la
/// interfaz. Un nombre con ruta (el archivo de la sesión, dato del usuario) no se toca nunca. Pura.
/// Definida en `EngineText.cpp` (el literal del motor no puede ir escrito en este grupo: lint de WS-306).
/// Pendiente de core-dev: que `session.new` admita el nombre y el cliente lo mande (hoy no hay campo).
[[nodiscard]] std::string shownSessionName(const std::string& name, const std::string& sessionPath);

/// WS-347: igual que `shownSessionName`, pero para los textos donde el nombre se inserta en una frase («cambios de
/// «Sin título»»): el literal del motor sin ruta sale como `app.shell.session.untitled` («Sin título» / «Untitled»), no
/// vacío, de modo que el español es idéntico al de siempre y el inglés no enseña el literal español. Pura.
[[nodiscard]] std::string displaySessionName(const std::string& name, const std::string& sessionPath);

/// «Gira otoño» o «Gira otoño ●» (cambios sin guardar). Sin nombre, «Sin título». Pura.
[[nodiscard]] std::string sessionLabel(const std::string& name, bool dirty);

/// Título de la ventana: «<nombre> ● — BacklineDSP Free» (el punto sólo con cambios sin guardar). Pura.
[[nodiscard]] std::string sessionWindowTitle(const std::string& name, bool dirty, const std::string& product);

/// ¿La ruta termina en `.backline` o `.wstage` (sin distinguir mayúsculas)? Pura.
[[nodiscard]] bool isSessionFilePath(const std::string& path);

/// Nombre del archivo sin carpeta ni extensión (UTF-8; acepta `/` y `\`). Pura.
[[nodiscard]] std::string sessionFileStem(const std::string& path);

/// Ruta que se manda a «Guardar como»: con `/`, y con la extensión `.backline` (se añade si falta; una `.wstage` se
/// sustituye, porque las de Workstage sólo se importan). Vacía si la ruta lo está. Pura.
[[nodiscard]] std::string normalizeSessionSavePath(const std::string& path);

// ---- Pedir una acción de sesión
// ---------------------------------------------------------------------------------------

enum class SessionRequestKind : std::uint8_t
{
    New,      ///< Archivo › Nueva sesión
    Open,     ///< Archivo › Abrir…: elige archivo con el diálogo del sistema
    OpenPath, ///< Abrir reciente, o un archivo entregado por el sistema (doble clic): `path`
    Save,     ///< Archivo › Guardar (sin ruta o de sólo lectura pasa a «Guardar como…»)
    SaveAs,   ///< Archivo › Guardar como…
    Revert    ///< «Volver a la versión guardada» (sesión recuperada de un autoguardado)
};

struct SessionRequest
{
    SessionRequestKind kind = SessionRequestKind::Save;
    std::string path; ///< sólo `OpenPath`
    friend bool operator==(const SessionRequest&, const SessionRequest&) = default;
};

/// Lo que decide si una acción procede. Lo rellena la interfaz con el estado del motor.
struct SessionContext
{
    bool connected = true; ///< hay enlace y estado
    bool showMode = false;
    bool dirty = false;
    bool hasPath = false;
    bool readOnly = false;
    bool recovered = false;
    std::string name;
    std::string recoveredOriginal; ///< archivo guardado al que corresponde la sesión recuperada (vacío = ninguno)
};

[[nodiscard]] SessionContext sessionContextOf(const RackState& state, bool connected);

enum class SessionStep : std::uint8_t
{
    Blocked, ///< no procede: `reason` dice por qué
    Confirm, ///< hay cambios (o es destructiva): se enseña `view` y se espera la elección
    Run      ///< se ejecuta ya
};

struct SessionPlan
{
    SessionStep step = SessionStep::Run;
    std::string reason; ///< sólo con `Blocked` (frase completa)
    CloseView view;     ///< sólo con `Confirm`
};

/// Nueva y Abrir… con SHOW, o Volver sin recuperación, quedan bloqueadas; Nueva y Abrir reciente con cambios sin
/// guardar preguntan; «Abrir…» no pregunta (primero se elige el archivo; la pregunta llega con la ruta, como
/// `OpenPath`); Volver pregunta siempre. Guardar y Guardar como… no se bloquean (SHOW las permite). Pura.
[[nodiscard]] SessionPlan planSessionRequest(const SessionRequest& request, const SessionContext& context);

/// «¿Guardar los cambios de «X» antes de abrir otra sesión?» con Guardar / No guardar / Cancelar. Pura.
[[nodiscard]] CloseView describeUnsavedForSession(const SessionContext& context, SessionRequestKind kind);

/// «¿Volver a la versión guardada?» con la acción destructiva y Cancelar (enfocada). Pura.
[[nodiscard]] CloseView describeRevertConfirm(const SessionContext& context);

/// «¿Reiniciar el motor?»: corta el audio unos segundos. Pura.
[[nodiscard]] CloseView describeRestartConfirm();

// ---- Textos de lo que sí se avisa (fallos y sucesos que el usuario no provocó)
// ----------------------------------------

/// WS-308 (X5): el motivo de un fallo de sesión y de dónde viene. Un mensaje del MOTOR (dato, puede acabar en punto)
/// pierde el punto final para cerrar la frase con el de la plantilla; un motivo del CATÁLOGO (`fromCatalog`) ya viene
/// sin punto y no se toca nunca. Un `std::string` o literal sin más es un mensaje del motor.
struct SessionReason
{
    std::string text;
    bool fromCatalog = false;

    SessionReason() = default;
    SessionReason(std::string engineMessage) : text(std::move(engineMessage))
    {
    }
    SessionReason(const char* engineMessage) : text(engineMessage != nullptr ? engineMessage : "")
    {
    }
    [[nodiscard]] static SessionReason catalog(std::string translated)
    {
        SessionReason r;
        r.text = std::move(translated);
        r.fromCatalog = true;
        return r;
    }
};
/// «No se pudo abrir «X»: <motivo>.» (el motivo del motor; sin él, uno genérico). Pura.
[[nodiscard]] std::string textOpenFailed(const std::string& path, const SessionReason& reason);
/// «No se pudo guardar «X»: <motivo>.» Pura.
[[nodiscard]] std::string textSaveFailed(const std::string& name, const SessionReason& reason);
/// «No se pudo crear una sesión nueva: <motivo>.» / «No se pudo volver a la versión guardada: <motivo>.» Pura.
[[nodiscard]] std::string textSessionActionFailed(SessionRequestKind kind, const SessionReason& reason);
/// Un archivo que el sistema entregó con el modo SHOW activo. Pura.
[[nodiscard]] std::string textExternalOpenBlockedByShow(const std::string& path);
/// Un archivo entregado por el sistema que no es una sesión. Pura.
[[nodiscard]] std::string textExternalOpenNotSession(const std::string& path);

/// El motor no pudo apartar un autoguardado de la sesión anterior (`session.recoveryKept`, WS-249 a): la copia
/// recuperada o el de la sesión abandonada con «No guardar». La orden se cumplió y la copia se conserva. Vale para los
/// dos casos. Aviso persistente, con texto llano (el del motor es técnico). Pura.
[[nodiscard]] std::string textRecoveryKept();

struct RecoveryNotice
{
    std::string text;
    std::string action; ///< vacío = sin botón
    bool actionEnabled = true;
};
/// El aviso de «se recuperó un autoguardado». `clock` da la hora «HH:MM» de una marca de reloj. Con SHOW el botón sale
/// atenuado y el texto dice por qué. Sin archivo guardado el botón descarta lo recuperado. Pura.
[[nodiscard]] RecoveryNotice describeRecovery(const RackState& state, const std::string& clockText);

// ---- Barra de menús
// --------------------------------------------------------------------------------------------------

enum class MenuCommand : std::uint8_t
{
    None,
    // Archivo
    NewSession,
    OpenSession,
    OpenRecent, ///< `argument` = ruta
    ClearRecent,
    SaveSession,
    SaveSessionAs,
    RevealSession,
    OpenSettings,
    Quit,
    // Ver
    ShowRack,
    ShowChain,
    ShowCues,
    ShowChannels,
    ShowMapping,
    ShowPlugins,
    OpenPalette,
    OpenLoadNotices,
    // Audio
    ShowDevice,
    PanicToggle,
    EnableShowMode,
    PairTablet,
    RestartEngine,
    // Ayuda
    HelpMode,
    SaveDiagnostics,
    OpenNotices,
    ShowVersions,
    // WS-353 (d): entrada aportada por una extensión; `MenuItem::argument` = id de la contribución
    Extension
};

struct MenuItem
{
    MenuCommand command = MenuCommand::None;
    std::string label;
    std::string shortcut; ///< atajo («Ctrl+N») o, si está atenuada, el motivo corto («bloqueado en SHOW»)
    bool enabled = true;
    bool checked = false;
    bool separator = false;
    bool dimmed = false;            ///< se pinta atenuada pero se puede elegir (extensión bloqueada, WS-353 d)
    std::string argument;           ///< ruta de «Abrir reciente»
    std::vector<MenuItem> children; ///< submenú (Abrir reciente)
    friend bool operator==(const MenuItem&, const MenuItem&) = default;
};

struct MenuSpec
{
    std::string title;
    std::vector<MenuItem> items;
    friend bool operator==(const MenuSpec&, const MenuSpec&) = default;
};

/// El reloj que usan las fechas relativas de los recientes (inyectable: los tests fijan «ahora» y la zona horaria).
struct DateClock
{
    std::int64_t nowEpochSeconds = 0; ///< segundos Unix UTC; 0 o menos = sin reloj (no se pinta ninguna fecha)
    int utcOffsetSeconds = 0;         ///< desfase de la zona horaria local (el día de «hoy» y «ayer» es el local)
    [[nodiscard]] bool valid() const noexcept
    {
        return nowEpochSeconds > 0;
    }
};

/// Fecha relativa de una sesión reciente para el menú, a partir de su `usedAt` (ISO 8601 UTC, «2026-11-24T10:00:00Z»):
/// «hoy», «ayer», «hace N días» (2 a 6) y, desde 7 días, la fecha corta («12 nov»; con el año si no es el actual:
/// «12 nov 2025»). Los días se cuentan en la zona local del reloj. Vacía si `usedAt` está vacío o no se entiende, o si
/// el reloj no es válido: no se inventa una fecha. Una fecha futura (reloj desajustado) cuenta como «hoy». Pura.
[[nodiscard]] std::string recentSessionAgeLabel(const std::string& usedAtIso, const DateClock& clock);

/// WS-353 (d): una entrada de menú aportada por una extensión, ya resuelta por el registro (sin las de extensiones
/// ocultas, en orden de registro). `core/ui` no sabe qué función es: sólo ve esto. Pura.
struct ExtensionMenuEntry
{
    std::string id;            ///< id estable de la contribución; es el `argument` de la orden
    std::string title;         ///< ya en el idioma vigente
    std::string badge;         ///< rótulo a la derecha («Pro»); vacío = ninguno
    int menu = 1;              ///< menú de destino: 0 Archivo, 1 Ver, 2 Audio, 3 Ayuda
    bool locked = false;       ///< extensión bloqueada: sale atenuada y, al elegirla, explica el bloqueo
    bool needsLink = false;    ///< sin enlace con el motor sale atenuada
    bool allowedInShow = true; ///< con SHOW sale atenuada si es false
    friend bool operator==(const ExtensionMenuEntry&, const ExtensionMenuEntry&) = default;
};

/// Lo que los menús saben además del estado del motor.
struct MenuExtras
{
    /// WS-353 (d): entradas aportadas por extensiones; van al final del menú de destino, sin separador. Sin
    /// extensiones está vacío y los menús son idénticos a los de siempre.
    std::vector<ExtensionMenuEntry> extensionEntries;
    DateClock clock; ///< fecha relativa de los recientes (sin reloj válido no se muestra)
    bool mac = false;
    bool loadNotices = false;     ///< hay detalles de la carga de la sesión actual
    bool helpMode = false;        ///< el modo ayuda «?» está activo
    bool noticesAvailable = true; ///< se encontró THIRD_PARTY_NOTICES.md
    bool restartBlocked = false;  ///< «Reiniciar el motor» no puede ofrecerse ahora (motor ajeno, SHOW, cambios)
    std::string restartBlockedShortReason; ///< motivo corto si lo está (SHOW lo pone el propio menú)
    /// WS-249 (b), ronda 3: el flujo de sesiones está ocupado (un diálogo del sistema abierto, un guardado en curso o
    /// la pregunta «¿Guardar los cambios?» en pantalla). Nueva, Abrir…, Abrir reciente, Guardar y Guardar como… no
    /// pueden ejecutarse ahora (el flujo ignora la orden): salen atenuadas, como con SHOW, con `sessionBusyReason` a la
    /// derecha.
    bool sessionBusy = false;
    std::string sessionBusyReason;
    /// Hay un diálogo del sistema abierto: «Informe de diagnóstico…» (que abre otro) sale atenuada.
    bool dialogOpen = false;
};

/// Contenido de la barra: Archivo, Ver, Audio, Ayuda (revisión de diseño WS-249 v2, M1). Cada entrada que ya existía
/// hace lo mismo que su control actual. Una entrada que hoy no se puede usar sale atenuada con el motivo a la
/// derecha. Pura.
[[nodiscard]] std::vector<MenuSpec> buildMenus(const RackState& state, bool connected, const KeyMap& keys,
                                               const MenuExtras& extras);

/// Atajo para mostrar en un menú y en la paleta, en español: «Ctrl+Mayús+S», «Ctrl+Espacio», «Supr» (en macOS
/// «Cmd+Mayús+S»). Sólo para mostrar: lo que se guarda en la sesión sigue siendo `formatKeyChord`. Pura.
[[nodiscard]] std::string menuShortcutLabel(const KeyChord& chord, bool mac);

/// Índice del menú (0 Archivo, 1 Ver, 2 Audio, 3 Ayuda) que abre Alt+`letter`, o -1 si no es ninguna. Las letras salen
/// del idioma activo (`app.shell.menu.mnemonics`: «AVDY» en español, «FVAH» en inglés); no distingue mayúsculas.
[[nodiscard]] int menuIndexForMnemonic(char letter) noexcept;
/// Lo mismo con las letras dadas (cuatro, en el orden de la barra). Si no son exactamente 4 letras ASCII distintas
/// (sin distinguir mayúsculas), usa las de respaldo «AVDY»: nunca abre un menú equivocado. Pura.
[[nodiscard]] int menuIndexForMnemonic(char letter, std::string_view letters) noexcept;

/// Motivo corto de una entrada bloqueada por el modo SHOW (el mismo en todas).
[[nodiscard]] std::string menuShowReason();
} // namespace backlinedsp::ui
