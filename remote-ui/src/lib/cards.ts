// Proyección de las tarjetas de plugin y de los parámetros del mini-panel (WS-082). Equivale a `cardStateOf`,
// `cardLatencyOf`, `cardFamilyOf`, `miniPanelParams` y `fillSlotKeyParams` de la UI de escritorio (`CardLogic.cpp`,
// `KeyParamsLogic.cpp`): lectura tolerante del documento de estado, sin DOM. El remoto no recalcula nada en el
// componente: la tarjeta sólo pinta lo que esto devuelve.

import type { PluginFamily } from './design';
import { pluginFamily, glyphText } from './family';
import { chooseKeyParams, MAX_KEY_PARAMS } from './keyParams';
import { formatMs } from './library';
import { channelLabel, projectPlugin, type ParamView, type PluginView } from './projection';
import { readThumbnailMeta, type PluginThumbnailMeta } from './thumbnails';
import type { CatalogEntry, RawPlugin, StateDoc } from './types';
import { t } from './i18n';

export type CardState = 'active' | 'bypass' | 'inactive' | 'failed' | 'loading';

export interface CardView {
  id: string;
  /** Nombre en la tarjeta: la etiqueta del slot. */
  name: string;
  /** Nombre del plugin (catálogo o referencia), para el glifo y la familia. */
  pluginName: string;
  vendor: string;
  format: string;
  family: PluginFamily;
  glyph: string;
  state: CardState;
  /** Por qué falla («Falta el plugin», «No está en el catálogo»…); vacío si no falla. */
  reason: string;
  /** Latencia del plugin en ms; `null` si no está listo (inactivo, falta o cargando). */
  latencyMs: number | null;
  bypass: boolean;
  thumbnail: PluginThumbnailMeta | null;
  /** «KEY ← 1 Voz principal» si recibe una key de otro canal. */
  scBadge: string;
}

const FAILED_INSTANCES = new Set(['loadFailed', 'layoutUnsupported', 'formatUnavailable', 'notInCatalog']);

export function cardStateOf(plugin: RawPlugin): CardState {
  const instance = typeof plugin.instance === 'string' ? plugin.instance : 'ready';
  const missing = plugin.missing === true;
  if (plugin.active === false || (instance === 'none' && !missing)) return 'inactive';
  if (missing || FAILED_INSTANCES.has(instance)) return 'failed';
  if (instance === 'loading') return 'loading';
  return plugin.bypass === true ? 'bypass' : 'active';
}

export function cardReasonOf(plugin: RawPlugin): string {
  if (plugin.missing === true) return t('remote.card.reason.missing');
  switch (plugin.instance) {
    case 'notInCatalog':
      return t('remote.card.reason.notInCatalog');
    case 'loadFailed':
      return t('remote.card.reason.loadFailed');
    case 'layoutUnsupported':
      return t('remote.card.reason.layoutUnsupported');
    case 'formatUnavailable':
      return t('remote.card.reason.formatUnavailable');
    default:
      return '';
  }
}

/** Frecuencia de muestreo del motor (48 kHz si no la publica), para pasar muestras a ms. */
export function sampleRateOf(doc: StateDoc | null): number {
  const rate = doc?.engine?.audio?.sampleRate;
  return typeof rate === 'number' && rate > 0 ? rate : 48000;
}

export function cardLatencyMs(plugin: RawPlugin, sampleRate: number): number | null {
  const instance = typeof plugin.instance === 'string' ? plugin.instance : 'ready';
  if (plugin.active === false || plugin.missing === true || instance !== 'ready') return null;
  const samples = typeof plugin.latencySamples === 'number' ? Math.max(0, plugin.latencySamples) : 0;
  return (samples / sampleRate) * 1000;
}

/** La entrada del catálogo de un plugin (formato + uid), si el catálogo ya llegó y lo conoce. */
export function catalogEntryOf(plugin: RawPlugin, catalog: readonly CatalogEntry[] | null): CatalogEntry | undefined {
  const uid = plugin.ref?.uid;
  if (!catalog || !uid) return undefined;
  return catalog.find((entry) => entry.uid === uid && entry.format === plugin.ref?.format);
}

export function cardView(doc: StateDoc, pluginId: string, catalog: readonly CatalogEntry[] | null): CardView {
  const plugin: RawPlugin = doc.plugins?.[pluginId] ?? {};
  const entry = catalogEntryOf(plugin, catalog);
  const label = typeof plugin.label === 'string' && plugin.label ? plugin.label : pluginId;
  const pluginName = entry?.name || plugin.ref?.name || label;
  const vendor = entry?.vendor || plugin.ref?.vendor || '';
  let scBadge = '';
  for (const [channelId, channel] of Object.entries(doc.channels ?? {})) {
    if (channel.sends?.some((send) => send.to === `${pluginId}:sidechain`)) {
      scBadge = t('remote.key.badge', { channel: channelLabel(doc, channelId) });
      break;
    }
  }
  return {
    id: pluginId,
    name: label,
    pluginName,
    vendor,
    format: plugin.ref?.format ?? '',
    family: pluginFamily(entry?.category ?? '', pluginName),
    glyph: glyphText(pluginName, vendor),
    state: cardStateOf(plugin),
    reason: cardReasonOf(plugin),
    latencyMs: cardLatencyMs(plugin, sampleRateOf(doc)),
    bypass: plugin.bypass === true,
    thumbnail: readThumbnailMeta(plugin.thumbnail),
    scBadge
  };
}

/** Las tarjetas de la cadena de un canal, en orden de cadena. */
export function channelCards(doc: StateDoc | null, channelId: string, catalog: readonly CatalogEntry[] | null): CardView[] {
  const chain = doc?.channels?.[channelId]?.chain ?? [];
  return doc ? chain.map((pluginId) => cardView(doc, pluginId, catalog)) : [];
}

export interface MetaOptions {
  /** Posición en la cadena (1-based) si la tira tiene tarjetas ocultas. */
  position?: number;
  showVendor: boolean;
  showFormat: boolean;
}

/** «3 · CLAP · 0,4 ms · Eclipse»: si falta sitio se quita primero el fabricante y después el formato; la latencia se queda. */
export function cardMeta(card: CardView, options: MetaOptions): string {
  const parts: string[] = [];
  if (options.position !== undefined) parts.push(String(options.position));
  if (options.showFormat && card.format) parts.push(card.format);
  parts.push(card.latencyMs === null ? '—' : formatMs(card.latencyMs));
  if (options.showVendor && card.vendor) parts.push(card.vendor);
  return parts.join(' · ');
}

/** Estado de la tarjeta en palabras, para el lector de pantalla y el texto de la tarjeta. */
export function cardStateText(card: CardView): string {
  switch (card.state) {
    case 'bypass':
      return t('remote.card.state.bypass');
    case 'inactive':
      return t('remote.card.state.inactive');
    case 'failed':
      return card.reason || t('remote.card.state.failed');
    case 'loading':
      return t('remote.card.state.loading');
    default:
      return '';
  }
}

/** «+3 más · 1 en bypass · 1 con fallo · 4, 5, 7»: resumen de las tarjetas que no caben (sin las cuentas a cero). */
export function moreSummary(hidden: readonly { card: CardView; position: number }[]): { title: string; bypass: number; failed: number; positions: string } {
  return {
    title: t('remote.strip.more', { n: hidden.length }),
    bypass: hidden.filter((h) => h.card.state === 'bypass').length,
    failed: hidden.filter((h) => h.card.state === 'failed').length,
    positions: hidden.map((h) => h.position).join(', ')
  };
}

/**
 * Parámetros del mini-panel: los `k` primeros de la heurística de parámetros clave que no estén ocultos ni sean de sólo
 * lectura (`miniPanelParams`). El remoto no tiene el perfil del usuario: siempre la heurística.
 */
export function miniPanelParams(plugin: PluginView, k: number): ParamView[] {
  const ids = chooseKeyParams(
    plugin.allParams.map((param) => ({
      id: param.id,
      name: param.name,
      hidden: param.hidden,
      readOnly: param.readOnly,
      bypass: param.bypass,
      automatable: param.automatable,
      steps: param.steps,
      discrete: param.discrete,
      boolean: param.boolean
    })),
    MAX_KEY_PARAMS
  );
  const result: ParamView[] = [];
  const count = Math.min(MAX_KEY_PARAMS, Math.max(0, k));
  for (const id of ids) {
    if (result.length >= count) break;
    const param = plugin.allParams.find((candidate) => candidate.id === id);
    if (param && !param.hidden && !param.readOnly) result.push(param);
  }
  return result;
}

/** Cuántos parámetros clave tiene un plugin (2..8, o 0 si no tiene): decide si cabe el mini-panel. */
export function keyParamCount(plugin: PluginView | undefined): number {
  return plugin ? miniPanelParams(plugin, MAX_KEY_PARAMS).length : 0;
}

/** Nombre corto de un parámetro: sin el grupo de «Grupo|Nombre». */
export function paramDisplayName(name: string): string {
  return name.slice(name.lastIndexOf('|') + 1);
}

/** `pan` y `balance` nacen del centro. */
export function paramIsBipolar(param: Pick<ParamView, 'name'>): boolean {
  const name = paramDisplayName(param.name).toLowerCase();
  return name === 'pan' || name === 'balance' || name === 'paneo' || name === 'balanza';
}

/** Proyección completa de un plugin para el mini-panel (atajo que usa la tira). */
export function pluginForPanel(doc: StateDoc | null, pluginId: string): PluginView | undefined {
  return projectPlugin(doc, pluginId);
}
