// WS-114 (b), ADR-0012 invariante 1: paridad de la política de SHOW del remoto con la lista común
// core/tests/fixtures/show-policy-parity.json, que leen también el test del motor (core/src/engine/ShowMode.h, la
// barrera que responde `show.locked`) y el de la UI de escritorio (ShowModePolicy.h).
import { readFileSync } from 'node:fs';
import { describe, expect, it } from 'vitest';
import { LOCKED_COMMAND_TYPES, isLockedByShowMode } from '../src/lib/showPolicy';

interface Entry {
  type: string;
  data: Record<string, unknown>;
  locked: boolean;
}

const parity = JSON.parse(
  readFileSync(new URL('../../core/tests/fixtures/show-policy-parity.json', import.meta.url), 'utf-8')
) as { commands: Entry[] };

describe('paridad de la política de SHOW con la lista común', () => {
  it('cada comando de la lista común se bloquea o no igual que en el motor', () => {
    expect(parity.commands.length).toBeGreaterThanOrEqual(60);
    for (const entry of parity.commands) {
      expect(isLockedByShowMode(entry.type, entry.data), `${entry.type} ${JSON.stringify(entry.data)}`).toBe(
        entry.locked
      );
    }
  });

  it('todo tipo bloqueado del remoto está en la lista común como bloqueado (no sobra ni falta ninguno)', () => {
    const lockedByType = new Set(
      parity.commands.filter((entry) => entry.locked && entry.type !== 'channel.set' && entry.type !== 'send.set' && entry.type !== 'listen.set').map((entry) => entry.type)
    );
    for (const type of LOCKED_COMMAND_TYPES) {
      expect(lockedByType.has(type), `${type} sobra en showPolicy.ts o falta en la lista común`).toBe(true);
    }
    for (const type of lockedByType) {
      expect(LOCKED_COMMAND_TYPES, `${type} falta en showPolicy.ts`).toContain(type);
    }
  });

  it('el pánico, SHOW, el recall, el editor y los medidores nunca se bloquean', () => {
    for (const type of ['panic.set', 'show.set', 'snapshot.recall', 'param.set', 'plugin.bypass', 'channel.solo', 'editor.hide', 'editor.show', 'meters.subscribe', 'meters.unsubscribe']) {
      expect(isLockedByShowMode(type), type).toBe(false);
    }
  });

  it('lo que faltaba antes de WS-114 b: copiar un plugin, el presupuesto, el control externo y el loopback', () => {
    for (const type of ['plugin.copy', 'session.set', 'control.setDevice', 'control.setOsc', 'control.learn.start', 'control.binding.add', 'control.binding.update', 'control.binding.remove', 'audio.loopback.start']) {
      expect(isLockedByShowMode(type), type).toBe(true);
    }
    expect(isLockedByShowMode('control.devices')).toBe(false);
    expect(isLockedByShowMode('control.learn.cancel')).toBe(false);
    expect(isLockedByShowMode('audio.loopback.cancel')).toBe(false);
  });
});
