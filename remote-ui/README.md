# BacklineDSP remoto web

Cliente web de BacklineDSP (WS-037, licencia MIT). Una tablet de la misma red abre el navegador, se conecta al motor por el
**mismo protocolo WebSocket** que la UI de escritorio (`docs/protocol.md`) y maneja el Rack: mute y trim de cada canal,
bypass y parámetros de cada plugin, recall de snapshots y modo SHOW. No hay backend propio: el motor sirve los estáticos
por HTTP en el mismo puerto que el WebSocket. No muestra editores nativos de plugins (no pueden salir del proceso del
motor), sólo la pantalla genérica de parámetros.

**v2 (WS-082, 0.10.0-beta.2).** El Rack tiene la misma identidad que el escritorio: tarjetas de plugin con miniatura o glifo
de familia, mini-paneles de parámetros clave con «+N más», «+N» de tarjetas ocultas, fader y medidores grandes, barras con
iconos propios, IBM Plex embebida y los tokens de ADR-0010 en oscuro y claro. Ver «Diseño v2» más abajo.

Entrega (a): Rack, Plugin (parámetros), Snapshots, barra superior, conexión por token y 1 cliente en Free. Entrega (b):
vista **Cadena** (sólo lectura), **biblioteca** de plugins con escaneo, **PWA** ("añadir a pantalla de inicio") y pulido
táctil; el QR de emparejamiento lo muestra la app de escritorio (Ajustes, ver más abajo).

## Requisitos

- Node 22 o superior y npm (probado con Node 26 y npm 12). Sólo hace falta para construir y probar; el motor no usa Node.
- Para la prueba contra el motor: `backlinedsp-free` compilado (`tools/build.sh --target backlinedsp-free`).

## Comandos (siempre dentro de `remote-ui/`)

| Comando | Qué hace |
|---|---|
| `npm ci` | instala las dependencias exactas de `package-lock.json` |
| `npm run build` | construye `dist/` e imprime el tamaño JS+CSS en gzip (límite 300 KB; falla si lo supera; las fuentes woff2 no cuentan) |
| `npm test` | tests unitarios con vitest (protocolo, JSON Patch, proyección, política SHOW, store, configuración, y los de la v2: iconos, tokens, heurística de claves, disposición de la tira, miniaturas, medidores, barras) |
| `npm run check` | comprueba tipos de `src/lib` con `tsc` (los `.svelte` los valida el compilador de Svelte al construir) |
| `npm run test:e2e` | arranca `backlinedsp-free --headless` con carpeta de datos temporal y puerto libre, y prueba la app contra él |
| `npm run dev` | servidor de desarrollo de Vite; apunta al motor con `?engine=127.0.0.1:9470&token=...` |

`dist/` no va a git. Con `-DBACKLINEDSP_BUILD_REMOTE_UI=ON`, CMake ejecuta `npm ci && npm run build` y copia `dist/` a
`remote-ui/` junto a `backlinedsp-free`, que es donde el motor lo busca (`tools/package.sh` también lo incluye si existe).

## Probarlo en una tablet

1. Construye el remoto (`npm run build`) y deja `dist/` junto al ejecutable como `remote-ui/` (o arranca el motor con
   `--remote-ui=<ruta a remote-ui/dist>`).
2. Arranca el motor: `backlinedsp-free --headless` (o la app de escritorio).
3. **Con la app de escritorio (lo normal)**: botón **Ajustes** de la barra inferior (o la paleta de comandos, Ctrl/Cmd+K,
   "Emparejar una tablet"). Activa "Permitir tablets en la red local": la app y las tablets conectadas se cortan un
   instante y reconectan solas. El panel muestra la dirección `http://<IP>:<puerto>/` y un **código QR** con
   `http://<IP>:<puerto>/?token=<token>`: escanéalo con la cámara de la tablet y se abre el remoto ya conectado. Al
   terminar, vuelve a desactivar el interruptor. El ajuste se guarda en `prefs.json` de la carpeta de datos del usuario.
4. **Sin la app de escritorio** (motor `--headless`): `backlinedsp-cli cmd network.set '{"lan":true}'`, la dirección en
   `state.network.addresses` y `state.network.port`
   (`curl -H "Authorization: Bearer <token>" http://127.0.0.1:9470/api/state`) y el token en `engine.json`
   (`%LOCALAPPDATA%\BacklineDSP` en Windows, `~/Library/Application Support/BacklineDSP` en macOS).
5. El **token** es la llave de acceso: quien lo tenga controla el motor, así que no lo publiques ni lo dejes en una
   captura. El motor genera uno nuevo en cada arranque (una tablet emparejada ayer tendrá que escanear otra vez).
6. Sin QR: en la tablet abre `http://<IP del PC>:<puerto>/` y escribe el token (el panel de escritorio lo enseña con
   "Mostrar token"). La app guarda el token en el navegador y lo quita de la dirección.
   El sistema puede pedir permiso la primera vez que el motor escuche en la red (cortafuegos de Windows).
7. Para dejar la LAN cerrada otra vez: el mismo interruptor, o `backlinedsp-cli cmd network.set '{"lan":false}'`.

### Añadir a la pantalla de inicio (PWA)

La app trae manifiesto (`manifest.webmanifest`), iconos y `theme-color`; abierta desde el icono se ve a pantalla completa,
sin barras del navegador, en vertical y apaisado.

- **iPad / iPhone (Safari)**: Compartir, "Añadir a pantalla de inicio". iOS guarda el almacenamiento de la app instalada
  aparte del de Safari: la primera vez que se abra desde el icono pedirá el token (o escanea el QR con la cámara).
- **Android (Chrome)**: menú, "Añadir a pantalla de inicio" o "Instalar aplicación".
- **Arranque sin red (service worker)**: `sw.js` guarda sólo la cáscara (página, JS, CSS, iconos) para que la app abra
  aunque la tablet no vea la red; el estado del motor **nunca** se guarda (el WebSocket y `/api/*` no pasan por él y la
  dirección con `?token=` jamás se cachea). Los navegadores sólo permiten service workers en https o `localhost`, y el
  motor sirve HTTP en la LAN (https queda para post-v1): por HTTP la app funciona igual, pero sin ese arranque offline.
  Una actualización llega sola al volver a abrir la app con red.

## Vistas

| Pestaña | Qué hace |
|---|---|
| Rack | una tira por canal (número, nombre, origen), tarjetas de plugin con su mini-panel, «+N», envíos, fader de trim, medidores IN y OUT y M, S y B |
| Cadena | nodos y cables del canal como en la app de escritorio (entrada, plugins, sumas, pre, trim, salida; key en línea discontinua), envíos y latencias; **sólo lectura**, tocar un plugin abre sus parámetros |
| Plugins | catálogo con búsqueda (sin tildes), filtros por formato y efectos, **escaneo** con progreso y cancelar, y "Añadir a" canal y posición; nada se carga con un toque suelto: se elige y se confirma con "Añadir" |
| Snapshots | recall, anterior y siguiente, guardar, actualizar, borrar |

En modo SHOW los controles que el motor bloquea (cargar plugins, borrar o actualizar snapshots) se ven atenuados.

## Diseño v2 (WS-082)

- **Tokens y densidad.** `src/theme.css` repite los colores de `Tokens.h` (oscuro y claro, `data-theme`) y las métricas de
  ADR-0010 por densidad (`data-density`). `src/lib/design.ts` es su espejo en TypeScript y un test comprueba que coinciden y
  que todo texto da 4,5:1 sobre las cuatro superficies. Táctil (56 px) es la densidad por defecto; con `pointer: fine`
  (ratón) se elige Normal (44 px). Tema y densidad se cambian en Ajustes y se guardan en el navegador
  (`src/lib/appearance.ts`).
- **Fuentes.** IBM Plex Sans (Regular, SemiBold) y Mono (SemiBold) en woff2, subconjunto Latin-1 oficial de IBM
  (`@ibm/plex-sans` 1.1.0 y `@ibm/plex-mono` 2.5.0), en `src/fonts/`, 61 116 bytes en total. Vite las copia a
  `dist/assets/` con hash y el service worker las guarda al usarlas. Nunca se carga nada de internet. Licencia OFL 1.1 en
  `public/fonts/OFL.txt`. Para actualizarlas: `npm pack @ibm/plex-sans@<versión> @ibm/plex-mono@<versión>` en una carpeta
  temporal y copiar los `*-Latin1.woff2` de `fonts/split/woff2/` (no se añade ninguna dependencia al proyecto). No se
  generan subconjuntos propios: el nombre «Plex» es reservado y el escritorio usa las fuentes sin modificar.
- **Iconos.** `src/lib/icons.ts` trae los 45 trazados SVG de `core/ui/include/backlinedsp/ui/IconData.h`. Un test lee ese
  archivo y comprueba nombre, estilo y trazado; si el escritorio cambia un icono hay que regenerar `icons.ts`.
- **Tarjeta de plugin** (`PluginCard.svelte`): llena (68 px en Táctil, 56 en Normal) o compacta (56 y 44), con el color de
  familia (`src/lib/family.ts`, espejo de `pluginFamily` y `glyphText`), estado (bypass, inactivo, fallo, cargando) con
  palabra o icono, «formato · latencia · fabricante» y botón B. Un toque abre el mini-panel, un doble toque y «⋯» abren la
  pantalla de plugin. El menú de pulsación larga del escritorio no existe en el remoto: lo cubre la pantalla de plugin.
- **Mini-panel** (`MiniPanel.svelte`, `ParamBar.svelte`): de 2 a 8 parámetros clave. La heurística (`src/lib/keyParams.ts`) es
  la misma tabla y orden que `KeyParamsLogic.cpp`, con tests de paridad copiados de `Ws074Tests.cpp`. El remoto no conoce el
  perfil del usuario ni los plugins fijados (viven en archivos de la UI de escritorio): siempre usa la heurística. La barra
  arrastra en relativo (modo fino con Mayúsculas o un segundo dedo), alterna interruptores y listas de hasta 4 opciones con
  un toque, y vuelve al valor por defecto con doble toque; manda `param.gesture` y `param.set` por el mismo camino que la
  pantalla de plugin.
- **Tira** (`ChannelColumn.svelte`) y topes: `src/lib/stripLayout.ts` es `layoutStrip` de `StripLayout.cpp` (llena, compacta,
  «+N», mini-panel en línea, zona «Añadir») con el alto de la ventana. Sin scroll vertical dentro de la tira. **Vertical de
  tablet: desplazamiento horizontal con encaje** (cada tira mide al menos 220 px en Táctil, caben 3 en 768 px). Se descartó
  partir en dos filas porque cada fila tendría la mitad de alto útil y no cabrían ni dos tarjetas llenas.
- **Medidores.** El remoto manda `meters.subscribe` (puntos `in`, `channel`, `out` y `plugin`, 30 Hz) una vez por conexión.
  Las tramas van a un bus aparte (`MeterBus`), no al estado: cada medidor repinta sólo su `div`, como mucho una vez por
  fotograma. Pico retenido 1,5 s y clip 2 s (un toque en el medidor lo apaga). Con audio simulado no hay señal.
- **Miniaturas.** `plugins[id].thumbnail {revision…}` dice si hay y cuál es la revisión. `src/lib/thumbnails.ts` pide
  `plugin.thumbnail {nodeId, maxWidth}` (ancho de la caja por el `devicePixelRatio`, múltiplos de 64, 64 a 640) una vez por
  revisión, sólo con la tarjeta a la vista (`IntersectionObserver`). Caché en memoria con tope de 64 imágenes o 4 MB (la
  menos usada sale primero), una sola revisión por plugin, y `plugin.noThumbnail` se recuerda por revisión para no repetir.
  Las filas de la biblioteca usan la miniatura de catálogo por `ref` (`ref:FORMATO:uid`).
- **Barras.** Superior: snapshot con color y «sig.: … · N cambios» (`src/lib/snapshotDiff.ts`, con los valores que el motor
  ya publica), estado «48 kHz · 64 · CPU 23 %» con xruns, SHOW y PÁNICO (`src/lib/bars.ts` fija el recorte por ancho: nombre
  del show, estado, «sig.: …»; SHOW y PÁNICO nunca ceden; en teléfono SHOW va sólo con icono). Inferior: Rack, Cadena,
  Plugins, Snapshots y Ajustes con icono y rótulo, o todos sólo con icono si no caben.
- **Pantalla de plugin.** Cabecera con miniatura o glifo, familia, formato y latencia; sección Clave primero y el resto en
  grupos plegables por el prefijo «Grupo|Nombre»; B. No hay A/B (vive en el escritorio) ni «Escuchar sin plugin»: el
  protocolo sólo tiene `plugin.bypass`.
- **Biblioteca.** Filas con caja de identidad, «fabricante · familia», latencia y formato. Se sigue eligiendo y confirmando
  con «Añadir»; no hay arrastre en el remoto.

## Táctil

- Objetivos de 56 px (nunca por debajo de 44 px); nada depende de `:hover`.
- Los deslizadores usan eventos de puntero con captura y `touch-action: none`: al arrastrar con el dedo la página no se
  desplaza aunque el dedo se desvíe. WS-277 (c): sólo el pulgar agarra (zona invisible de al menos el tamaño táctil) y se arrastra sin saltar; un toque en la pista no hace nada ni manda nada, y el doble toque del fader sólo vale sobre el pulgar. El agarre es del dedo que lo abrió (`pointerId`) y se cierra con `pointerup`, `pointercancel`, `lostpointercapture`, al desactivarse o desmontarse; un cambio de tamaño o de posición, o un desplazamiento de la página, a mitad del arrastre no mueve el valor (`src/lib/sliderGesture.ts`).
- Vertical (390×844, 768×1024) y apaisado (1024×768): las capturas se generan con
  `node scripts/capture.mjs <carpeta>` (y `-v2` para la segunda versión; con `Emulation.setTouchEmulationEnabled` la app elige Táctil, sin él Normal).

Free admite **un** remoto a la vez. Si hay otro conectado, la app lo dice ("Sólo 1 remoto en Free") y reintenta cada
pocos segundos. La app de escritorio y `backlinedsp-cli` desde la misma máquina no cuentan: el motor considera "local" al
que presenta el token de `engine.json` desde 127.0.0.1 **y no se declara `remote`**; la app web siempre se declara
`remote`.

## Cómo está hecho

- `src/lib/protocol.ts`: conexión (hello con token, `state.full`, deltas con control de revisión, `result` por id, latido
  `ping` cada 333 ms, reconexión con backoff de 100 ms a 2 s). No toca el DOM.
- `src/lib/jsonpatch.ts`: subconjunto de JSON Patch (add, replace, remove) inmutable, como el que genera el motor.
- `src/lib/projection.ts`: proyección del documento de estado a vistas (equivalente a `StateProjection.cpp`).
- `src/lib/showPolicy.ts`: comandos que bloquea el modo SHOW (misma lista que `ShowMode.h` y `ShowModePolicy.h`).
- `src/lib/store.ts`: estado de la app y comandos; solo pinta lo confirmado por el motor.
- `src/theme.css` y `src/lib/design.ts`: tokens de diseño v2 (oscuro y claro, contraste AA, Táctil 56 px y Normal 44 px, Plex).
- `src/lib/cards.ts`, `keyParams.ts`, `family.ts`, `stripLayout.ts`, `thumbnails.ts`, `meters.ts`, `bars.ts`, `snapshotDiff.ts`,
  `paramControl.ts`, `appearance.ts`, `icons.ts`: lógica pura de la v2 (sin DOM), cada una con su test en `tests/`.
- `src/lib/chain.ts`: vista Cadena (nodos, cables, columnas por orden topológico y geometría del lienzo SVG; equivalente a `ChainState.cpp`).
- `src/lib/library.ts`: catálogo (`plugins.catalog`), búsqueda y estado del escaneo (`state.scanner`).
- `src/lib/i18n.ts`: `t(clave, argumentos)` (marcadores `{nombre}`, plurales por `count`, reserva `idioma → en → es`, pseudo-idioma
  `qps-ploc`) y el store `locale` (WS-311, ADR-0019). Los textos viven en `../i18n/remote/<idioma>.json`; `scripts/i18n.mjs` (lo
  lanzan `npm run dev|build|test|check`) genera `src/i18n.generated/catalogs.ts` y la lista `PUBLISHED_LANGUAGES` desde
  `../i18n/languages.json`. `?lang=en` o `?lang=qps-ploc` en la dirección fuerzan un idioma (petición explícita).
  `node scripts/capture-mock.mjs <carpeta>` fotografía Rack, Directo y Cues por idioma sin el motor real.
- `src/lib/slider.ts`: matemática del deslizador táctil. `src/lib/pwa.ts` y `public/sw.js`: registro y service worker.
- `public/`: manifiesto, service worker e iconos (`node scripts/make-icons.mjs` los regenera, sin dependencias).
- La vista actual queda en la dirección (`#snapshots`, `#plugin/pl2`, `#chain/ch1`, `#library/ch2`), así recargar o compartir
  el enlace vuelve a ella.

## Seguridad

El `Origin` de la página debe ser el propio motor (mismo `Host`) o de loopback; el token del `hello` es obligatorio. El
motor sirve los estáticos con `X-Content-Type-Options: nosniff`, `Referrer-Policy: no-referrer` y una CSP restrictiva, y
rechaza rutas con `..`. HTTPS queda fuera de v1 (texto plano en la LAN: usa una red de confianza).
