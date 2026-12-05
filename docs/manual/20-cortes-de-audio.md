# 20. Cortes de audio

## Qué es un corte

Un **corte** es una vez que el sonido no llega a tiempo a la tarjeta de sonido. Se oye como un clic o como un silencio muy
breve. La barra superior muestra el número de cortes como **«N cortes»** (antes decía «N xruns»).

## El indicador «Avisos»: cortes y avisos en un solo botón

Los cortes y los avisos comparten un solo botón en la barra superior. Es siempre el mismo botón: nunca desaparece, y es la
entrada a la lista de avisos. Su texto depende de lo que haya:

- **«✓ 0 cortes»** (gris, con marca verde): cero cortes y el audio abierto.
- **«7 cortes · 3 avisos»**: el texto completo. Si la ventana es estrecha, el botón se acorta solo: primero a **«7 · 3»** con
  un icono para cada cosa (triángulo para los cortes, campana para los avisos) y después a una **insignia** con el número de
  cortes y un punto si hay avisos. Si no hay cortes, la insignia es el número de avisos con la campana.
- **«Avisos»** (gris, con la campana): audio cerrado y nada que contar.

El número de cortes se muestra como «999+» a partir de 1000, y el de avisos como «99+» a partir de 100.

Los colores:

- **Ámbar:** hay avisos sin ver. Se apaga al abrir la lista. Entre ellos pueden estar los avisos de error interno de un
  plugin o del motor (ver «Los avisos de error interno»), que no afectan al sonido.
- **Rojo:** algo afecta al sonido y sigue sin resolverse (por ejemplo, un dispositivo que se perdió o un plugin que no se
  pudo cargar). Se queda en rojo mientras el problema siga. Cuando se resuelve, vuelve al color normal, pero el aviso sigue
  en la lista. Un fallo de un plugin o de un canal deja de estar en rojo al quitar ese plugin o ese canal, o al
  sustituir el plugin por otro; la fila sigue en la lista, ya sin rojo. Un canal que no suena sólo deja de estar en
  rojo al quitarlo. Una carga fallida o un plugin que falta se resuelven también al recuperarse, cuando el plugin queda
  cargado. *Pendiente de verificar con plugins reales y con un motor real*: lo anterior se ha comprobado con un motor de
  prueba, y la sustitución de un plugin cuya carga falló no se ha comprobado aparte.
- **Relleno rojo del número de cortes:** hubo un corte en los últimos 60 segundos. Con más de 60 segundos, el número sale en
  rojo sin relleno.

![Indicador con siete cortes y sin avisos](../versiones/img/0.10.0-beta.27/20-indicador-cortes-normal-oscuro.png)

![Indicador en ámbar: hay avisos sin ver](../versiones/img/0.10.0-beta.27/20-indicador-ambar-normal-oscuro.png)

![Indicador en rojo: algo afecta al sonido](../versiones/img/0.10.0-beta.27/20-indicador-rojo-normal-oscuro.png)

![Indicador con el audio cerrado y nada que contar: campana gris](../versiones/img/0.10.0-beta.30/20-indicador-audio-cerrado-normal-oscuro.png)

![Insignia con 150 cortes y 3 avisos, en Normal](../versiones/img/0.10.0-beta.27/20-rotulo-C-150-cortes-normal-oscuro.png)

## La lista de avisos y el panel «Avisos y cortes de audio»

Toque el indicador. Se abre el panel **«Avisos y cortes de audio»**, justo debajo de la franja de modos, con dos pestañas:

- **«Avisos»**: lo que ha pasado desde que abrió la sesión, con su hora y, si la tiene, su botón (por ejemplo «Canales ›
  Dispositivo» o «Ver detalles»). Cada aviso trae el texto entero. No hay «✕» en cada fila. Al abrir otra sesión, la lista se vacía,
  salvo los fallos del dispositivo de audio que sigan vigentes y los avisos del motor que no dependen de la sesión. Si
  llega a 50 avisos, salen los más antiguos, pero nunca un fallo que siga vigente. Un fallo que sigue vigente lleva un ⊗ delante de la hora (así se ve también sin color) y se queda en
  rojo. Verla no cambia nada del audio.
- **«Historial de cortes»**: el total de cortes y desde cuándo se cuenta, el desglose por causa, el último corte, «Qué probar
  primero» y el historial (ver abajo).

Al abrir el panel, los avisos quedan vistos y el indicador deja de estar en ámbar. El panel **nunca se abre solo**: sólo lo
abre usted, tocando el indicador. Se cierra con Esc, con «Cerrar» o tocando fuera del panel.

Mientras el panel está abierto, tapa la parte alta de las tiras de canal. Al cerrarlo, todo vuelve a su sitio.

![Panel «Avisos y cortes de audio», pestaña «Avisos», con avisos](../versiones/img/0.10.0-beta.30/20-panel-avisos-normal-oscuro.png)

![Panel con un fallo vigente: su fila lleva el ⊗ y la hora en rojo](../versiones/img/0.10.0-beta.30/20-panel-fallo-vigente-normal-oscuro.png)

![Pestaña «Historial de cortes»](../versiones/img/0.10.0-beta.27/20-panel-historial-normal-oscuro.png)

### Los avisos de error interno

Un plugin puede dar un error interno mientras atiende una acción: mostrar un valor, fijar un parámetro, empezar o terminar
un gesto, decir si tiene editor, medir su editor o atender sus avisos. Entonces aparece en la lista un aviso que nombra el
plugin y lo que estaba haciendo, por ejemplo:

- «Valhalla Room dio un error interno al mostrar un valor. Se muestra el valor sin formato.»

Al final del aviso se dice qué pasa con ese parámetro o esa acción. **El motor y el audio siguen.** El aviso sale una vez por
cada plugin y operación. Si el plugin se vuelve a crear (por ejemplo, al cambiar el ancho de un canal), puede salir otra
vez. Se va al abrir otra sesión.

Si una parte del motor tiene un error interno, aparece el aviso «El motor tuvo un error interno y sigue funcionando.». **No**
se va al abrir otra sesión. Sale como mucho una vez por minuto para cada parte del motor: si vuelve a fallar antes, el
detalle va al informe de diagnóstico, sin otro aviso.

Los dos avisos no afectan al sonido: hacen que el indicador se ponga en ámbar (nunca en rojo), no tienen botón y no abren el
panel por sí solos. El detalle técnico (la excepción y la parte del motor) no sale en el aviso: va al informe de
diagnóstico (capítulo 7).

Así se ve la lista con una sesión de ejemplo (Normal, tema oscuro):

![Lista de avisos: «No se pudo cargar EQ voz» con el ⊗ y la hora en rojo; debajo, la latencia de «Dinámica voz» y su error interno, con la hora en gris. El indicador de la barra está en rojo: «0 cortes · 1 aviso»](../versiones/img/0.10.0-beta.30/20-a-lista-carga-fallida-error-y-latencia-normal-oscuro.png)

Un plugin cuya carga falló sigue en rojo mientras no se resuelva. Cuando el plugin se carga, su aviso se queda en la
lista con la hora en gris:

![Dos cargas fallidas: «Dinámica voz», con el ⊗ y la hora en rojo porque sigue sin cargar y su tarjeta en el rack lleva FALLO; «EQ voz», con la hora en gris porque ya se cargó](../versiones/img/0.10.0-beta.30/20-b-dos-cargas-una-resuelta-normal-oscuro.png)

Al quitar «EQ voz» del rack, su aviso sigue en la lista, con la hora en gris, y el indicador ya no está en rojo:

![Tras quitar «EQ voz», su fila sigue en la lista con la hora en gris; el indicador es «0 cortes», gris con marca verde](../versiones/img/0.10.0-beta.30/20-c2-plugin-quitado-fila-resuelta-normal-oscuro.png)

### La pestaña «Historial de cortes»

- **El total** y desde cuándo se cuenta: «desde que lo puso a cero», «desde que se abrió el audio» o «desde que volvió la tarjeta
  de sonido», con la hora.
- **El desglose por causa**, con una línea que explica cada una:
  - «El equipo tardó en procesar»: el equipo tardó más en procesar un bloque de audio que lo que dura ese bloque.
  - «Windows llamó tarde al audio» (en macOS, «El sistema llamó tarde al audio»): el sistema llamó a BacklineDSP más tarde de lo debido.
  - «La tarjeta o su driver avisó de un corte».
- **El último corte:** hace cuánto, de qué tipo, cuántos milisegundos duró y con qué tamaño de búfer.
- **No cuentan en el total**, aparte:
  - «Al arrancar el audio»: los cortes de los 2 primeros segundos tras abrir el audio. Son normales.
  - «Parones del sistema»: parones de más de 1 segundo, por suspensión o bloqueo del equipo.
- **«Qué probar primero»:** un consejo según la causa más frecuente y el tipo de dispositivo que usa.
  - Con menos de 3 cortes, dice que puede ser casual y que observe antes de cambiar nada.
  - Con Windows Audio compartido, el consejo **nunca** le pide subir el búfer, porque Windows lo fija.
- **El historial:** los últimos 200 sucesos, con hora, duración y clase. Tiene un filtro: «Desde el último cero», «Solo cortes» o «Todo».
- **Los botones:** «Poner a cero», «Exportar informe», «Copiar», «Ir a Dispositivo» y «Cerrar».

![Insignia con 150 cortes y 3 avisos, en Normal, con la campana](../versiones/img/0.10.0-beta.27/20-rotulo-B-150-cortes-normal-oscuro.png)

## Poner a cero

«Poner a cero» pone el contador a cero para medir desde ese momento. No pide confirmación.

- **El historial se conserva.** Sólo cambia el contador y la hora desde la que se cuenta.
- Funciona también con el modo SHOW activo.
- Está en el panel de cortes y en **Canales › Dispositivo**, donde aparece «Cortes de audio: N · desde las HH:MM».

## Exportar el informe y copiar el resumen

- **«Exportar informe»** guarda un informe de diagnóstico (capítulo 7) con el estado del audio y el historial. Queda en la
  carpeta de diagnóstico de su usuario: `%LOCALAPPDATA%\BacklineDSP\diagnostics\`.
- **«Copiar»** pone en el portapapeles un resumen de los cortes.

## El registro en disco

Cada corte se anota en el archivo **`logs\audio-cuts.log`**, dentro de la carpeta de datos de BacklineDSP:

```text
%LOCALAPPDATA%\BacklineDSP\logs\audio-cuts.log
```

Cuando el archivo crece mucho, se guarda como `audio-cuts.1.log` y se empieza uno nuevo. Si nos envía el historial, mande
este archivo y revíselo antes de enviarlo.

## En el remoto

El remoto (tablet o móvil) muestra el mismo número de cortes en su barra superior. Al tocarlo se abre una hoja con el resumen,
el desglose, el último corte, el consejo y el botón «Descargar informe». La hoja **no** se abre en Directo ni en Cues. El
remoto no muestra el historial completo.

## Qué no dice todavía

- **Qué programa provocó un corte** no se muestra. BacklineDSP sólo informa: no cierra ni cambia ningún programa.
- **El consejo con su interfaz.** *Pendiente de verificar con interfaz de audio*: el consejo y la clase de cada corte se han
  comprobado con datos de prueba, no con una interfaz real.
- **Avisos de un motor anterior.** Un motor anterior a esta versión no dice de qué plugin o canal es cada aviso. Con ese
  motor, de los fallos de plugin sólo «No se pudo cargar» puede apagarse por sí mismo; los demás se quedan en rojo hasta
  cambiar de sesión.
- **Errores internos con plugins reales y en macOS.** *Pendiente de verificar con plugins reales y en macOS*: los avisos de
  error interno se han comprobado con un motor de prueba y un plugin hecho para fallar, no con plugins reales ni en macOS.
