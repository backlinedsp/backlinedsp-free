import { describe, expect, it } from 'vitest';
import { PatchError, applyPatch, parsePointer } from '../src/lib/jsonpatch';

describe('JSON Patch (subconjunto del motor)', () => {
  it('reemplaza un valor anidado sin tocar el documento original', () => {
    const doc = { plugins: { pl2: { params: { '1001': { value: 0.62, text: '-18.0 dB' } } } }, other: { a: 1 } };
    const next = applyPatch(doc, [{ op: 'replace', path: '/plugins/pl2/params/1001/value', value: 0.55 }]);
    expect(next.plugins.pl2.params['1001'].value).toBe(0.55);
    expect(doc.plugins.pl2.params['1001'].value).toBe(0.62);
    expect(next.other).toBe(doc.other); // lo que no cambia conserva la referencia
  });

  it('aplica varias operaciones en orden (valor y texto del mismo delta)', () => {
    const doc = { p: { value: 0.1, text: 'a' } };
    const next = applyPatch(doc, [
      { op: 'replace', path: '/p/value', value: 0.2 },
      { op: 'replace', path: '/p/text', value: 'b' }
    ]);
    expect(next.p).toEqual({ value: 0.2, text: 'b' });
  });

  it('add inserta en una lista por índice y al final con "-"', () => {
    const doc = { chain: ['pl1', 'pl2'] };
    expect(applyPatch(doc, [{ op: 'add', path: '/chain/0', value: 'pl3' }]).chain).toEqual(['pl3', 'pl1', 'pl2']);
    expect(applyPatch(doc, [{ op: 'add', path: '/chain/2', value: 'pl3' }]).chain).toEqual(['pl1', 'pl2', 'pl3']);
    expect(applyPatch(doc, [{ op: 'add', path: '/chain/-', value: 'pl3' }]).chain).toEqual(['pl1', 'pl2', 'pl3']);
  });

  it('add crea una clave nueva en un objeto y remove la quita', () => {
    const added = applyPatch({ plugins: {} as Record<string, unknown> }, [{ op: 'add', path: '/plugins/pl9', value: { label: 'x' } }]);
    expect(added.plugins.pl9).toEqual({ label: 'x' });
    const removed = applyPatch(added, [{ op: 'remove', path: '/plugins/pl9' }]);
    expect('pl9' in removed.plugins).toBe(false);
  });

  it('remove quita un elemento de una lista y desplaza los demás', () => {
    expect(applyPatch({ order: ['a', 'b', 'c'] }, [{ op: 'remove', path: '/order/1' }]).order).toEqual(['a', 'c']);
  });

  it('decodifica ~0 y ~1 en las rutas', () => {
    expect(parsePointer('/a~1b/c~0d')).toEqual(['a/b', 'c~d']);
    const next = applyPatch({ 'a/b': { 'c~d': 1 } }, [{ op: 'replace', path: '/a~1b/c~0d', value: 2 }]);
    expect(next['a/b']['c~d']).toBe(2);
  });

  it('reemplaza el documento entero con la ruta vacía', () => {
    expect(applyPatch({ a: 1 }, [{ op: 'replace', path: '', value: { b: 2 } }])).toEqual({ b: 2 });
  });

  it('rechaza lo que no encaja para que el cliente pida state.full', () => {
    expect(() => applyPatch({ a: {} }, [{ op: 'replace', path: '/a/x', value: 1 }])).toThrow(PatchError);
    expect(() => applyPatch({ a: {} }, [{ op: 'remove', path: '/a/x' }])).toThrow(PatchError);
    expect(() => applyPatch({ a: {} }, [{ op: 'replace', path: '/b/x', value: 1 }])).toThrow(PatchError);
    expect(() => applyPatch({ l: [1] }, [{ op: 'add', path: '/l/5', value: 1 }])).toThrow(PatchError);
    expect(() => applyPatch({ l: [1] }, [{ op: 'replace', path: '/l/x', value: 1 }])).toThrow(PatchError);
    expect(() => applyPatch({ a: 1 }, [{ op: 'remove', path: '' }])).toThrow(PatchError);
    expect(() => applyPatch({ a: 1 }, [{ op: 'move' as never, path: '/a' }])).toThrow(PatchError);
    expect(() => applyPatch({ a: 1 }, [{ op: 'replace', path: 'sin-barra', value: 1 }])).toThrow(PatchError);
  });

  it('no deja envenenar el prototipo', () => {
    expect(() => applyPatch({}, [{ op: 'add', path: '/__proto__/polluted', value: true }])).toThrow(PatchError);
    expect(() => applyPatch({ a: {} }, [{ op: 'add', path: '/a/constructor', value: true }])).toThrow(PatchError);
    expect(({} as Record<string, unknown>).polluted).toBeUndefined();
  });
});
