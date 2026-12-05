// Heurística de parámetros clave (WS-082): el espejo en TypeScript de `chooseKeyParams` de
// core/ui/src/rack/KeyParamsLogic.cpp (WS-074), con la misma tabla de familias, el mismo orden y los mismos desempates.
// El remoto no conoce el perfil del usuario ni los fijados del escritorio (viven en archivos de la UI local,
// ADR-0010): siempre usa la heurística. Determinista: mismos parámetros, mismo resultado.

export const MIN_KEY_PARAMS = 2;
export const MAX_KEY_PARAMS = 8;
export const DEFAULT_KEY_PARAMS = 4;

/** Lo que la heurística lee de un parámetro. */
export interface KeyCandidate {
  id: string;
  name: string;
  hidden: boolean;
  readOnly: boolean;
  /** Bypass propio del plugin (flag `bypass`). */
  bypass: boolean;
  automatable: boolean;
  /** 0 = continuo; n > 0 = n valores (2 = interruptor). */
  steps: number;
  /** Flag `discrete`. */
  discrete?: boolean;
  /** Flag `boolean`. */
  boolean?: boolean;
}

/** Interruptor: flag `boolean`, o dos valores (`steps === 2`) sin el flag `discrete` que los marque como lista. */
export function paramIsBoolean(p: Pick<KeyCandidate, 'steps' | 'discrete' | 'boolean'>): boolean {
  return p.boolean === true || (p.steps === 2 && p.discrete !== true);
}

/** Sin tildes ni mayúsculas (el `foldText` del escritorio). */
export function foldText(text: string): string {
  return text
    .normalize('NFD')
    .replace(/[̀-ͯ]/g, '')
    .toLowerCase();
}

/** Grupo y nombre de «Grupo|Nombre» (`splitParamName`). */
export function splitParamName(name: string): { group: string; name: string } {
  const bar = name.indexOf('|');
  if (bar < 0) return { group: '', name: name.trim() };
  const group = name.slice(0, bar).trim();
  const rest = name.slice(bar + 1).trim();
  return rest ? { group, name: rest } : { group: '', name: group };
}

/** Palabras del nombre: sin tildes ni mayúsculas, partido por lo que no sea letra o cifra y por los saltos «aA». */
function tokenize(name: string): string[] {
  let spaced = '';
  for (let i = 0; i < name.length; i += 1) {
    const c = name[i];
    if (i > 0 && c >= 'A' && c <= 'Z' && name[i - 1] >= 'a' && name[i - 1] <= 'z') spaced += ' ';
    spaced += c;
  }
  return foldText(spaced)
    .split(/[^a-z0-9\u0080-￿]+/)
    .filter(Boolean);
}

type Keyword = readonly string[];
type Family = readonly Keyword[];

const DYNAMICS: Family = [
  ['threshold', 'thresh', 'umbral'],
  ['ratio', 'relacion'],
  ['attack', 'ataque'],
  ['release', 'liberacion', 'relajacion'],
  ['makeup', 'make up', 'gain', 'ganancia'],
  ['mix', 'mezcla', 'dry wet', 'wet']
];

const EQ: Family = [
  ['low cut', 'lowcut', 'hpf', 'high pass', 'highpass', 'paso alto', 'corte graves'],
  ['gain', 'ganancia'],
  ['freq', 'frequency', 'frecuencia'],
  ['q', 'ancho', 'bandwidth']
];

const SPACE: Family = [
  ['size', 'tamano', 'room', 'sala'],
  ['decay', 'decaimiento', 'caida'],
  ['time', 'tiempo'],
  ['feedback', 'realimentacion', 'regeneracion'],
  ['predelay', 'pre delay', 'pre retardo'],
  ['mix', 'mezcla', 'dry wet', 'wet']
];

const GENERIC: Family = [
  ['input', 'entrada'],
  ['output', 'salida', 'level', 'nivel'],
  ['drive', 'saturacion', 'distorsion'],
  ['mix', 'mezcla', 'dry wet', 'wet']
];

function containsSequence(tokens: readonly string[], form: readonly string[]): boolean {
  if (form.length === 0 || form.length > tokens.length) return false;
  for (let i = 0; i + form.length <= tokens.length; i += 1) {
    if (form.every((word, k) => tokens[i + k] === word)) return true;
  }
  return false;
}

function matches(tokens: readonly string[], keyword: Keyword): boolean {
  return keyword.some((form) => containsSequence(tokens, tokenize(form)));
}

interface Candidate {
  param: KeyCandidate;
  tokens: string[];
}

function familyScore(family: Family, candidates: readonly Candidate[]): number {
  let score = 0;
  for (const keyword of family) if (candidates.some((c) => matches(c.tokens, keyword))) score += 1;
  return score;
}

/** Ids de los parámetros clave, en el orden en que los muestra el mini-panel (como mucho `max`, 8 como tope). */
export function chooseKeyParams(params: readonly KeyCandidate[], max: number = DEFAULT_KEY_PARAMS): string[] {
  max = Math.min(MAX_KEY_PARAMS, Math.max(0, max));
  if (max === 0) return [];

  // (1) Candidatos: ni ocultos, ni de sólo lectura, ni el bypass del host.
  const candidates: Candidate[] = [];
  for (const param of params) {
    if (param.hidden || param.readOnly) continue;
    const tokens = tokenize(splitParamName(param.name).name);
    if (param.bypass || tokens.includes('bypass')) continue;
    candidates.push({ param, tokens });
  }

  const chosen: string[] = [];
  const used = candidates.map(() => false);
  const take = (i: number) => {
    used[i] = true;
    chosen.push(candidates[i].param.id);
  };
  const takeFamily = (family: Family) => {
    for (const keyword of family) {
      if (chosen.length >= max) return;
      for (let i = 0; i < candidates.length; i += 1) {
        if (!used[i] && matches(candidates[i].tokens, keyword)) {
          take(i);
          break;
        }
      }
    }
  };

  // (2) La familia con más palabras presentes (empate: dinámica, EQ, espacio), luego los genéricos.
  const scored = [DYNAMICS, EQ, SPACE].map((family) => ({ family, score: familyScore(family, candidates) }));
  let best = scored[0];
  for (const entry of scored) if (entry.score > best.score) best = entry;
  if (best.score >= 2) takeFamily(best.family);
  takeFamily(GENERIC);

  // (3) Relleno con los primeros automatizables no booleanos hasta el tamaño por defecto.
  const fill = (target: number, strict: boolean) => {
    for (let i = 0; i < candidates.length && chosen.length < Math.min(target, max); i += 1) {
      if (!used[i] && (!strict || (candidates[i].param.automatable && !paramIsBoolean(candidates[i].param)))) take(i);
    }
  };
  fill(DEFAULT_KEY_PARAMS, true);
  // (4) Mínimo de dos si existen: ya vale cualquier candidato.
  fill(MIN_KEY_PARAMS, false);
  return chosen;
}
