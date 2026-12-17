// WS-140: formato único de números del remoto, espejo de `core/ui/include/backlinedsp/ui/DesignText.h`.
// Separador decimal del idioma (coma en es, de, fr, it, pt; punto en en: WS-297, ADR-0019 §8), menos tipográfico
// (U+2212), «+» en lo positivo cuando se pide, espacio antes de la unidad (y antes de «%» sólo donde el idioma lo lleva),
// «−∞» en silencio. El texto de valores que devuelve un plugin no pasa por aquí.

export const MINUS = '−';
export const INFINITY_TEXT = `${MINUS}∞`;

/** Estilo de número de un idioma: separador decimal y si «%» lleva un espacio delante. Espejo de `builtinInfo` de I18n.cpp. */
export interface NumberStyle {
  decimal: ',' | '.';
  spaceBeforePercent: boolean;
}

const COMMA_AND_SPACE = new Set(['es', 'de', 'fr']);
const COMMA_NO_SPACE = new Set(['pt', 'it']);

/** Estilo del idioma `code` («es», «en», «pt-BR»…). Un idioma desconocido se trata como `en` (punto, «50%»). */
export function numberStyleOf(code: string): NumberStyle {
  const base = code.trim().toLowerCase().split(/[-_]/)[0];
  if (COMMA_AND_SPACE.has(base)) return { decimal: ',', spaceBeforePercent: true };
  if (COMMA_NO_SPACE.has(base)) return { decimal: ',', spaceBeforePercent: false };
  return { decimal: '.', spaceBeforePercent: false };
}

let style: NumberStyle = numberStyleOf('es');

/** Fija el idioma de los números (lo llama el arranque con el idioma elegido). Sin llamarla, todo sale en `es`. */
export function setNumberLanguage(code: string): void {
  style = numberStyleOf(code);
}

/** Estilo en uso. */
export function currentNumberStyle(): NumberStyle {
  return style;
}

/**
 * Número escrito por una persona: acepta coma o punto como separador decimal en cualquier idioma, el menos ASCII o
 * U+2212, un «+» inicial, espacios y un «%» o una unidad al final. Sin separador de miles; «−∞» no es un número.
 */
export function parseNumber(text: string): number | null {
  const match = /^\s*([-+\u2212])?\s*(\d+(?:[.,]\d*)?|[.,]\d+)\s*(?:%|[^\d\s.,+\-\u2212][^\d]*)?\s*$/u.exec(text);
  if (!match) return null;
  const value = Number.parseFloat(match[2].replace(',', '.'));
  return match[1] === '-' || match[1] === '\u2212' ? -value : value;
}

/** Número con el separador decimal del idioma y menos U+2212; nunca da un cero negativo. `plus` antepone «+» a lo positivo y al cero. */
export function formatNumber(value: number, decimals = 1, plus = false): string {
  const digits = Math.abs(value).toFixed(Math.max(decimals, 0)).replace('.', style.decimal);
  const zero = /^[0.,]+$/.test(digits);
  if (value < 0 && !zero) return `${MINUS}${digits}`;
  return `${plus ? '+' : ''}${digits}`;
}

/** dB sin unidad; por debajo de −60 (o NaN) da «−∞». */
export function formatDbValue(db: number, decimals = 1, plus = false): string {
  if (!(db === db) || db <= -60) return INFINITY_TEXT;
  return formatNumber(db, decimals, plus);
}

/** dB con unidad: «−3,0 dB», «+0,0 dB», «−∞ dB». */
export function formatDbUnit(db: number, decimals = 1, plus = true): string {
  return `${formatDbValue(db, decimals, plus)} dB`;
}

/** «112 Hz» por debajo de 1000 y «3,10 kHz» desde ahí. */
export function formatHz(hz: number): string {
  if (!(hz === hz)) return '-';
  // 999,7 Hz redondea a 1000: «1,00 kHz», no «1000 Hz».
  return Math.round(Math.abs(hz)) >= 1000 ? `${formatNumber(hz / 1000, 2)} kHz` : `${formatNumber(hz, 0)} Hz`;
}

/** Frecuencia de muestreo: «48 kHz», «44,1 kHz» (una décima, sin «,0»). */
export function formatSampleRate(hz: number): string {
  return `${formatNumber(hz / 1000, 1).replace(new RegExp(`\\${style.decimal}0$`), '')} kHz`;
}

/** «2,7 ms». */
export function formatMsValue(ms: number, decimals = 1): string {
  return `${formatNumber(ms, decimals)} ms`;
}

/** Porcentaje de una fracción 0..1: «50 %». */
export function formatPercent(fraction: number, decimals = 0): string {
  return `${formatNumber(fraction * 100, decimals)}${style.spaceBeforePercent ? ' ' : ''}%`;
}
