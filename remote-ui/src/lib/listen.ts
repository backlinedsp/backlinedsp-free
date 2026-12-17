// WS-252 (c): el bus de escucha en el remoto. Lógica pura, sin DOM; el equivalente en TypeScript de
// core/ui/src/rack/ListenLogic.cpp de la interfaz de escritorio (mismos textos). Revisión de diseño aprobada:
// WS-181 v1. El remoto muestra los dos avisos de la barra («ESCUCHA · …» en ámbar y «SOLO EN LA
// PA · …» en rojo) y quita todos los solos al tocarlos; NO elige la salida de escucha (se elige en el escritorio, en
// Canales › Dispositivo; con SHOW ni siquiera allí).

import type { ChannelView } from './projection';
import type { NoticeMessage, RawListen, RawSolo, StateDoc } from './types';
import { t } from './i18n';
import { composeEngineText } from './engineText';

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
  if (outputs.length === 1) return t('remote.listen.out.one', { n: outputs[0] });
  const a = Math.min(outputs[0], outputs[1]);
  const b = Math.max(outputs[0], outputs[1]);
  return b === a + 1 ? t('remote.listen.out.range', { from: a, to: b }) : t('remote.listen.out.pair', { a, b });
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
  const nameOf = (id: string) => channels.find((c) => c.id === id)?.name || t('remote.solo.channelFallback');
  const single = active.length === 1 ? nameOf(active[0]) : '';
  const one = active.length === 1;
  const shown = elide(single, CHIP_CHANNEL_CHARS);
  const n = active.length;
  const outputs = outputsLabel(listen.outputs);
  const text = onListen
    ? one ? t('remote.solo.chip.listen', { channel: shown }) : t('remote.solo.chip.listenMany', { n })
    : one ? t('remote.solo.chip.pa', { channel: shown }) : t('remote.solo.chip.paMany', { n });
  const accessibleName = onListen
    ? one ? t('remote.solo.a11y.listen', { channel: single, outputs }) : t('remote.solo.a11y.listenMany', { n, outputs })
    : one ? t('remote.solo.a11y.pa', { channel: single }) : t('remote.solo.a11y.paMany', { n });
  return { visible: true, onListen, count: active.length, text, accessibleName, channels: [...active] };
}

// Las constantes `SOLO_CLEARED_*` se calculan al importar el módulo, en el idioma de ese momento (`es` en los tests): el
// código del producto usa `t()` al mostrar el aviso (`soloClearedText`) y sólo las conservan los tests que comparan con ellas.
/** Aviso que el motor manda al quitar los solos porque la salida de escucha cambió o ya no está. */
export const SOLO_CLEARED_TEXT = t('remote.solo.cleared.listenChanged');

/** WS-257: `solo.cleared` por cambio de las salidas de escucha (`reason: listenOutputsChanged`). */
export const SOLO_CLEARED_OUTPUTS_TEXT = t('remote.solo.cleared.outputs');
/** WS-257: `solo.cleared` por cambio o pérdida del dispositivo (`reason: deviceChanged`). */
export const SOLO_CLEARED_DEVICE_TEXT = t('remote.solo.cleared.device');
/** WS-257: `solo.cleared` sin causa conocida (el motor no sabe cuál fue) o con una causa desconocida; el texto del escritorio. */
export const SOLO_CLEARED_GENERIC_TEXT = t('remote.solo.cleared.generic');

/** El texto de `solo.cleared` según la causa (`reason`) que manda el motor. */
function soloClearedText(reason: string | undefined): string {
  switch (reason) {
    case 'listenOutputsChanged':
      return t('remote.solo.cleared.outputs');
    case 'deviceChanged':
      return t('remote.solo.cleared.device');
    case 'listenChanged':
      return t('remote.solo.cleared.listenChanged');
    default:
      return t('remote.solo.cleared.generic');
  }
}

/**
 * El texto de un aviso del motor: el de WS-257 para `solo.cleared`; para los demás, compuesto con `args` en el idioma del
 * remoto (WS-334) o, si no se puede, el `message` del motor (`nodeId`/`channelId` no lo cambian).
 */
export function noticeText(notice: NoticeMessage): string {
  return notice.code === 'solo.cleared' ? soloClearedText(notice.reason) : composeEngineText('notice', notice.code, notice.args, notice.message);
}

/** Línea de sólo lectura de Canales › Dispositivo: «Sal 3-4 · PFL · −10,0 dB» o «Sin escucha». */
export function listenSummary(listen: ListenView, formatDb: (db: number) => string): string {
  if (!listen.designated) return t('remote.listen.summary.none');
  const parts = [outputsLabel(listen.outputs), listen.afl ? 'AFL' : 'PFL', formatDb(listen.levelDb)];
  const line = parts.join(' · ');
  return listen.available ? line : t('remote.listen.summary.unavailable', { summary: line });
}
