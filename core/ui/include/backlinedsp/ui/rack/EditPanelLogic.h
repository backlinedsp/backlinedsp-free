#pragma once

// WS-113: lógica pura (sin JUCE) del panel de edición v3: navegación del panel (plugin activo, canal y modo de origen,
// ADR-0012 decisión 3), pestañas de la cadena del canal (SuperRack), selector de canal compacto, reparto del ancho de
// las pestañas, ventanas flotantes persistentes (LiveProfessor: registro con tope, clave por plugin y canal) y los
// textos del ajuste del editor al hueco («al 80 %», «desplazable»; desde WS-239 la interfaz no los enseña).

#include "backlinedsp/Ids.h"
#include "backlinedsp/ui/DesignTokens.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
// ---- Navegación del panel ----------------------------------------------------------------------------------------
/// Modo desde el que se abrió el panel. El panel es una capa sobre él: Esc o Atrás vuelven ahí (ADR-0012).
enum class PanelOrigin : std::uint8_t
{
    Rack,
    Chain
};

/// Estado de navegación del panel: qué plugin se edita, en qué canal y de dónde se vino. Valor puro.
class PanelNav
{
public:
    /// Abre el panel sobre `plugin` (el canal se resuelve con `RackState`). Conserva el origen si ya estaba abierto.
    void enter(PanelOrigin origin, PluginId plugin, ChannelId channel);
    /// Cambia de plugin sin cambiar de origen (pestaña, ◀ ▶ o selector de canal).
    void switchTo(PluginId plugin, ChannelId channel);
    /// Corrige el modo de origen con el panel ya abierto (el «+» abre la biblioteca y vuelve al panel del nuevo
    /// plugin).
    void setOrigin(PanelOrigin origin) noexcept
    {
        origin_ = origin;
    }
    /// Cierra el panel y devuelve el origen al que hay que volver.
    PanelOrigin close();
    [[nodiscard]] bool open() const noexcept
    {
        return open_;
    }
    [[nodiscard]] PanelOrigin origin() const noexcept
    {
        return origin_;
    }
    [[nodiscard]] PluginId plugin() const noexcept
    {
        return plugin_;
    }
    [[nodiscard]] ChannelId channel() const noexcept
    {
        return channel_;
    }
    /// Cuántas veces cambió de plugin dentro de la misma apertura (las pruebas cuentan pestañas pulsadas).
    [[nodiscard]] int switches() const noexcept
    {
        return switches_;
    }

private:
    bool open_ = false;
    PanelOrigin origin_ = PanelOrigin::Rack;
    PluginId plugin_;
    ChannelId channel_;
    int switches_ = 0;
};

// ---- Pestañas de la cadena ---------------------------------------------------------------------------------------
/// Una pestaña de la franja: un plugin de la cadena del canal.
struct PanelTab
{
    PluginId plugin;
    std::string label;  ///< nombre tal cual lo publica el motor
    std::string format; ///< "VST3", "CLAP", "AU"
    PluginFamily family = PluginFamily::Other;
    bool bypass = false;       ///< el punto de bypass (GUARDADO)
    bool listenBypass = false; ///< WS-220 (b): se escucha sin el plugin; el punto se pinta con `shownBypass()`
    [[nodiscard]] bool shownBypass() const noexcept
    {
        return bypass || listenBypass;
    }
    bool missing = false;  ///< no instalado
    bool inactive = false; ///< por encima del límite de la edición (en gris)
    bool current = false;  ///< el que se edita
    bool floating = false; ///< tiene ventana flotante abierta
    friend bool operator==(const PanelTab&, const PanelTab&) = default;
};

/// Las pestañas de la cadena del canal que contiene `plugin`, en orden de proceso. Vacía si el plugin no existe.
[[nodiscard]] std::vector<PanelTab> buildPanelTabs(const RackState& state, PluginId plugin,
                                                   const std::vector<PluginId>& floating);

/// Un botón del selector de canal compacto.
struct PanelChannelChoice
{
    ChannelId id;
    int number = 0; ///< 1-based
    std::string name;
    std::uint32_t colourArgb = 0;
    bool current = false;
    bool empty = false; ///< el canal no tiene plugins (al elegirlo no hay nada que editar)
    friend bool operator==(const PanelChannelChoice&, const PanelChannelChoice&) = default;
};

[[nodiscard]] std::vector<PanelChannelChoice> buildChannelChoices(const RackState& state, ChannelId current);

/// Plugin al que lleva elegir `channel` en el selector: el que tenga el mismo índice de slot que el actual si existe,
/// si no el último de su cadena; nullopt si el canal está vacío.
[[nodiscard]] std::optional<PluginId> pluginForChannelChoice(const RackState& state, ChannelId channel,
                                                             int preferredSlot);

/// Primer botón del selector que se enseña cuando no caben todos: una ventana de `maxButtons` que contiene el actual.
[[nodiscard]] int channelWindowStart(int count, int current, int maxButtons) noexcept;

// ---- Reparto del ancho de las pestañas ---------------------------------------------------------------------------
struct TabSlot
{
    int x = 0; ///< relativo al inicio del área de pestañas, ya con el desplazamiento aplicado
    int width = 0;
    bool visible = false; ///< entero dentro del área
    friend bool operator==(const TabSlot&, const TabSlot&) = default;
};

struct TabStripPlan
{
    std::vector<TabSlot> tabs;
    int contentWidth = 0; ///< lo que mediría todo sin desplazar
    int offset = 0;       ///< cuánto se desplazó (0 = todo cabe)
    bool scrolls = false;
    int hidden = 0; ///< WS-139: pestañas que no caben enteras (`planWholeTabs`); van al menú del chip «+N»
};

/// Reparte `available` px entre las pestañas. `ideal` es el ancho que pide cada una (texto + icono). Primero todas a su
/// ancho ideal (tope `maxTab`); si no caben, se estrechan por igual hasta `minTab`; si aún no caben, se desplaza para
/// que `current` quede entera y visible. `gap` separa las pestañas.
[[nodiscard]] TabStripPlan planTabStrip(const std::vector<int>& ideal, int available, int minTab, int maxTab, int gap,
                                        int current);

/// WS-139: como `planTabStrip`, pero sin desplazar ni cortar nunca una pestaña. Si todas caben (a su ancho o
/// estrechadas hasta `minTab`) es el mismo reparto; si no, sólo se enseñan pestañas enteras (una ventana de pestañas
/// que contiene la activa, estrechadas hasta `minTab` si hace falta) y se reserva `chipW + gap` tras la última para el
/// chip «+N». Las que no caben quedan con `visible = false` y ancho 0; `hidden` las cuenta y `scrolls` vale `hidden >
/// 0`. `contentWidth` es el final de la última pestaña visible (sin el chip). Si ni una pestaña a `minTab / 2` cabe
/// junto al chip, no se enseña ninguna (`hidden == n`, `contentWidth` 0) y el menú del chip las lista todas.
[[nodiscard]] TabStripPlan planWholeTabs(const std::vector<int>& ideal, int available, int minTab, int maxTab, int gap,
                                         int current, int chipW);

// ---- Ventanas flotantes ------------------------------------------------------------------------------------------
/// Tope de ventanas flotantes simultáneas en Free (rendimiento y memoria).
inline constexpr std::size_t kMaxFloatingWindows = 8;

/// Clave estable de un plugin para recordar su posición: formato, uid, número de canal y posición en la cadena. No usa
/// el id de instancia (cambia entre sesiones). nullopt si el plugin no existe o no tiene uid.
[[nodiscard]] std::optional<std::string> floatingKey(const RackState& state, PluginId plugin);

/// Registro de las ventanas flotantes abiertas (por instancia), con tope.
class FloatingSet
{
public:
    enum class Result : std::uint8_t
    {
        Opened,
        AlreadyOpen,
        LimitReached
    };

    explicit FloatingSet(std::size_t limit = kMaxFloatingWindows) : limit_(limit)
    {
    }
    Result open(PluginId plugin);
    bool close(PluginId plugin);
    /// Cierra todas y devuelve las que había (para enviarles `editor.close`).
    std::vector<PluginId> closeAll();
    [[nodiscard]] bool contains(PluginId plugin) const;
    [[nodiscard]] std::size_t size() const noexcept
    {
        return ids_.size();
    }
    [[nodiscard]] std::size_t limit() const noexcept
    {
        return limit_;
    }
    [[nodiscard]] bool full() const noexcept
    {
        return ids_.size() >= limit_;
    }
    [[nodiscard]] const std::vector<PluginId>& ids() const noexcept
    {
        return ids_;
    }
    /// Quita las que ya no existen en `state` (plugin quitado o sesión nueva); devuelve las quitadas.
    std::vector<PluginId> prune(const RackState& state);

    /// WS-179 (b): ventanas del conjunto que la UI ocultó porque tapaban PÁNICO, SHOW o los cues y no pudo apartarlas.
    /// Siguen contando como abiertas (el plugin procesa igual) pero no se ven: el ojo y el aviso de la barra lo dicen.
    void setPanicHidden(PluginId plugin, bool hidden);
    [[nodiscard]] bool panicHidden(PluginId plugin) const;
    [[nodiscard]] std::size_t panicHiddenCount() const noexcept
    {
        return panicHidden_.size();
    }
    [[nodiscard]] const std::vector<PluginId>& panicHiddenIds() const noexcept
    {
        return panicHidden_;
    }
    /// WS-179 (b), ronda 4: ventanas a la vista cuya caja publicada por el motor solapa PÁNICO, SHOW o los cues. Es un
    /// HECHO derivado en cada refresco, no el resultado de un remedio: vale aunque la recolocación o el `editor.hide`
    /// fallen.
    void setPanicOver(PluginId plugin, bool over);
    [[nodiscard]] bool panicOver(PluginId plugin) const;
    [[nodiscard]] const std::vector<PluginId>& panicOverIds() const noexcept
    {
        return panicOver_;
    }

private:
    std::size_t limit_;
    std::vector<PluginId> ids_;
    std::vector<PluginId> panicHidden_;
    std::vector<PluginId> panicOver_;
};

/// Texto del aviso al llegar al tope: «Hay 8 ventanas flotantes: cierra alguna para abrir otra».
[[nodiscard]] std::string floatingLimitText(std::size_t limit);

/// Dónde abrir una ventana flotante: la posición recordada si cae dentro de alguna área útil visible (con al menos
/// `minVisible` px de la ventana a la vista); si no, en cascada desde la esquina del área principal. `areas` son las
/// áreas útiles de las pantallas; `size` el tamaño natural (o 0 si no se conoce). Pura.
struct FloatRect
{
    int x = 0, y = 0, width = 0, height = 0;
    friend bool operator==(const FloatRect&, const FloatRect&) = default;
};
[[nodiscard]] FloatRect planFloatingWindow(const std::optional<FloatRect>& saved, int naturalWidth, int naturalHeight,
                                           const std::vector<FloatRect>& areas, int cascadeIndex);

// ---- Ajuste del editor al hueco ----------------------------------------------------------------------------------
/// Estado del ajuste del editor al hueco según lo que publica el motor (`editors[id].scale` / `.clipped`).
enum class FitState : std::uint8_t
{
    Natural,   ///< cabe a tamaño natural (o redimensionado)
    Scaled,    ///< escala de contenido menor de 1
    Scrollable ///< no cabe ni escalado: recorte con desplazamiento
};

[[nodiscard]] FitState fitStateOf(double scale, bool clipped) noexcept;
/// «al 80 %» / «desplazable» / «» (Natural). UTF-8. Desde WS-239 ningún sitio de la interfaz lo enseña.
[[nodiscard]] std::string fitCaption(double scale, bool clipped);

/// Título de la pestaña activa: nombre completo y formato («Pro-Q 4 · VST3») más, si hay, el ajuste («· al 80 %»).
/// La pantalla de plugin lo llama siempre con escala 1.0 y sin recorte (WS-226): el ajuste no se rotula.
[[nodiscard]] std::string activeTabTitle(const std::string& label, const std::string& format, double scale,
                                         bool clipped);
} // namespace backlinedsp::ui
