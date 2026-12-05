<script lang="ts">
  // Canales del remoto, sólo lectura (WS-114 e): lista de canales y buses con su ficha (nombre, color, trim, entrada y
  // salida, envíos, mute y solo) y la subpestaña Dispositivo (tasa, buffer, latencia, cortes de audio) desde `state.full`. Sin
  // controles de edición. En la tablet, mute y solo se pueden tocar porque ya eran órdenes permitidas del remoto (el
  // Rack las manda, también con SHOW); en el teléfono es sólo lectura. Nada de patch, altas, bajas ni orden.
  import { formatMsValue } from '../lib/format';
  import { bufferText, cutsSinceSuffix, cutsSummaryLine, patchSummary, portsText, projectDevice, sampleRateText, trimText } from '../lib/channels';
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
</script>

<section class="channels" aria-label="Canales">
  <div class="tabs" role="tablist">
    <button role="tab" aria-selected={sub === 'channels'} class:selected={sub === 'channels'} onclick={() => (sub = 'channels')}>Canales</button>
    <button role="tab" aria-selected={sub === 'device'} class:selected={sub === 'device'} onclick={() => (sub = 'device')}>Dispositivo</button>
    <span class="grow"></span>
    <span class="muted count">{channels.length} {channels.length === 1 ? 'canal' : 'canales'}</span>
  </div>
<p class="note muted">
    {#if interactive}Desde el remoto sólo Mute y Solo; {showLocked ? 'con SHOW activo el patch y la estructura están bloqueados en el equipo, y ' : ''}el resto se cambia en el escritorio.{:else}Sólo lectura: {showLocked ? 'con SHOW activo el patch y la estructura están bloqueados en el equipo. ' : ''}los cambios se hacen desde el escritorio.{/if}
  </p>

  {#if sub === 'channels'}
    <div class="body">
      <ul class="list" aria-label="Lista de canales">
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
          <li class="muted empty">La sesión no tiene canales.</li>
        {/each}
      </ul>

      {#if selected}
        <article class="card" aria-label={`Ficha de ${selected.name}`}>
          <h2>{selected.bus ? 'Bus' : 'Canal'} {channels.indexOf(selected) + 1} · {selected.name}</h2>
          {#if !selected.active}<p class="warn">Fuera del límite de la edición: este canal no procesa audio.</p>{/if}
          <dl>
            <dt>Nombre</dt>
            <dd>{selected.name}</dd>
            <dt>Color</dt>
            <dd><span class="swatch" style:background={selected.color ?? 'transparent'}></span>{selected.color ?? 'sin color'}</dd>
            <dt>Fader</dt>
            <dd class="mono">{trimText(selected.gainDb)}</dd>
            {#if !selected.bus}
              <dt>Entrada</dt>
              <dd>{portsText(selected.inputs) || 'sin entrada'}</dd>
            {/if}
            <dt>Salida</dt>
            <dd>{portsText(selected.outputs) || 'sin salida'}</dd>
            <dt>Envíos</dt>
            <dd>
              {#if selected.sends.length === 0}{selected.bus ? 'Recibe los envíos de otros canales' : 'Sin envíos'}{:else}
                {#each selected.sends as send (send.id)}<span class="send">{send.text} · {send.pre ? 'pre' : 'post'}-fader</span>{/each}
              {/if}
            </dd>
            <dt>Cadena</dt>
            <dd>{selected.slots.length} {selected.slots.length === 1 ? 'plugin' : 'plugins'}</dd>
          </dl>
          <div class="actions">
            <button aria-pressed={selected.mute} class:on={selected.mute} disabled={!interactive} onclick={() => store.setChannelMute(selected.id, !selected.mute)}>Mute</button>
            <button aria-pressed={selected.solo} class:on={selected.solo} disabled={!interactive} onclick={() => store.setChannelSolo(selected.id, !selected.solo)}>Solo</button>
          </div>
        </article>
      {/if}
    </div>
  {:else}
    <article class="card device" aria-label="Dispositivo de audio">
      {#if device}
        <h2 class="caps">Dispositivo de audio</h2>
        <dl>
          <dt>Estado</dt>
          <dd class:warn={device.state !== 'running'}>{device.stateText}</dd>
          <dt>Dispositivo</dt>
          <dd>{device.deviceName || '(ninguno)'}{device.backend ? ` · ${device.backend}` : ''}</dd>
          {#if device.inputDevice && device.outputDevice && device.inputDevice !== device.outputDevice}
            <dt>Entrada</dt>
            <dd>{device.inputDevice}</dd>
            <dt>Salida</dt>
            <dd>{device.outputDevice}</dd>
          {/if}
          <dt>Frecuencia de muestreo</dt>
          <dd class="mono">{sampleRateText(device.sampleRate)}</dd>
          <dt>Buffer</dt>
          <dd class="mono">{bufferText(device)}</dd>
          <dt>Latencia informada</dt>
          <dd class="mono">{device.reportedLatencyMs > 0 ? formatMsValue(device.reportedLatencyMs) : 'sin dato'}</dd>
          <dt>CPU</dt>
          <dd class="mono">{device.cpuPercent} %</dd>
          <dt>Cortes de audio</dt>
          <dd class="mono" class:warn={device.xruns > 0}>{device.xruns}{cutsSinceSuffix(device.cuts)}</dd>
          {#if cutsSummaryLine(device.cuts)}
            <dt>Por causa</dt>
            <dd>{cutsSummaryLine(device.cuts)}. Toca el contador de la barra para ver qué probar.</dd>
          {/if}
          {#if device.inputNames.length}
            <dt>Entradas físicas</dt>
            <dd>{device.inputNames.join(' · ')}</dd>
          {/if}
          {#if device.outputNames.length}
            <dt>Salidas físicas</dt>
            <dd>{device.outputNames.join(' · ')}</dd>
          {/if}
          {#if device.lastError}
            <dt>Error</dt>
            <dd class="warn">{device.lastError}</dd>
          {/if}
        </dl>
        {#if model.rack.listen.known}
          <h2 class="caps">Escucha (auriculares)</h2>
          <p>{listenSummary(model.rack.listen, formatDb)}</p>
          <p class="muted">La salida de la escucha se elige en el escritorio, en Canales › Dispositivo.</p>
        {/if}
        <p class="muted">El dispositivo, la frecuencia y el buffer se cambian desde el escritorio.</p>
      {:else}
        <p class="muted">El motor no publica el estado del audio.</p>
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
