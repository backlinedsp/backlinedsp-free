#pragma once

// Lógica pura de la vista Rack (WS-031): proyección SessionModel -> RackState, operaciones sobre las cadenas y mapeo de
// las acciones del menú de un slot a comandos. Sin JUCE: se prueba con Catch2.

#include "backlinedsp/session/PluginPlacement.h"
#include "backlinedsp/session/SessionModel.h"
#include "backlinedsp/ui/rack/RackState.h"
#include "backlinedsp/ui/rack/ShowModePolicy.h"

#include <string>
#include <vector>

namespace backlinedsp::ui
{
// ---- Proyección ----------------------------------------------------------------------------------------------------

/// Latencia estimada de un plugin hasta que el motor la informe (WS-011). Determinista a partir del id.
float estimatedLatencyMs(const PluginModel& plugin) noexcept;

// WS-317 · HILOS. La biblioteca de textos (`i18n::tr`, `numberStyle` y, por tanto, todo `DesignText.h`) es de un solo
// hilo: el de la interfaz. La proyección del Rack se parte en dos para que el hilo de red de `ProtocolRackSource` no
// componga texto:
//   - `buildRackData`      DE CUALQUIER HILO, sin i18n: ids, números, enums y los nombres en bruto de la sesión.
//   - `composeRackTexts`   SÓLO EL HILO DE LA INTERFAZ: lo que se traduce o se formatea (motivo de la forma de un
//   canal,
//                          destino de un envío, rótulo de la key de un slot).
//   - `snapshotLines`      SÓLO EL HILO DE LA INTERFAZ: las líneas de la lista de un snapshot (bajo demanda).
//   - `buildRackState`     SÓLO EL HILO DE LA INTERFAZ: las dos primeras seguidas (lo usa el motor simulado).
// Una función nueva de este archivo que llegue a la biblioteca de textos, directa o indirectamente, va con las de la
// interfaz y se anota aquí.

/// DE CUALQUIER HILO, sin i18n. Construye el estado que pinta la vista, sin los textos que se componen con la
/// biblioteca de textos (`ChannelView::shapeReason`, `SendLine::text`, `SlotView::scBadge` quedan vacíos).
RackState buildRackData(const SessionModel& session, const EditionLimits& limits, const std::vector<ChannelId>& soloed,
                        bool showMode);

/// SÓLO EL HILO DE LA INTERFAZ. Completa los textos que `buildRackData` deja vacíos. `session` es la misma sesión con
/// la que se construyó `rack` (los canales y sus envíos van en el mismo orden). Idempotente.
void composeRackTexts(RackState& rack, const SessionModel& session);

/// SÓLO EL HILO DE LA INTERFAZ. `buildRackData` + `composeRackTexts`: el estado completo que pinta la vista.
RackState buildRackState(const SessionModel& session, const EditionLimits& limits, const std::vector<ChannelId>& soloed,
                         bool showMode);

/// SÓLO EL HILO DE LA INTERFAZ. Compone las líneas de `snapshot` con la posición y el nombre de los canales de
/// `state.channels` y la etiqueta de sus slots. Un canal o plugin que ya no existe se salta.
[[nodiscard]] SnapshotLines snapshotLines(const RackState& state, const SnapshotView& snapshot);

// ---- Cadenas -------------------------------------------------------------------------------------------------------

[[nodiscard]] ChannelModel* findChannel(SessionModel& session, ChannelId id);
[[nodiscard]] const ChannelModel* findChannel(const SessionModel& session, ChannelId id);
[[nodiscard]] PluginModel* findPlugin(SessionModel& session, PluginId id);
/// Canal cuya cadena contiene el plugin (nullptr si ninguno).
[[nodiscard]] ChannelModel* findChannelOfPlugin(SessionModel& session, PluginId id);

/// Mueve (dentro del canal o a otro). `gapIndex` = hueco 0..n de la cadena destino antes de quitar el slot; si el
/// origen está antes del hueco en la misma cadena, el índice final se ajusta. Mover a la misma posición devuelve
/// NoChange.
CommandResult movePluginInSession(SessionModel& session, PluginId plugin, ChannelId destination, int gapIndex);

/// Copia el plugin (nuevo id, mismo estado) en el hueco indicado. LimitReached si la copia pasaría `pluginInstances`.
CommandResult copyPluginInSession(SessionModel& session, const EditionLimits& limits, PluginId plugin,
                                  ChannelId destination, int gapIndex);

/// Añade un plugin nuevo (marcador de posición) al final de la cadena. LimitReached si pasa el límite.
CommandResult addPluginToSession(SessionModel& session, const EditionLimits& limits, ChannelId channel,
                                 const std::string& label);

/// WS-033: carga un plugin del catálogo en el hueco `gapIndex` (0..n) de la cadena del canal. NotFound si el canal no
/// existe, Invalid si el hueco no es válido, LimitReached si pasa el límite.
CommandResult addPluginToSession(SessionModel& session, const EditionLimits& limits, ChannelId channel,
                                 const PluginRef& plugin, int gapIndex, std::optional<int> sidechainChannels = {});

/// WS-203: como la anterior pero con la colocación de `plugin.load {place}` (WS-202): `After` o `ParallelWith`; sin
/// `place` y con el canal en forma libre (ramas) el plugin entra antes del fader. Hace lo mismo que el motor, con
/// `placePlugin`. NotFound si el canal o el nodo ancla no existen, Invalid si el ancla no sirve o el hueco no es
/// válido. Atómica.
CommandResult addPluginPlacedToSession(SessionModel& session, const EditionLimits& limits, ChannelId channel,
                                       const PluginRef& plugin, int gapIndex, const std::optional<PluginPlace>& place,
                                       std::optional<int> sidechainChannels = {});

/// Quita el plugin del canal, de la sesión y de los envíos que lo tenían de destino de key. Sus cables se resuelven
/// con `unlinkPlugin` (WS-202): puente en serie, ninguno si una rama hermana ya lleva la señal a la unión.
CommandResult removePluginFromSession(SessionModel& session, PluginId plugin);

// ---- Arrastrar y soltar --------------------------------------------------------------------------------------------

/// Hueco de inserción (0..slotCount) para una posición vertical `y` dentro de la cadena, con filas de `rowPitch` px.
[[nodiscard]] int gapIndexForY(int y, int rowPitch, int slotCount) noexcept;

/// Alto total de una cadena con `slotCount` slots más la fila "(+)" y, si los hay, una fila por envío (WS-044).
[[nodiscard]] int chainHeight(int slotCount, int rowHeight, int gap, int sendCount = 0) noexcept;

// ---- Menú de un slot -----------------------------------------------------------------------------------------------

enum class SlotAction
{
    Open,
    ToggleBypass,
    MoveUp,
    MoveDown,
    MoveToChannel,
    CopyToChannel,
    Replace,
    Remove,
    KeyFrom ///< WS-204: «Key desde…»; la vista abre la lista de canales (no hay comando que enviar hasta elegir)
};

struct SlotChoice
{
    SlotAction action = SlotAction::Open;
    ChannelId target; ///< sólo para MoveToChannel / CopyToChannel
};

/// Traduce la elección del menú (o del arrastre) a comandos de la fuente. Pura respecto a la UI.
CommandResult applySlotChoice(IRackSource& source, PluginId plugin, SlotChoice choice);

// ---- Textos de las barras ------------------------------------------------------------------------------------------

/// "4/4 canales · 5/5 plugins (Free)"; vacío si la edición no es Free.
std::string freeIndicatorText(const RackState& state);
/// "Cue 2: Canción 2" o "Sin cue".
std::string snapshotText(const RackState& state);
/// "48 kHz · 64" (tasa y buffer).
std::string rateText(const RackState& state);
/// "Latencia: 2.1 ms".
std::string latencyText(const RackState& state);

/// Texto en español de un resultado, para la barra de estado. Vacío si fue Ok.
std::string describeResult(CommandResult result);
} // namespace backlinedsp::ui
