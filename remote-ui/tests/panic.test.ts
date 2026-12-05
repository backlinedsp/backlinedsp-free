import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { PanicTapGate, formatPanicDuration, panicElapsedMs, panicStatusText } from '../src/lib/panic';
import { projectRack } from '../src/lib/projection';
import { RemoteStore } from '../src/lib/store';
import { FakeSocket, createSocket, sampleDoc } from './helpers';

function connectedStore(): { store: RemoteStore; socket: FakeSocket } {
  const store = new RemoteStore({ url: 'ws://x/ws', clientName: 'Remoto de prueba', createSocket });
  store.connect('tok');
  const socket = FakeSocket.last;
  socket.open();
  socket.receive('welcome', { protocolVersion: '1.0', clientId: 7, product: 'BacklineDSP Free' });
  socket.receive('state.full', { revision: 5, state: sampleDoc() });
  return { store, socket };
}

beforeEach(() => {
  vi.useFakeTimers();
  FakeSocket.reset();
});

afterEach(() => {
  vi.useRealTimers();
});

describe('pánico: lógica del tiempo', () => {
  it('suma el reloj del motor del último pong y el tiempo local desde entonces', () => {
    const clock = { clockMs: 6000, atMs: 50_000 };
    expect(panicElapsedMs(false, 1000, clock, 50_000)).toBeNull();
    expect(panicElapsedMs(true, null, clock, 50_000)).toBeNull();
    expect(panicElapsedMs(true, 1000, null, 50_000)).toBeNull();
    expect(panicElapsedMs(true, 1000, { clockMs: 0, atMs: 1 }, 50_000)).toBeNull();
    expect(panicElapsedMs(true, 1000, clock, 50_000)).toBe(5000);
    expect(panicElapsedMs(true, 1000, clock, 52_500)).toBe(7500);
    expect(panicElapsedMs(true, 1000, clock, 40_000)).toBe(5000); // un reloj local hacia atrás no resta
    expect(panicElapsedMs(true, 9000, clock, 50_000)).toBe(0); // nunca negativo
  });

  it('da los textos de duración y de estado', () => {
    expect(formatPanicDuration(0)).toBe('0 s');
    expect(formatPanicDuration(12_900)).toBe('12 s');
    expect(formatPanicDuration(65_000)).toBe('1 min 05 s');
    expect(formatPanicDuration(3_720_000)).toBe('1 h 02 min');
    expect(panicStatusText(false, 5000)).toBe('');
    expect(panicStatusText(true, null)).toBe('activo');
    expect(panicStatusText(true, 12_000)).toBe('activo · 12 s');
  });
});

describe('pánico: doble toque para desactivar', () => {
  it('encender es un toque; apagar exige repetirlo dentro de la ventana', () => {
    const gate = new PanicTapGate();
    expect(gate.tap(false, 1000)).toBe('on');
    expect(gate.tap(true, 2000)).toBe('arm');
    expect(gate.armed(2500)).toBe(true);
    expect(gate.tap(true, 2000 + PanicTapGate.WINDOW_MS)).toBe('off');
    expect(gate.armed(2600)).toBe(false);
    // Un segundo toque tarde vuelve a armar en vez de apagar.
    expect(gate.tap(true, 10_000)).toBe('arm');
    expect(gate.tap(true, 10_000 + PanicTapGate.WINDOW_MS + 1)).toBe('arm');
    gate.reset();
    expect(gate.armed(10_001)).toBe(false);
  });
});

describe('pánico: estado del motor', () => {
  it('projectRack lee engine.panic y sólo da `since` con el pánico activo', () => {
    expect(projectRack(null).panic).toEqual({ on: false, sinceMs: null });
    const doc = sampleDoc();
    expect(projectRack(doc).panic).toEqual({ on: false, sinceMs: null });
    doc.engine = { ...doc.engine, panic: { on: true, since: 4200 } };
    expect(projectRack(doc).panic).toEqual({ on: true, sinceMs: 4200 });
    doc.engine = { ...doc.engine, panic: { on: false, since: null } };
    expect(projectRack(doc).panic).toEqual({ on: false, sinceMs: null });
  });

  it('un delta enciende y apaga el pánico en la vista', () => {
    const { store, socket } = connectedStore();
    // El motor siempre publica engine.panic: se parte de un estado completo que ya lo trae.
    const doc = sampleDoc();
    doc.engine = { ...doc.engine, panic: { on: false, since: null } };
    socket.receive('state.full', { revision: 5, state: doc });
    expect(store.current.rack.panic.on).toBe(false);
    socket.receive('delta', {
      revision: 6,
      ops: [{ op: 'replace', path: '/engine/panic', value: { on: true, since: 1500 } }]
    });
    expect(store.current.rack.panic).toEqual({ on: true, sinceMs: 1500 });
    socket.receive('delta', {
      revision: 7,
      ops: [{ op: 'replace', path: '/engine/panic', value: { on: false, since: null } }]
    });
    expect(store.current.rack.panic).toEqual({ on: false, sinceMs: null });
  });
});

describe('pánico: comandos y reloj del pong', () => {
  it('setPanic manda panic.set con on y el modo SHOW no lo bloquea', async () => {
    const { store, socket } = connectedStore();
    socket.receive('delta', { revision: 6, ops: [{ op: 'replace', path: '/engine/showLocked', value: true }] });
    expect(store.current.rack.showLocked).toBe(true);
    expect(store.isLocked('panic.set', { on: true })).toBe(false);
    expect(store.isLocked('panic.set', { on: false })).toBe(false);
    void store.setPanic(true);
    const sent = socket.sentOfType('panic.set');
    expect(sent).toHaveLength(1);
    expect(sent[0].data).toEqual({ on: true });
    socket.receive('result', { ok: true, revision: 7 }, sent[0].id);
    await vi.advanceTimersByTimeAsync(0);
    expect(store.current.toasts).toHaveLength(0);
  });

  it('guarda el clockMs del pong con la hora local y lo olvida al desconectar', () => {
    const { store, socket } = connectedStore();
    expect(store.current.panicClock).toBeNull();
    vi.advanceTimersByTime(333);
    const ping = socket.sentOfType('ping').at(-1)!;
    socket.receive('pong', { seq: ping.data.seq, revision: 5, audioBlocks: 0, clockMs: 123_456 });
    expect(store.current.panicClock?.clockMs).toBe(123_456);
    expect(store.current.panicClock?.atMs).toBe(store.now());
    // Un motor anterior (sin clockMs) no borra ni inventa el reloj.
    vi.advanceTimersByTime(333);
    const next = socket.sentOfType('ping').at(-1)!;
    socket.receive('pong', { seq: next.data.seq, revision: 5, audioBlocks: 0 });
    expect(store.current.panicClock?.clockMs).toBe(123_456);
    store.disconnect();
    expect(store.current.panicClock).toBeNull();
  });
});
