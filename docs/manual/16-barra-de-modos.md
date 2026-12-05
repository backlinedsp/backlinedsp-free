# 16. La barra de modos

*Novedad de la beta.6. Mapping tiene su pantalla desde la beta.7 (capítulo 17) y Canales también (capítulo 18): ya no queda ningún modo sin contenido.*

Bajo la barra superior hay una franja con los **modos** de BacklineDSP. Sustituye a la barra inferior de las betas anteriores y mide
lo mismo, así que la ventana no pierde sitio: en cualquier momento se ve en qué modo está y se puede cambiar con un toque o con una tecla.

![La franja de modos con rótulos, 1366 px, tema oscuro](../versiones/img/0.10.0-beta.6/05-franja-rotulos-normal-oscuro.png)

## Los cinco modos

| Modo | Tecla | Qué es |
|---|---|---|
| **Rack** | `1` | Las tiras de canal con sus tarjetas, los mini-paneles y la salida. |
| **Cadena** | `2` | El camino de la señal de un canal: ramas en paralelo, envíos, key (sidechain) y sumas (capítulo 3). |
| **Cues** | `3` | La pantalla de Cues (capítulo 4). |
| **Canales** | `4` | Lista y ficha de cada canal y bus (nombre, color, fader, patch, envíos, orden) y, en la subpestaña Dispositivo, la interfaz de audio (capítulo 18). |
| **Mapping** | `5` | Todo lo que dispara algo: Program Change, teclas, pánico, mandos y pedales (capítulo 17). |

Los cinco modos se abren siempre, también con el modo SHOW: lo que SHOW bloquea es el contenido (capítulo 5). En Canales, el patch, el
dispositivo y añadir, quitar o mover canales; el nombre, el color, el fader, el mute y el solo siguen disponibles.

**Ya no hay vista Directo.** Se retiró en la beta.20: ver los parámetros clave en grande no aportaba, porque al tocar suele ir directo al plugin. La tecla `6` ya no hace nada.

El modo en el que está se ve resaltado. Si abre el panel de un plugin o la biblioteca, el modo de origen sigue resaltado y la franja
sigue a la vista.

## A la derecha de la franja

De izquierda a derecha: el contador de Free ("N canales · M plugins"), la latencia, el icono de la **biblioteca de plugins**
(abre y cierra el cajón sobre el Rack o la Cadena; con SHOW sale atenuado), el botón de la paleta de comandos y, al final,
el icono de **Ajustes** (también con `Ctrl`+`,`). Con Ajustes abierta, el icono se resalta y vuelve a pulsarlo para cerrarla; elegir un
modo también la cierra. En el extremo derecho está el botón **«?»**, que activa el modo ayuda (capítulo 19).

Si la ventana es estrecha y los rótulos no caben, **todos** los modos pasan a mostrar sólo el icono; después se quita el contador y, por
último, la latencia. Los modos nunca se recortan.

## La línea de motivo

Cuando algo no se puede hacer, la franja de modos lo dice en **una sola línea**, en letra de cuerpo, sin caja. Por ejemplo,
con el modo SHOW activo: «Bloqueado por el modo SHOW: …». La línea se borra sola, y repetir la misma
orden no la apila. El control que tocó se marca un instante. Si el texto es largo, se corta en la última palabra entera que quepa, con «…» pegado a ella.

Así se explica un bloqueo ahora: ya no sale ninguna caja encima de los faders ni de los botones.

![Línea de motivo en la franja de modos con SHOW activo](../versiones/img/0.10.0-beta.27/16-linea-motivo-normal-oscuro.png)

## Ancho mínimo de la ventana

La ventana no se puede hacer más estrecha que un mínimo, y ese mínimo depende de la densidad y del tamaño del texto
(«Ajustes › Apariencia»), porque la barra superior tiene que caber entera, con el indicador de solos y el de avisos. Con
«Muy grande», la ventana crece sola hasta ese ancho. Son los anchos mínimos de la versión 0.10.0-beta.26:

| Densidad | Texto normal | Texto grande | Texto muy grande |
|---|---:|---:|---:|
| Compacto | 1024 px | 1024 px | 1024 px |
| Normal | 1024 px | 1038 px | 1129 px |
| Táctil | 1180 px | 1188 px | 1308 px |

Si la pantalla es más pequeña que ese mínimo, la ventana se ajusta al área útil de la pantalla. En ese caso no cabe todo: la
barra superior se ajusta como puede, el indicador de solos se encoge hasta donde llega y puede tapar parte de ▶ o del número
del cue. Con una pantalla de 1366 px de ancho, todas las letras caben.

![Ventana al mínimo con letra muy grande, Normal, con tres solos y SHOW](../versiones/img/0.10.0-beta.27/16-ventana-minima-xl-normal-oscuro.png)

![La franja de modos con sólo iconos](../versiones/img/0.10.0-beta.6/05-franja-iconos-normal-oscuro.png)

### Barra de modos compacta

En "Ajustes", sección "Apariencia" (capítulo 9), la opción **Barra de modos compacta (sólo iconos)** fuerza los iconos aunque haya sitio.
La franja mide lo mismo: la opción sólo quita los rótulos. Se aplica al momento y se guarda. Con el modo SHOW activo es de sólo lectura,
como el resto de Apariencia.

![La franja compacta](../versiones/img/0.10.0-beta.6/05-franja-compacta-sola-normal-oscuro.png)

## El panel de un plugin y la biblioteca son capas

El panel de edición de un plugin (capítulo 11) y el cajón de la biblioteca no son modos: se abren **sobre** el modo desde el que los
llamó. `Esc` o "Volver" regresan a ese modo (por ejemplo, a la Cadena). Si pulsa otro modo con una capa abierta, la capa se cierra y el
editor del plugin se oculta, sin cerrarse.

![El panel de un plugin sobre la Cadena](../versiones/img/0.10.0-beta.6/05-franja-panel-sobre-cadena-normal-oscuro.png)

- **Desde la Cadena**, "+ Plugin" abre el cajón de la biblioteca **sobre la Cadena**, que sigue a la vista. El plugin elegido se añade
  detrás del nodo seleccionado (al final si no hay un plugin seleccionado) y se vuelve a la Cadena.
- **Ajustes, la paleta, el emparejado de tablets y el aviso de cierre** tapan el panel de un plugin. El editor del plugin es una ventana
  del motor, así que BacklineDSP la oculta mientras esas capas están abiertas y la vuelve a mostrar, ajustada al hueco, al cerrarlas. Si
  cambia la densidad, el tamaño del texto o el tema con Ajustes abierta, el editor reaparece en el hueco nuevo.

![Ajustes sobre el panel de un plugin: el editor está oculto](../versiones/img/0.10.0-beta.6/08-ajustes-sobre-panel.png)

Las ventanas flotantes (capítulo 11) no se ocultan con las capas: sólo al minimizar la aplicación.

## El modo SHOW bloquea el contenido, no la navegación

Con SHOW activo **todos los modos se abren**, también con las teclas `1` a `5` y desde la paleta. Lo que cambia es el contenido de cada uno:

| Modo | Con SHOW |
|---|---|
| Rack | Parámetros, bypass, mute, fader y solo siguen funcionando. Mover o cargar plugins está bloqueado. "+N" abre la Cadena en sólo lectura. |
| Cadena | Sólo lectura: el routing y la carga de plugins están bloqueados. |
| Cues | Cargar un cue, su color y su Program Change siguen funcionando. La tecla, actualizar y borrar están bloqueados. |

Lo bloqueado sale atenuado y, al tocarlo, explica el motivo en la línea de la franja de modos. La biblioteca de plugins no se abre con SHOW. El botón SHOW y el botón
PÁNICO están siempre a la vista, y el pánico, los botones ‹ › de cue y el recall funcionan en cualquier modo, también con un panel abierto.

![La Cadena con SHOW: la franja accesible y el contenido bloqueado](../versiones/img/0.10.0-beta.6/05-franja-show-cadena-normal-oscuro.png)

**En el remoto** (capítulo 15) los modos son los del escritorio más su propio Directo: una franja en la tablet y una pestaña inferior (Directo, Cues, Rack, Más) en el teléfono; Canales y Mapping son de sólo lectura.

El motor es quien impone el bloqueo: aunque otro programa o el remoto intenten un comando bloqueado, el motor responde "show.locked".

## Teclas

`1` a `5` cambian de modo cuando no hay un campo de texto con el foco. Si un cue tiene como tecla de disparo un dígito, esa tecla
carga el cue y no cambia de modo. Con el foco en el editor de un plugin (su propia ventana), las teclas son del plugin. Ver el
capítulo 6.

Versión del manual: 0.10.0-beta.5 (capítulo 16 añadido en la beta.6)
