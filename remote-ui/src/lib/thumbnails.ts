// Miniaturas del editor de cada plugin (WS-082, ADR-0009 anexo B, docs/protocol.md §6 `plugin.thumbnail`). El estado sólo
// publica los metadatos (`plugins[id].thumbnail {revision, width, height, source}`); la imagen se pide una vez por
// `revision`, al ancho de la caja por el `devicePixelRatio`, y sólo para tarjetas visibles. La caché vive en memoria con
// tope (64 imágenes o 4 MB, la más antigua sale primero) y no vuelve a pedir lo que el motor contestó con
// `plugin.noThumbnail`. Sin DOM: el componente le pasa el `fetcher` y se suscribe a los cambios.

import type { ResultData } from './types';

export const THUMBNAIL_MAX_IMAGES = 64;
export const THUMBNAIL_MAX_BYTES = 4 * 1024 * 1024;

export interface PluginThumbnailMeta {
  revision: number;
  width: number;
  height: number;
  source: string;
}

/** Ancho que se pide al motor: el de la caja por el `devicePixelRatio`, a múltiplos de 64 y entre 64 y 640 px. */
export function thumbnailRequestWidth(boxWidthCss: number, devicePixelRatio: number): number {
  const wanted = Math.max(1, boxWidthCss) * Math.max(1, devicePixelRatio);
  const rounded = Math.ceil(wanted / 64) * 64;
  return Math.min(640, Math.max(64, rounded));
}

export type ThumbnailFetcher = (nodeId: string, maxWidth: number) => Promise<ResultData>;

interface Entry {
  nodeId: string;
  revision: number;
  width: number;
  url: string;
  bytes: number;
}

function keyOf(nodeId: string, revision: number, width: number): string {
  return `${nodeId}|${revision}|${width}`;
}

/** Lee la miniatura publicada en el estado; `null` si el motor no tiene ninguna. */
export function readThumbnailMeta(value: unknown): PluginThumbnailMeta | null {
  if (!value || typeof value !== 'object') return null;
  const raw = value as Record<string, unknown>;
  if (typeof raw.revision !== 'number' || !Number.isFinite(raw.revision)) return null;
  return {
    revision: raw.revision,
    width: typeof raw.width === 'number' ? raw.width : 0,
    height: typeof raw.height === 'number' ? raw.height : 0,
    source: typeof raw.source === 'string' ? raw.source : ''
  };
}

export class ThumbnailCache {
  /** Orden de inserción = orden de uso (lo último que se leyó va al final). */
  private readonly entries = new Map<string, Entry>();
  private readonly inflight = new Map<string, Promise<string | null>>();
  /** `nodeId|revision` que el motor contestó sin miniatura: no se vuelven a pedir. */
  private readonly none = new Set<string>();
  private readonly listeners = new Set<() => void>();
  private bytes = 0;
  /** Cuántas peticiones salieron al motor (las pruebas comprueban «una vez por revisión»). */
  requests = 0;

  constructor(
    private readonly fetcher: ThumbnailFetcher,
    private readonly limits: { images: number; bytes: number } = { images: THUMBNAIL_MAX_IMAGES, bytes: THUMBNAIL_MAX_BYTES }
  ) {}

  get size(): number {
    return this.entries.size;
  }

  get totalBytes(): number {
    return this.bytes;
  }

  subscribe(run: () => void): () => void {
    this.listeners.add(run);
    return () => {
      this.listeners.delete(run);
    };
  }

  private notify(): void {
    for (const listener of this.listeners) listener();
  }

  /** URL de datos de la imagen guardada para esa revisión (de ese ancho o de uno mayor), sin pedir nada. */
  peek(nodeId: string, revision: number, width: number): string | null {
    let found: Entry | undefined;
    for (const entry of this.entries.values()) {
      if (entry.nodeId === nodeId && entry.revision === revision && entry.width >= width) {
        if (!found || entry.width < found.width) found = entry;
      }
    }
    if (!found) return null;
    const key = keyOf(found.nodeId, found.revision, found.width);
    this.entries.delete(key); // la usada pasa a ser la más reciente
    this.entries.set(key, found);
    return found.url;
  }

  /** El motor ya dijo que no hay miniatura de esta revisión. */
  isMissing(nodeId: string, revision: number): boolean {
    return this.none.has(`${nodeId}|${revision}`);
  }

  /** Devuelve la miniatura, pidiéndola al motor sólo si no está guardada, no está en camino y no se sabe que falta. */
  async ensure(nodeId: string, revision: number, width: number): Promise<string | null> {
    const cached = this.peek(nodeId, revision, width);
    if (cached) return cached;
    if (this.isMissing(nodeId, revision)) return null;
    const flightKey = keyOf(nodeId, revision, width);
    const running = this.inflight.get(flightKey);
    if (running) return running;
    const job = this.load(nodeId, revision, width).finally(() => this.inflight.delete(flightKey));
    this.inflight.set(flightKey, job);
    return job;
  }

  private async load(nodeId: string, revision: number, width: number): Promise<string | null> {
    this.requests += 1;
    let result: ResultData;
    try {
      result = await this.fetcher(nodeId, width);
    } catch {
      return null; // sin enlace: se reintentará cuando la tarjeta vuelva a pedirla
    }
    const data = result.data as { mime?: unknown; data?: unknown } | undefined;
    if (!result.ok || !data || typeof data.data !== 'string' || typeof data.mime !== 'string' || !/^image\/(jpeg|png)$/.test(data.mime)) {
      // `plugin.noThumbnail` (nunca se abrió el editor), nodo desaparecido o respuesta ilegible: no se insiste.
      this.none.add(`${nodeId}|${revision}`);
      return null;
    }
    const url = `data:${data.mime};base64,${data.data}`;
    this.store({ nodeId, revision, width, url, bytes: Math.floor((data.data.length * 3) / 4) });
    this.notify();
    return url;
  }

  private store(entry: Entry): void {
    // Sólo se guarda la última revisión de cada nodo: las anteriores ya no se pedirán.
    for (const [key, old] of this.entries) {
      if (old.nodeId === entry.nodeId && old.revision !== entry.revision) this.drop(key, old);
    }
    const key = keyOf(entry.nodeId, entry.revision, entry.width);
    const previous = this.entries.get(key);
    if (previous) this.drop(key, previous);
    this.entries.set(key, entry);
    this.bytes += entry.bytes;
    while ((this.entries.size > this.limits.images || this.bytes > this.limits.bytes) && this.entries.size > 1) {
      const oldest = this.entries.entries().next().value as [string, Entry];
      this.drop(oldest[0], oldest[1]);
    }
  }

  private drop(key: string, entry: Entry): void {
    this.entries.delete(key);
    this.bytes -= entry.bytes;
  }

  /** WS-110: otro proceso del motor (instanceId nuevo): ids y revisiones pueden repetirse con otro contenido. */
  clear(): void {
    this.entries.clear();
    this.none.clear();
    this.bytes = 0;
    this.notify();
  }

  /** El plugin ya no existe (o se reemplazó): suelta todo lo suyo. */
  forget(nodeId: string): void {
    for (const [key, entry] of this.entries) if (entry.nodeId === nodeId) this.drop(key, entry);
    for (const key of [...this.none]) if (key.startsWith(`${nodeId}|`)) this.none.delete(key);
  }
}
