// WS-344: selector de idioma del remoto. El idioma elegido se guarda por dispositivo; la primera vez manda el del navegador;
// `?lang=` sigue mandando sobre todo; cambiar de idioma es instantáneo (sin confirmar ni reiniciar). Lógica pura, sin DOM.
import { describe, expect, it } from 'vitest';
import { language, locale, setLanguage, t } from '../src/lib/i18n';
import {
  LANGUAGE_KEY,
  languageOptions,
  loadLanguage,
  preferredLanguages,
  resolveInitialLanguage,
  saveLanguage
} from '../src/lib/language';
import { CATALOG_LANGUAGES, LANGUAGE_NAMES, PUBLISHED_LANGUAGES } from '../src/i18n.generated/catalogs';

function memoryStorage(initial: Record<string, string> = {}) {
  const data = new Map(Object.entries(initial));
  return {
    getItem: (key: string) => data.get(key) ?? null,
    setItem: (key: string, value: string) => void data.set(key, value),
    data
  };
}

describe('WS-344: las opciones del selector', () => {
  it('Español y English, cada uno en su propia lengua, sin pseudo-idioma', () => {
    const options = languageOptions();
    expect(options.slice(0, 2)).toEqual([
      { code: 'es', name: 'Español' },
      { code: 'en', name: 'English' }
    ]);
    expect(options.map((o) => o.code)).not.toContain('qps-ploc');
    expect(PUBLISHED_LANGUAGES).toContain('en');
    expect(LANGUAGE_NAMES.en).toBe('English');
  });
  it('un idioma sin nombre se rotula con su código y el orden es es, en y el resto por código', () => {
    const options = languageOptions(['pt-BR', 'en', 'de', 'es'], { en: 'English', es: 'Español' });
    expect(options.map((o) => o.code)).toEqual(['es', 'en', 'de', 'pt-BR']);
    expect(options[2].name).toBe('de');
  });
});

describe('WS-344: el idioma se guarda por dispositivo', () => {
  it('guarda y vuelve a leer; sin nada guardado o con basura da null', () => {
    const storage = memoryStorage();
    expect(loadLanguage(storage)).toBeNull();
    saveLanguage(storage, 'en');
    expect(storage.data.get(LANGUAGE_KEY)).toBe('en');
    expect(loadLanguage(storage)).toBe('en');
    expect(loadLanguage(memoryStorage({ [LANGUAGE_KEY]: '¿?' }))).toBeNull();
    expect(loadLanguage(null)).toBeNull();
    expect(() => saveLanguage(null, 'en')).not.toThrow();
  });
  it('sin almacenamiento utilizable no se rompe', () => {
    const broken = {
      getItem: () => {
        throw new Error('bloqueado');
      },
      setItem: () => {
        throw new Error('bloqueado');
      }
    };
    expect(loadLanguage(broken)).toBeNull();
    expect(() => saveLanguage(broken, 'en')).not.toThrow();
  });
});

describe('WS-344: qué idioma arranca', () => {
  const published = PUBLISHED_LANGUAGES;
  const start = (query: string | null, saved: string | null, browser: string[]) =>
    resolveInitialLanguage(query, preferredLanguages(saved, browser), published, CATALOG_LANGUAGES);
  it('la primera vez (nada guardado) manda el idioma del navegador, como hoy', () => {
    expect(start(null, null, ['en-GB'])).toBe('en');
    expect(start(null, null, ['es-MX'])).toBe('es');
  });
  it('lo guardado manda sobre el navegador', () => {
    expect(start(null, 'es', ['en-US'])).toBe('es');
    expect(start(null, 'en', ['es-ES'])).toBe('en');
  });
  it('?lang= manda sobre todo (y las capturas siguen funcionando)', () => {
    expect(start('en', 'es', ['es-ES'])).toBe('en');
    expect(start('qps-ploc', 'en', [])).toBe('qps-ploc');
  });
  it('un idioma guardado que ya no existe cae al del navegador', () => {
    expect(start(null, 'xx', ['es-ES'])).toBe('es');
  });
});

describe('WS-344: el cambio es al instante', () => {
  it('setLanguage cambia los textos y avisa al store `locale` sin recargar nada', () => {
    const seen: string[] = [];
    const stop = locale.subscribe((code) => seen.push(code));
    const before = t('remote.settings.language');
    expect(language()).toBe('es');
    expect(setLanguage('en')).toBe(true);
    expect(language()).toBe('en');
    expect(t('remote.settings.language')).not.toBe(before);
    expect(t('remote.settings.language.hint')).toBe('Only changes this device.');
    stop();
    expect(seen).toEqual(['es', 'en']);
  });
});
