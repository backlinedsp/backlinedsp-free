// WS-250 (b): las guardas de scripts/scratch.mjs (nada se borra fuera de la raíz de temporales ni fuera del repositorio).
// Todo ocurre bajo build/tmp-ws-250/ (dentro del repositorio); nunca se crea ni se borra nada fuera de él.

import { existsSync, lstatSync, mkdirSync, mkdtempSync, rmSync, rmdirSync, symlinkSync, writeFileSync } from 'node:fs';
import { dirname, join, resolve, sep } from 'node:path';
import { fileURLToPath } from 'node:url';
import { afterAll, afterEach, beforeAll, describe, expect, it } from 'vitest';
import { makeScratchDir, redirectSystemTmp, removeScratchDir, repoRoot, scratchRoot } from '../scripts/scratch.mjs';

const sandbox = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..', 'build', 'tmp-ws-250', 'scratch-unit');
const VARS = ['BACKLINEDSP_TEST_TMP', 'TEMP', 'TMP', 'TMPDIR', 'TEMPDIR'];
const saved: Record<string, string | undefined> = {};
let work = '';
let root = '';

beforeAll(() => {
  mkdirSync(sandbox, { recursive: true });
  for (const name of VARS) saved[name] = process.env[name];
});

function freshWork(): void {
  work = mkdtempSync(join(sandbox, 'caso-'));
  root = join(work, 'raiz');
  mkdirSync(root);
  process.env.BACKLINEDSP_TEST_TMP = root;
}

afterEach(() => {
  for (const name of VARS) {
    if (saved[name] === undefined) delete process.env[name];
    else process.env[name] = saved[name];
  }
  if (work && work.startsWith(sandbox)) rmSync(work, { recursive: true, force: true });
  work = '';
});

afterAll(() => {
  // La carpeta del sandbox sólo se quita si está vacía (`rmdirSync` falla si no lo está); si no, se deja.
  try {
    rmdirSync(sandbox);
  } catch {
    /* no vacía u ocupada: se deja */
  }
});

describe('scratch.mjs: removeScratchDir', () => {
  it('borra una carpeta creada con makeScratchDir', () => {
    freshWork();
    const dir = makeScratchDir('ws250-');
    expect(dir.startsWith(root)).toBe(true);
    writeFileSync(join(dir, 'a.txt'), 'x');
    expect(removeScratchDir(dir)).toBe(true);
    expect(existsSync(dir)).toBe(false);
  });

  it('no borra una carpeta dentro del repositorio pero fuera de la raíz de scratch', () => {
    freshWork();
    const outside = join(work, 'fuera');
    mkdirSync(outside);
    writeFileSync(join(outside, 'a.txt'), 'x');
    expect(removeScratchDir(outside)).toBe(false);
    expect(existsSync(join(outside, 'a.txt'))).toBe(true);
  });

  it('no borra la raíz misma', () => {
    freshWork();
    writeFileSync(join(root, 'a.txt'), 'x');
    expect(removeScratchDir(root)).toBe(false);
    expect(existsSync(join(root, 'a.txt'))).toBe(true);
  });

  it('no borra una ruta con .. que sale de la raíz', () => {
    freshWork();
    const outside = join(work, 'fuera');
    mkdirSync(outside);
    expect(removeScratchDir(join(root, 'x', '..', '..', 'fuera'))).toBe(false);
    expect(existsSync(outside)).toBe(true);
  });

  it('con undefined o vacío no hace nada', () => {
    freshWork();
    writeFileSync(join(root, 'a.txt'), 'x');
    expect(removeScratchDir(undefined)).toBe(false);
    expect(removeScratchDir('')).toBe(false);
    expect(existsSync(join(root, 'a.txt'))).toBe(true);
  });

  it('no sigue una unión (junction) de la raíz hacia fuera de ella', () => {
    freshWork();
    const outside = join(work, 'fuera');
    mkdirSync(outside);
    writeFileSync(join(outside, 'a.txt'), 'x');
    const link = join(root, 'enlace');
    try {
      symlinkSync(outside, link, 'junction'); // sin privilegios en Windows; en POSIX es un enlace simbólico
    } catch (error) {
      console.warn(`no se pudo crear la unión (${(error as NodeJS.ErrnoException).code}): caso no probado`);
      return;
    }
    expect(removeScratchDir(join(link, 'a.txt'))).toBe(false);
    expect(removeScratchDir(link)).toBe(false);
    expect(existsSync(join(outside, 'a.txt'))).toBe(true);
  });
});

describe('scratch.mjs: enlaces y uniones (H1, H2)', () => {
  // Crea `raíz/enlace` → `destino` (unión en Windows, enlace simbólico en POSIX); false si el sistema no deja crearla.
  function link(destino: string): boolean {
    try {
      symlinkSync(destino, join(root, 'enlace'), 'junction');
      return true;
    } catch (error) {
      console.warn(`no se pudo crear la unión (${(error as NodeJS.ErrnoException).code}): caso no probado`);
      return false;
    }
  }

  it('H1: un «..» tras una unión no se normaliza antes de resolver el enlace', () => {
    freshWork();
    const outside = join(work, 'fuera');
    mkdirSync(join(outside, 'sub'), { recursive: true });
    const victim = join(outside, 'victima.txt'); // dentro del repositorio, fuera de la raíz de scratch
    writeFileSync(victim, 'x');
    if (!link(join(outside, 'sub'))) return;
    // Sin normalizar: raíz/enlace/../victima.txt = fuera/sub/../victima.txt = fuera/victima.txt
    expect(removeScratchDir(`${root}${sep}enlace${sep}..${sep}victima.txt`)).toBe(false);
    expect(existsSync(victim)).toBe(true);
  });

  it('H2: una unión colgada (destino inexistente) no deja pasar nada', () => {
    freshWork();
    const outside = join(work, 'fuera');
    const target = join(outside, 'destino');
    mkdirSync(target, { recursive: true });
    if (!link(target)) return;
    rmdirSync(target); // la unión queda colgada; el destino estaba fuera de la raíz
    expect(removeScratchDir(join(root, 'enlace', 'x'))).toBe(false);
    expect(removeScratchDir(join(root, 'enlace'))).toBe(false);
    expect(existsSync(outside)).toBe(true);
  });

  it('M1: un enlace dentro de la raíz hacia otra carpeta de la raíz no se borra ni borra su destino', () => {
    freshWork();
    const hermano = join(root, 'hermano');
    mkdirSync(hermano);
    writeFileSync(join(hermano, 'dato.txt'), 'x');
    if (!link(hermano)) return;
    expect(removeScratchDir(join(root, 'enlace'))).toBe(false);
    expect(existsSync(join(hermano, 'dato.txt'))).toBe(true);
    expect(lstatSync(join(root, 'enlace')).isSymbolicLink()).toBe(true); // el enlace sigue ahí
    expect(removeScratchDir(hermano)).toBe(true); // la carpeta real sí se borra
  });

  it('una ruta con un segmento «..» se rechaza aunque quede dentro de la raíz', () => {
    freshWork();
    const dir = makeScratchDir('ws250-');
    expect(removeScratchDir(`${root}${sep}x${sep}..${sep}${dir.slice(root.length + 1)}`)).toBe(false);
    expect(existsSync(dir)).toBe(true);
  });
});

describe('scratch.mjs: scratchRoot y redirectSystemTmp', () => {
  it('ignora BACKLINEDSP_TEST_TMP fuera del repositorio y acepta uno dentro', () => {
    freshWork();
    expect(scratchRoot()).toBe(resolve(root)); // dentro: se acepta
    const outside = resolve(repoRoot, '..', 'otra-carpeta-fuera-del-repositorio');
    process.env.BACKLINEDSP_TEST_TMP = outside;
    const root2 = scratchRoot();
    expect(root2).not.toBe(outside);
    expect(root2).toBe(join(repoRoot, 'build', 'tmp-tests', 'remote-ui'));
  });

  it('la raíz del repositorio misma o un padre no valen', () => {
    freshWork();
    process.env.BACKLINEDSP_TEST_TMP = repoRoot;
    expect(scratchRoot()).toBe(join(repoRoot, 'build', 'tmp-tests', 'remote-ui'));
  });

  it('redirectSystemTmp deja TEMP, TMP, TMPDIR y TEMPDIR bajo la raíz', () => {
    freshWork();
    const sys = redirectSystemTmp();
    expect(sys).toBe(join(root, 'sys'));
    expect(existsSync(sys)).toBe(true);
    for (const name of ['TEMP', 'TMP', 'TMPDIR', 'TEMPDIR']) expect(process.env[name]).toBe(sys);
  });
});
