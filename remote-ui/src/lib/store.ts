// Estado de la app: une la conexión con el protocolo, el documento de estado (espejo del motor, nunca una copia
// optimista) y la proyección que pintan las vistas. Cumple el contrato de store de Svelte (`subscribe`), así que los
// componentes lo usan como `$store`. Los comandos devuelven el `result`; los fallos salen como avisos en pantalla.

import { PatchError, applyPatch } from './jsonpatch';
import { Connection, PLUGIN_LOAD_TIMEOUT_MS, type ConnStatus, type SocketLike } from './protocol';
import { diagnosticsFileName, diagnosticsMime, downloadTextFile, parseDiagnosticsReport } from './diagnostics';
import { isLockedByShowMode } from './showPolicy';
import { noticeText } from './listen';
import { composeEngineText } from './engineText';
import { logToast, pushToast, type ToastItem } from './toasts';
import { PanicTapGate, type PanicClock } from './panic';
import { t } from './i18n';
import { parseCatalog, projectScan, type ScanView } from './library';
import { METER_POINTS, METER_RATE_HZ, MeterBus, parseMeters } from './meters';
import { ThumbnailCache } from './thumbnails';
import { neighbourSnapshot, projectRack, type RackView } from './projection';
import type { CatalogEntry, ErrorInfo, NoticeMessage, PatchOp, ResultData, StateDoc, Welcome } from './types';

export type Toast = ToastItem;

export interface Model {
  status: ConnStatus;
  statusDetail: ErrorInfo | null;
  /** WS-110: reloj local en que empezó la reconexión en curso; `null` si no se está reconectando. */
  reconnectingSince: number | null;
  doc: StateDoc | null;
  revision: number;
  welcome: Welcome | null;
  latencyMs: number | null;
  toasts: Toast[];
  /** Registro de los últimos avisos con su texto completo (Ajustes › Últimos avisos); sobrevive al recorte del aviso. */
  toastLog: Toast[];
  rack: RackView;
  /** Catálogo de plugins del motor; `null` hasta pedirlo (la biblioteca lo pide al abrirse). */
  catalog: CatalogEntry[] | null;
  catalogLoading: boolean;
  /** Escaneo de plugins en marcha o resultado del último. */
  scan: ScanView;
  /** WS-050: último reloj del motor recibido en un `pong` (para "pánico activo desde hace N s"). */
  panicClock: PanicClock | null;
}

/** Lo que hace falta de un plugin para cargarlo: formato y uid, más lo descriptivo del catálogo si se tiene. */
export interface PluginToLoad {
  format: string;
  uid: string;
  name?: string;
  vendor?: string;
  version?: string;
}

export interface StoreOptions {
  url: string;
  clientName: string;
  createSocket?: (url: string) => SocketLike;
  now?: () => number;
}

/** Texto propio del remoto para los códigos que ya traduce (textos cortos de tableta); `null` si el código no tiene. */
function ownErrorText(code: string): string | null {
  switch (code) {
    case 'show.locked':
      return t('remote.error.showLocked');
    case 'limit.remoteClients':
      return t('remote.error.remoteClients');
    case 'limit.pluginInstances':
      return t('remote.error.pluginInstances');
    case 'plugin.layoutUnsupported':
      return t('remote.error.pluginLayoutUnsupported');
    case 'engine.busy':
      return t('remote.error.engineBusy');
    case 'notFound.plugin':
      return t('remote.error.pluginNotFound');
    case 'auth.invalidToken':
      return t('remote.error.invalidToken');
    case 'auth.keyChanged':
      return t('remote.error.keyChanged');
    case 'auth.originRejected':
      return t('remote.error.originRejected');
    case 'protocol.versionMismatch':
      return t('remote.error.versionMismatch');
    default:
      return null;
  }
}

/**
 * Texto de un error del protocolo en el idioma del remoto (WS-334 c4). Orden: 1) la clave propia `remote.error.*` de los
 * códigos que ya traduce; 2) el texto compuesto con `args` y el catálogo del motor; 3) el `message` del motor (español);
 * 4) el `code`. Excepción: `plugin.loadFailed` va «compuesto → `message` → `remote.error.pluginLoadFailed`», porque el
 * `message` lleva el detalle del plugin. Lo que dicen el plugin, el driver o el sistema no se traduce.
 */
export function describeError(error: ErrorInfo): string {
  if (error.code === 'plugin.loadFailed') {
    return composeEngineText('error', error.code, error.args, error.message) || t('remote.error.pluginLoadFailed');
  }
  return ownErrorText(error.code) ?? (composeEngineText('error', error.code, error.args, error.message) || error.code);
}

const THROTTLE_MS = 30;

export class RemoteStore {
  private model: Model;
  private readonly listeners = new Set<(model: Model) => void>();
  private connection: Connection | null = null;
  private toastId = 0;
  private metersOn = false;
  /** Niveles de los medidores (WS-082): bus aparte del modelo, para que un nivel nuevo no repinte el rack. */
  readonly meters = new MeterBus();
  /** Miniaturas de plugin (WS-082): una petición por revisión, caché con tope. */
  readonly thumbnails = new ThumbnailCache((id, maxWidth) => this.request('plugin.thumbnail', thumbnailRequest(id, maxWidth)));
  private readonly throttles = new Map<string, { timer: ReturnType<typeof setTimeout> | null; latest: number }>();

  constructor(private readonly options: StoreOptions) {
    this.model = {
      status: 'idle',
      statusDetail: null,
      reconnectingSince: null,
      doc: null,
      revision: 0,
      welcome: null,
      latencyMs: null,
      toasts: [],
      toastLog: [],
      rack: projectRack(null),
      catalog: null,
      catalogLoading: false,
      scan: projectScan(undefined),
      panicClock: null
    };
  }

  // --- contrato de store de Svelte ---------------------------------------------------------------------------

  subscribe(run: (model: Model) => void): () => void {
    this.listeners.add(run);
    run(this.model);
    return () => {
      this.listeners.delete(run);
    };
  }

  get current(): Model {
    return this.model;
  }

  private update(patch: Partial<Model>): void {
    this.model = { ...this.model, ...patch };
    for (const listener of this.listeners) listener(this.model);
  }

  // --- conexión ----------------------------------------------------------------------------------------------

  connect(token: string): void {
    this.disconnect();
    this.connection = new Connection(
      { url: this.options.url, token, clientName: this.options.clientName, createSocket: this.options.createSocket, now: this.options.now },
      {
        onStatus: (status, detail) => {
          const keepDetail = status === 'rejected' || status === 'limit' || status === 'reconnecting';
          // WS-110: desde cuándo se está reconectando (para «Reconectando con el motor… 12 s»).
          const reconnectingSince =
            status === 'reconnecting' ? (this.model.reconnectingSince ?? (this.options.now ?? Date.now)()) : null;
          // WS-179 H4: al caer (o cambiar) el enlace el armado del pánico se olvida; tras reconectar hay que volver a armar.
          if (status !== 'connected') this.panicGate.reset();
          this.update({ status, statusDetail: detail ?? (keepDetail ? this.model.statusDetail : null), reconnectingSince });
        },
        onWelcome: (welcome) => {
          this.metersOn = false; // socket nuevo: hay que volver a suscribirse
          // WS-110: otro instanceId = otro proceso del motor; las miniaturas de antes ya no valen (mismos ids, otro contenido).
          const previous = this.model.welcome?.instanceId;
          if (previous && welcome.instanceId && previous !== welcome.instanceId) this.thumbnails.clear();
          this.update({ welcome });
        },
        onFull: (revision, state) => {
          const doc = (state && typeof state === 'object' ? state : {}) as StateDoc;
          const wasScanning = this.model.scan.running;
          this.update({ doc, revision, rack: projectRack(doc), scan: projectScan(doc.scanner) });
          if (wasScanning && !this.model.scan.running) void this.loadCatalog();
          this.subscribeMeters();
        },
        onMeters: (data) => this.meters.publish(parseMeters(data)),
        onDelta: (revision, ops) => this.applyDelta(revision, ops),
        onNotice: (notice) => this.toast(noticeLevel(notice), noticeText(notice)),
        onLatency: (ms) => this.update({ latencyMs: ms }),
        onClock: (clockMs, atMs) => this.update({ panicClock: { clockMs, atMs } }),
        onError: (error) => this.toast('error', describeError(error))
      }
    );
    this.connection.start();
  }

  disconnect(): void {
    for (const entry of this.throttles.values()) if (entry.timer) clearTimeout(entry.timer);
    this.throttles.clear();
    this.connection?.stop();
    this.connection = null;
    this.panicGate.reset();
    this.metersOn = false;
    this.meters.clear();
    this.update({
      status: 'idle',
      statusDetail: null,
      reconnectingSince: null,
      doc: null,
      revision: 0,
      welcome: null,
      latencyMs: null,
      rack: projectRack(null),
      catalog: null,
      catalogLoading: false,
      scan: projectScan(undefined),
      panicClock: null
    });
  }

  /** `meters.subscribe` una vez por conexión: canales, salidas y plugins a 30 Hz como mucho. */
  private subscribeMeters(): void {
    if (this.metersOn || !this.connection) return;
    this.metersOn = true;
    void this.connection.request('meters.subscribe', { rateHz: METER_RATE_HZ, points: [...METER_POINTS] }).catch(() => {
      this.metersOn = false;
    });
  }

  private applyDelta(revision: number, ops: PatchOp[]): void {
    if (!this.model.doc) return;
    try {
      const doc = applyPatch(this.model.doc, ops);
      const wasScanning = this.model.scan.running;
      this.update({ doc, revision, rack: projectRack(doc), scan: projectScan(doc.scanner) });
      // Al terminar un escaneo el catálogo cambió: se vuelve a pedir (no va en el estado por tamaño).
      if (wasScanning && !this.model.scan.running) void this.loadCatalog();
    } catch (error) {
      if (error instanceof PatchError) this.connection?.resync();
      else throw error;
    }
  }

  // --- avisos ------------------------------------------------------------------------------------------------

  /** `safety`: aviso de seguridad (pánico); no lo desplaza ninguno informativo (`lib/toasts.ts`). */
  toast(level: Toast['level'], text: string, safety = false): void {
    const item: Toast = { id: ++this.toastId, level, text, ...(safety ? { safety: true } : {}) };
    this.update({ toasts: pushToast(this.model.toasts, item), toastLog: logToast(this.model.toastLog, item) });
  }

  dismissToast(id: number): void {
    this.update({ toasts: this.model.toasts.filter((toast) => toast.id !== id) });
  }

  // --- comandos ----------------------------------------------------------------------------------------------

  /** Envía un comando y devuelve su `result` tal cual (ok o con error), sin avisos. Rechaza si no hay conexión. */
  request(type: string, data: Record<string, unknown> = {}, timeoutMs?: number): Promise<ResultData> {
    if (!this.connection) return Promise.reject(new Error(t('remote.error.noLink')));
    return this.connection.request(type, data, timeoutMs);
  }

  /** Envía un comando. `null` si no hubo conexión o el motor lo rechazó (el aviso ya salió en pantalla). */
  async send(type: string, data: Record<string, unknown> = {}, timeoutMs?: number): Promise<ResultData | null> {
    if (!this.connection) return null;
    try {
      const result = await this.connection.request(type, data, timeoutMs);
      if (!result.ok) {
        this.toast('error', result.error ? describeError(result.error) : t('remote.error.rejected'), type === 'panic.set');
        return null;
      }
      return result;
    } catch (error) {
      this.toast('error', error instanceof Error ? error.message : String(error), type === 'panic.set');
      return null;
    }
  }

  /**
   * WS-051 (b): pide `diagnostics.report` y entrega el texto a `save` (por defecto, la descarga del navegador). Vale en
   * modo SHOW (sólo lee). Devuelve el nombre del archivo, o null si falló (el aviso ya salió en pantalla).
   */
  async exportDiagnostics(
    save: (fileName: string, text: string, mime: string) => void = downloadTextFile,
    now: Date = new Date()
  ): Promise<string | null> {
    const result = await this.send('diagnostics.report', { format: 'markdown', includeNotices: true });
    if (!result) return null;
    const report = parseDiagnosticsReport(result.data);
    if (!report) {
      this.toast('error', t('remote.diagnostics.unreadable'));
      return null;
    }
    const fileName = diagnosticsFileName(now, report.format);
    try {
      save(fileName, report.text, diagnosticsMime(report.format));
    } catch (error) {
      this.toast('error', t('remote.diagnostics.saveFailed', { reason: error instanceof Error ? error.message : String(error) }));
      return null;
    }
    this.toast('info', t('remote.diagnostics.downloaded', { file: fileName }));
    return fileName;
  }

  /** ¿Se rechazaría ahora este comando por el modo SHOW? La UI lo usa para atenuar el control. */
  isLocked(type: string, data: Record<string, unknown> = {}): boolean {
    return this.model.rack.showLocked && isLockedByShowMode(type, data);
  }

  /** Valor de un parámetro: como mucho cada 30 ms, y siempre el último al soltar (`flush`). */
  setParam(pluginId: string, paramId: string, value: number, flush = false): void {
    const key = `${pluginId}/${paramId}`;
    let entry = this.throttles.get(key);
    if (!entry) {
      entry = { timer: null, latest: value };
      this.throttles.set(key, entry);
    }
    entry.latest = value;
    const fire = () => {
      entry!.timer = null;
      void this.send('param.set', { nodeId: pluginId, paramId, value: entry!.latest });
    };
    if (flush) {
      if (entry.timer) clearTimeout(entry.timer);
      fire();
      return;
    }
    if (!entry.timer) entry.timer = setTimeout(fire, THROTTLE_MS);
  }

  gesture(pluginId: string, paramId: string, phase: 'begin' | 'end'): Promise<ResultData | null> {
    return this.send('param.gesture', { nodeId: pluginId, paramId, phase });
  }

  setPluginBypass(pluginId: string, bypass: boolean): Promise<ResultData | null> {
    return this.send('plugin.bypass', { nodeId: pluginId, bypass });
  }

  setChannelMute(channelId: string, mute: boolean): Promise<ResultData | null> {
    return this.send('channel.set', { channelId, mute });
  }

  setChannelSolo(channelId: string, solo: boolean): Promise<ResultData | null> {
    return this.send('channel.solo', { channelId, solo });
  }

  /** «B» de la tira: bypass de toda la cadena del canal (como el escritorio: activo si todos sus plugins lo están). */
  async setChainBypass(channelId: string, bypass: boolean): Promise<void> {
    const chain = this.model.doc?.channels?.[channelId]?.chain ?? [];
    await Promise.all(chain.map((pluginId) => this.setPluginBypass(pluginId, bypass)));
  }

  /** Trim del canal en dB; igual que los parámetros, se agrupa cada 30 ms. */
  setChannelTrim(channelId: string, gainDb: number, flush = false): void {
    const key = `trim/${channelId}`;
    let entry = this.throttles.get(key);
    if (!entry) {
      entry = { timer: null, latest: gainDb };
      this.throttles.set(key, entry);
    }
    entry.latest = gainDb;
    const fire = () => {
      entry!.timer = null;
      void this.send('channel.set', { channelId, gainDb: entry!.latest });
    };
    if (flush) {
      if (entry.timer) clearTimeout(entry.timer);
      fire();
      return;
    }
    if (!entry.timer) entry.timer = setTimeout(fire, THROTTLE_MS);
  }

  recallSnapshot(snapshotId: string): Promise<ResultData | null> {
    return this.send('snapshot.recall', { snapshotId });
  }

  stepSnapshot(step: 1 | -1): Promise<ResultData | null> {
    const target = neighbourSnapshot(this.model.rack.snapshots, step);
    return target ? this.recallSnapshot(target) : Promise.resolve(null);
  }

  saveSnapshot(name: string): Promise<ResultData | null> {
    return this.send('snapshot.save', { name });
  }

  updateSnapshot(snapshotId: string): Promise<ResultData | null> {
    return this.send('snapshot.update', { snapshotId });
  }

  deleteSnapshot(snapshotId: string): Promise<ResultData | null> {
    return this.send('snapshot.delete', { snapshotId });
  }

  setShowMode(on: boolean): Promise<ResultData | null> {
    return this.send('show.set', { on });
  }

  /** Puerta de doble toque COMPARTIDA por todos los botones de PÁNICO (barra y Directo; WS-179 F7). */
  private readonly panicGate = new PanicTapGate();

  /**
   * Toque en cualquier botón de PÁNICO: encender es un toque; apagar exige dos toques seguidos (en el mismo botón o en el otro).
   * Sin enlace no se envía nada y se avisa (el estado mostrado puede estar desfasado).
   */
  panicTap(): void {
    if (this.model.status !== 'connected') {
      this.panicGate.reset();
      this.toast('error', t('remote.panic.toast.offline'), true);
      return;
    }
    switch (this.panicGate.tap(this.model.rack.panic.on, this.now())) {
      case 'on':
        void this.setPanic(true);
        break;
      case 'arm':
        this.toast('info', t('remote.panic.toast.arm'), true);
        break;
      case 'off':
        void this.setPanic(false);
        break;
    }
  }

  /** `panic.set` (WS-050): bypass global sin clics. Nunca lo bloquea el modo SHOW. */
  setPanic(on: boolean): Promise<ResultData | null> {
    return this.send('panic.set', { on });
  }

  /**
   * `audio.resetXruns` (WS-153 c): pone a cero el contador de cortes de audio. No cambia el audio ni la sesión: lo permite el
   * modo SHOW. El historial del motor se conserva (gana una marca de reinicio).
   */
  resetXruns(): Promise<ResultData | null> {
    return this.send('audio.resetXruns', {});
  }

  /** Hora local que usa el store (la inyectada en las pruebas, o la del sistema). */
  now(): number {
    return (this.options.now ?? Date.now)();
  }

  // --- biblioteca de plugins (WS-037 b) ----------------------------------------------------------------------

  /** Pide el catálogo (`plugins.catalog`). Sin efecto si ya hay una petición en curso. */
  async loadCatalog(): Promise<void> {
    if (!this.connection || this.model.catalogLoading) return;
    this.update({ catalogLoading: true });
    const result = await this.send('plugins.catalog');
    this.update({ catalog: result ? parseCatalog(result.data) : this.model.catalog, catalogLoading: false });
  }

  /** `plugin.load`: el motor responde cuando el plugin ya suena. Devuelve el id del nodo nuevo o `null`. */
  async loadPlugin(channelId: string, plugin: PluginToLoad, slot?: number): Promise<string | null> {
    // Se manda la referencia del catálogo con su nombre: sin él, el motor titularía el slot con el uid del plugin. La ruta
    // del archivo no se manda (el motor la conoce por su catálogo).
    const ref: Record<string, string> = { format: plugin.format, uid: plugin.uid };
    for (const key of ['name', 'vendor', 'version'] as const) {
      const value = plugin[key];
      if (value) ref[key] = value;
    }
    const data: Record<string, unknown> = { channelId, ref };
    if (slot !== undefined) data.slot = slot;
    const result = await this.send('plugin.load', data, PLUGIN_LOAD_TIMEOUT_MS);
    const nodeId = (result?.data as { nodeId?: unknown } | undefined)?.nodeId;
    return result ? (typeof nodeId === 'string' ? nodeId : '') : null;
  }

  startScan(rescanAll = false): Promise<ResultData | null> {
    return this.send('scanner.start', { rescanAll });
  }

  cancelScan(): Promise<ResultData | null> {
    return this.send('scanner.cancel');
  }
}

function noticeLevel(notice: NoticeMessage): Toast['level'] {
  return notice.level === 'error' ? 'error' : notice.level === 'warning' ? 'warning' : 'info';
}

/** Datos de `plugin.thumbnail`: por `nodeId`, o por `ref` (formato + uid) para la miniatura de catálogo (`ref:FORMATO:uid`). */
export function thumbnailRequest(id: string, maxWidth: number): Record<string, unknown> {
  if (id.startsWith('ref:')) {
    const rest = id.slice(4);
    const cut = rest.indexOf(':');
    return { ref: { format: rest.slice(0, cut), uid: rest.slice(cut + 1) }, maxWidth };
  }
  return { nodeId: id, maxWidth };
}
