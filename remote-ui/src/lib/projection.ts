// Proyección del documento de estado a lo que pinta la app. Es el equivalente en TypeScript de StateProjection.cpp de la
// UI de escritorio: lectura tolerante, el orden lo fija `channelOrder`/`paramOrder`/`snapshotOrder`, y los parámetros
// ocultos o de bypass propio del plugin no se muestran en la pantalla genérica.

import { cutsView, type CutsView } from './cuts';
import { formatDbUnit, formatPercent, formatSampleRate } from './format';
import { projectListen, type ListenView } from './listen';
import { readThumbnailMeta, type PluginThumbnailMeta } from './thumbnails';
import type { EditionLimit, RawChannel, RawParam, RawPlugin, RawSnapshot, StateDoc } from './types';
import { t } from './i18n';

export interface SlotView {
  id: string;
  label: string;
  format: string;
  bypass: boolean;
  missing: boolean;
  active: boolean;
  /** "KEY ← 1 Voz principal" si recibe una key de otro canal; vacío si no. */
  scBadge: string;
}

export interface SendLine {
  id: string;
  text: string;
  pre: boolean;
  gainDb: number;
  mute: boolean;
}

export interface ChannelView {
  id: string;
  name: string;
  /** `#RRGGBB` o `null` si el canal no tiene color. */
  color: string | null;
  gainDb: number;
  mute: boolean;
  solo: boolean;
  active: boolean;
  bus: boolean;
  /** `linear` se pinta como columna; cualquier otra forma es un "grafo" de sólo lectura. */
  shape: string;
  shapeReason: string;
  slots: SlotView[];
  sends: SendLine[];
  inputs: number[];
  outputs: number[];
}

export interface SnapshotView {
  id: string;
  name: string;
  color: string | null;
  active: boolean;
  /** "PC 1:0" para un Program Change; vacío si no hay disparador MIDI. */
  trigger: string;
  keyTrigger: string;
}

export interface ParamView {
  id: string;
  name: string;
  value: number;
  text: string;
  unit: string;
  defaultValue: number;
  /** 0 = continuo; n > 1 = n valores (2 = interruptor). */
  steps: number;
  /** Flag `discrete`: lista de valores. */
  discrete: boolean;
  /** Flag `boolean`: interruptor. */
  boolean: boolean;
  readOnly: boolean;
  /** Parámetro oculto por el plugin (no sale en la pantalla genérica ni en el mini-panel). */
  hidden: boolean;
  /** Bypass propio del plugin (flag `bypass`): tampoco sale, el bypass es el del host. */
  bypass: boolean;
  automatable: boolean;
  /** Quién arrastra ahora el control: `plugin`, otro `client` (clientId) o nadie. */
  gesture: { source: string; clientId?: number } | null;
}

export interface PluginView {
  id: string;
  label: string;
  name: string;
  vendor: string;
  format: string;
  bypass: boolean;
  missing: boolean;
  active: boolean;
  /** Estado de la instancia (`ready`, `loading`, `loadFailed`…); `ready` si el motor no lo publica. */
  instance: string;
  latencySamples: number;
  thumbnail: PluginThumbnailMeta | null;
  /** Los parámetros visibles de la pantalla genérica (sin ocultos ni bypass propio), en el orden del plugin. */
  params: ParamView[];
  /** Todos, también los ocultos: la heurística de claves los necesita para descartarlos como el escritorio. */
  allParams: ParamView[];
}

export interface LimitView {
  used: number;
  /** `null` = ilimitado. */
  max: number | null;
}

export interface RackView {
  sessionName: string;
  dirty: boolean;
  readOnly: boolean;
  showLocked: boolean;
  /** WS-050: botón de pánico del motor; `sinceMs` en el reloj del motor (null = apagado o sin dato). */
  panic: { on: boolean; sinceMs: number | null };
  channels: ChannelView[];
  snapshots: SnapshotView[];
  activeSnapshotId: string | null;
  limits: { channels: LimitView; pluginInstances: LimitView; remoteClients: LimitView };
  network: { lan: boolean; port: number; addresses: string[] };
  audioState: string;
  /** Estado del audio para la barra superior («48 kHz · 64 · CPU 23 %», xruns). `null` = el motor no lo publica. */
  audio: AudioView | null;
  /** WS-252: el bus de escucha y los solos puestos (`known` false con un motor anterior). */
  listen: ListenView;
}

export interface AudioView {
  state: string;
  sampleRate: number;
  bufferSize: number;
  /** Carga 0..1 (puede pasar de 1). */
  cpuLoad: number;
  /** Cortes de audio que cuentan (el número de la barra; ver `xrunCount`). */
  xruns: number;
  /** WS-153 (c): desglose por causa, desde cuándo y último corte (`engine.audio.xruns`). */
  cuts: CutsView;
  /** `engine.audio.backend` («Windows Audio», «ASIO»...): decide el consejo. */
  backend: string;
  /** Búferes que ofrece el dispositivo abierto (para «de 128 a 256 muestras» del consejo); vacío = no constan. */
  bufferSizes: number[];
}

/** Por qué una tira no es una columna lineal; vacío si el motor no da la forma. */
function shapeReasonOf(shape: string): string {
  switch (shape) {
    case 'parallel':
      return t('remote.channel.reason.parallel');
    case 'sidechainRouting':
      return t('remote.channel.reason.sidechainRouting');
    case 'hostNodes':
      return t('remote.channel.reason.hostNodes');
    case 'notAChain':
      return t('remote.channel.reason.notAChain');
    default:
      return '';
  }
}

function str(value: unknown, fallback = ''): string {
  return typeof value === 'string' ? value : fallback;
}

function num(value: unknown, fallback = 0): number {
  return typeof value === 'number' && Number.isFinite(value) ? value : fallback;
}

function colorOrNull(value: unknown): string | null {
  return typeof value === 'string' && /^#[0-9a-fA-F]{6}$/.test(value) ? value : null;
}

function limit(entry: EditionLimit | undefined): LimitView {
  return { used: num(entry?.used), max: typeof entry?.max === 'number' ? entry.max : null };
}

/** Los flags llegan como texto (`automatable`, `readOnly`, `hidden`, `bypass`…); se comparan sin distinguir mayúsculas. */
function hasFlag(flags: string[] | undefined, name: string): boolean {
  return Array.isArray(flags) && flags.some((flag) => typeof flag === 'string' && flag.toLowerCase() === name);
}

function orderedKeys(order: unknown, map: Record<string, unknown> | undefined): string[] {
  if (Array.isArray(order)) return order.filter((key): key is string => typeof key === 'string' && !!map && key in map);
  return map ? Object.keys(map) : [];
}

/** Canal que contiene al plugin `pluginId` en su cadena, o undefined. */
function channelOf(doc: StateDoc, pluginId: string): [string, RawChannel] | undefined {
  for (const [id, channel] of Object.entries(doc.channels ?? {})) {
    if (channel.chain?.includes(pluginId)) return [id, channel];
  }
  return undefined;
}

/**
 * WS-200: «3 Bombo», la posición del canal en el Rack y su nombre: una sola numeración en toda la app, nunca el id de
 * sesión («ch3»). Sin posición (canal que ya no está en el orden) queda sólo el nombre.
 */
export function channelLabel(doc: StateDoc, channelId: string): string {
  const name = str(doc.channels?.[channelId]?.name, '');
  const position = orderedKeys(doc.channelOrder, doc.channels).indexOf(channelId) + 1;
  if (position === 0) return name || channelId;
  return name ? `${position} ${name}` : String(position);
}

function sendText(doc: StateDoc, to: string): string {
  const sidechain = ':sidechain';
  if (to.endsWith(sidechain)) {
    const pluginId = to.slice(0, -sidechain.length);
    const label = str(doc.plugins?.[pluginId]?.label, pluginId);
    const owner = channelOf(doc, pluginId);
    return owner
      ? t('remote.send.toKeyOwner', { plugin: label, channel: channelLabel(doc, owner[0]) })
      : t('remote.send.toKey', { plugin: label });
  }
  return t('remote.send.to', { channel: str(doc.channels?.[to]?.name, to) });
}

function slotView(doc: StateDoc, pluginId: string): SlotView {
  const plugin: RawPlugin = doc.plugins?.[pluginId] ?? {};
  let scBadge = '';
  for (const [channelId, channel] of Object.entries(doc.channels ?? {})) {
    if (channel.sends?.some((send) => send.to === `${pluginId}:sidechain`)) {
      scBadge = t('remote.key.badge', { channel: channelLabel(doc, channelId) });
      break;
    }
  }
  return {
    id: pluginId,
    label: str(plugin.label, pluginId),
    format: str(plugin.ref?.format),
    bypass: plugin.bypass === true,
    missing: plugin.missing === true,
    active: plugin.active !== false,
    scBadge
  };
}

function channelView(doc: StateDoc, id: string): ChannelView {
  const channel = doc.channels?.[id] ?? {};
  const shape = str(channel.shape, 'linear');
  return {
    id,
    name: str(channel.name, id),
    color: colorOrNull(channel.color),
    gainDb: num(channel.gainDb),
    mute: channel.mute === true,
    solo: channel.solo === true,
    active: channel.active !== false,
    bus: channel.kind === 'bus',
    shape,
    shapeReason: shapeReasonOf(shape),
    slots: (channel.chain ?? []).map((pluginId) => slotView(doc, pluginId)),
    sends: (channel.sends ?? []).map((send) => ({
      id: send.id,
      text: sendText(doc, send.to),
      pre: send.pre === true,
      gainDb: num(send.gainDb),
      mute: send.mute === true
    })),
    inputs: (channel.in ?? []).filter((n) => typeof n === 'number'),
    outputs: (channel.out ?? []).filter((n) => typeof n === 'number')
  };
}

function triggerText(snapshot: RawSnapshot): string {
  const midi = snapshot.trigger?.midi;
  if (!midi) return '';
  return `PC ${num(midi.channel, 1)}:${num(midi.program)}`;
}

/**
 * WS-153: cortes de audio que enseñan el remoto y el escritorio (la misma regla que `projectedXruns` de
 * StateProjection.cpp): `engine.audio.xruns.total` (sobrecargas + llamadas tardías + xruns del driver no fundidos con
 * un corte del callback). Con un motor anterior a WS-153, overruns + máx(driverXruns, callbackGaps).
 */
export function xrunCount(audio: Record<string, unknown> | undefined): number {
  if (!audio || typeof audio !== 'object') return 0;
  const xruns = audio.xruns;
  if (xruns && typeof xruns === 'object') {
    const total = (xruns as Record<string, unknown>).total;
    if (typeof total === 'number' && Number.isFinite(total)) return Math.max(0, Math.round(total));
  }
  return Math.max(0, Math.round(num(audio.overruns) + Math.max(num(audio.driverXruns), num(audio.callbackGaps))));
}

/** Búferes que ofrece el dispositivo abierto (`engine.audio.device.bufferSizes`); vacío si el motor no los trae. */
function bufferSizesOf(audio: Record<string, unknown>): number[] {
  const device = audio.device;
  const sizes = device && typeof device === 'object' ? (device as Record<string, unknown>).bufferSizes : undefined;
  return Array.isArray(sizes) ? sizes.filter((n): n is number => typeof n === 'number' && Number.isFinite(n) && n > 0) : [];
}

function audioView(audio: Record<string, unknown> | undefined): AudioView | null {
  if (!audio || typeof audio !== 'object') return null;
  const xruns = xrunCount(audio);
  return {
    state: str(audio.state, 'closed'),
    sampleRate: num(audio.sampleRate),
    bufferSize: num(audio.effectiveBufferSize) || num(audio.bufferSize),
    cpuLoad: Math.max(0, num(audio.cpuLoad)),
    xruns,
    cuts: cutsView(audio, xruns),
    backend: str(audio.backend),
    bufferSizes: bufferSizesOf(audio)
  };
}

/** «48 kHz · 64 · CPU 23 %»; vacío si el audio no está abierto. */
export function audioStatusText(audio: AudioView | null): string {
  if (!audio || audio.state !== 'running' || audio.sampleRate <= 0) return '';
  const rate = formatSampleRate(audio.sampleRate);
  return t('remote.audio.status', { rate, buffer: audio.bufferSize, load: Math.round(audio.cpuLoad * 100) });
}

/** Literal en español del motor para una sesión sin ruta (`EngineImpl::publishedSessionName`, motores y clientes que no mandan `name`). */
const ENGINE_UNTITLED = 'Sin t\u00edtulo';

/**
 * WS-348: nombre de la sesión para la barra superior. Un motor nuevo publica el nombre que mandó el cliente que la creó; para el caso de
 * un motor o cliente que no mandó nombre, una sesión SIN ruta con el literal exacto del motor sale en el idioma del remoto
 * (`remote.topbar.untitled`). Con ruta, o con cualquier otro nombre, va tal cual (un nombre guardado no se traduce).
 */
export function sessionDisplayName(session: { name?: string; path?: string | null } | undefined): string {
  const name = str(session?.name);
  const path = session?.path;
  const hasPath = typeof path === 'string' && path !== '';
  return !hasPath && name === ENGINE_UNTITLED ? t('remote.topbar.untitled') : name;
}

/** Vista del Rack, de los snapshots y de la barra superior. `doc` nulo = aún sin estado. */
export function projectRack(doc: StateDoc | null): RackView {
  const empty: RackView = {
    sessionName: '',
    dirty: false,
    readOnly: false,
    showLocked: false,
    panic: { on: false, sinceMs: null },
    channels: [],
    snapshots: [],
    activeSnapshotId: null,
    limits: { channels: limit(undefined), pluginInstances: limit(undefined), remoteClients: limit(undefined) },
    network: { lan: false, port: 0, addresses: [] },
    audioState: 'closed',
    audio: null,
    listen: projectListen(null)
  };
  if (!doc) return empty;
  const active = typeof doc.activeSnapshot === 'string' ? doc.activeSnapshot : null;
  return {
    sessionName: sessionDisplayName(doc.session),
    dirty: doc.session?.dirty === true,
    readOnly: doc.session?.readOnly === true,
    showLocked: doc.engine?.showLocked === true,
    panic: {
      on: doc.engine?.panic?.on === true,
      sinceMs: doc.engine?.panic?.on === true && typeof doc.engine?.panic?.since === 'number' ? doc.engine.panic.since : null
    },
    channels: orderedKeys(doc.channelOrder, doc.channels).map((id) => channelView(doc, id)),
    snapshots: orderedKeys(doc.snapshotOrder, doc.snapshots).map((id) => {
      const snapshot = doc.snapshots![id];
      return {
        id,
        name: str(snapshot.name, id),
        color: colorOrNull(snapshot.color),
        active: id === active,
        trigger: triggerText(snapshot),
        keyTrigger: str(snapshot.keyTrigger)
      };
    }),
    activeSnapshotId: active,
    limits: {
      channels: limit(doc.limits?.channels),
      pluginInstances: limit(doc.limits?.pluginInstances),
      remoteClients: limit(doc.limits?.remoteClients)
    },
    network: {
      lan: doc.network?.lan === true,
      port: num(doc.network?.port),
      addresses: (doc.network?.addresses ?? []).filter((a) => typeof a === 'string')
    },
    audioState: str(doc.engine?.audio?.state, 'closed'),
    audio: audioView(doc.engine?.audio),
    listen: projectListen(doc)
  };
}

function paramView(id: string, raw: RawParam): ParamView {
  return {
    id,
    name: str(raw.name, id),
    value: Math.min(1, Math.max(0, num(raw.value))),
    text: str(raw.text),
    unit: str(raw.unit),
    defaultValue: num(raw.default),
    steps: Math.max(0, Math.round(num(raw.steps))),
    discrete: hasFlag(raw.flags, 'discrete'),
    boolean: hasFlag(raw.flags, 'boolean'),
    readOnly: hasFlag(raw.flags, 'readonly'),
    hidden: hasFlag(raw.flags, 'hidden'),
    bypass: hasFlag(raw.flags, 'bypass'),
    automatable: hasFlag(raw.flags, 'automatable'),
    gesture: raw.gesture && typeof raw.gesture === 'object' ? raw.gesture : null
  };
}

/** Pantalla genérica de un plugin; undefined si ya no existe. Oculta los parámetros `hidden` y los de bypass propio. */
export function projectPlugin(doc: StateDoc | null, pluginId: string): PluginView | undefined {
  const plugin = doc?.plugins?.[pluginId];
  if (!plugin) return undefined;
  const params = plugin.params ?? {};
  const all = orderedKeys(plugin.paramOrder, params).map((id) => paramView(id, params[id]));
  return {
    id: pluginId,
    label: str(plugin.label, pluginId),
    name: str(plugin.ref?.name),
    vendor: str(plugin.ref?.vendor),
    format: str(plugin.ref?.format),
    bypass: plugin.bypass === true,
    missing: plugin.missing === true,
    active: plugin.active !== false,
    instance: str(plugin.instance, 'ready'),
    latencySamples: num(plugin.latencySamples),
    thumbnail: readThumbnailMeta(plugin.thumbnail),
    params: all.filter((param) => !param.hidden && !param.bypass),
    allParams: all
  };
}

/** Texto de una ganancia en dB: «−3,0 dB», «+0,0 dB»; el mínimo (−60) se muestra como «−∞ dB» (formato único, WS-140). */
export function formatDb(db: number): string {
  return formatDbUnit(db);
}

/** Id del snapshot anterior (-1) o siguiente (+1) al activo, dando la vuelta en los extremos. */
export function neighbourSnapshot(snapshots: readonly SnapshotView[], step: 1 | -1): string | null {
  if (snapshots.length === 0) return null;
  const current = snapshots.findIndex((snapshot) => snapshot.active);
  if (current < 0) return snapshots[step > 0 ? 0 : snapshots.length - 1].id;
  if (snapshots.length === 1) return null; // no hay a dónde ir
  return snapshots[(current + step + snapshots.length) % snapshots.length].id;
}

/** Texto de un parámetro: el del motor (con su unidad si no la trae) o el porcentaje si no hay texto. */
export function paramValueText(param: Pick<ParamView, 'text' | 'unit' | 'value'>): string {
  if (param.text) return param.unit && !param.text.includes(param.unit) ? `${param.text} ${param.unit}` : param.text;
  return formatPercent(param.value);
}

/** Origen del canal en la cabecera de la tira: «Ent 1», «Ent 1-2», «Ent 1, 3» o «Envíos» (como `sourceCaption`). */
export function originText(channel: Pick<ChannelView, 'bus' | 'inputs'>): string {
  const inputs = [...channel.inputs].sort((a, b) => a - b);
  if (inputs.length === 0) return channel.bus ? t('remote.origin.sends') : '';
  const contiguous = inputs.every((n, i) => i === 0 || n === inputs[i - 1] + 1);
  if (inputs.length === 1) return t('remote.origin.one', { n: inputs[0] });
  return contiguous
    ? t('remote.origin.range', { from: inputs[0], to: inputs[inputs.length - 1] })
    : t('remote.origin.list', { list: inputs.join(', ') });
}
