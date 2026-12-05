// Dónde está el motor y cuál es el token. La página la sirve el propio motor, así que el WebSocket va a su mismo
// host:puerto. En desarrollo (Vite en otro puerto) se indica con `?engine=192.168.1.20:9470`. El token llega en
// `?token=...` (el QR de la entrega (b) lo llevará), se guarda en el almacenamiento de la sesión del navegador y se
// quita de la URL para que no se quede en el historial ni en capturas.

import { APPEARANCE_KEY } from './appearance';

export interface LocationLike {
  protocol: string;
  host: string;
  pathname: string;
  search: string;
  hash: string;
}

export interface StorageLike {
  getItem(key: string): string | null;
  setItem(key: string, value: string): void;
  removeItem(key: string): void;
}

export const TOKEN_STORAGE_KEY = 'backlinedsp.remote.token';
export const NAME_STORAGE_KEY = 'backlinedsp.remote.name';

/** WS-230 (d): claves de antes del cambio de nombre (Workstage). Sólo se LEEN, una vez, para pasarlas a las nuevas. */
export const LEGACY_STORAGE_KEYS: ReadonlyArray<readonly [legacy: string, current: string]> = [
  ['workstage.remote.token', TOKEN_STORAGE_KEY],
  ['workstage.remote.name', NAME_STORAGE_KEY],
  ['workstage.remote.appearance', APPEARANCE_KEY]
];

/**
 * Pasa a las claves `backlinedsp.remote.*` lo que la tablet guardó con las `workstage.remote.*` y borra las antiguas:
 * así el token y la apariencia sobreviven al cambio de nombre y la lectura antigua ocurre una sola vez. Si la clave
 * nueva ya existe, manda y la antigua se limpia igualmente. Devuelve cuántas claves pasaron. Nunca lanza.
 */
export function migrateLegacyStorage(storage: StorageLike | null): number {
  if (!storage) return 0;
  let moved = 0;
  for (const [legacy, current] of LEGACY_STORAGE_KEYS) {
    try {
      const old = storage.getItem(legacy);
      if (old === null) continue;
      if (storage.getItem(current) === null) {
        storage.setItem(current, old);
        moved += 1;
      }
      storage.removeItem(legacy);
    } catch {
      /* almacenamiento bloqueado: se vuelve a intentar en la próxima visita */
    }
  }
  return moved;
}

/** URL WebSocket del motor. */
export function engineUrl(location: LocationLike): string {
  const params = new URLSearchParams(location.search);
  const override = params.get('engine');
  const secure = location.protocol === 'https:';
  if (override && /^[A-Za-z0-9.\-[\]:]+$/.test(override)) return `${secure ? 'wss' : 'ws'}://${override}/ws`;
  return `${secure ? 'wss' : 'ws'}://${location.host}/ws`;
}

export interface TokenResult {
  token: string | null;
  /** URL sin `token` si había uno en la dirección (para `history.replaceState`); null si no hay nada que limpiar. */
  cleanedUrl: string | null;
}

/** Token de la URL (que pasa al almacenamiento) o el que ya estaba guardado. */
export function resolveToken(location: LocationLike, storage: StorageLike | null): TokenResult {
  const params = new URLSearchParams(location.search);
  const fromUrl = params.get('token');
  if (fromUrl) {
    const token = fromUrl.trim();
    try {
      storage?.setItem(TOKEN_STORAGE_KEY, token);
    } catch {
      /* almacenamiento bloqueado (modo privado): el token vive sólo en memoria */
    }
    params.delete('token');
    const rest = params.toString();
    return { token, cleanedUrl: `${location.pathname}${rest ? `?${rest}` : ''}${location.hash}` };
  }
  let stored: string | null = null;
  try {
    stored = storage?.getItem(TOKEN_STORAGE_KEY) ?? null;
  } catch {
    stored = null;
  }
  return { token: stored && stored.length > 0 ? stored : null, cleanedUrl: null };
}

export function forgetToken(storage: StorageLike | null): void {
  try {
    storage?.removeItem(TOKEN_STORAGE_KEY);
  } catch {
    /* nada que olvidar */
  }
}

/** Nombre con el que se anuncia esta tablet en `hello.clientName`. */
export function clientName(userAgent: string): string {
  if (/iPad|Tablet|Android(?!.*Mobile)/i.test(userAgent)) return 'Remoto web (tablet)';
  if (/iPhone|Android.*Mobile/i.test(userAgent)) return 'Remoto web (móvil)';
  return 'Remoto web';
}

export type ViewTab = 'rack' | 'chain' | 'library' | 'snapshots' | 'settings' | 'live' | 'channels' | 'mapping' | 'more';

export interface ViewState {
  tab: ViewTab;
  /** Plugin abierto en la pantalla genérica (sólo con la pestaña Rack), o null. */
  plugin: string | null;
  /** Canal de la vista Cadena, o el canal al que se añade un plugin desde la biblioteca; null = el primero / ninguno. */
  channel: string | null;
}

const CHANNEL_ID = /^ch[0-9]+$/;

/**
 * Vista pedida en la dirección: `#snapshots`, `#settings`, `#rack`, `#plugin/pl2`, `#chain`, `#chain/ch2`, `#library` o
 * `#library/ch2` (biblioteca eligiendo plugin para ese canal). Cualquier otra cosa es el Rack.
 */
export function parseView(hash: string): ViewState {
  const text = hash.replace(/^#/, '');
  if (text === 'snapshots') return { tab: 'snapshots', plugin: null, channel: null };
  if (text === 'settings') return { tab: 'settings', plugin: null, channel: null };
  if (text === 'live' || text === 'channels' || text === 'mapping' || text === 'more') return { tab: text, plugin: null, channel: null };
  const plugin = /^plugin\/(pl[0-9]+)$/.exec(text);
  if (plugin) return { tab: 'rack', plugin: plugin[1], channel: null };
  const section = /^(chain|library)(?:\/(ch[0-9]+))?$/.exec(text);
  if (section) return { tab: section[1] as ViewTab, plugin: null, channel: section[2] ?? null };
  return { tab: 'rack', plugin: null, channel: null };
}

/** Inverso de parseView, para que recargar la página (o abrir el enlace en otra tablet) vuelva a la misma vista. */
export function viewHash(view: ViewState): string {
  switch (view.tab) {
    case 'snapshots':
      return '#snapshots';
    case 'settings':
      return '#settings';
    case 'live':
    case 'channels':
    case 'mapping':
    case 'more':
      return `#${view.tab}`;
    case 'chain':
    case 'library':
      return view.channel && CHANNEL_ID.test(view.channel) ? `#${view.tab}/${view.channel}` : `#${view.tab}`;
    default:
      return view.plugin ? `#plugin/${view.plugin}` : '';
  }
}
