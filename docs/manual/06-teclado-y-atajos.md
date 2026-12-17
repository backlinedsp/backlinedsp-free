# 6. Teclado y atajos

"Ctrl/Cmd" es `Ctrl` en Windows. En macOS, cuando esté disponible, será `Cmd`.

## Atajos por defecto

| Tecla | Acción | En modo SHOW |
|---|---|---|
| `PageUp` o `[` | Cue anterior | Activa |
| `PageDown` o `]` | Cue siguiente | Activa |
| `F1` a `F12` (u otra combinación) | Carga el cue cuya tecla de disparo sea esa | Activa |
| `Ctrl`+`K` | Abre o cierra la paleta de comandos | Activa |
| `Ctrl`+`S` | Guarda la sesión (si aún no tiene archivo, pregunta el nombre y la carpeta) | Activa |
| `Ctrl`+`Mayús`+`S` | Guardar como…: guarda la sesión con otro nombre u otra carpeta | Activa |
| `Ctrl`+`N` | Nueva sesión (pregunta antes si hay cambios sin guardar) | Desactivada: no hace nada |
| `Ctrl`+`O` | Abrir una sesión… (diálogo del sistema; pregunta antes si hay cambios sin guardar) | Desactivada: no hace nada |
| `Alt`+`A`, `Alt`+`V`, `Alt`+`D`, `Alt`+`Y` | Abre el menú Archivo, Ver, Audio o Ayuda (después, flechas, `Intro` y `Esc`) | Activas |
| `Ctrl`+`Espacio` | Pánico: activa el bypass de todos los plugins. Para apagarlo, pulse otra vez en menos de 1,5 s | Activa |
| `Ctrl`+`Z` | Deshace la última operación de mover o copiar plugins | Desactivada |
| `Esc` | Cierra el panel abierto (paleta, confirmación de cierre o cualquier panel) | Activa |
| `1`, `2`, `3` | Cambia a los modos Rack, Cadena y Cues | Activas |
| `4` | Canales: lista y ficha de cada canal y bus, y la interfaz de audio en Dispositivo (capítulo 18) | Activa |
| `5` | Modo Mapping: la tabla de lo que dispara cosas (capítulo 17) | Activa |
| `Ctrl`+`,` | Abre Ajustes | Activa |

En macOS, `Cmd` sustituye a `Ctrl` en estas combinaciones.

## Teclas de las tarjetas de plugin

Cuando una tarjeta del Rack tiene el foco:

- Las flechas arriba y abajo recorren las tarjetas de una tira.
- `Ctrl`+flecha arriba o abajo mueve la tarjeta dentro de su tira. `Ctrl`+flecha izquierda o derecha la pasa a la tira vecina.
  Con el modo SHOW activo no se mueven tarjetas.
- `Intro` abre o cierra el mini-panel de parámetros clave. `Mayús`+`Intro` abre el panel de edición del plugin. Dentro del panel, `Esc` cierra primero la hoja "Parámetros" si
  está abierta y después vuelve al Rack o a la Cadena.
- La tecla Menú o `Mayús`+`F10` abre el menú del módulo de plugin (el mismo que la pulsación larga).
- Dentro del mini-panel, `Tab` pasa de una barra a la siguiente. Las flechas izquierda y derecha cambian el valor, y con `Mayús` el cambio es más fino.

## Reglas

- **Campo de texto con foco**: las letras, los números, los corchetes, `PageUp`, `PageDown` y el cursor escriben en el campo.
  Las teclas de función y las combinaciones con `Ctrl` o `Alt` siguen funcionando. Con el foco en el editor de un plugin (su propia ventana) las teclas son del plugin.
- **PÁNICO con el teclado**: `Ctrl`+`Espacio` activa el pánico también con un campo de texto enfocado (no escribe espacio) y
  con un menú abierto (lo cierra sin elegir nada). Con el foco dentro de la ventana de un plugin no llega: use el botón o el
  pedal MIDI (capítulo 5).
- **Teclas de modo y SHOW**: `1` a `5` y `Ctrl`+`,` valen también con el modo SHOW activo. Lo que SHOW bloquea es el contenido, no la navegación (capítulo 16).
- **Teclas de cue y de modo**: si un cue tiene como tecla de disparo un dígito (por ejemplo `3`), esa tecla carga el cue y no abre el modo. Los dígitos asignados antes de la beta.6 se respetan.
- **Tecla de disparo de un cue**: se asigna desde la pantalla de Cues (botón «Tecla», ver el capítulo de Cues) y se guarda en la sesión, por ejemplo `F1`, `ctrl+1` o `shift+F5`. Mayúsculas y espacios no importan.
- **Teclas reservadas**: la pantalla de Cues rechaza, con el motivo, las teclas que usa la app (`1` a `6`, `Ctrl`+`,`, `PageUp`, `PageDown`, `[`, `]`, `Ctrl`+`K`, `Ctrl`+`S`, `Ctrl`+`N`, `Ctrl`+`O`, `Ctrl`+`Mayús`+`S`, `Ctrl`+`Z`, `Ctrl`+`Espacio`, `Esc` y las de navegación). Si un cue (o una sesión escrita a mano) trae `Ctrl`+`K`, `Ctrl`+`S`, `Ctrl`+`N`, `Ctrl`+`O`, `Ctrl`+`Mayús`+`S` o `Esc`, esa tecla se ignora y BacklineDSP lo avisa una vez, diciendo qué cue la perdió. El aviso se queda hasta que lo cierre con «✕».
- **Teclados no estadounidenses**: `[` y `]` pueden necesitar `AltGr`. `PageUp` y `PageDown` son la opción más segura.
- **Sin conexión con el motor**: si la aplicación no está conectada al motor, las vistas y la paleta funcionan. El recall y
  guardar avisan "Sin conexión con el motor".

## Paleta de comandos

Abra la paleta con `Ctrl`+`K` o con el botón "⌘" de la franja de modos. Es un panel de la propia ventana.

- Escriba para buscar. Cada palabra debe aparecer en el comando. No importan las tildes ni las mayúsculas.
- Las flechas eligen, `Intro` ejecuta y `Esc` cierra.
- Comandos: Rack, Cadena, Cues, Plugins, I/O, "Activar modo SHOW", Guardar sesión, "Guardar sesión como…", "Nueva sesión",
  "Abrir sesión…", "Abrir reciente: <nombre>", "Volver a la versión guardada" (sólo con una sesión recuperada), cue anterior y
  siguiente, "Recall cue <nombre>", "Ir a canal <n> · <nombre>", "Pánico: activar" y "Pánico: desactivar".
- En modo SHOW siguen todos los modos (Rack, Cadena, Cues, Canales, Mapping e I/O) y el pánico. No aparecen Plugins (la biblioteca no se abre con SHOW), ni la opción de activar el modo SHOW, ni Nueva sesión, Abrir, Abrir reciente y Volver a la versión guardada (bloqueadas con SHOW); Guardar y Guardar como… sí.
- "Activar modo SHOW" aparece sólo con el modo desactivado. Para salir del modo SHOW use el interruptor de la barra superior, no la paleta.
- "Emparejar una tablet" abre el emparejamiento del remoto (capítulo 15).

## Arrancar con opciones

La densidad, el tema y el tamaño del texto se cambian en "Ajustes", sección "Apariencia" (capítulo 9), y se aplican al momento.
Si arranca con las opciones siguientes, esas mandan en ese arranque. En el siguiente arranque vale lo último elegido en Ajustes.

```
backlinedsp-free.exe --density=compact --theme=dark
backlinedsp-free.exe --density=touch --theme=light
backlinedsp-free.exe --text-scale=large
```

- `--density=compact`, `--density=normal` o `--density=touch`. La densidad táctil usa objetivos de 56 píxeles.
- `--theme=dark` o `--theme=light`. El tema oscuro es el de por defecto.
- `--text-scale=normal`, `--text-scale=large` o `--text-scale=xlarge`. También acepta un factor, por ejemplo `1.15`.
- Las opciones son independientes. Puede usar sólo una.

Versión del manual: 0.10.0-beta.26