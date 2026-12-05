#pragma once

// WS-114 (b), ADR-0012 decisiones 1, 3 y 4 y anexo B: estado de navegación por modos. Valor puro, sin JUCE, probado sin
// ventanas. Sustituye a `chainReturn_` y `liveReturn_` de RackView: el modo resaltado en la franja es siempre el de
// origen, y el panel de edición de un plugin y el cajón de la biblioteca son capas sobre ese modo (Esc o Atrás vuelven
// a él; añadir desde la Cadena vuelve a la Cadena, WS-044 b). Ninguna transición pide `editor.close` (invariante 4 de
// ADR-0012): sólo ocultar o mostrar el editor.

#include "backlinedsp/Ids.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace backlinedsp::ui
{
/// Los cinco modos de la franja, en su orden (también el de las teclas 1 a 5). WS-227: se retiró «Directo».
enum class Mode : std::uint8_t
{
    Rack,
    Chain,
    Cues,
    Channels,
    Mapping
};

inline constexpr int kModeCount = 5;
inline constexpr std::array<Mode, kModeCount> kModes = {Mode::Rack, Mode::Chain, Mode::Cues, Mode::Channels,
                                                        Mode::Mapping};

/// Capa abierta sobre el modo. Ajustes es una capa de la ventana (AppShell), no del Rack: se anota aquí para que la
/// franja pueda resaltar el icono y para que ninguna transición la olvide.
enum class Layer : std::uint8_t
{
    None,
    Plugin,
    Library,
    Settings
};

struct ModeNav
{
    Mode mode = Mode::Rack; ///< modo resaltado en la franja (el de origen si hay capa)
    Layer layer = Layer::None;
    PluginId plugin;   ///< con `layer == Plugin`
    ChannelId channel; ///< canal de la Cadena o destino del cajón

    friend bool operator==(const ModeNav&, const ModeNav&) = default;
};

/// Lo que RackView hace tras una transición. Nunca incluye `editor.close` (invariante 4).
struct NavEffects
{
    bool hideEditor = false; ///< `editor.hide` del plugin de la capa que se cierra
    bool showEditor = false; ///< `editor.show` del plugin de la capa que se abre
    friend bool operator==(const NavEffects&, const NavEffects&) = default;
};

/// Cambia de modo cerrando la capa abierta (con `editor.hide` si era el panel de un plugin).
[[nodiscard]] ModeNav goTo(const ModeNav& s, Mode m, NavEffects& fx) noexcept;
/// Abre el panel de un plugin como capa sobre el modo actual.
[[nodiscard]] ModeNav openPlugin(const ModeNav& s, PluginId p, NavEffects& fx) noexcept;
/// Abre el cajón de la biblioteca con destino `c`. Con SHOW no se abre (invariante 5): devuelve `s` y `fx` queda vacío.
/// Si estaba el panel de un plugin, se oculta su editor.
[[nodiscard]] ModeNav openLibrary(const ModeNav& s, ChannelId c, bool showMode, NavEffects& fx) noexcept;
/// Cierra la capa y vuelve al modo de origen (Esc o Atrás).
[[nodiscard]] ModeNav back(const ModeNav& s, NavEffects& fx) noexcept;
/// Ajustes se abre o se cierra sobre el modo actual; no toca los editores. Si ya hay una capa de plugin o de
/// biblioteca, Ajustes la tapa pero esa capa sigue siendo la abierta (al cerrar Ajustes vuelve a verse).
[[nodiscard]] ModeNav openSettings(const ModeNav& s) noexcept;
[[nodiscard]] ModeNav closeSettings(const ModeNav& s) noexcept;

/// Tecla de dígito `1` a `5` a modo, en el orden de la franja. nullopt fuera de rango.
[[nodiscard]] std::optional<Mode> modeForDigit(int digit) noexcept;
/// Dígito de la tecla de un modo (1 a 5).
[[nodiscard]] int digitForMode(Mode m) noexcept;
[[nodiscard]] int modeIndex(Mode m) noexcept;
[[nodiscard]] std::optional<Mode> modeFromIndex(int index) noexcept;

/// Rótulo en español de una palabra («Rack», «Cadena», «Cues», «Canales», «Mapping»). UTF-8.
[[nodiscard]] const char* modeLabel(Mode m) noexcept;
/// Nombre estable para `runAction("mode:<nombre>")`: rack, chain, cues, channels, mapping.
[[nodiscard]] const char* modeKey(Mode m) noexcept;
/// Inverso de `modeKey`, aceptando también los alias de `view:*` («snapshots» = Cues, «io» no es un modo).
[[nodiscard]] std::optional<Mode> modeFromKey(const std::string& key) noexcept;

/// ¿Existe el contenido del modo en esta versión? Los cinco existen desde WS-114 (Mapping en el bloque d, Canales en el
/// c); la función queda por si un modo futuro se entrega atenuado. NO depende de SHOW (ADR-0012 decisión 5: con SHOW
/// todos los modos son accesibles).
[[nodiscard]] bool isModeAvailable(Mode m) noexcept;
/// ¿Se puede entrar al modo? `isModeAvailable` e independiente de SHOW: la navegación es libre y lo bloqueado es el
/// contenido (`ShowModePolicy`).
[[nodiscard]] bool canEnter(Mode m, bool showMode) noexcept;
/// Motivo del atenuado de un modo no disponible («Próxima versión»); vacío si está disponible. UTF-8.
[[nodiscard]] std::string modeUnavailableReason(Mode m);
} // namespace backlinedsp::ui
