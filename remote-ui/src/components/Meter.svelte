<script lang="ts">
  // Medidor vertical: pozo `meterTrack` con las zonas de MeterScale (verde, ámbar desde
  // −12 dB, rojo desde 0 dBFS), pico retenido 1,5 s y lámpara de clip encendida 2 s (un toque la apaga). Lee del bus de
  // medidores, no del estado: un nivel nuevo repinta sólo este componente, y como mucho una vez por fotograma.
  import { onDestroy } from 'svelte';
  import { t } from '../lib/i18n';
  import {
    METER_AMBER_FROM_DB,
    METER_MIN_DB,
    METER_RED_FROM_DB,
    PeakHold,
    dbToFraction,
    peakDb,
    type MeterBus,
    type MeterLine,
    type MetersFrame
  } from '../lib/meters';

  interface Props {
    bus: MeterBus;
    /** Qué líneas de la trama miden este medidor. */
    pick: (frame: MetersFrame) => MeterLine[] | undefined;
    label: string;
    width: number;
    showClip?: boolean;
  }

  let { bus, pick, label, width, showClip = true }: Props = $props();

  let level = $state(METER_MIN_DB);
  let held = $state(METER_MIN_DB);
  let clip = $state(false);
  const hold = new PeakHold();
  let raf = 0;
  let latest = METER_MIN_DB;

  function flush() {
    raf = 0;
    const now = performance.now();
    hold.update(latest, now);
    level = latest;
    held = hold.peakDb;
    clip = hold.clip(now);
  }

  $effect(() => {
    const off = bus.subscribe((frame) => {
      latest = peakDb(pick(frame));
      if (!raf) raf = requestAnimationFrame(flush);
    });
    return off;
  });

  onDestroy(() => {
    if (raf) cancelAnimationFrame(raf);
  });

  const amberAt = dbToFraction(METER_AMBER_FROM_DB) * 100;
  const redAt = dbToFraction(METER_RED_FROM_DB) * 100;
</script>

<!-- Un toque en cualquier punto del medidor apaga el clip: la lámpara sola sería un objetivo demasiado pequeño. -->
<div
  class="meter"
  style:width="{width}px"
  role="meter"
  tabindex="-1"
  aria-label={clip ? t('remote.meter.clip.a11y', { label }) : label}
  aria-valuemin={METER_MIN_DB}
  aria-valuemax={6}
  aria-valuenow={Math.round(level)}
  onpointerdown={() => {
    hold.clearClip();
    clip = false;
  }}
>
  {#if showClip}
    <div class="clip" class:on={clip} aria-hidden="true">{clip ? t('remote.meter.clip') : ''}</div>
  {/if}
  <div
    class="well"
    style:--amber="{amberAt}%"
    style:--red="{redAt}%"
  >
    <div class="cover" style:transform="scaleY({1 - dbToFraction(level)})"></div>
    <div class="peak" style:bottom="{dbToFraction(held) * 100}%"></div>
  </div>
</div>

<style>
  .meter {
    display: flex;
    flex-direction: column;
    gap: 4px;
    height: 100%;
    min-height: 0;
  }

  .clip {
    flex: 0 0 auto;
    height: 20px;
    display: flex;
    align-items: center;
    justify-content: center;
    border-radius: var(--radius);
    border: 1px solid var(--line-strong);
    background: var(--meter-track);
    color: var(--on-danger);
    font-size: 9px;
    font-weight: 600;
    line-height: 1;
  }

  .clip.on {
    background: var(--danger);
    border-color: var(--danger);
  }

  .well {
    position: relative;
    flex: 1 1 auto;
    min-height: 0;
    overflow: hidden;
    border-radius: var(--radius);
    background: linear-gradient(
      to top,
      var(--ok) 0,
      var(--ok) var(--amber),
      var(--meter-warn) var(--amber),
      var(--meter-warn) var(--red),
      var(--danger) var(--red),
      var(--danger) 100%
    );
  }

  .cover {
    position: absolute;
    inset: 0;
    background: var(--meter-track);
    transform-origin: top;
  }

  /* Medidor segmentado (Estudio y Consola): rejilla del color del pozo sobre las zonas; `none` en los demás temas. */
  .well::after {
    content: '';
    position: absolute;
    inset: 0;
    background-image: var(--finish-meter-grid);
    pointer-events: none;
  }

  .peak {
    position: absolute;
    left: 0;
    right: 0;
    height: 2px;
    background: var(--fg);
  }
</style>
