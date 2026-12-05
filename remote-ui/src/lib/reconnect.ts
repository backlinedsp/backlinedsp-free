// WS-110: texto del banner mientras el remoto reintenta la conexión con el motor.

/** «Reconectando con el motor… 12 s» (sin tiempo en el primer segundo). */
export function reconnectingText(sinceMs: number | null, nowMs: number): string {
  const base = 'Reconectando con el motor…';
  if (sinceMs === null) return base;
  const seconds = Math.floor(Math.max(0, nowMs - sinceMs) / 1000);
  if (seconds < 1) return base;
  if (seconds < 60) return `${base} ${seconds} s`;
  return `${base} ${Math.floor(seconds / 60)} min ${seconds % 60} s`;
}
