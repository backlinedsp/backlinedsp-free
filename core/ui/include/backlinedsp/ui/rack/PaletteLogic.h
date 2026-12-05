#pragma once

// Lógica pura (sin JUCE) de la paleta de comandos (WS-059): qué comandos hay según el estado
// (modo SHOW, enlace con el motor, snapshots y canales) y cómo los filtra la búsqueda incremental, sin tildes ni
// mayúsculas. La paleta de pantalla (CommandPalette) sólo pinta esta lista y devuelve el comando elegido.

#include "backlinedsp/Ids.h"
#include "backlinedsp/ui/rack/KeyMap.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp::ui
{
enum class PaletteAction : std::uint8_t
{
    ShowRack,
    ShowChain,
    ShowCues, ///< antes `ShowSnapshots` (WS-114 b)
    ShowIo,
    ShowPlugins,
    EnableShowMode,
    SaveSession,
    SnapshotPrevious,
    SnapshotNext,
    RecallSnapshot,    ///< `snapshot` dice cuál
    GoToChannel,       ///< `channel` dice cuál
    PairTablet,        ///< WS-037 (b): abre el panel de emparejamiento de tablets (red local y código QR)
    OpenSettings,      ///< WS-061: abre la pantalla Ajustes (también en SHOW, donde es de sólo lectura)
    PanicOn,           ///< WS-050 (b): activa el pánico (también en SHOW)
    PanicOff,          ///< WS-050 (b): lo desactiva (sólo aparece con el pánico activo)
    CloseFloating,     ///< WS-113: «Cerrar todas las ventanas de plugins» (sólo con ventanas flotantes abiertas)
    ShowMapping,       ///< WS-114 (d): «Ir a Mapping» (también en SHOW, donde la tabla es de sólo lectura)
    ShowChannels,      ///< WS-114 (c): «Canales» (lista y ficha de canales y buses; también en SHOW)
    Extension,         ///< WS-190 (b): entrada aportada por una extensión de la interfaz (`extensionId` dice cuál)
    OpenLoadNotices,   ///< WS-223 (b): «Avisos de carga…» (los detalles de la carga de la sesión actual; sólo si los
                       ///< hubo)
    NewSession,        ///< WS-249 (b): «Nueva sesión» (no con SHOW)
    OpenSession,       ///< WS-249 (b): «Abrir sesión…» (no con SHOW)
    OpenRecentSession, ///< WS-249 (b): «Abrir reciente: X» (`path` dice cuál; no con SHOW)
    SaveSessionAs,     ///< WS-249 (b): «Guardar sesión como…» (también con SHOW)
    RevertSession      ///< WS-249 (b): «Volver a la versión guardada» (sólo con una sesión recuperada; no con SHOW)
};

struct PaletteCommand
{
    PaletteAction action = PaletteAction::ShowRack;
    std::string title; ///< "Recall cue Canción 2", "Ir a canal 3 · Bajo"
    std::string hint;  ///< atajo ("Ctrl+K", "F2"); vacío si no tiene
    SnapshotId snapshot;
    ChannelId channel;
    std::string alias;       ///< WS-145: texto de búsqueda no visible (quien viene de las betas teclea «snapshot»)
    std::string extensionId; ///< WS-190 (b): id de la contribución (sólo con `PaletteAction::Extension`)
    std::string path;        ///< WS-249 (b): ruta de la sesión (sólo con `PaletteAction::OpenRecentSession`)
    /// WS-269: entrada de una extensión `Locked`: se pinta atenuada y `hint` es su rótulo (con la letra de la
    /// interfaz, no monoespaciada), no un atajo.
    bool dimmed = false;

    friend bool operator==(const PaletteCommand&, const PaletteCommand&) = default;
};

/// Comandos disponibles hoy. Fuera de los que la política del modo SHOW bloquea (Plugins, Cadena, I/O) y sin los que
/// necesitan al motor cuando no hay enlace (Recall, Guardar, Snapshot anterior/siguiente, Modo show). "Ir a canal" y
/// las vistas Rack/Snapshots son locales y siempre están. `keys` pone el atajo de cada comando (las teclas de vista
/// se omiten en SHOW porque están desactivadas). `mac` elige "Cmd" en vez de "Ctrl". `extensionCommands` (WS-190 b):
/// las entradas que aportan las extensiones de la interfaz, ya filtradas por enlace, SHOW y `Hidden`
/// (`ExtensionRegistry::paletteCommands`); van justo tras «Ajustes», en el grupo de herramientas, antes de «Avisos de
/// carga». Pura.
[[nodiscard]] std::vector<PaletteCommand>
buildPaletteCommands(const RackState& state, bool connected, const KeyMap& keys, bool mac = false,
                     int floatingWindows = 0, bool loadNotices = false,
                     const std::vector<PaletteCommand>& extensionCommands = {}, bool sessionBusy = false);

/// Minúsculas y sin tildes (á→a, ñ→n, ü→u, ß→ss...) para comparar texto UTF-8. Pura.
[[nodiscard]] std::string foldSearchText(std::string_view utf8);

/// Filtra por palabras: todas las palabras de la búsqueda deben aparecer en el título (sin tildes ni mayúsculas).
/// Orden: antes los que empiezan por la palabra, luego los que la tienen al inicio de una palabra y al final los que
/// la llevan dentro; a igualdad, el orden original. Búsqueda vacía = todos. Pura.
[[nodiscard]] std::vector<PaletteCommand> filterPaletteCommands(const std::vector<PaletteCommand>& commands,
                                                                std::string_view query);
} // namespace backlinedsp::ui
