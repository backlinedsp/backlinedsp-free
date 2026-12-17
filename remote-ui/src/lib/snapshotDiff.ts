// Cambios que traería un snapshot (WS-082, equivalente reducido de `SnapshotDiffLogic` de WS-081): se compara lo que el
// snapshot guarda (`snapshots.<id>.{channels,plugins,sends}`, ya publicado por el motor) con el estado vivo. Sirve para
// el chip «sig.: Canción 4 · 12 cambios» de la barra superior. Tolerancias del escritorio: 0,05 dB en trim y envíos;
// 0,5 % del rango en un parámetro continuo y media distancia entre valores contiguos en uno discreto (`steps` = número de valores). Pura, sin DOM.

import type { StateDoc } from './types';
import { t } from './i18n';

export const DIFF_GAIN_TOLERANCE_DB = 0.05;
export const DIFF_PARAM_TOLERANCE_FRACTION = 0.005;

export interface SnapshotDiffCount {
  mutes: number;
  trims: number;
  bypasses: number;
  params: number;
  sends: number;
  /** Lo que el snapshot guarda y ya no existe en la sesión. */
  absent: number;
  total: number;
}

/** Tolerancia de un parámetro normalizado: medio paso en uno discreto, 0,5 % del rango en uno continuo. */
export function paramTolerance(steps: number): number {
  return steps > 0 ? 0.5 / Math.max(1, steps - 1) : DIFF_PARAM_TOLERANCE_FRACTION;
}

export function diffSnapshotCount(doc: StateDoc | null, snapshotId: string | null): SnapshotDiffCount {
  const out: SnapshotDiffCount = { mutes: 0, trims: 0, bypasses: 0, params: 0, sends: 0, absent: 0, total: 0 };
  const snapshot = snapshotId ? doc?.snapshots?.[snapshotId] : undefined;
  if (!doc || !snapshot) return out;

  for (const [channelId, want] of Object.entries(snapshot.channels ?? {})) {
    const live = doc.channels?.[channelId];
    if (!live) {
      out.absent += 1;
      continue;
    }
    if (typeof want.mute === 'boolean' && want.mute !== (live.mute === true)) out.mutes += 1;
    if (typeof want.gainDb === 'number' && Math.abs(want.gainDb - (live.gainDb ?? 0)) >= DIFF_GAIN_TOLERANCE_DB) out.trims += 1;
  }

  for (const [pluginId, want] of Object.entries(snapshot.plugins ?? {})) {
    const live = doc.plugins?.[pluginId];
    if (!live) {
      out.absent += 1;
      continue;
    }
    if (typeof want.bypass === 'boolean' && want.bypass !== (live.bypass === true)) out.bypasses += 1;
    for (const [paramId, value] of Object.entries(want.params ?? {})) {
      const param = live.params?.[paramId];
      if (!param || typeof value !== 'number') {
        out.absent += 1;
        continue;
      }
      if (Math.abs(value - (param.value ?? 0)) >= paramTolerance(param.steps ?? 0)) out.params += 1;
    }
  }

  const liveSends = new Map<string, { gainDb: number; mute: boolean }>();
  for (const channel of Object.values(doc.channels ?? {})) {
    for (const send of channel.sends ?? []) liveSends.set(send.id, { gainDb: send.gainDb ?? 0, mute: send.mute === true });
  }
  for (const [sendId, want] of Object.entries(snapshot.sends ?? {})) {
    const live = liveSends.get(sendId);
    if (!live) {
      out.absent += 1;
      continue;
    }
    const gainDiffers = typeof want.gainDb === 'number' && Math.abs(want.gainDb - live.gainDb) >= DIFF_GAIN_TOLERANCE_DB;
    const muteDiffers = typeof want.mute === 'boolean' && want.mute !== live.mute;
    if (gainDiffers || muteDiffers) out.sends += 1;
  }

  out.total = out.mutes + out.trims + out.bypasses + out.params + out.sends + out.absent;
  return out;
}

/** «12 cambios» o «1 cambio»; vacío si no cambia nada. */
export function changesText(total: number): string {
  if (total <= 0) return '';
  return t('remote.diff.changes', { count: total });
}
