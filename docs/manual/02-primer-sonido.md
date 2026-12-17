# 2. Primer sonido

## Abrir la aplicación

1. Abra `backlinedsp-free.exe` o su acceso directo.
2. La aplicación arranca el motor de audio con ella. Mientras arranca, la barra muestra "Arrancando el motor de audio…".
3. La vista principal es el Rack: una tira por canal (con sus plugins como tarjetas, medidores, fader y M/S/B) y, a la derecha, la sección de salida.

![Rack en 1366 × 768, con cuatro canales](../versiones/img/0.10.0-beta.2/05-rack-normal-oscuro-1366-muchas-tarjetas.png)

La densidad (Compacto, Normal o Táctil) y el tema (oscuro o claro) se eligen en "Ajustes", sección "Apariencia", y se aplican
al momento. Para arrancar con otra opción, consulte "Arrancar con opciones" en el capítulo 6.
Para pantalla táctil, arranque con `--density=touch`.

Cierre la ventana para salir (o elija "Salir" en el menú "Archivo"). Si la sesión tiene cambios sin guardar, BacklineDSP
pregunta antes con tres botones: "Guardar y salir", "Salir sin guardar" o "Cancelar".

## La barra de menús

Encima de todo hay una barra de menús como la de cualquier programa: **Archivo**, **Ver**, **Audio** y **Ayuda**. Todo lo que
hay en ellos ya existía en otra parte (la franja de modos, la paleta, Ajustes); los menús lo reúnen y añaden el manejo de
sesiones.

| Menú | Entradas |
|---|---|
| Archivo | Nueva sesión, Abrir…, Abrir reciente, Guardar, Guardar como…, Mostrar en el explorador, Ajustes…, Salir |
| Ver | Rack, Cadena, Cues, Canales, Mapping, Biblioteca de plugins, Paleta de órdenes, Avisos de carga… |
| Audio | Dispositivo…, Activar/Desactivar pánico, Modo SHOW, Emparejar una tablet…, Reiniciar el motor… |
| Ayuda | Ayuda en pantalla «?», Informe de diagnóstico…, Avisos de terceros, Versión y datos… |

- Lo que hoy no se puede usar sale **atenuado con el motivo a la derecha** («bloqueado en SHOW», «sin conexión», «aún sin
  guardar»). No hay un aviso aparte.
- Con el teclado: `Alt`+`A` abre Archivo, `Alt`+`V` Ver, `Alt`+`D` Audio y `Alt`+`Y` Ayuda; después, flechas, `Intro` y `Esc`.
  Los atajos de cada entrada (`Ctrl`+`N`, `Ctrl`+`O`…) salen a la derecha.
- En **modo Táctil la barra no se ve** (los menús de texto son pequeños para el dedo): las mismas órdenes están en la paleta
  de comandos (`Ctrl`+`K`) y en Ajustes. En la pantalla de un plugin la barra se queda y la carátula tiene 24 px menos.
- En **macOS** es la barra del sistema, arriba de la pantalla, y no ocupa sitio en la ventana.

## Sesiones: nueva, abrir, guardar y recientes

- Las sesiones de BacklineDSP son archivos `.backline`. **El nombre de la sesión es el del archivo**; mientras no se ha guardado
  se llama «Sin título». Un punto **«●»** junto al nombre (en la barra superior y en el título de la ventana, «Gira otoño ● —
  BacklineDSP Free») indica cambios sin guardar. Guardar, abrir y crear no muestran ningún aviso: el nombre, el punto y el
  título de la ventana son la confirmación. Sólo se avisa de fallos (por ejemplo «No se pudo guardar…»).
- **Al arrancar** se abre la última sesión (la primera de «Abrir reciente»). Si ya no se puede abrir, BacklineDSP empieza con
  una sesión vacía y un aviso que dice cuál falló.
- **Archivo › Nueva sesión** (`Ctrl`+`N`) y **Archivo › Abrir…** (`Ctrl`+`O`): si hay cambios sin guardar, BacklineDSP pregunta
  «¿Guardar los cambios de «X» antes de abrir otra sesión?» con «Guardar», «No guardar» y «Cancelar». «Abrir…» muestra el
  diálogo del sistema (acepta `.backline` y también `.wstage`, que se importan; ver más abajo).
- **Archivo › Abrir reciente**: las ocho últimas sesiones, la más reciente primero. Una que ya no está en su sitio sale
  atenuada con «no se encuentra». A la derecha de cada una sale cuándo se usó por última vez: «hoy», «ayer», «hace 3 días»
  y, pasada una semana, la fecha corta («12 nov»); una de una lista antigua, sin fecha, no muestra nada. «Vaciar la lista» la
  borra.
- **Archivo › Guardar** (`Ctrl`+`S`): la primera vez que se guarda una sesión nueva pregunta el nombre y la carpeta (por
  defecto `Documentos\BacklineDSP`); después guarda directamente. Con «Guardar y salir» en una sesión sin archivo pasa lo
  mismo; si cancela el diálogo, no se guarda ni se cierra.
- **Archivo › Guardar como…** (`Ctrl`+`Mayús`+`S`): guarda con otro nombre u otra carpeta y la sesión pasa a llamarse así.
  También es la salida cuando la sesión es de una versión más nueva y BacklineDSP no puede sobrescribirla.
- **Archivo › Mostrar en el explorador** abre la carpeta con el archivo de la sesión seleccionado (atenuado si aún no se ha
  guardado). También está en Ajustes › Datos y sesión.
- **Modo SHOW**: Nueva sesión, Abrir… y Abrir reciente salen atenuadas («bloqueado en SHOW») y sus atajos no hacen nada.
  Guardar y Guardar como… siguen disponibles.
- **Sesión recuperada**: si BacklineDSP se cerró de golpe, al volver recupera lo último que había (el autoguardado) y lo dice:
  «Se han recuperado los cambios sin guardar de «X» (de las 21:42).» El aviso queda en la lista de avisos (capítulo 20) y trae el
  botón **«Volver a la versión guardada»**, que pide confirmación y descarta lo recuperado (lo descartado queda apartado en la
  carpeta de datos, en `Autosave`, por si hiciera falta). Guardar la sesión recuperada también cierra el aviso.
- **Sesiones de Workstage (`.wstage`)**: se **importan**. BacklineDSP las abre con su contenido y avisa: «Esta sesión es de
  Workstage. Al guardar se creará «<nombre>.backline». El archivo .wstage original no se modifica.» Al guardar se crea un
  `.backline` con el mismo nombre (si ese nombre ya existe en la carpeta, `<nombre> (importada).backline`). El `.wstage`
  original no se modifica nunca.
- **Doble clic en un archivo de sesión**: con BacklineDSP cerrado, lo abre. Con BacklineDSP ya abierto, **no** abre otra
  ventana: entrega el archivo a la ventana que está abierta, que pregunta por los cambios sin guardar y lo abre. En modo
  SHOW lo rechaza con un aviso. También vale `backlinedsp-free.exe --session="ruta\gira.backline"`.
- Las teclas `Ctrl`+`N`, `Ctrl`+`O` y `Ctrl`+`Mayús`+`S` están reservadas: si un cue las tenía como tecla de disparo, la pierde
  y BacklineDSP lo avisa una vez, diciendo cuál (capítulo 6).

## Elegir la interfaz: Canales › Dispositivo

*Desde la beta.7 la pantalla I/O es la subpestaña **Dispositivo** del modo **Canales** (capítulo 18).*

Toque la sección de salida del Rack, abra el modo **Canales** (tecla `4`) y pulse la subpestaña **Dispositivo**, o elija "Canales ›
Dispositivo (I/O)" en la paleta de comandos (`Ctrl`+`K`). La subpestaña tiene tres bloques.

**Dispositivo**

- **Tipo**: el driver de audio, por ejemplo ASIO o WASAPI.
- **Entrada y salida**: en WASAPI hay dos listas, "Entrada" y "Salida", y cada una cambia sólo su lado.
  En ASIO hay una sola lista.
- **Tasa de muestreo y buffer**: se eligen en la misma pantalla.
- **Detalle**: "Ver detalle" describe uno a uno los dispositivos de un tipo.
- **Presupuesto de latencia**: se elige en esta misma subpestaña. Se explica en el capítulo 13.

Al tocar un dispositivo, la pantalla lo describe antes de usarlo y muestra "Describiendo…" mientras tanto.
Si el driver no responde en 6 segundos, la pantalla explica el motivo y no cambia nada.
Un dispositivo ASIO sin su interfaz conectada aparece como "desconectada".

**Patch**

Asigne a cada canal la entrada física y la salida física que quiera usar. Las celdas son táctiles. El mismo patch se cambia canal a
canal en la ficha de la subpestaña **Canales**, con un botón por cada canal físico del dispositivo.

**Diagnóstico**

- **Cortes de audio** (antes «xruns»): contador de veces que el sonido no llegó a tiempo a la interfaz de audio. Si sube durante un show,
  toque el indicador «N cortes» para ver la causa más frecuente y qué probar (capítulo 20). Si el consejo le pide subir el buffer, hágalo aquí;
  con Windows Audio compartido el buffer lo fija Windows. El botón «Poner a cero» pone el contador a cero.
- **Medir latencia real** (prueba de loopback): mide la latencia de su interfaz con un cable.
  1. Con un cable (jack o XLR según la interfaz), conecte una **salida** de la interfaz a una **entrada**. Por defecto la
     prueba usa la primera salida y la primera entrada abiertas. **Baje el volumen de lo que escuche por esa salida**: la
     prueba emite tres impulsos cortos, a un nivel moderado, sólo por esa salida.
  2. Pulse **Medir latencia real**. Verá "Midiendo…" durante un par de segundos como mucho. **Cancelar** la detiene.
  3. Lea las tres cifras:
     - **Total**: lo que tarda una señal en salir y volver a entrar, medido de verdad.
     - **Informada por el driver**: lo que el driver de la interfaz dice que tarda.
     - **Añadida por el host**: la diferencia (total menos informada). Cerca de 0 es lo esperado. Un valor claramente
       positivo es retardo que el driver no declara; uno negativo, que el driver declara de más.
  4. Si sale "Sin señal: conecta un cable de la salida N a la entrada M", el cable no está puesto o va a otra entrada.
  La prueba está bloqueada con el modo SHOW activo, porque emite señal por la salida.

![Canales › Dispositivo con el motor simulado en marcha](../versiones/img/0.10.0-beta.8/37-io-motor-simulado-normal-oscuro.png)

![Medida de latencia en curso](../versiones/img/0.10.0-beta.8/38-io-loopback-midiendo-normal-oscuro.png)

*Pendiente de verificar con interfaz de audio*: la medida con un cable real en una interfaz de audio. La pantalla y la
medida están implementadas; las cifras de latencia de una interfaz concreta todavía no se han tomado.

## Qué significa "Abriendo…"

Cuando Dispositivo muestra "Abriendo…", el motor está abriendo la interfaz. Espere sin tocar el dispositivo.
Mientras tanto, el resto de la aplicación sigue respondiendo.

## Aviso: ASIO y WASAPI exclusivo

ASIO y WASAPI en modo exclusivo reservan la interfaz. Mientras BacklineDSP la tiene abierta, otras aplicaciones de audio
no pueden usarla. Cierre antes las aplicaciones que usen la misma interfaz, por ejemplo un DAW o un programa de
mezcla. No cambie de dispositivo durante el show sin avisar al equipo.

## Si el dispositivo falla

Si BacklineDSP no puede abrir el dispositivo que eligió, vuelve al dispositivo anterior si sigue disponible y lo dice en la
pantalla con el motivo.

![Fallo al cambiar de dispositivo: el motor se mantiene y explica el motivo](../versiones/img/0.10.0-beta.8/39-io-fallo-revierte-normal.png)

Si no había ningún dispositivo abierto antes, el motor queda en error. En ese caso, elija otro dispositivo en Canales › Dispositivo.

## Comprobar que suena

1. En Canales › Dispositivo, compruebe que la entrada y la salida son las de su interfaz y que no aparecen como "desconectada".
2. Vuelva al Rack. Compruebe que el canal tiene entrada asignada en el patch.
3. Compruebe que el canal no está en "M" (mute) y que el fader no está al mínimo.
4. Mire los medidores de entrada y de salida. Si la entrada no se mueve, revise el cable y la señal en la interfaz.
5. Si sigue sin sonido, consulte el capítulo 7.

Versión del manual: 0.10.0-beta.26