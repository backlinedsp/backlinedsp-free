import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { PLUGIN_LOAD_TIMEOUT_MS, REQUEST_TIMEOUT_MS } from '../src/lib/protocol';
import { RemoteStore, describeError } from '../src/lib/store';
import { FakeSocket, createSocket, sampleDoc } from './helpers';

const CATALOG = {
  plugins: [
    { format: 'VST3', uid: 'AAAA', name: 'Compresor Vintage', vendor: 'Acme', numInputs: 2, numOutputs: 2 },
    { format: 'CLAP', uid: 'com.acme.eq', name: 'EQ', vendor: 'Acme', numInputs: 1, numOutputs: 1 }
  ]
};

function connectedStore(): { store: RemoteStore; socket: FakeSocket } {
  const store = new RemoteStore({ url: 'ws://x/ws', clientName: 'Remoto de prueba', createSocket });
  store.connect('tok');
  const socket = FakeSocket.last;
  socket.open();
  socket.receive('welcome', { protocolVersion: '1.0', clientId: 7, product: 'BacklineDSP Free' });
  socket.receive('state.full', { revision: 5, state: sampleDoc() });
  return { store, socket };
}

function answerLast(socket: FakeSocket, data?: unknown, error?: { code: string; message: string }): void {
  const last = socket.sent.at(-1)!;
  socket.receive('result', { ok: !error, revision: 6, ...(data !== undefined ? { data } : {}), ...(error ? { error } : {}) }, last.id);
}

/** Avanza el reloj respondiendo a los `ping` (como hace el motor) para que el latido no dé la conexión por caída. */
async function advanceWithPongs(socket: FakeSocket, ms: number): Promise<void> {
  let answered = socket.sentOfType('ping').length;
  for (let elapsed = 0; elapsed < ms; elapsed += 100) {
    await vi.advanceTimersByTimeAsync(100);
    const pings = socket.sentOfType('ping');
    for (; answered < pings.length; answered++) socket.receive('pong', { seq: pings[answered].data.seq, revision: 5 });
  }
}

let revision = 5;
function delta(socket: FakeSocket, ops: { op: string; path: string; value?: unknown }[]): void {
  socket.receive('delta', { revision: ++revision, ops });
}

beforeEach(() => {
  vi.useFakeTimers();
  FakeSocket.reset();
  revision = 5;
});

afterEach(() => {
  vi.useRealTimers();
});

describe('biblioteca en el store', () => {
  it('el catálogo no se pide solo: llega con loadCatalog y se lee con tolerancia', async () => {
    const { store, socket } = connectedStore();
    expect(store.current.catalog).toBeNull();
    expect(socket.sentOfType('plugins.catalog')).toHaveLength(0);

    const pending = store.loadCatalog();
    expect(store.current.catalogLoading).toBe(true);
    expect(socket.sentOfType('plugins.catalog')).toHaveLength(1);
    // Una segunda petición mientras la primera sigue en curso no manda otra.
    void store.loadCatalog();
    expect(socket.sentOfType('plugins.catalog')).toHaveLength(1);

    answerLast(socket, CATALOG);
    await pending;
    expect(store.current.catalogLoading).toBe(false);
    expect(store.current.catalog?.map((e) => e.name)).toEqual(['Compresor Vintage', 'EQ']);
  });

  it('si el catálogo falla se conserva lo que había y se avisa', async () => {
    const { store, socket } = connectedStore();
    const first = store.loadCatalog();
    answerLast(socket, CATALOG);
    await first;
    const second = store.loadCatalog();
    answerLast(socket, undefined, { code: 'internal', message: 'fallo interno' });
    await second;
    expect(store.current.catalog).toHaveLength(2);
    expect(store.current.toasts.at(-1)?.text).toBe('fallo interno');
  });

  it('plugin.load manda canal, posición y referencia, y espera hasta 30 s a que suene', async () => {
    const { store, socket } = connectedStore();
    const loading = store.loadPlugin('ch2', { format: 'VST3', uid: 'AAAA' }, 1);
    expect(socket.sent.at(-1)).toMatchObject({
      type: 'plugin.load',
      data: { channelId: 'ch2', slot: 1, ref: { format: 'VST3', uid: 'AAAA' } }
    });
    // A los 6 s (más que el plazo normal) todavía sigue esperando.
    const request = socket.sent.at(-1)!;
    await advanceWithPongs(socket, REQUEST_TIMEOUT_MS + 1000);
    socket.receive('result', { ok: true, revision: 6, data: { nodeId: 'pl7' } }, request.id);
    expect(await loading).toBe('pl7');
    expect(PLUGIN_LOAD_TIMEOUT_MS).toBeGreaterThan(REQUEST_TIMEOUT_MS);
  });

  it('plugin.load sin posición no manda slot (el motor lo pone al final) y lleva la referencia completa del catálogo', async () => {
    const { store, socket } = connectedStore();
    const loading = store.loadPlugin('ch2', { format: 'CLAP', uid: 'com.acme.eq', name: 'EQ', vendor: 'Acme', version: '' });
    expect(socket.sent.at(-1)!.data).not.toHaveProperty('slot');
    // Sin nombre el motor titularía el slot con el uid; las claves vacías no se mandan.
    expect(socket.sent.at(-1)!.data.ref).toEqual({ format: 'CLAP', uid: 'com.acme.eq', name: 'EQ', vendor: 'Acme' });
    answerLast(socket, { nodeId: 'pl8' });
    await loading;
  });

  it('un rechazo del motor sale como aviso en español y devuelve null', async () => {
    const { store, socket } = connectedStore();
    const loading = store.loadPlugin('ch1', { format: 'VST3', uid: 'AAAA' });
    answerLast(socket, undefined, { code: 'limit.pluginInstances', message: 'límite' });
    expect(await loading).toBeNull();
    expect(store.current.toasts.at(-1)?.text).toContain('límite de plugins');
    expect(describeError({ code: 'plugin.layoutUnsupported', message: '' })).toContain('mono o estéreo');
    expect(describeError({ code: 'notFound.plugin', message: '' })).toContain('catálogo');
    expect(describeError({ code: 'engine.busy', message: '' })).toContain('ocupado');
  });

  it('el escaneo se sigue por los deltas de /scanner y al terminar se vuelve a pedir el catálogo', async () => {
    const { store, socket } = connectedStore();
    expect(store.current.scan.running).toBe(false);

    const started = store.startScan();
    expect(socket.sent.at(-1)).toMatchObject({ type: 'scanner.start', data: { rescanAll: false } });
    answerLast(socket);
    await started;

    delta(socket, [{ op: 'add', path: '/scanner', value: { running: true, filesDone: 2, filesTotal: 8, currentFile: 'C:/x/Uno.vst3', lastSummary: null } }]);
    expect(store.current.scan).toMatchObject({ running: true, done: 2, total: 8, current: 'Uno.vst3' });
    expect(socket.sentOfType('plugins.catalog')).toHaveLength(0);

    delta(socket, [{ op: 'replace', path: '/scanner/filesDone', value: 8 }]);
    expect(store.current.scan.fraction).toBe(1);

    delta(socket, [
      { op: 'replace', path: '/scanner/running', value: false },
      { op: 'replace', path: '/scanner/lastSummary', value: { found: 3, failures: [], cancelled: false } }
    ]);
    expect(store.current.scan).toMatchObject({ running: false, summary: 'Escaneo terminado: 3 plugins' });
    // El catálogo no va en el estado por tamaño: al acabar el escaneo se pide otra vez.
    expect(socket.sentOfType('plugins.catalog')).toHaveLength(1);
    answerLast(socket, CATALOG);
    await vi.advanceTimersByTimeAsync(0);
    expect(store.current.catalog).toHaveLength(2);
  });

  it('cancelar el escaneo manda scanner.cancel y desconectar olvida catálogo y escaneo', async () => {
    const { store, socket } = connectedStore();
    const cancelling = store.cancelScan();
    expect(socket.sent.at(-1)).toMatchObject({ type: 'scanner.cancel' });
    answerLast(socket);
    await cancelling;

    const loading = store.loadCatalog();
    answerLast(socket, CATALOG);
    await loading;
    expect(store.current.catalog).not.toBeNull();
    store.disconnect();
    expect(store.current.catalog).toBeNull();
    expect(store.current.scan.running).toBe(false);
  });

  it('plugin.load está bloqueado por SHOW y el escaneo no', () => {
    const { store, socket } = connectedStore();
    delta(socket, [{ op: 'replace', path: '/engine/showLocked', value: true }]);
    expect(store.isLocked('plugin.load', { channelId: 'ch1' })).toBe(true);
    expect(store.isLocked('scanner.start')).toBe(false);
    expect(store.isLocked('plugins.catalog')).toBe(false);
  });
});
