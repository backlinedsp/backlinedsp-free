#pragma once

#include "backlinedsp/ui/PluginCard.h"
#include "backlinedsp/ui/rack/RackState.h"

namespace backlinedsp::ui
{
/// Lo que la tira sabe de una tarjeta además de su `SlotView` (WS-073).
struct CardContext
{
    PluginFamily family = PluginFamily::Other;
    int position = 0;       ///< base 1; 0 = no se enseña (sólo con tarjetas ocultas)
    bool sanitized = false; ///< `SanitizeTracker`: el contador de bloques NaN acaba de subir
    juce::Image thumbnail;  ///< nula = inicial (preferencia «Miniaturas en el rack» = No, o aún sin imagen)
    bool open = false;      ///< lleva el mini-panel desplegado
    CardForm form = CardForm::Full;
    bool showMode = false;
    bool floating = false;  ///< WS-113: el plugin tiene una ventana flotante abierta (indicador en la tarjeta)
    bool panicOver = false; ///< WS-179 (b): esa ventana está a la vista sobre PÁNICO, SHOW o los cues (hecho derivado)
    bool panicHidden = false;     ///< WS-179 (b): esa ventana se ocultó por tapar PÁNICO, SHOW o los cues (ojo en rojo)
    bool nameOpensScreen = false; ///< ronda 3: el mini-panel no cabe, el toque en el nombre abre la pantalla
    bool eye = true;              ///< WS-155: la tarjeta lleva el ojo (false = sin ojo, p. ej. la galería)
    bool editorKnown = false;     ///< WS-155: ya se sabe si el plugin tiene editor propio
    bool hasEditor = true;        ///< WS-155: sólo vale con `editorKnown`
};

/// Modelo de la tarjeta para un slot real. Pura (sin componente), para probarla sin pintar.
[[nodiscard]] PluginCardModel makeCardModel(const SlotView& slot, const CardContext& context);

/// `PluginCard` conectada a un slot del rack (WS-073): pone el modelo desde `SlotView` y manda el bypass al motor por
/// `IRackSource::setBypass`. Los gestos de abrir (mini-panel), pantalla de plugin y menú los cablea quien la usa
/// (`CardZone`). @thread main
class PluginCardView : public PluginCard
{
public:
    explicit PluginCardView(IRackSource& source);

    void setSlot(const SlotView& slot, const CardContext& context);
    [[nodiscard]] PluginId plugin() const noexcept
    {
        return plugin_;
    }
    /// Último resultado de `setBypass` (para que la tira avise de un rechazo en SHOW u otro).
    std::function<void(CommandResult)> onBypassResult;

private:
    IRackSource& source_;
    PluginId plugin_;
};
} // namespace backlinedsp::ui
