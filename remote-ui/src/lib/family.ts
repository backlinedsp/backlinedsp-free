// Identidad visual de un plugin (WS-082): familia (color del glifo) y texto del glifo. Es el espejo en TypeScript de
// `pluginFamily` y `glyphText` de core/ui/src/rack/DesignLogic.cpp (ADR-0010, anexo B y F). Funciones puras.

import type { PluginFamily } from './design';

interface CategoryRule {
  token: string;
  family: PluginFamily;
}

/** Misma tabla y orden que `kCategoryRules`. */
const CATEGORY_RULES: readonly CategoryRule[] = [
  { token: 'dynamics', family: 'dynamics' },
  { token: 'compressor', family: 'dynamics' },
  { token: 'limiter', family: 'dynamics' },
  { token: 'gate', family: 'dynamics' },
  { token: 'expander', family: 'dynamics' },
  { token: 'transient-shaper', family: 'dynamics' },
  { token: 'eq', family: 'eqFilter' },
  { token: 'equalizer', family: 'eqFilter' },
  { token: 'filter', family: 'eqFilter' },
  { token: 'reverb', family: 'reverb' },
  { token: 'spatial', family: 'reverb' },
  { token: 'surround', family: 'reverb' },
  { token: 'delay', family: 'delayMod' },
  { token: 'modulation', family: 'delayMod' },
  { token: 'chorus', family: 'delayMod' },
  { token: 'flanger', family: 'delayMod' },
  { token: 'phaser', family: 'delayMod' },
  { token: 'tremolo', family: 'delayMod' },
  { token: 'distortion', family: 'saturation' },
  { token: 'pitch-shift', family: 'pitch' },
  { token: 'pitch-correction', family: 'pitch' },
  { token: 'pitch-shifter', family: 'pitch' },
  { token: 'analyzer', family: 'utility' },
  { token: 'tools', family: 'utility' },
  { token: 'restoration', family: 'utility' },
  { token: 'mastering', family: 'utility' },
  { token: 'utility', family: 'utility' },
  { token: 'mixing', family: 'utility' },
  { token: 'instrument', family: 'other' },
  { token: 'synth', family: 'other' },
  { token: 'sampler', family: 'other' },
  { token: 'drum-machine', family: 'other' },
  { token: 'note-effect', family: 'other' }
];

/** El primer rasgo de la categoría (separado por `|`, `;` o `,`) que se reconoce; undefined si ninguno. */
function familyFromCategory(category: string): PluginFamily | undefined {
  for (const raw of category.toLowerCase().split(/[|;,]/)) {
    const token = raw.trim().replace(/ /g, '-');
    const rule = CATEGORY_RULES.find((candidate) => candidate.token === token);
    if (rule) return rule.family;
  }
  return undefined;
}

function familyFromName(rawName: string): PluginFamily {
  const name = rawName.toLowerCase();
  const words = name.split(/[^a-z0-9\u0080-￿]+/).filter(Boolean);
  const has = (needle: string) => name.includes(needle);
  const word = (w: string) => words.includes(w);
  if (has('comp') || has('limit') || word('gate') || has('de-ess') || has('deess')) return 'dynamics';
  if (word('eq') || has('filter')) return 'eqFilter';
  if (has('verb') || has('room') || has('hall')) return 'reverb';
  if (has('delay') || has('echo') || has('chorus')) return 'delayMod';
  if (word('sat') || has('saturat') || has('drive') || has('tape')) return 'saturation';
  if (has('tune') || has('pitch')) return 'pitch';
  if (has('meter') || word('gain') || has('util')) return 'utility';
  return 'other';
}

/**
 * Familia a partir de la categoría del catálogo (VST3 `Fx|Dynamics`, rasgos CLAP en minúsculas) y, si la categoría no la
 * decide (AU, vacía, «audio-effect»), del nombre. Instrumentos y lo demás: `other`.
 */
export function pluginFamily(category: string, name: string): PluginFamily {
  return familyFromCategory(category) ?? familyFromName(name);
}

const FORMAT_TOKENS = new Set(['vst3', 'vst', 'vst2', 'au', 'clap', 'x64', 'x86', 'mono', 'stereo', '64-bit', '32-bit', 'aax']);

/** Como `isLetterStart` del escritorio: letra ASCII o cualquier carácter fuera de ASCII (bytes UTF-8 >= 0xC0). */
function isLetterStart(ch: string): boolean {
  return /[A-Za-z]/.test(ch) || ch.charCodeAt(0) >= 0x80;
}

function upperChar(ch: string): string {
  const up = ch.toUpperCase();
  return up.length === 1 ? up : ch; // «ß» no pasa a «SS»
}

/**
 * Dos letras en mayúsculas para el glifo. Quita del nombre el fabricante inicial y los sufijos de formato o arquitectura
 * (VST3, AU, CLAP, x64, (mono), (stereo)). Con dos palabras o más toma la inicial de las dos primeras (el guion separa
 * palabras y los números sueltos no cuentan); con una, sus dos primeras letras. «Pro-Q 4» da PQ, «TDR Nova» da TN,
 * «Comp» da CO. Sin letras devuelve «?».
 */
export function glyphText(pluginName: string, vendor: string): string {
  let name = pluginName.trim();
  const v = vendor.trim();
  if (v && name.length > v.length && name.slice(0, v.length).toLowerCase() === v.toLowerCase() && !/[A-Za-z0-9]/.test(name[v.length])) {
    name = name.slice(v.length).trim();
  }
  const kept = name.split(/\s+/).filter((token) => token && !FORMAT_TOKENS.has(token.toLowerCase().replace(/[()[\]]/g, '')));
  const words: string[] = [];
  for (const token of kept) {
    for (const w of token.split(/[-_.()[\]]/)) {
      if ([...w].some(isLetterStart)) words.push(w);
    }
  }
  if (words.length === 0) return '?';
  const letters = (w: string) => [...w].filter(isLetterStart);
  if (words.length >= 2) return upperChar(letters(words[0])[0]) + upperChar(letters(words[1])[0]);
  const chars = [...words[0]];
  const first = chars.findIndex(isLetterStart);
  const second = chars.findIndex((c, i) => i > first && isLetterStart(c));
  return upperChar(chars[first]) + (second >= 0 ? upperChar(chars[second]) : '');
}
