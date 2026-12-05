import { describe, expect, it } from 'vitest';
import { DOUBLE_TAP_MS } from '../src/lib/paramControl';
import {
  type AxisReading,
  beginGesture,
  closeGesture,
  releaseOutcome,
  tapSequenceAfterDown
} from '../src/lib/sliderGesture';

// WS-277 (c), ronda 2: el ciclo de vida del agarre y la decisión del doble toque del fader, en lógica pura (el proyecto no
// tiene entorno DOM para probar los componentes; ellos sólo leen la geometría y llaman a estas funciones).

function open(pointerId = 1) {
  const at: AxisReading = { pointer: 100, origin: 80, length: 300 };
  const g = beginGesture(pointerId, at, (100 - 80 - 20) / 260);
  expect(g).not.toBeNull();
  return g!;
}

describe('cierre del agarre una sola vez, sea cual sea la vía (WS-277 c r2)', () => {
  it.each(['pointerup', 'pointercancel', 'lostpointercapture'] as const)('%s del dueño lo cierra una vez', (kind) => {
    const first = closeGesture(open(1), kind, 1);
    expect(first).toEqual({ state: null, end: true });
    expect(closeGesture(first.state, kind, 1)).toEqual({ state: null, end: false }); // ya cerrado: nada más
  });

  it.each(['disabled', 'destroy'] as const)('%s lo cierra una vez, sin mirar el puntero', (kind) => {
    const first = closeGesture(open(1), kind);
    expect(first).toEqual({ state: null, end: true });
    expect(closeGesture(first.state, kind)).toEqual({ state: null, end: false });
  });

  it('pointerup seguido de lostpointercapture (lo que hace el navegador) cierra una sola vez', () => {
    const up = closeGesture(open(1), 'pointerup', 1);
    const lost = closeGesture(up.state, 'lostpointercapture', 1);
    expect([up.end, lost.end]).toEqual([true, false]);
  });

  it('cancelar y luego desmontar cierra una sola vez', () => {
    const cancel = closeGesture(open(1), 'pointercancel', 1);
    const destroy = closeGesture(cancel.state, 'destroy');
    expect([cancel.end, destroy.end]).toEqual([true, false]);
  });

  it('el evento de otro puntero no cierra el agarre del dueño', () => {
    const g = open(1);
    for (const kind of ['pointerup', 'pointercancel', 'lostpointercapture'] as const) {
      const r = closeGesture(g, kind, 2);
      expect(r.end).toBe(false);
      expect(r.state).toBe(g);
    }
  });

  it('sin agarre no hay nada que cerrar', () => {
    expect(closeGesture(null, 'pointerup', 1)).toEqual({ state: null, end: false });
    expect(closeGesture(null, 'destroy')).toEqual({ state: null, end: false });
  });
});

describe('doble toque del fader (WS-277 c r2)', () => {
  it('dos toques seguidos sobre el pulgar, sin mover, restablecen; el primero sólo confirma', () => {
    const first = releaseOutcome(false, null, 1000);
    expect(first).toEqual({ action: 'commit', lastTapAt: 1000 });
    const second = releaseOutcome(false, first.lastTapAt, 1000 + DOUBLE_TAP_MS - 1);
    expect(second).toEqual({ action: 'reset', lastTapAt: null });
    // Un tercer toque empieza otra secuencia.
    expect(releaseOutcome(false, second.lastTapAt, 1000 + DOUBLE_TAP_MS)).toEqual({ action: 'commit', lastTapAt: 1000 + DOUBLE_TAP_MS });
  });

  it('el segundo toque fuera de tiempo no restablece', () => {
    expect(releaseOutcome(false, 1000, 1000 + DOUBLE_TAP_MS + 1)).toEqual({ action: 'commit', lastTapAt: 1000 + DOUBLE_TAP_MS + 1 });
  });

  it('un arrastre que cambió el valor no cuenta como toque ni restablece', () => {
    expect(releaseOutcome(true, 1000, 1100)).toEqual({ action: 'commit', lastTapAt: null });
  });

  it('un toque en el carril rompe la secuencia: tocar el pulgar, el carril y el pulgar no restablece', () => {
    const first = releaseOutcome(false, null, 1000);
    const afterTrack = tapSequenceAfterDown(false, first.lastTapAt); // el carril no agarra
    expect(afterTrack).toBeNull();
    expect(releaseOutcome(false, afterTrack, 1100).action).toBe('commit');
    // Un toque que sí agarra el pulgar no rompe la secuencia.
    expect(tapSequenceAfterDown(true, first.lastTapAt)).toBe(1000);
  });

  it('una cancelación no cuenta para el doble toque', () => {
    expect(releaseOutcome(false, 1000, 1100, true)).toEqual({ action: 'commit', lastTapAt: null });
  });
});
