// Botón de pánico del remoto (WS-050 b). Lógica pura, sin DOM: cuánto lleva activo (con el reloj del motor que viaja en el
// `pong` más el tiempo local desde ese pong), los textos y la puerta de doble toque para desactivarlo. Espeja
// core/ui/include/backlinedsp/ui/rack/PanicLogic.h de la app de escritorio. `panic.set` nunca lo bloquea el modo SHOW.

export interface PanicClock {
  /** Último `pong.clockMs` (reloj monótono del motor, ms desde su arranque). */
  clockMs: number;
  /** Reloj local (`now()`) en el que llegó ese pong. */
  atMs: number;
}

/** Milisegundos activo, o `null` si está apagado o no se puede saber (motor sin `since` o sin reloj en el pong). */
export function panicElapsedMs(on: boolean, sinceMs: number | null, clock: PanicClock | null, nowMs: number): number | null {
  if (!on || sinceMs === null || clock === null || clock.clockMs <= 0) return null;
  const base = Math.max(0, clock.clockMs - sinceMs);
  return base + Math.max(0, nowMs - clock.atMs);
}

/** "12 s", "1 min 05 s", "1 h 02 min". */
export function formatPanicDuration(elapsedMs: number): string {
  const total = Math.floor(Math.max(0, elapsedMs) / 1000);
  const two = (n: number) => String(n).padStart(2, '0');
  if (total < 60) return `${total} s`;
  if (total < 3600) return `${Math.floor(total / 60)} min ${two(total % 60)} s`;
  return `${Math.floor(total / 3600)} h ${two(Math.floor((total % 3600) / 60))} min`;
}

/** "activo · 12 s", "activo" (sin tiempo conocido) o "" con el pánico apagado. */
export function panicStatusText(on: boolean, elapsedMs: number | null): string {
  if (!on) return '';
  return elapsedMs === null ? 'activo' : `activo · ${formatPanicDuration(elapsedMs)}`;
}

/** Aviso cuando se toca PÁNICO sin enlace con el motor: la orden no se envía y se dice claro. */
export const PANIC_OFFLINE_TEXT = 'Sin conexión: PÁNICO no enviado. El motor sigue como estaba.';

/** Primer toque con el pánico activo. */
export const PANIC_ARM_TEXT = 'Toca PÁNICO otra vez para desactivarlo.';

/**
 * Texto secundario del botón de PÁNICO con el estado del enlace. Con enlace: lo de siempre (`panicStatusText`). Sin enlace el
 * estado del motor puede estar desfasado: se marca «sin conexión» (y, si estaba activo, que es el último estado conocido).
 */
export function panicButtonStatus(on: boolean, elapsedMs: number | null, linked: boolean): string {
  if (linked) return panicStatusText(on, elapsedMs);
  return on ? 'activo (último estado) · SIN CONEXIÓN' : 'SIN CONEXIÓN';
}

/** Rótulo único del PÁNICO grande de Directo. */
export function panicLiveLabel(on: boolean, linked: boolean): string {
  if (!linked) return on ? 'PÁNICO activo (último estado) · SIN CONEXIÓN' : 'PÁNICO · SIN CONEXIÓN';
  return on ? 'PÁNICO activo · tocar dos veces para desactivar' : 'PÁNICO';
}

/** Puerta de doble toque: encender es un toque; apagar exige repetirlo dentro de `WINDOW_MS`. */
export class PanicTapGate {
  static readonly WINDOW_MS = 1500;
  private armedUntil = 0;

  /** `'on'` enciende, `'arm'` es el primer toque con el pánico activo, `'off'` el segundo a tiempo. */
  tap(panicOn: boolean, nowMs: number): 'on' | 'arm' | 'off' {
    if (!panicOn) {
      this.armedUntil = 0;
      return 'on';
    }
    if (this.armedUntil !== 0 && nowMs <= this.armedUntil) {
      this.armedUntil = 0;
      return 'off';
    }
    this.armedUntil = nowMs + PanicTapGate.WINDOW_MS;
    return 'arm';
  }

  armed(nowMs: number): boolean {
    return this.armedUntil !== 0 && nowMs <= this.armedUntil;
  }

  reset(): void {
    this.armedUntil = 0;
  }
}
