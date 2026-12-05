<script lang="ts">
  // Icono propio (ADR-0010, decisión 5): el trazado SVG de la rejilla de 24 px que usa el escritorio, con trazo de 1,75
  // y extremos redondos. Hereda el color del texto (`currentColor`). Sin etiqueta es decorativo; con ella, un `img`.
  import { ICON_STROKE, iconSpec, type IconName } from '../lib/icons';

  interface Props {
    name: IconName;
    size?: number;
    label?: string;
  }

  let { name, size = 24, label }: Props = $props();

  const spec = $derived(iconSpec(name));
</script>

<svg
  class="icon"
  width={size}
  height={size}
  viewBox="0 0 24 24"
  role={label ? 'img' : undefined}
  aria-label={label}
  aria-hidden={label ? undefined : 'true'}
  focusable="false"
>
  <path
    d={spec.d}
    fill={spec.style === 'stroke' ? 'none' : 'currentColor'}
    stroke={spec.style === 'fill' ? 'none' : 'currentColor'}
    stroke-width={ICON_STROKE}
    stroke-linecap="round"
    stroke-linejoin="round"
  />
</svg>

<style>
  .icon {
    flex: 0 0 auto;
    display: block;
  }
</style>
