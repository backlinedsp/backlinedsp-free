// Idioma inicial del remoto (WS-295 d, ADR-0019 §14). Misma regla que `resolveStartupLanguage` del escritorio:
// `?lang=` > idiomas del navegador (`navigator.languages`) > `en` > `es`. El navegador sólo elige idiomas publicados
// (`i18n/languages.json`); una petición explícita `?lang=` acepta cualquier idioma con catálogo, publicado o no, y `qps-ploc`
// sólo se acepta pedido por `?lang=`. Las listas de idiomas las genera `scripts/i18n.mjs` (WS-311). Lógica pura aparte del DOM.

import { t } from './i18n';
import { CATALOG_LANGUAGES, LANGUAGE_NAMES, PUBLISHED_LANGUAGES } from '../i18n.generated/catalogs';

/** Idiomas publicados (los únicos que eligen el navegador): las claves de `i18n/languages.json`, generadas. */
export { PUBLISHED_LANGUAGES };
/** Idiomas con catálogo, publicados o no (los que acepta una petición explícita `?lang=`, D9 de WS-221), generados. */
export { CATALOG_LANGUAGES };
// `remote.manifest.description` no se pide con `t()`: lo lee `scripts/i18n.mjs` para el manifiesto de cada idioma.
export const PSEUDO_LANGUAGE = 'qps-ploc';
const FALLBACK_LANGUAGE = 'en';
const BASE_LANGUAGE = 'es';

/** «es_ES», «ES-es», « pt-br » -> «es-ES», «es-ES», «pt-BR»; vacío si no parece un código. */
export function normalizeLanguageCode(code: string | null | undefined): string {
  const parts = (code ?? '').trim().replace(/_/g, '-').split('-').filter((p) => p.length > 0);
  if (parts.length === 0 || !/^[A-Za-z]{2,3}$/.test(parts[0])) return '';
  const out = [parts[0].toLowerCase()];
  if (out[0] === 'qps') return parts.join('-').toLowerCase(); // «qps-ploc»: pseudo-idioma, todo en minúsculas
  for (const part of parts.slice(1)) {
    if (/^[A-Za-z]{4}$/.test(part)) out.push(part[0].toUpperCase() + part.slice(1).toLowerCase());
    else if (/^[A-Za-z]{2}$/.test(part) || /^[0-9]{3}$/.test(part)) out.push(part.toUpperCase());
    else out.push(part.toLowerCase());
  }
  return out.join('-');
}

/** Código publicado que corresponde a `requested`: exacto y, si no, el mismo idioma base («pt-PT» -> «pt-BR»). */
export function matchLanguage(published: readonly string[], requested: string | null | undefined): string | null {
  const wanted = normalizeLanguageCode(requested);
  if (!wanted) return null;
  const lower = wanted.toLowerCase();
  const exact = published.find((p) => p.toLowerCase() === lower);
  if (exact) return exact;
  const base = lower.split('-')[0];
  return published.find((p) => p.toLowerCase().split('-')[0] === base) ?? null;
}

/** Idioma pedido en la URL (`?lang=en`), o `null` si no hay. No se valida contra lo publicado aquí. */
export function languageFromQuery(search: string): string | null {
  try {
    const value = normalizeLanguageCode(new URLSearchParams(search).get('lang'));
    return value || null;
  } catch {
    return null;
  }
}

export function resolveInitialLanguage(
  fromQuery: string | null,
  navigatorLanguages: readonly string[],
  published: readonly string[] = PUBLISHED_LANGUAGES,
  withCatalog: readonly string[] = published // quien pide idiomas sin publicar pasa `CATALOG_LANGUAGES` (App.svelte)
): string {
  if (fromQuery && normalizeLanguageCode(fromQuery).toLowerCase() === PSEUDO_LANGUAGE) return PSEUDO_LANGUAGE;
  // Petición explícita (D9): cualquier idioma con catálogo, aunque no esté publicado (coincidencia exacta).
  const explicit = normalizeLanguageCode(fromQuery).toLowerCase();
  if (explicit && !published.some((p) => p.toLowerCase() === explicit)) {
    const own = withCatalog.find((c) => c.toLowerCase() === explicit);
    if (own) return own;
  }
  const asked = matchLanguage(published, fromQuery);
  if (asked) return asked;
  for (const language of navigatorLanguages) {
    const match = matchLanguage(published, language);
    if (match) return match;
  }
  const fallback = matchLanguage(published, FALLBACK_LANGUAGE);
  if (fallback && fallback.toLowerCase() === FALLBACK_LANGUAGE) return fallback;
  return BASE_LANGUAGE;
}

/** Escribe `<html lang>`. */
export function applyLanguage(root: HTMLElement, language: string): void {
  root.lang = language;
}

/**
 * Lo del documento que sigue al idioma (WS-311): `<html lang>`, el título, la descripción y el manifiesto. El manifiesto de
 * cada idioma con catálogo lo genera `scripts/i18n.mjs` (`manifest.<idioma>.webmanifest`); el español y el pseudo-idioma
 * usan el base. Debe llamarse con el idioma ya fijado en `i18n.ts`.
 */
export function applyDocumentLanguage(doc: Document, language: string): void {
  applyLanguage(doc.documentElement, language);
  doc.title = t('remote.app.title');
  doc.querySelector('meta[name="description"]')?.setAttribute('content', t('remote.app.description'));
  const link = doc.querySelector('link[rel="manifest"]');
  if (link && language !== BASE_LANGUAGE && CATALOG_LANGUAGES.includes(language)) {
    link.setAttribute('href', new URL(`manifest.${language}.webmanifest`, (link as HTMLLinkElement).href).href);
  }
}

// --- WS-344: idioma elegido en Ajustes, por dispositivo -------------------------------------------------------------------

/** Clave del navegador donde se guarda el idioma elegido en este dispositivo (no viaja al motor ni a la app de escritorio). */
export const LANGUAGE_KEY = 'backlinedsp.remote.language';

/** Idioma guardado en este dispositivo, normalizado; `null` si no hay, no parece un código o no hay almacenamiento. */
export function loadLanguage(storage: Pick<Storage, 'getItem'> | null): string | null {
  try {
    return normalizeLanguageCode(storage?.getItem(LANGUAGE_KEY) ?? null) || null;
  } catch {
    return null;
  }
}

export function saveLanguage(storage: Pick<Storage, 'setItem'> | null, code: string): void {
  try {
    storage?.setItem(LANGUAGE_KEY, code);
  } catch {
    /* sin almacenamiento: vale para esta sesión */
  }
}

/**
 * Lista de idiomas que `?lang=` no pone y el navegador sí: lo guardado en el dispositivo va delante de `navigator.languages`
 * (la primera vez, sin nada guardado, manda el idioma del navegador, como siempre). `?lang=` sigue mandando sobre todo.
 */
export function preferredLanguages(saved: string | null, navigatorLanguages: readonly string[]): string[] {
  return saved ? [saved, ...navigatorLanguages] : [...navigatorLanguages];
}

export interface LanguageOption {
  code: string;
  /** Nombre en su propia lengua («Español», «English»): no se traduce, se encuentra aunque no se entienda la interfaz. */
  name: string;
}

/** Los idiomas del selector: los publicados, con el español primero, luego el inglés y el resto por código. */
export function languageOptions(
  published: readonly string[] = PUBLISHED_LANGUAGES,
  names: Readonly<Record<string, string>> = LANGUAGE_NAMES
): LanguageOption[] {
  const rank = (code: string) => (code === 'es' ? 0 : code === 'en' ? 1 : 2);
  return [...published]
    .filter((code) => code !== PSEUDO_LANGUAGE)
    .sort((a, b) => rank(a) - rank(b) || (a < b ? -1 : a > b ? 1 : 0))
    .map((code) => ({ code, name: names[code] ?? code }));
}
