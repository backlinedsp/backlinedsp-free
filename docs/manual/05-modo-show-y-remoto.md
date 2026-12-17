# 5. Modo SHOW, pánico y remoto

## Modo SHOW

El modo SHOW bloquea las acciones que podrían cortar o cambiar el sonido durante el concierto. Los parámetros siguen editables. **Bloquea el contenido, no la navegación**: con SHOW puede abrir todos los modos de la franja (Rack, Cadena, Cues, Canales, Mapping), también con las teclas `1` a `5` y con la paleta; dentro de cada uno, lo bloqueado sale atenuado con su motivo (capítulo 16).

![Rack en modo SHOW, 1366 px](../versiones/img/0.10.0-beta.8/09-rack-show-1366.png)

### Activar y desactivar

- Use el interruptor SHOW de la barra superior. Se muestra el indicador "MODO SHOW".
- Con la barra en su ancho mínimo, el indicador queda sólo con el candado, sin el texto. El botón SHOW de la derecha sigue diciendo «SHOW».
- Para salir, use el mismo interruptor con pulsación larga o con doble toque.
- La paleta de comandos (`Ctrl`+`K`) también puede activarlo, con el comando "Activar modo SHOW", mientras el modo está
  desactivado. Para salir hay que usar el interruptor de la barra superior.

### Qué bloquea

- Mover, copiar, quitar, reemplazar o cargar plugins, y cargar plantillas. La biblioteca de plugins no se abre.
- Añadir, quitar o mover canales, y añadir buses. Quitar un bus.
- Cambiar el routing: conectar y desconectar cables, añadir o quitar nodos y envíos.
- Cambiar el pre/post de un envío.
- Cambiar el dispositivo de audio, la tasa o el buffer. En Canales › Dispositivo estos controles quedan atenuados.
- En Canales (capítulo 18): cambiar el patch de un canal (sus entradas y salidas físicas) y añadir, quitar o mover canales y buses.
- Actualizar o borrar cues, y cambiar la tecla de un cue.
- Crear una sesión nueva o cargar otra (guardar sí se puede).
- Importar cadenas de Reaper, o plantillas `.RfxChain`.
- Copiar la cadena de un canal a otro.

### Qué sigue funcionando

- Parámetros de plugins, bypass, mute, ganancia y fader de canales, solo y nivel de envíos, y el nivel y el punto
  (PFL/AFL) de la escucha. Lo que **no** se cambia con SHOW es la salida de la escucha (capítulo 21).
- Cambiar el nombre y el color de un canal en Canales.
- Poner a cero el contador de cortes de audio (capítulo 20).
- Guardar la sesión; guardar, cargar, renombrar y cambiar el color de un cue.
- Cargar cues.
- Guardar una plantilla de canal, que sólo lee la cadena.
- Escanear plugins, sólo con aviso en pantalla.
- Cambiar a cualquiera de los cinco modos (Rack, Cadena en sólo lectura, Cues, Canales, Mapping en sólo lectura) y abrir
  Ajustes, en sólo lectura.
- El botón PÁNICO (ver más abajo).

## Pánico

El botón **PÁNICO** deja pasar el sonido limpio de golpe cuando un plugin se vuelve loco en pleno concierto: realimentación,
ruido o un retraso que se dispara. Todos los plugins pasan a bypass a la vez, sin chasquidos y sin descolocar el retardo entre
canales, y los envíos a buses se silencian. El nivel, el mute y el patch de cada canal siguen funcionando. **No cambia la sesión**:
no la marca como modificada, no entra en los cues y cargar un cue no lo desactiva.

![Pánico activo en Normal, tema oscuro](../versiones/img/0.10.0-beta.8/40-panico-normal-activo-oscuro.png)

### Activar y desactivar

- **Activar:** toque el botón rojo **PÁNICO** de la barra superior. Está siempre visible, también con el modo SHOW activo y
  con Ajustes abierto. Un solo toque basta. El botón cambia de color y muestra "activo" con los segundos que lleva.
- **Desactivar:** mantenga **pulsado** el botón durante 1 segundo (se rellena una barra). Un toque corto no lo desactiva: sólo
  avisa de cómo hacerlo. Así no se apaga por error.
- **Con el teclado:** `Ctrl`+`Espacio` (`Cmd`+`Espacio` en macOS) lo activa. Para desactivarlo hay que pulsarlo otra vez en
  menos de 1,5 segundos; la primera pulsación avisa.
- **Con un campo de texto abierto** (búsqueda, nombre de un cue, valor de un parámetro, filtro de Mapping) `Ctrl`+`Espacio`
  también activa el pánico, y no escribe ningún espacio.
- **Con un menú desplegable abierto**, `Ctrl`+`Espacio` cierra el menú sin elegir nada y activa el pánico.
- **Con la paleta de comandos, el emparejado del remoto o el diálogo de cierre abiertos**, el botón PÁNICO se puede tocar y el
  atajo responde.
- **Con la paleta de comandos:** "Pánico: activar" y, con él activo, "Pánico: desactivar". También funcionan en modo SHOW.
- **Desde la tablet:** el mismo botón rojo en la barra superior. Un toque lo activa y se desactiva con doble toque (dos toques
  seguidos en menos de 1,5 segundos). Ver el capítulo 15.
- **Con un pedal o un controlador MIDI:** en Ajustes > MIDI, fila **Pánico**, pulse "Aprender" y envíe el mensaje. Una nota
  actúa mientras se mantiene pulsada (pedal momentáneo). Un mensaje de control con valor 64 o más lo activa, y con menos de 64
  lo apaga. Un cambio de programa lo alterna. Aprender de nuevo sustituye al mensaje anterior. Con el modo SHOW activo no se
  puede aprender ni quitar el mensaje, pero un pedal ya asignado sigue funcionando.
- **Desde la línea de comandos:** `backlinedsp-cli panic on` y `backlinedsp-cli panic off`.

### Qué hay que saber

- El pánico no se guarda con la sesión: al reabrir la aplicación empieza desactivado. Sí sobrevive a cargar otra sesión.
- En un canal con ramas en paralelo (por ejemplo, compresión paralela), cada rama pasa sin procesar y la suma puede subir hasta
  6 dB. Es una limitación conocida de la beta.
- Si se pierde la conexión con el motor, la franja de conexión lo indica y el botón no puede mandar la orden. El audio sigue como estuviera.
- **Con el foco dentro de la ventana de un plugin** (su editor), `Ctrl`+`Espacio` no llega a BacklineDSP y no avisa. Use el botón
  PÁNICO o el pedal MIDI de pánico.
- **Con el diálogo de guardar del sistema abierto** (por ejemplo, «Guardar informe de diagnóstico»), PÁNICO no responde hasta
  que se cierre ese diálogo. Es el comportamiento del sistema.
- **Con el motor ocupado**, por ejemplo cargando un plugin, el silencio llega en como mucho dos bloques de audio. Esto se ha
  medido con el motor simulado y un plugin de prueba. *Pendiente de verificar con un plugin real y con un pedal físico.*
- **Una ventana de plugin que tapa PÁNICO** se aparta u oculta, y queda un aviso en la lista de avisos (capítulo 11 y capítulo 20).

## Remoto

El remoto permite controlar el Rack desde una tablet o un teléfono de la misma red. Tiene su propio capítulo: ver el
[capítulo 15](15-remoto-en-el-movil.md). El botón PÁNICO del remoto y el modo SHOW se comportan como se describe arriba.

Versión del manual: 0.10.0-beta.26