// WS-343 / WS-334 (fase 4c): lector vitest de la tabla de casos compartida de `trJson`
// (`core/tests/i18n/data/trjson-cases.json`), la misma que lee `core/tests/i18n/Ws343TrJsonCaseTableTests.cpp`. Es el ÚNICO test
// de idioma del remoto en esta ronda: la tabla lleva filas en `en` (separador decimal y plantillas). Las filas con
// `"ts": "limit"` son límites documentados (el motor nunca manda ese valor y C++ y TS pueden diferir): llevan `tsExpected`
// (lo que da TS) y aquí se comprueba ese valor, para que un cambio de `toFixed` o una alineación con C++ se note.
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { afterEach, describe, expect, it } from 'vitest';
import { language, resetForTests, setEngineCatalogsForTests, setLanguage, trJson } from '../src/lib/i18n';

interface Row {
  id: string;
  lang: string;
  key: string;
  args: unknown;
  expected: string | null;
  tsExpected?: string | null;
  ts?: string;
}

const table = JSON.parse(readFileSync(fileURLToPath(new URL('../../core/tests/i18n/data/trjson-cases.json', import.meta.url)), 'utf-8')) as {
  version: number;
  causePrefix: string;
  catalogs: Record<string, Record<string, string>> & { languages: Record<string, { decimal: string }> };
  cases: Row[];
};

describe('WS-343 · tabla de casos de trJson (compartida con C++)', () => {
  afterEach(() => resetForTests());

  it('cada fila da su texto esperado (las «limit», su tsExpected)', () => {
    expect(table.version).toBe(1);
    const { languages, ...catalogs } = table.catalogs;
    const decimals = Object.fromEntries(Object.entries(languages).map(([code, info]) => [code, info.decimal]));
    setEngineCatalogsForTests(catalogs, decimals);
    let checked = 0;
    for (const row of table.cases) {
      expect(setLanguage(row.lang), `idioma de ${row.id}`).toBe(true);
      expect(language()).toBe(row.lang);
      if (row.ts === 'limit') {
        expect(row.tsExpected, `la fila limit ${row.id} no tiene tsExpected`).not.toBeUndefined();
        expect(trJson(row.key, row.args, table.causePrefix), `caso límite ${row.id} (TS)`).toBe(row.tsExpected);
        checked++;
        continue;
      }
      expect(trJson(row.key, row.args, table.causePrefix), `caso ${row.id} (${row.lang})`).toBe(row.expected);
      checked++;
    }
    expect(checked).toBe(table.cases.length);
  });
});
