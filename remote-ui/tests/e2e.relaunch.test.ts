// WS-110: el remoto sobrevive a un relanzamiento del motor real. Lanza `backlinedsp-free --headless` con carpeta de datos
// temporal, conecta el RemoteStore de la app, mata el motor (como una caída) y lo relanza pasando la llave por
// BACKLINEDSP_ENGINE_TOKEN, como hace la app de escritorio. El remoto debe volver solo con el mismo token. Un segundo
// relanzamiento sin llave debe acabar en «llave cambiada». Sin navegador ni ventanas; se activa con BACKLINEDSP_ENGINE_EXE.

import { spawn, type ChildProcess } from 'node:child_process';
import { copyFileSync, existsSync, readFileSync, rmSync } from 'node:fs';
import { createServer } from 'node:net';
import { join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { makeScratchDir, redirectSystemTmp, removeScratchDir } from '../scripts/scratch.mjs';
import { afterAll, describe, expect, it } from 'vitest';
// @ts-expect-error `ws` no lleva tipos en este proyecto (no se añade @types/ws)
import WebSocket from 'ws';
import type { SocketLike } from '../src/lib/protocol';
import { RemoteStore } from '../src/lib/store';

redirectSystemTmp(); // WS-250 (b): ni el motor ni Node escriben en la carpeta temporal del sistema
const exe = process.env.BACKLINEDSP_ENGINE_EXE ?? '';
const root = resolve(fileURLToPath(new URL('..', import.meta.url)));
const fixture = resolve(root, '..', 'core', 'tests', 'fixtures', 'legacy', 'session-v1-example.wstage');
const enabled = exe !== '' && existsSync(exe);

const sleep = (ms: number) => new Promise<void>((r) => setTimeout(r, ms));

function envWith(overrides: Record<string, string>): NodeJS.ProcessEnv {
  const env: NodeJS.ProcessEnv = { ...process.env };
  for (const [key, value] of Object.entries(overrides)) {
    for (const existing of Object.keys(env)) if (existing.toLowerCase() === key.toLowerCase()) delete env[existing];
    env[key] = value;
  }
  return env;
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

async function waitFor<T>(what: string, probe: () => T | undefined | false, timeoutMs = 20000): Promise<T> {
  const deadline = Date.now() + timeoutMs;
  for (;;) {
    const value = probe();
    if (value) return value;
    if (Date.now() > deadline) throw new Error(`Tiempo agotado esperando: ${what}`);
    await sleep(25);
  }
}

describe.skipIf(!enabled)('remoto web ante un relanzamiento del motor real (WS-110)', () => {
  let dataDir = '';
  let port = 0;
  let child: ChildProcess | null = null;
  let store: RemoteStore | null = null;

  const readDiscovery = () => JSON.parse(readFileSync(join(dataDir, 'engine.json'), 'utf8')) as { token: string; instanceId: string };

  async function launch(token?: string): Promise<{ token: string; instanceId: string }> {
    let output = '';
    const overrides: Record<string, string> = { BACKLINEDSP_DATA_DIR: dataDir };
    if (token) overrides.BACKLINEDSP_ENGINE_TOKEN = token;
    child = spawn(exe, ['--headless', '--audio=off', `--port=${port}`, `--session=${join(dataDir, 'sesion.wstage')}`], {
      env: envWith(overrides),
      stdio: ['ignore', 'pipe', 'pipe'],
      windowsHide: true
    });
    child.stdout?.on('data', (d: Buffer) => (output += d.toString()));
    child.stderr?.on('data', (d: Buffer) => (output += d.toString()));
    await waitFor('motor listo', () => output.includes('BacklineDSP engine listo'));
    return readDiscovery();
  }

  async function crash(): Promise<void> {
    const proc = child!;
    proc.kill();
    await waitFor('salida del motor', () => proc.exitCode !== null || proc.signalCode !== null, 10000);
    rmSync(join(dataDir, 'engine.json'), { force: true }); // una caída no limpia engine.json
    rmSync(join(dataDir, 'engine.lock'), { force: true });
  }

  afterAll(async () => {
    store?.disconnect();
    if (child && child.exitCode === null) {
      child.kill();
      await waitFor('salida del motor', () => child!.exitCode !== null, 10000).catch(() => undefined);
    }
    removeScratchDir(dataDir);
  }, 30000);

  it('un motor relanzado con la misma llave deja volver solo al remoto; sin llave dice que cambió', async () => {
    dataDir = makeScratchDir('backlinedsp-ws110-e2e-');
    copyFileSync(fixture, join(dataDir, 'sesion.wstage'));
    port = await freePort();

    const first = await launch();
    store = new RemoteStore({
      url: `ws://127.0.0.1:${port}/ws`,
      clientName: 'Remoto WS-110',
      createSocket: (url: string) => new WebSocket(url) as unknown as SocketLike
    });
    store.connect(first.token);
    await waitFor('connected', () => store!.current.status === 'connected');
    const firstInstance = store.current.welcome?.instanceId;
    expect(firstInstance).toBe(first.instanceId);

    // Caída y relanzamiento con la llave anterior (lo que hace AppRoot::relaunchEngine).
    await crash();
    await waitFor('reconnecting', () => store!.current.status === 'reconnecting', 5000);
    const second = await launch(first.token);
    expect(second.token).toBe(first.token);
    expect(second.instanceId).not.toBe(first.instanceId);
    await waitFor('de nuevo connected', () => store!.current.status === 'connected');
    expect(store.current.welcome?.instanceId).toBe(second.instanceId);
    expect(store.current.reconnectingSince).toBeNull();

    // Relanzamiento sin llave (otro arranque de la app): el remoto lo dice y no reintenta.
    await crash();
    const third = await launch();
    expect(third.token).not.toBe(first.token);
    await waitFor('llave cambiada', () => store!.current.status === 'rejected');
    expect(store.current.statusDetail?.code).toBe('auth.keyChanged');
  }, 90000);
});
