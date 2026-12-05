# 13. Latencia y presupuesto

En directo, lo que más duele es la latencia que añade cada plugin. BacklineDSP la enseña antes de que el plugin entre en el canal,
y le permite fijar un presupuesto por canal.

La latencia del host es la de su buffer más la de cada plugin. BacklineDSP compensa la latencia de los plugins para que las
ramas paralelas lleguen alineadas (PDC).

![Presupuesto de latencia excedido en la tarjeta y en la confirmación](../versiones/img/0.10.0-beta.2/05-cajon-presupuesto-excede-normal-oscuro-1366.png)

## En la biblioteca

- **Etiqueta por plugin.** Cada fila lleva la latencia del plugin, por ejemplo "0,7 ms". Un "?" significa que el escáner no
  pudo medirla, por ejemplo en un instrumento. Al tocar un plugin, el detalle da las muestras a su frecuencia de muestreo actual
  y avisa si la latencia "varía con el buffer".
- **Filtrar y ordenar.** En la fila de filtros, "Latencia" ofrece "≤ 1 ms", "≤ 3 ms", "≤ 10 ms" y "Cualquiera". Con un tope
  puesto, los plugins con "?" desaparecen de la lista, porque no se sabe si lo cumplen. "Orden" alterna entre "Nombre" y
  "Latencia", de menor a mayor, con los "?" al final. "Quitar filtros" no cambia el orden.
- **Si la medida no coincide.** Cuando el plugin ya cargado tiene una latencia distinta de la que midió el escáner (más de un
  bloque de diferencia), aparece un aviso temporal. Vuelva a escanear ("Volver a escanear todo") para actualizar el catálogo.

## Presupuesto por canal

En Canales › Dispositivo (la antigua pantalla I/O), en "Presupuesto de latencia", elija "Sin presupuesto", 2, 3, 5, 8 o 10 ms. El valor se guarda con la sesión.
Con el modo SHOW activo, los botones se ven atenuados y no cambian nada.

BacklineDSP no corta el audio por pasarse del presupuesto. Sólo avisa.

- **Aviso antes de añadir.** Con presupuesto puesto, el detalle del plugin muestra la cuenta, por ejemplo "Canal: 4,2 ms +
  2,1 ms = 6,3 ms de 5 ms". Si el canal se pasaría, el botón "Añadir" cambia a "Añadir de todos modos", aparece "Cancelar" y un
  texto en ámbar dice el exceso. Toque "Añadir de todos modos" para confirmar, o "Cancelar" para dejarlo. Cambiar de plugin, de
  canal o de filtro también cancela. Un plugin con "?" se añade sin aviso, porque no hay dato.
- **Barra en la vista Cadena.** Con presupuesto, la banda de herramientas dibuja una barra con la latencia propia del canal:
  verde hasta el 70 % del presupuesto, ámbar hasta el 100 % y roja por encima. Junto a la barra figura el número y una palabra
  ("dentro", "cerca del límite" o "excede"). La latencia propia no incluye el retardo que el PDC añade para alinear el canal con
  otros.
- **Copiar y plantillas.** Copiar una cadena o aplicar una plantilla que supera el presupuesto también pide confirmar. Capítulo 12.

## Latencia en la vista Cadena

La vista Cadena muestra la latencia acumulada por ruta, el retardo que el PDC añade a cada conexión y la barra de presupuesto
del canal, con las cifras que da el motor. Cada nodo de plugin enseña su latencia y la ruta acumulada. Los cables enseñan
"+x ms" donde el PDC inserta un retardo.

*Pendiente de verificar con interfaz de audio*: la comprobación de esas cifras con la interfaz real. La vista y los cálculos
están implementados; las cifras de una interfaz concreta todavía no se han medido.

## En la tablet

La biblioteca del remoto muestra la misma etiqueta de latencia en cada fila. El filtro, el orden y la confirmación del
presupuesto están, por ahora, sólo en la aplicación de escritorio. Capítulo 15.

Versión del manual: 0.10.0-beta.26