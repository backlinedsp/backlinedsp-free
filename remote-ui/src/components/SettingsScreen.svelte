<script lang="ts">
  // Ajustes del remoto (WS-051 b): por ahora sólo el informe de diagnóstico. El botón pide `diagnostics.report` al motor
  // y descarga el `.md` en el navegador, siempre desde un clic. Vale también en modo SHOW (sólo lee).
  import { DIAGNOSTICS_EXPORT_LABEL, DIAGNOSTICS_PRIVACY_NOTICE } from '../lib/diagnostics';
  import type { Appearance, DensityChoice, ThemeChoice } from '../lib/appearance';
  import type { Model, RemoteStore } from '../lib/store';
  import { THEMES } from '../lib/themes.generated';

  interface Props {
    store: RemoteStore;
    /** Para «Últimos avisos» (texto completo de lo que se recortó en pantalla). */
    model: Model;
    appearance: Appearance;
    onappearance: (next: Appearance) => void;
  }

  let { store, model, appearance, onappearance }: Props = $props();

  // Mismo orden y nombres que Ajustes › Apariencia del escritorio (themes.json). WS-180 (e): el tema antiguo «Consola»
  // choca de nombre con la dirección visual «Consola» (que vive en los dos Clásicos): se rotula «Consola (v2)»; su clave
  // interna (`consola`) no cambia.
  const themes: { value: ThemeChoice; label: string }[] = (['estudio', 'escenario', 'consola', 'dark', 'light'] as ThemeChoice[]).map(
    (value) => ({ value, label: value === 'consola' ? `${THEMES[value].label} (v2)` : THEMES[value].label })
  );
  const densities: { value: DensityChoice; label: string }[] = [
    { value: 'auto', label: 'Automática' },
    { value: 'touch', label: 'Táctil (56 px)' },
    { value: 'normal', label: 'Normal (44 px)' }
  ];

  let busy = $state(false);
  let lastFile = $state<string | null>(null);

  async function exportReport() {
    busy = true;
    try {
      lastFile = (await store.exportDiagnostics()) ?? lastFile;
    } finally {
      busy = false;
    }
  }
</script>

<section class="settings" aria-label="Ajustes">
  <h2 class="caps">Apariencia</h2>
  <div class="choices" role="group" aria-label="Tema">
    {#each themes as option (option.value)}
      <button aria-pressed={appearance.theme === option.value} class:selected={appearance.theme === option.value} onclick={() => onappearance({ ...appearance, theme: option.value })}>
        {option.label}
      </button>
    {/each}
  </div>
  <div class="choices" role="group" aria-label="Densidad">
    {#each densities as option (option.value)}
      <button aria-pressed={appearance.density === option.value} class:selected={appearance.density === option.value} onclick={() => onappearance({ ...appearance, density: option.value })}>
        {option.label}
      </button>
    {/each}
  </div>
  <p class="muted">Automática elige Normal con ratón y Táctil en una tablet.</p>

  <h2 class="caps">Diagnóstico</h2>
  <p class="muted">
    Un archivo de texto con la versión, el audio, los plugins y los últimos avisos, para mandarlo si algo falla en un bolo.
  </p>
  <button class="primary export" onclick={exportReport} disabled={busy} aria-describedby="diagnostics-privacy">
    {busy ? 'Pidiendo el informe…' : DIAGNOSTICS_EXPORT_LABEL}
  </button>
  <p class="notice" id="diagnostics-privacy">{DIAGNOSTICS_PRIVACY_NOTICE}</p>
  {#if lastFile}<p class="muted" role="status">Último informe: <span class="mono">{lastFile}</span></p>{/if}

  <h2 class="caps">Últimos avisos</h2>
  {#if model.toastLog.length === 0}
    <p class="muted">Todavía no ha habido ningún aviso.</p>
  {:else}
    <ul class="log">
      {#each model.toastLog as entry (entry.id)}
        <li class:safety={entry.safety}>{entry.text}</li>
      {/each}
    </ul>
  {/if}
</section>

<style>
  .settings {
    max-width: 640px;
    margin: 0 auto;
    padding: calc(var(--space) * 2);
    display: flex;
    flex-direction: column;
    align-items: flex-start;
    gap: calc(var(--space) * 1.5);
  }

  h2 {
    margin: 0;
  }

  p {
    margin: 0;
  }

  .choices {
    display: flex;
    flex-wrap: wrap;
    gap: var(--space);
  }

  .choices .selected {
    background: var(--accent);
    color: var(--on-accent);
    border-color: var(--accent);
    font-weight: 600;
  }

  .export {
    min-height: var(--hit);
    padding: 0 calc(var(--space) * 3);
  }

  .log {
    margin: 0;
    padding-left: 1.2em;
    display: flex;
    flex-direction: column;
    gap: var(--space);
    overflow-wrap: anywhere;
  }

  .log .safety {
    font-weight: 600;
  }

  .notice {
    color: var(--accent-text);
    font-weight: 600;
  }
</style>
