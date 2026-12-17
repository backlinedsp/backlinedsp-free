<script lang="ts">
  // Pantalla de plugin del remoto v2: cabecera de identidad (miniatura o glifo, nombre,
  // familia, formato, latencia), sección Clave primero (la heurística de parámetros clave, igual que el mini-panel) y el
  // resto en grupos plegables por el prefijo «Grupo|Nombre». B (bypass) como en el escritorio. A/B no: vive en el
  // escritorio, y el editor nativo del plugin no puede salir del motor. «Escuchar sin plugin» no tiene comando en el
  // protocolo (sólo `plugin.bypass`), así que no se ofrece.
  import { onMount } from 'svelte';
  import { cardView, cardMeta, cardStateText, miniPanelParams, paramDisplayName } from '../lib/cards';
  import { familyVar, FAMILY_NAMES, INK } from '../lib/design';
  import { paramValueText, type ParamView, type PluginView } from '../lib/projection';
  import { splitParamName } from '../lib/keyParams';
  import { pluginTitleScale } from '../lib/bars';
  import { thumbnailRequestWidth } from '../lib/thumbnails';
  import type { Model, RemoteStore } from '../lib/store';
  import { t } from '../lib/i18n';
  import Icon from './Icon.svelte';
  import Slider from './Slider.svelte';

  interface Props {
    plugin: PluginView;
    model: Model;
    store: RemoteStore;
    myClientId: number | null;
    onback: () => void;
  }

  let { plugin, model, store, myClientId, onback }: Props = $props();

  const card = $derived(model.doc ? cardView(model.doc, plugin.id, model.catalog) : null);
  const keyParams = $derived(miniPanelParams(plugin, 8));
  const keyIds = $derived(new Set(keyParams.map((p) => p.id)));
  const groups = $derived.by(() => {
    const order: string[] = [];
    const map = new Map<string, ParamView[]>();
    for (const param of plugin.params) {
      if (keyIds.has(param.id)) continue;
      const group = splitParamName(param.name).group || t('remote.plugin.otherParams');
      if (!map.has(group)) {
        map.set(group, []);
        order.push(group);
      }
      map.get(group)!.push(param);
    }
    return order.map((name) => ({ name, params: map.get(name)! }));
  });

  let titleBox = $state(260);
  const titleStyle = $derived(pluginTitleScale(plugin.label, titleBox));

  let opened = $state<Record<string, boolean>>({});
  let thumbUrl = $state<string | null>(null);

  const revision = $derived(plugin.thumbnail?.revision ?? null);

  onMount(() => {
    if (model.catalog === null) void store.loadCatalog();
  });

  $effect(() => {
    if (revision === null) {
      thumbUrl = null;
      return;
    }
    let cancelled = false;
    const width = thumbnailRequestWidth(160, window.devicePixelRatio || 1);
    void store.thumbnails.ensure(plugin.id, revision, width).then((url) => {
      if (!cancelled) thumbUrl = url;
    });
    return () => {
      cancelled = true;
    };
  });

  function stepFor(param: ParamView): number {
    return param.steps > 1 ? 1 / (param.steps - 1) : 0.001;
  }

  function otherDragging(param: ParamView): string {
    const gesture = param.gesture;
    if (!gesture) return '';
    if (gesture.source === 'plugin') return t('remote.param.busy.plugin');
    if (gesture.clientId !== undefined && gesture.clientId !== myClientId) return t('remote.param.busy.client');
    return '';
  }
</script>

{#snippet row(param: ParamView)}
  {@const busy = otherDragging(param)}
  <li>
    <div class="line">
      <span class="name">{paramDisplayName(param.name)}</span>
      <span class="mono value">{paramValueText(param)}</span>
    </div>
    <Slider
      label={paramDisplayName(param.name)}
      value={param.value}
      step={stepFor(param)}
      disabled={param.readOnly}
      onstart={() => store.gesture(plugin.id, param.id, 'begin')}
      onchange={(value) => store.setParam(plugin.id, param.id, value)}
      onend={(value) => {
        store.setParam(plugin.id, param.id, value, true);
        store.gesture(plugin.id, param.id, 'end');
      }}
    />
    {#if busy}<small class="muted">{busy}</small>{/if}
  </li>
{/snippet}

<section class="plugin" aria-label={t('remote.plugin.a11y', { name: plugin.label })}>
  <header>
    <button class="back" onclick={onback} aria-label={t('remote.plugin.back.a11y')}><Icon name="back" />{t('remote.mode.rack')}</button>
    <div class="identity">
      <span class="box" style:--family={card ? familyVar(card.family) : 'var(--surface-3)'}>
        {#if thumbUrl}
          <img src={thumbUrl} alt="" />
          <span class="stripe" aria-hidden="true"></span>
        {:else if card}
          <span class="glyph" style:color={INK} aria-hidden="true">{card.glyph}</span>
        {/if}
      </span>
      <div class="title" bind:clientWidth={titleBox}>
        <h2 class:strong={titleStyle.scale === 'bodyStrong'} class:anywhere={titleStyle.breakAnywhere}>{plugin.label}</h2>
        <p class="caption">
          {#if card}{FAMILY_NAMES[card.family]} · {cardMeta(card, { showFormat: true, showVendor: true })}{/if}
        </p>
        {#if card && card.state !== 'active'}
          <p class="state">{cardStateText(card)}</p>
        {/if}
      </div>
    </div>
    <button class="toggle-bypass" aria-pressed={plugin.bypass} onclick={() => store.setPluginBypass(plugin.id, !plugin.bypass)}>
      <Icon name="bypass" />{plugin.bypass ? t('remote.plugin.bypassOn') : t('remote.plugin.bypass')}
    </button>
  </header>

  {#if plugin.missing}
    <p class="banner">{t('remote.plugin.missing')}</p>
  {/if}

  {#if keyParams.length > 0}
    <h3 class="section caps">{t('remote.plugin.key')}</h3>
    <ul class="params" aria-label={t('remote.plugin.key.a11y')}>
      {#each keyParams as param (param.id)}{@render row(param)}{/each}
    </ul>
  {/if}

  {#each groups as group (group.name)}
    <button class="group" aria-expanded={opened[group.name] === true} onclick={() => (opened[group.name] = !opened[group.name])}>
      <Icon name={opened[group.name] ? 'chevronUp' : 'chevronDown'} size={20} />
      <span>{group.name}</span>
      <span class="caption">{group.params.length}</span>
    </button>
    {#if opened[group.name]}
      <ul class="params">
        {#each group.params as param (param.id)}{@render row(param)}{/each}
      </ul>
    {/if}
  {/each}

  {#if plugin.params.length === 0}
    <p class="muted">{t('remote.plugin.noParams')}</p>
  {/if}
</section>

<style>
  .plugin {
    max-width: 880px;
    margin: 0 auto;
    padding: var(--margin);
  }

  header {
    display: flex;
    align-items: center;
    gap: var(--margin);
  }

  /* Teléfono: la identidad ocupa su propia fila (debajo de Rack y Bypass) para que el nombre tenga ancho de sobra. */
  @media (max-width: 599px) {
    header {
      flex-wrap: wrap;
      justify-content: space-between;
    }

    .identity {
      order: 3;
      flex: 1 1 100%;
    }
  }

  .back {
    flex: 0 0 auto;
    white-space: nowrap;
  }

  .back {
    display: inline-flex;
    align-items: center;
    gap: 6px;
  }

  .toggle-bypass {
    display: inline-flex;
    align-items: center;
    gap: 6px;
  }

  .identity {
    flex: 1 1 auto;
    min-width: 0;
    display: flex;
    align-items: center;
    gap: var(--space);
  }

  .box {
    position: relative;
    flex: 0 0 auto;
    width: var(--card-full);
    height: var(--card-full);
    display: flex;
    align-items: center;
    justify-content: center;
    overflow: hidden;
    border-radius: var(--radius);
    background: var(--family);
  }

  .box img {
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
    font-size: 20px;
  }

  .title {
    min-width: 0;
  }

  h2 {
    margin: 0;
    font-size: var(--em-title);
    overflow-wrap: break-word;
    line-height: 1.2;
  }

  h2.strong {
    font-size: var(--em-body);
    font-weight: 700;
  }

  h2.anywhere {
    overflow-wrap: anywhere;
  }

  p {
    margin: 2px 0 0;
  }

  .state {
    font-weight: 600;
    color: var(--bypass-text);
  }

  .section {
    margin: var(--margin) 0 var(--space);
  }

  .group {
    display: flex;
    align-items: center;
    gap: var(--space);
    width: 100%;
    margin-top: var(--space);
    text-align: left;
    background: var(--surface-2);
  }

  .group span:nth-child(2) {
    flex: 1 1 auto;
  }

  .banner {
    margin: var(--margin) 0;
    padding: var(--space) calc(var(--space) * 2);
    border: 1px solid var(--accent);
    border-radius: var(--radius);
    color: var(--accent-text);
  }

  .params {
    list-style: none;
    margin: var(--space) 0 0;
    padding: 0;
    display: flex;
    flex-direction: column;
    gap: var(--space);
  }

  .params li {
    padding: var(--space) calc(var(--space) * 2);
    background: var(--surface);
    border: 1px solid var(--line);
    border-radius: var(--radius);
  }

  .line {
    display: flex;
    justify-content: space-between;
    gap: var(--space);
  }

  .name {
    overflow-wrap: anywhere;
  }

  .value {
    flex: 0 0 auto;
  }
</style>
