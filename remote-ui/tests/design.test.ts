// WS-082: sistema de diseño v2 del remoto: iconos iguales a los del escritorio, tokens de theme.css iguales a design.ts,
// contraste AA con el mismo cálculo que `Theme.h` y métricas por densidad (ADR-0010, anexos B y C).
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { describe, expect, it } from 'vitest';
import {
  DARK,
  LIGHT,
  SURFACES,
  TEXT_TOKENS,
  barHeight,
  contrastRatio,
  inkOn,
  layoutFor,
  outWidth,
  stripChrome,
  windowChrome,
  FAMILY_COLOURS,
  CHANNEL_COLOURS,
  type Palette
} from '../src/lib/design';
import { ICONS, iconSpec } from '../src/lib/icons';

const root = join(__dirname, '..');
const css = readFileSync(join(root, 'src', 'theme.css'), 'utf8');

/** Lee `IconData.h` del escritorio: nombre, estilo y trazado (las cadenas C++ contiguas se unen). */
function desktopIcons(): { name: string; style: string; d: string }[] {
  const header = readFileSync(join(root, '..', 'core', 'ui', 'include', 'backlinedsp', 'ui', 'IconData.h'), 'utf8');
  const block = header.slice(header.indexOf('kIconSpecs'));
  const styles: Record<string, string> = { Stroke: 'stroke', Fill: 'fill', FillStroke: 'fillStroke' };
  const rows: { name: string; style: string; d: string }[] = [];
  for (const m of block.matchAll(/\{\s*"([A-Za-z]+)"\s*,\s*IconStyle::(\w+)\s*,\s*((?:"[^"]*"\s*)+)\}/g)) {
    rows.push({ name: m[1], style: styles[m[2]], d: [...m[3].matchAll(/"([^"]*)"/g)].map((x) => x[1]).join('') });
  }
  return rows;
}

describe('iconos propios', () => {
  it('son los del escritorio (47) más «live», con el mismo nombre y orden', () => {
    // WS-227 retiró la vista Directo del escritorio y con ella su icono; el remoto conserva la suya (y el icono `live`)
    // hasta que se decida su retirada. Es el único icono que el remoto tiene de más.
    const desktop = desktopIcons();
    expect(desktop).toHaveLength(47);
    expect(ICONS.map((icon) => icon.name).filter((name) => name !== 'live')).toEqual(desktop.map((icon) => icon.name));
    expect(ICONS).toHaveLength(48);
  });

  it('comparten estilo y trazado con IconData.h', () => {
    const desktop = desktopIcons();
    for (const row of desktop) {
      const icon = iconSpec(row.name as never);
      expect(icon.style, row.name).toBe(row.style);
      expect(icon.d, row.name).toBe(row.d);
    }
  });

  it('ningún icono está vacío ni es un carácter suelto', () => {
    for (const icon of ICONS) expect(icon.d.length, icon.name).toBeGreaterThan(8);
  });
});

/** Variables `--x: #rrggbb` de un bloque de theme.css. */
function tokens(block: string): Record<string, string> {
  const out: Record<string, string> = {};
  for (const m of block.matchAll(/--([a-z0-9-]+):\s*(#[0-9a-fA-F]{6})\s*;/g)) out[m[1]] = m[2].toLowerCase();
  return out;
}

const cssName: Record<string, keyof Palette> = {
  bg: 'bg',
  surface: 'surface',
  'surface-2': 'surface2',
  'surface-3': 'surface3',
  line: 'line',
  'line-strong': 'lineStrong',
  fg: 'fg',
  'fg-2': 'fg2',
  'fg-3': 'fg3',
  accent: 'accent',
  'on-accent': 'onAccent',
  'accent-text': 'accentText',
  'accent-tint': 'accentTint',
  ok: 'ok',
  'ok-text': 'okText',
  danger: 'danger',
  'danger-text': 'dangerText',
  'danger-fill': 'dangerFill',
  'on-danger': 'onDanger',
  bypass: 'bypass',
  'on-bypass': 'onBypass',
  'bypass-text': 'bypassText',
  lock: 'lock',
  'on-lock': 'onLock',
  'lock-text': 'lockText',
  'meter-track': 'meterTrack'
};

describe('tokens de color', () => {
  const dark = tokens(css.slice(css.indexOf(':root {'), css.indexOf(":root[data-density='normal']")));
  const light = tokens(css.slice(css.indexOf(":root[data-theme='light']")));

  it('theme.css (oscuro) coincide con design.ts', () => {
    for (const [name, key] of Object.entries(cssName)) expect(dark[name], name).toBe(DARK[key]);
  });

  it('theme.css (claro) coincide con design.ts en lo que cambia', () => {
    for (const [name, value] of Object.entries(light)) expect(value, name).toBe(LIGHT[cssName[name]]);
    expect(Object.keys(light).length).toBeGreaterThanOrEqual(20);
  });

  for (const [mode, palette] of [
    ['oscuro', DARK],
    ['claro', LIGHT]
  ] as const) {
    it(`todo texto da 4,5:1 o más sobre las cuatro superficies (${mode})`, () => {
      for (const text of TEXT_TOKENS) {
        for (const surface of SURFACES) {
          const ratio = contrastRatio(palette[text], palette[surface]);
          expect(ratio, `${text} sobre ${surface}`).toBeGreaterThanOrEqual(4.5);
        }
      }
    });

    it(`los textos sobre relleno y los bordes cumplen (${mode})`, () => {
      expect(contrastRatio(palette.onAccent, palette.accent)).toBeGreaterThanOrEqual(4.5);
      expect(contrastRatio(palette.onDanger, palette.dangerFill)).toBeGreaterThanOrEqual(4.5);
      expect(contrastRatio(palette.onBypass, palette.bypass)).toBeGreaterThanOrEqual(4.5);
      expect(contrastRatio(palette.onLock, palette.lock)).toBeGreaterThanOrEqual(4.5);
      for (const surface of SURFACES) expect(contrastRatio(palette.lineStrong, palette[surface])).toBeGreaterThanOrEqual(3);
    });
  }

  it('la tinta de glifo #111 es legible sobre los colores de familia y de canal', () => {
    for (const colour of [...Object.values(FAMILY_COLOURS), ...CHANNEL_COLOURS]) {
      expect(contrastRatio('#111111', colour), colour).toBeGreaterThanOrEqual(4.5);
      expect(inkOn(colour)).toBe('#111111');
    }
  });

  it('el contraste de negro sobre blanco es 21:1', () => {
    expect(contrastRatio('#000000', '#ffffff')).toBeCloseTo(21, 5);
  });
});

describe('métricas por densidad (ADR-0010, anexo B)', () => {
  it('tarjeta llena 45 / 56 / 68 y compacta 32 / 44 / 56', () => {
    expect([layoutFor('compact'), layoutFor('normal'), layoutFor('touch')].map((m) => [m.cardFull, m.cardCompact])).toEqual([
      [45, 32],
      [56, 44],
      [68, 56]
    ]);
  });

  it('glifo, miniatura y radios', () => {
    expect([layoutFor('compact'), layoutFor('normal'), layoutFor('touch')].map((m) => [m.glyphFull, m.glyphCompact, m.thumbWidth])).toEqual([
      [33, 20, 44],
      [44, 32, 59],
      [56, 44, 75]
    ]);
    expect(layoutFor('touch').radiusCard).toBe(10);
    expect(layoutFor('normal').radiusStrip).toBe(12);
  });

  it('cromo de ventana 88 / 136 / 168 y de tira 105 / 142 / 178', () => {
    expect([layoutFor('compact'), layoutFor('normal'), layoutFor('touch')].map(windowChrome)).toEqual([88, 136, 168]);
    expect([layoutFor('compact'), layoutFor('normal'), layoutFor('touch')].map(stripChrome)).toEqual([105, 142, 178]);
  });

  it('barras de 40 / 60 / 72 px, textMin 78 / 84 / 90 y salida de 2 medidores 104 / 144 / 184', () => {
    expect([layoutFor('compact'), layoutFor('normal'), layoutFor('touch')].map(barHeight)).toEqual([40, 60, 72]);
    expect([layoutFor('compact'), layoutFor('normal'), layoutFor('touch')].map((m) => m.textMin)).toEqual([78, 84, 90]);
    expect([layoutFor('compact'), layoutFor('normal'), layoutFor('touch')].map((m) => outWidth(m, 2))).toEqual([104, 144, 184]);
  });

  it('los objetivos nunca bajan de 44 px en Normal y Táctil', () => {
    expect(layoutFor('normal').ctl).toBeGreaterThanOrEqual(44);
    expect(layoutFor('touch').ctl).toBe(56);
    expect(layoutFor('touch').cardCompact).toBeGreaterThanOrEqual(44);
  });

  it('theme.css declara Táctil por defecto y Normal con data-density', () => {
    expect(css).toMatch(/--ctl:\s*56px/);
    expect(css).toMatch(/:root\[data-density='normal'\]\s*\{[^}]*--ctl:\s*44px/);
    expect(css).toMatch(/--card-full:\s*68px/);
  });

  it('la tipografía Plex va embebida en woff2 y sin cargas de internet', () => {
    expect(css).toMatch(/IBMPlexSans-Regular-Latin1\.woff2/);
    expect(css).toMatch(/IBMPlexSans-SemiBold-Latin1\.woff2/);
    expect(css).toMatch(/IBMPlexMono-SemiBold-Latin1\.woff2/);
    expect(css).not.toMatch(/https?:\/\//);
  });
});
