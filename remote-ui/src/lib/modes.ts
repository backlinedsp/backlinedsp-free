// Navegación por modos del remoto (WS-114 e, ADR-0012 punto 6). Puro, sin DOM: la franja de modos de la tablet (reparto
// portado de `planModeBar` del escritorio), la pestaña inferior del teléfono y el historial del navegador. Los componentes
// sólo aplican lo que sale de aquí y los tests lo prueban a varios anchos.

import type { IconName } from './icons';

/** Los seis modos de la franja, en este orden y con las teclas 1 a 6 del escritorio. */
export type Mode = 'rack' | 'chain' | 'cues' | 'channels' | 'mapping' | 'live';

/** Vistas del remoto. `snapshots` es el modo «Cues»; `library` y `settings` no son modos; `more` es la lista del teléfono. */
export type NavTab = 'rack' | 'chain' | 'library' | 'snapshots' | 'settings' | 'live' | 'channels' | 'mapping' | 'more';

export interface ModeSpec {
  mode: Mode;
  tab: NavTab;
  icon: IconName;
  label: string;
}

export const MODES: readonly ModeSpec[] = [
  { mode: 'rack', tab: 'rack', icon: 'rack', label: 'Rack' },
  { mode: 'chain', tab: 'chain', icon: 'chain', label: 'Cadena' },
  { mode: 'cues', tab: 'snapshots', icon: 'snapshots', label: 'Cues' },
  { mode: 'channels', tab: 'channels', icon: 'io', label: 'Canales' },
  { mode: 'mapping', tab: 'mapping', icon: 'midi', label: 'Mapping' },
  { mode: 'live', tab: 'live', icon: 'live', label: 'Directo' }
];

/** Ancho (px) desde el que la app es la de la tablet; por debajo, la del teléfono con pestaña inferior. */
export const TABLET_MIN_WIDTH = 768;

export type LayoutKind = 'tablet' | 'phone';

export function layoutKind(width: number): LayoutKind {
  return width >= TABLET_MIN_WIDTH ? 'tablet' : 'phone';
}

/** Modo resaltado para una vista; `null` si la vista no es un modo (biblioteca, Ajustes, la lista «Más»). */
export function modeOfTab(tab: NavTab): Mode | null {
  return MODES.find((spec) => spec.tab === tab)?.mode ?? null;
}

export function tabOfMode(mode: Mode): NavTab {
  return MODES.find((spec) => spec.mode === mode)!.tab;
}

/** Ancho mínimo (px) de un modo con icono y rótulo, de un botón sólo icono y hueco entre botones. */
export const MODE_BUTTON_MIN_WIDTH = 104;
export const MODE_ICON_WIDTH = 48;
export const MODE_BAR_GAP = 8;

export interface ModeBarPlan {
  /** Con rótulos; si no, TODOS los botones pasan a sólo icono (nunca unos sí y otros no). */
  labels: boolean;
}

/**
 * Reparto de la franja de la tablet. Primero rótulos e iconos; si los seis modos más la biblioteca y Ajustes no caben,
 * todos sólo icono. `compact` es la preferencia «Barra de modos compacta»: el remoto no la recibe por el protocolo, así
 * que se lee de `?compact=1` en la dirección (local) y fuerza los iconos con el mismo alto.
 */
export function planModeBar(width: number, compact = false): ModeBarPlan {
  const buttons = MODES.length;
  const extras = 2; // biblioteca y Ajustes, siempre sólo icono
  const need = buttons * MODE_BUTTON_MIN_WIDTH + extras * MODE_ICON_WIDTH + (buttons + extras + 1) * MODE_BAR_GAP;
  return { labels: !compact && width >= need };
}

export function compactFromQuery(search: string): boolean {
  return new URLSearchParams(search).get('compact') === '1';
}

// ---- Teléfono ------------------------------------------------------------------------------------------------------

export interface PhoneTab {
  tab: NavTab;
  icon: IconName;
  label: string;
}

/** Pestaña inferior del teléfono: Directo · Cues · Rack · Más. */
export const PHONE_TABS: readonly PhoneTab[] = [
  { tab: 'live', icon: 'live', label: 'Directo' },
  { tab: 'snapshots', icon: 'snapshots', label: 'Cues' },
  { tab: 'rack', icon: 'rack', label: 'Rack' },
  { tab: 'more', icon: 'more', label: 'Más' }
];

/** Entradas de «Más»: Canales y Mapping (sólo lectura), la Cadena (sólo lectura), los plugins y Ajustes. */
export const MORE_ENTRIES: readonly PhoneTab[] = [
  { tab: 'channels', icon: 'io', label: 'Canales' },
  { tab: 'mapping', icon: 'midi', label: 'Mapping' },
  { tab: 'chain', icon: 'chain', label: 'Cadena' },
  { tab: 'library', icon: 'plugins', label: 'Plugins' },
  { tab: 'settings', icon: 'settings', label: 'Ajustes' }
];

/** Objetivo táctil mínimo del teléfono (px). */
export const PHONE_TARGET_MIN = 48;

/** Pestaña inferior resaltada: una vista de «Más» resalta «Más». */
export function phoneTabFor(tab: NavTab): NavTab {
  if (PHONE_TABS.some((entry) => entry.tab === tab)) return tab;
  return 'more';
}

/** Qué hace el historial del navegador al cambiar de vista. En el teléfono «atrás» vuelve a la vista anterior. */
export function historyAction(previousHash: string, nextHash: string, layout: LayoutKind): 'push' | 'replace' | 'none' {
  if (previousHash === nextHash) return 'none';
  return layout === 'phone' ? 'push' : 'replace';
}
