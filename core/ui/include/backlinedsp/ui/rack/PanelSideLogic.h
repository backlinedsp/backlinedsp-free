#pragma once

// WS-209: lógica pura de la pantalla de plugin con lateral plegable. La parte (a) es el acceso rápido desde la cabecera
// de la tira del Rack (desde WS-225 a2, el nombre del canal): qué plugin abre. Las partes (b) y (c) añaden aquí los
// anchos de las columnas y la regla de plegado. Sin JUCE.

#include "backlinedsp/ui/PluginFamily.h"
#include "backlinedsp/ui/rack/PluginDetail.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
/// WS-209 (b): anchos de las columnas laterales de la pantalla de plugin (px lógicos). `ctl` y `gap` son los de la
/// densidad. Columna izquierda desplegada `5·ctl` y plegada `ctl + 8` (parte c); columna derecha del canal
/// `2·ctl + gap`; `gap` es también la separación entre cada columna y el hueco del editor.
/// WS-214: con `stage` (el motor publica la ganancia de entrada) el medidor de entrada pasa de la columna derecha a la
/// franja de entrada, a la izquierda de la cadena: la franja mide `2·inset + meterWidth/2 + 4 + ctl` (medidor y fader
/// de un objetivo táctil de ancho; `strip`), la columna derecha mide lo mismo (sin el medidor de entrada) y entre la
/// franja y la cadena hay un `gap`. Sin `stage` (`strip = 0`) los anchos son los de siempre.
///
/// WS-219 (a): las columnas de fader (franja de entrada y columna derecha) se pueden ensanchar con el borde de
/// arrastre: `extra` son los píxeles que suman a las dos a la vez (0 = de serie, ver `panelFaderExtra`).
struct PanelSideWidths
{
    int expanded = 0, rail = 0, right = 0, gap = 0;
    int strip = 0; ///< WS-214: ancho de la franja de entrada (0 = no hay)
    /// WS-219 (c, 4B): hueco entre una columna de fader desplegada (franja de entrada o columna del canal) y lo que
    /// tiene al lado, que es la zona de agarre del borde de arrastre. Vale `gap` salvo en Táctil (`panelEdgeGap`).
    int edge = 0;
};
/// `edge` = 0 usa `gap` (el hueco de siempre); si no, es el hueco de los bordes de arrastre (`panelEdgeGap`).
[[nodiscard]] PanelSideWidths panelSideWidths(int ctl, int gap, bool stage = false, int meterWidth = 0, int extra = 0,
                                              int edge = 0) noexcept;

/// WS-219 (c, 4B): hueco de los bordes de arrastre: el de siempre (`gap`, 8 px) en Normal y 24 px por lado en Táctil.
inline constexpr int kPanelEdgeGapTouch = 24;
[[nodiscard]] constexpr int panelEdgeGap(bool touch, int gap) noexcept
{
    return touch && gap < kPanelEdgeGapTouch ? kPanelEdgeGapTouch : gap;
}

/// WS-219 (a): los tres tamaños de las columnas de fader (de serie, medio y grande): 68 / 96 / 128 px en Normal y
/// 82 / 110 / 140 px en Táctil con la franja (`extra` = 0 / 28 / 60 y 0 / 28 / 58).
inline constexpr int kPanelFaderSizes = 3;
inline constexpr int kPanelFaderSizeDefault = 0;
/// Píxeles que se suman al ancho de serie con el tamaño `size` (0, 1 o 2; otro valor se trata como 0).
[[nodiscard]] int panelFaderExtra(bool touch, int size) noexcept;
/// El tamaño (0, 1 o 2) cuyo `extra` está más cerca de `extraPx` (empate: el menor).
[[nodiscard]] int panelFaderSizeNearest(bool touch, int extraPx) noexcept;
/// El tamaño guardado se sanea: fuera de 0..2 vale 0.
[[nodiscard]] int panelFaderSizeClamp(int size) noexcept;
/// Crecimiento de cada parte con `extra` px más de columna: el medidor suma `extra / 6`, el fader `extra / 2` (el resto
/// es margen, la zona de nivel va centrada).
[[nodiscard]] int panelMeterGrowth(int extra) noexcept;
[[nodiscard]] int panelFaderGrowth(int extra) noexcept;

/// Un rectángulo en coordenadas locales de la columna (x, y, ancho, alto). Sin JUCE.
struct PanelRect
{
    int x = 0, y = 0, w = 0, h = 0;
    [[nodiscard]] bool empty() const noexcept
    {
        return w <= 0 || h <= 0;
    }
    [[nodiscard]] int right() const noexcept
    {
        return x + w;
    }
    [[nodiscard]] int bottom() const noexcept
    {
        return y + h;
    }
    friend bool operator==(const PanelRect&, const PanelRect&) = default;
};

/// WS-209 (b): colocación de la columna derecha del canal, de arriba abajo: la zona de nivel (medidor de entrada,
/// fader, medidor de salida) y «M» a todo el ancho útil con `ctl` de alto. Los medidores miden `meterWidth / 2`; el
/// fader, el resto. WS-214: con `inputMeter = false` (la entrada vive en su franja) no hay medidor de entrada y el
/// fader ocupa su sitio.
struct PanelChannelPlan
{
    PanelRect zone; ///< la banda de nivel (medidores y fader comparten alto)
    PanelRect meterIn, fader, meterOut;
    PanelRect mute;
    PanelRect fold;    ///< WS-209 (c): botón de plegar/desplegar (vacío sin `fold`)
    PanelRect label;   ///< WS-214: rótulo «SALIDA» bajo el botón de plegar (vacío sin `labelH`)
    bool fits = false; ///< la zona tiene al menos el alto mínimo del fader (`faderMin + valueLine`)
};
inline constexpr int kPanelColumnInset = 4;    ///< margen interior de la columna
inline constexpr int kPanelColumnMeterGap = 4; ///< hueco entre medidor y fader
[[nodiscard]] PanelChannelPlan planPanelChannelColumn(int width, int height, int ctl, int gap, int meterWidth,
                                                      int faderMin, int valueLine, bool fold = false,
                                                      bool inputMeter = true, int labelH = 0, int extra = 0) noexcept;

/// WS-214: la franja de entrada (borde izquierdo), de arriba abajo: el rótulo «ENTRADA» (`labelH`) y debajo la cifra en
/// dB (`ctl` de alto: toque = teclear), a todo el alto el medidor de entrada y el fader (el mismo componente y la misma
/// colocación que los del canal; la zona empieza a la misma altura que la de la columna derecha, que lleva el botón de
/// plegar y «SALIDA»). Abajo queda libre el mismo alto (`ctl`) que ocupa la «M» de la columna derecha, para que los dos
/// faders acaben a la misma altura; nada va ahí (decisión del proyecto, 2026-11-16).
struct PanelStripPlan
{
    PanelRect value;
    PanelRect label;
    PanelRect zone;
    PanelRect meter, fader;
    /// WS-219 (b3): el hueco de la «M» de la columna derecha, bajo el fader: «Escuchar entrada» (alto `ctl`, ancho
    /// útil).
    PanelRect listen;
    bool fits = false;
};
[[nodiscard]] PanelStripPlan planPanelInputStrip(int width, int height, int ctl, int gap, int meterWidth, int faderMin,
                                                 int valueLine, int labelH, int extra = 0) noexcept;

/// WS-209 (c): la columna del canal plegada (franja de `ctl + 8`): arriba el botón para reabrirla («‹‹»), debajo, si
/// cabe (`fits`), el medidor de salida estrecho y abajo «M» a todo el ancho útil. Sin fader ni medidor de entrada.
[[nodiscard]] PanelChannelPlan planPanelChannelRail(int width, int height, int ctl, int gap, int meterWidth) noexcept;

/// Plugin que abre el nombre del canal (el acceso rápido a la pantalla de plugin): el último tocado si sigue en ese
/// canal; si no, el primero de la cadena. `nullopt` = el canal no existe o no tiene plugins (abre entonces la
/// biblioteca).
[[nodiscard]] std::optional<PluginId> pluginForQuickOpen(const RackState& rack, ChannelId channel,
                                                         std::optional<PluginId> lastTouched);

/// Memoria de la sesión de la app (no se guarda): el último plugin tocado de cada canal.
class LastTouchedPlugins
{
public:
    void touch(ChannelId channel, PluginId plugin);
    [[nodiscard]] std::optional<PluginId> lastFor(ChannelId channel) const;
    /// Olvida los canales que ya no existen y los plugins que ya no están en el canal que recordaban.
    void prune(const RackState& rack);
    /// Otra sesión (otro `session.id`: se cargó o se creó una): se olvida todo, aunque los ids numéricos se repitan.
    /// La primera llamada sólo anota la sesión.
    void syncSession(const std::string& sessionId);
    [[nodiscard]] std::size_t size() const noexcept
    {
        return last_.size();
    }

private:
    std::map<std::uint32_t, std::uint32_t> last_; ///< canal -> plugin
    std::string session_;                         ///< `session.id` con el que se anotó
};

// ---- WS-209 (c): columna izquierda (cadena en tarjetas) y regla de plegado de las dos columnas -------------------
/// Lo que pide el editor para verse a tamaño real: el mínimo si es redimensionable; si no, el natural. `known` = el
/// motor ya publicó su tamaño (tras el primer `editor.open` de ese tipo de plugin en la máquina).
struct EditorNeed
{
    bool known = false;
    int width = 0, height = 0;
};
[[nodiscard]] EditorNeed editorNeed(const EditorSizeInfo& size) noexcept;

enum class SideFold : std::uint8_t
{
    Expanded,
    Collapsed
};
enum class SideFoldReason : std::uint8_t
{
    None,        ///< desplegada (o plegada nunca por la regla)
    User,        ///< el usuario la plegó o desplegó a mano
    Auto,        ///< plegada sola porque el editor no cabe a tamaño real
    AutoFallback ///< plegada sola: sin `editorSize`, el motor publicó escala < 1 o recorte con todo desplegado
};
inline constexpr int kSideFoldHysteresisPx = 24;

struct SideFoldInput
{
    int bodyWidth = 0, bodyHeight = 0; ///< cuerpo bajo la fila: columnas + hueco
    PanelSideWidths widths;
    EditorNeed need;
    bool editorInHole = false;      ///< el cuerpo es el hueco de un editor (no lista, hoja, flotante ni rechazo)
    bool userCollapsedLeft = false; ///< preferencias guardadas
    bool userCollapsedRight = false;
    std::optional<SideFold> overrideLeft; ///< toque con ESTE plugin; se olvida al cambiar de plugin
    std::optional<SideFold> overrideRight;
    bool reducedWhileExpanded = false; ///< sin `need`: el motor publicó scale < 1 o clipped con todo desplegado
    bool autoBeforeLeft = false;       ///< la decisión anterior para este plugin fue automática (histéresis)
    bool autoBeforeRight = false;
};
struct SideFoldDecision
{
    SideFold left = SideFold::Expanded;
    SideFold right = SideFold::Expanded;
    SideFoldReason leftReason = SideFoldReason::None;
    SideFoldReason rightReason = SideFoldReason::None;
    int leftWidth = 0, rightWidth = 0, holeWidth = 0; ///< anchos resultantes y ancho del hueco
    int stripWidth =
        0; ///< WS-214: ancho de la franja de entrada (0 = plegada con la cadena o sin franja); sin su `gap`
};
/// Orden: primero se pliega la izquierda; si con ella plegada el editor sigue sin caber en ancho, se recoge también la
/// derecha. La escala `s = min(1, bodyHeight / need.height)` que ya impone el alto manda: si decide el alto, plegar no
/// ayuda y no se pliega. Sin editor en el hueco nunca se pliega solo. Una preferencia o un toque del usuario manda
/// sobre la regla automática de su columna. Pura: depende sólo de la geometría, así que no oscila.
[[nodiscard]] SideFoldDecision decideSideFold(const SideFoldInput& in) noexcept;

/// Una tarjeta de la columna (y su botón en la franja plegada), en orden de proceso.
struct SideCard
{
    PluginId plugin;
    std::string label, format, glyph;
    PluginFamily family = PluginFamily::Other;
    bool current = false, bypass = false, missing = false, inactive = false, floating = false;
    /// WS-220 (b): «Escuchar sin plugin» activa en este plugin: la tarjeta se pinta en BYP (`shownBypass()`), pero
    /// `bypass` es el guardado y las acciones actúan sobre él.
    bool listenBypass = false;
    [[nodiscard]] bool shownBypass() const noexcept
    {
        return bypass || listenBypass;
    }
    /// Lo que manda el interruptor ON/BYP al tocarlo: lo opuesto al bypass GUARDADO.
    [[nodiscard]] bool bypassTarget() const noexcept
    {
        return !bypass;
    }
    SlotThumbnail thumbnail;
    double latencyMs = -1.0;
};
[[nodiscard]] std::vector<SideCard> buildSideCards(const RackState& rack, PluginId current,
                                                   const std::vector<PluginId>& floating);
} // namespace backlinedsp::ui
