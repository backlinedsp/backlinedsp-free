#pragma once

// Controles que main publica en el grafo cuando un canal sale a un bus (`outBus`) o un envío toma la señal de un punto
// intermedio (`sends[].from`): WS-164, ADR-0013 decisiones 6 y 8 (D2 y D4). Funciones puras sobre el modelo de sesión;
// las usa AudioHost (controles y plan de recall) y, en WS-166, el motor simulado de la interfaz. No tocan el audio: el
// hilo de audio sigue la misma rampa de siempre hacia el valor que main publica.

#include "backlinedsp/Ids.h"
#include "backlinedsp/graph/Rack.h"
#include "backlinedsp/session/SessionModel.h"

#include <span>
#include <vector>

namespace backlinedsp
{
/// ¿El envío toma de un punto intermedio del canal (su entrada, un plugin o un nodo)? `from` sin valor, `Pre` o `Trim`
/// es la toma clásica. @thread any @owner valor @blocking no
[[nodiscard]] bool hasIntermediateTap(const SendModel& send) noexcept;

/// ¿El envío sigue el fader, el mute y el solo del canal sin pasar por su trim? Sí si tiene toma intermedia y no es
/// pre-fader (`pre == false`): main le publica la ganancia combinada (effectiveSendControl). @thread any @owner valor
/// @blocking no
[[nodiscard]] bool followsChannelFader(const SendModel& send) noexcept;

/// Control que main publica para un envío. Con toma intermedia y `pre == false` (followsChannelFader): ganancia = la
/// del envío + la del canal en dB (silencio si cualquiera de las dos está en el fondo de las ganancias de host, −60 dB)
/// y mute = el del envío o el efectivo del canal (`channelEffective` ya lleva el mute por solo), con
/// `followsChannel = true`: el grafo publica esa suma con el tope de dos controles en serie (+12 dB), lo que da un
/// envío clásico post con los mismos mandos. Límite conocido: la suma por debajo del fondo (−60 dB) calla, cuando en
/// serie sonaría muy baja (p. ej. −65 dB). En cualquier otro caso, sólo el del envío (como hasta WS-164), con el tope
/// de un control (+6 dB, WS-188). @thread main @owner valor @blocking no
[[nodiscard]] SendControl effectiveSendControl(const SendModel& send, const ChannelControl& channelEffective) noexcept;

/// Solo efectivo: los canales de `soloed` más, por cada bus en `soloed`, los canales cuya salida llega a él por
/// `outBus`, en cadena (Bombo -> Batería -> Máster: el solo de Máster incluye Batería y Bombo). En el orden de la
/// sesión, y al final lo pedido que no está en ella; vacío si `soloed` está vacío. Un `outBus` hacia algo que no es un
/// bus de la sesión no cuenta, y un bucle (sesión dañada) no cuelga: cada cadena se sigue como mucho tantos pasos como
/// canales. El solo de un bus que sólo recibe envíos queda como siempre (sus fuentes se silencian). @thread main @owner
/// devuelve una copia @blocking no (asigna)
[[nodiscard]] std::vector<ChannelId> effectiveSolo(const SessionModel& session, std::span<const ChannelId> soloed);
} // namespace backlinedsp
