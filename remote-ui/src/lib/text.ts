// Recorte de textos por palabra (WS-102). CSS sólo sabe poner «…» donde se acaba el ancho, y eso parte palabras
// («Dinámi…», «Voz princi…»). Aquí se decide con una medida inyectada qué palabras caben: la función es pura y se prueba
// sin navegador; `measureWith` y la acción `fitLabel` la conectan con el DOM (canvas) en la app.

/** Mide el ancho en px de un texto con la tipografía que corresponda. */
export type Measure = (text: string) => number;

export interface FitResult {
  /** Líneas ya recortadas; vacío si ni la primera palabra cabe (usar el `title` y otra identidad). */
  lines: string[];
  /** Hubo que quitar palabras (el texto completo debe ir en el `title`). */
  truncated: boolean;
}

const ELLIPSIS = '…';

/** Ajusta `text` a `maxLines` líneas de `widthPx`: reparte por palabras y, si sobra, quita palabras del final de la última
 *  línea y añade «…» tras la última palabra entera. Una palabra suelta que no cabe nunca se parte: no se muestra. */
export function fitLabel(text: string, widthPx: number, measure: Measure, maxLines = 1): FitResult {
  const words = text.trim().split(/\s+/).filter((word) => word.length > 0);
  if (words.length === 0) return { lines: [], truncated: false };
  const lines: string[] = [];
  let index = 0;
  while (index < words.length && lines.length < maxLines) {
    const last = lines.length === maxLines - 1;
    let line = '';
    while (index < words.length) {
      const candidate = line ? `${line} ${words[index]}` : words[index];
      if (measure(candidate) <= widthPx) {
        line = candidate;
        index += 1;
      } else break;
    }
    if (line === '') {
      // La primera palabra de la línea no cabe sola: no se parte.
      return { lines: lines.length > 0 ? withEllipsis(lines, widthPx, measure) : [], truncated: true };
    }
    if (last && index < words.length) {
      // Quedan palabras: la última línea cede palabras hasta que quepa «…».
      const trimmed = ellipsize(line, widthPx, measure);
      if (trimmed === null) return { lines: withEllipsis(lines, widthPx, measure), truncated: true };
      lines.push(trimmed);
      return { lines, truncated: true };
    }
    lines.push(line);
  }
  return { lines, truncated: false };
}

function ellipsize(line: string, widthPx: number, measure: Measure): string | null {
  const words = line.split(' ');
  while (words.length > 0) {
    const candidate = `${words.join(' ')}${ELLIPSIS}`;
    if (measure(candidate) <= widthPx) return candidate;
    words.pop();
  }
  return null;
}

/** Añade «…» a la última línea ya colocada (cuando la siguiente palabra no cabe). */
function withEllipsis(lines: string[], widthPx: number, measure: Measure): string[] {
  if (lines.length === 0) return lines;
  const head = lines.slice(0, -1);
  const trimmed = ellipsize(lines[lines.length - 1], widthPx, measure);
  return trimmed === null ? head : [...head, trimmed];
}

/** Pieza de `fitSegments`: un texto o variantes de la más larga a la más corta («Cadena: bloques propios», «Cadena»). */
export type Segment = string | string[];

/** Piezas separadas por « · » (meta de tarjeta, subtítulo de canal): primero se acorta la última pieza a su variante
 *  corta, si la tiene, y después se quitan piezas enteras del final hasta que quepa; nunca se corta una pieza por la
 *  mitad. Siempre queda al menos la primera si cabe. */
export function fitSegments(segments: Segment[], widthPx: number, measure: Measure, separator = ' · '): FitResult {
  const variants = segments.map((part) => (Array.isArray(part) ? part : [part]).filter((v) => v.trim().length > 0)).filter((v) => v.length > 0);
  for (let count = variants.length; count > 0; count -= 1) {
    const head = variants.slice(0, count - 1).map((v) => v[0]);
    for (const last of variants[count - 1]) {
      const text = [...head, last].join(separator);
      if (measure(text) <= widthPx) {
        const shortened = count < variants.length || last !== variants[count - 1][0];
        return { lines: [text], truncated: shortened };
      }
    }
  }
  return { lines: [], truncated: variants.length > 0 };
}

/** Escala para que la palabra más larga de `text` quepa entera en `widthPx` (entre `min` y 1). Es la regla de las tarjetas
 *  estrechas: primero se reduce la letra, luego se reparte en líneas y, sólo si aún no cabe, se recorta por palabra. */
export function fitWordScale(text: string, widthPx: number, measure: Measure, min = 0.8): number {
  const words = text.split(/\s+/).filter((word) => word.length > 0);
  return words.reduce((scale, word) => Math.min(scale, fitScale(word, widthPx, measure, min)), 1);
}

/** Escala de letra (entre `min` y 1) para que `text` quepa en una línea sin recortar; 1 si ya cabe. */
export function fitScale(text: string, widthPx: number, measure: Measure, min = 0.8): number {
  const natural = measure(text);
  if (natural <= widthPx || natural === 0) return 1;
  return Math.max(min, widthPx / natural);
}

let canvas: HTMLCanvasElement | null = null;

/** Medida con canvas para una tipografía CSS (`font` completo: «600 15px Fuente»). */
export function measureWith(font: string): Measure {
  canvas ??= document.createElement('canvas');
  const context = canvas.getContext('2d');
  if (!context) return (text) => text.length * 8;
  context.font = font;
  return (text) => context.measureText(text).width;
}

interface LabelOptions {
  /** Texto completo. */
  text: string;
  /** Líneas máximas (por defecto 1). */
  lines?: number;
  /** Escala mínima de la letra antes de recortar (1 = no reducir). Con varias líneas se ajusta a la palabra más larga; con una,
   *  al texto entero. */
  minScale?: number;
  /** Si se da, el texto son piezas separadas por « · » que se quitan enteras en vez de recortarse. */
  segments?: Segment[];
  /** Se llama con el resultado (p. ej. para mostrar otra identidad si `lines` queda vacío). */
  onfit?: (result: FitResult) => void;
}

/** Acción de Svelte: escribe en el elemento las líneas que caben en su ancho y repite el ajuste al cambiar el tamaño o
 *  cuando termina de cargar la tipografía. El `title` lleva el texto completo cuando se recortó. */
export function fitLabelAction(node: HTMLElement, options: LabelOptions) {
  let current = options;
  let lastKey = '';
  const apply = () => {
    const available = node.clientWidth;
    const key = `${available}|${current.lines ?? 1}|${current.minScale ?? 1}|${current.text}|${JSON.stringify(current.segments ?? '')}`;
    if (key === lastKey) return;
    lastKey = key;
    if (available <= 0) {
      // Sin sitio (o aún sin maquetar): no se deja el texto entero, que desbordaría; el título lleva el texto.
      node.textContent = '';
      node.title = current.text;
      current.onfit?.({ lines: [], truncated: true });
      return;
    }
    const width = available * 0.98; // margen: el canvas y el DOM no miden idéntico
    node.style.fontSize = ''; // medir siempre con la letra de la hoja de estilos, no con la ya reducida
    const style = getComputedStyle(node);
    const measure = measureWith(`${style.fontStyle} ${style.fontWeight} ${style.fontSize} ${style.fontFamily}`);
    const minScale = current.minScale ?? 1;
    const scale = current.segments || minScale >= 1
      ? 1
      : (current.lines ?? 1) > 1
        ? fitWordScale(current.text, width, measure, minScale)
        : fitScale(current.text, width, measure, minScale);
    node.style.fontSize = scale < 1 ? `${Math.round(parseFloat(style.fontSize) * scale * 10) / 10}px` : '';
    const result = current.segments
      ? fitSegments(current.segments, width, measure)
      : fitLabel(current.text, width, (text) => measure(text) * scale, current.lines ?? 1);
    node.textContent = result.lines.join('\n');
    if (result.truncated) node.title = current.text;
    else node.removeAttribute('title');
    current.onfit?.(result);
  };
  node.style.whiteSpace = (options.lines ?? 1) > 1 ? 'pre-line' : 'pre';
  node.style.overflow = 'hidden';
  node.textContent = '';
  const observer = typeof ResizeObserver === 'undefined' ? null : new ResizeObserver(apply);
  observer?.observe(node);
  void document.fonts?.ready.then(() => {
    lastKey = '';
    apply();
  });
  apply();
  return {
    update(next: LabelOptions) {
      current = next;
      apply();
    },
    destroy() {
      observer?.disconnect();
    }
  };
}
