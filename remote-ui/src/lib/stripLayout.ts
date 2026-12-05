// Disposición de una tira de canal (WS-082): el espejo en TypeScript de `layoutStrip` y sus auxiliares de
// core/ui/src/rack/StripLayout.cpp (ADR-0010 anexo C). Pura, sin DOM. «Tarjeta
// llena → compacta → +N», con el mini-panel de la tarjeta abierta en línea. El remoto no conoce los plugins fijados, así
// que ningún elemento va fijado.

import { r, stripChrome, windowChrome, type Metrics } from './design';

export type CardForm = 'full' | 'compact';

export interface StripItem {
  pinned?: boolean;
}

export interface StripLayoutInput {
  /** Alto de cliente de la ventana (`Hc`): el del navegador menos nada; las barras ya cuentan en `windowChrome`. */
  clientHeight: number;
  /** Ancho de la tira, que es el de sus tarjetas y el del mini-panel. */
  cardWidth: number;
  items: readonly StripItem[];
  /** Tarjeta con el mini-panel abierto. */
  openIndex?: number | null;
  /** Parámetros clave disponibles (2..8). */
  profileParams?: number;
  showMode?: boolean;
}

export interface StripLayout {
  fader: number;
  cardZone: number;
  form: CardForm;
  visible: number[];
  hidden: number;
  panelParams: number;
  panelColumns: number;
  panelHeight: number;
  usedHeight: number;
  showMoreButton: boolean;
  showThumbnail: boolean;
  moreOpensScreen: boolean;
  addTarget: boolean;
}

const GAP_TO_TEXT = 8; // = PluginCard.cpp

function cardHeight(m: Metrics, form: CardForm): number {
  return form === 'full' ? m.cardFull : m.cardCompact;
}

function blockHeight(m: Metrics, count: number, form: CardForm): number {
  return count <= 0 ? 0 : count * cardHeight(m, form) + (count - 1) * m.cardGap;
}

/** Cuántas tarjetas de `form` caben en `room` px (con huecos entre ellas). */
function fitCount(m: Metrics, room: number, form: CardForm): number {
  return Math.max(0, Math.floor((room + m.cardGap) / (cardHeight(m, form) + m.cardGap)));
}

/** Elige `count` de `candidates` (orden de cadena): primero los fijados, luego el resto, hasta llenar. */
function pick(items: readonly StripItem[], candidates: readonly number[], count: number): number[] {
  const chosen: number[] = [];
  for (const i of candidates) if (chosen.length < count && items[i].pinned) chosen.push(i);
  for (const i of candidates) if (chosen.length < count && !items[i].pinned) chosen.push(i);
  return chosen.sort((a, b) => a - b);
}

export function faderHeight(m: Metrics, clientHeight: number): number {
  return Math.min(m.faderMax, Math.max(m.faderMin, r(0.25 * (clientHeight - windowChrome(m)))));
}

export function cardZoneHeight(m: Metrics, clientHeight: number): number {
  return Math.max(0, clientHeight - windowChrome(m) - stripChrome(m) - faderHeight(m, clientHeight));
}

export function cardCapacity(m: Metrics, zone: number, form: CardForm): number {
  return fitCount(m, zone, form);
}

export function miniPanelColumns(m: Metrics, panelWidth: number): number {
  return panelWidth - 2 * m.stripPad >= 2 * m.paramMin + m.gap ? 2 : 1;
}

export function miniPanelHeight(m: Metrics, params: number, columns: number): number {
  const k = Math.min(8, Math.max(2, params));
  const c = Math.min(2, Math.max(1, columns));
  const rows = Math.ceil(k / c) + 1;
  return 1 + m.stripPad + rows * m.ctl + (rows - 1) * m.cardGap + m.stripPad;
}

/** Si caben «⋯» y la miniatura en la cabecera de una tarjeta llena de ese ancho. */
export function cardHeaderFit(m: Metrics, cardWidth: number): { more: boolean; thumbnail: boolean } {
  const pad = Math.floor((m.cardFull - m.glyphFull) / 2);
  const textRoom = (boxW: number) => {
    const textX = pad + boxW + GAP_TO_TEXT;
    const moreX = cardWidth - pad - m.ctl;
    const bypassXWithMore = moreX - m.cardGap - m.ctl;
    const moreVisible = bypassXWithMore - GAP_TO_TEXT - textX >= m.textMin;
    const bypassX = moreVisible ? bypassXWithMore : moreX;
    return { moreVisible, room: bypassX - GAP_TO_TEXT - textX };
  };
  const withGlyph = textRoom(m.glyphFull);
  const withThumb = textRoom(m.thumbWidth);
  return { more: withGlyph.moreVisible, thumbnail: withThumb.moreVisible === withGlyph.moreVisible && withThumb.room >= m.textMin };
}

export function layoutStrip(m: Metrics, input: StripLayoutInput): StripLayout {
  const items = input.items;
  const count = items.length;
  const Z = cardZoneHeight(m, input.clientHeight);
  const header = cardHeaderFit(m, input.cardWidth);
  const out: StripLayout = {
    fader: faderHeight(m, input.clientHeight),
    cardZone: Z,
    form: 'full',
    visible: [],
    hidden: 0,
    panelParams: 0,
    panelColumns: 0,
    panelHeight: 0,
    usedHeight: 0,
    showMoreButton: header.more,
    showThumbnail: header.thumbnail,
    moreOpensScreen: input.showMode === true,
    addTarget: false
  };
  const open = input.openIndex !== undefined && input.openIndex !== null && input.openIndex >= 0 && input.openIndex < count ? input.openIndex : null;
  const profileParams = input.profileParams ?? 4;

  // Mini-panel: el mayor k de 2..perfil que deja sitio a la tarjeta llena, al panel y a una compacta (o «+N»).
  let k = 0;
  let columns = 0;
  let panelHeight = 0;
  if (open !== null && profileParams >= 2) {
    columns = miniPanelColumns(m, input.cardWidth);
    for (let candidate = Math.min(profileParams, 8); candidate >= 2; candidate -= 1) {
      const panel = miniPanelHeight(m, candidate, columns);
      const tail = count > 1 ? m.cardGap + m.cardCompact : 0;
      if (m.cardFull + panel + tail <= Z) {
        k = candidate;
        panelHeight = panel;
        break;
      }
    }
  }
  out.panelParams = k;
  out.panelColumns = k > 0 ? columns : 0;
  out.panelHeight = panelHeight;

  const all = Array.from({ length: count }, (_, i) => i);

  if (k > 0 && open !== null) {
    // Abierta + panel arriba; las demás con lo que queda: O = Z − cardFull − M(k) − cardGap.
    const others = all.filter((i) => i !== open);
    const room = Z - m.cardFull - panelHeight - m.cardGap;
    const n = others.length;
    let shown = 0;
    out.form = 'full';
    if (n > 0) {
      if (blockHeight(m, n, 'full') <= room) shown = n;
      else if (blockHeight(m, n, 'compact') <= room) {
        out.form = 'compact';
        shown = n;
      } else {
        out.form = 'compact';
        shown = Math.max(0, fitCount(m, room, 'compact') - 1);
      }
    }
    const chosen = pick(items, others, shown);
    chosen.push(open);
    chosen.sort((a, b) => a - b);
    out.visible = chosen;
    out.hidden = count - chosen.length;
    const othersShown = chosen.length - 1;
    let used = m.cardFull + panelHeight;
    if (othersShown > 0) used += m.cardGap + blockHeight(m, othersShown, out.form);
    if (out.hidden > 0) used += m.cardGap + m.cardCompact;
    out.usedHeight = used;
  } else {
    if (blockHeight(m, count, 'full') <= Z) {
      out.form = 'full';
      out.visible = all;
    } else if (blockHeight(m, count, 'compact') <= Z) {
      out.form = 'compact';
      out.visible = all;
    } else {
      out.form = 'compact';
      const shown = Math.max(0, fitCount(m, Z, 'compact') - 1);
      let candidates = all;
      const chosen: number[] = [];
      if (open !== null && shown > 0) {
        // La tarjeta tocada, aunque no quepa su panel, sigue siendo la primera en prioridad.
        chosen.push(open);
        candidates = candidates.filter((i) => i !== open);
      }
      chosen.push(...pick(items, candidates, shown - chosen.length));
      chosen.sort((a, b) => a - b);
      out.visible = chosen;
    }
    out.hidden = count - out.visible.length;
    const shown = out.visible.length;
    let used = blockHeight(m, shown, out.form);
    if (out.hidden > 0) used += (shown > 0 ? m.cardGap : 0) + m.cardCompact;
    out.usedHeight = used;
  }
  out.addTarget = !input.showMode && out.hidden === 0 && Z - out.usedHeight >= m.cardCompact + (out.usedHeight > 0 ? m.cardGap : 0);
  return out;
}
