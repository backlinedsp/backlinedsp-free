// WS-252 (c): el bus de escucha en el remoto (CA-c4). Proyección de `listen` y `solo` del documento de estado, el indicador de
// solo de la barra («ESCUCHA · …» ámbar / «SOLO EN LA PA · …» rojo, con uno y con varios canales), el aviso `solo.cleared`
// con el texto de la maqueta 4, y que el remoto pone y quita solos pero NO designa la salida (sin órdenes `listen.*`).
// La paridad de SHOW de `listen.set` y `listen.clear` la cubre showpolicy.test.ts con la lista común.

import { describe, expect, it } from 'vitest';
import { SOLO_CLEARED_TEXT, listenSummary, noticeText, outputsLabel, projectListen, soloChip } from '../src/lib/listen';
import { formatDb, projectRack } from '../src/lib/projection';
import { RemoteStore } from '../src/lib/store';
import type { StateDoc } from '../src/lib/types';
import { FakeSocket, createSocket, sampleDoc } from './helpers';

function withListen(over: Partial<StateDoc> = {}): StateDoc {
  return {
    ...sampleDoc(),
    listen: { designated: true, outputs: [3, 4], point: 'pfl', levelDb: -10, available: true, reason: 'ok', freeOutputs: [3, 4, 5, 6] },
    solo: { active: ['ch1'], routing: 'listen' },
    ...over
  };
}

describe('proyección de la escucha y los solos', () => {
  it('un motor sin `listen` no la conoce y los solos de siempre suenan en la PA', () => {
    const doc = sampleDoc();
    doc.channels!.ch1.solo = true;
    const rack = projectRack(doc);
    expect(rack.listen.known).toBe(false);
    const chip = soloChip(rack.listen, rack.channels);
    expect(chip.visible).toBe(true);
    expect(chip.onListen).toBe(false);
    expect(chip.text).toBe('SOLO EN LA PA · Voz principal');
  });

  it('lee las claves exactas del estado de la parte b', () => {
    const listen = projectListen(withListen());
    expect(listen).toMatchObject({
      known: true,
      designated: true,
      outputs: [3, 4],
      afl: false,
      levelDb: -10,
      available: true,
      reason: 'ok',
      soloActive: ['ch1'],
      soloOnListen: true
    });
  });

  it('lectura tolerante: claves ausentes o de otro tipo', () => {
    const doc = { ...sampleDoc(), listen: { outputs: 'x', levelDb: 'y' }, solo: { active: [1, 'ch2'], routing: 3 } } as unknown as StateDoc;
    const listen = projectListen(doc);
    expect(listen.known).toBe(true);
    expect(listen.outputs).toEqual([]);
    expect(listen.levelDb).toBe(-10);
    expect(listen.soloActive).toEqual(['ch2']);
    expect(listen.soloOnListen).toBe(false);
  });
});

describe('indicador de solo de la barra (maqueta 2)', () => {
  it('«ESCUCHA · Voz principal» en ámbar con un solo por la escucha', () => {
    const rack = projectRack(withListen());
    const chip = soloChip(rack.listen, rack.channels);
    expect(chip).toMatchObject({ visible: true, onListen: true, count: 1, text: 'ESCUCHA · Voz principal', channels: ['ch1'] });
    expect(chip.accessibleName).toBe('Escucha: el solo de Voz principal suena por Sal 3-4. Tocar para quitar todos los solos');
  });

  it('«SOLO EN LA PA · …» en rojo si los solos suenan en la PA (escucha no disponible)', () => {
    const rack = projectRack(withListen({ listen: { designated: true, outputs: [3, 4], available: false, reason: 'missingChannels' }, solo: { active: ['ch2'], routing: 'inPlace' } }));
    const chip = soloChip(rack.listen, rack.channels);
    expect(chip.onListen).toBe(false);
    expect(chip.text).toBe('SOLO EN LA PA · Guitarra');
    expect(chip.accessibleName).toContain('lo oye el público');
  });

  it('con varios canales dice «N canales» y el toque los quita todos', () => {
    const rack = projectRack(withListen({ solo: { active: ['ch1', 'ch2', 'ch3'], routing: 'listen' } }));
    const chip = soloChip(rack.listen, rack.channels);
    expect(chip.text).toBe('ESCUCHA · 3 canales');
    expect(chip.channels).toEqual(['ch1', 'ch2', 'ch3']);
  });

  it('sin solos no se ve, con escucha o sin ella', () => {
    expect(soloChip(projectRack(withListen({ solo: { active: [], routing: 'listen' } })).listen, []).visible).toBe(false);
    expect(soloChip(projectRack(sampleDoc()).listen, projectRack(sampleDoc()).channels).visible).toBe(false);
  });

  it('un nombre largo se acorta en el rótulo pero va entero en el nombre accesible', () => {
    const doc = withListen();
    doc.channels!.ch1.name = 'Guitarra acústica de Marta';
    const rack = projectRack(doc);
    const chip = soloChip(rack.listen, rack.channels);
    expect(chip.text).toBe('ESCUCHA · Guitarra acús…');
    expect(Array.from(chip.text.split(' · ')[1]).length).toBe(14);
    expect(chip.accessibleName).toContain('Guitarra acústica de Marta');
  });
});

describe('textos', () => {
  it('rótulos de salidas', () => {
    expect(outputsLabel([])).toBe('');
    expect(outputsLabel([3])).toBe('Sal 3');
    expect(outputsLabel([4, 3])).toBe('Sal 3-4');
    expect(outputsLabel([3, 5])).toBe('Sal 3 y 5');
  });

  it('el aviso `solo.cleared` usa el texto de la maqueta 4; los demás, el del motor', () => {
    expect(SOLO_CLEARED_TEXT).toBe('Se han quitado los solos: la salida de escucha ya no está disponible.');
    expect(noticeText({ level: 'warning', code: 'solo.cleared', message: 'otro texto del motor', reason: 'listenChanged' })).toBe(SOLO_CLEARED_TEXT);
    expect(noticeText({ level: 'warning', code: 'listen.unavailable', message: 'texto del motor' })).toBe('texto del motor');
  });

  it('resumen de sólo lectura de Dispositivo', () => {
    expect(listenSummary(projectListen(withListen()), formatDb)).toBe('Sal 3-4 · PFL · −10,0 dB');
    expect(listenSummary(projectListen(sampleDoc()), formatDb)).toBe('Sin escucha: los solos suenan en la PA.');
    const off = projectListen(withListen({ listen: { designated: true, outputs: [3], point: 'afl', levelDb: -6, available: false, reason: 'noDevice' } }));
    expect(listenSummary(off, formatDb)).toBe('Sal 3 · AFL · −6,0 dB (no disponible: los solos suenan en la PA)');
  });
});

describe('el remoto pone y quita solos pero no elige la salida', () => {
  function connected(doc: StateDoc): { store: RemoteStore; socket: FakeSocket } {
    const store = new RemoteStore({ url: 'ws://x/ws', clientName: 'Remoto de prueba', createSocket });
    store.connect('tok');
    const socket = FakeSocket.last;
    socket.open();
    socket.receive('welcome', { protocolVersion: '1.0', clientId: 7, product: 'BacklineDSP Free' });
    socket.receive('state.full', { revision: 5, state: doc });
    return { store, socket };
  }

  it('`channel.solo` por cada canal del indicador, y ninguna orden `listen.*`', () => {
    const { store, socket } = connected(withListen({ solo: { active: ['ch1', 'ch2'], routing: 'listen' } }));
    const chip = soloChip(store.current.rack.listen, store.current.rack.channels);
    for (const id of chip.channels) void store.setChannelSolo(id, false);
    const solos = socket.sentOfType('channel.solo');
    expect(solos.map((m) => m.data)).toEqual([
      { channelId: 'ch1', solo: false },
      { channelId: 'ch2', solo: false }
    ]);
    expect(socket.sent.filter((m) => m.type.startsWith('listen.'))).toEqual([]);
  });

  it('el aviso `solo.cleared` llega al remoto con el texto de la maqueta 4', () => {
    const { store, socket } = connected(withListen());
    socket.receive('notice', { level: 'warning', code: 'solo.cleared', message: 'texto del motor', reason: 'listenChanged' });
    const texts = store.current.toasts.map((t) => t.text);
    expect(texts).toContain(SOLO_CLEARED_TEXT);
  });
});
