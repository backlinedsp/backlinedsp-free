// Mapping del remoto, sólo lectura (WS-114 e). Una tabla única de lo que dispara cosas, igual que el modo Mapping del
// escritorio pero sin Aprender, Añadir ni Quitar (el aprendizaje exige estar junto al equipo): el Program Change y la
// tecla de cada snapshot, los bindings del control externo y el OSC, con el filtro y el último valor recibido.

import { formatPercent } from './format';
import { composeStatusText } from './engineText';
import { t } from './i18n';
import type { RawBinding, RawControl, StateDoc } from './types';

export type MapSource = 'pc' | 'cc' | 'note' | 'key' | 'osc';

export const MAP_SOURCES: readonly { source: MapSource; chip: string; label: string }[] = [
  { source: 'pc', chip: 'PC', label: 'Program Change' },
  { source: 'cc', chip: 'CC', label: 'CC' },
  { source: 'note', get chip() { return t('remote.mapping.source.note'); }, get label() { return t('remote.mapping.source.note'); } },
  { source: 'key', get chip() { return t('remote.mapping.source.key'); }, get label() { return t('remote.mapping.source.key'); } },
  { source: 'osc', chip: 'OSC', label: 'OSC' }
];

export interface MappingRow {
  id: string;
  source: MapSource;
  sourceText: string;
  detail: string;
  actionText: string;
  target: string;
  options: string;
  /** Último valor recibido por ese origen («valor 100»); vacío si no hay. */
  lastValue: string;
  /** El objetivo ya no existe (snapshot, canal o plugin borrado). */
  broken: boolean;
}

export interface MappingHeader {
  deviceText: string;
  lastMessage: string;
  error: string;
  count: number;
}

interface ParsedSource {
  kind: 'pc' | 'cc' | 'note';
  channel: string; // '1'..'16' o '*'
  number: number;
  bank: number | null;
}

/** `pc:1:5:b129`, `cc:*:7`, `note:10:36`; `null` si no es un origen válido. */
export function parseSource(text: string | undefined): ParsedSource | null {
  if (!text) return null;
  const parts = text.split(':');
  if (parts.length < 3 || parts.length > 4) return null;
  const [kind, channel, number, bank] = parts;
  if (kind !== 'pc' && kind !== 'cc' && kind !== 'note') return null;
  const n = Number(number);
  if (!Number.isInteger(n) || n < 0 || n > 127) return null;
  if (channel !== '*' && !(Number(channel) >= 1 && Number(channel) <= 16)) return null;
  const bankNumber = bank?.startsWith('b') ? Number(bank.slice(1)) : null;
  return { kind, channel, number: n, bank: bankNumber !== null && Number.isFinite(bankNumber) ? bankNumber : null };
}

function detailText(source: ParsedSource): string {
  const label = source.kind === 'pc' ? 'PC' : source.kind === 'cc' ? 'CC' : t('remote.mapping.source.note');
  const channel = source.channel === '*' ? t('remote.mapping.anyChannel') : t('remote.mapping.channel', { n: source.channel });
  return source.bank !== null
    ? t('remote.mapping.detailBank', { label, number: source.number, channel, bank: source.bank })
    : t('remote.mapping.detail', { label, number: source.number, channel });
}

function sourceLabel(source: MapSource): string {
  return MAP_SOURCES.find((entry) => entry.source === source)!.label;
}

function percent(value: number | undefined, fallback: number): string {
  return formatPercent(Math.round((typeof value === 'number' ? value : fallback) * 100) / 100);
}

function snapshotTarget(doc: StateDoc, id: string | undefined): { text: string; broken: boolean } {
  const order = doc.snapshotOrder ?? Object.keys(doc.snapshots ?? {});
  const snapshot = id ? doc.snapshots?.[id] : undefined;
  if (!id || !snapshot) return { text: t('remote.mapping.target.cueDeleted'), broken: true };
  return { text: `${order.indexOf(id) + 1} · ${snapshot.name ?? id}`, broken: false };
}

function channelTarget(doc: StateDoc, id: string | undefined): { text: string; broken: boolean } {
  const order = doc.channelOrder ?? Object.keys(doc.channels ?? {});
  const channel = id ? doc.channels?.[id] : undefined;
  if (!id || !channel) return { text: t('remote.mapping.target.channelDeleted'), broken: true };
  return { text: `${order.indexOf(id) + 1} · ${channel.name ?? id}`, broken: false };
}

function pluginTarget(doc: StateDoc, id: string | undefined, param?: string): { text: string; broken: boolean } {
  const plugin = id ? doc.plugins?.[id] : undefined;
  if (!id || !plugin) return { text: t('remote.mapping.target.pluginDeleted'), broken: true };
  let owner = '';
  const order = doc.channelOrder ?? Object.keys(doc.channels ?? {});
  for (const [index, channelId] of order.entries())
    if (doc.channels?.[channelId]?.chain?.includes(id)) owner = `${index + 1} · ${doc.channels[channelId].name ?? channelId} › `;
  const paramName = param ? doc.plugins?.[id]?.params?.[param]?.name : undefined;
  return { text: `${owner}${plugin.label ?? id}${paramName ? ` › ${paramName}` : ''}`, broken: false };
}

function lastValueFor(source: ParsedSource, control: RawControl | undefined): string {
  const message = control?.lastMessage;
  if (!message || message.number !== source.number) return '';
  const kind = message.kind === 'programChange' ? 'pc' : message.kind === 'controlChange' ? 'cc' : message.kind === 'note' ? 'note' : '';
  if (kind !== source.kind) return '';
  if (source.channel !== '*' && Number(source.channel) !== message.channel) return '';
  return source.kind === 'pc' ? '' : t('remote.mapping.value', { n: message.value ?? 0 });
}

function bindingRow(doc: StateDoc, id: string, binding: RawBinding, control: RawControl | undefined): MappingRow | null {
  const source = parseSource(binding.source);
  if (!source) return null;
  const action = binding.action ?? {};
  let actionText = '';
  let target = { text: '', broken: false };
  let options = '';
  switch (action.kind) {
    case 'recallSnapshot':
      actionText = t('remote.mapping.action.recall');
      target = snapshotTarget(doc, action.snapshot);
      break;
    case 'stepSnapshot':
      actionText = action.step === -1 ? t('remote.mapping.action.prev') : t('remote.mapping.action.next');
      break;
    case 'setParam':
      actionText = t('remote.mapping.action.param');
      target = pluginTarget(doc, action.node, action.param);
      {
        const range = { from: percent(action.min, 0), to: percent(action.max, 1) };
        options = action.inverted ? t('remote.mapping.options.rangeInverted', range) : t('remote.mapping.options.range', range);
      }
      break;
    case 'setBypass':
      actionText = t('remote.mapping.action.bypass');
      target = pluginTarget(doc, action.node);
      options = source.kind === 'cc' ? t('remote.mapping.options.fromValue') : t('remote.mapping.options.toggle');
      break;
    case 'setMute':
      actionText = t('remote.mapping.action.mute');
      target = channelTarget(doc, action.channel);
      options = source.kind === 'cc' ? t('remote.mapping.options.fromValue') : t('remote.mapping.options.toggle');
      break;
    case 'panic':
      actionText = t('remote.mapping.action.panic');
      break;
    default:
      actionText = t('remote.mapping.action.unknown');
  }
  return {
    id,
    source: source.kind,
    sourceText: sourceLabel(source.kind),
    detail: detailText(source),
    actionText,
    target: target.text,
    options,
    lastValue: lastValueFor(source, control),
    broken: target.broken
  };
}

/** Las filas, en orden: por cada snapshot su Program Change y su tecla; los bindings en el orden de la sesión; el OSC. */
export function projectMappingRows(doc: StateDoc | null): MappingRow[] {
  if (!doc) return [];
  const rows: MappingRow[] = [];
  const control = doc.control;
  for (const id of doc.snapshotOrder ?? Object.keys(doc.snapshots ?? {})) {
    const snapshot = doc.snapshots?.[id];
    if (!snapshot) continue;
    const target = snapshotTarget(doc, id).text;
    const midi = snapshot.trigger?.midi;
    if (midi && (midi.type === 'programChange' || midi.type === undefined)) {
      rows.push({
        id: `${id}:pc`,
        source: 'pc',
        sourceText: sourceLabel('pc'),
        detail: t('remote.mapping.detail', { label: 'PC', number: midi.program ?? 0, channel: t('remote.mapping.channel', { n: midi.channel ?? 1 }) }),
        actionText: t('remote.mapping.action.recall'),
        target,
        options: '',
        lastValue: '',
        broken: false
      });
    }
    if (snapshot.keyTrigger) {
      rows.push({
        id: `${id}:key`,
        source: 'key',
        sourceText: sourceLabel('key'),
        detail: snapshot.keyTrigger,
        actionText: t('remote.mapping.action.recall'),
        target,
        options: '',
        lastValue: '',
        broken: false
      });
    }
  }
  const bindings = control?.map?.bindings ?? {};
  for (const id of control?.map?.bindingOrder ?? Object.keys(bindings)) {
    const row = bindings[id] ? bindingRow(doc, id, bindings[id], control) : null;
    if (row) rows.push(row);
  }
  const osc = control?.map?.osc;
  if (osc?.enabled) {
    rows.push({
      id: 'osc',
      source: 'osc',
      sourceText: sourceLabel('osc'),
      detail: `UDP ${control?.oscPort || osc.inPort || 0}`,
      actionText: t('remote.mapping.osc.receives'),
      target: osc.outHost ? t('remote.mapping.osc.replies', { host: osc.outHost, port: osc.outPort ?? 0 }) : '',
      options: control?.oscOpen === false ? t('remote.mapping.osc.closed') : '',
      lastValue: '',
      broken: false
    });
  }
  return rows;
}

export interface MappingFilter {
  text: string;
  source: MapSource | null;
}

function fold(text: string): string {
  return text.normalize('NFD').replace(/[̀-ͯ]/g, '').toLowerCase();
}

/** Filtro por texto (sin tildes ni mayúsculas, todas las palabras, sobre todas las columnas) y por fuente. */
export function filterMappingRows(rows: readonly MappingRow[], filter: MappingFilter): MappingRow[] {
  const words = fold(filter.text).split(/\s+/).filter(Boolean);
  return rows.filter((row) => {
    if (filter.source && row.source !== filter.source) return false;
    const haystack = fold([row.sourceText, row.detail, row.actionText, row.target, row.options, row.lastValue].join(' '));
    return words.every((word) => haystack.includes(word));
  });
}

/** Lo que enseña la cabecera: dispositivo MIDI, último mensaje y error. */
export function mappingHeader(doc: StateDoc | null, rowCount: number): MappingHeader {
  const control = doc?.control;
  const device = control?.map?.midiDevice ?? '';
  const message = control?.lastMessage;
  let lastMessage = t('remote.mapping.header.noMessage');
  if (message) {
    const isPc = message.kind === 'programChange';
    const kind = isPc ? 'PC' : message.kind === 'controlChange' ? 'CC' : t('remote.mapping.source.note');
    const args = { kind, number: message.number ?? 0, channel: message.channel ?? 1, value: message.value ?? 0 };
    lastMessage = isPc ? t('remote.mapping.header.last', args) : t('remote.mapping.header.lastValue', args);
  }
  return {
    deviceText: !device ? t('remote.mapping.header.noDevice') : control?.midiOpen ? t('remote.mapping.header.connected', { device }) : t('remote.mapping.header.notFound', { device }),
    lastMessage,
    // WS-334 (3b): `control.lastError` con su causa en el idioma del remoto; sin ella, el texto del motor
    error: composeStatusText('control.lastError', control?.lastErrorCode, control?.lastErrorArgs, control?.lastError ?? ''),
    count: rowCount
  };
}
