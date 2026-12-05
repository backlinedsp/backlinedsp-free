// Genera los iconos de la PWA (public/icons/*.png) sin dependencias: dibuja tres faders sobre el fondo oscuro con
// supermuestreo 3x3 y escribe PNG a mano (zlib de Node). Los iconos generados van a git (pesan unos KB); este script
// sólo hace falta si se cambia el diseño: `node scripts/make-icons.mjs`.
import { mkdirSync, writeFileSync } from 'node:fs';
import { join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { deflateSync } from 'node:zlib';

const out = resolve(fileURLToPath(new URL('..', import.meta.url)), 'public', 'icons');
mkdirSync(out, { recursive: true });

const BG = [0x12, 0x14, 0x17];
const RAIL = [0x3a, 0x42, 0x4e];
const ACCENT = [0x5a, 0xa2, 0xff];
const WARM = [0xf0, 0xa0, 0x40];

const crcTable = Array.from({ length: 256 }, (_, n) => {
  let c = n;
  for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
  return c >>> 0;
});
const crc32 = (buf) => {
  let c = 0xffffffff;
  for (const b of buf) c = crcTable[(c ^ b) & 0xff] ^ (c >>> 8);
  return (c ^ 0xffffffff) >>> 0;
};
const chunk = (type, data) => {
  const length = Buffer.alloc(4);
  length.writeUInt32BE(data.length);
  const body = Buffer.concat([Buffer.from(type, 'ascii'), data]);
  const crc = Buffer.alloc(4);
  crc.writeUInt32BE(crc32(body));
  return Buffer.concat([length, body, crc]);
};

function png(size, pixel) {
  const raw = Buffer.alloc(size * (size * 3 + 1));
  const sub = 3;
  for (let y = 0; y < size; y++) {
    raw[y * (size * 3 + 1)] = 0;
    for (let x = 0; x < size; x++) {
      let r = 0;
      let g = 0;
      let b = 0;
      for (let sy = 0; sy < sub; sy++) {
        for (let sx = 0; sx < sub; sx++) {
          const c = pixel((x + (sx + 0.5) / sub) / size, (y + (sy + 0.5) / sub) / size);
          r += c[0];
          g += c[1];
          b += c[2];
        }
      }
      const o = y * (size * 3 + 1) + 1 + x * 3;
      raw[o] = Math.round(r / (sub * sub));
      raw[o + 1] = Math.round(g / (sub * sub));
      raw[o + 2] = Math.round(b / (sub * sub));
    }
  }
  const header = Buffer.alloc(13);
  header.writeUInt32BE(size, 0);
  header.writeUInt32BE(size, 4);
  header[8] = 8; // 8 bits por canal
  header[9] = 2; // RGB
  return Buffer.concat([
    Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]),
    chunk('IHDR', header),
    chunk('IDAT', deflateSync(raw, { level: 9 })),
    chunk('IEND', Buffer.alloc(0))
  ]);
}

// Tres faders dentro del 60 % central (zona segura de los iconos "maskable").
const faders = [
  { x: 0.34, thumb: 0.58, color: ACCENT },
  { x: 0.5, thumb: 0.4, color: WARM },
  { x: 0.66, thumb: 0.52, color: ACCENT }
];
const inRoundRect = (u, v, cx, cy, hw, hh, r) => {
  const dx = Math.max(Math.abs(u - cx) - (hw - r), 0);
  const dy = Math.max(Math.abs(v - cy) - (hh - r), 0);
  return dx * dx + dy * dy <= r * r;
};
const pixel = (u, v) => {
  for (const f of faders) {
    if (inRoundRect(u, v, f.x, f.thumb, 0.065, 0.04, 0.03)) return f.color;
  }
  for (const f of faders) {
    if (inRoundRect(u, v, f.x, 0.5, 0.012, 0.22, 0.012)) return RAIL;
  }
  return BG;
};

for (const [name, size] of [
  ['icon-192.png', 192],
  ['icon-512.png', 512],
  ['icon-maskable-512.png', 512],
  ['apple-touch-icon.png', 180]
]) {
  writeFileSync(join(out, name), png(size, pixel));
  console.log(`${name}: ${size}x${size}`);
}
