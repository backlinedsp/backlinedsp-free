// WS-311: el remoto lee sus textos de `i18n/remote/*.json` por clave (ADR-0019). Este archivo fija el español carácter a
// carácter en cada plantilla (nadie puede cambiar un texto de `es.json` sin que falle), comprueba `t()` (marcadores,
// plurales, reserva, `qps-ploc`, store reactivo), la coherencia de los catálogos y el aspecto de las pantallas de Rack,
// Directo y Cues en `es`, `en` y `qps-ploc` renderizadas con `svelte/server` (sin DOM ni motor).
import { execFileSync } from 'node:child_process';
import { readFileSync, readdirSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { get } from 'svelte/store';
import { render } from 'svelte/server';
import { describe, expect, it } from 'vitest';
import { CATALOGS, CATALOG_LANGUAGES, PUBLISHED_LANGUAGES } from '../src/i18n.generated/catalogs';
import { layoutFor } from '../src/lib/design';
import { has, interpolate, language, locale, pluralCategory, pseudoLocalize, setLanguage, setWarningHandler, t } from '../src/lib/i18n';
import { applyDocumentLanguage, resolveInitialLanguage } from '../src/lib/language';
import { RemoteStore } from '../src/lib/store';
import ChannelColumn from '../src/components/ChannelColumn.svelte';
import LiveScreen from '../src/components/LiveScreen.svelte';
import ModeBar from '../src/components/ModeBar.svelte';
import PhoneTabs from '../src/components/PhoneTabs.svelte';
import SnapshotsView from '../src/components/SnapshotsView.svelte';
import TopBar from '../src/components/TopBar.svelte';
import { FakeSocket, createSocket, sampleDoc } from './helpers';
import { ES_FIXED_315 } from './fixtures/ws315-es-table';

/** WS-344: las dos claves del selector de idioma del remoto. */
const ES_FIXED_344: Record<string, string> = {
  'remote.settings.language': 'Idioma',
  'remote.settings.language.hint': 'Sólo cambia este dispositivo.',
  // WS-334 4c: los nombres de los temas pasan al catálogo con el texto de siempre (antes salían de themes.json)
  'remote.settings.theme.estudio': 'Estudio',
  'remote.settings.theme.escenario': 'Escenario',
  'remote.settings.theme.consola': 'Consola (v2)',
  'remote.settings.theme.dark': 'Clásico oscuro',
  'remote.settings.theme.light': 'Clásico claro'
};

const here = (path: string) => fileURLToPath(new URL(path, import.meta.url));

/** El español de cada clave, tal como estaba escrito en el código antes de WS-311 (marcadores incluidos). */
const ES_FIXED: Record<string, string> = {
  "remote.app.description": "Control remoto de BacklineDSP en la red local",
  "remote.app.title": "BacklineDSP remoto",
  "remote.audio.status": "{rate} · {buffer} · CPU {load} %",
  "remote.card.bypass.a11y": "Bypass de {name}",
  "remote.card.bypass.letter": "B",
  "remote.card.openParams.a11y": "Abrir los parámetros de {name}",
  "remote.card.reason.formatUnavailable": "Formato no disponible aquí",
  "remote.card.reason.layoutUnsupported": "No admite este ancho de canal",
  "remote.card.reason.loadFailed": "No se pudo cargar",
  "remote.card.reason.missing": "Falta el plugin",
  "remote.card.reason.notInCatalog": "No está en el catálogo",
  "remote.card.state.bypass": "Bypass",
  "remote.card.state.failed": "Fallo",
  "remote.card.state.inactive": "Inactivo",
  "remote.card.state.loading": "Cargando",
  "remote.card.toggle.close": "{name}. Toca para cerrar los parámetros clave",
  "remote.card.toggle.closeState": "{name}, {state}. Toca para cerrar los parámetros clave",
  "remote.card.toggle.open": "{name}. Toca para abrir los parámetros clave",
  "remote.card.toggle.openState": "{name}, {state}. Toca para abrir los parámetros clave",
  "remote.channel.addPlugin": "Añadir un plugin a {name}",
  "remote.channel.addPluginShort": "Añadir plugin",
  "remote.channel.bypass": "Bypass del canal",
  "remote.channel.bypass.letter": "B",
  "remote.channel.chain": "Cadena: {reason}",
  "remote.channel.chainOf": "Cadena de {name}",
  "remote.channel.fader": "Fader de {name}",
  "remote.channel.inactive": "Canal inactivo (límite de Free)",
  "remote.channel.label": "Canal {number}: {name}",
  "remote.channel.meterIn": "Entrada de {name}",
  "remote.channel.meterOut": "Salida de {name}",
  "remote.channel.mute": "Mute",
  "remote.channel.mute.letter": "M",
  "remote.channel.pickPlugin": "Elegir un plugin del catálogo",
  "remote.channel.reason.hostNodes": "bloques propios (suma o envío)",
  "remote.channel.reason.notAChain": "conexiones libres",
  "remote.channel.reason.parallel": "ramas en paralelo",
  "remote.channel.reason.sidechainRouting": "una key de otro canal",
  "remote.channel.solo": "Solo",
  "remote.channel.solo.letter": "S",
  "remote.channel.viewChain": "Ver la cadena de {name}",
  "remote.cue.next": "Cue siguiente",
  "remote.cue.numbered": "{number} · {name}",
  "remote.cue.prev": "Cue anterior",
  "remote.cues.active": "Activo",
  "remote.cues.badgeActive": "ACTIVO",
  "remote.cues.confirm": "¿Seguro?",
  "remote.cues.delete": "Borrar",
  "remote.cues.delete.a11y": "Borrar {name}",
  "remote.cues.empty": "Aún no hay cues. Guarda el primero con el estado actual.",
  "remote.cues.newName": "Nombre del cue nuevo",
  "remote.cues.next": "Siguiente ▶",
  "remote.cues.none": "Ninguno",
  "remote.cues.prev": "◀ Anterior",
  "remote.cues.saveNew": "Guardar nuevo",
  "remote.cues.showNote": "Modo SHOW: actualizar y borrar cues está bloqueado.",
  "remote.cues.updateActive": "Actualizar activo",
  "remote.cues.updateTitle": "Sobrescribe el cue activo con el estado actual",
  "remote.cuts.a11y.close_one": "{count} corte de audio. Cerrar el panel de cortes",
  "remote.cuts.a11y.close_other": "{count} cortes de audio. Cerrar el panel de cortes",
  "remote.cuts.a11y.open_one": "{count} corte de audio. Abrir el panel de cortes",
  "remote.cuts.a11y.open_other": "{count} cortes de audio. Abrir el panel de cortes",
  "remote.cuts.counter_one": "{count} corte",
  "remote.cuts.counter_other": "{count} cortes",
  "remote.diff.changes_one": "{count} cambio",
  "remote.diff.changes_other": "{count} cambios",
  "remote.error.engineBusy": "El motor está ocupado con otra operación (¿un escaneo en marcha?).",
  "remote.error.invalidToken": "Token no válido. Cópialo de nuevo desde la app de escritorio.",
  "remote.error.keyChanged": "El motor se reinició con otra llave: escanea el QR de nuevo.",
  "remote.error.noLink": "Sin conexión con el motor",
  "remote.error.originRejected": "El motor no admite esta página (origen no permitido).",
  "remote.error.pluginInstances": "Se alcanzó el límite de plugins de esta edición. Quita alguno antes de añadir otro.",
  "remote.error.pluginLayoutUnsupported": "Este plugin no admite el ancho (mono o estéreo) de este canal.",
  "remote.error.pluginLoadFailed": "El motor no pudo cargar el plugin.",
  "remote.error.pluginNotFound": "El plugin ya no está en el catálogo. Vuelve a escanear.",
  "remote.error.rejected": "El motor rechazó el comando",
  "remote.error.remoteClients": "Sólo 1 remoto en Free: ya hay otro conectado.",
  "remote.error.showLocked": "Bloqueado por el modo SHOW. Desactívalo para hacer este cambio.",
  "remote.error.versionMismatch": "Esta versión del remoto no es compatible con el motor.",
  "remote.family.delayMod": "Delay y modulación",
  "remote.family.dynamics": "Dinámica",
  "remote.family.eqFilter": "EQ y filtro",
  "remote.family.other": "Otros",
  "remote.family.pitch": "Tono",
  "remote.family.reverb": "Reverb y espacio",
  "remote.family.saturation": "Saturación",
  "remote.family.utility": "Utilidad y análisis",
  "remote.key.badge": "KEY ← {channel}",
  "remote.limits.freePlugins": "Límite de Free: {n} plugins",
  "remote.limits.plugins": "Límite de plugins de la edición",
  "remote.listen.out.one": "Sal {n}",
  "remote.listen.out.pair": "Sal {a} y {b}",
  "remote.listen.out.range": "Sal {from}-{to}",
  "remote.live.fire.a11y": "Disparar {name}",
  "remote.live.first": "Primero",
  "remote.live.meters": "Medidores por canal",
  "remote.live.next": "Siguiente",
  "remote.live.noCue": "Ningún cue activo",
  "remote.live.noMore": "Sin más cues",
  "remote.live.noNext": "No hay siguiente cue",
  "remote.live.now": "Ahora",
  "remote.live.panicOn": "PÁNICO activo",
  "remote.live.state.closed": "Sin dispositivo",
  "remote.live.state.running": "En marcha",
  "remote.manifest.description": "Control remoto de BacklineDSP en la red local: Rack, plugins y cues desde una tablet.",
  "remote.meter.clip": "CLIP",
  "remote.meter.clip.a11y": "{label}: clip encendido, toca para apagar",
  "remote.meter.in": "IN",
  "remote.meter.out": "OUT",
  "remote.mode.chain": "Cadena",
  "remote.mode.channels": "Canales",
  "remote.mode.cues": "Cues",
  "remote.mode.live": "Directo",
  "remote.mode.mapping": "Mapping",
  "remote.mode.rack": "Rack",
  "remote.more.readOnly": "Sólo lectura",
  "remote.nav.library": "Biblioteca de plugins",
  "remote.nav.modes": "Modos",
  "remote.nav.more": "Más",
  "remote.nav.plugins": "Plugins",
  "remote.nav.settings": "Ajustes",
  "remote.nav.views": "Vistas",
  "remote.origin.list": "Ent {list}",
  "remote.origin.one": "Ent {n}",
  "remote.origin.range": "Ent {from}-{to}",
  "remote.origin.sends": "Envíos",
  "remote.panic.a11y.off": "Activar pánico: bypass global de todos los plugins",
  "remote.panic.a11y.offline": "Pánico: sin conexión con el motor; no se puede enviar",
  "remote.panic.a11y.offlineOn": "Pánico: sin conexión con el motor, último estado conocido activo; no se puede enviar",
  "remote.panic.a11y.on": "Pánico activo: toca dos veces para desactivar",
  "remote.panic.a11y.onElapsed": "Pánico activo, {status}: toca dos veces para desactivar",
  "remote.panic.duration.hours": "{hours} h {minutes} min",
  "remote.panic.duration.minutes": "{minutes} min {seconds} s",
  "remote.panic.duration.seconds": "{seconds} s",
  "remote.panic.live.offline": "PÁNICO · SIN CONEXIÓN",
  "remote.panic.live.offlineOn": "PÁNICO activo (último estado) · SIN CONEXIÓN",
  "remote.panic.live.on": "PÁNICO activo · tocar dos veces para desactivar",
  "remote.panic.status.offline": "SIN CONEXIÓN",
  "remote.panic.status.offlineOn": "activo (último estado) · SIN CONEXIÓN",
  "remote.panic.status.on": "activo",
  "remote.panic.status.onElapsed": "activo · {duration}",
  "remote.panic.title": "PÁNICO",
  "remote.panic.toast.arm": "Toca PÁNICO otra vez para desactivarlo.",
  "remote.panic.toast.offline": "Sin conexión: PÁNICO no enviado. El motor sigue como estaba.",
  "remote.rack.empty": "La sesión no tiene canales.",
  "remote.reconnect.banner": "Reconectando con el motor… El audio sigue; los controles se desactivan hasta volver.",
  "remote.reconnect.bannerMinutes": "Reconectando con el motor… {minutes} min {seconds} s El audio sigue; los controles se desactivan hasta volver.",
  "remote.reconnect.bannerSeconds": "Reconectando con el motor… {seconds} s El audio sigue; los controles se desactivan hasta volver.",
  "remote.reconnect.minutes": "Reconectando con el motor… {minutes} min {seconds} s",
  "remote.reconnect.seconds": "Reconectando con el motor… {seconds} s",
  "remote.reconnect.text": "Reconectando con el motor…",
  "remote.send.meta.post": "post · {gain}",
  "remote.send.meta.postMute": "post · {gain} · mute",
  "remote.send.meta.pre": "pre · {gain}",
  "remote.send.meta.preMute": "pre · {gain} · mute",
  "remote.send.to": "→ {channel}",
  "remote.send.toKey": "→ Key de {plugin}",
  "remote.send.toKeyOwner": "→ Key de {plugin} · {channel}",
  "remote.show.locked": "Bloqueado por el modo SHOW",
  "remote.solo.a11y.listen": "Escucha: el solo de {channel} suena por {outputs}. Tocar para quitar todos los solos",
  "remote.solo.a11y.listenMany": "Escucha: los solos de {n} canales suena por {outputs}. Tocar para quitar todos los solos",
  "remote.solo.a11y.pa": "Atención, solo en la PA: el solo de {channel} lo oye el público. Tocar para quitar todos los solos",
  "remote.solo.a11y.paMany": "Atención, solo en la PA: los solos de {n} canales lo oye el público. Tocar para quitar todos los solos",
  "remote.solo.channelFallback": "canal",
  "remote.solo.chip.listen": "ESCUCHA · {channel}",
  "remote.solo.chip.listenMany": "ESCUCHA · {n} canales",
  "remote.solo.chip.pa": "SOLO EN LA PA · {channel}",
  "remote.solo.chip.paMany": "SOLO EN LA PA · {n} canales",
  "remote.solo.cleared.device": "Se han quitado los solos: el dispositivo de audio cambió o dejó de estar disponible.",
  "remote.solo.cleared.generic": "Se han quitado los solos: ha cambiado por dónde suenan (la salida de escucha o el dispositivo).",
  "remote.solo.cleared.listenChanged": "Se han quitado los solos: la salida de escucha ya no está disponible.",
  "remote.solo.cleared.outputs": "Se han quitado los solos: la salida de escucha cambió o se quitó.",
  "remote.status.connected": "Conectado",
  "remote.status.connectedLatency": "Conectado · {latency}",
  "remote.status.connecting": "Conectando…",
  "remote.status.limit": "Sólo 1 remoto en Free",
  "remote.status.offline": "Sin conexión",
  "remote.status.reconnecting": "Reconectando, el audio sigue",
  "remote.status.rejected": "Rechazado",
  "remote.strip.more": "+{n} más",
  "remote.strip.more.a11yChain": "+{n} más: ver la cadena",
  "remote.strip.more.a11yOpen": "+{n} más: abrir",
  "remote.strip.open": "Abrir",
  "remote.topbar.cueTitle": " · {name}",
  "remote.topbar.dirty.a11y": "Cambios sin guardar",
  "remote.topbar.dirty.text": "sin guardar",
  "remote.topbar.dirty.title": "Cambios sin guardar en el motor",
  "remote.topbar.exit": "Desconectar y olvidar el token",
  "remote.topbar.next": "sig.: {name}",
  "remote.topbar.nextChanges": "sig.: {name} · {changes}",
  "remote.topbar.noCue": "Sin cue",
  "remote.topbar.noSession": "Sin sesión",
  "remote.topbar.show.exitHint": "Para salir del modo SHOW mantén pulsado el botón o tócalo dos veces.",
  "remote.topbar.show.label": "SHOW",
  "remote.topbar.show.off.a11y": "Activar modo SHOW",
  "remote.topbar.show.on.a11y": "Modo SHOW activo: mantén pulsado para salir",
  "remote.topbar.untitled": "Sin título",
};

describe('WS-311 · el español de cada plantilla no cambia', () => {
  it('cada clave de es.json dice exactamente lo de la tabla, y la tabla no deja claves fuera', () => {
    const table = { ...ES_FIXED, ...ES_FIXED_315, ...ES_FIXED_344 };
    expect(Object.keys(CATALOGS.es).sort()).toEqual(Object.keys(table).sort());
    for (const [key, text] of Object.entries(table)) expect(CATALOGS.es[key], key).toBe(text);
  });
  it('t() sin cambiar el idioma da el español (idioma por defecto)', () => {
    expect(language()).toBe('es');
    expect(t('remote.mode.live')).toBe('Directo');
    expect(t('remote.cuts.counter', { count: 1 })).toBe('1 corte');
    expect(t('remote.cuts.counter', { count: 0 })).toBe('0 cortes');
    expect(t('remote.cuts.counter', { count: 12 })).toBe('12 cortes');
    expect(t('remote.diff.changes', { count: 1 })).toBe('1 cambio');
    expect(t('remote.diff.changes', { count: 12 })).toBe('12 cambios');
    expect(t('remote.channel.label', { number: 2, name: 'Guitarra' })).toBe('Canal 2: Guitarra');
    expect(t('remote.audio.status', { rate: '48 kHz', buffer: 64, load: 23 })).toBe('48 kHz · 64 · CPU 23 %');
  });
});

describe('WS-311 · catálogos', () => {
  const placeholders = (text: string) => [...text.replaceAll('{{', '').replaceAll('}}', '').matchAll(/\{([A-Za-z0-9_.-]+)\}/g)].map((m) => m[1]).sort();
  it('toda clave de es tiene en, con los mismos marcadores, y en no trae claves de más', () => {
    expect(Object.keys(CATALOGS.en).sort()).toEqual(Object.keys(CATALOGS.es).sort());
    for (const [key, text] of Object.entries(CATALOGS.es)) expect(placeholders(CATALOGS.en[key]), key).toEqual(placeholders(text));
  });
  it('los plurales vienen completos (_one y _other) en es y en', () => {
    for (const code of ['es', 'en']) {
      const keys = Object.keys(CATALOGS[code]);
      for (const key of keys.filter((k) => k.endsWith('_one'))) expect(keys, `${code} ${key}`).toContain(key.replace(/_one$/, '_other'));
      for (const key of keys.filter((k) => k.endsWith('_other'))) expect(keys, `${code} ${key}`).toContain(key.replace(/_other$/, '_one'));
    }
  });
  it('toda clave que el código pide con t(\'…\') existe en es', () => {
    const files: string[] = [];
    const walk = (dir: string) => {
      for (const entry of readdirSync(dir, { withFileTypes: true })) {
        const path = `${dir}/${entry.name}`;
        if (entry.isDirectory()) walk(path);
        else if (/\.(ts|svelte)$/.test(entry.name) && !path.includes('i18n.generated')) files.push(path);
      }
    };
    walk(here('../src'));
    const known = new Set(Object.keys(CATALOGS.es).map((k) => k.replace(/_(one|other)$/, '')));
    const used = new Set<string>();
    for (const file of files) for (const m of readFileSync(file, 'utf8').matchAll(/\bt\('(remote\.[A-Za-z0-9_.]+)'/g)) used.add(m[1]);
    expect(used.size).toBeGreaterThan(150);
    for (const key of used) expect(known.has(key), key).toBe(true);
  });
  it('lo generado está al día (node scripts/i18n.mjs --check) y PUBLISHED_LANGUAGES sale de languages.json', () => {
    execFileSync(process.execPath, [here('../scripts/i18n.mjs'), '--check'], { stdio: 'pipe' });
    const languages = JSON.parse(readFileSync(here('../../i18n/languages.json'), 'utf8'));
    expect([...PUBLISHED_LANGUAGES]).toEqual(Object.keys(languages).sort());
    expect([...CATALOG_LANGUAGES]).toEqual(['en', 'es']);
  });
});

describe('WS-311 · t()', () => {
  it('marcadores, llaves literales y marcador sin argumento', () => {
    expect(interpolate('Hola {name}', { name: 'Ana' })).toBe('Hola Ana');
    expect(interpolate('{{literal}} {n}', { n: 3 })).toBe('{literal} 3');
    expect(interpolate('falta {x}', {})).toBe('falta {x}');
    expect(interpolate('llave { suelta', {})).toBe('llave { suelta');
  });
  it('plurales por count con la regla del idioma', () => {
    expect(pluralCategory('es', 1)).toBe('one');
    expect(pluralCategory('es', 0)).toBe('other');
    expect(pluralCategory('en', 1)).toBe('one');
    expect(pluralCategory('en', 1.5)).toBe('other');
    setLanguage('en');
    expect(t('remote.cuts.counter', { count: 1 })).toBe('1 dropout');
    expect(t('remote.cuts.counter', { count: 0 })).toBe(CATALOGS.en['remote.cuts.counter_other'].replace('{count}', '0'));
    expect(t('remote.diff.changes', { count: 12 })).toBe(CATALOGS.en['remote.diff.changes_other'].replace('{count}', '12'));
  });
  it('cadena de reserva xx → en → es y clave ausente entre ⟦ ⟧ con un solo aviso', () => {
    const catalogs = CATALOGS as Record<string, Record<string, string>>;
    catalogs['pt-BR'] = { 'remote.test.only': 'só pt', 'remote.mode.rack': 'Rack pt' };
    catalogs.zz = { 'remote.test.zz': 'zz' };
    try {
      setLanguage('pt-PT'); // mismo idioma base: pt-BR
      expect(language()).toBe('pt-BR');
      expect(t('remote.mode.rack')).toBe('Rack pt');
      expect(t('remote.mode.live')).toBe(CATALOGS.en['remote.mode.live']); // no está en pt-BR: en
      catalogs.en = { ...CATALOGS.en };
      const es = { 'remote.test.esOnly': 'sólo es' };
      Object.assign(catalogs.es, es);
      expect(t('remote.test.esOnly')).toBe('sólo es'); // no está en pt-BR ni en: es
      delete catalogs.es['remote.test.esOnly'];
      const warnings: string[] = [];
      setWarningHandler((m) => warnings.push(m));
      expect(t('remote.no.existe')).toBe('⟦remote.no.existe⟧');
      expect(t('remote.no.existe')).toBe('⟦remote.no.existe⟧');
      expect(warnings).toHaveLength(1);
      expect(has('remote.mode.rack')).toBe(true);
      expect(has('remote.no.existe')).toBe(false);
    } finally {
      delete catalogs['pt-BR'];
      delete catalogs.zz;
    }
  });
  it('setLanguage rechaza lo que no tiene catálogo y se queda con el idioma anterior', () => {
    expect(setLanguage('xx')).toBe(false);
    expect(language()).toBe('es');
    expect(setLanguage('EN_us')).toBe(true);
    expect(language()).toBe('en');
  });
  it('qps-ploc se genera del español: acentos, relleno y ⟦ ⟧, con los marcadores intactos', () => {
    expect(setLanguage('qps-ploc')).toBe(true);
    const text = t('remote.channel.label', { number: 2, name: 'Guitarra' });
    expect(text.startsWith('⟦')).toBe(true);
    expect(text.endsWith('⟧')).toBe(true);
    expect(text).toContain('Cánál 2: Guitarra');
    expect(text).toMatch(/~+⟧$/);
    expect(pseudoLocalize('a {x} {{b}}')).toBe('⟦á {x} {{b}}~~~~⟧');
    expect(t('remote.cuts.counter', { count: 3 })).toMatch(/^⟦3 córtés~+⟧$/);
  });
  it('el store locale avisa del cambio al instante', () => {
    const seen: string[] = [];
    const stop = locale.subscribe((value) => seen.push(value));
    setLanguage('en');
    setLanguage('en');
    setLanguage('qps-ploc');
    setLanguage('es');
    stop();
    expect(seen).toEqual(['es', 'en', 'qps-ploc', 'es']);
    expect(get(locale)).toBe('es');
  });
});

describe('WS-311 · idioma inicial con las listas generadas', () => {
  it('?lang=en y el navegador en inglés dan en (WS-344: el inglés está publicado)', () => {
    expect(resolveInitialLanguage('en', ['en-US'], PUBLISHED_LANGUAGES, CATALOG_LANGUAGES)).toBe('en');
    expect(resolveInitialLanguage(null, ['en-US'], PUBLISHED_LANGUAGES, CATALOG_LANGUAGES)).toBe('en');
    expect(resolveInitialLanguage('qps-ploc', [], PUBLISHED_LANGUAGES, CATALOG_LANGUAGES)).toBe('qps-ploc');
    expect(resolveInitialLanguage('fr', ['fr'], PUBLISHED_LANGUAGES, CATALOG_LANGUAGES)).toBe('en'); // sin catálogo: reserva en
  });
  it('<html lang>, título, descripción y manifiesto siguen al idioma', () => {
    const attrs: Record<string, string> = {};
    const link = { href: 'http://x/manifest.webmanifest', setAttribute: (k: string, v: string) => (attrs[`link.${k}`] = v) };
    const meta = { setAttribute: (k: string, v: string) => (attrs[`meta.${k}`] = v) };
    const doc = {
      documentElement: { lang: 'es' },
      title: '',
      querySelector: (selector: string) => (selector.includes('manifest') ? link : meta)
    } as unknown as Document;
    setLanguage('en');
    applyDocumentLanguage(doc, 'en');
    expect(doc.documentElement.lang).toBe('en');
    expect(doc.title).toBe(CATALOGS.en['remote.app.title']);
    expect(attrs['meta.content']).toBe(CATALOGS.en['remote.app.description']);
    expect(attrs['link.href']).toBe('http://x/manifest.en.webmanifest');
    const manifest = JSON.parse(readFileSync(here('../public/manifest.en.webmanifest'), 'utf8'));
    expect(manifest).toMatchObject({ lang: 'en', name: 'BacklineDSP remote', short_name: 'BacklineDSP' });
    for (const key of ['start_url', 'scope', 'id', 'display', 'icons']) expect(manifest[key], key).toEqual(JSON.parse(readFileSync(here('../public/manifest.webmanifest'), 'utf8'))[key]);
  });
});

// ---- Pantallas ----
function connectedStore() {
  const store = new RemoteStore({ url: 'ws://x/ws', clientName: 'Remoto de prueba', createSocket });
  store.connect('tok');
  const socket = FakeSocket.last;
  socket.open();
  socket.receive('welcome', { protocolVersion: '1.0', clientId: 7, product: 'BacklineDSP Free' });
  const doc = sampleDoc();
  doc.engine!.audio = { state: 'running', sampleRate: 48000, bufferSize: 64, cpuLoad: 0.23, xruns: { total: 2, overload: 2 } } as never;
  socket.receive('state.full', { revision: 5, state: doc });
  return store;
}

/** Texto visible y nombres accesibles (aria-label, title, placeholder) de un HTML renderizado, en orden. */
function texts(html: string): string[] {
  const visible = html.replace(/<style[\s\S]*?<\/style>/g, '').replace(/<[^>]+>/g, '\n').split('\n');
  const attrs = [...html.matchAll(/\b(?:aria-label|title|placeholder)="([^"]*)"/g)].map((m) => m[1]);
  return [...visible, ...attrs].map((s) => s.replaceAll('&amp;', '&').replaceAll('&#39;', "'").replaceAll('&quot;', '"').trim()).filter(Boolean);
}

function screens() {
  const store = connectedStore();
  const model = store.current;
  const noop = () => {};
  const metrics = layoutFor('touch');
  const channel = (index: number) => ({
    channel: model.rack.channels[index],
    number: index + 1,
    store,
    model,
    metrics,
    clientHeight: 800,
    loadLocked: false,
    onopenplugin: noop,
    onopenchain: noop,
    onaddplugin: noop
  });
  const shown = { ...model, rack: { ...model.rack, showLocked: true, panic: { on: true, sinceMs: 1000 } } };
  return {
    topBar: render(TopBar, { props: { model, store, ontab: noop, onexit: noop, width: 1280 } }).body,
    topBarShow: render(TopBar, { props: { model: shown, store, ontab: noop, onexit: noop, width: 1280 } }).body,
    modeBar: render(ModeBar, { props: { tab: 'rack', width: 1280, ontab: noop } }).body,
    phoneTabs: render(PhoneTabs, { props: { tab: 'live', ontab: noop } }).body,
    rack: [0, 1, 2].map((i) => render(ChannelColumn, { props: channel(i) }).body).join('\n'),
    live: render(LiveScreen, { props: { model, store } }).body,
    cues: render(SnapshotsView, { props: { rack: model.rack, store } }).body
  };
}

describe('WS-311 · pantallas en es (texto de siempre)', () => {
  const s = screens();
  it('barra superior, franja de modos y pestañas del teléfono', () => {
    const top = texts(s.topBar);
    for (const text of ['Bar La Ruta', 'sin guardar', 'Cambios sin guardar', 'Cue anterior', 'Cues', '· Canción 1', 'sig.: Canción 2', '48 kHz · 64 · CPU 23 %', '2 cortes', 'Conectado', 'Activar modo SHOW', 'PÁNICO', 'Desconectar y olvidar el token']) {
      expect(top.some((x) => x.includes(text)), text).toBe(true);
    }
    expect(texts(s.topBarShow)).toEqual(expect.arrayContaining(['Modo SHOW activo: mantén pulsado para salir', 'Pánico activo: toca dos veces para desactivar', 'activo']));
    expect(texts(s.modeBar)).toEqual(expect.arrayContaining(['Modos', 'Rack', 'Cadena', 'Cues', 'Canales', 'Mapping', 'Directo', 'Biblioteca de plugins', 'Ajustes']));
    expect(texts(s.phoneTabs)).toEqual(expect.arrayContaining(['Vistas', 'Directo', 'Cues', 'Rack', 'Más']));
  });
  it('Rack, Directo y Cues', () => {
    const rack = texts(s.rack);
    for (const text of ['Canal 1: Voz principal', 'Cadena de Voz principal', 'Entrada de Voz principal', 'Salida de Voz principal', 'Fader de Voz principal', 'Mute', 'Solo', 'Bypass del canal', 'IN', 'OUT', 'Bypass de EQ voz', 'Cadena: una key de otro canal', 'Ver la cadena de Guitarra', 'Falta, Inactivo. Toca para abrir los parámetros clave', 'Inactivo', 'Ent 1', '→ Bus FX', '→ Key de Compresor · 1 Voz principal', 'post · −12,0 dB']) {
      expect(rack.some((x) => x.includes(text)), text).toBe(true);
    }
    const live = texts(s.live);
    for (const text of ['Directo', 'En marcha · 48 kHz · 64 · CPU 23 % · 2 cortes', 'Cue anterior', 'Cue siguiente', 'Ahora', '1 · Canción 1', 'Disparar Canción 2', 'Siguiente', '2 · Canción 2', 'Medidores por canal', 'PÁNICO']) {
      expect(live, text).toContain(text);
    }
    const cues = texts(s.cues);
    for (const text of ['Cues', '◀ Anterior', 'Siguiente ▶', 'Activo', 'Canción 1', 'ACTIVO', 'Borrar', 'Borrar Final', 'Nombre del cue nuevo', 'Guardar nuevo', 'Actualizar activo', 'Sobrescribe el cue activo con el estado actual']) {
      expect(cues, text).toContain(text);
    }
  });
});

describe('WS-311 · nombre accesible de los botones de cue en es', () => {
  it('TopBar y LiveScreen pintan exactamente «Cue anterior» y «Cue siguiente»', () => {
    const s = screens();
    for (const html of [s.topBar, s.live]) {
      expect(html).toContain('aria-label="Cue anterior"');
      expect(html).toContain('aria-label="Cue siguiente"');
    }
  });
});

const SPANISH = /\b(Cadena|Directo|Canal(?:es)?|Salida|Entrada|Siguiente|Anterior|Borrar|Guardar|Actualizar|Activo|Ahora|Cambios|Desconectar|Conectado|Sin |sin |Modo|Biblioteca|Ajustes|Más|Vistas|Modos|Nombre|Aún|Falta|Cargando|Inactivo|Toca|Para |de |del |la |el |los |las )/;

describe('WS-311 · pantallas en en y en qps-ploc', () => {
  it('en inglés no queda español en lo que se pinta (salvo los nombres de la sesión de ejemplo)', () => {
    setLanguage('en');
    const all = Object.values(screens()).flatMap(texts);
    const data = /Voz principal|Guitarra|Bus FX|Canción \d|Final|Bar La Ruta|EQ voz|Compresor|Reverb|Pro-Q|ACME|FabFilter|Remoto|Falta/;
    const leftovers = all.filter((x) => SPANISH.test(x) && !data.test(x));
    expect(leftovers).toEqual([]);
    // Del inglés sólo una comprobación exacta; del resto, que la clave exista en `en` y difiera del `es`.
    expect(all).toContain('Channel 1: Voz principal');
    for (const key of ['remote.mode.live', 'remote.cue.prev', 'remote.cue.next', 'remote.live.now', 'remote.cues.delete', 'remote.cues.saveNew', 'remote.cues.updateActive']) {
      expect(CATALOGS.en[key], key).toBeTruthy();
      expect(CATALOGS.en[key], key).not.toBe(CATALOGS.es[key]);
      expect(all, key).toContain(CATALOGS.en[key]);
    }
  });
  it('en qps-ploc los textos del catálogo salen entre ⟦ ⟧ y con acentos', () => {
    setLanguage('qps-ploc');
    const all = Object.values(screens()).flatMap(texts);
    expect(all).toEqual(expect.arrayContaining(['⟦Díréctó~~~⟧', '⟦Cúé ántéríór~~~~⟧'].filter((x) => all.includes(x))));
    expect(all.filter((x) => x.startsWith('⟦')).length).toBeGreaterThan(40);
    expect(all.some((x) => x.includes('⟦Cánál 1: Voz principal'))).toBe(true);
  });
});
