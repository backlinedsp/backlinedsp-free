import { describe, expect, it } from 'vitest';
import { formatDb, neighbourSnapshot, projectPlugin, projectRack } from '../src/lib/projection';
import { LOCKED_COMMAND_TYPES, isLockedByShowMode } from '../src/lib/showPolicy';
import { sampleDoc } from './helpers';

describe('proyección del estado', () => {
  it('sin documento devuelve una vista vacía', () => {
    const view = projectRack(null);
    expect(view.channels).toEqual([]);
    expect(view.showLocked).toBe(false);
    expect(view.limits.remoteClients.max).toBeNull();
  });

  it('lista los canales en el orden de channelOrder con sus slots', () => {
    const view = projectRack(sampleDoc());
    expect(view.channels.map((c) => c.id)).toEqual(['ch1', 'ch2', 'ch3']);
    const ch1 = view.channels[0];
    expect(ch1.name).toBe('Voz principal');
    expect(ch1.color).toBe('#E0A030');
    expect(ch1.slots.map((s) => [s.id, s.label, s.format, s.bypass])).toEqual([
      ['pl1', 'EQ voz', 'VST3', false],
      ['pl2', 'Compresor', 'CLAP', true]
    ]);
    expect(view.channels[1].color).toBeNull(); // color vacío = sin color
    expect(view.channels[2].bus).toBe(true);
    expect(view.sessionName).toBe('Bar La Ruta');
    expect(view.dirty).toBe(true);
  });

  it('marca los canales que no son lineales como grafo con su motivo', () => {
    const view = projectRack(sampleDoc());
    expect(view.channels[0].shape).toBe('linear');
    expect(view.channels[1].shape).toBe('sidechainRouting');
    expect(view.channels[1].shapeReason).toBe('una key de otro canal');
  });

  it('escribe los envíos y la insignia de sidechain como la UI de escritorio', () => {
    const view = projectRack(sampleDoc());
    expect(view.channels[0].sends[0].text).toBe('→ Bus FX');
    expect(view.channels[1].sends[0].text).toBe('→ Key de Compresor · 1 Voz principal');
    expect(view.channels[0].slots[1].scBadge).toBe('KEY ← 2 Guitarra');
    expect(view.channels[0].slots[0].scBadge).toBe('');
  });

  it('marca los slots sin plugin o fuera del límite', () => {
    const slot = projectRack(sampleDoc()).channels[1].slots[0];
    expect(slot.missing).toBe(true);
    expect(slot.active).toBe(false);
  });

  it('proyecta snapshots, activo y disparador MIDI', () => {
    const view = projectRack(sampleDoc());
    expect(view.snapshots.map((s) => [s.id, s.active])).toEqual([
      ['sn1', true],
      ['sn2', false],
      ['sn3', false]
    ]);
    expect(view.snapshots[0].trigger).toBe('PC 1:0');
    expect(view.snapshots[0].keyTrigger).toBe('F1');
    expect(view.snapshots[1].color).toBeNull();
    expect(view.activeSnapshotId).toBe('sn1');
  });

  it('lee límites, red y modo SHOW', () => {
    const doc = sampleDoc();
    doc.engine!.showLocked = true;
    doc.limits!.remoteClients = { used: 0, max: null };
    const view = projectRack(doc);
    expect(view.showLocked).toBe(true);
    expect(view.limits.channels).toEqual({ used: 3, max: 4 });
    expect(view.limits.remoteClients.max).toBeNull();
    expect(view.network).toEqual({ lan: true, port: 9470, addresses: ['192.168.1.20'] });
  });

  it('la pantalla del plugin oculta los parámetros hidden y respeta paramOrder', () => {
    const plugin = projectPlugin(sampleDoc(), 'pl1')!;
    expect(plugin.params.map((p) => p.id)).toEqual(['10', '12']);
    expect(plugin.params[1].steps).toBe(3);
    expect(plugin.params[1].gesture).toEqual({ source: 'client', clientId: 9 });
    expect(plugin.name).toBe('Pro-Q 3');
  });

  it('un plugin inexistente no tiene pantalla', () => {
    expect(projectPlugin(sampleDoc(), 'pl99')).toBeUndefined();
    expect(projectPlugin(null, 'pl1')).toBeUndefined();
  });

  it('aguanta un documento incompleto sin romperse', () => {
    const view = projectRack({ channelOrder: ['ch9'], channels: { ch9: {} } });
    expect(view.channels[0]).toMatchObject({ id: 'ch9', name: 'ch9', gainDb: 0, mute: false, active: true, shape: 'linear', slots: [] });
  });

  it('formatea dB y muestra el mínimo como -inf', () => {
    expect(formatDb(-60)).toBe('−∞ dB');
    expect(formatDb(0)).toBe('+0,0 dB');
    expect(formatDb(3.04)).toBe('+3,0 dB');
    expect(formatDb(-12.26)).toBe('−12,3 dB');
  });

  it('anterior y siguiente dan la vuelta en los extremos', () => {
    const snapshots = projectRack(sampleDoc()).snapshots;
    expect(neighbourSnapshot(snapshots, 1)).toBe('sn2');
    expect(neighbourSnapshot(snapshots, -1)).toBe('sn3'); // tras el primero, el último
    expect(neighbourSnapshot([], 1)).toBeNull();
    expect(neighbourSnapshot([{ ...snapshots[0] }], 1)).toBeNull(); // uno solo: no hay a dónde ir
  });
});

describe('política del modo SHOW', () => {
  it('bloquea routing, carga de plugins, canales, dispositivo y borrar o actualizar snapshots', () => {
    for (const type of ['plugin.load', 'plugin.remove', 'plugin.move', 'plugin.replace', 'channel.add', 'channel.remove', 'channel.addBus', 'audio.setDevice', 'snapshot.update', 'snapshot.delete', 'routing.connect', 'routing.toLinear', 'send.add', 'send.remove', 'chain.importRfx']) {
      expect(isLockedByShowMode(type), type).toBe(true);
    }
    expect(LOCKED_COMMAND_TYPES).toContain('snapshot.delete');
  });

  it('deja libres los controles continuos', () => {
    for (const type of ['param.set', 'param.gesture', 'plugin.bypass', 'snapshot.recall', 'snapshot.save', 'snapshot.rename', 'show.set', 'network.set']) {
      expect(isLockedByShowMode(type), type).toBe(false);
    }
  });

  it('channel.set y send.set sólo se bloquean cuando tocan el routing', () => {
    expect(isLockedByShowMode('channel.set', { mute: true, gainDb: -3 })).toBe(false);
    expect(isLockedByShowMode('channel.set', { in: [3] })).toBe(true);
    expect(isLockedByShowMode('channel.set', { out: [3] })).toBe(true);
    expect(isLockedByShowMode('send.set', { gainDb: -6, mute: true })).toBe(false);
    expect(isLockedByShowMode('send.set', { pre: true })).toBe(true);
  });
});
