// WS-252 (c): el bus de escucha en el remoto. Lógica pura, sin DOM; el equivalente en TypeScript de
// core/ui/src/rack/ListenLogic.cpp de la interfaz de escritorio (mismos textos). Revisión de diseño aprobada:
// WS-181 v1. El remoto muestra los dos avisos de la barra («ESCUCHA · …» en ámbar y «SOLO EN LA
// PA · …» en rojo) y quita todos los solos al tocarlos; NO elige la salida de escucha (se elige en el escritorio, en
// Canales › Dispositivo; con SHOW ni siquiera allí).

import type { ChannelView } from './projection';
import type { NoticeMessage, RawListen, RawSolo, StateDoc } from './types';

export interface ListenView {
  /** El motor publica `listen` (uno anterior a WS-252 no): sin esto no se enseña nada de la escucha. */
  known: boolean;
  designated: boolean;
  /** Salidas de la escucha, desde 1: una (mono) o dos. */
  outputs: number[];
  afl: boolean;
  levelDb: number;
  /** Los solos suenan por la escucha (si no, en la PA). */
  available: boolean;
  /** `ok` | `none` | `invalid` | `overlap` | `missingChannels` | `noDevice`. */
  reason: string;
  /** Canales en solo (`solo.active`). */
  soloActive: string[];
  soloOnListen: boolean;
}

const EMPTY: ListenView = {
  known: false,
  designated: false,
  outputs: [],
  afl: false,
  levelDb: -10,
  available: false,
  reason: 'none',
  soloActive: [],
  soloOnListen: false
};

function numbers(value: unknown): number[] {
  return Array.isArray(value) ? value.filter((n): n is number => typeof n === 'number' && Number.isFinite(n)) : [];
}

export function projectListen(doc: StateDoc | null): ListenView {
  const listen: RawListen | undefined = doc?.listen;
  if (!listen || typeof listen !== 'object') return EMPTY;
  const solo: RawSolo | undefined = doc?.solo;
  return {
    known: true,
    designated: listen.designated === true,
    outputs: numbers(listen.outputs),
    afl: listen.point === 'afl',
    levelDb: typeof listen.levelDb === 'number' ? listen.levelDb : -10,
    available: listen.available === true,
    reason: typeof listen.reason === 'string' ? listen.reason : 'none',
    soloActive: Array.isArray(solo?.active) ? solo.active.filter((id): id is string => typeof id === 'string') : [],
    soloOnListen: solo?.routing === 'listen'
  };
}

/** «Sal 3-4» (par consecutivo), «Sal 3» (una) o «Sal 3 y 5». Vacío sin salidas. */
export function outputsLabel(outputs: readonly number[]): string {
  if (outputs.length === 0) return '';
  if (outputs.length === 1) return `Sal ${outputs[0]}`;
  const a = Math.min(outputs[0], outputs[1]);
  const b = Math.max(outputs[0], outputs[1]);
  return b === a + 1 ? `Sal ${a}-${b}` : `Sal ${a} y ${b}`;
}

/** Canales con más caracteres que esto se acortan con «…» en el rótulo (el nombre entero va en el nombre accesible). */
export const CHIP_CHANNEL_CHARS = 14;

function elide(text: string, max: number): string {
  const chars = Array.from(text);
  return chars.length <= max ? text : chars.slice(0, max - 1).join('') + '…';
}

export interface SoloChipView {
  visible: boolean;
  /** true: «ESCUCHA» (ámbar); false: «SOLO EN LA PA» (rojo). */
  onListen: boolean;
  count: number;
  text: string;
  accessibleName: string;
  /** Canales en solo (lo que quita el toque). */
  channels: string[];
}

/** El indicador de solo de la barra superior (maqueta 2). Sin solos puestos no se ve. */
export function soloChip(listen: ListenView, channels: readonly ChannelView[]): SoloChipView {
  // Un motor anterior no publica `solo.active`: los solos son los de siempre y suenan en la PA.
  const active = listen.known ? listen.soloActive : channels.filter((c) => c.solo).map((c) => c.id);
  if (active.length === 0) return { visible: false, onListen: false, count: 0, text: '', accessibleName: '', channels: [] };
  const onListen = listen.known && listen.soloOnListen;
  const prefix = onListen ? 'ESCUCHA' : 'SOLO EN LA PA';
  const nameOf = (id: string) => channels.find((c) => c.id === id)?.name || 'canal';
  const single = active.length === 1 ? nameOf(active[0]) : '';
  const text = active.length === 1 ? `${prefix} · ${elide(single, CHIP_CHANNEL_CHARS)}` : `${prefix} · ${active.length} canales`;
  const who = active.length === 1 ? `el solo de ${single}` : `los solos de ${active.length} canales`;
  const accessibleName = onListen
    ? `Escucha: ${who} suena por ${outputsLabel(listen.outputs)}. Tocar para quitar todos los solos`
    : `Atención, solo en la PA: ${who} lo oye el público. Tocar para quitar todos los solos`;
  return { visible: true, onListen, count: active.length, text, accessibleName, channels: [...active] };
}

/** Aviso que el motor manda al quitar los solos porque la salida de escucha cambió o ya no está. */
export const SOLO_CLEARED_TEXT = 'Se han quitado los solos: la salida de escucha ya no está disponible.';

/** WS-257: `solo.cleared` por cambio de las salidas de escucha (`reason: listenOutputsChanged`). */
export const SOLO_CLEARED_OUTPUTS_TEXT = 'Se han quitado los solos: la salida de escucha cambió o se quitó.';
/** WS-257: `solo.cleared` por cambio o pérdida del dispositivo (`reason: deviceChanged`). */
export const SOLO_CLEARED_DEVICE_TEXT = 'Se han quitado los solos: el dispositivo de audio cambió o dejó de estar disponible.';
/** WS-257: `solo.cleared` sin causa conocida (el motor no sabe cuál fue) o con una causa desconocida; el texto del escritorio. */
export const SOLO_CLEARED_GENERIC_TEXT =
  'Se han quitado los solos: ha cambiado por dónde suenan (la salida de escucha o el dispositivo).';

/** El texto de `solo.cleared` según la causa (`reason`) que manda el motor. */
function soloClearedText(reason: string | undefined): string {
  switch (reason) {
    case 'listenOutputsChanged':
      return SOLO_CLEARED_OUTPUTS_TEXT;
    case 'deviceChanged':
      return SOLO_CLEARED_DEVICE_TEXT;
    case 'listenChanged':
      return SOLO_CLEARED_TEXT;
    default:
      return SOLO_CLEARED_GENERIC_TEXT;
  }
}

/** El texto de un aviso del motor: el de WS-257 para `solo.cleared`; el del motor para los demás (`nodeId`/`channelId` no lo cambian). */
export function noticeText(notice: NoticeMessage): string {
  return notice.code === 'solo.cleared' ? soloClearedText(notice.reason) : notice.message;
}

/** Línea de sólo lectura de Canales › Dispositivo: «Sal 3-4 · PFL · −10,0 dB» o «Sin escucha». */
export function listenSummary(listen: ListenView, formatDb: (db: number) => string): string {
  if (!listen.designated) return 'Sin escucha: los solos suenan en la PA.';
  const parts = [outputsLabel(listen.outputs), listen.afl ? 'AFL' : 'PFL', formatDb(listen.levelDb)];
  return parts.join(' · ') + (listen.available ? '' : ' (no disponible: los solos suenan en la PA)');
}
