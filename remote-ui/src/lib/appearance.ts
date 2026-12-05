// Apariencia del remoto (WS-082): tema (oscuro por defecto) y densidad (Táctil por defecto en tablet, Normal si el
// puntero es fino, como pide el refinamiento). Lo elegido se guarda en el navegador y se aplica como atributos de
// `<html>` (`data-theme`, `data-density`) que `theme.css` convierte en tokens. Lógica pura aparte del DOM.

import { THEME_IDS, type ThemeId } from './themes.generated';

/** Los cinco temas (WS-116 b). `dark` y `light` son los clásicos de la v2 y siguen valiendo en lo ya guardado. */
export type ThemeChoice = ThemeId;
export type DensityChoice = 'auto' | 'touch' | 'normal';

export interface Appearance {
  theme: ThemeChoice;
  density: DensityChoice;
}

/** Estudio es el tema por defecto en instalaciones nuevas (decisión del proyecto, 2026-11-06). */
export const DEFAULT_THEME: ThemeChoice = 'estudio';
export const DEFAULT_APPEARANCE: Appearance = { theme: DEFAULT_THEME, density: 'auto' };
export const APPEARANCE_KEY = 'backlinedsp.remote.appearance';

/** Densidad efectiva: «auto» da Normal con puntero fino (ratón) y Táctil en el resto (tablet). */
export function resolveDensity(choice: DensityChoice, pointerFine: boolean): 'touch' | 'normal' {
  if (choice === 'touch' || choice === 'normal') return choice;
  return pointerFine ? 'normal' : 'touch';
}

export function isThemeId(value: unknown): value is ThemeChoice {
  return typeof value === 'string' && (THEME_IDS as string[]).includes(value);
}

/** Tema pedido en la URL (`?theme=consola`), o `null` si no hay o no es válido. No hay protocolo nuevo: sólo la URL. */
export function themeFromQuery(search: string): ThemeChoice | null {
  try {
    const value = new URLSearchParams(search).get('theme');
    return isThemeId(value) ? value : null;
  } catch {
    return null;
  }
}

export function parseAppearance(raw: string | null): Appearance {
  if (!raw) return DEFAULT_APPEARANCE;
  try {
    const value = JSON.parse(raw) as Partial<Appearance>;
    return {
      theme: isThemeId(value.theme) ? value.theme : DEFAULT_THEME,
      density: value.density === 'touch' || value.density === 'normal' ? value.density : 'auto'
    };
  } catch {
    return DEFAULT_APPEARANCE;
  }
}

export function loadAppearance(storage: Pick<Storage, 'getItem'> | null): Appearance {
  try {
    return parseAppearance(storage?.getItem(APPEARANCE_KEY) ?? null);
  } catch {
    return DEFAULT_APPEARANCE;
  }
}

export function saveAppearance(storage: Pick<Storage, 'setItem'> | null, appearance: Appearance): void {
  try {
    storage?.setItem(APPEARANCE_KEY, JSON.stringify(appearance));
  } catch {
    /* sin almacenamiento: vale para esta sesión */
  }
}

/** Atributos que `theme.css` espera en `<html>`. */
export function appearanceAttributes(appearance: Appearance, pointerFine: boolean): { theme: ThemeChoice; density: 'touch' | 'normal' } {
  return { theme: appearance.theme, density: resolveDensity(appearance.density, pointerFine) };
}

export function applyAppearance(root: HTMLElement, appearance: Appearance, pointerFine: boolean): void {
  const attrs = appearanceAttributes(appearance, pointerFine);
  root.dataset.theme = attrs.theme;
  root.dataset.density = attrs.density;
}
