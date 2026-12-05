import { describe, expect, it } from 'vitest';
import {
  EMPTY_FILTER,
  catalogFormats,
  entryKey,
  filterCatalog,
  formatMs,
  ioText,
  latencyDescription,
  latencyLabel,
  latencyMs,
  normaliseSearch,
  parseCatalog,
  projectScan,
  slotChoices
} from '../src/lib/library';

const data = {
  plugins: [
    { format: 'VST3', uid: 'AAAA', name: 'Compresor Vintage', vendor: 'Acme Audio', version: '1.0', path: 'C:/Plugins/Acme/Comp.vst3', category: 'Fx|Dynamics', numInputs: 2, numOutputs: 2, hasEditor: true, sidechainChannels: 2 },
    { format: 'CLAP', uid: 'com.acme.eq', name: 'EQ Paramétrico', vendor: 'Acme Audio', category: 'audio-effect', numInputs: 1, numOutputs: 1 },
    { format: 'VST3', uid: 'BBBB', name: 'Sintetizador Ñandú', vendor: 'Otros', category: 'Instrument|Synth', numInputs: 0, numOutputs: 2, isInstrument: true, acceptsMidi: true },
    { format: 'AU', uid: '', name: 'Sin uid' }, // no se puede cargar
    { name: 'Sin formato', uid: 'x' },
    null,
    'basura'
  ]
};

describe('biblioteca de plugins', () => {
  it('lee el catálogo con tolerancia y descarta lo que no se podría cargar', () => {
    const entries = parseCatalog(data);
    expect(entries.map((e) => e.uid)).toEqual(['AAAA', 'com.acme.eq', 'BBBB']);
    expect(entries[0]).toMatchObject({ name: 'Compresor Vintage', vendor: 'Acme Audio', hasEditor: true, sidechainChannels: 2 });
    expect(entries[0]).not.toHaveProperty('path'); // la ruta del archivo en el motor no se guarda en la tablet
    expect(entries[1]).toMatchObject({ version: '', hasEditor: false, isInstrument: false });
    expect(parseCatalog(null)).toEqual([]);
    expect(parseCatalog({ plugins: 'no' })).toEqual([]);
    expect(parseCatalog({})).toEqual([]);
  });

  it('la búsqueda ignora mayúsculas y tildes y exige todas las palabras', () => {
    const entries = parseCatalog(data);
    const names = (query: string) => filterCatalog(entries, { ...EMPTY_FILTER, query }).map((e) => e.name);
    expect(names('')).toEqual(['Compresor Vintage', 'EQ Paramétrico', 'Sintetizador Ñandú']);
    expect(names('PARAMETRICO')).toEqual(['EQ Paramétrico']);
    expect(names('acme')).toEqual(['Compresor Vintage', 'EQ Paramétrico']);
    expect(names('acme dynamics')).toEqual(['Compresor Vintage']);
    expect(names('nandu')).toEqual(['Sintetizador Ñandú']);
    expect(names('zzz')).toEqual([]);
    expect(normaliseSearch('  Dinámica ')).toBe('dinamica');
  });

  it('filtra por formato y por efectos, y lista los formatos presentes', () => {
    const entries = parseCatalog(data);
    expect(filterCatalog(entries, { ...EMPTY_FILTER, format: 'CLAP' }).map((e) => e.name)).toEqual(['EQ Paramétrico']);
    expect(filterCatalog(entries, { ...EMPTY_FILTER, effectsOnly: true }).map((e) => e.name)).toEqual(['Compresor Vintage', 'EQ Paramétrico']);
    expect(catalogFormats(entries)).toEqual(['CLAP', 'VST3']);
    expect(entryKey(entries[1])).toBe('CLAP:com.acme.eq');
  });

  it('describe las entradas y salidas del plugin', () => {
    const [comp, eq, synth] = parseCatalog(data);
    expect(ioText(comp)).toBe('estéreo → estéreo');
    expect(ioText(eq)).toBe('mono → mono');
    expect(ioText(synth)).toBe('0 can. → estéreo');
  });

  it('el escaneo se proyecta con su progreso, el archivo actual sin carpetas y el resumen', () => {
    expect(projectScan(undefined)).toMatchObject({ running: false, fraction: 0, current: '', summary: '' });
    const running = projectScan({ running: true, filesDone: 3, filesTotal: 12, currentFile: 'C:/Plugins/VST3/Mi Plugin.vst3' });
    expect(running).toMatchObject({ running: true, done: 3, total: 12, current: 'Mi Plugin.vst3' });
    expect(running.fraction).toBeCloseTo(0.25, 5);
    expect(projectScan({ running: true, filesDone: 5, filesTotal: 0 }).fraction).toBe(0);
    expect(projectScan({ running: true, filesDone: 9, filesTotal: 4 }).fraction).toBe(1);
    expect(projectScan({ running: false, lastSummary: { found: 7, failures: [{}, {}] } }).summary).toBe('Escaneo terminado: 7 plugins, 2 con fallos');
    expect(projectScan({ running: false, lastSummary: { found: 1, cancelled: true } }).summary).toBe('Escaneo cancelado: 1 plugins');
  });

  it('las posiciones de la cadena van del principio al final', () => {
    expect(slotChoices(0)).toEqual([{ slot: 0, label: 'Primero' }]);
    expect(slotChoices(2).map((c) => [c.slot, c.label])).toEqual([
      [0, 'Al principio'],
      [1, 'Antes del 2.º'],
      [2, 'Al final']
    ]);
  });

  it('WS-048: la latencia del catálogo se lee en muestras a 48 kHz y -1, ausente o ilegible es "sin medir"', () => {
    const entries = parseCatalog({
      plugins: [
        { format: 'CLAP', uid: 'a', latencySamples48k: 192, latencyVariesWithBuffer: true },
        { format: 'CLAP', uid: 'b', latencySamples48k: 0 },
        { format: 'CLAP', uid: 'c', latencySamples48k: -1 },
        { format: 'CLAP', uid: 'd' },
        { format: 'CLAP', uid: 'e', latencySamples48k: 'mucha', latencyVariesWithBuffer: 'sí' },
        { format: 'CLAP', uid: 'f', latencySamples48k: null }
      ]
    });
    expect(entries.map((e) => e.latencySamples48k)).toEqual([192, 0, null, null, null, null]);
    expect(entries.map((e) => e.latencyVariesWithBuffer)).toEqual([true, false, false, false, false, false]);
  });

  it('WS-048: los ms llevan coma decimal y siempre una cifra; "?" si no se midió', () => {
    expect(formatMs(0)).toBe('0,0 ms');
    expect(formatMs(5)).toBe('5,0 ms');
    expect(formatMs(6.3)).toBe('6,3 ms');
    expect(formatMs(2 / 3)).toBe('0,7 ms');
    expect(formatMs(4.96)).toBe('5,0 ms');
    const [slow, zero, unknown] = parseCatalog({
      plugins: [
        { format: 'CLAP', uid: 'a', latencySamples48k: 96, latencyVariesWithBuffer: true },
        { format: 'CLAP', uid: 'b', latencySamples48k: 0 },
        { format: 'CLAP', uid: 'c' }
      ]
    });
    expect(latencyMs(slow)).toBe(2);
    expect(latencyLabel(slow)).toBe('2,0 ms');
    expect(latencyLabel(zero)).toBe('0,0 ms'); // 0 es una medida, no un dato que falta
    expect(latencyMs(unknown)).toBeNull();
    expect(latencyLabel(unknown)).toBe('?');
  });

  it('WS-048: la descripción larga dice si varía con el buffer y si no se midió', () => {
    const [varies, steady, unknown] = parseCatalog({
      plugins: [
        { format: 'CLAP', uid: 'a', latencySamples48k: 480, latencyVariesWithBuffer: true },
        { format: 'CLAP', uid: 'b', latencySamples48k: 48 },
        { format: 'CLAP', uid: 'c' }
      ]
    });
    expect(latencyDescription(varies)).toBe('Latencia 10,0 ms · varía con el buffer');
    expect(latencyDescription(steady)).toBe('Latencia 1,0 ms');
    expect(latencyDescription(unknown)).toBe('Latencia sin medir');
  });
});
