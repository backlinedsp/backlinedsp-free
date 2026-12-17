<script lang="ts">
  // Biblioteca de plugins: catálogo del motor con búsqueda, escaneo con progreso y "modo elegir": se toca un plugin, se
  // elige el canal y la posición, y se añade con plugin.load. Nada se carga con un solo toque (en directo, un toque
  // suelto no debe cargar un plugin); el modo SHOW lo bloquea y se ve atenuado.
  import { onMount } from 'svelte';
  import { formatPercent } from '../lib/format';
  import { t } from '../lib/i18n';
  import { EMPTY_FILTER, catalogFormats, entryKey, filterCatalog, ioText, latencyDescription, latencyLabel, slotChoices, slotInlineLabel } from '../lib/library';
  import { isLockedByShowMode } from '../lib/showPolicy';
  import type { Model, RemoteStore } from '../lib/store';
  import { FAMILY_NAMES } from '../lib/design';
  import { pluginFamily } from '../lib/family';
  import type { CatalogEntry } from '../lib/types';
  import CatalogGlyph from './CatalogGlyph.svelte';

  interface Props {
    model: Model;
    store: RemoteStore;
    /** Canal al que se añade (viene de la dirección `#library/ch2`); null = aún sin elegir. */
    target: string | null;
    ontarget: (channelId: string | null) => void;
  }

  let { model, store, target, ontarget }: Props = $props();

  let query = $state(EMPTY_FILTER.query);
  let format = $state(EMPTY_FILTER.format);
  let effectsOnly = $state(EMPTY_FILTER.effectsOnly);
  let selectedKey = $state<string | null>(null);
  let slot = $state<number | null>(null); // null = al final
  let busy = $state(false);

  onMount(() => {
    if (model.catalog === null) void store.loadCatalog();
  });

  const entries = $derived(model.catalog ?? []);
  const formats = $derived(catalogFormats(entries));
  const shown = $derived(filterCatalog(entries, { query, format, effectsOnly }));
  const selected = $derived(entries.find((entry) => entryKey(entry) === selectedKey) ?? null);
  const channel = $derived(model.rack.channels.find((candidate) => candidate.id === target) ?? null);
  const slots = $derived(slotChoices(channel?.slots.length ?? 0));
  const effectiveSlot = $derived(Math.min(slot ?? slots.length - 1, slots.length - 1));
  const locked = $derived(model.rack.showLocked && isLockedByShowMode('plugin.load'));
  const pluginLimit = $derived(model.rack.limits.pluginInstances);
  const full = $derived(pluginLimit.max !== null && pluginLimit.used >= pluginLimit.max);
  const scan = $derived(model.scan);

  function choose(entry: CatalogEntry) {
    selectedKey = selectedKey === entryKey(entry) ? null : entryKey(entry);
  }

  function pickChannel(id: string) {
    slot = null;
    ontarget(id);
  }

  async function add() {
    if (!selected || !channel || busy) return;
    busy = true;
    try {
      const nodeId = await store.loadPlugin(channel.id, selected, effectiveSlot);
      if (nodeId !== null) {
        store.toast('info', t('remote.library.added', { plugin: selected.name, channel: channel.name }));
        selectedKey = null;
        slot = null;
      }
    } finally {
      busy = false;
    }
  }

  function percent(): string {
    return formatPercent(Math.round(scan.fraction * 100) / 100);
  }
</script>

<section class="library" aria-label={t('remote.nav.library')}>
  <div class="scan">
    {#if scan.running}
      <div class="progress" role="status">
        <div class="line">
          <strong>{t('remote.library.scanning')}</strong>
          <span class="mono">{scan.total > 0 ? `${scan.done} / ${scan.total} · ${percent()}` : t('remote.library.scan.searching')}</span>
        </div>
        <div
          class="bar"
          role="progressbar"
          aria-label={t('remote.library.scan.progress.a11y')}
          aria-valuemin="0"
          aria-valuemax="100"
          aria-valuenow={Math.round(scan.fraction * 100)}
        >
          <div class="fill" style:width="{Math.round(scan.fraction * 100)}%"></div>
        </div>
        {#if scan.current}<small class="muted file">{scan.current}</small>{/if}
      </div>
      <button class="danger" onclick={() => store.cancelScan()}>{t('remote.library.scan.cancel')}</button>
    {:else}
      <div class="line grow">
        <span class="muted">{scan.summary || t('remote.library.count', { count: entries.length })}</span>
      </div>
      <button onclick={() => store.startScan(false)}>{t('remote.library.scan.start')}</button>
    {/if}
  </div>

  <div class="target">
    <span class="muted">{t('remote.library.addTo')}</span>
    <div class="chips" role="group" aria-label={t('remote.library.target.a11y')}>
      {#each model.rack.channels as candidate (candidate.id)}
        <button
          class="chip"
          class:selected={candidate.id === target}
          aria-pressed={candidate.id === target}
          style:--channel={candidate.color ?? 'var(--border)'}
          onclick={() => pickChannel(candidate.id)}
        >
          {candidate.name}
        </button>
      {/each}
    </div>
    {#if channel}
      <div class="chips" role="group" aria-label={t('remote.library.position.a11y')}>
        {#each slots as choice (choice.slot)}
          <button class="chip" class:selected={choice.slot === effectiveSlot} aria-pressed={choice.slot === effectiveSlot} onclick={() => (slot = choice.slot)}>
            {choice.label}
          </button>
        {/each}
      </div>
    {/if}
  </div>

  <div class="filters">
    <input type="search" bind:value={query} placeholder={t('remote.library.search.placeholder')} aria-label={t('remote.library.search.a11y')} autocomplete="off" />
    <div class="chips" role="group" aria-label={t('remote.library.format.a11y')}>
      <button class="chip" class:selected={format === ''} aria-pressed={format === ''} onclick={() => (format = '')}>{t('remote.library.all')}</button>
      {#each formats as option (option)}
        <button class="chip" class:selected={format === option} aria-pressed={format === option} onclick={() => (format = option)}>{option}</button>
      {/each}
      <button class="chip" class:selected={effectsOnly} aria-pressed={effectsOnly} onclick={() => (effectsOnly = !effectsOnly)}>{t('remote.library.effectsOnly')}</button>
    </div>
  </div>

  {#if model.catalog === null}
    <p class="muted empty" role="status">
      {#if model.catalogLoading}{t('remote.library.loading')}{:else}{t('remote.library.loadFailed')}
        <button onclick={() => store.loadCatalog()}>{t('remote.library.retry')}</button>{/if}
    </p>
  {:else}
    <ul class="list" aria-label={t('remote.nav.plugins')}>
      {#each shown as entry (entryKey(entry))}
        <li class:selected={entryKey(entry) === selectedKey}>
          <button class="row" aria-pressed={entryKey(entry) === selectedKey} onclick={() => choose(entry)}>
            <CatalogGlyph {entry} cache={store.thumbnails} />
            <span class="name">{entry.name}</span>
            <span class="meta muted">
              {[entry.vendor, FAMILY_NAMES[pluginFamily(entry.category, entry.name)]].filter(Boolean).join(' · ')}
            </span>
            <span class="tags">
              <span class="badge">{entry.format}</span>
              <span class="badge latency" class:unknown={entry.latencySamples48k === null} title={latencyDescription(entry)} aria-label={latencyDescription(entry)}>
                {latencyLabel(entry)}{entry.latencyVariesWithBuffer ? '*' : ''}
              </span>
              <span class="badge">{ioText(entry)}</span>
              {#if entry.isInstrument}<span class="badge">{t('remote.library.instrument')}</span>{/if}
              {#if entry.sidechainChannels > 0}<span class="badge">{t('remote.library.key')}</span>{/if}
            </span>
          </button>
        </li>
      {:else}
        <li class="empty muted">
          {entries.length === 0 ? t('remote.library.emptyCatalog') : t('remote.library.noMatch')}
        </li>
      {/each}
    </ul>
  {/if}

  {#if selected}
    <div class="action" role="region" aria-label={t('remote.library.action.a11y')}>
      <div class="what">
        <strong>{selected.name}</strong>
        <small class="muted">{latencyDescription(selected)}</small>
        <small class="muted">
          {#if !channel}
            {t('remote.library.hint.pickChannel')}
          {:else if locked}
            {t('remote.library.hint.locked')}
          {:else if full}
            {t('remote.library.hint.full', { used: pluginLimit.used, max: pluginLimit.max ?? 0 })}
          {:else}
            {t('remote.library.hint.goesTo', { channel: channel.name, position: slotInlineLabel(channel.slots.length, effectiveSlot) })}
          {/if}
        </small>
      </div>
      <button class="primary" disabled={!channel || locked || full || busy} onclick={add}>
        {busy ? t('remote.library.loadingPlugin') : t('remote.library.add')}
      </button>
      <button onclick={() => (selectedKey = null)}>{t('remote.library.cancel')}</button>
    </div>
  {/if}
</section>

<style>
  .library {
    display: flex;
    flex-direction: column;
    gap: calc(var(--space) * 1.5);
    padding: calc(var(--space) * 2);
    max-width: 960px;
    margin: 0 auto;
    padding-bottom: 0;
  }

  .scan {
    display: flex;
    align-items: center;
    gap: calc(var(--space) * 2);
    padding: var(--space) calc(var(--space) * 2);
    background: var(--surface);
    border: 1px solid var(--border);
    border-radius: var(--radius);
  }

  .progress {
    flex: 1 1 auto;
    min-width: 0;
  }

  .line {
    display: flex;
    justify-content: space-between;
    gap: var(--space);
  }

  .line.grow {
    flex: 1 1 auto;
  }

  .bar {
    height: 10px;
    margin: 6px 0 2px;
    background: var(--border);
    border-radius: var(--radius);
    overflow: hidden;
  }

  .fill {
    height: 100%;
    background: var(--accent);
    transition: width var(--anim);
  }

  .file {
    display: block;
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
  }

  .target,
  .filters {
    display: flex;
    flex-direction: column;
    gap: var(--space);
  }

  .chips {
    display: flex;
    flex-wrap: wrap;
    gap: var(--space);
  }

  .chip {
    border-top: 5px solid var(--channel, var(--border));
  }

  .chip.selected {
    background: var(--accent);
    color: var(--on-accent);
    border-color: var(--accent);
    border-top-color: var(--channel, var(--accent));
    font-weight: 600;
  }

  .list {
    list-style: none;
    margin: 0;
    padding: 0;
    display: flex;
    flex-direction: column;
    gap: 6px;
  }

  .row {
    width: 100%;
    min-height: 64px;
    padding: var(--space) calc(var(--space) * 2);
    display: grid;
    grid-template-columns: auto 1fr auto;
    grid-template-areas:
      'glyph name tags'
      'glyph meta tags';
    align-items: center;
    gap: 0 calc(var(--space) * 2);
    text-align: left;
    background: var(--surface);
  }

  /* En el móvil la fila se apila: el nombre ocupa todo el ancho y las etiquetas van debajo. */
  @media (max-width: 700px) {
    .row {
      grid-template-columns: auto 1fr;
      grid-template-areas:
        'glyph name'
        'glyph meta'
        'tags tags';
      gap: 2px 0;
    }

    .tags {
      justify-content: flex-start;
      margin-top: 4px;
    }

    .scan {
      flex-wrap: wrap;
    }
  }

  li.selected .row {
    border-color: var(--accent);
    /* Antes `inset 0 0 0 2px` (anillo de 1 a 3 px dentro del borde de 1 px): el borde interior del contorno queda a 3 px
       hacia dentro (offset -3px) y el trazo de 2 px llega hasta 1 px del borde, el mismo sitio. */
    outline: 2px solid var(--accent);
    outline-offset: -3px;
  }

  .row :global(.box) {
    grid-area: glyph;
  }

  .name {
    grid-area: name;
    font-weight: 600;
    overflow-wrap: anywhere;
  }

  .meta {
    grid-area: meta;
    font-size: var(--em-caption);
    overflow-wrap: anywhere;
  }

  .tags {
    grid-area: tags;
    display: flex;
    flex-wrap: wrap;
    justify-content: flex-end;
    gap: 4px;
  }

  .badge.latency {
    font-variant-numeric: tabular-nums;
    color: var(--text);
  }

  .badge.latency.unknown {
    color: var(--fg-2);
  }

  .empty {
    padding: calc(var(--space) * 2);
    list-style: none;
  }

  .action {
    /* Pegada al borde inferior del contenido: la barra inferior de navegación queda a la vista. */
    position: sticky;
    bottom: 0;
    margin: 0 calc(var(--space) * -2);
    display: flex;
    align-items: center;
    gap: calc(var(--space) * 1.5);
    padding: var(--space) calc(var(--space) * 2) calc(var(--space) + env(safe-area-inset-bottom, 0px));
    background: var(--surface-2);
    border-top: 2px solid var(--accent);
  }

  .what {
    flex: 1 1 auto;
    min-width: 0;
    display: flex;
    flex-direction: column;
  }

  .what strong {
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
  }
</style>
