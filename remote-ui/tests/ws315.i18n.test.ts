// WS-315 (n2): el resto del remoto web lee sus textos de `i18n/remote/*.json`. Este archivo fija:
//  1. el español de cada plantilla nueva carácter a carácter (`ES_315`, 324 claves);
//  2. que el código de ahora da en español EXACTAMENTE lo que daba el de antes (`fixtures/ws315-es-golden.json` sale del
//     árbol anterior, commit b4378c1a, con los mismos casos de `fixtures/ws315-collect.ts`): funciones de `lib/` en todas
//     sus variantes y las pantallas del grupo pintadas con `svelte/server`;
//  3. que el inglés existe (sin comprobar más que un caso por plantilla) y que `qps-ploc` pinta ⟦ ⟧ sin claves ausentes;
//  4. que lo que no pasa por `t()` (textos del motor, datos) sigue igual.
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { render } from 'svelte/server';
import { describe, expect, it } from 'vitest';
import { CATALOGS } from '../src/i18n.generated/catalogs';
import { setLanguage, t } from '../src/lib/i18n';
import * as cuts from '../src/lib/cuts';
import * as mapping from '../src/lib/mapping';
import * as library from '../src/lib/library';
import * as channels from '../src/lib/channels';
import * as chain from '../src/lib/chain';
import * as listen from '../src/lib/listen';
import * as diagnostics from '../src/lib/diagnostics';
import * as toasts from '../src/lib/toasts';
import * as projection from '../src/lib/projection';
import { RemoteStore } from '../src/lib/store';
import MiniPanel from '../src/components/MiniPanel.svelte';
import ChannelsScreen from '../src/components/ChannelsScreen.svelte';
import ChainScreen from '../src/components/ChainScreen.svelte';
import PluginScreen from '../src/components/PluginScreen.svelte';
import CortesSheet from '../src/components/CortesSheet.svelte';
import MappingScreen from '../src/components/MappingScreen.svelte';
import SettingsScreen from '../src/components/SettingsScreen.svelte';
import LibraryScreen from '../src/components/LibraryScreen.svelte';
import ConnectScreen from '../src/components/ConnectScreen.svelte';
import MoreScreen from '../src/components/MoreScreen.svelte';
import { collectLibs, collectScreens } from './fixtures/ws315-collect';
import { ES_FIXED_315 as ES_315 } from './fixtures/ws315-es-table';

const golden = JSON.parse(readFileSync(fileURLToPath(new URL('./fixtures/ws315-es-golden.json', import.meta.url)), 'utf8')) as {
  libs: Record<string, unknown>;
  screens: Record<string, string>;
};

const env = {
  cuts, mapping, library, channels, chain, listen, diagnostics, toasts, projection, RemoteStore, render,
  C: { MiniPanel, ChannelsScreen, ChainScreen, PluginScreen, CortesSheet, MappingScreen, SettingsScreen, LibraryScreen, ConnectScreen, MoreScreen }
};


/** Texto visible y nombres accesibles (aria-label, title, placeholder) de un HTML renderizado. */
function texts(html: string): string[] {
  const visible = html.replace(/<style[\s\S]*?<\/style>/g, '').replace(/<[^>]+>/g, '\n').split('\n');
  const attrs = [...html.matchAll(/\b(?:aria-label|title|placeholder)="([^"]*)"/g)].map((m) => m[1]);
  return [...visible, ...attrs].map((s) => s.replaceAll('&amp;', '&').replaceAll('&#39;', "'").replaceAll('&quot;', '"').trim()).filter(Boolean);
}

describe('WS-315 · el español de cada plantilla nueva no cambia', () => {
  it('cada clave nueva de es.json dice exactamente lo de la tabla', () => {
    for (const [key, text] of Object.entries(ES_315)) expect(CATALOGS.es[key], key).toBe(text);
    expect(Object.keys(ES_315)).toHaveLength(324);
  });
  it('cada clave nueva tiene inglés, con los mismos marcadores', () => {
    const marks = (s: string) => [...s.matchAll(/\{([A-Za-z0-9_.-]+)\}/g)].map((m) => m[1]).sort().join(',');
    for (const key of Object.keys(ES_315)) {
      expect(CATALOGS.en[key], key).toBeTypeOf('string');
      expect(marks(CATALOGS.en[key]), key).toBe(marks(CATALOGS.es[key]));
    }
  });
});

describe('WS-315 · las funciones de lib/ dan en español lo que daban antes', () => {
  const now = collectLibs(env);
  it.each(Object.keys(golden.libs))('%s', (name) => {
    expect(now[name]).toEqual(golden.libs[name]);
  });
  it('no falta ni sobra ningún caso', () => {
    expect(Object.keys(now).sort()).toEqual(Object.keys(golden.libs).sort());
  });
});

describe('WS-315 · las pantallas del grupo pintan en español lo mismo que antes', () => {
  const now = collectScreens(env);
  it.each(Object.keys(golden.screens))('%s', (name) => {
    expect(now[name]).toBe(golden.screens[name]);
  });
  it('no falta ni sobra ninguna pantalla', () => {
    expect(Object.keys(now).sort()).toEqual(Object.keys(golden.screens).sort());
  });
  // Compensa el cambio de ws230d.test.ts (la cadena que buscaba en el código fuente ya no existe): el texto exacto, pintado.
  it('la pantalla de conexión pinta «BacklineDSP remoto» como título', () => {
    expect(now['connect.idle']).toContain('<h1>BacklineDSP remoto</h1>');
  });
});

describe('WS-315 · inglés y qps-ploc', () => {
  it('en inglés no queda texto de plantilla en español en lo que se pinta', () => {
    setLanguage('en');
    const screens = collectScreens(env);
    const spanish = new Map<string, string>();
    for (const [key, es] of Object.entries(ES_315)) if (es !== CATALOGS.en[key] && es.length >= 3 && !key.includes('_')) spanish.set(es, key);
    const found: string[] = [];
    for (const [name, html] of Object.entries(screens)) {
      expect(html, name).not.toContain('⟦');
      for (const segment of texts(html)) if (spanish.has(segment)) found.push(`${name}: «${segment}» (${spanish.get(segment)})`);
    }
    expect(found).toEqual([]);
  });
  it('en qps-ploc cada pantalla lleva ⟦ ⟧ y no pide ninguna clave ausente', () => {
    setLanguage('qps-ploc');
    const screens = collectScreens(env);
    for (const [name, html] of Object.entries(screens)) {
      expect(html, name).toContain('⟦');
      expect(html, name).not.toMatch(/⟦remote\./);
    }
  });
  it('plurales en inglés (una comprobación por plantilla con count)', () => {
    setLanguage('en');
    expect(t('remote.mini.more.a11y', { count: 1, name: 'EQ' })).toBe(CATALOGS.en['remote.mini.more.a11y_one'].replace('{count}', '1').replace('{name}', 'EQ'));
    expect(t('remote.channels.count', { count: 1 })).toBe('1 channel');
    expect(t('remote.channels.count', { count: 3 })).toBe('3 channels');
    expect(t('remote.channels.card.plugins', { count: 1 })).toBe('1 plugin');
    expect(t('remote.cuts.sheet.count', { count: 1 })).toBe('audio dropout');
    expect(t('remote.cuts.sheet.count', { count: 7 })).toBe('audio dropouts');
    expect(t('remote.mapping.count', { count: 1 })).toBe('1 mapping');
    expect(t('remote.library.count', { count: 2 })).toBe('2 plugins in the catalog');
    expect(t('remote.library.scan.done', { count: 1, failures: 0 })).toBe('Scan finished: 1 plugin');
    expect(t('remote.library.scan.doneFailed', { count: 3, failures: 1 })).toBe('Scan finished: 3 plugins, 1 failed');
  });
  it('el aria del pánico con tiempo no repite el estado en inglés (el español no cambia)', () => {
    setLanguage('en');
    expect(t('remote.panic.a11y.onElapsed', { status: t('remote.panic.status.onElapsed', { duration: '2 min 3 s' }) })).toBe('Panic on · 2 min 3 s: tap twice to turn it off');
    setLanguage('es');
    expect(t('remote.panic.a11y.onElapsed', { status: 'activo · 2 min 3 s' })).toBe('Pánico activo, activo · 2 min 3 s: toca dos veces para desactivar');
  });
  it('las constantes y las funciones de texto del motor siguen igual en es', () => {
    setLanguage('es');
    expect(diagnostics.diagnosticsExportLabel()).toBe(diagnostics.DIAGNOSTICS_EXPORT_LABEL);
    expect(diagnostics.diagnosticsPrivacyNotice()).toBe(diagnostics.DIAGNOSTICS_PRIVACY_NOTICE);
    expect(cuts.startupSentence()).toBe(cuts.STARTUP_SENTENCE);
    expect(cuts.interruptionSentence()).toBe(cuts.INTERRUPTION_SENTENCE);
    expect(cuts.oldEngineText()).toBe(cuts.OLD_ENGINE_TEXT);
    expect(cuts.notCountedNote()).toBe(cuts.NOT_COUNTED_NOTE);
  });
  it('los textos que llegan del motor no se traducen (error del protocolo con mensaje propio)', async () => {
    const { describeError } = await import('../src/lib/store');
    setLanguage('en');
    expect(describeError({ code: 'plugin.loadFailed', message: 'No se pudo cargar: motivo del motor' } as never)).toBe('No se pudo cargar: motivo del motor');
    expect(describeError({ code: 'x.y', message: 'Texto del motor' } as never)).toBe('Texto del motor');
  });
});
