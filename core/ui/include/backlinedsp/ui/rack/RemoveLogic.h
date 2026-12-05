#pragma once

// WS-090: quitar un bus o un canal (WS-197: cualquiera, también el último) desde la app (Rack y Cadena). Lógica pura,
// sin JUCE: decide si se puede, qué se llevaría consigo `channel.remove` y qué textos enseñan los dos sitios.

#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <string>
#include <vector>

namespace backlinedsp::ui
{
enum class RemoveBlock
{
    None,
    NotFound, ///< el canal ya no existe
    ShowMode, ///< el modo SHOW bloquea `channel.remove`
};

struct RemovePlan
{
    ChannelId channel;
    bool bus = false;
    std::string name;
    RemoveBlock block = RemoveBlock::NotFound;
    std::string actionText;    ///< "Quitar bus" o "Quitar canal"
    std::string blockReason;   ///< vacío si se puede; si no, la explicación para el usuario
    bool needsConfirm = false; ///< se lleva envíos, cables key o plugins: pedir confirmación
    int sendCount = 0;
    int keyCount = 0;
    int pluginCount = 0;
    std::string confirmTitle;  ///< "¿Quitar el bus Bus 5?"
    std::string confirmDetail; ///< "3 envíos de Voz, Voz y Bajo se quitarán." (vacío si no hay nada que avisar)
    std::string doneText;      ///< "Bus quitado" / "Canal quitado"
    // --- WS-166 (b): quién sale por el bus (un grupo) y a dónde pasa al quitarlo (D8, regla del motor WS-164) ---
    int outCount = 0; ///< canales que salen por este bus (`outBus` = este canal)
    std::string
        outHeirs; ///< «Sal 1-2», «6 Batería» o «6 Batería + Sal 1-2»: a dónde pasan; vacío si ninguno o sin destino

    [[nodiscard]] bool allowed() const noexcept
    {
        return block == RemoveBlock::None;
    }
};

/// "A", "A y B", "A, B y C". Repite los nombres tal cual vienen (dos envíos de un mismo canal salen dos veces).
[[nodiscard]] std::string joinNames(const std::vector<std::string>& names);

/// WS-166 (b): quitar un bus que es el grupo de otros canales avisa («Salen por él: 3 Bombo, 4 Caja; pasarán a Sal
/// 1-2»): esos canales siguen por donde salía el bus (su propio grupo y, si ellos no tenían salida física, las del
/// bus).
[[nodiscard]] RemovePlan planChannelRemoval(const RackState& rack, ChannelId channel);

/// Entradas del panel de confirmación: "remove-confirm" (Quitar) y "remove-keep" (Mantener).
[[nodiscard]] std::vector<ChoiceEntry> removeConfirmEntries(const RemovePlan& plan);

/// Entrada única del menú "..." de una tira del Rack: "remove-channel". Atenuada si el plan no se puede ejecutar.
[[nodiscard]] std::vector<ChoiceEntry> channelMenuEntries(const RemovePlan& plan);

/// Canal al que vuelve la Cadena tras quitar `removed`: el anterior en el Rack, o el siguiente si era el primero;
/// ChannelId{} si no queda ninguno.
[[nodiscard]] ChannelId channelAfterRemoval(const RackState& rack, ChannelId removed);
} // namespace backlinedsp::ui
