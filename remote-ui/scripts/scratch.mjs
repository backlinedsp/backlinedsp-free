// WS-250 (b): carpetas temporales del remoto (e2e, capturas, vitest) DENTRO del repositorio, nunca en la del sistema.
// Regla del proyecto (2026-11-21): nada se borra fuera del repositorio. Ningún otro archivo de remote-ui debe
// nombrar `os.tmpdir()`: `tools/check-boundaries.sh` (sección 4.3) avisa.
//
// - `scratchRoot()`: `BACKLINEDSP_TEST_TMP` si está DENTRO del repositorio (si no, avisa por stderr y la ignora);
//   por defecto `<repo>/build/tmp-tests/remote-ui`.
// - `makeScratchDir(prefijo)`: carpeta nueva y única bajo esa raíz.
// - `removeScratchDir(carpeta)`: la borra sólo si está bajo la raíz y no es ella misma un enlace o unión; si no, no hace nada.
// - `redirectSystemTmp()`: fija TEMP/TMP/TMPDIR/TEMPDIR de este proceso en `<raíz>/sys`, de modo que lo que lance
//   (motor, Chrome, el propio Node) también escribe dentro del repositorio.

import { lstatSync, mkdirSync, mkdtempSync, realpathSync, rmSync } from 'node:fs';
import { basename, dirname, isAbsolute, join, relative, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

export const repoRoot = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..');
const defaultRoot = join(repoRoot, 'build', 'tmp-tests', 'remote-ui');

// Ruta real de `path`, o null si no se puede decidir (enlace colgado, sin permisos…). Se parte de la ruta SIN normalizar los
// `..` (los rechaza `hasDotDot` antes): se sube hasta el ancestro más cercano que `lstat` ve (también un enlace o una unión
// colgados), se resuelve ése con `realpathSync` y se le añade el resto, que aún no existe. Un enlace colgado da null.
function realResolve(path) {
  let full = resolve(path);
  const rest = [];
  for (;;) {
    try {
      lstatSync(full);
      break; // existe, o es un enlace (aunque cuelgue)
    } catch {
      const parent = dirname(full);
      if (parent === full) return full;
      rest.unshift(basename(full));
      full = parent;
    }
  }
  try {
    return join(realpathSync(full), ...rest);
  } catch {
    return null;
  }
}

/** ¿La ruta, sin normalizar, lleva un segmento «..»? Nuestras rutas nunca lo llevan; con enlaces de por medio es ambiguo. */
function hasDotDot(path) {
  return String(path).split(/[\\/]+/).includes('..');
}

// Devuelve la ruta real de `child` si queda dentro de `parent`; null en cualquier otro caso (fuera, `..`, enlace dudoso).
function resolveInside(parent, child) {
  if (!child || hasDotDot(child)) return null;
  const realParent = realResolve(parent);
  const realChild = realResolve(child);
  if (realParent === null || realChild === null) return null;
  const rel = relative(realParent, realChild);
  return rel !== '' && !rel.startsWith('..') && !isAbsolute(rel) ? realChild : null;
}

function inside(parent, child) {
  return resolveInside(parent, child) !== null;
}

let warned = false;
export function scratchRoot() {
  const wanted = process.env.BACKLINEDSP_TEST_TMP;
  if (wanted && wanted !== '') {
    if (inside(repoRoot, wanted)) return resolve(wanted);
    if (!warned) {
      warned = true;
      process.stderr.write(`scratch: BACKLINEDSP_TEST_TMP (${wanted}) está fuera del repositorio; se usa ${defaultRoot}\n`);
    }
  }
  return defaultRoot;
}

export function makeScratchDir(prefix) {
  const root = scratchRoot();
  mkdirSync(root, { recursive: true });
  return mkdtempSync(join(root, prefix));
}

// ¿La ruta pedida es ella misma un enlace simbólico o una unión? (M1 de la QA de b: borraría el destino, no el enlace.)
function isLink(path) {
  try {
    return lstatSync(path).isSymbolicLink();
  } catch {
    return false;
  }
}

export function removeScratchDir(dir, options = {}) {
  if (dir && isLink(dir)) return false; // un enlace no se borra: el contrato es «borra esta carpeta», no su destino
  const real = resolveInside(scratchRoot(), dir);
  if (real === null) return false;
  rmSync(real, { recursive: true, force: true, ...options }); // se borra lo ya resuelto y comprobado, no la cadena original
  return true;
}

export function redirectSystemTmp() {
  const sys = join(scratchRoot(), 'sys');
  mkdirSync(sys, { recursive: true });
  for (const name of ['TEMP', 'TMP', 'TMPDIR', 'TEMPDIR']) process.env[name] = sys;
  return sys;
}
