// Lanza la prueba de integración contra el motor real. Busca backlinedsp-free en el árbol de build (o en
// BACKLINEDSP_ENGINE_EXE) y exige `dist/` construido. No abre ventanas ni navegador: el motor va con --headless.
import { existsSync } from 'node:fs';
import { spawnSync } from 'node:child_process';
import { join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = resolve(fileURLToPath(new URL('..', import.meta.url)));
const repo = resolve(root, '..');
const candidates = [
  process.env.BACKLINEDSP_ENGINE_EXE,
  join(repo, 'build', 'win-msvc', 'free', 'backlinedsp-free_artefacts', 'Release', 'backlinedsp-free.exe'),
  join(repo, 'build', 'win-msvc', 'free', 'backlinedsp-free_artefacts', 'release', 'backlinedsp-free.exe'),
  join(repo, 'build', 'mac-clang', 'free', 'backlinedsp-free_artefacts', 'Release', 'BacklineDSP Free.app', 'Contents', 'MacOS', 'BacklineDSP Free'),
  join(repo, 'build', 'linux-gcc', 'free', 'backlinedsp-free_artefacts', 'Release', 'backlinedsp-free')
].filter(Boolean);

const exe = candidates.find((path) => existsSync(path));
if (!exe) {
  console.error('No encuentro backlinedsp-free. Compílalo (tools/build.sh --target backlinedsp-free) o define BACKLINEDSP_ENGINE_EXE.');
  process.exit(2);
}
if (!existsSync(join(root, 'dist', 'index.html'))) {
  console.error('Falta dist/: ejecuta npm run build antes.');
  process.exit(2);
}
console.log(`Motor: ${exe}`);
const vitest = join(root, 'node_modules', 'vitest', 'vitest.mjs');
const result = spawnSync(process.execPath, [vitest, 'run', 'tests/e2e.engine.test.ts', 'tests/e2e.relaunch.test.ts', ...process.argv.slice(2)], {
  cwd: root,
  stdio: 'inherit',
  env: { ...process.env, BACKLINEDSP_ENGINE_EXE: exe }
});
process.exit(result.status ?? 1);
