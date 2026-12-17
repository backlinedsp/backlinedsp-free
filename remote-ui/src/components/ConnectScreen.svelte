<script lang="ts">
  // Pantalla previa a la conexión: pide el token (lo muestra la app de escritorio) o explica por qué no se pudo
  // conectar. El token también puede llegar en la URL (`?token=`).
  import { t } from '../lib/i18n';
  import type { Model } from '../lib/store';
  import { describeError } from '../lib/store';

  interface Props {
    model: Model;
    initialToken: string;
    onconnect: (token: string) => void;
    onforget: () => void;
  }

  let { model, initialToken, onconnect, onforget }: Props = $props();

  // svelte-ignore state_referenced_locally
  let token = $state(initialToken); // sólo el valor inicial: después manda lo que escribe la persona

  const busy = $derived(model.status === 'connecting' || model.status === 'reconnecting');
  const problem = $derived(model.statusDetail ? describeError(model.statusDetail) : '');
</script>

<main class="connect">
  <h1>{t('remote.app.title')}</h1>

  {#if model.status === 'limit'}
    <p class="notice warn" role="alert">
      {t('remote.connect.limit')}
    </p>
  {:else if model.status === 'rejected' && problem}
    <p class="notice danger" role="alert">{problem}</p>
    {#if model.statusDetail?.code === 'auth.keyChanged'}
      <!-- WS-110: el motor se relanzó con otra llave; la anterior ya no vale, así que se borra y se pide la nueva. -->
      <button type="button" class="primary" onclick={onforget}>{t('remote.connect.rescan')}</button>
    {/if}
  {:else if busy}
    <p class="notice" role="status">{t('remote.connect.connecting')}</p>
  {:else}
    <p class="muted">{t('remote.connect.hint')}</p>
  {/if}

  <form
    onsubmit={(event) => {
      event.preventDefault();
      if (token.trim()) onconnect(token.trim());
    }}
  >
    <label for="token">{t('remote.connect.token')}</label>
    <input
      id="token"
      class="mono"
      type="text"
      bind:value={token}
      autocomplete="off"
      autocapitalize="off"
      autocorrect="off"
      spellcheck="false"
      inputmode="text"
      placeholder={t('remote.connect.token.placeholder')}
    />
    <div class="actions">
      <button class="primary" type="submit" disabled={token.trim().length === 0}>{t('remote.connect.connect')}</button>
      {#if model.status !== 'idle'}
        <button type="button" onclick={onforget}>{t('remote.connect.cancel')}</button>
      {/if}
    </div>
  </form>
</main>

<style>
  .connect {
    max-width: 520px;
    margin: 0 auto;
    padding: calc(var(--space) * 4) calc(var(--space) * 2);
    display: flex;
    flex-direction: column;
    gap: calc(var(--space) * 2);
  }

  h1 {
    margin: 0;
    font-size: 1.6rem;
  }

  p {
    margin: 0;
  }

  form {
    display: flex;
    flex-direction: column;
    gap: var(--space);
  }

  input {
    min-height: var(--hit);
    padding: 0 calc(var(--space) * 2);
    border: 1px solid var(--border);
    border-radius: var(--radius);
    background: var(--surface);
    font-size: 1.1rem;
  }

  .actions {
    display: flex;
    gap: var(--space);
  }

  .notice {
    padding: var(--space) calc(var(--space) * 2);
    border: 1px solid var(--border);
    border-radius: var(--radius);
  }

  .notice.warn {
    border-color: var(--warn);
    color: var(--warn);
  }

  .notice.danger {
    border-color: var(--danger);
    color: var(--danger);
  }
</style>
