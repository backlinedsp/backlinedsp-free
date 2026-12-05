# 4. Cues

Un cue guarda un estado de la sesión: ganancia y mute de cada canal, bypass y parámetros de cada plugin, y niveles de envío.
Sirve para cambiar de canción o de escena con un solo gesto.

## Pantalla de cues

Pulse «Cues» en la franja de modos (o la tecla `3`). La lista está a la izquierda, con número, nombre y color. El detalle está a la derecha:
qué canales y plugins incluye y sus disparadores. La barra superior siempre muestra el cue activo, y debajo "sig.: …" con el
siguiente.

![Cues: qué cambiará antes del recall, Normal, tema oscuro](../versiones/img/0.10.0-beta.8/28-cues-que-cambiara-normal-oscuro.png)

Tocar una fila sólo la selecciona. Para cargar un cue use uno de estos botones, así evita cargarlo por error:

- "▶" de la fila.
- "Recall" en el detalle.
- "◀" y "▶" de la barra superior o de la pantalla.

## Qué cambiará

Antes de cargar un cue puede ver qué va a cambiar. Seleccione una fila (no se carga nada) y mire el detalle de la derecha:

- **Qué cambiará (12)**: una línea por canal con etiquetas cortas: `mute`, `fader +2.0 dB`, `bypass EQ voz`, `3 parámetros`,
  `1 envío`. Cada etiqueta lleva icono y texto.
- **Mostrar todo** despliega cada cambio con su valor actual y el del cue. Los parámetros se muestran en porcentaje del
  rango y la diferencia en puntos.
- El botón pasa a **Recall (12 cambios)**. Si no hay nada que cambiar, se llama "Recall".
- Si el cue nombra un plugin o canal que ya no existe, aparece en **Faltan en la sesión**.

Si selecciona el cue activo, la lista se llama **Cambios desde el recall**: lo que ha tocado en directo desde que lo
cargó. El botón **Actualizar con estos cambios** los guarda en el cue.

Sólo se comparan los valores que el cue guarda. Las diferencias muy pequeñas (menos de 0,05 dB en un fader o envío, o
medio por ciento del rango en un parámetro continuo) no cuentan.

### Vista previa en el Rack

Mantenga pulsado **▶** (o **◀**) de la barra superior medio segundo. Las tiras marcan con un punto ámbar los plugins, faders,
mutes y envíos que cambiarían. No se aplica nada: al soltar, los puntos desaparecen. Un toque corto sigue cargando el cue.

![Vista previa del recall en el Rack, con los puntos ámbar](../versiones/img/0.10.0-beta.8/30-rack-vista-previa-recall-normal.png)

En pantallas pequeñas (Táctil, 1024 px) los disparadores se pliegan detrás de **Disparadores · mostrar** para dejar sitio a
la lista. Púlselo para abrirlos.

## Crear, actualizar y borrar

- **Guardar nuevo**: crea un cue con el estado actual.
- **Actualizar**: sustituye el contenido del cue seleccionado por el estado actual. Pasa a ser el activo.
- **Renombrar**: cambia el nombre en línea. "Aceptar" confirma y "Cancelar" descarta.
- **Borrar (mantén 1 s)**: mantenga pulsado el botón durante 1 segundo. Un toque no borra nada.
- **Color**: la pantalla ofrece una paleta de ocho colores para el cue y un botón «Sin color» junto a «Renombrar». El color se guarda con el cue.

En modo SHOW, "Actualizar" y "Borrar" quedan bloqueados. Ver el capítulo 5.

## Recall

Free hace un recall total: al cargar un cue, se aplican todos sus valores de una vez.

*Pendiente de verificar con interfaz de audio*: si la interfaz de audio se desconecta un momento y vuelve sola, los cambios
que hace mientras tanto (un cue, un control MIDI o un cambio en el editor del plugin) se conservan al volver el sonido. Un
cambio hecho desde el propio plugin justo antes de que vuelva el sonido puede perderse. Se ha comprobado con un motor de
prueba, no con una interfaz real.

## Disparar con teclado

Cada cue puede tener una tecla de disparo, que se guarda en la sesión. Por ejemplo, `F1` o `ctrl+1`.

**Asignarla desde la pantalla de Cues**:

1. Seleccione el cue y busque el botón «Tecla: F5» (o «Sin tecla») en el bloque de disparadores, encima del Program Change.
2. Pulse el botón. Pasa a «Pulsa una tecla…» y la pantalla se queda con todo el teclado.
3. Pulse la tecla o la combinación: una tecla de función, una letra o un número, solos o con `Ctrl`, `Alt` o `Mayús`.
4. `Esc` cancela y `Retroceso` quita la tecla. El botón «Quitar tecla» también la quita.

Qué pasa si la tecla no sirve:

- Si está reservada, BacklineDSP dice por qué y sigue esperando otra tecla. Están reservadas `1` a `6` sin modificador, `Ctrl`+`,`, `PageUp`, `PageDown`, `[`, `]`,
  `Ctrl`+`K`, `Ctrl`+`S`, `Ctrl`+`Z`, `Ctrl`+`Espacio` (el pánico), `Esc` y las teclas de navegación y edición (flechas, `Intro`, `Tab`, `Espacio`,
  `Retroceso`, `Supr`, `Inicio`, `Fin`). `Ctrl`+`1` sí se puede usar.
- Si ya es de otro cue, aparece «Ya la usa 3 · Canción 3: ¿reasignar?» con los botones «Reasignar» y «Cancelar». Reasignar se la quita al otro cue y se la da a éste.
- Con el modo SHOW activo la tecla no se puede cambiar: el botón avisa «Bloqueado por el modo SHOW». El color y el Program Change sí siguen editables.
- En modo Táctil no hay captura, porque no hay teclado: el botón muestra la tecla actual y su título lo explica. Asígnela desde un equipo con teclado.

Otras reglas:

- Las teclas `PageUp` y `PageDown`, o `[` y `]`, pasan al cue anterior o siguiente.
- Si dos cues tienen la misma tecla (por ejemplo, en una sesión escrita a mano), gana el primero de la lista y BacklineDSP avisa una vez.

## Disparo por MIDI Program Change

Un mensaje MIDI Program Change puede cargar un cue. Se prepara en el modo **Mapping** (capítulo 17), que reúne en una
tabla el Program Change y la tecla de cada cue.

Para asignar un Program Change a un cue:

1. Pulse el modo **Mapping** de la franja de modos (o la tecla `5`).
2. Compruebe que la cabecera dice "Conectado" con su controlador. Si no, pulse "Ajustes › MIDI" y elíjalo en "Dispositivo de
   entrada".
3. Busque la fila "Program Change" de ese cue y pulse "Aprender".
4. La fila dice "Esperando MIDI…". Envíe el Program Change desde su controlador. Tiene 30 segundos.
5. La fila muestra el programa y el canal recibidos, por ejemplo "PC 5 · canal 1". Desde ese momento, ese Program Change
   recupera el cue.

Cada cue tiene un solo Program Change propio. Si pulsa "Aprender" en uno que ya tenía, el nuevo sustituye al anterior.
"Quitar" lo deja "Sin asignar". "Cancelar" suelta el aprendizaje sin cambiar nada.

También puede escribir el canal y el programa a mano en la pantalla "Cues", en "Disparadores", con un selector de canal
(1 a 16) y de programa (0 a 127). Los dos caminos dejan el mismo resultado en la tabla de Mapping. La **tecla** de un cue
se asigna en "Cues" (arriba) o en la fila "Tecla" de Mapping, con la misma regla.

Con el modo SHOW activo, Mapping es de sólo lectura. Prepare los Program Change antes del show.

Versión del manual: 0.10.0-beta.26