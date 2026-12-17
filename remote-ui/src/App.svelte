<script lang="ts">
  import { onDestroy, onMount } from 'svelte';
  import CortesSheet from './components/CortesSheet.svelte';
  import ChainScreen from './components/ChainScreen.svelte';
  import ChannelColumn from './components/ChannelColumn.svelte';
  import ConnectScreen from './components/ConnectScreen.svelte';
  import LibraryScreen from './components/LibraryScreen.svelte';
  import PluginScreen from './components/PluginScreen.svelte';
  import SettingsScreen from './components/SettingsScreen.svelte';
  import SnapshotsView from './components/SnapshotsView.svelte';
  import Toasts from './components/Toasts.svelte';
  import ChannelsScreen from './components/ChannelsScreen.svelte';
  import LiveScreen from './components/LiveScreen.svelte';
  import MappingScreen from './components/MappingScreen.svelte';
  import ModeBar from './components/ModeBar.svelte';
  import MoreScreen from './components/MoreScreen.svelte';
  import PhoneTabs from './components/PhoneTabs.svelte';
  import TopBar, { type Tab } from './components/TopBar.svelte';
  import { applyDocumentLanguage, languageFromQuery, loadLanguage, preferredLanguages, resolveInitialLanguage, saveLanguage } from './lib/language';
  import { setNumberLanguage } from './lib/format';
  import { locale, setLanguage, t } from './lib/i18n';
  import { CATALOG_LANGUAGES } from './i18n.generated/catalogs';
  import { applyAppearance, loadAppearance, saveAppearance, resolveDensity, themeFromQuery, type Appearance } from './lib/appearance';
  import { topBarLevel } from './lib/bars';
  import { compactFromQuery, historyAction, layoutKind } from './lib/modes';
  import { layoutFor } from './lib/design';
  import { TOKEN_STORAGE_KEY, clientName, engineUrl, forgetToken, migrateLegacyStorage, parseView, resolveToken, viewHash } from './lib/config';
  import { projectChain } from './lib/chain';
  import { projectPlugin } from './lib/projection';
  import { isLockedByShowMode } from './lib/showPolicy';
  import { RemoteStore } from './lib/store';
  import { reconnectingBanner } from './lib/reconnect';
  import { contentInert, isCompactBar, sheetVisible, toastReserved } from './lib/liveControls';

  function localStorageOrNull(): Storage | null {
    try {
      return window.localStorage;
    } catch {
      return null; // modo privado o almacenamiento bloqueado
    }
  }

  const storage = localStorageOrNull();
  migrateLegacyStorage(storage); // WS-230 (d): una sola vez, antes de leer token y apariencia
  const initial = resolveToken(window.location, storage);
  if (initial.cleanedUrl) window.history.replaceState(null, '', initial.cleanedUrl);

  // `?theme=` (WS-116 b) manda sobre lo guardado y se guarda; así el tema elegido en el escritorio se puede abrir en el móvil.
  const queryTheme = themeFromQuery(window.location.search);
  let appearance = $state<Appearance>(
    queryTheme ? { ...loadAppearance(storage), theme: queryTheme } : loadAppearance(storage)
  );
  if (queryTheme) saveAppearance(storage, appearance);
  let width = $state(window.innerWidth);
  let height = $state(window.innerHeight);
  const pointerFine = () => window.matchMedia?.('(pointer: fine)').matches === true;
  const metrics = $derived(layoutFor(resolveDensity(appearance.density, pointerFine())));
  // WS-114 (e): tablet (franja de modos) o teléfono (pestaña inferior). La preferencia «barra compacta» no viaja por el
  // protocolo: se lee de `?compact=1` en la dirección.
  const layout = $derived(layoutKind(width));
  const compactBar = compactFromQuery(window.location.search);

  $effect(() => {
    applyAppearance(document.documentElement, appearance, pointerFine());
  });

  // WS-295 (d) y WS-311: idioma inicial (`?lang=` > navegador > en > es). La petición explícita acepta cualquier catálogo
  // (también el inglés, sin publicar); el navegador sólo los publicados. Se fija antes de pintar nada.
  // WS-344: lo elegido en Ajustes (por dispositivo) va delante del idioma del navegador; `?lang=` manda sobre todo y no se guarda.
  const initialLanguage = resolveInitialLanguage(
    languageFromQuery(window.location.search),
    preferredLanguages(loadLanguage(storage), navigator.languages ?? [navigator.language]),
    undefined,
    CATALOG_LANGUAGES
  );
  applyLanguageEverywhere(initialLanguage);

  /** Cambia el idioma de la interfaz al instante: textos (el `{#key $locale}` repinta), `<html lang>`, título y números. */
  function applyLanguageEverywhere(code: string) {
    setLanguage(code);
    applyDocumentLanguage(document, code); // `<html lang>`, título, descripción y manifiesto
    setNumberLanguage(code === 'qps-ploc' ? 'es' : code); // WS-297: separador decimal y «%» (el pseudo-idioma sale del español)
  }

  /** WS-344: «Idioma» de Ajustes. Sin confirmar ni reiniciar nada: la página se repinta; se guarda sólo en este dispositivo. */
  function chooseLanguage(code: string) {
    applyLanguageEverywhere(code);
    saveLanguage(storage, code);
  }

  function setAppearance(next: Appearance) {
    appearance = next;
    saveAppearance(storage, next);
  }

  function resize() {
    width = window.innerWidth;
    height = window.innerHeight;
  }

  const store = new RemoteStore({ url: engineUrl(window.location), clientName: clientName(navigator.userAgent) });

  const startView = parseView(window.location.hash);
  let lastHash = window.location.hash;
  let tab = $state<Tab>(startView.tab);
  let pluginId = $state<string | null>(startView.plugin);
  // Canal de la vista Cadena y canal destino de la biblioteca; se recuerdan por separado al cambiar de pestaña.
  let chainChannel = $state<string | null>(startView.tab === 'chain' ? startView.channel : null);
  let libraryTarget = $state<string | null>(startView.tab === 'library' ? startView.channel : null);
  let startToken = $state(initial.token ?? '');
  // Hoja de cortes (WS-153/WS-179): se pide desde el contador de la barra y se pinta dentro del contenido; en Directo no se abre.
  let cutsRequested = $state(false);
  const cutsOpen = $derived(sheetVisible(tab, cutsRequested));
  // La hoja es de la vista donde se abrió: al cambiar de vista o de plugin (navegar, «atrás» del navegador, abrir un plugin o
  // una cadena) se cierra, venga el cambio de donde venga. Sólo depende de `tab` y `pluginId`.
  $effect(() => {
    void tab;
    void pluginId;
    cutsRequested = false;
  });

  const plugin = $derived(pluginId ? projectPlugin($store.doc, pluginId) : undefined);
  const chainId = $derived(chainChannel ?? $store.rack.channels[0]?.id ?? null);
  const chain = $derived(chainId ? projectChain($store.doc, chainId) : undefined);
  const loadLocked = $derived($store.rack.showLocked && isLockedByShowMode('plugin.load'));

  /** Cambia de vista (franja, pestaña inferior, «Más» o barra superior); cierra el plugin abierto. */
  function navigate(next: Tab) {
    tab = next;
    cutsRequested = false; // la hoja de cortes es de la vista donde se abrió (WS-179)
    pluginId = null;
  }

  function openChain(channelId: string, _focusPlugin?: string) {
    chainChannel = channelId;
    pluginId = null;
    tab = 'chain';
  }

  function openLibrary(channelId: string | null) {
    libraryTarget = channelId;
    pluginId = null;
    tab = 'library';
  }

  function openPlugin(id: string) {
    pluginId = id;
    tab = 'rack';
  }
  // Hay estado (aunque el enlace esté cayendo): se sigue pintando el Rack con el banner de reconexión.
  const hasState = $derived($store.doc !== null);

  // La vista queda en la dirección (#snapshots, #plugin/pl2): recargar o compartir el enlace vuelve a ella. En el teléfono
  // cada vista nueva es una entrada del historial (WS-114 e): «atrás» vuelve a la vista anterior.
  $effect(() => {
    const channel = tab === 'chain' ? chainChannel : tab === 'library' ? libraryTarget : null;
    const hash = viewHash({ tab, plugin: pluginId, channel });
    const action = historyAction(lastHash, hash, layout);
    lastHash = hash;
    const url = `${window.location.pathname}${window.location.search}${hash}`;
    if (action === 'push') window.history.pushState(null, '', url);
    else if (action === 'replace' && window.location.hash !== hash) window.history.replaceState(null, '', url);
  });

  // «Atrás» del navegador: se vuelve a la vista de esa entrada sin añadir otra.
  function popstate() {
    const view = parseView(window.location.hash);
    lastHash = window.location.hash;
    tab = view.tab;
    pluginId = view.plugin;
    cutsRequested = false;
    if (view.tab === 'chain') chainChannel = view.channel;
    if (view.tab === 'library') libraryTarget = view.channel;
  }

  // WS-110: reloj del banner de reconexión (una vez por segundo, sólo mientras se reconecta).
  let clock = $state(Date.now());
  $effect(() => {
    if ($store.status !== 'reconnecting') return;
    clock = Date.now();
    const timer = setInterval(() => (clock = Date.now()), 1000);
    return () => clearInterval(timer);
  });

  onMount(() => {
    if (startToken) store.connect(startToken);
    window.addEventListener('resize', resize);
    window.addEventListener('popstate', popstate);
    return () => {
      window.removeEventListener('resize', resize);
      window.removeEventListener('popstate', popstate);
    };
  });

  // Las tarjetas necesitan la categoría del catálogo para su familia: se pide una vez al tener estado.
  $effect(() => {
    if (hasState && $store.status === 'connected' && $store.catalog === null && !$store.catalogLoading) void store.loadCatalog();
  });

  onDestroy(() => store.disconnect());

  function connect(token: string) {
    startToken = token;
    try {
      storage?.setItem(TOKEN_STORAGE_KEY, token);
    } catch {
      /* sin almacenamiento: vale para esta sesión */
    }
    store.connect(token);
  }

  function leave() {
    store.disconnect();
    forgetToken(storage);
    startToken = '';
    pluginId = null;
    chainChannel = null;
    libraryTarget = null;
  }
</script>

{#key $locale}
{#if !hasState || $store.status === 'rejected' || $store.status === 'limit'}
  <Toasts toasts={$store.toasts} {store} overlay />
  <ConnectScreen model={$store} initialToken={startToken} onconnect={connect} onforget={leave} />
{:else}
  <div class="app" class:show-on={$store.rack.showLocked}>
    <TopBar
      model={$store}
      {store}
      level={topBarLevel(width)}
      compact={isCompactBar(width)}
      {width}
      {tab}
      cutsOpen={cutsOpen}
      ontogglecuts={() => (cutsRequested = !cutsRequested)}
      ontab={navigate}
      onexit={leave}
    />
    {#if layout === 'tablet'}
      <ModeBar {tab} {width} compact={compactBar} ontab={navigate} />
    {/if}
    {#if $store.status === 'reconnecting'}
      <p class="banner" role="status">
        {reconnectingBanner($store.reconnectingSince, clock)}
      </p>
    {/if}
    <!-- `.stage` es el hueco entre las barras: la hoja de cortes vive aquí dentro y nunca puede cubrir las barras (WS-179). -->
    <div class="stage">
    <Toasts toasts={$store.toasts} {store} reserve={toastReserved(tab)} float={!toastReserved(tab)} />
    <div class="content" class:rackview={tab === 'rack' && !plugin} class:stale={$store.status !== 'connected'} inert={contentInert($store.status, tab)}>
      {#if tab === 'live'}
        <LiveScreen model={$store} {store} />
      {:else if tab === 'channels'}
        <ChannelsScreen model={$store} {store} interactive={layout === 'tablet'} />
      {:else if tab === 'mapping'}
        <MappingScreen model={$store} />
      {:else if tab === 'more'}
        <MoreScreen onopen={navigate} />
      {:else if tab === 'settings'}
        <SettingsScreen {store} model={$store} {appearance} onappearance={setAppearance} onlanguage={chooseLanguage} />
      {:else if tab === 'snapshots'}
        <SnapshotsView rack={$store.rack} {store} />
      {:else if tab === 'chain'}
        <ChainScreen
          view={chain}
          channels={$store.rack.channels}
          selected={chainId}
          onselect={(id) => (chainChannel = id)}
          onopenplugin={openPlugin}
          onaddplugin={openLibrary}
        />
      {:else if tab === 'library'}
        <LibraryScreen model={$store} {store} target={libraryTarget} ontarget={(id) => (libraryTarget = id)} />
      {:else if plugin}
        <PluginScreen {plugin} model={$store} {store} myClientId={$store.welcome?.clientId ?? null} onback={() => (pluginId = null)} />
      {:else}
        <main class="rack" aria-label={t('remote.mode.rack')}>
          {#each $store.rack.channels as channel, index (channel.id)}
            <ChannelColumn
              {channel}
              number={index + 1}
              {store}
              model={$store}
              {metrics}
              clientHeight={height}
              {loadLocked}
              onopenplugin={openPlugin}
              onopenchain={openChain}
              onaddplugin={openLibrary}
            />
          {:else}
            <p class="muted empty">{t('remote.rack.empty')}</p>
          {/each}
        </main>
      {/if}
    </div>
    {#if cutsOpen}
      <CortesSheet model={$store} {store} onclose={() => (cutsRequested = false)} />
    {/if}
    </div>
    {#if layout === 'phone'}
      <PhoneTabs {tab} ontab={navigate} />
    {/if}
  </div>
{/if}
{/key}


<style>
  .app {
    display: flex;
    flex-direction: column;
    height: 100%;
  }

  .stage {
    position: relative;
    flex: 1 1 auto;
    min-height: 0;
    display: flex;
    flex-direction: column;
  }

  .content {
    flex: 1 1 auto;
    min-height: 0;
    overflow: auto;
  }

  /* El Rack no se desplaza en vertical: el alto de cada tira lo reparte `layoutStrip`. */
  .content.rackview {
    overflow: hidden;
    padding: var(--gap) 0;
  }

  .content.stale {
    opacity: 0.5;
  }

  .rack {
    display: flex;
    gap: var(--gap);
    align-items: stretch;
    height: 100%;
    padding: 0 var(--margin);
    overflow-x: auto;
    overflow-y: hidden;
    scroll-snap-type: x proximity; /* en vertical de tablet cada tira "encaja" al desplazar */
  }

  .rack > :global(*) {
    scroll-snap-align: start;
  }

  .banner {
    margin: 0;
    padding: var(--space) calc(var(--space) * 2);
    background: var(--accent);
    color: var(--on-accent);
    font-weight: 600;
  }

  .empty {
    padding: calc(var(--space) * 2);
  }
</style>
