// Textos del remoto por clave (WS-311, ADR-0019 §1, §4, §6, §7 y B.2). Espejo reducido de `backlinedsp::i18n` del escritorio
// (`core/src/i18n/I18n.cpp`): marcadores `{name}` con `{{` y `}}` para llaves literales, plurales con sufijo de categoría
// (`_one`, `_other`…) elegida por el argumento `count`, cadena de reserva `idioma → idioma base → en → es` y el
// pseudo-idioma `qps-ploc` (generado del español). Sin dependencias: los catálogos los genera `scripts/i18n.mjs` de `i18n/`.
// Lógica pura y síncrona; el idioma vigente vive en este módulo y `locale` avisa de los cambios (App.svelte repinta con
// `{#key $locale}`).

import { writable, type Readable } from 'svelte/store';
import { CATALOGS, DECIMAL_SEPARATORS } from '../i18n.generated/catalogs';
import { ENGINE_CATALOGS } from '../i18n.generated/engineCatalogs';

export type ArgValue = string | number;
export type Args = Readonly<Record<string, ArgValue>>;

export const BASE_LANGUAGE = 'es';
export const FALLBACK_LANGUAGE = 'en';
export const PSEUDO_LANGUAGE = 'qps-ploc';

const MISSING_OPEN = '⟦';
const MISSING_CLOSE = '⟧';
const MARKER = /^[A-Za-z0-9_.-]+$/;

let current = BASE_LANGUAGE;
const store = writable<string>(BASE_LANGUAGE);
const warned = new Set<string>();
let onWarning: ((message: string) => void) | null = (message) => console.warn(`[i18n] ${message}`);

/** Idioma vigente como store: la interfaz se repinta al instante cuando cambia. */
export const locale: Readable<string> = { subscribe: store.subscribe };

/** Idioma vigente (`es` mientras nadie llame a `setLanguage`). */
export function language(): string {
  return current;
}

/** Idiomas con catálogo incrustado (publicados o no), sin el pseudo-idioma. */
export function catalogLanguages(): string[] {
  return Object.keys(CATALOGS).sort();
}

function catalogOf(code: string): Readonly<Record<string, string>> | undefined {
  return CATALOGS[code];
}

/** Código del catálogo que corresponde a `code`: exacto (sin mirar mayúsculas) y, si no, el mismo idioma base. */
function resolveCatalog(code: string): string | null {
  if (code.toLowerCase() === PSEUDO_LANGUAGE) return PSEUDO_LANGUAGE;
  const lower = code.toLowerCase();
  const exact = catalogLanguages().find((c) => c.toLowerCase() === lower);
  if (exact) return exact;
  const base = lower.split('-')[0];
  return catalogLanguages().find((c) => c.toLowerCase().split('-')[0] === base) ?? null;
}

/** Cambia el idioma (cualquier catálogo incrustado o `qps-ploc`). `false` si no hay catálogo: se queda el anterior. */
export function setLanguage(code: string): boolean {
  const resolved = resolveCatalog(code.trim().replace(/_/g, '-'));
  if (!resolved) return false;
  if (resolved !== current) {
    current = resolved;
    store.set(resolved);
  }
  return true;
}

/** Vuelve a `es` y olvida los avisos (el `setup` de vitest lo llama antes de cada caso). */
export function resetForTests(): void {
  current = BASE_LANGUAGE;
  store.set(BASE_LANGUAGE);
  warned.clear();
  engineCatalogsOverride = null;
  decimalOverride = null;
  onWarning = (message) => console.warn(`[i18n] ${message}`);
}

/** Sustituye el receptor de avisos de claves ausentes (`null` los silencia). */
export function setWarningHandler(handler: ((message: string) => void) | null): void {
  onWarning = handler;
}

function warnOnce(key: string, message: string): void {
  if (warned.has(key)) return;
  warned.add(key);
  onWarning?.(message);
}

/** Cadena de reserva de un idioma: él mismo → su idioma base → otras variantes → `en` → `es`. El pseudo-idioma sólo usa `es`. */
export function fallbackChain(code: string): string[] {
  if (code === PSEUDO_LANGUAGE) return [BASE_LANGUAGE];
  const chain: string[] = [];
  const push = (c: string) => {
    if (!chain.includes(c)) chain.push(c);
  };
  push(code);
  const base = code.split('-')[0];
  push(base);
  for (const c of catalogLanguages()) if (c.split('-')[0] === base) push(c);
  push(FALLBACK_LANGUAGE);
  push(BASE_LANGUAGE);
  return chain;
}

/** Categoría de plural de `count` en `code` («one», «other»…). Un número no entero es siempre «other». */
export function pluralCategory(code: string, count: number): string {
  if (!Number.isInteger(count)) return 'other';
  try {
    return new Intl.PluralRules(code === PSEUDO_LANGUAGE ? BASE_LANGUAGE : code).select(count);
  } catch {
    return count === 1 ? 'one' : 'other';
  }
}

type CatalogSource = (code: string) => Readonly<Record<string, string>> | undefined;

function lookupIn(source: CatalogSource, key: string, count: number | null): string | null {
  for (const code of fallbackChain(current)) {
    const catalog = source(code);
    if (!catalog) continue;
    if (count !== null) {
      const category = pluralCategory(code, count);
      if (category !== 'other' && catalog[`${key}_${category}`] !== undefined) return catalog[`${key}_${category}`];
      if (catalog[`${key}_other`] !== undefined) return catalog[`${key}_other`];
    }
    if (catalog[key] !== undefined) return catalog[key];
  }
  return null;
}

function lookup(key: string, count: number | null): string | null {
  return lookupIn(catalogOf, key, count);
}

/** Sustituye `{nombre}`; `{{` y `}}` dan llaves literales; un marcador sin argumento se queda visible. */
export function interpolate(template: string, args: Args = {}): string {
  let out = '';
  for (let i = 0; i < template.length; i++) {
    const c = template[i];
    if ((c === '{' || c === '}') && template[i + 1] === c) {
      out += c;
      i++;
    } else if (c === '{') {
      const close = template.indexOf('}', i + 1);
      const name = close > i + 1 ? template.slice(i + 1, close) : '';
      if (name && MARKER.test(name)) {
        out += Object.prototype.hasOwnProperty.call(args, name) ? String(args[name]) : `{${name}}`;
        i = close;
      } else out += c;
    } else out += c;
  }
  return out;
}

const PSEUDO_FROM = 'aeiouAEIOU';
const PSEUDO_TO = 'áéíóúÁÉÍÓÚ';

/** `qps-ploc`: acentos en las vocales ASCII, relleno hasta +35 % de la plantilla y ⟦ ⟧; los marcadores no se tocan. */
export function pseudoLocalize(template: string): string {
  let out = MISSING_OPEN;
  for (let i = 0; i < template.length; i++) {
    const c = template[i];
    if ((c === '{' || c === '}') && template[i + 1] === c) {
      out += c + c;
      i++;
    } else if (c === '{') {
      const close = template.indexOf('}', i + 1);
      const name = close > i + 1 ? template.slice(i + 1, close) : '';
      if (name && MARKER.test(name)) {
        out += template.slice(i, close + 1);
        i = close;
      } else out += c;
    } else {
      const at = PSEUDO_FROM.indexOf(c);
      out += at >= 0 ? PSEUDO_TO[at] : c;
    }
  }
  const extra = Math.max(1, Math.ceil((Array.from(template).length * 35) / 100));
  return out + '~'.repeat(extra) + MISSING_CLOSE;
}

/** ¿Hay texto para `key` (o alguna de sus variantes de plural) en la cadena de reserva del idioma vigente? */
export function has(key: string): boolean {
  const suffixes = ['', '_zero', '_one', '_two', '_few', '_many', '_other'];
  return fallbackChain(current).some((code) => suffixes.some((s) => catalogOf(code)?.[`${key}${s}`] !== undefined));
}

/** Texto de `key` en el idioma vigente con la cadena de reserva de ADR-0019 §6. Nunca lanza. */
export function t(key: string, args: Args = {}): string {
  try {
    const raw = args.count;
    const count = typeof raw === 'number' && Number.isFinite(raw) ? raw : null;
    const text = lookup(key, count);
    if (text === null) {
      warnOnce(key, `clave sin texto en ningún idioma: «${key}»`);
      return `${MISSING_OPEN}${key}${MISSING_CLOSE}`;
    }
    return interpolate(current === PSEUDO_LANGUAGE ? pseudoLocalize(text) : text, args);
  } catch {
    return `${MISSING_OPEN}${key}${MISSING_CLOSE}`;
  }
}

// --- trJson (WS-334, ADR-0019 §9): espejo de `backlinedsp::i18n::trJson` (core/include/backlinedsp/i18n/I18n.h) ---------------
// Compone una clave del catálogo del motor (`engine.error.*`, `engine.notice.*`, `engine.cause.*`) con los `args` que el motor
// publica junto a un error o aviso. Mismas reglas que el de C++: `form` elige `clave.<form>`; textos y números tal cual
// (`count` entero elige el plural; si `count` no es un número, `null`); un objeto `{code, args}` es una causa que se compone
// antes con `causePrefix + code` y entra como texto (hasta dos niveles: una causa dentro de una causa; un tercero da `null`);
// un objeto con la clave `number` es un OBJETO NÚMERO `{number, decimals[, sign]}` (no una causa, vale en cualquier nivel y
// gana aunque lleve también `code`) y se escribe con `decimals` decimales fijos (WS-343). `null` si `args` no es un objeto, si
// la clave no está en ningún idioma de la cadena de reserva o si un marcador no tiene valor. Los valores nunca se vuelven a leer
// como plantilla. La tabla de casos compartida con C++ es `core/tests/i18n/data/trjson-cases.json`.

const ENGINE_CAUSE_PREFIX = 'engine.cause.';
const NUMBER_PRECISION = 6;
const MAX_CAUSE_DEPTH = 2;
const MINUS = '−';

// Gancho SÓLO para tests (T3): sustituye los catálogos del motor y los separadores decimales por los de la tabla de casos.
let engineCatalogsOverride: Readonly<Record<string, Readonly<Record<string, string>>>> | null = null;
let decimalOverride: Readonly<Record<string, string>> | null = null;

/** Sólo para tests: usa estos catálogos del motor y separadores decimales en vez de los generados (`null` los restaura). */
export function setEngineCatalogsForTests(
  catalogs: Readonly<Record<string, Readonly<Record<string, string>>>> | null,
  decimals: Readonly<Record<string, string>> | null = null
): void {
  engineCatalogsOverride = catalogs;
  decimalOverride = decimals;
}

function engineCatalogOf(code: string): Readonly<Record<string, string>> | undefined {
  return (engineCatalogsOverride ?? ENGINE_CATALOGS)[code];
}

function isPlainObject(value: unknown): value is Record<string, unknown> {
  return typeof value === 'object' && value !== null && !Array.isArray(value);
}

/** Separador decimal del idioma vigente, de `i18n/languages.json` (no de `Intl`); el pseudo-idioma usa el del español. */
function decimalSeparator(): string {
  const table = decimalOverride ?? DECIMAL_SEPARATORS;
  const lang = current === PSEUDO_LANGUAGE ? BASE_LANGUAGE : current;
  return table[lang] ?? table[lang.split('-')[0]] ?? '.';
}

/** Entero tal cual; con decimales, hasta 6 sin ceros finales y con el separador del idioma (como `formatDouble` de C++). */
function formatNumber(n: number): string {
  if (!Number.isFinite(n)) return Number.isNaN(n) ? 'NaN' : n < 0 ? '-inf' : 'inf';
  if (Number.isInteger(n)) return String(n);
  let out = n.toFixed(NUMBER_PRECISION);
  if (out.includes('.')) out = out.replace(/0+$/, '').replace(/\.$/, '');
  if (out === '-0') out = '0';
  return out.replace('.', decimalSeparator());
}

/**
 * Objeto número `{number, decimals[, sign: "always"]}` → texto con `decimals` decimales fijos, el separador del idioma y el menos
 * U+2212 (también en −0). `null` si está mal formado: `number` no finito, `decimals` que no sea un entero de 0 a 3 o `sign`
 * distinto de «always». Las demás claves se ignoran. Espejo de `formatNumberObject` de C++.
 */
function formatNumberObject(object: Record<string, unknown>): string | null {
  const { number, decimals } = object;
  if (typeof number !== 'number' || !Number.isFinite(number)) return null;
  if (typeof decimals !== 'number' || !Number.isInteger(decimals) || decimals < 0 || decimals > 3) return null;
  let always = false;
  if ('sign' in object) {
    if (object.sign !== 'always') return null;
    always = true;
  }
  const text = Math.abs(number).toFixed(decimals).replace('.', decimalSeparator());
  if (number < 0 || Object.is(number, -0)) return MINUS + text;
  return always ? `+${text}` : text;
}

/** ¿Tiene valor todo marcador `{nombre}` de la plantilla? (mismas reglas de lectura que `interpolate`). */
function markersBound(template: string, args: Readonly<Record<string, string>>): boolean {
  for (let i = 0; i < template.length; i++) {
    const c = template[i];
    if ((c === '{' || c === '}') && template[i + 1] === c) {
      i++;
    } else if (c === '{') {
      const close = template.indexOf('}', i + 1);
      const name = close > i + 1 ? template.slice(i + 1, close) : '';
      if (name && MARKER.test(name)) {
        if (!Object.prototype.hasOwnProperty.call(args, name)) return false;
        i = close;
      }
    }
  }
  return true;
}

/** `depth`: nivel del objeto (0 el texto, 1 una causa, 2 una causa dentro de una causa: en ese último no caben más causas). */
function composeJsonObject(key: string, object: Record<string, unknown>, causePrefix: string, depth: number): string | null {
  let fullKey = key;
  if ('form' in object) {
    const form = object.form;
    if (typeof form !== 'string' || form === '') return null;
    fullKey += `.${form}`;
  }
  const values: Record<string, string> = Object.create(null);
  let count: number | null = null;
  for (const [name, value] of Object.entries(object)) {
    if (name === 'form') continue;
    if (name === 'count') {
      if (typeof value !== 'number') return null; // `count` elige el plural: si no es un número no hay forma segura de componer
      count = value;
    }
    if (typeof value === 'string') values[name] = value;
    else if (typeof value === 'number') values[name] = formatNumber(value);
    else if (isPlainObject(value)) {
      if ('number' in value) {
        const number = formatNumberObject(value); // un objeto número no es una causa y vale en cualquier nivel
        if (number === null) return null;
        values[name] = number;
        continue;
      }
      if (depth >= MAX_CAUSE_DEPTH) return null; // un tercer nivel de causas
      const code = value.code;
      if (typeof code !== 'string' || code === '') return null;
      const causeArgs = 'args' in value ? value.args : {};
      if (!isPlainObject(causeArgs)) return null;
      const cause = composeJsonObject(causePrefix + code, causeArgs, causePrefix, depth + 1);
      if (cause === null) return null;
      values[name] = cause;
    }
    // booleanos, null y listas no son argumentos: un marcador que dependa de ellos queda sin valor
  }
  const text = lookupIn(engineCatalogOf, fullKey, count);
  if (text === null || !markersBound(text, values)) return null;
  return interpolate(current === PSEUDO_LANGUAGE ? pseudoLocalize(text) : text, values);
}

/** Compone `key` con un objeto de argumentos del motor (ver arriba). `null` si no se puede; nunca lanza. */
export function trJson(key: string, args: unknown, causePrefix: string = ENGINE_CAUSE_PREFIX): string | null {
  try {
    return isPlainObject(args) ? composeJsonObject(key, args, causePrefix, 0) : null;
  } catch {
    return null;
  }
}
