<script lang="ts">
  // Vista Cadena (sólo lectura en v1): los nodos y cables del canal como los dibuja la app de escritorio, más sus
  // envíos y las latencias que publica el motor. Tocar un plugin abre su pantalla de parámetros. Editar el routing
  // (conectar, quitar, sumas) se hace en la app de escritorio.
  import { NODE_WIDTH, chainGeometry, describeEdges, formatLatency, type ChainNode, type ChainView } from '../lib/chain';
  import { formatDb, type ChannelView } from '../lib/projection';
  import { t } from '../lib/i18n';
  import { fitLabel, fitScale, fitSegments, measureWith } from '../lib/text';

  interface Props {
    view: ChainView | undefined;
    channels: ChannelView[];
    selected: string | null;
    onselect: (channelId: string) => void;
    onopenplugin: (pluginId: string) => void;
    onaddplugin: (channelId: string) => void;
  }

  let { view, channels, selected, onselect, onopenplugin, onaddplugin }: Props = $props();

  const geometry = $derived(view ? chainGeometry(view) : null);
  const edgeText = $derived(view ? describeEdges(view) : []);
  const totalLatency = $derived(view ? formatLatency(view.totalLatencyMs) : '');

  // Los textos de los nodos (WS-102): el nombre baja un poco de escala antes de recortarse y se recorta por palabra; la
  // segunda línea quita piezas enteras. El texto completo siempre queda en el `<title>` y en el `aria-label`.
  const NAME_FONT = 15;
  const META_FONT = 12.5;
  const TEXT_WIDTH = NODE_WIDTH - 24;
  let canvasWidth = $state(0);
  let fontsTick = $state(0);
  if (typeof document !== 'undefined') void document.fonts?.ready.then(() => (fontsTick += 1));

  // El lienzo se ajusta al ancho disponible (hasta el 80 % del natural) para que los nodos no queden cortados por el borde.
  const fit = $derived(geometry && canvasWidth > 0 ? Math.min(1, Math.max(0.8, canvasWidth / geometry.width)) : 1);

  interface NodeText {
    name: string;
    nameSize: number;
    meta: string;
  }

  function nodeText(node: ChainNode, parts: string[]): NodeText {
    void fontsTick;
    const family = typeof document === 'undefined' ? 'sans-serif' : getComputedStyle(document.body).fontFamily;
    const nameMeasure = measureWith(`600 ${NAME_FONT}px ${family}`);
    const metaMeasure = measureWith(`400 ${META_FONT}px ${family}`);
    const scale = fitScale(node.label, TEXT_WIDTH, nameMeasure, 0.85);
    const name = fitLabel(node.label, TEXT_WIDTH, (text) => nameMeasure(text) * scale, 1);
    const meta = node.kind === 'plugin' ? fitSegments(parts.length > 0 ? parts : [t('remote.chain.node.tapToOpen')], TEXT_WIDTH, metaMeasure) : { lines: [] as string[] };
    return { name: name.lines[0] ?? '', nameSize: NAME_FONT * scale, meta: meta.lines[0] ?? '' };
  }

  function detailParts(node: ChainNode): string[] {
    const parts: string[] = [];
    if (node.kind === 'plugin') {
      if (node.missing) parts.push(t('remote.chain.node.missing'));
      if (node.bypass) parts.push(t('remote.chain.node.bypass'));
      const latency = formatLatency(node.latencyMs);
      if (latency) parts.push(latency);
      if (node.badge) parts.push(node.badge);
    } else if ((node.kind === 'input' || node.kind === 'output') && node.badge) {
      parts.push(node.badge); // WS-200: el puerto a la vista
    }
    return parts;
  }

  function detail(node: ChainNode): string {
    return detailParts(node).join(' · ');
  }

  function sendMeta(send: { pre: boolean; gainDb: number; mute: boolean }): string {
    const gain = formatDb(send.gainDb);
    if (send.pre) return send.mute ? t('remote.send.meta.preMute', { gain }) : t('remote.send.meta.pre', { gain });
    return send.mute ? t('remote.send.meta.postMute', { gain }) : t('remote.send.meta.post', { gain });
  }

  function openNode(node: ChainNode) {
    if (node.pluginId) onopenplugin(node.pluginId);
  }

  function nodeKey(event: KeyboardEvent, node: ChainNode) {
    if (event.key === 'Enter' || event.key === ' ') {
      event.preventDefault();
      openNode(node);
    }
  }
</script>

<section class="chain" aria-label={t('remote.mode.chain')}>
  <nav class="channels" aria-label={t('remote.chain.channels.a11y')}>
    {#each channels as channel (channel.id)}
      <button
        class="chip"
        class:selected={channel.id === selected}
        aria-pressed={channel.id === selected}
        style:--channel={channel.color ?? 'var(--border)'}
        onclick={() => onselect(channel.id)}
      >
        {channel.name}
      </button>
    {/each}
  </nav>

  {#if !view}
    <p class="muted empty">{t('remote.chain.gone')}</p>
  {:else if geometry}
    <header>
      <h2>{view.name}</h2>
      <div class="badges">
        {#if view.bus}<span class="badge">{t('remote.chain.badge.bus')}</span>{/if}
        {#if view.shape !== 'linear'}<span class="badge">{t('remote.chain.badge.shape', { reason: view.shapeReason })}</span>{/if}
        {#if totalLatency}<span class="badge mono" title={t('remote.chain.latency.title')}>{totalLatency}</span>{/if}
      </div>
      <button onclick={() => onaddplugin(view.channelId)}>{t('remote.chain.addPlugin')}</button>
    </header>

    <div class="canvas" role="group" aria-label={t('remote.chain.canvas.a11y', { name: view.name })} bind:clientWidth={canvasWidth}>
      <svg width={geometry.width * fit} height={geometry.height * fit} viewBox={`0 0 ${geometry.width} ${geometry.height}`} role="img" aria-label={t('remote.channel.chainOf', { name: view.name })}>
        <defs>
          <marker id="arrow" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" orient="auto-start-reverse">
            <path d="M 0 0 L 10 5 L 0 10 z" class="arrow" />
          </marker>
          <marker id="arrow-key" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" orient="auto-start-reverse">
            <path d="M 0 0 L 10 5 L 0 10 z" class="arrow key" />
          </marker>
        </defs>

        {#each geometry.edges as edge (edge.from + '>' + edge.to + (edge.sidechain ? '#sc' : ''))}
          <path d={edge.path} class="edge" class:key={edge.sidechain} class:fixed={edge.fixed} marker-end={edge.sidechain ? 'url(#arrow-key)' : 'url(#arrow)'} />
        {/each}

        {#each view.nodes as node (node.id)}
          {@const rect = geometry.rects[node.id]}
          {@const second = detail(node)}
          {@const text = nodeText(node, detailParts(node))}
          {#if node.kind === 'plugin'}
            <g
              class="node plugin"
              class:bypass={node.bypass}
              class:missing={node.missing}
              role="button"
              tabindex="0"
              aria-label={second ? t('remote.chain.node.openDetail', { name: node.label, detail: second }) : t('remote.chain.node.open', { name: node.label })}
              onclick={() => openNode(node)}
              onkeydown={(event) => nodeKey(event, node)}
            >
              <title>{node.label}{second ? ` · ${second}` : ''}</title>
              <rect x={rect.x} y={rect.y} width={rect.width} height={rect.height} rx="10" />
              <text x={rect.x + 12} y={rect.y + 27} class="name" style:font-size="{text.nameSize}px">{text.name}</text>
              <text x={rect.x + 12} y={rect.y + 48} class="meta">{text.meta}</text>
            </g>
          {:else}
            <g class="node {node.kind}">
              <title>{node.label}</title>
              <rect x={rect.x} y={rect.y} width={rect.width} height={rect.height} rx="10" />
              <text x={rect.x + 12} y={rect.y + rect.height / 2 + 5} class="name" style:font-size="{text.nameSize}px">{text.name}</text>
            </g>
          {/if}
        {/each}
      </svg>
    </div>

    <p class="legend muted">
      <span class="swatch"></span> {t('remote.chain.legend.cable')}
      <span class="swatch key"></span> {t('remote.chain.legend.key')}
      · {t('remote.chain.legend.readOnly')}
    </p>

    {#if view.sends.length > 0}
      <ul class="sends" aria-label={t('remote.channels.card.sends')}>
        {#each view.sends as send (send.id)}
          <li>
            <span>{send.text}</span>
            <span class="muted mono">{sendMeta(send)}</span>
          </li>
        {/each}
      </ul>
    {/if}

    <details class="cables">
      <summary>{t('remote.chain.cables', { n: edgeText.length })}</summary>
      <ul>
        {#each edgeText as line}
          <li>{line}</li>
        {/each}
      </ul>
    </details>
  {/if}
</section>

<style>
  .chain {
    display: flex;
    flex-direction: column;
    gap: calc(var(--space) * 1.5);
    padding: calc(var(--space) * 2);
    min-height: 100%;
  }

  .channels {
    display: flex;
    gap: var(--space);
    overflow-x: auto;
    padding-bottom: 4px;
  }

  .chip {
    flex: 0 0 auto;
    border-top: 5px solid var(--channel);
  }

  .chip.selected {
    background: var(--accent);
    color: var(--on-accent);
    border-color: var(--accent);
    border-top-color: var(--channel);
    font-weight: 600;
  }

  header {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    gap: var(--space) calc(var(--space) * 2);
  }

  h2 {
    margin: 0;
    font-size: 1.25rem;
    overflow-wrap: anywhere;
  }

  .badges {
    display: flex;
    flex-wrap: wrap;
    gap: 4px;
    flex: 1 1 auto;
  }

  .canvas {
    overflow: auto;
    background: var(--surface);
    border: 1px solid var(--border);
    border-radius: var(--radius);
    touch-action: pan-x pan-y; /* el lienzo se desplaza con el dedo; no hay nada que arrastrar */
  }

  svg {
    display: block;
    font-family: var(--font);
  }

  .edge {
    fill: none;
    stroke: var(--text-muted);
    stroke-width: 2;
  }

  .edge.fixed {
    stroke-width: 1.5;
    opacity: 0.7;
  }

  .edge.key {
    stroke: var(--warn);
    stroke-dasharray: 7 5;
  }

  .arrow {
    fill: var(--text-muted);
  }

  .arrow.key {
    fill: var(--warn);
  }

  .node rect {
    fill: var(--surface-2);
    stroke: var(--border);
    stroke-width: 1.5;
  }

  .node.input rect,
  .node.output rect,
  .node.pre rect,
  .node.trim rect {
    fill: var(--bg);
  }

  .node.external rect {
    stroke-dasharray: 5 4;
  }

  .node.plugin {
    cursor: pointer;
  }

  .node.plugin.bypass rect {
    stroke: var(--bypass);
    stroke-width: 3;
  }

  .node.plugin.missing rect {
    stroke: var(--danger);
    stroke-dasharray: 6 4;
    stroke-width: 3;
  }

  .node.plugin:focus-visible {
    outline: none;
  }

  .node.plugin:focus-visible rect {
    stroke: var(--accent);
    stroke-width: 4;
  }

  .name {
    fill: var(--text);
    font-size: 15px;
    font-weight: 600;
  }

  .meta {
    fill: var(--text-muted);
    font-size: 12.5px;
  }

  .legend {
    margin: 0;
    font-size: 0.9rem;
  }

  .swatch {
    display: inline-block;
    width: 22px;
    height: 0;
    margin: 0 4px 3px 8px;
    border-top: 2px solid var(--text-muted);
  }

  .swatch.key {
    border-top: 2px dashed var(--warn);
  }

  .sends {
    list-style: none;
    margin: 0;
    padding: 0;
    display: flex;
    flex-direction: column;
    gap: 6px;
  }

  .sends li {
    display: flex;
    justify-content: space-between;
    gap: var(--space);
    padding: var(--space) calc(var(--space) * 2);
    background: var(--surface);
    border: 1px solid var(--border);
    border-radius: var(--radius);
  }

  .cables summary {
    min-height: var(--hit);
    display: flex;
    align-items: center;
    cursor: pointer;
  }

  .cables ul {
    margin: 0;
    padding-left: 1.2rem;
  }

  .empty {
    padding: calc(var(--space) * 2);
  }
</style>
