// WS-082: familias y glifos, heurística de parámetros clave (casos copiados de Ws074Tests.cpp), disposición de la tira
// (tabla de topes de Ws073Tests.cpp) y proyección de tarjetas.
import { describe, expect, it } from 'vitest';
import { cardMeta, cardStateOf, cardView, channelCards, miniPanelParams, moreSummary, paramIsBipolar } from '../src/lib/cards';
import { layoutFor } from '../src/lib/design';
import { glyphText, pluginFamily } from '../src/lib/family';
import { chooseKeyParams, paramIsBoolean, type KeyCandidate } from '../src/lib/keyParams';
import { originText, projectPlugin } from '../src/lib/projection';
import { paramTolerance } from '../src/lib/snapshotDiff';
import { cardCapacity, cardZoneHeight, layoutStrip, miniPanelColumns, miniPanelHeight } from '../src/lib/stripLayout';
import { sampleDoc } from './helpers';

describe('familia y glifo', () => {
  it('la categoría decide la familia (VST3 y rasgos CLAP)', () => {
    expect(pluginFamily('Fx|Dynamics', 'X')).toBe('dynamics');
    expect(pluginFamily('Fx|EQ', 'X')).toBe('eqFilter');
    expect(pluginFamily('audio-effect;reverb', 'X')).toBe('reverb');
    expect(pluginFamily('Fx|Modulation', 'X')).toBe('delayMod');
    expect(pluginFamily('Fx|Distortion', 'X')).toBe('saturation');
    expect(pluginFamily('Fx|Pitch Shift', 'X')).toBe('pitch');
    expect(pluginFamily('Fx|Analyzer', 'X')).toBe('utility');
    expect(pluginFamily('Instrument|Synth', 'Comp')).toBe('other');
  });

  it('sin categoría útil decide el nombre (AU y vacías)', () => {
    expect(pluginFamily('', 'Vintage Compressor')).toBe('dynamics');
    expect(pluginFamily('audio-effect', 'Pro-Q 4 EQ')).toBe('eqFilter');
    expect(pluginFamily('', 'Big Hall Verb')).toBe('reverb');
    expect(pluginFamily('', 'Echo Boy')).toBe('delayMod');
    expect(pluginFamily('', 'Tape Machine')).toBe('saturation');
    expect(pluginFamily('', 'Auto-Tune')).toBe('pitch');
    expect(pluginFamily('', 'Loudness Meter')).toBe('utility');
    expect(pluginFamily('', 'Zzz')).toBe('other');
  });

  it('glyphText: ejemplos del diseño', () => {
    expect(glyphText('Pro-Q 4', '')).toBe('PQ');
    expect(glyphText('TDR Nova', '')).toBe('TN');
    expect(glyphText('Comp', '')).toBe('CO');
    expect(glyphText('FabFilter Pro-Q 4', 'FabFilter')).toBe('PQ');
    expect(glyphText('Reverb VST3 (stereo)', '')).toBe('RE');
    expect(glyphText('123', '')).toBe('?');
  });
});

function P(id: number, name: string, over: Partial<KeyCandidate> = {}): KeyCandidate {
  return { id: String(id), name, hidden: false, readOnly: false, bypass: false, automatable: true, steps: 0, ...over };
}
const ids = (list: string[]) => list.map(Number);

describe('heurística de parámetros clave (paridad con KeyParamsLogic.cpp)', () => {
  it('compresor en inglés: umbral, ratio, ataque, liberación, make-up y mezcla', () => {
    const params = [
      P(1, 'Mix'),
      P(2, 'Release'),
      P(3, 'Makeup Gain'),
      P(4, 'Attack'),
      P(5, 'Ratio'),
      P(6, 'Threshold'),
      P(7, 'Bypass', { bypass: true }),
      P(8, 'Knee'),
      P(9, 'Lookahead')
    ];
    expect(ids(chooseKeyParams(params, 8))).toEqual([6, 5, 4, 2, 3, 1]);
    expect(ids(chooseKeyParams(params, 4))).toEqual([6, 5, 4, 2]);
  });

  it('compresor en español con tildes y mayúsculas', () => {
    const params = [P(1, 'UMBRAL'), P(2, 'Relación'), P(3, 'Ataque'), P(4, 'Liberación'), P(5, 'Ganancia de salida'), P(6, 'Mezcla')];
    expect(ids(chooseKeyParams(params, 8))).toEqual([1, 2, 3, 4, 5, 6]);
  });

  it('ecualizador sin el grupo de banda', () => {
    const params = [P(1, 'Banda 1|Frecuencia'), P(2, 'Banda 1|Ganancia'), P(3, 'Banda 1|Q'), P(4, 'Banda 2|Frecuencia'), P(5, 'Banda 2|Ganancia'), P(6, 'Low Cut')];
    expect(ids(chooseKeyParams(params))).toEqual([6, 2, 1, 3]);
    expect(ids(chooseKeyParams([P(10, 'HPF'), P(11, 'Band 1 Freq'), P(12, 'Band 1 Gain'), P(13, 'Band 1 Q')]))).toEqual([10, 12, 11, 13]);
  });

  it('reverb y delay', () => {
    expect(ids(chooseKeyParams([P(1, 'Damping'), P(2, 'Width'), P(3, 'Mix'), P(4, 'Pre-Delay'), P(5, 'Decay'), P(6, 'Room Size')]))).toEqual([6, 5, 4, 3]);
    expect(ids(chooseKeyParams([P(1, 'Mezcla'), P(2, 'Pre-retardo'), P(3, 'Decaimiento'), P(4, 'Tamaño de sala')]))).toEqual([4, 3, 2, 1]);
    expect(ids(chooseKeyParams([P(1, 'Tone'), P(2, 'Feedback'), P(3, 'Mix'), P(4, 'Time'), P(5, 'Width')]))).toEqual([4, 2, 3, 1]);
  });

  it('genérico: entrada, salida, drive y mezcla; CamelCase se parte', () => {
    expect(ids(chooseKeyParams([P(1, 'Tone'), P(2, 'Dry/Wet'), P(3, 'Drive'), P(4, 'Output'), P(5, 'Input')]))).toEqual([5, 4, 3, 2]);
    expect(ids(chooseKeyParams([P(1, 'Tone'), P(2, 'OutputGain'), P(3, 'InputGain')]))).toEqual([3, 2, 1]);
  });

  it('excluye ocultos, de sólo lectura y el bypass del host', () => {
    const params = [P(1, 'Power', { bypass: true }), P(2, 'Bypass'), P(3, 'Drive', { hidden: true }), P(4, 'Gain Reduction', { readOnly: true, automatable: false }), P(5, 'Tone'), P(6, 'Color')];
    expect(ids(chooseKeyParams(params))).toEqual([5, 6]);
  });

  it('relleno con automatizables no booleanos y mínimo de dos', () => {
    const params = [P(1, 'Activo', { steps: 2 }), P(2, 'A'), P(3, 'B'), P(4, 'C'), P(5, 'D'), P(6, 'E')];
    expect(ids(chooseKeyParams(params))).toEqual([2, 3, 4, 5]);
    expect(ids(chooseKeyParams([P(1, 'Uno', { steps: 2 }), P(2, 'Dos', { steps: 2 }), P(3, 'Tres', { steps: 2 })]))).toEqual([1, 2]);
    expect(ids(chooseKeyParams([P(1, 'Solo')]))).toEqual([1]);
    expect(chooseKeyParams([])).toEqual([]);
  });

  it('nunca más del máximo pedido ni de ocho', () => {
    const params = [P(1, 'Threshold'), P(2, 'Ratio'), P(3, 'Attack'), P(4, 'Release'), P(5, 'Gain'), P(6, 'Mix'), P(7, 'Input'), P(8, 'Output'), P(9, 'Drive')];
    expect(chooseKeyParams(params, 8)).toHaveLength(8);
    expect(chooseKeyParams(params, 3)).toHaveLength(3);
    expect(chooseKeyParams(params, 100)).toHaveLength(8);
    expect(chooseKeyParams(params, 0)).toEqual([]);
    expect(chooseKeyParams(Array.from({ length: 30 }, (_, i) => P(i + 1, `Param ${i + 1}`)))).toHaveLength(4);
  });
});

// ADR-0010, anexo C: Hc, llenas/compactas en Normal y Táctil y k del mini-panel.
const TABLE = [
  { hc: 640, nFull: 4, nCompact: 5, nK: 0, tFull: -1, tCompact: -1, tK: -1 },
  { hc: 690, nFull: 4, nCompact: 5, nK: 4, tFull: 2, tCompact: 3, tK: 0 },
  { hc: 720, nFull: 5, nCompact: 6, nK: 2, tFull: 3, tCompact: 4, tK: 0 },
  { hc: 786, nFull: 5, nCompact: 7, nK: 6, tFull: 4, tCompact: 4, tK: 2 },
  { hc: 848, nFull: 6, nCompact: 8, nK: 8, tFull: 4, tCompact: 5, tK: 4 },
  { hc: 1002, nFull: 8, nCompact: 10, nK: 8, tFull: 6, tCompact: 7, tK: 8 },
  { hc: 1362, nFull: 13, nCompact: 17, nK: 8, tFull: 10, tCompact: 12, tK: 8 }
];

function maxK(density: 'normal' | 'touch', hc: number, width: number): number {
  const items = Array.from({ length: 10 }, () => ({}));
  return layoutStrip(layoutFor(density), { clientHeight: hc, cardWidth: width, items, openIndex: 0, profileParams: 8 }).panelParams;
}

describe('disposición de la tira (paridad con StripLayout.cpp)', () => {
  it('topes de tarjetas llenas y compactas de la tabla del ADR', () => {
    const normal = layoutFor('normal');
    const touch = layoutFor('touch');
    for (const row of TABLE) {
      const zn = cardZoneHeight(normal, row.hc);
      expect(cardCapacity(normal, zn, 'full'), `N ${row.hc}`).toBe(row.nFull);
      expect(cardCapacity(normal, zn, 'compact'), `N ${row.hc}`).toBe(row.nCompact);
      if (row.tFull >= 0) {
        const zt = cardZoneHeight(touch, row.hc);
        expect(cardCapacity(touch, zt, 'full'), `T ${row.hc}`).toBe(row.tFull);
        expect(cardCapacity(touch, zt, 'compact'), `T ${row.hc}`).toBe(row.tCompact);
      }
    }
  });

  it('parámetros del mini-panel (k) de la tabla del ADR', () => {
    for (const row of TABLE) {
      const width = row.hc === 640 ? 206 : row.hc === 720 ? 245 : 430;
      expect(maxK('normal', row.hc, width), `N ${row.hc}`).toBe(row.nK);
      if (row.tFull >= 0) expect(maxK('touch', row.hc, row.hc === 720 ? 229 : 414), `T ${row.hc}`).toBe(row.tK);
    }
  });

  it('todas llenas, luego todas compactas y luego compactas más +N', () => {
    const m = layoutFor('normal');
    const run = (count: number) => layoutStrip(m, { clientHeight: 690, cardWidth: 300, items: Array.from({ length: count }, () => ({})) });
    expect(run(4)).toMatchObject({ form: 'full', hidden: 0, addTarget: false });
    expect(run(5)).toMatchObject({ form: 'compact', hidden: 0 });
    const many = run(7);
    expect(many.form).toBe('compact');
    expect(many.visible).toHaveLength(4);
    expect(many.hidden).toBe(3);
    expect(many.usedHeight).toBeLessThanOrEqual(many.cardZone);
    expect(run(0).addTarget).toBe(true);
  });

  it('abrir un panel no cambia F ni Z, y sin sitio el toque abre la pantalla de plugin', () => {
    const m = layoutFor('normal');
    const items = Array.from({ length: 3 }, () => ({}));
    const closed = layoutStrip(m, { clientHeight: 786, cardWidth: 300, items });
    const open = layoutStrip(m, { clientHeight: 786, cardWidth: 300, items, openIndex: 1, profileParams: 4 });
    expect([open.fader, open.cardZone]).toEqual([closed.fader, closed.cardZone]);
    expect(open.panelParams).toBe(4);
    expect(open.visible).toContain(1);
    expect(layoutStrip(m, { clientHeight: 640, cardWidth: 206, items, openIndex: 0, profileParams: 8 }).panelParams).toBe(0);
  });

  it('SHOW quita la zona «Añadir» y +N abre la pantalla de plugin', () => {
    const m = layoutFor('normal');
    const base = { clientHeight: 1002, cardWidth: 300, items: [{}] };
    expect(layoutStrip(m, base).addTarget).toBe(true);
    const show = layoutStrip(m, { ...base, showMode: true });
    expect(show.addTarget).toBe(false);
    expect(show.moreOpensScreen).toBe(true);
  });

  it('los fijados se quedan visibles y la tarjeta abierta tiene prioridad', () => {
    const m = layoutFor('normal');
    const items = Array.from({ length: 8 }, (_, i) => ({ pinned: i === 6 }));
    const layout = layoutStrip(m, { clientHeight: 690, cardWidth: 300, items, openIndex: 7, profileParams: 0 });
    expect(layout.visible).toContain(6);
    expect(layout.visible).toContain(7);
  });

  it('columnas y alto del mini-panel siguen paramMin y la fórmula', () => {
    const m = layoutFor('normal');
    expect(miniPanelColumns(m, 2 * 6 + 2 * 120 + 8)).toBe(2);
    expect(miniPanelColumns(m, 2 * 6 + 2 * 120 + 7)).toBe(1);
    expect(miniPanelHeight(m, 4, 2)).toBe(1 + 6 + 3 * 44 + 2 * 4 + 6);
    expect(miniPanelHeight(m, 8, 1)).toBe(1 + 6 + 9 * 44 + 8 * 4 + 6);
  });
});

describe('proyección de tarjetas', () => {
  const catalog = [
    { format: 'VST3', uid: 'u', name: 'Pro-Q 3', vendor: 'FabFilter', version: '', category: 'Fx|EQ', numInputs: 2, numOutputs: 2, hasEditor: true, isInstrument: false, acceptsMidi: false, sidechainChannels: 0, latencySamples48k: 0, latencyVariesWithBuffer: false, thumbnail: null }
  ];

  it('estado, familia y glifo salen del documento y del catálogo', () => {
    const doc = sampleDoc();
    doc.plugins!.pl1.ref!.uid = 'u';
    doc.plugins!.pl1.instance = 'ready';
    doc.plugins!.pl1.latencySamples = 96;
    const card = cardView(doc, 'pl1', catalog);
    expect(card).toMatchObject({ family: 'eqFilter', glyph: 'PQ', state: 'active', vendor: 'FabFilter', format: 'VST3' });
    expect(card.latencyMs).toBeCloseTo(2, 5);
    expect(cardView(doc, 'pl2', catalog).state).toBe('bypass');
    expect(cardView(doc, 'pl3', catalog)).toMatchObject({ state: 'inactive', reason: 'Falta el plugin', latencyMs: null });
    expect(cardStateOf({ missing: true })).toBe('failed');
  });

  it('precedencia de estados', () => {
    expect(cardStateOf({ active: false })).toBe('inactive');
    expect(cardStateOf({ instance: 'none' })).toBe('inactive');
    expect(cardStateOf({ instance: 'loadFailed' })).toBe('failed');
    expect(cardStateOf({ instance: 'loading' })).toBe('loading');
    expect(cardStateOf({ bypass: true })).toBe('bypass');
    expect(cardStateOf({})).toBe('active');
  });

  it('meta: formato · latencia · fabricante, con posición si hay ocultos', () => {
    const card = cardView(sampleDoc(), 'pl1', null);
    expect(cardMeta(card, { showFormat: true, showVendor: true })).toBe('VST3 · 0,0 ms · FabFilter');
    expect(cardMeta(card, { showFormat: true, showVendor: false, position: 3 })).toBe('3 · VST3 · 0,0 ms');
    expect(cardMeta(card, { showFormat: false, showVendor: false })).toBe('0,0 ms');
  });

  it('las tarjetas de un canal siguen el orden de la cadena', () => {
    expect(channelCards(sampleDoc(), 'ch1', null).map((c) => c.id)).toEqual(['pl1', 'pl2']);
    expect(channelCards(null, 'ch1', null)).toEqual([]);
  });

  it('el resumen de «+N más» cuenta bypass y fallos y lista posiciones', () => {
    const doc = sampleDoc();
    doc.plugins!.pl3.active = true;
    const hidden = ['pl1', 'pl2', 'pl3'].map((id, i) => ({ card: cardView(doc, id, null), position: i + 4 }));
    expect(moreSummary(hidden)).toEqual({ title: '+3 más', bypass: 1, failed: 1, positions: '4, 5, 6' });
  });

  it('el mini-panel salta ocultos y bypass y respeta k', () => {
    const plugin = projectPlugin(sampleDoc(), 'pl1')!;
    expect(plugin.allParams).toHaveLength(3);
    expect(plugin.params.map((p) => p.id)).toEqual(['10', '12']);
    expect(miniPanelParams(plugin, 8).map((p) => p.id)).toEqual(['10', '12']);
    expect(miniPanelParams(plugin, 1)).toHaveLength(1);
  });

  it('origen de la tira y parámetros bipolares', () => {
    expect(originText({ bus: false, inputs: [1] })).toBe('Ent 1');
    expect(originText({ bus: false, inputs: [1, 2] })).toBe('Ent 1-2');
    expect(originText({ bus: false, inputs: [1, 3] })).toBe('Ent 1, 3');
    expect(originText({ bus: true, inputs: [] })).toBe('Envíos');
    expect(paramIsBipolar({ name: 'Mix|Pan' })).toBe(true);
    expect(paramIsBipolar({ name: 'Gain' })).toBe(false);
  });
});

describe('interruptores en la heurística de claves (WS-096, paridad con Ws096LogicTests.cpp)', () => {
  it('interruptor por flag boolean o por dos valores; una lista con discrete no lo es', () => {
    expect(paramIsBoolean({ steps: 2 })).toBe(true);
    expect(paramIsBoolean({ steps: 2, boolean: true, discrete: true })).toBe(true);
    expect(paramIsBoolean({ steps: 0, boolean: true })).toBe(true);
    expect(paramIsBoolean({ steps: 2, discrete: true })).toBe(false);
    expect(paramIsBoolean({ steps: 3 })).toBe(false);
    expect(paramIsBoolean({ steps: 1 })).toBe(false);
    expect(paramIsBoolean({ steps: 0 })).toBe(false);
  });

  it('el relleno estricto salta los interruptores y el mínimo de dos los admite', () => {
    const params = [
      P(1, 'Activo', { steps: 2 }),
      P(2, 'Enabled', { steps: 2, boolean: true, discrete: true }),
      P(3, 'Tono'),
      P(4, 'Color'),
      P(5, 'Cuerpo'),
      P(6, 'Aire'),
      P(7, 'Brillo')
    ];
    expect(ids(chooseKeyParams(params))).toEqual([3, 4, 5, 6]);
    expect(ids(chooseKeyParams([P(1, 'Modo', { steps: 2, discrete: true }), P(2, 'A'), P(3, 'B'), P(4, 'C')]))[0]).toBe(1);
    expect(ids(chooseKeyParams([P(1, 'Activo', { steps: 2 }), P(2, 'Otro', { steps: 2 }), P(3, 'Solo')]))).toEqual([3, 1]);
  });

  it('tolerancia discreta con 2, 3 y 10 valores', () => {
    expect(paramTolerance(0)).toBeCloseTo(0.005, 6);
    expect(paramTolerance(2)).toBeCloseTo(0.5, 6);
    expect(paramTolerance(3)).toBeCloseTo(0.25, 6);
    expect(paramTolerance(10)).toBeCloseTo(0.5 / 9, 6);
  });

  it('el remoto proyecta los flags boolean y discrete del documento', () => {
    const doc = {
      plugins: {
        pl1: {
          label: 'T',
          paramOrder: ['1', '2'],
          params: {
            '1': { name: 'Enabled', value: 1, steps: 2, flags: ['automatable', 'discrete', 'boolean'] },
            '2': { name: 'Mode', value: 0, steps: 3, flags: ['automatable', 'discrete'] }
          }
        }
      }
    } as never;
    const plugin = projectPlugin(doc, 'pl1')!;
    const [enabled, mode] = plugin.allParams;
    expect(enabled.boolean && enabled.discrete).toBe(true);
    expect(mode.boolean).toBe(false);
    expect(mode.discrete).toBe(true);
  });
});
