import { describe, expect, it } from 'vitest';
import { GRAB_RADIUS, THUMB_SIZE, fractionOf, grabOffsetFor, thumbCenter, valueAtPointer } from '../src/lib/slider';
import {
  type AxisReading,
  admitPointer,
  beginGesture,
  dragGesture,
  gripRadius,
  reanchorGesture
} from '../src/lib/sliderGesture';

// WS-277 (c): el agarre del remoto. Sólo el pulgar agarra; el agarre se ancla al puntero en pantalla y pertenece al
// puntero (pointerId) que lo abrió. Lógica pura: los componentes sólo leen la geometría y llaman a estas funciones.

const range = { min: -60, max: 6, step: 0.1 };
const unit = { min: 0, max: 1, step: 0.001 };

/** Lectura de un deslizador horizontal: `pointer` y `origin` en coordenadas de pantalla, `length` del carril. */
function reading(pointer: number, origin = 100, length = 300): AxisReading {
  return { pointer, origin, length };
}

describe('zona de agarre (WS-277 c)', () => {
  it('sólo el pulgar agarra: un toque en el carril no empieza ningún gesto y no devuelve desplazamiento', () => {
    const fraction = 0.25;
    const center = thumbCenter(fraction, 300);
    expect(grabOffsetFor(center + 20, fraction, 300)).toBe(-20);
    expect(grabOffsetFor(center + GRAB_RADIUS + 1, fraction, 300)).toBeNull();
    expect(grabOffsetFor(center - GRAB_RADIUS - 1, fraction, 300)).toBeNull();
    expect(beginGesture(7, reading(100 + center + 200), fraction)).toBeNull();
    expect(beginGesture(7, reading(100 + center - 150), fraction)).toBeNull();
  });

  it('la zona mide al menos el tamaño táctil, centrada en el pulgar, aunque el pulgar dibujado sea menor', () => {
    expect(gripRadius(56) * 2).toBeGreaterThanOrEqual(56);
    expect(gripRadius(44) * 2).toBeGreaterThanOrEqual(44);
    expect(gripRadius(56)).toBeGreaterThanOrEqual(THUMB_SIZE / 2);
    const center = thumbCenter(0.5, 300);
    // Fuera del pulgar dibujado (20 px) pero dentro de la zona (>= 28 px): agarra.
    expect(beginGesture(1, reading(100 + center + 27), 0.5)).not.toBeNull();
    expect(beginGesture(1, reading(100 + center - 27), 0.5)).not.toBeNull();
  });
});

describe('arrastre relativo sin salto (WS-277 c)', () => {
  it('agarrar el pulgar no cambia el valor; arrastrar mueve sólo lo que se movió el puntero', () => {
    const fraction = fractionOf(-20, range);
    const center = thumbCenter(fraction, 300);
    const g = beginGesture(1, reading(100 + center + 12), fraction)!;
    expect(g).not.toBeNull();
    // Quieto: nada.
    const still = dragGesture(g, 1, reading(100 + center + 12), -20, range);
    expect(still.value).toBeNull();
    // 30 px a la derecha: el valor es el del pulgar 30 px más allá, sin el salto de los 12 px del agarre.
    const moved = dragGesture(g, 1, reading(100 + center + 12 + 30), -20, range);
    expect(moved.value).toBe(valueAtPointer(center + 30, 0, 300, range));
  });

  it('un valor que llega del motor a mitad del arrastre no provoca salto: el valor sale de la posición del puntero', () => {
    const fraction = fractionOf(-20, range);
    const center = thumbCenter(fraction, 300);
    const g = beginGesture(1, reading(100 + center), fraction)!;
    const a = dragGesture(g, 1, reading(100 + center + 20), -20, range);
    // El motor devuelve otro valor (otro cliente, redondeo): no entra en el cálculo; el mismo puntero da el mismo valor.
    const b = dragGesture(a.state, 1, reading(100 + center + 20), -45, range);
    expect(b.value).toBeNull();
    const c = dragGesture(a.state, 1, reading(100 + center + 25), -45, range);
    expect(c.value).toBe(valueAtPointer(center + 25, 0, 300, range));
  });
});

describe('puntero dueño del agarre (WS-277 c)', () => {
  it('otro puntero no lo roba, no lo corta y no mueve el valor', () => {
    const fraction = 0.5;
    const center = thumbCenter(fraction, 300);
    const g = beginGesture(1, reading(100 + center), fraction)!;
    const other = dragGesture(g, 2, reading(100 + center + 80), 0, unit);
    expect(other.value).toBeNull();
    expect(other.state).toBe(g);
    expect(admitPointer(g, 2, true)).toBe('ignore');
    expect(admitPointer(g, 1, true)).toBe('accept');
  });

  it('si el dueño ya no tiene la captura (perdió su pointerup) el agarre se suelta y el evento nuevo se atiende', () => {
    const g = beginGesture(1, reading(100 + thumbCenter(0.5, 300)), 0.5)!;
    expect(admitPointer(g, 2, false)).toBe('accept-after-lost');
    expect(admitPointer(null, 2, false)).toBe('accept');
  });
});

describe('cambios de geometría y desplazamiento a mitad de arrastre (WS-277 c)', () => {
  const fraction = 0.5;
  const center = thumbCenter(fraction, 300);

  it('un cambio de tamaño, de posición o un desplazamiento de la página con el puntero quieto no mueve el valor', () => {
    for (const next of [
      reading(100 + center + 10, 100, 240), // tamaño
      reading(100 + center + 10, 160, 300), // posición
      reading(100 + center + 10, 60, 280) // posición y tamaño (página desplazada)
    ]) {
      const g = beginGesture(1, reading(100 + center + 10), fraction)!;
      const r = dragGesture(g, 1, next, 0.5, unit);
      expect(r.value).toBeNull();
      // Un arrastre posterior sigue siendo relativo: 15 px más allá del puntero.
      const after = dragGesture(r.state, 1, { ...next, pointer: next.pointer + 15 }, 0.5, unit);
      const base = thumbCenter(0.5, next.length);
      expect(after.value).toBe(valueAtPointer(base + 15, 0, next.length, unit));
    }
  });
});
