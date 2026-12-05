# 21. Salida y envíos

*Este capítulo describe la beta.18.*

Aquí se explica por dónde sale cada canal, cómo se manda una señal a un bus y cómo se reparte el sonido entre canales.
Se trabaja con la columna «Salida y envíos» de la Cadena (capítulo 3), con el pie de cada tira del Rack y con la
pantalla de plugin (capítulo 11).

## Cinco palabras

| Palabra | Qué es | Dónde se ve |
|---|---|---|
| **Salida** | Por dónde sale el canal: física, grupo o «Sin salida». | «Va a» en la Cadena; pie de la tira. |
| **Grupo** | Bus que junta canales; los que salen por él suman su señal. | «→ 5 Batería» en «Va a». |
| **Bus de efecto** | Bus que recibe copias de canales (reverb, delay). | «+ Bus de efecto» en la columna. |
| **Envío** | Copia de la señal de un canal a un bus de efecto. | Fila del bus en la columna del canal. |
| **Key** | Señal de control de un plugin (por ejemplo, el bombo para un compresor). | Celda «KEY» del plugin. |

### Salida a grupo y envío

|  | Salida a grupo | Envío a bus de efecto |
|---|---|---|
| Qué le pasa a la señal | Sale entera por el grupo; deja su salida física. | Se copia; el canal sigue en su salida. |
| Cuántas puede tener un canal | Una: sólo una «Va a». | Las que quiera: un envío por bus. |
| Con PÁNICO | Sigue saliendo por el grupo, en seco. | Se silencia (ver «Pánico y buses»). |

## La columna «Salida y envíos»

Está a la derecha de la Cadena, fija, y de arriba abajo tiene:

- **«Va a: Sal 1-2 ▾»**: la salida del canal. Debajo, **«Hasta la PA»** con la latencia hasta la salida, por ejemplo
  «Hasta la PA 2,7 ms».
- **«Ganancia de entrada»**: deslizador de −24 a +12 dB. Actúa antes del primer plugin.
- **«Fader»**: el fader del canal, el mismo que en el Rack.
- Una fila por **bus de efecto** (por ejemplo «5 Reverb»), con su nivel, Post/Pre, M y «⋯» para elegir la toma.
  Una fila a «−∞» todavía no tiene envío: el envío se crea al soltar su fader, con el nivel en el que se suelta.
- **«+ Bus de efecto»**, al final de las filas.
- **Keys que manda** este canal, con su botón «Quitar».

![La Cadena con el nodo «SALIDA» y la columna «Salida y envíos»](../versiones/img/0.10.0-beta.18/42-cadena-fin-selector-normal-1366.png)

Con el modo SHOW, «Va a», crear buses y elegir key salen atenuados y dicen por qué. El fader del canal y el de los
envíos que ya existen siguen funcionando, porque es mezcla y no routing.

## Guion 1: dos plugins en paralelo

Caso: un bajo DI con un «Comp bajo» y una «Distorsión» que suenan a la vez, y se juntan al final.

1. En la Cadena del canal, toque «⋯» del plugin que ya está en la cadena (el «Comp bajo»).
2. Elija **«+ Rama en paralelo»**. Se abre la biblioteca.
3. Elija el plugin (la «Distorsión»). Entra en paralelo con el que tocó y las dos ramas
   se juntan solas en un punto **⊕** con «2 ramas».

Si el plugin nuevo debe ir detrás y no al lado, use **«+ Plugin detrás»** del mismo menú.

![Dos ramas en paralelo unidas en ⊕](../versiones/img/0.10.0-beta.14/04-dos-ramas.png)

## Guion 2: reverb compartida a −12 dB

Caso: la «Voz» y los demás canales mandan una parte de su señal a una misma reverb.

1. Abra la **CADENA** del canal «Voz».
2. Toque **«+ Bus de efecto»**, al final de las filas de la columna.
3. Elija la reverb en la biblioteca. Se crean el bus, con el nombre de la familia del plugin («Reverb»), y el plugin.
   Todavía no hay envío: la fila «Reverb» queda a «−∞».
4. En la fila «Reverb» de «Voz», suba el fader hasta **−12**. Al soltarlo se crea el envío con ese nivel.
5. Para cada canal más: **›** (el siguiente canal) y su fila «Reverb», igual que en el paso 4.

En la Cadena de la reverb, la Entrada dice **«RECIBE DE · 2 canales»** (el número cambia) y tiene una fila por canal.
«Post» toma la señal después del fader del canal y «Pre» antes; se cambia en la fila del envío.

![Bus de efecto con «RECIBE DE»](../versiones/img/0.10.0-beta.16/02-cadena-del-bus-recibe-de-normal-oscuro.png)

## Guion 3: la key del compresor, desde el bombo

Caso: el «Comp bajo» del canal «2 Bajo DI» reacciona a lo que suena en el «3 Bombo».

1. Abra la **CADENA** del canal «2 Bajo DI».
2. Toque la celda **«KEY»** del «Comp bajo». Se abre «Key desde: …» con la lista de canales.
3. Elija **«3 Bombo»**. La celda pasa a **«KEY ← 3 Bombo»**.
4. Para quitar la key, elija **«—»** en la misma lista.

En el Rack, el menú «⋯» del plugin tiene **«Key desde…»**, que abre la misma lista. No hace falta ir al canal del bombo.
La key se crea antes del fader y a 0 dB. Con SHOW, la lista sale atenuada.

![Lista «Key desde» en el compresor](../versiones/img/0.10.0-beta.14/05-key-desde.png)

## Guion 4: Bombo y Caja a un grupo «Batería»

Caso: el «3 Bombo» y el «4 Caja» salen juntos por una sola salida, «Batería».

1. En el Rack, toque la ruta del pie de la tira del «3 Bombo» (por ejemplo «→ Sal 1-2»). Se abre **«Va a»**.
2. Elija **«+ Nuevo grupo…»**. Se abre el diálogo «Nuevo grupo» con el campo «Nombre», que propone «Grupo» y un número.
   Escriba **«Batería»** y toque **«Crear»**. Con eso el canal ya sale por el grupo.
3. En el pie de la tira del «4 Caja», abra «Va a» y elija **«→ 5 Batería»** (el número es el del grupo).

Después, el pie de la tira del bombo dice «→ 5 Batería», y la tira del grupo dice «GRUPO · 2 canales». En la Cadena,
«Hasta la PA» suma la latencia del grupo y una segunda línea la desglosa: «Voz 1,3 ms + Batería 2,7 ms = 4,0 ms».

- **Quitar el grupo** avisa antes: «Salen por él: 2 Bombo, 3 Caja; pasarán a Sal 1-2». Los canales vuelven a la salida
  que se indica.
- **Solo** en el grupo deja sonar los canales que salen por él (ver «Solo»).
- **PÁNICO** no calla el grupo (ver «Pánico y buses»).

![Bombo y Caja, grupo «Batería»](../versiones/img/0.10.0-beta.16/21-rack-bombo-y-caja-en-bateria-normal-oscuro.png)

### Un grupo que sale por otro grupo

Un grupo también puede elegir otro grupo en su «Va a». Si «Batería» ya llega a «Subgrupo», «Subgrupo» no puede salir
por «Batería»: esa opción sale atenuada y dice por qué, «Crearía un bucle: «Batería» ya llega a «Subgrupo»».

## Guion 5: por dónde sale un canal

Hay tres sitios donde se ve, y todos llevan al mismo selector:

- **Rack**: el pie de la tira dice «→ Sal 1-2», «→ 5 Batería» o «Sin salida».
- **Cadena**: la columna dice «Va a: Sal 1-2 ▾». El nodo **«SALIDA»** del lienzo también abre esa lista.
- **Canales**: la línea del patch dice, por ejemplo, «Ent 1 · → 5 Batería» (capítulo 18).

![Pie de la tira del Rack con la ruta y «Va a»](../versiones/img/0.10.0-beta.14/07-rack-ruta-al-pie.png)

## Pánico y buses

PÁNICO (capítulo 5) se activa con el botón de la barra superior o con Ctrl+Espacio
(Cmd+Espacio en macOS). La ayuda del botón dice:
«pone todo en bypass al instante. Para apagarlo, mantén pulsado 1 s». Con los buses, el efecto es este:

| Qué suena | Con PÁNICO activo |
|---|---|
| Plugins de la cadena de un canal, en la señal que suena | Pasan a su señal seca (bypass). |
| Envío a un bus de efecto | Se silencia. El bus queda sin entrada. |
| Canal que sale por un grupo | Sigue saliendo por el grupo, en seco. |
| Salida física de la interfaz | Sigue. PÁNICO no la cierra. |

La fila «El bus queda sin entrada» se deduce del compilador del grafo de audio: no está probada con audio.

## Solo y escucha (auriculares)

La ayuda de **Solo** en el Rack dice: «deja sonar sólo este canal (y los que también estén en solo)». Pero **por dónde**
suena el solo depende de si ha designado una salida de escucha. Hay dos casos y la barra superior le dice cuál es el que
tiene en cada momento.

### Con escucha: el solo suena sólo por los auriculares

Elija una vez, en **Canales › Dispositivo**, el bloque **«Escucha (auriculares)»**:

| Control | Qué hace |
|---|---|
| **Sale por** | Un par de salidas (Sal 3-4) o una sola (mono) de las que ningún canal usa. «Sin escucha» la quita. Si no queda ninguna libre y no hay escucha designada, en lugar de la lista aparece el texto «Sin salidas libres: todas las usa algún canal». |
| **Punto** | **PFL**: oye el canal antes de su fader, aunque esté bajado (es lo normal al preparar). **AFL**: lo oye después de su fader y su mute. Vale para toda la sesión. |
| **Nivel** | Cuánto suena la escucha, hasta +6 dB (de fábrica −10 dB). Una franja bajo el tirador mide lo que sale por la escucha. Se coge **por el tirador** y se arrastra (un clic o toque en la pista no lo mueve); la rueda del ratón lo sube o baja 1 dB (0,5 dB con Mayús). Doble toque sobre el tirador lo deja en −10 dB. |

La lista de salidas de la matriz de patch marca las salidas de la escucha con la palabra **«Escucha»**, y ningún canal
puede salir por ellas: si lo intenta, BacklineDSP lo rechaza y dice por qué.

Con la escucha disponible, poner el solo en un canal **no cambia la PA**: todos los canales siguen sonando para el
público y el canal en solo se oye, además, por los auriculares. Varios solos se suman en la escucha. Un grupo en solo
manda su mezcla. La barra superior dice, en ámbar, **«ESCUCHA · Voz»** (o **«ESCUCHA · 3 canales»**).

Con **SHOW** activo la salida de escucha no se puede cambiar (el bloque lo dice); el nivel, el punto y los solos siguen
funcionando.

### Sin escucha: el solo suena en la PA

Sin salida de escucha designada (o si ya no está disponible), el solo es el de siempre: los demás canales se callan en la
PA. Como eso lo oye el público, la barra superior lo avisa en rojo: **«SOLO EN LA PA · Voz»**. **Tocar ese aviso (o el
ámbar) quita todos los solos.**

| Solo en | Qué suena en la PA sin escucha |
|---|---|
| Un canal | Ese canal, y los demás canales que también tengan solo. |
| Un grupo | Los canales que salen por ese grupo, y los que salen por un grupo que sale por él. |

El solo de un bus de efecto no se describe aquí: el solo sólo sigue las salidas a grupo, no los envíos.

### Cuando la escucha deja de estar disponible

Si cambia la salida de escucha (se elige otra o se quita) o cambia el dispositivo de audio, **se quitan todos los
solos**. El aviso dice la causa, si el motor la sabe, y lleva el botón «Canales › Dispositivo» para elegir otra escucha:

- «Se han quitado los solos: la salida de escucha cambió o se quitó.» Es el caso de la salida de escucha.
- «Se han quitado los solos: el dispositivo de audio cambió o dejó de estar disponible.» Es el caso del dispositivo.

![Aviso «Se han quitado los solos: la salida de escucha cambió o se quitó.», con el botón «Canales › Dispositivo»](../versiones/img/0.10.0-beta.30/20-d-solos-quitados-salida-de-escucha-normal-oscuro.png)

Si el motor no dice la causa, el escritorio muestra el genérico «Se han quitado los solos: ha cambiado por dónde suenan
(la salida de escucha o el dispositivo).». Eso pasa con un motor anterior a esta versión; en el remoto, ese motor
muestra «Se han quitado los solos: la salida de escucha ya no está disponible.». Con esta versión puede pasar en una
sesión cargada en la que un canal usaba las salidas de escucha y deja de usarlas. Con un motor de esta versión, el
remoto muestra los mismos textos que el escritorio. *Pendiente de verificar en el remoto.*

Un solo nunca cambia de destino por sorpresa. Mientras la escucha no está disponible, los solos que ponga
suenan en la PA y la barra lo avisa en rojo.

Una pérdida del dispositivo que el motor recupera sola no quita los solos: siguen puestos y, cuando vuelve el sonido,
suenan por la escucha.
*Pendiente de verificar con interfaz de audio*: se ha comprobado con un motor de prueba que simula la pérdida, no con una
interfaz real.

Al designar unas salidas que la interfaz tiene pero aún no había abierto, BacklineDSP reabre el dispositivo: la PA se
corta unos segundos (depende de la interfaz de audio; no hay una medida con interfaz real) y el bloque dice «Abriendo Sal 3-4…». Hágalo antes del show, no durante.

PÁNICO no quita los solos ni la escucha: sólo pone los plugins en bypass.

El remoto web muestra los mismos avisos de la barra y permite poner y quitar solos, pero **no elige la salida de escucha**:
eso se hace en el ordenador (capítulo 15).

## Pendiente de verificar con interfaz de audio

Ninguna de estas funciones se ha escuchado todavía con una interfaz real. Los guiones se han contrastado con el código
y con las notas de las betas, no con audio. En particular, la escucha por auriculares está probada con el dispositivo
simulado y con tests que comparan la PA muestra a muestra, pero no con unos auriculares conectados a una interfaz: hágalo
una vez antes del primer show.

Versión del manual: 0.10.0-beta.26