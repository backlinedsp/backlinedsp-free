<script lang="ts">
  // Caja de identidad de una fila de la biblioteca: la miniatura de catálogo del plugin si el motor
  // la tiene (`plugin.thumbnail {ref}`, una vez por revisión y sólo con la fila a la vista) o, si no, la inicial del
  // plugin con el color de su familia.
  import { familyVar, FAMILY_NAMES, INK } from '../lib/design';
  import { glyphText, pluginFamily } from '../lib/family';
  import { entryKey } from '../lib/library';
  import { thumbnailRequestWidth, type ThumbnailCache } from '../lib/thumbnails';
  import type { CatalogEntry } from '../lib/types';

  interface Props {
    entry: CatalogEntry;
    cache: ThumbnailCache;
  }

  let { entry, cache }: Props = $props();

  let box: HTMLElement | undefined = $state();
  let visible = $state(false);
  let url = $state<string | null>(null);

  const family = $derived(pluginFamily(entry.category, entry.name));
  const revision = $derived(entry.thumbnail?.revision ?? null);
  const id = $derived(`ref:${entryKey(entry)}`);

  $effect(() => {
    if (!box || typeof IntersectionObserver === 'undefined') {
      visible = true;
      return;
    }
    const observer = new IntersectionObserver((entries) => {
      visible = entries.some((candidate) => candidate.isIntersecting);
    });
    observer.observe(box);
    return () => observer.disconnect();
  });

  $effect(() => {
    if (!visible || revision === null) {
      url = null;
      return;
    }
    let cancelled = false;
    void cache.ensure(id, revision, thumbnailRequestWidth(64, window.devicePixelRatio || 1)).then((result) => {
      if (!cancelled) url = result;
    });
    return () => {
      cancelled = true;
    };
  });
</script>

<span class="box" bind:this={box} style:--family={familyVar(family)} title={FAMILY_NAMES[family]} aria-hidden="true">
  {#if url}
    <img src={url} alt="" draggable="false" />
    <span class="stripe"></span>
  {:else}
    <span class="glyph" style:color={INK}>{glyphText(entry.name, entry.vendor)}</span>
  {/if}
</span>

<style>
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

  :global(:root[data-theme='light']) .box {
    border: 1px solid var(--line-strong);
  }

  img {
    width: 100%;
    height: 100%;
    object-fit: cover;
  }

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
  }
</style>
