<script lang="ts">
  // Directo del remoto (WS-114 e, con lo mismo que WS-084 en el escritorio): el snapshot actual y el siguiente con un
  // disparo grande, ‹ ›, un medidor por canal, el pánico y el estado del motor. Sólo manda órdenes que SHOW no bloquea
  // (`snapshot.recall`, `panic.set`), así que funciona igual con el modo SHOW activo.
  import { t } from '../lib/i18n';
  import { panicLiveLabel } from '../lib/panic';
  import { engineLine, projectLive } from '../lib/live';
  import { audioStatusText } from '../lib/projection';
  import type { Model, RemoteStore } from '../lib/store';
  import Meter from './Meter.svelte';

  interface Props {
    model: Model;
    store: RemoteStore;
  }

  let { model, store }: Props = $props();

  const rack = $derived(model.rack);
  const live = $derived(projectLive(rack));
  const line = $derived(engineLine(rack, audioStatusText(rack.audio)));
  const linked = $derived(model.status === 'connected');
</script>

<section class="live" aria-label={t('remote.mode.live')}>
  <p class="engine muted" role="status">{line}</p>

  <div class="now">
    <button class="step" aria-label={t('remote.cue.prev')} disabled={!live.canStep} onclick={() => store.stepSnapshot(-1)}>‹</button>
    <div class="current" aria-live="polite" style:--snap={live.current?.snapshot.color ?? 'var(--line-strong)'}>
      <small class="muted">{t('remote.live.now')}</small>
      <strong class="title">{live.current ? t('remote.cue.numbered', { number: live.current.number, name: live.current.snapshot.name }) : t('remote.live.noCue')}</strong>
    </div>
    <button class="step" aria-label={t('remote.cue.next')} disabled={!live.canStep} onclick={() => store.stepSnapshot(1)}>›</button>
  </div>

  <button
    class="fire primary"
    disabled={!live.next}
    aria-label={live.next ? t('remote.live.fire.a11y', { name: live.next.snapshot.name }) : t('remote.live.noNext')}
    onclick={() => live.next && store.recallSnapshot(live.next.snapshot.id)}
  >
    <small>{live.current ? t('remote.live.next') : t('remote.live.first')}</small>
    <strong>{live.next ? t('remote.cue.numbered', { number: live.next.number, name: live.next.snapshot.name }) : t('remote.live.noMore')}</strong>
  </button>

  <div class="meters" role="group" aria-label={t('remote.live.meters')}>
    {#each rack.channels as channel, index (channel.id)}
      <div class="strip" class:inactive={!channel.active} class:muted-ch={channel.mute}>
        <div class="well">
          <Meter bus={store.meters} width={18} label={t('remote.channel.meterOut', { name: channel.name })} pick={(frame) => frame.channels.get(channel.id)} showClip={false} />
        </div>
        <span class="num">{index + 1}</span>
        <span class="name" style:border-color={channel.color ?? 'var(--line-strong)'}>{channel.name}</span>
        {#if channel.mute}<span class="flag">{t('remote.channel.mute.letter')}</span>{/if}
        {#if channel.solo}<span class="flag solo">{t('remote.channel.solo.letter')}</span>{/if}
      </div>
    {/each}
  </div>

  <!-- Comparte con el de la barra el estado de armado (store.panicTap). Sin enlace lo dice en el propio botón. -->
  <button class="panic" class:on={rack.panic.on} class:offline={!linked} aria-pressed={rack.panic.on} onclick={() => store.panicTap()}>
    {panicLiveLabel(rack.panic.on, linked)}
  </button>
</section>

<style>
  .live {
    max-width: 960px;
    margin: 0 auto;
    padding: var(--margin);
    display: flex;
    flex-direction: column;
    gap: calc(var(--space) * 2);
  }

  .engine {
    margin: 0;
    text-align: center;
  }

  .now {
    display: flex;
    gap: var(--gap);
    align-items: stretch;
  }

  .step {
    flex: 0 0 auto;
    min-width: 72px;
    min-height: 72px;
    font-size: 2rem;
  }

  .current {
    flex: 1 1 auto;
    display: flex;
    flex-direction: column;
    align-items: center;
    justify-content: center;
    gap: 4px;
    min-width: 0;
    padding: var(--gap);
    border-left: 8px solid var(--snap);
    border-radius: var(--radius);
    background: var(--surface);
    text-align: center;
  }

  .title {
    font-size: 1.5rem;
    overflow-wrap: anywhere;
  }

  .fire {
    min-height: 112px;
    display: flex;
    flex-direction: column;
    align-items: center;
    justify-content: center;
    gap: 6px;
    font-size: 1.2rem;
  }

  .fire strong {
    font-size: 1.8rem;
    overflow-wrap: anywhere;
  }

  .meters {
    display: flex;
    gap: var(--space);
    overflow-x: auto;
  }

  .strip {
    flex: 1 0 72px;
    display: flex;
    flex-direction: column;
    align-items: center;
    gap: 4px;
    padding: var(--space);
    border-radius: var(--radius);
    background: var(--surface);
  }

  .strip.inactive {
    opacity: 0.5;
  }

  .well {
    height: 150px;
  }

  .num {
    font-weight: 600;
  }

  .name {
    max-width: 100%;
    font-size: 0.85rem;
    border-bottom: 3px solid;
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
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

  .panic {
    min-height: 64px;
    background: var(--danger-fill);
    border-color: var(--danger-fill);
    color: var(--on-danger);
    font-weight: 700;
    letter-spacing: 0.05em;
  }

  .panic.offline {
    border-style: dashed;
    border-width: 3px;
  }

  .panic.on {
    outline: 3px solid var(--on-danger);
  }
</style>
