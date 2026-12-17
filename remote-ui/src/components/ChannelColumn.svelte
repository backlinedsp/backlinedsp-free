<script lang="ts">
  // Tira de canal v2 (WS-075): barra de color, cabecera (número, nombre, origen), zona de
  // tarjetas con el tope por alto («Reglas de disposición v2»: llena, compacta, «+N»), mini-panel en línea bajo la
  // tarjeta abierta, fader y medidores IN/OUT grandes y fila M/S/B. Sin scroll vertical dentro de la tira: el reparto lo
  // calcula `layoutStrip` con el alto de la ventana y esta tira sólo lo pinta.
  import { channelCards, miniPanelParams, moreSummary } from '../lib/cards';
  import { CHANNEL_COLOURS, INK, type Metrics } from '../lib/design';
  import { formatDb, originText, projectPlugin, type ChannelView } from '../lib/projection';
  import { t } from '../lib/i18n';
  import { layoutStrip } from '../lib/stripLayout';
  import type { Model, RemoteStore } from '../lib/store';
  import { fitLabelAction } from '../lib/text';
  import Icon from './Icon.svelte';
  import Meter from './Meter.svelte';
  import MiniPanel from './MiniPanel.svelte';
  import PluginCard from './PluginCard.svelte';
  import SendCard from './SendCard.svelte';
  import VFader from './VFader.svelte';

  interface Props {
    channel: ChannelView;
    /** Número del canal en la sesión (1-based). */
    number: number;
    store: RemoteStore;
    model: Model;
    metrics: Metrics;
    /** Alto de la ventana del navegador (`Hc`). */
    clientHeight: number;
    onopenplugin: (pluginId: string) => void;
    onopenchain: (channelId: string, focusPlugin?: string) => void;
    onaddplugin: (channelId: string) => void;
    /** Cargar plugins está bloqueado (modo SHOW): el botón se ve atenuado. */
    loadLocked: boolean;
  }

  let { channel, number, store, model, metrics, clientHeight, onopenplugin, onopenchain, onaddplugin, loadLocked }: Props = $props();

  let stripWidth = $state(300);
  let openId = $state<string | null>(null);

  const cards = $derived(channelCards(model.doc, channel.id, model.catalog));
  const items = $derived([...cards.map(() => ({})), ...channel.sends.map(() => ({}))]);
  const openIndex = $derived(openId === null ? -1 : cards.findIndex((card) => card.id === openId));
  const openPlugin = $derived(openIndex >= 0 && openId ? projectPlugin(model.doc, openId) : undefined);
  const panelParams = $derived(openPlugin ? miniPanelParams(openPlugin, 8) : []);
  const showLocked = $derived(model.rack.showLocked);

  const layout = $derived(
    layoutStrip(metrics, {
      clientHeight,
      cardWidth: stripWidth,
      items,
      openIndex: openIndex >= 0 ? openIndex : null,
      profileParams: panelParams.length,
      showMode: showLocked
    })
  );

  const hiddenItems = $derived(
    items
      .map((_, index) => index)
      .filter((index) => !layout.visible.includes(index))
      .map((index) => ({ index, position: index + 1, card: cards[index] }))
      .filter((entry) => entry.card !== undefined)
  );
  const summary = $derived(moreSummary(hiddenItems as { card: (typeof cards)[number]; position: number }[]));
  const hasHidden = $derived(layout.hidden > 0);
  const colour = $derived(channel.color ?? null);
  const pluginLimit = $derived(model.rack.limits.pluginInstances);
  const pluginsFull = $derived(pluginLimit.max !== null && pluginLimit.used >= pluginLimit.max);
  const allBypassed = $derived(cards.length > 0 && cards.every((card) => card.bypass));
  const isGraph = $derived(channel.shape !== 'linear');
  // «Cadena · {reason}»: una plantilla con el motivo (como `app.rack.strip.chain` del escritorio).
  const chainSubtitle = $derived(t('remote.channel.chain', { reason: channel.shapeReason }));
  const subtitleParts = $derived<(string | string[])[]>([
    originText(channel),
    ...(isGraph ? [[chainSubtitle, t('remote.mode.chain')]] : [])
  ].filter((part) => part !== ''));
  const subtitle = $derived([originText(channel), ...(isGraph ? [chainSubtitle] : [])].filter((part) => part !== '').join(' · '));

  // Si el plugin abierto desaparece de la cadena, el panel se cierra.
  $effect(() => {
    if (openId !== null && openIndex < 0) openId = null;
  });

  function tapCard(id: string) {
    if (openId === id) {
      openId = null;
      return;
    }
    const index = cards.findIndex((card) => card.id === id);
    const plugin = projectPlugin(model.doc, id);
    const count = plugin ? miniPanelParams(plugin, 8).length : 0;
    const probe = layoutStrip(metrics, { clientHeight, cardWidth: stripWidth, items, openIndex: index, profileParams: count, showMode: showLocked });
    // Si no caben dos parámetros, el toque abre la pantalla de plugin.
    if (probe.panelParams === 0) onopenplugin(id);
    else openId = id;
  }

  function openMore() {
    const first = hiddenItems[0];
    if (showLocked && first) onopenplugin(first.card.id);
    else onopenchain(channel.id, first?.card.id);
  }
</script>

<article
  class="strip"
  class:inactive={!channel.active}
  bind:clientWidth={stripWidth}
  style:--channel={colour ?? 'var(--line-strong)'}
  aria-label={t('remote.channel.label', { number, name: channel.name })}
>
  <div class="colour" aria-hidden="true"></div>
  <header>
    <span class="badge-num" style:background={colour ?? 'var(--line-strong)'} style:color={INK} title={channel.name}>{number}</span>
    <div class="titles">
      <h3 use:fitLabelAction={{ text: channel.name, minScale: 0.85 }}>{channel.name}</h3>
      <span class="caption sub" use:fitLabelAction={{ text: subtitle, segments: subtitleParts }}>{subtitle}</span>
    </div>
    {#if isGraph}
      <button class="icon-btn" aria-label={t('remote.channel.viewChain', { name: channel.name })} onclick={() => onopenchain(channel.id)}>
        <Icon name="chain" />
      </button>
    {/if}
    {#if !layout.addTarget && channel.active}
      <button
        class="icon-btn"
        disabled={loadLocked || pluginsFull}
        aria-label={t('remote.channel.addPlugin', { name: channel.name })}
        title={loadLocked ? t('remote.show.locked') : pluginsFull ? t('remote.limits.plugins') : t('remote.channel.pickPlugin')}
        onclick={() => onaddplugin(channel.id)}
      >
        <Icon name="add" />
      </button>
    {/if}
  </header>

  <div class="cards" style:height="{layout.cardZone}px" aria-label={t('remote.channel.chainOf', { name: channel.name })}>
    {#if !channel.active}
      <p class="caption note">{t('remote.channel.inactive')}</p>
    {:else}
      {#each layout.visible as index (index)}
        {#if index < cards.length}
          {@const card = cards[index]}
          <PluginCard
            {card}
            form={openId === card.id ? 'full' : layout.form}
            position={hasHidden ? index + 1 : undefined}
            showMore={layout.showMoreButton}
            showThumbnail={layout.showThumbnail}
            thumbWidth={metrics.thumbWidth}
            open={openId === card.id}
            cache={store.thumbnails}
            bus={store.meters}
            ontap={() => tapCard(card.id)}
            ondouble={() => onopenplugin(card.id)}
            onbypass={() => store.setPluginBypass(card.id, !card.bypass)}
            onmore={() => onopenplugin(card.id)}
          />
          {#if openId === card.id && openPlugin && layout.panelParams > 0}
            <MiniPanel
              plugin={openPlugin}
              params={panelParams.slice(0, layout.panelParams)}
              columns={layout.panelColumns}
              myClientId={model.welcome?.clientId ?? null}
              {store}
              onopen={() => onopenplugin(card.id)}
            />
          {/if}
        {:else}
          <SendCard send={channel.sends[index - cards.length]} form={layout.form} />
        {/if}
      {/each}
      {#if hasHidden}
        <button class="more-card" onclick={openMore} aria-label={showLocked ? t('remote.strip.more.a11yOpen', { n: layout.hidden }) : t('remote.strip.more.a11yChain', { n: layout.hidden })}>
          <span class="more-text">
            <strong>{summary.title}</strong>
            <span class="caption">
              {#if summary.bypass > 0}<Icon name="bypass" size={14} />{summary.bypass}{/if}
              {#if summary.failed > 0}<span class="fail"><Icon name="error" size={14} />{summary.failed}</span>{/if}
              {#if summary.positions}{summary.positions}{/if}
            </span>
          </span>
          <span class="go caption">{showLocked ? t('remote.strip.open') : t('remote.mode.chain')}<Icon name="chevronRight" size={18} /></span>
        </button>
      {:else if layout.addTarget}
        <button class="add-zone" disabled={loadLocked || pluginsFull} onclick={() => onaddplugin(channel.id)}>
          <Icon name="add" size={20} />
          {pluginsFull ? t('remote.limits.freePlugins', { n: pluginLimit.max ?? 0 }) : t('remote.channel.addPluginShort')}
        </button>
      {/if}
    {/if}
  </div>

  <div class="value mono" style:height="{metrics.valueLine}px">{formatDb(channel.gainDb)}</div>
  <div class="mixer" style:height="{layout.fader}px">
    <div class="meters">
      <div class="meter-col">
        <Meter
          bus={store.meters}
          width={metrics.meterWidth}
          label={t('remote.channel.meterIn', { name: channel.name })}
          pick={(frame) => channel.inputs.map((n) => frame.in[n - 1]).filter((line) => line !== undefined)}
        />
        <span class="caption tag">{t('remote.meter.in')}</span>
      </div>
      <div class="meter-col">
        <Meter bus={store.meters} width={metrics.meterWidth} label={t('remote.channel.meterOut', { name: channel.name })} pick={(frame) => frame.channels.get(channel.id)} />
        <span class="caption tag">{t('remote.meter.out')}</span>
      </div>
    </div>
    <VFader
      label={t('remote.channel.fader', { name: channel.name })}
      value={channel.gainDb}
      onstart={() => {}}
      onchange={(db) => store.setChannelTrim(channel.id, db)}
      onend={(db) => store.setChannelTrim(channel.id, db, true)}
    />
  </div>

  <div class="msb">
    <button class="mute" class:on={channel.mute} aria-pressed={channel.mute} aria-label={t('remote.channel.mute')} onclick={() => store.setChannelMute(channel.id, !channel.mute)}>{t('remote.channel.mute.letter')}</button>
    <button class="solo" class:on={channel.solo} aria-pressed={channel.solo} aria-label={t('remote.channel.solo')} onclick={() => store.setChannelSolo(channel.id, !channel.solo)}>{t('remote.channel.solo.letter')}</button>
    <button
      class="byp toggle-bypass"
      aria-pressed={allBypassed}
      aria-label={t('remote.channel.bypass')}
      disabled={cards.length === 0}
      onclick={() => store.setChainBypass(channel.id, !allBypassed)}>{t('remote.channel.bypass.letter')}</button
    >
  </div>
</article>

<style>
  .strip {
    flex: 1 1 0;
    min-width: var(--strip-min-width);
    display: flex;
    flex-direction: column;
    padding-bottom: var(--strip-pad);
    background: var(--surface);
    border: var(--finish-card-border) solid var(--finish-card-border-color);
    border-radius: var(--radius-strip);
    overflow: hidden;
  }

  .inactive .cards {
    color: var(--fg-3);
  }

  .colour {
    flex: 0 0 4px;
    height: 4px;
    background: var(--channel);
  }

  header {
    display: flex;
    align-items: center;
    gap: 6px;
    height: var(--ctl);
    padding: 0 var(--strip-pad);
  }

  .badge-num {
    flex: 0 0 auto;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    width: calc(var(--ctl) * 0.5);
    height: calc(var(--ctl) * 0.5);
    border-radius: var(--radius);
    font-size: var(--em-label);
    font-weight: 600;
  }

  :global(:root[data-theme='light']) .badge-num {
    border: 1px solid var(--line-strong);
  }

  .titles {
    flex: 1 1 0;
    min-width: 0;
    display: flex;
    flex-direction: column;
  }

  h3 {
    margin: 0;
    font-size: var(--em-heading);
    line-height: 1.15;
    min-height: 1.15em;
  }

  /* Título y subtítulo se recortan por palabra o por pieza (`fitLabelAction`, WS-102). */
  .titles .caption {
    min-height: 1.2em;
  }

  .icon-btn {
    flex: 0 0 auto;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    width: var(--ctl);
    height: var(--ctl);
    padding: 0;
  }

  .cards {
    display: flex;
    flex-direction: column;
    gap: var(--card-gap);
    margin: var(--strip-pad) var(--strip-pad) 0;
    overflow: hidden; /* sin scroll vertical dentro de la tira */
  }

  .note {
    margin: 0;
    padding: var(--space);
  }

  .more-card,
  .add-zone {
    flex: 0 0 auto;
    height: var(--card-compact);
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 8px;
    padding: 0 10px;
    background: var(--surface);
    border: 2px dashed var(--line-strong);
    border-radius: var(--radius);
    text-align: left;
  }

  .add-zone {
    justify-content: center;
    font-size: var(--em-caption);
    color: var(--fg-2);
  }

  .more-text {
    display: flex;
    flex-direction: column;
    min-width: 0;
  }

  .more-text .caption {
    display: inline-flex;
    align-items: center;
    gap: 4px;
    color: var(--fg-2);
  }

  .fail {
    display: inline-flex;
    align-items: center;
    gap: 2px;
    color: var(--danger-text);
  }

  .go {
    display: inline-flex;
    align-items: center;
    color: var(--fg-2);
  }

  .value {
    flex: 0 0 auto;
    margin: var(--strip-pad) var(--strip-pad) 0;
    text-align: right;
    font-size: var(--em-value);
    line-height: 1;
    display: flex;
    align-items: flex-end;
    justify-content: flex-end;
  }

  .mixer {
    flex: 0 0 auto;
    display: flex;
    justify-content: space-between;
    gap: var(--gap);
    padding: 0 var(--strip-pad);
    min-height: 0;
  }

  .meters {
    display: flex;
    gap: 4px;
    height: 100%;
  }

  .meter-col {
    display: flex;
    flex-direction: column;
    align-items: center;
    height: 100%;
    min-height: 0;
  }

  .meter-col :global(.meter) {
    flex: 1 1 auto;
    min-height: 0;
    height: auto;
  }

  .tag {
    flex: 0 0 auto;
    font-size: var(--em-label);
    line-height: 1.2;
  }

  .msb {
    flex: 0 0 auto;
    display: grid;
    grid-template-columns: repeat(3, 1fr);
    gap: var(--gap);
    margin: var(--gap) var(--strip-pad) 0;
  }

  .msb button {
    height: var(--ctl);
    padding: 0;
    font-weight: 600;
  }

  .mute.on {
    background: var(--danger-fill);
    color: var(--on-danger);
    border-color: var(--danger-fill);
  }

  .solo.on {
    background: var(--accent);
    color: var(--on-accent);
    border-color: var(--accent);
  }
</style>
