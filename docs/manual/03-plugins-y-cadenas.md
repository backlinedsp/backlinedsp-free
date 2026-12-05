# 3. Plugins y cadenas

Cada canal es una columna del Rack. Cada plugin de un canal es una tarjeta. Las tarjetas van en orden de arriba abajo, y ese
orden es la cadena del canal.

![Rack en 1366 × 768, Normal, tema oscuro](../versiones/img/0.10.0-beta.8/01-rack-normal-oscuro-1366.png)

## Biblioteca de plugins

Pulse el "(+)" de un canal, "Plugin" en la Cadena o "Plugins" en la paleta de comandos. La biblioteca se abre como un cajón por la derecha, sobre el
Rack o sobre la Cadena: la vista de la que viene sigue a la vista detrás. Se cierra con "×" o con Esc. Con el modo SHOW activo no se abre.

![Cajón de biblioteca abierto sobre el Rack, Normal, tema oscuro](../versiones/img/0.10.0-beta.2/05-cajon-normal-oscuro-1366.png)

- **Tarjetas.** Cada plugin muestra una imagen de su ventana si BacklineDSP ya la vio antes, o sus iniciales si no. Cada tarjeta
  lleva además su fabricante, su familia y su latencia.
- **Búsqueda.** Busca por nombre o fabricante. No distingue mayúsculas ni tildes.
- **Filtros.** La fila lleva Formato, Latencia, Favoritos y Familia. "Filtros (n)" abre todos los filtros (también Recientes,
  Orden y Fabricante) y dice cuántos hay activos. "Quitar filtros" aparece mientras hay alguno.
- **Vista previa.** Al tocar una tarjeta se despliega su vista previa, con los parámetros clave, la latencia y los botones
  "Añadir a: 1 · Voz, 2 · …".
- **Añadir y seguir.** Cuando la biblioteca se abre para añadir un plugin a un hueco concreto (con "(+)" de un canal o con "+"
  del panel de edición), la vista previa lleva el botón **"Añadir y seguir"**. Añade el plugin y deja el cajón abierto, y el
  siguiente que elija va detrás. Para terminar, pulse "Elegir" con el último o cierre el cajón.
- **Fallaron.** Pestaña con los archivos que no se pudieron cargar. Pulse "Reintentar" para volver a probarlos. Si vuelven a
  fallar, quedan otra vez en la lista.

### Colecciones

Una colección es una carpeta suya de plugins: "Voz", "Guitarra", "Mis favoritos de directo". Sirve para llegar rápido a los
plugins que usa cada noche. Un plugin puede estar en varias colecciones. Las colecciones se guardan en su perfil y no forman
parte de la sesión.

1. En la biblioteca, toque un plugin para ver su vista previa y pulse **Colección…**.
2. Elija **Añadir a «Voz»**, o **Nueva colección…**, escriba el nombre y pulse **Crear**. El plugin entra en la colección nueva.
3. Para ver sólo una colección, pulse **Colección ▾** y elija su nombre. Para quitar el filtro, elija "Todos los plugins".
4. Para sacar un plugin de una colección, abra su vista previa, pulse **Colección (n)…** y elija **Quitar de «Voz»**.

![Chip «Colección ▾» con el menú de colecciones](../versiones/img/0.10.0-beta.3/05-coleccion-menu-normal-oscuro.png)

![Biblioteca filtrada por una colección](../versiones/img/0.10.0-beta.3/05-coleccion-filtrada-normal-oscuro.png)

Para crear, renombrar o quitar colecciones, y para quitar plugins de ellas, vaya a **Ajustes > Plugins** (capítulo 9).
Quitar una colección pide un segundo toque. Los plugins no se borran.

- Si un plugin de la colección ya no está instalado, sigue en ella. Aparece en gris al final, con "▲ No instalado" y un
  botón **Quitar**. Si vuelve a instalarlo, reaparece solo.
- Con el modo SHOW activo, Ajustes es de sólo lectura. Ordene sus colecciones antes del directo.

### Escaneo y carpetas

- BacklineDSP no escanea al arrancar. Para buscar plugins nuevos, use "Escanear" (sólo nuevos) o "Escanear todo" en el pie del cajón.
- El escaneo corre en segundo plano y muestra su progreso. El primer escaneo puede tardar varios minutos.
- Si sus plugins están en otro disco, en un NAS o en una carpeta propia, añada la carpeta desde la aplicación: pulse
  **Carpetas…** en el pie del cajón. Se abre Ajustes en la sección **Plugins**. Allí pulse **Añadir carpeta…** (o arrastre la
  carpeta desde el explorador) y después **Escanear ahora**.
- La fila de cada carpeta indica lo que encontró, por ejemplo "12 VST3 · 3 CLAP". **Quitar** la retira del escaneo. Para que
  desaparezcan de la lista los plugins ya encontrados en ella, use "Volver a escanear todo".
- Si un disco no está conectado, su carpeta sigue en la lista con un aviso en ámbar, y se omite del escaneo. Al volver a
  conectarlo se usa de nuevo sin hacer nada.
- Con el modo SHOW activo, la sección Plugins de Ajustes es de sólo lectura. Hágalo antes del directo.

*Pendiente en esta beta*: LV2.

## Añadir un plugin a un canal

No hay un máximo de plugins por edición: el límite real es la CPU y la latencia. Ver el capítulo 8.

Hay tres formas de añadir un plugin:

1. **Con el "(+)".** Toque el "(+)" del canal, al final de la columna, y elija el plugin en la biblioteca. Se añade en ese hueco.
2. **Con la vista previa.** Toque una tarjeta de la biblioteca y pulse un botón "Añadir a". Un toque en uno de ellos añade el
   plugin al final de la cadena de ese canal. Si el canal pasaría del presupuesto de latencia, el botón pide confirmar. Ver el
   capítulo 13.
3. **Arrastrando.** Mantenga pulsada una tarjeta (con el ratón basta moverla; con el dedo, mantenga 300 ms) y suéltela sobre una
   tira. Entre dos tarjetas aparece "Añadir aquí". Encima de una tarjeta aparece "Reemplazar", que pide confirmar: el estado
   del plugin sustituido se pierde. Debajo de la última tarjeta, al final de la cadena.

Si no se puede añadir, la tira dice el motivo: modo SHOW o canal con routing libre. Añadir o reemplazar
desde la biblioteca no se deshace con Ctrl+Z. Para quitar el plugin, use "Quitar" en su menú (pulsación larga sobre el módulo, o el "Más" de su mini-panel).

## Vista Rack

- Cada tira es un canal: cabecera con número, nombre y origen, tarjetas de plugin (un toque despliega el mini-panel de
  parámetros clave), medidores de entrada y salida, fader grande y botones "M" (mute), "S" (solo) y "B" (bypass de la cadena
  del canal). El fader va de −60 a +6 dB; abajo del todo marca «−∞» y el canal queda en silencio. **Los números de la escala** (+6, **0**, −6, −12, −24, −48, −∞) van siempre junto al carril, también en las tiras estrechas y en los bancos; el mando pasa por encima y tapa el número sobre el que está (ese valor ya se lee en la cifra de arriba). A la derecha, la sección de salida con un medidor por salida física en uso.
- Al pie de cada tira, justo encima de los medidores, está **por dónde sale el canal**: «→ Sal 1-2», «→ Sal 1, 3» o «Sin salida». Si el canal sale por una salida que el dispositivo de audio no tiene, dice «→ Sal 3 · no disponible» (en rojo). **Tóquelo** y se abre «Va a», con las salidas del dispositivo (sin salida, una sola o un par estéreo, y quién más las usa): elija una y el canal cambia de salida, sin más avisos porque la tira ya lo dice. Con el modo SHOW la lista sale atenuada y explica que el routing no cambia durante el show.
- **«Va a» también ofrece grupos.** Debajo de las salidas del dispositivo, y tras una línea, la lista trae los **grupos** de la sesión («→ 5 Batería») y **«+ Nuevo grupo…»**. Un **grupo** es un bus que junta canales, como un subgrupo de una mesa: Bombo y Caja salen por «Batería» y usted les pone plugins y fader a los dos a la vez. Elegir un grupo hace que el canal salga **sólo por él** (el grupo sale por la salida que usted le dé) y el pie de la tira dice «→ 5 Batería». Para volver, elija una salida del dispositivo en la misma lista. La opción vigente lleva «· actual», también en la Cadena. La cabecera de la tira de un grupo dice «GRUPO · 2 canales». Los grupos que cerrarían un bucle (el grupo ya llega a este canal) salen atenuados y, al tocarlos, dicen por qué. Un bus de efecto, como la reverb, **no** sale aquí: se le manda con un envío.
- **«+ Nuevo grupo…»** pide el nombre (propone «Grupo 3») y, con un solo paso, crea el grupo con la misma salida que tenía el canal y deja al canal saliendo por él. Para pasar Bombo y Caja a «Batería» desde el Rack son **seis toques**: «Va a» de Bombo, «+ Nuevo grupo…», el nombre, «Crear», «Va a» de Caja y «→ Batería». Con el modo SHOW «Va a» y «+ Nuevo grupo…» salen atenuados y dicen que el routing no cambia durante el show.
- **Aviso de latencia.** El PDC alinea las salidas que comparten canal físico: si cambiar «Va a» hace que una salida tarde más o menos (por ejemplo, la Voz pasa detrás de «Batería» y la salida 1-2 sube de 2,7 a 4,0 ms), antes de aplicarlo sale un aviso «¿Cambiar la salida de «Voz»?» que dice «La salida 1-2 pasará de 2,7 a 4,0 ms» y que los demás canales que salen por ahí se retrasan o adelantan para seguir alineados. **No cambiar** y **Cancelar** dejan la salida como estaba; **Cambiar** manda la orden. Sale igual en el Rack, en la Cadena y en Canales, y sólo cuando la latencia de un grupo de salidas cambia de verdad y hay otros canales en él.

![Aviso previo de latencia al cambiar «Va a»](../versiones/img/0.10.0-beta.17/31-aviso-de-latencia-de-va-a-normal.png)
- Si el canal manda a algún bus, **a la derecha de la ruta**, en la misma fila, están los envíos y su nivel: «↗ Reverb −12 · Delay −∞». Si no caben se resumen: «↗ Reverb −12 +1» y, en último caso, sólo «↗ 2». Con una salida que no existe y envíos a la vez, la ruta puede quedar «→ Sal 3 · n/d» (sigue en rojo). Tocar los envíos abre la vista Cadena de ese canal, donde se editan.
- **Bancos de seis canales.** Si todos los canales caben en una fila, el Rack se ve como siempre. Si no, aparece una
  **barra de bancos a la izquierda** y el Rack enseña **seis tiras por banco**, del mismo ancho, con el fader de alto
  completo y la sección de salida fija a la derecha. Arriba de la barra están los bancos numerados («1–6», «7–12»…, los
  canales de entrada por orden); debajo, **un banco por cada grupo** (sus canales y, al final, la tira del grupo; si un
  grupo tiene más de cinco canales se parte en «Batería 1», «Batería 2»…) y **«Buses»** (los buses de efecto y los grupos
  sin canales). Un toque en un botón cambia de banco. Cada botón lleva un **punto**: verde si algún canal del banco tiene
  señal, rojo si alguno satura (se mantiene dos segundos) y hueco si no suena nada. Una **«S» o una «M»** a su lado avisa de
  que hay un solo o un mute en un banco que no está a la vista. El banco elegido se recuerda al volver a abrir la aplicación,
  y cambiar de banco vale con el modo SHOW (no toca el audio ni el routing). Abrir la Cadena o la pantalla de plugin no
  cambia de banco.
- **«Todos»**, al pie de la barra, abre la **vista general de medidores**: una ficha pequeña por canal (arriba las entradas
  por orden; debajo, buses y grupos) con una **luz de pico**, el medidor de entrada y el de salida, el número, el nombre y
  una «M» o una «S» si el canal está en mute o en solo. Arriba dice «22 canales · 2 saturaron» y tiene el botón
  **«Borrar picos»**. La luz de un canal se queda **encendida aunque el pico ya haya pasado**, hasta que toque «Borrar
  picos»: así se ve qué canal saturó aunque no estuviera mirando (se vigila también con la vista cerrada, y el botón «Todos»
  lleva un punto rojo mientras haya alguno). Tocar una ficha lleva al banco de ese canal, con su tira resaltada un momento.
  No hay faders ni botones: es para mirar y saltar. Funciona con el modo SHOW. **Las fichas se adaptan al espacio**: con
  pocos canales son grandes (con texto más legible) y con muchos se hacen más pequeñas, hasta un mínimo; si ni así caben, la
  vista se desplaza en vertical. En ventanas estrechas o con 4 canales o menos no hay barra y el Rack sigue en varias filas.
- **Seis por banco en Normal; en Táctil, cinco si seis no dejan sitio al nombre.** En una pantalla de 1366 px de ancho la tira
  de un banco mide 175 px en Normal (seis por banco) y 195 px en Táctil (cinco por banco: «1–5», «6–10»…, y el banco de un grupo
  lleva hasta cuatro canales más su tira); a 1920 px, 267 y 253 px con seis. El banco baja a cinco cuando, con seis, el nombre
  del canal mediría menos de 80 px (Táctil con una ventana de menos de 1552 px). En 1366 px el nombre mide 69 px en Normal y
  83 px en Táctil. El banco que eligió se conserva al cambiar de tamaño; si ya no existe (por ejemplo «16»), vuelve al primero.
  Si dos grupos se llaman igual, el botón de su banco lleva el número del grupo («Batería 14», «Batería 21»).
- En la franja de modos, el contador "N canales · M plugins" muestra cuántos canales y plugins hay en la sesión (Free).
- Un canal con ramas en paralelo, envíos o una key se muestra resumido, con un icono de ramas y la palabra «Cadena» junto a su motivo. Al tocarlo se abre la vista Cadena, donde se edita.
- Cada cabecera de canal tiene un botón "⋯" con las acciones del canal: copiar la cadena, guardar o aplicar una plantilla
  (capítulo 12) y quitar el bus o el canal.
- **El nombre del canal es el botón de edición.** En la cabecera de cada canal activo, el **nombre** (con una flecha «›» en
  color de acento) es un botón: tocar cualquier punto del título (la línea del nombre o la de debajo, con «Ent 1 · mono»)
  abre la **pantalla de plugin** del canal en el **último plugin que tocó** (en la pantalla, en el mini-panel, con el ojo o
  seleccionándolo en la Cadena) o, si no ha tocado ninguno, en el primero. «Atrás» vuelve al Rack. En un canal **sin
  plugins** abre la biblioteca para añadir uno: al pulsar «Elegir» entra en la pantalla del plugin añadido (dos toques en
  total). Con el modo SHOW abre la pantalla igual; en un canal vacío sólo explica que añadir plugins está bloqueado. Ya no hay
  un botón aparte con el icono del editor: el nombre recupera ese ancho (48 px en Normal, 60 en Táctil) y se lee mejor; si
  un nombre no cabe, la letra se **reduce** poco a poco hasta un mínimo de 13 px antes de cortarlo con «…» (se lee entero en la
  pantalla del plugin y en el nombre accesible, «Abrir <nombre>»); la línea de debajo no cambia de tamaño.
  Junto al nombre queda «⋯». Un toque en el plugin sigue abriendo el mini-panel, como siempre.

## Vista Cadena

La vista Cadena muestra el camino de la señal **dentro de un canal**, como una tira de mesa puesta de lado: la **Entrada**
(«Ent 2 ▾»), los plugins y sus ramas, y el nodo **Salida** («Fader ▸»). Un canal lineal se ve como una sola fila. A la
derecha, fija, está la columna **«Salida y envíos»**: por dónde sale el canal, su fader y un envío a cada bus. Sirve para el
routing libre: ramas en paralelo, envíos y key (sidechain).
Se abre al tocar un canal con ramas, o con el modo "Cadena" de la franja de modos (tecla `2`).

![Cadena de un canal con dos plugins: Entrada con su selector «Ent 1», dos plugins y el fin de canal «Fader ▸» con su puerto de salida, Normal, tema oscuro](../versiones/img/0.10.0-beta.15/01-cadena-lineal-normal-oscuro.png)

- **Entrada editable**: el selector de la Entrada («Ent 2 ▾») dice de qué entrada de la interfaz toma el sonido el canal.
  Tóquelo y elija otra entrada, un par estéreo («Ent 1-2») o «Sin entrada»; son las mismas opciones que en Canales y el cambio
  es una sola orden. Si el cambio pasa de mono a estéreo (o al revés), BacklineDSP avisa **antes** de qué plugins se reiniciarán
  («Los 2 plugins de Voz se reiniciarán») y le pide confirmar; al cancelar no cambia nada. Con el modo SHOW la lista se ve
  atenuada y, al tocarla, dice que el routing no cambia durante el show. Un bus no tiene entrada física: no lleva selector. El selector de «Entrada» y el de «Salida» quedan **dentro** de su nodo, con el mismo margen por arriba y por abajo; con «Miniaturas» encendido, el módulo de plugin reparte su alto entre «ON/BYP» (columna completa) y «⋯» y el ojo (mitad y mitad).
- **El ⊕**: cuando a una entrada llegan dos o más cables, ahí se suman y se dibuja un **⊕**. La unión que crea el motor al poner
  un plugin en paralelo es un punto ⊕ con «2 ramas» encima; si dos ramas llegan al fin de canal, el ⊕ va sobre su puerto. Si el
  PDC retrasa una rama para alinearla, el rótulo del cable añade «+1,4 ms». El recuento de ramas y el PDC se ven en el panel lateral
  al seleccionar el nodo; la cabecera del fin de canal sólo enseña la latencia del canal.
- **Salida («Fader ▸»; antes «Fin de canal»)**: aquí acaba lo de dentro del canal. Dice por qué puerto sale el canal («Sal 1-2»). En su cabecera, a la derecha del rótulo, enseña la **latencia del canal** («2,7 ms», la misma cifra que el rótulo «Latencia del canal» de la esquina; «0,0 ms» si no hay ninguna; vacía si el motor no da el dato). El fader,
  la salida y los envíos **no son bloques del lienzo**: viven en la columna «Salida y envíos», a su derecha.
- **Ganancia de entrada**: se cambia en la columna «Salida y envíos» (fila **«Ganancia de entrada»**, encima del fader del
  canal), de −24 a +12 dB, y actúa **antes del primer plugin**. Si no es 0 dB, la Entrada del lienzo la enseña como una línea
  de sólo lectura («+6,0 dB») y un toque en ella lleva el foco a esa fila. Es la **misma** ganancia que el fader vertical
  «ENTRADA» de la pantalla de plugin. Sigue viva con el modo SHOW (es mezcla, como el fader) y no cambia con el cue. **No hay
  ganancia de salida**: para eso está el fader del canal. Más detalle en el capítulo «Pantalla del plugin».
- **Nodo «SALIDA» (el fin de canal, antes «FIN»)**: es sólo un **selector** de por dónde sale el canal («Sal 1-2 ▾»):
  tóquelo y se abre la misma lista que la celda «Va a» de la columna de la derecha; con el modo SHOW se ve atenuada y dice por
  qué no se puede cambiar.

![Cadena con el nodo «SALIDA» como selector de salida y la fila «Ganancia de entrada» en la columna, Normal, 1366 px](../versiones/img/0.10.0-beta.18/42-cadena-fin-selector-normal-1366.png)
- **Columna «Salida y envíos»**: está siempre a la derecha del lienzo (300 px en Normal, 360 en Táctil) y no se mueve cuando
  desplaza el lienzo. De arriba abajo:
  - **«Va a: Sal 1-2 ▾»**: por qué salida de la interfaz sale el canal. Tóquelo y elija otra salida, un par estéreo, «Sin
    salida» o un **grupo** («Va a: 5 Batería») (son las mismas opciones que en el Rack y en Canales, con «+ Nuevo grupo…» al
    final; «no disponible» = esa salida no existe en el dispositivo).
    Debajo, **«Hasta la PA 2,7 ms»**: la latencia del canal hasta la salida. Si el canal sale por un grupo, **suma** la del
    grupo («Hasta la PA 4,0 ms») y una segunda línea lo desglosa: «Voz 1,3 ms + Batería 2,7 ms = 4,0 ms».
  - **Fader**: el fader del canal, **el mismo** que el del Rack y el de Canales. Se coge **por el mando** y se arrastra (un clic o toque en el carril no lo mueve);
    la rueda del ratón lo sube o baja 1 dB (0,1 dB con Mayús); toque el valor
    («−3,0 dB») para escribirlo («−12», «0», «−∞») y acepte.
  - **Envíos**: una fila por cada bus de efecto, con su nombre como en el Rack («5 Reverb»). Los **grupos no tienen fila**
    (se eligen en «Va a»), salvo que el canal ya les mande un envío: un envío que suena nunca se esconde. Cada fila tiene **Post/Pre** (de dónde toma
    la señal: después o antes del fader del canal), el **fader** del envío con su valor tecleable, **M** (silencia el envío sin
    quitarlo), **→** (abre la Cadena de ese bus) y **⋯** (la **toma** del envío, más abajo) y **×** (quita el envío). Una fila a «−∞» **todavía no tiene envío**: se crea **arrastrando el mando** del fader desde «−∞» y **soltándolo**, con el nivel en el que lo suelta (no pasa por 0 dB ni por «cerrado»; un toque en el carril o sobre el mando no crea nada, y la rueda del ratón sólo mueve envíos que ya existen). Si el canal ya
    es un envío a ese bus, el fader cambia su nivel. Una fila cuyo bus ya llega a este canal (cerraría un bucle) sale
    atenuada y, al tocarla, dice por qué. Con muchos buses la lista **se desplaza**; «Va a» y el fader quedan fijos.
  - **Toma del envío**: bajo el nombre de cada envío que existe, la fila dice **de dónde sale**: «Toma: Final del canal» (la de siempre), «Toma: Después de «EQ voz»», «Toma: Después de ⊕ 2 ramas» o «Toma: Entrada (seca)». Toque **⋯** en la fila para cambiarla: el menú «Toma» ofrece «Final del canal», cada unión y cada plugin de la cadena (de la salida hacia la entrada) y «Entrada (seca)»; la vigente lleva «· actual» y elegir otra manda **una sola orden** (el nivel y el mute del envío no cambian). El lienzo dibuja el cable del envío saliendo de ese punto. Abrir el menú no selecciona nada ni abre otro panel debajo. Con la toma clásica (el final del canal), **Post/Pre** sigue diciendo si sale antes o después del fader («Final del canal, antes del fader»); con una toma elegida, Post sigue el fader, el mute y el solo del canal y Pre lo deja independiente. Un plugin que no está en este equipo sale atenuado en el menú. Con SHOW la toma es routing: el menú se ve atenuado con el motivo y no cambia (el nivel y M siguen vivos). El panel «Recibe de» de un bus trae la misma fila, con el mismo «⋯». Bajo el nodo del que sale un envío con toma elegida, el lienzo pone una marca («→ Reverb»).

![Menú «Toma» abierto desde el «⋯» de la fila de envío](../versiones/img/0.10.0-beta.17/32-menu-toma-del-envio-normal.png)

![La fila dice «Toma: Después de «EQ voz»» y el lienzo marca el plugin del que sale](../versiones/img/0.10.0-beta.17/33-fila-de-envio-con-su-toma-normal.png)
  - **«+ Bus de efecto»**: al final de las filas de envío. Toque ahí y elija un plugin en la biblioteca (una reverb, por
    ejemplo): con **un solo toque** sobre su tarjeta BacklineDSP crea el bus y le pone el plugin, todo de una vez. El bus se llama
    como la familia del plugin («Reverb»; si ya hay uno, «Reverb 2»), es estéreo y sale por la misma salida que este canal. **No
    crea ningún envío**: el bus tiene su fila en la columna, como todos, **a «−∞»**, y la lista se desplaza hasta ella; el envío
    nace cuando usted **suelta** el fader de esa fila, con el nivel en el que lo suelta. El nombre se cambia luego en Canales. Con SHOW no se puede crear un bus: el botón sale atenuado y dice por qué.
  - **Keys que manda**: «KEY → Comp bajo · 2 Bajo DI» con su botón «Quitar». La key se elige en el plugin que la recibe
    (celda «KEY»); aquí sólo se ve y se quita.
  - **Con el modo SHOW**: el fader del canal, y el fader y M de los envíos que ya existen, siguen vivos (es mezcla, no
    routing). «Va a», Post/Pre, quitar y las filas sin envío salen atenuados y, al tocarlos, dicen que el routing no cambia
    durante el show («Este envío aún no existe: créalo fuera del SHOW»).
  - **Panel de selección**: al seleccionar un nodo se abre su panel a la izquierda de la columna. Si con el panel abierto el
    lienzo se quedaría con menos de dos columnas de nodo (por ejemplo en Táctil a 1366 px), el panel **tapa la columna**
    mientras está abierto: toque un hueco vacío del lienzo y la columna vuelve.

![Cadena con la columna «Salida y envíos»: «Va a», fader y una fila por bus, Normal, tema oscuro](../versiones/img/0.10.0-beta.15/03-cadena-columna-normal-oscuro.png)

![La misma columna en densidad Táctil](../versiones/img/0.10.0-beta.15/04-cadena-columna-tactil-oscuro.png)

![Con el modo SHOW: fader y M vivos, lo demás atenuado](../versiones/img/0.10.0-beta.15/05-cadena-columna-show-normal-oscuro.png)

### Una reverb compartida, paso a paso

Una reverb común para varios canales se monta en cuatro toques:

1. **CADENA** (la pestaña de la franja de modos), en el canal del que parte, por ejemplo «Voz».
2. **«+ Bus de efecto»**, al final de las filas de la columna.
3. La **tarjeta de la reverb** en la biblioteca. Se crea el bus «Reverb» con su plugin (sin ningún envío todavía); su fila
   aparece en la columna a «−∞».
4. La **fila «Reverb»** del canal: toque su fader en «−12». Al soltarlo se crea el envío de «Voz» con ese nivel.

Para cada canal más son **dos toques**: **›** (el siguiente canal) y su fila «Reverb», que se crea al soltar el fader en el nivel
que quiera. Con el bus montado, el envío de cada canal se mueve, se silencia (M) o cambia de toma (Post/Pre) desde su propia
columna.

![Después de «+ Bus de efecto»: la fila «5 Reverb» nace a «−∞» al final de las filas, con «+ Bus de efecto» debajo, Normal, tema oscuro](../versiones/img/0.10.0-beta.16/01-cadena-bus-de-efecto-normal-oscuro.png)

### «Recibe de»: quién le manda a un bus

En la Cadena de un **bus** la Entrada ya no es un bloque por cada canal que le envía: es un solo bloque, **«RECIBE DE · 3
canales»**, con el resumen debajo («1 Voz −12 · 2 Bajo −15 · +1»). Los envíos que llegan **ya no son cables del lienzo**:
se ven y se manejan en una lista.

- **Toque ese bloque** y se abre el panel **«Recibe de»**: una fila por cada canal que puede mandarle al bus. Son **las mismas
  filas que las de la columna** de cada canal: nombre del canal que manda, Post/Pre, fader con valor tecleable, M, **→** (abre
  la Cadena de ese canal) y **×** (quita el envío).
- Una fila a «−∞» **todavía no tiene envío**: se crea cuando arrastra su mando desde «−∞» y lo suelta, con el nivel en el que lo suelta (un toque no crea nada). Una fila que
  cerraría un bucle sale atenuada y dice por qué.
- Con SHOW siguen vivos el fader y M de los envíos que existen; crear, quitar o cambiar la toma, no (dice el motivo).
- Se cierra con **Cerrar**, tocando fuera de la caja o con Esc. Si la lista es larga se desplaza.
- La columna de un bus es la del propio bus: su «Va a», su fader y sus envíos a otros buses.

![Cadena de un bus: la Entrada dice «RECIBE DE · 3 canales» con su resumen y no hay un bloque por envío, Normal, tema oscuro](../versiones/img/0.10.0-beta.16/02-cadena-del-bus-recibe-de-normal-oscuro.png)

![El panel «Recibe de»: una fila por canal, con las mismas filas que la columna, Normal, tema oscuro](../versiones/img/0.10.0-beta.16/03-panel-recibe-de-normal-oscuro.png)

![El mismo panel en densidad Táctil (1920 × 1080)](../versiones/img/0.10.0-beta.16/04-panel-recibe-de-tactil-oscuro.png)

- **Conectar con dos toques**: toque el punto de salida de un nodo. Queda resaltado y la barra dice que toque una entrada.
  Después toque la entrada de otro nodo y se crea el cable. No hace falta arrastrar. Para cancelar, vuelva a tocar la misma
  salida, toque un hueco vacío o pulse Esc. Si BacklineDSP no admite el cable (por ejemplo, porque cerraría un bucle), no lo crea
  y dice por qué.


- **Qué ve en cada nodo**: un plugin es un módulo igual que el del Rack: a la izquierda el LED con "ON" o "BYP" (un toque
  lo pasa a bypass o lo quita; en bypass el nombre sale tachado y el módulo, rayado en ámbar), el nombre con su formato y su
  latencia, un dibujo pequeño del tipo de plugin (o sus iniciales; los plugins con la franja «KEY» no lo llevan, no cabe, salvo con el botón «Miniaturas» encendido) y, a la derecha, "⋯" con el ojo debajo. Una palabra de
  el estado, si no es normal, en la línea de debajo del nombre («Cargando… (en seco)», «Falta el plugin», «No se pudo cargar», «Límite de Free»; el bypass se ve en el "BYP" del LED, el nombre tachado y el rayado ámbar). Si se sabe que el plugin tiene entrada de sidechain, la franja «KEY» de abajo dice de qué canal viene la key: "KEY" sin ella y "KEY ← 3 Bombo" con ella; tóquela para elegirla. La Entrada y el fin de canal llevan una banda con su
  símbolo y su tipo. La **Entrada** enseña su puerto en un selector («Ent 2 ▾») y el **fin de canal** el puerto de salida en lectura («Sal 1-2»); si el dispositivo de audio no tiene ese puerto dicen "no disponible". Los canales se nombran como en el Rack, con su posición y su nombre ("3 Bombo"). Los cables en bypass van en ámbar y a trazos cortos; el cable seleccionado se ve más grueso.
- **Miniaturas**: el botón «Miniaturas», a la izquierda del zoom, hace que cada plugin sea más alto y enseñe, debajo de su nombre, una **captura de su editor**. Empieza apagado; pulse una vez para encenderlo y otra para apagarlo (la app lo recuerda y también vale durante el show). La miniatura no es una imagen en vivo: es la captura que hizo el motor la **última vez que el editor estuvo abierto** (el motor la hace a los 0,8 s y a los 3 s de abrir el editor, luego cada 15 s mientras sigue a la vista y una última vez justo antes de cerrarlo u ocultarlo; no captura mientras usted mueve un mando, y la guarda para la próxima vez, aunque reinicie la app). Un plugin cuyo editor nunca se ha abierto en este equipo enseña, en su lugar, el dibujo de su familia con sus iniciales; abra su editor una vez y vuelva a la Cadena para que salga su captura (si el plugin pinta con la tarjeta gráfica y la captura sale en negro, el motor la descarta y conserva la anterior). Los plugins con la franja «KEY» también la enseñan. Un plugin en bypass o que no está cargado se ve atenuado. En la vista general (cuando la cadena no cabe y se encoge por debajo del 100 %) no se ven miniaturas. Con las miniaturas encendidas el lienzo es más alto: si la cadena tiene varias ramas en paralelo se desplaza hacia abajo, o use «Ajustar a pantalla». Para quitarlas del todo (también de la biblioteca y de la pantalla de plugin), ponga «Miniaturas de los plugins» en «No» en Ajustes.

  ![Cadena con las miniaturas encendidas: «Comp bajo» con su franja «KEY ← 3 Bombo» y su captura, «EQ bajo» con su captura, Normal, tema oscuro](../versiones/img/0.10.0-beta.16/05-miniaturas-encendidas-normal-oscuro.png)

- **Zoom**: los botones − y +, con el porcentaje entre ellos, y el pellizco con dos dedos cambian el tamaño. El botón de las cuatro flechas encaja la cadena en la ventana. Si la cadena no cabe en el espacio que deja la columna, se abre al 100 % con la Entrada a la vista y se desplaza (arrastre el lienzo o use las barras), o pulse «Ajustar a pantalla». Si la cadena es larga,
  arrastre el lienzo con el dedo o use las barras de desplazamiento.
- **Menú "⋯"**: acciones del nodo o del cable.
- **Botones de la banda de herramientas**: "Plugin" abre la biblioteca y añade el plugin al canal. Ya no hay botón «Envío»:
  los envíos se crean en la columna «Salida y envíos». "Volver a cadena" aparece sólo
  cuando el canal tiene routing libre pero sus ramas ya forman una línea; devuelve el canal a una cadena lineal y quita sus cables.
- **Quitar canal o bus**: el icono de papelera, al final de la banda, sólo tiene icono. Si no se puede quitar (modo SHOW),
  se ve atenuado y, al pulsarlo, dice el motivo. Al seleccionar la Entrada o el fin de canal el panel de detalle no ofrece «Quitar canal»: sólo se quita desde la papelera.
- **Abrir**: abre la pantalla del plugin seleccionado (capítulo 11).

## Tipos de nodo

Cada nodo de la Cadena se explica en la propia app, sin salir de la vista:

- **Mantener pulsado** un nodo (medio segundo, sin mover el dedo ni el ratón) abre un globo con lo que es y para qué sirve.
  Funciona igual con el dedo, con el ratón y en SHOW. Soltar no selecciona el nodo. El globo se cierra solo a los 5 s, con un
  toque, con Esc o al cambiar de canal. También se explica así un cable que entra por el puerto key (sidechain).
- **Seleccionar** un nodo escribe su explicación corta en el panel de detalle, bajo el nombre y el tipo.
- El botón **ⓘ** de la barra, a la derecha del zoom, abre la hoja «Tipos de nodo de la cadena», con todos los tipos, su
  explicación y un mini-diagrama de cada uno. Se cierra con «Cerrar», tocando fuera o con Esc.
- Un canal **sin plugins** dice en el propio lienzo qué se puede hacer: «+ Plugin»; con un plugin puesto, «⋯ → + Rama en
  paralelo» crea ramas, y la columna de la derecha manda a un bus (arrastre el mando del fader de su fila y suéltelo).

| Nodo | Qué es |
|---|---|
| **Entrada** | Por aquí entra la señal del canal; «Ent 2 ▾» elige qué entrada de la interfaz. De aquí salen los cables. |
| **Plugin** | Un plugin de la cadena: la señal entra por un lado y sale procesada por el otro. |
| **Unión ⊕** | Junta varias ramas en una sola señal; es un punto ⊕ con «N ramas». Se crea sola al poner una rama en paralelo y se deshace sola cuando queda con una sola rama. «Quitar unión» sólo se ofrece con menos de dos entradas y la sustituye por un cable: la señal sigue por donde iba. Con dos o más ramas no se puede quitar: quita antes las ramas. |
| **Envío** (en la columna) | Manda una copia de la señal a un bus compartido, por ejemplo una reverb; el original sigue su camino. No es un nodo del lienzo: cada bus tiene una fila en la columna «Salida y envíos» con su fader, M y Post/Pre; el envío se crea arrastrando el mando de su fila desde −∞ y soltándolo (un toque no crea nada). |
| **Sidechain** | Lleva una señal a la entrada de detección (key) de un plugin, por ejemplo de un compresor, para que reaccione a otro canal. |
| **Salida** (nodo final) | Aquí acaba lo de dentro del canal: junta las ramas (con ⊕ si llegan dos o más), dice por dónde sale el canal (es un selector) y sigue al fader. Los envíos pre-fader toman la señal aquí. |
| **Fader** (en la columna) | El fader del canal, el mismo del Rack y de Canales; de él toman los envíos post-fader. No es un nodo del lienzo: está en la columna «Salida y envíos». |
| **Salida** (en la columna) | Por dónde sale el canal se elige en «Va a», arriba de la columna; «Hasta la PA» da la latencia hasta ahí. No es un nodo del lienzo. |
| **Bus** | Canal de mezcla al que envían otros canales; su entrada es la suma de esos envíos y dice «RECIBE DE · N canales»: tóquelo para ver y subir cada envío. |
| **Otro canal** | Marca de dónde viene una señal que entra desde otro canal (la fuente de una key). |

## Routing libre

- **Paralelos**: toque «⋯» en un plugin y elija «+ Rama en paralelo»; después elija el plugin nuevo en la biblioteca. Los dos plugins reciben la misma señal. Las ramas se juntan solas en un punto «⊕ 2 ramas». Si quita una rama, la unión desaparece cuando queda una.
- **Plugin detrás**: «⋯ → + Plugin detrás» pone el plugin nuevo justo después de ese, en serie. Un plugin nuevo nunca queda suelto.
- **Envíos**: un canal envía parte de su señal a un bus compartido, por ejemplo una reverb común. Cada envío tiene nivel,
  mute y modo Pre o Post, y se maneja en la **columna «Salida y envíos»** de la Cadena: cada bus tiene una fila. **Una fila sin envío está a «−∞» y el envío todavía no existe**: se crea cuando usted **suelta** su fader, con el nivel en el que lo suelta (no se crean envíos cerrados por adelantado, y montar una reverb o un grupo no duplica la señal en la sala hasta que usted sube la fila). Para cambiar de dónde toma la señal, toque Post/Pre en la fila; M silencia el envío sin quitarlo; × lo quita y la fila vuelve a «−∞». Un bus nuevo vacío sale por la salida principal, pero sin envíos no le llega nada. El bus se crea con **+ Bus** en Canales, o desde la Cadena con **«+ Bus de efecto»** (el bus y su plugin en un solo paso, sin envío hasta que usted sube su fila; ver «Una reverb compartida, paso a paso»); el panel «Recibe de» de un bus enseña quién le manda. Con el nivel al mínimo («−∞», −60 dB) un envío que existe no manda nada al bus. Los envíos de sesiones guardadas conservan su nivel. Con SHOW siguen vivos el fader y M de los envíos que existen; crear, quitar o cambiar la toma no se puede durante el show.
- **Sidechain (key)**: un canal sirve de señal de control para un plugin de otro canal, por ejemplo el bombo para un compresor
  del bajo. Se elige **en el propio plugin que la recibe**, no en el canal de origen: en la Cadena, toque la celda «KEY» del
  módulo (la franja de abajo del plugin) y elija de la lista
  «Key desde: —, 1 Voz, 3 Bombo, 4 Caja…». Tocar el puerto key (el círculo morado de la izquierda) sin una conexión a medias abre
  la misma lista. En el Rack, el menú del plugin tiene «Key desde…». «—» quita la key. La celda dice de dónde viene: sin key,
  «KEY»; con ella, «KEY ← 3 Bombo» (si el nombre del canal no cabe se acorta con «…», nunca el número). Por debajo es un envío del
  canal elegido a la key del plugin, **antes del fader y a 0 dB**: la key nace abierta porque el compresor tiene que oírla (los
  envíos a un bus, en cambio, nacen al nivel en que se suelta el fader de su fila). Elegir otro origen sustituye al anterior; hay un solo origen. Los canales que
  cerrarían un bucle salen atenuados y, al tocarlos, dicen por qué. Con el modo SHOW la lista se ve atenuada: la key es routing y no
  cambia durante el show. **La celda y «Key desde…» sólo salen cuando BacklineDSP sabe que el plugin tiene entrada de sidechain**
  (lo sabe tras cargarlo una vez): un plugin que aún no se ha cargado, que falló al cargar o que falta sin que se supiera no
  lleva celda, se ve como antes (con su miniatura) y su puerto key funciona como siempre (conexión de dos toques). Si la key llega por un cable dibujado en la Cadena, la lista dice «Por un cable de la Cadena» y no se
  cambia desde ahí: se quita el cable en la Cadena.
- **Unión**: el punto «⊕» donde se juntan las ramas. No se añade a mano: la crea el motor.
- **Buses**: canales de destino de envíos, de uno o dos canales de ancho.

![Cadena de un bus de efecto, que recibe envíos](../versiones/img/0.10.0-beta.15/02-cadena-bus-normal-oscuro.png)

## Quitar un bus o un canal

Un bus que ya no hace falta se quita desde dos sitios.

- **Rack**: pulse el botón "⋯" de la cabecera del canal y elija "Quitar bus" (o "Quitar canal").
- **Cadena**: pulse el icono de papelera, al final de la banda de herramientas (sólo icono).

![Menú de un bus en el Rack con «Quitar bus»](../versiones/img/0.10.0-beta.8/26-rack-menu-quitar-bus-normal.png)

Si el bus recibe envíos, tiene cables key o lleva plugins, BacklineDSP pide confirmación y dice qué se quita, por ejemplo
"3 envíos de Voz, Voz y Bajo se quitarán". Elija "Quitar bus" para confirmar, o "Mantener" para dejarlo como está. Los envíos

**Quitar un grupo.** Si otros canales salen por el bus (un grupo como «Batería»), la confirmación lo dice: «Salen por él: 2 Bombo, 3 Caja; pasarán a Sal 1-2». Al confirmar, esos canales **siguen por donde salía el grupo** (su salida física y, si el grupo salía por otro grupo, ese grupo): ningún canal se queda sin salida ni apuntando a un bus que ya no existe, y siguen sonando.

![Aviso al quitar el grupo «Batería»: quién sale por él y a dónde pasará](../versiones/img/0.10.0-beta.17/30-aviso-al-quitar-un-grupo-normal.png)
que apuntaban al bus se quitan con él, y el audio de los demás canales no se interrumpe. Si estaba en la vista Cadena,
BacklineDSP pasa al canal anterior.

![Confirmación para quitar un bus desde la Cadena](../versiones/img/0.10.0-beta.8/27-cadena-confirmar-quitar-bus-normal.png)

- Con el modo SHOW activo no se puede quitar nada. El icono se ve atenuado y, al pulsarlo, dice el motivo del bloqueo.
- Cualquier canal o bus se puede quitar, también el primero y el último. Si lleva plugins, envíos o cables de sidechain, se pide confirmación y se dice qué se va con él.

## Operaciones sobre plugins

| Operación | Cómo | Estado |
|---|---|---|
| Abrir | Tocar la columna de la derecha del nombre (el dibujo o las iniciales del plugin; también con doble toque en cualquier parte del módulo). Se abre el panel de edición del plugin (capítulo 11) | Hecho |
| Cambiar de plugin | En el panel, tocar otra pestaña de la cadena o otro canal del selector | Hecho |
| Ventana propia | "Flotante" en el panel: el editor pasa a una ventana que sigue abierta al volver al Rack (hasta 8) | Hecho |
| Bypass | Tocar la celda de la izquierda del módulo ("ON" / "BYP"), o "Bypass" en el panel del plugin | Hecho |
| Mover | Arrastrar la tarjeta a otro hueco o a otra tira. Con el teclado, las flechas arriba y abajo recorren las tarjetas de una tira. Ctrl+flecha arriba o abajo mueve la tarjeta dentro de su tira, y Ctrl+flecha izquierda o derecha la pasa a la tira vecina. Menú del módulo (pulsación larga, clic derecho, Mayús+F10 o "Más" del mini-panel) > "Mover arriba", "Mover abajo" o "Mover al canal" | Hecho |
| Copiar a otro canal | Arrastrar con Ctrl (Cmd en Mac) o Alt pulsado, o menú del módulo > "Copiar al canal" | Hecho |
| Copiar la cadena entera | "⋯" del canal > "Copiar cadena a…" (capítulo 12) | Hecho |
| Reemplazar | Soltar una tarjeta encima de otra y confirmar, o menú del módulo > "Reemplazar" | Hecho. Sin deshacer |
| Deshacer | Ctrl+Z (Cmd+Z en Mac). Deshace sólo la última operación de mover o copiar | Hecho |
| Quitar | Menú del módulo > "Quitar plugin" | Hecho |

Mientras dura un arrastre, la tarjeta de origen queda como un hueco con contorno de trazos. Si suelta fuera de las tiras, o
pulsa Esc, el arrastre se cancela sin cambiar nada. Un destino no permitido aparece en rojo, con "No permitido" y el motivo en
un aviso.

En modo SHOW, mover, copiar, reemplazar, quitar, deshacer y cargar plugins quedan bloqueados. Ver el capítulo 5.

Versión del manual: 0.10.0-beta.26