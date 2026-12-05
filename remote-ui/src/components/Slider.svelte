<script lang="ts">
  // Deslizador grande (>= 56 px de alto) para parámetros y trim, con eventos de puntero: captura el dedo al tocar, no
  // deja que la página se desplace mientras se arrastra (touch-action: none) y marca el inicio y el final del gesto
  // para que el motor sepa quién arrastra. WS-277 (c): SÓLO el pulgar agarra (zona de agarre invisible de al menos el
  // tamaño táctil, centrada en él) y se arrastra sin salto; un toque en la pista no hace nada ni manda nada. El agarre
  // pertenece al dedo (`pointerId`) que lo abrió y se cierra con `pointerup`, `pointercancel`, `lostpointercapture`, al
  // desactivarse o al desmontarse; si la geometría cambia o la página se desplaza a mitad del arrastre, no hay salto (la
  // lógica, en `lib/sliderGesture.ts`). Mientras se arrastra se ve el valor local y al soltar vuelve a pintarse lo que
  // confirma el motor. El teclado (flechas, Inicio, Fin) funciona igual para quien no use el dedo.
  import { onDestroy, untrack } from 'svelte';
  import { fractionOf, thumbCenter, valueAfterKey } from '../lib/slider';
  import {
    admitPointer,
    beginGesture,
    closeGesture,
    dragGesture,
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
    disabled?: boolean;
    onchange?: (value: number) => void;
    onstart?: () => void;
    onend?: (value: number) => void;
  }

  let { label, value, min = 0, max = 1, step = 0.001, disabled = false, onchange, onstart, onend }: Props = $props();

  const range = $derived({ min, max, step });

  let track: HTMLDivElement | undefined = $state();
  let dragging = $state(false);
  let local = $state(0);
  let trackWidth = $state(300);
  let gesture: SliderGesture | null = null;

  const shown = $derived(dragging ? local : value);
  const centerPx = $derived(thumbCenter(fractionOf(shown, range), trackWidth));

  function reading(event: PointerEvent): AxisReading {
    const rect = track?.getBoundingClientRect();
    return { pointer: event.clientX, origin: rect?.left ?? 0, length: rect?.width ?? trackWidth };
  }

  /** Tamaño táctil del remoto (`--hit`); 56 px si no se puede leer. */
  function hitSize(): number {
    const raw = track ? getComputedStyle(track).getPropertyValue('--hit') : '';
    return Number.parseFloat(raw) || 56;
  }

  /** Cierra el agarre (suelta, cancela, pierde la captura, se desactiva o se desmonta): una sola vez, con el valor final. */
  function close(kind: CloseKind, pointerId?: number) {
    const closed = closeGesture(gesture, kind, pointerId);
    gesture = closed.state;
    if (!closed.end) return;
    dragging = false;
    onend?.(local);
  }

  function down(event: PointerEvent) {
    if (disabled || !track || event.button > 0) return;
    const admit = admitPointer(gesture, event.pointerId, gesture !== null && track.hasPointerCapture(gesture.pointerId));
    if (admit === 'ignore') return; // otro dedo con el agarre ajeno aún abierto
    if (admit === 'accept-after-lost' && gesture) close('lostpointercapture', gesture.pointerId); // se cierra y este toque se atiende
    const begun = beginGesture(event.pointerId, reading(event), fractionOf(value, range), hitSize());
    if (!begun) return; // un toque en la pista no agarra nada: ni valor ni mensajes
    event.preventDefault();
    track.setPointerCapture(event.pointerId);
    trackWidth = track.getBoundingClientRect().width;
    gesture = begun;
    dragging = true;
    local = value;
    onstart?.(); // agarrar el pulgar no cambia el valor
  }

  function move(event: PointerEvent) {
    if (!gesture) return;
    const result = dragGesture(gesture, event.pointerId, reading(event), local, range);
    gesture = result.state;
    if (result.value === null || result.value === local) return; // otro dedo o puntero quieto: nada que mandar
    local = result.value;
    onchange?.(result.value);
  }

  $effect(() => {
    if (disabled) untrack(() => close('disabled'));
  });
  onDestroy(() => close('destroy'));

  function key(event: KeyboardEvent) {
    if (disabled) return;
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
  class="slider"
  class:disabled
  class:dragging
  bind:this={track}
  bind:clientWidth={trackWidth}
  role="slider"
  tabindex={disabled ? -1 : 0}
  aria-label={label}
  aria-valuemin={min}
  aria-valuemax={max}
  aria-valuenow={shown}
  aria-disabled={disabled}
  onpointerdown={down}
  onpointermove={move}
  onpointerup={(event) => close('pointerup', event.pointerId)}
  onpointercancel={(event) => close('pointercancel', event.pointerId)}
  onlostpointercapture={(event) => close('lostpointercapture', event.pointerId)}
  onkeydown={key}
>
  <div class="rail"></div>
  <div class="fill" style:width="{centerPx}px"></div>
  <div class="thumb" style:left="{centerPx}px"></div>
</div>

<style>
  .slider {
    position: relative;
    width: 100%;
    height: var(--hit);
    touch-action: none; /* el dedo arrastra el control sin mover la página (ni en horizontal ni en vertical) */
    user-select: none;
    -webkit-user-select: none;
    cursor: pointer;
  }

  .slider.disabled {
    opacity: 0.45;
    cursor: not-allowed;
  }

  .rail,
  .fill {
    position: absolute;
    left: 0;
    top: 50%;
    height: 12px;
    margin-top: -6px;
    border-radius: var(--radius);
  }

  .rail {
    width: 100%;
    background: var(--border);
  }

  .fill {
    background: var(--finish-fill);
    opacity: 0.55;
  }

  .slider.dragging .fill {
    background: var(--accent);
  }

  .thumb {
    position: absolute;
    top: 50%;
    width: 40px;
    height: 40px;
    margin: -20px 0 0 -20px;
    border-radius: var(--radius);
    border: 1px solid var(--line-strong);
    background: var(--surface-3);
    transition: transform var(--anim);
  }

  .thumb::after {
    content: '';
    position: absolute;
    top: 20%;
    bottom: 20%;
    left: 50%;
    width: 2px;
    margin-left: -1px;
    background: var(--fg);
  }

  .slider.dragging .thumb {
    border-color: var(--accent);
  }

  .slider.dragging .thumb::after {
    background: var(--accent);
  }

  .slider:focus-visible {
    outline: 3px solid var(--focus);
    outline-offset: 2px;
    border-radius: var(--radius);
  }
</style>
