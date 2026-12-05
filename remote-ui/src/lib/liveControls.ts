// WS-179 (a): qué controles de directo (PÁNICO, SHOW, cue anterior/siguiente, disparo) quedan libres según la pantalla, el ancho y
// la hoja de cortes. Lógica pura, sin DOM. Regla del producto: PÁNICO funciona siempre y en directo SHOW y los cues responden al
// primer toque, así que ninguna capa puede consumir el toque sobre ellos.
//
// Diseño (una sola idea, fácil de comprobar):
//  - Cada control vive en una región: la barra superior (`bar`) o el contenido de la vista (`content`).
//  - La hoja de cortes sólo puede ocupar la región `content` (App.svelte la coloca dentro de ella, nunca en `fixed` sobre la
//    ventana), así que nunca cubre la barra superior, la franja de modos ni la pestaña inferior.
//  - En Directo el contenido SON los controles (‹ ›, disparo, PÁNICO): la hoja no se abre ahí.

import type { NavTab } from './modes';
import type { ConnStatus } from './protocol';

export type LiveControl = 'panic' | 'show' | 'cue-prev' | 'cue-next' | 'fire';
export type Region = 'bar' | 'content';

/** Vistas del remoto (las mismas que `Tab` de TopBar.svelte). */
export type ViewTab = NavTab;

/** Ancho por debajo del cual la barra superior es compacta y oculta «‹ ›» (`compact={width < 600}` en App.svelte). */
export const COMPACT_BAR_WIDTH = 600;

/** Alguno de los cinco controles de directo está en el contenido de esta vista (no sólo en la barra). Fuente única. */
export function hasLiveControlsInContent(tab: ViewTab): boolean {
  const all: LiveControl[] = ['panic', 'show', 'cue-prev', 'cue-next', 'fire'];
  return all.some((c) => placements(c, tab, 1280).some((p) => p.region === 'content' && p.present));
}

/**
 * La hoja de cortes no se abre en las vistas con controles de directo en el contenido (Directo: disparo, «‹ ›» y PÁNICO;
 * Cues: anterior/siguiente): los cues no cuestan dos toques. Sale de `placements`, no de una lista aparte.
 */
export function cutsSheetAllowed(tab: ViewTab): boolean {
  return !hasLiveControlsInContent(tab);
}

/** La hoja está realmente visible: pedida y permitida en esta vista. */
export function sheetVisible(tab: ViewTab, requested: boolean): boolean {
  return requested && cutsSheetAllowed(tab);
}

export interface Placement {
  region: Region;
  /** `false` si el control no existe en esa pantalla (p. ej. «‹ ›» de la barra en el teléfono). */
  present: boolean;
}

/** Dónde está cada control en la pantalla indicada. Un control puede estar en más de un sitio (barra y Directo). */
export function placements(control: LiveControl, tab: ViewTab, width: number): Placement[] {
  const compact = isCompactBar(width);
  const out: Placement[] = [];
  switch (control) {
    case 'panic':
      out.push({ region: 'bar', present: true });
      if (tab === 'live') out.push({ region: 'content', present: true });
      break;
    case 'show':
      out.push({ region: 'bar', present: true });
      break;
    case 'cue-prev':
    case 'cue-next':
      out.push({ region: 'bar', present: !compact });
      // Directo y la vista Cues (primera fila: «Anterior», cue activo, «Siguiente») llevan los cues en el contenido.
      if (tab === 'live' || tab === 'snapshots') out.push({ region: 'content', present: true });
      break;
    case 'fire':
      if (tab === 'live') out.push({ region: 'content', present: true });
      break;
  }
  return out;
}

/** Regiones tapadas por una capa que consume el toque con esta pantalla y esta hoja. */
export function coveredRegions(tab: ViewTab, sheetRequested: boolean): Region[] {
  return sheetVisible(tab, sheetRequested) ? ['content'] : [];
}

/** El control se puede tocar (al primer toque) si tiene al menos una copia presente en una región no tapada. */
export function reachable(control: LiveControl, tab: ViewTab, width: number, sheetRequested: boolean): boolean {
  const covered = coveredRegions(tab, sheetRequested);
  return placements(control, tab, width).some((p) => p.present && !covered.includes(p.region));
}

/**
 * El contenido de la vista se desactiva (`inert`) sin enlace con el motor, salvo en Directo: allí cada toque debe llegar y
 * avisar «Sin conexión con el motor» en vez de perderse en silencio.
 */
export function contentInert(status: ConnStatus, tab: ViewTab): boolean {
  return status !== 'connected' && tab !== 'live';
}

/** Duración de un aviso: 5 s como mínimo, más 70 ms por carácter, 15 s como máximo (un error largo se puede leer). */
export function toastDurationMs(text: string): number {
  return Math.min(15_000, Math.max(5000, text.length * 70));
}

/** Ancho de ventana por debajo del cual la barra es compacta (teléfono). Una sola definición para App y `placements`. */
export function isCompactBar(width: number): boolean {
  return width < COMPACT_BAR_WIDTH;
}

/**
 * Los avisos nunca cambian el tamaño ni la posición del contenido. Si la vista tiene controles de directo en el contenido
 * (Directo), el carril de avisos ocupa una franja fija reservada arriba; en las demás se superpone a la franja superior de
 * `.stage`, donde no hay ningún control de directo. Revisadas todas las vistas: sólo Directo (PÁNICO, «‹ ›», disparo) y Cues
 * (anterior/siguiente) los llevan arriba; Rack, Cadena, Biblioteca, Canales, Mapeo, Más, Ajustes y Plugin, no.
 */
export function toastReserved(tab: ViewTab): boolean {
  return hasLiveControlsInContent(tab);
}
