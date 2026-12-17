<script lang="ts">
  // Mini-panel de parámetros clave (WS-073/074): se despliega en línea bajo su tarjeta, del mismo
  // ancho, con 2 a 8 barras de parámetro según el alto disponible (el cálculo es de `layoutStrip`, no de este componente)
  // en una o dos columnas. La última fila lleva «+N más» y «Abrir todo ›», que abren la pantalla de plugin del remoto. El
  // remoto usa la heurística de parámetros clave (no conoce el perfil del usuario ni los fijados del escritorio).
  import type { ParamView, PluginView } from '../lib/projection';
  import type { RemoteStore } from '../lib/store';
  import { t } from '../lib/i18n';
  import Icon from './Icon.svelte';
  import ParamBar from './ParamBar.svelte';

  interface Props {
    plugin: PluginView;
    params: ParamView[];
    columns: number;
    myClientId: number | null;
    store: RemoteStore;
    onopen: () => void;
  }

  let { plugin, params, columns, myClientId, store, onopen }: Props = $props();

  const more = $derived(Math.max(0, plugin.params.length - params.length));
  const unavailable = $derived(plugin.missing || !plugin.active || plugin.instance !== 'ready');

  function busy(param: ParamView): string {
    const gesture = param.gesture;
    if (!gesture) return '';
    if (gesture.source === 'plugin') return t('remote.param.busy.plugin');
    if (gesture.clientId !== undefined && gesture.clientId !== myClientId) return t('remote.param.busy.client');
    return '';
  }
</script>

<div class="panel" style:--columns={columns} role="group" aria-label={t('remote.mini.a11y', { name: plugin.label })}>
  <div class="grid">
    {#each params as param (param.id)}
      <ParamBar
        {param}
        {unavailable}
        busyText={busy(param)}
        onstart={() => store.gesture(plugin.id, param.id, 'begin')}
        onchange={(value) => store.setParam(plugin.id, param.id, value)}
        onend={(value) => {
          store.setParam(plugin.id, param.id, value, true);
          store.gesture(plugin.id, param.id, 'end');
        }}
      />
    {/each}
  </div>
  <div class="actions">
    {#if more > 0}
      <button onclick={onopen} aria-label={t('remote.mini.more.a11y', { count: more, name: plugin.label })}>
        <Icon name="more" size={20} />{t('remote.mini.more', { n: more })}
      </button>
    {:else}
      <span></span>
    {/if}
    <button onclick={onopen}>
      {t('remote.mini.openAll')}
      <Icon name="chevronRight" size={20} />
    </button>
  </div>
</div>

<style>
  .panel {
    display: flex;
    flex-direction: column;
    gap: var(--card-gap);
    padding: var(--strip-pad);
    background: var(--surface);
    border: 0;
    border-top: 1px solid var(--line);
    border-radius: var(--radius);
  }

  .grid {
    display: grid;
    grid-template-columns: repeat(var(--columns), minmax(0, 1fr));
    gap: var(--card-gap);
  }

  .actions {
    display: grid;
    grid-template-columns: repeat(2, minmax(0, 1fr));
    gap: var(--card-gap);
  }

  .actions button {
    display: inline-flex;
    align-items: center;
    justify-content: center;
    gap: 4px;
    height: var(--ctl);
    padding: 0 8px;
    font-size: var(--em-caption);
    background: var(--surface-3);
  }
</style>
