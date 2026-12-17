<script lang="ts">
  // «Más» del teléfono (WS-114 e): la lista de lo que no cabe en la pestaña inferior. Canales y Mapping son de sólo
  // lectura, y la Cadena también; Ajustes y los plugins como siempre.
  import { MORE_ENTRIES, PHONE_TARGET_MIN, type NavTab } from '../lib/modes';
  import { t } from '../lib/i18n';
  import Icon from './Icon.svelte';

  interface Props {
    onopen: (tab: NavTab) => void;
  }

  let { onopen }: Props = $props();
  const notes: Partial<Record<NavTab, string>> = {
    channels: t('remote.more.readOnly'),
    mapping: t('remote.more.readOnly'),
    chain: t('remote.more.readOnly')
  };
</script>

<section class="more" aria-label={t('remote.nav.more')} style:--phone-min="{PHONE_TARGET_MIN}px">
  <ul>
    {#each MORE_ENTRIES as entry (entry.tab)}
      <li>
        <button onclick={() => onopen(entry.tab)}>
          <Icon name={entry.icon} />
          <span class="label">{entry.label}</span>
          {#if notes[entry.tab]}<span class="muted note">{notes[entry.tab]}</span>{/if}
          <Icon name="chevronRight" />
        </button>
      </li>
    {/each}
  </ul>
</section>

<style>
  .more {
    padding: var(--margin);
  }

  ul {
    list-style: none;
    margin: 0;
    padding: 0;
    display: flex;
    flex-direction: column;
    gap: var(--space);
  }

  button {
    width: 100%;
    min-height: max(var(--ctl), var(--phone-min));
    display: flex;
    align-items: center;
    gap: var(--gap);
    padding: 0 var(--gap);
    text-align: left;
    background: var(--surface);
  }

  .label {
    flex: 1 1 auto;
    font-weight: 600;
  }

  .note {
    font-size: 0.85rem;
  }
</style>
