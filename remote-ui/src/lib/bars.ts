// Reparto de las barras superior e inferior según el ancho (WS-082).
// Puro, sin DOM: los componentes sólo aplican el nivel que sale de aquí, y los tests lo prueban a varios anchos.

/** Niveles de recorte de la barra superior: 0 todo; 1 sin nombre del show; 2 sin estado; 3 sin «sig.: …» ni marca. */
export type TopBarLevel = 0 | 1 | 2 | 3;

export const TOP_BAR_BREAKPOINTS = [1100, 960, 820] as const;

export function topBarLevel(width: number): TopBarLevel {
  if (width > TOP_BAR_BREAKPOINTS[0]) return 0;
  if (width > TOP_BAR_BREAKPOINTS[1]) return 1;
  if (width > TOP_BAR_BREAKPOINTS[2]) return 2;
  return 3;
}

export interface TopBarParts {
  brand: boolean;
  showName: boolean;
  status: boolean;
  next: boolean;
  /** Siempre visibles: SHOW y PÁNICO no ceden sitio. */
  show: true;
  panic: true;
}

export function topBarParts(level: TopBarLevel): TopBarParts {
  return { brand: level < 3, showName: level < 1, status: level < 2, next: level < 3, show: true, panic: true };
}

/** Ancho mínimo por botón de la barra inferior con icono y rótulo. */
export const BOTTOM_BUTTON_MIN_WIDTH = 100;

/** Si no caben los rótulos, TODOS los botones pasan a sólo icono (nunca uno sí y otro no). */
export function bottomBarLabels(width: number, buttons: number): boolean {
  return width >= buttons * BOTTOM_BUTTON_MIN_WIDTH;
}

/** Ancho (px) por debajo del cual la barra superior es la del teléfono. */
export const PHONE_WIDTH = 600;

/**
 * Bloque del snapshot activo en la barra superior (WS-098). El número NUNCA se recorta: es una pieza propia y completa.
 * El nombre es lo último que cede (después del nombre del show, el estado y «sig.:») y se quita entero en el teléfono,
 * en vez de dejar un texto con puntos suspensivos a mitad de número («1..»).
 */
export function snapshotBlockParts(width: number): { number: true; name: boolean } {
  return { number: true, name: width >= PHONE_WIDTH };
}

/** Escalas tipográficas del título de la pantalla de plugin, de mayor a menor. */
export type TitleScale = 'title' | 'bodyStrong';

const TITLE_CHAR_EM = 0.58;
const TITLE_PX = 20;

/**
 * Escala del título de la pantalla de plugin (WS-098). Primero se reduce la escala; sólo si la palabra más larga no cabe
 * ni así, el componente permite `overflow-wrap: anywhere` (último recurso). Nunca se parte «Dinámica» si cabe en dos líneas.
 * `boxPx` es el ancho disponible para el título.
 */
export function pluginTitleScale(label: string, boxPx: number): { scale: TitleScale; breakAnywhere: boolean } {
  const longest = label.split(/\s+/).reduce((max, word) => Math.max(max, [...word].length), 0);
  const need = (px: number) => longest * px * TITLE_CHAR_EM;
  if (need(TITLE_PX) <= boxPx) return { scale: 'title', breakAnywhere: false };
  const small = 15;
  if (need(small) <= boxPx) return { scale: 'bodyStrong', breakAnywhere: false };
  return { scale: 'bodyStrong', breakAnywhere: true };
}
