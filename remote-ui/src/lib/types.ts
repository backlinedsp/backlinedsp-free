// Tipos del protocolo (docs/protocol.md v1.0) y del documento de estado que usa el remoto. El documento se lee de forma
// tolerante (como StateProjection.cpp en la UI de escritorio): una clave ausente o de otro tipo da su valor por defecto.

export type JsonValue = null | boolean | number | string | JsonValue[] | { [key: string]: JsonValue };

export interface ErrorInfo {
  code: string;
  /** Texto en español del motor: el respaldo cuando el remoto no sabe componer el código en su idioma. */
  message: string;
  /** WS-334: datos del error (`form`, `max`, `channel`…) para componerlo con `engine.error.<code>`; ausente en motores antiguos. */
  args?: Record<string, JsonValue>;
  details?: unknown;
}

export interface ResultData {
  ok: boolean;
  revision: number;
  error?: ErrorInfo;
  data?: unknown;
}

export interface PatchOp {
  op: 'add' | 'replace' | 'remove';
  path: string;
  value?: unknown;
}

export interface DeltaCause {
  clientId?: number;
  id?: number;
  source?: string;
}

export interface EditionLimit {
  /** `null` = ilimitado. */
  max: number | null;
  used: number;
}

export interface Welcome {
  protocolVersion: string;
  engineVersion: string;
  product: string;
  instanceId: string;
  clientId: number;
  modules: string[];
  limits: Record<string, number | null>;
}

export interface NoticeMessage {
  level: 'info' | 'warning' | 'error';
  code: string;
  message: string;
  /** WS-334: datos del aviso para componerlo con `engine.notice.<code>`; ausente en motores antiguos. La identidad sigue en `message`. */
  args?: Record<string, JsonValue>;
  /** WS-257: causa de `solo.cleared` (`listenOutputsChanged`, `deviceChanged`, `listenChanged`); ausente si el motor no la sabe. */
  reason?: string;
  /** WS-257: plugin del que habla el aviso (`pl3`). El remoto no lo usa. */
  nodeId?: string;
  /** WS-257: canal o bus del que habla el aviso (`ch2`). El remoto no lo usa. */
  channelId?: string;
}

/** Documento de estado (`state.full.data.state`). Sólo las claves que el remoto usa. */
export interface StateDoc {
  /**
   * `panic` (WS-050): `since` en ms del reloj del motor (el de `pong.clockMs`), `null` = apagado. `audio` también trae `lastError` con
   * su `lastErrorCode`/`lastErrorArgs` (WS-334 3b, opcionales); se leen tolerantes en `projectDevice`.
   */
  engine?: { audio?: Record<string, unknown>; showLocked?: boolean; panic?: { on?: boolean; since?: number | null } };
  limits?: Record<string, EditionLimit>;
  session?: { id?: string; name?: string; path?: string | null; dirty?: boolean; readOnly?: boolean };
  channelOrder?: string[];
  channels?: Record<string, RawChannel>;
  plugins?: Record<string, RawPlugin>;
  snapshotOrder?: string[];
  snapshots?: Record<string, RawSnapshot>;
  activeSnapshot?: string | null;
  clients?: { clientId: number; kind: string; name: string }[];
  scanner?: RawScanner;
  network?: { lan?: boolean; port?: number; addresses?: string[] };
  /** Control externo (WS-018/WS-062): bindings y último mensaje MIDI. Sólo lectura en el remoto (WS-114 e). */
  control?: RawControl;
  /** WS-252: bus de escucha (por dónde suenan los solos). Un motor anterior no lo publica. */
  listen?: RawListen;
  /** WS-252: canales en solo y si suenan por la escucha o por la PA. */
  solo?: RawSolo;
}

export interface RawListen {
  designated?: boolean;
  outputs?: number[];
  point?: string;
  levelDb?: number;
  available?: boolean;
  reason?: string;
  missing?: number[];
  overlapping?: string[];
  freeOutputs?: number[];
}

export interface RawSolo {
  active?: string[];
  routing?: string;
}

export interface RawBinding {
  label?: string;
  /** `pc:1:5`, `cc:*:7`, `note:10:36` (tipo, canal 1-16 o `*`, número y, en `pc`, `:bNNN` de banco). */
  source?: string;
  action?: { kind?: string; snapshot?: string; step?: number; node?: string; param?: string; channel?: string; min?: number; max?: number; inverted?: boolean };
}

export interface RawControl {
  map?: {
    midiDevice?: string;
    bindingOrder?: string[];
    bindings?: Record<string, RawBinding>;
    osc?: { enabled?: boolean; inPort?: number; outHost?: string; outPort?: number };
  };
  learn?: { armed?: boolean };
  midiOpen?: boolean;
  oscOpen?: boolean;
  oscPort?: number;
  lastError?: string | null;
  /** WS-334 (3b): `lastError` con forma, para componerlo con `engine.status.<lastErrorCode>`; ausentes en motores antiguos y en textos del driver. */
  lastErrorCode?: string;
  lastErrorArgs?: Record<string, JsonValue>;
  lastMessage?: { kind?: string; channel?: number; number?: number; value?: number; ageMs?: number } | null;
}

export interface RawChannel {
  name?: string;
  color?: string;
  gainDb?: number;
  mute?: boolean;
  solo?: boolean;
  active?: boolean;
  in?: number[];
  out?: number[];
  chain?: string[];
  kind?: string;
  busWidth?: number | null;
  sends?: { id: string; to: string; pre?: boolean; gainDb?: number; mute?: boolean }[];
  shape?: string;
  latencySamples?: number;
  /** Nodos propios del routing libre (`sum`, `send`). */
  nodes?: { id: string; kind?: string }[];
  /** Cables del routing libre; vacío = canal lineal. `port` sólo aparece como `sidechain`. */
  routing?: { from: string; to: string; port?: string }[];
}

export interface RawScanner {
  running?: boolean;
  filesDone?: number;
  filesTotal?: number;
  currentFile?: string | null;
  lastSummary?: { found?: number; fromCache?: number; failures?: unknown[]; cancelled?: boolean } | null;
}

/** Plugin del catálogo (`plugins.catalog`); sin rutas de esta máquina. */
export interface CatalogEntry {
  format: string;
  uid: string;
  name: string;
  vendor: string;
  version: string;
  category: string;
  numInputs: number;
  numOutputs: number;
  hasEditor: boolean;
  isInstrument: boolean;
  acceptsMidi: boolean;
  /** Canales del bus de sidechain que declara el plugin; 0 = sin bus. */
  sidechainChannels: number;
  /** WS-048: latencia medida por el escáner a 48 kHz, en muestras; null = no se pudo medir ("?"). */
  latencySamples48k: number | null;
  /** WS-048: la latencia cambia con el tamaño del buffer. */
  latencyVariesWithBuffer: boolean;
  /** WS-086 (b): la última miniatura vista de ese tipo de plugin (`plugin.thumbnail {ref}`); null = ninguna. */
  thumbnail: { revision: number; width: number; height: number } | null;
}

export interface RawParam {
  name?: string;
  value?: number;
  text?: string;
  unit?: string;
  default?: number;
  steps?: number;
  flags?: string[];
  gesture?: { source: string; clientId?: number } | null;
}

/** Metadatos de la miniatura del editor (WS-086 b, `plugins[id].thumbnail`); nunca la imagen. */
export interface RawThumbnail {
  revision?: number;
  width?: number;
  height?: number;
  source?: string;
}

export interface RawPlugin {
  label?: string;
  /** `ready`, `loading`, `loadFailed`, `layoutUnsupported`, `formatUnavailable`, `notInCatalog` o `none`. */
  instance?: string;
  nonFiniteBlocks?: number;
  thumbnail?: RawThumbnail | null;
  bypass?: boolean;
  active?: boolean;
  missing?: boolean;
  hasEditor?: boolean;
  latencySamples?: number;
  ref?: { format?: string; uid?: string; name?: string; vendor?: string; version?: string };
  paramOrder?: string[];
  params?: Record<string, RawParam>;
}

export interface RawSnapshot {
  name?: string;
  color?: string;
  keyTrigger?: string;
  trigger?: { midi?: { type?: string; channel?: number; program?: number } } | null;
  /** Valores que guarda el snapshot (WS-025 b); sirven para contar «qué cambiará» (WS-081). */
  channels?: Record<string, { gainDb?: number; mute?: boolean }>;
  plugins?: Record<string, { bypass?: boolean; params?: Record<string, number> }>;
  sends?: Record<string, { gainDb?: number; mute?: boolean }>;
}
