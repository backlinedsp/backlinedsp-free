// WS-140: formato único de números del remoto, espejo de `core/ui/include/backlinedsp/ui/DesignText.h`.
// Coma decimal, menos tipográfico (U+2212), «+» en lo positivo cuando se pide, espacio antes de la unidad, «−∞» en
// silencio. El texto de valores que devuelve un plugin no pasa por aquí.

export const MINUS = '−';
export const INFINITY_TEXT = `${MINUS}∞`;

/** Número con coma decimal y menos U+2212; nunca da un cero negativo. `plus` antepone «+» a lo positivo y al cero. */
export function formatNumber(value: number, decimals = 1, plus = false): string {
  const digits = Math.abs(value).toFixed(Math.max(decimals, 0)).replace('.', ',');
  const zero = /^[0,]+$/.test(digits);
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
  return `${formatNumber(hz / 1000, 1).replace(/,0$/, '')} kHz`;
}

/** «2,7 ms». */
export function formatMsValue(ms: number, decimals = 1): string {
  return `${formatNumber(ms, decimals)} ms`;
}

/** Porcentaje de una fracción 0..1: «50 %». */
export function formatPercent(fraction: number, decimals = 0): string {
  return `${formatNumber(fraction * 100, decimals)} %`;
}
