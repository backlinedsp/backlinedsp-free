// WS-286: captura IMG-05 de la web, el remoto en un teléfono (390 x 844 a 3x = 1170 x 2532), con Chromium en modo headless
// (sin ventana) contra backlinedsp-free --headless con carpeta de datos temporal DENTRO del repositorio, puerto libre y
// audio apagado. Las carpetas estándar de CLAP/VST3 se apuntan a una carpeta vacía: el motor no ve los plugins del equipo
// (y no se usa nunca `scanner.start`). Los toques no se envían: sólo se navega y se fotografía (CDP, sin entrada del sistema).
// Uso: node scripts/capture-ws286.mjs <carpeta de salida> [--lang=<código>]
// Idioma (WS-302 y4): `--lang=en` o la variable BACKLINEDSP_TEST_LANG (alias WORKSTAGE_TEST_LANG) añaden `?lang=` a la URL del
// remoto; con `en` la sesión de ejemplo lleva los nombres en inglés de `NAMES_EN` (la misma tabla que `kSessionNames` de
// core/ui/tests/Ws286Captures.cpp; el test `ws302 names` falla si difieren). Sin idioma, como siempre.
import { spawn } from 'node:child_process';
import { existsSync, mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { createServer } from 'node:net';
import { join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { makeScratchDir, redirectSystemTmp, removeScratchDir } from './scratch.mjs';
import WebSocket from 'ws';

const root = resolve(fileURLToPath(new URL('..', import.meta.url)));
const repo = resolve(root, '..');
const positional = process.argv.slice(2).filter((a) => !a.startsWith('--'));
const langArg = process.argv.slice(2).find((a) => a.startsWith('--lang='))?.slice('--lang='.length);
const lang = (langArg ?? process.env.BACKLINEDSP_TEST_LANG ?? process.env.WORKSTAGE_TEST_LANG ?? '').trim();
if (lang && !/^[A-Za-z]{2,3}(-[A-Za-z0-9]{2,8})*$/.test(lang)) {
  console.error(`Idioma no válido: ${lang}`);
  process.exit(2);
}
const langQuery = lang ? `&lang=${encodeURIComponent(lang)}` : '';
const english = lang.toLowerCase().split('-')[0] === 'en';
// Misma tabla que `kSessionNames` (Ws286Captures.cpp), una entrada por línea: `Ws302Tests.cpp` falla si difieren.
const NAMES_EN = {
  'Voz principal': 'Lead Vox',
  'Voz 2': 'Vox 2',
  'Bajo DI': 'Bass DI',
  'Ambiente': 'Room Mic',
  'Bus FX': 'FX Bus',
  'Guitarra 1': 'Gtr 1',
  'Guitarra 2': 'Gtr 2',
  'Acústica': 'Acoustic',
  'Teclas L': 'Keys L',
  'Teclas R': 'Keys R',
  'Coro 1': 'BGV 1',
  'Coro 2': 'BGV 2',
  'Coro 3': 'BGV 3',
  'Percusión': 'Percussion',
  'Batería': 'Drums',
  'Balada': 'Ballad',
  'EQ voz': 'Vox EQ',
  'EQ voz 2': 'Vox EQ 2',
  'Dinámica voz': 'Vox Comp',
  'Comp bajo': 'DI Comp',
  'Reverb ambiente': 'Room Reverb',
  'Reverb bus': 'Bus Reverb',
  'EQ bus': 'Bus EQ',
  'Bar La Ruta - viernes': 'The Anchor - Friday'
};
const sn = (es) => (english ? (NAMES_EN[es] ?? es) : es);
const out = resolve(positional[0] ?? join(repo, 'tasks', 'evidence', 'WS-286'));
const dist = join(root, 'dist');
const fixture = join(repo, 'core', 'tests', 'fixtures', 'legacy', 'session-v1-example.wstage');
const engine = [join(repo, 'build', 'win-msvc', 'free', 'backlinedsp-free_artefacts', 'Release', 'backlinedsp-free.exe')].find((p) => existsSync(p));
const chrome = ['C:/Program Files/Google/Chrome/Application/chrome.exe', 'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe'].find((p) => existsSync(p));
if (!engine || !chrome || !existsSync(join(dist, 'index.html'))) {
  console.error(`Faltan requisitos (motor: ${engine ?? 'no'}, chromium: ${chrome ?? 'no'}, dist: ${existsSync(dist)})`);
  process.exit(2);
}
mkdirSync(out, { recursive: true });
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const freePort = () => new Promise((res, rej) => { const s = createServer(); s.once('error', rej); s.listen(0, '127.0.0.1', () => { const { port } = s.address(); s.close(() => res(port)); }); });
function envWith(overrides) {
  const env = { ...process.env };
  for (const [key, value] of Object.entries(overrides)) {
    for (const existing of Object.keys(env)) if (existing.toLowerCase() === key.toLowerCase()) delete env[existing];
    env[key] = value;
  }
  return env;
}
redirectSystemTmp();
const dataDir = makeScratchDir('backlinedsp-ws286-');
const profile = makeScratchDir('backlinedsp-ws286-chrome-');
// La sesión de ejemplo del repositorio, con los plugins de su archivo renombrados a nombres genéricos (en el archivo son
// referencias a plugins comerciales: nada de siglas ni nombres de terceros en la captura).
const session = JSON.parse(readFileSync(fixture, 'utf8'));
if (english) {
  session.name = sn(session.name);
  for (const channel of session.channels ?? []) channel.name = sn(channel.name);
  for (const plugin of session.plugins ?? []) plugin.label = sn(plugin.label);
}
for (const plugin of session.plugins ?? []) {
  plugin.ref = { ...plugin.ref, name: plugin.label, vendor: 'BacklineDSP', uid: `demo.${plugin.id}`, path: `$VST3/${plugin.label}.vst3` };
}
writeFileSync(join(dataDir, 'sesion.wstage'), JSON.stringify(session));
mkdirSync(join(dataDir, 'cpf'));
const EMPTY = { CommonProgramFiles: join(dataDir, 'cpf'), CommonProgramW6432: join(dataDir, 'cpf'), 'CommonProgramFiles(x86)': join(dataDir, 'cpf'), CLAP_PATH: '' };
const port = await freePort();
let log = '';
const child = spawn(engine, ['--headless', '--audio=off', `--port=${port}`, `--remote-ui=${dist}`, `--session=${join(dataDir, 'sesion.wstage')}`], {
  env: envWith({ BACKLINEDSP_DATA_DIR: dataDir, ...EMPTY }), stdio: ['ignore', 'pipe', 'pipe'], windowsHide: true
});
child.stdout.on('data', (d) => (log += d));
child.stderr.on('data', (d) => (log += d));
async function waitFor(what, probe, ms = 20000) {
  const end = Date.now() + ms;
  while (Date.now() < end) { const v = await probe(); if (v) return v; await sleep(25); }
  throw new Error(`Tiempo agotado: ${what}`);
}
let browser = null;
try {
  await waitFor('motor', () => log.includes('BacklineDSP engine listo'));
  const token = JSON.parse(readFileSync(join(dataDir, 'engine.json'), 'utf8')).token;
  const ws = new WebSocket(`ws://127.0.0.1:${port}/ws`);
  let nextId = 1;
  const pending = new Map();
  await new Promise((res) => {
    ws.on('open', () => ws.send(JSON.stringify({ type: 'hello', data: { protocolVersion: '1.0', clientKind: 'desktop', clientName: 'Preparación', token } })));
    ws.on('message', (raw) => { const m = JSON.parse(raw.toString()); if (m.type === 'state.full') res(); if (m.type === 'result') pending.get(m.id)?.(m); });
  });
  const send = (type, data = {}) => new Promise((res) => { const id = nextId++; pending.set(id, res); ws.send(JSON.stringify({ type, id, data })); });
  const must = async (type, data) => { const m = await send(type, data); if (!m.data.ok) throw new Error(`${type} falló: ${JSON.stringify(m.data.error)}`); return m.data.data; };
  // Cues de la web: «Balada», «Rock», «Acústica»; el canal 2 en mute como en la captura del escritorio.
  await must('snapshot.rename', { snapshotId: 'sn1', name: sn('Balada') });
  await must('snapshot.save', { name: sn('Rock') });
  await must('snapshot.save', { name: sn('Acústica') });
  await must('snapshot.recall', { snapshotId: 'sn1' });
  await must('channel.set', { channelId: 'ch2', mute: true });

  browser = spawn(chrome, ['--headless=new', '--disable-gpu', '--hide-scrollbars', '--no-first-run', '--disable-extensions', `--user-data-dir=${profile}`, '--remote-debugging-port=0', 'about:blank'], { stdio: ['ignore', 'ignore', 'pipe'], windowsHide: true });
  let browserLog = '';
  browser.stderr.on('data', (d) => (browserLog += d));
  const wsUrl = (await waitFor('DevTools', () => /DevTools listening on (ws:\/\/\S+)/.exec(browserLog)?.[1])).trim();
  const cdp = new WebSocket(wsUrl);
  await new Promise((res) => cdp.on('open', res));
  let cdpId = 0;
  const cdpPending = new Map();
  cdp.on('message', (raw) => { const m = JSON.parse(raw.toString()); if (m.id && cdpPending.has(m.id)) cdpPending.get(m.id)(m); });
  const call = (method, params = {}, sessionId) => new Promise((res, rej) => { const id = ++cdpId; cdpPending.set(id, (m) => (m.error ? rej(new Error(`${method}: ${m.error.message}`)) : res(m.result))); cdp.send(JSON.stringify({ id, method, params, ...(sessionId ? { sessionId } : {}) })); });

  const { targetId } = await call('Target.createTarget', { url: 'about:blank' });
  const { sessionId } = await call('Target.attachToTarget', { targetId, flatten: true });
  await call('Emulation.setDeviceMetricsOverride', { width: 390, height: 844, deviceScaleFactor: 3, mobile: true }, sessionId);
  await call('Emulation.setTouchEmulationEnabled', { enabled: true, maxTouchPoints: 5 }, sessionId);
  await call('Page.navigate', { url: `http://127.0.0.1:${port}/?token=${token}${langQuery}` }, sessionId);
  await sleep(3000);
  const { data } = await call('Page.captureScreenshot', { format: 'png' }, sessionId);
  writeFileSync(join(out, 'IMG-05-remoto-telefono.png'), Buffer.from(data, 'base64'));
  console.log('IMG-05-remoto-telefono.png: ok (390x844 a 3x = 1170x2532)');
  await call('Target.closeTarget', { targetId });
  cdp.close();
  browser.kill();
  ws.close();
  const closer = new WebSocket(`ws://127.0.0.1:${port}/ws`);
  await new Promise((res) => {
    closer.on('open', () => closer.send(JSON.stringify({ type: 'hello', data: { protocolVersion: '1.0', clientKind: 'cli', clientName: 'cierre', token } })));
    closer.on('message', (raw) => { if (JSON.parse(raw.toString()).type === 'state.full') { closer.send(JSON.stringify({ type: 'engine.shutdown', id: 1, data: { save: false } })); res(); } });
  });
  await waitFor('salida del motor', () => child.exitCode !== null, 10000).catch(() => child.kill());
} catch (error) {
  console.error(error);
  process.exitCode = 1;
} finally {
  browser?.kill();
  if (child.exitCode === null) child.kill();
  await sleep(1000);
  for (const dir of [dataDir, profile]) {
    try { removeScratchDir(dir, { maxRetries: 5, retryDelay: 400 }); } catch (error) { console.error(`No se pudo borrar ${dir}: ${error.code}`); }
  }
}
