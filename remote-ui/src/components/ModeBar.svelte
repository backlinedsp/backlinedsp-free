<script lang="ts">
  // Franja de modos de la tablet (WS-114 e, ADR-0012): Rack · Cadena · Cues · Canales · Mapping · Directo, y a la derecha la
  // biblioteca de plugins y Ajustes. Con SHOW todos los modos se abren (lo bloqueado es el contenido). Si los rótulos no
  // caben, TODOS los botones pasan a sólo icono (`planModeBar`).
  import { MODES, modeOfTab, planModeBar, type NavTab } from '../lib/modes';
  import { t } from '../lib/i18n';
  import Icon from './Icon.svelte';

  interface Props {
    tab: NavTab;
    width: number;
    compact?: boolean;
    ontab: (tab: NavTab) => void;
  }

  let { tab, width, compact = false, ontab }: Props = $props();

  const plan = $derived(planModeBar(width, compact));
  const current = $derived(modeOfTab(tab));
</script>

<nav class="bar" aria-label={t('remote.nav.modes')}>
  {#each MODES as spec (spec.mode)}
    <button class:selected={current === spec.mode} aria-pressed={current === spec.mode} aria-label={spec.label} onclick={() => ontab(spec.tab)}>
      <Icon name={spec.icon} />
      {#if plan.labels}<span>{spec.label}</span>{/if}
    </button>
  {/each}
  <span class="grow"></span>
  <button class="icon" class:selected={tab === 'library'} aria-pressed={tab === 'library'} aria-label={t('remote.nav.library')} onclick={() => ontab('library')}>
    <Icon name="plugins" />
  </button>
  <button class="icon" class:selected={tab === 'settings'} aria-pressed={tab === 'settings'} aria-label={t('remote.nav.settings')} onclick={() => ontab('settings')}>
    <Icon name="settings" />
  </button>
</nav>

<style>
  .bar {
    flex: 0 0 auto;
    display: flex;
    gap: var(--space);
    height: calc(var(--ctl) + 2 * var(--bar-pad));
    padding: var(--bar-pad);
    background: var(--surface);
    border-bottom: 1px solid var(--line);
  }

  .grow {
    flex: 1 1 auto;
  }

  button {
    flex: 0 0 auto;
    min-width: var(--ctl);
    display: inline-flex;
    align-items: center;
    justify-content: center;
    gap: 8px;
    padding: 0 var(--space);
    background: var(--surface-2);
  }

  button.selected {
    background: var(--accent);
    color: var(--on-accent);
    border-color: var(--accent);
    font-weight: 600;
  }
</style>
