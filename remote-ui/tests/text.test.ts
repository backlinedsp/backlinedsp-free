// WS-102: recorte de textos por palabra (lib/text.ts). Medida simulada: 8 px por carácter.
import { describe, expect, it } from 'vitest';
import { fitLabel, fitScale, fitSegments, fitWordScale } from '../src/lib/text';

const measure = (text: string) => text.length * 8;

describe('fitLabel', () => {
  it('lo que cabe se queda tal cual, sin recortar', () => {
    expect(fitLabel('Dinámica voz', 120, measure)).toEqual({ lines: ['Dinámica voz'], truncated: false });
  });

  it('con dos líneas reparte por palabras en vez de recortar', () => {
    expect(fitLabel('Dinámica voz', 80, measure, 2)).toEqual({ lines: ['Dinámica', 'voz'], truncated: false });
  });

  it('recorta por palabra con «…» y nunca a mitad de palabra', () => {
    const result = fitLabel('Voz principal', 80, measure);
    expect(result).toEqual({ lines: ['Voz…'], truncated: true });
    for (const word of 'Voz principal'.split(' ')) expect(result.lines.join(' ').includes(word.slice(0, -1)) && !result.lines.join(' ').includes(word)).toBe(false);
  });

  it('si ni la primera palabra cabe devuelve vacío para usar el título y otra identidad', () => {
    expect(fitLabel('Sobrecompresión lenta', 40, measure)).toEqual({ lines: [], truncated: true });
  });

  it('la última de dos líneas cede palabras para dejar sitio al «…»', () => {
    const result = fitLabel('Compresor de bus principal vocal', 100, measure, 2);
    expect(result.truncated).toBe(true);
    expect(result.lines).toHaveLength(2);
    expect(result.lines[1].endsWith('…')).toBe(true);
    expect(result.lines.every((line) => measure(line) <= 100)).toBe(true);
  });
});

describe('fitSegments y fitScale', () => {
  it('quita piezas enteras del final y nunca parte una', () => {
    expect(fitSegments(['In 1', 'Grafo: nodos propios'], 60, measure)).toEqual({ lines: ['In 1'], truncated: true });
    expect(fitSegments(['CLAP', '0.4 ms', 'Eclipse'], 130, measure).lines).toEqual(['CLAP · 0.4 ms']);
  });

  it('prueba antes la variante corta de la última pieza', () => {
    const result = fitSegments(['In 1', ['Grafo: nodos propios', 'Grafo']], 100, measure);
    expect(result.lines).toEqual(['In 1 · Grafo']);
    expect(fitSegments(['In 1', ['Grafo: nodos propios', 'Grafo']], 400, measure)).toEqual({ lines: ['In 1 · Grafo: nodos propios'], truncated: false });
  });

  it('la escala baja hasta el mínimo y vale 1 si el texto ya cabe', () => {
    expect(fitScale('abcd', 100, measure)).toBe(1);
    expect(fitScale('a'.repeat(15), 100, measure, 0.8)).toBeCloseTo(100 / 120);
    expect(fitScale('a'.repeat(30), 100, measure, 0.8)).toBe(0.8);
  });
});

describe('fitWordScale', () => {
  it('reduce la letra hasta que la palabra más larga cabe, con un mínimo', () => {
    expect(fitWordScale('EQ voz', 64, measure)).toBe(1);
    expect(fitWordScale('Dinámica voz', 60, measure, 0.8)).toBeCloseTo(60 / 64); // 'Dinámica' mide 64
    expect(fitWordScale('Sobrecompresión', 64, measure, 0.8)).toBe(0.8);
  });
});
