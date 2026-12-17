// WS-348 (parte de clientes): «Sin título» de una sesión nueva en el idioma del remoto y composición de los avisos con «Canal N»
// como causa y la forma `many`. Casi todo en español (el español no cambia); sólo UN caso de idioma, en inglés.
import { afterEach, describe, expect, it } from 'vitest';
import { setLanguage } from '../src/lib/i18n';
import { projectRack, sessionDisplayName } from '../src/lib/projection';
import { noticeText } from '../src/lib/listen';
import { composeEngineText } from '../src/lib/engineText';
import { describeError } from '../src/lib/store';
import { sampleDoc } from './helpers';

const channelCause = (number: number) => ({ code: 'session.label.channel', args: { number } });

afterEach(() => setLanguage('es'));

describe('WS-348 · nombre de la sesión sin guardar', () => {
  it('el literal del motor sin ruta se traduce; con ruta, con otro nombre o con el nombre del cliente va tal cual', () => {
    expect(sessionDisplayName({ name: 'Sin título', path: null })).toBe('Sin título');
    expect(sessionDisplayName({ name: 'Sin título' })).toBe('Sin título');
    expect(sessionDisplayName({ name: 'Untitled', path: null })).toBe('Untitled'); // lo publicó el motor nuevo: tal cual
    expect(sessionDisplayName({ name: 'Sin título', path: 'C:/shows/a.backline' })).toBe('Sin título'); // un nombre guardado no se traduce
    expect(sessionDisplayName(undefined)).toBe('');
  });

  it('con el remoto en inglés, el literal del motor sin ruta sale «Untitled» y el nombre ya publicado no cambia', () => {
    expect(setLanguage('en')).toBe(true);
    expect(sessionDisplayName({ name: 'Sin título', path: null })).toBe('Untitled');
    expect(sessionDisplayName({ name: 'Sin título', path: '' })).toBe('Untitled');
    expect(sessionDisplayName({ name: 'Sin título', path: 'C:/shows/a.backline' })).toBe('Sin título');
    const doc = sampleDoc();
    doc.session = { ...doc.session, name: 'Sin título', path: null };
    expect(projectRack(doc).sessionName).toBe('Untitled');
  });
});

describe('WS-348 · «Canal N» como causa y la forma many', () => {
  it('en español: el canal sin nombre propio se compone igual que el texto del motor', () => {
    expect(noticeText({ level: 'warning', code: 'channel.listenExpired', message: 'otro', args: { channel: channelCause(3) } })).not.toBe('otro');
    expect(composeEngineText('notice', 'channel.chainOutGainRetired', { channel: channelCause(3) }, 'otro')).toContain('Canal 3');
    // un texto sigue siendo un nombre guardado
    expect(composeEngineText('notice', 'channel.chainOutGainRetired', { channel: 'Voz' }, 'otro')).toContain('Voz');
  });

  it('en español: con 4 o más canales, «A, B, C y N más»', () => {
    const part = (number: number) => ({ code: 'session.part.channelAmount', args: { channel: channelCause(number), amountDb: { number: 3, decimals: 1 } } });
    const args = { form: 'many', a: part(1), b: part(2), c: part(3), count: 2 };
    const text = composeEngineText('notice', 'session.chainOutGainRetired', args, 'otro');
    expect(text).not.toBe('otro');
    expect(text).toContain(' y 2 más: ');
  });

  it('con el remoto en inglés: «Channel 3» y «A, B, C and 2 more: …»', () => {
    expect(setLanguage('en')).toBe(true);
    expect(composeEngineText('notice', 'channel.chainOutGainRetired', { channel: channelCause(3) }, 'otro')).toContain('Channel 3');
    expect(describeError({ code: 'channel.inputNotAudible', message: 'otro', args: { channel: channelCause(3) } })).toContain('Channel 3');
    const part = (number: number) => ({ code: 'session.part.channelAmount', args: { channel: channelCause(number), amountDb: { number: 3, decimals: 1 } } });
    const text = composeEngineText('notice', 'session.chainOutGainRetired', { form: 'many', a: part(1), b: part(2), c: part(3), count: 2 }, 'otro');
    expect(text).toMatch(/^Channel 1.*, Channel 2.*, Channel 3.* and 2 more: /);
    const clamped = composeEngineText('notice', 'session.inputGainClamped', { form: 'many', a: part(1), b: part(2), c: part(3), count: 2, top: 12 }, 'otro');
    expect(clamped).toContain(' and 2 more: ');
    expect(clamped).toContain('+12 dB');
  });
});
