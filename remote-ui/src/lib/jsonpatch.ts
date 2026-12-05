// Subconjunto de JSON Patch (RFC 6902: add, replace, remove) con rutas JSON Pointer, sobre documentos inmutables: cada
// operación copia sólo el camino que cambia, así `doc` anterior sigue intacto y los componentes pueden comparar por
// referencia. Es lo mismo que hace el motor con nlohmann::json::diff.

import type { PatchOp } from './types';

export class PatchError extends Error {
  constructor(message: string) {
    super(message);
    this.name = 'PatchError';
  }
}

const FORBIDDEN_KEYS = new Set(['__proto__', 'constructor', 'prototype']);

/** `"/a/b~1c"` -> `["a", "b/c"]`. La ruta vacía es el documento entero. */
export function parsePointer(path: string): string[] {
  if (path === '') return [];
  if (path[0] !== '/') throw new PatchError(`Ruta no válida: ${path}`);
  return path
    .slice(1)
    .split('/')
    .map((token) => token.replace(/~1/g, '/').replace(/~0/g, '~'));
}

function isContainer(value: unknown): value is Record<string, unknown> | unknown[] {
  return typeof value === 'object' && value !== null;
}

function arrayIndex(token: string, length: number, allowEnd: boolean): number {
  if (token === '-' && allowEnd) return length;
  if (!/^(0|[1-9][0-9]*)$/.test(token)) throw new PatchError(`Índice no válido: ${token}`);
  const index = Number(token);
  if (index > length || (index === length && !allowEnd)) throw new PatchError(`Índice fuera de rango: ${token}`);
  return index;
}

function applyAt(node: unknown, tokens: string[], depth: number, op: PatchOp): unknown {
  if (!isContainer(node)) throw new PatchError(`La ruta ${op.path} atraviesa un valor que no es objeto ni lista`);
  const token = tokens[depth];
  if (FORBIDDEN_KEYS.has(token)) throw new PatchError(`Clave no permitida: ${token}`);
  const last = depth === tokens.length - 1;

  if (Array.isArray(node)) {
    const copy = node.slice();
    if (!last) {
      const index = arrayIndex(token, node.length, false);
      copy[index] = applyAt(node[index], tokens, depth + 1, op);
      return copy;
    }
    if (op.op === 'add') {
      copy.splice(arrayIndex(token, node.length, true), 0, op.value);
    } else if (op.op === 'replace') {
      copy[arrayIndex(token, node.length, false)] = op.value;
    } else {
      copy.splice(arrayIndex(token, node.length, false), 1);
    }
    return copy;
  }

  const has = Object.prototype.hasOwnProperty.call(node, token);
  const copy: Record<string, unknown> = { ...node };
  if (!last) {
    if (!has) throw new PatchError(`No existe ${op.path}`);
    copy[token] = applyAt(node[token], tokens, depth + 1, op);
    return copy;
  }
  if (op.op === 'add') {
    copy[token] = op.value;
  } else if (op.op === 'replace') {
    if (!has) throw new PatchError(`replace sobre una ruta inexistente: ${op.path}`);
    copy[token] = op.value;
  } else {
    if (!has) throw new PatchError(`remove sobre una ruta inexistente: ${op.path}`);
    delete copy[token];
  }
  return copy;
}

/** Aplica las operaciones en orden y devuelve el documento nuevo. Lanza PatchError si alguna no encaja. */
export function applyPatch<T>(doc: T, ops: readonly PatchOp[]): T {
  let current: unknown = doc;
  for (const op of ops) {
    if (op.op !== 'add' && op.op !== 'replace' && op.op !== 'remove') throw new PatchError(`Operación no admitida: ${String(op.op)}`);
    const tokens = parsePointer(op.path);
    if (tokens.length === 0) {
      if (op.op === 'remove') throw new PatchError('No se puede quitar el documento entero');
      current = op.value;
      continue;
    }
    current = applyAt(current, tokens, 0, op);
  }
  return current as T;
}
