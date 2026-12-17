<script lang="ts">
  // Canales del remoto, sólo lectura (WS-114 e): lista de canales y buses con su ficha (nombre, color, trim, entrada y
  // salida, envíos, mute y solo) y la subpestaña Dispositivo (tasa, buffer, latencia, cortes de audio) desde `state.full`. Sin
  // controles de edición. En la tablet, mute y solo se pueden tocar porque ya eran órdenes permitidas del remoto (el
  // Rack las manda, también con SHOW); en el teléfono es sólo lectura. Nada de patch, altas, bajas ni orden.
  import { formatMsValue } from '../lib/format';
  import { bufferText, cutsSinceSuffix, cutsSummaryLine, patchSummary, portsText, projectDevice, sampleRateText, trimText } from '../lib/channels';
  import { t } from '../lib/i18n';
  import { listenSummary } from '../lib/listen';
  import { formatDb } from '../lib/projection';
  import type { Model, RemoteStore } from '../lib/store';

  interface Props {
    model: Model;
    store: RemoteStore;
    /** Tablet: mute y solo operables. */
    interactive?: boolean;
  }

  let { model, store, interactive = false }: Props = $props();

  let sub = $state<'channels' | 'device'>('channels');
  let selectedId = $state<string | null>(null);

  const channels = $derived(model.rack.channels);
  const selected = $derived(channels.find((c) => c.id === selectedId) ?? channels[0] ?? null);
  const device = $derived(projectDevice(model.doc));
  const showLocked = $derived(model.rack.showLocked);
  const note = $derived(
    interactive
      ? showLocked ? t('remote.channels.note.interactiveShow') : t('remote.channels.note.interactive')
      : showLocked ? t('remote.channels.note.readOnlyShow') : t('remote.channels.note.readOnly')
  );
</script>

<section class="channels" aria-label={t('remote.mode.channels')}>
  <div class="tabs" role="tablist">
    <button role="tab" aria-selected={sub === 'channels'} class:selected={sub === 'channels'} onclick={() => (sub = 'channels')}>{t('remote.mode.channels')}</button>
    <button role="tab" aria-selected={sub === 'device'} class:selected={sub === 'device'} onclick={() => (sub = 'device')}>{t('remote.channels.tab.device')}</button>
    <span class="grow"></span>
    <span class="muted count">{t('remote.channels.count', { count: channels.length })}</span>
  </div>
<p class="note muted">
    {note}
  </p>

  {#if sub === 'channels'}
    <div class="body">
      <ul class="list" aria-label={t('remote.channels.list.a11y')}>
        {#each channels as channel, index (channel.id)}
          <li>
            <button class="row" class:selected={selected?.id === channel.id} class:inactive={!channel.active} aria-pressed={selected?.id === channel.id} onclick={() => (selectedId = channel.id)}>
              <span class="bar" style:background={channel.color ?? 'var(--line-strong)'}></span>
              <span class="text">
                <strong>{index + 1}  {channel.name}</strong>
                <small class="muted">{patchSummary(channel)}</small>
              </span>
              {#if channel.mute}<span class="flag">M</span>{/if}
              {#if channel.solo}<span class="flag solo">S</span>{/if}
            </button>
          </li>
        {:else}
          <li class="muted empty">{t('remote.channels.empty')}</li>
        {/each}
      </ul>

      {#if selected}
        <article class="card" aria-label={t('remote.channels.card.a11y', { name: selected.name })}>
          <h2>{selected.bus ? t('remote.channels.card.titleBus', { n: channels.indexOf(selected) + 1, name: selected.name }) : t('remote.channels.card.titleChannel', { n: channels.indexOf(selected) + 1, name: selected.name })}</h2>
          {#if !selected.active}<p class="warn">{t('remote.channels.card.inactive')}</p>{/if}
          <dl>
            <dt>{t('remote.channels.card.name')}</dt>
            <dd>{selected.name}</dd>
            <dt>{t('remote.channels.card.color')}</dt>
            <dd><span class="swatch" style:background={selected.color ?? 'transparent'}></span>{selected.color ?? t('remote.channels.card.noColor')}</dd>
            <dt>{t('remote.channels.card.fader')}</dt>
            <dd class="mono">{trimText(selected.gainDb)}</dd>
            {#if !selected.bus}
              <dt>{t('remote.channels.card.input')}</dt>
              <dd>{portsText(selected.inputs) || t('remote.channels.patch.noIn')}</dd>
            {/if}
            <dt>{t('remote.channels.card.output')}</dt>
            <dd>{portsText(selected.outputs) || t('remote.channels.patch.noOut')}</dd>
            <dt>{t('remote.channels.card.sends')}</dt>
            <dd>
              {#if selected.sends.length === 0}{selected.bus ? t('remote.channels.card.busSends') : t('remote.channels.card.noSends')}{:else}
                {#each selected.sends as send (send.id)}<span class="send">{send.pre ? t('remote.channels.send.pre', { text: send.text }) : t('remote.channels.send.post', { text: send.text })}</span>{/each}
              {/if}
            </dd>
            <dt>{t('remote.channels.card.chain')}</dt>
            <dd>{t('remote.channels.card.plugins', { count: selected.slots.length })}</dd>
          </dl>
          <div class="actions">
            <button aria-pressed={selected.mute} class:on={selected.mute} disabled={!interactive} onclick={() => store.setChannelMute(selected.id, !selected.mute)}>{t('remote.channel.mute')}</button>
            <button aria-pressed={selected.solo} class:on={selected.solo} disabled={!interactive} onclick={() => store.setChannelSolo(selected.id, !selected.solo)}>{t('remote.channel.solo')}</button>
          </div>
        </article>
      {/if}
    </div>
  {:else}
    <article class="card device" aria-label={t('remote.channels.device.title')}>
      {#if device}
        <h2 class="caps">{t('remote.channels.device.title')}</h2>
        <dl>
          <dt>{t('remote.channels.device.state')}</dt>
          <dd class:warn={device.state !== 'running'}>{device.stateText}</dd>
          <dt>{t('remote.channels.tab.device')}</dt>
          <dd>{device.deviceName || t('remote.channels.device.none')}{device.backend ? ` · ${device.backend}` : ''}</dd>
          {#if device.inputDevice && device.outputDevice && device.inputDevice !== device.outputDevice}
            <dt>{t('remote.channels.card.input')}</dt>
            <dd>{device.inputDevice}</dd>
            <dt>{t('remote.channels.card.output')}</dt>
            <dd>{device.outputDevice}</dd>
          {/if}
          <dt>{t('remote.channels.device.sampleRate')}</dt>
          <dd class="mono">{sampleRateText(device.sampleRate)}</dd>
          <dt>{t('remote.channels.device.buffer.label')}</dt>
          <dd class="mono">{bufferText(device)}</dd>
          <dt>{t('remote.channels.device.latency')}</dt>
          <dd class="mono">{device.reportedLatencyMs > 0 ? formatMsValue(device.reportedLatencyMs) : t('remote.channels.device.noData')}</dd>
          <dt>CPU</dt>
          <dd class="mono">{t('remote.channels.device.cpuValue', { load: device.cpuPercent })}</dd>
          <dt>{t('remote.channels.device.cuts')}</dt>
          <dd class="mono" class:warn={device.xruns > 0}>{device.xruns}{cutsSinceSuffix(device.cuts)}</dd>
          {#if cutsSummaryLine(device.cuts)}
            <dt>{t('remote.channels.device.byCause')}</dt>
            <dd>{t('remote.channels.device.causeHint', { summary: cutsSummaryLine(device.cuts) })}</dd>
          {/if}
          {#if device.inputNames.length}
            <dt>{t('remote.channels.device.inputs')}</dt>
            <dd>{device.inputNames.join(' · ')}</dd>
          {/if}
          {#if device.outputNames.length}
            <dt>{t('remote.channels.device.outputs')}</dt>
            <dd>{device.outputNames.join(' · ')}</dd>
          {/if}
          {#if device.lastError}
            <dt>{t('remote.channels.device.error')}</dt>
            <dd class="warn">{device.lastError}</dd>
          {/if}
        </dl>
        {#if model.rack.listen.known}
          <h2 class="caps">{t('remote.channels.listen.title')}</h2>
          <p>{listenSummary(model.rack.listen, formatDb)}</p>
          <p class="muted">{t('remote.channels.listen.hint')}</p>
        {/if}
        <p class="muted">{t('remote.channels.device.hint')}</p>
      {:else}
        <p class="muted">{t('remote.audio.unpublished')}</p>
      {/if}
    </article>
  {/if}
</section>

<style>
  .channels {
    max-width: 1100px;
    margin: 0 auto;
    padding: var(--margin);
    display: flex;
    flex-direction: column;
    gap: var(--space);
  }

  .tabs {
    display: flex;
    gap: var(--space);
    align-items: center;
  }

  .tabs button {
    min-height: max(var(--hit), 48px);
    padding: 0 calc(var(--space) * 2);
  }

  .tabs button.selected {
    background: var(--accent);
    color: var(--on-accent);
    border-color: var(--accent);
    font-weight: 600;
  }

  .grow {
    flex: 1 1 auto;
  }

  .note {
    margin: 0;
    font-size: 0.85rem;
  }

  .body {
    display: grid;
    grid-template-columns: minmax(240px, 1fr) 2fr;
    gap: var(--gap);
    align-items: start;
  }

  @media (max-width: 767px) {
    .body {
      grid-template-columns: 1fr;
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

  .row {
    width: 100%;
    min-height: max(var(--hit), 48px);
    display: flex;
    align-items: center;
    gap: var(--space);
    padding: 0 var(--space);
    text-align: left;
    background: var(--surface);
  }

  /* Fila elegida: fondo del token de activo y texto con su contraste (`--on-accent`), como la franja de modos. */
  .row.selected {
    background: var(--accent);
    color: var(--on-accent);
    border-color: var(--accent);
  }

  .row.selected .bar {
    outline: 2px solid var(--on-accent);
  }

  .row.selected small {
    color: var(--on-accent);
  }

  /* La insignia de Solo usa el mismo ámbar que la fila elegida: se invierte para que no desaparezca. */
  .row.selected .flag.solo {
    background: var(--on-accent);
    color: var(--accent);
  }

  /* WS-141: un canal fuera del límite se atenúa, salvo si es el elegido (la opacidad bajaba el contraste del texto). */
  .row.inactive:not(.selected) {
    opacity: 0.5;
  }

  .bar {
    flex: 0 0 6px;
    align-self: stretch;
    margin: 6px 0;
    border-radius: var(--radius);
  }

  .text {
    flex: 1 1 auto;
    display: flex;
    flex-direction: column;
    min-width: 0;
  }

  .flag {
    padding: 0 6px;
    border-radius: var(--radius);
    background: var(--danger-fill);
    color: var(--on-danger);
    font-weight: 600;
  }

  .flag.solo {
    background: var(--accent);
    color: var(--on-accent);
  }

  .card {
    padding: var(--gap);
    border-radius: var(--radius);
    background: var(--surface);
  }

  h2 {
    margin: 0 0 var(--space);
    font-size: 1.2rem;
  }

  dl {
    display: grid;
    grid-template-columns: max-content 1fr;
    gap: 6px var(--gap);
    margin: 0;
  }

  dt {
    color: var(--line-strong);
  }

  dd {
    margin: 0;
    overflow-wrap: anywhere;
  }

  .swatch {
    display: inline-block;
    width: 12px;
    height: 12px;
    margin-right: 6px;
    border: 1px solid var(--line-strong);
    border-radius: var(--radius);
    vertical-align: -2px;
  }

  .send {
    display: block;
  }

  .warn {
    color: var(--warn);
  }

  .actions {
    display: flex;
    gap: var(--space);
    margin-top: var(--gap);
  }

  .actions button {
    min-width: 96px;
    min-height: max(var(--hit), 48px);
  }

  .actions button.on {
    background: var(--danger-fill);
    border-color: var(--danger-fill);
    color: var(--on-danger);
  }

  .empty {
    padding: var(--gap);
  }
</style>
