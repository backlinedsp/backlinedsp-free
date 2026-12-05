#pragma once

// Transiciones entre dos planes (ADR-0006 §5, anexo A `markTransition` y anexo I). En el bloque de escenificación el
// audio compara las identidades locales ordenadas del plan vivo y del entrante y decide qué conexiones se funden: de
// salida en ese bloque (plan viejo) y de entrada en el primero del nuevo. Sólo se funde en la frontera del cambio; lo
// que no cambia sigue bit a bit. No es API pública.

#include "graph/CompiledGraph.h"

namespace backlinedsp::graph_detail
{
/// Marca en `old.edgeFade` lo que se funde de salida en este bloque y en `neu.edgeFade` lo que se funde de entrada en
/// el primer bloque de `neu`. Reglas:
///  - Nodos: se emparejan por identidad local (stepKept, stepPeer).
///  - Conexiones con la misma identidad de contenido en los dos planes: si usan la misma línea con el mismo retardo,
///    nada. Misma línea y otro retardo: se funde la lectura (salida en `old`, entrada en `neu`); la escritura sigue y
///    el contenido de la línea es continuo. Otra línea (o una sola de las dos la tiene): `old` funde lo que entrega y
///    `neu` funde escritura y lectura (la línea nueva empieza vacía).
///  - Conexión que sólo está en `old` (u -> v): se funde si v sigue, si v es una PhysicalOutput o si v es un Plugin con
///    latencia (su búfer interno acaba fundido y puede volver sin clic). Si no, v desaparece y se funde en sus salidas.
///  - Conexión que sólo está en `neu` (u -> v): se funde salvo que u "suba desde cero": u es nuevo, tiene entrada Main,
///    no es una PhysicalInput y, si es un Plugin, no ha procesado desde su prepare(). Entonces sus entradas ya llegan
///    fundidas y su salida también, con su latencia (sin fundidos encadenados en una cadena insertada).
///  - Plugin que sigue y cuyo seco del bypass se mueve (otra latencia compilada u otra línea) con el bypass sonando:
///    se funde la escritura de sus salidas en los dos planes (también la de su línea de toma, si la tiene).
///  - Tomas (conexiones hacia un Send que llevan su retardo, anexo F): leen la línea de toma de su origen. Dos tomas
///  con
///    la misma identidad sólo funden la lectura si cambia el retardo. La línea de toma del plan entrante es la misma
///    que en el vivo (sigue), otra del mismo nodo (creció: hereda el historial, ver copyTapHistory) o una nueva de un
///    nodo que no sube desde cero (se funde su escritura, por paso: stepFade).
///  - Pánico en la entrada del canal (WS-050 c): con el cruce de un pre sonando, si cambia el retardo o la línea de su
///    seco, o el canal gana o pierde el cruce, se funden las salidas del pre en los dos planes. La línea del seco de
///    una entrada que creció hereda el historial (panicCopyFrom, ver copyTapHistory); una nueva funde su escritura
///    (kFadePanicWrite).
/// O(V + E), sin asignar. @thread audio @owner escribe el estado de transición de los dos planes @blocking rt
void markTransition(CompiledGraph& old, CompiledGraph& neu) noexcept;

/// Copia a cada línea de toma de `neu` que creció el historial de la del mismo nodo en el plan vivo (lo que marcó
/// markTransition en tapCopyFrom), y lo mismo con las líneas del seco del pánico (panicCopyFrom, WS-050 c). Se llama al
/// acabar el último bloque del fundido de salida: el vivo ya no escribe la vieja y `neu` aún no escribe la nueva.
/// O(capacidad de las líneas copiadas), sin asignar.
/// @thread audio @owner escribe las líneas de toma de `neu` @blocking rt
void copyTapHistory(CompiledGraph& neu) noexcept;

/// Primer plan sin anterior (arranque o adoptWhileStopped): todo es nuevo y se funde de entrada con la regla de
/// markTransition() (las fuentes y lo que no sube desde cero). @thread audio @owner escribe el estado de transición
/// @blocking rt
void markInitial(CompiledGraph& graph) noexcept;
} // namespace backlinedsp::graph_detail
