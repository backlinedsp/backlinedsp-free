import { describe, expect, it } from 'vitest';
import { TOKEN_STORAGE_KEY, clientName, engineUrl, forgetToken, parseView, resolveToken, viewHash, type StorageLike } from '../src/lib/config';

function memoryStorage(initial: Record<string, string> = {}): StorageLike & { data: Record<string, string> } {
  const data = { ...initial };
  return {
    data,
    getItem: (key) => (key in data ? data[key] : null),
    setItem: (key, value) => {
      data[key] = value;
    },
    removeItem: (key) => {
      delete data[key];
    }
  };
}

const location = (search = '', hash = '') => ({ protocol: 'http:', host: '192.168.1.20:9470', pathname: '/', search, hash });

describe('configuración de la página', () => {
  it('el WebSocket va al mismo host y puerto que sirvió la página', () => {
    expect(engineUrl(location())).toBe('ws://192.168.1.20:9470/ws');
    expect(engineUrl({ ...location(), protocol: 'https:' })).toBe('wss://192.168.1.20:9470/ws');
  });

  it('?engine= apunta a otro motor en desarrollo y rechaza valores raros', () => {
    expect(engineUrl(location('?engine=127.0.0.1:9471'))).toBe('ws://127.0.0.1:9471/ws');
    expect(engineUrl(location('?engine=evil.example/x?y'))).toBe('ws://192.168.1.20:9470/ws');
  });

  it('toma el token de la URL, lo guarda y devuelve la URL limpia', () => {
    const storage = memoryStorage();
    const result = resolveToken(location('?token=abc123&engine=10.0.0.2:9470', '#x'), storage);
    expect(result.token).toBe('abc123');
    expect(result.cleanedUrl).toBe('/?engine=10.0.0.2%3A9470#x');
    expect(storage.data[TOKEN_STORAGE_KEY]).toBe('abc123');
  });

  it('sin token en la URL usa el guardado, y sin ninguno devuelve null', () => {
    expect(resolveToken(location(), memoryStorage({ [TOKEN_STORAGE_KEY]: 'guardado' }))).toEqual({ token: 'guardado', cleanedUrl: null });
    expect(resolveToken(location(), memoryStorage()).token).toBeNull();
    expect(resolveToken(location(), null).token).toBeNull();
  });

  it('olvidar el token lo borra del almacenamiento', () => {
    const storage = memoryStorage({ [TOKEN_STORAGE_KEY]: 'x' });
    forgetToken(storage);
    expect(storage.getItem(TOKEN_STORAGE_KEY)).toBeNull();
  });

  it('aguanta un almacenamiento que lanza (modo privado)', () => {
    const broken: StorageLike = {
      getItem: () => {
        throw new Error('bloqueado');
      },
      setItem: () => {
        throw new Error('bloqueado');
      },
      removeItem: () => {
        throw new Error('bloqueado');
      }
    };
    expect(resolveToken(location('?token=t'), broken).token).toBe('t');
    expect(resolveToken(location(), broken).token).toBeNull();
    expect(() => forgetToken(broken)).not.toThrow();
  });

  it('nombra al cliente según el dispositivo', () => {
    expect(clientName('Mozilla/5.0 (iPad; CPU OS 17_0 like Mac OS X)')).toBe('Remoto web (tablet)');
    expect(clientName('Mozilla/5.0 (Linux; Android 14; SM-X700)')).toBe('Remoto web (tablet)');
    expect(clientName('Mozilla/5.0 (Linux; Android 14; Pixel 8) Mobile')).toBe('Remoto web (móvil)');
    expect(clientName('Mozilla/5.0 (Windows NT 10.0)')).toBe('Remoto web');
  });

  it('la vista pedida en la dirección se lee y se vuelve a escribir igual', () => {
    expect(parseView('')).toEqual({ tab: 'rack', plugin: null, channel: null });
    expect(parseView('#snapshots')).toEqual({ tab: 'snapshots', plugin: null, channel: null });
    expect(parseView('#plugin/pl12')).toEqual({ tab: 'rack', plugin: 'pl12', channel: null });
    expect(parseView('#plugin/../x')).toEqual({ tab: 'rack', plugin: null, channel: null }); // sólo ids de plugin
    for (const hash of ['', '#snapshots', '#plugin/pl2', '#chain', '#chain/ch2', '#library', '#library/ch10']) {
      expect(viewHash(parseView(hash))).toBe(hash);
    }
  });

  it('las vistas Cadena y Biblioteca llevan el canal en la dirección y rechazan ids raros', () => {
    expect(parseView('#chain/ch3')).toEqual({ tab: 'chain', plugin: null, channel: 'ch3' });
    expect(parseView('#library/ch1')).toEqual({ tab: 'library', plugin: null, channel: 'ch1' });
    expect(parseView('#library')).toEqual({ tab: 'library', plugin: null, channel: null });
    expect(parseView('#chain/../x')).toEqual({ tab: 'rack', plugin: null, channel: null });
    expect(parseView('#library/ch1/extra')).toEqual({ tab: 'rack', plugin: null, channel: null });
    expect(viewHash({ tab: 'chain', plugin: null, channel: 'x<script>' })).toBe('#chain');
  });
});
