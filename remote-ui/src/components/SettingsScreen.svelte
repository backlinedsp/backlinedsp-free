<script lang="ts">
  // Ajustes del remoto (WS-051 b): por ahora sólo el informe de diagnóstico. El botón pide `diagnostics.report` al motor
  // y descarga el `.md` en el navegador, siempre desde un clic. Vale también en modo SHOW (sólo lee).
  import { diagnosticsExportLabel, diagnosticsPrivacyNotice } from '../lib/diagnostics';
  import { locale, t } from '../lib/i18n';
  import { languageOptions } from '../lib/language';
  import type { Appearance, DensityChoice, ThemeChoice } from '../lib/appearance';
  import type { Model, RemoteStore } from '../lib/store';

  interface Props {
    store: RemoteStore;
    /** Para «Últimos avisos» (texto completo de lo que se recortó en pantalla). */
    model: Model;
    appearance: Appearance;
    onappearance: (next: Appearance) => void;
    /** WS-344: elegir idioma. Al instante y sin confirmar: la página se repinta sin reiniciar nada. */
    onlanguage: (code: string) => void;
  }

  let { store, model, appearance, onappearance, onlanguage }: Props = $props();
  const languages = languageOptions();

  // Mismo orden y nombres que Ajustes › Apariencia del escritorio. Los nombres salen del catálogo (`remote.settings.theme.*`) para
  // que cambien con el idioma; WS-180 (e): el tema antiguo «Consola» se rotula «Consola (v2)»; su clave interna (`consola`) no cambia.
  const themes: { value: ThemeChoice; label: string }[] = [
    { value: 'estudio', get label() { return t('remote.settings.theme.estudio'); } },
    { value: 'escenario', get label() { return t('remote.settings.theme.escenario'); } },
    { value: 'consola', get label() { return t('remote.settings.theme.consola'); } },
    { value: 'dark', get label() { return t('remote.settings.theme.dark'); } },
    { value: 'light', get label() { return t('remote.settings.theme.light'); } }
  ];
  const densities: { value: DensityChoice; label: string }[] = [
    { value: 'auto', get label() { return t('remote.settings.density.auto'); } },
    { value: 'touch', get label() { return t('remote.settings.density.touch'); } },
    { value: 'normal', get label() { return t('remote.settings.density.normal'); } }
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

<section class="settings" aria-label={t('remote.nav.settings')}>
  <h2 class="caps">{t('remote.settings.appearance')}</h2>
  <div class="choices" role="group" aria-label={t('remote.settings.theme')}>
    {#each themes as option (option.value)}
      <button aria-pressed={appearance.theme === option.value} class:selected={appearance.theme === option.value} onclick={() => onappearance({ ...appearance, theme: option.value })}>
        {option.label}
      </button>
    {/each}
  </div>
  <div class="choices" role="group" aria-label={t('remote.settings.density')}>
    {#each densities as option (option.value)}
      <button aria-pressed={appearance.density === option.value} class:selected={appearance.density === option.value} onclick={() => onappearance({ ...appearance, density: option.value })}>
        {option.label}
      </button>
    {/each}
  </div>
  <p class="muted">{t('remote.settings.density.hint')}</p>

  <h2 class="caps">{t('remote.settings.language')}</h2>
  <div class="choices" role="group" aria-label={t('remote.settings.language')}>
    {#each languages as option (option.code)}
      <button lang={option.code} aria-pressed={$locale === option.code} class:selected={$locale === option.code} onclick={() => onlanguage(option.code)}>
        {option.name}
      </button>
    {/each}
  </div>
  <p class="muted">{t('remote.settings.language.hint')}</p>

  <h2 class="caps">{t('remote.settings.diagnostics')}</h2>
  <p class="muted">
    {t('remote.settings.diagnostics.hint')}
  </p>
  <button class="primary export" onclick={exportReport} disabled={busy} aria-describedby="diagnostics-privacy">
    {busy ? t('remote.settings.diagnostics.requesting') : diagnosticsExportLabel()}
  </button>
  <p class="notice" id="diagnostics-privacy">{diagnosticsPrivacyNotice()}</p>
  {#if lastFile}<p class="muted" role="status">{t('remote.settings.diagnostics.last')} <span class="mono">{lastFile}</span></p>{/if}

  <h2 class="caps">{t('remote.settings.notices')}</h2>
  {#if model.toastLog.length === 0}
    <p class="muted">{t('remote.settings.notices.none')}</p>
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
