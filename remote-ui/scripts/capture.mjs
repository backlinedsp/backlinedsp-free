// Capturas de pantalla del remoto con Chromium en modo headless (sin ventana): arranca backlinedsp-free --headless con
// carpeta de datos temporal y puerto libre, prepara un estado de ejemplo y fotografía la app servida por el propio
// motor. Uso: node scripts/capture.mjs <carpeta de salida> [sufijo] [--lang=<código>] [--with-scan]. Variables: BACKLINEDSP_ENGINE_EXE,
// BACKLINEDSP_CHROMIUM, BACKLINEDSP_TEST_CLAP. Nunca abre el navegador del usuario: Chrome va con --headless, perfil
// temporal propio y puerto de depuración en loopback; los toques se envían por el protocolo de depuración (no son
// entrada del sistema operativo: no hay teclado ni ratón simulados y no se toca ninguna ventana).
//
// Las carpetas estándar de CLAP se apuntan a una carpeta vacía (CommonProgramFiles y CLAP_PATH), así el escaneo de la
// biblioteca sólo ve el plugin de prueba del repositorio y nunca los plugins instalados en esta máquina.
//
// Además de las imágenes escribe `<sufijo>-touch-audit.txt` (objetivos táctiles de cada vista) y comprueba que arrastrar
// un deslizador con el dedo cambia el parámetro del motor sin desplazar la página.
//
// Idioma (WS-328): `--lang=en` o BACKLINEDSP_TEST_LANG (alias WORKSTAGE_TEST_LANG) añaden `?lang=` a todas las URL (el
// inglés de la app no está publicado: sólo se activa con petición explícita). Los textos con los que el script busca
// controles o compara (pestañas, etiquetas accesibles, listas) salen del catálogo `i18n/remote/<idioma>.json` (con el
// español de respaldo), no de literales en español; los nombres de ejemplo que el script crea (cues, mapeos) siguen el
// idioma. La sesión de ejemplo del repositorio (`session-v1-example.wstage`) se copia traducida al inglés (WS-333) con `--lang=en`.
import { spawn } from 'node:child_process';
import { copyFileSync, existsSync, mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { createServer } from 'node:net';
import { join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { makeScratchDir, redirectSystemTmp, removeScratchDir } from './scratch.mjs';
import WebSocket from 'ws';

const root = resolve(fileURLToPath(new URL('..', import.meta.url)));
const repo = resolve(root, '..');
const positional = process.argv.slice(2).filter((a) => !a.startsWith('--'));
const out = resolve(positional[0] ?? join(repo, 'tasks', 'evidence', 'WS-037'));
const suffix = positional[1] ?? '-b';
const withScan = process.argv.slice(2).includes('--with-scan');
const langArg = process.argv.slice(2).find((a) => a.startsWith('--lang='))?.slice('--lang='.length);
const lang = (langArg ?? process.env.BACKLINEDSP_TEST_LANG ?? process.env.WORKSTAGE_TEST_LANG ?? '').trim();
if (lang && !/^[A-Za-z]{2,3}(-[A-Za-z0-9]{2,8})*$/.test(lang)) {
  console.error(`Idioma no válido: ${lang}`);
  process.exit(2);
}
const langQuery = lang ? `lang=${encodeURIComponent(lang)}` : '';
const langBase = lang.toLowerCase().split('-')[0];
const catalogOf = (code) => {
  const file = join(repo, 'i18n', 'remote', `${code}.json`);
  return existsSync(file) ? JSON.parse(readFileSync(file, 'utf8')) : {};
};
const catalogEs = catalogOf('es');
const catalogLang = lang ? { ...catalogOf(langBase), ...catalogOf(lang) } : catalogEs;
/** Texto del catálogo del idioma de captura (español de respaldo), con `{variable}` sustituidas. Falla si la clave no existe. */
const t = (key, vars = {}) => {
  const text = catalogLang[key] ?? catalogEs[key];
  if (text === undefined) throw new Error(`Clave de catálogo inexistente: ${key}`);
  return text.replace(/\{(\w+)\}/g, (m, name) => (name in vars ? String(vars[name]) : m));
};
/** Nombre de ejemplo que crea el propio script: `es` por defecto, `en` con el inglés de captura. */
const sample = (es, en) => (langBase === 'en' ? en : es);
const dist = join(root, 'dist');
const fixture = join(repo, 'core', 'tests', 'fixtures', 'legacy', 'session-v1-example.wstage');

const engineCandidates = [
  process.env.BACKLINEDSP_ENGINE_EXE,
  join(repo, 'build', 'win-msvc', 'free', 'backlinedsp-free_artefacts', 'Release', 'backlinedsp-free.exe'),
  join(repo, 'build', 'linux-gcc', 'free', 'backlinedsp-free_artefacts', 'Release', 'backlinedsp-free')
].filter(Boolean);
const chromeCandidates = [
  process.env.BACKLINEDSP_CHROMIUM,
  'C:/Program Files/Google/Chrome/Application/chrome.exe',
  'C:/Program Files (x86)/Google/Chrome/Application/chrome.exe',
  'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe',
  '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
  '/usr/bin/chromium',
  '/usr/bin/google-chrome'
].filter(Boolean);
const clapCandidates = [
  process.env.BACKLINEDSP_TEST_CLAP,
  join(repo, 'build', 'win-msvc', 'core', 'tests', 'Release', 'ws-test.clap'),
  join(repo, 'build', 'mac-clang', 'core', 'tests', 'ws-test.clap'),
  join(repo, 'build', 'linux-gcc', 'core', 'tests', 'ws-test.clap')
].filter(Boolean);

const engine = engineCandidates.find((p) => existsSync(p));
const chrome = chromeCandidates.find((p) => existsSync(p));
const testClap = clapCandidates.find((p) => existsSync(p));
if (!engine || !chrome || !existsSync(join(dist, 'index.html'))) {
  console.error(`Faltan requisitos (motor: ${engine ?? 'no'}, chromium: ${chrome ?? 'no'}, dist: ${existsSync(dist)}). Se omiten las capturas.`);
  process.exit(2);
}
mkdirSync(out, { recursive: true });


/** Variables de entorno del hijo con `overrides` aplicadas sin distinguir mayúsculas (en Windows `COMMONPROGRAMFILES` y
 *  `CommonProgramFiles` son la misma variable: dejar las dos en el bloque hace que gane una cualquiera). */
function envWith(overrides) {
  const env = { ...process.env };
  for (const [key, value] of Object.entries(overrides)) {
    for (const existing of Object.keys(env)) if (existing.toLowerCase() === key.toLowerCase()) delete env[existing];
    env[key] = value;
  }
  return env;
}

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
// WS-116 (b): `BACKLINEDSP_THEMES=estudio,escenario,consola` fotografía sólo los estados de cada tema (con `?theme=` en la URL,
// sin protocolo nuevo) en lugar de la tanda normal. `BACKLINEDSP_THEME_ONLY_ARGS` no se usa: el sufijo (argv[3]) nombra los archivos.
const themeList = (process.env.BACKLINEDSP_THEMES ?? '').split(',').map((t) => t.trim()).filter(Boolean);
let currentTheme = '';
const freePort = () =>
  new Promise((res, rej) => {
    const s = createServer();
    s.once('error', rej);
    s.listen(0, '127.0.0.1', () => {
      const { port } = s.address();
      s.close(() => res(port));
    });
  });

redirectSystemTmp(); // WS-250 (b): el motor, Chrome y Node escriben bajo build/tmp-tests/remote-ui, no en %TEMP%
const dataDir = makeScratchDir('backlinedsp-ws037-cap-');
// Carpetas estándar de CLAP vacías: en Windows `CommonProgramFiles` se rehace a partir de `CommonProgramW6432`, así que
// hay que redirigir las tres variables (y CLAP_PATH) o el escaneo ve los plugins instalados en esta máquina.
const EMPTY_PLUGIN_FOLDERS = {
  CommonProgramFiles: join(dataDir, 'cpf'),
  CommonProgramW6432: join(dataDir, 'cpf'),
  'CommonProgramFiles(x86)': join(dataDir, 'cpf'),
  CLAP_PATH: ''
};
const profile = makeScratchDir('backlinedsp-ws037-chrome-');
if (langBase === 'en') {
  // WS-333: con el inglés de captura, la sesión de ejemplo lleva nombres de escenario en inglés (la misma lista que
  // core/ui/tests/CaptureSession.h; el fixture del repositorio no se toca, se escribe una copia traducida).
  const names = {
    'Bar La Ruta - viernes': 'The Anchor - Friday',
    'Voz principal': 'Lead Vox',
    'Voz 2': 'Vox 2',
    'Bajo DI': 'Bass DI',
    'Bus FX': 'FX Bus',
    'EQ voz': 'Vox EQ',
    'Dinámica voz': 'Vox Comp',
    'Canción 1 - balada': 'Song 1 - ballad'
  };
  const session = JSON.parse(readFileSync(fixture, 'utf8'));
  const tr = (x) => names[x] ?? x;
  session.name = tr(session.name);
  for (const c of session.channels ?? []) c.name = tr(c.name);
  for (const p of session.plugins ?? []) p.label = tr(p.label);
  for (const sn of session.snapshots ?? []) sn.name = tr(sn.name);
  writeFileSync(join(dataDir, 'sesion.wstage'), JSON.stringify(session, null, 2));
} else {
  copyFileSync(fixture, join(dataDir, 'sesion.wstage'));
}
mkdirSync(join(dataDir, 'cpf'));
mkdirSync(join(dataDir, 'clap'));
if (testClap) copyFileSync(testClap, join(dataDir, 'clap', 'ws-test.clap'));
const port = await freePort();
let log = '';
// WS-114 (e): `BACKLINEDSP_E=1` hace sólo las capturas y el recorrido del remoto por modos (e-*); `BACKLINEDSP_CAPTURE_AUDIO=simulated`
// abre el dispositivo simulado (Canales › Dispositivo con datos reales en vez de «Cerrado»).
const modesRun = process.env.BACKLINEDSP_E === '1';
const child = spawn(engine, ['--headless', `--audio=${process.env.BACKLINEDSP_CAPTURE_AUDIO ?? 'off'}`, `--port=${port}`, `--remote-ui=${dist}`, `--session=${join(dataDir, 'sesion.wstage')}`], {
  env: envWith({ BACKLINEDSP_DATA_DIR: dataDir, ...EMPTY_PLUGIN_FOLDERS }),
  stdio: ['ignore', 'pipe', 'pipe'],
  windowsHide: true
});
child.stdout.on('data', (d) => (log += d));
child.stderr.on('data', (d) => (log += d));

async function waitFor(what, probe, ms = 20000) {
  const end = Date.now() + ms;
  while (Date.now() < end) {
    const v = await probe();
    if (v) return v;
    await sleep(25);
  }
  throw new Error(`Tiempo agotado: ${what}`);
}

let browser = null;
try {
  await waitFor('motor', () => log.includes('BacklineDSP engine listo'));
  const token = JSON.parse(readFileSync(join(dataDir, 'engine.json'), 'utf8')).token;

  // Un cliente "desktop" (no cuenta como remoto) prepara el estado de ejemplo.
  const ws = new WebSocket(`ws://127.0.0.1:${port}/ws`);
  let nextId = 1;
  const pending = new Map();
  await new Promise((res) => {
    ws.on('open', () => ws.send(JSON.stringify({ type: 'hello', data: { protocolVersion: '1.0', clientKind: 'desktop', clientName: 'Preparación', token } })));
    ws.on('message', (raw) => {
      const m = JSON.parse(raw.toString());
      if (m.type === 'state.full') res();
      if (m.type === 'result') pending.get(m.id)?.(m);
    });
  });
  const send = (type, data = {}) =>
    new Promise((res) => {
      const id = nextId++;
      pending.set(id, (m) => res(m));
      ws.send(JSON.stringify({ type, id, data }));
    });
  const must = async (type, data) => {
    const m = await send(type, data);
    if (!m.data.ok) throw new Error(`${type} falló: ${JSON.stringify(m.data.error)}`);
    return m.data.data;
  };
  const engineState = async () => {
    const res = await fetch(`http://127.0.0.1:${port}/api/state`, { headers: { Authorization: `Bearer ${token}` } });
    const body = await res.json();
    return body.state ?? body.data?.state ?? body;
  };

  await must('snapshot.save', { name: sample('Canción 2 - rock', 'Song 2 - rock') });
  await must('snapshot.save', { name: sample('Final - bises', 'Finale - encore') });
  await must('snapshot.recall', { snapshotId: 'sn1' });
  await must('channel.set', { channelId: 'ch2', mute: true });
  // Canal 1 con ramas paralelas, una suma, una key desde el canal 2 y un envío al bus: la vista Cadena tiene algo que contar.
  await must('routing.disconnect', { channelId: 'ch1', from: 'pl1', to: 'pl2', port: 'main' });
  await must('routing.disconnect', { channelId: 'ch1', from: 'pl2', to: 'pre', port: 'main' });
  const sum = (await must('routing.addNode', { channelId: 'ch1', kind: 'sum' })).nodeId;
  await must('routing.connect', { channelId: 'ch1', from: 'in', to: 'pl2', port: 'main' });
  await must('routing.connect', { channelId: 'ch1', from: 'pl1', to: sum, port: 'main' });
  await must('routing.connect', { channelId: 'ch1', from: 'pl2', to: sum, port: 'main' });
  await must('routing.connect', { channelId: 'ch1', from: sum, to: 'pre', port: 'main' });
  await must('routing.connect', { channelId: 'ch1', from: 'ch2.in', to: 'pl2', port: 'sidechain' });
  // La sesión de ejemplo no tiene bus: se cambia su cuarto canal (una entrada "Bus FX") por un bus de verdad.
  await must('channel.remove', { channelId: 'ch4' });
  const bus = (await must('channel.addBus', { name: sample('Bus FX', 'FX Bus'), width: 2, out: [5, 6] })).channelId;
  await must('send.add', { channelId: 'ch1', to: { bus }, pre: false });
  await must('send.add', { channelId: 'ch3', to: { bus }, pre: true });
  if (modesRun) {
    // Mapping con algo que enseñar: un mute, un paso de snapshot, un recall por PC y, si hay parámetros, uno con rango.
    await must('control.binding.add', { source: 'cc:1:20', action: { kind: 'setMute', channel: 'ch2' }, label: sample('Mute guitarra', 'Mute guitar') });
    await must('control.binding.add', { source: 'note:10:41', action: { kind: 'stepSnapshot', step: 1 }, label: sample('Siguiente', 'Next') });
    await must('control.binding.add', { source: 'pc:1:5', action: { kind: 'recallSnapshot', snapshot: 'sn2' }, label: sample('Canción 2', 'Song 2') });
    const st0 = await engineState();
    const firstPlugin = Object.keys(st0.plugins ?? {})[0];
    const firstParam = firstPlugin ? st0.plugins[firstPlugin].paramOrder?.[0] : undefined;
    if (firstParam) await must('control.binding.add', { source: 'cc:*:7', action: { kind: 'setParam', node: firstPlugin, param: firstParam, min: 0.1, max: 0.9, inverted: true }, label: sample('Ganancia', 'Gain') });
    await send('session.save', {}); // sin «sin guardar» en la barra: el estado de ejemplo no debe apretar el bloque del snapshot
    // `BACKLINEDSP_DUMP_STATE=<ruta>` graba el `state.full` real de este estado (envíos, bindings, tres snapshots, audio simulado):
    // es el fixture `remote-ui/tests/fixtures/ws114e-state-full.json` de los tests de proyección de Canales y Mapping.
    if (process.env.BACKLINEDSP_DUMP_STATE) writeFileSync(process.env.BACKLINEDSP_DUMP_STATE, JSON.stringify(await engineState(), null, 1) + '\n');
  }

  // Chrome en headless con perfil propio y un puerto de depuración efímero en loopback: se navega en tiempo real (el
  // modo de tiempo virtual rompería el latido de la app) y se captura con CDP.
  browser = spawn(
    chrome,
    ['--headless=new', '--disable-gpu', '--hide-scrollbars', '--no-first-run', '--disable-extensions', `--user-data-dir=${profile}`, '--remote-debugging-port=0', 'about:blank'],
    { stdio: ['ignore', 'ignore', 'pipe'], windowsHide: true }
  );
  let browserLog = '';
  browser.stderr.on('data', (d) => (browserLog += d));
  const wsUrl = (await waitFor('DevTools', () => /DevTools listening on (ws:\/\/\S+)/.exec(browserLog)?.[1])).trim();
  const cdp = new WebSocket(wsUrl);
  await new Promise((res) => cdp.on('open', res));
  let cdpId = 0;
  const cdpPending = new Map();
  cdp.on('message', (raw) => {
    const m = JSON.parse(raw.toString());
    if (m.id && cdpPending.has(m.id)) cdpPending.get(m.id)(m);
  });
  const call = (method, params = {}, sessionId) =>
    new Promise((res, rej) => {
      const id = ++cdpId;
      cdpPending.set(id, (m) => (m.error ? rej(new Error(`${method}: ${m.error.message}`)) : res(m.result)));
      cdp.send(JSON.stringify({ id, method, params, ...(sessionId ? { sessionId } : {}) }));
    });

  const audit = [];
  const failures = [];

  /** Abre una pestaña con el tamaño dado, navega, espera, y ejecuta `after(page)` antes de fotografiar. */
  async function shoot(name, width, height, hash, { show = false, mobile = false, touch = false, noToken = false, after } = {}) {
    await send('show.set', { on: Boolean(show) });
    await sleep(200);
    const { targetId } = await call('Target.createTarget', { url: 'about:blank' });
    const { sessionId } = await call('Target.attachToTarget', { targetId, flatten: true });
    await call('Emulation.setDeviceMetricsOverride', { width, height, deviceScaleFactor: mobile ? 2 : 1, mobile }, sessionId);
    // Con puntero táctil la app elige la densidad Táctil (56 px); sin él, Normal (44 px), como pide el refinamiento de WS-082.
    if (mobile || touch) await call('Emulation.setTouchEmulationEnabled', { enabled: true, maxTouchPoints: 5 }, sessionId);
    // Sin token se usa `localhost`: otro origen, así no hereda el token que los pasos anteriores guardaron en localStorage.
    const themeQuery = [currentTheme ? `theme=${currentTheme}` : '', langQuery].filter(Boolean).join('&');
    const url = noToken
      ? `http://localhost:${port}/${themeQuery ? `?${themeQuery}` : ''}`
      : `http://127.0.0.1:${port}/?token=${token}${themeQuery ? `&${themeQuery}` : ''}${hash}`;
    await call('Page.navigate', { url }, sessionId);
    await sleep(2500); // conectar, recibir state.full y pintar
    const evaluate = async (expression) => {
      const r = await call('Runtime.evaluate', { expression, returnByValue: true, awaitPromise: true }, sessionId);
      if (r.exceptionDetails) throw new Error(`evaluate: ${r.exceptionDetails.text} ${r.exceptionDetails.exception?.description ?? ''}`);
      return r.result.value;
    };
    const page = { call: (m, p) => call(m, p, sessionId), evaluate, width, height };
    if (after) await after(page);

    // Auditoría de objetivos táctiles: todo lo que se puede tocar y mide menos de 44 px en algún lado.
    const small = await evaluate(`(() => {
      const bad = [];
      const sel = 'button, [role=button], [role=slider], a[href], input, summary, select';
      for (const el of document.querySelectorAll(sel)) {
        const r = el.getBoundingClientRect();
        if (r.width === 0 || r.height === 0) continue;
        const style = getComputedStyle(el);
        if (style.visibility === 'hidden' || style.display === 'none') continue;
        if (r.width < 44 || r.height < 44) bad.push(el.tagName.toLowerCase() + ' "' + (el.getAttribute('aria-label') || el.textContent || '').trim().slice(0, 30) + '" ' + Math.round(r.width) + 'x' + Math.round(r.height));
      }
      return { total: document.querySelectorAll(sel).length, bad, overflowX: document.documentElement.scrollWidth - document.documentElement.clientWidth };
    })()`);
    audit.push(`${name}: ${small.total} controles, ${small.bad.length} por debajo de 44 px${small.bad.length ? ' -> ' + small.bad.join('; ') : ''}`);
    if (small.bad.length) failures.push(`${name}: ${small.bad.join('; ')}`);

    const { data } = await call('Page.captureScreenshot', { format: 'png' }, sessionId);
    writeFileSync(join(out, name), Buffer.from(data, 'base64'));
    await call('Target.closeTarget', { targetId });
    console.log(`${name}: ok`);
    await sleep(400); // el motor libera el único sitio de remoto al cerrarse el socket
  }

  const N = (base) => `${base}${suffix}.png`;
  const dragResult = {};
  const openSecondCard = async (page) => {
    // Un toque en la tarjeta del plugin abre su mini-panel (como en el escritorio).
    await page.evaluate(`(() => { const b = document.querySelectorAll('.card .body')[1]; b?.click(); })()`);
    await sleep(500);
  };
  const lightTheme = async (page) => {
    await page.evaluate(`document.documentElement.dataset.theme = 'light'`);
    await sleep(300);
  };
  // WS-116 (b): estados por tema (Rack con mini-panel, panel de plugin, Cues, Ajustes y conectar), en móvil, tablet táctil y
  // escritorio con puntero fino (densidad Normal). El tema llega por `?theme=` y se recuerda en el navegador.
  const funcLog = [];
  const logStep = (text) => {
    funcLog.push(text);
    console.log(`[08] ${text}`);
  };
  if (modesRun) {
    // ---- (e) Capturas por modo, tablet y teléfono, cinco temas ----
    for (const theme of ['dark', 'light', 'estudio', 'escenario', 'consola']) {
      currentTheme = theme;
      const E = (base) => `e-05-${base}-${theme}${suffix}.png`;
      const deviceTab = async (page) => {
        await page.evaluate(`(() => { [...document.querySelectorAll('[role=tab]')].find((b) => b.textContent.trim() === ${JSON.stringify(t('remote.channels.tab.device'))})?.click(); })()`);
        await sleep(300);
      };
      await shoot(E('tablet-1024-directo'), 1024, 768, '#live', { touch: true });
      await shoot(E('tablet-1024-canales'), 1024, 768, '#channels', { touch: true });
      await shoot(E('tablet-1024-dispositivo'), 1024, 768, '#channels', { touch: true, after: deviceTab });
      await shoot(E('tablet-1024-mapping'), 1024, 768, '#mapping', { touch: true });
      await shoot(E('tablet-1280-directo'), 1280, 800, '#live', { touch: true });
      await shoot(E('tablet-1280-rack'), 1280, 800, '', { touch: true });
      await shoot(E('tablet-1280-cues'), 1280, 800, '#snapshots', { touch: true });
      await shoot(E('telefono-directo'), 390, 844, '#live', { mobile: true });
      await shoot(E('telefono-mas'), 390, 844, '#more', { mobile: true });
      await shoot(E('telefono-canales'), 390, 844, '#channels', { mobile: true });
      await shoot(E('telefono-dispositivo'), 390, 844, '#channels', { mobile: true, after: deviceTab });
      await shoot(E('telefono-mapping'), 390, 844, '#mapping', { mobile: true });
    }
    currentTheme = '';
    // Con SHOW: todos los modos se abren; Directo sigue operativo y Canales y Mapping son de sólo lectura.
    await shoot(`e-05-show-tablet-1024-directo${suffix}.png`, 1024, 768, '#live', { show: true, touch: true });
    await shoot(`e-05-show-tablet-1024-canales${suffix}.png`, 1024, 768, '#channels', { show: true, touch: true });
    await shoot(`e-05-show-tablet-1024-mapping${suffix}.png`, 1024, 768, '#mapping', { show: true, touch: true });
    await shoot(`e-05-show-telefono-directo${suffix}.png`, 390, 844, '#live', { show: true, mobile: true });
    await shoot(`e-05-show-telefono-mas${suffix}.png`, 390, 844, '#more', { show: true, mobile: true });

    // ---- (e) Recorrido con el motor real: lo que hace cada vista ----
    const activeOf = async () => (await engineState()).activeSnapshot;
    logStep(`motor ${engine}; sesión de ejemplo; audio ${process.env.BACKLINEDSP_CAPTURE_AUDIO ?? 'off'}; idioma ${lang || 'es (por defecto)'}`);
    await shoot(`e-08-01-tablet-directo${suffix}.png`, 1024, 768, '#live', {
      touch: true,
      after: async (page) => {
        const before = await activeOf();
        logStep(`Directo (tablet): snapshot activo antes = ${before}`);
        await page.evaluate(`document.querySelector('.fire')?.click()`);
        await sleep(600);
        const after = await activeOf();
        logStep(`Directo: un toque en el disparo grande -> snapshot activo ${after}`);
        if (after === before) failures.push('Directo: el disparo no cambió el snapshot');
        await page.evaluate(`document.querySelector('[aria-label=${JSON.stringify(t('remote.cue.prev'))}].step')?.click()`);
        await sleep(600);
        const back = await activeOf();
        logStep(`Directo: ‹ -> snapshot activo ${back}`);
        if (back !== before) failures.push('Directo: ‹ no volvió al snapshot anterior');
        await page.evaluate(`document.querySelector('[aria-label=${JSON.stringify(t('remote.cue.next'))}].step')?.click()`);
        await sleep(600);
        logStep(`Directo: › -> snapshot activo ${await activeOf()}`);
        await page.evaluate(`document.querySelector('.panic')?.click()`);
        await sleep(500);
        const panicOn = (await engineState()).engine?.panic?.on === true;
        logStep(`Directo: PÁNICO -> engine.panic.on = ${panicOn}`);
        if (!panicOn) failures.push('Directo: el pánico no se activó');
        await page.evaluate(`document.querySelector('.panic')?.click()`);
        await sleep(300);
        await page.evaluate(`document.querySelector('.panic')?.click()`);
        await sleep(500);
        logStep(`Directo: PÁNICO otra vez (dos toques) -> engine.panic.on = ${(await engineState()).engine?.panic?.on === true}`);
        const meters = await page.evaluate(`document.querySelectorAll('.strip [role=meter]').length`);
        logStep(`Directo: ${meters} medidores de canal a la vista`);
      }
    });
    await shoot(`e-08-02-tablet-canales-sololectura${suffix}.png`, 1024, 768, '#channels', {
      touch: true,
      after: async (page) => {
        const edit = await page.evaluate(`[...document.querySelectorAll('button')].map((b) => b.textContent.trim()).filter((text) => /Renombrar|Añadir|Quitar|Subir|Bajar|Aplicar|\\+ Canal|\\+ Bus|Rename|Add|Remove|Move up|Move down|Apply|\\+ Channel/.test(text))`);
        logStep(`Canales (tablet): botones de edición presentes = ${JSON.stringify(edit)}`);
        if (edit.length) failures.push(`Canales: hay controles de edición ${edit}`);
        const before = (await engineState()).channels.ch1.mute;
        await page.evaluate(`[...document.querySelectorAll('.actions button')].find((b) => b.textContent.trim() === ${JSON.stringify(t('remote.channel.mute'))})?.click()`);
        await sleep(600);
        const after = (await engineState()).channels.ch1.mute;
        logStep(`Canales (tablet): Mute del canal 1 ${before} -> ${after} (orden ya permitida del remoto)`);
        await page.evaluate(`[...document.querySelectorAll('.actions button')].find((b) => b.textContent.trim() === ${JSON.stringify(t('remote.channel.mute'))})?.click()`);
        await sleep(300);
      }
    });
    await shoot(`e-08-03-tablet-mapping-sololectura${suffix}.png`, 1024, 768, '#mapping', {
      touch: true,
      after: async (page) => {
        const rows = await page.evaluate(`document.querySelectorAll('ul[aria-label=${JSON.stringify(t('remote.mapping.list.a11y'))}] li').length`);
        const edit = await page.evaluate(`[...document.querySelectorAll('button')].map((b) => b.textContent.trim()).filter((text) => /Aprender|Añadir|Quitar|Rango|Learn|Add|Remove|Range/.test(text))`);
        logStep(`Mapping (tablet): ${rows} filas; botones de edición presentes = ${JSON.stringify(edit)}`);
        if (edit.length) failures.push(`Mapping: hay controles de edición ${edit}`);
        await page.evaluate(`(() => { const i = document.querySelector('input[type=search]'); i.value = 'mute'; i.dispatchEvent(new Event('input', { bubbles: true })); })()`);
        await sleep(300);
        logStep(`Mapping: filtro «mute» -> ${await page.evaluate(`document.querySelectorAll('ul[aria-label=${JSON.stringify(t('remote.mapping.list.a11y'))}] li').length`)} fila(s)`);
      }
    });
    await shoot(`e-08-04-telefono-historial${suffix}.png`, 390, 844, '#live', {
      mobile: true,
      after: async (page) => {
        const hash = () => page.evaluate('location.hash');
        const click = (label) => page.evaluate(`[...document.querySelectorAll('nav button')].find((b) => b.getAttribute('aria-label') === '${label}')?.click()`);
        logStep(`Teléfono: arranca en ${await hash()}`);
        await click(t('remote.mode.cues'));
        await sleep(300);
        logStep(`Teléfono: Cues -> ${await hash()}`);
        await click(t('remote.nav.more'));
        await sleep(300);
        logStep(`Teléfono: Más -> ${await hash()}`);
        await page.evaluate(`[...document.querySelectorAll('.more button')].find((b) => b.textContent.includes(${JSON.stringify(t('remote.mode.channels'))}))?.click()`);
        await sleep(300);
        logStep(`Teléfono: Más > Canales -> ${await hash()}`);
        const tabs = await page.evaluate(`[...document.querySelectorAll('nav[aria-label=${JSON.stringify(t('remote.nav.views'))}] button')].map((b) => b.textContent.trim() + ':' + b.getAttribute('aria-pressed') + ':' + Math.round(b.getBoundingClientRect().height))`);
        logStep(`Teléfono: pestaña inferior (texto:resaltada:alto) = ${JSON.stringify(tabs)}`);
        await page.evaluate('history.back()');
        await sleep(400);
        const back1 = await hash();
        logStep(`Teléfono: atrás -> ${back1}`);
        if (back1 !== '#more') failures.push(`historial: atrás debía volver a #more y volvió a ${back1}`);
        await page.evaluate('history.back()');
        await sleep(400);
        const back2 = await hash();
        logStep(`Teléfono: atrás -> ${back2}`);
        if (back2 !== '#snapshots') failures.push(`historial: atrás debía volver a #snapshots y volvió a ${back2}`);
      }
    });
    await shoot(`e-08-05-show-directo-dispara${suffix}.png`, 1024, 768, '#live', {
      show: true,
      touch: true,
      after: async (page) => {
        const before = await activeOf();
        const locked = await page.evaluate(`document.querySelector('button.show[aria-pressed=true]') !== null && document.querySelector('.lock-badge') === null`);
        if (!locked) failures.push('SHOW: debe haber una sola señal (botón SHOW resaltado, sin insignia aparte en la tablet)');
        logStep(`SHOW: una sola señal (botón resaltado, sin insignia) = ${locked}; snapshot activo antes = ${before}`);
        await page.evaluate(`document.querySelector('.fire')?.click()`);
        await sleep(600);
        const after = await activeOf();
        logStep(`SHOW: el disparo de Directo funciona -> ${after}`);
        if (after === before) failures.push('SHOW: Directo no disparó');
        const modes = await page.evaluate(`[...document.querySelectorAll('nav[aria-label=${JSON.stringify(t('remote.nav.modes'))}] button')].map((b) => b.getAttribute('aria-label') + (b.disabled ? ':desactivado' : ''))`);
        logStep(`SHOW: franja de modos = ${JSON.stringify(modes)}`);
        if (modes.some((m) => m.endsWith(':desactivado'))) failures.push('SHOW: un modo está desactivado');
      }
    });
    // Servido por el motor: el bundle que sirve trae la franja nueva.
    const html = await (await fetch(`http://127.0.0.1:${port}/`)).text();
    const asset = /assets\/[^"']+\.js/.exec(html)?.[0];
    const js = asset ? await (await fetch(`http://127.0.0.1:${port}/${asset}`)).text() : '';
    logStep(`El motor sirve ${asset ?? '(sin bundle)'}: contiene «${t('remote.nav.modes')}» = ${js.includes(t('remote.nav.modes'))}, «${t('remote.mode.live')}» = ${js.includes(t('remote.mode.live'))}, «${t('remote.mode.mapping')}» = ${js.includes(t('remote.mode.mapping'))}`);
    writeFileSync(join(out, `e-08-funcionamiento${suffix}.log`), [`WS-114 (e) remoto con el motor real, ${new Date().toString()}`, ...funcLog].join('\n') + '\n');
  }
  for (const theme of modesRun ? [] : themeList) {
    currentTheme = theme;
    const T = (base) => `${base}-${theme}${suffix}.png`;
    await shoot(T('05-remote-rack-phone'), 390, 844, '', { mobile: true, after: openSecondCard });
    await shoot(T('05-remote-rack-tablet'), 1280, 900, '', { touch: true, after: openSecondCard });
    await shoot(T('05-remote-rack-normal'), 1366, 768, '', { after: openSecondCard });
    await shoot(T('05-remote-plugin-phone'), 390, 844, '#plugin/pl2', { mobile: true });
    await shoot(T('05-remote-plugin-tablet'), 1024, 768, '#plugin/pl2', { touch: true });
    await shoot(T('05-remote-cues-phone'), 390, 844, '#snapshots', { mobile: true });
    await shoot(T('05-remote-cues-tablet'), 1024, 768, '#snapshots', { touch: true });
    await shoot(T('05-remote-ajustes-phone'), 390, 844, '#settings', { mobile: true });
    await shoot(T('05-remote-ajustes-normal'), 1366, 768, '#settings');
  }
  currentTheme = '';

  // La tanda normal (WS-037/WS-082) no se ejecuta con `BACKLINEDSP_THEMES`.
  tanda: {
  if (themeList.length || modesRun) break tanda;
  await shoot(N('05-remote-rack-tablet'), 1024, 768, '', { touch: true });
  await shoot(N('05-remote-rack-tablet-vertical'), 768, 1024, '', { touch: true });
  await shoot(N('05-remote-rack-tablet-panel'), 1280, 900, '', { touch: true, after: openSecondCard });
  await shoot(N('05-remote-rack-tablet-vertical-panel'), 768, 1024, '', { touch: true, after: openSecondCard });
  await shoot(N('05-remote-rack-normal'), 1366, 768, '');
  await shoot(N('05-remote-rack-normal-panel'), 1366, 768, '', { after: openSecondCard });
  await shoot(N('05-remote-rack-light-tablet'), 1280, 900, '', { touch: true, after: async (page) => { await openSecondCard(page); await lightTheme(page); } });
  await shoot(N('05-remote-rack-phone'), 390, 844, '', { mobile: true });
  await shoot(N('05-remote-chain-tablet'), 1024, 768, '#chain/ch1', { touch: true });
  await shoot(N('05-remote-chain-phone'), 390, 844, '#chain/ch1', { mobile: true });
  await shoot(N('05-remote-chain-bus'), 1024, 768, `#chain/${bus}`);
  await shoot(N('05-remote-chain-linear'), 1024, 768, '#chain/ch3');

  // Arrastre de un deslizador con el dedo (eventos táctiles del protocolo de depuración): cambia el parámetro y la
  // página no se desplaza ni en vertical aunque el dedo se desvíe.
  await shoot(N('05-remote-plugin-phone'), 390, 844, '#plugin/pl2', {
    mobile: true,
    after: async (page) => {
      const before = (await engineState()).plugins.pl2.params['1001'].value;
      const rect = await page.evaluate(`(() => { const r = document.querySelector('[role=slider]').getBoundingClientRect(); return { x: r.left, y: r.top + r.height / 2, w: r.width }; })()`);
      const startX = rect.x + 20;
      const touch = (type, x, y) => page.call('Input.dispatchTouchEvent', { type, touchPoints: type === 'touchEnd' ? [] : [{ x, y, id: 1 }] });
      await page.evaluate('window.scrollTo(0, 0)');
      await touch('touchStart', startX, rect.y);
      for (let i = 1; i <= 10; i++) {
        await touch('touchMove', startX + (rect.w - 60) * (i / 10), rect.y + i * 4); // el dedo se desvía 40 px hacia abajo
        await sleep(30);
      }
      await touch('touchEnd');
      await sleep(400);
      const after = (await engineState()).plugins.pl2.params['1001'].value;
      const scrolled = await page.evaluate('window.scrollY + document.querySelector(".content")?.scrollTop');
      dragResult.before = before;
      dragResult.after = after;
      dragResult.scrolled = scrolled;
      if (!(after > before + 0.3)) failures.push(`arrastre: el parámetro no subió (${before} -> ${after})`);
      if (scrolled !== 0) failures.push(`arrastre: la página se desplazó (${scrolled})`);
    }
  });
  await shoot(N('05-remote-snapshots-tablet'), 1024, 768, '#snapshots', { touch: true });
  await shoot(N('05-remote-show-rack-tablet'), 1024, 768, '', { show: true, touch: true });
  await shoot(N('05-remote-settings-tablet'), 1024, 768, '#settings', { touch: true });

  // Biblioteca: se escanea la carpeta de prueba (nada más) y se fotografía con un plugin elegido.
  // `scanner.start` escanea además las carpetas de plugins del sistema de quien ejecuta (extraPaths AÑADE, no sustituye), así que
  // está apagado por defecto (QA WS-328): sólo con `--with-scan` explícito. Sin él se salta la biblioteca, que depende del escaneo.
  if (testClap && !withScan) console.log('Biblioteca omitida: sin --with-scan no se llama a scanner.start (escanea carpetas del sistema).');
  if (testClap && withScan) {
    await must('scanner.start', { formats: ['CLAP'], extraPaths: [join(dataDir, 'clap')] });
    await waitFor('escaneo', async () => {
      const s = (await engineState()).scanner;
      return s && !s.running && s.lastSummary;
    }, 30000);
    // Defensa: el catálogo sólo puede contener el plugin de prueba; si no, se aborta antes de fotografiar nada más.
    const catalog = (await must('plugins.catalog', {})).plugins;
    if (catalog.length === 0 || catalog.some((p) => p.vendor !== 'BacklineDSP')) {
      throw new Error(`El escaneo vio plugins ajenos al de prueba: ${catalog.map((p) => p.name).join(', ')}`);
    }
    await shoot(N('05-remote-library-tablet'), 1024, 768, '#library/ch2', {
      touch: true,
      after: async (page) => {
        await page.evaluate(`(() => { document.querySelector('ul[aria-label=Plugins] li button')?.click(); })()`);
        await sleep(400);
      }
    });
    await shoot(N('05-remote-library-phone'), 390, 844, '#library/ch2', {
      mobile: true,
      after: async (page) => {
        await page.evaluate(`(() => { document.querySelector('ul[aria-label=Plugins] li button')?.click(); })()`);
        await sleep(400);
      }
    });
    await shoot(N('05-remote-library-show'), 1024, 768, '#library/ch2', {
      show: true,
      after: async (page) => {
        await page.evaluate(`(() => { document.querySelector('ul[aria-label=Plugins] li button')?.click(); })()`);
        await sleep(400);
      }
    });
  } else {
    if (!testClap) console.log('Sin ws-test.clap: se omiten las capturas de la biblioteca.');
  }
  await shoot(N('05-remote-connect-phone'), 390, 844, '', { mobile: true, noToken: true });
  } // tanda

  writeFileSync(
    join(out, `${suffix.replace(/^-/, '')}-touch-audit.txt`),
    [
      'Auditoría de objetivos táctiles (>= 44 px de ancho y alto) en cada vista fotografiada:',
      ...audit,
      '',
      `Arrastre con el dedo en un deslizador (390x844, el dedo se desvía 40 px en vertical): parámetro ${dragResult.before} -> ${dragResult.after}, desplazamiento de la página ${dragResult.scrolled}`,
      failures.length ? `\nFALLOS:\n${failures.join('\n')}` : '\nSin fallos.'
    ].join('\n') + '\n'
  );
  console.log(audit.join('\n'));
  if (failures.length) console.error(`FALLOS:\n${failures.join('\n')}`);

  cdp.close();
  browser.kill();
  await send('show.set', { on: false });
  ws.close();
  const closer = new WebSocket(`ws://127.0.0.1:${port}/ws`);
  await new Promise((res) => {
    closer.on('open', () => closer.send(JSON.stringify({ type: 'hello', data: { protocolVersion: '1.0', clientKind: 'cli', clientName: 'cierre', token } })));
    closer.on('message', (raw) => {
      if (JSON.parse(raw.toString()).type === 'state.full') {
        closer.send(JSON.stringify({ type: 'engine.shutdown', id: 1, data: { save: false } }));
        res();
      }
    });
  });
  await waitFor('salida del motor', () => child.exitCode !== null, 10000).catch(() => child.kill());
  process.exitCode = failures.length ? 1 : 0;
} catch (error) {
  console.error(error);
  process.exitCode = 1;
} finally {
  browser?.kill();
  if (child.exitCode === null) child.kill();
  await sleep(1000); // que sueltan sus archivos antes de borrar las carpetas temporales
  for (const dir of [dataDir, profile]) {
    try {
      removeScratchDir(dir, { maxRetries: 5, retryDelay: 400 });
    } catch (error) {
      console.error(`No se pudo borrar ${dir}: ${error.code}`);
    }
  }
}
