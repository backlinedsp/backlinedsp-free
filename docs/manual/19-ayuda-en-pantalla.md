# 19. Ayuda en pantalla y modo «?»

BacklineDSP explica con una frase corta qué hace cada control. Las frases de los controles salen con el **modo ayuda** (botón «?»): fuera
de él no aparece ninguna burbuja al pasar o dejar quieto el ratón.

## Con el modo ayuda desactivado

No sale ninguna burbuja al dejar el ratón quieto sobre un control. En la vista Cadena, mantener pulsado un nodo o un cable sigue explicando qué es.

Hay frases en: el Rack, la Cadena, Cues, Canales, Dispositivo, Mapping, la pantalla de un plugin, la biblioteca de
plugins, Ajustes (cada sección y sus botones), la paleta de comandos, el panel de emparejado del remoto, el diálogo de cierre
y la franja de conexión.

## El botón «?» y el modo ayuda

El botón **«?»** está en el extremo derecho de la franja de modos (capítulo 16). Púlselo para activar el modo ayuda. Mientras
está activo, **pasar el ratón** por un control o **tocarlo** muestra su frase al instante, sin ejecutarlo. Por ejemplo, si toca el mute de un canal, el canal no se
silencia: sólo aparece la frase.

![Modo ayuda activo: el botón «?» en ámbar y la frase del fader de un canal](../versiones/img/0.10.0-beta.9/04-modo-ayuda-toque-rack-normal-1366.png)

- **En la Cadena** la frase depende de lo que señale: sobre un nodo (entrada, plugin, suma, envío, salida...) explica qué es
  ese tipo de nodo, con el nombre del nodo; sobre un cable, qué conecta; sólo sobre el fondo sale la frase general del
  lienzo. La celda ON/BYP y el ojo de cada plugin llevan su frase propia.
- **Salir:** pulse «?» otra vez o pulse Esc.
- **Con una capa abierta** (la paleta, por ejemplo), el primer Esc sale del modo ayuda y el segundo cierra la capa.
- **PÁNICO sigue funcionando** en el modo ayuda, también su botón. Si activa el pánico con su atajo (`Ctrl`+`Espacio`), el
  modo ayuda se desactiva.
- **No se puede escribir** con el modo ayuda activo: ni en la búsqueda de la paleta ni en el nombre de un elemento de Ajustes.
  Salga del modo para escribir.
- **SHOW no cambia** con el modo ayuda activo: tocarlo enseña su frase.

*Pendiente de verificar con dedo en pantalla táctil*: el modo ayuda con el dedo se ha comprobado con pruebas, no en una pantalla
táctil real.
