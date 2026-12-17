// WS-110: texto del banner mientras el remoto reintenta la conexión con el motor.

import { t } from './i18n';

/** «Reconectando con el motor… 12 s» (sin tiempo en el primer segundo). */
export function reconnectingText(sinceMs: number | null, nowMs: number): string {
  const seconds = sinceMs === null ? 0 : Math.floor(Math.max(0, nowMs - sinceMs) / 1000);
  if (seconds < 1) return t('remote.reconnect.text');
  if (seconds < 60) return t('remote.reconnect.seconds', { seconds });
  return t('remote.reconnect.minutes', { minutes: Math.floor(seconds / 60), seconds: seconds % 60 });
}

/** El banner entero («Reconectando con el motor… 12 s El audio sigue; …»): una plantilla por caso, sin juntar trozos. */
export function reconnectingBanner(sinceMs: number | null, nowMs: number): string {
  const seconds = sinceMs === null ? 0 : Math.floor(Math.max(0, nowMs - sinceMs) / 1000);
  if (seconds < 1) return t('remote.reconnect.banner');
  if (seconds < 60) return t('remote.reconnect.bannerSeconds', { seconds });
  return t('remote.reconnect.bannerMinutes', { minutes: Math.floor(seconds / 60), seconds: seconds % 60 });
}
