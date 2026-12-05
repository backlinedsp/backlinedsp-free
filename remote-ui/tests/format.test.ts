import { describe, expect, it } from 'vitest';
import { patchSummary } from '../src/lib/channels';
import { formatDbUnit, formatHz, formatMsValue, formatPercent } from '../src/lib/format';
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
