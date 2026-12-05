// WS-153: el remoto cuenta los cortes de audio con la misma regla que el escritorio (StateProjection.cpp,
// projectedXruns): `engine.audio.xruns.total` si el motor lo publica; si no (motor anterior), overruns + máx(driverXruns,
// callbackGaps).

import { describe, expect, it } from 'vitest';
import { projectDevice } from '../src/lib/channels';
import { projectRack, xrunCount } from '../src/lib/projection';
import { sampleDoc } from './helpers';

describe('cortes de audio (WS-153)', () => {
  it('con un motor anterior suma las sobrecargas y el mayor entre el driver y los huecos', () => {
    expect(xrunCount(undefined)).toBe(0);
    expect(xrunCount({ driverXruns: 1, overruns: 2, callbackGaps: 3 })).toBe(5);
    expect(xrunCount({ driverXruns: 4, overruns: 0, callbackGaps: 3 })).toBe(4);
    expect(xrunCount({ driverXruns: 2, overruns: 1 })).toBe(3);
  });

  it('con WS-153 manda el total ya deduplicado del motor', () => {
    const audio = {
      driverXruns: 9,
      overruns: 9,
      callbackGaps: 9,
      xruns: { total: 4, overload: 1, late: 2, driver: 1, startup: 3, interruptions: 1, since: null, last: null, lastSeq: 7 }
    };
    expect(xrunCount(audio)).toBe(4);
    expect(xrunCount({ ...audio, xruns: { total: 'x' } })).toBe(18); // total ilegible: regla anterior (9 + máx(9, 9))
  });

  it('la barra y la pantalla Dispositivo enseñan el mismo número', () => {
    const doc = sampleDoc();
    doc.engine = {
      audio: {
        state: 'running',
        sampleRate: 48000,
        bufferSize: 480,
        cpuLoad: 0.05,
        driverXruns: 1,
        overruns: 0,
        callbackGaps: 2,
        xruns: { total: 3, overload: 0, late: 2, driver: 1, startup: 2, interruptions: 0, since: null, last: null, lastSeq: 5 }
      },
      showLocked: false
    };
    expect(projectRack(doc).audio?.xruns).toBe(3);
    expect(projectDevice(doc)?.xruns).toBe(3);
  });
});
