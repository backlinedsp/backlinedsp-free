// WS-311 (ADR-0019 §12): el idioma por defecto es `es` y cada caso arranca en `es`, así que los tests existentes (que
// comparan texto en español) no se reescriben. Un caso que cambie el idioma no contamina al siguiente.
import { beforeEach } from 'vitest';
import { resetForTests } from '../src/lib/i18n';

beforeEach(() => {
  resetForTests();
});
