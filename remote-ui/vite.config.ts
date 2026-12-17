import { defineConfig } from 'vitest/config';
import { svelte } from '@sveltejs/vite-plugin-svelte';

// El motor sirve `dist/` en `/` y `/assets/*`; las rutas relativas (`base: './'`) permiten abrirlo también desde
// cualquier otra carpeta mientras se desarrolla.
export default defineConfig({
  base: './',
  plugins: [svelte()],
  build: {
    outDir: 'dist',
    emptyOutDir: true,
    target: 'es2020',
    sourcemap: false,
    cssCodeSplit: false,
    reportCompressedSize: true
  },
  test: {
    include: ['tests/**/*.test.ts'],
    setupFiles: ['tests/setup.ts'], // vuelve a `es` antes de cada caso (ADR-0019 §12)
    environment: 'node',
    testTimeout: 20000,
    hookTimeout: 30000
  }
});
