// Canales y Dispositivo del remoto, sólo lectura (WS-114 e). La lista y la ficha salen de la proyección del Rack
// (`ChannelView`); aquí van los textos del patch (los mismos que `ChannelsLogic` del escritorio) y el estado del
// dispositivo de audio, que sale de `engine.audio` del documento de estado.

import { formatDbUnit, formatMsValue, formatSampleRate } from './format';
import { clockOf, cutsView, type CutsView } from './cuts';
import { xrunCount } from './projection';
import type { StateDoc } from './types';

/** «1», «1-2», «1, 3», «1-3, 5». Ordena y no repite; vacío si no hay ninguno. */
export function portsText(ports: readonly number[]): string {
  const sorted = [...new Set(ports)].sort((a, b) => a - b);
  const parts: string[] = [];
  for (let i = 0; i < sorted.length; ) {
    let j = i;
    while (j + 1 < sorted.length && sorted[j + 1] === sorted[j] + 1) j++;
    parts.push(j > i ? `${sorted[i]}-${sorted[j]}` : String(sorted[i]));
    i = j + 1;
  }
  return parts.join(', ');
}

/** «Ent 1 · Sal 1-2», «sin entrada · Sal 1», «Bus · Sal 5-6». */
export function patchSummary(channel: { bus: boolean; inputs: readonly number[]; outputs: readonly number[] }): string {
  const out = portsText(channel.outputs);
  if (channel.bus) return out ? `Bus · Sal ${out}` : 'Bus · sin salida';
  const input = portsText(channel.inputs);
  return `${input ? `Ent ${input}` : 'sin entrada'} · ${out ? `Sal ${out}` : 'sin salida'}`;
}

/** «+1,5 dB», «+0,0 dB», «−3,0 dB» (formato único, como el escritorio). */
export function trimText(db: number): string {
  return formatDbUnit(db);
}

export interface DeviceView {
  /** `running`, `closed`, `error`… tal como lo publica el motor. */
  state: string;
  stateText: string;
  backend: string;
  deviceName: string;
  inputDevice: string;
  outputDevice: string;
  sampleRate: number;
  bufferSize: number;
  /** Duración de un buffer en ms (0 si no hay tasa). */
  bufferMs: number;
  /** Latencia informada por el driver (entrada + salida) en ms; 0 = sin dato. */
  reportedLatencyMs: number;
  cpuPercent: number;
  xruns: number;
  /** WS-153 (c): desglose por causa y desde cuándo cuenta. */
  cuts: CutsView;
  inputNames: string[];
  outputNames: string[];
  lastError: string;
}

const STATE_TEXT: Record<string, string> = {
  running: 'En marcha',
  closed: 'Cerrado',
  starting: 'Abriendo…',
  stopped: 'Detenido',
  deviceLost: 'Dispositivo perdido',
  error: 'Error'
};

function text(value: unknown, fallback = ''): string {
  return typeof value === 'string' ? value : fallback;
}
function num(value: unknown): number {
  return typeof value === 'number' && Number.isFinite(value) ? value : 0;
}

/** El dispositivo de audio del motor. `null` si el documento aún no trae `engine.audio`. */
export function projectDevice(doc: StateDoc | null): DeviceView | null {
  const audio = doc?.engine?.audio as Record<string, unknown> | undefined;
  if (!audio || typeof audio !== 'object') return null;
  const state = text(audio.state, 'closed');
  const sampleRate = num(audio.sampleRate);
  const bufferSize = num(audio.effectiveBufferSize) || num(audio.bufferSize);
  const device = (audio.device ?? {}) as Record<string, unknown>;
  const names = (value: unknown) => (Array.isArray(value) ? value.filter((n): n is string => typeof n === 'string') : []);
  const reportedSamples = num(audio.inputLatencySamples) + num(audio.outputLatencySamples);
  return {
    state,
    stateText: STATE_TEXT[state] ?? state,
    backend: text(audio.backend),
    deviceName: text(audio.deviceName),
    inputDevice: text(audio.inputDevice),
    outputDevice: text(audio.outputDevice),
    sampleRate,
    bufferSize,
    bufferMs: sampleRate > 0 ? (bufferSize / sampleRate) * 1000 : 0,
    reportedLatencyMs: sampleRate > 0 ? (reportedSamples / sampleRate) * 1000 : 0,
    cpuPercent: Math.round(Math.max(0, num(audio.cpuLoad)) * 100),
    xruns: xrunCount(audio), // WS-153: la misma regla que la barra y el escritorio
    cuts: cutsView(audio, xrunCount(audio)),
    inputNames: names(device.inputNames),
    outputNames: names(device.outputNames),
    lastError: text(audio.lastError)
  };
}

/** «48 kHz», «44,1 kHz»; «-» si no hay tasa. */
export function sampleRateText(hz: number): string {
  if (!(hz > 0)) return '-';
  return formatSampleRate(hz);
}

/** «64 muestras (1,3 ms)». */
export function bufferText(view: Pick<DeviceView, 'bufferSize' | 'bufferMs'>): string {
  if (!(view.bufferSize > 0)) return 'sin dato';
  const ms = view.bufferMs > 0 ? ` (${formatMsValue(view.bufferMs)})` : '';
  return `${view.bufferSize} muestras${ms}`;
}

/** «Sobrecarga 1 · Llamada tardía 2 · Tarjeta 0»: el desglose resumido de la ficha de Dispositivo. */
export function cutsSummaryLine(cuts: CutsView): string {
  if (!cuts.known) return '';
  return [`Sobrecarga ${cuts.overload}`, `Llamada tardía ${cuts.late}`, `Tarjeta ${cuts.driver}`].join(' · ');
}

/** « · desde las 21:04» para el número de la ficha de Dispositivo; vacío si el motor no dice desde cuándo. */
export function cutsSinceSuffix(cuts: CutsView): string {
  const since = cuts.since ? clockOf(cuts.since.wallTime) : '';
  return since ? ` · desde las ${since}` : '';
}
