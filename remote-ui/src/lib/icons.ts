// Iconos propios del remoto (WS-082, ADR-0010 decisión 5 y anexo D): las mismas 47 rutas SVG de la rejilla de 24 px que
// usa el escritorio (core/ui/include/backlinedsp/ui/IconData.h). Un test compara nombres, estilos y rutas con ese archivo:
// si el escritorio cambia un icono, este archivo se regenera. Ningún carácter hace de icono.

export type IconStyle = 'stroke' | 'fill' | 'fillStroke';

export interface IconSpec {
  name: string;
  style: IconStyle;
  /** Trazado SVG (atributo `d`) en una rejilla de 24 px. */
  d: string;
}

export const ICON_GRID = 24;
export const ICON_STROKE = 1.75;

export const ICONS: readonly IconSpec[] = [
  { name: 'chevronLeft', style: 'stroke', d: 'M15 5l-7 7l7 7' },
  { name: 'chevronRight', style: 'stroke', d: 'M9 5l7 7l-7 7' },
  { name: 'chevronUp', style: 'stroke', d: 'M5 15l7-7l7 7' },
  { name: 'chevronDown', style: 'stroke', d: 'M5 9l7 7l7-7' },
  { name: 'close', style: 'stroke', d: 'M6 6l12 12M18 6L6 18' },
  { name: 'more', style: 'fill', d: 'M3.1 12a1.9 1.9 0 1 0 3.8 0a1.9 1.9 0 1 0 -3.8 0ZM10.1 12a1.9 1.9 0 1 0 3.8 0a1.9 1.9 0 1 0 -3.8 0ZM17.1 12a1.9 1.9 0 1 0 3.8 0a1.9 1.9 0 1 0 -3.8 0Z' },
  { name: 'back', style: 'stroke', d: 'M20 12H5M11 5l-7 7l7 7' },
  { name: 'rack', style: 'stroke', d: 'M4.5 4h2.5a1 1 0 0 1 1 1v14a1 1 0 0 1 -1 1h-2.5a1 1 0 0 1 -1 -1v-14a1 1 0 0 1 1 -1ZM10.75 4h2.5a1 1 0 0 1 1 1v14a1 1 0 0 1 -1 1h-2.5a1 1 0 0 1 -1 -1v-14a1 1 0 0 1 1 -1ZM17 4h2.5a1 1 0 0 1 1 1v14a1 1 0 0 1 -1 1h-2.5a1 1 0 0 1 -1 -1v-14a1 1 0 0 1 1 -1Z' },
  { name: 'chain', style: 'stroke', d: 'M3.25 6.5a2.25 2.25 0 1 0 4.5 0a2.25 2.25 0 1 0 -4.5 0ZM3.25 17.5a2.25 2.25 0 1 0 4.5 0a2.25 2.25 0 1 0 -4.5 0ZM16.25 12a2.25 2.25 0 1 0 4.5 0a2.25 2.25 0 1 0 -4.5 0ZM7.6 7.4L16.4 11.2M7.6 16.6L16.4 12.8' },
  { name: 'snapshots', style: 'stroke', d: 'M5 7h14a2 2 0 0 1 2 2v9a2 2 0 0 1 -2 2h-14a2 2 0 0 1 -2 -2v-9a2 2 0 0 1 2 -2ZM8.75 13.5a3.25 3.25 0 1 0 6.5 0a3.25 3.25 0 1 0 -6.5 0ZM8.5 7l1.2-2.5h4.6l1.2 2.5' },
  { name: 'io', style: 'stroke', d: 'M3.5 12a8.5 8.5 0 1 0 17 0a8.5 8.5 0 1 0 -17 0ZM8.75 12a3.25 3.25 0 1 0 6.5 0a3.25 3.25 0 1 0 -6.5 0ZM12 3.5V6' },
  { name: 'plugins', style: 'stroke', d: 'M5 3.5h4a1.5 1.5 0 0 1 1.5 1.5v4a1.5 1.5 0 0 1 -1.5 1.5h-4a1.5 1.5 0 0 1 -1.5 -1.5v-4a1.5 1.5 0 0 1 1.5 -1.5ZM15 3.5h4a1.5 1.5 0 0 1 1.5 1.5v4a1.5 1.5 0 0 1 -1.5 1.5h-4a1.5 1.5 0 0 1 -1.5 -1.5v-4a1.5 1.5 0 0 1 1.5 -1.5ZM5 13.5h4a1.5 1.5 0 0 1 1.5 1.5v4a1.5 1.5 0 0 1 -1.5 1.5h-4a1.5 1.5 0 0 1 -1.5 -1.5v-4a1.5 1.5 0 0 1 1.5 -1.5ZM17 13.5v7M13.5 17h7' },
  { name: 'settings', style: 'stroke', d: 'M8.8 12a3.2 3.2 0 1 0 6.4 0a3.2 3.2 0 1 0 -6.4 0ZM4.8 12a7.2 7.2 0 1 0 14.4 0a7.2 7.2 0 1 0 -14.4 0ZM19.2 12L22 12M17.09 17.09L19.07 19.07M12 19.2L12 22M6.91 17.09L4.93 19.07M4.8 12L2 12M6.91 6.91L4.93 4.93M12 4.8L12 2M17.09 6.91L19.07 4.93' },
  { name: 'palette', style: 'stroke', d: 'M9 9h6v6H9ZM9 9V6.5A2.5 2.5 0 1 0 6.5 9H9ZM15 9V6.5A2.5 2.5 0 1 1 17.5 9H15ZM9 15v2.5A2.5 2.5 0 1 1 6.5 15H9ZM15 15v2.5A2.5 2.5 0 1 0 17.5 15H15Z' },
  { name: 'live', style: 'stroke', d: 'M10 12a2 2 0 1 0 4 0a2 2 0 1 0 -4 0ZM7.8 7.8a6 6 0 0 0 0 8.4M16.2 7.8a6 6 0 0 1 0 8.4M4.9 4.9a10 10 0 0 0 0 14.2M19.1 4.9a10 10 0 0 1 0 14.2' },
  { name: 'add', style: 'stroke', d: 'M12 5v14M5 12h14' },
  { name: 'remove', style: 'stroke', d: 'M4 7h16M9 7V4.5h6V7M6 7l1 13h10l1-13M10 11v6M14 11v6' },
  { name: 'copy', style: 'stroke', d: 'M10.5 8.5h7.5a2 2 0 0 1 2 2v7.5a2 2 0 0 1 -2 2h-7.5a2 2 0 0 1 -2 -2v-7.5a2 2 0 0 1 2 -2ZM15.5 8.5V6a2 2 0 0 0-2-2H6a2 2 0 0 0-2 2v7.5a2 2 0 0 0 2 2h2.5' },
  { name: 'replace', style: 'stroke', d: 'M4 8h13M13 4l4 4l-4 4M20 16H7M11 12l-4 4l4 4' },
  { name: 'move', style: 'stroke', d: 'M12 3v18M3 12h18M9 6l3-3l3 3M9 18l3 3l3-3M6 9l-3 3l3 3M18 9l3 3l-3 3' },
  { name: 'edit', style: 'stroke', d: 'M4 20v-4L15.5 4.5a2.1 2.1 0 0 1 3 0l1 1a2.1 2.1 0 0 1 0 3L8 20ZM13.5 6.5l4 4' },
  { name: 'search', style: 'stroke', d: 'M4 10.5a6.5 6.5 0 1 0 13 0a6.5 6.5 0 1 0 -13 0ZM15.5 15.5L20.5 20.5' },
  { name: 'folder', style: 'stroke', d: 'M3.5 7a2 2 0 0 1 2-2H10l2 2.5h6.5a2 2 0 0 1 2 2V17.5a2 2 0 0 1-2 2h-13a2 2 0 0 1-2-2Z' },
  { name: 'rescan', style: 'stroke', d: 'M20 11a8 8 0 0 0-14.3-4.5L4 8.5M4 4v4.5h4.5M4 13a8 8 0 0 0 14.3 4.5L20 15.5M20 20v-4.5h-4.5' },
  { name: 'openExternal', style: 'stroke', d: 'M14 4h6v6M20 4l-9 9M18 14v4.5a1.5 1.5 0 0 1-1.5 1.5h-11A1.5 1.5 0 0 1 4 18.5v-11A1.5 1.5 0 0 1 5.5 6H10' },
  { name: 'undo', style: 'stroke', d: 'M8 5L4 9l4 4M4 9h10a6 6 0 0 1 0 12h-4' },
  { name: 'bypass', style: 'stroke', d: 'M3 14h4M17 14h4M7 14a5 5 0 0 1 10 0M9 18.5h6' },
  { name: 'lock', style: 'stroke', d: 'M7 10.5h10a2 2 0 0 1 2 2v6a2 2 0 0 1 -2 2h-10a2 2 0 0 1 -2 -2v-6a2 2 0 0 1 2 -2ZM8 10.5V8a4 4 0 0 1 8 0v2.5M12 14.5v2' },
  { name: 'pin', style: 'stroke', d: 'M9 3.5h6v1.5l-1 1v4l2.5 3.5h-9l2.5-3.5v-4l-1-1ZM12 14v6.5' },
  { name: 'pinFilled', style: 'fillStroke', d: 'M9 3.5h6v1.5l-1 1v4l2.5 3.5h-9l2.5-3.5v-4l-1-1ZM12 14v6.5' },
  { name: 'star', style: 'stroke', d: 'M12 3.5l2.6 5.4l5.9 0.8l-4.3 4.1l1 5.9L12 16.9l-5.2 2.8l1-5.9l-4.3-4.1l5.9-0.8Z' },
  { name: 'starFilled', style: 'fillStroke', d: 'M12 3.5l2.6 5.4l5.9 0.8l-4.3 4.1l1 5.9L12 16.9l-5.2 2.8l1-5.9l-4.3-4.1l5.9-0.8Z' },
  { name: 'warning', style: 'stroke', d: 'M12 3.5L21.5 20h-19ZM12 10v4.5M12 17.2h0.01' },
  { name: 'error', style: 'stroke', d: 'M3 12a9 9 0 1 0 18 0a9 9 0 1 0 -18 0ZM9 9l6 6M15 9l-6 6' },
  { name: 'info', style: 'stroke', d: 'M3 12a9 9 0 1 0 18 0a9 9 0 1 0 -18 0ZM12 11v6M12 7.5h0.01' },
  { name: 'check', style: 'stroke', d: 'M4.5 12.5l5 5L19.5 6.5' },
  { name: 'loading', style: 'stroke', d: 'M12 3a9 9 0 1 0 9 9' },
  { name: 'sidechain', style: 'stroke', d: 'M3.5 12a4 4 0 1 0 8 0a4 4 0 1 0 -8 0ZM11.5 12H21M17.5 12v3.5M21 12v2.5' },
  { name: 'send', style: 'stroke', d: 'M6 18L18 6M9 6h9v9' },
  { name: 'sum', style: 'stroke', d: 'M18 5H6.5l6 7l-6 7H18' },
  { name: 'latency', style: 'stroke', d: 'M3 12a9 9 0 1 0 18 0a9 9 0 1 0 -18 0ZM12 7v5l3.5 2' },
  { name: 'editor', style: 'stroke', d: 'M5 4.5h14a2 2 0 0 1 2 2v11a2 2 0 0 1 -2 2h-14a2 2 0 0 1 -2 -2v-11a2 2 0 0 1 2 -2ZM3 9.5h18M6 7h0.01M8.5 7h0.01' },
  { name: 'genericUi', style: 'stroke', d: 'M12.8 7a2.2 2.2 0 1 0 4.4 0a2.2 2.2 0 1 0 -4.4 0ZM6.8 17a2.2 2.2 0 1 0 4.4 0a2.2 2.2 0 1 0 -4.4 0ZM4 7h8.8M17.2 7H20M4 17h2.8M11.2 17H20' },
  { name: 'tablet', style: 'stroke', d: 'M7.5 2.5h9a2.5 2.5 0 0 1 2.5 2.5v14a2.5 2.5 0 0 1 -2.5 2.5h-9a2.5 2.5 0 0 1 -2.5 -2.5v-14a2.5 2.5 0 0 1 2.5 -2.5ZM11 18.5h2' },
  { name: 'midi', style: 'stroke', d: 'M3 12a9 9 0 1 0 18 0a9 9 0 1 0 -18 0ZM7 12h0.01M8.5 8.5h0.01M12 7h0.01M15.5 8.5h0.01M17 12h0.01M10 17h4' },
  { name: 'headphones', style: 'stroke', d: 'M4 15v-3a8 8 0 0 1 16 0v3M4 14.5a1 1 0 0 1 1 -1h2v6h-2a1 1 0 0 1 -1 -1ZM20 14.5a1 1 0 0 0 -1 -1h-2v6h2a1 1 0 0 0 1 -1Z' },
  { name: 'minus', style: 'stroke', d: 'M4.5 12h15' },
  { name: 'eye', style: 'stroke', d: 'M2.5 12C5 7.5 8.5 5.5 12 5.5C15.5 5.5 19 7.5 21.5 12C19 16.5 15.5 18.5 12 18.5C8.5 18.5 5 16.5 2.5 12ZM9 12a3 3 0 1 0 6 0a3 3 0 1 0 -6 0Z' },
];

const byName = new Map(ICONS.map((icon) => [icon.name, icon]));

export type IconName = 'chevronLeft' | 'chevronRight' | 'chevronUp' | 'chevronDown' | 'close' | 'more' | 'back' | 'rack' | 'chain' | 'snapshots' | 'io' | 'plugins' | 'settings' | 'palette' | 'live' | 'add' | 'remove' | 'copy' | 'replace' | 'move' | 'edit' | 'search' | 'folder' | 'rescan' | 'openExternal' | 'undo' | 'bypass' | 'lock' | 'pin' | 'pinFilled' | 'star' | 'starFilled' | 'warning' | 'error' | 'info' | 'check' | 'loading' | 'sidechain' | 'send' | 'sum' | 'latency' | 'editor' | 'genericUi' | 'tablet' | 'midi' | 'headphones' | 'minus' | 'eye';

export function iconSpec(name: IconName): IconSpec {
  return byName.get(name)!;
}
