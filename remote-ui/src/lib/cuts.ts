// WS-153 (fase c): cortes de audio (xruns) explicados en lenguaje de técnico de sonido. Espeja
// core/ui/include/backlinedsp/ui/rack/CutsModel.h y core/ui/src/rack/CutsLogic.cpp (el escritorio): mismos rótulos, mismo
// número, mismas causas y la misma tabla de consejos causa × dispositivo; la lista común
// core/tests/fixtures/ws153-cuts-advice-parity.json la leen los dos lados. Textos de la especificación de WS-159.
// Puro: sin DOM ni red.

import { formatNumber } from './format';

export type CutKind = 'overload' | 'late' | 'driver' | 'startup' | 'interruption';
export type Cause = 'overload' | 'late' | 'driver';
export type SinceReason = 'open' | 'user' | 'deviceRestored';
export type CounterLook = 'zero' | 'old' | 'recent';
export type BackendKind = 'unknown' | 'windowsShared' | 'windowsExclusive' | 'asio' | 'directSound' | 'coreAudio';

/** El último corte (`engine.audio.xruns.last`). */
export interface CutEntryView {
  seq: number;
  kind: CutKind;
  source: string;
  valueMs: number;
  periodMs: number;
  /** < 0 = no se sabe. */
  msSinceStreamStart: number;
  driverXruns: number;
  /** Reloj del motor (el de `pong.clockMs`). */
  atMs: number;
  wallTimeMs: number;
  wallTime: string;
}

export interface CutsSinceView {
  wallTimeMs: number;
  wallTime: string;
  reason: SinceReason;
}

export interface CutsView {
  /** El motor publica `engine.audio.xruns` (con uno anterior sólo hay `total`). */
  known: boolean;
  total: number;
  overload: number;
  late: number;
  driver: number;
  startup: number;
  interruptions: number;
  since: CutsSinceView | null;
  last: CutEntryView | null;
  lastSeq: number;
}

/** La barra pasa a gris con 0, a aviso sin relleno con cortes antiguos y a relleno si el último fue hace menos de 60 s. */
export const RECENT_MS = 60_000;
export const BAR_CAP = 999_999;
/** Con menos de 3 cortes el consejo es «observa». */
export const MIN_CUTS_FOR_ADVICE = 3;

function num(value: unknown, fallback = 0): number {
  return typeof value === 'number' && Number.isFinite(value) ? value : fallback;
}

function count(value: unknown): number {
  return Math.max(0, Math.round(num(value)));
}

function str(value: unknown): string {
  return typeof value === 'string' ? value : '';
}

const KINDS: readonly CutKind[] = ['overload', 'late', 'driver', 'startup', 'interruption'];

function entryView(raw: unknown): CutEntryView | null {
  if (!raw || typeof raw !== 'object') return null;
  const entry = raw as Record<string, unknown>;
  if (entry.type !== 'cut') return null;
  const kind = KINDS.includes(entry.kind as CutKind) ? (entry.kind as CutKind) : 'overload';
  return {
    seq: count(entry.seq),
    kind,
    source: str(entry.source),
    valueMs: Math.max(0, num(entry.valueMs)),
    periodMs: Math.max(0, num(entry.periodMs)),
    msSinceStreamStart: num(entry.msSinceStreamStart, -1),
    driverXruns: count(entry.driverXruns),
    atMs: num(entry.atMs),
    wallTimeMs: num(entry.wallTimeMs),
    wallTime: str(entry.wallTime)
  };
}

function sinceView(raw: unknown): CutsSinceView | null {
  if (!raw || typeof raw !== 'object') return null;
  const since = raw as Record<string, unknown>;
  const reason = since.reason === 'user' ? 'user' : since.reason === 'deviceRestored' ? 'deviceRestored' : 'open';
  return { wallTimeMs: num(since.wallTimeMs), wallTime: str(since.wallTime), reason };
}

/**
 * Los cortes de `engine.audio` ya interpretados. `total` sigue la misma regla que `xrunCount` de projection.ts (que
 * espeja `projectedXruns` del escritorio): con un motor anterior sólo hay total y el desglose, desde y último quedan a 0.
 */
export function cutsView(audio: Record<string, unknown> | undefined, total: number): CutsView {
  const raw = audio && typeof audio === 'object' ? audio.xruns : undefined;
  if (raw && typeof raw === 'object' && typeof (raw as Record<string, unknown>).total === 'number') {
    const x = raw as Record<string, unknown>;
    return {
      known: true,
      total,
      overload: count(x.overload),
      late: count(x.late),
      driver: count(x.driver),
      startup: count(x.startup),
      interruptions: count(x.interruptions),
      since: sinceView(x.since),
      last: entryView(x.last),
      lastSeq: count(x.lastSeq)
    };
  }
  return { known: false, total, overload: 0, late: 0, driver: 0, startup: 0, interruptions: 0, since: null, last: null, lastSeq: 0 };
}

export const EMPTY_CUTS: CutsView = cutsView(undefined, 0);

// ---- Barra ----------------------------------------------------------------------------------------------------------

/** «0 cortes», «1 corte», «3 cortes» (tope visual 999999). */
export function counterText(total: number): string {
  const n = Math.min(Math.max(0, Math.round(total)), BAR_CAP);
  return `${n} ${n === 1 ? 'corte' : 'cortes'}`;
}

export function countsInTotal(kind: CutKind): boolean {
  return kind === 'overload' || kind === 'late' || kind === 'driver';
}

/**
 * Hace cuánto fue el último corte en ms: con el reloj del motor (el último `pong` y el tiempo local desde entonces), que
 * no depende de la hora del navegador; sin él, con la hora de pared. null = no hay último corte.
 */
export function lastAgeMs(
  cuts: CutsView,
  nowLocalMs: number,
  clock: { clockMs: number; atMs: number } | null
): number | null {
  const last = cuts.last;
  if (!last) return null;
  if (clock !== null && clock.clockMs > 0 && last.atMs > 0) return clock.clockMs + Math.max(0, nowLocalMs - clock.atMs) - last.atMs;
  return nowLocalMs - last.wallTimeMs;
}

/** `ageMs` = `lastAgeMs`: un reloj algo adelantado (negativo) cuenta como «ahora». */
export function counterLook(cuts: CutsView, ageMs: number | null): CounterLook {
  if (cuts.total === 0) return 'zero';
  if (cuts.last && countsInTotal(cuts.last.kind) && ageMs !== null && ageMs >= -RECENT_MS && ageMs < RECENT_MS) return 'recent';
  return 'old';
}

/** Con el audio cerrado y sin cortes no hay medida: el contador no se pinta. */
export function counterVisible(audioState: string | undefined, total: number): boolean {
  return (audioState !== undefined && audioState !== 'closed') || total > 0;
}

export function counterAccessibleName(total: number, open: boolean): string {
  const n = Math.min(Math.max(0, Math.round(total)), BAR_CAP);
  return `${n} ${n === 1 ? 'corte' : 'cortes'} de audio. ${open ? 'Cerrar' : 'Abrir'} el panel de cortes`;
}

// ---- Tiempo ---------------------------------------------------------------------------------------------------------

/** «hace 12 s» (< 60), «hace 4 min», «hace 2 h»; un reloj adelantado (negativo) da «hace 0 s». */
export function agoText(deltaMs: number): string {
  const seconds = Math.max(0, Math.trunc(deltaMs / 1000));
  if (seconds < 60) return `hace ${seconds} s`;
  const minutes = Math.trunc(seconds / 60);
  if (minutes < 60) return `hace ${minutes} min`;
  return `hace ${Math.trunc(minutes / 60)} h`;
}

/** «45 s», «3 min 40 s», «2 h 5 min». */
export function durationText(ms: number): string {
  const total = Math.round(Math.max(0, ms) / 1000);
  if (total < 60) return `${total} s`;
  if (total < 3600) {
    const m = Math.trunc(total / 60);
    const s = total % 60;
    return `${m} min${s !== 0 ? ` ${s} s` : ''}`;
  }
  const h = Math.trunc(total / 3600);
  const m = Math.trunc((total % 3600) / 60);
  return `${h} h${m !== 0 ? ` ${m} min` : ''}`;
}

/** «21:07» o «21:07:42» de la hora local legible del motor («2026-11-12T21:07:44.123+01:00»); vacío si no se lee. */
export function clockOf(wallTime: string, seconds = false): string {
  const t = wallTime.indexOf('T');
  const pattern = seconds ? /(\d\d:\d\d:\d\d)/ : /(\d\d:\d\d)/;
  const tail = t >= 0 ? wallTime.slice(t + 1) : wallTime;
  const m = pattern.exec(tail);
  return m ? m[1] : '';
}

function ms(value: number): string {
  return `${formatNumber(value, 1).replace(/,0$/, '')} ms`;
}

// ---- Resumen --------------------------------------------------------------------------------------------------------

export function sinceText(since: CutsSinceView): string {
  const hhmm = clockOf(since.wallTime);
  const at = hhmm ? `, a las ${hhmm}` : '';
  switch (since.reason) {
    case 'user':
      return `desde que lo pusiste a cero${at}`;
    case 'deviceRestored':
      return `desde que volvió la tarjeta de sonido${at}`;
    default:
      return `desde que se abrió el audio${at}`;
  }
}

export function emptyText(since: CutsSinceView | null): string {
  const hhmm = since ? clockOf(since.wallTime) : '';
  return hhmm ? `Sin cortes de audio desde las ${hhmm}. Todo bien.` : 'Sin cortes de audio. Todo bien.';
}

/** «Poner a cero» está disponible salvo que ya esté a cero tras ponerlo a cero el usuario (nada que reiniciar). */
export function resetEnabled(cuts: CutsView): boolean {
  if (!cuts.known) return cuts.total > 0;
  return !(cuts.total === 0 && cuts.since !== null && cuts.since.reason === 'user');
}

export function resetDoneText(hhmm: string): string {
  return hhmm ? `Contador a cero · ${hhmm}` : 'Contador a cero';
}

// ---- Causas ---------------------------------------------------------------------------------------------------------

export const CAUSES: readonly Cause[] = ['overload', 'late', 'driver'];

export function isMacBackend(backend: string): boolean {
  const b = backend.toLowerCase();
  return b.includes('coreaudio') || b.includes('core audio');
}

export function causeCount(cuts: CutsView, cause: Cause): number {
  return cause === 'overload' ? cuts.overload : cause === 'late' ? cuts.late : cuts.driver;
}

/** Las causas por número descendente (empate: overload, late, driver). */
export function rankedCauses(cuts: CutsView): Cause[] {
  return CAUSES.map((cause, index) => ({ cause, index }))
    .sort((a, b) => causeCount(cuts, b.cause) - causeCount(cuts, a.cause) || a.index - b.index)
    .map((item) => item.cause);
}

/** La causa más frecuente (empate: overload, luego late); null con total 0. */
export function dominantCause(cuts: CutsView): Cause | null {
  if (cuts.total === 0 || cuts.overload + cuts.late + cuts.driver === 0) return null;
  let best: Cause = 'overload';
  for (const cause of ['late', 'driver'] as const) if (causeCount(cuts, cause) > causeCount(cuts, best)) best = cause;
  return best;
}

export function causeName(cause: Cause, mac: boolean): string {
  if (cause === 'overload') return 'El equipo tardó en procesar';
  if (cause === 'late') return mac ? 'El sistema llamó tarde al audio' : 'Windows llamó tarde al audio';
  return 'La tarjeta o su driver avisó de un corte';
}

export function causeSentence(cause: Cause): string {
  if (cause === 'overload') return 'Los plugins y el motor no terminaron a tiempo. Suele ser la CPU al límite o un plugin pesado.';
  if (cause === 'late') return 'El sistema tardó en atender a BacklineDSP. Suele ser otro programa, un driver o el ahorro de energía.';
  return 'La tarjeta de sonido avisó de que perdió datos. Revisa el cable, el puerto USB y el driver.';
}

export function kindName(kind: CutKind, mac: boolean): string {
  switch (kind) {
    case 'overload':
      return 'El equipo tardó en procesar';
    case 'late':
      return mac ? 'El sistema llamó tarde' : 'Windows llamó tarde';
    case 'driver':
      return 'La tarjeta avisó de un corte';
    case 'startup':
      return 'Al arrancar el audio';
    default:
      return 'Parón del sistema';
  }
}

export const STARTUP_SENTENCE = 'Es normal algún corte en los 2 primeros segundos tras abrir el dispositivo; no se cuentan.';
export const INTERRUPTION_SENTENCE = 'El equipo se paró más de 1 segundo (suspensión o bloqueo del sistema). No es un fallo de la mesa.';
export const OLD_ENGINE_TEXT = 'Este motor no distingue la causa de los cortes. Actualiza BacklineDSP para ver el desglose y el historial.';
export const NOT_COUNTED_NOTE = 'Los cortes de los primeros 2 s y los parones del sistema no se suman aquí (ver abajo).';

// ---- Último corte ---------------------------------------------------------------------------------------------------

/** «Último: hace 12 s · Windows llamó tarde · 23 ms»; sin ms en `driver`; «(no cuenta)» en arranque e interrupción. */
export function lastText(entry: CutEntryView, ageMs: number, mac: boolean): string {
  let text = `Último: ${agoText(ageMs)} · ${kindName(entry.kind, mac)}`;
  if (entry.kind !== 'driver' && entry.valueMs > 0) text += ` · ${ms(entry.valueMs)}`;
  if (!countsInTotal(entry.kind)) text += ' (no cuenta)';
  return text;
}

/** «Con un búfer de 5,3 ms; llevaba 3 min 40 s con el audio en marcha.»; vacío si no hay datos. */
export function lastDetailText(entry: CutEntryView, sampleRate = 0): string {
  if (entry.periodMs <= 0) return '';
  // El búfer del momento del corte, en muestras y en ms del mismo origen («128 muestras (2,7 ms)»).
  let text = 'Con un búfer de ';
  text += sampleRate > 0 ? `${Math.round((entry.periodMs * sampleRate) / 1000)} muestras (${ms(entry.periodMs)})` : ms(entry.periodMs);
  if (entry.msSinceStreamStart >= 0) text += `; llevaba ${durationText(entry.msSinceStreamStart)} con el audio en marcha`;
  return `${text}.`;
}

// ---- Consejo --------------------------------------------------------------------------------------------------------

export function backendKindOf(name: string): BackendKind {
  const b = name.toLowerCase();
  if (b.includes('asio')) return 'asio';
  if (b.includes('directsound')) return 'directSound';
  if (b.includes('coreaudio') || b.includes('core audio')) return 'coreAudio';
  if (b.includes('windows audio') || b.includes('wasapi')) {
    if (b.includes('exclusive') || b.includes('exclusivo') || b.includes('low latency') || b.includes('baja latencia')) return 'windowsExclusive';
    return 'windowsShared';
  }
  return 'unknown';
}

export interface AdviceContext {
  showMode: boolean;
  /** Búfer vigente en muestras (0 = no se sabe). */
  bufferSize: number;
  /** Los que ofrece el dispositivo (el remoto no los conoce: vacío). */
  bufferSizes: number[];
  sampleRate: number;
}

export interface AdviceItem {
  cause: Cause;
  main: string;
  then: string[];
}

export interface Advice {
  mode: 'nothing' | 'observe' | 'causes';
  text: string;
  items: AdviceItem[];
  pointsToDevice: boolean;
}

/** «Sube el búfer un escalón en Canales › Dispositivo (de 128 a 256 muestras; de 2,7 ms a 5,3 ms de latencia).» */
export function bufferStepText(ctx: AdviceContext): string {
  let text = 'Sube el búfer un escalón en Canales › Dispositivo';
  let next = 0;
  for (const size of ctx.bufferSizes) if (size > ctx.bufferSize && (next === 0 || size < next)) next = size;
  if (ctx.bufferSize > 0 && next > 0 && ctx.sampleRate > 0) {
    const latency = (frames: number) => ms((1000 * frames) / ctx.sampleRate);
    text += ` (de ${ctx.bufferSize} a ${next} muestras; de ${latency(ctx.bufferSize)} a ${latency(next)} de latencia)`;
  }
  return `${text}.`;
}

const B = '{B}';

/**
 * La tabla de la especificación (§2.6): causa × tipo de dispositivo. `{B}` = «Sube el búfer un escalón...» con su
 * consecuencia. Nunca se aconseja subir el búfer con Windows Audio compartido: lo fija Windows.
 */
const STEPS: Record<BackendKind, Record<Cause, string[]>> = {
  windowsShared: {
    overload: [
      'Baja la carga: pon en bypass el plugin más pesado o quita uno (mira «CPU» en la barra).',
      'Cierra los programas que no uses. El búfer lo fija Windows: aquí no se puede cambiar.'
    ],
    late: ['Cierra otros programas abiertos.', 'Pon el plan de energía en «Alto rendimiento» y enchufa el portátil.', 'Para directo, cambia a la API de baja latencia de tu tarjeta (ASIO).'],
    driver: ['Revisa el cable y el puerto USB (prueba otro puerto directo, sin concentrador).', 'Actualiza el driver de la tarjeta.', 'Si persiste, prueba el modo ASIO de la tarjeta.']
  },
  windowsExclusive: {
    overload: [B, 'Quita o pon en bypass el plugin más pesado.'],
    late: ['Cierra otros programas abiertos.', 'Pon el plan de energía en «Alto rendimiento» y desactiva el ahorro de USB.', B],
    driver: ['Revisa el cable y el puerto USB, sin concentrador.', B, 'Actualiza el driver.']
  },
  asio: {
    overload: [B, 'Quita o pon en bypass el plugin más pesado.'],
    late: [B, 'Pon el plan de energía en «Alto rendimiento» y cierra otros programas.', 'Actualiza el driver ASIO.'],
    driver: ['Sube el búfer en el panel de control del driver ASIO de la tarjeta (a veces es distinto al de BacklineDSP).', 'Revisa el cable y el puerto.', 'Actualiza el driver.']
  },
  directSound: {
    overload: ['Cambia a ASIO o a Windows Audio si tu tarjeta lo ofrece (DirectSound añade mucha latencia y no es fiable en directo).', 'Quita un plugin pesado.'],
    late: ['Cambia a ASIO o a Windows Audio.', 'Cierra otros programas y pon el plan de energía en «Alto rendimiento».'],
    driver: ['Cambia a ASIO o a Windows Audio.', 'Revisa el cable y el puerto.']
  },
  coreAudio: {
    overload: [B, 'Quita o pon en bypass el plugin más pesado.'],
    late: ['Cierra otros programas abiertos.', 'Desactiva el «Ahorro de energía» del sistema.', B],
    driver: ['Revisa el cable y el puerto.', B, 'Actualiza el driver.']
  },
  unknown: {
    overload: ['Quita o pon en bypass el plugin más pesado.', 'Revisa el dispositivo en Canales › Dispositivo.'],
    late: ['Cierra otros programas abiertos.', 'Pon el plan de energía en «Alto rendimiento».'],
    driver: ['Revisa el cable y el puerto.', 'Actualiza el driver.']
  }
};

function changesDevice(step: string): boolean {
  return step === B || step.startsWith('Cambia a ASIO') || step.startsWith('Revisa el dispositivo');
}

export function adviceFor(cuts: CutsView, backend: BackendKind, ctx: AdviceContext): Advice {
  const nothing: Advice = { mode: 'nothing', text: 'No hace falta tocar nada.', items: [], pointsToDevice: false };
  if (cuts.total === 0) return nothing;
  if (cuts.total < MIN_CUTS_FOR_ADVICE) {
    return { mode: 'observe', text: 'Con tan pocos cortes puede ser casual. Pon a cero y sigue observando antes de cambiar nada.', items: [], pointsToDevice: false };
  }
  const dominant = dominantCause(cuts);
  if (!dominant) return nothing;
  const chosen: Cause[] = [dominant];
  // Con una causa dominante de menos del 60 % se muestran también los pasos de la siguiente.
  if (causeCount(cuts, dominant) * 100 < cuts.total * 60) {
    const next = rankedCauses(cuts).find((cause) => cause !== dominant && causeCount(cuts, cause) > 0);
    if (next) chosen.push(next);
  }
  const advice: Advice = { mode: 'causes', text: '', items: [], pointsToDevice: false };
  for (const cause of chosen) {
    const texts: string[] = [];
    for (const step of STEPS[backend][cause]) {
      let text = step === B ? bufferStepText(ctx) : step;
      if (changesDevice(step)) {
        advice.pointsToDevice = true;
        if (ctx.showMode) text += ' Con SHOW activo no puedes cambiarlo; hazlo en el descanso.';
      }
      texts.push(text);
    }
    advice.items.push({ cause, main: texts[0] ?? '', then: texts.slice(1) });
  }
  return advice;
}
