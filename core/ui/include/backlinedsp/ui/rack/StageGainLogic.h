#pragma once

// WS-211 (c) y WS-214: lógica pura de la ganancia de entrada del canal (como el INPUT de SuperRack): rango de −24 a
// +12 dB (WS-229 b; antes +24) en pasos de 0,1, cifra, texto tecleado, si se enseñan los mandos y cómo se manda (franja
// de la pantalla de plugin y fila de la Cadena). La de salida de la cadena es el fader del canal: WS-214 la quitó de la
// interfaz y WS-215 del motor, la sesión y el protocolo. Sin JUCE.

#include "backlinedsp/ui/MeterScale.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <optional>
#include <string>

namespace backlinedsp::ui
{
/// Qué ganancia es: la de antes del primer plugin (WS-215: la única; la de después del último se retiró).
enum class StageGain : std::uint8_t
{
    Input
};

/// Redondea a pasos de 0,1 dB y satura a [−24, +12]. NaN = 0. Nunca da −0.
[[nodiscard]] float snapStageDb(float db) noexcept;

/// La cifra: «+6,0», «−2,5», «0,0» (coma decimal, menos tipográfico, sin unidad).
[[nodiscard]] std::string formatStageGain(float db);
/// Con unidad, para la ayuda y los nombres accesibles: «+6,0 dB».
[[nodiscard]] std::string formatStageGainUnit(float db);

/// Lo que se teclea en «Ganancia (dB)»: «6», «+6,5», «-2.5», «−3 dB». Sin «−∞» (esta ganancia no se silencia). Fuera de
/// [−24, +12] o ilegible = `nullopt` (el panel enseña `stageGainEntryHelp`). El resultado ya va a pasos de 0,1.
[[nodiscard]] std::optional<float> parseStageGainText(const std::string& text);
[[nodiscard]] std::string stageGainEntryHelp();

/// ¿Se enseñan los mandos de ganancia de este canal? Sólo si el motor publica las claves.
[[nodiscard]] bool stageGainsShown(const ChannelView& channel) noexcept;
/// Manda la ganancia por la fuente: redondea a 0,1 dB y satura. El resultado de la orden tal cual (NoChange si ya
/// valía eso; las ganancias de etapa son mezcla y valen con SHOW).
CommandResult applyStageGain(IRackSource& source, ChannelId channel, StageGain which, float db);
} // namespace backlinedsp::ui
