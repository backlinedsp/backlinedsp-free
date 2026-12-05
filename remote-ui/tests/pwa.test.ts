// PWA y pulido táctil (WS-037 b): el manifiesto es válido y apunta a iconos que existen, el service worker sólo toca la
// cáscara (nunca el estado ni las direcciones con token) y los tokens de diseño respetan los objetivos táctiles.

import { existsSync, readFileSync, readdirSync, statSync } from 'node:fs';
import { join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import vm from 'node:vm';
import { describe, expect, it } from 'vitest';
import { registerShell } from '../src/lib/pwa';

const root = resolve(fileURLToPath(new URL('..', import.meta.url)));
const read = (...parts: string[]) => readFileSync(join(root, ...parts), 'utf8');
const manifest = JSON.parse(read('public', 'manifest.webmanifest'));

function pngSize(file: string): { width: number; height: number } {
  const bytes = readFileSync(file);
  expect(bytes.subarray(0, 8).toString('hex')).toBe('89504e470d0a1a0a'); // firma PNG
  return { width: bytes.readUInt32BE(16), height: bytes.readUInt32BE(20) };
}

describe('PWA: manifiesto e iconos', () => {
  it('el manifiesto lo abre como app independiente, en español y con el tema oscuro', () => {
    expect(manifest).toMatchObject({
      name: 'BacklineDSP remoto',
      short_name: 'BacklineDSP',
      lang: 'es',
      display: 'standalone',
      start_url: './',
      scope: './'
    });
    expect(manifest.short_name.length).toBeLessThanOrEqual(12);
    expect(manifest.background_color).toBe(manifest.theme_color);
  });

  it('el color del tema coincide con el fondo de los tokens de diseño y con index.html', () => {
    const css = read('src', 'theme.css');
    const bg = /--bg:\s*(#[0-9a-fA-F]{6})/.exec(css)![1].toLowerCase();
    expect(manifest.theme_color.toLowerCase()).toBe(bg);
    const html = read('index.html');
    expect(html).toContain(`<meta name="theme-color" content="${bg}"`);
  });

  it('cada icono declarado existe y mide lo que dice', () => {
    expect(manifest.icons.length).toBeGreaterThanOrEqual(3);
    for (const icon of manifest.icons) {
      const [w, h] = icon.sizes.split('x').map(Number);
      const file = join(root, 'public', icon.src);
      expect(existsSync(file), icon.src).toBe(true);
      expect(pngSize(file)).toEqual({ width: w, height: h });
      expect(icon.type).toBe('image/png');
    }
    const sizes = manifest.icons.map((i: { sizes: string }) => i.sizes);
    expect(sizes).toContain('192x192');
    expect(sizes).toContain('512x512');
    expect(manifest.icons.some((i: { purpose: string }) => i.purpose === 'maskable')).toBe(true);
    expect(pngSize(join(root, 'public', 'icons', 'apple-touch-icon.png'))).toEqual({ width: 180, height: 180 });
  });

  it('index.html enlaza el manifiesto y el icono de iOS y se declara aplicación web', () => {
    const html = read('index.html');
    expect(html).toContain('rel="manifest" href="/manifest.webmanifest"');
    expect(html).toContain('rel="apple-touch-icon" href="/icons/apple-touch-icon.png"');
    expect(html).toContain('name="apple-mobile-web-app-capable" content="yes"');
    expect(html).toContain('viewport-fit=cover');
  });

  it('registerShell registra sw.js o devuelve false sin romper nada', async () => {
    const calls: unknown[][] = [];
    expect(await registerShell({ serviceWorker: { register: async (...args) => void calls.push(args) } })).toBe(true);
    expect(calls).toEqual([['./sw.js', { scope: './' }]]);
    expect(await registerShell({})).toBe(false); // HTTP en la LAN: el navegador no ofrece service workers
    expect(await registerShell({ serviceWorker: { register: async () => Promise.reject(new Error('no')) } })).toBe(false);
  });
});

// --- service worker, ejecutado en un contexto aislado con un `self`, `caches` y `fetch` de mentira ---------------------

interface Harness {
  fetchEvent(url: string, method?: string): { handled: boolean; response: Promise<Response | undefined> };
  stored: Map<string, string>;
  fetched: string[];
  online: boolean;
}

function loadServiceWorker(): Harness {
  const stored = new Map<string, string>();
  const fetched: string[] = [];
  const listeners: Record<string, (event: any) => void> = {};
  const harness: Harness = { stored, fetched, online: true, fetchEvent: () => ({ handled: false, response: Promise.resolve(undefined) }) };
  const indexHtml =
    '<html><link rel="stylesheet" href="./assets/style-abc.css"><script type="module" src="./assets/index-xyz.js"></script></html>';
  const makeResponse = (body: string) => ({ ok: true, clone: () => makeResponse(body), text: async () => body, body });
  const key = (request: string | { url: string }) => (typeof request === 'string' ? request : request.url);
  const cache = {
    put: async (request: string | { url: string }, response: { body: string }) => void stored.set(key(request), response.body),
    match: async (request: string | { url: string }) => (stored.has(key(request)) ? makeResponse(stored.get(key(request))!) : undefined),
    addAll: async (urls: string[]) => {
      for (const url of urls) stored.set(url, `archivo:${url}`);
    }
  };
  const self = {
    registration: { scope: 'http://192.168.1.20:9470/' },
    addEventListener: (type: string, listener: (event: any) => void) => (listeners[type] = listener),
    skipWaiting: async () => undefined,
    clients: { claim: async () => undefined }
  };
  const context = {
    self,
    caches: { open: async () => cache, keys: async () => [], delete: async () => true },
    URL,
    fetch: async (request: string | { url: string }) => {
      const url = key(request);
      fetched.push(url);
      if (!harness.online) throw new Error('sin red');
      return makeResponse(new URL(url).pathname === '/' ? indexHtml : `red:${url}`);
    }
  };
  vm.runInNewContext(read('public', 'sw.js'), context);
  harness.fetchEvent = (url, method = 'GET') => {
    let response: Promise<Response | undefined> = Promise.resolve(undefined);
    let handled = false;
    listeners.fetch({ request: { url, method }, respondWith: (promise: Promise<Response>) => ((handled = true), (response = promise)) });
    return { handled, response };
  };
  (harness as Harness & { install: () => Promise<void> }).install = async () => {
    let work: Promise<unknown> = Promise.resolve();
    listeners.install({ waitUntil: (promise: Promise<unknown>) => (work = promise) });
    await work;
  };
  return harness;
}

describe('PWA: service worker', () => {
  const origin = 'http://192.168.1.20:9470';

  it('al instalarse guarda la página, el manifiesto, los iconos y los bundles con hash que la página nombra', async () => {
    const sw = loadServiceWorker();
    await (sw as unknown as { install: () => Promise<void> }).install();
    const keys = [...sw.stored.keys()];
    expect(keys).toContain(`${origin}/`);
    expect(keys).toContain(`${origin}/manifest.webmanifest`);
    expect(keys).toContain(`${origin}/icons/icon-192.png`);
    expect(keys).toContain(`${origin}/assets/index-xyz.js`);
    expect(keys).toContain(`${origin}/assets/style-abc.css`);
  });

  it('nunca toca el WebSocket, /api/*, lo desconocido ni otros orígenes ni POST: eso va directo a la red', () => {
    const sw = loadServiceWorker();
    for (const url of [
      `${origin}/ws`,
      `${origin}/api/state`,
      `${origin}/api/health`,
      `${origin}/engine.json`,
      `${origin}/assets/../api/state`,
      `${origin}/assets/sub/dir.js`,
      'http://otro.example/assets/index-xyz.js'
    ]) {
      expect(sw.fetchEvent(url).handled, url).toBe(false);
    }
    expect(sw.fetchEvent(`${origin}/`, 'POST').handled).toBe(false);
    expect(sw.fetched).toEqual([]);
  });

  it('la página con ?token= se guarda sin el token y, sin red, se sirve la copia', async () => {
    const sw = loadServiceWorker();
    const online = sw.fetchEvent(`${origin}/?token=SECRETO123`);
    expect(online.handled).toBe(true);
    await online.response;
    expect([...sw.stored.keys()].some((k) => k.includes('SECRETO123'))).toBe(false);
    expect(sw.stored.has(`${origin}/`)).toBe(true);

    sw.online = false;
    const offline = await sw.fetchEvent(`${origin}/?token=SECRETO123`).response;
    expect((offline as unknown as { body: string }).body).toContain('assets/index-xyz.js');
  });

  it('los bundles salen primero de la caché y los que faltan se piden a la red y se guardan', async () => {
    const sw = loadServiceWorker();
    await (sw as unknown as { install: () => Promise<void> }).install();
    sw.fetched.length = 0;
    await sw.fetchEvent(`${origin}/assets/index-xyz.js`).response;
    expect(sw.fetched).toEqual([]); // ya estaba en la caché
    await sw.fetchEvent(`${origin}/assets/nuevo-123.js`).response;
    expect(sw.fetched).toEqual([`${origin}/assets/nuevo-123.js`]);
    expect(sw.stored.has(`${origin}/assets/nuevo-123.js`)).toBe(true);
  });
});

describe('Pulido táctil', () => {
  it('los tokens fijan objetivos de 56 px (Táctil) con un mínimo de 44 px (Normal)', () => {
    const css = read('src', 'theme.css');
    expect(Number(/--hit:\s*(\d+)px/.exec(css)![1])).toBeGreaterThanOrEqual(56);
    expect(Number(/--hit-min:\s*(\d+)px/.exec(css)![1])).toBeGreaterThanOrEqual(44);
    expect(css).toMatch(/button\s*\{[^}]*min-height:\s*var\(--hit\)/);
    expect(css).toMatch(/input\[type='search'\][^{]*\{[^}]*min-height:\s*var\(--hit\)/);
  });

  it('ningún componente fija una altura de botón por debajo de 44 px ni depende de :hover', () => {
    const dir = join(root, 'src', 'components');
    for (const name of readdirSync(dir).filter((f) => f.endsWith('.svelte'))) {
      const source = readFileSync(join(dir, name), 'utf8');
      expect(source, `${name} usa :hover`).not.toMatch(/:hover/);
      for (const match of source.matchAll(/(?:min-)?height:\s*(\d+)px/g)) {
        const px = Number(match[1]);
        // Alturas pequeñas sólo para adornos (raíles, barras de progreso, líneas) y el pulgar de 40 px del deslizador,
        // que va dentro de una pista tocable de 56 px; nunca para algo tocable por sí mismo. WS-082: la lámpara de
        // clip de 20 px es un adorno (un toque en cualquier punto del medidor la apaga).
        if (px < 44) expect(['40', '20', '12', '10', '6', '5', '4', '3', '2', '0', '1']).toContain(String(px));
      }
    }
  });

  it('el deslizador usa eventos de puntero y bloquea el desplazamiento del dedo mientras se arrastra', () => {
    const source = read('src', 'components', 'Slider.svelte');
    expect(source).toContain('setPointerCapture');
    expect(source).toContain('onpointerdown');
    expect(source).toContain('onpointermove');
    expect(source).toContain('onpointercancel');
    expect(source).toMatch(/touch-action:\s*none/);
    expect(source).not.toContain('type="range"');
  });

  it('el rack se desplaza en horizontal con encaje y la vista Cadena sólo se desplaza (no hay nada que arrastrar)', () => {
    expect(read('src', 'App.svelte')).toMatch(/scroll-snap-type:\s*x proximity/);
    expect(read('src', 'components', 'ChainScreen.svelte')).toMatch(/touch-action:\s*pan-x pan-y/);
  });

  it('el build cabe en el presupuesto (sólo si ya se construyó)', () => {
    const dist = join(root, 'dist', 'assets');
    if (!existsSync(dist)) return;
    const total = readdirSync(dist).reduce((sum, file) => sum + statSync(join(dist, file)).size, 0);
    expect(total).toBeLessThan(900 * 1024); // sin comprimir; el límite de 300 KB gzip lo comprueba report-size.mjs
  });
});
