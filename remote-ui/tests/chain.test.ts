import { describe, expect, it } from 'vitest';
import {
  CANVAS_PADDING,
  COLUMN_GAP,
  NODE_HEIGHT,
  NODE_WIDTH,
  chainGeometry,
  describeEdges,
  formatLatency,
  projectChain
} from '../src/lib/chain';
import type { StateDoc } from '../src/lib/types';
import { sampleDoc } from './helpers';

function ids(view: ReturnType<typeof projectChain>): string[] {
  return view!.nodes.map((node) => node.id);
}

describe('vista Cadena (sólo lectura)', () => {
  it('un canal lineal es entrada → plugins en orden → pre → trim → salida', () => {
    const view = projectChain(sampleDoc(), 'ch1')!;
    expect(ids(view)).toEqual(['in', 'pl1', 'pl2', 'pre', 'trim', 'out']);
    expect(view.edges.map((e) => `${e.from}>${e.to}`)).toEqual(['in>pl1', 'pl1>pl2', 'pl2>pre', 'pre>trim', 'trim>out']);
    expect(view.edges.filter((e) => e.fixed).map((e) => `${e.from}>${e.to}`)).toEqual(['pre>trim', 'trim>out']);
    expect(view.nodes.map((n) => n.column)).toEqual([0, 1, 2, 3, 4, 5]);
    expect(view.shape).toBe('linear');
    expect(view.shapeReason).toBe('');
    expect(view.freeForm).toBe(false);
    expect(view.name).toBe('Voz principal');
  });

  it('un canal vacío sólo une la entrada con pre', () => {
    const view = projectChain(sampleDoc(), 'ch3')!;
    expect(view.bus).toBe(true);
    expect(view.edges.map((e) => `${e.from}>${e.to}`)).toContain('in>pre');
    expect(view.edges.map((e) => `${e.from}>${e.to}`)).toContain('trim>out');
    expect(view.nodes.find((n) => n.id === 'in')!.label).toBe('Entrada del bus');
  });

  it('los envíos de otros canales llegan a un bus como fuentes externas', () => {
    const view = projectChain(sampleDoc(), 'ch3')!;
    const external = view.nodes.filter((n) => n.kind === 'external');
    expect(external.map((n) => n.label)).toEqual(['Envío de 1 Voz principal (post)']);
    expect(view.edges).toContainEqual({ from: 'send:ch1:nd1', to: 'in', sidechain: false, fixed: true });
    expect(external[0].column).toBe(0);
  });

  it('los envíos del canal se listan con su destino, pre/post y ganancia', () => {
    const ch1 = projectChain(sampleDoc(), 'ch1')!;
    expect(ch1.sends).toEqual([{ id: 'nd1', text: '→ Bus FX', pre: false, gainDb: -12, mute: false }]);
    const ch2 = projectChain(sampleDoc(), 'ch2')!;
    expect(ch2.sends[0]).toMatchObject({ text: '→ Key de Compresor · 1 Voz principal', pre: true });
    expect(ch2.shapeReason).toBe('una key de otro canal');
  });

  it('ws200: Fader en lugar de Trim, y Entrada y Salida con su puerto a la vista', () => {
    const view = projectChain(sampleDoc(), 'ch1')!;
    const label = (id: string) => view.nodes.find((n) => n.id === id)!;
    expect(label('trim').label).toBe('Fader');
    expect(label('in').badge).toMatch(/^Ent \d/);
    expect(label('out').badge).toMatch(/^Sal /);
    expect(view.nodes.some((n) => /trim/i.test(n.label))).toBe(false);
    const bus = projectChain(sampleDoc(), 'ch3')!;
    expect(bus.nodes.find((n) => n.id === 'in')!.badge).toBe('Envíos');
  });

  it('un plugin que recibe una key lleva la insignia con su origen', () => {
    const view = projectChain(sampleDoc(), 'ch1')!;
    expect(view.nodes.find((n) => n.id === 'pl2')!.badge).toBe('KEY ← 2 Guitarra');
    expect(view.nodes.find((n) => n.id === 'pl1')!.badge).toBe('');
  });

  it('el routing libre usa sus cables: ramas paralelas, suma y key desde otro canal', () => {
    const doc = sampleDoc();
    doc.channels!.ch1 = {
      ...doc.channels!.ch1,
      shape: 'parallel',
      sends: [],
      nodes: [{ id: 'nd5', kind: 'sum' }],
      routing: [
        { from: 'in', to: 'pl1' },
        { from: 'in', to: 'pl2' },
        { from: 'pl1', to: 'nd5' },
        { from: 'pl2', to: 'nd5' },
        { from: 'nd5', to: 'pre' },
        { from: 'ch2.in', to: 'pl2', port: 'sidechain' }
      ]
    };
    doc.channels!.ch2.sends = [];
    const view = projectChain(doc, 'ch1')!;
    expect(view.freeForm).toBe(true);
    expect(view.shapeReason).toBe('ramas en paralelo');
    expect(ids(view)).toEqual(['in', 'ch2.in', 'pl1', 'pl2', 'nd5', 'pre', 'trim', 'out']);
    const col = (id: string) => view.nodes.find((n) => n.id === id)!.column;
    expect(col('in')).toBe(0);
    expect(col('ch2.in')).toBe(0);
    expect(col('pl1')).toBe(col('pl2')); // ramas en paralelo: misma columna, filas distintas
    expect(view.nodes.find((n) => n.id === 'pl1')!.row).not.toBe(view.nodes.find((n) => n.id === 'pl2')!.row);
    expect(col('nd5')).toBe(col('pl1') + 1);
    expect(col('pre')).toBeGreaterThan(col('nd5'));
    expect(col('out')).toBe(col('trim') + 1);
    expect(view.nodes.find((n) => n.id === 'nd5')!.label).toBe('Suma 1');
    expect(view.nodes.find((n) => n.id === 'ch2.in')!.label).toBe('Entrada de 2 Guitarra');
    expect(view.edges.find((e) => e.sidechain)).toMatchObject({ from: 'ch2.in', to: 'pl2' });
    expect(view.nodes.find((n) => n.id === 'pl2')!.badge).toBe('KEY ← 2 Guitarra');
    expect(describeEdges(view)).toContain('Entrada de 2 Guitarra → Compresor (key)');
  });

  it('un cable a un extremo que no existe se descarta y un ciclo no cuelga el cálculo', () => {
    const doc: StateDoc = sampleDoc();
    doc.channels!.ch1.routing = [
      { from: 'in', to: 'pl1' },
      { from: 'pl1', to: 'pl2' },
      { from: 'pl2', to: 'pl1' }, // ciclo de una sesión mal formada
      { from: 'in', to: 'pl99' }
    ];
    const view = projectChain(doc, 'ch1')!;
    expect(view.edges.some((e) => e.to === 'pl99')).toBe(false);
    for (const node of view.nodes) expect(Number.isFinite(node.column)).toBe(true);
  });

  it('latencias: sólo las que publica el motor, convertidas con su frecuencia de muestreo', () => {
    const doc = sampleDoc();
    doc.engine = { ...doc.engine, audio: { state: 'running', sampleRate: 48000 } };
    doc.plugins!.pl1.latencySamples = 96;
    doc.channels!.ch1.latencySamples = 240;
    const view = projectChain(doc, 'ch1')!;
    expect(view.nodes.find((n) => n.id === 'pl1')!.latencyMs).toBeCloseTo(2, 5);
    expect(view.nodes.find((n) => n.id === 'pl2')!.latencyMs).toBe(0);
    expect(view.totalLatencyMs).toBeCloseTo(5, 5);
    expect(formatLatency(2)).toBe('2,0 ms');
    expect(formatLatency(12.4)).toBe('12,4 ms');
    expect(formatLatency(0)).toBe('');
  });

  it('un plugin que falta se marca y un canal inexistente no tiene vista', () => {
    const view = projectChain(sampleDoc(), 'ch2')!;
    const missing = view.nodes.find((n) => n.id === 'pl3')!;
    expect(missing.missing).toBe(true);
    expect(missing.latencyMs).toBe(0);
    expect(projectChain(sampleDoc(), 'ch99')).toBeUndefined();
    expect(projectChain(null, 'ch1')).toBeUndefined();
  });

  it('la geometría deja cada nodo táctil (>= 56 px), sin solapes y con los cables en sus bordes', () => {
    const doc = sampleDoc();
    doc.channels!.ch1.routing = [
      { from: 'in', to: 'pl1' },
      { from: 'in', to: 'pl2' },
      { from: 'pl1', to: 'pre' },
      { from: 'pl2', to: 'pre' }
    ];
    const view = projectChain(doc, 'ch1')!;
    const geometry = chainGeometry(view);
    expect(NODE_HEIGHT).toBeGreaterThanOrEqual(56);
    const rects = Object.values(geometry.rects);
    expect(rects).toHaveLength(view.nodes.length);
    for (const rect of rects) {
      expect(rect.height).toBeGreaterThanOrEqual(56);
      expect(rect.x + rect.width).toBeLessThanOrEqual(geometry.width);
      expect(rect.y + rect.height).toBeLessThanOrEqual(geometry.height);
    }
    for (let i = 0; i < rects.length; i++) {
      for (let j = i + 1; j < rects.length; j++) {
        const a = rects[i];
        const b = rects[j];
        const overlap = a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height;
        expect(overlap).toBe(false);
      }
    }
    const first = geometry.edges[0];
    const from = geometry.rects[first.from];
    expect(first.path.startsWith(`M ${from.x + NODE_WIDTH} ${from.y + NODE_HEIGHT / 2}`)).toBe(true);
    expect(geometry.rects.in.x).toBe(CANVAS_PADDING);
    expect(geometry.rects.pl1.x).toBe(CANVAS_PADDING + NODE_WIDTH + COLUMN_GAP);
  });
});
