// WS-334 (2c): texto de un error o aviso del motor en el idioma del remoto (ADR-0019 §9). El motor publica `code` + `args` y,
// como respaldo, `message` en español. Espejo de `composeEngineText` del escritorio (core/ui/src/rack/EngineText.cpp):
// con `args` y una clave `engine.<tipo>.<code>` en el catálogo incrustado, el texto compuesto; si no, `message` tal cual.
// La identidad de un aviso (deduplicación, decisiones de estado) sale siempre de `code`/`message`, nunca de este texto.

import { trJson } from './i18n';
import type { JsonValue } from './types';

export type EngineTextKind = 'error' | 'notice' | 'status';

export function composeEngineText(kind: EngineTextKind, code: string, args: Record<string, JsonValue> | undefined, message: string): string {
  if (args === undefined || !code) return message;
  return trJson(`engine.${kind}.${code}`, args) ?? message;
}

/**
 * WS-334 (3b): un texto libre del ESTADO del motor (`engine.audio.lastError`, `control.lastError`) en el idioma del remoto. El motor
 * publica al lado `…Code` (`audio.lastError`, `control.lastError`) y `…Args` (`{ cause: { code, args } }`); la plantilla
 * `engine.status.<code>` es sólo `{cause}` y la causa se compone con `engine.cause.<code>`. Sin `…Code`, con `…Args` que no son un
 * objeto, con una causa o un código desconocidos (un motor más nuevo) o sin texto → `message` tal cual (un motor anterior, o un texto
 * del driver o del sistema, que no se traduce). Espejo de `composeStatusText` del escritorio.
 */
export function composeStatusText(field: string, code: unknown, args: unknown, message: string): string {
  // `field` es el código fijo del campo (como en el escritorio): un `…Code` distinto se ignora y sale el texto del motor
  if (!message || code !== field || !isObject(args) || !isObject(args.cause)) return message; // la causa es siempre un objeto
  return composeEngineText('status', code, args as Record<string, JsonValue>, message);
}

function isObject(value: unknown): value is Record<string, unknown> {
  return typeof value === 'object' && value !== null && !Array.isArray(value);
}
