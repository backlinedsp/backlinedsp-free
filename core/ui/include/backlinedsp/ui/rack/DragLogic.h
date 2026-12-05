#pragma once

// WS-076: arrastrar y soltar en el rack. Lógica pura, sin JUCE: dónde cae un arrastre dentro de una tira, qué hace
// (mover, copiar o reemplazar) y si se puede, el teclado equivalente y la pila de deshacer de una entrada.

#include "backlinedsp/ui/rack/RackState.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
/// Una tarjeta visible de la zona: el índice de su slot en la cadena y su rango vertical (coordenadas de la zona).
struct CardSpan
{
    int slotIndex = 0;
    int top = 0;
    int bottom = 0;
};

enum class DropKind : std::uint8_t
{
    None,
    Gap, ///< entre tarjetas: `index` = hueco 0..n de la cadena
    Card ///< encima de una tarjeta: `index` = índice de su slot (reemplazar)
};

struct DropTarget
{
    DropKind kind = DropKind::None;
    int index = 0;
    friend constexpr bool operator==(const DropTarget&, const DropTarget&) = default;
};

/// Dónde cae la posición vertical `y`. El cuarto superior de una tarjeta es el hueco anterior, el cuarto inferior el
/// siguiente y la mitad central la tarjeta (reemplazar). Antes de la primera: hueco de la primera visible; tras la
/// última o bajo «+N más»: el final de la cadena (`slotCount`). Entre tarjetas: el hueco que las separa.
[[nodiscard]] DropTarget dropTargetForY(int y, std::span<const CardSpan> cards, int slotCount) noexcept;

enum class DropAction : std::uint8_t
{
    None,
    Move,
    Copy,
    Replace,
    Add ///< WS-078: un plugin de la biblioteca cae en un hueco (`plugin.add`)
};

struct DropInput
{
    bool showMode = false;
    bool copyModifier = false; ///< Ctrl, Cmd o Alt al soltar
    PluginId plugin;           ///< el que se arrastra
    ChannelId from;
    int fromIndex = 0;
    bool fromEditable = true; ///< el canal origen es una cadena lineal
    ChannelId to;
    bool toEditable = true; ///< el canal destino es una cadena lineal
    bool toActive = true;   ///< el canal destino no está por encima del límite de la edición
    DropTarget target;
    PluginId targetPlugin; ///< con `DropKind::Card`
    bool sameRef = false;  ///< arrastrado y destino son el mismo plugin del catálogo (reemplazar no cambiaría nada)
    int pluginsUsed = 0;
    int pluginsMax = 0; ///< `EditionLimits::kUnlimited` = sin tope
    std::string draggedName;
    std::string targetName;
    // WS-078: el origen es una tarjeta de la biblioteca (no hay slot de origen: `plugin`, `from` y `fromIndex` no
    // cuentan). Añadir en un hueco, o reemplazar encima de una tarjeta.
    bool fromLibrary = false;
    bool budgetExceeded = false; ///< insertarlo superaría el presupuesto de latencia del canal destino
    std::string budgetReason;    ///< motivo para el «No permitido» (UTF-8)
};

struct DropDecision
{
    DropAction action = DropAction::None;
    bool valid = false;      ///< se puede ejecutar
    bool noop = false;       ///< soltar en el mismo sitio: no pasa nada y no es un error
    bool confirm = false;    ///< reemplazar pide confirmación en línea
    int gap = 0;             ///< hueco de destino (mover y copiar)
    std::string hint;        ///< lo que va a pasar («Mover aquí», «Copiar aquí», «Reemplazar»); UTF-8
    std::string reason;      ///< motivo si no es válido; UTF-8
    std::string confirmText; ///< «¿Sustituir X por Y?» para reemplazar
};

[[nodiscard]] DropDecision decideDrop(const DropInput& in);

/// Texto de «Límite de la edición» con el uso; UTF-8.
[[nodiscard]] std::string pluginLimitReason(int used, int max);

// ---- Deshacer (una entrada) -----------------------------------------------------------------------------------------

enum class UndoKind : std::uint8_t
{
    None,
    Move,     ///< devolver `plugin` a `channel`, posición final `index`
    Copy,     ///< quitar la copia que apareció en `channel` y no estaba en `before`
    CopyChain ///< WS-083: quitar todos los plugins que aparecieron en `channel` y no estaban en `before`
};

struct RackUndo
{
    UndoKind kind = UndoKind::None;
    PluginId plugin;              ///< Move: el plugin movido
    ChannelId channel;            ///< Move: canal de origen. Copy: canal donde se copió
    int index = 0;                ///< Move: posición de origen
    std::vector<PluginId> before; ///< Copy: todos los plugins del rack antes de copiar
    std::string label;            ///< nombre del plugin, para el texto (CopyChain: el del canal)
    int count = 0;                ///< CopyChain: cuántos plugins se copiaron

    [[nodiscard]] bool empty() const noexcept
    {
        return kind == UndoKind::None;
    }
};

/// Todos los plugins del rack (en cualquier canal).
[[nodiscard]] std::vector<PluginId> allPluginIds(const RackState& state);
/// Hueco para `plugin.move` que deja el plugin en la posición final `finalIndex` del canal `channel`.
[[nodiscard]] int gapToRestore(const RackState& state, PluginId plugin, ChannelId channel, int finalIndex);
/// Texto del elemento de deshacer («Deshacer: mover «EQ voz»»); vacío si no hay nada.
[[nodiscard]] std::string undoLabel(const RackUndo& undo);

struct UndoPlan
{
    bool possible = false;
    UndoKind kind = UndoKind::None;
    PluginId plugin;               ///< Move: el que vuelve. Copy: la copia que se quita
    std::vector<PluginId> plugins; ///< CopyChain: las copias que se quitan, en orden
    ChannelId channel;             ///< Move: destino
    int gap = 0;                   ///< Move: hueco
    std::string reason;            ///< si no es posible; UTF-8
};
/// Comprueba contra el estado actual si se puede deshacer y con qué comando.
[[nodiscard]] UndoPlan planUndo(const RackState& state, const RackUndo& undo);

// ---- Teclado equivalente --------------------------------------------------------------------------------------------

enum class MoveDir : std::uint8_t
{
    Up,        ///< Ctrl+↑
    Down,      ///< Ctrl+↓
    PrevStrip, ///< Ctrl+←
    NextStrip  ///< Ctrl+→
};

struct KeyMovePlan
{
    bool valid = false;
    ChannelId to;
    int gap = 0;
    std::string reason; ///< UTF-8; también «Ya es el primero»
};
[[nodiscard]] KeyMovePlan planKeyboardMove(const RackState& state, PluginId plugin, MoveDir dir);
} // namespace backlinedsp::ui
