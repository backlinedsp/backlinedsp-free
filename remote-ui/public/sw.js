// Service worker mínimo del remoto (WS-037 b). Sólo sirve para que la cáscara (index.html, JS, CSS, iconos) arranque sin
// red cuando la tablet ya la visitó; el estado del motor NUNCA se cachea: el WebSocket no pasa por aquí y cualquier
// ruta que no sea de la cáscara (/api/*, /ws, lo desconocido) se deja a la red sin tocarla. Las direcciones con
// `?token=` jamás se guardan: la página se guarda bajo una clave sin consulta. Los navegadores sólo permiten service
// workers en contextos seguros (https o localhost); por HTTP en la LAN la app funciona igual, sin arranque offline.
'use strict';

const CACHE = 'backlinedsp-shell-v1';
const SHELL_FILES = ['manifest.webmanifest', 'icons/icon-192.png', 'icons/icon-512.png', 'icons/apple-touch-icon.png'];

const scopeUrl = () => new URL(self.registration.scope);
const indexKey = () => new URL('./', self.registration.scope).href;

/** 'page' (la raíz o index.html), 'asset' (/assets/* con hash), 'shell' (manifiesto e iconos) o null (no es nuestro). */
function classify(request) {
  if (request.method !== 'GET') return null;
  const url = new URL(request.url);
  const scope = scopeUrl();
  if (url.origin !== scope.origin || !url.pathname.startsWith(scope.pathname)) return null;
  const path = url.pathname.slice(scope.pathname.length);
  if (path === '' || path === 'index.html') return 'page';
  if (/^assets\/[A-Za-z0-9._-]+$/.test(path)) return 'asset';
  if (path === 'manifest.webmanifest' || /^icons\/[A-Za-z0-9._-]+\.png$/.test(path)) return 'shell';
  return null;
}

self.addEventListener('install', (event) => {
  event.waitUntil(
    (async () => {
      const cache = await caches.open(CACHE);
      const index = await fetch(indexKey(), { cache: 'reload' });
      if (!index.ok) throw new Error('index.html no disponible');
      const html = await index.clone().text();
      await cache.put(indexKey(), index);
      // Los bundles llevan hash en el nombre: se leen de la propia página.
      const assets = [...html.matchAll(/(?:src|href)="\.?\/?(assets\/[A-Za-z0-9._-]+)"/g)].map((m) => m[1]);
      await cache.addAll([...SHELL_FILES, ...assets].map((file) => new URL(file, self.registration.scope).href));
      await self.skipWaiting();
    })()
  );
});

self.addEventListener('activate', (event) => {
  event.waitUntil(
    (async () => {
      for (const key of await caches.keys()) if (key !== CACHE) await caches.delete(key);
      await self.clients.claim();
    })()
  );
});

self.addEventListener('fetch', (event) => {
  const kind = classify(event.request);
  if (kind === null) return; // la red, sin intermediarios
  event.respondWith(
    (async () => {
      const cache = await caches.open(CACHE);
      if (kind === 'page') {
        // Red primero (así llegan las versiones nuevas) y, si no hay red, la copia. Clave sin `?token=`.
        try {
          const fresh = await fetch(event.request);
          if (fresh.ok) await cache.put(indexKey(), fresh.clone());
          return fresh;
        } catch (error) {
          const cached = await cache.match(indexKey());
          if (cached) return cached;
          throw error;
        }
      }
      const cached = await cache.match(event.request);
      if (cached) return cached;
      const fresh = await fetch(event.request);
      if (fresh.ok) await cache.put(event.request, fresh.clone());
      return fresh;
    })()
  );
});
