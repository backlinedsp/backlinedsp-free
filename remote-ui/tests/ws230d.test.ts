// WS-230 (d): el remoto con el nombre nuevo. Las claves de almacenamiento pasan de `workstage.remote.*` a
// `backlinedsp.remote.*` leyendo las antiguas UNA vez; la caché del service worker pasa a `backlinedsp-shell-v1` y la
// limpieza de cachés antiguas borra `workstage-shell-v1`; título, manifiesto y marca de dos tonos. Sin red ni navegador.

import { readFileSync } from 'node:fs';
import { join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import vm from 'node:vm';
import { describe, expect, it } from 'vitest';
import { APPEARANCE_KEY, loadAppearance } from '../src/lib/appearance';
import { NAME_STORAGE_KEY, TOKEN_STORAGE_KEY, forgetToken, migrateLegacyStorage, resolveToken, type StorageLike } from '../src/lib/config';

const root = resolve(fileURLToPath(new URL('..', import.meta.url)));
const read = (...parts: string[]) => readFileSync(join(root, ...parts), 'utf8');

function memoryStorage(initial: Record<string, string> = {}): StorageLike & { data: Map<string, string> } {
  const data = new Map(Object.entries(initial));
  return {
    data,
    getItem: (key) => data.get(key) ?? null,
    setItem: (key, value) => void data.set(key, value),
    removeItem: (key) => void data.delete(key)
  };
}

describe('WS-230 d: claves de almacenamiento', () => {
  it('las claves nuevas son backlinedsp.remote.*', () => {
    expect(TOKEN_STORAGE_KEY).toBe('backlinedsp.remote.token');
    expect(NAME_STORAGE_KEY).toBe('backlinedsp.remote.name');
    expect(APPEARANCE_KEY).toBe('backlinedsp.remote.appearance');
  });

  it('pasa token, nombre y apariencia de las claves antiguas a las nuevas y borra las antiguas', () => {
    const storage = memoryStorage({
      'workstage.remote.token': 'tok-123',
      'workstage.remote.name': 'Tablet del FOH',
      'workstage.remote.appearance': JSON.stringify({ theme: 'consola', density: 'touch' })
    });
    expect(migrateLegacyStorage(storage)).toBe(3);
    expect(storage.data.get('backlinedsp.remote.token')).toBe('tok-123');
    expect(storage.data.get('backlinedsp.remote.name')).toBe('Tablet del FOH');
    expect([...storage.data.keys()].some((key) => key.startsWith('workstage.'))).toBe(false);
    // Lo que lee el resto de la aplicación ya ve lo migrado.
    expect(resolveToken({ protocol: 'http:', host: 'x', pathname: '/', search: '', hash: '' }, storage).token).toBe('tok-123');
    expect(loadAppearance(storage)).toEqual({ theme: 'consola', density: 'touch' });
  });

  it('lee las antiguas UNA vez: la segunda llamada no mueve nada ni resucita lo olvidado', () => {
    const storage = memoryStorage({ 'workstage.remote.token': 'tok-123' });
    expect(migrateLegacyStorage(storage)).toBe(1);
    expect(migrateLegacyStorage(storage)).toBe(0);
    forgetToken(storage); // la persona sale: el token no vuelve desde la clave antigua
    expect(migrateLegacyStorage(storage)).toBe(0);
    expect(storage.data.size).toBe(0);
  });

  it('si la clave nueva ya existe manda y la antigua se limpia sin pisarla', () => {
    const storage = memoryStorage({ 'workstage.remote.token': 'viejo', 'backlinedsp.remote.token': 'nuevo' });
    expect(migrateLegacyStorage(storage)).toBe(0);
    expect(storage.data.get('backlinedsp.remote.token')).toBe('nuevo');
    expect(storage.data.has('workstage.remote.token')).toBe(false);
  });

  it('sin almacenamiento o con almacenamiento que falla no lanza', () => {
    expect(migrateLegacyStorage(null)).toBe(0);
    const broken: StorageLike = {
      getItem: () => {
        throw new Error('bloqueado');
      },
      setItem: () => undefined,
      removeItem: () => undefined
    };
    expect(migrateLegacyStorage(broken)).toBe(0);
  });
});

describe('WS-230 d: service worker, título y marca', () => {
  it('la caché se llama backlinedsp-shell-v1 y al activarse borra la antigua workstage-shell-v1', async () => {
    const deleted: string[] = [];
    const listeners: Record<string, (event: { waitUntil: (work: Promise<unknown>) => void }) => void> = {};
    const context = {
      self: {
        registration: { scope: 'http://192.168.1.20:9470/' },
        addEventListener: (type: string, listener: (event: { waitUntil: (work: Promise<unknown>) => void }) => void) => (listeners[type] = listener),
        skipWaiting: async () => undefined,
        clients: { claim: async () => undefined }
      },
      caches: {
        open: async () => ({}),
        keys: async () => ['workstage-shell-v1', 'backlinedsp-shell-v1'],
        delete: async (key: string) => (deleted.push(key), true)
      },
      URL,
      fetch: async () => undefined
    };
    vm.runInNewContext(read('public', 'sw.js'), context);
    let work: Promise<unknown> = Promise.resolve();
    listeners.activate({ waitUntil: (promise) => (work = promise) });
    await work;
    expect(read('public', 'sw.js')).toContain("const CACHE = 'backlinedsp-shell-v1';");
    expect(deleted).toEqual(['workstage-shell-v1']);
  });

  it('el título, el nombre de app web y la descripción dicen BacklineDSP', () => {
    const html = read('index.html');
    expect(html).toContain('<title>BacklineDSP remoto</title>');
    expect(html).toContain('<meta name="apple-mobile-web-app-title" content="BacklineDSP" />');
    expect(html).toContain('Control remoto de BacklineDSP en la red local');
    expect(html.toLowerCase()).not.toContain('workstage');
  });

  it('la pantalla de conexión y la barra enseñan la marca con DSP atenuado y sin espacio', () => {
    expect(read('src', 'components', 'ConnectScreen.svelte')).toContain("<h1>{t('remote.app.title')}</h1>");
    const bar = read('src', 'components', 'TopBar.svelte');
    expect(bar).toContain('BACKLINE<span class="dim" aria-hidden="true">DSP</span>');
    expect(bar).toMatch(/\.brand \.dim\s*\{\s*color: var\(--fg-3\);/);
  });

  it('ninguna cadena visible del remoto nombra a Workstage', () => {
    for (const file of [['src', 'lib', 'cuts.ts'], ['src', 'components', 'ConnectScreen.svelte'], ['src', 'components', 'TopBar.svelte'], ['public', 'manifest.webmanifest']]) {
      const text = read(...file);
      expect(text, file.join('/')).not.toMatch(/Workstage/);
    }
  });
});
