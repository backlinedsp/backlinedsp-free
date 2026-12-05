<script lang="ts">
  // WS-153 (fase c): hoja de cortes de audio del remoto (resumen del panel del escritorio, sin el historial completo): total y
  // «desde», «Poner a cero» (vale con SHOW), desglose por causa con su frase, último corte, lo que no cuenta, el consejo según
  // la causa y el dispositivo, y «Exportar informe». Panel que ocupa el contenido en el teléfono (sin velo, entre las dos barras) o 480 px a la derecha en
  // tablet; se cierra con «Cerrar», con Esc o con el contador. Textos y reglas en `lib/cuts.ts` (espeja al escritorio).
  import {
    CAUSES,
    INTERRUPTION_SENTENCE,
    NOT_COUNTED_NOTE,
    OLD_ENGINE_TEXT,
    STARTUP_SENTENCE,
    adviceFor,
    backendKindOf,
    causeCount,
    causeName,
    causeSentence,
    dominantCause,
    emptyText,
    isMacBackend,
    lastAgeMs,
    lastDetailText,
    lastText,
    resetDoneText,
    resetEnabled,
    sinceText
  } from '../lib/cuts';
  import type { Model, RemoteStore } from '../lib/store';
  import Icon from './Icon.svelte';

  interface Props {
    model: Model;
    store: RemoteStore;
    onclose: () => void;
  }

  let { model, store, onclose }: Props = $props();

  let nowMs = $state(store.now());
  $effect(() => {
    const timer = setInterval(() => (nowMs = store.now()), 1000);
    return () => clearInterval(timer);
  });

  const audio = $derived(model.rack.audio);
  const cuts = $derived(audio?.cuts ?? null);
  const stopped = $derived(!audio || audio.state === 'closed');
  const mac = $derived(isMacBackend(audio?.backend ?? ''));
  const dominant = $derived(cuts ? dominantCause(cuts) : null);
  const age = $derived(cuts ? lastAgeMs(cuts, nowMs, model.panicClock) : null);
  const advice = $derived(
    cuts
      ? adviceFor(cuts, backendKindOf(audio?.backend ?? ''), {
          showMode: model.rack.showLocked,
          bufferSize: audio?.bufferSize ?? 0,
          bufferSizes: audio?.bufferSizes ?? [],
          sampleRate: audio?.sampleRate ?? 0
        })
      : null
  );

  async function reset() {
    const result = await store.resetXruns();
    if (result) store.toast('info', resetDoneText(localHhmm()));
  }

  function localHhmm(): string {
    const d = new Date(store.now());
    return `${String(d.getHours()).padStart(2, '0')}:${String(d.getMinutes()).padStart(2, '0')}`;
  }

  function onkeydown(event: KeyboardEvent) {
    if (event.key === 'Escape') onclose();
  }
</script>

<svelte:window {onkeydown} />

<div class="sheet" role="dialog" aria-label="Cortes de audio">
  <header>
    <h2>Cortes de audio (xruns)</h2>
    <button class="close" onclick={onclose} aria-label="Cerrar el panel de cortes"><Icon name="close" size={20} />Cerrar</button>
  </header>

  <div class="body">
    {#if cuts && stopped}
      <p class="muted">El audio no está en marcha. Abre un dispositivo en Canales › Dispositivo, en el escritorio.</p>
    {:else if cuts}
      <div class="summary">
        <span class="big mono" class:warn={cuts.total > 0}>{cuts.total}</span>
        <div class="summary-text">
          {#if cuts.known && cuts.total === 0}
            <span>{emptyText(cuts.since)}</span>
          {:else}
            <strong>{cuts.total === 1 ? 'corte de audio' : 'cortes de audio'}</strong>
            {#if cuts.since}<span class="muted">{sinceText(cuts.since)}</span>{/if}
          {/if}
        </div>
      </div>
      {#if cuts.known || cuts.total > 0}
        <div class="actions">
          <button class="action" disabled={!resetEnabled(cuts)} onclick={reset}><Icon name="undo" size={20} />Poner a cero</button>
          {#if cuts.known}<span class="caption muted">Se guardan en el historial.</span>{/if}
        </div>
      {/if}

      {#if !cuts.known}
        <p class="muted">{OLD_ENGINE_TEXT}</p>
      {:else}
        <p class="caption muted">{NOT_COUNTED_NOTE}</p>
        <ul class="causes">
          {#each CAUSES as cause (cause)}
            {@const n = causeCount(cuts, cause)}
            <li class:dominant={dominant === cause}>
              <span class="n mono">{n}</span>
              <div>
                <strong>{causeName(cause, mac)}</strong>
                {#if dominant === cause}<span class="caption tag">la más frecuente</span>{/if}
                <p class="muted">{causeSentence(cause)}</p>
                <span class="bar" aria-hidden="true"><span class="fill" style:width={cuts.total > 0 ? `${Math.round((100 * n) / cuts.total)}%` : '0%'}></span></span>
              </div>
            </li>
          {/each}
        </ul>

        <div class="last">
          {#if cuts.last && age !== null}
            <strong>{lastText(cuts.last, age, mac)}</strong>
            {#if lastDetailText(cuts.last, audio?.sampleRate ?? 0)}<span class="caption muted">{lastDetailText(cuts.last, audio?.sampleRate ?? 0)}</span>{/if}
          {:else}
            <span class="muted">Todavía no ha habido ningún corte</span>
          {/if}
        </div>

        {#if cuts.startup === 0 && cuts.interruptions === 0}
          <p class="caption muted">Nada aparte: 0 al arrancar · 0 parones</p>
        {:else}
          <h3 class="caps">No cuentan en el total</h3>
          <ul class="causes aside">
            <li><span class="n mono">{cuts.startup}</span><div><strong>Al arrancar el audio</strong><p class="caption muted">{STARTUP_SENTENCE}</p></div></li>
            <li><span class="n mono">{cuts.interruptions}</span><div><strong>Parones del sistema</strong><p class="caption muted">{INTERRUPTION_SENTENCE}</p></div></li>
          </ul>
        {/if}

        {#if advice}
          <div class="advice">
            <strong>Qué probar primero</strong>
            {#if advice.mode !== 'causes'}
              <p class="muted">{advice.text}</p>
            {:else}
              {#each advice.items as item (item.cause)}
                {#if advice.items.length > 1}<span class="caption muted">{causeName(item.cause, mac)}</span>{/if}
                <p>{item.main}</p>
                {#if item.then.length}
                  <strong class="muted">Después:</strong>
                  <ul>{#each item.then as step (step)}<li class="muted">{step}</li>{/each}</ul>
                {/if}
              {/each}
              {#if advice.pointsToDevice}
                <p class="caption muted">Estos cambios se hacen desde el escritorio, en Canales › Dispositivo.</p>
              {/if}
            {/if}
          </div>
        {/if}
      {/if}
    {:else}
      <p class="muted">El motor no publica el estado del audio.</p>
    {/if}

    <button class="action export" onclick={() => store.exportDiagnostics()}><Icon name="folder" size={20} />Descargar informe</button>
  </div>
</div>

<style>
  /* WS-179: la hoja es un panel dentro de la región de contenido de App.svelte (`.stage`, position: relative), no una capa
     `fixed` sobre la ventana, y no lleva velo: sólo ocupa el hueco entre la barra superior y la inferior, así que no puede
     cubrir PÁNICO, SHOW ni los cues de la barra, ni las pestañas. En Directo no se abre (`cutsSheetAllowed`). Se cierra con
     «Cerrar», con Esc o con el botón del contador. */
  .sheet {
    position: absolute;
    z-index: 5;
    top: 0;
    left: 0;
    right: 0;
    bottom: 0;
    display: flex;
    flex-direction: column;
    background: var(--surface);
    border: 1px solid var(--line-strong);
  }

  /* Pantalla ancha (tablet, escritorio): hoja de 480 px a la derecha, bajo la barra. */
  @media (min-width: 700px) {
    .sheet {
      left: auto;
      width: min(480px, 90%);
      border-radius: var(--radius) 0 0 0;
    }
  }

  header {
    flex: 0 0 auto;
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: var(--space);
    padding: var(--space) var(--margin);
    border-bottom: 1px solid var(--line);
  }

  h2 {
    margin: 0;
    font-size: var(--em-heading);
  }

  h3 {
    margin: var(--gap) 0 0;
  }

  .close,
  .action {
    min-height: var(--ctl);
    min-width: 88px;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    gap: 6px;
  }

  .body {
    flex: 1 1 auto;
    overflow-y: auto;
    padding: var(--margin);
    display: flex;
    flex-direction: column;
    gap: var(--gap);
  }

  .summary {
    display: flex;
    align-items: center;
    gap: var(--gap);
  }

  .summary-text {
    display: flex;
    flex-direction: column;
  }

  .big {
    font-size: var(--em-value-large);
    color: var(--fg);
  }

  .big.warn {
    color: var(--danger-text);
  }

  .actions {
    display: flex;
    align-items: center;
    gap: var(--gap);
    flex-wrap: wrap;
  }

  .muted {
    color: var(--fg-2);
  }

  .caption {
    font-size: var(--em-caption);
    color: var(--fg-3);
  }

  p {
    margin: 0;
  }

  .causes {
    list-style: none;
    margin: 0;
    padding: 0;
    display: flex;
    flex-direction: column;
    gap: var(--gap);
  }

  .causes li {
    display: flex;
    gap: var(--gap);
    padding: var(--space) var(--space) var(--space) var(--gap);
    border-left: 3px solid transparent;
  }

  .causes li.dominant {
    border-left-color: var(--fg);
  }

  .n {
    flex: 0 0 3ch;
    text-align: right;
    font-size: var(--em-value);
  }

  .tag {
    margin-left: var(--space);
  }

  .bar {
    display: block;
    height: 4px;
    margin-top: var(--space);
    border-radius: var(--radius);
    background: var(--surface-3);
    overflow: hidden;
  }

  .fill {
    display: block;
    height: 100%;
    background: var(--fg-2);
  }

  .last {
    display: flex;
    flex-direction: column;
  }

  .aside .n {
    color: var(--fg-2);
  }

  .advice {
    display: flex;
    flex-direction: column;
    gap: var(--space);
    padding: var(--gap);
    border-radius: var(--radius);
    background: var(--surface-2);
  }

  .advice ul {
    margin: 0;
    padding-left: 1.2em;
  }

  .export {
    align-self: flex-start;
  }
</style>
