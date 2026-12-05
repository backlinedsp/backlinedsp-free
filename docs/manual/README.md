# Guía de BacklineDSP Free

Esta guía es el manual de **BacklineDSP Free**.

Este manual corresponde a **BacklineDSP 0.10.0-beta.26**, la primera versión con este nombre (hasta la beta.25 el producto se llamaba Workstage). Las capturas son de versiones anteriores y todavía muestran la marca antigua en la barra superior. El contenido se revisó por última vez a fondo en la beta.9 (la beta.9 explica los cortes de audio, capítulo 20; añade la ayuda en pantalla y el modo «?», capítulo 19; el ojo de ventana flotante en el Rack y la Cadena, capítulo 11; y refuerza PÁNICO, capítulo 5. La beta.8 dijo «cue» donde decía «snapshot», cambió el patch de Canales a desplegables y puso al día la Cadena del capítulo 3; la beta.7 añadió los modos Mapping y Canales, capítulos 17 y 18, el panel de plugin en una sola fila y el formato único de números; la beta.6 añadió la barra de modos y el SHOW por contenido, capítulo 16; los cinco temas, capítulo 9; la ventana del editor propiedad de la app y la ayuda de los nodos de la Cadena, capítulos 11 y 3; la beta.5 añadió la edición de plugins v3), que está en beta.

## Índice

| Capítulo | Qué encontrará |
|---|---|
| [00-ediciones-y-versiones.md](00-ediciones-y-versiones.md) | Qué incluye BacklineDSP Free y qué trae cada versión. |
| [01-instalacion.md](01-instalacion.md) | Instalar BacklineDSP Free en Windows, desinstalarlo y el aviso de SmartScreen. |
| [02-primer-sonido.md](02-primer-sonido.md) | Abrir la app, elegir la interfaz de audio, probar la latencia y comprobar que suena. |
| [03-plugins-y-cadenas.md](03-plugins-y-cadenas.md) | Biblioteca, colecciones, vista Rack, vista Cadena y routing libre. |
| [04-snapshots.md](04-snapshots.md) | Guardar y recuperar estados de la sesión durante el show. |
| [05-modo-show-y-remoto.md](05-modo-show-y-remoto.md) | Modo SHOW, botón de pánico y dónde está el remoto. |
| [06-teclado-y-atajos.md](06-teclado-y-atajos.md) | Atajos de teclado, paleta de comandos y opciones de arranque. |
| [07-problemas-frecuentes.md](07-problemas-frecuentes.md) | Síntomas habituales, causas y soluciones. |
| [08-limites-de-la-edicion-free.md](08-limites-de-la-edicion-free.md) | Límites de Free y lo que queda pendiente en esta beta. |
| [09-ajustes.md](09-ajustes.md) | MIDI, Tablet, Apariencia, Plugins y Datos y sesión. |
| [10-conexion-por-mesa.md](10-conexion-por-mesa.md) | Conectar BacklineDSP como rack de inserts a X32/M32, Wing, Yamaha, Allen & Heath y Reaper. |
| [11-pantalla-del-plugin.md](11-pantalla-del-plugin.md) | Panel de edición: editor del plugin, pestañas de la cadena, ventanas flotantes, parámetros clave y A/B. |
| [12-plantillas-y-copia-de-cadenas.md](12-plantillas-y-copia-de-cadenas.md) | Copiar la cadena de un canal, guardar y aplicar plantillas. |
| [13-latencia-y-presupuesto.md](13-latencia-y-presupuesto.md) | Latencia de cada plugin, presupuesto por canal y compensación (PDC). |
| [15-remoto-en-el-movil.md](15-remoto-en-el-movil.md) | Remoto desde una tablet o un teléfono: emparejar, usar y límites. |
| [16-barra-de-modos.md](16-barra-de-modos.md) | La franja de modos (Rack, Cadena, Cues, Canales, Mapping), sus teclas 1 a 5, el modo SHOW por contenido, la línea de motivo y el ancho mínimo de la ventana. |
| [17-mapping.md](17-mapping.md) | El modo Mapping: la tabla de Program Change, teclas, pánico y mandos MIDI que mueven parámetros, bypass y mute. |
| [18-canales.md](18-canales.md) | El modo Canales: lista y ficha de cada canal y bus (nombre, color, fader, patch, envíos) y la subpestaña Dispositivo (la antigua pantalla I/O). |
| [19-ayuda-en-pantalla.md](19-ayuda-en-pantalla.md) | El botón «?» y el modo ayuda (las frases sólo salen con él). |
| [20-cortes-de-audio.md](20-cortes-de-audio.md) | Qué es un corte, el indicador «Avisos» (cortes y avisos), la lista de avisos, el panel, «Poner a cero», el informe y `logs\audio-cuts.log`. |
| [21-salida-y-envios.md](21-salida-y-envios.md) | La salida de cada canal, grupos, buses de efecto, envíos, key, cinco guiones de routing, PÁNICO y solo con buses. |
## Antes de empezar

- Una interfaz de audio con driver ASIO o con WASAPI.
- Plugins VST3 o CLAP instalados en las carpetas habituales de Windows, o añadidos desde la biblioteca.
- Lea el capítulo 2 antes del primer show. Explica qué toma BacklineDSP de la interfaz al abrirse.

## Convenciones

- Los nombres de botones, menús y pantallas van entre comillas, tal como aparecen en la aplicación, por ejemplo "I/O" o "Guardar nuevo".
- Los nombres de comandos, teclas de sistema y archivos van en `código`.
- Las capturas son de la propia aplicación, con datos de demostración y el motor simulado. Salen de las guías de versión. No muestran rutas de usuario.
- *Pendiente de verificar con interfaz de audio*: la parte de una función que sólo se puede comprobar con una interfaz real.
  Lo que aparece así está implementado, pero su medida con hardware no se ha hecho todavía.
- *Pendiente de verificar en escritorio*: la parte de una función que sólo se puede comprobar con la ventana de la aplicación
  delante del usuario.

## Más información

- [Aviso legal](../../DISCLAIMER.md) y [condiciones de uso](../../TERMS.md) de BacklineDSP Free.

Versión del manual: 0.10.0-beta.26