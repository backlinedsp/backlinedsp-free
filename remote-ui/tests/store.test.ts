import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { RemoteStore, describeError } from '../src/lib/store';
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

/** Responde ok al último comando enviado. */
function answerLast(socket: FakeSocket, ok = true, error?: { code: string; message: string }): void {
  const last = socket.sent.at(-1)!;
  socket.receive('result', { ok, revision: 6, ...(error ? { error } : {}) }, last.id);
}

beforeEach(() => {
  vi.useFakeTimers();
  FakeSocket.reset();
});

afterEach(() => {
  vi.useRealTimers();
});

describe('estado de la app', () => {
  it('state.full llena el Rack y welcome los datos del motor', () => {
    const { store } = connectedStore();
    expect(store.current.status).toBe('connected');
    expect(store.current.welcome?.clientId).toBe(7);
    expect(store.current.rack.channels).toHaveLength(3);
    expect(store.current.revision).toBe(5);
  });

  it('un delta de parámetro actualiza sólo lo que cambia', () => {
    const { store, socket } = connectedStore();
    const before = store.current.doc!;
    socket.receive('delta', {
      revision: 6,
      cause: { clientId: 7, id: 3 },
      ops: [
        { op: 'replace', path: '/plugins/pl1/params/10/value', value: 0.8 },
        { op: 'replace', path: '/plugins/pl1/params/10/text', value: '+6.0 dB' }
      ]
    });
    const doc = store.current.doc!;
    expect(doc.plugins!.pl1.params!['10'].value).toBe(0.8);
    expect(doc.plugins!.pl1.params!['10'].text).toBe('+6.0 dB');
    expect(doc.channels).toBe(before.channels);
    expect(before.plugins!.pl1.params!['10'].value).toBe(0.5);
    expect(store.current.revision).toBe(6);
  });

  it('el snapshot activo y el modo SHOW salen de los deltas', () => {
    const { store, socket } = connectedStore();
    socket.receive('delta', {
      revision: 6,
      ops: [
        { op: 'replace', path: '/activeSnapshot', value: 'sn2' },
        { op: 'replace', path: '/engine/showLocked', value: true }
      ]
    });
    expect(store.current.rack.activeSnapshotId).toBe('sn2');
    expect(store.current.rack.snapshots[1].active).toBe(true);
    expect(store.current.rack.showLocked).toBe(true);
    expect(store.isLocked('snapshot.delete')).toBe(true);
    expect(store.isLocked('param.set')).toBe(false);
  });

  it('un delta que no encaja con el documento pide state.full', () => {
    const { store, socket } = connectedStore();
    socket.receive('delta', { revision: 6, ops: [{ op: 'replace', path: '/plugins/pl77/bypass', value: true }] });
    expect(socket.sentOfType('state.get')).toHaveLength(1);
    expect(store.current.doc!.plugins!.pl77).toBeUndefined();
  });

  it('avisa a los suscriptores en cada cambio y deja de hacerlo al darse de baja', () => {
    const { store, socket } = connectedStore();
    const seen: number[] = [];
    const unsubscribe = store.subscribe((model) => seen.push(model.revision));
    socket.receive('delta', { revision: 6, ops: [] });
    unsubscribe();
    socket.receive('delta', { revision: 7, ops: [] });
    expect(seen).toEqual([5, 6]);
  });
});

describe('comandos', () => {
  it('param.set se agrupa cada 30 ms y siempre sale el último valor', () => {
    const { store, socket } = connectedStore();
    store.setParam('pl1', '10', 0.1);
    store.setParam('pl1', '10', 0.2);
    store.setParam('pl1', '10', 0.3);
    expect(socket.sentOfType('param.set')).toHaveLength(0);
    vi.advanceTimersByTime(30);
    const sent = socket.sentOfType('param.set');
    expect(sent).toHaveLength(1);
    expect(sent[0].data).toEqual({ nodeId: 'pl1', paramId: '10', value: 0.3 });
  });

  it('al soltar (flush) el valor final sale sin esperar', () => {
    const { store, socket } = connectedStore();
    store.setParam('pl1', '10', 0.4);
    store.setParam('pl1', '10', 0.9, true);
    expect(socket.sentOfType('param.set').map((m) => m.data.value)).toEqual([0.9]);
    vi.advanceTimersByTime(100);
    expect(socket.sentOfType('param.set')).toHaveLength(1); // el temporizador pendiente se canceló
  });

  it('gesture, bypass, mute y trim usan los comandos del protocolo', () => {
    const { store, socket } = connectedStore();
    store.gesture('pl1', '10', 'begin');
    store.setPluginBypass('pl2', false);
    store.setChannelMute('ch1', true);
    store.setChannelTrim('ch1', -6, true);
    expect(socket.sent.slice(-4).map((m) => [m.type, m.data])).toEqual([
      ['param.gesture', { nodeId: 'pl1', paramId: '10', phase: 'begin' }],
      ['plugin.bypass', { nodeId: 'pl2', bypass: false }],
      ['channel.set', { channelId: 'ch1', mute: true }],
      ['channel.set', { channelId: 'ch1', gainDb: -6 }]
    ]);
  });

  it('recall, anterior y siguiente mandan snapshot.recall', () => {
    const { store, socket } = connectedStore();
    store.recallSnapshot('sn3');
    store.stepSnapshot(1);
    store.stepSnapshot(-1);
    expect(socket.sentOfType('snapshot.recall').map((m) => m.data.snapshotId)).toEqual(['sn3', 'sn2', 'sn3']);
  });

  it('un rechazo del motor sale como aviso en español', async () => {
    const { store, socket } = connectedStore();
    const pending = store.deleteSnapshot('sn1');
    answerLast(socket, false, { code: 'show.locked', message: 'bloqueado' });
    expect(await pending).toBeNull();
    expect(store.current.toasts.at(-1)?.text).toContain('modo SHOW');
    expect(store.current.toasts.at(-1)?.level).toBe('error');
  });

  it('un comando que sale bien devuelve su result', async () => {
    const { store, socket } = connectedStore();
    const pending = store.saveSnapshot('Canción 4');
    expect(socket.sent.at(-1)).toMatchObject({ type: 'snapshot.save', data: { name: 'Canción 4' } });
    answerLast(socket);
    expect((await pending)?.ok).toBe(true);
  });

  it('los avisos del motor llegan como toast y se pueden cerrar', () => {
    const { store, socket } = connectedStore();
    socket.receive('notice', { level: 'warning', code: 'session.pluginMissing', message: 'Falta TDR Nova' });
    expect(store.current.toasts).toHaveLength(1);
    store.dismissToast(store.current.toasts[0].id);
    expect(store.current.toasts).toHaveLength(0);
  });

  it('desconectar vacía el estado', () => {
    const { store, socket } = connectedStore();
    store.disconnect();
    expect(store.current.status).toBe('idle');
    expect(store.current.doc).toBeNull();
    expect(socket.sentOfType('bye')).toHaveLength(1);
  });
});

describe('textos de error', () => {
  it('traduce los códigos que ve la persona', () => {
    expect(describeError({ code: 'limit.remoteClients', message: '' })).toContain('1 remoto en Free');
    expect(describeError({ code: 'auth.invalidToken', message: '' })).toContain('Token no válido');
    expect(describeError({ code: 'auth.keyChanged', message: '' })).toContain('El motor se reinició con otra llave');
    expect(describeError({ code: 'otra.cosa', message: 'texto del motor' })).toBe('texto del motor');
  });
});

describe('relanzamiento del motor (WS-110)', () => {
  it('lleva la cuenta del tiempo reconectando y la borra al volver', () => {
    let now = 10_000;
    const store = new RemoteStore({ url: 'ws://x/ws', clientName: 'n', createSocket, now: () => now });
    store.connect('tok');
    const first = FakeSocket.last;
    first.open();
    first.receive('welcome', { protocolVersion: '1.0', clientId: 7, instanceId: 'a' });
    first.receive('state.full', { revision: 5, state: sampleDoc() });
    expect(store.current.reconnectingSince).toBeNull();
    first.drop();
    expect(store.current.status).toBe('reconnecting');
    expect(store.current.reconnectingSince).toBe(10_000);
    now += 5000;
    vi.advanceTimersByTime(100);
    FakeSocket.last.drop();
    expect(store.current.reconnectingSince).toBe(10_000); // sigue contando desde el corte
    vi.advanceTimersByTime(1000);
    const again = FakeSocket.last;
    again.open();
    again.receive('welcome', { protocolVersion: '1.0', clientId: 8, instanceId: 'b' });
    again.receive('state.full', { revision: 1, state: sampleDoc() });
    expect(store.current.status).toBe('connected');
    expect(store.current.reconnectingSince).toBeNull();
  });

  it('un instanceId nuevo vacia la cache de miniaturas y el estado queda el del motor nuevo', async () => {
    const store = new RemoteStore({ url: 'ws://x/ws', clientName: 'n', createSocket });
    store.connect('tok');
    const first = FakeSocket.last;
    first.open();
    first.receive('welcome', { protocolVersion: '1.0', clientId: 7, instanceId: 'a' });
    first.receive('state.full', { revision: 5, state: sampleDoc() });
    const pending = store.thumbnails.ensure('pl1', 3, 100);
    first.receive('result', { ok: true, data: { mime: 'image/png', data: 'AAAA' } }, first.sent.at(-1)!.id);
    expect(await pending).toContain('data:image/png');
    expect(store.thumbnails.size).toBe(1);
    first.drop();
    vi.advanceTimersByTime(100);
    const second = FakeSocket.last;
    second.open();
    second.receive('welcome', { protocolVersion: '1.0', clientId: 8, instanceId: 'b' });
    expect(store.thumbnails.size).toBe(0);
    second.receive('state.full', { revision: 1, state: sampleDoc() });
    expect(store.current.revision).toBe(1);
    expect(store.current.welcome?.instanceId).toBe('b');
  });

  it('con la misma instancia la cache de miniaturas se conserva', async () => {
    const store = new RemoteStore({ url: 'ws://x/ws', clientName: 'n', createSocket });
    store.connect('tok');
    const first = FakeSocket.last;
    first.open();
    first.receive('welcome', { protocolVersion: '1.0', clientId: 7, instanceId: 'a' });
    first.receive('state.full', { revision: 5, state: sampleDoc() });
    const pending = store.thumbnails.ensure('pl1', 3, 100);
    first.receive('result', { ok: true, data: { mime: 'image/png', data: 'AAAA' } }, first.sent.at(-1)!.id);
    await pending;
    first.drop();
    vi.advanceTimersByTime(100);
    FakeSocket.last.open();
    FakeSocket.last.receive('welcome', { protocolVersion: '1.0', clientId: 8, instanceId: 'a' });
    expect(store.thumbnails.size).toBe(1);
  });
});
