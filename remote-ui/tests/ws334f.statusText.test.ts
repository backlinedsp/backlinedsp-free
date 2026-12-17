// WS-334 (fase 3b, ADR-0019 §9): el remoto compone los textos libres del ESTADO del motor (`engine.audio.lastError` y
// `control.lastError`) con su `…Code` + `…Args` y las claves `engine.status.*` del catálogo incrustado. Los casos de función
// (respaldos, español idéntico) corren en español; sólo UN caso de idioma (regla del proyecto, 2026-12-10).
import { describe, expect, it } from 'vitest';
import { projectDevice } from '../src/lib/channels';
import { composeStatusText } from '../src/lib/engineText';
import { setLanguage } from '../src/lib/i18n';
import { mappingHeader } from '../src/lib/mapping';
import type { StateDoc } from '../src/lib/types';

const RATE_ES = 'el dispositivo no admite 22050 Hz';
const RATE_ARGS = { cause: { code: 'device.rateUnsupported', args: { rate: 22050 } } };

function audioDoc(audio: Record<string, unknown>): StateDoc {
  return { engine: { audio: { state: 'running', ...audio } } } as StateDoc;
}

describe('WS-334 f · composeStatusText y los dos sitios del remoto (en español)', () => {
  it('con causa compone el mismo texto que mandó el motor; sin causa o sin texto, el texto tal cual', () => {
    expect(composeStatusText('audio.lastError', 'audio.lastError', RATE_ARGS, RATE_ES)).toBe(RATE_ES);
    expect(composeStatusText('control.lastError', 'control.lastError', { cause: { code: 'control.noChannel', args: { channel: '9' } } }, 'No existe el canal 9')).toBe('No existe el canal 9');
    expect(composeStatusText('audio.lastError', undefined, undefined, 'texto del motor')).toBe('texto del motor'); // un motor anterior
    expect(composeStatusText('audio.lastError', 'audio.lastError', undefined, 'texto del motor')).toBe('texto del motor');
    expect(composeStatusText('audio.lastError', 'audio.lastError', RATE_ARGS, '')).toBe(''); // sin texto no hay fallo, aunque quede una causa
  });

  it('args que no son un objeto, código o causa desconocidos o un marcador sin valor: el texto del motor', () => {
    for (const args of ['texto', 7, null, [1, 2], {}, { cause: 'texto' }, { cause: { code: 'causa.nueva', args: {} } }, { cause: { code: 'device.rateUnsupported', args: {} } }]) {
      expect(composeStatusText('audio.lastError', 'audio.lastError', args, 'texto del motor')).toBe('texto del motor');
    }
    expect(composeStatusText('audio.lastError', 'audio.otro', RATE_ARGS, 'texto del motor')).toBe('texto del motor'); // otro código que el del campo
    expect(composeStatusText('audio.lastError', 'control.lastError', RATE_ARGS, 'texto del motor')).toBe('texto del motor');
    expect(composeStatusText('audio.lastError', 42, RATE_ARGS, 'texto del motor')).toBe('texto del motor');
  });

  it('lo que da el driver entra como dato y no se interpreta', () => {
    const args = { cause: { code: 'device.noOutput', args: { device: '{rate} "A"', backend: 'ASIO' } } };
    expect(composeStatusText('audio.lastError', 'audio.lastError', args, 'x')).toBe(`no existe la salida '{rate} "A"' en ASIO`);
  });

  it('projectDevice: español igual con y sin causa, y un texto del driver (sin código) se enseña tal cual', () => {
    expect(projectDevice(audioDoc({ lastError: RATE_ES, lastErrorCode: 'audio.lastError', lastErrorArgs: RATE_ARGS }))!.lastError).toBe(RATE_ES);
    expect(projectDevice(audioDoc({ lastError: RATE_ES }))!.lastError).toBe(RATE_ES);
    expect(projectDevice(audioDoc({ lastError: 'Device busy (driver)' }))!.lastError).toBe('Device busy (driver)');
    expect(projectDevice(audioDoc({ lastError: null, lastErrorCode: null, lastErrorArgs: null }))!.lastError).toBe('');
  });

  it('mappingHeader: español igual con y sin causa', () => {
    const args = { cause: { code: 'control.midiNotFound', args: { device: 'Volt MIDI' } } };
    const text = 'No se encontró el dispositivo MIDI "Volt MIDI"';
    const withCause = { control: { lastError: text, lastErrorCode: 'control.lastError', lastErrorArgs: args } } as StateDoc;
    const without = { control: { lastError: text } } as StateDoc;
    expect(mappingHeader(withCause, 0).error).toBe(text);
    expect(mappingHeader(without, 0).error).toBe(text);
    expect(mappingHeader({ control: { lastError: null } } as StateDoc, 0).error).toBe('');
  });
});

describe('WS-334 f · idioma', () => {
  it('el motivo del estado sigue al idioma de la interfaz y, sin causa, queda el español del motor', () => {
    expect(setLanguage('en')).toBe(true);
    const doc = audioDoc({ lastError: RATE_ES, lastErrorCode: 'audio.lastError', lastErrorArgs: RATE_ARGS });
    expect(projectDevice(doc)!.lastError).toBe("the device doesn't support 22050 Hz");
    expect(projectDevice(audioDoc({ lastError: RATE_ES }))!.lastError).toBe(RATE_ES);
  });
});
