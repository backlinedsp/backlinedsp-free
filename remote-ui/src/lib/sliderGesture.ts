// Agarre de los deslizadores del remoto (WS-277 c). Lógica pura, sin DOM: los componentes sólo leen la geometría con
// `getBoundingClientRect` y llaman a estas funciones.
//
//  - SÓLO el pulgar agarra: la zona (invisible) mide al menos el tamaño táctil del remoto, centrada en el pulgar, aunque
//    el pulgar dibujado sea menor. Un toque en la pista no empieza ningún gesto.
//  - El agarre se ancla al puntero EN PANTALLA: si el control cambia de tamaño o de posición, o la página se desplaza, a
//    mitad de un arrastre, el desplazamiento se vuelve a medir con el último puntero y el valor actual; un puntero quieto
//    no produce ningún valor (ningún mensaje al motor).
//  - El agarre pertenece al `pointerId` que lo abrió; otro dedo no lo roba ni lo corta.
//  - El valor sale siempre de la posición del puntero (relativa al agarre), nunca del valor que devuelve el motor a mitad
//    del arrastre: un valor ajeno no provoca salto al siguiente movimiento (como el escritorio, que ignora `setValueDb`
//    mientras se arrastra y sigue al puntero).

import { isDoubleTap } from './paramControl';
import { GRAB_RADIUS, THUMB_SIZE, fractionOf, grabOffsetFor, thumbCenter, valueAtPointer, type SliderRange } from './slider';

/** Lectura de la geometría y del puntero a lo largo del eje del valor (creciente), en coordenadas de pantalla. */
export interface AxisReading {
  /** Posición del puntero (horizontal: `clientX`; vertical, con el valor creciendo hacia arriba: `-clientY`). */
  pointer: number;
  /** Inicio de la pista en el mismo sistema (horizontal: `rect.left`; vertical: `-rect.bottom`). */
  origin: number;
  /** Largo de la pista en px. */
  length: number;
}

/** Un agarre abierto. Inmutable: cada función devuelve el estado nuevo. */
export interface SliderGesture {
  readonly pointerId: number;
  /** Centro del pulgar − puntero (px, en la pista) al agarrar; el arrastre lo suma: sin salto. */
  readonly grabOffset: number;
  readonly lastPointer: number;
  readonly lastOrigin: number;
  readonly lastLength: number;
}

/** Radio de la zona de agarre: al menos el tamaño táctil (`--hit`, 44/56 px) y el de siempre, centrada en el pulgar. */
export function gripRadius(hit = 56): number {
  return Math.max(GRAB_RADIUS, hit / 2, THUMB_SIZE / 2);
}

/** Intenta agarrar el pulgar con un `pointerdown`: `null` si el toque cae fuera de la zona de agarre (carril). */
export function beginGesture(pointerId: number, at: AxisReading, currentFraction: number, hit = 56): SliderGesture | null {
  const offset = grabOffsetFor(at.pointer - at.origin, currentFraction, at.length, gripRadius(hit));
  if (offset === null) return null;
  return { pointerId, grabOffset: offset, lastPointer: at.pointer, lastOrigin: at.origin, lastLength: at.length };
}

/** Vuelve a medir el desplazamiento con el último puntero en pantalla y el valor actual (fracción) con la geometría nueva. */
export function reanchorGesture(gesture: SliderGesture, now: AxisReading, currentFraction: number): SliderGesture {
  return {
    ...gesture,
    grabOffset: thumbCenter(currentFraction, now.length) - (gesture.lastPointer - now.origin),
    lastOrigin: now.origin,
    lastLength: now.length
  };
}

export interface DragResult {
  state: SliderGesture;
  /** Valor nuevo, o `null` si no hay nada que mandar (otro puntero, puntero quieto). */
  value: number | null;
}

/**
 * Un `pointermove`. `shownValue` es el valor que se está viendo (el local del arrastre): sólo sirve para re-anclar si la
 * geometría cambió; nunca para calcular el valor, que sale de la posición del puntero.
 */
export function dragGesture(gesture: SliderGesture, pointerId: number, now: AxisReading, shownValue: number, range: SliderRange): DragResult {
  if (pointerId !== gesture.pointerId) return { state: gesture, value: null };
  let state = gesture;
  if (now.origin !== state.lastOrigin || now.length !== state.lastLength) {
    state = reanchorGesture(state, now, fractionOf(shownValue, range));
  }
  if (now.pointer === state.lastPointer) return { state, value: null }; // puntero quieto: nada que mandar
  const value = valueAtPointer(now.pointer - now.origin, state.grabOffset, now.length, range);
  return { state: { ...state, lastPointer: now.pointer }, value };
}

/**
 * ¿Se atiende un evento de `pointerId` con este agarre? Sin agarre, cualquiera. Con él, sólo su dueño; si el dueño ya no
 * tiene la captura (se perdió su `pointerup`), el agarre se suelta y el evento nuevo se atiende (nunca queda bloqueado).
 */
export function admitPointer(gesture: SliderGesture | null, pointerId: number, ownerStillCaptured: boolean): 'accept' | 'ignore' | 'accept-after-lost' {
  if (gesture === null || gesture.pointerId === pointerId) return 'accept';
  return ownerStillCaptured ? 'ignore' : 'accept-after-lost';
}

/** Qué cierra un agarre: los eventos del puntero (sólo si son del dueño) o el propio control (desactivarse, desmontarse). */
export type CloseKind = 'pointerup' | 'pointercancel' | 'lostpointercapture' | 'disabled' | 'destroy';

/**
 * Cierra el agarre, UNA sola vez, sea cual sea la vía: devuelve el estado nuevo (siempre `null` si se cerró) y si hay que
 * avisar del final del gesto (`end`). Un evento de otro puntero no cierra nada; sin agarre no hay nada que cerrar (por eso
 * `pointerup` seguido de `lostpointercapture`, que manda el navegador, no avisa dos veces).
 */
export function closeGesture(
  gesture: SliderGesture | null,
  kind: CloseKind,
  pointerId?: number
): { state: SliderGesture | null; end: boolean } {
  if (gesture === null) return { state: null, end: false };
  const byPointer = kind === 'pointerup' || kind === 'pointercancel' || kind === 'lostpointercapture';
  if (byPointer && pointerId !== gesture.pointerId) return { state: gesture, end: false };
  return { state: null, end: true };
}

/**
 * Doble toque del fader (WS-277 c). Al soltar: dos toques seguidos sobre el pulgar, sin que el primero haya movido el valor,
 * restablecen (`reset`); en cualquier otro caso se confirma lo que haya (`commit`). `lastTapAt` es el instante del toque
 * anterior (`null` si no hay secuencia). Un arrastre que cambió el valor y una cancelación no cuentan para la secuencia.
 */
export function releaseOutcome(
  moved: boolean,
  lastTapAt: number | null,
  now: number,
  cancelled = false
): { action: 'reset' | 'commit'; lastTapAt: number | null } {
  if (cancelled || moved) return { action: 'commit', lastTapAt: null };
  if (isDoubleTap(lastTapAt, now)) return { action: 'reset', lastTapAt: null };
  return { action: 'commit', lastTapAt: now };
}

/** Secuencia de toques tras un `pointerdown`: un toque que no agarra el pulgar (el carril) la rompe. */
export function tapSequenceAfterDown(grabbed: boolean, lastTapAt: number | null): number | null {
  return grabbed ? lastTapAt : null;
}
