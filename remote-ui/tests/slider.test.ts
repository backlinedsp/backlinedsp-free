import { describe, expect, it } from 'vitest';
import { GRAB_RADIUS, THUMB_SIZE, fractionOf, grabOffsetFor, snapToStep, thumbCenter, valueAfterKey, valueAtPointer } from '../src/lib/slider';

const unit = { min: 0, max: 1, step: 0.001 };
const trim = { min: -60, max: 6, step: 0.1 };

describe('deslizador táctil', () => {
  it('ajusta al escalón más cercano sin error de coma flotante y respeta los límites', () => {
    expect(snapToStep(0.12345, unit)).toBe(0.123);
    expect(snapToStep(-3.14, trim)).toBe(-3.1);
    expect(snapToStep(99, trim)).toBe(6);
    expect(snapToStep(-99, trim)).toBe(-60);
    expect(snapToStep(0.49, { min: 0, max: 1, step: 0.5 })).toBe(0.5);
    expect(snapToStep(0.3, { min: 0, max: 1, step: 0 })).toBe(0.3);
  });

  it('un parámetro de escalones sólo toma esos valores', () => {
    const steps = { min: 0, max: 1, step: 1 / 3 };
    for (const v of [0.05, 0.3, 0.5, 0.7, 0.99].map((value) => snapToStep(value, steps))) {
      expect([0, 0.333333, 0.666667, 1]).toContain(v);
    }
  });

  it('el pulgar queda dentro de la pista y el puntero en los extremos da el mínimo y el máximo', () => {
    expect(thumbCenter(0, 300)).toBe(THUMB_SIZE / 2);
    expect(thumbCenter(1, 300)).toBe(300 - THUMB_SIZE / 2);
    expect(valueAtPointer(-50, 0, 300, unit)).toBe(0);
    expect(valueAtPointer(999, 0, 300, unit)).toBe(1);
    expect(valueAtPointer(150, 0, 300, unit)).toBe(0.5);
    expect(fractionOf(-27, trim)).toBeCloseTo(0.5, 5);
    expect(fractionOf(5, { min: 1, max: 1, step: 1 })).toBe(0);
  });

  it('tocar el pulgar lo agarra sin saltar; tocar la pista no agarra nada (WS-277 c)', () => {
    const width = 300;
    const fraction = 0.25;
    const center = thumbCenter(fraction, width);
    const offset = grabOffsetFor(center + 20, fraction, width);
    expect(offset).toBe(-20);
    // El dedo no se mueve: el valor sigue siendo el de partida.
    expect(valueAtPointer(center + 20, offset, width, unit)).toBeCloseTo(fraction, 3);
    // WS-277 (c): un toque lejos del pulgar ya no salta a ese punto: no agarra nada (`null`).
    expect(grabOffsetFor(center + GRAB_RADIUS + 1, fraction, width)).toBeNull();
  });

  it('el teclado mueve de a un escalón, de a un décimo y a los extremos', () => {
    expect(valueAfterKey('ArrowRight', 0.5, unit)).toBe(0.501);
    expect(valueAfterKey('ArrowLeft', 0.5, unit)).toBe(0.499);
    expect(valueAfterKey('PageUp', 0.5, unit)).toBe(0.6);
    expect(valueAfterKey('PageDown', 0.5, unit)).toBe(0.4);
    expect(valueAfterKey('Home', 0.5, unit)).toBe(0);
    expect(valueAfterKey('End', 0.5, unit)).toBe(1);
    expect(valueAfterKey('ArrowRight', 1, unit)).toBe(1);
    expect(valueAfterKey('a', 0.5, unit)).toBeNull();
  });
});
