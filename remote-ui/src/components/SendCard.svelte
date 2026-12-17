<script lang="ts">
  // Tarjeta de envío (WS-044), de sólo lectura en el remoto: destino, pre/post y nivel. Mide
  // lo mismo que una tarjeta de plugin para que el cálculo de la tira (llena, compacta, «+N») sea el mismo.
  import { formatDb, type SendLine } from '../lib/projection';
  import { t } from '../lib/i18n';
  import Icon from './Icon.svelte';

  interface Props {
    send: SendLine;
    form: 'full' | 'compact';
  }

  let { send, form }: Props = $props();
  const gain = $derived(formatDb(send.gainDb));
</script>

<div class="card" class:compact={form === 'compact'}>
  <span class="box" aria-hidden="true"><Icon name="send" size={22} /></span>
  <span class="text">
    <span class="name">{send.text}</span>
    {#if form === 'full'}
      <span class="meta caption">{send.pre ? (send.mute ? t('remote.send.meta.preMute', { gain }) : t('remote.send.meta.pre', { gain })) : send.mute ? t('remote.send.meta.postMute', { gain }) : t('remote.send.meta.post', { gain })}</span>
    {/if}
  </span>
</div>

<style>
  .card {
    display: flex;
    align-items: center;
    gap: 8px;
    height: var(--card-full);
    min-width: 0;
    padding: 0 6px;
    background: var(--surface);
    border: 1px solid var(--line);
    border-radius: var(--radius);
  }

  .card.compact {
    height: var(--card-compact);
  }

  .box {
    flex: 0 0 auto;
    display: flex;
    align-items: center;
    justify-content: center;
    width: var(--glyph-full);
    height: var(--glyph-full);
    border-radius: var(--radius);
    background: var(--surface-3);
    color: var(--fg-2);
  }

  .compact .box {
    width: var(--glyph-compact);
    height: var(--glyph-compact);
  }

  .text {
    display: flex;
    flex-direction: column;
    min-width: 0;
  }

  .name,
  .meta {
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
  }

  .name {
    font-weight: 600;
    color: var(--fg);
  }
</style>
