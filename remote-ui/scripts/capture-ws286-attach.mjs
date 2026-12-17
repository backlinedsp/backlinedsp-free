// WS-286 ronda 2: capturas del remoto web (teléfono 390 x 844 a 3x = 1170 x 2532) de un motor que YA está en marcha (el del arnés
// `core/ui/tests/Ws286Captures.cpp`, con la misma sesión y los mismos plugins reales que el escritorio). Sólo Chromium headless
// con perfil propio DENTRO del repositorio y puerto de depuración en loopback; no abre el navegador del usuario, no envía
// entrada del sistema (sólo se navega a #hash y se fotografía por CDP) y no toca el motor.
// Uso: node scripts/capture-ws286-attach.mjs <puerto> <token> <carpeta de salida> [alto] [ancho] [--lang=<código>]
// Idioma (WS-302 y4): `--lang=en` o la variable BACKLINEDSP_TEST_LANG (alias WORKSTAGE_TEST_LANG; el arnés de C++ la hereda
// al lanzar este script) añaden `?lang=` a la URL. Los nombres de la sesión los pone el arnés (tabla `kSessionNames`). Sin
// idioma, como siempre.
import { spawn } from 'node:child_process';
import { existsSync, mkdirSync, writeFileSync } from 'node:fs';
import { join, resolve } from 'node:path';
import { makeScratchDir, redirectSystemTmp, removeScratchDir } from './scratch.mjs';
import WebSocket from 'ws';

const args = process.argv.slice(2);
const [port, token, outArg, heightArg, widthArg] = args.filter((a) => !a.startsWith('--'));
const lang = (args.find((a) => a.startsWith('--lang='))?.slice('--lang='.length) ?? process.env.BACKLINEDSP_TEST_LANG ?? process.env.WORKSTAGE_TEST_LANG ?? '').trim();
if (lang && !/^[A-Za-z]{2,3}(-[A-Za-z0-9]{2,8})*$/.test(lang)) {
  console.error(`Idioma no válido: ${lang}`);
  process.exit(2);
}
const langQuery = lang ? `&lang=${encodeURIComponent(lang)}` : '';
if (!port || !token || !outArg) {
  console.error('uso: node scripts/capture-ws286-attach.mjs <puerto> <token> <salida> [alto] [ancho]');
  process.exit(2);
}
const width = Number(widthArg ?? 390);
const height = Number(heightArg ?? 844);
const out = resolve(outArg);
const chrome = ['C:/Program Files/Google/Chrome/Application/chrome.exe', 'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe'].find((p) => existsSync(p));
if (!chrome) {
  console.error('no hay Chromium');
  process.exit(2);
}
mkdirSync(out, { recursive: true });
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
redirectSystemTmp();
const profile = makeScratchDir('backlinedsp-ws286-chrome-');
let browser = null;
async function waitFor(what, probe, ms = 20000) {
  const end = Date.now() + ms;
  while (Date.now() < end) { const v = await probe(); if (v) return v; await sleep(25); }
  throw new Error(`Tiempo agotado: ${what}`);
}
try {
  browser = spawn(chrome, ['--headless=new', '--disable-gpu', '--hide-scrollbars', '--no-first-run', '--disable-extensions', `--user-data-dir=${profile}`, '--remote-debugging-port=0', 'about:blank'], { stdio: ['ignore', 'ignore', 'pipe'], windowsHide: true });
  let browserLog = '';
  browser.stderr.on('data', (d) => (browserLog += d));
  const wsUrl = (await waitFor('DevTools', () => /DevTools listening on (ws:\/\/\S+)/.exec(browserLog)?.[1])).trim();
  const cdp = new WebSocket(wsUrl);
  await new Promise((res) => cdp.on('open', res));
  let cdpId = 0;
  const pending = new Map();
  cdp.on('message', (raw) => { const m = JSON.parse(raw.toString()); if (m.id && pending.has(m.id)) pending.get(m.id)(m); });
  const call = (method, params = {}, sessionId) => new Promise((res, rej) => { const id = ++cdpId; pending.set(id, (m) => (m.error ? rej(new Error(`${method}: ${m.error.message}`)) : res(m.result))); cdp.send(JSON.stringify({ id, method, params, ...(sessionId ? { sessionId } : {}) })); });
  // [archivo, hash, ancho, alto, táctil]; ancho 0 = el medido para dos tiras enteras (teléfono)
  const views = [
    ['IMG-05-remoto-rack.png', '', 0, 0],
    ['IMG-05b-remoto-directo.png', '#live', 0, 0],
    ['IMG-05b2-remoto-directo-390.png', '#live', 390, 844],
    ['IMG-05c-remoto-cues.png', '#snapshots', 0, 0],
    ['IMG-05d-remoto-tableta-rack.png', '', 1280, 800]
  ];
  // Ancho para que el Rack del remoto enseñe DOS tiras enteras (cada una mide `--strip-min-width`): se mide en una página de
  // prueba con la tira 2 y el margen reales, y se mantiene la proporción de teléfono (9 : 19,5). Sin medir, en 390 px la
  // segunda tira queda cortada a medias.
  let useWidth = width;
  let useHeight = height;
  if (!widthArg) {
    const { targetId } = await call('Target.createTarget', { url: 'about:blank' });
    const { sessionId } = await call('Target.attachToTarget', { targetId, flatten: true });
    await call('Emulation.setDeviceMetricsOverride', { width, height, deviceScaleFactor: 3, mobile: true }, sessionId);
    await call('Emulation.setTouchEmulationEnabled', { enabled: true, maxTouchPoints: 5 }, sessionId);
    await call('Page.navigate', { url: `http://127.0.0.1:${port}/?token=${token}${langQuery}` }, sessionId);
    await sleep(4000);
    const r = await call('Runtime.evaluate', { expression: `(() => { const rack = document.querySelector('.rack'); const kids = rack ? [...rack.children] : []; if (kids.length < 2) return 0; const pad = parseFloat(getComputedStyle(rack).paddingLeft) || 0; return Math.ceil(kids[1].getBoundingClientRect().right + pad); })()`, returnByValue: true }, sessionId);
    if (r.result.value > 0) {
      useWidth = r.result.value;
      useHeight = Math.round((useWidth * 19.5) / 9);
    }
    console.log(`ancho medido para dos tiras enteras: ${useWidth} x ${useHeight}`);
    await call('Target.closeTarget', { targetId });
    await sleep(600);
  }
  for (const [name, hash, viewW, viewH] of views) {
    const w = viewW || useWidth;
    const h = viewH || useHeight;
    const { targetId } = await call('Target.createTarget', { url: 'about:blank' });
    const { sessionId } = await call('Target.attachToTarget', { targetId, flatten: true });
    await call('Emulation.setDeviceMetricsOverride', { width: w, height: h, deviceScaleFactor: viewW === 1280 ? 2 : 3, mobile: viewW !== 1280 }, sessionId);
    await call('Emulation.setTouchEmulationEnabled', { enabled: true, maxTouchPoints: 5 }, sessionId);
    await call('Page.navigate', { url: `http://127.0.0.1:${port}/?token=${token}${langQuery}${hash}` }, sessionId);
    await sleep(4500); // conectar, recibir state.full y pedir las miniaturas
    const { data } = await call('Page.captureScreenshot', { format: 'png' }, sessionId);
    writeFileSync(join(out, name), Buffer.from(data, 'base64'));
    console.log(`${name}: ok (${w}x${h} a ${viewW === 1280 ? 2 : 3}x)`);
    await call('Target.closeTarget', { targetId });
    await sleep(600); // el motor libera el sitio de remoto al cerrarse el socket
  }
  cdp.close();
} catch (error) {
  console.error(error);
  process.exitCode = 1;
} finally {
  browser?.kill();
  await sleep(1000);
  try { removeScratchDir(profile, { maxRetries: 5, retryDelay: 400 }); } catch (error) { console.error(`No se pudo borrar ${profile}: ${error.code}`); }
}
