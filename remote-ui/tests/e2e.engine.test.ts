// Integración contra el motor real (WS-037). Lanza `backlinedsp-free --headless` con carpeta de datos temporal, puerto
// libre y esta misma app (`dist/`) como remoto, y usa el código de la app (RemoteStore y Connection) con el cliente
// WebSocket de Node. Sin navegador ni ventanas. Se activa con BACKLINEDSP_ENGINE_EXE (npm run test:e2e lo busca solo).

import { spawn, type ChildProcess } from 'node:child_process';
import { copyFileSync, existsSync, mkdirSync, readFileSync, readdirSync } from 'node:fs';
import { request } from 'node:http';
import { createServer } from 'node:net';
import { join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { makeScratchDir, redirectSystemTmp, removeScratchDir } from '../scripts/scratch.mjs';
import { afterAll, beforeAll, describe, expect, it } from 'vitest';
// @ts-expect-error `ws` no lleva tipos en este proyecto (no se añade @types/ws)
import WebSocket from 'ws';
import type { SocketLike } from '../src/lib/protocol';
import { projectChain } from '../src/lib/chain';
import { channelCards, miniPanelParams } from '../src/lib/cards';
import { panicElapsedMs } from '../src/lib/panic';
import { projectPlugin } from '../src/lib/projection';
import { projectDevice } from '../src/lib/channels';
import { RemoteStore, describeError } from '../src/lib/store';
import { setLanguage } from '../src/lib/i18n';

redirectSystemTmp(); // WS-250 (b): ni el motor ni Node escriben en la carpeta temporal del sistema
const exe = process.env.BACKLINEDSP_ENGINE_EXE ?? '';
const root = resolve(fileURLToPath(new URL('..', import.meta.url)));
const dist = join(root, 'dist');
const fixture = resolve(root, '..', 'core', 'tests', 'fixtures', 'legacy', 'session-v1-example.wstage');

const enabled = exe !== '' && existsSync(exe) && existsSync(join(dist, 'index.html'));

// Plugin CLAP de prueba del propio repo (core/tests/plugins/clap): permite probar escaneo y carga sin tocar los plugins
// del usuario. Sin él (no compilado), las pruebas de biblioteca se omiten.
const clapName = 'ws-test.clap';
const testClap =
  [
    process.env.BACKLINEDSP_TEST_CLAP,
    ...['win-msvc', 'mac-clang', 'linux-gcc'].flatMap((preset) => [
      resolve(root, '..', 'build', preset, 'core', 'tests', 'Release', clapName),
      resolve(root, '..', 'build', preset, 'core', 'tests', clapName)
    ])
  ].find((candidate) => candidate && existsSync(candidate)) ?? '';
const TEST_CLAP_UID = 'ws.test.clap';
// Los de LAN abren el puerto en 0.0.0.0 y el cortafuegos puede avisar: sólo con WS_LAN_TESTS=1 (como en los tests de C++).
const lanTests = process.env.WS_LAN_TESTS === '1';

const sleep = (ms: number) => new Promise<void>((r) => setTimeout(r, ms));

/** Variables de entorno del hijo con `overrides` aplicadas sin distinguir mayúsculas (en Windows `COMMONPROGRAMFILES` y
 *  `CommonProgramFiles` son la misma variable: dejar las dos en el bloque hace que gane una cualquiera). */
function envWith(overrides: Record<string, string>): NodeJS.ProcessEnv {
  const env: NodeJS.ProcessEnv = { ...process.env };
  for (const [key, value] of Object.entries(overrides)) {
    for (const existing of Object.keys(env)) if (existing.toLowerCase() === key.toLowerCase()) delete env[existing];
    env[key] = value;
  }
  return env;
}

/** Carpetas estándar de plugins vacías: en Windows `CommonProgramFiles` se rehace a partir de `CommonProgramW6432`, así que
 *  hay que redirigir las tres variables (y CLAP_PATH) o el escaneo ve los plugins instalados en esta máquina. */
function emptyPluginFolders(empty: string): Record<string, string> {
  return { CommonProgramFiles: empty, CommonProgramW6432: empty, 'CommonProgramFiles(x86)': empty, CLAP_PATH: '' };
}

function freePort(): Promise<number> {
  return new Promise((resolvePort, reject) => {
    const server = createServer();
    server.once('error', reject);
    server.listen(0, '127.0.0.1', () => {
      const port = (server.address() as { port: number }).port;
      server.close(() => resolvePort(port));
    });
  });
}

async function waitFor<T>(what: string, probe: () => T | undefined | false, timeoutMs = 8000): Promise<T> {
  const deadline = Date.now() + timeoutMs;
  for (;;) {
    const value = probe();
    if (value) return value;
    if (Date.now() > deadline) throw new Error(`Tiempo agotado esperando: ${what}`);
    await sleep(20);
  }
}

/** GET sin normalizar la ruta (fetch la reescribiría y `../` nunca llegaría al motor). */
function rawGet(port: number, path: string): Promise<{ status: number; type: string; body: Buffer }> {
  return new Promise((resolveGet, reject) => {
    const req = request({ host: '127.0.0.1', port, path, method: 'GET' }, (res) => {
      const chunks: Buffer[] = [];
      res.on('data', (chunk: Buffer) => chunks.push(chunk));
      res.on('end', () =>
        resolveGet({ status: res.statusCode ?? 0, type: String(res.headers['content-type'] ?? ''), body: Buffer.concat(chunks) })
      );
    });
    req.on('error', reject);
    req.end();
  });
}

let child: ChildProcess | null = null;
let dataDir = '';
let sessionFile = '';
let port = 0;
let token = '';
let output = '';

const wsFactory = (origin?: string) => (url: string) =>
  new WebSocket(url, origin ? { headers: { Origin: origin } } : undefined) as unknown as SocketLike;

function newStore(name = 'Remoto e2e', origin?: string): RemoteStore {
  return new RemoteStore({ url: `ws://127.0.0.1:${port}/ws`, clientName: name, createSocket: wsFactory(origin) });
}

/** Conecta un remoto, ejecuta la prueba y siempre lo desconecta (el único sitio de Free queda libre). */
async function withRemote(run: (store: RemoteStore) => Promise<void>): Promise<void> {
  const store = newStore();
  try {
    store.connect(token);
    await waitFor('connected', () => store.current.status === 'connected');
    await run(store);
  } finally {
    store.disconnect();
    await sleep(150);
  }
}

describe.skipIf(!enabled)('remoto web contra el motor real', () => {
  beforeAll(async () => {
    dataDir = makeScratchDir('backlinedsp-ws037-e2e-');
    sessionFile = join(dataDir, 'sesion.wstage');
    copyFileSync(fixture, sessionFile);
    port = await freePort();
    // Las carpetas estándar de CLAP se apuntan a una carpeta vacía: un escaneo sólo ve el plugin de prueba, nunca los
    // plugins instalados en esta máquina.
    mkdirSync(join(dataDir, 'cpf'));
    mkdirSync(join(dataDir, 'clap'));
    if (testClap) copyFileSync(testClap, join(dataDir, 'clap', clapName));
    console.log(`e2e: motor ${exe} --headless --audio=off --port=${port} (puerto libre elegido por la prueba; nunca el 9470)`);
    child = spawn(exe, ['--headless', '--audio=off', `--port=${port}`, `--remote-ui=${dist}`, `--session=${sessionFile}`], {
      env: envWith({ BACKLINEDSP_DATA_DIR: dataDir, ...emptyPluginFolders(join(dataDir, 'cpf')) }),
      stdio: ['ignore', 'pipe', 'pipe'],
      windowsHide: true
    });
    child.stdout?.on('data', (d: Buffer) => (output += d.toString()));
    child.stderr?.on('data', (d: Buffer) => (output += d.toString()));
    await waitFor('engine.json', () => existsSync(join(dataDir, 'engine.json')), 20000);
    token = JSON.parse(readFileSync(join(dataDir, 'engine.json'), 'utf8')).token;
    await waitFor('el motor escuchando', () => output.includes('BacklineDSP engine listo'), 20000);
  }, 40000);

  afterAll(async () => {
    if (child && child.exitCode === null) {
      const store = newStore('cierre');
      try {
        store.connect(token);
        await waitFor('conexión de cierre', () => store.current.status === 'connected', 5000);
        await store.send('engine.shutdown', { save: false });
      } catch {
        /* si no conecta se mata el proceso */
      }
      store.disconnect();
      await waitFor('salida del motor', () => child!.exitCode !== null, 10000).catch(() => child!.kill());
    }
    removeScratchDir(dataDir);
  }, 30000);

  it('CA4: GET / sirve el index.html construido y /assets/* los bundles con su MIME', async () => {
    const index = await rawGet(port, '/');
    expect(index.status).toBe(200);
    expect(index.type).toContain('text/html');
    expect(index.body.equals(readFileSync(join(dist, 'index.html')))).toBe(true);

    const assets = readdirSync(join(dist, 'assets'));
    const js = assets.find((f) => f.endsWith('.js'))!;
    const css = assets.find((f) => f.endsWith('.css'))!;
    const jsReply = await rawGet(port, `/assets/${js}`);
    expect(jsReply.status).toBe(200);
    expect(jsReply.type).toContain('text/javascript');
    expect(jsReply.body.equals(readFileSync(join(dist, 'assets', js)))).toBe(true);
    const cssReply = await rawGet(port, `/assets/${css}`);
    expect(cssReply.status).toBe(200);
    expect(cssReply.type).toContain('text/css');
    // El index.html no lleva el token ni nada secreto.
    expect(index.body.toString()).not.toContain(token);
  });

  it('CA1: la ruta no sale de la carpeta del remoto', async () => {
    for (const path of ['/../package.json', '/assets/../../package.json', '/%2e%2e/package.json', '/..%5cpackage.json']) {
      const reply = await rawGet(port, path);
      expect(reply.status, path).toBe(400);
      expect(reply.body.toString()).not.toContain('backlinedsp-remote-ui');
    }
    expect((await rawGet(port, '/assets')).status).toBe(404);
    expect((await rawGet(port, '/api/health')).status).toBe(200);
  });

  it('conecta con el token, recibe state.full y publica la red del motor', () =>
    withRemote(async (store) => {
      const rack = store.current.rack;
      expect(rack.channels.map((c) => c.id)).toEqual(['ch1', 'ch2', 'ch3', 'ch4']);
      expect(rack.channels[0].slots.map((s) => s.id)).toEqual(['pl1', 'pl2']);
      expect(rack.activeSnapshotId).toBe('sn1');
      expect(rack.network.lan).toBe(false);
      expect(rack.network.port).toBe(port);
      expect(store.current.welcome?.product).toContain('Free');
      expect(store.current.welcome?.limits.remoteClients).toBe(1);
      expect(rack.limits.remoteClients.used).toBe(1); // este mismo remoto
      await waitFor('latencia', () => store.current.latencyMs !== null);
    }));

  it('CA3: param.set, bypass, mute y gesto vuelven como delta', () =>
    withRemote(async (store) => {
      expect((await store.send('param.set', { nodeId: 'pl2', paramId: '1001', value: 0.3 }))?.ok).toBe(true);
      await waitFor('delta de parámetro', () => store.current.doc?.plugins?.pl2.params?.['1001'].value === 0.3);

      expect((await store.setPluginBypass('pl1', true))?.ok).toBe(true);
      await waitFor('bypass', () => store.current.rack.channels[0].slots[0].bypass === true);

      expect((await store.setChannelMute('ch2', true))?.ok).toBe(true);
      await waitFor('mute', () => store.current.rack.channels[1].mute === true);

      expect((await store.gesture('pl2', '1001', 'begin'))?.ok).toBe(true);
      await waitFor('gesto', () => store.current.doc?.plugins?.pl2.params?.['1001'].gesture != null);
      expect((await store.gesture('pl2', '1001', 'end'))?.ok).toBe(true);
      await waitFor('fin del gesto', () => store.current.doc?.plugins?.pl2.params?.['1001'].gesture == null);

      await store.setPluginBypass('pl1', false);
      await store.setChannelMute('ch2', false);
    }));

  it('CA3: snapshot.save, snapshot.recall y anterior/siguiente restauran el estado', () =>
    withRemote(async (store) => {
      const param = () => store.current.doc?.plugins?.pl2.params?.['1001'].value;

      // Estado propio -> snapshot "Segunda".
      await store.send('param.set', { nodeId: 'pl2', paramId: '1001', value: 0.3 });
      await waitFor('valor 0.3', () => param() === 0.3);
      expect((await store.saveSnapshot('Segunda'))?.ok).toBe(true);
      await waitFor('snapshot nuevo', () => store.current.rack.snapshots.length === 2);
      const second = store.current.rack.snapshots[1];
      expect(second.name).toBe('Segunda');

      // El primero (del fichero de sesión) guarda 0.62 y ganancia +1.5 dB en ch1.
      expect((await store.recallSnapshot('sn1'))?.ok).toBe(true);
      await waitFor('recall de sn1', () => store.current.rack.activeSnapshotId === 'sn1');
      await waitFor('parámetro de sn1', () => param() === 0.62);
      await waitFor('ganancia de sn1', () => store.current.rack.channels[0].gainDb === 1.5);

      // Siguiente = Segunda (vuelve a 0.3); otra vez siguiente da la vuelta al primero.
      expect((await store.stepSnapshot(1))?.ok).toBe(true);
      await waitFor('siguiente', () => store.current.rack.activeSnapshotId === second.id);
      await waitFor('parámetro de Segunda', () => param() === 0.3);
      expect((await store.stepSnapshot(1))?.ok).toBe(true);
      await waitFor('vuelta al primero', () => store.current.rack.activeSnapshotId === 'sn1');
      expect((await store.stepSnapshot(-1))?.ok).toBe(true);
      await waitFor('anterior', () => store.current.rack.activeSnapshotId === second.id);
    }));

  it('CA3: el modo SHOW bloquea lo que dice la política y deja pasar el resto', () =>
    withRemote(async (store) => {
      expect((await store.setShowMode(true))?.ok).toBe(true);
      await waitFor('showLocked', () => store.current.rack.showLocked === true);
      try {
        for (const [type, data] of [
          ['snapshot.delete', { snapshotId: 'sn1' }],
          ['snapshot.update', { snapshotId: 'sn1' }],
          ['plugin.remove', { nodeId: 'pl1' }],
          ['channel.add', { name: 'Nuevo', in: [5], out: [5] }]
        ] as const) {
          expect(store.isLocked(type, data), type).toBe(true);
          const result = await store.request(type, data);
          expect(result.ok, type).toBe(false);
          expect(result.error?.code, type).toBe('show.locked');
        }
        // Operativos: parámetros, bypass, mute, recall y guardar uno nuevo.
        expect((await store.send('param.set', { nodeId: 'pl2', paramId: '1001', value: 0.4 }))?.ok).toBe(true);
        expect((await store.setChannelMute('ch3', true))?.ok).toBe(true);
        expect((await store.recallSnapshot('sn1'))?.ok).toBe(true);
        expect((await store.saveSnapshot('En directo'))?.ok).toBe(true);
        expect(store.isLocked('param.set', {})).toBe(false);
      } finally {
        expect((await store.setShowMode(false))?.ok).toBe(true);
        await waitFor('SHOW apagado', () => store.current.rack.showLocked === false);
        await store.setChannelMute('ch3', false);
      }
    }));

  it('(WS-050 b) panic.set llega como delta con su reloj, vale en modo SHOW y se apaga', () =>
    withRemote(async (store) => {
      expect(store.current.rack.panic).toEqual({ on: false, sinceMs: null });
      try {
        expect((await store.setPanic(true))?.ok).toBe(true);
        await waitFor('pánico activo', () => store.current.rack.panic.on);
        expect(store.current.rack.panic.sinceMs).not.toBeNull();
        // El reloj del motor llega con cada pong: con él se cuenta "activo desde hace N s".
        await waitFor('reloj del pong', () => store.current.panicClock !== null, 5000);
        const elapsed = panicElapsedMs(true, store.current.rack.panic.sinceMs, store.current.panicClock, store.now());
        expect(elapsed).not.toBeNull();
        expect(elapsed!).toBeGreaterThanOrEqual(0);
        expect(elapsed!).toBeLessThan(10000);
        expect((await store.setPanic(false))?.ok).toBe(true);
        await waitFor('pánico apagado', () => !store.current.rack.panic.on);
        expect(store.current.rack.panic.sinceMs).toBeNull();

        // En modo SHOW el pánico sigue operativo (el motor no responde show.locked).
        expect((await store.setShowMode(true))?.ok).toBe(true);
        await waitFor('showLocked', () => store.current.rack.showLocked === true);
        expect(store.isLocked('panic.set', { on: true })).toBe(false);
        expect((await store.setPanic(true))?.ok).toBe(true);
        await waitFor('pánico activo en SHOW', () => store.current.rack.panic.on);
        expect((await store.setPanic(false))?.ok).toBe(true);
        await waitFor('pánico apagado en SHOW', () => !store.current.rack.panic.on);
      } finally {
        await store.setPanic(false);
        await store.setShowMode(false);
        await waitFor('SHOW apagado', () => store.current.rack.showLocked === false);
      }
    }));

  it('CA3: un segundo remoto se rechaza por el límite de Free y la UI local no cuenta', async () => {
    const first = newStore('Tablet 1');
    const second = newStore('Tablet 2');
    try {
      first.connect(token);
      await waitFor('primer remoto', () => first.current.status === 'connected');

      second.connect(token);
      await waitFor('limit', () => second.current.status === 'limit');
      expect(second.current.statusDetail?.code).toBe('limit.remoteClients');
      // WS-334 (2c, c8): el motor manda `args = {max: 1}` en el error del saludo y el remoto en inglés lo compone.
      expect(second.current.statusDetail?.args).toEqual({ max: 1 });
      try {
        expect(setLanguage('en')).toBe(true);
        expect(describeError(second.current.statusDetail!)).toBe('Only 1 remote in Free: another one is already connected.');
      } finally {
        setLanguage('es');
      }
      expect(second.current.doc).toBeNull();

      // La UI de escritorio (token local desde 127.0.0.1, clientKind desktop) entra aunque haya un remoto.
      const socket = new WebSocket(`ws://127.0.0.1:${port}/ws`);
      const reply = await new Promise<string[]>((resolveReply) => {
        const types: string[] = [];
        socket.on('open', () =>
          socket.send(
            JSON.stringify({ type: 'hello', data: { protocolVersion: '1.0', clientKind: 'desktop', clientName: 'Escritorio e2e', token } })
          )
        );
        socket.on('message', (data: Buffer) => {
          types.push(JSON.parse(data.toString()).type);
          if (types.includes('state.full') || types.includes('error')) resolveReply(types);
        });
      });
      expect(reply).toContain('welcome');
      expect(reply).toContain('state.full');
      socket.close();

      // Al irse el primero, el segundo entra solo con su reintento (cada 3 s).
      first.disconnect();
      await waitFor('segundo remoto conectado', () => second.current.status === 'connected', 10000);
    } finally {
      first.disconnect();
      second.disconnect();
      await sleep(150);
    }
  }, 25000);

  it('un token falso o un origen ajeno se rechazan sin reintentos', async () => {
    const wrong = newStore('Intruso');
    wrong.connect('token-falso');
    await waitFor('rechazado', () => wrong.current.status === 'rejected');
    expect(wrong.current.statusDetail?.code).toBe('auth.invalidToken');
    wrong.disconnect();

    const foreign = newStore('Página ajena', 'http://evil.example');
    foreign.connect(token);
    await waitFor('origen rechazado', () => foreign.current.status === 'rejected');
    expect(foreign.current.statusDetail?.code).toBe('auth.originRejected');
    foreign.disconnect();
  });

  it('con la LAN cerrada, network.set false no corta la conexión', () =>
    withRemote(async (store) => {
      expect((await store.send('network.set', { lan: false }))?.ok).toBe(true);
      await sleep(300);
      expect(store.current.status).toBe('connected');
      expect(store.current.rack.network.lan).toBe(false);
    }));

  // --- WS-037 (b) -----------------------------------------------------------------------------------------------

  it('(b) la PWA se sirve desde el motor: manifiesto, service worker e iconos con su MIME, y la página ignora ?token=', async () => {
    const manifest = await rawGet(port, '/manifest.webmanifest');
    expect(manifest.status).toBe(200);
    expect(manifest.type).toContain('application/manifest+json');
    expect(JSON.parse(manifest.body.toString()).display).toBe('standalone');

    const worker = await rawGet(port, '/sw.js');
    expect(worker.status).toBe(200);
    expect(worker.type).toContain('text/javascript');
    expect(worker.body.equals(readFileSync(join(dist, 'sw.js')))).toBe(true);

    for (const icon of ['icon-192.png', 'icon-512.png', 'apple-touch-icon.png']) {
      const reply = await rawGet(port, `/icons/${icon}`);
      expect(reply.status, icon).toBe(200);
      expect(reply.type, icon).toBe('image/png');
      expect(reply.body.equals(readFileSync(join(dist, 'icons', icon))), icon).toBe(true);
    }
    // El QR abre /?token=...: el motor sirve la misma página y no refleja el token en ningún sitio.
    const paired = await rawGet(port, `/?token=${token}`);
    expect(paired.status).toBe(200);
    expect(paired.body.equals(readFileSync(join(dist, 'index.html')))).toBe(true);
    expect(paired.body.toString()).not.toContain(token);
  });

  it('(b) network.set valida su argumento y, con la LAN cerrada, no corta ni cambia nada', () =>
    withRemote(async (store) => {
      const before = store.current.rack.network;
      for (const bad of [{}, { lan: 'si' }, { lan: 1 }]) {
        const result = await store.request('network.set', bad);
        expect(result.ok, JSON.stringify(bad)).toBe(false);
        expect(result.error?.code, JSON.stringify(bad)).toBe('protocol.badMessage');
      }
      expect((await store.send('network.set', { lan: false }))?.ok).toBe(true);
      await sleep(300);
      expect(store.current.status).toBe('connected');
      expect(store.current.rack.network).toEqual(before);
      expect(before.addresses.every((a) => /^[0-9]+[.][0-9]+[.][0-9]+[.][0-9]+$/.test(a))).toBe(true);
      expect(before.addresses.some((a) => a.startsWith('127.') || a.startsWith('169.254.'))).toBe(false);
    }));

  it.skipIf(!lanTests)(
    '(b) network.set lan:true reabre el puerto en la LAN, el remoto reconecta solo y se puede volver a cerrar',
    () =>
      withRemote(async (store) => {
        expect((await store.send('network.set', { lan: true }))?.ok).toBe(true);
        await waitFor('corte y reconexión', () => store.current.status === 'connected' && store.current.rack.network.lan === true, 15000);
        expect(store.current.rack.network.port).toBe(port);
        expect((await store.send('network.set', { lan: false }))?.ok).toBe(true);
        await waitFor('LAN cerrada', () => store.current.status === 'connected' && store.current.rack.network.lan === false, 15000);
      }),
    40000
  );

  it('(WS-082) las tarjetas salen del estado real y el mini-panel cambia el parámetro del motor con su gesto', () =>
    withRemote(async (store) => {
      const doc = store.current.doc!;
      // Cada plugin publica `thumbnail` (siempre presente; con el procesador nulo es null) y su estado de instancia.
      for (const id of ['pl1', 'pl2']) expect(doc.plugins![id]).toHaveProperty('thumbnail');
      const cards = channelCards(doc, 'ch1', store.current.catalog);
      expect(cards.map((card) => card.id)).toEqual(['pl1', 'pl2']);
      expect(cards.every((card) => card.glyph.length >= 1 && card.family.length > 0)).toBe(true);

      // El mini-panel usa la heurística sobre los parámetros reales de pl2.
      const plugin = projectPlugin(doc, 'pl2')!;
      const params = miniPanelParams(plugin, 8);
      expect(params.length).toBeGreaterThan(0);
      const param = params.find((candidate) => candidate.id === '1001') ?? params[0];
      const target = Math.abs(param.value - 0.8) < 0.01 ? 0.2 : 0.8;

      // Lo mismo que hace la barra de parámetro: gesto, valor y, al soltar, el último valor y el fin del gesto.
      expect((await store.gesture('pl2', param.id, 'begin'))?.ok).toBe(true);
      store.setParam('pl2', param.id, target, true);
      await waitFor('delta del mini-panel', () => Math.abs((store.current.doc?.plugins?.pl2.params?.[param.id].value ?? -1) - target) < 0.01);
      expect((await store.gesture('pl2', param.id, 'end'))?.ok).toBe(true);
      await waitFor('fin del gesto', () => store.current.doc?.plugins?.pl2.params?.[param.id].gesture == null);
    }));

  it('(WS-082) plugin.thumbnail sin miniatura responde plugin.noThumbnail y la caché no lo vuelve a pedir; los medidores se suscriben sin error', () =>
    withRemote(async (store) => {
      const published = store.current.doc?.plugins?.pl2.thumbnail;
      expect(published ?? null).toBeNull(); // audio simulado: el motor nunca captura editores
      const raw = await store.request('plugin.thumbnail', { nodeId: 'pl2', maxWidth: 128 });
      expect(raw.ok).toBe(false);
      expect(raw.error?.code).toBe('plugin.noThumbnail');

      expect(await store.thumbnails.ensure('pl2', 1, 128)).toBeNull();
      expect(await store.thumbnails.ensure('pl2', 1, 128)).toBeNull();
      expect(store.thumbnails.requests).toBe(1);
      expect(store.thumbnails.isMissing('pl2', 1)).toBe(true);

      // El motor aceptó meters.subscribe (si lo hubiera rechazado habría salido un aviso de error).
      expect(store.current.toasts.filter((toast) => toast.level === 'error')).toEqual([]);
    }));

  it('(b) el catálogo empieza vacío y plugin.load a un canal inexistente se rechaza', () =>
    withRemote(async (store) => {
      await store.loadCatalog();
      expect(store.current.catalog).toEqual([]);
      const usedBefore = store.current.rack.limits.pluginInstances.used;
      const result = await store.request('plugin.load', { channelId: 'ch99', ref: { format: 'CLAP', uid: 'no.existe' } });
      expect(result.ok).toBe(false);
      expect(result.error?.code).toBe('notFound.channel');
      // WS-334 (2c, c8): el rechazo trae `args = {channel: 'ch99'}`; en inglés sale el texto del catálogo, no el `message` en español.
      expect(result.error?.args).toEqual({ channel: 'ch99' });
      try {
        expect(setLanguage('en')).toBe(true);
        expect(describeError(result.error!)).toBe("Channel ch99 doesn't exist");
      } finally {
        setLanguage('es');
      }
      expect(await store.loadPlugin('ch99', { format: 'CLAP', uid: 'no.existe' })).toBeNull();
      expect(store.current.rack.limits.pluginInstances.used).toBe(usedBefore); // no se coló nada en la sesión
    }));

  it.skipIf(!testClap)(
    '(b) escaneo con progreso, catálogo recargado solo y plugin.load desde el remoto, visto en la vista Cadena',
    () =>
      withRemote(async (store) => {
        const used = () => store.current.rack.limits.pluginInstances.used;

        // Escaneo sólo de la carpeta de prueba (las estándar de CLAP apuntan a una carpeta vacía).
        expect((await store.send('scanner.start', { formats: ['CLAP'], extraPaths: [join(dataDir, 'clap')] }))?.ok).toBe(true);
        await waitFor('escaneo terminado', () => store.current.doc?.scanner?.lastSummary != null && !store.current.scan.running, 30000);
        expect(store.current.scan.summary).toMatch(/Escaneo terminado: [1-9]/);
        // Al terminar, el store vuelve a pedir el catálogo por su cuenta.
        await waitFor('catálogo recargado', () => (store.current.catalog?.length ?? 0) > 0, 10000);
        // Aislamiento: el escaneo sólo vio el plugin de prueba (sus tres variantes), no los instalados en esta máquina.
        expect(store.current.catalog!.length).toBeGreaterThan(0);
        expect(store.current.catalog!.every((candidate) => candidate.vendor === 'BacklineDSP')).toBe(true);
        const entry = store.current.catalog!.find((candidate) => candidate.uid === TEST_CLAP_UID);
        expect(entry).toMatchObject({ format: 'CLAP', name: 'WS TestClap', vendor: 'BacklineDSP' });

        // Tras el escaneo los plugins de la sesión que el catálogo no conoce pasan a "falta" y dejan de contar para el
        // límite de Free (los dos de la sesión de ejemplo).
        await waitFor('plugins ausentes marcados', () => store.current.doc?.plugins?.pl1.missing === true);
        const usedBefore = used();
        expect(usedBefore).toBe(0);

        // plugin.load en un canal vacío, al principio de la cadena.
        const nodeId = await store.loadPlugin('ch2', entry!, 0); // referencia completa: la etiqueta sale con el nombre
        expect(nodeId).toMatch(/^pl[0-9]+$/);
        await waitFor('plugin en la cadena', () => store.current.rack.channels[1].slots.some((slot) => slot.id === nodeId));
        expect(used()).toBe(usedBefore + 1);

        const chain = projectChain(store.current.doc, 'ch2')!;
        expect(chain.nodes.map((node) => node.id)).toEqual(['in', nodeId, 'pre', 'trim', 'out']);
        expect(chain.nodes.find((node) => node.id === nodeId)).toMatchObject({ label: 'WS TestClap', kind: 'plugin', missing: false });

        // Con SHOW activo, cargar otro está bloqueado y el motor lo rechaza igual.
        expect((await store.setShowMode(true))?.ok).toBe(true);
        await waitFor('showLocked', () => store.current.rack.showLocked === true);
        try {
          expect(store.isLocked('plugin.load')).toBe(true);
          const blocked = await store.request('plugin.load', { channelId: 'ch2', ref: { format: 'CLAP', uid: TEST_CLAP_UID } });
          expect(blocked.error?.code).toBe('show.locked');
        } finally {
          await store.setShowMode(false);
          await waitFor('SHOW apagado', () => store.current.rack.showLocked === false);
        }

        // Limpieza: el estado vuelve a como estaba para las pruebas siguientes.
        expect((await store.send('plugin.remove', { nodeId }))?.ok).toBe(true);
        await waitFor('plugin quitado', () => used() === usedBefore);
      }),
    60000
  );

  // WS-187: la Free no limita los plugins. (La lógica del aviso `limit.pluginInstances` sigue en `store.ts` para otras ediciones.)
  it.skipIf(!testClap)(
    '(b) en Free no hay límite de plugins: el máximo no limita, cargar varias instancias funciona y no sale ningún aviso de límite',
    () =>
      withRemote(async (store) => {
        await store.loadCatalog(); // lo dejó la prueba de escaneo anterior
        const entry = store.current.catalog!.find((candidate) => candidate.uid === TEST_CLAP_UID)!;
        expect(entry).toBeDefined();
        expect(store.current.rack.limits.pluginInstances.max).toBeNull();
        const usedBefore = store.current.rack.limits.pluginInstances.used;
        const loaded: string[] = [];
        try {
          for (let i = 1; i <= 6; i++) {
            const id = await store.loadPlugin('ch3', entry);
            expect(id).toMatch(/^pl[0-9]+$/);
            loaded.push(id!);
            await waitFor('uso actualizado', () => store.current.rack.limits.pluginInstances.used >= usedBefore + i);
            expect(store.current.rack.limits.pluginInstances.max).toBeNull();
          }
          expect(store.current.rack.limits.pluginInstances.used).toBe(usedBefore + 6);
          // Por contenido (la lista viva tiene tope de 4 y el registro también): ningún aviso, vivo o ya registrado, habla del límite.
          const everyToast = [...store.current.toasts, ...store.current.toastLog];
          expect(everyToast.some((toast) => toast.text.includes('límite de plugins'))).toBe(false);
        } finally {
          for (const nodeId of loaded) await store.send('plugin.remove', { nodeId });
        }
        await waitFor('plugins quitados', () => store.current.rack.limits.pluginInstances.used === usedBefore);
      }),
    60000
  );
});

// WS-334 (3b): un motor REAL con audio simulado (sin hardware ni ventanas) falla al abrir un dispositivo y publica `lastError` con
// `lastErrorCode`/`lastErrorArgs`; el remoto lo compone en el idioma de la interfaz. Motor propio (puerto libre, carpeta de datos
// temporal, carpetas de plugins vacías: nada de escaneos de los plugins de la máquina) que se cierra al terminar.
describe.skipIf(!enabled)('WS-334 3b: textos libres del estado en el remoto (motor real con audio simulado)', () => {
  let sim: ChildProcess | null = null;
  let simDir = '';
  let simPort = 0;
  let simToken = '';
  let simOutput = '';

  beforeAll(async () => {
    simDir = makeScratchDir('backlinedsp-ws334-3b-');
    const session = join(simDir, 'sesion.wstage');
    copyFileSync(fixture, session);
    simPort = await freePort();
    mkdirSync(join(simDir, 'cpf'));
    mkdirSync(join(simDir, 'clap'));
    sim = spawn(exe, ['--headless', '--audio=simulated-loopback', `--port=${simPort}`, `--remote-ui=${dist}`, `--session=${session}`], {
      env: envWith({ BACKLINEDSP_DATA_DIR: simDir, ...emptyPluginFolders(join(simDir, 'cpf')) }),
      stdio: ['ignore', 'pipe', 'pipe'],
      windowsHide: true
    });
    sim.stdout?.on('data', (d: Buffer) => (simOutput += d.toString()));
    sim.stderr?.on('data', (d: Buffer) => (simOutput += d.toString()));
    await waitFor('engine.json', () => existsSync(join(simDir, 'engine.json')), 20000);
    simToken = JSON.parse(readFileSync(join(simDir, 'engine.json'), 'utf8')).token;
    await waitFor('el motor escuchando', () => simOutput.includes('BacklineDSP engine listo'), 20000);
  }, 40000);

  afterAll(async () => {
    if (sim && sim.exitCode === null) {
      const store = new RemoteStore({ url: `ws://127.0.0.1:${simPort}/ws`, clientName: 'cierre 3b', createSocket: wsFactory() });
      try {
        store.connect(simToken);
        await waitFor('conexión de cierre', () => store.current.status === 'connected', 5000);
        await store.send('engine.shutdown', { save: false });
      } catch {
        /* si no conecta se mata el proceso */
      }
      store.disconnect();
      await waitFor('salida del motor', () => sim!.exitCode !== null, 10000).catch(() => sim!.kill());
    }
    removeScratchDir(simDir);
  }, 30000);

  it('audio.setDevice a 22050 Hz deja lastErrorCode/lastErrorArgs y el remoto compone el motivo en inglés (y en español, igual que el motor)', async () => {
    const store = new RemoteStore({ url: `ws://127.0.0.1:${simPort}/ws`, clientName: 'Remoto 3b', createSocket: wsFactory() });
    try {
      store.connect(simToken);
      await waitFor('connected', () => store.current.status === 'connected');
      const result = await store.request('audio.setDevice', {
        backend: 'Simulated',
        inputDevice: 'BacklineDSP Simulated I/O',
        outputDevice: 'BacklineDSP Simulated I/O',
        sampleRate: 22050,
        bufferSize: 64
      });
      expect(result.ok).toBe(false);
      await waitFor('lastErrorCode en el estado', () => store.current.doc?.engine?.audio?.lastErrorCode === 'audio.lastError');
      const audio = store.current.doc!.engine!.audio as Record<string, unknown>;
      expect(audio.lastError).toBe('el dispositivo no admite 22050 Hz');
      expect(audio.lastErrorArgs).toEqual({ cause: { code: 'device.rateUnsupported', args: { rate: 22050 } } });
      expect(projectDevice(store.current.doc)!.lastError).toBe('el dispositivo no admite 22050 Hz'); // español idéntico al del motor
      setLanguage('en');
      expect(projectDevice(store.current.doc)!.lastError).toBe("the device doesn't support 22050 Hz");
    } finally {
      setLanguage('es');
      store.disconnect();
      await sleep(150);
    }
  }, 30000);
});

