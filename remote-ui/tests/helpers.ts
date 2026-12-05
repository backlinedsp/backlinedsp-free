// Ayudas de los tests unitarios: un WebSocket de mentira y un documento de estado como el de docs/protocol.md.

import type { SocketLike } from '../src/lib/protocol';
import type { StateDoc } from '../src/lib/types';

export class FakeSocket implements SocketLike {
  static instances: FakeSocket[] = [];
  static reset(): void {
    FakeSocket.instances = [];
  }
  static get last(): FakeSocket {
    return FakeSocket.instances[FakeSocket.instances.length - 1];
  }

  sent: { type: string; id?: number; data: Record<string, any> }[] = [];
  closed = false;
  onopen: ((event: unknown) => void) | null = null;
  onmessage: ((event: { data: unknown }) => void) | null = null;
  onclose: ((event: unknown) => void) | null = null;
  onerror: ((event: unknown) => void) | null = null;

  constructor(public readonly url: string) {
    FakeSocket.instances.push(this);
  }

  send(data: string): void {
    this.sent.push(JSON.parse(data));
  }

  close(): void {
    this.closed = true;
    this.onclose?.({});
  }

  /** El navegador abre el socket. */
  open(): void {
    this.onopen?.({});
  }

  /** El motor envía un mensaje. */
  receive(type: string, data: Record<string, unknown>, id?: number): void {
    this.onmessage?.({ data: JSON.stringify(id === undefined ? { type, data } : { type, id, data }) });
  }

  /** El motor cierra el socket. */
  drop(): void {
    this.closed = true;
    this.onclose?.({});
  }

  sentOfType(type: string): { type: string; id?: number; data: Record<string, any> }[] {
    return this.sent.filter((message) => message.type === type);
  }
}

export function createSocket(url: string): FakeSocket {
  return new FakeSocket(url);
}

export function sampleDoc(): StateDoc {
  return {
    engine: { audio: { state: 'running' }, showLocked: false },
    limits: {
      channels: { used: 3, max: 4 },
      pluginInstances: { used: 2, max: 5 },
      remoteClients: { used: 1, max: 1 }
    },
    session: { id: 's1', name: 'Bar La Ruta', path: null, dirty: true, readOnly: false },
    channelOrder: ['ch1', 'ch2', 'ch3'],
    channels: {
      ch1: {
        name: 'Voz principal',
        color: '#E0A030',
        in: [1],
        out: [1],
        gainDb: -3,
        mute: false,
        active: true,
        chain: ['pl1', 'pl2'],
        kind: 'input',
        sends: [{ id: 'nd1', to: 'ch3', pre: false, gainDb: -12, mute: false }],
        shape: 'linear'
      },
      ch2: {
        name: 'Guitarra',
        color: '',
        in: [2],
        out: [2],
        gainDb: 0,
        mute: true,
        active: true,
        chain: ['pl3'],
        kind: 'input',
        sends: [{ id: 'nd2', to: 'pl2:sidechain', pre: true, gainDb: 0, mute: false }],
        shape: 'sidechainRouting'
      },
      ch3: { name: 'Bus FX', color: '#A060E0', in: [], out: [5, 6], gainDb: 0, mute: false, active: true, chain: [], kind: 'bus', busWidth: 2, sends: [], shape: 'linear' }
    },
    plugins: {
      pl1: {
        label: 'EQ voz',
        bypass: false,
        active: true,
        missing: false,
        ref: { format: 'VST3', name: 'Pro-Q 3', vendor: 'FabFilter' },
        paramOrder: ['10', '11', '12'],
        params: {
          '10': { name: 'Gain', value: 0.5, text: '0.0 dB', unit: 'dB', default: 0.5, steps: 0, flags: ['automatable'], gesture: null },
          '11': { name: 'Interno', value: 1, text: '', flags: ['hidden'], gesture: null },
          '12': { name: 'Modo', value: 0, text: 'Suave', steps: 3, flags: ['automatable', 'discrete'], gesture: { source: 'client', clientId: 9 } }
        }
      },
      pl2: { label: 'Compresor', bypass: true, active: true, missing: false, ref: { format: 'CLAP', name: 'Comp', vendor: 'ACME' }, paramOrder: [], params: {} },
      pl3: { label: 'Falta', bypass: false, active: false, missing: true, ref: { format: 'VST3' }, paramOrder: [], params: {} }
    },
    snapshotOrder: ['sn1', 'sn2', 'sn3'],
    snapshots: {
      sn1: { name: 'Canción 1', color: '#E0A030', keyTrigger: 'F1', trigger: { midi: { type: 'programChange', channel: 1, program: 0 } } },
      sn2: { name: 'Canción 2', color: '', keyTrigger: '' },
      sn3: { name: 'Final', color: '#30A0E0', keyTrigger: '' }
    },
    activeSnapshot: 'sn1',
    clients: [{ clientId: 7, kind: 'remote', name: 'Remoto web' }],
    network: { lan: true, port: 9470, addresses: ['192.168.1.20'] }
  };
}
