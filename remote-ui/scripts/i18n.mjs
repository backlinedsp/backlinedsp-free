// WS-311: genera de `i18n/` lo que el remoto necesita en el build, sin dependencias.
//  - `src/i18n.generated/catalogs.ts`: los catálogos de `i18n/remote/<idioma>.json` y las listas de idiomas
//    (PUBLISHED_LANGUAGES sale de las claves de `i18n/languages.json`; CATALOG_LANGUAGES, de las carpetas con catálogo).
//  - `src/i18n.generated/engineCatalogs.ts`, `ENGINE_CATALOGS` (WS-334 2c, 3b): de `i18n/engine/<idioma>.json` sólo las familias `engine.error.`,
//    `engine.notice.`, `engine.cause.` y `engine.status.` (lo que el motor publica con `code` + `args`, también los textos libres del estado).
//  - `public/manifest.<idioma>.webmanifest` de cada idioma con catálogo distinto del español: el manifiesto base
//    (`public/manifest.webmanifest`, en español) con `name`, `short_name`, `description` y `lang` del idioma.
// Uso: `node scripts/i18n.mjs` (escribe sólo lo que cambia) o `node scripts/i18n.mjs --check` (sale con 1 si algo está
// desactualizado, sin escribir). Lo enganchan los `pre*` de `npm run dev|build|test|check`.
import { existsSync, mkdirSync, readFileSync, readdirSync, writeFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = resolve(fileURLToPath(new URL('..', import.meta.url)));
const i18nDir = resolve(root, '..', 'i18n');
const BASE = 'es';
/** Familias del catálogo del motor que el remoto incrusta (ADR-0019 §9, enmienda WS-334). */
const ENGINE_PREFIXES = ['engine.error.', 'engine.notice.', 'engine.cause.', 'engine.status.'];

function readJson(path) {
  return JSON.parse(readFileSync(path, 'utf-8'));
}

/** Pura: lo que debe contener cada archivo generado, como `{ ruta relativa: texto }`. */
export function plan() {
  const languages = readJson(join(i18nDir, 'languages.json'));
  const published = Object.keys(languages).sort();
  // WS-344: nombre de cada idioma en su propia lengua (selector de Ajustes). Sin `name` se queda el código.
  const names = Object.fromEntries(published.map((code) => [code, typeof languages[code].name === 'string' ? languages[code].name : code]));
  // WS-343 (T2): separador decimal de cada idioma publicado, de `languages.json` (`decimal`), no de `Intl`. Sin él, «.».
  const decimals = Object.fromEntries(published.map((code) => [code, typeof languages[code].decimal === 'string' && languages[code].decimal !== '' ? languages[code].decimal : '.']));
  const remoteDir = join(i18nDir, 'remote');
  const catalogs = {};
  for (const file of readdirSync(remoteDir).filter((f) => f.endsWith('.json')).sort()) {
    const code = file.slice(0, -'.json'.length);
    const catalog = readJson(join(remoteDir, file));
    const entries = Object.entries(catalog).sort(([a], [b]) => (a < b ? -1 : a > b ? 1 : 0));
    for (const [key, value] of entries) {
      if (typeof value !== 'string') throw new Error(`i18n/remote/${file}: «${key}» no es un texto`);
    }
    catalogs[code] = Object.fromEntries(entries);
  }
  if (!catalogs[BASE]) throw new Error('falta i18n/remote/es.json (el español es la fuente)');
  const codes = Object.keys(catalogs).sort();
  const engineDir = join(i18nDir, 'engine');
  const engineCatalogs = {};
  for (const file of readdirSync(engineDir).filter((f) => f.endsWith('.json')).sort()) {
    const catalog = readJson(join(engineDir, file));
    const entries = Object.entries(catalog)
      .filter(([key]) => ENGINE_PREFIXES.some((p) => key.startsWith(p)))
      .sort(([a], [b]) => (a < b ? -1 : a > b ? 1 : 0));
    for (const [key, value] of entries) {
      if (typeof value !== 'string') throw new Error(`i18n/engine/${file}: «${key}» no es un texto`);
    }
    engineCatalogs[file.slice(0, -'.json'.length)] = entries;
  }
  if (!engineCatalogs[BASE]) throw new Error('falta i18n/engine/es.json (el español es la fuente)');
  const lines = [
    '// GENERADO por scripts/i18n.mjs a partir de ../i18n/languages.json y ../i18n/remote/*.json (WS-311). No editar a mano:',
    '// `npm run build`, `npm test` y `npm run dev` lo regeneran; `node scripts/i18n.mjs --check` comprueba que está al día.',
    '',
    '/** Idiomas publicados (las claves de `i18n/languages.json`): los únicos que elige el navegador. */',
    `export const PUBLISHED_LANGUAGES: readonly string[] = ${JSON.stringify(published)};`,
    '/** Nombre de cada idioma publicado en su propia lengua («Español», «English»), de `i18n/languages.json`: no se traduce. */',
    `export const LANGUAGE_NAMES: Readonly<Record<string, string>> = ${JSON.stringify(names)};`,
    '/** Separador decimal de cada idioma publicado, de `i18n/languages.json` (`decimal`): lo usa `trJson` para los números (WS-343). */',
    `export const DECIMAL_SEPARATORS: Readonly<Record<string, string>> = ${JSON.stringify(decimals)};`,
    '/** Idiomas con catálogo de `i18n/remote/`, publicados o no: los que acepta una petición explícita `?lang=`. */',
    `export const CATALOG_LANGUAGES: readonly string[] = ${JSON.stringify(codes)};`,
    '',
    'export const CATALOGS: Readonly<Record<string, Readonly<Record<string, string>>>> = {'
  ];
  codes.forEach((code, index) => {
    lines.push(`  ${JSON.stringify(code)}: {`);
    const entries = Object.entries(catalogs[code]);
    entries.forEach(([key, value], i) => lines.push(`    ${JSON.stringify(key)}: ${JSON.stringify(value)}${i < entries.length - 1 ? ',' : ''}`));
    lines.push(`  }${index < codes.length - 1 ? ',' : ''}`);
  });
  lines.push('};', '');
  const engineLines = [
    '// GENERADO por scripts/i18n.mjs a partir de ../i18n/engine/*.json (WS-334). No editar a mano: lo regeneran `npm run build|test|dev`.',
    '// Aparte de `catalogs.ts` porque son textos del MOTOR (el remoto los muestra tal cual los compone `trJson`), no del remoto.',
    '',
    '/** Catálogo del motor (`i18n/engine/`), sólo `engine.error.*`, `engine.notice.*` y `engine.cause.*`: lo que compone `trJson`. */',
    'export const ENGINE_CATALOGS: Readonly<Record<string, Readonly<Record<string, string>>>> = {'
  ];
  const engineCodes = Object.keys(engineCatalogs).sort();
  engineCodes.forEach((code, index) => {
    engineLines.push(`  ${JSON.stringify(code)}: {`);
    const entries = engineCatalogs[code];
    entries.forEach(([key, value], i) => engineLines.push(`    ${JSON.stringify(key)}: ${JSON.stringify(value)}${i < entries.length - 1 ? ',' : ''}`));
    engineLines.push(`  }${index < engineCodes.length - 1 ? ',' : ''}`);
  });
  engineLines.push('};', '');
  const files = {
    'src/i18n.generated/catalogs.ts': lines.join('\n'),
    'src/i18n.generated/engineCatalogs.ts': engineLines.join('\n')
  };

  const base = readJson(join(root, 'public', 'manifest.webmanifest'));
  for (const code of codes.filter((c) => c !== BASE)) {
    const c = catalogs[code];
    const manifest = { ...base, name: c['remote.app.title'] ?? base.name, description: c['remote.manifest.description'] ?? base.description, lang: code };
    files[`public/manifest.${code}.webmanifest`] = `${JSON.stringify(manifest, null, 2)}\n`;
  }
  return files;
}

function main() {
  const check = process.argv.includes('--check');
  const stale = [];
  for (const [rel, text] of Object.entries(plan())) {
    const path = join(root, rel);
    if (existsSync(path) && readFileSync(path, 'utf-8') === text) continue;
    if (check) stale.push(rel);
    else {
      mkdirSync(dirname(path), { recursive: true });
      writeFileSync(path, text, 'utf-8');
      console.log(`i18n: escrito ${rel}`);
    }
  }
  if (stale.length > 0) {
    console.error(`i18n: desactualizado (ejecuta node scripts/i18n.mjs): ${stale.join(', ')}`);
    process.exit(1);
  }
}

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) main();
