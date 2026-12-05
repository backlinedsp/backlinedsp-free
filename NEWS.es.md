[English](NEWS.md) · Español

# Novedades de BacklineDSP Free 0.10.0-beta.30

BacklineDSP es un host de plugins para sonido en vivo: carga tus plugins VST3 o CLAP (y AU en macOS) en cadenas, con cues, solos,
escucha por auriculares y control desde un móvil o una tablet. Esta versión es una **beta**: funciona, pero aún puede
fallar. Si algo falla, cuéntanoslo.

## Qué es esta beta

La 0.10.0-beta.30 sustituye a la beta.29. Aclara lo que avisa la aplicación cuando algo va mal y cambia cómo se mueven los faders
(ver más abajo). Los paquetes de esta versión **no están firmados**.

## Novedades desde la beta.29

### Avisos más claros

- Si un plugin da un error interno, la lista de avisos dice qué plugin es y qué estaba haciendo («… dio un error interno al
  mostrar un valor»). Aparece en ámbar y no abre la lista por sí sola. El audio sigue.
- El error interno del motor sale como mucho una vez por minuto para cada parte del motor.
- Los avisos nombran el plugin o el canal («EQ voz», «Canal 2»), no códigos internos.
- «Se han quitado los solos» dice si el motivo fue la salida de escucha o el dispositivo de audio.
- Un plugin o un canal con fallo deja de estar en rojo al quitarlo o sustituirlo.

### Faders que sólo se mueven con el mando

- Un clic en el carril de un fader ya no lo mueve. El valor cambia cuando coges el mando y lo arrastras.
- La rueda del ratón sobre un fader lo sube o lo baja (1 dB, o 0,1 dB con Mayús).
- Esto afecta a los faders del Rack, de la Cadena, de la escucha y del remoto web. Está comprobado con pruebas
  automáticas, no todavía a mano con ratón y pantalla táctil. Los parámetros de la pantalla de plugin
  todavía saltan con un clic; ese cambio sigue pendiente.

### Más robustez

- Un plugin que falla al cargar ya no hace perder los valores de un recall que llega en ese momento.
- Si la interfaz de audio se desconecta un momento y vuelve sola, lo que cambiaste mientras tanto se conserva al volver el
  sonido, y los solos siguen puestos. Esto se ha probado con un motor de prueba; con una interfaz real aún no.
- Un error al reintentar abrir la interfaz tras perderla ya no detiene el motor (sin probar con una pérdida real).

### macOS

- En macOS, las órdenes de la barra de menús («Guardar», «Dispositivo», «Pánico») vuelven a estar disponibles, y el menú
  «Pánico» cambia a «Desactivar pánico» cuando se activa. Esto no se ha probado todavía en un Mac.

### Otros cambios

- El indicador de la barra superior no se corta con números de cues de cuatro cifras ni con letra grande.
- En Windows, la carpeta de datos puede estar en una ruta con caracteres no latinos (por ejemplo, un nombre de usuario con
  otro alfabeto). Comprobado con pruebas automáticas de esas rutas.
- El manual explica estos avisos en los capítulos de [cortes de audio](docs/manual/20-cortes-de-audio.md) y de
  [problemas frecuentes](docs/manual/07-problemas-frecuentes.md).

## Licencia: AGPLv3

BacklineDSP Free pasa de la GPLv3 a la **GNU Affero General Public License v3 (AGPLv3)**. El texto está en
[LICENSE](LICENSE). Las licencias de terceros, incluido el texto de la GPLv3 que sigue aplicando al ASIO SDK, están en
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Límites conocidos

- **Paquetes sin firmar.** Windows (SmartScreen) o macOS pueden mostrar un aviso al instalar. Es lo esperable en una beta
  sin firma.
- **Interfaz de audio.** Esta versión no se ha probado con una interfaz de audio real. Los cortes, la latencia y la vuelta
  tras perder la interfaz deben confirmarse con tu equipo.
- **Plugins de terceros.** Los errores de plugin se han probado con un plugin de prueba hecho para fallar, no con plugins
  comerciales que fallen de verdad.
- **Pantalla de plugin.** Los parámetros todavía saltan con un clic (ver «Faders»).
- **macOS.** Sin probar en un Mac en esta versión.

## Dónde escribir

Si algo no funciona como se describe, escribe a **soporte@backlinedsp.com** con el texto exacto del aviso, la hora y lo
que estabas haciendo. Si puedes, adjunta el informe de diagnóstico (ver el capítulo 7 del manual).
