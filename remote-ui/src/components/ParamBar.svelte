<script lang="ts">
  // Barra de parámetro del mini-panel: alto `ctl`, fondo `surface3`, nombre a la izquierda (caption, elipsis) y
  // valor a la derecha (Mono, el texto que manda el motor). Franja de 4 px `accent` en el borde inferior, nunca bajo el
  // texto. Arrastrar en horizontal es relativo; un toque sin arrastre no cambia nada, salvo en un interruptor o una lista
  // corta, que avanzan; el doble toque vuelve al valor por defecto. Manda `param.gesture` al empezar y al acabar y
  // `param.set` agrupado por el store. Los parámetros nunca se bloquean con SHOW.
  import { paramDisplayName, paramIsBipolar } from '../lib/cards';
  import {
    fillSpan,
    isDoubleTap,
    isDrag,
    isTapStepped,
    snapParamValue,
    valueAfterArrow,
    valueAfterDrag,
    valueAfterTap
  } from '../lib/paramControl';
  import { formatPercent } from '../lib/format';
  import { paramValueText, type ParamView } from '../lib/projection';

  interface Props {
    param: ParamView;
    /** El plugin no está listo: «—», sin relleno y desactivada. */
    unavailable?: boolean;
    /** Otro cliente o el propio plugin lo está moviendo. */
    busyText?: string;
    onstart: () => void;
    onchange: (value: number) => void;
    onend: (value: number) => void;
  }

  let { param, unavailable = false, busyText = '', onstart, onchange, onend }: Props = $props();

  let bar: HTMLDivElement | undefined = $state();
  let dragging = $state(false);
  let local = $state(0);
  let pointerId: number | null = null;
  let startX = 0;
  let startValue = 0;
  let began = false;
  let lastTapAt: number | null = null;
  const touches = new Set<number>();

  const shown = $derived(dragging ? local : param.value);
  const span = $derived(fillSpan(shown, paramIsBipolar(param)));
  const text = $derived(unavailable ? '—' : dragging && param.text === '' ? formatPercent(Math.round(local * 100) / 100) : paramValueText({ ...param, value: shown }));

  function down(event: PointerEvent) {
    if (unavailable || param.readOnly || event.button > 0 || !bar) return;
    touches.add(event.pointerId);
    if (pointerId !== null) return; // un segundo dedo: sólo activa el modo fino
    event.preventDefault();
    bar.setPointerCapture(event.pointerId);
    pointerId = event.pointerId;
    startX = event.clientX;
    startValue = param.value;
    began = false;
    local = param.value;
    dragging = true;
  }

  function move(event: PointerEvent) {
    if (!dragging || event.pointerId !== pointerId || !bar) return;
    const dx = event.clientX - startX;
    if (!began) {
      if (!isDrag(dx)) return; // todavía es un toque
      began = true;
      onstart();
    }
    const fine = event.shiftKey || touches.size > 1;
    const next = valueAfterDrag(startValue, dx, bar.getBoundingClientRect().width, fine, param.steps);
    if (next === local) return;
    local = next;
    onchange(next);
  }

  function up(event: PointerEvent) {
    touches.delete(event.pointerId);
    if (!dragging || event.pointerId !== pointerId) return;
    pointerId = null;
    dragging = false;
    if (began) {
      lastTapAt = null;
      onend(local);
      return;
    }
    // Toque sin arrastre.
    const now = performance.now();
    if (isDoubleTap(lastTapAt, now)) {
      lastTapAt = null;
      commit(snapParamValue(param.defaultValue, param.steps));
      return;
    }
    lastTapAt = now;
    if (isTapStepped(param.steps)) commit(valueAfterTap(param.value, param.steps));
  }

  function cancel(event: PointerEvent) {
    touches.delete(event.pointerId);
    if (event.pointerId !== pointerId) return;
    pointerId = null;
    dragging = false;
    if (began) onend(local);
  }

  function commit(value: number) {
    onstart();
    onchange(value);
    onend(value);
  }

  function key(event: KeyboardEvent) {
    if (unavailable || param.readOnly) return;
    const next = valueAfterArrow(event.key, param.value, param.steps, event.shiftKey);
    if (next === null) return;
    event.preventDefault();
    if (next !== param.value) commit(next);
  }
</script>

<div
  class="param"
  class:dragging
  class:off={unavailable}
  bind:this={bar}
  role="slider"
  tabindex={unavailable ? -1 : 0}
  aria-label={paramDisplayName(param.name)}
  aria-valuemin={0}
  aria-valuemax={1}
  aria-valuenow={shown}
  aria-valuetext={text}
  aria-disabled={unavailable || param.readOnly}
  title={busyText || undefined}
  onpointerdown={down}
  onpointermove={move}
  onpointerup={up}
  onpointercancel={cancel}
  onkeydown={key}
>
  <span class="name">{paramDisplayName(param.name)}</span>
  <span class="value mono">{text}</span>
  {#if !unavailable}
    <span class="fill" style:left="{span.from * 100}%" style:width="{(span.to - span.from) * 100}%"></span>
  {/if}
  {#if busyText}<span class="busy" aria-hidden="true"></span>{/if}
</div>

<style>
  .param {
    position: relative;
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 6px;
    height: var(--ctl);
    min-width: 0;
    padding: 0 10px;
    overflow: hidden;
    background: var(--surface-3);
    border-radius: var(--radius);
    border: 2px solid transparent;
    touch-action: none;
    user-select: none;
    -webkit-user-select: none;
    cursor: ew-resize;
  }

  .param.dragging {
    border-color: var(--accent);
  }

  .param.off {
    cursor: default;
  }

  .name {
    min-width: 0;
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
    font-size: var(--em-caption);
    color: var(--fg-2);
  }

  .value {
    flex: 0 0 auto;
    font-size: var(--em-value-small);
    color: var(--fg);
  }

  .fill {
    position: absolute;
    bottom: 0;
    height: 4px;
    background: var(--finish-fill);
  }

  .param.dragging .fill {
    background: var(--accent);
  }

  /* Alguien más lo mueve: marca de borde discontinuo, sin depender sólo del color. */
  .busy {
    position: absolute;
    inset: 0;
    border: 2px dashed var(--lock);
    border-radius: var(--radius);
    pointer-events: none;
  }
</style>
