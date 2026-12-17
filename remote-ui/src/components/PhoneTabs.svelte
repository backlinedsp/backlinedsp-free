<script lang="ts">
  // Pestaña inferior del teléfono (WS-114 e): Directo · Cues · Rack · Más. Objetivos de al menos 48 px. Una vista de «Más»
  // (Canales, Mapping, Cadena, Plugins, Ajustes) deja resaltado «Más».
  import { PHONE_TABS, PHONE_TARGET_MIN, phoneTabFor, type NavTab } from '../lib/modes';
  import { t } from '../lib/i18n';
  import Icon from './Icon.svelte';

  interface Props {
    tab: NavTab;
    ontab: (tab: NavTab) => void;
  }

  let { tab, ontab }: Props = $props();
  const active = $derived(phoneTabFor(tab));
</script>

<nav class="bar" aria-label={t('remote.nav.views')} style:--phone-min="{PHONE_TARGET_MIN}px">
  {#each PHONE_TABS as item (item.tab)}
    <button class:selected={active === item.tab} aria-pressed={active === item.tab} aria-label={item.label} onclick={() => ontab(item.tab)}>
      <Icon name={item.icon} />
      <span>{item.label}</span>
    </button>
  {/each}
</nav>

<style>
  .bar {
    flex: 0 0 auto;
    display: flex;
    gap: var(--space);
    padding: var(--bar-pad);
    background: var(--surface);
    border-top: 1px solid var(--line);
  }

  button {
    flex: 1 1 0;
    min-width: var(--phone-min);
    min-height: max(var(--ctl), var(--phone-min));
    display: inline-flex;
    flex-direction: column;
    align-items: center;
    justify-content: center;
    gap: 2px;
    padding: 2px var(--space);
    background: var(--surface-2);
    font-size: 0.8rem;
  }

  button.selected {
    background: var(--accent);
    color: var(--on-accent);
    border-color: var(--accent);
    font-weight: 600;
  }
</style>
