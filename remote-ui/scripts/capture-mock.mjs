// WS-311: capturas del remoto SIN el motor real. Un motor de pega mínimo (HTTP para `dist/` y WebSocket en `/ws`, con el
// protocolo de docs/protocol.md reducido a hello/welcome, state.full, ping/pong y result vacío) sirve un estado de ejemplo;
// Chrome en headless (perfil propio, puerto de depuración efímero en loopback, sin ventana ni entrada simulada) fotografía
// las pantallas del remoto en el idioma pedido por `?lang=` (WS-311: Rack, Directo y Cues; WS-315: el resto, con variantes del
// estado de ejemplo y toques por JavaScript DENTRO de la página headless; nunca entrada sobre el escritorio). No arranca backlinedsp-cli ni la app, no abre dispositivos de audio.
// Uso: node scripts/capture-mock.mjs <carpeta de salida> [--dist <carpeta>] [--langs es,en,qps-ploc] [--prefix <texto>] [--shots a,b]
// Variables: BACKLINEDSP_CHROMIUM, BACKLINEDSP_TEST_TMP (carpeta temporal DENTRO del repositorio).
// `Date.now` se congela en la página para que la latencia («Conectado · 0 ms») no cambie de una captura a otra.
import { spawn } from 'node:child_process';
import { createReadStream, existsSync, mkdirSync, statSync, writeFileSync } from 'node:fs';
import { createServer } from 'node:http';
import { extname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import WebSocket, { WebSocketServer } from 'ws';
import { makeScratchDir, redirectSystemTmp, removeScratchDir } from './scratch.mjs';

const root = resolve(fileURLToPath(new URL('..', import.meta.url)));
const arg = (name, fallback) => {
  const i = process.argv.indexOf(name);
  return i >= 0 ? process.argv[i + 1] : fallback;
};
const out = resolve(process.argv[2] && !process.argv[2].startsWith('--') ? process.argv[2] : join(root, 'capturas'));
const dist = resolve(arg('--dist', join(root, 'dist')));
const langs = arg('--langs', 'es,en,qps-ploc').split(',');
const prefix = arg('--prefix', '');
const onlyList = arg('--shots', '').split(',').filter(Boolean);
const only = onlyList.length > 0 ? onlyList : null; // sólo esas capturas (por nombre)
const chrome = [
  process.env.BACKLINEDSP_CHROMIUM,
  'C:/Program Files/Google/Chrome/Application/chrome.exe',
  'C:/Program Files (x86)/Google/Chrome/Application/chrome.exe',
  'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe'
].filter(Boolean).find((p) => existsSync(p));
if (!chrome || !existsSync(join(dist, 'index.html'))) {
  console.error(`Faltan requisitos (chromium: ${chrome ?? 'no'}, dist: ${existsSync(join(dist, 'index.html'))}).`);
  process.exit(2);
}
mkdirSync(out, { recursive: true });
redirectSystemTmp();
const scratch = makeScratchDir('capture-mock');

// ---- Estado de ejemplo (el de tests/helpers.ts, ampliado para las pantallas de WS-315) ----
const baseDoc = {
  engine: {
    audio: {
      state: 'running', sampleRate: 48000, bufferSize: 64, effectiveBufferSize: 64, cpuLoad: 0.23, backend: 'Windows Audio',
      deviceName: 'Interfaz de ejemplo', inputDevice: 'Entrada de ejemplo', outputDevice: 'Salida de ejemplo',
      inputLatencySamples: 96, outputLatencySamples: 144,
      device: { inputNames: ['Entrada 1', 'Entrada 2'], outputNames: ['Salida 1', 'Salida 2', 'Salida 3', 'Salida 4'] },
      xruns: {
        total: 7, overload: 4, late: 2, driver: 1, startup: 3, interruptions: 1, lastSeq: 7,
        since: { wallTimeMs: 1699990000000, wallTime: '2026-12-10T21:04:00.000+01:00', reason: 'user' },
        last: { type: 'cut', seq: 7, kind: 'late', source: 'mock', valueMs: 23, periodMs: 2.7, msSinceStreamStart: 220000, driverXruns: 0, atMs: 88000, wallTimeMs: 1699999988000, wallTime: '2026-12-10T21:12:00.000+01:00' }
      }
    },
    showLocked: false
  },
  limits: { channels: { used: 3, max: 4 }, pluginInstances: { used: 3, max: 5 }, remoteClients: { used: 1, max: 1 } },
  session: { id: 's1', name: 'Bar La Ruta', path: null, dirty: true, readOnly: false },
  channelOrder: ['ch1', 'ch2', 'ch3'],
  channels: {
    ch1: { name: 'Voz principal', color: '#E0A030', in: [1], out: [1], gainDb: -3, mute: false, active: true, chain: ['pl1', 'pl2'], kind: 'input', sends: [{ id: 'nd1', to: 'ch3', pre: false, gainDb: -12, mute: false }], shape: 'linear' },
    ch2: { name: 'Guitarra', color: '#30A0E0', in: [2], out: [2], gainDb: 0, mute: true, active: true, chain: ['pl3'], kind: 'input', sends: [{ id: 'nd2', to: 'pl2:sidechain', pre: true, gainDb: 0, mute: false }], shape: 'sidechainRouting' },
    ch3: { name: 'Bus FX', color: '#A060E0', in: [], out: [5, 6], gainDb: 0, mute: false, active: true, chain: [], kind: 'bus', busWidth: 2, sends: [], shape: 'linear' }
  },
  plugins: {
    pl1: {
      label: 'EQ voz', bypass: false, active: true, missing: false, instance: 'ready', latencySamples: 24, ref: { format: 'VST3', name: 'Pro-Q 3', vendor: 'FabFilter' },
      paramOrder: ['10', '11', '12', '13', '14', '15', '16', '17', '18', '19', '20'],
      params: {
        '10': { name: 'Gain', value: 0.5, text: '0.0 dB', unit: 'dB', default: 0.5, steps: 0, flags: ['automatable'], gesture: null },
        '11': { name: 'Frequency', value: 0.4, text: '1.0 kHz', default: 0.4, steps: 0, flags: ['automatable'], gesture: null },
        '12': { name: 'Q', value: 0.3, text: '1.2', default: 0.3, steps: 0, flags: ['automatable'], gesture: null },
        '13': { name: 'Mode', value: 0, text: 'Suave', steps: 3, flags: ['automatable', 'discrete'], gesture: { source: 'client', clientId: 9 } },
        '14': { name: 'Output', value: 0.7, text: '-2.0 dB', unit: 'dB', default: 0.7, steps: 0, flags: ['automatable'], gesture: { source: 'plugin' } },
        '15': { name: 'Mix', value: 1, text: '100 %', default: 1, steps: 0, flags: ['automatable'], gesture: null },
        '16': { name: 'Banda 1|Frecuencia', value: 0.2, text: '120 Hz', default: 0.2, steps: 0, flags: ['automatable'], gesture: null },
        '17': { name: 'Banda 1|Ganancia', value: 0.5, text: '0.0 dB', default: 0.5, steps: 0, flags: ['automatable'], gesture: null },
        '18': { name: 'Banda 2|Frecuencia', value: 0.6, text: '4.0 kHz', default: 0.6, steps: 0, flags: ['automatable'], gesture: null },
        '19': { name: 'Banda 2|Ganancia', value: 0.5, text: '0.0 dB', default: 0.5, steps: 0, flags: ['automatable'], gesture: null },
        '20': { name: 'Zeta', value: 0.1, text: '0.1', default: 0.1, steps: 0, flags: [], gesture: null }
      }
    },
    pl2: { label: 'Compresor', bypass: true, active: true, missing: false, instance: 'ready', latencySamples: 0, ref: { format: 'CLAP', name: 'Comp', vendor: 'ACME' }, paramOrder: [], params: {} },
    pl3: { label: 'Reverb', bypass: false, active: false, missing: true, ref: { format: 'VST3' }, paramOrder: [], params: {} }
  },
  snapshotOrder: ['sn1', 'sn2', 'sn3'],
  snapshots: {
    sn1: { name: 'Canción 1', color: '#E0A030', keyTrigger: 'F1', trigger: { midi: { type: 'programChange', channel: 1, program: 0 } } },
    sn2: { name: 'Canción 2', color: '', keyTrigger: '' },
    sn3: { name: 'Final', color: '#30A0E0', keyTrigger: '' }
  },
  activeSnapshot: 'sn1',
  listen: { designated: true, outputs: [3, 4], point: 'pfl', levelDb: -10, available: true, reason: 'ok' },
  solo: { active: [], routing: 'pa' },
  control: {
    map: {
      midiDevice: 'Teclado de ejemplo',
      bindingOrder: ['b1', 'b2', 'b3', 'b4', 'b5', 'b6', 'b7', 'b8', 'b9'],
      bindings: {
        b1: { source: 'pc:1:5:b129', action: { kind: 'recallSnapshot', snapshot: 'sn2' } },
        b2: { source: 'note:10:36', action: { kind: 'stepSnapshot', step: -1 } },
        b3: { source: 'note:10:38', action: { kind: 'stepSnapshot', step: 1 } },
        b4: { source: 'cc:*:7', action: { kind: 'setParam', node: 'pl1', param: '10', min: 0.2, max: 0.8, inverted: true } },
        b5: { source: 'cc:1:20', action: { kind: 'setBypass', node: 'pl2' } },
        b6: { source: 'note:1:40', action: { kind: 'setBypass', node: 'pl2' } },
        b7: { source: 'cc:2:21', action: { kind: 'setMute', channel: 'ch2' } },
        b8: { source: 'note:1:41', action: { kind: 'panic' } },
        b9: { source: 'pc:1:9', action: { kind: 'recallSnapshot', snapshot: 'sn9' } }
      },
      osc: { enabled: true, inPort: 9000, outHost: '192.168.1.30', outPort: 9001 }
    },
    midiOpen: true, oscOpen: false, oscPort: 9000, lastError: null,
    lastMessage: { kind: 'controlChange', channel: 1, number: 7, value: 100, ageMs: 500 }
  },
  scanner: { running: false, lastSummary: { found: 3, failures: [{ path: 'x' }], cancelled: false } },
  clients: [{ clientId: 7, kind: 'remote', name: 'Remoto web' }],
  network: { lan: true, port: 9470, addresses: ['192.168.1.20'] }
};
// WS-347: con el inglés de captura los datos de ejemplo (sesión, canales, plugins, cues, dispositivos) salen con los nombres
// de escenario en inglés de WS-333 (la misma lista que core/ui/tests/CaptureSession.h).
// Sólo cambian estos datos de ejemplo: el texto de la interfaz sale del catálogo del remoto y lo que manda el motor (`message`)
// no se toca. En español (y en el pseudo-idioma) los datos son exactamente los de siempre.
const SAMPLE_EN = {
  'Bar La Ruta': 'The Anchor', 'Voz principal': 'Lead Vox', 'Guitarra': 'Gtr', 'Bus FX': 'FX Bus', 'Voz': 'Lead Vox',
  'EQ voz': 'Vox EQ', 'Compresor': 'Vox Comp', 'Canción': 'Song', 'Canción 1': 'Song 1', 'Canción 2': 'Song 2',
  'Suave': 'Soft', 'Banda 1|Frecuencia': 'Band 1|Frequency', 'Banda 1|Ganancia': 'Band 1|Gain',
  'Banda 2|Frecuencia': 'Band 2|Frequency', 'Banda 2|Ganancia': 'Band 2|Gain', 'Otra casa': 'Another vendor',
  'Interfaz de ejemplo': 'Example interface', 'Entrada de ejemplo': 'Example input', 'Salida de ejemplo': 'Example output',
  'Entrada 1': 'Input 1', 'Entrada 2': 'Input 2', 'Salida 1': 'Output 1', 'Salida 2': 'Output 2', 'Salida 3': 'Output 3',
  'Salida 4': 'Output 4', 'Teclado de ejemplo': 'Example keyboard', 'Remoto web': 'Web remote'
};
let currentLang = 'es';
const isEnglish = () => currentLang.toLowerCase().split('-')[0] === 'en';
/** Copia de `value` con las cadenas de ejemplo conocidas en inglés (sólo valores que coinciden por completo). */
function localizeSample(value) {
  if (!isEnglish()) return value;
  const walk = (v) => {
    if (typeof v === 'string') return Object.hasOwn(SAMPLE_EN, v) ? SAMPLE_EN[v] : v;
    if (Array.isArray(v)) return v.map(walk);
    if (v && typeof v === 'object') return Object.fromEntries(Object.entries(v).map(([k, x]) => [k, walk(x)]));
    return v;
  };
  return walk(value);
}
// Variantes del estado para pantallas con varias caras (se elige por captura).
function docFor(variant) {
  const doc = localizeSample(structuredClone(baseDoc));
  if (variant === 'scanning') doc.scanner = { running: true, filesDone: 12, filesTotal: 40, currentFile: 'C:\\Plugins\\VST3\\Ejemplo.vst3' };
  if (variant === 'show') doc.engine.showLocked = true;
  if (variant === 'oldcuts') delete doc.engine.audio.xruns;
  if (variant === 'nocuts') doc.engine.audio.xruns = { total: 0, overload: 0, late: 0, driver: 0, startup: 0, interruptions: 0, since: { wallTimeMs: 1699990000000, wallTime: '2026-12-10T21:04:00.000+01:00', reason: 'open' }, last: null, lastSeq: 0 };
  if (variant === 'closed') doc.engine.audio = { state: 'closed', xruns: { total: 2, overload: 2, late: 0, driver: 0, startup: 0, interruptions: 0, last: null, since: null, lastSeq: 2 } };
  if (variant === 'solos') {
    doc.solo = { active: ['ch1', 'ch2'], routing: 'listen' };
    doc.channels.ch1.solo = true;
    doc.channels.ch2.solo = true;
  }
  if (variant === 'nolisten') delete doc.listen;
  if (variant === 'untitled') doc.session = { ...doc.session, name: 'Sin t\u00edtulo', path: null }; // WS-348: sesi\u00f3n nueva con el literal del motor
  if (variant === 'empty') {
    doc.channelOrder = [];
    doc.channels = {};
    doc.plugins = {};
    doc.control = { map: { bindings: {}, bindingOrder: [] }, lastMessage: null };
    doc.engine.audio.deviceName = '';
  }
  return doc;
}
let currentVariant = 'base';
// WS-334 4c: avisos del motor con `args` de dos niveles y objetos número (los mismos textos reales del corpus de 4ab). Sólo en la
// variante `avisos`: el motor de pega los manda tras el estado y el remoto los compone en su idioma.
const db = (number) => ({ number, decimals: 1, sign: 'always' });
const NOTICES = [
  { level: 'info', code: 'audio.loopback', message: 'Latencia real (salida 1 -> entrada 1): 3,77 ms (181 muestras)', args: { form: 'measured', input: 1, output: 1, latency: 181, latencyMs: { number: 3.77, decimals: 2 }, reportedInput: 74, reportedOutput: 70, undeclared: 37 } },
  { level: 'warning', code: 'session.gainOutOfRange', message: 'Cue 1 · Canción: el nivel de Canal 1 · Voz guardado (+12,0 dB) pasa del máximo permitido (+6,0 dB); se carga en +6,0 dB.', args: { form: 'above', loadedDb: db(6), maxDb: db(6), savedDb: db(12), what: { code: 'session.part.channelLevel', args: { channel: { code: 'session.label.channel', args: { form: 'named', name: 'Voz', number: 1 } } } }, where: { code: 'session.label.cue', args: { form: 'named', name: 'Canción', number: 1 } } } }
];
const CATALOG = [
  { format: 'VST3', uid: 'u1', name: 'Pro-Q 3', vendor: 'FabFilter', version: '3.2', category: 'Fx|EQ', numInputs: 2, numOutputs: 2, hasEditor: true, isInstrument: false, acceptsMidi: false, sidechainChannels: 2, latencySamples48k: 24, latencyVariesWithBuffer: false },
  { format: 'CLAP', uid: 'u2', name: 'Comp', vendor: 'ACME', version: '1.0', category: 'Fx|Dynamics', numInputs: 1, numOutputs: 1, hasEditor: true, isInstrument: false, acceptsMidi: false, sidechainChannels: 0, latencySamples48k: 0, latencyVariesWithBuffer: true },
  { format: 'VST3', uid: 'u3', name: 'Piano', vendor: 'ACME', version: '2.0', category: 'Instrument', numInputs: 0, numOutputs: 2, hasEditor: true, isInstrument: true, acceptsMidi: true, sidechainChannels: 0, latencySamples48k: null, latencyVariesWithBuffer: false },
  { format: 'AU', uid: 'u4', name: 'Delay', vendor: 'Otra casa', version: '1.1', category: 'Fx|Delay', numInputs: 2, numOutputs: 6, hasEditor: false, isInstrument: false, acceptsMidi: false, sidechainChannels: 0, latencySamples48k: 480, latencyVariesWithBuffer: false }
];

// ---- Servidor: dist por HTTP y motor de pega por WebSocket ----
const MIME = { '.html': 'text/html; charset=utf-8', '.js': 'text/javascript', '.css': 'text/css', '.json': 'application/json', '.webmanifest': 'application/manifest+json', '.png': 'image/png', '.woff2': 'font/woff2', '.svg': 'image/svg+xml' };
const server = createServer((req, res) => {
  const path = decodeURIComponent(new URL(req.url, 'http://x').pathname);
  const file = resolve(join(dist, path === '/' ? 'index.html' : path));
  if (!file.startsWith(dist) || !existsSync(file) || !statSync(file).isFile()) {
    res.writeHead(404).end();
    return;
  }
  res.writeHead(200, { 'content-type': MIME[extname(file)] ?? 'application/octet-stream' });
  createReadStream(file).pipe(res);
});
const wss = new WebSocketServer({ server, path: '/ws' });
wss.on('connection', (socket) => {
  const send = (type, data, id) => socket.send(JSON.stringify(id === undefined ? { type, data } : { type, id, data }));
  socket.on('message', (raw) => {
    const m = JSON.parse(raw.toString());
    if (m.type === 'hello') {
      const token = m.data?.token ?? '';
      if (token === 'hang') return; // se queda «Conectando con el motor…»
      if (token === 'bad') return send('error', { code: 'auth.invalidToken', message: '' });
      if (token === 'limit') return send('error', { code: 'limit.remoteClients', message: '' });
      send('welcome', { protocolVersion: '1.0', clientId: 7, product: 'BacklineDSP Free' });
      send('state.full', { revision: 5, state: docFor(currentVariant) });
      if (currentVariant === 'avisos') setTimeout(() => NOTICES.forEach((notice) => send('notice', localizeSample(notice))), 400);
    } else if (m.type === 'ping') send('pong', { seq: m.data?.seq, clockMs: 100000, revision: 5 });
    else if (m.id !== undefined && m.type === 'plugins.catalog') send('result', { ok: true, data: { plugins: localizeSample(CATALOG) } }, m.id);
    else if (m.id !== undefined) send('result', { ok: true }, m.id);
  });
});
await new Promise((res) => server.listen(0, '127.0.0.1', res));
const port = server.address().port;

// ---- Chrome en headless ----
const sleep = (ms) => new Promise((res) => setTimeout(res, ms));
const browser = spawn(
  chrome,
  ['--headless=new', '--disable-gpu', '--hide-scrollbars', '--no-first-run', '--disable-extensions', `--user-data-dir=${join(scratch, 'profile')}`, '--remote-debugging-port=0', 'about:blank'],
  { stdio: ['ignore', 'ignore', 'pipe'], windowsHide: true }
);
let log = '';
browser.stderr.on('data', (d) => (log += d));
const killTimer = setTimeout(() => {
  console.error('Tiempo agotado: se cierra Chrome.');
  browser.kill();
  process.exit(3);
}, 560_000);
async function cleanup(code) {
  clearTimeout(killTimer);
  browser.kill();
  server.close();
  wss.close();
  await sleep(500);
  removeScratchDir(scratch);
  process.exit(code);
}
try {
  let wsUrl = null;
  for (let i = 0; i < 100 && !wsUrl; i++) {
    wsUrl = /DevTools listening on (ws:\/\/\S+)/.exec(log)?.[1] ?? null;
    if (!wsUrl) await sleep(100);
  }
  if (!wsUrl) throw new Error('Chrome no abrió el puerto de depuración');
  const cdp = new WebSocket(wsUrl.trim());
  await new Promise((res) => cdp.on('open', res));
  let id = 0;
  const pending = new Map();
  cdp.on('message', (raw) => {
    const m = JSON.parse(raw.toString());
    if (m.id && pending.has(m.id)) pending.get(m.id)(m);
  });
  const call = (method, params = {}, sessionId) =>
    new Promise((res, rej) => {
      const n = ++id;
      pending.set(n, (m) => (m.error ? rej(new Error(`${method}: ${m.error.message}`)) : res(m.result)));
      cdp.send(JSON.stringify({ id: n, method, params, ...(sessionId ? { sessionId } : {}) }));
    });

  const CLICK_FIRST_CARD = "document.querySelector('.card .body')?.click()";
  const clickSel = (selector) => `document.querySelector(${JSON.stringify(selector)})?.click()`;
  const clickText = (selector, index) => `document.querySelectorAll(${JSON.stringify(selector)})[${index}]?.click()`;
  const setValue = (selector, value) =>
    `(() => { const e = document.querySelector(${JSON.stringify(selector)}); if (e) { e.value = ${JSON.stringify(value)}; e.dispatchEvent(new Event('input', { bubbles: true })); } })()`;
  const shots = [
    // [nombre, ancho, alto, hash, táctil (Táctil 56 px) o puntero fino (Normal 44 px), móvil]
    ['rack-normal', 1280, 800, '', false, false],
    ['rack-tactil', 1280, 800, '', true, false],
    ['directo-tactil', 1280, 800, '#live', true, false],
    ['cues-tactil', 1280, 800, '#snapshots', true, false],
    ['telefono-rack', 390, 844, '', true, true],
    ['telefono-directo', 390, 844, '#live', true, true],
    // WS-315: el resto de pantallas. Objetos: variant = estado de ejemplo (docFor), token = especial del motor de pega (bad,
    // limit, hang, '-' = sin token y sin token guardado), click = expresiones JavaScript que se ejecutan en la página.
    { name: 'rack-minipanel-tactil', hash: '', touch: true, click: [CLICK_FIRST_CARD] },
    { name: 'rack-solos-tactil', hash: '', touch: true, variant: 'solos' },
    { name: 'rack-sesion-nueva-tactil', hash: '', touch: true, variant: 'untitled' },
    { name: 'canales-tactil', hash: '#channels', touch: true },
    { name: 'canales-solos-tactil', hash: '#channels', touch: true, variant: 'solos' },
    { name: 'canales-dispositivo-tactil', hash: '#channels', touch: true, click: [clickText('[role=tab]', 1)] },
    { name: 'canales-vacio-tactil', hash: '#channels', touch: true, variant: 'empty', click: [clickText('[role=tab]', 1)] },
    { name: 'canales-show-tactil', hash: '#channels', touch: true, variant: 'show' },
    { name: 'cadena-tactil', hash: '#chain/ch2', touch: true },
    { name: 'cadena-bus-tactil', hash: '#chain/ch3', touch: true },
    { name: 'cadena-voz-tactil', hash: '#chain/ch1', touch: true },
    { name: 'plugin-tactil', hash: '#plugin/pl1', touch: true, click: [clickText('button.group', 0), clickText('button.group', 1)] },
    { name: 'plugin-faltante-tactil', hash: '#plugin/pl3', touch: true },
    { name: 'cortes-tactil', hash: '', touch: true, click: [clickSel('button.cuts')] },
    { name: 'cortes-sin-cortes-tactil', hash: '', touch: true, variant: 'nocuts', click: [clickSel('button.cuts')] },
    { name: 'cortes-motor-antiguo-tactil', hash: '', touch: true, variant: 'oldcuts', click: [clickSel('button.cuts')] },
    { name: 'cortes-parado-tactil', hash: '', touch: true, variant: 'closed', click: [clickSel('button.cuts')] },
    { name: 'cortes-alto-tactil', hash: '', touch: true, height: 1500, click: [clickSel('button.cuts')] },
    { name: 'cortes-alto-ws-tactil', hash: '', touch: true, height: 1500, variant: 'show', click: [clickSel('button.cuts')] },
    { name: 'plugin-alto-tactil', hash: '#plugin/pl1', touch: true, height: 1500, click: [clickText('button.group', 0), clickText('button.group', 1)] },
    { name: 'mapping-alto-tactil', hash: '#mapping', touch: true, height: 1100 },
    { name: 'canales-dispositivo-alto-tactil', hash: '#channels', touch: true, height: 1100, variant: 'solos', click: [clickText('[role=tab]', 1)] },
    { name: 'mapping-tactil', hash: '#mapping', touch: true },
    { name: 'mapping-vacio-tactil', hash: '#mapping', touch: true, variant: 'empty' },
    { name: 'ajustes-tactil', hash: '#settings', touch: true },
    // WS-334 4c: avisos del motor compuestos en el idioma del remoto (latencia con objeto número y carga con dos niveles de causas)
    { name: 'avisos-compuestos-tactil', hash: '', touch: true, variant: 'avisos' },
    { name: 'avisos-registro-tactil', hash: '#settings', touch: true, height: 1100, variant: 'avisos' },
    // WS-344: tocar «English» en Ajustes cambia la página al instante (sin confirmar ni reiniciar); sólo desde el idioma de arranque.
    { name: 'ajustes-idioma-en-tactil', hash: '#settings', touch: true, click: [clickText('.choices button', 9)] },
    { name: 'biblioteca-tactil', hash: '#library/ch1', touch: true },
    { name: 'biblioteca-elegido-tactil', hash: '#library/ch1', touch: true, click: [clickSel('ul.list button.row')] },
    { name: 'biblioteca-sin-canal-tactil', hash: '#library', touch: true, click: [clickSel('ul.list button.row')] },
    { name: 'biblioteca-show-tactil', hash: '#library/ch1', touch: true, variant: 'show', click: [clickSel('ul.list button.row')] },
    { name: 'biblioteca-escaneo-tactil', hash: '#library/ch1', touch: true, variant: 'scanning' },
    { name: 'biblioteca-busqueda-tactil', hash: '#library/ch1', touch: true, click: [setValue('input[type=search]', 'zzzz')] },
    { name: 'conexion', hash: '', touch: false, token: '-' },
    { name: 'conexion-rechazado', hash: '', touch: false, token: 'bad' },
    { name: 'conexion-limite', hash: '', touch: false, token: 'limit' },
    { name: 'conexion-conectando', hash: '', touch: false, token: 'hang' },
    { name: 'telefono-mas', hash: '#more', width: 390, height: 844, touch: true, mobile: true },
    { name: 'telefono-canales', hash: '#channels', width: 390, height: 844, touch: true, mobile: true },
    { name: 'telefono-cadena', hash: '#chain/ch2', width: 390, height: 844, touch: true, mobile: true },
    { name: 'telefono-mapping', hash: '#mapping', width: 390, height: 844, touch: true, mobile: true },
    { name: 'telefono-ajustes', hash: '#settings', width: 390, height: 844, touch: true, mobile: true },
    { name: 'telefono-biblioteca', hash: '#library/ch1', width: 390, height: 844, touch: true, mobile: true, click: [clickSel('ul.list button.row')] }
  ].map((shot) =>
    Array.isArray(shot)
      ? { name: shot[0], width: shot[1], height: shot[2], hash: shot[3], touch: shot[4], mobile: shot[5] }
      : { width: 1280, height: 800, mobile: false, ...shot }
  );
  const texts = [];
  for (const lang of langs) {
    for (const { name, width, height, hash, touch, mobile, variant = 'base', token = 'mock', click = [] } of shots) {
      if (only && !only.includes(name)) continue;
      currentVariant = variant;
      currentLang = lang;
      const { targetId } = await call('Target.createTarget', { url: 'about:blank' });
      const { sessionId } = await call('Target.attachToTarget', { targetId, flatten: true });
      const c = (m, p) => call(m, p, sessionId);
      await c('Emulation.setDeviceMetricsOverride', { width, height, deviceScaleFactor: mobile ? 2 : 1, mobile });
      if (touch) await c('Emulation.setTouchEmulationEnabled', { enabled: true, maxTouchPoints: 5 });
      await c('Page.enable');
      await c('Page.addScriptToEvaluateOnNewDocument', { source: 'Date.now = () => 1700000000000;' });
      const query = `?${token === '-' ? 'x=1' : `token=${token}`}${lang === 'es-sin-parametro' ? '' : `&lang=${lang}`}`;
      if (token === '-') await c('Page.addScriptToEvaluateOnNewDocument', { source: 'try { localStorage.clear(); sessionStorage.clear(); } catch {}' });
      // El reloj congelado a veces no llega a la primera carga: se reintenta hasta que `Date.now` esté fijo en la página.
      for (let attempt = 0; attempt < 5; attempt++) {
        await c('Page.navigate', { url: `http://127.0.0.1:${port}/${query}${hash}` });
        await sleep(2200);
        const frozen = await c('Runtime.evaluate', { returnByValue: true, expression: 'Date.now() === 1700000000000' });
        if (frozen.result.value === true) break;
        console.log(`  reintento ${attempt + 1}: Date.now sin congelar`);
      }
      for (const expression of click) {
        await c('Runtime.evaluate', { expression });
        await sleep(600);
      }
      const dump = await c('Runtime.evaluate', {
        returnByValue: true,
        expression: `(() => ({ lang: document.documentElement.lang, title: document.title, text: document.body.innerText, labels: [...document.querySelectorAll('[aria-label],[title],[placeholder]')].map((e) => [e.getAttribute('aria-label'), e.getAttribute('title'), e.getAttribute('placeholder')].filter(Boolean).join(' | ')) }))()`
      });
      texts.push({ lang, name, ...dump.result.value });
      const { data } = await c('Page.captureScreenshot', { format: 'png' });
      writeFileSync(join(out, `${prefix}${lang}-${name}.png`), Buffer.from(data, 'base64'));
      await call('Target.closeTarget', { targetId });
      console.log(`${prefix}${lang}-${name}.png`);
      await sleep(300);
    }
  }
  writeFileSync(join(out, `${prefix}textos.json`), JSON.stringify(texts, null, 1));
  await cleanup(0);
} catch (error) {
  console.error(error);
  await cleanup(1);
}
