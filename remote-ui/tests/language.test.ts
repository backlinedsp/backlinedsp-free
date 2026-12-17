// WS-295 (d): idioma inicial del remoto (misma regla que el escritorio). No depende del idioma real del equipo.
import { describe, expect, it } from 'vitest';
import {
  applyLanguage,
  languageFromQuery,
  matchLanguage,
  normalizeLanguageCode,
  resolveInitialLanguage
} from '../src/lib/language';

describe('normalizeLanguageCode', () => {
  it('acepta guion, guion bajo y cualquier caja', () => {
    expect(normalizeLanguageCode('es_ES')).toBe('es-ES');
    expect(normalizeLanguageCode('ES-es')).toBe('es-ES');
    expect(normalizeLanguageCode(' pt_br ')).toBe('pt-BR');
    expect(normalizeLanguageCode('qps-ploc')).toBe('qps-ploc');
    expect(normalizeLanguageCode('zh-hant-TW')).toBe('zh-Hant-TW');
  });
  it('lo que no parece un código da vacío', () => {
    for (const bad of ['', '  ', '1', 'x', '-', null, undefined]) expect(normalizeLanguageCode(bad)).toBe('');
  });
});

describe('matchLanguage', () => {
  it('exacto y luego el mismo idioma base', () => {
    const published = ['en', 'pt-BR', 'es'];
    expect(matchLanguage(published, 'pt-PT')).toBe('pt-BR');
    expect(matchLanguage(published, 'PT_br')).toBe('pt-BR');
    expect(matchLanguage(published, 'es-MX')).toBe('es');
    expect(matchLanguage(published, 'xx')).toBeNull();
  });
});

describe('resolveInitialLanguage', () => {
  it('con es y en publicados (WS-344): el navegador elige entre los dos y, sin idioma conocido, en', () => {
    expect(resolveInitialLanguage(null, [])).toBe('en');
    expect(resolveInitialLanguage(null, ['en-US', 'fr'])).toBe('en');
    expect(resolveInitialLanguage('en', ['es-ES'])).toBe('en');
    expect(resolveInitialLanguage(null, ['fr', 'es-ES'])).toBe('es');
    expect(resolveInitialLanguage(null, ['es_ES'])).toBe('es');
  });
  it('orden: ?lang= > navegador > en > es', () => {
    const published = ['en', 'de', 'pt-BR', 'es'];
    expect(resolveInitialLanguage('de', ['en-US'], published)).toBe('de');
    expect(resolveInitialLanguage('xx', ['pt-PT', 'de'], published)).toBe('pt-BR');
    expect(resolveInitialLanguage(null, ['fr', 'de-AT'], published)).toBe('de');
    expect(resolveInitialLanguage(null, ['ja-JP'], published)).toBe('en');
    expect(resolveInitialLanguage(null, ['ja-JP'], ['de', 'es'])).toBe('es');
  });
  it('qps-ploc sólo por ?lang=, nunca por el navegador', () => {
    expect(resolveInitialLanguage('qps-ploc', [])).toBe('qps-ploc');
    expect(resolveInitialLanguage('QPS_PLOC', ['es'])).toBe('qps-ploc');
    expect(resolveInitialLanguage(null, ['qps-ploc'])).toBe('en'); // no es un idioma publicado: reserva (en)
  });
});

describe('d4 ampliado: petición explícita acepta idiomas con catálogo sin publicar', () => {
  const published = ['es'];
  const withCatalog = ['es', 'en', 'de'];
  it('?lang= lo elige; el navegador no', () => {
    expect(resolveInitialLanguage('en', ['de'], published, withCatalog)).toBe('en');
    expect(resolveInitialLanguage('DE_de', [], published, withCatalog)).toBe('es'); // sin catálogo de de-DE: reserva
    expect(resolveInitialLanguage(null, ['en-US', 'de'], published, withCatalog)).toBe('es');
  });
  it('sin catálogo sigue la cadena de reserva', () => {
    expect(resolveInitialLanguage('fr', ['es'], published, withCatalog)).toBe('es');
    expect(resolveInitialLanguage('fr', ['de'], ['de', 'es'], withCatalog)).toBe('de');
  });
});

describe('languageFromQuery y <html lang>', () => {
  it('lee ?lang= y lo normaliza', () => {
    expect(languageFromQuery('?lang=en')).toBe('en');
    expect(languageFromQuery('?token=a&lang=pt_BR')).toBe('pt-BR');
    expect(languageFromQuery('?theme=dark')).toBeNull();
    expect(languageFromQuery('?lang=')).toBeNull();
  });
  it('applyLanguage escribe el atributo lang', () => {
    const root = { lang: 'es' } as HTMLElement;
    applyLanguage(root, 'qps-ploc');
    expect(root.lang).toBe('qps-ploc');
  });
});
