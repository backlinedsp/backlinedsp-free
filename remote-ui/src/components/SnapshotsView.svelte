<script lang="ts">
  // Lista de snapshots: recall con un toque, anterior/siguiente y guardar uno nuevo. Actualizar y borrar un snapshot
  // están bloqueados por el modo SHOW (se ven atenuados) y borrar pide un segundo toque.
  import { t } from '../lib/i18n';
  import type { RemoteStore } from '../lib/store';
  import type { RackView } from '../lib/projection';
  import { isLockedByShowMode } from '../lib/showPolicy';

  interface Props {
    rack: RackView;
    store: RemoteStore;
  }

  let { rack, store }: Props = $props();

  let newName = $state('');
  let confirmDelete = $state<string | null>(null);

  const active = $derived(rack.snapshots.find((snapshot) => snapshot.active));
  const updateLocked = $derived(rack.showLocked && isLockedByShowMode('snapshot.update'));
  const deleteLocked = $derived(rack.showLocked && isLockedByShowMode('snapshot.delete'));

  async function save() {
    const name = newName.trim();
    if (!name) return;
    if (await store.saveSnapshot(name)) newName = '';
  }

  async function remove(id: string) {
    if (confirmDelete !== id) {
      confirmDelete = id;
      return;
    }
    confirmDelete = null;
    await store.deleteSnapshot(id);
  }
</script>

<section class="snapshots" aria-label={t('remote.mode.cues')}>
  <div class="step">
    <button class="big" onclick={() => store.stepSnapshot(-1)} disabled={rack.snapshots.length < 2} aria-label={t('remote.cue.prev')}>
      {t('remote.cues.prev')}
    </button>
    <div class="current" aria-live="polite">
      <small class="muted">{t('remote.cues.active')}</small>
      <strong>{active ? active.name : t('remote.cues.none')}</strong>
    </div>
    <button class="big" onclick={() => store.stepSnapshot(1)} disabled={rack.snapshots.length < 2} aria-label={t('remote.cue.next')}>
      {t('remote.cues.next')}
    </button>
  </div>

  <ul class="list">
    {#each rack.snapshots as snapshot (snapshot.id)}
      <li class:active={snapshot.active} style:--snap={snapshot.color ?? 'var(--border)'}>
        <button class="recall" onclick={() => store.recallSnapshot(snapshot.id)} aria-pressed={snapshot.active}>
          <span class="name">{snapshot.name}</span>
          <span class="meta muted">
            {#if snapshot.active}<span class="badge">{t('remote.cues.badgeActive')}</span>{/if}
            {#if snapshot.trigger}<span class="mono">{snapshot.trigger}</span>{/if}
            {#if snapshot.keyTrigger}<span class="mono">{snapshot.keyTrigger}</span>{/if}
          </span>
        </button>
        <button
          class:danger={confirmDelete === snapshot.id}
          aria-disabled={deleteLocked}
          disabled={deleteLocked}
          onclick={() => remove(snapshot.id)}
          aria-label={t('remote.cues.delete.a11y', { name: snapshot.name })}
        >
          {confirmDelete === snapshot.id ? t('remote.cues.confirm') : t('remote.cues.delete')}
        </button>
      </li>
    {:else}
      <li class="empty muted">{t('remote.cues.empty')}</li>
    {/each}
  </ul>

  <form
    class="save"
    onsubmit={(event) => {
      event.preventDefault();
      save();
    }}
  >
    <input
      type="text"
      bind:value={newName}
      placeholder={t('remote.cues.newName')}
      aria-label={t('remote.cues.newName')}
      autocomplete="off"
      maxlength="80"
    />
    <button class="primary" type="submit" disabled={newName.trim().length === 0}>{t('remote.cues.saveNew')}</button>
    <button
      type="button"
      aria-disabled={updateLocked || !active}
      disabled={updateLocked || !active}
      onclick={() => active && store.updateSnapshot(active.id)}
      title={updateLocked ? t('remote.show.locked') : t('remote.cues.updateTitle')}
    >
      {t('remote.cues.updateActive')}
    </button>
  </form>
  {#if updateLocked || deleteLocked}
    <p class="muted note">{t('remote.cues.showNote')}</p>
  {/if}
</section>

<style>
  .snapshots {
    max-width: 880px;
    margin: 0 auto;
    padding: calc(var(--space) * 2);
    display: flex;
    flex-direction: column;
    gap: calc(var(--space) * 2);
  }

  .step {
    display: flex;
    align-items: center;
    gap: calc(var(--space) * 2);
  }

  .step .big {
    flex: 0 0 auto;
    min-width: 140px;
    min-height: 72px;
  }

  .current {
    flex: 1 1 auto;
    display: flex;
    flex-direction: column;
    align-items: center;
    text-align: center;
    min-width: 0;
    overflow-wrap: break-word;
  }

  .current strong {
    font-size: 1.3rem;
  }

  /* Teléfono: entre los dos botones no cabe el nombre y se partía letra a letra («Canc / ión 1»). El nombre del cue
     activo pasa a su propia fila, a todo el ancho, y los dos botones se reparten la siguiente. */
  @media (max-width: 560px) {
    .step {
      flex-wrap: wrap;
    }

    .current {
      order: -1;
      flex: 1 1 100%;
    }

    .step .big {
      flex: 1 1 0;
      min-width: 0;
    }
  }

  .list {
    list-style: none;
    margin: 0;
    padding: 0;
    display: flex;
    flex-direction: column;
    gap: var(--space);
  }

  .list li {
    display: flex;
    gap: var(--space);
    border-left: 8px solid var(--snap);
    border-radius: var(--radius);
    background: var(--surface);
  }

  .list li.active {
    outline: 3px solid var(--accent);
  }

  .list li.empty {
    padding: calc(var(--space) * 2);
    border-left: 0;
  }

  .recall {
    flex: 1 1 auto;
    min-height: 64px;
    display: flex;
    justify-content: space-between;
    align-items: center;
    gap: var(--space);
    text-align: left;
    border-color: transparent;
    background: transparent;
  }

  .name {
    font-size: 1.1rem;
    overflow-wrap: anywhere;
  }

  .meta {
    display: flex;
    gap: var(--space);
    align-items: center;
    flex: 0 0 auto;
  }

  .save {
    display: flex;
    flex-wrap: wrap;
    gap: var(--space);
  }

  .save input {
    flex: 1 1 220px;
    min-height: var(--hit);
    padding: 0 calc(var(--space) * 2);
    border: 1px solid var(--border);
    border-radius: var(--radius);
    background: var(--bg);
  }

  .note {
    margin: 0;
  }
</style>
