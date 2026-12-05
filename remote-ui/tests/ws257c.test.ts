// WS-257 (c): el remoto dice por qué se quitaron los solos (`reason` de `solo.cleared`) y no se inmuta con los campos nuevos
// `nodeId`/`channelId` de los avisos (CA-c1, CA-c2).

import { describe, expect, it } from 'vitest';
import {
  SOLO_CLEARED_DEVICE_TEXT,
  SOLO_CLEARED_GENERIC_TEXT,
  SOLO_CLEARED_OUTPUTS_TEXT,
  SOLO_CLEARED_TEXT,
  noticeText
} from '../src/lib/listen';
import { RemoteStore } from '../src/lib/store';
import { FakeSocket, createSocket, sampleDoc } from './helpers';

function connected(): { store: RemoteStore; socket: FakeSocket } {
  const store = new RemoteStore({ url: 'ws://x/ws', clientName: 'Remoto de prueba', createSocket });
  store.connect('tok');
  const socket = FakeSocket.last;
  socket.open();
  socket.receive('welcome', { protocolVersion: '1.0', clientId: 7, product: 'BacklineDSP Free' });
  socket.receive('state.full', { revision: 5, state: sampleDoc() });
  return { store, socket };
}

const base = { level: 'warning' as const, code: 'solo.cleared', message: 'texto del motor' };

describe('ws257c: causa de solo.cleared', () => {
  it('los textos literales', () => {
    expect(SOLO_CLEARED_OUTPUTS_TEXT).toBe('Se han quitado los solos: la salida de escucha cambió o se quitó.');
    expect(SOLO_CLEARED_DEVICE_TEXT).toBe('Se han quitado los solos: el dispositivo de audio cambió o dejó de estar disponible.');
    expect(SOLO_CLEARED_GENERIC_TEXT).toBe(
      'Se han quitado los solos: ha cambiado por dónde suenan (la salida de escucha o el dispositivo).'
    );
    expect(SOLO_CLEARED_TEXT).toBe('Se han quitado los solos: la salida de escucha ya no está disponible.');
  });

  it('cada causa da su texto; sin causa o desconocida, el genérico', () => {
    expect(noticeText({ ...base, reason: 'listenOutputsChanged' })).toBe(SOLO_CLEARED_OUTPUTS_TEXT);
    expect(noticeText({ ...base, reason: 'deviceChanged' })).toBe(SOLO_CLEARED_DEVICE_TEXT);
    expect(noticeText({ ...base, reason: 'listenChanged' })).toBe(SOLO_CLEARED_TEXT);
    expect(noticeText(base)).toBe(SOLO_CLEARED_GENERIC_TEXT);
    expect(noticeText({ ...base, reason: 'algoNuevo' })).toBe(SOLO_CLEARED_GENERIC_TEXT);
    expect(noticeText({ ...base, reason: '' })).toBe(SOLO_CLEARED_GENERIC_TEXT);
  });

  it('los demás avisos conservan el texto del motor, con o sin reason', () => {
    expect(noticeText({ level: 'warning', code: 'plugin.loadFailed', message: 'No se pudo cargar X.', reason: 'deviceChanged' })).toBe(
      'No se pudo cargar X.'
    );
  });

  it('llegan al remoto como toast con su texto', () => {
    for (const [reason, text] of [
      ['listenOutputsChanged', SOLO_CLEARED_OUTPUTS_TEXT],
      ['deviceChanged', SOLO_CLEARED_DEVICE_TEXT],
      ['listenChanged', SOLO_CLEARED_TEXT],
      [undefined, SOLO_CLEARED_GENERIC_TEXT]
    ] as const) {
      const { store, socket } = connected();
      socket.receive('notice', reason ? { ...base, reason } : { ...base });
      expect(store.current.toasts.map((t) => t.text)).toContain(text);
    }
  });
});

describe('ws257c: nodeId y channelId no cambian el toast', () => {
  it('mismo texto y mismo nivel con y sin ellos', () => {
    const plain = connected();
    plain.socket.receive('notice', { level: 'error', code: 'plugin.exception', message: 'EQ voz lanzó una excepción.' });
    const withIds = connected();
    withIds.socket.receive('notice', {
      level: 'error',
      code: 'plugin.exception',
      message: 'EQ voz lanzó una excepción.',
      nodeId: 'pl3',
      channelId: 'ch2'
    });
    expect(withIds.store.current.toasts.map((t) => [t.level, t.text])).toEqual(plain.store.current.toasts.map((t) => [t.level, t.text]));
    expect(withIds.store.current.toasts.length).toBe(1);
  });

  it('`solo.cleared` con ids da el texto de su causa', () => {
    const { store, socket } = connected();
    socket.receive('notice', { ...base, reason: 'deviceChanged', nodeId: 'pl3', channelId: 'ch2' });
    expect(store.current.toasts.map((t) => t.text)).toContain(SOLO_CLEARED_DEVICE_TEXT);
  });
});
