// WS-114 (e): navegación por modos del remoto (franja de la tablet, pestaña inferior del teléfono, historial), Directo,
// Canales y Mapping en sólo lectura desde un estado como el de docs/protocol.md, y que ninguna vista nueva manda una
// orden que el modo SHOW bloquea.
import { readFileSync } from 'node:fs';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { parseView, viewHash } from '../src/lib/config';
import { bufferText, patchSummary, portsText, projectDevice, sampleRateText, trimText } from '../src/lib/channels';
import { engineLine, projectLive } from '../src/lib/live';
import { MAP_SOURCES, filterMappingRows, mappingHeader, parseSource, projectMappingRows } from '../src/lib/mapping';
import {
  MODES,
  MORE_ENTRIES,
  PHONE_TABS,
  PHONE_TARGET_MIN,
  TABLET_MIN_WIDTH,
  compactFromQuery,
  historyAction,
  layoutKind,
  modeOfTab,
  phoneTabFor,
  planModeBar,
  tabOfMode
} from '../src/lib/modes';
import { audioStatusText, projectRack } from '../src/lib/projection';
import { isLockedByShowMode } from '../src/lib/showPolicy';
import { RemoteStore } from '../src/lib/store';
import type { StateDoc } from '../src/lib/types';
import { FakeSocket, createSocket, sampleDoc } from './helpers';

/** El estado de ejemplo con audio, control externo y un snapshot más, como lo publica el motor. */
function richDoc(): StateDoc {
  const doc = sampleDoc();
  doc.engine = {
    audio: {
      state: 'running',
      backend: 'ASIO',
      deviceName: 'Universal Audio Volt',
      sampleRate: 48000,
      bufferSize: 64,
      effectiveBufferSize: 64,
      inputLatencySamples: 96,
      outputLatencySamples: 112,
      cpuLoad: 0.23,
      driverXruns: 1,
      overruns: 0,
      inputDevice: 'Universal Audio Volt',
      outputDevice: 'Universal Audio Volt',
      device: { backend: 'ASIO', inputNames: ['In 1', 'In 2'], outputNames: ['Out 1', 'Out 2'] },
      lastError: null
    },
    showLocked: false
  };
  doc.control = {
    map: {
      midiDevice: 'Mi Controlador',
      bindingOrder: ['bd1', 'bd2', 'bd3', 'bd4', 'bd5'],
      bindings: {
        bd1: { label: 'Mute', source: 'cc:1:20', action: { kind: 'setMute', channel: 'ch2' } },
        bd2: { label: 'Ganancia', source: 'cc:*:7', action: { kind: 'setParam', node: 'pl1', param: '10', min: 0.1, max: 0.9, inverted: true } },
        bd3: { label: 'Sig', source: 'note:10:41', action: { kind: 'stepSnapshot', step: 1 } },
        bd4: { label: 'Canción 2', source: 'pc:1:5:b129', action: { kind: 'recallSnapshot', snapshot: 'sn2' } },
        bd5: { label: 'Roto', source: 'cc:1:9', action: { kind: 'setMute', channel: 'ch99' } }
      },
      osc: { enabled: true, inPort: 9000, outHost: '192.168.1.20', outPort: 9001 }
    },
    midiOpen: true,
    oscOpen: true,
    oscPort: 9000,
    lastError: null,
    lastMessage: { kind: 'controlChange', channel: 1, number: 7, value: 100, ageMs: 3 }
  };
  return doc;
}

/**
 * `state.full` REAL grabado del motor (`backlinedsp-free --headless`, audio simulado, sesión de ejemplo con un bus, dos envíos,
 * tres snapshots y cuatro asignaciones de Mapping). Se regrabó con `BACKLINEDSP_DUMP_STATE=<ruta> BACKLINEDSP_E=1 node
 * scripts/capture.mjs …` (rutas del equipo saneadas a mano). Es el estado de las capturas e-05 y del recorrido e-08.
 */
function recordedDoc(): StateDoc {
  return JSON.parse(readFileSync(new URL('./fixtures/ws114e-state-full.json', import.meta.url), 'utf-8')) as StateDoc;
}

/** El primer `state.full` del repositorio (core/ui/tests/fixtures/ws060a-state-full.json): cinco canales, un snapshot, sin Mapping. */
function recordedBaseDoc(): StateDoc {
  return JSON.parse(readFileSync(new URL('./fixtures/ws060a-state-full.json', import.meta.url), 'utf-8')) as StateDoc;
}

function connectedStore(doc: StateDoc) {
  const store = new RemoteStore({ url: 'ws://x/ws', clientName: 'Remoto de prueba', createSocket });
  store.connect('tok');
  const socket = FakeSocket.last;
  socket.open();
  socket.receive('welcome', { protocolVersion: '1.0', clientId: 7, product: 'BacklineDSP Free' });
  socket.receive('state.full', { revision: 5, state: doc });
  return { store, socket };
}

describe('modo activo', () => {
  it('cada vista resalta como mucho un modo de la franja y los modos se resaltan a sí mismos', () => {
    for (const spec of MODES) expect(modeOfTab(spec.tab)).toBe(spec.mode);
    for (const tab of ['library', 'settings', 'more'] as const) expect(modeOfTab(tab)).toBeNull();
    // la franja resalta el modo de la vista actual y ningún otro
    for (const current of MODES) {
      expect(MODES.filter((spec) => modeOfTab(current.tab) === spec.mode).map((spec) => spec.mode)).toEqual([current.mode]);
    }
  });

  it('la pestaña del teléfono: Directo, Cues y Rack se resaltan; Canales, Mapping, Cadena, Plugins, Ajustes y «Más» resaltan «Más»', () => {
    expect(phoneTabFor('live')).toBe('live');
    expect(phoneTabFor('snapshots')).toBe('snapshots');
    expect(phoneTabFor('rack')).toBe('rack');
    for (const tab of ['channels', 'mapping', 'chain', 'library', 'settings', 'more'] as const) expect(phoneTabFor(tab)).toBe('more');
    // y siempre hay exactamente una pestaña resaltada
    for (const tab of ['rack', 'chain', 'library', 'snapshots', 'settings', 'live', 'channels', 'mapping', 'more'] as const) {
      expect(PHONE_TABS.filter((entry) => entry.tab === phoneTabFor(tab))).toHaveLength(1);
    }
  });
});

describe('proyección desde un state.full real grabado', () => {
  it('Canales: lista, patch, color, trim, envíos y orden del motor', () => {
    const rack = projectRack(recordedDoc());
    expect(rack.channels.map((c) => c.name)).toEqual(['Voz principal', 'Voz 2', 'Bajo DI', 'Bus FX']);
    expect(rack.channels.map((c) => patchSummary(c))).toEqual(['Ent 1 · Sal 1', 'Ent 2 · Sal 2', 'Ent 3 · Sal 3', 'Bus · Sal 5-6']);
    expect(rack.channels[0].color).toBe('#E0A030');
    expect(trimText(rack.channels[0].gainDb)).toBe('+1,5 dB');
    expect(trimText(rack.channels[2].gainDb)).toBe('−3,0 dB');
    expect(rack.channels[3].bus).toBe(true);
    expect(rack.channels[1].mute).toBe(true);
    expect(rack.channels[0].sends).toHaveLength(1);
    expect(rack.channels[0].sends[0].pre).toBe(false);
    expect(rack.channels[0].sends[0].text).toContain('Bus FX');
    expect(rack.channels[2].sends[0].pre).toBe(true);
    expect(rack.channels[0].slots).toHaveLength(2);
  });

  it('Canales: el dispositivo simulado del estado grabado', () => {
    const device = projectDevice(recordedDoc())!;
    expect(device.state).toBe('running');
    expect(device.deviceName).toBe('BacklineDSP Simulated I/O');
    expect(sampleRateText(device.sampleRate)).toBe('48 kHz');
    expect(bufferText(device)).toBe('64 muestras (1,3 ms)');
    expect(device.inputNames).toHaveLength(8);
    expect(device.xruns).toBe(0);
    // el estado base (WS-060a) también se proyecta
    const base = projectRack(recordedBaseDoc());
    expect(base.channels).toHaveLength(5);
    expect(projectDevice(recordedBaseDoc())!.deviceName).toBe('BacklineDSP Simulated I/O');
  });

  it('Mapping: el PC del snapshot 1 y las cuatro asignaciones, con su objetivo', () => {
    const rows = projectMappingRows(recordedDoc());
    expect(rows.map((r) => r.id)).toEqual(['sn1:pc', 'bd1', 'bd2', 'bd3', 'bd4']);
    const byId = (id: string) => rows.find((r) => r.id === id)!;
    expect(byId('bd1').actionText).toBe('Mute de canal');
    expect(byId('bd1').target).toBe('2 · Voz 2');
    expect(byId('bd1').detail).toBe('CC 20 · canal 1');
    expect(byId('bd2').actionText).toBe('Cue siguiente');
    expect(byId('bd3').actionText).toBe('Recuperar cue');
    expect(byId('bd3').target).toBe('2 · Canción 2 - rock');
    expect(byId('bd4').actionText).toBe('Parámetro de plugin');
    expect(byId('bd4').options).toBe('10 % a 90 %, invertido');
    expect(byId('bd4').target).toContain('Voz principal');
    expect(rows.every((r) => !r.broken)).toBe(true);
    expect(filterMappingRows(rows, { text: 'rock', source: null }).map((r) => r.id)).toContain('bd3');
  });

  it('Mapping: el estado base grabado, sin asignaciones, sólo trae las filas de sus snapshots', () => {
    const rows = projectMappingRows(recordedBaseDoc());
    expect(rows.every((r) => r.id.startsWith('sn1:'))).toBe(true);
    expect(rows[0].detail).toBe('PC 0 · canal 1');
    expect(mappingHeader(recordedBaseDoc(), rows.length).deviceText).toBe('Sin dispositivo MIDI');
  });

  it('Directo desde el estado grabado: el snapshot 1 está activo, el siguiente es el 2 y el anterior el 3', () => {
    const live = projectLive(projectRack(recordedDoc()));
    expect(live.current?.snapshot.id).toBe('sn1');
    expect(live.next?.snapshot.id).toBe('sn2');
    expect(live.previous?.snapshot.id).toBe('sn3');
    expect(live.total).toBe(3);
  });
});

describe('franja de modos de la tablet', () => {
  it('lleva los seis modos en el orden de la franja y «Cues» es la vista de snapshots', () => {
    expect(MODES.map((m) => m.label)).toEqual(['Rack', 'Cadena', 'Cues', 'Canales', 'Mapping', 'Directo']);
    expect(MODES.map((m) => m.mode)).toEqual(['rack', 'chain', 'cues', 'channels', 'mapping', 'live']);
    expect(tabOfMode('cues')).toBe('snapshots');
    expect(modeOfTab('snapshots')).toBe('cues');
    expect(modeOfTab('live')).toBe('live');
  });

  it('la biblioteca, Ajustes y «Más» no son modos', () => {
    for (const tab of ['library', 'settings', 'more'] as const) expect(modeOfTab(tab)).toBeNull();
  });

  it('rótulos si caben y, si no, TODOS sólo icono (nunca unos sí y otros no)', () => {
    expect(planModeBar(1280).labels).toBe(true);
    expect(planModeBar(1024).labels).toBe(true);
    expect(planModeBar(TABLET_MIN_WIDTH).labels).toBe(false);
    // el reparto es monótono: si caben a un ancho, caben a uno mayor
    let seen = false;
    for (let width = 600; width <= 1600; width += 8) {
      const labels = planModeBar(width).labels;
      if (seen) expect(labels).toBe(true);
      seen = seen || labels;
    }
  });

  it('la preferencia compacta fuerza los iconos con cualquier ancho y se lee de ?compact=1', () => {
    expect(planModeBar(1600, true).labels).toBe(false);
    expect(compactFromQuery('?compact=1')).toBe(true);
    expect(compactFromQuery('?theme=escenario')).toBe(false);
    expect(compactFromQuery('')).toBe(false);
  });

  it('768 px o más es tablet y menos es teléfono', () => {
    expect(layoutKind(768)).toBe('tablet');
    expect(layoutKind(1024)).toBe('tablet');
    expect(layoutKind(767)).toBe('phone');
    expect(layoutKind(390)).toBe('phone');
  });
});

describe('pestaña inferior del teléfono', () => {
  it('Directo · Cues · Rack · Más, con objetivo de al menos 48 px', () => {
    expect(PHONE_TABS.map((t) => t.label)).toEqual(['Directo', 'Cues', 'Rack', 'Más']);
    expect(PHONE_TARGET_MIN).toBeGreaterThanOrEqual(48);
  });

  it('«Más» abre Canales, Mapping, Cadena, Plugins y Ajustes', () => {
    expect(MORE_ENTRIES.map((e) => e.tab)).toEqual(['channels', 'mapping', 'chain', 'library', 'settings']);
  });

  it('una vista de «Más» deja resaltado «Más» y el resto se resalta a sí mismo', () => {
    for (const entry of MORE_ENTRIES) expect(phoneTabFor(entry.tab)).toBe('more');
    expect(phoneTabFor('live')).toBe('live');
    expect(phoneTabFor('snapshots')).toBe('snapshots');
    expect(phoneTabFor('rack')).toBe('rack');
  });

  it('en el teléfono cada vista nueva es una entrada del historial y en la tablet sustituye la actual', () => {
    expect(historyAction('', '#live', 'phone')).toBe('push');
    expect(historyAction('#live', '#more', 'phone')).toBe('push');
    expect(historyAction('', '#live', 'tablet')).toBe('replace');
    expect(historyAction('#live', '#live', 'phone')).toBe('none');
  });
});

describe('direcciones de las vistas nuevas', () => {
  it('#live, #channels, #mapping y #more se leen y se escriben', () => {
    for (const tab of ['live', 'channels', 'mapping', 'more'] as const) {
      expect(parseView(`#${tab}`)).toEqual({ tab, plugin: null, channel: null });
      expect(viewHash({ tab, plugin: null, channel: null })).toBe(`#${tab}`);
    }
    expect(parseView('#nada').tab).toBe('rack');
    expect(parseView('#snapshots').tab).toBe('snapshots');
  });
});

describe('Directo', () => {
  it('con el primero activo, el siguiente es el segundo y el anterior el último (da la vuelta)', () => {
    const rack = projectRack(richDoc());
    const live = projectLive(rack);
    expect(live.current?.number).toBe(1);
    expect(live.next?.snapshot.id).toBe('sn2');
    expect(live.next?.number).toBe(2);
    expect(live.previous?.snapshot.id).toBe('sn3');
    expect(live.canStep).toBe(true);
    expect(live.total).toBe(3);
  });

  it('sin snapshot activo el disparo es el primero y no hay anterior que enseñar como activo', () => {
    const doc = richDoc();
    doc.activeSnapshot = null;
    const live = projectLive(projectRack(doc));
    expect(live.current).toBeNull();
    expect(live.next?.snapshot.id).toBe('sn1');
  });

  it('con un solo snapshot o ninguno no hay paso ni siguiente', () => {
    const one = richDoc();
    one.snapshotOrder = ['sn1'];
    const liveOne = projectLive(projectRack(one));
    expect(liveOne.canStep).toBe(false);
    expect(liveOne.next).toBeNull();
    const none = richDoc();
    none.snapshotOrder = [];
    none.activeSnapshot = null;
    const liveNone = projectLive(projectRack(none));
    expect(liveNone.current).toBeNull();
    expect(liveNone.next).toBeNull();
  });

  it('la línea del motor dice el estado, la tasa, los cortes y el pánico', () => {
    const doc = richDoc();
    const rack = projectRack(doc);
    expect(engineLine(rack, audioStatusText(rack.audio))).toBe('En marcha · 48 kHz · 64 · CPU 23 % · 1 corte');
    doc.engine!.panic = { on: true, since: 10 };
    const panic = projectRack(doc);
    expect(engineLine(panic, '')).toContain('PÁNICO activo');
    expect(engineLine(projectRack(null), '')).toBe('Sin dispositivo');
  });
});

describe('Canales, sólo lectura', () => {
  it('textos del patch como el escritorio', () => {
    expect(portsText([])).toBe('');
    expect(portsText([1])).toBe('1');
    expect(portsText([1, 2])).toBe('1-2');
    expect(portsText([3, 1, 2, 5])).toBe('1-3, 5');
    expect(portsText([2, 2, 1])).toBe('1-2');
    expect(patchSummary({ bus: false, inputs: [1], outputs: [1, 2] })).toBe('Ent 1 · Sal 1-2');
    expect(patchSummary({ bus: false, inputs: [], outputs: [] })).toBe('sin entrada · sin salida');
    expect(patchSummary({ bus: true, inputs: [], outputs: [5, 6] })).toBe('Bus · Sal 5-6');
  });

  it('trim con coma decimal', () => {
    expect(trimText(0)).toBe('+0,0 dB');
    expect(trimText(-3)).toBe('−3,0 dB');
    expect(trimText(2.5)).toBe('+2,5 dB');
  });

  it('la lista sale de channelOrder con su patch, mute y color', () => {
    const rack = projectRack(richDoc());
    expect(rack.channels.map((c) => patchSummary(c))).toEqual(['Ent 1 · Sal 1', 'Ent 2 · Sal 2', 'Bus · Sal 5-6']);
    expect(rack.channels[1].mute).toBe(true);
    expect(rack.channels[2].bus).toBe(true);
  });

  it('el dispositivo sale de engine.audio: estado, tasa, buffer, latencia, CPU y xruns', () => {
    const device = projectDevice(richDoc())!;
    expect(device.stateText).toBe('En marcha');
    expect(device.deviceName).toBe('Universal Audio Volt');
    expect(sampleRateText(device.sampleRate)).toBe('48 kHz');
    expect(sampleRateText(44100)).toBe('44,1 kHz');
    expect(bufferText(device)).toBe('64 muestras (1,3 ms)');
    expect(device.reportedLatencyMs).toBeCloseTo(4.33, 1);
    expect(device.cpuPercent).toBe(23);
    expect(device.xruns).toBe(1);
    expect(device.inputNames).toEqual(['In 1', 'In 2']);
  });

  it('sin engine.audio no hay dispositivo', () => {
    expect(projectDevice(null)).toBeNull();
    const doc = sampleDoc();
    delete doc.engine!.audio;
    expect(projectDevice(doc)).toBeNull();
  });
});

describe('Mapping, sólo lectura', () => {
  it('lee los orígenes del motor', () => {
    expect(parseSource('pc:1:5:b129')).toEqual({ kind: 'pc', channel: '1', number: 5, bank: 129 });
    expect(parseSource('cc:*:7')).toEqual({ kind: 'cc', channel: '*', number: 7, bank: null });
    expect(parseSource('note:10:36')?.kind).toBe('note');
    expect(parseSource('cc:17:7')).toBeNull();
    expect(parseSource('cc:1:200')).toBeNull();
    expect(parseSource('xx:1:1')).toBeNull();
    expect(parseSource(undefined)).toBeNull();
  });

  it('filas: PC y tecla de cada snapshot, después los bindings y el OSC', () => {
    const rows = projectMappingRows(richDoc());
    expect(rows.map((r) => r.id)).toEqual(['sn1:pc', 'sn1:key', 'bd1', 'bd2', 'bd3', 'bd4', 'bd5', 'osc']);
    const pc = rows[0];
    expect(pc.sourceText).toBe('Program Change');
    expect(pc.detail).toBe('PC 0 · canal 1');
    expect(pc.target).toBe('1 · Canción 1');
    expect(rows[1].detail).toBe('F1');
    const mute = rows.find((r) => r.id === 'bd1')!;
    expect(mute.actionText).toBe('Mute de canal');
    expect(mute.target).toBe('2 · Guitarra');
    expect(mute.options).toBe('activa desde 64');
    const param = rows.find((r) => r.id === 'bd2')!;
    expect(param.actionText).toBe('Parámetro de plugin');
    expect(param.target).toBe('1 · Voz principal › EQ voz › Gain');
    expect(param.options).toBe('10 % a 90 %, invertido');
    expect(rows.find((r) => r.id === 'bd3')!.actionText).toBe('Cue siguiente');
    expect(rows.find((r) => r.id === 'bd4')!.detail).toBe('PC 5 · canal 1 · banco 129');
    expect(rows.find((r) => r.id === 'bd5')!.broken).toBe(true);
    expect(rows.find((r) => r.id === 'bd5')!.target).toBe('Canal borrado');
  });

  it('el último valor recibido sale en la fila de su origen (cualquier canal incluido)', () => {
    const rows = projectMappingRows(richDoc());
    expect(rows.find((r) => r.id === 'bd2')!.lastValue).toBe('valor 100');
    expect(rows.find((r) => r.id === 'bd1')!.lastValue).toBe('');
  });

  it('el filtro va por texto sin tildes ni mayúsculas y por fuente', () => {
    const rows = projectMappingRows(richDoc());
    expect(filterMappingRows(rows, { text: 'CANCION', source: null }).map((r) => r.id)).toEqual(['sn1:pc', 'sn1:key', 'bd4']);
    expect(filterMappingRows(rows, { text: '', source: 'cc' }).map((r) => r.id)).toEqual(['bd1', 'bd2', 'bd5']);
    expect(filterMappingRows(rows, { text: 'mute guitarra', source: null }).map((r) => r.id)).toEqual(['bd1']);
    expect(filterMappingRows(rows, { text: 'zzz', source: null })).toEqual([]);
    expect(MAP_SOURCES).toHaveLength(5);
  });

  it('la cabecera dice el dispositivo MIDI y el último mensaje', () => {
    const header = mappingHeader(richDoc(), 8);
    expect(header.deviceText).toBe('Conectado: Mi Controlador');
    expect(header.lastMessage).toBe('Último mensaje: CC 7 · canal 1 · valor 100');
    expect(mappingHeader(sampleDoc(), 0).deviceText).toBe('Sin dispositivo MIDI');
    expect(mappingHeader(sampleDoc(), 0).lastMessage).toBe('Aún no ha llegado ningún mensaje MIDI.');
  });

  it('sin estado no hay filas', () => {
    expect(projectMappingRows(null)).toEqual([]);
  });
});

describe('las vistas nuevas no mandan órdenes que SHOW bloquea', () => {
  beforeEach(() => {
    vi.useFakeTimers();
    FakeSocket.reset();
  });
  afterEach(() => vi.useRealTimers());

  it('con SHOW, Directo (pasar, disparar, pánico) y Canales (mute y solo) sólo envían órdenes permitidas', () => {
    const store = new RemoteStore({ url: 'ws://x/ws', clientName: 'Remoto de prueba', createSocket });
    store.connect('tok');
    const socket = FakeSocket.last;
    socket.open();
    socket.receive('welcome', { protocolVersion: '1.0', clientId: 7, product: 'BacklineDSP Free' });
    const doc = richDoc();
    doc.engine!.showLocked = true;
    socket.receive('state.full', { revision: 5, state: doc });
    expect(store.current.rack.showLocked).toBe(true);

    void store.stepSnapshot(1);
    void store.stepSnapshot(-1);
    void store.recallSnapshot('sn2');
    void store.setPanic(true);
    void store.setChannelMute('ch1', true);
    void store.setChannelSolo('ch1', true);

    expect(socket.sent.length).toBeGreaterThanOrEqual(5);
    for (const message of socket.sent) {
      if (message.type === 'hello' || message.type === 'meters.subscribe' || message.type === 'state.get') continue;
      expect(isLockedByShowMode(message.type, message.data), `${message.type} ${JSON.stringify(message.data)}`).toBe(false);
    }
  });

  const NEW_VIEWS = ['LiveScreen', 'ChannelsScreen', 'MappingScreen', 'MoreScreen', 'PhoneTabs', 'ModeBar'];

  /** Los métodos del store que llama cada componente de las vistas nuevas, leídos de su código (`store.<método>(`). */
  function storeCalls(): Map<string, Set<string>> {
    const calls = new Map<string, Set<string>>();
    for (const view of NEW_VIEWS) {
      const text = readFileSync(new URL(`../src/components/${view}.svelte`, import.meta.url), 'utf-8');
      calls.set(view, new Set([...text.matchAll(/store\.(\w+)\(/g)].map((m) => m[1])));
    }
    return calls;
  }

  it('Mapping, «Más», la pestaña del teléfono y la franja no llaman al store: no mandan ninguna orden', () => {
    const calls = storeCalls();
    for (const view of ['MappingScreen', 'MoreScreen', 'PhoneTabs', 'ModeBar']) expect([...calls.get(view)!], view).toEqual([]);
  });

  it('cada método del store que llaman Directo y Canales se ejecuta con SHOW y lo que sale no está bloqueado', () => {
    const { store, socket } = connectedStore((() => {
      const doc = recordedDoc();
      doc.engine!.showLocked = true;
      return doc;
    })());
    expect(store.current.rack.showLocked).toBe(true);
    const rack = store.current.rack;
    const live = projectLive(rack);
    // cómo llama cada vista a cada método (los argumentos que le pasan sus controles)
    const invoke: Record<string, () => void> = {
      panicTap: () => store.panicTap(), // el pánico (barra y Directo) pasa por aquí desde WS-179
      setPanic: () => {
        void store.setPanic(true);
        void store.setPanic(false);
      },
      recallSnapshot: () => void store.recallSnapshot(live.next!.snapshot.id),
      stepSnapshot: () => {
        void store.stepSnapshot(1);
        void store.stepSnapshot(-1);
      },
      setChannelMute: () => rack.channels.forEach((c) => void store.setChannelMute(c.id, !c.mute)),
      setChannelSolo: () => rack.channels.forEach((c) => void store.setChannelSolo(c.id, !c.solo)),
      toast: () => {},
      now: () => {}
    };
    const used = new Set<string>();
    for (const view of ['LiveScreen', 'ChannelsScreen']) for (const method of storeCalls().get(view)!) used.add(method);
    expect(used.size).toBeGreaterThanOrEqual(5);
    const sentBefore = socket.sent.length;
    for (const method of used) {
      expect(invoke[method], `la vista llama a store.${method}() y el test no sabe invocarlo: añádelo a la tabla`).toBeDefined();
      invoke[method]();
    }
    const sent = socket.sent.slice(sentBefore);
    expect(sent.length).toBeGreaterThanOrEqual(8);
    const types = new Set(sent.map((m) => m.type));
    expect([...types].sort()).toEqual(['channel.set', 'channel.solo', 'panic.set', 'snapshot.recall']);
    for (const message of sent) {
      expect(isLockedByShowMode(message.type, message.data), `${message.type} ${JSON.stringify(message.data)}`).toBe(false);
    }
  });

  it('lo que SHOW bloquea (editar canales o Mapping) no lo manda ninguna vista nueva y la política lo sigue bloqueando', () => {
    const all = new Set<string>();
    for (const methods of storeCalls().values()) for (const method of methods) all.add(method);
    for (const forbidden of ['addChannel', 'removeChannel', 'moveChannel', 'setChannelPatch', 'addBinding', 'learnStart', 'setAudioDevice', 'renameChannel']) {
      expect(all.has(forbidden), forbidden).toBe(false);
    }
    for (const type of ['channel.add', 'channel.remove', 'channel.move', 'control.binding.add', 'control.learn.start', 'audio.setDevice']) {
      expect(isLockedByShowMode(type)).toBe(true);
    }
    expect(isLockedByShowMode('channel.set', { in: [1] })).toBe(true);
    expect(isLockedByShowMode('channel.set', { mute: true })).toBe(false);
  });
});

describe('Directo: ‹ ›, disparo y pánico mandan la orden con el id correcto', () => {
  beforeEach(() => {
    vi.useFakeTimers();
    FakeSocket.reset();
  });
  afterEach(() => vi.useRealTimers());

  it('el disparo grande manda snapshot.recall con el siguiente y ‹ › con el anterior y el siguiente', () => {
    const { store, socket } = connectedStore(recordedDoc());
    const live = projectLive(store.current.rack);
    const from = socket.sent.length;
    // lo que hace LiveScreen: onclick del disparo, ‹ y ›
    void store.recallSnapshot(live.next!.snapshot.id);
    void store.stepSnapshot(-1);
    void store.stepSnapshot(1);
    const recalls = socket.sent.slice(from).filter((m) => m.type === 'snapshot.recall');
    expect(recalls.map((m) => (m.data as { snapshotId: string }).snapshotId)).toEqual([
      live.next!.snapshot.id, // disparo: el siguiente (sn2)
      live.previous!.snapshot.id, // ‹: el anterior, que da la vuelta (sn3)
      live.next!.snapshot.id // ›: el siguiente (sn2)
    ]);
    expect(live.next!.snapshot.id).toBe('sn2');
    expect(live.previous!.snapshot.id).toBe('sn3');
  });

  it('sin snapshot activo el disparo manda el primero; con un solo snapshot ‹ › no mandan nada', () => {
    const doc = recordedDoc();
    doc.activeSnapshot = null;
    const first = connectedStore(doc);
    const live = projectLive(first.store.current.rack);
    const from = first.socket.sent.length;
    void first.store.recallSnapshot(live.next!.snapshot.id);
    expect(first.socket.sent.slice(from).map((m) => m.data)).toEqual([{ snapshotId: 'sn1' }]);

    FakeSocket.reset();
    const one = connectedStore(recordedBaseDoc());
    const liveOne = projectLive(one.store.current.rack);
    expect(liveOne.canStep).toBe(false);
    const fromOne = one.socket.sent.length;
    void one.store.stepSnapshot(1);
    void one.store.stepSnapshot(-1);
    expect(one.socket.sent.slice(fromOne).filter((m) => m.type === 'snapshot.recall')).toEqual([]);
  });

  it('el pánico manda panic.set con el valor pedido', () => {
    const { store, socket } = connectedStore(recordedDoc());
    const from = socket.sent.length;
    void store.setPanic(true);
    void store.setPanic(false);
    expect(socket.sent.slice(from).filter((m) => m.type === 'panic.set').map((m) => (m.data as { on: boolean }).on)).toEqual([true, false]);
  });
});
