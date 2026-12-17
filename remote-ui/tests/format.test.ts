import { afterEach, describe, expect, it } from 'vitest';
import { patchSummary } from '../src/lib/channels';
import {
  formatDbUnit,
  formatHz,
  formatMsValue,
  formatNumber,
  formatPercent,
  formatSampleRate,
  parseNumber,
  setNumberLanguage
} from '../src/lib/format';
import { formatDb, originText } from '../src/lib/projection';

// WS-140: los mismos textos que `core/ui/tests/Ws140Tests.cpp` (CA2) y la misma convención Ent/Sal (CA3).
describe('formato único de números', () => {
  it('dB: coma decimal, menos U+2212, «+» en positivos, −∞ en silencio', () => {
    expect(formatDbUnit(-3.04)).toBe('−3,0 dB');
    expect(formatDbUnit(-0.04)).toBe('+0,0 dB'); // nunca «−0,0»
    expect(formatDbUnit(0)).toBe('+0,0 dB');
    expect(formatDbUnit(0.04)).toBe('+0,0 dB');
    expect(formatDbUnit(1.5)).toBe('+1,5 dB');
    expect(formatDbUnit(-60)).toBe('−∞ dB');
    expect(formatDbUnit(Number.NaN)).toBe('−∞ dB');
    expect(formatDb(-3.04)).toBe(formatDbUnit(-3.04));
  });

  it('Hz, ms y %', () => {
    expect(formatHz(3100)).toBe('3,10 kHz');
    expect(formatHz(112)).toBe('112 Hz');
    expect(formatMsValue(2.7)).toBe('2,7 ms');
    expect(formatPercent(0.5)).toBe('50 %');
  });

  it('Ent/Sal en la tira y en Canales', () => {
    expect(originText({ bus: false, inputs: [1] })).toBe('Ent 1');
    expect(patchSummary({ bus: false, inputs: [1], outputs: [1] })).toBe('Ent 1 · Sal 1');
  });
});

describe('políticas de WS-140 (latencias con un decimal, kHz, borde de Hz)', () => {
  it('latencias en ms siempre con un decimal', async () => {
    const { formatMs } = await import('../src/lib/library');
    const { formatLatency } = await import('../src/lib/chain');
    expect(formatMs(0)).toBe('0,0 ms');
    expect(formatMs(2)).toBe('2,0 ms');
    expect(formatMs(2.7)).toBe('2,7 ms');
    expect(formatMs(120.4)).toBe('120,4 ms');
    expect(formatLatency(2)).toBe('2,0 ms');
    expect(formatLatency(12)).toBe('12,0 ms');
  });
  it('tasa de muestreo sin ceros sobrantes y borde de Hz', async () => {
    const { formatSampleRate } = await import('../src/lib/format');
    expect(formatSampleRate(48000)).toBe('48 kHz');
    expect(formatSampleRate(44100)).toBe('44,1 kHz');
    expect(formatHz(999.7)).toBe('1,00 kHz');
    expect(formatHz(999.4)).toBe('999 Hz');
    expect(formatHz(1000)).toBe('1,00 kHz');
  });
});

// WS-297 (c): números por idioma y número escrito con coma o punto (espejo de `core/ui/tests/Ws297Tests.cpp`).
describe('números por idioma', () => {
  afterEach(() => setNumberLanguage('es'));

  it('en: punto y «50%»; de y fr: coma y «50 %»; pt-BR e it: coma y «50%»', () => {
    setNumberLanguage('en');
    expect([formatDbUnit(-3.04), formatHz(3100), formatMsValue(2.7), formatPercent(0.5)]).toEqual([
      '−3.0 dB',
      '3.10 kHz',
      '2.7 ms',
      '50%'
    ]);
    expect(formatSampleRate(44100)).toBe('44.1 kHz');
    expect(formatSampleRate(48000)).toBe('48 kHz');
    expect(formatNumber(-0.04)).toBe('0.0');
    for (const code of ['de', 'fr']) {
      setNumberLanguage(code);
      expect([formatDbUnit(1.5), formatPercent(0.5), formatSampleRate(44100)]).toEqual(['+1,5 dB', '50 %', '44,1 kHz']);
    }
    for (const code of ['pt-BR', 'it']) {
      setNumberLanguage(code);
      expect([formatDbUnit(1.5), formatPercent(0.5), formatSampleRate(44100)]).toEqual(['+1,5 dB', '50%', '44,1 kHz']);
    }
  });

  it('es no cambia sin llamar a setNumberLanguage', () => {
    expect([formatDbUnit(-3.04), formatPercent(0.5), formatSampleRate(44100)]).toEqual(['−3,0 dB', '50 %', '44,1 kHz']);
  });

  it('parseNumber acepta coma o punto en cualquier idioma', () => {
    for (const code of ['es', 'en', 'de', 'pt-BR']) {
      setNumberLanguage(code);
      expect(parseNumber('-3,5')).toBe(-3.5);
      expect(parseNumber('-3.5')).toBe(-3.5);
      expect(parseNumber('+1,25')).toBe(1.25);
      expect(parseNumber('−3,5 dB')).toBe(-3.5);
      expect(parseNumber(' 50 %')).toBe(50);
      expect(parseNumber('44.1 kHz')).toBe(44.1);
      expect(parseNumber('12')).toBe(12);
      expect(parseNumber('')).toBeNull();
      expect(parseNumber('abc')).toBeNull();
      expect(parseNumber('1,2,3')).toBeNull();
      expect(parseNumber('−∞')).toBeNull();
    }
  });
});
