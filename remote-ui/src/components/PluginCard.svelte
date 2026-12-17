<script lang="ts">
  // Tarjeta de plugin (WS-073): caja de identidad (miniatura o glifo con el color de la
  // familia), nombre, meta «formato · latencia · fabricante», estado (bypass, inactivo, fallo; nunca sólo color) y botón B.
  // Llena (68 px en Táctil) o compacta (56). Un toque abre o cierra el mini-panel y un doble toque abre la pantalla de
  // plugin. La miniatura se pide una vez por `revision`, al ancho de la caja por el `devicePixelRatio`, y sólo cuando la
  // tarjeta está visible en pantalla (IntersectionObserver).
  import { cardMeta, cardStateText, type CardView } from '../lib/cards';
  import { familyVar, FAMILY_NAMES, INK } from '../lib/design';
  import { isDoubleTap } from '../lib/paramControl';
  import { thumbnailRequestWidth, type ThumbnailCache } from '../lib/thumbnails';
  import type { MeterBus } from '../lib/meters';
  import ActivityBar from './ActivityBar.svelte';
  import { t } from '../lib/i18n';
  import { fitLabelAction } from '../lib/text';
  import Icon from './Icon.svelte';

  interface Props {
    card: CardView;
    form: 'full' | 'compact';
    /** Posición en la cadena (1-based) si la tira tiene tarjetas ocultas. */
    position?: number;
    showMore: boolean;
    showThumbnail: boolean;
    /** Ancho de la miniatura en px lógicos (`thumbWidth` de la densidad). */
    thumbWidth: number;
    open: boolean;
    cache: ThumbnailCache;
    bus: MeterBus;
    ontap: () => void;
    ondouble: () => void;
    onbypass: () => void;
    onmore: () => void;
  }

  let { card, form, position, showMore, showThumbnail, thumbWidth, open, cache, bus, ontap, ondouble, onbypass, onmore }: Props = $props();

  let box: HTMLElement | undefined = $state();
  let visible = $state(false);
  let metaShown = $state(true);
  let url = $state<string | null>(null);
  let lastTapAt: number | null = null;
  let tapTimer: ReturnType<typeof setTimeout> | null = null;

  const revision = $derived(card.thumbnail?.revision ?? null);
  const wantsThumb = $derived(form === 'full' && showThumbnail && revision !== null);
  const familyColour = $derived(familyVar(card.family));
  const stateText = $derived(cardStateText(card));
  const showActivity = $derived(card.state === 'active');
  const meta = $derived(cardMeta(card, { position, showFormat: true, showVendor: true }));
  const metaParts = $derived(meta.split(' · '));
  // Nombre accesible del cuerpo de la tarjeta: una plantilla por caso (abierta o cerrada, con o sin estado).
  const toggleLabel = $derived(
    open
      ? stateText
        ? t('remote.card.toggle.closeState', { name: card.name, state: stateText })
        : t('remote.card.toggle.close', { name: card.name })
      : stateText
        ? t('remote.card.toggle.openState', { name: card.name, state: stateText })
        : t('remote.card.toggle.open', { name: card.name })
  );

  $effect(() => {
    if (!box || typeof IntersectionObserver === 'undefined') {
      visible = true;
      return;
    }
    const observer = new IntersectionObserver((entries) => {
      visible = entries.some((entry) => entry.isIntersecting);
    });
    observer.observe(box);
    return () => observer.disconnect();
  });

  // Una petición por revisión y sólo con la tarjeta a la vista; la caché la repite sin salir al motor.
  $effect(() => {
    if (!wantsThumb || !visible || revision === null) {
      url = null;
      return;
    }
    const width = thumbnailRequestWidth(thumbWidth, window.devicePixelRatio || 1);
    const cached = cache.peek(card.id, revision, width);
    if (cached) {
      url = cached;
      return;
    }
    let cancelled = false;
    void cache.ensure(card.id, revision, width).then((result) => {
      if (!cancelled) url = result;
    });
    return () => {
      cancelled = true;
    };
  });

  function tap() {
    const now = performance.now();
    if (isDoubleTap(lastTapAt, now)) {
      lastTapAt = null;
      if (tapTimer) clearTimeout(tapTimer);
      tapTimer = null;
      ondouble();
      return;
    }
    lastTapAt = now;
    ontap();
  }
</script>

<div class="card" class:compact={form === 'compact'} class:open data-state={card.state} data-family={card.family}>
  <button class="body" aria-expanded={open} aria-label={toggleLabel} onclick={tap}>
    <span
      class="box"
      class:thumb={url !== null && wantsThumb}
      bind:this={box}
      style:--family={familyColour}
      style:width={url !== null && wantsThumb ? `${thumbWidth}px` : undefined}
      title={FAMILY_NAMES[card.family]}
    >
      {#if url !== null && wantsThumb}
        <img src={url} alt="" draggable="false" />
        <span class="stripe" aria-hidden="true"></span>
      {:else}
        <span class="glyph" style:color={INK} aria-hidden="true">{card.glyph}</span>
      {/if}
      {#if showActivity}<ActivityBar {bus} pluginId={card.id} onthumb={url !== null && wantsThumb} />{/if}
    </span>
    <span class="text">
      <span class="name" use:fitLabelAction={{ text: card.name, lines: 2, minScale: 0.8 }}>{card.name}</span>
      {#if form === 'full'}
        <span class="meta caption">
          {#if card.state === 'failed'}
            <span class="fail"><Icon name="error" size={14} />{stateText}</span>
          {:else}
            {#if card.state !== 'active'}<span class="stateword" class:is-bypass={card.state === 'bypass'}>{stateText}</span>{#if metaShown}<span class="sep">·</span>{/if}{/if}
            <span class="rest" use:fitLabelAction={{ text: meta, segments: metaParts, onfit: (result) => (metaShown = result.lines.length > 0) }}></span>
          {/if}
        </span>
      {/if}
    </span>
  </button>
  <button class="byp toggle-bypass" aria-pressed={card.bypass} aria-label={t('remote.card.bypass.a11y', { name: card.name })} onclick={onbypass}>{t('remote.card.bypass.letter')}</button>
  {#if showMore}
    <button class="more" aria-label={t('remote.card.openParams.a11y', { name: card.name })} onclick={onmore}>
      <Icon name="more" size={20} />
    </button>
  {/if}
</div>

<style>
  .card {
    display: flex;
    align-items: stretch;
    gap: var(--card-gap);
    height: var(--card-full);
    min-width: 0;
    padding: 0 6px 0 6px;
    background: var(--surface-2);
    border: var(--finish-card-border) solid var(--finish-card-border-color);
    border-radius: var(--radius);
  }

  .card.compact {
    height: var(--card-compact);
  }

  .card.open {
    background: var(--accent-tint);
    border-color: var(--accent);
  }

  .card[data-state='inactive'] .text {
    opacity: 0.75;
  }

  .body {
    flex: 1 1 0; /* el ancho no depende del texto recortado: si no, el recorte se realimenta */
    min-width: 0;
    display: flex;
    align-items: center;
    gap: 8px;
    padding: 0;
    border: 0;
    background: transparent;
    text-align: left;
    min-height: 0;
  }

  .box {
    position: relative;
    flex: 0 0 auto;
    width: var(--glyph-full);
    height: var(--glyph-full);
    display: flex;
    align-items: center;
    justify-content: center;
    overflow: hidden;
    border-radius: var(--radius);
    background: var(--family);
  }

  .compact .box {
    width: var(--glyph-compact);
    height: var(--glyph-compact);
  }

  :global(:root[data-theme='light']) .box {
    border: 1px solid var(--line-strong);
  }

  .box.thumb {
    justify-content: flex-start;
    background: var(--surface-3);
  }

  .box img {
    width: 100%;
    height: 100%;
    object-fit: cover;
    object-position: center;
  }

  /* La franja de 3 px del color de familia conserva la identidad cuando hay miniatura. */
  .stripe {
    position: absolute;
    left: 0;
    top: 0;
    bottom: 0;
    width: 3px;
    background: var(--family);
  }

  .glyph {
    font-weight: 600;
    font-size: calc(var(--glyph-full) * 0.3);
    line-height: 1;
  }

  .compact .glyph {
    font-size: max(11px, calc(var(--glyph-compact) * 0.3));
  }

  .text {
    display: flex;
    flex-direction: column;
    min-width: 0;
    flex: 1 1 0;
  }

  /* El nombre ocupa hasta dos líneas y se recorta por palabra con «…» (`fitLabelAction`, WS-102). */
  .name {
    display: block;
    line-height: 1.2;
    font-weight: 600;
    font-size: var(--em-body);
    color: var(--fg);
  }

  /* Estado + meta en una fila: la meta quita piezas enteras del final si no caben (`fitLabelAction`, WS-102). */
  .meta {
    display: flex;
    align-items: center;
    gap: 4px;
    min-width: 0;
    overflow: hidden;
    white-space: nowrap;
  }

  .meta .rest {
    flex: 1 1 0;
    min-width: 0;
  }

  .meta .stateword,
  .meta .sep {
    flex: 0 0 auto;
  }

  .stateword {
    font-weight: 600;
    color: var(--fg-2);
  }

  .stateword.is-bypass {
    color: var(--bypass-text);
  }

  .fail {
    display: inline-flex;
    align-items: center;
    gap: 4px;
    color: var(--danger-text);
  }

  .byp,
  .more {
    flex: 0 0 auto;
    align-self: center;
    width: var(--ctl);
    min-width: var(--ctl);
    height: var(--ctl);
    padding: 0;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    font-weight: 600;
  }

  .compact .byp,
  .compact .more {
    height: var(--card-compact);
  }
</style>
