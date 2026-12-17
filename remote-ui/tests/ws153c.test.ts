// WS-153 (fase c): cortes de audio en el remoto. Lógica pura de `lib/cuts.ts` (rótulo «N cortes», aspecto del contador,
// «hace N s», «desde las HH:MM», desglose, último corte, consejo causa × dispositivo, historial no incluido), la proyección
// de `engine.audio.xruns` completa y con un motor anterior, y la lista común de consejos que lee también el escritorio
// (core/tests/fixtures/ws153-cuts-advice-parity.json). La hoja y el botón de la barra son Svelte sin pruebas de DOM en este
// proyecto: aquí se prueba todo lo que deciden (textos, aspecto, tamaños mínimos vía tokens) y `npm run check` los tipa.

import { readFileSync } from 'node:fs';
import { describe, expect, it } from 'vitest';
import { cutsSinceSuffix, cutsSummaryLine, projectDevice } from '../src/lib/channels';
import {
  EMPTY_CUTS,
  RECENT_MS,
  adviceFor,
  agoText,
  backendKindOf,
  clockOf,
  counterAccessibleName,
  counterLook,
  counterText,
  counterVisible,
  cutsView,
  dominantCause,
  durationText,
  emptyText,
  isMacBackend,
  lastAgeMs,
  lastDetailText,
  lastText,
  rankedCauses,
  resetDoneText,
  resetEnabled,
  sinceText,
  type AdviceContext,
  type BackendKind,
  type CutsView
} from '../src/lib/cuts';
import { engineLine } from '../src/lib/live';
import { audioStatusText, projectRack } from '../src/lib/projection';
import { RemoteStore } from '../src/lib/store';
import { sampleDoc } from './helpers';

const WALL = '2026-11-12T21:07:44.123+01:00';
const ctx: AdviceContext = { showMode: false, bufferSize: 128, bufferSizes: [64, 128, 256, 512], sampleRate: 48000 };

function view(parts: Partial<CutsView>): CutsView {
  const base = { ...EMPTY_CUTS, known: true, ...parts };
  base.total = parts.total ?? base.overload + base.late + base.driver;
  return base;
}

const joinedSteps = (item: { main: string; then: string[] }) => [item.main, ...item.then].join(' ');

const lastCut = {
  seq: 9,
  kind: 'late' as const,
  source: 'gap',
  valueMs: 23,
  periodMs: 5.333,
  msSinceStreamStart: 220_000,
  driverXruns: 0,
  atMs: 5_000,
  wallTimeMs: 1_000_000,
  wallTime: WALL
};

describe('rótulo y aspecto del contador (WS-153 c)', () => {
  it('dice «N cortes», nunca «xrun», con el singular y el tope visual', () => {
    expect(counterText(0)).toBe('0 cortes');
    expect(counterText(1)).toBe('1 corte');
    expect(counterText(3)).toBe('3 cortes');
    expect(counterText(5_000_000)).toBe('999999 cortes');
    expect(counterText(3)).not.toContain('xrun');
    expect(counterAccessibleName(3, false)).toBe('3 cortes de audio. Abrir el panel de cortes');
    expect(counterAccessibleName(1, true)).toBe('1 corte de audio. Cerrar el panel de cortes');
  });

  it('tiene tres aspectos: cero, antiguo (sin relleno) y reciente (con relleno), con el corte de los 60 s', () => {
    expect(counterLook(view({}), null)).toBe('zero');
    const some = view({ late: 3, last: lastCut });
    expect(counterLook(some, RECENT_MS - 1000)).toBe('recent'); // 59 s
    expect(counterLook(some, RECENT_MS + 1000)).toBe('old'); // 61 s
    expect(counterLook(some, null)).toBe('old'); // motor anterior: no hay último, nunca «reciente»
    // Un corte de arranque o una interrupción no cuentan y no ponen la insignia con relleno.
    expect(counterLook(view({ late: 3, last: { ...lastCut, kind: 'startup' } }), 1000)).toBe('old');
    expect(counterLook(view({ late: 3, last: { ...lastCut, kind: 'interruption' } }), 1000)).toBe('old');
  });

  it('el último corte se mide con el reloj del motor si lo hay y con la hora de pared si no', () => {
    const cuts = view({ late: 3, last: lastCut });
    expect(lastAgeMs(EMPTY_CUTS, 1, null)).toBeNull();
    expect(lastAgeMs(cuts, 1_030_000, null)).toBe(30_000); // hora de pared
    // pong a 8 000 ms del motor, visto hace 2 s en local: el motor está en 10 000 y el corte fue en 5 000
    expect(lastAgeMs(cuts, 102_000, { clockMs: 8_000, atMs: 100_000 })).toBe(5_000);
  });

  it('se pinta con el audio abierto o con cortes; con el audio cerrado y sin cortes no hay medida', () => {
    expect(counterVisible('running', 0)).toBe(true);
    expect(counterVisible('closed', 0)).toBe(false);
    expect(counterVisible('closed', 2)).toBe(true);
    expect(counterVisible(undefined, 0)).toBe(false);
  });
});

describe('tiempo y resumen', () => {
  it('«hace N s», «hace N min», «hace N h» y duraciones', () => {
    expect(agoText(12_000)).toBe('hace 12 s');
    expect(agoText(59_999)).toBe('hace 59 s');
    expect(agoText(60_000)).toBe('hace 1 min');
    expect(agoText(4 * 60_000 + 5000)).toBe('hace 4 min');
    expect(agoText(2 * 3600_000 + 59_000)).toBe('hace 2 h');
    expect(agoText(-5000)).toBe('hace 0 s');
    expect(durationText(45_000)).toBe('45 s');
    expect(durationText(220_000)).toBe('3 min 40 s');
    expect(durationText(180_000)).toBe('3 min');
    expect(durationText(2 * 3600_000 + 5 * 60_000)).toBe('2 h 5 min');
  });

  it('saca la hora de la hora local legible del motor', () => {
    expect(clockOf(WALL)).toBe('21:07');
    expect(clockOf(WALL, true)).toBe('21:07:44');
    expect(clockOf('21:04')).toBe('21:04');
    expect(clockOf('nada')).toBe('');
  });

  it('«desde» según el motivo y el estado vacío', () => {
    const at = (reason: 'open' | 'user' | 'deviceRestored') => ({ wallTimeMs: 0, wallTime: '2026-11-12T21:04:00.000+01:00', reason });
    expect(sinceText(at('open'))).toBe('desde que se abrió el audio, a las 21:04');
    expect(sinceText(at('user'))).toBe('desde que lo pusiste a cero, a las 21:04');
    expect(sinceText(at('deviceRestored'))).toBe('desde que volvió la interfaz de audio, a las 21:04');
    expect(emptyText(at('open'))).toBe('Sin cortes de audio desde las 21:04. Todo bien.');
    expect(emptyText(null)).toBe('Sin cortes de audio. Todo bien.');
    expect(resetDoneText('21:30')).toBe('Contador a cero · 21:30');
  });

  it('«Poner a cero» se atenúa cuando ya está a cero tras ponerlo a cero', () => {
    expect(resetEnabled(view({ late: 1 }))).toBe(true);
    expect(resetEnabled(view({}))).toBe(true); // a cero desde la apertura: se puede reiniciar
    expect(resetEnabled(view({ since: { wallTimeMs: 0, wallTime: WALL, reason: 'user' } }))).toBe(false);
    expect(resetEnabled({ ...EMPTY_CUTS, total: 4 })).toBe(true); // motor anterior
    expect(resetEnabled({ ...EMPTY_CUTS, total: 0 })).toBe(false);
  });
});

describe('causas y último corte', () => {
  it('la causa dominante, con empates a favor de overload y luego late', () => {
    expect(dominantCause(view({}))).toBeNull();
    expect(dominantCause(view({ overload: 2, late: 2, driver: 1 }))).toBe('overload');
    expect(dominantCause(view({ overload: 1, late: 2, driver: 2 }))).toBe('late');
    expect(dominantCause(view({ overload: 0, late: 1, driver: 3 }))).toBe('driver');
    expect(rankedCauses(view({ overload: 1, late: 3, driver: 3 }))).toEqual(['late', 'driver', 'overload']);
  });

  it('el último corte con tiempo, causa y ms; sin ms en driver; (no cuenta) en arranque', () => {
    expect(lastText(lastCut, 12_000, false)).toBe('Último: hace 12 s · Windows llamó tarde · 23 ms');
    expect(lastText(lastCut, 12_000, true)).toBe('Último: hace 12 s · El sistema llamó tarde · 23 ms');
    expect(lastText({ ...lastCut, kind: 'driver', valueMs: 0 }, 4 * 60_000, false)).toBe('Último: hace 4 min · La interfaz avisó de un corte');
    expect(lastText({ ...lastCut, kind: 'startup' }, 1000, false)).toBe('Último: hace 1 s · Al arrancar el audio · 23 ms (no cuenta)');
    // El búfer del momento del corte, en muestras y ms del mismo origen (la tasa del motor).
    expect(lastDetailText(lastCut, 48000)).toBe('Con un buffer de 256 muestras (5,3 ms); llevaba 3 min 40 s con el audio en marcha.');
    expect(lastDetailText(lastCut)).toBe('Con un buffer de 5,3 ms; llevaba 3 min 40 s con el audio en marcha.');
    expect(lastDetailText({ ...lastCut, periodMs: 0 })).toBe('');
  });

  it('el desglose resumido de Dispositivo lleva las tres causas y el «desde»', () => {
    const cuts = view({ overload: 1, late: 2, driver: 0, since: { wallTimeMs: 0, wallTime: WALL, reason: 'open' } });
    expect(cutsSummaryLine(cuts)).toBe('Sobrecarga 1 · Llamada tardía 2 · Interfaz 0');
    expect(cutsSinceSuffix(cuts)).toBe(' · desde las 21:07'); // M6: el «desde» va junto al número de la ficha
    expect(cutsSinceSuffix(EMPTY_CUTS)).toBe('');
    expect(cutsSummaryLine(EMPTY_CUTS)).toBe('');
  });
});

describe('consejo según la causa y el dispositivo', () => {
  const kinds: [string, BackendKind][] = [
    ['Windows Audio', 'windowsShared'],
    ['Windows Audio (Exclusive Mode)', 'windowsExclusive'],
    ['Windows Audio (Low Latency Mode)', 'windowsExclusive'],
    ['ASIO', 'asio'],
    ['DirectSound', 'directSound'],
    ['CoreAudio', 'coreAudio'],
    ['', 'unknown']
  ];

  it('deduce el tipo del nombre del backend', () => {
    for (const [name, kind] of kinds) expect(backendKindOf(name)).toBe(kind);
    expect(isMacBackend('CoreAudio')).toBe(true);
    expect(isMacBackend('ASIO')).toBe(false);
  });

  it('sin cortes no hace falta tocar nada; con menos de 3 pide observar', () => {
    expect(adviceFor(view({}), 'asio', ctx)).toMatchObject({ mode: 'nothing', text: 'No hace falta tocar nada.' });
    const few = adviceFor(view({ late: 2 }), 'asio', ctx);
    expect(few.mode).toBe('observe');
    expect(few.text).toContain('Pon a cero y sigue observando');
    expect(few.items).toEqual([]);
  });

  it('cada causa × dispositivo da su recomendación (12 combinaciones) y nunca «sube el búfer» en Windows Audio compartido', () => {
    for (const backend of ['windowsShared', 'windowsExclusive', 'asio', 'directSound'] as BackendKind[])
      for (const cause of ['overload', 'late', 'driver'] as const) {
        const cuts = view({ [cause]: 5 } as Partial<CutsView>);
        const advice = adviceFor(cuts, backend, ctx);
        expect(advice.mode).toBe('causes');
        expect(advice.items).toHaveLength(1);
        expect(advice.items[0].cause).toBe(cause);
        expect(advice.items[0].main.length).toBeGreaterThan(10);
        if (backend === 'windowsShared') {
          const all = [advice.items[0].main, ...advice.items[0].then].join(' ').toLowerCase();
          expect(all).not.toContain('sube el buffer');
          expect(all).not.toContain('subir el buffer');
          expect(advice.pointsToDevice).toBe(false);
        }
      }
  });

  it('subir el búfer lleva su consecuencia en latencia y, con SHOW, avisa de que no se puede ahora', () => {
    const advice = adviceFor(view({ overload: 5 }), 'asio', { ...ctx, showMode: true });
    expect(advice.items[0].main).toBe(
      'Sube el buffer un escalón en Canales › Dispositivo (de 128 a 256 muestras; de 2,7 ms a 5,3 ms de latencia). Con SHOW activo no puedes cambiarlo; hazlo en el descanso.'
    );
    expect(advice.pointsToDevice).toBe(true);
    expect(adviceFor(view({ overload: 5 }), 'asio', { ...ctx, bufferSizes: [] }).items[0].main).toBe('Sube el buffer un escalón en Canales › Dispositivo.');
  });

  it('con una causa dominante de menos del 60 % añade la siguiente', () => {
    const mixed = adviceFor(view({ overload: 3, late: 2, driver: 1 }), 'windowsExclusive', ctx);
    expect(mixed.items.map((item) => item.cause)).toEqual(['overload', 'late']);
    // Justo el 60 % ya es una dominante clara.
    expect(adviceFor(view({ overload: 3, late: 2, driver: 0 }), 'windowsExclusive', ctx).items.map((item) => item.cause)).toEqual(['overload']);
    const clear = adviceFor(view({ overload: 8, late: 1, driver: 0 }), 'windowsExclusive', ctx);
    expect(clear.items.map((item) => item.cause)).toEqual(['overload']);
  });

  it('con un dispositivo desconocido no aconseja subir el búfer: manda a revisar Dispositivo', () => {
    const advice = adviceFor(view({ overload: 5 }), 'unknown', ctx);
    expect(joinedSteps(advice.items[0])).not.toContain('buffer');
    expect(advice.items[0].then).toEqual(['Revisa el dispositivo en Canales › Dispositivo.']);
    expect(advice.pointsToDevice).toBe(true);
  });

  it('coincide con la lista común que lee también el escritorio', () => {
    const fixture = JSON.parse(readFileSync(new URL('../../core/tests/fixtures/ws153-cuts-advice-parity.json', import.meta.url), 'utf8')) as {
      cases: {
        name: string;
        backend: string;
        counts: { overload: number; late: number; driver: number };
        showMode: boolean;
        bufferSize: number;
        bufferSizes: number[];
        sampleRate: number;
        expect: { mode: string; text: string; items: { cause: string; main: string; then: string[] }[]; pointsToDevice: boolean };
      }[];
    };
    expect(fixture.cases.length).toBeGreaterThanOrEqual(20);
    for (const c of fixture.cases) {
      const advice = adviceFor(view(c.counts), backendKindOf(c.backend), {
        showMode: c.showMode,
        bufferSize: c.bufferSize,
        bufferSizes: c.bufferSizes,
        sampleRate: c.sampleRate
      });
      expect({ name: c.name, mode: advice.mode, text: advice.text, items: advice.items, pointsToDevice: advice.pointsToDevice }).toEqual({
        name: c.name,
        ...c.expect
      });
    }
  });
});

describe('la hoja de cortes no tapa la barra superior (B2, rehecho en WS-179)', () => {
  const read = (file: string) => readFileSync(new URL(`../src/components/${file}`, import.meta.url), 'utf8');

  it('la hoja no es una capa fija ni lleva velo: vive dentro del contenido y la barra queda libre', () => {
    const bar = read('TopBar.svelte');
    const sheet = read('CortesSheet.svelte');
    expect(sheet).not.toMatch(/position:\s*fixed/);
    expect(sheet).not.toContain('scrim');
    expect(sheet).toMatch(/position:\s*absolute/);
    // El botón de la barra y los controles de PÁNICO, SHOW y cues están en la barra, no en la hoja.
    for (const label of ['class="panic"', 'class="show"', "aria-label={t('remote.cue.prev')}", "aria-label={t('remote.cue.next')}"]) {
      expect(bar).toContain(label);
      expect(sheet).not.toContain(label);
    }
  });
});

describe('proyección de engine.audio.xruns', () => {
  const full = {
    state: 'running',
    backend: 'ASIO',
    sampleRate: 48000,
    bufferSize: 128,
    cpuLoad: 0.1,
    driverXruns: 9,
    overruns: 9,
    callbackGaps: 9,
    xruns: {
      total: 4,
      overload: 1,
      late: 2,
      driver: 1,
      startup: 3,
      interruptions: 1,
      since: { atMs: 100, wallTimeMs: 1_700_000_000_000, wallTime: '2026-11-12T21:04:00.000+01:00', reason: 'user' },
      last: { seq: 7, type: 'cut', kind: 'late', source: 'gap', valueMs: 23.4, periodMs: 5.333, msSinceStreamStart: null, driverXruns: 0, atMs: 5000, wallTimeMs: 1_700_000_100_000, wallTime: '2026-11-12T21:05:40.000+01:00' },
      lastSeq: 7
    }
  };

  it('trae el desglose, el desde, el último y el backend', () => {
    const doc = sampleDoc();
    doc.engine!.audio = full;
    const audio = projectRack(doc).audio!;
    expect(audio.xruns).toBe(4);
    expect(audio.backend).toBe('ASIO');
    expect(audio.cuts).toMatchObject({ known: true, total: 4, overload: 1, late: 2, driver: 1, startup: 3, interruptions: 1, lastSeq: 7 });
    expect(audio.cuts.since).toEqual({ wallTimeMs: 1_700_000_000_000, wallTime: '2026-11-12T21:04:00.000+01:00', reason: 'user' });
    expect(audio.cuts.last).toMatchObject({ seq: 7, kind: 'late', valueMs: 23.4, msSinceStreamStart: -1, atMs: 5000 });
    expect(projectDevice(doc)?.cuts.total).toBe(4);
  });

  it('trae los búferes del dispositivo y el consejo dice «de X a Y muestras» (M7)', () => {
    const doc = sampleDoc();
    doc.engine!.audio = { ...full, device: { bufferSizes: [64, 128, 256, 512] } };
    const audio = projectRack(doc).audio!;
    expect(audio.bufferSizes).toEqual([64, 128, 256, 512]);
    const advice = adviceFor(view({ overload: 5 }), 'asio', { showMode: false, bufferSize: audio.bufferSize, bufferSizes: audio.bufferSizes, sampleRate: audio.sampleRate });
    expect(advice.items[0].main).toContain('de 128 a 256 muestras; de 2,7 ms a 5,3 ms de latencia');
    // Sin lista de búferes el texto queda sin cifras, a propósito (no se inventa un escalón).
    const bare = sampleDoc();
    bare.engine!.audio = { ...full };
    const none = projectRack(bare).audio!;
    expect(none.bufferSizes).toEqual([]);
    expect(adviceFor(view({ overload: 5 }), 'asio', { showMode: false, bufferSize: none.bufferSize, bufferSizes: none.bufferSizes, sampleRate: none.sampleRate }).items[0].main).toBe(
      'Sube el buffer un escalón en Canales › Dispositivo.'
    );
  });

  it('con un motor anterior sólo hay total y no se inventa nada', () => {
    const doc = sampleDoc();
    doc.engine!.audio = { state: 'running', sampleRate: 48000, bufferSize: 64, driverXruns: 1, overruns: 2, callbackGaps: 3 };
    const audio = projectRack(doc).audio!;
    expect(audio.cuts).toEqual({ ...EMPTY_CUTS, total: 5 });
    expect(audio.cuts.known).toBe(false);
  });

  it('entradas ilegibles no rompen: un último de otro tipo se ignora', () => {
    const cuts = cutsView({ xruns: { total: 1, overload: 1, last: { type: 'reset', seq: 3 }, since: 'x' } }, 1);
    expect(cuts.known).toBe(true);
    expect(cuts.last).toBeNull();
    expect(cuts.since).toBeNull();
  });
});

describe('textos de la barra y de Directo', () => {
  it('la línea de Directo dice «N cortes» y el estado de audio no menciona xruns', () => {
    const doc = sampleDoc();
    doc.engine!.audio = { state: 'running', sampleRate: 48000, bufferSize: 64, cpuLoad: 0.234, xruns: { total: 2, overload: 2, late: 0, driver: 0, startup: 0, interruptions: 0, since: null, last: null, lastSeq: 2 } };
    const rack = projectRack(doc);
    expect(engineLine(rack, audioStatusText(rack.audio))).toBe('En marcha · 48 kHz · 64 · CPU 23 % · 2 cortes');
    expect(audioStatusText(rack.audio)).not.toContain('xrun');
  });
});

describe('Poner a cero (audio.resetXruns)', () => {
  it('el store manda la orden y vale con SHOW', async () => {
    const sent: { type: string; data: unknown }[] = [];
    const store = new RemoteStore({});
    (store as unknown as { connection: unknown }).connection = {
      request: async (type: string, data: unknown) => {
        sent.push({ type, data });
        return { ok: true, revision: 1, data: { applied: true } };
      }
    };
    expect(store.isLocked('audio.resetXruns')).toBe(false);
    const result = await store.resetXruns();
    expect(result?.ok).toBe(true);
    expect(sent).toEqual([{ type: 'audio.resetXruns', data: {} }]);
  });
});
