# 0. Ediciones y versiones

BacklineDSP Free es gratuita y de código abierto (AGPLv3). No limita la cantidad de canales ni de plugins, ni la calidad
del audio, y no muestra marcas de agua. Sólo admite un remoto (tablet) a la vez.

Está prevista una edición de pago, BacklineDSP Pro, con funciones adicionales.

## Qué incluye BacklineDSP Free

| Función | Free |
|---|---|
| Canales de entrada y salida | sin límite |
| Plugins cargados | sin límite |
| Formatos de plugin | VST3 y CLAP en Windows; AU en macOS |
| Vista Rack y vista Cadena | sí |
| Routing libre: paralelos, envíos, sidechain | sí |
| Compensación de latencia (PDC) | sí |
| Cues | lista, recall total y Program Change MIDI |
| MIDI learn y OSC | sí |
| Modo SHOW | sí |
| Remotos web (tablets) | 1 a la vez |
| Importar y exportar cadenas de Reaper (`.RfxChain`) | sí |
| Temas y tamaños de interfaz | sí |

## Qué trae cada versión

Los estados son **en beta** y **en desarrollo**.

| Versión | Estado | BacklineDSP Free |
|---|---|---|
| 0.9.0-beta.1 | en beta | Motor de audio, 4 canales, routing libre, plugins VST3 y CLAP, snapshots, remoto de 1 cliente, instalador sin firma |
| 0.9.0-beta.2 | en beta | Botón de pánico, latencia visible y presupuesto, informe de diagnóstico, medida de loopback, pantalla completa del editor |
| 0.10.0-beta.1 | en beta | Interfaz v2: Rack con tarjetas, mini-paneles y arrastre; Cadena v2; pantalla de plugin v2; Snapshots v2; carpetas de escaneo y tamaño de texto |
| 0.10.0-beta.2 | en beta | Editor propio del plugin por defecto; biblioteca como cajón con miniaturas reales; barras v2; remoto v2 |
| 0.10.0-beta.3 | en beta | Vista Directo (en evaluación); colecciones de plugins; plantillas de canal y «Copiar cadena a…»; remoto móvil pulido |
| 0.10.x | en desarrollo | Pruebas con interfaz de audio, instalador para macOS y firma de código |
| 0.10.0-beta.9 | en beta | Cortes de audio explicados (panel, consejo e historial), ayuda en pantalla y modo «?», ojo de ventana flotante en el Rack y la Cadena, PÁNICO más seguro con campos, menús y capas abiertas; routing y monitor de procesos sólo en el motor |
| 0.10.0-beta.10 | en beta | Rediseño visual «Consola» completo (Rack, tira, módulo de plugin, Cadena, resto de vistas y remoto), bypass a un toque desde la Cadena y arreglo del primer plano al cerrar la ventana flotante de un plugin |
| 0.10.0-beta.11 | en beta | Sin límite de canales ni de plugins (un remoto), pestaña «Procesos» en el panel de cortes, silencio real con el fader en el mínimo, envíos que nacen cerrados y tope de +6 dB en el motor |
| 0.10.0-beta.12 | en beta | Ayuda flotante sólo con «?» y con detalle por bloque en la Cadena, arranque y escaneo robustos ante archivos dañados, cues que conservan los datos de versiones posteriores, licencias de terceros dentro del paquete |
| 0.10.0-beta.13 | sustituida | Correctiva: sin cierre con canales conectados a puertos que el dispositivo no tiene, canal nuevo con una entrada que exista, cualquier canal se puede quitar |
| 0.10.0-beta.14 | en beta | La Cadena como una consola: ramas en paralelo desde el menú del plugin, key elegida en el compresor, ruta al pie de cada tira con «Va a» |
| 0.10.0-beta.15 | en beta | La Cadena sólo con lo de dentro del canal y columna «Salida y envíos» con un fader de envío por bus |
| 0.10.0-beta.16 | en beta | Grupos en «Va a», miniaturas en la Cadena, acceso rápido a la pantalla de plugin desde el Rack, «+ Bus de efecto» y «Recibe de» |
| 0.10.0-beta.17 | en beta | Pantalla de plugin con laterales plegables, ganancia de entrada y de salida de la cadena, toma de cada envío, avisos de routing |
| 0.10.0-beta.18 | en beta | Ganancia de entrada como fader, sin ganancia de salida en la interfaz, nodo «SALIDA» como selector |
| 0.10.0-beta.19 | en beta | Bancos de faders y vista general de medidores en el Rack, nombre del canal como botón, faders de tres tamaños, «Escuchar entrada», sin ganancia de salida en el motor, instalador que avisa |
| 0.10.0-beta.20 | en beta | Nodos de la Cadena proporcionados, números de dB en todos los faders, canal sin plugins en la pantalla de plugin, «Escuchar sin plugin» sin editar la sesión, se retira la vista Directo |
| 0.10.0-beta.21 | en beta | Biblioteca como lateral en la pantalla del canal, escuchas con un clic, ganancia de entrada hasta +12 dB, latencia en el nodo de salida, avisos uno a la vez con resumen de carga, el motor reabre la interfaz si se cierra sola, la sesión conserva lo que no entiende |
| 0.10.0-beta.22 | en beta | Correctiva de la beta.21: tras editar un canal, el ojo de otro plugin ya no reabre sobre el Rack la carátula del canal editado antes |
| 0.10.0-beta.23 | en beta | Cerrar guarda la sesión sólo si hay cambios (también los hechos en la carátula de un plugin) y conserva una copia del original corregido; las sesiones de una versión más nueva no se sobrescriben y sus cambios se recuperan |
| 0.10.0-beta.24 | en beta | La pantalla de plugin tiene un solo botón «Flotante» y ya no avisa al encender «Escuchar sin plugin», «Escuchar entrada», el solo ni al pasar de A a B; guardar no lee entero el archivo de destino y sólo protege sesiones de una versión más nueva |
| 0.10.0-beta.26 | en beta | El producto pasa a llamarse BacklineDSP (antes Workstage): ejecutables `backlinedsp-free` y `backlinedsp-cli`; sesiones `.backline` (las `.wstage` se importan); datos trasladados de `%LOCALAPPDATA%\Workstage` al primer arranque; instalador que va al lado de Workstage |

## Cómo leer el número de versión

- El número tiene la forma `MAYOR.MENOR.PARCHE`. Por ejemplo, `0.10.0`.
- El sufijo `-beta.3` indica una versión de prueba: la tercera beta de la 0.10.0.
- Las versiones `0.x` están en beta y pueden cambiar. La 1.0.0 será la primera versión pública.
- Para ver la versión instalada, abra "Ajustes", sección "Datos y sesión" (capítulo 9).

Versión del manual: 0.10.0-beta.26
