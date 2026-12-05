// WS-082: miniaturas (una vez por revisión, caché con tope, noThumbnail), medidores, barras con recorte, apariencia,
// interacción de parámetros, cambios de snapshot y las dos novedades del store (meters.subscribe y plugin.thumbnail).
import { beforeEach, describe, expect, it } from 'vitest';
import { APPEARANCE_KEY, appearanceAttributes, loadAppearance, parseAppearance, resolveDensity, saveAppearance } from '../src/lib/appearance';
import { bottomBarLabels, pluginTitleScale, snapshotBlockParts, topBarLevel, topBarParts } from '../src/lib/bars';
import { MeterBus, PeakHold, dbToFraction, linearToDb, parseMeters, peakDb, zoneForDb } from '../src/lib/meters';
import { fillSpan, isDoubleTap, isDrag, isTapStepped, snapParamValue, valueAfterArrow, valueAfterDrag, valueAfterTap } from '../src/lib/paramControl';
import { EMPTY_CUTS } from '../src/lib/cuts';
import { audioStatusText, projectRack } from '../src/lib/projection';
import { changesText, diffSnapshotCount } from '../src/lib/snapshotDiff';
import { RemoteStore, thumbnailRequest } from '../src/lib/store';
import { ThumbnailCache, readThumbnailMeta, thumbnailRequestWidth } from '../src/lib/thumbnails';
import type { ResultData } from '../src/lib/types';
import { FakeSocket, createSocket, sampleDoc } from './helpers';

const ok = (data: unknown): ResultData => ({ ok: true, revision: 1, data });
const jpeg = (size: number) => ({ mime: 'image/jpeg', data: 'A'.repeat(size), width: 128, height: 96, source: 'live', thumbnailRevision: 1 });

describe('miniaturas', () => {
  it('piden el ancho de la caja por el devicePixelRatio, a múltiplos de 64 entre 64 y 640', () => {
    expect(thumbnailRequestWidth(59, 1)).toBe(64);
    expect(thumbnailRequestWidth(59, 2)).toBe(128);
    expect(thumbnailRequestWidth(75, 2)).toBe(192);
    expect(thumbnailRequestWidth(1, 1)).toBe(64);
    expect(thumbnailRequestWidth(5000, 3)).toBe(640);
  });

  it('se pide una sola vez por revisión, aunque varias tarjetas la pidan a la vez', async () => {
    const calls: [string, number][] = [];
    const cache = new ThumbnailCache(async (id, width) => {
      calls.push([id, width]);
      return ok(jpeg(100));
    });
    const [a, b] = await Promise.all([cache.ensure('pl1', 10, 128), cache.ensure('pl1', 10, 128)]);
    expect(a).toBe(b);
    expect(a).toMatch(/^data:image\/jpeg;base64,/);
    await cache.ensure('pl1', 10, 128);
    await cache.ensure('pl1', 10, 64); // menos ancho: sirve la que hay
    expect(cache.requests).toBe(1);
    expect(calls).toEqual([['pl1', 128]]);
    await cache.ensure('pl1', 11, 128); // otra revisión
    expect(cache.requests).toBe(2);
    await cache.ensure('pl1', 11, 256); // más ancho
    expect(cache.requests).toBe(3);
  });

  it('plugin.noThumbnail no se vuelve a pedir en esa revisión, y sí en la siguiente', async () => {
    let calls = 0;
    const cache = new ThumbnailCache(async () => {
      calls += 1;
      return { ok: false, revision: 1, error: { code: 'plugin.noThumbnail', message: 'sin miniatura' } };
    });
    expect(await cache.ensure('pl2', 5, 128)).toBeNull();
    expect(await cache.ensure('pl2', 5, 128)).toBeNull();
    expect(cache.isMissing('pl2', 5)).toBe(true);
    expect(calls).toBe(1);
    await cache.ensure('pl2', 6, 128);
    expect(calls).toBe(2);
  });

  it('un fallo de red no se da por «sin miniatura»', async () => {
    let calls = 0;
    const cache = new ThumbnailCache(async () => {
      calls += 1;
      throw new Error('sin enlace');
    });
    expect(await cache.ensure('pl1', 1, 64)).toBeNull();
    expect(cache.isMissing('pl1', 1)).toBe(false);
    await cache.ensure('pl1', 1, 64);
    expect(calls).toBe(2);
  });

  it('la caché respeta el tope de imágenes y de bytes, soltando la más antigua', async () => {
    const byCount = new ThumbnailCache(async () => ok(jpeg(40)), { images: 3, bytes: 1e9 });
    for (const id of ['a', 'b', 'c', 'd']) await byCount.ensure(id, 1, 64);
    expect(byCount.size).toBe(3);
    expect(byCount.peek('a', 1, 64)).toBeNull();
    expect(byCount.peek('d', 1, 64)).not.toBeNull();

    const byBytes = new ThumbnailCache(async () => ok(jpeg(4000)), { images: 100, bytes: 7000 });
    for (const id of ['a', 'b', 'c']) await byBytes.ensure(id, 1, 64);
    expect(byBytes.totalBytes).toBeLessThanOrEqual(7000);
    expect(byBytes.size).toBe(2);
  });

  it('lo usado más recientemente sobrevive (LRU) y forget suelta lo del plugin', async () => {
    const cache = new ThumbnailCache(async () => ok(jpeg(40)), { images: 2, bytes: 1e9 });
    await cache.ensure('a', 1, 64);
    await cache.ensure('b', 1, 64);
    cache.peek('a', 1, 64);
    await cache.ensure('c', 1, 64);
    expect(cache.peek('a', 1, 64)).not.toBeNull();
    expect(cache.peek('b', 1, 64)).toBeNull();
    cache.forget('a');
    expect(cache.peek('a', 1, 64)).toBeNull();
  });

  it('una revisión nueva descarta las imágenes viejas del mismo plugin', async () => {
    const cache = new ThumbnailCache(async () => ok(jpeg(40)));
    await cache.ensure('a', 1, 64);
    await cache.ensure('a', 2, 64);
    expect(cache.size).toBe(1);
  });

  it('lee los metadatos publicados y rechaza lo ilegible', () => {
    expect(readThumbnailMeta({ revision: 7, width: 640, height: 462, source: 'live' })).toEqual({ revision: 7, width: 640, height: 462, source: 'live' });
    expect(readThumbnailMeta(null)).toBeNull();
    expect(readThumbnailMeta({ width: 1 })).toBeNull();
  });

  it('la petición va por nodeId o por ref de catálogo', () => {
    expect(thumbnailRequest('pl2', 128)).toEqual({ nodeId: 'pl2', maxWidth: 128 });
    expect(thumbnailRequest('ref:VST3:ab:cd', 64)).toEqual({ ref: { format: 'VST3', uid: 'ab:cd' }, maxWidth: 64 });
  });
});

describe('medidores', () => {
  it('convierte lineal a dB y a posición de la escala −60..+6', () => {
    expect(linearToDb(1)).toBeCloseTo(0, 5);
    expect(linearToDb(0)).toBe(-60);
    expect(linearToDb(0.5)).toBeCloseTo(-6.02, 1);
    expect(dbToFraction(-60)).toBe(0);
    expect(dbToFraction(6)).toBe(1);
    expect(dbToFraction(0)).toBeCloseTo(60 / 66, 5);
  });

  it('zonas: verde, ámbar desde −12 y rojo desde 0 dBFS', () => {
    expect(zoneForDb(-20)).toBe('green');
    expect(zoneForDb(-12)).toBe('amber');
    expect(zoneForDb(-0.1)).toBe('amber');
    expect(zoneForDb(0)).toBe('red');
  });

  it('lee la trama por canal, plugin y salida con tolerancia', () => {
    const frame = parseMeters({ seq: 3, in: [[0.5, 0.2]], out: [[1, 0.5], [0.1, 0.05]], channels: { ch1: [[0.62, 0.25], [0.4, 0.2]] }, plugins: { pl2: [[0.3, 0.1]] } });
    expect(frame.seq).toBe(3);
    expect(frame.channels.get('ch1')).toHaveLength(2);
    expect(frame.plugins.get('pl2')).toEqual([[0.3, 0.1]]);
    expect(frame.out).toHaveLength(2);
    expect(peakDb(frame.channels.get('ch1'))).toBeCloseTo(linearToDb(0.62), 5);
    expect(parseMeters({}).channels.size).toBe(0);
    expect(peakDb(undefined)).toBe(-60);
  });

  it('el pico se retiene 1,5 s y la lámpara de clip 2 s', () => {
    const hold = new PeakHold();
    hold.update(-6, 0);
    hold.update(-30, 1000);
    expect(hold.peakDb).toBe(-6);
    hold.update(-30, 1600);
    expect(hold.peakDb).toBe(-30);
    hold.update(0.5, 2000);
    expect(hold.clip(3900)).toBe(true);
    expect(hold.clip(4100)).toBe(false);
    hold.update(3, 5000);
    hold.clearClip();
    expect(hold.clip(5001)).toBe(false);
  });

  it('el bus entrega las tramas a los medidores suscritos y deja de hacerlo al soltar', () => {
    const bus = new MeterBus();
    const seen: number[] = [];
    const off = bus.subscribe((frame) => seen.push(frame.seq));
    bus.publish(parseMeters({ seq: 1 }));
    off();
    bus.publish(parseMeters({ seq: 2 }));
    expect(seen).toEqual([1]);
    expect(bus.listenerCount).toBe(0);
  });
});

describe('barras', () => {
  it('la barra superior recorta por orden y SHOW y PÁNICO nunca ceden', () => {
    const widths = [1920, 1366, 1100, 1024, 960, 900, 820, 768, 390];
    const levels = widths.map(topBarLevel);
    expect(levels).toEqual([0, 0, 1, 1, 2, 2, 3, 3, 3]);
    expect(topBarParts(0)).toMatchObject({ brand: true, showName: true, status: true, next: true });
    expect(topBarParts(1)).toMatchObject({ showName: false, status: true });
    expect(topBarParts(2)).toMatchObject({ status: false, next: true });
    expect(topBarParts(3)).toMatchObject({ next: false, brand: false });
    for (const level of [0, 1, 2, 3] as const) expect(topBarParts(level)).toMatchObject({ show: true, panic: true });
  });

  it('la barra inferior pasa TODOS los botones a sólo icono si no caben los rótulos', () => {
    expect(bottomBarLabels(1024, 5)).toBe(true);
    expect(bottomBarLabels(768, 5)).toBe(true);
    expect(bottomBarLabels(499, 5)).toBe(false);
    expect(bottomBarLabels(390, 5)).toBe(false);
  });

  it('estado de audio «48 kHz · 64 · CPU 23 %» con xruns', () => {
    const doc = sampleDoc();
    doc.engine!.audio = { state: 'running', sampleRate: 48000, bufferSize: 64, effectiveBufferSize: 64, cpuLoad: 0.234, driverXruns: 2, overruns: 1 };
    const rack = projectRack(doc);
    expect(audioStatusText(rack.audio)).toBe('48 kHz · 64 · CPU 23 %');
    expect(rack.audio?.xruns).toBe(3);
    doc.engine!.audio = { state: 'running', sampleRate: 44100, bufferSize: 128, cpuLoad: 1.2 };
    expect(audioStatusText(projectRack(doc).audio)).toBe('44,1 kHz · 128 · CPU 120 %');
    expect(audioStatusText(null)).toBe('');
    expect(audioStatusText({ state: 'closed', sampleRate: 48000, bufferSize: 64, cpuLoad: 0, xruns: 0, cuts: EMPTY_CUTS, backend: '', bufferSizes: [] })).toBe('');
  });
});

describe('apariencia', () => {
  it('Táctil por defecto en tablet y Normal con puntero fino', () => {
    expect(resolveDensity('auto', false)).toBe('touch');
    expect(resolveDensity('auto', true)).toBe('normal');
    expect(resolveDensity('touch', true)).toBe('touch');
    expect(resolveDensity('normal', false)).toBe('normal');
  });

  it('Estudio por defecto (WS-116 b) y lectura tolerante de lo guardado; dark y light antiguos siguen valiendo', () => {
    expect(parseAppearance(null)).toEqual({ theme: 'estudio', density: 'auto' });
    expect(parseAppearance('{no es json')).toEqual({ theme: 'estudio', density: 'auto' });
    expect(parseAppearance('{"theme":"light","density":"normal"}')).toEqual({ theme: 'light', density: 'normal' });
    expect(parseAppearance('{"theme":"dark","density":"touch"}')).toEqual({ theme: 'dark', density: 'touch' });
    expect(parseAppearance('{"theme":"rosa","density":3}')).toEqual({ theme: 'estudio', density: 'auto' });
  });

  it('guarda y recupera, y no falla sin almacenamiento', () => {
    const data = new Map<string, string>();
    const storage = { getItem: (k: string) => data.get(k) ?? null, setItem: (k: string, v: string) => void data.set(k, v) };
    saveAppearance(storage, { theme: 'light', density: 'touch' });
    expect(data.has(APPEARANCE_KEY)).toBe(true);
    expect(loadAppearance(storage)).toEqual({ theme: 'light', density: 'touch' });
    expect(() => saveAppearance(null, { theme: 'dark', density: 'auto' })).not.toThrow();
    expect(loadAppearance(null)).toEqual({ theme: 'estudio', density: 'auto' });
    expect(appearanceAttributes({ theme: 'light', density: 'auto' }, true)).toEqual({ theme: 'light', density: 'normal' });
  });
});

describe('barra de parámetro', () => {
  it('arrastrar es relativo, todo el ancho recorre el rango y el modo fino va 10 veces más lento', () => {
    expect(valueAfterDrag(0.2, 50, 100, false)).toBeCloseTo(0.7, 5);
    expect(valueAfterDrag(0.2, 50, 100, true)).toBeCloseTo(0.25, 5);
    expect(valueAfterDrag(0.9, 500, 100, false)).toBe(1);
    expect(valueAfterDrag(0.1, -500, 100, false)).toBe(0);
    expect(valueAfterDrag(0.5, 10, 0, false)).toBe(0.5);
  });

  it('un toque sin arrastre no cambia un continuo, pero avanza un interruptor o una lista corta', () => {
    expect(valueAfterTap(0.4, 0)).toBe(0.4);
    expect(valueAfterTap(0, 2)).toBe(1);
    expect(valueAfterTap(1, 2)).toBe(0);
    expect(valueAfterTap(0, 4)).toBeCloseTo(1 / 3, 5);
    expect(valueAfterTap(1, 4)).toBe(0);
    expect(isTapStepped(5)).toBe(false);
    expect(valueAfterTap(0.5, 8)).toBe(0.5);
  });

  it('el umbral de arrastre y el doble toque', () => {
    expect(isDrag(3)).toBe(false);
    expect(isDrag(-6)).toBe(true);
    expect(isDoubleTap(null, 100)).toBe(false);
    expect(isDoubleTap(100, 350)).toBe(true);
    expect(isDoubleTap(100, 500)).toBe(false);
  });

  it('flechas: 1 %, 0,1 % con Mayúsculas y un paso en discretos', () => {
    expect(valueAfterArrow('ArrowRight', 0.5, 0, false)).toBeCloseTo(0.51, 5);
    expect(valueAfterArrow('ArrowLeft', 0.5, 0, true)).toBeCloseTo(0.499, 5);
    expect(valueAfterArrow('ArrowUp', 0, 3, false)).toBe(0.5);
    expect(valueAfterArrow('Enter', 0.5, 0, false)).toBeNull();
  });

  it('ajusta a pasos y los bipolares nacen del centro', () => {
    expect(snapParamValue(0.3, 3)).toBe(0.5);
    expect(snapParamValue(2, 0)).toBe(1);
    expect(fillSpan(0.8, false)).toEqual({ from: 0, to: 0.8 });
    expect(fillSpan(0.2, true)).toEqual({ from: 0.2, to: 0.5 });
    expect(fillSpan(0.8, true)).toEqual({ from: 0.5, to: 0.8 });
  });
});

describe('cambios de un snapshot', () => {
  it('cuenta mute, trim, bypass, parámetros y envíos con las tolerancias del escritorio', () => {
    const doc = sampleDoc();
    doc.snapshots!.sn2.channels = { ch1: { gainDb: -3.02, mute: false }, ch2: { gainDb: 6, mute: false } };
    doc.snapshots!.sn2.plugins = { pl1: { bypass: true, params: { '10': 0.9, '12': 0 } }, pl2: { bypass: true } };
    doc.snapshots!.sn2.sends = { nd1: { gainDb: -6, mute: false } };
    const diff = diffSnapshotCount(doc, 'sn2');
    expect(diff).toMatchObject({ mutes: 1, trims: 1, bypasses: 1, params: 1, sends: 1, absent: 0, total: 5 });
  });

  it('lo que ya no existe cuenta como ausente y sin snapshot no hay cambios', () => {
    const doc = sampleDoc();
    doc.snapshots!.sn3.channels = { chX: { gainDb: 0 } };
    doc.snapshots!.sn3.sends = { ndX: { gainDb: 0 } };
    expect(diffSnapshotCount(doc, 'sn3').absent).toBe(2);
    expect(diffSnapshotCount(doc, 'nada').total).toBe(0);
    expect(diffSnapshotCount(null, 'sn1').total).toBe(0);
  });

  it('texto del chip', () => {
    expect(changesText(0)).toBe('');
    expect(changesText(1)).toBe('1 cambio');
    expect(changesText(12)).toBe('12 cambios');
  });
});

describe('store v2', () => {
  beforeEach(() => FakeSocket.reset());

  function connected() {
    const store = new RemoteStore({ url: 'ws://x', clientName: 't', createSocket });
    store.connect('tok');
    const socket = FakeSocket.last;
    socket.open();
    socket.receive('welcome', { protocolVersion: '1.0', engineVersion: '1', product: 'p', instanceId: 'i', clientId: 7, modules: [], limits: {} });
    socket.receive('state.full', { revision: 1, state: sampleDoc() });
    return { store, socket };
  }

  it('se suscribe a los medidores una vez por conexión con los cuatro puntos a 30 Hz', () => {
    const { socket } = connected();
    const subs = socket.sentOfType('meters.subscribe');
    expect(subs).toHaveLength(1);
    expect(subs[0].data).toEqual({ rateHz: 30, points: ['in', 'channel', 'out', 'plugin'] });
    socket.receive('state.full', { revision: 2, state: sampleDoc() });
    expect(socket.sentOfType('meters.subscribe')).toHaveLength(1);
  });

  it('las tramas de medidores van al bus y no cambian el modelo del store', () => {
    const { store, socket } = connected();
    const before = store.current;
    const seen: number[] = [];
    store.meters.subscribe((frame) => seen.push(frame.seq));
    socket.receive('meters', { seq: 9, channels: { ch1: [[0.5, 0.2]] } });
    expect(seen).toEqual([9]);
    expect(store.current).toBe(before);
  });

  it('plugin.thumbnail sale por nodeId con el ancho pedido', async () => {
    const { store, socket } = connected();
    const pending = store.thumbnails.ensure('pl1', 100, 128);
    const sent = socket.sentOfType('plugin.thumbnail');
    expect(sent).toHaveLength(1);
    expect(sent[0].data).toEqual({ nodeId: 'pl1', maxWidth: 128 });
    socket.receive('result', { ok: true, revision: 1, data: { mime: 'image/jpeg', data: 'QUJD', width: 128, height: 96, source: 'live', thumbnailRevision: 100 } }, sent[0].id);
    expect(await pending).toBe('data:image/jpeg;base64,QUJD');
  });

  it('solo, y B de la tira pone en bypass toda la cadena', () => {
    const { store, socket } = connected();
    void store.setChannelSolo('ch1', true);
    expect(socket.sentOfType('channel.solo')[0].data).toEqual({ channelId: 'ch1', solo: true });
    void store.setChainBypass('ch1', true);
    expect(socket.sentOfType('plugin.bypass').map((m) => m.data.nodeId)).toEqual(['pl1', 'pl2']);
  });
});

describe('pulidos de la beta.2 (WS-098)', () => {
  it('el bloque del snapshot siempre lleva el número completo y en teléfono sólo el número', () => {
    expect(snapshotBlockParts(390)).toEqual({ number: true, name: false });
    expect(snapshotBlockParts(599).name).toBe(false);
    expect(snapshotBlockParts(600)).toEqual({ number: true, name: true });
    expect(snapshotBlockParts(1280).number).toBe(true);
  });

  it('el título reduce la escala antes de partir palabras', () => {
    expect(pluginTitleScale('Dinámica voz', 260)).toEqual({ scale: 'title', breakAnywhere: false });
    // «Dinámica» (8 letras) no cabe a 20 px en 90 px, pero sí a 15 px: se reduce la escala, no se parte.
    expect(pluginTitleScale('Dinámica voz', 90)).toEqual({ scale: 'bodyStrong', breakAnywhere: false });
  });

  it('sólo una palabra más larga que la caja, incluso reducida, permite partir en cualquier punto', () => {
    expect(pluginTitleScale('Superlongpluginname', 80)).toEqual({ scale: 'bodyStrong', breakAnywhere: true });
    expect(pluginTitleScale('', 80).breakAnywhere).toBe(false);
  });
});
