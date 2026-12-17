// WS-334 (fase 2c, ADR-0019 §9): el remoto compone los errores y avisos del motor con `code` + `args` y el catálogo del
// motor incrustado. Casi todo se comprueba en español (respaldos y orden de `describeError`); sólo UN caso de idioma.
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { setLanguage, trJson } from '../src/lib/i18n';
import { composeEngineText, composeStatusText } from '../src/lib/engineText';
import { noticeText } from '../src/lib/listen';
import { RemoteStore, describeError } from '../src/lib/store';
import { FakeSocket, createSocket, sampleDoc } from './helpers';

describe('WS-334 c · trJson (paridad con core/tests/i18n/Ws334TrJsonTests.cpp)', () => {
  it('form elige key.<form>; una causa se compone antes y entra como texto; count entero elige el plural', () => {
    expect(trJson('engine.notice.plugin.loadFailed', { form: 'noCause', plugin: 'Faulty' })).toBe('No se pudo cargar Faulty. Suena en seco.');
    expect(trJson('engine.notice.plugin.loadFailed', { plugin: 'Faulty', cause: { code: 'plugin.rejected', args: { count: 2, rate: 96000 } } })).toBe(
      'No se pudo cargar Faulty: no acepta 2 canales a 96000 Hz. Suena en seco.'
    );
    expect(trJson('engine.cause.plugin.rejected', { count: 1, rate: 48000 })).toBe('no acepta 1 canal a 48000 Hz');
  });

  it('las llaves de los datos salen literales y todo lo que falta da null', () => {
    expect(trJson('engine.notice.plugin.noState', { plugin: '{count}' })).toBe('{count} no entregó su estado: se conserva el último conocido.');
    expect(trJson('engine.notice.plugin.loadFailed', { plugin: '{cause}', cause: '{plugin}' })).toBe('No se pudo cargar {cause}: {plugin}. Suena en seco.');
    expect(trJson('engine.notice.no.such.key', { plugin: 'X' })).toBeNull();
    expect(trJson('engine.notice.plugin.loadFailed', { plugin: 'Faulty' })).toBeNull(); // {cause} sin valor
    // dos niveles de causas componen (WS-334 fase 4); el tercero da null
    expect(trJson('engine.notice.plugin.loadFailed', { plugin: 'F', cause: { code: 'plugin.rejected', args: { count: 1, rate: 1, inner: { code: 'plugin.duplicate' } } } })).not.toBeNull();
    expect(
      trJson('engine.notice.plugin.loadFailed', {
        plugin: 'F',
        cause: { code: 'plugin.rejected', args: { count: 1, rate: 1, inner: { code: 'plugin.duplicate', args: { deep: { code: 'plugin.duplicate' } } } } }
      })
    ).toBeNull();
    expect(trJson('engine.notice.plugin.noState', [1, 2])).toBeNull();
    expect(trJson('engine.notice.plugin.noState', null)).toBeNull();
    expect(trJson('engine.cause.plugin.rejected', { count: '2', rate: 48000 })).toBeNull();
    expect(trJson('engine.notice.plugin.noState', { plugin: 'X', count: null })).toBeNull();
  });
});

describe('WS-334 4c · textos reales del motor con args de dos niveles y objetos número (en español, igual que `message`)', () => {
  it('restoreFailed: una causa (de un nivel) con los textos del driver', () => {
    const cause = { code: 'device.restoreFailed', args: { cause: 'el driver se quedó colgado', restoreCause: 'el driver se quedó colgado' } };
    const message = 'el driver se quedó colgado; tampoco se pudo volver al anterior: el driver se quedó colgado';
    expect(composeStatusText('audio.lastError', 'audio.lastError', { cause }, 'otro texto')).toBe(message);
    expect(composeEngineText('notice', 'audio.deviceFailed', { detail: cause }, 'otro texto')).toBe(`No se pudo abrir el dispositivo de audio: ${message}`);
  });

  it('gainOutOfRange de un cue con canal: dos niveles y objetos número con signo', () => {
    const db = (number: number) => ({ number, decimals: 1, sign: 'always' });
    const args = {
      form: 'above',
      loadedDb: db(6),
      maxDb: db(6),
      savedDb: db(12),
      what: { code: 'session.part.channelLevel', args: { channel: { code: 'session.label.channel', args: { form: 'named', name: 'Voz', number: 1 } } } },
      where: { code: 'session.label.cue', args: { form: 'named', name: 'Canción', number: 1 } }
    };
    expect(composeEngineText('notice', 'session.gainOutOfRange', args, 'otro')).toBe(
      'Cue 1 · Canción: el nivel de Canal 1 · Voz guardado (+12,0 dB) pasa del máximo permitido (+6,0 dB); se carga en +6,0 dB.'
    );
  });

  it('la latencia medida lleva un objeto número: «3,77 ms»', () => {
    const args = { form: 'measured', input: 1, output: 1, latency: 181, latencyMs: { number: 3.77, decimals: 2 }, reportedInput: 74, reportedOutput: 70, undeclared: 37 };
    expect(noticeText({ level: 'info', code: 'audio.loopback', message: 'otro', args })).toBe(
      'Latencia real (salida 1 -> entrada 1): 3,77 ms (181 muestras); el driver informa 74 + 70 y quedan 37 sin declarar'
    );
  });
});

describe('WS-334 c · respaldos y orden de describeError (en español)', () => {
  it('sin args, sin clave en el catálogo o con args que no encajan: el message del motor tal cual', () => {
    expect(describeError({ code: 'routing.cycle', message: 'Texto del motor' })).toBe('Texto del motor');
    expect(describeError({ code: 'no.existe', message: 'Texto del motor', args: { a: 1 } })).toBe('Texto del motor');
    expect(describeError({ code: 'limit.channels', message: 'Texto del motor', args: {} })).toBe('Texto del motor'); // falta {max}
    expect(describeError({ code: 'otra.cosa', message: '' })).toBe('otra.cosa');
    expect(composeEngineText('notice', 'plugin.noState', undefined, 'Aviso del motor')).toBe('Aviso del motor');
    expect(composeEngineText('notice', '', { plugin: 'X' }, 'Aviso del motor')).toBe('Aviso del motor');
  });

  it('con args se compone con engine.error.<code>[.form]', () => {
    expect(describeError({ code: 'routing.cycle', message: 'x', args: { form: 'output', channel: 'ch2' } })).toBe('La salida a ch2 crearía un ciclo en el grafo');
    expect(describeError({ code: 'limit.channels', message: 'x', args: { max: 4 } })).toBe('Has alcanzado el límite de 4 canales de esta edición. Quita un canal para añadir otro.');
    expect(describeError({ code: 'limit.channels', message: 'x', args: { form: 'inactive', channel: 'ch5' } })).toBe('El canal ch5 está fuera de la edición y no se puede editar');
  });

  it('las claves propias del remoto mandan donde ya traducen, aunque haya args', () => {
    expect(describeError({ code: 'limit.remoteClients', message: 'x', args: { max: 1 } })).toBe('Sólo 1 remoto en Free: ya hay otro conectado.');
    expect(describeError({ code: 'engine.busy', message: 'x', args: { form: 'scanRunning' } })).toContain('ocupado');
    expect(describeError({ code: 'show.locked', message: 'x', args: {} })).toContain('modo SHOW');
  });

  it('plugin.loadFailed: compuesto, luego message, luego la clave del remoto', () => {
    expect(describeError({ code: 'plugin.loadFailed', message: 'x', args: { plugin: 'Faulty', cause: 'uid VST3 no válido' } })).toBe('No se pudo cargar Faulty: uid VST3 no válido');
    expect(describeError({ code: 'plugin.loadFailed', message: 'No se pudo cargar X: motivo' })).toBe('No se pudo cargar X: motivo');
    expect(describeError({ code: 'plugin.loadFailed', message: '' })).toBe('El motor no pudo cargar el plugin.');
  });

  it('avisos: solo.cleared conserva lo suyo; el resto compone con args o cae en message', () => {
    expect(noticeText({ level: 'warning', code: 'plugin.noState', message: 'x', args: { plugin: 'Faulty' } })).toBe(
      'Faulty no entregó su estado: se conserva el último conocido.'
    );
    expect(noticeText({ level: 'warning', code: 'plugin.noState', message: 'Texto del motor' })).toBe('Texto del motor');
    expect(noticeText({ level: 'warning', code: 'solo.cleared', message: 'otro', reason: 'deviceChanged', args: { plugin: 'X' } })).not.toBe('otro');
  });
});

describe('WS-334 c · por el protocolo', () => {
  beforeEach(() => {
    vi.useFakeTimers();
    FakeSocket.reset();
  });
  afterEach(() => vi.useRealTimers());

  function connected(): { store: RemoteStore; socket: FakeSocket } {
    const store = new RemoteStore({ url: 'ws://x/ws', clientName: 'Remoto de prueba', createSocket });
    store.connect('tok');
    const socket = FakeSocket.last;
    socket.open();
    socket.receive('welcome', { protocolVersion: '1.0', clientId: 7, product: 'BacklineDSP Free' });
    socket.receive('state.full', { revision: 5, state: sampleDoc() });
    return { store, socket };
  }

  it('un args que no es un objeto se descarta y el aviso sale con su message', () => {
    const { store, socket } = connected();
    socket.receive('notice', { level: 'warning', code: 'plugin.noState', message: 'Texto del motor', args: [1, 2] });
    socket.receive('error', { code: 'routing.cycle', message: 'Otro texto', args: 'no soy un objeto' });
    expect(store.current.toasts.map((toast) => toast.text)).toEqual(['Texto del motor', 'Otro texto']);
  });

  it('un rechazo de orden y un aviso con args salen compuestos (y el error del saludo guarda sus args)', async () => {
    const { store, socket } = connected();
    socket.receive('notice', { level: 'warning', code: 'plugin.noState', message: 'x', args: { plugin: 'Faulty' } });
    const sent = store.send('routing.connect', {});
    const last = socket.sent.at(-1)!;
    socket.receive('result', { ok: false, revision: 5, error: { code: 'routing.cycle', message: 'x', args: { form: 'output', channel: 'ch2' } } }, last.id);
    await sent;
    expect(store.current.toasts.map((toast) => toast.text)).toEqual(['Faulty no entregó su estado: se conserva el último conocido.', 'La salida a ch2 crearía un ciclo en el grafo']);

    FakeSocket.reset();
    const other = new RemoteStore({ url: 'ws://x/ws', clientName: 'Segundo', createSocket });
    other.connect('tok');
    FakeSocket.last.open();
    FakeSocket.last.receive('error', { code: 'limit.remoteClients', message: 'texto', args: { max: 1 } });
    expect(other.current.status).toBe('limit');
    expect(other.current.statusDetail?.args).toEqual({ max: 1 });
    other.disconnect();
  });
});

describe('WS-334 c · idioma', () => {
  it('con el remoto en inglés, un error compuesto sale en inglés', () => {
    expect(setLanguage('en')).toBe(true);
    expect(describeError({ code: 'routing.cycle', message: 'La salida a ch2 crearía un ciclo en el grafo', args: { form: 'output', channel: 'ch2' } })).toBe(
      'Routing to ch2 would create a loop in the graph'
    );
  });
});
