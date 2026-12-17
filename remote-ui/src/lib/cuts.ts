// WS-153 (fase c): cortes de audio (xruns) explicados en lenguaje de técnico de sonido. Espeja
// core/ui/include/backlinedsp/ui/rack/CutsModel.h y core/ui/src/rack/CutsLogic.cpp (el escritorio): mismos rótulos, mismo
// número, mismas causas y la misma tabla de consejos causa × dispositivo; la lista común
// core/tests/fixtures/ws153-cuts-advice-parity.json la leen los dos lados. Textos de la especificación de WS-159.
// Puro: sin DOM ni red.

import { currentNumberStyle, formatNumber } from './format';
import { t } from './i18n';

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
  return t('remote.cuts.counter', { count: n });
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
  return open ? t('remote.cuts.a11y.close', { count: n }) : t('remote.cuts.a11y.open', { count: n });
}

// ---- Tiempo ---------------------------------------------------------------------------------------------------------

/** «hace 12 s» (< 60), «hace 4 min», «hace 2 h»; un reloj adelantado (negativo) da «hace 0 s». */
export function agoText(deltaMs: number): string {
  const seconds = Math.max(0, Math.trunc(deltaMs / 1000));
  if (seconds < 60) return t('remote.cuts.ago.seconds', { n: seconds });
  const minutes = Math.trunc(seconds / 60);
  if (minutes < 60) return t('remote.cuts.ago.minutes', { n: minutes });
  return t('remote.cuts.ago.hours', { n: Math.trunc(minutes / 60) });
}

/** «45 s», «3 min 40 s», «2 h 5 min». */
export function durationText(ms: number): string {
  const total = Math.round(Math.max(0, ms) / 1000);
  if (total < 60) return t('remote.cuts.duration.seconds', { s: total });
  if (total < 3600) {
    const m = Math.trunc(total / 60);
    const s = total % 60;
    return s !== 0 ? t('remote.cuts.duration.minutesSeconds', { m, s }) : t('remote.cuts.duration.minutes', { m });
  }
  const h = Math.trunc(total / 3600);
  const m = Math.trunc((total % 3600) / 60);
  return m !== 0 ? t('remote.cuts.duration.hoursMinutes', { h, m }) : t('remote.cuts.duration.hours', { h });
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
  return `${formatNumber(value, 1).replace(new RegExp(`\\${currentNumberStyle().decimal}0$`), '')} ms`;
}

// ---- Resumen --------------------------------------------------------------------------------------------------------

export function sinceText(since: CutsSinceView): string {
  const time = clockOf(since.wallTime);
  switch (since.reason) {
    case 'user':
      return time ? t('remote.cuts.since.userAt', { time }) : t('remote.cuts.since.user');
    case 'deviceRestored':
      return time ? t('remote.cuts.since.restoredAt', { time }) : t('remote.cuts.since.restored');
    default:
      return time ? t('remote.cuts.since.openAt', { time }) : t('remote.cuts.since.open');
  }
}

export function emptyText(since: CutsSinceView | null): string {
  const time = since ? clockOf(since.wallTime) : '';
  return time ? t('remote.cuts.emptySince', { time }) : t('remote.cuts.empty');
}

/** «Poner a cero» está disponible salvo que ya esté a cero tras ponerlo a cero el usuario (nada que reiniciar). */
export function resetEnabled(cuts: CutsView): boolean {
  if (!cuts.known) return cuts.total > 0;
  return !(cuts.total === 0 && cuts.since !== null && cuts.since.reason === 'user');
}

export function resetDoneText(hhmm: string): string {
  return hhmm ? t('remote.cuts.resetDoneAt', { time: hhmm }) : t('remote.cuts.resetDone');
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
  if (cause === 'overload') return t('remote.cuts.cause.overload');
  if (cause === 'late') return mac ? t('remote.cuts.cause.lateMac') : t('remote.cuts.cause.lateWindows');
  return t('remote.cuts.cause.driver');
}

export function causeSentence(cause: Cause): string {
  if (cause === 'overload') return t('remote.cuts.sentence.overload');
  if (cause === 'late') return t('remote.cuts.sentence.late');
  return t('remote.cuts.sentence.driver');
}

export function kindName(kind: CutKind, mac: boolean): string {
  switch (kind) {
    case 'overload':
      return t('remote.cuts.kind.overload');
    case 'late':
      return mac ? t('remote.cuts.kind.lateMac') : t('remote.cuts.kind.lateWindows');
    case 'driver':
      return t('remote.cuts.kind.driver');
    case 'startup':
      return t('remote.cuts.kind.startup');
    default:
      return t('remote.cuts.kind.interruption');
  }
}

// Las constantes se calculan al importar el módulo (en `es`; las leen los tests); el producto usa las funciones, que leen el
// idioma vigente al pintar.
export const STARTUP_SENTENCE = t('remote.cuts.sentence.startup');
export const INTERRUPTION_SENTENCE = t('remote.cuts.sentence.interruption');
export const OLD_ENGINE_TEXT = t('remote.cuts.oldEngine');
export const NOT_COUNTED_NOTE = t('remote.cuts.notCounted');

export const startupSentence = (): string => t('remote.cuts.sentence.startup');
export const interruptionSentence = (): string => t('remote.cuts.sentence.interruption');
export const oldEngineText = (): string => t('remote.cuts.oldEngine');
export const notCountedNote = (): string => t('remote.cuts.notCounted');

// ---- Último corte ---------------------------------------------------------------------------------------------------

/** «Último: hace 12 s · Windows llamó tarde · 23 ms»; sin ms en `driver`; «(no cuenta)» en arranque e interrupción. */
export function lastText(entry: CutEntryView, ageMs: number, mac: boolean): string {
  const args = { ago: agoText(ageMs), kind: kindName(entry.kind, mac), value: ms(entry.valueMs) };
  const withValue = entry.kind !== 'driver' && entry.valueMs > 0;
  const counts = countsInTotal(entry.kind);
  if (withValue) return counts ? t('remote.cuts.lastValue', args) : t('remote.cuts.lastValueNotCounted', args);
  return counts ? t('remote.cuts.last', args) : t('remote.cuts.lastNotCounted', args);
}

/** «Con un búfer de 5,3 ms; llevaba 3 min 40 s con el audio en marcha.»; vacío si no hay datos. */
export function lastDetailText(entry: CutEntryView, sampleRate = 0): string {
  if (entry.periodMs <= 0) return '';
  // El búfer del momento del corte, en muestras y en ms del mismo origen («128 muestras (2,7 ms)»).
  const args = {
    samples: Math.round((entry.periodMs * sampleRate) / 1000),
    ms: ms(entry.periodMs),
    duration: entry.msSinceStreamStart >= 0 ? durationText(entry.msSinceStreamStart) : ''
  };
  if (sampleRate > 0) return entry.msSinceStreamStart >= 0 ? t('remote.cuts.detail.samplesRun', args) : t('remote.cuts.detail.samples', args);
  return entry.msSinceStreamStart >= 0 ? t('remote.cuts.detail.msRun', args) : t('remote.cuts.detail.ms', args);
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
  let next = 0;
  for (const size of ctx.bufferSizes) if (size > ctx.bufferSize && (next === 0 || size < next)) next = size;
  if (ctx.bufferSize > 0 && next > 0 && ctx.sampleRate > 0) {
    const latency = (frames: number) => ms((1000 * frames) / ctx.sampleRate);
    return t('remote.cuts.advice.bufferRange', { from: ctx.bufferSize, to: next, latencyFrom: latency(ctx.bufferSize), latencyTo: latency(next) });
  }
  return t('remote.cuts.advice.buffer');
}

/** Cada paso del consejo se nombra con un id; el texto sale del catálogo al construir el consejo (`stepText`). */
type StepId =
  | 'buffer'
  | 'lowerLoad'
  | 'closeUnused'
  | 'closeOthers'
  | 'powerPlug'
  | 'lowLatencyApi'
  | 'usbDirect'
  | 'updateCardDriver'
  | 'tryAsio'
  | 'bypassHeaviest'
  | 'powerUsb'
  | 'usbNoHub'
  | 'updateDriver'
  | 'powerCloseOthers'
  | 'updateAsioDriver'
  | 'asioPanel'
  | 'checkCablePort'
  | 'switchAsioHeavy'
  | 'removeHeavy'
  | 'switchAsio'
  | 'closePower'
  | 'disableSaver'
  | 'checkDevice'
  | 'powerOnly';

/**
 * La tabla de la especificación (§2.6): causa × tipo de dispositivo. `buffer` = «Sube el búfer un escalón...» con su
 * consecuencia. Nunca se aconseja subir el búfer con Windows Audio compartido: lo fija Windows.
 */
const STEPS: Record<BackendKind, Record<Cause, StepId[]>> = {
  windowsShared: {
    overload: ['lowerLoad', 'closeUnused'],
    late: ['closeOthers', 'powerPlug', 'lowLatencyApi'],
    driver: ['usbDirect', 'updateCardDriver', 'tryAsio']
  },
  windowsExclusive: {
    overload: ['buffer', 'bypassHeaviest'],
    late: ['closeOthers', 'powerUsb', 'buffer'],
    driver: ['usbNoHub', 'buffer', 'updateDriver']
  },
  asio: {
    overload: ['buffer', 'bypassHeaviest'],
    late: ['buffer', 'powerCloseOthers', 'updateAsioDriver'],
    driver: ['asioPanel', 'checkCablePort', 'updateDriver']
  },
  directSound: {
    overload: ['switchAsioHeavy', 'removeHeavy'],
    late: ['switchAsio', 'closePower'],
    driver: ['switchAsio', 'checkCablePort']
  },
  coreAudio: {
    overload: ['buffer', 'bypassHeaviest'],
    late: ['closeOthers', 'disableSaver', 'buffer'],
    driver: ['checkCablePort', 'buffer', 'updateDriver']
  },
  unknown: {
    overload: ['bypassHeaviest', 'checkDevice'],
    late: ['closeOthers', 'powerOnly'],
    driver: ['checkCablePort', 'updateDriver']
  }
};

/** Los pasos que mandan cambiar algo del dispositivo (con SHOW activo no se pueden hacer). */
const DEVICE_STEPS: ReadonlySet<StepId> = new Set<StepId>(['buffer', 'switchAsioHeavy', 'switchAsio', 'checkDevice']);

function stepText(step: StepId, ctx: AdviceContext): string {
  switch (step) {
    case 'buffer':
      return bufferStepText(ctx);
    case 'lowerLoad':
      return t('remote.cuts.step.lowerLoad');
    case 'closeUnused':
      return t('remote.cuts.step.closeUnused');
    case 'closeOthers':
      return t('remote.cuts.step.closeOthers');
    case 'powerPlug':
      return t('remote.cuts.step.powerPlug');
    case 'lowLatencyApi':
      return t('remote.cuts.step.lowLatencyApi');
    case 'usbDirect':
      return t('remote.cuts.step.usbDirect');
    case 'updateCardDriver':
      return t('remote.cuts.step.updateCardDriver');
    case 'tryAsio':
      return t('remote.cuts.step.tryAsio');
    case 'bypassHeaviest':
      return t('remote.cuts.step.bypassHeaviest');
    case 'powerUsb':
      return t('remote.cuts.step.powerUsb');
    case 'usbNoHub':
      return t('remote.cuts.step.usbNoHub');
    case 'updateDriver':
      return t('remote.cuts.step.updateDriver');
    case 'powerCloseOthers':
      return t('remote.cuts.step.powerCloseOthers');
    case 'updateAsioDriver':
      return t('remote.cuts.step.updateAsioDriver');
    case 'asioPanel':
      return t('remote.cuts.step.asioPanel');
    case 'checkCablePort':
      return t('remote.cuts.step.checkCablePort');
    case 'switchAsioHeavy':
      return t('remote.cuts.step.switchAsioHeavy');
    case 'removeHeavy':
      return t('remote.cuts.step.removeHeavy');
    case 'switchAsio':
      return t('remote.cuts.step.switchAsio');
    case 'closePower':
      return t('remote.cuts.step.closePower');
    case 'disableSaver':
      return t('remote.cuts.step.disableSaver');
    case 'checkDevice':
      return t('remote.cuts.step.checkDevice');
    default:
      return t('remote.cuts.step.powerOnly');
  }
}

export function adviceFor(cuts: CutsView, backend: BackendKind, ctx: AdviceContext): Advice {
  const nothing: Advice = { mode: 'nothing', text: t('remote.cuts.advice.nothing'), items: [], pointsToDevice: false };
  if (cuts.total === 0) return nothing;
  if (cuts.total < MIN_CUTS_FOR_ADVICE) {
    return { mode: 'observe', text: t('remote.cuts.advice.observe'), items: [], pointsToDevice: false };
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
      let text = stepText(step, ctx);
      if (DEVICE_STEPS.has(step)) {
        advice.pointsToDevice = true;
        if (ctx.showMode) text = t('remote.cuts.advice.showSuffix', { step: text });
      }
      texts.push(text);
    }
    advice.items.push({ cause, main: texts[0] ?? '', then: texts.slice(1) });
  }
  return advice;
}
