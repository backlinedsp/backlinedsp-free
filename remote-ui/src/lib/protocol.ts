// Conexión con el motor por el protocolo de docs/protocol.md: hello con token, welcome, state.full, deltas, result por
// id, latido ping/pong cada 333 ms y reconexión (100 ms y luego 1, 2, 4… hasta 30 s). No toca el DOM: la UI recibe eventos.

import { t } from './i18n';
import type { ErrorInfo, NoticeMessage, PatchOp, ResultData, Welcome } from './types';

/** Lo mínimo que se necesita de un WebSocket; el global del navegador y el de `ws` lo cumplen. */
export interface SocketLike {
  send(data: string): void;
  close(): void;
  onopen: ((event: unknown) => void) | null;
  onmessage: ((event: { data: unknown }) => void) | null;
  onclose: ((event: unknown) => void) | null;
  onerror: ((event: unknown) => void) | null;
}

export type ConnStatus =
  | 'idle' // sin intentar todavía
  | 'connecting' // primer intento
  | 'connected' // hay welcome y estado
  | 'reconnecting' // se perdió el enlace: "Reconectando, el audio sigue"
  | 'rejected' // token, origen o versión no válidos: no se reintenta
  | 'limit'; // el motor ya tiene su remoto (limit.remoteClients): se reintenta despacio

export const PING_INTERVAL_MS = 333;
export const MISSED_PONGS_BEFORE_DROP = 3;
export const BACKOFF_FIRST_MS = 100;
/** WS-110: tras el primer reintento rápido, el retroceso arranca en 1 s y llega a 30 s (un motor relanzado tarda). */
export const BACKOFF_SLOW_START_MS = 1000;
export const BACKOFF_MAX_MS = 30000;
/** WS-110: código propio (no lo manda el motor) cuando `auth.invalidToken` llega tras haber estado conectado. */
export const KEY_CHANGED_CODE = 'auth.keyChanged';
export const LIMIT_RETRY_MS = 3000;
export const REQUEST_TIMEOUT_MS = 5000;
/** Cargar un plugin (`plugin.load`) responde cuando ya suena: los pesados tardan varios segundos. */
export const PLUGIN_LOAD_TIMEOUT_MS = 30000;
export const CLIENT_KIND = 'remote';
export const PROTOCOL_VERSION = '1.0';

/** Códigos con los que el motor cierra el handshake y que no se arreglan reintentando. */
const FATAL_CODES = new Set(['auth.invalidToken', 'auth.originRejected', 'protocol.versionMismatch']);

export interface ConnectionHandlers {
  onStatus(status: ConnStatus, detail?: ErrorInfo): void;
  onWelcome(welcome: Welcome): void;
  onFull(revision: number, state: unknown): void;
  onDelta(revision: number, ops: PatchOp[], cause?: { clientId?: number; id?: number; source?: string }): void;
  onNotice(notice: NoticeMessage): void;
  onLatency(ms: number): void;
  /** WS-050: reloj del motor (`pong.clockMs`) y el reloj local en que llegó, para contar el tiempo del pánico. */
  onClock?(clockMs: number, atMs: number): void;
  onError?(error: ErrorInfo): void;
  /** WS-082: trama de medidores (`meters`, hasta 30 Hz) para quien se haya suscrito con `meters.subscribe`. */
  onMeters?(data: Record<string, unknown>): void;
}

export interface ConnectionOptions {
  url: string;
  token: string;
  clientName: string;
  createSocket?: (url: string) => SocketLike;
  now?: () => number;
}

interface Pending {
  resolve(result: ResultData): void;
  reject(error: Error): void;
  timer: ReturnType<typeof setTimeout>;
}

/** WS-334: lectura tolerante de `args` (error o aviso): si no es un objeto se descarta y el mensaje cae en `message`. */
function tolerantArgs<T extends object>(info: T): T {
  if (!('args' in info)) return info;
  const args = (info as { args?: unknown }).args;
  if (typeof args === 'object' && args !== null && !Array.isArray(args)) return info;
  const { args: _dropped, ...rest } = info as T & { args?: unknown };
  return rest as T;
}

export class Connection {
  private socket: SocketLike | null = null;
  private status: ConnStatus = 'idle';
  private revision = -1;
  private nextId = 1;
  private pings = new Map<number, number>();
  private pingSeq = 0;
  private lastPongAt = 0;
  private pending = new Map<number, Pending>();
  private pingTimer: ReturnType<typeof setInterval> | null = null;
  private retryTimer: ReturnType<typeof setTimeout> | null = null;
  private backoff = BACKOFF_FIRST_MS;
  private everConnected = false;
  private stopped = true;
  private ready = false;
  private resyncPending = false;

  constructor(
    private readonly options: ConnectionOptions,
    private readonly handlers: ConnectionHandlers
  ) {}

  get currentStatus(): ConnStatus {
    return this.status;
  }

  get currentRevision(): number {
    return this.revision;
  }

  start(): void {
    if (!this.stopped) return;
    this.stopped = false;
    this.open();
  }

  /** Cierre a propósito: avisa con `bye` para que el motor no lo cuente como caída. */
  stop(): void {
    this.stopped = true;
    this.clearTimers();
    const socket = this.socket;
    this.socket = null;
    if (socket) {
      try {
        socket.send(JSON.stringify({ type: 'bye', data: { reason: 'user-quit' } }));
      } catch {
        /* el socket ya estaba cerrado */
      }
      socket.onclose = null;
      socket.close();
    }
    this.failPending(new Error(t('remote.error.disconnected')));
    this.setStatus('idle');
  }

  /** Pide un `state.full` nuevo (hueco de revisiones o delta que no encaja). */
  resync(): void {
    if (!this.ready || this.resyncPending) return;
    this.resyncPending = true;
    this.request('state.get', {}).catch(() => undefined);
  }

  /**
   * Envía un comando y resuelve con su `result` (ok o no). Rechaza si se corta la conexión o tarda más de `timeoutMs`
   * (5 s por defecto; cargar un plugin pesado puede tardar más y pide un plazo mayor).
   */
  request(type: string, data: Record<string, unknown> = {}, timeoutMs = REQUEST_TIMEOUT_MS): Promise<ResultData> {
    return new Promise<ResultData>((resolve, reject) => {
      const socket = this.socket;
      if (!socket || !this.ready) {
        reject(new Error(t('remote.error.noLink')));
        return;
      }
      const id = this.nextId++;
      const timer = setTimeout(() => {
        this.pending.delete(id);
        reject(new Error(t('remote.error.noResponse')));
      }, timeoutMs);
      this.pending.set(id, { resolve, reject, timer });
      try {
        socket.send(JSON.stringify({ type, id, data }));
      } catch (error) {
        clearTimeout(timer);
        this.pending.delete(id);
        reject(error instanceof Error ? error : new Error(String(error)));
      }
    });
  }

  // --- interno -----------------------------------------------------------------------------------------------

  private now(): number {
    return (this.options.now ?? Date.now)();
  }

  private setStatus(status: ConnStatus, detail?: ErrorInfo): void {
    if (this.status === status && !detail) return;
    this.status = status;
    this.handlers.onStatus(status, detail);
  }

  private open(): void {
    this.ready = false;
    this.resyncPending = false;
    this.revision = -1;
    if (this.status !== 'limit') this.setStatus(this.everConnected ? 'reconnecting' : 'connecting');
    let socket: SocketLike;
    try {
      socket = (this.options.createSocket ?? ((url: string) => new WebSocket(url) as unknown as SocketLike))(this.options.url);
    } catch {
      this.scheduleRetry(this.backoff);
      return;
    }
    this.socket = socket;
    socket.onopen = () => {
      if (this.socket !== socket) return;
      socket.send(
        JSON.stringify({
          type: 'hello',
          data: {
            protocolVersion: PROTOCOL_VERSION,
            clientKind: CLIENT_KIND,
            clientName: this.options.clientName,
            token: this.options.token
          }
        })
      );
    };
    socket.onmessage = (event) => {
      if (this.socket !== socket || typeof event.data !== 'string') return;
      this.handleText(event.data);
    };
    socket.onerror = () => undefined; // el cierre llega por onclose
    socket.onclose = () => {
      if (this.socket !== socket) return;
      this.socket = null;
      this.onLost();
    };
  }

  private onLost(): void {
    const wasReady = this.ready;
    this.ready = false;
    this.clearTimers(false);
    this.failPending(new Error(t('remote.error.connectionLost')));
    if (this.stopped) return;
    if (this.status === 'rejected' || this.status === 'limit') return; // ya decidido por el error del handshake
    this.setStatus('reconnecting');
    const delay = wasReady ? BACKOFF_FIRST_MS : this.backoff;
    this.backoff = Math.min(BACKOFF_MAX_MS, Math.max(BACKOFF_SLOW_START_MS, this.backoff * 2));
    this.scheduleRetry(delay);
  }

  private scheduleRetry(delay: number): void {
    if (this.retryTimer) clearTimeout(this.retryTimer);
    this.retryTimer = setTimeout(() => {
      this.retryTimer = null;
      if (!this.stopped) this.open();
    }, delay);
  }

  private clearTimers(retry = true): void {
    if (this.pingTimer) clearInterval(this.pingTimer);
    this.pingTimer = null;
    if (retry && this.retryTimer) clearTimeout(this.retryTimer);
    if (retry) this.retryTimer = null;
    this.pings.clear();
  }

  private failPending(error: Error): void {
    for (const [, entry] of this.pending) {
      clearTimeout(entry.timer);
      entry.reject(error);
    }
    this.pending.clear();
  }

  private handleText(text: string): void {
    let message: { type?: string; id?: number; data?: Record<string, unknown> };
    try {
      message = JSON.parse(text);
    } catch {
      return;
    }
    const data = (message.data ?? {}) as Record<string, any>;
    switch (message.type) {
      case 'welcome':
        this.handlers.onWelcome(data as unknown as Welcome);
        return;
      case 'state.full': {
        this.revision = Number(data.revision);
        this.resyncPending = false;
        const firstFull = !this.ready;
        this.ready = true;
        this.everConnected = true;
        this.backoff = BACKOFF_FIRST_MS;
        this.handlers.onFull(this.revision, data.state);
        if (firstFull) {
          this.startPing();
          this.setStatus('connected');
        }
        return;
      }
      case 'delta': {
        const revision = Number(data.revision);
        if (!this.ready || revision <= this.revision) return; // viejo o aún sin estado
        if (revision !== this.revision + 1) {
          this.resync();
          return;
        }
        this.revision = revision;
        this.handlers.onDelta(revision, (data.ops ?? []) as PatchOp[], data.cause as never);
        return;
      }
      case 'result': {
        if (data.error && typeof data.error === 'object') data.error = tolerantArgs(data.error);
        const id = Number(message.id);
        const entry = this.pending.get(id);
        if (!entry) return;
        clearTimeout(entry.timer);
        this.pending.delete(id);
        entry.resolve(data as unknown as ResultData);
        return;
      }
      case 'pong':
        this.onPong(data);
        return;
      case 'notice':
        this.handlers.onNotice(tolerantArgs(data) as unknown as NoticeMessage);
        return;
      case 'error':
        this.onEngineError(tolerantArgs(data) as unknown as ErrorInfo);
        return;
      case 'meters':
        this.handlers.onMeters?.(data);
        return;
      default:
        return; // lo desconocido
    }
  }

  private onEngineError(error: ErrorInfo): void {
    if (!this.ready) {
      // Error del handshake: el motor cierra el socket justo después.
      if (FATAL_CODES.has(error.code)) {
        this.stopped = true;
        // WS-110: si ya estuvo conectado, la llave cambió porque el motor se reinició con otra: se dice aparte.
        const changed = error.code === 'auth.invalidToken' && this.everConnected;
        this.setStatus('rejected', changed ? { ...error, code: KEY_CHANGED_CODE } : error);
      } else if (error.code === 'limit.remoteClients') {
        this.setStatus('limit', error);
        this.scheduleRetry(LIMIT_RETRY_MS);
      } else {
        this.setStatus('reconnecting', error);
      }
      return;
    }
    this.handlers.onError?.(error);
  }

  private startPing(): void {
    this.clearTimers(false);
    this.lastPongAt = this.now();
    this.pingTimer = setInterval(() => {
      const socket = this.socket;
      if (!socket || !this.ready) return;
      if (this.now() - this.lastPongAt > MISSED_PONGS_BEFORE_DROP * PING_INTERVAL_MS) {
        // Motor colgado o red caída: se cierra para reconectar.
        socket.onclose = null;
        this.socket = null;
        try {
          socket.close();
        } catch {
          /* ya cerrado */
        }
        this.onLost();
        return;
      }
      const seq = ++this.pingSeq;
      this.pings.set(seq, this.now());
      socket.send(JSON.stringify({ type: 'ping', data: { seq } }));
    }, PING_INTERVAL_MS);
  }

  private onPong(data: Record<string, any>): void {
    this.lastPongAt = this.now();
    const sentAt = this.pings.get(Number(data.seq));
    if (sentAt !== undefined) {
      this.pings.delete(Number(data.seq));
      this.handlers.onLatency(Math.max(0, this.lastPongAt - sentAt));
    }
    if (typeof data.clockMs === 'number' && data.clockMs > 0) this.handlers.onClock?.(data.clockMs, this.lastPongAt);
    // El `pong` lleva la revisión del motor: si va por delante hubo un delta perdido.
    if (typeof data.revision === 'number' && data.revision > this.revision) this.resync();
  }
}
