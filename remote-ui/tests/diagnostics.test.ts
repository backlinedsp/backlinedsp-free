import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { parseView, viewHash } from '../src/lib/config';
import {
  DIAGNOSTICS_EXPORT_LABEL,
  DIAGNOSTICS_PRIVACY_NOTICE,
  diagnosticsFileName,
  diagnosticsMime,
  downloadTextFile,
  parseDiagnosticsReport
} from '../src/lib/diagnostics';
import { isLockedByShowMode } from '../src/lib/showPolicy';
import { RemoteStore } from '../src/lib/store';
import { FakeSocket, createSocket, sampleDoc } from './helpers';

function connectedStore(): { store: RemoteStore; socket: FakeSocket } {
  const store = new RemoteStore({ url: 'ws://x/ws', clientName: 'Remoto de prueba', createSocket });
  store.connect('tok');
  const socket = FakeSocket.last;
  socket.open();
  socket.receive('welcome', { protocolVersion: '1.0', clientId: 7, product: 'BacklineDSP Free' });
  socket.receive('state.full', { revision: 5, state: sampleDoc() });
  return { store, socket };
}

beforeEach(() => {
  vi.useFakeTimers();
  FakeSocket.reset();
});

afterEach(() => {
  vi.useRealTimers();
});

describe('informe de diagnóstico (WS-051 b)', () => {
  it('el nombre del archivo lleva la fecha y la hora locales, y la extensión del formato', () => {
    const when = new Date(2026, 9, 29, 7, 5, 3);
    expect(diagnosticsFileName(when)).toBe('backlinedsp-20261029-070503.md');
    expect(diagnosticsFileName(when, 'json')).toBe('backlinedsp-20261029-070503.json');
    expect(diagnosticsMime('markdown')).toContain('text/markdown');
    expect(diagnosticsMime('json')).toContain('application/json');
  });

  it('la respuesta del motor se valida y el formato desconocido cae en Markdown', () => {
    expect(parseDiagnosticsReport({ format: 'markdown', text: '# Informe' })).toEqual({ format: 'markdown', text: '# Informe' });
    expect(parseDiagnosticsReport({ format: 'json', text: '{}' })?.format).toBe('json');
    expect(parseDiagnosticsReport({ format: 'raro', text: 'x' })?.format).toBe('markdown');
    for (const bad of [null, undefined, 'texto', 3, {}, { text: '' }, { text: 4 }]) expect(parseDiagnosticsReport(bad)).toBeNull();
  });

  it('el aviso de privacidad y la etiqueta son los de la app de escritorio', () => {
    expect(DIAGNOSTICS_PRIVACY_NOTICE).toContain('nombre del equipo y rutas de archivos');
    expect(DIAGNOSTICS_EXPORT_LABEL).toBe('Exportar informe de diagnóstico');
  });

  it('exportDiagnostics pide diagnostics.report y entrega el texto con su nombre', async () => {
    const { store, socket } = connectedStore();
    const saved: { name: string; text: string; mime: string }[] = [];
    const pending = store.exportDiagnostics((name, text, mime) => saved.push({ name, text, mime }), new Date(2026, 9, 29, 12, 0, 0));
    const sent = socket.sentOfType('diagnostics.report');
    expect(sent).toHaveLength(1);
    expect(sent[0].data).toEqual({ format: 'markdown', includeNotices: true });
    socket.receive('result', { ok: true, revision: 5, data: { format: 'markdown', text: '# Informe de diagnóstico de BacklineDSP\n' } }, sent[0].id);
    expect(await pending).toBe('backlinedsp-20261029-120000.md');
    expect(saved).toEqual([
      { name: 'backlinedsp-20261029-120000.md', text: '# Informe de diagnóstico de BacklineDSP\n', mime: 'text/markdown;charset=utf-8' }
    ]);
    expect(store.current.toasts.at(-1)?.text).toContain('backlinedsp-20261029-120000.md');
  });

  it('un rechazo del motor o una respuesta ilegible avisan y no descargan nada', async () => {
    const { store, socket } = connectedStore();
    const save = vi.fn();
    const first = store.exportDiagnostics(save);
    socket.receive('result', { ok: false, revision: 5, error: { code: 'session.io', message: 'disco lleno' } }, socket.sentOfType('diagnostics.report')[0].id);
    expect(await first).toBeNull();

    const second = store.exportDiagnostics(save);
    socket.receive('result', { ok: true, revision: 5, data: { nada: true } }, socket.sentOfType('diagnostics.report')[1].id);
    expect(await second).toBeNull();
    expect(save).not.toHaveBeenCalled();
    expect(store.current.toasts.some((toast) => toast.level === 'error')).toBe(true);
    expect(store.current.toasts.at(-1)?.text).toContain('ilegible');
  });

  it('si guardar falla (el navegador lo impide) avisa en lugar de callar', async () => {
    const { store, socket } = connectedStore();
    const pending = store.exportDiagnostics(() => {
      throw new Error('bloqueado');
    });
    socket.receive('result', { ok: true, revision: 5, data: { format: 'markdown', text: 'x' } }, socket.sentOfType('diagnostics.report')[0].id);
    expect(await pending).toBeNull();
    expect(store.current.toasts.at(-1)?.text).toContain('bloqueado');
  });

  it('el informe no lo bloquea el modo SHOW y la pestaña Ajustes vive en la dirección', () => {
    expect(isLockedByShowMode('diagnostics.report')).toBe(false);
    expect(isLockedByShowMode('diagnostics.save')).toBe(false);
    expect(parseView('#settings')).toEqual({ tab: 'settings', plugin: null, channel: null });
    expect(viewHash(parseView('#settings'))).toBe('#settings');
  });

  it('downloadTextFile crea un enlace oculto con el nombre, lo pulsa y lo quita', () => {
    const clicked: { href: string; download: string }[] = [];
    const link = {
      href: '',
      download: '',
      style: { display: '' },
      click() {
        clicked.push({ href: this.href, download: this.download });
      },
      remove: vi.fn()
    };
    const doc = { createElement: vi.fn(() => link), body: { appendChild: vi.fn() } } as unknown as Document;
    const create = vi.spyOn(URL, 'createObjectURL').mockReturnValue('blob:prueba');
    const revoke = vi.spyOn(URL, 'revokeObjectURL').mockImplementation(() => {});
    downloadTextFile('backlinedsp-1.md', '# x', 'text/markdown', doc);
    expect(clicked).toEqual([{ href: 'blob:prueba', download: 'backlinedsp-1.md' }]);
    expect(link.remove).toHaveBeenCalled();
    expect(link.style.display).toBe('none');
    vi.advanceTimersByTime(10_001);
    expect(revoke).toHaveBeenCalledWith('blob:prueba');
    create.mockRestore();
    revoke.mockRestore();
  });
});
