// WS-179 (a): reglas de los avisos del remoto. Lógica pura, sin DOM.
//  - Los avisos de seguridad (PÁNICO no enviado, sin conexión, «Toca PÁNICO otra vez», fallo de `panic.set`) tienen prioridad:
//    un aviso informativo nunca los desplaza ni los oculta mientras duren; se muestran hasta dos, seguridad arriba.
//  - Un aviso largo se recorta con una marca que lleva a Ajustes, donde el texto completo queda en «Últimos avisos».

import { t } from './i18n';

export type ToastLevel = 'info' | 'warning' | 'error';

export interface ToastItem {
  id: number;
  level: ToastLevel;
  text: string;
  /** Aviso de seguridad (pánico): tiene prioridad sobre los demás. */
  safety?: boolean;
}

/** Avisos que se guardan vivos (los dos visibles más margen). */
export const MAX_LIVE_TOASTS = 4;
/** Avisos que se muestran a la vez. */
export const MAX_VISIBLE_TOASTS = 2;
/** Entradas del registro de «Últimos avisos» (Ajustes). */
export const MAX_TOAST_LOG = 8;
/** Caracteres por línea que se presupone en un teléfono (para decidir el recorte sin medir). */
export const CHARS_PER_LINE = 40;
/** Marca de recorte: dónde leer el texto completo. */
// La constante se calcula al importar (en `es`; la leen los tests); `displayToastText` usa la marca del idioma vigente.
export const TRUNCATED_MARK = t('remote.toast.truncated');

/** Líneas totales máximas del carril flotante (entre todos los avisos visibles). */
export const FLOAT_TOTAL_LINES = 6;

/**
 * Líneas máximas de cada aviso visible: 2 en la franja reservada de Directo (dos avisos de dos líneas); donde el carril se
 * superpone, el total se reparte entre los avisos visibles (6 con uno, 3 con dos).
 */
export function toastMaxLines(reserved: boolean, count = 1): number {
  if (reserved) return 2;
  return Math.max(1, Math.floor(FLOAT_TOTAL_LINES / Math.max(1, count)));
}

/** Texto a pintar: entero si cabe en `maxLines`; si no, recortado con la marca (el entero queda en el registro). */
export function displayToastText(text: string, maxLines: number): string {
  const budget = Math.max(1, maxLines) * CHARS_PER_LINE;
  if (text.length <= budget) return text;
  const mark = t('remote.toast.truncated');
  return text.slice(0, Math.max(1, budget - mark.length)).trimEnd() + mark;
}

/** Prioridad de un aviso: 2 fallo de seguridad (error de pánico), 1 resto de seguridad, 0 informativo. */
export function toastPriority(toast: ToastItem): number {
  if (!toast.safety) return 0;
  return toast.level === 'error' ? 2 : 1;
}

/** Añade un aviso: si hay demasiados sale el de menor prioridad y, entre iguales, el más antiguo. */
export function pushToast(list: ToastItem[], toast: ToastItem, max = MAX_LIVE_TOASTS): ToastItem[] {
  const out = [...list, toast];
  while (out.length > max) {
    let victim = 0;
    for (let i = 1; i < out.length; i++) if (toastPriority(out[i]) < toastPriority(out[victim])) victim = i;
    out.splice(victim, 1);
  }
  return out;
}

/**
 * Los avisos a mostrar, de arriba abajo, hasta `max`: las plazas son para los de seguridad (los fallos primero, luego los más
 * recientes); un informativo sólo ocupa una plaza libre. Un «Toca PÁNICO otra vez» no tapa un fallo de `panic.set`.
 */
export function visibleToasts(list: ToastItem[], max = MAX_VISIBLE_TOASTS): ToastItem[] {
  const indexed = list.map((toast, index) => ({ toast, index }));
  indexed.sort((x, y) => toastPriority(y.toast) - toastPriority(x.toast) || y.index - x.index);
  return indexed.slice(0, max).map((e) => e.toast);
}

/** Añade al registro (más reciente primero), con tope. */
export function logToast(log: ToastItem[], toast: ToastItem, max = MAX_TOAST_LOG): ToastItem[] {
  return [toast, ...log].slice(0, max);
}
