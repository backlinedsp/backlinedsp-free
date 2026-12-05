import { describe, expect, it } from 'vitest';
import { reconnectingText } from '../src/lib/reconnect';

describe('texto de reconexión (WS-110)', () => {
  it('muestra el tiempo transcurrido', () => {
    expect(reconnectingText(null, 5000)).toBe('Reconectando con el motor…');
    expect(reconnectingText(1000, 1500)).toBe('Reconectando con el motor…');
    expect(reconnectingText(1000, 13_000)).toBe('Reconectando con el motor… 12 s');
    expect(reconnectingText(0, 75_000)).toBe('Reconectando con el motor… 1 min 15 s');
  });
});
