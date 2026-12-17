// Informe de diagnóstico (WS-051 b): lógica pura del botón "Exportar informe de diagnóstico" del remoto. El navegador no
// tiene sistema de archivos del motor: pide `diagnostics.report` y descarga el texto como un `.md` (o `.json`).

import { t } from './i18n';

// Las constantes se calculan al importar (en `es`; las leen los tests); la interfaz usa las funciones, que leen el idioma vigente.
export const DIAGNOSTICS_EXPORT_LABEL = t('remote.settings.diagnostics.export');
export const diagnosticsExportLabel = (): string => t('remote.settings.diagnostics.export');

/** Aviso que acompaña al botón: lo que el informe lleva y no es del instrumento. */
export const DIAGNOSTICS_PRIVACY_NOTICE = t('remote.settings.diagnostics.privacy');
export const diagnosticsPrivacyNotice = (): string => t('remote.settings.diagnostics.privacy');

export type DiagnosticsFormat = 'markdown' | 'json';

export interface DiagnosticsReport {
  format: DiagnosticsFormat;
  text: string;
}

function pad(value: number, width = 2): string {
  return String(value).padStart(width, '0');
}

/** `backlinedsp-AAAAMMDD-HHMMSS.md` (`.json` con formato json), con la hora local del navegador. */
export function diagnosticsFileName(when: Date, format: DiagnosticsFormat = 'markdown'): string {
  const date = `${pad(when.getFullYear(), 4)}${pad(when.getMonth() + 1)}${pad(when.getDate())}`;
  const time = `${pad(when.getHours())}${pad(when.getMinutes())}${pad(when.getSeconds())}`;
  return `backlinedsp-${date}-${time}.${format === 'json' ? 'json' : 'md'}`;
}

/** Respuesta de `diagnostics.report` ({format, text}); null si no es utilizable. */
export function parseDiagnosticsReport(data: unknown): DiagnosticsReport | null {
  if (typeof data !== 'object' || data === null) return null;
  const { format, text } = data as Record<string, unknown>;
  if (typeof text !== 'string' || text.length === 0) return null;
  return { format: format === 'json' ? 'json' : 'markdown', text };
}

/** Tipo MIME para la descarga. */
export function diagnosticsMime(format: DiagnosticsFormat): string {
  return format === 'json' ? 'application/json;charset=utf-8' : 'text/markdown;charset=utf-8';
}

/** Descarga un texto como archivo en el navegador (Blob + enlace temporal). Sólo desde un clic. */
export function downloadTextFile(fileName: string, text: string, mime: string, doc: Document = document): void {
  const url = URL.createObjectURL(new Blob([text], { type: mime }));
  const link = doc.createElement('a');
  link.href = url;
  link.download = fileName;
  link.style.display = 'none';
  doc.body.appendChild(link);
  link.click();
  link.remove();
  setTimeout(() => URL.revokeObjectURL(url), 10_000);
}
