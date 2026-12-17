// Biblioteca de plugins del remoto (WS-037 b): lectura tolerante del catálogo (`plugins.catalog`), búsqueda y el estado
// del escaneo (`state.scanner`). Lógica pura, sin DOM: la vista sólo pinta lo que esto devuelve.

import { formatMsValue } from './format';
import { t } from './i18n';
import type { CatalogEntry, RawScanner } from './types';

function str(value: unknown): string {
  return typeof value === 'string' ? value : '';
}

function int(value: unknown): number {
  return typeof value === 'number' && Number.isFinite(value) ? Math.max(0, Math.round(value)) : 0;
}

/** Muestras a 48 kHz del catálogo (WS-048): un número >= 0, o null si falta, es negativo (-1 = sin medir) o no es número. */
function latencySamples(value: unknown): number | null {
  return typeof value === 'number' && Number.isFinite(value) && value >= 0 ? Math.round(value) : null;
}

function catalogThumbnail(value: unknown): CatalogEntry['thumbnail'] {
  if (!value || typeof value !== 'object') return null;
  const raw = value as Record<string, unknown>;
  if (typeof raw.revision !== 'number') return null;
  return { revision: raw.revision, width: int(raw.width), height: int(raw.height) };
}

/** Entradas del catálogo desde `result.data`. Descarta lo que no tenga formato y uid (no se podría cargar). */
export function parseCatalog(data: unknown): CatalogEntry[] {
  const list = (data as { plugins?: unknown } | null | undefined)?.plugins;
  if (!Array.isArray(list)) return [];
  const entries: CatalogEntry[] = [];
  for (const item of list) {
    if (!item || typeof item !== 'object') continue;
    const raw = item as Record<string, unknown>;
    const format = str(raw.format);
    const uid = str(raw.uid);
    if (!format || !uid) continue;
    entries.push({
      format,
      uid,
      name: str(raw.name) || uid,
      vendor: str(raw.vendor),
      version: str(raw.version),
      category: str(raw.category),
      numInputs: int(raw.numInputs),
      numOutputs: int(raw.numOutputs),
      hasEditor: raw.hasEditor === true,
      isInstrument: raw.isInstrument === true,
      acceptsMidi: raw.acceptsMidi === true,
      // `path` (ruta del archivo en la máquina del motor) viene en el catálogo, pero el remoto la descarta: no la
      // necesita (el motor resuelve el plugin por formato + uid) y no hay por qué guardarla en la tablet.
      sidechainChannels: int(raw.sidechainChannels),
      latencySamples48k: latencySamples(raw.latencySamples48k),
      latencyVariesWithBuffer: raw.latencyVariesWithBuffer === true,
      thumbnail: catalogThumbnail(raw.thumbnail)
    });
  }
  return entries;
}

/** Minúsculas y sin tildes: "Dinámica" se encuentra con "dinamica". */
export function normaliseSearch(text: string): string {
  return text
    .normalize('NFD')
    .replace(/[̀-ͯ]/g, '')
    .toLowerCase()
    .trim();
}

export interface CatalogFilter {
  query: string;
  /** `VST3`, `AU`, `CLAP`; vacío = todos. */
  format: string;
  /** Ocultar instrumentos (sólo se cargan efectos en un canal de entrada). */
  effectsOnly: boolean;
}

export const EMPTY_FILTER: CatalogFilter = { query: '', format: '', effectsOnly: false };

/** Búsqueda: cada palabra debe aparecer en el nombre, el fabricante, la categoría o el formato. Orden alfabético. */
export function filterCatalog(entries: readonly CatalogEntry[], filter: CatalogFilter): CatalogEntry[] {
  const words = normaliseSearch(filter.query).split(/\s+/).filter(Boolean);
  const result = entries.filter((entry) => {
    if (filter.format && entry.format !== filter.format) return false;
    if (filter.effectsOnly && entry.isInstrument) return false;
    if (words.length === 0) return true;
    const haystack = normaliseSearch(`${entry.name} ${entry.vendor} ${entry.category} ${entry.format}`);
    return words.every((word) => haystack.includes(word));
  });
  return result.sort((a, b) => a.name.localeCompare(b.name, 'es', { sensitivity: 'base' }) || a.format.localeCompare(b.format));
}

/** Formatos presentes en el catálogo, para los botones de filtro. */
export function catalogFormats(entries: readonly CatalogEntry[]): string[] {
  return [...new Set(entries.map((entry) => entry.format))].sort();
}

/** Clave estable de una entrada (el motor identifica un plugin por formato + uid). */
export function entryKey(entry: Pick<CatalogEntry, 'format' | 'uid'>): string {
  return `${entry.format}:${entry.uid}`;
}

/** Milisegundos con coma decimal y siempre una cifra (política única de latencias): "0,0 ms", "5,0 ms", "6,3 ms". */
export function formatMs(ms: number): string {
  return formatMsValue(ms);
}

/** Latencia del plugin en ms (`muestras a 48 kHz / 48`: en ms no depende de la tasa); null si no se midió. */
export function latencyMs(entry: Pick<CatalogEntry, 'latencySamples48k'>): number | null {
  return entry.latencySamples48k === null ? null : entry.latencySamples48k / 48;
}

/** Etiqueta de la fila: "0,7 ms" o "?" si el escáner no pudo medirla. */
export function latencyLabel(entry: Pick<CatalogEntry, 'latencySamples48k'>): string {
  const ms = latencyMs(entry);
  return ms === null ? '?' : formatMs(ms);
}

/** Texto largo para el lector de pantalla y la barra de acción: "Latencia 0,7 ms · varía con el buffer". */
export function latencyDescription(entry: Pick<CatalogEntry, 'latencySamples48k' | 'latencyVariesWithBuffer'>): string {
  const ms = latencyMs(entry);
  if (ms === null) return t('remote.library.latency.unmeasured');
  return entry.latencyVariesWithBuffer ? t('remote.library.latency.varies', { ms: formatMs(ms) }) : t('remote.library.latency', { ms: formatMs(ms) });
}

/** "Mono → Estéreo", "2 → 2". */
export function ioText(entry: CatalogEntry): string {
  const side = (n: number) => (n === 1 ? t('remote.library.io.mono') : n === 2 ? t('remote.library.io.stereo') : t('remote.library.io.channels', { n }));
  return `${side(entry.numInputs)} → ${side(entry.numOutputs)}`;
}

export interface ScanView {
  running: boolean;
  done: number;
  total: number;
  /** 0 a 1; 0 si aún no se sabe el total. */
  fraction: number;
  /** Nombre del archivo que se mira ahora (sin carpetas). */
  current: string;
  /** Resultado del último escaneo terminado, en una frase; vacío si no hay. */
  summary: string;
}

function baseName(path: string): string {
  const parts = path.split(/[\\/]/).filter(Boolean);
  return parts.length > 0 ? parts[parts.length - 1] : '';
}

export function projectScan(scanner: RawScanner | undefined): ScanView {
  const done = int(scanner?.filesDone);
  const total = int(scanner?.filesTotal);
  const last = scanner?.lastSummary;
  let summary = '';
  if (last && typeof last === 'object') {
    const found = int(last.found);
    const failures = Array.isArray(last.failures) ? last.failures.length : 0;
    const args = { count: found, failures };
    if (last.cancelled === true) summary = failures > 0 ? t('remote.library.scan.cancelledFailed', args) : t('remote.library.scan.cancelled', args);
    else summary = failures > 0 ? t('remote.library.scan.doneFailed', args) : t('remote.library.scan.done', args);
  }
  return {
    running: scanner?.running === true,
    done,
    total,
    fraction: total > 0 ? Math.min(1, done / total) : 0,
    current: baseName(str(scanner?.currentFile)),
    summary
  };
}

/** Posiciones de la cadena donde puede entrar un plugin: 1 = al principio, `length + 1` = al final. */
export function slotChoices(chainLength: number): { slot: number; label: string }[] {
  const choices: { slot: number; label: string }[] = [];
  for (let slot = 0; slot <= chainLength; slot++) {
    choices.push({
      slot,
      label: slot === chainLength ? (chainLength === 0 ? t('remote.library.slot.first') : t('remote.library.slot.end')) : slot === 0 ? t('remote.library.slot.start') : t('remote.library.slot.before', { n: slot + 1 })
    });
  }
  return choices;
}

/** La misma posición escrita en medio de una frase («Va a Voz · al final»): su propia clave, sin pasar a minúsculas lo ya traducido. */
export function slotInlineLabel(chainLength: number, slot: number): string {
  if (slot === chainLength) return chainLength === 0 ? t('remote.library.slot.inline.first') : t('remote.library.slot.inline.end');
  return slot === 0 ? t('remote.library.slot.inline.start') : t('remote.library.slot.inline.before', { n: slot + 1 });
}
