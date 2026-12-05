import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { Connection, PING_INTERVAL_MS, REQUEST_TIMEOUT_MS, type ConnStatus } from '../src/lib/protocol';
import { FakeSocket, createSocket, sampleDoc } from './helpers';

interface Harness {
  connection: Connection;
  statuses: ConnStatus[];
  fulls: { revision: number; state: unknown }[];
  deltas: { revision: number; ops: unknown[] }[];
  latencies: number[];
}

function harness(): Harness {
  const h: Harness = { connection: undefined as never, statuses: [], fulls: [], deltas: [], latencies: [] };
  h.connection = new Connection(
    { url: 'ws://127.0.0.1:9470/ws', token: 'tok-1', clientName: 'Remoto de prueba', createSocket },
    {
      onStatus: (status) => h.statuses.push(status),
      onWelcome: () => undefined,
      onFull: (revision, state) => h.fulls.push({ revision, state }),
      onDelta: (revision, ops) => h.deltas.push({ revision, ops }),
      onNotice: () => undefined,
      onLatency: (ms) => h.latencies.push(ms)
    }
  );
  return h;
}

/** Abre el socket y completa el handshake hasta `connected`. */
function connect(h: Harness, revision = 10): FakeSocket {
  h.connection.start();
  const socket = FakeSocket.last;
  socket.open();
  socket.receive('welcome', { protocolVersion: '1.0', clientId: 7 });
  socket.receive('state.full', { revision, state: sampleDoc() });
  return socket;
}

beforeEach(() => {
  vi.useFakeTimers();
  FakeSocket.reset();
});

afterEach(() => {
  vi.useRealTimers();
});

describe('conexión con el motor', () => {
  it('envía hello con el token, el tipo remote y el nombre del cliente', () => {
    const h = harness();
    h.connection.start();
    FakeSocket.last.open();
    const hello = FakeSocket.last.sentOfType('hello')[0];
    expect(hello.data).toEqual({ protocolVersion: '1.0', clientKind: 'remote', clientName: 'Remoto de prueba', token: 'tok-1' });
    expect(h.statuses).toEqual(['connecting']);
  });

  it('queda conectado al recibir state.full y entrega el estado', () => {
    const h = harness();
    connect(h, 42);
    expect(h.statuses).toEqual(['connecting', 'connected']);
    expect(h.fulls).toHaveLength(1);
    expect(h.fulls[0].revision).toBe(42);
    expect(h.connection.currentRevision).toBe(42);
  });

  it('aplica los deltas en orden y descarta los viejos', () => {
    const h = harness();
    const socket = connect(h, 10);
    socket.receive('delta', { revision: 11, ops: [{ op: 'replace', path: '/a', value: 1 }] });
    socket.receive('delta', { revision: 11, ops: [] }); // repetido
    socket.receive('delta', { revision: 12, ops: [{ op: 'replace', path: '/a', value: 2 }] });
    expect(h.deltas.map((d) => d.revision)).toEqual([11, 12]);
  });

  it('pide state.get si falta una revisión', () => {
    const h = harness();
    const socket = connect(h, 10);
    socket.receive('delta', { revision: 13, ops: [] });
    expect(h.deltas).toHaveLength(0);
    expect(socket.sentOfType('state.get')).toHaveLength(1);
    socket.receive('delta', { revision: 14, ops: [] }); // sigue sin encajar: no repite la petición
    expect(socket.sentOfType('state.get')).toHaveLength(1);
    socket.receive('state.full', { revision: 14, state: sampleDoc() });
    socket.receive('delta', { revision: 15, ops: [] });
    expect(h.deltas.map((d) => d.revision)).toEqual([15]);
  });

  it('resuelve cada comando con el result de su id', async () => {
    const h = harness();
    const socket = connect(h);
    const first = h.connection.request('param.set', { nodeId: 'pl1', paramId: '10', value: 0.3 });
    const second = h.connection.request('snapshot.recall', { snapshotId: 'sn2' });
    const [a, b] = socket.sent.slice(-2);
    expect([a.type, b.type]).toEqual(['param.set', 'snapshot.recall']);
    expect(b.id).toBe((a.id as number) + 1);
    socket.receive('result', { ok: false, revision: 11, error: { code: 'show.locked', message: 'x' } }, b.id);
    socket.receive('result', { ok: true, revision: 11 }, a.id);
    expect((await first).ok).toBe(true);
    expect((await second).error?.code).toBe('show.locked');
  });

  it('un comando sin respuesta falla a los 5 s', async () => {
    // Reloj congelado: el vigilante del latido no interviene y se prueba sólo el tiempo máximo del comando.
    const connection = new Connection(
      { url: 'ws://x/ws', token: 't', clientName: 'n', createSocket, now: () => 0 },
      { onStatus: () => undefined, onWelcome: () => undefined, onFull: () => undefined, onDelta: () => undefined, onNotice: () => undefined, onLatency: () => undefined }
    );
    connection.start();
    FakeSocket.last.open();
    FakeSocket.last.receive('state.full', { revision: 1, state: {} });
    const failed = expect(connection.request('param.set', {})).rejects.toThrow('no respondió');
    await vi.advanceTimersByTimeAsync(REQUEST_TIMEOUT_MS + 10);
    await failed;
    connection.stop();
  });

  it('sin conexión los comandos se rechazan en el acto', async () => {
    const h = harness();
    await expect(h.connection.request('param.set', {})).rejects.toThrow('Sin conexión');
  });

  it('manda ping cada 333 ms y mide la latencia con el pong', () => {
    let now = 1000;
    const h = harness();
    // Conexión con reloj controlado.
    const connection = new Connection(
      { url: 'ws://x/ws', token: 't', clientName: 'n', createSocket, now: () => now },
      { onStatus: () => undefined, onWelcome: () => undefined, onFull: () => undefined, onDelta: () => undefined, onNotice: () => undefined, onLatency: (ms) => h.latencies.push(ms) }
    );
    connection.start();
    const socket = FakeSocket.last;
    socket.open();
    socket.receive('state.full', { revision: 1, state: {} });
    now += PING_INTERVAL_MS;
    vi.advanceTimersByTime(PING_INTERVAL_MS);
    const ping = socket.sentOfType('ping')[0];
    expect(ping.data.seq).toBe(1);
    now += 12;
    socket.receive('pong', { seq: 1, revision: 1, audioBlocks: 0 });
    expect(h.latencies).toEqual([12]);
    connection.stop();
  });

  it('si el pong revela un delta perdido, pide el estado completo', () => {
    const h = harness();
    const socket = connect(h, 10);
    vi.advanceTimersByTime(PING_INTERVAL_MS);
    socket.receive('pong', { seq: 1, revision: 12, audioBlocks: 0 });
    expect(socket.sentOfType('state.get')).toHaveLength(1);
  });
});

describe('caídas y rechazos', () => {
  it('reconecta con 100 ms y luego 1, 2, 4 s y vuelve a conectado', () => {
    const h = harness();
    const first = connect(h);
    first.drop();
    expect(h.statuses.at(-1)).toBe('reconnecting');
    vi.advanceTimersByTime(99);
    expect(FakeSocket.instances).toHaveLength(1);
    vi.advanceTimersByTime(1);
    expect(FakeSocket.instances).toHaveLength(2);
    // El segundo intento tampoco abre: se espera más cada vez.
    FakeSocket.last.drop();
    vi.advanceTimersByTime(999);
    expect(FakeSocket.instances).toHaveLength(2);
    vi.advanceTimersByTime(1);
    expect(FakeSocket.instances).toHaveLength(3);
    // Y el tercero, el doble (WS-110).
    FakeSocket.last.drop();
    vi.advanceTimersByTime(1999);
    expect(FakeSocket.instances).toHaveLength(3);
    vi.advanceTimersByTime(1);
    expect(FakeSocket.instances).toHaveLength(4);
    const third = FakeSocket.last;
    third.open();
    third.receive('state.full', { revision: 50, state: sampleDoc() });
    expect(h.statuses.at(-1)).toBe('connected');
    expect(h.fulls.at(-1)?.revision).toBe(50);
  });

  it('el backoff no pasa de 30 s', () => {
    const h = harness();
    h.connection.start();
    for (let i = 0; i < 12; i++) {
      FakeSocket.last.drop();
      vi.advanceTimersByTime(30_000);
    }
    const before = FakeSocket.instances.length;
    FakeSocket.last.drop();
    vi.advanceTimersByTime(29_999);
    expect(FakeSocket.instances).toHaveLength(before);
    vi.advanceTimersByTime(1);
    expect(FakeSocket.instances).toHaveLength(before + 1);
  });

  it('WS-110: reintenta con el mismo token tras un corte y, si el motor lo acepta, vuelve a conectado', () => {
    const h = harness();
    const first = connect(h);
    first.drop();
    vi.advanceTimersByTime(100);
    FakeSocket.last.drop(); // el motor aún no está
    vi.advanceTimersByTime(1000);
    const again = FakeSocket.last;
    again.open();
    expect(again.sentOfType('hello')[0].data.token).toBe('tok-1');
    again.receive('welcome', { protocolVersion: '1.0', clientId: 8 });
    again.receive('state.full', { revision: 1, state: sampleDoc() });
    expect(h.statuses.at(-1)).toBe('connected');
  });

  it('WS-110: auth.invalidToken tras haber estado conectado se anuncia como llave cambiada y no reintenta', () => {
    const errors: string[] = [];
    const connection = new Connection(
      { url: 'ws://x/ws', token: 'tok-1', clientName: 'n', createSocket },
      {
        onStatus: (status, detail) => {
          if (status === 'rejected') errors.push(detail?.code ?? '');
        },
        onWelcome: () => undefined,
        onFull: () => undefined,
        onDelta: () => undefined,
        onNotice: () => undefined,
        onLatency: () => undefined
      }
    );
    connection.start();
    const first = FakeSocket.last;
    first.open();
    first.receive('state.full', { revision: 1, state: sampleDoc() });
    first.drop();
    vi.advanceTimersByTime(100);
    const second = FakeSocket.last;
    second.open();
    second.receive('error', { code: 'auth.invalidToken', message: 'Token no válido' });
    second.drop();
    vi.advanceTimersByTime(60_000);
    expect(errors).toEqual(['auth.keyChanged']);
    expect(FakeSocket.instances).toHaveLength(2);
  });

  it('un token no válido es definitivo: no reintenta', () => {
    const h = harness();
    h.connection.start();
    const socket = FakeSocket.last;
    socket.open();
    socket.receive('error', { code: 'auth.invalidToken', message: 'Token no válido' });
    socket.drop();
    vi.advanceTimersByTime(10_000);
    expect(h.statuses.at(-1)).toBe('rejected');
    expect(FakeSocket.instances).toHaveLength(1);
  });

  it('con el límite de remotos lo dice y reintenta cada 3 s', () => {
    const h = harness();
    h.connection.start();
    const socket = FakeSocket.last;
    socket.open();
    socket.receive('error', { code: 'limit.remoteClients', message: 'Free admite 1 cliente remoto' });
    socket.drop();
    expect(h.statuses.at(-1)).toBe('limit');
    vi.advanceTimersByTime(2999);
    expect(FakeSocket.instances).toHaveLength(1);
    vi.advanceTimersByTime(1);
    expect(FakeSocket.instances).toHaveLength(2);
    expect(h.statuses.at(-1)).toBe('limit'); // no parpadea a "conectando"
  });

  it('si el motor deja de contestar al latido (3 intervalos), reconecta', () => {
    let now = 0;
    const statuses: ConnStatus[] = [];
    const connection = new Connection(
      { url: 'ws://x/ws', token: 't', clientName: 'n', createSocket, now: () => now },
      { onStatus: (s) => statuses.push(s), onWelcome: () => undefined, onFull: () => undefined, onDelta: () => undefined, onNotice: () => undefined, onLatency: () => undefined }
    );
    connection.start();
    const socket = FakeSocket.last;
    socket.open();
    socket.receive('state.full', { revision: 1, state: {} });
    for (let i = 0; i < 4; i++) {
      now += PING_INTERVAL_MS;
      vi.advanceTimersByTime(PING_INTERVAL_MS);
    }
    expect(statuses.at(-1)).toBe('reconnecting');
    expect(socket.closed).toBe(true);
    vi.advanceTimersByTime(100);
    expect(FakeSocket.instances).toHaveLength(2);
  });

  it('stop() avisa con bye y rechaza lo pendiente', async () => {
    const h = harness();
    const socket = connect(h);
    const pending = h.connection.request('param.set', {});
    const failed = expect(pending).rejects.toThrow('Desconectado');
    h.connection.stop();
    await failed;
    expect(socket.sentOfType('bye')).toHaveLength(1);
    expect(h.statuses.at(-1)).toBe('idle');
    vi.advanceTimersByTime(5000);
    expect(FakeSocket.instances).toHaveLength(1);
  });
});
