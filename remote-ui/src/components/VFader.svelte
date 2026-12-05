<script lang="ts">
  // Fader vertical del canal (trim, −60 a +6 dB). Zona de agarre de `ctl` de ancho y carril de 12 px. Eventos de puntero con
  // captura y `touch-action: none`: el dedo arrastra el fader sin mover la página. WS-277 (c): SÓLO el pulgar agarra (zona
  // de agarre invisible de al menos el tamaño táctil, centrada en él) y se arrastra sin salto; un toque en el carril no
  // hace nada ni manda nada. Un doble toque SOBRE EL PULGAR lo lleva a 0 dB. El agarre pertenece al dedo (`pointerId`) que
  // lo abrió y se cierra con `pointerup`, `pointercancel`, `lostpointercapture` o al desmontarse; si la geometría cambia o
  // la página se desplaza a mitad del arrastre, no hay salto. Las flechas, Inicio y Fin funcionan igual para quien no use
  // el dedo. Reutiliza `lib/slider.ts` y `lib/sliderGesture.ts` con la posición medida desde abajo.
  import { onDestroy } from 'svelte';
  import { fractionOf, thumbCenter, valueAfterKey } from '../lib/slider';
  import {
    admitPointer,
    beginGesture,
    closeGesture,
    dragGesture,
    releaseOutcome,
    tapSequenceAfterDown,
    type AxisReading,
    type CloseKind,
    type SliderGesture
  } from '../lib/sliderGesture';

  interface Props {
    label: string;
    value: number;
    min?: number;
    max?: number;
    step?: number;
    /** Valor al que vuelve el doble toque. */
    reset?: number;
    onchange?: (value: number) => void;
    onstart?: () => void;
    onend?: (value: number) => void;
  }

  let { label, value, min = -60, max = 6, step = 0.1, reset = 0, onchange, onstart, onend }: Props = $props();

  const range = $derived({ min, max, step });

  let track: HTMLDivElement | undefined = $state();
  let dragging = $state(false);
  let local = $state(0);
  let trackHeight = $state(200);
  let gesture: SliderGesture | null = null;
  let startValue = 0;
  let lastTapAt: number | null = null;
  let moved = false;

  const shown = $derived(dragging ? local : value);
  const centerPx = $derived(thumbCenter(fractionOf(shown, range), trackHeight));
  const zeroPx = $derived(thumbCenter(fractionOf(0, range), trackHeight));

  /** Posición medida desde abajo (el valor crece hacia arriba), para reutilizar la matemática horizontal. */
  function reading(event: PointerEvent): AxisReading {
    const rect = track?.getBoundingClientRect();
    return { pointer: -event.clientY, origin: -(rect?.bottom ?? 0), length: rect?.height ?? trackHeight };
  }

  /** Tamaño táctil del remoto (`--hit`); 56 px si no se puede leer. */
  function hitSize(): number {
    const raw = track ? getComputedStyle(track).getPropertyValue('--hit') : '';
    return Number.parseFloat(raw) || 56;
  }

  /** Cierra el agarre sin doble toque (cancelación, pérdida de captura, desmontaje): una sola vez, con el valor final. */
  function close(kind: CloseKind, pointerId?: number) {
    const closed = closeGesture(gesture, kind, pointerId);
    gesture = closed.state;
    if (!closed.end) return;
    dragging = false;
    lastTapAt = releaseOutcome(moved, lastTapAt, 0, true).lastTapAt; // una cancelación no cuenta para el doble toque
    onend?.(local);
  }

  function down(event: PointerEvent) {
    if (!track || event.button > 0) return;
    const admit = admitPointer(gesture, event.pointerId, gesture !== null && track.hasPointerCapture(gesture.pointerId));
    if (admit === 'ignore') return; // otro dedo con el agarre ajeno aún abierto
    if (admit === 'accept-after-lost' && gesture) close('lostpointercapture', gesture.pointerId); // se cierra y este toque se atiende
    const begun = beginGesture(event.pointerId, reading(event), fractionOf(value, range), hitSize());
    lastTapAt = tapSequenceAfterDown(begun !== null, lastTapAt); // un toque en el carril rompe la secuencia del doble toque
    if (!begun) return;
    event.preventDefault();
    track.setPointerCapture(event.pointerId);
    trackHeight = track.getBoundingClientRect().height;
    gesture = begun;
    dragging = true;
    moved = false;
    startValue = value;
    local = value;
    onstart?.(); // agarrar el pulgar no cambia el valor
  }

  function move(event: PointerEvent) {
    if (!gesture) return;
    const result = dragGesture(gesture, event.pointerId, reading(event), local, range);
    gesture = result.state;
    if (result.value === null || result.value === local) return; // otro dedo o puntero quieto: nada que mandar
    if (result.value !== startValue) moved = true;
    local = result.value;
    onchange?.(result.value);
  }

  function up(event: PointerEvent) {
    const closed = closeGesture(gesture, 'pointerup', event.pointerId);
    gesture = closed.state;
    if (!closed.end) return;
    dragging = false;
    const outcome = releaseOutcome(moved, lastTapAt, performance.now());
    lastTapAt = outcome.lastTapAt;
    if (outcome.action === 'reset') {
      onchange?.(reset);
      onend?.(reset);
      return;
    }
    onend?.(local);
  }

  onDestroy(() => close('destroy'));

  function key(event: KeyboardEvent) {
    const next = valueAfterKey(event.key, value, range);
    if (next === null) return;
    event.preventDefault();
    if (next === value) return;
    onstart?.();
    onchange?.(next);
    onend?.(next);
  }
</script>

<div
  class="fader"
  class:dragging
  bind:this={track}
  bind:clientHeight={trackHeight}
  role="slider"
  tabindex="0"
  aria-label={label}
  aria-orientation="vertical"
  aria-valuemin={min}
  aria-valuemax={max}
  aria-valuenow={shown}
  onpointerdown={down}
  onpointermove={move}
  onpointerup={up}
  onpointercancel={(event) => close('pointercancel', event.pointerId)}
  onlostpointercapture={(event) => close('lostpointercapture', event.pointerId)}
  onkeydown={key}
>
  <div class="rail"></div>
  <div class="fill" style:height="{centerPx}px"></div>
  <div class="zero" style:bottom="{zeroPx}px"></div>
  <div class="thumb" style:bottom="{centerPx}px"></div>
</div>

<style>
  .fader {
    position: relative;
    width: var(--ctl);
    height: 100%;
    flex: 0 0 auto;
    touch-action: none;
    user-select: none;
    -webkit-user-select: none;
    cursor: pointer;
  }

  .rail,
  .fill {
    position: absolute;
    left: 50%;
    width: 12px;
    margin-left: -6px;
    border-radius: var(--radius);
  }

  .rail {
    top: 0;
    bottom: 0;
    background: var(--meter-track);
    border: 1px solid var(--line-strong);
  }

  .fill {
    bottom: 0;
    background: var(--finish-fill);
    opacity: 0.6;
  }

  .fader.dragging .fill {
    background: var(--accent);
  }

  .zero {
    position: absolute;
    left: 6px;
    right: 6px;
    height: 2px;
    margin-bottom: -1px;
    background: var(--fg-3);
  }

  .thumb {
    position: absolute;
    left: 50%;
    width: 40px;
    height: 40px;
    margin: 0 0 -20px -20px;
    border-radius: var(--radius);
    border: 1px solid var(--line-strong);
    background: var(--surface-3);
    transition: transform var(--anim);
  }

  /* La raya del tirador: la lectura exacta del valor, como el tirador del escritorio. */
  .thumb::after {
    content: '';
    position: absolute;
    left: 20%;
    right: 20%;
    top: 50%;
    height: 2px;
    margin-top: -1px;
    background: var(--fg);
  }

  .fader.dragging .thumb {
    border-color: var(--accent);
  }

  .fader.dragging .thumb::after {
    background: var(--accent);
  }

  .fader:focus-visible {
    outline: 3px solid var(--focus);
    outline-offset: 2px;
    border-radius: var(--radius);
  }
</style>
