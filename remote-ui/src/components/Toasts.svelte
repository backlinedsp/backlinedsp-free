<script lang="ts">
  // Avisos breves (errores de comandos, avisos del motor). WS-179: nunca tapan un control de directo ni mueven el contenido.
  //  - `reserve` (Directo): carril EN FLUJO de alto fijo, la primera fila de `.stage`, haya aviso o no: el contenido no se mueve.
  //  - `float` (resto de vistas): carril absoluto sobre la franja superior de `.stage`, sin ocupar sitio. Ahí no hay controles de
  //    directo (`toastReserved` en lib/liveControls.ts).
  //  - `overlay` (pantalla de conexión, sin controles de directo): flota fija arriba.
  //  - Hasta dos avisos, el de seguridad arriba (`visibleToasts`); no reciben toques; duración 5-15 s según la longitud; si el
  //    texto no cabe se recorta con «… (completo en Ajustes)» y el entero queda en Ajustes › Últimos avisos.
  import { toastDurationMs } from '../lib/liveControls';
  import { displayToastText, toastMaxLines, visibleToasts } from '../lib/toasts';
  import type { RemoteStore, Toast } from '../lib/store';

  interface Props {
    toasts: Toast[];
    store: RemoteStore;
    overlay?: boolean;
    reserve?: boolean;
    float?: boolean;
  }

  let { toasts, store, overlay = false, reserve = false, float = false }: Props = $props();

  const timers = new Map<number, ReturnType<typeof setTimeout>>();
  const shown = $derived(visibleToasts(toasts));
  const maxLines = $derived(toastMaxLines(reserve, shown.length));

  $effect(() => {
    for (const toast of toasts) {
      if (!timers.has(toast.id)) {
        timers.set(
          toast.id,
          setTimeout(() => {
            timers.delete(toast.id);
            store.dismissToast(toast.id);
          }, toastDurationMs(toast.text))
        );
      }
    }
  });
</script>

<div class="lane" class:overlay class:reserve class:float aria-live="polite" style:--lines={maxLines}>
  {#each shown as toast (toast.id)}
    <div class="toast {toast.level}" class:safety={toast.safety}>{displayToastText(toast.text, maxLines)}</div>
  {/each}
</div>

<style>
  .lane {
    flex: 0 0 auto;
    pointer-events: none;
  }

  /* Directo: alto fijo de dos avisos de dos líneas, haya aviso o no (el contenido no se mueve). */
  .lane.reserve {
    min-height: calc(2 * (2 * 1.25 * var(--em-caption, 0.85rem) + 2 * var(--space) + 1px));
  }

  /* Resto de vistas: encima de la franja superior de `.stage`, sin ocupar sitio ni velo. */
  .lane.float {
    position: absolute;
    top: 0;
    left: 0;
    right: 0;
    z-index: 6;
    /* Tope del carril flotante: ~6 líneas entre todos los avisos (el reparto lo hace `toastMaxLines`); lo que sobre se recorta. */
    max-height: calc(6 * 1.25 * var(--em-caption, 0.85rem) + 4 * var(--space) + 4px);
    overflow: hidden;
  }

  /* Sólo la pantalla de conexión: no hay controles de directo debajo. */
  .lane.overlay {
    position: fixed;
    top: 0;
    left: 50%;
    transform: translateX(-50%);
    width: min(560px, calc(100vw - 32px));
    z-index: 10;
  }

  .toast {
    padding: var(--space) calc(var(--space) * 2);
    border-bottom: 1px solid var(--line-strong);
    border-left: 6px solid var(--accent);
    color: var(--fg);
    background: var(--surface-2);
    font-size: var(--em-caption, 0.85rem);
    line-height: 1.25;
    display: -webkit-box;
    -webkit-box-orient: vertical;
    -webkit-line-clamp: var(--lines);
    line-clamp: var(--lines);
    overflow: hidden;
  }

  .toast.warning {
    border-left-color: var(--warn);
  }

  .toast.error {
    border-left-color: var(--danger);
  }

  .toast.safety {
    font-weight: 600;
  }
</style>
