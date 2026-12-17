// WS-315: casos que fijan el español de lo que pasó al catálogo. `collect(env)` recibe los módulos de UN árbol de código
// (el de antes de la tarea o el actual) y devuelve los textos que produce. `ws315-es-golden.json` es la salida del árbol
// anterior a WS-315 (commit b4378c1a) y `ws315.i18n.test.ts` exige que el árbol actual dé exactamente lo mismo en español.
// Sin DOM: las pantallas se pintan con `svelte/server` y se comparan sin comentarios de hidratación ni espacios repetidos.
// Para regenerar el golden (sólo si cambia un caso): extraer `remote-ui/src` de b4378c1a con `git archive` a `tests/.head315`, un test
// temporal que llame a `collectLibs`/`collectScreens` con los módulos de ese árbol y escriba el JSON; borrar después `tests/.head315`.
import { FakeSocket, createSocket, sampleDoc } from '../helpers';

type Env = Record<string, any>;

const WALL = '2026-12-10T21:04:00.000+01:00';

/** Documento de estado con todo lo que enseñan las pantallas de WS-315 (audio, cortes, escucha, mapping, escaneo). */
export function richDoc(variant = 'base'): any {
  const doc: any = sampleDoc();
  doc.engine.audio = {
    state: 'running', sampleRate: 48000, bufferSize: 64, effectiveBufferSize: 64, cpuLoad: 0.23, backend: 'Windows Audio',
    deviceName: 'Interfaz de ejemplo', inputDevice: 'Entrada de ejemplo', outputDevice: 'Salida de ejemplo',
    inputLatencySamples: 96, outputLatencySamples: 144,
    device: { inputNames: ['Entrada 1', 'Entrada 2'], outputNames: ['Salida 1', 'Salida 2', 'Salida 3', 'Salida 4'] },
    xruns: {
      total: 7, overload: 4, late: 2, driver: 1, startup: 3, interruptions: 1, lastSeq: 7,
      since: { wallTimeMs: 1699990000000, wallTime: WALL, reason: 'user' },
      last: { type: 'cut', seq: 7, kind: 'late', source: 'mock', valueMs: 23, periodMs: 2.7, msSinceStreamStart: 220000, driverXruns: 0, atMs: 88000, wallTimeMs: 1699999988000, wallTime: WALL }
    }
  };
  doc.plugins.pl1.instance = 'ready';
  doc.plugins.pl1.params['13'] = { name: 'Banda 1|Frecuencia', value: 0.2, text: '120 Hz', default: 0.2, steps: 0, flags: ['automatable'], gesture: { source: 'plugin' } };
  doc.plugins.pl1.params['14'] = { name: 'Zeta', value: 0.1, text: '0.1', default: 0.1, steps: 0, flags: [], gesture: null };
  doc.plugins.pl1.paramOrder = ['10', '11', '12', '13', '14'];
  doc.listen = { designated: true, outputs: [3, 4], point: 'pfl', levelDb: -10, available: true, reason: 'ok' };
  doc.solo = { active: [], routing: 'pa' };
  doc.control = {
    map: {
      midiDevice: 'Teclado de ejemplo',
      bindingOrder: ['b1', 'b2', 'b3', 'b4', 'b5', 'b6', 'b7', 'b8', 'b9', 'b10'],
      bindings: {
        b1: { source: 'pc:1:5:b129', action: { kind: 'recallSnapshot', snapshot: 'sn2' } },
        b2: { source: 'note:10:36', action: { kind: 'stepSnapshot', step: -1 } },
        b3: { source: 'note:10:38', action: { kind: 'stepSnapshot', step: 1 } },
        b4: { source: 'cc:*:7', action: { kind: 'setParam', node: 'pl1', param: '10', min: 0.2, max: 0.8, inverted: true } },
        b5: { source: 'cc:1:20', action: { kind: 'setBypass', node: 'pl2' } },
        b6: { source: 'note:1:40', action: { kind: 'setBypass', node: 'pl2' } },
        b7: { source: 'cc:2:21', action: { kind: 'setMute', channel: 'ch2' } },
        b8: { source: 'note:1:41', action: { kind: 'panic' } },
        b9: { source: 'pc:1:9', action: { kind: 'recallSnapshot', snapshot: 'sn9' } },
        b10: { source: 'cc:3:11', action: { kind: 'setParam', node: 'pl1', param: '12' } },
        b11: { source: 'cc:3:12', action: { kind: 'frobnicate' } },
        b12: { source: 'cc:3:13', action: { kind: 'setMute', channel: 'ch9' } },
        b13: { source: 'cc:3:14', action: { kind: 'setBypass', node: 'pl9' } }
      },
      osc: { enabled: true, inPort: 9000, outHost: '192.168.1.30', outPort: 9001 }
    },
    midiOpen: true, oscOpen: false, oscPort: 9000, lastError: null,
    lastMessage: { kind: 'controlChange', channel: 1, number: 7, value: 100, ageMs: 500 }
  };
  doc.control.map.bindingOrder.push('b11', 'b12', 'b13');
  doc.scanner = { running: false, lastSummary: { found: 3, failures: [{ path: 'x' }], cancelled: false } };
  doc.channels.ch1.routing = [{ from: 'in', to: 'pl1' }, { from: 'pl1', to: 'pl2' }, { from: 'pl2', to: 'pre' }];
  doc.channels.ch3.routing = [];
  doc.channels.ch2.routing = [{ from: 'ch1.in', to: 'pl3', port: 'sidechain' }, { from: 'in', to: 'pl3' }, { from: 'pl3', to: 'pre' }];
  doc.channels.ch2.nodes = [{ id: 'nd8', kind: 'sum' }, { id: 'nd9', kind: 'send' }];
  doc.channels.ch2.latencySamples = 48;
  doc.plugins.pl3.latencySamples = 24;
  if (variant === 'old') delete doc.engine.audio.xruns;
  if (variant === 'closed') doc.engine.audio = { state: 'closed', xruns: { total: 2, overload: 2, late: 0, driver: 0, startup: 0, interruptions: 0, last: null, since: null, lastSeq: 2 } };
  if (variant === 'none') doc.engine.audio.xruns = { total: 0, overload: 0, late: 0, driver: 0, startup: 0, interruptions: 0, since: { wallTimeMs: 1, wallTime: WALL, reason: 'open' }, last: null, lastSeq: 0 };
  if (variant === 'show') doc.engine.showLocked = true;
  if (variant === 'nolisten') doc.listen = { designated: false, outputs: [], point: 'pfl', levelDb: -10, available: false, reason: 'none' };
  if (variant === 'unavailable') doc.listen = { designated: true, outputs: [3], point: 'afl', levelDb: -6, available: false, reason: 'noDevice' };
  if (variant === 'empty') {
    doc.channelOrder = [];
    doc.channels = {};
    doc.plugins = {};
    doc.control = { map: { bindings: {}, bindingOrder: [] }, lastMessage: null };
  }
  return doc;
}

function connectedStore(env: Env, variant: string): any {
  FakeSocket.reset();
  const store = new env.RemoteStore({ url: 'ws://x/ws', clientName: 'Remoto de prueba', createSocket });
  store.connect('tok');
  const socket = FakeSocket.last;
  socket.open();
  socket.receive('welcome', { protocolVersion: '1.0', clientId: 7, product: 'BacklineDSP Free' });
  socket.receive('state.full', { revision: 5, state: richDoc(variant) });
  return store;
}

/** HTML sin comentarios de hidratación, sin las clases con hash de Svelte (dependen de la ruta del archivo) ni espacios repetidos. */
export function flat(html: string): string {
  return html.replace(/<!--[\s\S]*?-->/g, '').replace(/\s?\bsvelte-[a-z0-9]+\b/g, '').replace(/ class=""/g, '').replace(/<style[\s\S]*?<\/style>/g, '').replace(/\s+/g, ' ').replace(/> </g, '><').trim();
}

const CATALOG = [
  { format: 'VST3', uid: 'u1', name: 'Pro-Q 3', vendor: 'FabFilter', version: '3.2', category: 'Fx|EQ', numInputs: 2, numOutputs: 2, hasEditor: true, isInstrument: false, acceptsMidi: false, sidechainChannels: 2, latencySamples48k: 24, latencyVariesWithBuffer: false },
  { format: 'CLAP', uid: 'u2', name: 'Comp', vendor: 'ACME', version: '1.0', category: 'Fx|Dynamics', numInputs: 1, numOutputs: 1, hasEditor: true, isInstrument: false, acceptsMidi: false, sidechainChannels: 0, latencySamples48k: 0, latencyVariesWithBuffer: true },
  { format: 'VST3', uid: 'u3', name: 'Piano', vendor: 'ACME', version: '2.0', category: 'Instrument', numInputs: 0, numOutputs: 2, hasEditor: true, isInstrument: true, acceptsMidi: true, sidechainChannels: 0, latencySamples48k: null, latencyVariesWithBuffer: false },
  { format: 'AU', uid: 'u4', name: 'Delay', vendor: 'Otra casa', version: '1.1', category: 'Fx|Delay', numInputs: 2, numOutputs: 6, hasEditor: false, isInstrument: false, acceptsMidi: false, sidechainChannels: 0, latencySamples48k: 480, latencyVariesWithBuffer: false }
];

/** Los textos que producen las funciones de `lib/` que pasaron al catálogo. */
export function collectLibs(env: Env): Record<string, unknown> {
  const { cuts, mapping, library, channels, chain, listen, diagnostics, toasts, projection } = env;
  const out: Record<string, unknown> = {};

  // ---- cuts ----
  out['cuts.ago'] = [0, 999, 1000, 59_999, 60_000, 3_599_999, 3_600_000, 7_300_000, -5].map((ms) => cuts.agoText(ms));
  out['cuts.duration'] = [0, 499, 44_000, 59_999, 60_000, 220_000, 3_599_000, 3_600_000, 7_500_000, 7_200_000].map((ms) => cuts.durationText(ms));
  const sinces = ['user', 'deviceRestored', 'open'].flatMap((reason) => [WALL, ''].map((wallTime) => ({ wallTimeMs: 1, wallTime, reason })));
  out['cuts.since'] = sinces.map((since) => cuts.sinceText(since));
  out['cuts.empty'] = [null, ...sinces].map((since) => cuts.emptyText(since));
  out['cuts.resetDone'] = ['21:07', ''].map((x) => cuts.resetDoneText(x));
  out['cuts.causes'] = ['overload', 'late', 'driver'].flatMap((c) => [false, true].flatMap((mac) => [cuts.causeName(c, mac), cuts.causeSentence(c)]));
  out['cuts.kinds'] = ['overload', 'late', 'driver', 'startup', 'interruption'].flatMap((k) => [false, true].map((mac) => cuts.kindName(k, mac)));
  out['cuts.constants'] = [cuts.STARTUP_SENTENCE, cuts.INTERRUPTION_SENTENCE, cuts.OLD_ENGINE_TEXT, cuts.NOT_COUNTED_NOTE];
  const entry = (kind: string, valueMs: number, periodMs: number, since: number) => ({ seq: 1, kind, source: 's', valueMs, periodMs, msSinceStreamStart: since, driverXruns: 0, atMs: 1, wallTimeMs: 1, wallTime: WALL });
  out['cuts.last'] = ['overload', 'late', 'driver', 'startup', 'interruption'].flatMap((k) =>
    [0, 23.4].flatMap((v) => [false, true].map((mac) => cuts.lastText(entry(k, v, 2.7, 1000), 12_000, mac)))
  );
  out['cuts.detail'] = [0, 48000].flatMap((rate) => [-1, 220_000, 0].flatMap((since) => [0, 2.7].map((period) => cuts.lastDetailText(entry('late', 1, period, since), rate))));
  const ctxs = [
    { showMode: false, bufferSize: 0, bufferSizes: [], sampleRate: 0 },
    { showMode: false, bufferSize: 128, bufferSizes: [64, 128, 256, 512], sampleRate: 48000 },
    { showMode: true, bufferSize: 128, bufferSizes: [64, 128, 256], sampleRate: 48000 },
    { showMode: true, bufferSize: 512, bufferSizes: [128, 256, 512], sampleRate: 48000 }
  ];
  out['cuts.bufferStep'] = ctxs.map((c) => cuts.bufferStepText(c));
  const cutsOf = (total: number, overload: number, late: number, driver: number) => ({ known: true, total, overload, late, driver, startup: 0, interruptions: 0, since: null, last: null, lastSeq: 0 });
  const dists = [cutsOf(0, 0, 0, 0), cutsOf(2, 2, 0, 0), cutsOf(9, 9, 0, 0), cutsOf(9, 0, 9, 0), cutsOf(9, 0, 0, 9), cutsOf(10, 5, 3, 2), cutsOf(10, 2, 5, 3), cutsOf(10, 2, 3, 5), cutsOf(10, 5, 5, 0), cutsOf(7, 0, 4, 3)];
  const backends = ['unknown', 'windowsShared', 'windowsExclusive', 'asio', 'directSound', 'coreAudio'];
  out['cuts.advice'] = backends.flatMap((b) => dists.flatMap((d) => ctxs.map((c) => cuts.adviceFor(d, b, c))));
  out['cuts.backendKinds'] = ['Windows Audio', 'ASIO', 'DirectSound', 'Core Audio', 'WASAPI exclusivo', 'WASAPI', 'otro'].map((b) => cuts.backendKindOf(b));
  out['cuts.counter'] = [0, 1, 3, 1_000_000].map((n) => [cuts.counterText(n), cuts.counterAccessibleName(n, true), cuts.counterAccessibleName(n, false)]);

  // ---- channels ----
  out['channels.patch'] = [
    { bus: false, inputs: [1], outputs: [1] },
    { bus: false, inputs: [1, 2, 3], outputs: [1, 2, 5] },
    { bus: false, inputs: [], outputs: [1, 2] },
    { bus: false, inputs: [2], outputs: [] },
    { bus: false, inputs: [], outputs: [] },
    { bus: true, inputs: [], outputs: [5, 6] },
    { bus: true, inputs: [], outputs: [] }
  ].map((c) => channels.patchSummary(c));
  out['channels.buffer'] = [
    { bufferSize: 0, bufferMs: 0 },
    { bufferSize: 64, bufferMs: 0 },
    { bufferSize: 64, bufferMs: 1.3333 },
    { bufferSize: 1024, bufferMs: 21.3 }
  ].map((v) => channels.bufferText(v));
  const deviceStates = ['running', 'closed', 'starting', 'stopped', 'deviceLost', 'error', 'raro'];
  out['channels.device'] = deviceStates.map((state) => {
    const doc = richDoc();
    doc.engine.audio.state = state;
    const view = channels.projectDevice(doc);
    return [view.stateText, channels.cutsSummaryLine(view.cuts), channels.cutsSinceSuffix(view.cuts), channels.bufferText(view)];
  });
  out['channels.deviceOld'] = (() => {
    const view = channels.projectDevice(richDoc('old'));
    return [channels.cutsSummaryLine(view.cuts), channels.cutsSinceSuffix(view.cuts)];
  })();
  out['channels.sampleRate'] = [0, 44100, 48000].map((hz) => channels.sampleRateText(hz));

  // ---- chain ----
  const chainOf = (doc: any, id: string) => {
    const view = chain.projectChain(doc, id);
    return {
      shapeReason: view.shapeReason,
      nodes: view.nodes.map((n: any) => [n.id, n.label, n.badge]),
      sends: view.sends.map((s: any) => s.text),
      edges: chain.describeEdges(view)
    };
  };
  const doc = richDoc();
  out['chain.channels'] = ['ch1', 'ch2', 'ch3'].map((id) => chainOf(doc, id));
  const docShapes = richDoc();
  const shapes = ['linear', 'parallel', 'sidechainRouting', 'hostNodes', 'notAChain', 'otra'];
  out['chain.shapes'] = shapes.map((shape) => {
    docShapes.channels.ch1.shape = shape;
    return chain.projectChain(docShapes, 'ch1').shapeReason;
  });
  const docBus = richDoc();
  docBus.channels.ch1.sends = [{ id: 'nd1', to: 'ch3', pre: true, gainDb: -12, mute: false }, { id: 'nd2', to: 'ch3', pre: false, gainDb: 0, mute: false }];
  docBus.channels.ch2.sends = [{ id: 'nd3', to: 'ch3', pre: false, gainDb: 0, mute: false }, { id: 'nd4', to: 'pl1:sidechain', pre: false, gainDb: 0, mute: false }, { id: 'nd5', to: 'pl9:sidechain', pre: false, gainDb: 0, mute: false }];
  docBus.channels.ch3.routing = [{ from: 'ch1.in', to: 'pl3', port: 'sidechain' }];
  out['chain.bus'] = ['ch1', 'ch2', 'ch3'].map((id) => chainOf(docBus, id));
  const docSum = richDoc();
  docSum.channels.ch2.routing = [{ from: 'in', to: 'nd8' }, { from: 'pl3', to: 'nd8', port: 'sidechain' }, { from: 'nd8', to: 'pre' }];
  docSum.channels.ch1.routing = [{ from: 'in', to: 'pl1' }, { from: 'nd8', to: 'pl2', port: 'sidechain' }, { from: 'pl2', to: 'pre' }];
  docSum.channels.ch1.nodes = [{ id: 'nd8', kind: 'sum' }];
  out['chain.sums'] = ['ch1', 'ch2'].map((id) => chainOf(docSum, id));

  // ---- mapping ----
  out['mapping.sources'] = mapping.MAP_SOURCES.map((s: any) => [s.source, s.chip, s.label]);
  for (const variant of ['base', 'empty']) {
    const d = richDoc(variant);
    out[`mapping.rows.${variant}`] = mapping.projectMappingRows(d);
    out[`mapping.header.${variant}`] = mapping.mappingHeader(d, 3);
  }
  const headers = [
    { control: { map: { midiDevice: 'Teclado' }, midiOpen: false, lastMessage: { kind: 'programChange', channel: 2, number: 5 } } },
    { control: { map: { midiDevice: 'Teclado' }, midiOpen: true, lastMessage: { kind: 'note', channel: 3, number: 36, value: 90 } } },
    { control: { map: {}, lastMessage: null, lastError: 'MIDI roto' } }
  ];
  out['mapping.headers'] = headers.map((h) => mapping.mappingHeader(h as any, 1));
  out['mapping.parse'] = ['pc:1:5:b129', 'cc:*:7', 'note:10:36', 'x:1:1'].map((s) => mapping.parseSource(s));
  const base = mapping.projectMappingRows(richDoc());
  out['mapping.filter'] = [{ text: 'nota', source: null }, { text: 'recuperar cue', source: null }, { text: '', source: 'cc' }, { text: 'valor 100', source: null }, { text: 'zzz', source: null }].map((f) => mapping.filterMappingRows(base, f).map((r: any) => r.id));

  // ---- library ----
  const entries = library.parseCatalog({ plugins: CATALOG });
  out['library.latency'] = entries.flatMap((e: any) => [library.latencyDescription(e), library.latencyLabel(e), library.ioText(e)]);
  out['library.io'] = [0, 1, 2, 3, 8].map((n) => library.ioText({ numInputs: n, numOutputs: 2 }));
  const scans = [
    undefined,
    { running: false, lastSummary: { found: 3, failures: [], cancelled: false } },
    { running: false, lastSummary: { found: 1, failures: [{}], cancelled: false } },
    { running: false, lastSummary: { found: 0, failures: [{}, {}], cancelled: true } },
    { running: false, lastSummary: { found: 12, failures: [], cancelled: true } },
    { running: true, filesDone: 5, filesTotal: 10, currentFile: 'C:\\x\\Plugin.vst3' }
  ];
  out['library.scan'] = scans.map((s) => library.projectScan(s));
  out['library.slots'] = [0, 1, 2, 3].map((n) => ({
    labels: library.slotChoices(n).map((c: any) => [c.slot, c.label]),
    inline: library.slotChoices(n).map((c: any) => (library.slotInlineLabel ? library.slotInlineLabel(n, c.slot) : c.label.toLowerCase()))
  }));

  // ---- listen ----
  const fmt = projection.formatDb;
  const lv = (over: Record<string, unknown>) => ({ known: true, designated: true, outputs: [3, 4], afl: false, levelDb: -10, available: true, reason: 'ok', soloActive: [], soloOnListen: false, ...over });
  out['listen.summary'] = [
    lv({ designated: false }),
    lv({}),
    lv({ afl: true, outputs: [3] }),
    lv({ outputs: [3, 5] }),
    lv({ available: false }),
    lv({ available: false, afl: true, outputs: [], levelDb: -6 })
  ].map((l) => listen.listenSummary(l, fmt));

  // ---- diagnóstico, avisos ----
  out['diagnostics'] = [diagnostics.DIAGNOSTICS_EXPORT_LABEL, diagnostics.DIAGNOSTICS_PRIVACY_NOTICE];
  const long = 'Un aviso largo '.repeat(30);
  out['toasts'] = [toasts.TRUNCATED_MARK, toasts.displayToastText(long, 2), toasts.displayToastText(long, 6), toasts.displayToastText('corto', 2)];
  return out;
}

/** Las pantallas del grupo, pintadas en servidor y normalizadas. `env` incluye `render` y las pantallas. */
export function collectScreens(env: Env): Record<string, string> {
  // La hoja de cortes cuenta «hace N» desde la hora de pared del último corte (1699999988000): con el reloj real el golden caduca cada hora.
  const realNow = Date.now;
  Date.now = () => 1_700_000_000_000;
  try {
    return screensAt(env);
  } finally {
    Date.now = realNow;
  }
}

function screensAt(env: Env): Record<string, string> {
  const { render, C, projection, chain, library } = env;
  const noop = () => {};
  const out: Record<string, string> = {};
  const html = (component: unknown, props: Record<string, unknown>) => flat(render(component, { props }).body);
  const base = connectedStore(env, 'base');
  const model = base.current;
  const doc = richDoc();
  const plugin = (id: string) => projection.projectPlugin(doc, id);

  // Mini-panel: con y sin «+N más».
  const pl1 = plugin('pl1');
  out['mini.more'] = html(C.MiniPanel, { plugin: pl1, params: pl1.params.slice(0, 2), columns: 2, myClientId: 7, store: base, onopen: noop });
  out['mini.all'] = html(C.MiniPanel, { plugin: pl1, params: pl1.params, columns: 1, myClientId: 9, store: base, onopen: noop });

  // Canales: tablet y teléfono, con SHOW, con solos, vacío.
  for (const variant of ['base', 'show', 'empty']) {
    const m = connectedStore(env, variant).current;
    for (const interactive of [true, false]) out[`channels.${variant}.${interactive ? 'tablet' : 'phone'}`] = html(C.ChannelsScreen, { model: m, store: base, interactive });
  }

  // Cadena (mide el texto con un lienzo: un `document` de mentira sin contexto 2D, que mide 8 px por letra).
  const g = globalThis as any;
  const saved = { document: g.document, getComputedStyle: g.getComputedStyle };
  g.document = { createElement: () => ({ getContext: () => null }), body: {}, fonts: undefined };
  g.getComputedStyle = () => ({ fontFamily: 'sans-serif' });
  for (const id of ['ch1', 'ch2', 'ch3']) out[`chain.${id}`] = html(C.ChainScreen, { view: chain.projectChain(doc, id), channels: model.rack.channels, selected: id, onselect: noop, onopenplugin: noop, onaddplugin: noop });
  out['chain.gone'] = html(C.ChainScreen, { view: undefined, channels: model.rack.channels, selected: 'ch9', onselect: noop, onopenplugin: noop, onaddplugin: noop });
  g.document = saved.document;
  g.getComputedStyle = saved.getComputedStyle;

  // Plugin.
  for (const id of ['pl1', 'pl2', 'pl3']) out[`plugin.${id}`] = html(C.PluginScreen, { plugin: plugin(id), model, store: base, myClientId: 7, onback: noop });

  // Hoja de cortes.
  for (const variant of ['base', 'old', 'closed', 'none', 'show']) out[`cuts.${variant}`] = html(C.CortesSheet, { model: connectedStore(env, variant).current, store: base, onclose: noop });

  // Mapping.
  for (const variant of ['base', 'empty']) out[`mapping.${variant}`] = html(C.MappingScreen, { model: connectedStore(env, variant).current });

  // Ajustes.
  const appearance = { theme: 'estudio', density: 'auto' };
  out['settings'] = html(C.SettingsScreen, { store: base, model, appearance, onappearance: noop, onlanguage: noop });
  out['settings.log'] = html(C.SettingsScreen, { store: base, model: { ...model, toastLog: [{ id: 1, level: 'info', text: 'Aviso uno' }, { id: 2, level: 'error', text: 'Aviso dos', safety: true }] }, appearance: { theme: 'dark', density: 'touch' }, onappearance: noop, onlanguage: noop });

  // Biblioteca.
  const catalog = library.parseCatalog({ plugins: CATALOG });
  const lib = (m: any, target: string | null) => html(C.LibraryScreen, { model: m, store: base, target, ontarget: noop });
  out['library.target'] = lib({ ...model, catalog }, 'ch1');
  out['library.noTarget'] = lib({ ...model, catalog }, null);
  out['library.empty'] = lib({ ...model, catalog: [] }, 'ch2');
  out['library.loading'] = lib({ ...model, catalog: null, catalogLoading: true }, 'ch1');
  out['library.failed'] = lib({ ...model, catalog: null, catalogLoading: false }, 'ch1');
  out['library.scanning'] = lib({ ...model, catalog, scan: library.projectScan({ running: true, filesDone: 12, filesTotal: 40, currentFile: 'C:\\x\\Ejemplo.vst3' }) }, 'ch1');
  out['library.scanningUnknown'] = lib({ ...model, catalog, scan: library.projectScan({ running: true, filesDone: 0, filesTotal: 0 }) }, 'ch1');

  // Conexión.
  const conn = (status: string, detail: unknown, token = '') => html(C.ConnectScreen, { model: { ...model, doc: null, status, statusDetail: detail }, initialToken: token, onconnect: noop, onforget: noop });
  out['connect.idle'] = conn('idle', null);
  out['connect.connecting'] = conn('connecting', null, 'abc');
  out['connect.limit'] = conn('limit', { code: 'limit.remoteClients', message: '' });
  out['connect.invalid'] = conn('rejected', { code: 'auth.invalidToken', message: '' });
  out['connect.keyChanged'] = conn('rejected', { code: 'auth.keyChanged', message: '' });
  out['connect.other'] = conn('rejected', { code: 'x.y', message: 'Mensaje del motor' });
  out['connect.reconnecting'] = conn('reconnecting', null, 'abc');

  // «Más».
  out['more'] = html(C.MoreScreen, { onopen: noop });
  return out;
}
