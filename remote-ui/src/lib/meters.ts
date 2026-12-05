// Medidores del remoto (WS-082). El motor manda `meters` hasta a 30 Hz a quien se suscribe con `meters.subscribe`
// (`channels` y `plugins` por id, `in` y `out` por canal físico; cada par es `[pico, rms]` lineal por línea de audio).
// Los niveles NO pasan por el documento de estado ni por el store: viajan por un bus aparte para que un cambio de nivel
// repinte sólo su medidor y nunca el rack entero (60 fps con los medidores activos). Escala y zonas como `MeterScale.h`.

export const METER_MIN_DB = -60;
export const METER_MAX_DB = 6;
export const METER_AMBER_FROM_DB = -12;
export const METER_RED_FROM_DB = 0;
export const PEAK_HOLD_MS = 1500;
export const CLIP_HOLD_MS = 2000;
export const METER_RATE_HZ = 30;
export const METER_POINTS = ['in', 'channel', 'out', 'plugin'] as const;

export type MeterZone = 'green' | 'amber' | 'red';

export function linearToDb(linear: number): number {
  if (!(linear > 0) || !Number.isFinite(linear)) return METER_MIN_DB;
  return Math.max(METER_MIN_DB, Math.min(METER_MAX_DB, 20 * Math.log10(linear)));
}

/** Posición 0..1 de un nivel en dB dentro de −60..+6. */
export function dbToFraction(db: number): number {
  if (!Number.isFinite(db)) return 0;
  const clamped = Math.max(METER_MIN_DB, Math.min(METER_MAX_DB, db));
  return (clamped - METER_MIN_DB) / (METER_MAX_DB - METER_MIN_DB);
}

export function zoneForDb(db: number): MeterZone {
  return db >= METER_RED_FROM_DB ? 'red' : db >= METER_AMBER_FROM_DB ? 'amber' : 'green';
}

/** Un par `[pico, rms]` por línea de audio. */
export type MeterLine = [number, number];

export interface MetersFrame {
  seq: number;
  channels: Map<string, MeterLine[]>;
  plugins: Map<string, MeterLine[]>;
  /** Entradas físicas (índice 0 = canal 1). */
  in: MeterLine[];
  /** Salidas físicas. */
  out: MeterLine[];
}

function lines(value: unknown): MeterLine[] {
  if (!Array.isArray(value)) return [];
  const result: MeterLine[] = [];
  for (const pair of value) {
    if (Array.isArray(pair) && typeof pair[0] === 'number') result.push([pair[0], typeof pair[1] === 'number' ? pair[1] : 0]);
  }
  return result;
}

function byId(value: unknown): Map<string, MeterLine[]> {
  const map = new Map<string, MeterLine[]>();
  if (value && typeof value === 'object' && !Array.isArray(value)) {
    for (const [id, pairs] of Object.entries(value as Record<string, unknown>)) map.set(id, lines(pairs));
  }
  return map;
}

/** Lectura tolerante de una trama `meters`. */
export function parseMeters(data: Record<string, unknown>): MetersFrame {
  return {
    seq: typeof data.seq === 'number' ? data.seq : 0,
    channels: byId(data.channels),
    plugins: byId(data.plugins),
    in: lines(data.in),
    out: lines(data.out)
  };
}

/** Pico más alto de un grupo de líneas, en dB (−60 si no hay). */
export function peakDb(group: readonly MeterLine[] | undefined): number {
  if (!group || group.length === 0) return METER_MIN_DB;
  return linearToDb(Math.max(...group.map((line) => line[0])));
}

export function rmsDb(group: readonly MeterLine[] | undefined): number {
  if (!group || group.length === 0) return METER_MIN_DB;
  return linearToDb(Math.max(...group.map((line) => line[1])));
}

/** Retención del pico (1,5 s) y de la lámpara de clip (2 s), con el reloj que se le pase. */
export class PeakHold {
  peakDb = METER_MIN_DB;
  private heldAt = 0;
  private clipUntil = 0;

  update(db: number, nowMs: number): void {
    if (db >= this.peakDb || nowMs - this.heldAt >= PEAK_HOLD_MS) {
      this.peakDb = db;
      this.heldAt = nowMs;
    }
    if (db >= METER_RED_FROM_DB) this.clipUntil = nowMs + CLIP_HOLD_MS;
  }

  clip(nowMs: number): boolean {
    return nowMs < this.clipUntil;
  }

  clearClip(): void {
    this.clipUntil = 0;
  }
}

export type MetersListener = (frame: MetersFrame) => void;

/** Bus de tramas: el store publica, cada medidor se suscribe. Sin estado de Svelte: no repinta nada por sí mismo. */
export class MeterBus {
  private readonly listeners = new Set<MetersListener>();
  last: MetersFrame | null = null;

  subscribe(run: MetersListener): () => void {
    this.listeners.add(run);
    return () => {
      this.listeners.delete(run);
    };
  }

  publish(frame: MetersFrame): void {
    this.last = frame;
    for (const listener of this.listeners) listener(frame);
  }

  get listenerCount(): number {
    return this.listeners.size;
  }

  clear(): void {
    this.last = null;
  }
}
