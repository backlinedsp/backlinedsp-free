// WS-141: ámbar para todo lo activo o seleccionado (el azul es sólo el foco de teclado), fila elegida de Canales legible en
// los cinco temas, una sola señal de SHOW en el teléfono y «modo activo» comprobado sobre los componentes (no sólo sobre
// funciones puras). Los componentes se renderizan con `svelte/server` (sin DOM ni dependencias nuevas).
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { render } from 'svelte/server';
import { describe, expect, it } from 'vitest';
import { contrastRatio } from '../src/lib/design';
import { MODES, tabOfMode } from '../src/lib/modes';
import { RemoteStore } from '../src/lib/store';
import { THEMES, THEME_IDS } from '../src/lib/themes.generated';
import ModeBar from '../src/components/ModeBar.svelte';
import TopBar from '../src/components/TopBar.svelte';
import { FakeSocket, createSocket, sampleDoc } from './helpers';

const read = (path: string) => readFileSync(fileURLToPath(new URL(path, import.meta.url)), 'utf-8');
const themeCss = read('../src/theme.css');
const channelsScreen = read('../src/components/ChannelsScreen.svelte');

/** Matiz (grados) y saturación de un #rrggbb. */
function hueSat(hex: string): { hue: number; sat: number } {
  const [r, g, b] = [1, 3, 5].map((i) => parseInt(hex.slice(i, i + 2), 16) / 255);
  const mx = Math.max(r, g, b);
  const mn = Math.min(r, g, b);
  const d = mx - mn;
  if (d === 0) return { hue: 0, sat: 0 };
  let h = mx === r ? ((g - b) / d) % 6 : mx === g ? (b - r) / d + 2 : (r - g) / d + 4;
  h *= 60;
  return { hue: h < 0 ? h + 360 : h, sat: mx === 0 ? 0 : d / mx };
}
const isBlue = (hex: string) => {
  const { hue, sat } = hueSat(hex);
  return sat > 0.25 && hue >= 205 && hue <= 260;
};

describe('WS-141 remoto: acento y foco', () => {
  const focusDark = /--focus:\s*(#[0-9a-f]{6})/i.exec(themeCss)![1];
  const focusLight = /html\[data-theme='light'\] \{\s*--focus:\s*(#[0-9a-f]{6})/i.exec(themeCss)![1];

  it('el token de activo de ningún tema es azul y el foco sí lo es y es distinto del activo', () => {
    for (const id of THEME_IDS) {
      const { accent } = THEMES[id].tokens;
      const focus = id === 'light' ? focusLight : focusDark;
      expect(isBlue(accent), `${id}: accent ${accent}`).toBe(false);
      expect(isBlue(focus), `${id}: focus ${focus}`).toBe(true);
      expect(focus.toLowerCase()).not.toBe(accent.toLowerCase());
    }
  });

  it('el anillo de foco llega a 3:1 contra el fondo y la superficie de cada tema', () => {
    const lines: string[] = [];
    for (const id of THEME_IDS) {
      const t = THEMES[id].tokens;
      const focus = id === 'light' ? focusLight : focusDark;
      const vsBg = contrastRatio(focus, t.bg);
      const vsSurface = contrastRatio(focus, t.surface);
      lines.push(`[06] foco ${id.padEnd(9)} ${focus} / fondo ${vsBg.toFixed(2)} / superficie ${vsSurface.toFixed(2)}`);
      expect(vsBg, `${id} fondo`).toBeGreaterThanOrEqual(3);
      expect(vsSurface, `${id} superficie`).toBeGreaterThanOrEqual(3);
    }
    console.log(lines.join('\n'));
  });

  it('el foco usa --focus (no --accent) y la fila elegida de Canales usa el activo con su contraste', () => {
    expect(/button:focus-visible[^}]*outline:\s*3px solid var\(--focus\)/s.test(themeCss)).toBe(true);
    expect(/\.row\.selected\s*\{[^}]*background:\s*var\(--accent\)[^}]*color:\s*var\(--on-accent\)/s.test(channelsScreen)).toBe(true);
    // la insignia de Solo se invierte dentro de la fila elegida y un canal inactivo elegido no se atenúa
    expect(/\.row\.selected \.flag\.solo\s*\{[^}]*background:\s*var\(--on-accent\)/s.test(channelsScreen)).toBe(true);
    expect(channelsScreen).toContain('.row.inactive:not(.selected)');
  });
});

describe('WS-141 remoto: fila elegida de Canales (CA3)', () => {
  it('texto sobre el relleno de activo >= 4,5:1 en los cinco temas (nombre, subtítulo e insignia de Solo)', () => {
    const lines: string[] = [];
    for (const id of THEME_IDS) {
      const { accent, onAccent } = THEMES[id].tokens;
      const ratio = contrastRatio(onAccent, accent);
      lines.push(`[06] remoto fila elegida ${id.padEnd(9)} ${onAccent} sobre ${accent}: ${ratio.toFixed(2)}:1`);
      expect(ratio, id).toBeGreaterThanOrEqual(4.5);
      // la insignia de Solo invertida (accent sobre on-accent) tiene la misma razón
      expect(contrastRatio(accent, onAccent), `${id} solo`).toBeGreaterThanOrEqual(4.5);
    }
    console.log(lines.join('\n'));
  });
});

function connectedStore() {
  const store = new RemoteStore({ url: 'ws://x/ws', clientName: 'Remoto de prueba', createSocket });
  store.connect('tok');
  const socket = FakeSocket.last;
  socket.open();
  socket.receive('welcome', { protocolVersion: '1.0', clientId: 7, product: 'BacklineDSP Free' });
  socket.receive('state.full', { revision: 5, state: sampleDoc() });
  return { store, socket };
}

describe('WS-141 remoto: modo activo sobre el componente', () => {
  it('ModeBar marca exactamente un botón, el del modo de la vista actual, y ninguno de modo en biblioteca o ajustes', () => {
    for (const spec of MODES) {
      const { body } = render(ModeBar, { props: { tab: spec.tab, width: 1280, ontab: () => {} } });
      const pressed = [...body.matchAll(/<button[^>]*aria-pressed="true"[^>]*aria-label="([^"]+)"/g)].map((m) => m[1]);
      expect(pressed, spec.mode).toEqual([spec.label]);
      expect(tabOfMode(spec.mode)).toBe(spec.tab);
    }
    for (const tab of ['library', 'settings'] as const) {
      const { body } = render(ModeBar, { props: { tab, width: 1280, ontab: () => {} } });
      const pressed = [...body.matchAll(/<button[^>]*aria-pressed="true"[^>]*aria-label="([^"]+)"/g)].map((m) => m[1]);
      expect(pressed).toEqual([tab === 'library' ? 'Biblioteca de plugins' : 'Ajustes']);
    }
  });
});

describe('WS-141 remoto: una sola señal de SHOW en el teléfono', () => {
  it('con SHOW activo el botón lleva el rótulo y no hay una insignia aparte; sin SHOW sólo el icono', () => {
    const { store } = connectedStore();
    const base = store.current;
    const withShow = { ...base, rack: { ...base.rack, showLocked: true } };
    const off = { ...base, rack: { ...base.rack, showLocked: false } };
    const bar = (model: typeof base, compact: boolean, width: number) =>
      render(TopBar, { props: { model, store, ontab: () => {}, onexit: () => {}, compact, width } }).body;
    // «SHOW» como texto visible (el aria-label «Modo SHOW activo…» no cuenta)
    const visibleShow = (html: string) => (html.replace(/aria-label="[^"]*"/g, '').match(/>\s*SHOW\s*</g) ?? []).length;
    const phoneOn = bar(withShow, true, 390);
    expect(visibleShow(phoneOn)).toBe(1);
    expect(phoneOn).not.toContain('lock-badge');
    expect(visibleShow(bar(withShow, false, 1280))).toBe(1);
    expect(visibleShow(bar(off, true, 390))).toBe(0);
  });
});
