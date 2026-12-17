# 9. Ajustes

"Ajustes" reúne lo que se configura una vez: la entrada MIDI, la conexión de tablets, el aspecto de la aplicación, las
carpetas de plugins y las rutas de datos. Se abre con el icono "Ajustes" de la franja de modos (al final, a la derecha), con `Ctrl`+`,` o con "Ajustes" en la paleta de
comandos (`Ctrl`+`K`). `Esc`, "Cerrar", el mismo icono o elegir un modo la cierran. La barra superior y la franja de modos siguen a la vista.

La interfaz de audio (dispositivo, frecuencia de muestreo y buffer) no se elige aquí: está en el modo **Canales**, subpestaña
**Dispositivo** (capítulo 18). Ajustes conserva lo que se configura una vez.

La pantalla tiene seis secciones: "MIDI", "Tablet", "Apariencia", "Idioma", "Plugins" y "Datos y sesión". En una ventana ancha están en
una columna a la izquierda. En densidad Táctil, o en una ventana estrecha, están como pestañas arriba. Si el contenido no
cabe, se desplaza con la rueda o arrastrando con el dedo.

![Ajustes, sección MIDI, Normal, tema oscuro](../versiones/img/0.10.0-beta.8/31-ajustes-midi-normal-oscuro.png)

## MIDI

### Dispositivo de entrada

1. Abra la sección "MIDI".
2. Elija su controlador en "Dispositivo de entrada". El elegido muestra "en uso".
3. Pulse "Ninguno" para dejar de escuchar MIDI.
4. Si conecta el controlador con BacklineDSP abierto, pulse "Buscar dispositivos".

El indicador de arriba dice cómo está la entrada:

| Indicador | Significado |
|---|---|
| "Conectado: nombre" | La entrada MIDI está abierta. Los mensajes llegan. |
| "No encontrado: nombre" | Hay un dispositivo elegido en la sesión, pero no está conectado. Conéctelo y pulse "Buscar dispositivos". |
| "Sin dispositivo MIDI" | No hay ninguno elegido. |
| "Sin conexión con el motor" | La aplicación perdió la conexión con el motor. El audio sigue. |

Si el motor no pudo abrir el dispositivo, debajo aparece "Último error" con el motivo.

El último mensaje MIDI recibido se ve en el modo **Mapping** (capítulo 17), donde también están las asignaciones.

El dispositivo se guarda en la sesión. BacklineDSP no abre el dispositivo MIDI en exclusiva: otras aplicaciones pueden seguir
usándolo.

### Las asignaciones están en Mapping

Desde la beta.7, el Program Change de cada cue, el pánico, las teclas y los mandos MIDI que mueven parámetros ya **no** se
editan aquí: están todos en una sola tabla en el modo **Mapping** (capítulo 17). Esta sección conserva el dispositivo de entrada,
"Buscar dispositivos" y un botón **Abrir Mapping**, que cierra Ajustes y abre la tabla. Desde Mapping, "Ajustes › MIDI" vuelve
aquí.

Los Program Change que ya tenía asignados siguen funcionando igual: sólo ha cambiado el sitio donde se editan.

## Tablet

Resume si la red local está abierta y en qué dirección. El botón "Abrir emparejamiento de tablets" muestra el panel con el
interruptor y el código QR. Está explicado en el capítulo 15.

## Apariencia

![Ajustes, Apariencia, con «Reducir movimiento» activado](../versiones/img/0.10.0-beta.2/05-ajustes-apariencia-reducir-movimiento-on-normal.png)

- **Densidad**: "Compacto" (para ratón), "Normal" (botones de 44 px) y "Táctil" (56 px, para pantallas táctiles).
- **Tema**: "Oscuro" (por defecto) o "Claro".
- **Tamaño del texto**: "Normal", "Grande" (15 % más) o "Muy grande" (30 % más). Va aparte de la densidad: agranda las
  letras, pero los botones mantienen su altura. Está al final de la sección, junto al tema; desplace el contenido si no lo ve. Con «Muy grande» la ventana crece hasta el ancho que necesita la barra superior (capítulo 16).
- **Miniaturas de los plugins**: "Sí" (por defecto) o "No". Con "Sí", se usan las capturas de los editores en la biblioteca y en la Cadena (con su botón «Miniaturas» encendido); con "No", el dibujo de la familia del plugin. Las tarjetas del Rack llevan siempre el dibujo de la familia.
- **Reducir movimiento**: "Sí" o "No" (por defecto "No"). Con "Sí" el cajón de la biblioteca se abre de golpe en vez de
  deslizarse. Los medidores siguen funcionando, porque son información.

El cambio se aplica al momento, sin reiniciar. Se guarda en el archivo `ui-prefs.json` de la carpeta de datos y se
recupera en el siguiente arranque. Si arranca con `--density=`, `--theme=` o `--text-scale=`, esa opción manda en ese
arranque (capítulo 6).

### Tamaño y posición de la ventana

La ventana se puede redimensionar, pero no por debajo de 1024×640 px (1180×720 px en densidad Táctil), para que nada se
solape. Con «Grande» o «Muy grande» el ancho mínimo sube un poco, según la densidad: la tabla está en el capítulo 16. En una pantalla más pequeña, como una de 1366×768 con la barra de tareas, la ventana arranca ajustada al espacio
útil. BacklineDSP recuerda el tamaño y la posición al cerrar. Si el monitor donde estaba ya no está conectado, la ventana
se abre centrada en el monitor principal.

## Idioma

Elija "Español" o "English". Al elegir otro idioma aparece, en el mismo panel, una confirmación en los dos idiomas: "Confirmar / Confirm" guarda la
preferencia y reinicia sólo la interfaz (el motor sigue y el audio no se corta) y "Cancelar / Cancel" lo deja como estaba. No hay aviso de cambios sin guardar:
la sesión vive en el motor y sigue como estaba (con sus cambios sin guardar, si los tenía). La preferencia es de este equipo, no de la sesión. Con el modo SHOW
activo la sección está atenuada; si se activa mientras la confirmación está abierta, no se reinicia y se avisa.

## Plugins

Aquí se gestionan las carpetas que BacklineDSP escanea, las colecciones y las plantillas de canal.

- **Carpetas estándar**: las que BacklineDSP escanea siempre. Son de sólo lectura. Si una no existe en este equipo, lo indica.
- **Tus carpetas**: las que usted añadió, con lo que encontró en cada una, y **Quitar**. **Añadir carpeta…** abre el
  selector de carpetas. **Escanear ahora** busca en las carpetas añadidas.
- **Colecciones**: crear, renombrar y quitar colecciones, y quitar plugins de cada una. Capítulo 3.
- **Plantillas de canal**: renombrar, quitar, importar un `.RfxChain` y mostrar la carpeta de plantillas. Capítulo 12.

Con el modo SHOW activo, toda la sección es de sólo lectura.

## Datos y sesión

- **Carpeta de datos**: donde BacklineDSP guarda sus preferencias y el autoguardado. En Windows es
  `%LOCALAPPDATA%\BacklineDSP`. Si ya existía `%LOCALAPPDATA%\Workstage`, sus datos se trajeron aquí al primer arranque (capítulo 1). Si la variable `BACKLINEDSP_DATA_DIR` está definida, esa carpeta manda. "Copiar ruta" la deja en el portapapeles.
- **Sesión actual**: la ruta del archivo `.backline`, o "Sesión nueva, sin guardar". "Copiar ruta" la copia y
  "Mostrar en el explorador" abre la carpeta con el archivo seleccionado (atenuado si la sesión aún no se ha guardado; es la
  misma orden que Archivo › Mostrar en el explorador). Nueva, Abrir y Guardar como… están en el menú Archivo (capítulo 2).
- **Versiones**: la de la aplicación y la del motor.
- **Ver avisos de terceros**: abre `THIRD_PARTY_NOTICES.md` con el visor de su sistema. Sólo se abre al pulsar el botón.
  Si el botón está atenuado, el archivo no está junto a la aplicación.
- **Informe de diagnóstico**: el mismo botón que en Canales › Dispositivo (la antigua pantalla I/O). Capítulo 7.

El intervalo de autoguardado todavía no se puede ver ni cambiar desde esta pantalla.

## Con el modo SHOW activo

Ajustes se abre en sólo lectura. La línea de motivo de la franja de modos lo dice (capítulo 16). Los botones de dispositivo MIDI, densidad, tema,
tamaño del texto, miniaturas e idioma están atenuados y no hacen nada. Siguen funcionando la lectura del indicador MIDI, "Buscar
dispositivos", cambiar de sección, "Copiar ruta", "Ver avisos de terceros", el informe de diagnóstico y el emparejamiento de tablets.

Prepare las asignaciones de Mapping y el aspecto antes de activar el modo SHOW.

Versión del manual: 0.10.0-beta.26