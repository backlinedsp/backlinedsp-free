// Vista Cadena del remoto (WS-037 b), sólo lectura: nodos y cables de un canal con su forma. Es el equivalente en
// TypeScript de buildChainState() de la UI de escritorio (core/ui/src/rack/ChainState.cpp): mismos nodos (entrada,
// fuentes externas, plugins, sumas y envíos propios, pre, trim, salida), mismas columnas por orden topológico y los
// mismos cables fijos que añade siempre el motor. Los ids de los nodos son los extremos del protocolo (`in`, `pl3`,
// `nd5`, `ch2.in`, `pre`, `trim`) más `out`; un envío de otro canal que llega a este bus es `send:<canal>:<id>`.
// Latencias: sólo las que el motor publica (por plugin y por canal); no se inventa una latencia por ruta.

import { portsText } from './channels';
import { formatMsValue } from './format';
import { t } from './i18n';
import { channelLabel } from './projection';
import type { RawChannel, StateDoc } from './types';

export type ChainNodeKind = 'input' | 'external' | 'plugin' | 'sum' | 'send' | 'pre' | 'trim' | 'output';

export interface ChainNode {
  id: string;
  kind: ChainNodeKind;
  label: string;
  /** Sólo `plugin`: id del plugin para abrir su pantalla. */
  pluginId: string | null;
  bypass: boolean;
  missing: boolean;
  /** Sólo `plugin`: latencia propia en milisegundos (0 = ninguna o desconocida). */
  latencyMs: number;
  /** "KEY ← 1 Voz" en el plugin que recibe una key; en Entrada y Salida, su puerto ("Ent 2", "Sal 1-2"). */
  badge: string;
  column: number;
  row: number;
}

export interface ChainEdge {
  from: string;
  to: string;
  sidechain: boolean;
  /** Lo añade siempre el motor (pre → trim → salida, envíos que llegan a un bus). */
  fixed: boolean;
}

export interface ChainSend {
  id: string;
  /** "→ Bus FX" o "→ Key de Comp · 1 Voz". */
  text: string;
  pre: boolean;
  gainDb: number;
  mute: boolean;
}

export interface ChainView {
  channelId: string;
  name: string;
  color: string | null;
  bus: boolean;
  shape: string;
  shapeReason: string;
  /** El canal guarda cables propios (se edita en la app de escritorio). */
  freeForm: boolean;
  nodes: ChainNode[];
  edges: ChainEdge[];
  sends: ChainSend[];
  columnCount: number;
  rowCount: number;
  /** Latencia del canal en ms según el motor; 0 si no la publica. */
  totalLatencyMs: number;
}

/** Por qué un canal no es una cadena simple (las mismas frases que la tira del Rack); vacío si no se conoce. */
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

const SIDECHAIN_SUFFIX = ':sidechain';

function text(value: unknown, fallback = ''): string {
  return typeof value === 'string' ? value : fallback;
}

function num(value: unknown, fallback = 0): number {
  return typeof value === 'number' && Number.isFinite(value) ? value : fallback;
}

function colorOrNull(value: unknown): string | null {
  return typeof value === 'string' && /^#[0-9a-fA-F]{6}$/.test(value) ? value : null;
}

/** `ch3.in` → "ch3"; cualquier otra cosa → null. */
function externalChannel(endpoint: string): string | null {
  const match = /^(ch[0-9]+)\.in$/.exec(endpoint);
  return match ? match[1] : null;
}

function sampleRate(doc: StateDoc): number {
  const rate = num((doc.engine?.audio as Record<string, unknown> | undefined)?.sampleRate, 48000);
  return rate > 0 ? rate : 48000;
}

/** Fuentes de la key de un plugin: canales con un envío a su sidechain o un cable `sidechain` hacia él. */
function sidechainBadge(doc: StateDoc, pluginId: string): string {
  const sources: string[] = [];
  const add = (name: string) => {
    if (!sources.includes(name)) sources.push(name);
  };
  for (const [channelId, channel] of Object.entries(doc.channels ?? {})) {
    const own = channelLabel(doc, channelId);
    if (channel.sends?.some((send) => send.to === `${pluginId}${SIDECHAIN_SUFFIX}`)) add(own);
    for (const cable of channel.routing ?? []) {
      if (cable.port !== 'sidechain' || cable.to !== pluginId) continue;
      const other = externalChannel(cable.from);
      if (other) add(channelLabel(doc, other));
      else if (cable.from === 'in' || cable.from === 'trim' || cable.from === 'pre') add(own);
      else if (/^pl[0-9]+$/.test(cable.from)) add(text(doc.plugins?.[cable.from]?.label, cable.from));
      else add(t('remote.chain.sumSource'));
    }
  }
  return sources.length === 0 ? '' : t('remote.key.badge', { channel: sources.join(', ') });
}

function sendTarget(doc: StateDoc, to: string): string {
  if (to.endsWith(SIDECHAIN_SUFFIX)) {
    const pluginId = to.slice(0, -SIDECHAIN_SUFFIX.length);
    const owner = Object.entries(doc.channels ?? {}).find(([, channel]) => channel.chain?.includes(pluginId));
    const plugin = text(doc.plugins?.[pluginId]?.label, pluginId);
    return owner
      ? t('remote.send.toKeyOwner', { plugin, channel: channelLabel(doc, owner[0]) })
      : t('remote.send.toKey', { plugin });
  }
  return t('remote.send.to', { channel: text(doc.channels?.[to]?.name, to) });
}

/** Vista Cadena de un canal; undefined si no existe. `doc` nulo = aún sin estado. */
export function projectChain(doc: StateDoc | null, channelId: string): ChainView | undefined {
  const channel: RawChannel | undefined = doc?.channels?.[channelId];
  if (!doc || !channel) return undefined;

  const bus = channel.kind === 'bus';
  const shape = text(channel.shape, 'linear');
  const explicit = (channel.routing ?? []).filter((cable) => typeof cable?.from === 'string' && typeof cable?.to === 'string');
  const rate = sampleRate(doc);
  const nodes: ChainNode[] = [];
  const index = new Map<string, number>();
  const add = (partial: Partial<ChainNode> & Pick<ChainNode, 'id' | 'kind' | 'label'>) => {
    index.set(partial.id, nodes.length);
    nodes.push({ pluginId: null, bypass: false, missing: false, latencyMs: 0, badge: '', column: 0, row: 0, ...partial });
  };

  // WS-200: la Entrada y la Salida dicen su puerto en lectura («Ent 2», «Sal 1-2»); un bus recibe «Envíos».
  const inPorts = portsText((channel.in ?? []).filter((n): n is number => typeof n === 'number'));
  const outPorts = portsText((channel.out ?? []).filter((n): n is number => typeof n === 'number'));
  add({
    id: 'in',
    kind: 'input',
    label: bus ? t('remote.chain.node.busInput') : t('remote.chain.node.input'),
    badge: bus ? t('remote.chain.node.sends') : inPorts ? t('remote.channels.patch.in', { ports: inPorts }) : t('remote.chain.node.noInput')
  });

  // Fuentes de otros canales: la entrada de otro canal que alimenta una key por routing...
  const normalise = (endpoint: string) => (externalChannel(endpoint) === channelId ? 'in' : endpoint);
  for (const cable of explicit) {
    const other = externalChannel(cable.from);
    if (other && other !== channelId && !index.has(cable.from)) {
      add({ id: cable.from, kind: 'external', label: t('remote.chain.node.inputOf', { name: channelLabel(doc, other) }) });
    }
  }
  // ... y los envíos de otros canales que llegan a este bus.
  const incoming: string[] = [];
  if (bus) {
    for (const [otherId, other] of Object.entries(doc.channels ?? {})) {
      if (otherId === channelId) continue;
      for (const send of other.sends ?? []) {
        if (send.to !== channelId) continue;
        const id = `send:${otherId}:${send.id}`;
        const name = channelLabel(doc, otherId);
        add({ id, kind: 'external', label: send.pre ? t('remote.chain.node.sendFromPre', { name }) : t('remote.chain.node.sendFromPost', { name }) });
        incoming.push(id);
      }
    }
  }

  for (const pluginId of channel.chain ?? []) {
    const plugin = doc.plugins?.[pluginId];
    const missing = !plugin || plugin.missing === true;
    add({
      id: pluginId,
      kind: 'plugin',
      label: text(plugin?.label, plugin ? pluginId : '?'),
      pluginId,
      bypass: plugin?.bypass === true,
      missing,
      latencyMs: missing ? 0 : (num(plugin?.latencySamples) * 1000) / rate,
      badge: sidechainBadge(doc, pluginId)
    });
  }

  let sums = 0;
  let sendNodes = 0;
  for (const node of channel.nodes ?? []) {
    if (typeof node?.id !== 'string') continue;
    const isSend = node.kind === 'send';
    add({ id: node.id, kind: isSend ? 'send' : 'sum', label: isSend ? t('remote.chain.node.send', { n: ++sendNodes }) : t('remote.chain.node.sum', { n: ++sums }) });
  }

  add({ id: 'pre', kind: 'pre', label: t('remote.chain.node.pre') });
  add({ id: 'trim', kind: 'trim', label: t('remote.chain.node.fader') });
  add({
    id: 'out',
    kind: 'output',
    label: t('remote.chain.node.output'),
    badge: outPorts ? t('remote.channels.patch.out', { ports: outPorts }) : t('remote.chain.node.noOutput')
  });

  // Cables: los del routing o, si no hay, la cadena lineal; y los que añade siempre el motor.
  const edges: ChainEdge[] = [];
  const addEdge = (from: string, to: string, sidechain: boolean, fixed: boolean) => {
    if (index.has(from) && index.has(to)) edges.push({ from, to, sidechain, fixed });
  };
  if (explicit.length > 0) {
    for (const cable of explicit) addEdge(normalise(cable.from), normalise(cable.to), cable.port === 'sidechain', false);
  } else {
    const order = ['in', ...(channel.chain ?? []), 'pre'];
    for (let i = 0; i + 1 < order.length; i++) addEdge(order[i], order[i + 1], false, false);
  }
  for (const id of incoming) addEdge(id, 'in', false, true);
  addEdge('pre', 'trim', false, true);
  addEdge('trim', 'out', false, true);

  assignGrid(nodes, edges, index);

  return {
    channelId,
    name: text(channel.name, channelId),
    color: colorOrNull(channel.color),
    bus,
    shape,
    shapeReason: shapeReasonOf(shape),
    freeForm: explicit.length > 0,
    nodes,
    edges,
    sends: (channel.sends ?? []).map((send) => ({
      id: send.id,
      text: sendTarget(doc, send.to),
      pre: send.pre === true,
      gainDb: num(send.gainDb),
      mute: send.mute === true
    })),
    columnCount: nodes.reduce((max, node) => Math.max(max, node.column + 1), 0),
    rowCount: nodes.reduce((max, node) => Math.max(max, node.row + 1), 0),
    totalLatencyMs: (num(channel.latencySamples) * 1000) / rate
  };
}

/**
 * Columnas por orden topológico estable (se coloca siempre el primer nodo cuyos orígenes ya están colocados; una fuente
 * va en la 0), con pre, trim y salida en las tres últimas. Filas por orden de creación dentro de cada columna. Un ciclo
 * (sesión mal formada) apila lo que queda en la columna 1.
 */
function assignGrid(nodes: ChainNode[], edges: ChainEdge[], index: Map<string, number>): void {
  const preds: number[][] = nodes.map(() => []);
  for (const edge of edges) preds[index.get(edge.to)!].push(index.get(edge.from)!);
  const column = nodes.map(() => 0);
  const done = nodes.map(() => false);
  let placed = 0;
  while (placed < nodes.length) {
    let progress = false;
    for (let i = 0; i < nodes.length && !progress; i++) {
      if (done[i] || !preds[i].every((p) => done[p])) continue;
      const kind = nodes[i].kind;
      column[i] =
        preds[i].length === 0 ? (kind === 'input' || kind === 'external' ? 0 : 1) : Math.max(...preds[i].map((p) => column[p])) + 1;
      done[i] = true;
      placed++;
      progress = true;
    }
    if (!progress) {
      for (let i = 0; i < nodes.length; i++) {
        if (!done[i]) {
          column[i] = 1;
          done[i] = true;
          placed++;
        }
      }
    }
  }
  const [pre, trim, out] = ['pre', 'trim', 'out'].map((id) => index.get(id)!);
  let maxOther = 0;
  for (let i = 0; i < nodes.length; i++) if (i !== pre && i !== trim && i !== out) maxOther = Math.max(maxOther, column[i]);
  column[pre] = maxOther + 1;
  column[trim] = maxOther + 2;
  column[out] = maxOther + 3;

  const used = new Map<number, number>();
  nodes.forEach((node, i) => {
    node.column = column[i];
    node.row = used.get(column[i]) ?? 0;
    used.set(column[i], node.row + 1);
  });
}

// --- geometría del lienzo SVG ------------------------------------------------------------------------------------

export const NODE_WIDTH = 176;
export const NODE_HEIGHT = 64; // >= 56 px: cada nodo de plugin se puede tocar
export const COLUMN_GAP = 56;
export const ROW_GAP = 16;
export const CANVAS_PADDING = 16;

export interface Rect {
  x: number;
  y: number;
  width: number;
  height: number;
}

export interface EdgeShape {
  from: string;
  to: string;
  sidechain: boolean;
  fixed: boolean;
  /** Curva de Bézier de la salida del origen a la entrada del destino. */
  path: string;
}

export interface ChainGeometry {
  width: number;
  height: number;
  rects: Record<string, Rect>;
  edges: EdgeShape[];
}

export function chainGeometry(view: ChainView): ChainGeometry {
  const rects: Record<string, Rect> = {};
  for (const node of view.nodes) {
    rects[node.id] = {
      x: CANVAS_PADDING + node.column * (NODE_WIDTH + COLUMN_GAP),
      y: CANVAS_PADDING + node.row * (NODE_HEIGHT + ROW_GAP),
      width: NODE_WIDTH,
      height: NODE_HEIGHT
    };
  }
  const edges = view.edges.map((edge) => {
    const a = rects[edge.from];
    const b = rects[edge.to];
    const x1 = a.x + a.width;
    const y1 = a.y + a.height / 2;
    const x2 = b.x;
    const y2 = b.y + b.height / 2;
    const reach = Math.max(COLUMN_GAP / 2, Math.abs(x2 - x1) / 2);
    return {
      from: edge.from,
      to: edge.to,
      sidechain: edge.sidechain,
      fixed: edge.fixed,
      path: `M ${x1} ${y1} C ${x1 + reach} ${y1}, ${x2 - reach} ${y2}, ${x2} ${y2}`
    };
  });
  return {
    width: CANVAS_PADDING * 2 + view.columnCount * NODE_WIDTH + Math.max(0, view.columnCount - 1) * COLUMN_GAP,
    height: CANVAS_PADDING * 2 + view.rowCount * NODE_HEIGHT + Math.max(0, view.rowCount - 1) * ROW_GAP,
    rects,
    edges
  };
}

/** Los cables como frases ("Entrada → Comp (key)"): alternativa en texto al dibujo, para lectores de pantalla. */
export function describeEdges(view: ChainView): string[] {
  const label = (id: string) => view.nodes.find((node) => node.id === id)?.label ?? id;
  return view.edges.map((edge) =>
    edge.sidechain ? t('remote.chain.edgeKey', { from: label(edge.from), to: label(edge.to) }) : t('remote.chain.edge', { from: label(edge.from), to: label(edge.to) })
  );
}

/** "1,3 ms" o "" si no hay latencia que enseñar. */
export function formatLatency(ms: number): string {
  if (!(ms > 0.05)) return '';
  return formatMsValue(ms);
}
