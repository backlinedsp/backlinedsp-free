// Tamaño del build (JS + CSS) comprimido con gzip, para el objetivo de tamaño: bundle < 300 KB. Falla si lo supera.
import { readdirSync, readFileSync, statSync } from 'node:fs';
import { join, extname, relative } from 'node:path';
import { gzipSync } from 'node:zlib';
import { fileURLToPath } from 'node:url';

const LIMIT_BYTES = 300 * 1024;
const root = join(fileURLToPath(new URL('..', import.meta.url)), 'dist');

function walk(dir) {
  return readdirSync(dir).flatMap((name) => {
    const path = join(dir, name);
    return statSync(path).isDirectory() ? walk(path) : [path];
  });
}

const rows = [];
let totalGzip = 0;
let totalRaw = 0;
for (const file of walk(root)) {
  const raw = readFileSync(file);
  const gz = gzipSync(raw, { level: 9 }).length;
  const counts = ['.js', '.css'].includes(extname(file));
  rows.push({ file: relative(root, file).replaceAll('\\', '/'), raw: raw.length, gzip: gz, counts });
  if (counts) {
    totalGzip += gz;
    totalRaw += raw.length;
  }
}

console.log('Archivo                                  Bytes     gzip');
for (const row of rows) {
  console.log(`${row.file.padEnd(36)} ${String(row.raw).padStart(8)} ${String(row.gzip).padStart(8)}${row.counts ? '' : '  (no cuenta)'}`);
}
console.log(`\nJS+CSS: ${totalRaw} bytes sin comprimir, ${totalGzip} bytes gzip (${(totalGzip / 1024).toFixed(1)} KB); límite ${LIMIT_BYTES / 1024} KB gzip`);
if (totalGzip > LIMIT_BYTES) {
  console.error('FALLO: el bundle supera el límite');
  process.exit(1);
}
console.log('OK: bundle dentro del límite');
