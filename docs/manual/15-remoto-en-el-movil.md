# 15. Remoto en el móvil

Una tablet o un teléfono de la misma red local pueden controlar el Rack desde el navegador. No hace falta instalar nada.
*Desde la beta.7 el remoto tiene los modos del escritorio (capítulo 16) y un modo Directo propio, que el escritorio ya no tiene (la vista Directo de escritorio se retiró en la beta.20).*

- **Tablet (768 px de ancho o más)**: una franja de modos bajo la barra superior con **Rack · Cadena · Cues · Canales · Mapping ·
  Directo** y, a la derecha, la biblioteca de plugins y Ajustes. Si los rótulos no caben, todos los botones pasan a sólo icono.
- **Teléfono (menos de 768 px)**: una pestaña inferior con **Directo · Cues · Rack · Más**. «Más» abre una lista con Canales,
  Mapping, Cadena, Plugins y Ajustes. El botón **atrás** del navegador vuelve a la vista anterior, y cada vista tiene su dirección
  (`#live`, `#channels`, `#mapping`, `#more`). Los botones miden al menos 48 px.

![Rack en el remoto, teléfono](../versiones/img/0.10.0-beta.3/05-remoto-rack-telefono.png)

## Emparejar con QR

1. En la aplicación de escritorio, pulse el icono "Ajustes" de la franja de modos, abra la sección "Tablet" y pulse "Abrir emparejamiento
   de tablets". También puede usar "Emparejar una tablet" en la paleta de comandos (`Ctrl`+`K`).
2. Active "Permitir tablets en la red local". Por defecto la red está cerrada.
3. Al cambiar el interruptor, la aplicación y las tablets conectadas se desconectan un instante y se reconectan solas.
   El audio no se corta.
4. Escanee el QR con la cámara de la tablet. Se abre el remoto ya conectado.
5. Cuando termine, desactive "Permitir tablets en la red local".

Si el QR no se puede leer, la pantalla muestra la dirección `http://<ip>:<puerto>/`. En la tablet, escriba esa dirección
y el token que muestra "Mostrar token".

### Seguridad

- El QR y el token dan control total del motor. No los haga públicos ni los deje en una captura.
- El token cambia en cada arranque. Una tablet emparejada ayer debe escanear el QR otra vez.
- Windows puede pedir permiso al cortafuegos la primera vez que la red se abre.

## Qué se ve

- **Tarjetas de plugin.** Cada plugin es una tarjeta con su imagen (si ya se abrió en el ordenador) o sus iniciales sobre el
  color de su familia, su nombre, su formato, su latencia y su fabricante, y el botón B de bypass. Un plugin en bypass, inactivo
  o con fallo lo dice con una palabra, no sólo con color.
- **Mini-panel.** Un toque en la tarjeta despliega de 2 a 8 parámetros clave debajo de ella. Arrastre en horizontal sobre la barra
  para cambiar el valor. Un toque en un interruptor lo alterna, y dos toques devuelven el valor por defecto. El remoto elige
  sus parámetros clave solo: no conoce los que haya fijado en el ordenador.
- **"+N más".** En la tira, la última tarjeta dice cuántas faltan y abre la vista Cadena del canal. En el mini-panel, "+N más" y
  "Abrir todo" abren la lista de parámetros del plugin.
- **Barra superior.** Muestra el cue activo con su color, el siguiente con cuántos cambios traería ("sig.: Canción 2 · 3
  cambios"), el estado del audio (por ejemplo "48 kHz · 64 · CPU 23 %", con los xruns si los hay), SHOW y PÁNICO. En una pantalla
  estrecha se quitan primero el nombre del show, el estado y el siguiente cue. SHOW y PÁNICO siempre se ven.
- **Apariencia.** En Ajustes puede elegir tema oscuro o claro, y la densidad: automática, táctil o normal.
- **Idioma.** En Ajustes, "Español" o "English". Cambia al instante, sin confirmar, y sólo en ese teléfono o tablet; la primera vez usa el idioma del navegador.

![Cadena en el remoto, teléfono](../versiones/img/0.10.0-beta.3/05-remoto-cadena-telefono.png)

## Pantalla de plugin en el remoto

Al abrir un plugin, la cabecera muestra su identidad (imagen o iniciales, nombre, familia, formato y latencia). Debajo va la
sección **Clave**, con los parámetros importantes, y después los demás parámetros en grupos plegables. El botón B hace el bypass.

El remoto no tiene A/B ni "Escuchar sin plugin": esas dos funciones están sólo en la aplicación de escritorio. Tampoco muestra
el editor propio del plugin, porque ese editor no puede salir del equipo. En su lugar aparece la interfaz genérica.

![Pantalla de plugin en el remoto, teléfono: el nombre entero y la identidad en su fila](../versiones/img/0.10.0-beta.3/05-remoto-pantalla-plugin-telefono.png)

Si el editor propio no se puede abrir, aparece un aviso de una sola frase, y la interfaz genérica sigue funcionando.

![Aviso de fallo del editor en el remoto: una sola frase](../versiones/img/0.10.0-beta.3/05-remoto-aviso-fallo-editor.png)

## Directo

La vista para tocar, propia del remoto: arriba el estado del motor ("En marcha · 48 kHz · 64 · CPU
12 %"); el **cue actual** entre los botones **‹** y **›**; el **disparo grande**, que lanza el siguiente cue con un toque; un
**medidor por canal** con su número, su nombre y las marcas M y S; y el botón **PÁNICO** (un toque lo activa; para desactivarlo, dos
toques seguidos). Sólo usa órdenes que el modo SHOW no bloquea, así que funciona igual con SHOW.

## Canales y Mapping: sólo lectura

- **Canales**: la lista de canales y buses (color, número, nombre, patch, marcas M y S) y la ficha del elegido (nombre, color, fader,
  entrada, salida, envíos y plugins). La subpestaña **Dispositivo** enseña el estado del audio: dispositivo, frecuencia de
  muestreo, buffer, latencia informada, CPU y xruns. No se cambia nada de esto desde el remoto: el patch, las altas y bajas, el
  orden y el dispositivo se cambian en el ordenador. En la tablet se pueden tocar **Mute** y **Solo** del canal elegido (son las mismas
  órdenes del Rack, que SHOW no bloquea); en el teléfono es sólo lectura.
- **Mapping**: la tabla de todo lo que dispara algo (Program Change y tecla de cada cue, mandos y notas MIDI, OSC) con un
  **filtro** por texto y por fuente, el dispositivo MIDI y el **último mensaje** recibido, y el último valor al lado de cada fila. No
  hay Aprender, Añadir ni Quitar: aprender un mando exige estar junto al equipo.

## Qué puede hacer la tablet

- **Barra superior**: con algún solo puesto aparece **«ESCUCHA · Voz»** (ámbar: suena por los auriculares) o **«SOLO EN LA
  PA · Voz»** (rojo: lo oye el público). Tocarlo quita todos los solos. La salida de escucha **no** se elige desde el remoto
  (se muestra en Canales › Dispositivo, sólo lectura); se elige en el ordenador (capítulo 21).
- **Rack**: silenciar canales (M), solo (S), bypass de la cadena (B), mover el fader de ganancia (se coge **por el pulgar** y se arrastra; un toque en el carril no lo mueve, para no cambiar el nivel sin querer; el doble toque sobre el pulgar lo deja en 0 dB), abrir el mini-panel de cada plugin. Los deslizadores de parámetros funcionan igual.
- **Cadena**: sólo lectura. Muestra nodos, cables y latencias. Tocar un plugin abre sus parámetros.
- **Plugins**: buscar, escanear y añadir a un canal y a una posición. Nada se carga con un solo toque: se elige y se confirma
  con "Añadir".
- **Cues**: ver la lista y cargar uno.
- **Pánico**: botón rojo en la barra superior, también en modo SHOW. Un toque lo activa. Para desactivarlo, dos toques seguidos
  en menos de 1,5 segundos.
- **Ajustes**: tema, densidad y el informe de diagnóstico, que el navegador descarga como archivo. Capítulo 7.

Desde la tablet no se arrastran plugins para moverlos o copiarlos, ni hay menú de pulsación larga. Para eso use el ordenador.

Con el modo SHOW **todos los modos se abren**; lo que ve atenuado es el contenido bloqueado (cargar plugins, borrar cues...).
Directo, el pánico y los cues siguen funcionando.

## Límite de Free

Free admite **una** tablet a la vez. Si ya hay otra conectada, la tablet muestra "Sólo 1 remoto en Free" y lo intenta de nuevo cada
pocos segundos. La aplicación de escritorio y la herramienta de línea de comandos, en la misma máquina, no cuentan para este límite.

## Añadir a la pantalla de inicio

- **iPad o iPhone (Safari)**: Compartir > "Añadir a pantalla de inicio". La primera vez que abra la app desde el icono, pedirá el token o el QR.
- **Android (Chrome)**: menú > "Añadir a pantalla de inicio" o "Instalar aplicación".
- **Abrir sin red**: **pendiente en esta beta**. La versión sin red sólo funciona con HTTPS, y el motor sirve HTTP en la red local.

## Pendiente en esta beta

- En el Rack del teléfono, los títulos de canal y de tarjeta, y el nodo de la Cadena, todavía se cortan con «…» si no caben.
- Remoto que funcione sin red.

Versión del manual: 0.10.0-beta.26