// Interacción de la barra de parámetro del mini-panel (WS-082). Pura, sin DOM.
// Arrastrar en horizontal es relativo: todo el ancho de la barra recorre el rango, y el modo fino (Mayúsculas o un
// segundo dedo) lo hace 10 veces más fino. Un toque sin arrastre no cambia nada, salvo en un interruptor o una lista de
// hasta 4 opciones, que avanzan con el toque. El doble toque vuelve al valor por defecto. `steps` es el número de
// valores del parámetro discreto que publica el motor (2 = interruptor, 0 = continuo).

export const DRAG_SLOP_PX = 4;
export const DOUBLE_TAP_MS = 300;
export const FINE_FACTOR = 0.1;

function clamp01(value: number): number {
  return Number.isFinite(value) ? Math.min(1, Math.max(0, value)) : 0;
}

/** Un parámetro discreto con pocas opciones (interruptor o lista de hasta 4) avanza con un toque. */
export function isTapStepped(steps: number): boolean {
  return steps >= 2 && steps <= 4;
}

/** Ajusta un valor 0..1 a los pasos del parámetro (continuo si `steps` < 2). */
export function snapParamValue(value: number, steps: number): number {
  const v = clamp01(value);
  if (steps < 2) return v;
  return Math.round(v * (steps - 1)) / (steps - 1);
}

/** Valor tras un toque sin arrastre: el siguiente de la lista (dando la vuelta) o el mismo si no es de pocas opciones. */
export function valueAfterTap(value: number, steps: number): number {
  if (!isTapStepped(steps)) return clamp01(value);
  const index = Math.round(clamp01(value) * (steps - 1));
  return ((index + 1) % steps) / (steps - 1);
}

/** Valor tras arrastrar `dx` px desde `start` en una barra de `width` px (relativo, con modo fino). */
export function valueAfterDrag(start: number, dx: number, width: number, fine: boolean, steps = 0): number {
  if (!(width > 0)) return clamp01(start);
  const factor = fine ? FINE_FACTOR : 1;
  return snapParamValue(start + (dx / width) * factor, steps);
}

/** ¿El movimiento ya es un arrastre (y no un toque)? */
export function isDrag(dx: number): boolean {
  return Math.abs(dx) > DRAG_SLOP_PX;
}

/** ¿Dos toques seguidos son un doble toque? */
export function isDoubleTap(previousMs: number | null, nowMs: number): boolean {
  return previousMs !== null && nowMs - previousMs <= DOUBLE_TAP_MS;
}

/** Valor tras una flecha: ±1 % (±0,1 % con Mayúsculas), o un paso si es discreto. `null` si no es una tecla del control. */
export function valueAfterArrow(key: string, value: number, steps: number, shift: boolean): number | null {
  const direction = key === 'ArrowRight' || key === 'ArrowUp' ? 1 : key === 'ArrowLeft' || key === 'ArrowDown' ? -1 : 0;
  if (direction === 0) return null;
  if (steps >= 2) return snapParamValue(clamp01(value) + direction / (steps - 1), steps);
  return clamp01(value + direction * (shift ? 0.001 : 0.01));
}

/** Fracción 0..1 de relleno de la franja inferior; los bipolares (pan, balance) nacen del centro. */
export function fillSpan(value: number, bipolar: boolean): { from: number; to: number } {
  const v = clamp01(value);
  return bipolar ? { from: Math.min(0.5, v), to: Math.max(0.5, v) } : { from: 0, to: v };
}
