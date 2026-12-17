// WS-145: «cue» en todos los textos visibles del remoto en lugar de «snapshot». El protocolo (`snapshot.*`), las claves
// de estado, el hash `#snapshots` y los nombres de archivo no cambian. Sin dependencias nuevas: lee los fuentes.
import { readdirSync, readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { describe, expect, it } from 'vitest';
import { viewHash } from '../src/lib/config';
import { MODES } from '../src/lib/modes';

const root = fileURLToPath(new URL('../', import.meta.url));
const srcDir = `${root}src/`;
const publicDir = `${root}public/`;
const indexHtml = `${root}index.html`;

function walk(dir: string): string[] {
  return readdirSync(dir, { withFileTypes: true }).flatMap((entry) => {
    const path = `${dir}${entry.name}`;
    return entry.isDirectory() ? walk(`${path}/`) : [path];
  });
}

/** Literales de cadena de un trozo de JS/TS, sin los comentarios; en las plantillas se descarta lo que va dentro de `${}`. */
function literalsOf(code: string): string[] {
  const out: string[] = [];
  let i = 0;
  while (i < code.length) {
    const c = code[i];
    if (c === '/' && code[i + 1] === '/') {
      while (i < code.length && code[i] !== '\n') i++;
    } else if (c === '/' && code[i + 1] === '*') {
      const end = code.indexOf('*/', i + 2);
      i = end < 0 ? code.length : end + 2;
    } else if (c === "'" || c === '"' || c === '`') {
      let lit = '';
      i++;
      while (i < code.length && code[i] !== c) {
        if (code[i] === '\\') {
          lit += code[i + 1] ?? '';
          i += 2;
        } else if (c === '`' && code[i] === '$' && code[i + 1] === '{') {
          let depth = 1;
          i += 2;
          while (i < code.length && depth > 0) {
            if (code[i] === '{') depth++;
            else if (code[i] === '}') depth--;
            i++;
          }
          lit += ' ';
        } else {
          lit += code[i++];
        }
      }
      i++;
      out.push(lit);
    } else {
      i++;
    }
  }
  return out;
}

/** Textos de un .svelte: literales de <script> y de las expresiones {…}, valores de atributo y texto entre etiquetas. */
function svelteTexts(source: string): string[] {
  const out: string[] = [];
  let markup = source.replace(/<!--[\s\S]*?-->/g, '');
  markup = markup.replace(/<script[^>]*>([\s\S]*?)<\/script>/g, (_all, js: string) => {
    out.push(...literalsOf(js));
    return '';
  });
  markup = markup.replace(/<style[^>]*>[\s\S]*?<\/style>/g, '');
  // Expresiones {…} (con llaves anidadas): se miran sus literales y se sustituyen por un hueco.
  let plain = '';
  for (let i = 0; i < markup.length; i++) {
    if (markup[i] !== '{') {
      plain += markup[i];
      continue;
    }
    let depth = 1;
    let j = i + 1;
    while (j < markup.length && depth > 0) {
      if (markup[j] === '{') depth++;
      else if (markup[j] === '}') depth--;
      j++;
    }
    out.push(...literalsOf(markup.slice(i + 1, j - 1)));
    plain += ' ';
    i = j - 1;
  }
  for (const m of plain.matchAll(/="([^"]*)"|='([^']*)'/g)) out.push(m[1] ?? m[2] ?? '');
  for (const m of plain.matchAll(/>([^<>]+)</g)) out.push(m[1]);
  return out;
}

/** Sospechoso: dice «snapshot» en cualquier forma o la abreviatura «Snap» como palabra. */
const isSuspect = (text: string) => /snapshot/i.test(text) || /\bSnap\b/.test(text);

/**
 * Lista blanca explícita (archivo + texto exacto + razón). No hay regla general de «identificador»: hasta una palabra suelta
 * en minúscula se justifica aquí. Una entrada que ya no se usa falla, así que se quita.
 */
const whitelist: { file: string; text: string; reason: string }[] = [
  { file: 'App.svelte', text: './components/SnapshotsView.svelte', reason: 'ruta de import del archivo del componente (el nombre de archivo no cambia)' },
  { file: 'App.svelte', text: 'snapshots', reason: 'clave interna de la pestaña Cues (NavTab); el rótulo visible es «Cues»' },
  { file: 'SnapshotsView.svelte', text: 'snapshot.update', reason: 'comando del protocolo' },
  { file: 'SnapshotsView.svelte', text: 'snapshot.delete', reason: 'comando del protocolo' },
  { file: 'SnapshotsView.svelte', text: 'snapshots', reason: 'clase CSS de la sección' },
  { file: 'TopBar.svelte', text: 'snapshots', reason: 'clave interna de la pestaña Cues (NavTab)' },
  { file: 'TopBar.svelte', text: '../lib/snapshotDiff', reason: 'ruta de import del archivo snapshotDiff.ts (el nombre de archivo no cambia)' },
  { file: 'config.ts', text: 'snapshots', reason: 'clave interna de la pestaña y de la dirección del remoto (no cambia: los teléfonos guardan enlaces)' },
  { file: 'config.ts', text: '#snapshots', reason: 'hash de la dirección del remoto (no cambia: los teléfonos guardan enlaces)' },
  { file: 'icons.ts', text: 'snapshots', reason: 'nombre del icono (identificador, no se pinta)' },
  { file: 'liveControls.ts', text: 'snapshots', reason: 'clave interna de la pestaña Cues (NavTab), no se pinta' },
  { file: 'live.ts', text: 'snapshots', reason: 'clave del estado del protocolo usada en un Pick de tipos' },
  { file: 'mapping.ts', text: 'recallSnapshot', reason: 'tipo de acción del protocolo (control.binding)' },
  { file: 'mapping.ts', text: 'stepSnapshot', reason: 'tipo de acción del protocolo (control.binding)' },
  { file: 'modes.ts', text: 'snapshots', reason: 'clave interna de la pestaña Cues (NavTab) y nombre de icono; el rótulo es «Cues»' },
  { file: 'showPolicy.ts', text: 'snapshot.update', reason: 'comando del protocolo que SHOW bloquea' },
  { file: 'showPolicy.ts', text: 'snapshot.delete', reason: 'comando del protocolo que SHOW bloquea' },
  { file: 'showPolicy.ts', text: 'snapshot.setKeyTrigger', reason: 'comando del protocolo que SHOW bloquea' },
  { file: 'store.ts', text: 'snapshot.recall', reason: 'comando del protocolo' },
  { file: 'store.ts', text: 'snapshot.save', reason: 'comando del protocolo' },
  { file: 'store.ts', text: 'snapshot.update', reason: 'comando del protocolo' },
  { file: 'store.ts', text: 'snapshot.delete', reason: 'comando del protocolo' }
];

describe('WS-145 «cue» en los textos visibles del remoto', () => {
  it('ninguna cadena visible de src/, public/ e index.html dice «snapshot» o «Snap» (salvo la lista blanca)', () => {
    const files = [...walk(srcDir), ...walk(publicDir), indexHtml].filter((f) => /\.(svelte|ts|js|html|webmanifest|json)$/.test(f))
      // WS-334 (2c): el catálogo del motor incrustado son los textos del MOTOR (su español lo gobierna la tarea del español del motor).
      .filter((f) => !f.endsWith('i18n.generated/engineCatalogs.ts'));
    expect(files.length).toBeGreaterThan(25);
    const offenders: string[] = [];
    const used = new Set<string>();
    for (const file of files) {
      const source = readFileSync(file, 'utf-8');
      const rel = file.slice(root.length);
      const texts = file.endsWith('.svelte') || file.endsWith('.html') ? svelteTexts(source) : literalsOf(source);
      for (const text of texts) {
        if (!isSuspect(text)) continue;
        const allowed = whitelist.find((w) => rel.endsWith(w.file) && w.text === text);
        if (allowed) used.add(`${allowed.file}|${allowed.text}`);
        else offenders.push(`${rel}: «${text.trim().slice(0, 80)}»`);
      }
    }
    expect(offenders).toEqual([]);
    for (const w of whitelist) {
      expect(w.reason.length).toBeGreaterThan(10);
      expect(used.has(`${w.file}|${w.text}`)).toBe(true);
    }
  });

  it('el detector marca minúscula suelta, con dos puntos y «Snap N», y deja pasar lo demás', () => {
    expect(svelteTexts('<button aria-label="Snapshot anterior">x</button>').some(isSuspect)).toBe(true);
    expect(svelteTexts("<p>{ok ? 'Sin snapshot' : '–'}</p>").some(isSuspect)).toBe(true);
    expect(literalsOf("store.send('snapshot.recall', { snapshotId }); // Snapshot visible en un comentario")).toEqual(['snapshot.recall']);
    for (const bad of ['snapshot', 'snapshot:', 'Snapshots', 'Snap 12: Canción', 'Snap', 'snapshot.recall']) expect(isSuspect(bad)).toBe(true);
    for (const ok of ['Cue 4', 'Cues', 'snap', 'Snapping', 'sig.: Canción 2']) expect(isSuspect(ok)).toBe(false);
  });

  it('la dirección del remoto sigue siendo #snapshots (los teléfonos guardan enlaces) y el modo se llama Cues', () => {
    expect(viewHash({ tab: 'snapshots', plugin: null, channel: null })).toBe('#snapshots');
    expect(MODES.find((m) => m.mode === 'cues')?.label).toBe('Cues');
  });
});
