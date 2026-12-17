<script lang="ts">
  // Mapping del remoto, sólo lectura (WS-114 e): la tabla única de lo que dispara cosas (Program Change y tecla de cada
  // snapshot, bindings MIDI, OSC) con el filtro por texto y por fuente y el último valor recibido. Sin Aprender, Añadir ni
  // Quitar: el aprendizaje exige estar junto al equipo.
  import { MAP_SOURCES, filterMappingRows, mappingHeader, projectMappingRows, type MapSource } from '../lib/mapping';
  import { t } from '../lib/i18n';
  import type { Model } from '../lib/store';

  interface Props {
    model: Model;
  }

  let { model }: Props = $props();

  let text = $state('');
  let source = $state<MapSource | null>(null);

  const all = $derived(projectMappingRows(model.doc));
  const rows = $derived(filterMappingRows(all, { text, source }));
  const header = $derived(mappingHeader(model.doc, all.length));
</script>

<section class="mapping" aria-label={t('remote.mode.mapping')}>
  <header>
    <h2>{t('remote.mode.mapping')} <span class="muted">· {t('remote.mapping.count', { count: header.count })}</span></h2>
    <p class="status">{header.deviceText}</p>
    <p class="muted" aria-live="polite">{header.lastMessage}</p>
    {#if header.error}<p class="warn">{header.error}</p>{/if}
    <p class="muted note">{t('remote.mapping.readOnly')}</p>
  </header>

  <div class="filter">
    <input type="search" bind:value={text} placeholder={t('remote.mapping.filter')} aria-label={t('remote.mapping.filter.a11y')} autocomplete="off" />
    <button class:selected={source === null} aria-pressed={source === null} onclick={() => (source = null)}>{t('remote.mapping.all')}</button>
    {#each MAP_SOURCES as entry (entry.source)}
      <button class:selected={source === entry.source} aria-pressed={source === entry.source} onclick={() => (source = source === entry.source ? null : entry.source)}>
        {entry.chip}
      </button>
    {/each}
  </div>

  <ul class="rows" aria-label={t('remote.mapping.list.a11y')}>
    {#each rows as row (row.id)}
      <li class:broken={row.broken}>
        <div class="from"><strong>{row.sourceText}</strong><span class="mono">{row.detail}</span></div>
        <div class="to">
          <span>{row.actionText}</span>
          {#if row.target}<span class="muted">{row.target}</span>{/if}
          {#if row.options}<span class="muted">{row.options}</span>{/if}
        </div>
        {#if row.lastValue}<span class="mono value">{row.lastValue}</span>{/if}
      </li>
    {:else}
      <li class="empty muted">{all.length === 0 ? t('remote.mapping.empty') : t('remote.mapping.noMatch')}</li>
    {/each}
  </ul>
</section>

<style>
  .mapping {
    max-width: 1100px;
    margin: 0 auto;
    padding: var(--margin);
    display: flex;
    flex-direction: column;
    gap: var(--space);
  }

  header p {
    margin: 2px 0;
  }

  h2 {
    margin: 0;
    font-size: 1.2rem;
  }

  .note {
    font-size: 0.85rem;
  }

  .warn {
    color: var(--warn);
  }

  .filter {
    display: flex;
    flex-wrap: wrap;
    gap: var(--space);
  }

  .filter input {
    flex: 1 1 200px;
    min-height: max(var(--hit), 48px);
    padding: 0 var(--gap);
    border: 1px solid var(--border);
    border-radius: var(--radius);
    background: var(--bg);
  }

  .filter button {
    min-height: max(var(--hit), 48px);
    padding: 0 var(--gap);
  }

  .selected {
    background: var(--accent);
    color: var(--on-accent);
    border-color: var(--accent);
    font-weight: 600;
  }

  .rows {
    list-style: none;
    margin: 0;
    padding: 0;
    display: flex;
    flex-direction: column;
    gap: var(--space);
  }

  li {
    display: flex;
    flex-wrap: wrap;
    gap: var(--space) var(--gap);
    align-items: center;
    padding: var(--space) var(--gap);
    min-height: max(var(--hit), 48px);
    border-radius: var(--radius);
    background: var(--surface);
  }

  li.broken {
    outline: 2px solid var(--warn);
  }

  .from {
    flex: 1 1 200px;
    display: flex;
    flex-direction: column;
  }

  .to {
    flex: 2 1 260px;
    display: flex;
    flex-direction: column;
  }

  .value {
    flex: 0 0 auto;
  }

  .empty {
    justify-content: center;
  }
</style>
