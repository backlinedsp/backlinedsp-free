// WS-116 (b): los cinco temas del remoto salen de la misma fuente que los del escritorio (`tools/themes/themes.json`).
// Comprueba que los archivos generados coinciden con la fuente, que el escritorio (C++) y el remoto no divergen, el
// contraste WCAG de cada tema (los mismos umbrales que `contrastPairs` de DesignTokens.h) y la selección por `?theme=`.
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { describe, expect, it } from 'vitest';
import { contrastRatio, INK, familyVar, FAMILY_ORDER } from '../src/lib/design';
import { DEFAULT_THEME, isThemeId, parseAppearance, themeFromQuery } from '../src/lib/appearance';
import { THEMES, THEME_IDS, TOKEN_NAMES, type ThemeId } from '../src/lib/themes.generated';

const root = join(__dirname, '..');
const source = JSON.parse(readFileSync(join(root, '..', 'tools', 'themes', 'themes.json'), 'utf8')) as {
  themes: { id: ThemeId; label: string; scheme: string; tokens: Record<string, string>; channels: string[]; families: string[]; finish: Record<string, number> }[];
};
const css = readFileSync(join(root, 'src', 'themes.generated.css'), 'utf8');
const header = readFileSync(join(root, '..', 'core', 'ui', 'include', 'backlinedsp', 'ui', 'ThemeData.generated.h'), 'utf8');

const kebab = (name: string) => name.replace(/([A-Z])/g, (m) => '-' + m.toLowerCase()).replace(/(surface|fg)(\d)/, '$1-$2');

/** Bloque CSS de un tema: variables `--x: valor`. */
function block(id: ThemeId): Record<string, string> {
  const selector = id === 'dark' ? ":root, :root[data-theme='dark'] {" : `:root[data-theme='${id}'] {`;
  const start = css.indexOf(selector);
  expect(start, `bloque de ${id}`).toBeGreaterThanOrEqual(0);
  const end = css.indexOf('\n}', start);
  const out: Record<string, string> = {};
  for (const m of css.slice(start, end).matchAll(/--([a-z0-9-]+):\s*([^;]+);/g)) out[m[1]] = m[2].trim();
  return out;
}

/** Filas de `kTokens` del encabezado de C++: 27 valores ARGB por tema, en el orden de `kTokenNames`. */
function headerTokens(): string[][] {
  const body = header.slice(header.indexOf('kTokens[kThemeCount]'), header.indexOf('kLegacyPalette'));
  return [...body.matchAll(/\{((?:\s*0xFF[0-9A-F]{6},?)+)\s*\}/g)].map((m) => [...m[1].matchAll(/0xFF([0-9A-F]{6})/g)].map((x) => '#' + x[1].toLowerCase()));
}

describe('temas: una sola fuente', () => {
  it('son cinco, con el orden del escritorio y los dos clásicos con sus nombres de siempre', () => {
    expect(THEME_IDS).toEqual(['dark', 'light', 'estudio', 'escenario', 'consola']);
    expect(source.themes.map((t) => t.id).sort()).toEqual([...THEME_IDS].sort());
    expect(DEFAULT_THEME).toBe('estudio');
  });

  it('themes.generated.ts coincide con themes.json', () => {
    for (const t of source.themes) {
      const spec = THEMES[t.id];
      expect(spec.label).toBe(t.label);
      expect(spec.scheme).toBe(t.scheme);
      expect(spec.tokens).toEqual(t.tokens);
      expect(spec.channels).toEqual(t.channels);
      expect(spec.families).toEqual(t.families);
      expect(spec.finish).toEqual(t.finish);
    }
  });

  it('themes.generated.css coincide con themes.json: 27 tokens, 12 canales y 8 familias por tema', () => {
    for (const t of source.themes) {
      const vars = block(t.id);
      for (const name of TOKEN_NAMES) expect(vars[kebab(name)], `${t.id} ${name}`).toBe(t.tokens[name]);
      t.channels.forEach((c, i) => expect(vars[`channel-${i + 1}`]).toBe(c));
      t.families.forEach((c, i) => expect(vars[`family-${i}`]).toBe(c));
      expect(vars['finish-card-border']).toBe(`${t.finish.cardBorderPx}px`);
    }
  });

  it('el encabezado de C++ lleva exactamente los mismos 27 tokens que el remoto (escritorio y remoto no divergen)', () => {
    const rows = headerTokens();
    expect(rows).toHaveLength(5);
    THEME_IDS.forEach((id, i) => expect(rows[i], id).toEqual(TOKEN_NAMES.map((n) => THEMES[id].tokens[n])));
  });

  it('el remoto no lleva el tema en el protocolo: sólo `?theme=` y el almacenamiento local', () => {
    expect(themeFromQuery('?theme=consola')).toBe('consola');
    expect(themeFromQuery('?x=1&theme=escenario')).toBe('escenario');
    expect(themeFromQuery('?theme=rosa')).toBeNull();
    expect(themeFromQuery('')).toBeNull();
    expect(isThemeId('dark')).toBe(true);
    expect(isThemeId('Estudio')).toBe(false);
    expect(parseAppearance('{"theme":"escenario"}').theme).toBe('escenario');
  });

  it('cada familia sale de una variable CSS del tema', () => {
    expect(FAMILY_ORDER).toHaveLength(8);
    FAMILY_ORDER.forEach((f, i) => expect(familyVar(f)).toBe(`var(--family-${i})`));
  });
});

describe('temas: contraste WCAG por tema', () => {
  const surfaces = ['bg', 'surface', 'surface2', 'surface3'] as const;
  const texts = ['fg', 'fg2', 'fg3', 'accentText', 'okText', 'dangerText', 'bypassText', 'lockText'] as const;

  for (const id of THEME_IDS) {
    it(`${id}: texto 4,5:1 sobre las cuatro superficies; bordes, foco y medidor 3:1; tintas sobre canales y familias`, () => {
      const t = THEMES[id].tokens;
      // El claro v2 pinta el medidor con los tonos del oscuro; los demás con los suyos.
      const m = id === 'light' ? THEMES.dark.tokens : t;
      for (const s of surfaces) {
        for (const name of texts) expect(contrastRatio(t[name], t[s]), `${id} ${name}/${s}`).toBeGreaterThanOrEqual(4.5);
        expect(contrastRatio(t.lineStrong, t[s]), `${id} lineStrong/${s}`).toBeGreaterThanOrEqual(3);
        expect(contrastRatio(t.accent, t[s]), `${id} accent/${s}`).toBeGreaterThanOrEqual(3);
      }
      for (const [name, colour] of [['ok', m.ok], ['meterWarn', m.meterWarn], ['danger', m.danger]] as const)
        expect(contrastRatio(colour, t.meterTrack), `${id} medidor ${name}`).toBeGreaterThanOrEqual(3);
      expect(contrastRatio(t.onAccent, t.accent)).toBeGreaterThanOrEqual(4.5);
      expect(contrastRatio(t.onDanger, t.dangerFill)).toBeGreaterThanOrEqual(4.5);
      expect(contrastRatio(t.onBypass, t.bypass)).toBeGreaterThanOrEqual(4.5);
      expect(contrastRatio(t.onLock, t.lock)).toBeGreaterThanOrEqual(4.5);
      for (const c of [...THEMES[id].channels, ...THEMES[id].families])
        expect(contrastRatio(INK, c), `${id} tinta/${c}`).toBeGreaterThanOrEqual(4.5);
    });
  }
});
