// WS-321: glosario del inglés, parte 1. Fija el valor inglés de las 5 claves del remoto que cambian y comprueba que el
// español de las mismas claves no cambia. Los marcadores no cambian.
import { afterEach, describe, expect, it } from 'vitest';
import { CATALOGS } from '../src/i18n.generated/catalogs';
import { setLanguage, t } from '../src/lib/i18n';

const EN: Record<string, string> = {
  'remote.cuts.cause.overload': 'CPU overload',
  'remote.cuts.kind.overload': 'CPU overload',
  'remote.mapping.source.key': 'Hotkey',
  'remote.solo.chip.pa': 'SOLO IN PLACE · {channel}',
  'remote.solo.chip.paMany': 'SOLO IN PLACE · {n} channels',
};

const ES: Record<string, string> = {
  'remote.cuts.cause.overload': 'Sobrecarga de CPU',
  'remote.cuts.kind.overload': 'Sobrecarga de CPU',
  'remote.mapping.source.key': 'Tecla',
};

describe('WS-321: inglés del glosario en el remoto', () => {
  afterEach(() => setLanguage('es'));

  it('las 5 claves inglesas tienen el valor del glosario', () => {
    for (const [key, text] of Object.entries(EN)) expect(CATALOGS.en[key], key).toBe(text);
  });

  it('t() en inglés devuelve el texto con sus marcadores sustituidos', () => {
    setLanguage('en');
    expect(t('remote.solo.chip.pa', { channel: 'Voz' })).toBe('SOLO IN PLACE · Voz');
    expect(t('remote.solo.chip.paMany', { n: 3 })).toBe('SOLO IN PLACE · 3 channels');
    expect(t('remote.mapping.source.key')).toBe('Hotkey');
  });

  it('el español de esas claves no cambia', () => {
    for (const [key, text] of Object.entries(ES)) expect(CATALOGS.es[key], key).toBe(text);
  });
});
