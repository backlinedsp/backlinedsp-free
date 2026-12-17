# 18. Canales

*Novedad de la beta.7.*

**Canales** es el modo de la franja donde se ajusta cada canal y cada bus: su nombre, su color, su entrada y su salida
física, el fader, el mute y el solo, los envíos y el orden. Tiene una segunda subpestaña, **Dispositivo**, donde está lo que
antes era la pantalla I/O: interfaz de audio, frecuencia de muestreo, buffer, latencia y diagnóstico. Se abre con el modo
**Canales** de la franja (el cuarto), con la tecla `4` o con "Canales" en la paleta de comandos (`Ctrl`+`K`).

![Canales, subpestaña Canales, 1366 px, tema oscuro](../versiones/img/0.10.0-beta.7/c-05-lista-y-ficha-normal-oscuro.png)

Arriba están las dos subpestañas, **Canales** y **Dispositivo**, y a la derecha el recuento: "7 canales". Cuenta canales y buses juntos.

## La lista

A la izquierda hay una fila por canal y por bus, en el orden del Rack. Cada fila enseña:

- la **marca de color** del canal y su **número** y **nombre**;
- debajo, el **patch** en corto: "Ent 1 · Sal 1-2", o "Bus de efecto · Sal 5-6" / "Grupo · Sal 1-2" para un bus. Un canal que sale
  por un grupo dice "Ent 1 · → 5 Batería";
- las marcas **M** (mute) y **S** (solo) cuando están activas;
- un **medidor fino** de la salida del canal, al pie, que sirve para encontrar enseguida el canal que suena.

Toque una fila para elegir el canal; la ficha de la derecha cambia. Debajo de la lista están **+ Canal** y **+ Bus**.

## La ficha de un canal

La ficha agrupa, de arriba abajo:

- **Nombre**. "Renombrar" abre un campo; admite hasta 40 caracteres y no puede quedar vacío. Si el nombre no vale, el campo se
  queda abierto y dice por qué.
- **Color**. Doce colores del tema más **Otro color…**, donde se escribe un `#RRGGBB`. Si el canal tiene un color guardado en la
  sesión que no es de la paleta, aparece como una muestra **personalizada** ya elegida y **se conserva tal cual**: abrir la
  ficha o cambiar de tema no lo toca. Sólo cambia si usted elige otro. Un canal no puede quedarse sin color una vez elegido uno.
- **Fader** (el nivel del canal, el mismo fader del Rack y de la Cadena; actúa después de los plugins). Los botones **−** y **+** mueven medio decibelio; **0 dB** lo pone a cero. El
  rango va de −60 a +6 dB. Abajo del todo se muestra «−∞» y el canal queda **en silencio** (no 60 dB más bajo): es el
  mismo valor que el fader de la tira.
- **Mute** y **Solo**. El solo suena por la escucha (auriculares) si la ha designado en Dispositivo; si no, suena en la PA
  (capítulo 21).
- **Salida y grupos**. El selector **Salida** ofrece, además de las salidas del dispositivo, los **grupos** de la sesión («→ 5
  Batería») y **«+ Nuevo grupo…»**, que pide el nombre y crea el grupo con este canal dentro en un solo paso. Un grupo es un
  bus que junta canales (Bombo y Caja por «Batería»); el canal sale sólo por él hasta que usted elija otra salida. La ficha de un
  grupo lista también **«Salen por aquí: 2 Bombo −3,0 dB · 3 Caja 0,0 dB»** (cada canal con su fader). En el Rack y en Canales un grupo se rotula **«GRUPO · 2 canales»** (un bus de efecto, «BUS · Envíos»). Con el modo SHOW el selector sale atenuado.
- **Patch**. Un botón por cada canal físico del dispositivo actual, para la **Entrada** y para la **Salida**. Los asignados
  salen marcados; tocar uno lo asigna o lo quita. Un canal puede usar varios. Si otro canal ya usa el mismo canal físico, el
  botón lo dice al leerlo en voz alta ("también en el canal 2"). Un bus no tiene entradas físicas: recibe los envíos de otros
  canales.
- **Envíos**. La lista de los envíos del canal (a qué bus van y si son pre o post-fader), o, en un bus, de qué canales los
  recibe. **Editar envíos en la Cadena** abre la Cadena de ese canal, donde se crean y se cambian.
- **Orden**. **Subir** y **Bajar** mueven el canal un sitio en el Rack, en la Cadena y en el resto de pantallas; la ficha sigue al
  canal. El primero no sube y el último no baja. Con el modo SHOW salen atenuados. (Con un motor anterior a la beta.7, que no ordena canales,
  los dos botones salen atenuados y no envían nada.)
- **Quitar canal** o **Quitar bus**.

![La ficha de un canal, 1366 px](../versiones/img/0.10.0-beta.7/c-05-lista-y-ficha-normal-oscuro.png)

## Añadir y quitar

- **+ Canal** crea un canal con el nombre "Canal N" (el primer número libre) y lo deja elegido. Su entrada es la **siguiente
  entrada libre que tenga el dispositivo** (la de número más bajo que no usa ningún canal); si ya no queda ninguna, el canal nace
  sin entrada y se avisa: «Canal creado sin entrada: el dispositivo no tiene más». Su salida es la **principal que usan los
  demás canales** (en una sesión nueva, el par 1-2). **+ Bus** crea un bus estéreo.
- Si el patch de un canal apunta a una entrada o una salida que el dispositivo actual **no tiene** (una sesión hecha con otra
  interfaz, un ampliador o una tarjeta Dante desconectados), el canal se ve y se edita como cualquier otro, pero se rotula
  como no disponible (en la fila, «Ent 3 (no disponible)»; en el selector y en la cabecera de la tira, «Ent 3 · no disponible») y
  por ahí no pasa audio. Al volver un dispositivo con
  esos canales, suena sin tocar nada.
- No hay límite de canales ni de buses en ninguna edición.
- **Quitar** siempre pide confirmación y, si el canal o el bus lleva envíos, cables de sidechain o plugins, dice qué se va con
  él. Si es un **grupo** por el que salen otros canales, dice también «Salen por él: 2 Bombo, 3 Caja; pasarán a Sal 1-2»: al
  confirmar siguen por la salida donde salía el grupo. Mantener la cierra sin tocar nada. Cualquier canal o bus se puede quitar, también el primero y el último: una sesión sin
  canales se queda en el estado vacío y se puede volver a añadir uno con «+ Canal».

## La subpestaña Dispositivo

Es la antigua pantalla I/O dentro de Canales. Se abre con la subpestaña **Dispositivo**, tocando la sección de salida del Rack
o con "Canales › Dispositivo (I/O)" en la paleta. Tiene los mismos bloques de siempre (capítulo 2): **Dispositivo** (tipo,
entrada y salida, frecuencia de muestreo, buffer, presupuesto de latencia), **Patch** (la matriz de todos los canales y los
canales físicos, que es el mismo patch que la ficha pero visto en conjunto) y **Diagnóstico** (xruns, medida de latencia real
y el informe de diagnóstico). Entre el buffer y el presupuesto de latencia está **«Escucha (auriculares)»**: por qué salidas
suenan los solos, en PFL o AFL y a qué nivel (capítulo 21). En el patch, las salidas de la escucha llevan la marca «Escucha» y
ningún canal puede salir por ellas. No tiene el botón "◂ Rack": se sale cambiando de modo.

Para ver que un cambio de buffer ha tenido efecto, mire la **latencia** de la barra de la franja y el bloque Dispositivo: al
elegir un buffer mayor la latencia sube, y el estado del dispositivo pasa por "Abriendo…" y vuelve a "En marcha".

![Canales › Dispositivo](../versiones/img/0.10.0-beta.7/c-05-dispositivo-normal-oscuro.png)

## Con el modo SHOW

Con SHOW activo **todo se ve**: Canales y Dispositivo se abren como siempre, por la franja, por la tecla `4` o por la paleta. Lo
que cambia es lo que se puede tocar. La línea de motivo de la franja de modos lo dice (capítulo 16).

| Se puede con SHOW | No se puede con SHOW |
|---|---|
| Cambiar el **nombre** y el **color** | Cambiar el **patch** (entradas y salidas) |
| Mover el **fader** | Cambiar el **dispositivo**, la frecuencia de muestreo o el buffer |
| **Mute** y **Solo** | **Añadir**, **quitar** o **mover** canales y buses |
| Reiniciar el contador de xruns | La medida de latencia con loopback (emite señal) |

Los controles bloqueados se ven atenuados y, al tocarlos, el aviso dice "Bloqueado por el modo SHOW". El motor es quien lo
impide: aunque otra pantalla o un mando mande la orden, responde `show.locked`.

![Canales con SHOW](../versiones/img/0.10.0-beta.7/c-05-show-lista-normal-oscuro.png)

## En Táctil y en pantallas pequeñas

Todos los controles miden 56 px de alto en Táctil (44 en Normal). En 1024 × 640 la lista y la ficha caben una al lado de la
otra; si la ventana es más estrecha de 760 px, la lista pasa arriba. La ficha se desplaza con el dedo.

![Canales en Táctil](../versiones/img/0.10.0-beta.7/c-05-lista-y-ficha-tactil-oscuro.png)

## Teclas

| Tecla | Qué hace |
|---|---|
| `4` | Abre Canales (fuera de un campo de texto). |
| `1`, `2`, `3`, `5`, `6` | Cambian de modo desde Canales, como siempre. |
| `Esc` | Cierra el campo de nombre o de color si está abierto. |

Nada del modo depende de pasar el ratón por encima ni del clic derecho.

Versión del manual: 0.10.0-beta.26