import { t } from './i18n';
// Sistema de diseño v2 del remoto (WS-082, ADR-0010 anexos B y C). Es el espejo en TypeScript de `Tokens.h`/`DesignTokens.h`
// y `LayoutMetrics.h` de la UI de escritorio: colores de los dos temas, métricas por densidad, familias de plugin y
// paleta de canales. `theme.css` repite los colores como variables CSS y un test comprueba que coinciden con este
// archivo; los componentes sólo usan variables, nunca valores sueltos.

export type Density = 'compact' | 'normal' | 'touch';
export type ThemeMode = 'dark' | 'light';

export interface Metrics {
  /** Altura de control (objetivo táctil): 32 / 44 / 56. */
  ctl: number;
  gap: number;
  margin: number;
  barPad: number;
  stripPad: number;
  cardGap: number;
  cardFull: number;
  cardCompact: number;
  faderMin: number;
  faderMax: number;
  /** Alto de línea del valor del fader (⌈1,3 × em⌉). */
  valueLine: number;
  stripMinWidth: number;
  paramMin: number;
  textMin: number;
  meterWidth: number;
  glyphFull: number;
  glyphCompact: number;
  thumbWidth: number;
  radiusCard: number;
  radiusStrip: number;
  channelBar: number;
}

interface DensityRow {
  ctl: number;
  gap: number;
  margin: number;
  meterWidth: number;
  /** em de `value` (valor del fader), `bodyStrong` y `caption`. */
  valueEm: number;
  bodyEm: number;
  captionEm: number;
}

const DENSITY_ROWS: Record<Density, DensityRow> = {
  compact: { ctl: 32, gap: 4, margin: 8, meterWidth: 20, valueEm: 16, bodyEm: 13, captionEm: 12 },
  normal: { ctl: 44, gap: 8, margin: 12, meterWidth: 24, valueEm: 18, bodyEm: 14, captionEm: 12 },
  touch: { ctl: 56, gap: 12, margin: 16, meterWidth: 28, valueEm: 20, bodyEm: 15, captionEm: 13 }
};

/** `r(x) = floor(x + 0,5)`: el redondeo de todas las fórmulas del diseño. */
export function r(x: number): number {
  return Math.floor(x + 0.5);
}

/** Alto de línea de un texto: ⌈1,3 × em⌉ (métrica hhea de Plex). */
export function lineHeight(em: number): number {
  return Math.ceil(1.3 * em - 1e-9);
}

/** `layoutFor(densidad)` con el texto a escala 1,0 (el remoto no tiene escala de texto). */
export function layoutFor(density: Density): Metrics {
  const row = DENSITY_ROWS[density];
  const barPad = density === 'compact' ? 4 : 8;
  const stripPad = density === 'compact' ? 4 : density === 'normal' ? 6 : 8;
  const twoLines = lineHeight(row.bodyEm) + lineHeight(row.captionEm) + 12;
  const cardFull = Math.max(row.ctl + 12, twoLines);
  const glyphFull = cardFull - 12;
  return {
    ctl: row.ctl,
    gap: row.gap,
    margin: row.margin,
    barPad,
    stripPad,
    cardGap: 4,
    cardFull,
    cardCompact: row.ctl,
    faderMin: 2 * row.ctl + 2 * row.gap,
    faderMax: 6 * row.ctl,
    valueLine: lineHeight(row.valueEm),
    stripMinWidth: density === 'touch' ? 220 : 200,
    paramMin: density === 'compact' ? 112 : density === 'normal' ? 120 : 132,
    textMin: 6 * row.bodyEm,
    meterWidth: row.meterWidth,
    glyphFull,
    glyphCompact: row.ctl - 12,
    thumbWidth: Math.floor((8 * glyphFull + 3) / 6),
    radiusCard: density === 'compact' ? 6 : density === 'normal' ? 8 : 10,
    radiusStrip: density === 'compact' ? 10 : density === 'normal' ? 12 : 14,
    channelBar: 4
  };
}

/** Alto de una barra: `ctl + 2·barPad`. */
export function barHeight(m: Metrics): number {
  return m.ctl + 2 * m.barPad;
}

/** Cromo de ventana: `wc = 2·barra + 2·gap` (C 88, N 136, T 168). */
export function windowChrome(m: Metrics): number {
  return 2 * barHeight(m) + 2 * m.gap;
}

/** Cromo de una tira: `sc = 4 + ctl + 3·stripPad + línea(valor) + gap + ctl` (C 105, N 142, T 178). */
export function stripChrome(m: Metrics): number {
  return 4 + m.ctl + 3 * m.stripPad + m.valueLine + m.gap + m.ctl;
}

/** Ancho de la sección de salida: `2·stripPad + max(3·ctl, salidas·meterWidth + 4·(salidas − 1))`. */
export function outWidth(m: Metrics, outputs: number): number {
  const n = Math.max(0, outputs);
  return 2 * m.stripPad + Math.max(3 * m.ctl, n * m.meterWidth + 4 * Math.max(n - 1, 0));
}

// --- color ------------------------------------------------------------------------------------------------------

export interface Palette {
  bg: string;
  surface: string;
  surface2: string;
  surface3: string;
  line: string;
  lineStrong: string;
  fg: string;
  fg2: string;
  fg3: string;
  accent: string;
  onAccent: string;
  accentText: string;
  accentTint: string;
  ok: string;
  okText: string;
  danger: string;
  dangerText: string;
  dangerFill: string;
  onDanger: string;
  bypass: string;
  onBypass: string;
  bypassText: string;
  lock: string;
  onLock: string;
  lockText: string;
  meterTrack: string;
}

/** ADR-0010, anexo B (oscuro). */
export const DARK: Palette = {
  bg: '#0f1216',
  surface: '#171b21',
  surface2: '#1f252d',
  surface3: '#2a323c',
  line: '#2f3740',
  lineStrong: '#707c8a',
  fg: '#e9edf2',
  fg2: '#a9b3bf',
  fg3: '#929da9',
  accent: '#f2b53a',
  onAccent: '#1a1304',
  accentText: '#f2b53a',
  accentTint: '#30312e',
  ok: '#4fd18b',
  okText: '#4fd18b',
  danger: '#ef5a4c',
  dangerText: '#f37a6e',
  dangerFill: '#c42f22',
  onDanger: '#ffffff',
  bypass: '#ff9f3a',
  onBypass: '#1a1304',
  bypassText: '#ff9f3a',
  lock: '#a78bfa',
  onLock: '#1a1304',
  lockText: '#a78bfa',
  meterTrack: '#0f1216'
};

/** ADR-0010, anexo B (claro). */
export const LIGHT: Palette = {
  bg: '#eef0f3',
  surface: '#ffffff',
  surface2: '#f3f5f8',
  surface3: '#e4e8ee',
  line: '#d3d9e1',
  lineStrong: '#778291',
  fg: '#15191e',
  fg2: '#4b5560',
  fg3: '#5f6873',
  accent: '#b07800',
  onAccent: '#1a1304',
  accentText: '#8a5a00',
  accentTint: '#eeebe4',
  ok: '#1f9d5c',
  okText: '#146f41',
  danger: '#d6382a',
  dangerText: '#b42318',
  dangerFill: '#c42f22',
  onDanger: '#ffffff',
  bypass: '#d97706',
  onBypass: '#1a1304',
  bypassText: '#9c4806',
  lock: '#7c5cd6',
  onLock: '#ffffff',
  lockText: '#6544c4',
  meterTrack: '#0f1216'
};

export function paletteFor(mode: ThemeMode): Palette {
  return mode === 'dark' ? DARK : LIGHT;
}

/** Pares de texto y fondo que deben dar 4,5:1 (texto normal, WCAG AA). El fondo es una de las cuatro superficies. */
export const SURFACES = ['bg', 'surface', 'surface2', 'surface3'] as const;
export const TEXT_TOKENS = ['fg', 'fg2', 'fg3', 'accentText', 'okText', 'dangerText', 'bypassText', 'lockText'] as const;

/** Tinta de los glifos y de las insignias de canal y familia (sobre el color de relleno). */
export const INK = '#111111';

/** Los 12 colores de canal del escritorio (rellenos con tinta #111). */
export const CHANNEL_COLOURS: readonly string[] = [
  '#f2b53a',
  '#ef5a4c',
  '#ff9f3a',
  '#f2d13c',
  '#9bd35a',
  '#4fd18b',
  '#3cc8b4',
  '#5ec8d8',
  '#5aa2ff',
  '#8b93ff',
  '#a78bfa',
  '#f07ab8'
];

/** Colores que el usuario da a un snapshot (`kSnapshotColours` de `ThemeTokens.h`). */
export const SNAPSHOT_COLOURS: readonly string[] = [
  '#e5534b',
  '#f59e42',
  '#f2d13c',
  '#3ddc84',
  '#38c6d9',
  '#4c8dff',
  '#b58cff',
  '#e06aa8'
];

export type PluginFamily = 'dynamics' | 'eqFilter' | 'reverb' | 'delayMod' | 'saturation' | 'pitch' | 'utility' | 'other';

/** `kFamilyColours` de `DesignTokens.h` (anexo B). */
export const FAMILY_COLOURS: Record<PluginFamily, string> = {
  dynamics: '#ffb27a',
  eqFilter: '#8ad1ff',
  reverb: '#d9b8ff',
  delayMod: '#f5a6d6',
  saturation: '#f0c9a0',
  pitch: '#ffd37a',
  utility: '#b3c1cf',
  other: '#c9d4e0'
};

/** Orden de las familias = `--family-0..7` de `themes.generated.css` (cada tema trae su banco). */
export const FAMILY_ORDER: readonly PluginFamily[] = ['dynamics', 'eqFilter', 'reverb', 'delayMod', 'saturation', 'pitch', 'utility', 'other'];

/** Color de una familia en el tema activo, como variable CSS (los componentes no llevan colores sueltos). */
export function familyVar(family: PluginFamily): string {
  return `var(--family-${FAMILY_ORDER.indexOf(family)})`;
}

/** Nombres de las familias. Con `get` para que el texto salga del idioma vigente al leerlo (no al importar el módulo). */
export const FAMILY_NAMES: Record<PluginFamily, string> = {
  get dynamics() {
    return t('remote.family.dynamics');
  },
  get eqFilter() {
    return t('remote.family.eqFilter');
  },
  get reverb() {
    return t('remote.family.reverb');
  },
  get delayMod() {
    return t('remote.family.delayMod');
  },
  get saturation() {
    return t('remote.family.saturation');
  },
  get pitch() {
    return t('remote.family.pitch');
  },
  get utility() {
    return t('remote.family.utility');
  },
  get other() {
    return t('remote.family.other');
  }
};

// --- contraste (mismo cálculo que `Theme.h`) -----------------------------------------------------------------------

function channel8(hex: string, shift: number): number {
  return (parseInt(hex.slice(1), 16) >> shift) & 0xff;
}

export function relativeLuminance(hex: string): number {
  const lin = (c8: number) => {
    const c = c8 / 255;
    return c <= 0.03928 ? c / 12.92 : Math.pow((c + 0.055) / 1.055, 2.4);
  };
  return 0.2126 * lin(channel8(hex, 16)) + 0.7152 * lin(channel8(hex, 8)) + 0.0722 * lin(channel8(hex, 0));
}

/** Relación de contraste WCAG 2.x (AA exige 4,5 para texto normal). */
export function contrastRatio(a: string, b: string): number {
  const la = relativeLuminance(a);
  const lb = relativeLuminance(b);
  return (Math.max(la, lb) + 0.05) / (Math.min(la, lb) + 0.05);
}

/** Tinta legible (#111 o blanca) sobre un color de relleno. */
export function inkOn(fill: string): string {
  return contrastRatio(fill, INK) >= contrastRatio(fill, '#ffffff') ? INK : '#ffffff';
}
