// Comandos que el modo SHOW bloquea. Espeja core/src/engine/ShowMode.h (la política del motor, que responde
// `show.locked`) y core/ui/include/backlinedsp/ui/rack/ShowModePolicy.h (la de la UI de escritorio, que los atenúa):
// routing, carga de plugins, canales, dispositivo, control externo y borrado o actualización de snapshots. Los
// controles continuos (parámetros, bypass, mute, ganancias, recall, guardar un snapshot nuevo) siguen operativos.
// Las tres listas se prueban contra la lista común core/tests/fixtures/show-policy-parity.json (tests/showpolicy.test.ts
// aquí; ShowMode.h y ShowModePolicy.h en C++): un comando nuevo entra a la vez en las tres y en ese archivo.

const LOCKED_TYPES: ReadonlySet<string> = new Set([
  'plugin.load',
  'plugin.remove',
  'plugin.move',
  'plugin.replace',
  'channel.add',
  'channel.addBus',
  'channel.remove',
  'channel.move', // WS-135
  'audio.setDevice',
  'snapshot.update',
  'snapshot.delete',
  'routing.connect',
  'routing.disconnect',
  'routing.addNode',
  'routing.removeNode',
  'routing.toLinear',
  'send.add',
  'send.remove',
  'chain.importRfx',
  // WS-114 (b), ADR-0012 invariante 1: lo que faltaba respecto de core/src/engine/ShowMode.h. Copiar un plugin carga
  // plugins; el presupuesto de latencia es configuración de la sesión; el control externo (dispositivo MIDI, OSC,
  // mapa de bindings y aprender) no cambia durante un show; la medida de loopback emite un impulso por una salida.
  'plugin.copy',
  'session.set',
  'control.setDevice',
  'control.setOsc',
  'control.learn.start',
  'control.binding.add',
  'control.binding.update',
  'control.binding.remove',
  'audio.loopback.start',
  // WS-127: la tecla de un snapshot y cambiar toda la sesión (nueva o cargada) tampoco cambian durante un show
  'snapshot.setKeyTrigger',
  'session.new',
  'session.load',
  // WS-249 (a): volver a la versión guardada carga otra sesión (las recientes sólo tocan la lista y siguen libres)
  'session.revert',
  // WS-252 (E5): quitar la escucha es cambiar su salida (`listen.set` sólo con `point` o `gainDb` sigue operativo)
  'listen.clear'
]);

/** ¿Rechaza el motor este comando con `show.locked` si el modo SHOW está activo? */
export function isLockedByShowMode(type: string, data: Record<string, unknown> = {}): boolean {
  if (LOCKED_TYPES.has(type)) return true;
  // Asignar entradas o salidas físicas es routing; nombre, color, ganancia y mute no.
  if (type === 'channel.set') return data.in !== undefined || data.out !== undefined;
  // La ganancia y el mute de un envío son control continuo; pre/post y el destino (`to`, WS-161) cambian el grafo.
  if (type === 'send.set') return data.pre !== undefined || data.to !== undefined;
  // WS-252 (E5): la salida de la escucha (`out`) no cambia en directo; el punto PFL/AFL y el nivel sí.
  if (type === 'listen.set') return data.out !== undefined;
  return false;
}

export const LOCKED_COMMAND_TYPES: readonly string[] = [...LOCKED_TYPES];
