# 7. Problemas frecuentes

Busque el síntoma en la primera columna. Pruebe las soluciones en orden.

| Síntoma | Causa probable | Solución |
|---|---|---|
| No suena nada | Dispositivo de entrada o salida equivocado | En Canales › Dispositivo, elija la interfaz en "Entrada" y en "Salida". Compruebe que no aparece como "desconectada". |
| No suena nada | Canal sin entrada en el patch | En Canales, elija el canal y asigne su entrada física en "Patch". |
| No suena nada | Canal silenciado o fader en mínimo | Quite "M" del canal y suba el fader. |
| No suena nada | Otra aplicación tiene la interfaz en exclusiva | Cierre la otra aplicación de audio y elija de nuevo el dispositivo en Canales › Dispositivo. |
| No suena nada tras elegir dispositivo | El dispositivo nuevo no abrió y no había otro anterior disponible | Elija otro dispositivo en Canales › Dispositivo. Si el anterior sigue disponible, BacklineDSP vuelve a él solo y lo indica. |
| "Abriendo…" no termina | La interfaz tarda en responder o está ocupada | Espere unos segundos. Si sigue igual, cierre la aplicación y vuelva a abrirla. |
| Los cortes de audio suben durante el show | Buffer demasiado pequeño para el equipo, u otra aplicación que usa el procesador | Toque el indicador «N cortes · M avisos» de la barra: el panel muestra la causa más frecuente y «Qué probar primero» (capítulo 20). Si el consejo pide subir el buffer, hágalo en Canales › Dispositivo (con Windows Audio compartido no se puede). Cierre otras aplicaciones de audio y ponga el contador a cero para medir desde ahora. |
| Una ventana de plugin tapa PÁNICO, SHOW o los cues | La ventana flotante quedó encima de la barra | El ojo del plugin se pone en rojo. El indicador «Avisos» de la barra lo recoge en su lista. Toque el ojo para recolocar la ventana o mostrarla (capítulo 11). |
| No veo el número de cortes | El indicador se acorta en ventanas estrechas, o con letra grande o muy grande la ventana pide más ancho | El indicador no desaparece: se acorta a «7 · 3» con iconos y después a una insignia con el número de cortes (capítulo 20). Con «Muy grande» la ventana crece sola hasta el ancho que necesita la barra. |
| Hay cortes al abrir la aplicación | Son los primeros 2 segundos tras abrir el audio, que no se suman | Míralos en el panel de cortes: aparecen en «Al arrancar el audio» y no cuentan en el total (capítulo 20). |
| "Sin señal" en la prueba de latencia | El cable no está puesto o va a otra entrada | Conecte la salida y la entrada que indica el aviso, y repita "Medir latencia real". |
| Un plugin aparece como "falta" | El plugin no está instalado o cambió de ruta | Instale de nuevo el plugin y use "Volver a escanear todo". O sustitúyalo con "Reemplazar". |
| Un plugin aparece en "Fallaron" | BacklineDSP lo marcó tras un fallo al escanear | Pulse "Reintentar" en la pestaña "Fallaron". Si vuelve a fallar, queda otra vez en la lista. |
| Una carpeta de plugins aparece en ámbar | El disco o la carpeta no están conectados | Conéctelos. Al volver, la carpeta se usa sin hacer nada más. |
| El editor del plugin no aparece | El plugin no tiene editor propio, o el motor no pudo abrirlo | Se muestra la lista de parámetros como respaldo. Si fue un rechazo del motor, pulse "Editor" para reintentar. Ver el capítulo 11. |
| La tablet no conecta | La red local está cerrada | En "Ajustes", sección "Tablet", abra el emparejamiento, active "Permitir tablets en la red local" y escanee el QR de nuevo. |
| La tablet no conecta | El QR ha cambiado de token | El token cambia en cada arranque. Escanee el QR de la pantalla actual. |
| La tablet no conecta | Cortafuegos de Windows | Acepte el permiso de red que pide Windows la primera vez. |
| La tablet dice "Sólo 1 remoto en Free" | Ya hay otra tablet o remoto conectado | Desconecte el otro remoto. Free admite uno. |
| El título de la ventana y el nombre de la sesión llevan un punto «●» | La sesión tiene cambios sin guardar | Pulse `Ctrl`+`S` (si aún no tiene archivo, pregunta el nombre y la carpeta). Al cerrar, elija "Guardar y salir". |
| «Guardar y salir» pide un nombre y una carpeta | La sesión es nueva y todavía no tiene archivo | Elija nombre y carpeta. Si cancela el diálogo no se guarda ni se cierra. |
| Aparece «No se pudo guardar…» o «No se pudo abrir «…»» | El motor no pudo escribir o leer el archivo (disco lleno, archivo dañado, sin permiso, sesión de otra versión) | El aviso trae el motivo del motor y queda en la lista de avisos (indicador «Avisos» de la barra). Pruebe «Guardar como…» en otra carpeta; si no abre, la copia anterior `<nombre>.bak` está junto a la sesión. |
| «Nueva sesión», «Abrir…» o «Abrir reciente» están atenuadas | El modo SHOW está activo (dice «bloqueado en SHOW» a la derecha) | Desactive el modo SHOW desde el interruptor de la barra superior. Guardar y Guardar como… siguen disponibles. |
| No veo la barra de menús | Está en modo Táctil, o está en macOS, o no hay conexión con el motor | En Táctil se oculta: use la paleta (`Ctrl`+`K`) o Ajustes. En macOS es la barra del sistema, arriba de la pantalla. Sin motor, la ventana enseña el panel de arranque o de error. |
| Al hacer doble clic en una sesión no se abre otra ventana | Es lo previsto: la ventana ya abierta recibe el archivo | Si hay cambios sin guardar, pregunta antes. Con el modo SHOW activo lo rechaza con un aviso; desactívelo y repita. |
| Un cue ya no se dispara con su tecla y salió un aviso | Su tecla era `Ctrl`+`N`, `Ctrl`+`O`, `Ctrl`+`Mayús`+`S` (o `Ctrl`+`K`/`Ctrl`+`S`/`Esc`), que son de la aplicación | Asígnele otra tecla desde la pantalla de Cues (capítulo 6). |
| BacklineDSP dice "La sesión es de una versión más nueva" | La sesión la guardó una versión más nueva de BacklineDSP | Use una versión igual o más nueva. BacklineDSP no la sobrescribe: avisa y no guarda encima. |
| Una sesión corregida al abrirla dejó su archivo antiguo | Al abrir una sesión con problemas (avisos de carga) BacklineDSP la corrige en memoria, pero no toca el archivo hasta que usted guarde | Cerrar sin cambios deja el archivo intacto (los cambios hechos dentro de la carátula de un plugin cuentan como cambios y se guardan). Al guardar por primera vez, el contenido original se conserva en `<nombre>.original-<fecha>.bak`, junto a la sesión; ese archivo no se sobrescribe. Si no se puede hacer esa copia, la sesión se guarda igualmente y BacklineDSP lo avisa. El archivo `<nombre>.bak` es distinto: se sobrescribe en cada guardado y sólo guarda la versión anterior. Una sesión guardada con una versión más nueva se abre en sólo lectura: BacklineDSP no la sobrescribe con «Guardar» (ni escribiendo su misma ruta en ningún formato); si la cambia y cierra, el cambio se guarda aparte y BacklineDSP lo recupera al abrirse de nuevo sin sesión (otra vez en sólo lectura; use «Guardar como» para conservarlo en otro archivo). BacklineDSP tampoco sobrescribe, con «Guardar como», un archivo de una versión más nueva: elija otro nombre. |
| Aparece «Workstage sigue abierto: ciérralo y vuelve a abrir BacklineDSP para traer tus ajustes.» | Había un Workstage en marcha, así que no se movió nada | Cierre Workstage y vuelva a abrir BacklineDSP. Mientras tanto, BacklineDSP arranca con datos vacíos. |
| Aparece «… menos: …» al traer los datos de Workstage | Algún archivo estaba en uso y no se pudo trasladar | Cierre Workstage y vuelva a abrir BacklineDSP: se reintenta. Lo que falte sigue en `%LOCALAPPDATA%\Workstage`. |
| No encuentra una sesión de Workstage en BacklineDSP | Las sesiones `.wstage` no se mueven: siguen donde las guardó Workstage | Ábrala con `backlinedsp-free.exe --session="ruta"` (capítulo 2). El original no se modifica. |
| Tras un cierre inesperado, la sesión aparece con cambios que no guardé | BacklineDSP recupera el último autoguardado al arrancar y lo dice | Es lo previsto: «Se han recuperado los cambios sin guardar de «X»…». Si los quiere, guarde (`Ctrl`+`S`). Si no, el botón «Volver a la versión guardada» (con confirmación) descarta lo recuperado y abre el archivo guardado. |
| El instalador avisa de SmartScreen | La beta no está firmada digitalmente | Pulse "Más información" y "Ejecutar de todas formas". Ver el capítulo 1. |
| El instalador no aparece | Otro instalador está abierto | Cierre los otros instaladores e inténtelo de nuevo, o use el zip (capítulo 1). |
| Un cambio de dispositivo está atenuado | El modo SHOW está activo | Desactive el modo SHOW desde el interruptor de la barra superior. |
| Ajustes está atenuado | El modo SHOW está activo | Desactive el modo SHOW desde el interruptor de la barra superior. |
| Un cue no carga con MIDI | No hay dispositivo MIDI elegido, el dispositivo aparece como "No encontrado" o el cue no tiene Program Change | En "Ajustes", sección "MIDI", elija el dispositivo (debe decir "Conectado") y asigne el Program Change con "Aprender". Ver capítulo 9. Mientras tanto, use el botón, las flechas o la tecla. |
| "Aprender" se queda en "Esperando MIDI…" | El controlador no envía Program Change, o es otro dispositivo | El aprendizaje caduca a los 30 segundos. Compruebe el dispositivo elegido y que el controlador manda Program Change (no notas ni CC). |
| Aparece «La interfaz se cerró de forma inesperada…» | La ventana se cerró sola (fallo de la aplicación). El audio no se corta: el motor sigue sonando y vuelve a abrirla | No hace falta hacer nada. El aviso queda en la lista de avisos. Si se repite, vea «Si la interfaz se cierra sola» más abajo. |
| Aparece «La interfaz se cerró 3 veces seguidas…» | El motor dejó de reabrirla para no entrar en bucle; el audio sigue sonando | Pulse «Guardar informe» y envíenoslo. Para recuperar la ventana, abra BacklineDSP otra vez: se conecta al motor que sigue sonando. |
| Aparece «El motor en marcha es la … y esta aplicación la …» | Se actualizó la aplicación con un motor antiguo todavía sonando | «Reiniciar el motor» guarda la sesión, pide confirmación («Reiniciar el motor corta el audio unos segundos») y lo cambia por el de esta versión, abriendo la misma sesión. Hágalo entre canciones, nunca en pleno show. Si el aviso dice «Reinícialo desde donde lo lanzaste», el motor se arrancó aparte (`--headless`): BacklineDSP no lo toca. |
| Aparece «Al abrir «…» se corrigieron N cosas y faltan M plugins» | Al abrir la sesión, BacklineDSP corrigió o descartó algo (una ganancia fuera de rango, un envío a un canal que ya no existe…) o faltan plugins | Toque «Ver detalles»: cada línea dice qué pasó y en qué canal o cue. «Copiar» lleva el listado al portapapeles para enviárnoslo. También está en la paleta de comandos, «Avisos de carga…». |
| El indicador «Avisos» de la barra está en ámbar o en rojo | Hay avisos sin ver (ámbar) o algo que afecta al sonido y sigue así (rojo) | Toque el indicador: la lista enseña todos los avisos, con su hora y su botón. Al abrirla, lo visto deja de estar en ámbar. El rojo sigue mientras el problema siga. |
| Sale un aviso de que un plugin dio un error interno | Un plugin falló mientras atendía una acción (mostrar un valor, fijar un parámetro, medir su editor…) | El motor y el audio siguen: no hace falta hacer nada si no se repite. Si se repite, pulse «Exportar informe» en la pestaña «Historial de cortes» del panel «Avisos y cortes de audio» (capítulo 20) y envíenoslo, con qué estaba haciendo y a qué hora. |
| Sale «El motor tuvo un error interno y sigue funcionando.» | Una parte del motor falló mientras trabajaba | El motor sigue: no hace falta hacer nada si no se repite. Si se repite, use «Exportar informe» como en la fila anterior. |
| La barra dice «SOLO EN LA PA · …» en rojo | Hay un solo puesto y no hay salida de escucha disponible: el público oye el solo y los demás canales se callan | Toque el indicador de solo para quitar todos los solos. Para oír el solo sólo usted, elija una salida de escucha en Canales › Dispositivo, bloque «Escucha (auriculares)» (capítulo 21). |
| Aparece «Se han quitado los solos: la salida de escucha cambió o se quitó.» | Se cambió o se quitó la salida de escucha | El botón «Canales › Dispositivo» lleva al bloque «Escucha (auriculares)»: elija otras salidas y vuelva a poner el solo. Se quitan a propósito: un solo nunca cambia de destino por sorpresa. |
| Aparece «Se han quitado los solos: el dispositivo de audio cambió o dejó de estar disponible.» | Se cambió el dispositivo de audio por otro (aunque el nuevo abra bien), o no se pudo abrir el actual al cambiar su configuración (por ejemplo, el buffer) ni volver al anterior | El mismo botón «Canales › Dispositivo»: elija otras salidas de escucha y vuelva a poner el solo. |
| Aparece «Se han quitado los solos: ha cambiado por dónde suenan (la salida de escucha o el dispositivo).» | Un motor anterior a esta versión no dice la causa (en el remoto aparece otro texto, capítulo 21). Con esta versión, en una sesión cargada en la que un canal usaba las salidas de escucha y deja de usarlas | El mismo botón «Canales › Dispositivo». |
| El bloque «Escucha» dice «El dispositivo no tiene Sal 3-4» | La sesión se guardó con otra interfaz, que sí tenía esas salidas | Elija salidas que tenga la interfaz actual. Mientras tanto los solos suenan en la PA y la barra lo avisa en rojo. |
| En el bloque «Escucha» no hay lista «Sale por»: sólo el texto «Sin salidas libres: todas las usa algún canal» | Todas las salidas de la interfaz las usa algún canal y no hay escucha designada | Quite la salida de un canal o de un grupo para dejar un par libre (Canales › Patch). |
| «Sale por» está atenuado | El modo SHOW está activo | En SHOW la salida de escucha no se cambia; el nivel y el punto sí. Desactive SHOW para cambiarla. |
| Al elegir las salidas de la escucha el audio se corta unos segundos | Esas salidas aún no estaban abiertas y el dispositivo se reabre | Es normal: dura unos segundos, según la interfaz de audio. Hágalo fuera del show; el bloque dice «Abriendo…» mientras tanto. |
| El pánico no se apaga | Un toque corto sólo avisa | Mantenga pulsado el botón PÁNICO 1 segundo, o pulse `Ctrl`+`Espacio` dos veces en menos de 1,5 s. |

Si ninguna solución sirve, anote el texto exacto del aviso y la hora. Así será más fácil encontrar el fallo. Si algo falla de
verdad, envíenos además el informe de diagnóstico.

## Dónde están los avisos

Ya no hay cajas que tapan los faders ni los botones. Hay tres sitios:

- **El indicador «Avisos» de la barra superior** (junto al número de cortes). Ámbar: hay avisos sin ver. Rojo: algo afecta al
  sonido y sigue así. Gris: nada que contar. Tóquelo para abrir la lista (capítulo 20).
- **La lista de avisos**, en el panel «Avisos y cortes de audio». Tiene todos los avisos de la sesión, cada uno con su hora,
  su texto entero y su botón («Reiniciar el motor», «Guardar informe», «Ver detalles», «Canales › Dispositivo»…). No tiene «✕»:
  se vacía al abrir otra sesión, salvo los fallos del dispositivo de audio que sigan vigentes y los avisos del motor que no
  dependen de la sesión.
- **La línea de motivo**, en la franja de modos. Cuando algo no se puede hacer (por ejemplo, con el modo SHOW activo), lo dice
  ahí, en una línea, y la línea se borra sola (capítulo 16).

Las confirmaciones de lo que acaba de hacer (un cue cargado, SHOW activado, una sesión guardada…) **no se muestran**: el
programa no le avisa de lo que usted ya sabe. La única confirmación que queda es «Informe guardado en …», que va a la lista
con su botón «Abrir carpeta».

Los sucesos que no pidió (solos quitados, un plugin que no se cargó, un dispositivo que se perdió) van a la lista. Si alguno
afecta al sonido, el indicador se pone en rojo mientras siga vigente.

### Al abrir una sesión

Si al abrir la sesión BacklineDSP corrigió o descartó algo, o faltan plugins, queda un aviso en la lista (el indicador «Avisos» se pone en ámbar):
«Al abrir «Bar La Ruta» se corrigieron 3 cosas y falta 1 plugin.». «Ver detalles» abre una lista con una línea por cada cosa:
**ERROR** (algo que no se pudo cargar; va el primero, en rojo; el resumen dice «hay N errores»), **FALTA** (plugins sin instalar; su hueco y sus ajustes se conservan), **CORREGIDO** (un valor que BacklineDSP cambió, por ejemplo una ganancia fuera de rango), **DESCARTADO** (algo que quitó, por ejemplo un envío a un canal que ya no existe), **CONSERVADO** (algo que no entiende y guarda tal cual, por ejemplo un tipo de canal desconocido; cada línea dice el
canal o el cue) y **OTRA VERSIÓN** (cosas de una versión más nueva que se guardan sin aplicar). «Copiar» deja el listado, con el
nombre de la sesión y la fecha, en el portapapeles. Si la sesión no dio nada que contar, no sale ningún aviso. Al abrir otra
sesión, el resumen se sustituye por el suyo.

## Si la interfaz se cierra sola

BacklineDSP tiene dos partes: el **motor**, que lleva el audio, y la **ventana**. Si la ventana se cae, el motor sigue sonando y
la vuelve a abrir solo (sin quitar el primer plano a lo que esté usando). Al volver, la ventana lo cuenta en la lista de avisos:

- **«La interfaz se cerró de forma inesperada a las 19:53. El audio no se cortó.»** Sale una vez por cada caída, también si
  abre la aplicación horas después.
- **«Conectado a un motor independiente: no se cerrará al salir.»** Sale al abrir la aplicación cuando se conecta a un motor
  arrancado aparte (`--headless`). Si la ventana volvió tras una caída, sólo sale el aviso de la caída.
- **«La interfaz se cerró 3 veces seguidas; el audio siguió sonando…»** El motor deja de reabrirla para no entrar en bucle.
  Pulse «Guardar informe» (el mismo informe de diagnóstico de arriba) y abra BacklineDSP a mano.
- **«El motor en marcha es la … y esta aplicación la …»** Sólo si las versiones son distintas (los metadatos tras «+», como
  «+local», no cuentan). «Reiniciar el motor» **sólo reinicia el motor de esta aplicación** y siempre pide confirmación porque
  corta el audio unos segundos. Antes guarda la sesión abierta y, al volver, **abre esa misma sesión** (si la sesión no tiene nombre y no tiene cambios, no hay nada que reabrir: el motor nuevo empieza con una sesión nueva y vacía). No procede, y se lo dice,
  cuando: **otra ventana de BacklineDSP está usando el motor** («Otra ventana está usando este motor. Ciérrala y vuelve a
  intentarlo.»; el motor no se toca); **hay cambios sin guardar que no se pueden guardar** (sesión sin nombre o de una versión
  más nueva: «Guarda la sesión con otro nombre y vuelve a intentarlo.»; si el guardado falla tampoco se reinicia); o **SHOW está
  activo** (el botón sale atenuado: «Sal de SHOW para reiniciar el motor.»). Con un **motor independiente** (`--headless`) el
  aviso no trae botón y termina con «Reinícialo desde donde lo lanzaste.»: BacklineDSP nunca cierra ni lanza un motor que no es
  suyo. Mientras reinicia, la ventana sigue funcionando y el aviso dice «Reiniciando el motor…»; si el motor no vuelve a arrancar,
  cierre BacklineDSP y ábralo de nuevo.

Al cerrar la aplicación desde su ventana se cierra también su motor, **salvo** que otra ventana de BacklineDSP lo esté usando (el
motor sigue para ella) o que se haya arrancado aparte (`--headless`), que nunca se cierra desde la aplicación.

## Envíenos el informe de diagnóstico

BacklineDSP puede guardar con un clic un archivo de texto con todo lo que necesitamos para entender un fallo: xruns, latencia
rara, un plugin que no carga o un dispositivo que no abre. No lleva audio ni su música. Sí lleva **el nombre del equipo y rutas de
archivos** (la carpeta de datos, la sesión y los plugins que fallaron). Léalo antes de enviarlo y borre lo que no quiera
compartir. El informe se puede abrir con cualquier editor de texto.

### Cómo generarlo

1. **Desde Canales › Dispositivo.** Abra el modo Canales, la subpestaña Dispositivo, y baje hasta "Diagnóstico". Pulse "Exportar informe de diagnóstico". Para elegir usted la carpeta
   y el nombre, pulse "Guardar como…".
2. **Desde "Ajustes".** Abra "Ajustes", sección "Datos y sesión", y pulse el mismo botón en "Informe de diagnóstico".
3. **Desde la tablet o el navegador (remoto).** Abra la pestaña "Ajustes" y pulse "Exportar informe de diagnóstico". El navegador
   descarga el archivo `backlinedsp-AAAAMMDD-HHMMSS.md` en su carpeta de descargas.
4. **Desde la línea de comandos.** Con la aplicación abierta, `backlinedsp-cli diagnostics --save` lo guarda en la carpeta de datos.
   `backlinedsp-cli diagnostics ruta\informe.md` lo guarda donde indique, y `backlinedsp-cli diagnostics` lo imprime en pantalla.
   Con `--json` sale en formato JSON.

Los botones de la aplicación funcionan también con el modo SHOW activo: el informe sólo lee.

### Dónde queda el archivo

Al pulsar "Exportar informe de diagnóstico" sale un aviso: "Informe guardado en …" con la ruta completa y el botón "Abrir
carpeta". Púlselo para ver el archivo en el explorador. Si no lo pulsa, el aviso desaparece solo a los 12 segundos. El archivo
queda igualmente en esta carpeta, con la fecha y la hora en el nombre:

```text
%LOCALAPPDATA%\BacklineDSP\diagnostics\backlinedsp-AAAAMMDD-HHMMSS.md
```

Si el motor no puede escribir (por ejemplo, el disco está lleno), la aplicación lo dice con el motivo. Pruebe entonces "Guardar
como…" en otra unidad.

### Qué contiene

El informe tiene once apartados, en este orden:

| Apartado | Qué incluye |
|---|---|
| Aplicación y motor | Versión de la aplicación y del motor, edición, tiempo en marcha, modo SHOW y pánico. |
| Sistema | Sistema operativo, procesador, núcleos, memoria y **nombre del equipo**. |
| Dispositivo de audio | Tipo, entrada y salida elegidas, tasa, buffer, canales, latencia reportada por el driver, tiempo de apertura y último error. |
| Rendimiento | Carga de CPU y xruns. |
| Latencia por canal y ruta | La latencia de cada canal y los retardos de compensación entre rutas. |
| Plugins cargados | Formato, nombre, versión, latencia y estado de cada plugin. |
| Escáner y lista negra | Resumen del último escaneo y los archivos que fallaron, con su **ruta**. |
| Avisos y errores recientes | Los últimos 50 avisos del motor y órdenes rechazadas (por ejemplo, un cambio bloqueado por el modo SHOW). |
| Control MIDI y OSC | Dispositivo MIDI elegido, asignaciones y último mensaje. |
| Red | Si la red local está abierta, el puerto y los remotos conectados. |
| Sesión | Nombre, **ruta de la sesión** y su tamaño, número de canales, plugins y cues, y carpeta de datos. |

Termina con la línea "Generado por BacklineDSP <versión>".

### Qué hacer con él

Adjunte el archivo al correo que nos escriba a soporte@backlinedsp.com contando qué pasó, y añada qué estaba haciendo y a qué hora. Con el informe
y esos datos solemos poder reproducir el problema sin pedirle nada más.

Versión del manual: 0.10.0-beta.26