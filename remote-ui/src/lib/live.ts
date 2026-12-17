// Directo del remoto (WS-114 e), con lo mismo que la vista Directo del escritorio (WS-084): el snapshot actual y el
// siguiente con un disparo grande, ‹ ›, los medidores por canal, el pánico y el estado del motor. Sólo usa órdenes que el
// modo SHOW no bloquea (`snapshot.recall`, `panic.set`), así que vale igual con SHOW.

import { counterText } from './cuts';
import type { RackView, SnapshotView } from './projection';
import { t } from './i18n';

export interface LiveView {
  /** Posición (desde 1) y snapshot activo; `null` si no hay ninguno activo. */
  current: { number: number; snapshot: SnapshotView } | null;
  /** El siguiente al activo (o el primero si no hay activo); `null` si no hay otro. */
  next: { number: number; snapshot: SnapshotView } | null;
  previous: { number: number; snapshot: SnapshotView } | null;
  /** Los controles de paso necesitan al menos dos snapshots. */
  canStep: boolean;
  total: number;
}

export function projectLive(rack: Pick<RackView, 'snapshots'>): LiveView {
  const snapshots = rack.snapshots;
  const at = snapshots.findIndex((snapshot) => snapshot.active);
  const entry = (index: number) => ({ number: index + 1, snapshot: snapshots[index] });
  const count = snapshots.length;
  return {
    current: at >= 0 ? entry(at) : null,
    next: count === 0 ? null : at < 0 ? entry(0) : count > 1 ? entry((at + 1) % count) : null,
    previous: count > 1 ? entry(at <= 0 ? count - 1 : at - 1) : null,
    canStep: count > 1,
    total: count
  };
}

/** Texto de estado del motor para la cabecera de Directo («En marcha · 48 kHz · 64 · CPU 12 %»). */
export function engineLine(rack: Pick<RackView, 'audioState' | 'audio' | 'panic'>, audioText: string): string {
  const state = rack.audioState === 'running' ? t('remote.live.state.running') : rack.audioState === 'closed' ? t('remote.live.state.closed') : rack.audioState;
  const parts = [state];
  if (audioText) parts.push(audioText);
  if (rack.audio && rack.audio.xruns > 0) parts.push(counterText(rack.audio.xruns)); // WS-153 (c): «N cortes»
  if (rack.panic.on) parts.push(t('remote.live.panicOn'));
  return parts.join(' · ');
}
