// WS-179 (a): PÁNICO funciona siempre en el remoto. F1: ninguna capa cubre los controles de directo (con la hoja de cortes
// abierta, en teléfono y tablet). F7: un solo estado de armado del pánico. Sin conexión: el botón lo dice y el toque avisa.
// No hay pruebas de DOM en el proyecto: lo decidible va en `lib/liveControls.ts` y `lib/panic.ts`, y una prueba estructural
// lee los .svelte para que falle si alguien vuelve a poner una capa fija sobre los controles.

import { readdirSync, readFileSync } from 'node:fs';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import {
  COMPACT_BAR_WIDTH,
  contentInert,
  coveredRegions,
  cutsSheetAllowed,
  hasLiveControlsInContent,
  isCompactBar,
  placements,
  reachable,
  toastDurationMs,
  toastReserved,
  sheetVisible,
  type LiveControl,
  type ViewTab
} from '../src/lib/liveControls';
import { PANIC_OFFLINE_TEXT, PanicTapGate, panicButtonStatus, panicLiveLabel, panicStatusText } from '../src/lib/panic';
import { RemoteStore } from '../src/lib/store';
import {
  CHARS_PER_LINE,
  FLOAT_TOTAL_LINES,
  MAX_LIVE_TOASTS,
  TRUNCATED_MARK,
  displayToastText,
  pushToast,
  toastMaxLines,
  visibleToasts,
  type ToastItem
} from '../src/lib/toasts';
import { FakeSocket, createSocket, sampleDoc } from './helpers';

const read = (file: string) => readFileSync(new URL(`../src/components/${file}`, import.meta.url), 'utf8');
const TABS: ViewTab[] = ['rack', 'chain', 'library', 'snapshots', 'settings', 'live', 'channels', 'mapping', 'more'];
// Teléfono vertical, teléfono horizontal, tablet vertical, tablet horizontal / escritorio.
const WIDTHS = [360, 412, 599, 600, 800, 1024, 1280];

beforeEach(() => {
  vi.useFakeTimers();
  FakeSocket.reset();
});

afterEach(() => {
  vi.useRealTimers();
});

describe('F1: con la hoja abierta ningún control de directo queda bajo una capa', () => {
  it('PÁNICO y SHOW se pueden tocar en toda vista y ancho, con la hoja abierta o cerrada', () => {
    for (const tab of TABS) {
      for (const width of WIDTHS) {
        for (const sheet of [false, true]) {
          for (const control of ['panic', 'show'] as LiveControl[]) {
            expect(reachable(control, tab, width, sheet), `${control} ${tab} ${width} hoja=${sheet}`).toBe(true);
          }
        }
      }
    }
  });

  it('en Directo el disparo, «‹ ›» y el PÁNICO propio responden al primer toque aunque se pida la hoja (también en teléfono)', () => {
    for (const width of WIDTHS) {
      for (const control of ['panic', 'cue-prev', 'cue-next', 'fire'] as LiveControl[]) {
        expect(reachable(control, 'live', width, true), `${control} ${width}`).toBe(true);
      }
    }
    // El fallo F1: en teléfono la barra no tiene «‹ ›»; sólo valen los de Directo, así que la hoja no puede estar encima.
    expect(reachable('cue-prev', 'live', COMPACT_BAR_WIDTH - 1, true)).toBe(true);
    expect(sheetVisible('live', true)).toBe(false);
    expect(coveredRegions('live', true)).toEqual([]);
  });

  it('la hoja no existe en las vistas con controles de directo en el contenido (Directo y Cues) y sólo tapa el contenido', () => {
    const withLive = TABS.filter((t) => hasLiveControlsInContent(t));
    expect(withLive).toEqual(['snapshots', 'live']);
    for (const tab of TABS) {
      const allowed = !withLive.includes(tab);
      expect(cutsSheetAllowed(tab), tab).toBe(allowed);
      expect(sheetVisible(tab, true), tab).toBe(allowed);
      expect(coveredRegions(tab, true), tab).toEqual(allowed ? ['content'] : []);
      expect(coveredRegions(tab, false)).toEqual([]);
    }
    // Con la hoja pedida, en Cues y Directo los cues quedan al alcance (también en teléfono, sin «‹ ›» en la barra).
    for (const tab of ['snapshots', 'live'] as ViewTab[]) {
      expect(reachable('cue-prev', tab, COMPACT_BAR_WIDTH - 1, true), tab).toBe(true);
      expect(reachable('cue-next', tab, COMPACT_BAR_WIDTH - 1, true), tab).toBe(true);
    }
  });

  it('el disparo sólo existe en Directo; «‹ ›» de la barra no existe en el teléfono', () => {
    expect(reachable('fire', 'rack', 1280, false)).toBe(false);
    expect(reachable('cue-prev', 'rack', 360, false)).toBe(false);
    expect(reachable('cue-prev', 'rack', 600, true)).toBe(true); // en la barra, libre bajo la hoja
  });

  it('sin enlace el contenido se desactiva salvo en Directo (allí cada toque debe avisar)', () => {
    expect(contentInert('connected', 'rack')).toBe(false);
    expect(contentInert('reconnecting', 'rack')).toBe(true);
    expect(contentInert('reconnecting', 'live')).toBe(false);
    expect(contentInert('connected', 'live')).toBe(false);
  });
});

describe('estructura: ninguna capa fija sobre los controles de directo', () => {
  const dir = new URL('../src/components/', import.meta.url);
  const files = readdirSync(dir).filter((f) => f.endsWith('.svelte'));
  const read = (file: string) => readFileSync(new URL(file, dir), 'utf8');

  it('sólo Toasts usa `position: fixed` y no recibe toques; nadie usa <dialog> ni inset sobre la ventana', () => {
    const fixed = files.filter((f) => /position:\s*fixed/.test(read(f)));
    expect(fixed).toEqual(['Toasts.svelte']);
    const toasts = read('Toasts.svelte');
    expect(toasts).toMatch(/pointer-events:\s*none/);
    expect(toasts).not.toContain('<button');
    expect(toasts).not.toContain('onclick');
    for (const f of files) expect(read(f), f).not.toContain('<dialog');
  });

  it('`z-index` sólo en Toasts (sin toques) y en la hoja (dentro de `.stage`)', () => {
    const withZ = files.filter((f) => /z-index/.test(read(f))).sort();
    expect(withZ).toEqual(['CortesSheet.svelte', 'Toasts.svelte']);
  });

  it('la hoja se pinta dentro de `.stage`, que es sólo el hueco entre las barras, y no en TopBar', () => {
    const app = readFileSync(new URL('../src/App.svelte', import.meta.url), 'utf8');
    expect(app.indexOf('<TopBar')).toBeGreaterThan(-1);
    // `.stage` empieza después de la barra y se cierra justo antes de las pestañas inferiores; la hoja y los avisos van dentro.
    const stage = app.match(/<div class="stage">([\s\S]*)<\/div>\s*\{#if layout === 'phone'\}/);
    expect(stage).not.toBeNull();
    expect(stage![1]).toContain('<CortesSheet');
    expect(stage![1]).toContain('<Toasts');
    expect(app.slice(0, app.indexOf('<div class="stage">'))).not.toContain('<CortesSheet');
    expect(app).toMatch(/\.stage\s*\{[^}]*position:\s*relative/);
    expect(read('TopBar.svelte')).not.toContain('CortesSheet');
  });

  it('los componentes deciden con las funciones de liveControls.ts, no por su cuenta', () => {
    const app = readFileSync(new URL('../src/App.svelte', import.meta.url), 'utf8');
    const bar = read('TopBar.svelte');
    // App: hoja visible, `inert` y barra compacta salen de las funciones probadas.
    expect(app).toContain('sheetVisible(tab, cutsRequested)');
    expect(app).toContain('inert={contentInert($store.status, tab)}');
    expect(app).toContain('compact={isCompactBar(width)}');
    expect(app).toContain('{#if cutsOpen}');
    expect(app).toContain('reserve={toastReserved(tab)} float={!toastReserved(tab)}');
    // TopBar: el contador es pulsable según `cutsSheetAllowed(tab)`; no compara la vista ni el ancho por su cuenta.
    expect(bar).toContain('cutsSheetAllowed(tab)');
    expect(bar).not.toMatch(/tab\s*[!=]==\s*'live'/);
    expect(bar).not.toMatch(/width\s*<\s*600/);
    expect(app).not.toMatch(/width\s*<\s*600/);
    expect(app).not.toMatch(/cutsRequested\s*&&/);
    // La hoja no decide dónde ni cuándo se muestra.
    expect(read('CortesSheet.svelte')).not.toMatch(/'live'|tab\b/);
    // Directo contiene los controles que `placements` da por presentes en el contenido.
    const live = read('LiveScreen.svelte');
    for (const label of ["aria-label={t('remote.cue.prev')}", "aria-label={t('remote.cue.next')}", 'class="fire primary"', 'store.panicTap()']) {
      expect(live).toContain(label);
    }
    expect(isCompactBar(599)).toBe(true);
    expect(isCompactBar(600)).toBe(false);
  });

  it('la hoja se cierra al cambiar de vista o de plugin y con «atrás» (popstate)', () => {
    const app = readFileSync(new URL('../src/App.svelte', import.meta.url), 'utf8');
    const popstate = app.match(/function popstate\(\) \{([\s\S]*?)\n  \}/);
    expect(popstate).not.toBeNull();
    expect(popstate![1]).toContain('cutsRequested = false');
    const navigate = app.match(/function navigate\(next: Tab\) \{([\s\S]*?)\n  \}/);
    expect(navigate![1]).toContain('cutsRequested = false');
    // Un efecto que sólo mira `tab` y `pluginId` cubre además abrir plugin, cadena o biblioteca.
    expect(app).toMatch(/\$effect\(\(\) => \{\s*void tab;\s*void pluginId;\s*cutsRequested = false;\s*\}\);/);
  });

  it('los avisos no son botones, no reciben toques y fuera de la conexión no flotan sobre la pantalla', () => {
    const app = readFileSync(new URL('../src/App.svelte', import.meta.url), 'utf8');
    const toasts = read('Toasts.svelte');
    expect(toasts).toMatch(/\.lane\s*\{[^}]*pointer-events:\s*none/);
    // El único `fixed` es la variante `.overlay` (pantalla de conexión).
    expect(toasts).toMatch(/\.lane\.overlay\s*\{[^}]*position:\s*fixed/);
    expect(toasts.match(/position:\s*fixed/g)).toHaveLength(1);
    const inApp = [...app.matchAll(/<Toasts[^>]*>/g)].map((m) => m[0]);
    expect(inApp).toHaveLength(2);
    expect(inApp.filter((t) => t.includes('overlay'))).toHaveLength(1);
    // La instancia de la aplicación es la que lleva `reserve` y la otra va antes del ConnectScreen.
    expect(app.indexOf('overlay />')).toBeLessThan(app.indexOf('<ConnectScreen'));
  });

  it('duración del aviso proporcional a la longitud, entre 5 y 15 s', () => {
    expect(toastDurationMs('corto')).toBe(5000);
    expect(toastDurationMs('x'.repeat(100))).toBe(7000);
    expect(toastDurationMs('x'.repeat(1000))).toBe(15_000);
    expect(toastDurationMs(PANIC_OFFLINE_TEXT)).toBeGreaterThanOrEqual(5000);
  });

  it('los dos botones de PÁNICO llaman a store.panicTap y ninguno crea su propia puerta', () => {
    for (const f of ['TopBar.svelte', 'LiveScreen.svelte']) {
      expect(read(f), f).toContain('store.panicTap()');
      expect(read(f), f).not.toContain('PanicTapGate');
    }
    const lib = new URL('../src/lib/', import.meta.url);
    const users = readdirSync(lib).filter((f) => /new PanicTapGate/.test(readFileSync(new URL(f, lib), 'utf8')));
    expect(users).toEqual(['store.ts']);
  });
});

function connectedStore(): { store: RemoteStore; socket: FakeSocket } {
  const store = new RemoteStore({ url: 'ws://x/ws', clientName: 'Remoto de prueba', createSocket });
  store.connect('tok');
  const socket = FakeSocket.last;
  socket.open();
  socket.receive('welcome', { protocolVersion: '1.0', clientId: 7, product: 'BacklineDSP Free' });
  const doc = sampleDoc();
  doc.engine = { ...doc.engine, panic: { on: false, since: null } };
  socket.receive('state.full', { revision: 5, state: doc });
  return { store, socket };
}

function setPanic(socket: FakeSocket, revision: number, on: boolean): void {
  socket.receive('delta', { revision, ops: [{ op: 'replace', path: '/engine/panic', value: { on, since: on ? 1500 : null } }] });
}

describe('F7: un solo estado de armado compartido por la barra y Directo', () => {
  it('encender es un toque; armar con un botón y confirmar con el otro (mismo método) apaga', () => {
    const { store, socket } = connectedStore();
    store.panicTap(); // botón de la barra
    expect(socket.sentOfType('panic.set').map((m) => m.data)).toEqual([{ on: true }]);
    setPanic(socket, 6, true);
    store.panicTap(); // primer toque en la barra: arma
    expect(socket.sentOfType('panic.set')).toHaveLength(1);
    expect(store.current.toasts.at(-1)?.text).toContain('Toca PÁNICO otra vez');
    vi.advanceTimersByTime(500);
    store.panicTap(); // segundo toque en el botón de Directo: apaga
    expect(socket.sentOfType('panic.set').map((m) => m.data)).toEqual([{ on: true }, { on: false }]);
  });

  it('el segundo toque tarde vuelve a armar; el armado se olvida al desconectar', () => {
    const { store, socket } = connectedStore();
    setPanic(socket, 6, true);
    store.panicTap();
    vi.advanceTimersByTime(PanicTapGate.WINDOW_MS + 1);
    store.panicTap(); // tarde: arma otra vez, no apaga
    expect(socket.sentOfType('panic.set')).toHaveLength(0);
    store.disconnect();
    expect(store.current.status).toBe('idle');
  });
});

describe('sin conexión: el botón lo marca y el toque avisa sin enviar', () => {
  it('textos del botón con y sin enlace', () => {
    expect(panicButtonStatus(false, null, true)).toBe('');
    expect(panicButtonStatus(true, 12_000, true)).toBe(panicStatusText(true, 12_000));
    expect(panicButtonStatus(false, null, false)).toBe('SIN CONEXIÓN');
    expect(panicButtonStatus(true, 12_000, false)).toContain('último estado');
    expect(panicButtonStatus(true, 12_000, false)).toContain('SIN CONEXIÓN');
    expect(panicLiveLabel(false, true)).toBe('PÁNICO');
    expect(panicLiveLabel(true, true)).toContain('tocar dos veces');
    expect(panicLiveLabel(true, false)).toContain('SIN CONEXIÓN');
    expect(panicLiveLabel(false, false)).toContain('SIN CONEXIÓN');
  });

  it('con el enlace caído panicTap avisa, no envía y no deja el botón armado', () => {
    const { store, socket } = connectedStore();
    setPanic(socket, 6, true);
    store.panicTap(); // arma estando conectado
    socket.drop();
    expect(store.current.status).toBe('reconnecting');
    store.panicTap();
    expect(socket.sentOfType('panic.set')).toHaveLength(0);
    expect(store.current.toasts.at(-1)).toMatchObject({ level: 'error', text: PANIC_OFFLINE_TEXT });
    // El estado mostrado sigue siendo el último conocido (activo): por eso el botón añade «SIN CONEXIÓN».
    expect(store.current.rack.panic.on).toBe(true);
  });
});

describe('H4: el armado del pánico se olvida al caer el enlace', () => {
  it('armar, perder el enlace, reconectar y tocar a tiempo no apaga: vuelve a armar', () => {
    const { store, socket } = connectedStore();
    setPanic(socket, 6, true);
    store.panicTap(); // arma
    expect(socket.sentOfType('panic.set')).toHaveLength(0);
    socket.drop();
    expect(store.current.status).toBe('reconnecting');
    vi.advanceTimersByTime(300); // el backoff abre un socket nuevo
    const again = FakeSocket.last;
    expect(again).not.toBe(socket);
    again.open();
    again.receive('welcome', { protocolVersion: '1.0', clientId: 7, product: 'BacklineDSP Free' });
    const doc = sampleDoc();
    doc.engine = { ...doc.engine, panic: { on: true, since: 1500 } };
    again.receive('state.full', { revision: 9, state: doc });
    expect(store.current.status).toBe('connected');
    expect(store.current.rack.panic.on).toBe(true);
    store.panicTap(); // dentro de la ventana de 1,5 s del armado anterior
    expect(again.sentOfType('panic.set')).toHaveLength(0);
    expect(socket.sentOfType('panic.set')).toHaveLength(0);
    store.panicTap(); // el segundo toque sí confirma
    expect(again.sentOfType('panic.set').map((m) => m.data)).toEqual([{ on: false }]);
  });
});

describe('H9: el aviso nunca cambia el tamaño ni la posición del contenido, ni tapa un control de directo', () => {
  const live = ['panic', 'show', 'cue-prev', 'cue-next', 'fire'] as LiveControl[];

  it('vista por vista: reserva fija sólo donde el contenido tiene controles de directo; donde se superpone no hay ninguno', () => {
    for (const tab of TABS) {
      const hasLiveInContent = live.some((c) => placements(c, tab, 1280).some((p) => p.present && p.region === 'content'));
      expect(toastReserved(tab), tab).toBe(hasLiveInContent);
      for (const width of WIDTHS) {
        const inContent = live.some((c) => placements(c, tab, width).some((p) => p.present && p.region === 'content'));
        // Si el carril flota sobre el contenido, no hay nada de directo debajo.
        if (!toastReserved(tab)) expect(inContent, `${tab} ${width}`).toBe(false);
      }
    }
    expect(toastReserved('live')).toBe(true);
    // H13: Cues lleva «anterior/siguiente» arriba: reserva fija, no superposición.
    expect(toastReserved('snapshots')).toBe(true);
    expect(read('SnapshotsView.svelte')).toContain('store.stepSnapshot(-1)');
    expect(cutsSheetAllowed('snapshots')).toBe(false); // y la hoja tampoco se abre en Cues
    // Ninguna otra vista llama a los controles de cue/pánico/SHOW: si alguien los añade, hay que decidir su reserva aquí.
    const callers = readdirSync(new URL('../src/components/', import.meta.url))
      .filter((f) => f.endsWith('.svelte') && /stepSnapshot|recallSnapshot|panicTap|setShowMode/.test(read(f)))
      .sort();
    expect(callers).toEqual(['LiveScreen.svelte', 'SnapshotsView.svelte', 'TopBar.svelte']);
    expect(toastReserved('rack')).toBe(false);
  });

  it('estructura: en la app el carril es reserva (en flujo, alto fijo) o flotante (absoluto), nunca un hueco variable', () => {
    const toasts = read('Toasts.svelte');
    expect(toasts).toMatch(/\.lane\.reserve\s*\{[^}]*min-height/);
    expect(toasts).toMatch(/\.lane\.float\s*\{[^}]*position:\s*absolute/);
    // La variante flotante va sobre el contenido pero por debajo de nada que consuma toques: sin toques propios.
    expect(toasts).toMatch(/\.lane\s*\{[^}]*pointer-events:\s*none/);
  });
});

describe('H10: un aviso largo se lee entero en algún sitio que no tapa controles', () => {
  it('el recorte depende de las líneas disponibles y lleva a Ajustes; lo corto no se toca', () => {
    expect(toastMaxLines(true)).toBe(2);
    expect(toastMaxLines(true, 2)).toBe(2);
    expect(toastMaxLines(false)).toBe(6);
    // H14: con dos avisos el total del carril flotante sigue en 6 líneas.
    expect(toastMaxLines(false, 2) * 2).toBeLessThanOrEqual(FLOAT_TOTAL_LINES);
    expect(read('Toasts.svelte')).toMatch(/\.lane\.float\s*\{[^}]*max-height/);
    expect(displayToastText('corto', 2)).toBe('corto');
    expect(displayToastText(PANIC_OFFLINE_TEXT, toastMaxLines(true))).toBe(PANIC_OFFLINE_TEXT); // los de pánico caben en Directo
    const long = 'x'.repeat(500);
    const shown = displayToastText(long, 6);
    expect(shown.length).toBeLessThanOrEqual(6 * CHARS_PER_LINE);
    expect(shown.endsWith(TRUNCATED_MARK)).toBe(true);
    expect(displayToastText('y'.repeat(6 * CHARS_PER_LINE), 6)).toBe('y'.repeat(6 * CHARS_PER_LINE));
  });

  it('el texto completo queda en el registro del store y Ajustes lo enseña', () => {
    const { store } = connectedStore();
    const long = 'Error largo '.repeat(40);
    store.toast('error', long);
    expect(store.current.toastLog[0].text).toBe(long);
    const settings = read('SettingsScreen.svelte');
    expect(settings).toContain('Últimos avisos');
    expect(settings).toContain('model.toastLog');
    expect(read('Toasts.svelte')).not.toMatch(/line-clamp:\s*3/);
  });
});

describe('H11: los avisos de seguridad no los desplaza uno informativo', () => {
  const mk = (id: number, safety = false): ToastItem => ({ id, level: 'info', text: `a${id}`, ...(safety ? { safety: true } : {}) });

  it('visibleToasts: seguridad arriba, hasta dos, el informativo nuevo no la oculta', () => {
    expect(visibleToasts([]).map((t) => t.id)).toEqual([]);
    expect(visibleToasts([mk(1, true), mk(2)]).map((t) => t.id)).toEqual([1, 2]);
    expect(visibleToasts([mk(1, true), mk(2), mk(3)]).map((t) => t.id)).toEqual([1, 3]);
    expect(visibleToasts([mk(1), mk(2)]).map((t) => t.id)).toEqual([2, 1]);
    expect(visibleToasts([mk(1, true), mk(2, true)]).map((t) => t.id)).toEqual([2, 1]);
    expect(visibleToasts([mk(1, true), mk(2, true), mk(3, true)]).map((t) => t.id)).toEqual([3, 2]);
    // Un fallo de seguridad (error) no lo expulsa un «Toca PÁNICO otra vez» posterior ni uno informativo.
    const fail: ToastItem = { id: 1, level: 'error', text: 'no enviado', safety: true };
    expect(visibleToasts([fail, mk(2, true), mk(3, true), mk(4)]).map((t) => t.id)).toEqual([1, 3]);
    expect(visibleToasts([fail, mk(2)]).map((t) => t.id)).toEqual([1, 2]);
  });

  it('pushToast: al exceder el tope sale el informativo más antiguo, no el de seguridad', () => {
    let list: ToastItem[] = [mk(1, true)];
    for (let i = 2; i <= MAX_LIVE_TOASTS + 3; i++) list = pushToast(list, mk(i));
    expect(list).toHaveLength(MAX_LIVE_TOASTS);
    expect(list.some((t) => t.id === 1 && t.safety)).toBe(true);
    // Entre avisos de seguridad sale antes el que no es un fallo.
    const fail: ToastItem = { id: 100, level: 'error', text: 'f', safety: true };
    let safe: ToastItem[] = [fail];
    for (let i = 1; i <= MAX_LIVE_TOASTS + 2; i++) safe = pushToast(safe, mk(i, true));
    expect(safe).toHaveLength(MAX_LIVE_TOASTS);
    expect(safe.some((t) => t.id === 100)).toBe(true);
  });

  it('el store marca como seguridad el aviso de pánico sin enlace, el de armar y los fallos de panic.set; los demás no', () => {
    const { store, socket } = connectedStore();
    setPanic(socket, 6, true);
    store.panicTap(); // arma
    expect(store.current.toasts.at(-1)?.safety).toBe(true);
    store.toast('info', 'Informe descargado');
    store.toast('info', 'Otro informe');
    store.toast('info', 'Y otro más');
    store.toast('info', 'Y uno más');
    expect(visibleToasts(store.current.toasts)[0].text).toContain('Toca PÁNICO otra vez');
    socket.drop();
    store.panicTap();
    expect(visibleToasts(store.current.toasts)[0].text).toBe(PANIC_OFFLINE_TEXT);
    expect(store.current.toasts.find((t) => t.text === 'Informe descargado')?.safety).toBeUndefined();
  });
});
