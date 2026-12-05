# 11. Panel de edición del plugin

El panel de edición es lo que se abre al tocar la miniatura de un plugin en el Rack. Muestra la **interfaz propia del plugin** (la que
hizo su fabricante) con la cadena del canal en una columna a su izquierda y el canal (niveles, fader y mute) a su derecha. Se cierra con "Volver" o con Esc, y vuelve a donde estaba:
el Rack o la vista Cadena.

*Pendiente de verificar en escritorio*: el editor propio dentro del hueco con plugins reales de varios fabricantes, y las
ventanas flotantes en un segundo monitor. Los pasos de esa comprobación están en la guía de la 0.10.0-beta.5.

## Abrir un plugin

- **Un toque en la miniatura de trazo** (el dibujo a la derecha del nombre; es un icono del tipo de plugin) de un módulo del
  Rack abre el panel, igual que un doble toque. Un toque en el nombre sigue desplegando el mini-panel de parámetros clave, para un ajuste rápido sin salir del Rack.
- **Con el botón de la cabecera del canal** (a la izquierda de «⋯»): abre el panel del canal en el último plugin que tocó, o
  en el primero. En un canal sin plugins abre **esta misma pantalla en estado vacío** («Sin plugins», con el botón
  **«+ Añadir plugin»**; ver más abajo).
- **Al añadir un plugin** desde la biblioteca, el panel se abre solo con el plugin nuevo.
- **Con "◀" y "▶"** de la barra se salta al slot o canal anterior o siguiente sin cerrar el panel.

## La barra y la cadena del canal

- **Barra superior**: "Volver"; el selector de canal (un botón por canal) y el **título del plugin activo** («Pro-Q 4 · VST3»);
  "◀" y "▶" con el canal y el slot; "A" y "B" para comparar dos ajustes del plugin; "Bypass"; "Parámetros" y "Flotante". Con
  muchas ventanas flotantes abiertas aparece también "Cerrar todas".
- **Selector de canal.** A la izquierda de la barra hay un botón por canal, con su número y su color. Un toque cambia de
  canal sin salir del panel y abre el plugin que ocupa el mismo lugar (o el último). Un canal sin plugins **también se abre**:
  enseña el estado vacío (ya no avisa de que hay que salir al Rack).
- **Canal sin plugins (estado vacío).** El título dice «Sin plugins», la columna de la cadena «CADENA · 0» con **«+ Plugin»**
  y, en el centro, «"Coro" todavía no tiene plugins · Elige uno de la biblioteca y se abrirá aquí» con el botón **«+ Añadir
  plugin»**. Los dos abren la biblioteca **como un lateral a la derecha, dentro de esta misma pantalla**; al elegir,
  el plugin se carga en ese canal, el lateral se cierra y se abre su carátula ahí mismo; si cierra la biblioteca sin elegir
  («✕», Esc o tocando fuera), vuelve al estado vacío. Las columnas de entrada y de salida (faders, medidores, «Escuchar
  entrada», «M») funcionan igual. «Escuchar sin plugin», «Parámetros», «Flotante», «B» y A/B salen atenuados. Con el modo SHOW
  «+ Añadir plugin» sale atenuado y, al tocarlo, dice por qué. Si quita el último plugin del canal estando en su pantalla,
  se queda en este estado en lugar de cerrarse.
- **La cadena del canal, en la columna de la izquierda.** Cada plugin es una **tarjeta**, en orden de proceso, con su
  **ON/BYP** (un toque pone o quita su bypass sin salir de la pantalla), su nombre, la **miniatura** de su editor (o el
  dibujo de su tipo si todavía no hay imagen, o si "Miniaturas de los plugins" está en No en Ajustes) y una barrita con su
  nivel de salida. La tarjeta del plugin que está editando lleva un borde y una barra de color; un plugin en bypass se ve
  rayado y con el nombre tachado; uno ausente o que falló dice por qué. **Un toque en otra tarjeta cambia de plugin**: su
  editor se oculta (no se cierra) y se abre el del plugin elegido. Si hay muchos plugins la columna se desplaza y la
  tarjeta activa se ve siempre.
- **"+ Plugin".** Al final de la columna abre la biblioteca (la misma del Rack, con su búsqueda y sus filtros) como un
  **lateral a la derecha, dentro de esta pantalla**, para añadir un plugin **detrás del activo**: la pantalla no se cierra
  ni pasa por el Rack. El lateral tapa la columna de salida y parte de la carátula; la franja de entrada, la cadena y la
  cabecera (Volver, canal, pestañas) siguen a la vista. Mientras está abierto, el editor del plugin se oculta (no se cierra) y
  vuelve al cerrar el lateral. Al elegirlo, el lateral se cierra y el panel pasa al plugin nuevo. «✕», Esc o tocar fuera
  cierran el lateral sin añadir nada; «Volver» y cambiar de plugin o de canal también lo cierran. Con el modo SHOW activo,
  "+ Plugin" está atenuado y al tocarlo sólo dice por qué (el lateral no se abre).
- **Plegar la columna.** «‹» en la cabecera de la columna la pliega a una **franja de iniciales** (un botón por plugin, con
  el color de su tipo; el activo con borde de color; el que está en bypass, atenuado y tachado) y «›» la despliega. Plegarla
  da más sitio al editor: es un cambio de un solo paso, sin animación. **Lo que usted pliega se recuerda** la próxima vez
  que abra la pantalla.
- **Plegado automático.** Si el editor del plugin no cabe a su tamaño real con las columnas abiertas, la **cadena se
  pliega sola**; si aun así no cabe, se recoge también la **columna del canal** (queda una franja con el botón para
  reabrirla, el medidor de salida y «M»). Así el editor se ve a tamaño real siempre que quepa en el hueco máximo: 1222 px de ancho a 1366 px en Normal (1182 en Táctil). Un editor más ancho se ve reducido (la pantalla no rotula cuánto) o puede sacarse a una ventana flotante. Una columna plegada sola lleva un
  **punto de color** en su botón y su ayuda dice por qué. Con «›» la abre sólo para el plugin en el que está (el editor se
  verá reducido, sin rótulo de cuánto); al cambiar de plugin vuelve a decidir sola. Lo que usted pliega a mano
  (en cualquiera de las dos columnas) se recuerda; lo que se pliega solo, no. Con la lista genérica, la hoja «Parámetros» o
  una ventana flotante nunca se pliega nada solo.

![Pantalla de plugin con la cadena en tarjetas (con miniaturas) a la izquierda y el canal a la derecha, Normal, 1366 px](../versiones/img/0.10.0-beta.17/209c-columna-cadena-desplegada-normal-1366.png)

![La misma pantalla con la columna de la cadena plegada a la franja de iniciales](../versiones/img/0.10.0-beta.17/209c-columna-cadena-plegada-normal-1366.png)

![Sin miniaturas: el dibujo de trazo de cada tipo de plugin](../versiones/img/0.10.0-beta.17/209c-columna-cadena-sin-miniaturas-normal-1366.png)

![Ocho plugins en Táctil: la columna se desplaza y la tarjeta activa se ve](../versiones/img/0.10.0-beta.17/209c-ocho-plugins-tactil-1366.png)

## El editor cabe siempre

El editor del plugin es otra ventana, que BacklineDSP coloca en el hueco entre las dos columnas. Sigue a la ventana de la aplicación:
se mueve y cambia de tamaño con ella, se oculta al minimizar y reaparece al restaurar.

En Windows, el editor (y las ventanas flotantes) pertenecen a la ventana de BacklineDSP, y eso se nota:

- **Alt+Tab muestra una sola entrada**, la de BacklineDSP. Si cambia a otra aplicación y vuelve, la aplicación y su editor
  vuelven juntos; el editor no se queda perdido por debajo de otra aplicación ni encima de ella.
- **Minimizar y restaurar van juntos.** Al minimizar BacklineDSP desaparecen también el editor y las ventanas flotantes, y al
  restaurarla vuelven.
- **Mientras se carga un plugin o una sesión**, BacklineDSP suelta un momento esa unión para no quedarse esperando al motor si
  usted cambia de ventana, y la vuelve a poner en cuanto el motor responde. Si en ese instante usa Alt+Tab, el editor puede
  verse como una ventana aparte durante unos segundos; después recupera su sitio. Si el editor no recupera la unión,
  BacklineDSP lo cierra y lo vuelve a abrir solo.

Si el editor es más grande que el hueco, el motor hace que quepa: lo redimensiona si el plugin lo permite; si no, reduce su
contenido; y como último recurso lo recorta y deja barras para desplazarlo. La pantalla no rotula cuánto se ha reducido ni si
se desplaza; el botón **«Flotante»** de la barra abre el editor en una ventana propia
a su tamaño natural, sin reducirlo.

![Un editor que no cabe, escalado: captura de la beta.5: la pestaña decía "al 60 %" y había un chip de ajuste; hoy ya no existen y sólo queda el botón "Flotante"](../versiones/img/0.10.0-beta.5/05-ajuste-escalado-oscuro-normal.png)

## La franja de entrada y la columna del canal

Como en los racks de plugins de directo, la pantalla del plugin lleva un **fader de entrada** en el borde
izquierdo y el **fader del canal** en el derecho, para no volver al Rack a ajustar niveles mientras trabaja con un plugin.

### La franja «ENTRADA» (a la izquierda de la cadena)

Es la **ganancia de entrada** del canal: sube o baja, de **−24 a +12 dB** (el 0 queda a dos tercios del recorrido) en pasos de 0,1 dB, lo que llega **antes del primer
plugin** (y a las tomas de envío «desde la entrada»). Úsela cuando la señal llega demasiado baja o demasiado alta a los
plugins, sin tocar el fader del canal. De arriba abajo:

- **La cifra en dB** (arriba, con el rótulo «ENTRADA» debajo): toque para **escribir el valor** («6», «+6,5», «−2,5» o «6 dB»;
  Intro acepta, Esc cancela; si se pasa de ±24 el campo se marca con un ▲ y no cambia nada).
- **Fader vertical** de alto completo (acaba a la misma altura que el fader del canal), con el **0 dB marcado**, y a su lado el **medidor de entrada**:
  el nivel de las entradas físicas del canal **después de la ganancia** (en un bus, el de su entrada). Se coge **por el mando**
  y se arrastra sin saltos (un clic o toque en el carril no lo mueve, para no cambiar el nivel sin querer); con la
  rueda del ratón sube o baja 1 dB por muesca (0,1 dB con Mayús). Un doble toque sobre el mando (o teclear 0) lo deja en 0 dB. Al arrastrar se manda **una orden por cada décima de dB distinta**.

**Con el modo SHOW** sigue viva (es mezcla, como el fader). **No cambia con el cue**: se queda como la dejó en la prueba de
sonido; si una canción necesita otro nivel, use el fader o el plugin, que sí van en el cue. La misma ganancia está en la
**Cadena**, en la fila «Ganancia de entrada» de la columna «Salida y envíos». La cifra que ve es la que confirma el motor: si
la rechaza, vuelve al valor anterior.

La franja **se pliega con la columna de la cadena** (la flecha «‹» de la cadena): plegada no se ve y BacklineDSP deja de pedir
al motor el medidor de entrada con ganancia (un pequeño coste de CPU que también se apaga al cerrar la pantalla). Con un motor
anterior que no tiene esta ganancia, no hay franja y el medidor de entrada sigue en la columna de la derecha.

**No hay ganancia de salida**: lo que sale del canal se ajusta con el **fader del canal**. Si abre una sesión guardada con la
beta.17 o la beta.18 que tenía una ganancia de salida distinta de 0 dB, Workstage **no la aplica** (el canal suena como si
valiera 0 dB) y lo avisa al abrirla con un solo aviso que nombra los canales afectados: «Voz: la ganancia de salida de la
cadena (−3,0 dB) ya no existe y no se aplica. Ajusta el fader si hace falta; al guardar la sesión, este aviso desaparece.»
(con varios canales: «Voz (−3,0 dB), Bajo (+2,0 dB): …»). No se suma al fader por su cuenta, porque no es lo mismo: los
envíos pre-fader también la llevaban. Si ese canal sonaba más bajo o más alto, corríjalo con el fader. Al guardar la
sesión, ese dato desaparece del archivo y el aviso ya no vuelve a salir. Si después abre esa sesión con la beta.17 o la
beta.18, el canal sonará con la ganancia de salida a 0 dB.

![Pantalla de plugin con la franja «ENTRADA» a la izquierda (+6,0 dB) y el fader del canal a la derecha, Normal, 1366 px](../versiones/img/0.10.0-beta.18/40-pantalla-franja-entrada-normal-1366.png)

![La misma pantalla en densidad Táctil, 1366 px](../versiones/img/0.10.0-beta.18/41-pantalla-franja-entrada-tactil-1366.png)

### La columna del canal (a la derecha)

A la derecha del editor hay una columna fina, rotulada **«SALIDA»**, con el **canal del plugin que está editando**. De arriba abajo:

- **Medidor de salida** (derecha): el nivel **después del fader**. Retiene el pico y enciende el aviso de clip como los de la
  tira del Rack.
- **Fader del canal** (centro), con su valor en dB encima. Se coge por el mando y se arrastra (el carril no lo mueve); la rueda del ratón lo sube o baja 1 dB por muesca (0,1 dB con Mayús); doble toque sobre el mando lo deja en 0 dB.
- **Medidor de entrada** (izquierda): sólo si el motor no publica la ganancia de entrada (entonces la franja no existe y el
  medidor está aquí). En un **bus** sin dato de nivel sale atenuado con un «—».
- **M** (mute), a todo el ancho útil de la columna (con 4 px de margen a cada lado).
- **«›»** arriba: pliega la columna a una franja con el medidor de salida y «M»; «‹» la reabre. **Plegada, el fader no está a
  mano**: reábrala con «‹». Lo que pliegue a mano se recuerda.

Es **el mismo fader y el mismo mute** que los de la tira del Rack y los de la columna de la Cadena: lo que mueva aquí
cambia allí y al revés. Cambia con el canal: al cambiar de canal con el selector de la fila o con «◀» y «▶», la columna
pasa al canal nuevo. También sale con la lista genérica, la hoja «Parámetros» y el marcador de ventana flotante, porque es
el canal y no el editor. Con el modo SHOW activo, el fader y M siguen vivos (como en el Rack). Los medidores sólo se
mueven mientras la pantalla está a la vista. Cada pieza tiene su ayuda con «?».

**Cuánto sitio ocupan.** Sin franja, la columna del canal mide 96 px de ancho en Normal y 124 px en Táctil, más un hueco de 8
y 12 px hasta el editor. Con la franja de entrada (motor que publica la ganancia), la columna del canal pasa a 68 px (Normal) y
82 px (Táctil) y la franja mide lo mismo: a 1366 px de ancho el hueco del editor queda en **962 px (Normal) y 854 px
(Táctil)** con todo desplegado, frente a 1010 y 906 sin la franja. Plegadas, la cadena (con su franja) y la columna del canal
dejan 1222 y 1182 px, como antes. Para que el editor no se encoja, la cadena (y la franja con ella) y la columna del canal se
pliegan solas cuando hace falta (ver «Plegado automático»).

### «Escuchar entrada»

Bajo el fader de la franja «ENTRADA», en el hueco del alto de la «M» de la columna derecha, hay un botón con el glifo de
entrada/salida: **«Escuchar entrada»**. **Un toque corto lo enciende y lo deja fijo; otro toque lo apaga**. Si lo
**mantiene pulsado 0,5 s o más** (ratón o dedo) es **momentáneo**: actúa mientras aprieta y se apaga al soltar. Con el teclado,
Espacio o Intro (con el foco) lo alternan; no hay momentáneo por teclado. Encendido, el canal suena **sin su cadena**: la
entrada tal como llega, con su ganancia de entrada, para comparar el antes y el después de todo el procesado. No puede
quedarse encendido por descuido: **se apaga solo** al pulsar «Volver», cambiar de canal, ocultar o cerrar la pantalla y al
perder la conexión (cambiar de plugin dentro del mismo canal NO lo apaga), y el motor lo suelta solo a los 2 s si la
interfaz se cuelga (la interfaz renueva la retención cada 500 ms mientras está encendido). Nada de esto se guarda en la sesión.

- Se **oye por la salida del canal, es decir, por la PA**: BacklineDSP no tiene bus de auriculares para esto. Mientras dura,
  cambian también los **envíos y las keys** del canal (reciben la señal sin cadena).
- Lleva el **mismo icono de auriculares** que «Escuchar sin plugin» de la barra superior. Sólo se ve **encendido** cuando el
  motor lo confirma: si lo mantiene **usted**, el botón se rellena de color de aviso; si lo mantiene **otro cliente** (otra
  pantalla, el móvil), sólo se ve el **contorno** y el icono en ese color sobre el fondo normal, y su ayuda dice «Otro
  cliente está escuchando la entrada de este canal».
- Funciona con el **modo SHOW**, en buses y grupos, y con los tres tamaños de fader. Si la entrada del canal no llega a su
  salida (sólo va como key o el canal genera su propio sonido) el motor lo rechaza y dice por qué; no se enciende.
- Con una franja demasiado estrecha para el rótulo sólo se ve el glifo; el nombre accesible sigue siendo «Escuchar entrada».
  No sale si la franja está plegada ni con un motor que no publica `listenInput`.
- **En el Rack**, mientras un canal está en escucha (lo mantenga quien lo mantenga), su tira lo marca con un **borde del color
  de acento de 2 px** y la línea pequeña bajo el nombre del canal pasa a decir **«ESCUCHANDO ENTRADA»** en ese color («ESCUCHANDO»
  si no cabe y, si tampoco, se queda el texto de siempre y sólo se ve el borde). No tapa nada ni cambia ninguna medida.

### Ensanchar los faders

Los faders de la franja «ENTRADA» y de la columna «SALIDA» se pueden hacer **más anchos y cómodos** con el dedo o el ratón.
Cada columna lleva un **borde de arrastre** en el hueco de su lado interior (8 px en Normal, 12 px en Táctil; no tapa ningún mando) (una barra fina del color de acento del tema, con tres puntos): el de la franja, a su
derecha, hacia la cadena; el de la columna del canal, a su izquierda, hacia el editor.

- **Arrastre el borde**: la columna sigue al puntero entre el tamaño de serie y el grande y, **al soltar, se queda en el más
  cercano de tres tamaños**: de serie, medio y grande (**68, 96 y 128 px en Normal; 82, 110 y 140 px en Táctil**). Las dos
  columnas cambian a la vez (arrastrar una mueve la otra).
- **Doble toque en el borde**: vuelve al tamaño de serie. Con el borde seleccionado, las flechas ← y → cambian de tamaño y
  «Inicio» vuelve al de serie.
- Al ensanchar crecen el **mando del fader, el medidor y la cifra** (con tope: sólo hay tres tamaños); el alto no cambia.
- El tamaño se **recuerda entre sesiones, por separado para Normal y Táctil** (`pluginFaderSize` en `ui-prefs.json`).
- **No aparece** con la columna plegada. Con un motor que no publica la ganancia de entrada sólo existe la columna derecha
  (96 px de serie en Normal, 124 en Táctil) y su borde funciona igual. Con el modo SHOW también funciona (no es routing).
- **El editor tiene preferencia.** El tamaño elegido cuenta al decidir si el editor cabe: si no cabe, **se pliega antes la
  cadena** (y con ella la franja), como siempre; los faders no se encogen solos y su tamaño no se pierde por un plegado
  automático. A 1366 px el hueco del editor con todo desplegado mide 962 / 906 / 842 px en Normal y 854 / 798 / 738 px en
  Táctil, con el tamaño de serie, medio y grande.

![Tamaño grande en Normal, 1366 px](../versiones/img/0.10.0-beta.19/50-faders-grande-normal-1366.png)

*Pendiente de verificar con editores reales* (Pro-Q 4, UA, Nova a 1366 px): se ha comprobado con el motor simulado y con el
motor real en proceso, no con la ventana de un plugin de fabricante.

## Ventanas flotantes

"Flotante" pone el editor del plugin en una ventana propia, con su marco y a su tamaño natural. Sirve para tener a la vista
varios plugins a la vez, o en un segundo monitor.

- **Se quedan abiertas.** Al volver al Rack o cambiar de vista, las ventanas flotantes siguen donde estaban. La tarjeta del
  Rack lleva un icono de ventana junto al nombre.
- **Varias a la vez.** Hasta **8**. Al llegar al límite, un aviso pide cerrar alguna, y el editor del panel sigue donde estaba.
- **Recuerdan su sitio.** La posición de cada ventana se guarda por plugin, canal y lugar en la cadena. La próxima vez que la
  abra, aparece donde la dejó. Si esa posición ya no está a la vista (un monitor desconectado), se abre en la pantalla
  principal.
- **Traerla de vuelta.** Dentro del panel, el hueco de un plugin flotante dice que está en su ventana y ofrece **"Traer al
  hueco"**. Tocar "Flotante" otra vez hace lo mismo. Cerrar la ventana con su propio botón también la devuelve al hueco.
- **Minimizar la aplicación** oculta las ventanas flotantes, y restaurarla las muestra. Cada ventana flotante no tiene su
  propio botón de minimizar: se minimiza con BacklineDSP y no aparece en Alt+Tab.
- **Cerrar todas.** El botón "Cerrar todas" de la barra y el comando "Cerrar todas las ventanas de plugins" de la paleta
  (Ctrl+K) las cierran juntas. Funcionan también con el modo SHOW activo.

![Plugin en ventana flotante: el hueco explica dónde está y ofrece "Traer al hueco"](../versiones/img/0.10.0-beta.5/05-flotante-marcador-oscuro-normal.png)

![Rack con el indicador de ventana abierta en la tarjeta](../versiones/img/0.10.0-beta.5/05-rack-indicador-oscuro-normal.png)

## El ojo: abrir la ventana desde el Rack y la Cadena

*Pendiente de verificar con un plugin real con su editor*: esta parte se ha comprobado con la aplicación
y con pruebas, no con un plugin de fabricante.

Cada plugin del Rack y de la Cadena tiene un icono de **ojo**. Sirve para abrir su editor en una ventana flotante **sin
cambiar de vista** y sin entrar en la pantalla del plugin.

- **Abrir:** toque el ojo. La ventana aparece y el ojo se pone en **ámbar**.
- **Cerrar:** toque el ojo otra vez. La ventana se cierra y el ojo vuelve a su color normal.
- **Atenuado:** el ojo sale atenuado si el plugin no tiene editor propio, ha fallado, no ha terminado de cargar o está
  inactivo. Su frase de ayuda dice por qué (capítulo 19).
- **Hasta 8 ventanas** a la vez, igual que en "Flotante".
- **En la Cadena,** el ojo está a la izquierda del botón «⋯» de cada plugin.
- **Táctil a 1366 px de ancho:** en las tiras donde un toque en el nombre abre directamente la pantalla (el mini-panel no
  cabe) queda LED + nombre + ojo, y el ojo se ve. En una tira con un solo plugin, donde sí cabe el mini-panel, hace falta la
  columna de la derecha para abrir la pantalla y el ojo no cabe (tarjeta de 202 px; con el ojo y esa columna hacen falta
  240): la ventana abierta se avisa con un icono junto al nombre. En Normal el ojo cabe siempre.
- El módulo de plugin del Rack ya no tiene botón «⋯»: el menú sale con la pulsación larga, el clic derecho, Mayús+F10 y el
  «Más» del mini-panel.
- **Ojo en rojo:** con marca de aviso, la ventana está sobre PÁNICO, SHOW o los cues; con marca de aviso y tachado, se
  ocultó por taparlos. Ámbar con el ojo relleno: ventana abierta.

![Rack con el ojo ámbar en el plugin con la ventana abierta](../versiones/img/0.10.0-beta.9/05-ojo-rack-abierto-normal-1366.png)

![Cadena: el ojo ámbar a la izquierda de «⋯»](../versiones/img/0.10.0-beta.9/06-ojo-cadena-abierto-normal-1366.png)

### Ventana sobre PÁNICO, SHOW o los cues

Si una ventana flotante queda encima de PÁNICO, SHOW o de los botones de cue, BacklineDSP no la deja en silencio:

- queda un **aviso** en la lista de avisos («Ventana de «nombre» sobre PÁNICO: muévela») y el indicador «Avisos» de la barra se pone en ámbar (capítulo 20);
- el **ojo** de ese plugin se pone en **rojo**;
- BacklineDSP intenta **apartar** la ventana. Si no puede, la **oculta** (sin cerrarla) y el aviso lo dice.
- Un toque en el **ojo rojo** recoloca la ventana o la vuelve a mostrar. El aviso se quita de la lista al abrir otra sesión.
- Como mucho dos ventanas pueden quedar ocultas a la vez. Una tercera se queda a la vista, con el aviso.

El botón PÁNICO tiene prioridad: si una ventana lo tapa, BacklineDSP la aparta u oculta para que el botón siga accesible. Con el
foco dentro de la ventana de un plugin, el atajo de teclado no llega a BacklineDSP; use el botón o el pedal MIDI de pánico (capítulo 5).

![Aviso «Ventana de «Comp» sobre PÁNICO: muévela» con el ojo en rojo](../versiones/img/0.10.0-beta.9/07-ventana-sobre-panico-aviso-y-ojo-normal-1366.png)

## Parámetros

El botón **"Parámetros"** abre sobre el editor la lista de parámetros del plugin, con sliders grandes, muy cómoda en una
pantalla táctil. Mientras está abierta, el editor del plugin está oculto. Se cierra con el mismo botón o con Esc, y el editor
vuelve. Al cambiar de pestaña, la hoja se cierra.

![Hoja "Parámetros" sobre el editor](../versiones/img/0.10.0-beta.5/05-hoja-parametros-oscuro-normal.png)

## Si el editor no aparece

- **El plugin no tiene editor propio.** Por ejemplo, un CLAP sin interfaz gráfica. La lista de parámetros es entonces la única
  vista, con el aviso "Sin editor propio". No se ofrecen "Parámetros" ni "Flotante".
- **El motor no consigue abrir el editor.** Un aviso sobre la lista cuenta el motivo. La lista sigue funcionando para ajustar
  el plugin. Pulse **"Editor"**, en la barra, para volver a intentarlo.

![Plugin sin editor propio: la lista de parámetros es la vista](../versiones/img/0.10.0-beta.5/05-respaldo-sin-editor-oscuro-normal.png)

![El motor rechazó el editor: la lista, el aviso y "Editor" para reintentar](../versiones/img/0.10.0-beta.5/05-respaldo-rechazo-oscuro-normal.png)

## Otras cosas a saber

- **Foco del teclado.** Si hace clic dentro del editor, BacklineDSP pierde el foco del teclado, porque el editor es otra ventana.
  Al volver a tocar la barra de BacklineDSP, las teclas ◀, ▶, B y Esc vuelven a funcionar.
- **Plugin que se sustituye o se quita.** Si se quita o se sustituye el plugin mientras su editor está abierto, el editor se
  cierra primero. Una ventana flotante de un plugin que se quita se cierra también.
- **La biblioteca.** Con la biblioteca abierta para añadir, **"Añadir y seguir"** añade el plugin seleccionado sin cerrar el
  cajón, y el siguiente que elija va detrás. "Elegir" añade el último y abre su panel.

## Parámetros clave

Cada plugin tiene unos pocos **parámetros clave**: los que más se tocan en directo. Aparecen arriba, en la sección «Clave»,
en tarjetas grandes de la lista de parámetros. Son también los que muestra el mini-panel de la tarjeta del Rack, de 2 a 8.

- **Al principio los elige BacklineDSP.** Mira los nombres de los parámetros, en español o en inglés, y se queda con los
  habituales de cada tipo de plugin. En un compresor, umbral, ratio, ataque, liberación, ganancia y mezcla. Si no reconoce
  nada, toma los primeros parámetros que se pueden mover.
- **Para cambiarlos, toque la estrella** que hay a la izquierda de cada parámetro. Estrella llena: es clave. Estrella vacía:
  no lo es. El cambio se guarda al instante y vale para los plugins del mismo tipo.
- **Para volver a empezar**, toque "Restablecer claves", que aparece cuando ha cambiado algo.
- Si un parámetro del plugin desaparece en una actualización, se quita de las claves y se sustituye solo.

![Lista de parámetros con la sección Clave, Normal, tema oscuro](../versiones/img/0.10.0-beta.1/16-pantalla-plugin-clave-normal-oscuro.png)

## Grupos, búsqueda, A/B y escuchar sin plugin

- **Grupos.** El resto de parámetros está en grupos plegados. Toque el nombre de un grupo para abrirlo o cerrarlo.
  "Abrir todo" los abre todos y "Cerrar todo" los cierra.
- **Buscar.** Escriba parte del nombre en el campo "Buscar parámetro". No importan las mayúsculas ni las tildes. La lista se
  reduce a los parámetros que coinciden. Con la cruz se borra la búsqueda.
- **A/B.** Sirve para comparar dos ajustes del mismo plugin, también con su editor a la vista. Está en el estado **A**.
  Toque **B** y el plugin pasa a un segundo ajuste que empieza igual que el A. Cambie lo que quiera y toque **A** para volver
  al primero. Con "Copiar A→B" (en la lista de parámetros) el B queda igual que el A. Los dos ajustes sólo viven mientras la
  aplicación está abierta: no se guardan en la sesión.
- **Escuchar sin plugin.** Toque el botón, a la derecha de las pestañas, para oír la señal sin este plugin: **un toque lo
  enciende y lo deja fijo (en ámbar), otro toque lo apaga**. Si lo mantiene pulsado 0,5 s o más es momentáneo: suena sin el
  plugin sólo mientras aprieta (Espacio o Intro lo alternan; no hay momentáneo por teclado). Se apaga solo al pulsar «Volver»,
  cambiar de plugin o de canal, ocultar la pantalla, perder la conexión o quedarse el canal sin plugins. Sirve para comparar
  el antes y el después sin cambiar el bypass. Si el plugin ya estaba en bypass, el botón no hace nada. «Escuchar entrada» y
  «Escuchar sin plugin» pueden estar encendidos a la vez.

A/B y "Escuchar sin plugin" funcionan también con el modo SHOW activo.

![Lista de parámetros con A y B y un grupo abierto](../versiones/img/0.10.0-beta.1/18-pantalla-plugin-ab-grupo-normal-oscuro.png)

![«Escuchar sin plugin» activo](../versiones/img/0.10.0-beta.1/19-pantalla-plugin-escuchar-sin-plugin-normal-oscuro.png)

Versión del manual: 0.10.0-beta.26