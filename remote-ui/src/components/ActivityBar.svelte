<script lang="ts">
  // Barra de actividad de 3 px en el borde inferior de la caja de la tarjeta: el pico de salida del plugin
  // (`meters`, punto `plugin`), de −60 a 0 dBFS. Sobre el glifo es tinta #111 al 80 %; sobre la miniatura, `ok` con una
  // banda `meterTrack` debajo. Desde 0 dBFS se pinta en `danger` durante 2 s. Lee del bus de medidores, no del estado.
  import { CLIP_HOLD_MS, METER_MIN_DB, dbToFraction, peakDb, type MeterBus } from '../lib/meters';

  interface Props {
    bus: MeterBus;
    pluginId: string;
    /** La caja lleva miniatura (no glifo). */
    onthumb: boolean;
  }

  let { bus, pluginId, onthumb }: Props = $props();

  let level = $state(METER_MIN_DB);
  let clip = $state(false);
  let clipTimer: ReturnType<typeof setTimeout> | null = null;
  let raf = 0;
  let latest = METER_MIN_DB;

  function flush() {
    raf = 0;
    level = latest;
    if (latest >= 0) {
      clip = true;
      if (clipTimer) clearTimeout(clipTimer);
      clipTimer = setTimeout(() => (clip = false), CLIP_HOLD_MS);
    }
  }

  $effect(() => {
    const id = pluginId;
    const off = bus.subscribe((frame) => {
      latest = peakDb(frame.plugins.get(id));
      if (!raf) raf = requestAnimationFrame(flush);
    });
    return () => {
      off();
      if (raf) cancelAnimationFrame(raf);
      raf = 0;
      if (clipTimer) clearTimeout(clipTimer);
    };
  });

  const fraction = $derived(dbToFraction(Math.min(level, 0)) / dbToFraction(0));
</script>

<span class="activity" class:onthumb aria-hidden="true">
  <span class="bar" class:clip style:width="{fraction * 100}%"></span>
</span>

<style>
  .activity {
    position: absolute;
    left: 0;
    right: 0;
    bottom: 0;
    height: 3px;
  }

  .activity.onthumb {
    background: var(--meter-track);
  }

  .bar {
    display: block;
    height: 100%;
    background: var(--ink);
    opacity: 0.8;
  }

  .onthumb .bar {
    background: var(--ok);
    opacity: 1;
  }

  .bar.clip {
    background: var(--danger);
    opacity: 1;
  }
</style>
