<script module lang="ts">
  export type Tab = 'rack' | 'chain' | 'library' | 'snapshots' | 'settings' | 'live' | 'channels' | 'mapping' | 'more';
</script>

<script lang="ts">
  // Barra superior v2 (WS-091): «BacklineDSP» y el show a la izquierda; al centro el snapshot activo
  // con su color, «sig.: …» y el chip de cambios entre ◀ ▶; a la derecha el estado «48 kHz · 64 · CPU 23 %» con xruns, SHOW y
  // PÁNICO. La navegación vive en la barra inferior. Con poco ancho se recorta por orden: nombre del show, estado, «sig.: …»;
  // SHOW y PÁNICO nunca ceden sitio. SHOW: activarlo es un toque; salir pide mantener pulsado o tocar dos veces. SHOW
  // aquí sólo conmuta con `show.set` como el escritorio (el remoto sí puede activarlo).
  import { formatMsValue } from '../lib/format';
  import { panicButtonStatus, panicElapsedMs } from '../lib/panic';
  import { cutsSheetAllowed } from '../lib/liveControls';
  import { snapshotBlockParts, topBarParts, type TopBarLevel } from '../lib/bars';
  import { counterAccessibleName, counterLook, counterText, counterVisible, lastAgeMs } from '../lib/cuts';
  import { audioStatusText, neighbourSnapshot } from '../lib/projection';
  import { soloChip } from '../lib/listen';
  import { changesText, diffSnapshotCount } from '../lib/snapshotDiff';
  import type { Model, RemoteStore } from '../lib/store';
  import Icon from './Icon.svelte';

  interface Props {
    model: Model;
    store: RemoteStore;
    ontab: (tab: Tab) => void;
    onexit: () => void;
    /** Nivel de recorte según el ancho (`lib/bars.ts`). */
    level?: TopBarLevel;
    /** Teléfono (menos de 600 px): SHOW sólo con icono (con rótulo si está activo), PÁNICO más estrecho y sin ◀ ▶. */
    compact?: boolean;
    /** Ancho de la ventana, para decidir si el nombre del snapshot cabe. */
    width?: number;
    /** Vista actual: en Directo el contador de cortes no abre la hoja (WS-179). */
    tab?: Tab;
    /** Hoja de cortes abierta (la pinta App.svelte dentro del contenido, no aquí). */
    cutsOpen?: boolean;
    ontogglecuts?: () => void;
  }

  let { model, store, ontab, onexit, level = 0, compact = false, width = 1280, tab = 'rack', cutsOpen = false, ontogglecuts = () => {} }: Props = $props();
  const parts = $derived(topBarParts(level));
  const snapParts = $derived(snapshotBlockParts(compact ? 0 : width));

  const HOLD_MS = 700;
  let holding = $state(false);
  let holdTimer: ReturnType<typeof setTimeout> | null = null;

  const show = $derived(model.rack.showLocked);

  // Botón de pánico (WS-050): un toque lo activa, también en SHOW; apagarlo exige tocar dos veces (evita desactivarlo por
  // error). Con él activo cuenta "activo · N s" con el reloj del motor (pong) más el tiempo local desde ese pong.
  const panic = $derived(model.rack.panic);
  // Un solo estado de armado para este botón y el de Directo: vive en el store (WS-179 F7). Sin enlace el botón lo marca.
  const linked = $derived(model.status === 'connected');
  let nowMs = $state(store.now());
  const elapsed = $derived(panicElapsedMs(panic.on, panic.sinceMs, model.panicClock, nowMs));
  const panicStatus = $derived(panicButtonStatus(panic.on, elapsed, linked));

  // Un solo reloj de 1 s para «activo · N s» del pánico y para el aspecto del contador de cortes (60 s).
  $effect(() => {
    nowMs = store.now();
    const timer = setInterval(() => (nowMs = store.now()), 1000);
    return () => clearInterval(timer);
  });

  const connection = $derived.by(() => {
    switch (model.status) {
      case 'connected':
        return { icon: '●', text: model.latencyMs === null ? 'Conectado' : `Conectado · ${formatMsValue(model.latencyMs)}`, tone: 'ok' };
      case 'reconnecting':
        return { icon: '◌', text: 'Reconectando, el audio sigue', tone: 'warn' };
      case 'limit':
        return { icon: '▲', text: 'Sólo 1 remoto en Free', tone: 'warn' };
      case 'rejected':
        return { icon: '✕', text: 'Rechazado', tone: 'danger' };
      case 'connecting':
        return { icon: '◌', text: 'Conectando…', tone: 'warn' };
      default:
        return { icon: '○', text: 'Sin conexión', tone: 'muted' };
    }
  });

  function startHold() {
    if (!show) return;
    holding = true;
    holdTimer = setTimeout(() => {
      holding = false;
      holdTimer = null;
      store.setShowMode(false);
    }, HOLD_MS);
  }

  function cancelHold() {
    holding = false;
    if (holdTimer) clearTimeout(holdTimer);
    holdTimer = null;
  }

  function showClick() {
    if (!show) {
      store.setShowMode(true);
    } else {
      store.toast('info', 'Para salir del modo SHOW mantén pulsado el botón o tócalo dos veces.');
    }
  }

  const rack = $derived(model.rack);
  const activeIndex = $derived(rack.snapshots.findIndex((snapshot) => snapshot.active));
  const activeSnapshot = $derived(activeIndex >= 0 ? rack.snapshots[activeIndex] : null);
  const nextId = $derived(neighbourSnapshot(rack.snapshots, 1));
  const nextSnapshot = $derived(rack.snapshots.find((snapshot) => snapshot.id === nextId && !snapshot.active) ?? null);
  const nextChanges = $derived(nextSnapshot ? changesText(diffSnapshotCount(model.doc, nextSnapshot.id).total) : '');
  const statusText = $derived(audioStatusText(rack.audio));
  const xruns = $derived(rack.audio?.xruns ?? 0);

  // WS-252 (c): indicador de solo. «ESCUCHA · Voz» (ámbar) si el solo suena por la escucha; «SOLO EN LA PA · Voz» (rojo) si
  // suena en la PA. Tocarlo quita todos los solos. No se recorta con el ancho (cede antes el nombre del show). La salida de
  // la escucha no se elige desde el remoto.
  const solo = $derived(soloChip(rack.listen, rack.channels));
  function clearSolos() {
    for (const id of solo.channels) void store.setChannelSolo(id, false);
  }

  // WS-153 (c): contador de cortes de audio. Es un botón: abre la hoja de cortes. Tres aspectos (cero, antiguo, reciente);
  // «reciente» = el último corte hace menos de 60 s (con el reloj del motor), y a los 60 s pierde el relleno.
  const cutsClickable = $derived(cutsSheetAllowed(tab));
  const cuts = $derived(rack.audio?.cuts ?? null);
  const cutsShown = $derived(cuts !== null && counterVisible(rack.audio?.state, xruns));
  const cutsLook = $derived(cuts ? counterLook(cuts, lastAgeMs(cuts, nowMs, model.panicClock)) : 'zero');
</script>

<header class="bar" class:narrow={compact}>
  <div class="left">
    {#if parts.brand}<strong class="brand" aria-label="BacklineDSP">BACKLINE<span class="dim" aria-hidden="true">DSP</span></strong>{/if}
    {#if parts.showName}<span class="show-name muted">{rack.sessionName || 'Sin sesión'}</span>{/if}
    {#if rack.dirty}<span class="badge" title="Cambios sin guardar en el motor" aria-label="Cambios sin guardar">{width < 1100 ? '●' : 'sin guardar'}</span>{/if}
    <!-- Una sola señal de SHOW: el botón resaltado con su rótulo (también en el teléfono cuando está activo; WS-141). -->
  </div>

  <div class="center">
    <button class="step" aria-label="Cue anterior" hidden={compact} onclick={() => store.stepSnapshot(-1)}><Icon name="chevronLeft" /></button>
    <button class="snap" aria-label="Cues" onclick={() => ontab('snapshots')}>
      <span class="swatch" style:background={activeSnapshot?.color ?? 'var(--line-strong)'} aria-hidden="true"></span>
      <span class="snap-text">
        <strong class="snap-name">
          {#if activeSnapshot}
            <span class="snap-number">{activeIndex + 1}</span>{#if snapParts.name}<span class="snap-title">{' · ' + activeSnapshot.name}</span>{/if}
          {:else}
            <span class="snap-title">{snapParts.name ? 'Sin cue' : '–'}</span>
          {/if}
        </strong>
        {#if nextSnapshot && parts.next}
          <span class="caption next">sig.: {nextSnapshot.name}{nextChanges ? ` · ${nextChanges}` : ''}</span>
        {/if}
      </span>
    </button>
    <button class="step" aria-label="Cue siguiente" hidden={compact} onclick={() => store.stepSnapshot(1)}><Icon name="chevronRight" /></button>
  </div>

  <div class="right">
    {#if solo.visible}
      <button class="solo-chip" class:listen={solo.onListen} class:pa={!solo.onListen} aria-label={solo.accessibleName} onclick={clearSolos}>
        <Icon name={solo.onListen ? 'headphones' : 'warning'} size={16} />{solo.text}
      </button>
    {/if}
    {#if statusText && parts.status}<span class="caption audio">{statusText}</span>{/if}
    {#if cutsShown}
      {#if cutsClickable}
        <button
          class="cuts {cutsLook}"
          aria-expanded={cutsOpen}
          aria-label={counterAccessibleName(xruns, cutsOpen)}
          onclick={ontogglecuts}
        >
          <Icon name={cutsLook === 'zero' ? 'check' : 'warning'} size={16} />{counterText(xruns)}
        </button>
      {:else}
        <!-- En Directo el contador es sólo un dato: la hoja taparía el disparo, «‹ ›» y el PÁNICO (WS-179). -->
        <span class="cuts {cutsLook} static" role="status" aria-label={counterAccessibleName(xruns, false)}>
          <Icon name={cutsLook === 'zero' ? 'check' : 'warning'} size={16} />{counterText(xruns)}
        </span>
      {/if}
    {/if}
    <span class="status {connection.tone}" role="status">
      <span aria-hidden="true">{connection.icon}</span>
      {#if parts.status}<span class="status-text">{connection.text}</span>{/if}
    </span>
    <button
      class="show"
      class:on={show}
      class:holding
      aria-pressed={show}
      aria-label={show ? 'Modo SHOW activo: mantén pulsado para salir' : 'Activar modo SHOW'}
      onclick={showClick}
      ondblclick={() => show && store.setShowMode(false)}
      onpointerdown={startHold}
      onpointerup={cancelHold}
      onpointerleave={cancelHold}
      onpointercancel={cancelHold}
    >
      <Icon name="lock" size={20} />{#if !compact || show}SHOW{/if}
    </button>
    <button
      class="panic"
      class:on={panic.on}
      class:offline={!linked}
      aria-pressed={panic.on}
      aria-label={!linked
        ? `Pánico: sin conexión con el motor${panic.on ? ', último estado conocido activo' : ''}; no se puede enviar`
        : panic.on
          ? `Pánico activo${elapsed === null ? '' : ', ' + panicStatus}: toca dos veces para desactivar`
          : 'Activar pánico: bypass global de todos los plugins'}
      onclick={() => store.panicTap()}
    >
      <span class="panic-title">PÁNICO</span>
      {#if panicStatus}<span class="panic-status">{panicStatus}</span>{/if}
    </button>
    <button class="exit" onclick={onexit} aria-label="Desconectar y olvidar el token"><Icon name="close" /></button>
  </div>
</header>

<style>
  .bar {
    flex: 0 0 auto;
    display: flex;
    align-items: center;
    gap: var(--space);
    height: calc(var(--ctl) + 2 * var(--bar-pad));
    padding: 0 var(--bar-pad);
    background: var(--surface);
    border-bottom: 1px solid var(--line);
    overflow: hidden;
  }

  .left,
  .right,
  .center {
    display: flex;
    align-items: center;
    gap: var(--space);
    min-width: 0;
  }

  .left {
    flex: 0 1 auto;
  }

  .center {
    flex: 1 1 0;
    justify-content: center;
  }

  .right {
    flex: 0 0 auto;
  }

  /* WS-230 (d): «BACKLINE» con el texto normal y «DSP» atenuado (fg-3), sin espacio entre ambos, como en el escritorio. */
  .brand .dim {
    color: var(--fg-3);
  }
  .show-name {
    max-width: 14ch;
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
  }

  .step {
    flex: 0 0 auto;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    width: var(--ctl);
    padding: 0;
  }

  .snap {
    flex: 0 1 auto;
    /* Nunca más estrecho que un objetivo táctil con su número (hallazgo e-06: 27 px en la tablet con SHOW). */
    min-width: calc(var(--ctl) + 12px);
    display: flex;
    align-items: center;
    gap: 8px;
    padding: 0 10px;
    text-align: left;
    background: var(--surface-2);
  }

  .swatch {
    flex: 0 0 6px;
    width: 6px;
    height: calc(var(--ctl) - 16px);
    border-radius: var(--radius);
  }

  .snap-text {
    display: flex;
    flex-direction: column;
    min-width: 0;
  }

  .snap-name {
    display: flex;
    min-width: 0;
    max-width: 32ch;
    white-space: pre;
  }

  .snap-number {
    flex: 0 0 auto;
  }

  .snap-title {
    min-width: 0;
    overflow: hidden;
    text-overflow: ellipsis;
  }

  .next {
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
    max-width: 32ch;
  }

  .audio {
    color: var(--fg-2);
    white-space: nowrap;
  }

  /* Contador de cortes de audio: botón de al menos 88 px y el alto de un control. Sin parpadeo ni animación. */
  .cuts {
    display: inline-flex;
    align-items: center;
    justify-content: center;
    gap: 4px;
    min-width: 88px;
    font-size: var(--em-body);
    white-space: nowrap;
    background: transparent;
    border-color: transparent;
  }

  .cuts.static {
    min-width: 0;
    padding: 0 var(--space);
  }

  .cuts.zero {
    color: var(--fg-3);
  }

  .cuts.zero :global(svg) {
    color: var(--ok-text);
  }

  .cuts.old {
    color: var(--danger-text);
  }

  .cuts.recent {
    background: var(--danger-fill);
    color: var(--on-danger);
    border-color: var(--danger-fill);
    font-weight: 600;
  }

  /* WS-252 (c): indicador de solo. Botón del alto de un control; el estado va en el icono y en las palabras, no sólo en el color. */
  .solo-chip {
    display: inline-flex;
    align-items: center;
    justify-content: center;
    gap: 4px;
    flex: 0 0 auto;
    min-width: 88px;
    font-size: var(--em-body);
    font-weight: 600;
    white-space: nowrap;
  }

  .solo-chip.listen {
    background: var(--accent);
    color: var(--on-accent);
    border-color: var(--accent);
  }

  .solo-chip.pa {
    background: var(--danger-fill);
    color: var(--on-danger);
    border-color: var(--danger-fill);
  }

  .status {
    font-size: var(--em-caption);
    white-space: nowrap;
  }

  .status.ok {
    color: var(--ok-text);
  }

  .status.warn {
    color: var(--accent-text);
  }

  .status.danger {
    color: var(--danger-text);
  }

  .status.muted {
    color: var(--fg-2);
  }

  .show {
    display: inline-flex;
    align-items: center;
    gap: 4px;
    background: var(--surface-3);
  }

  .show.on {
    background: var(--lock);
    color: var(--on-lock);
    border-color: var(--lock);
    font-weight: 600;
  }

  .show.holding {
    background: linear-gradient(90deg, var(--danger-fill) 0%, var(--danger-fill) 100%) no-repeat, var(--lock);
    background-size: 0% 100%, 100% 100%;
    animation: hold 700ms linear forwards;
  }

  @keyframes hold {
    to {
      background-size: 100% 100%, 100% 100%;
    }
  }

  /* PÁNICO: dangerFill + onDanger siempre visible; encendido invierte los colores y el texto cambia a "activo". */
  .panic {
    display: inline-flex;
    flex-direction: column;
    align-items: center;
    justify-content: center;
    min-width: max(calc(3 * var(--ctl)), 10ch);
    line-height: 1.15;
    font-weight: 700;
    background: var(--danger-fill);
    color: var(--on-danger);
    border: 2px solid var(--danger-fill);
  }

  .panic.on {
    background: var(--on-danger);
    color: var(--danger-fill);
    border-width: 3px;
  }

  /* Sin enlace el estado puede estar desfasado: borde discontinuo y rótulo «SIN CONEXIÓN» (no sólo el color). */
  .panic.offline {
    border-style: dashed;
  }

  .panic-status {
    font-size: var(--em-caption);
    font-weight: 600;
  }

  /* Teléfono: SHOW sólo con icono y PÁNICO más estrecho; ◀ ▶ viven en la pestaña Snapshots. */
  .narrow .panic {
    min-width: 0;
    padding: 0 var(--space);
  }

  .step[hidden] {
    display: none;
  }

  .exit {
    padding: 0;
    display: inline-flex;
    align-items: center;
    justify-content: center;
  }
</style>
