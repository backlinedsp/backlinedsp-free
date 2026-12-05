// Matemática del deslizador táctil (WS-037 b). Pura, sin DOM: se prueba con vitest y el componente sólo la llama con
// la posición del puntero.

export const THUMB_SIZE = 40;
/** Un toque a menos de esta distancia del centro del pulgar lo "agarra" sin saltar (zona de agarre: el doble). */
export const GRAB_RADIUS = 32;

export interface SliderRange {
  min: number;
  max: number;
  step: number;
}

function clamp(value: number, low: number, high: number): number {
  return Math.min(high, Math.max(low, value));
}

/** Redondea al escalón más cercano (desde `min`) y limpia el error de coma flotante. */
export function snapToStep(value: number, range: SliderRange): number {
  const { min, max, step } = range;
  const clamped = clamp(value, min, max);
  if (!(step > 0)) return clamped;
  const snapped = min + Math.round((clamped - min) / step) * step;
  return clamp(Math.round(snapped * 1e6) / 1e6, min, max);
}

/** Posición 0..1 del valor dentro del rango. */
export function fractionOf(value: number, range: SliderRange): number {
  return range.max > range.min ? clamp((value - range.min) / (range.max - range.min), 0, 1) : 0;
}

/** Centro del pulgar en x (relativo al borde izquierdo de la pista). */
export function thumbCenter(fraction: number, trackWidth: number): number {
  return THUMB_SIZE / 2 + fraction * Math.max(0, trackWidth - THUMB_SIZE);
}

/** Valor para un puntero en `x` (relativo a la pista), restando el desplazamiento con el que se agarró el pulgar. */
export function valueAtPointer(x: number, grabOffset: number, trackWidth: number, range: SliderRange): number {
  const usable = Math.max(1, trackWidth - THUMB_SIZE);
  const fraction = clamp((x + grabOffset - THUMB_SIZE / 2) / usable, 0, 1);
  return snapToStep(range.min + fraction * (range.max - range.min), range);
}

/**
 * Al tocar (WS-277 c): SÓLO el pulgar agarra. Si el toque cae a menos de `radius` del centro del pulgar se agarra tal cual
 * (desplazamiento = lo que falta al centro, sin saltar) y se devuelve ese desplazamiento; si cae en la pista no se agarra
 * nada (`null`): un toque involuntario no mueve el nivel.
 */
export function grabOffsetFor(x: number, currentFraction: number, trackWidth: number, radius = GRAB_RADIUS): number | null {
  const center = thumbCenter(currentFraction, trackWidth);
  return Math.abs(x - center) <= radius ? center - x : null;
}

/** Valor tras una tecla (flechas, Inicio, Fin, Re Pág, Av Pág) o `null` si la tecla no es del deslizador. */
export function valueAfterKey(key: string, current: number, range: SliderRange): number | null {
  const big = Math.max(range.step, (range.max - range.min) / 10);
  switch (key) {
    case 'ArrowRight':
    case 'ArrowUp':
      return snapToStep(current + range.step, range);
    case 'ArrowLeft':
    case 'ArrowDown':
      return snapToStep(current - range.step, range);
    case 'PageUp':
      return snapToStep(current + big, range);
    case 'PageDown':
      return snapToStep(current - big, range);
    case 'Home':
      return range.min;
    case 'End':
      return range.max;
    default:
      return null;
  }
}
