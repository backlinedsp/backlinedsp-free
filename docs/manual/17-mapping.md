# 17. Mapping

*Novedad de la beta.7.*

**Mapping** es el modo de la franja donde está, en una sola tabla, todo lo que dispara algo en BacklineDSP: el Program Change y la
tecla de cada cue, el pánico, y los mandos, botones y pedales MIDI que mueven un parámetro, activan un bypass o silencian un
canal. Se abre con el modo **Mapping** de la franja (el quinto), con la tecla `5` o con "Mapping" en la paleta de comandos.

Antes estas asignaciones estaban repartidas: el Program Change y el pánico en "Ajustes", sección "MIDI", y la tecla en la pantalla
"Cues". Ahora se ven y se editan aquí. "Ajustes", sección "MIDI", conserva sólo el **dispositivo de entrada** y "Buscar
dispositivos", con un botón "Abrir Mapping". La tecla de cada cue se sigue pudiendo asignar en "Cues", con la misma orden.

![La tabla de Mapping, 1366 px, tema oscuro](../versiones/img/0.10.0-beta.8/d-05-tabla-normal-oscuro.png)

## La cabecera

- **Título y recuento**: "8 asignaciones". Cuenta las filas asignadas.
- **"Ajustes › MIDI"**: abre Ajustes en la sección MIDI, para elegir el dispositivo.
- **Dispositivo**: "Conectado: nombre", "No encontrado: nombre", "Sin dispositivo MIDI" o "Sin enlace con el motor". Es el mismo
  indicador que en Ajustes.
- **Último mensaje**: el último mensaje MIDI que llegó al motor, por ejemplo "CC 7 · canal 1 · valor 87". Sirve para comprobar que el
  mando llega y qué número usa antes de asignarlo. El motor lo publica como mucho diez veces por segundo.
- Debajo, **una línea de aviso** cuando hace falta: "Esperando MIDI…" mientras aprende, las instrucciones de la captura de tecla, el
  aviso del modo SHOW o el último error del control externo.

## La tabla

Cada fila es **una fuente** que dispara una acción:

| Columna | Qué dice |
|---|---|
| **Fuente** | Program Change, CC, Nota, Tecla o Remoto. |
| **Detalle** | El mensaje: "PC 5 · canal 1", "CC 7 · cualquier canal", "Nota 36 · canal 10", la tecla ("Ctrl+1") o la dirección OSC. |
| **Acción** | Recuperar cue, Siguiente o Anterior cue, Pánico, Parámetro de plugin, Bypass de plugin o Mute de canal. |
| **Objetivo** | El cue ("2 · Estrofa"), el canal ("2 · Bajo") o el plugin y el parámetro ("1 · Voz › EQ › Ganancia"). |
| **Opciones** | Para un parámetro, el rango ("10 % a 90 %, invertido"). Para bypass y mute, cómo responde: un CC activa desde 64, una nota o un Program Change alterna. |
| **Valor** | El último valor recibido por ese origen (CC o nota). |

Las filas siguen este orden: el pánico; por cada cue, su Program Change y su tecla; el resto de asignaciones en el orden de la
sesión; y las direcciones OSC. Una fila **"Sin asignar"** es un hueco: todavía no tiene nada. Una fila con el objetivo en
naranja apunta a algo que ya no existe (un cue, plugin o canal borrado): quítela o vuelva a aprenderla.

Con ventanas anchas las cinco columnas van en una línea. En una ventana estrecha, o en densidad Táctil, cada fila usa dos líneas:
fuente y detalle arriba; acción, objetivo y opciones debajo. Los botones miden al menos 44 px (56 px en Táctil).

### Aprender, cambiar y quitar

- **Aprender**: la fila espera un mensaje y dice "Esperando MIDI…". Mueva el mando, toque la nota o envíe el Program Change. Tiene
  30 segundos. El botón pasa a **Cancelar**, que lo suelta sin cambiar nada. El mensaje que se usa para aprender no ejecuta la acción.
- Aprender en una fila que **ya tenía** un mensaje lo sustituye: el nuevo reemplaza al anterior.
- **Quitar**: deja la fila sin asignar (o la borra, si era una asignación de mando).
- **Rango**: sólo en las filas de parámetro. Ver más abajo.

Cada cue tiene un solo Program Change propio. El pánico se aprende igual que el resto: una nota actúa mientras la mantiene
(pedal), un CC a partir de 64 lo activa y un Program Change lo alterna (capítulo 5).

### La tecla de un cue

En la fila de tecla, **Asignar** (o **Cambiar**) deja la pantalla esperando una pulsación, con las mismas reglas que en "Cues"
(capítulo 4): `Esc` cancela, `Retroceso` quita la tecla, una tecla reservada se rechaza con el motivo y una que ya usa otro cue
pide confirmar con **Reasignar** o **Cancelar**. En densidad Táctil no hay captura, porque no hay teclado: el botón está atenuado.
Salir del modo cancela la captura.

## Filtrar

- **Filtrar por texto**: busca en todas las columnas, sin distinguir mayúsculas ni tildes. "panico" encuentra "Pánico".
- **Todas, PC, CC, Nota, Tecla, Remoto**: enseña sólo esa fuente. Pulsar la misma ficha otra vez quita el filtro.
- **Sin asignar**: oculta o enseña los huecos. Apagado, la tabla es sólo lo que ya funciona.
- **Selector de canal**: "Todos" y un botón por canal, con su color y un medidor fino de la salida. Elegir un canal enseña sólo las
  asignaciones de ese canal: mute del canal y bypass o parámetros de sus plugins.

![Filtro por CC](../versiones/img/0.10.0-beta.8/d-05-filtro-cc-normal-oscuro.png)

## Añadir una asignación de mando

El botón **Añadir asignación** abre un panel en tres pasos. Para volver al paso anterior use **Atrás**; **Cancelar** cierra el panel.

1. **Qué hace.** Parámetro de plugin, Bypass de plugin, Mute de canal, Recuperar cue, Siguiente cue, Anterior cue o
   Pánico. **Fader de canal** sale atenuado con "En la 1.1": la ganancia de un canal con un fader MIDI llega más adelante y por ahora
   no se envía nada.
2. **Sobre qué.** Según la acción: el cue; el canal; el canal y el plugin; o el canal, el plugin y el parámetro. La lista de
   parámetros tiene un campo de búsqueda, porque un plugin puede tener cientos. Si eligió un canal en el selector de la cabecera, el
   panel empieza por él.
3. **Con qué mensaje.** Dos caminos:
   - **Aprender**: pulse el botón y mueva el mando. Es lo normal.
   - **A mano**: elija el tipo (CC, Nota o Program Change), el canal MIDI (cualquiera, o del 1 al 16) y el número (0 a 127), y pulse
     **Añadir**. Sirve cuando no tiene el mando a mano o ya conoce el número.

   Para un parámetro, el mismo paso pide el **rango**: de qué porcentaje a qué porcentaje se mueve el parámetro, y si va **invertido**.

El panel dice qué falta ("Elige el plugin.", "Escribe el número de CC (0 a 127).") y no deja avanzar hasta tenerlo.

### Rango de un parámetro

Con el mando al mínimo el parámetro vale el porcentaje "de"; al máximo, el porcentaje "a". **Invertido** da la vuelta al mando. Pulse
**Rango** en la fila para cambiarlo después: elija los dos porcentajes y **Aceptar**.

Un rango de "20 % a 80 %" deja los extremos del plugin sin usar: útil para que un fader de volumen nunca llegue a cero.

## Con el modo SHOW activo

La tabla **se ve**, pero no se edita: aprender, añadir, cambiar el rango, asignar tecla y quitar están atenuados y una línea fija lo
dice. Siguen funcionando el pánico, el recall y todas las asignaciones que ya tiene; el último mensaje y el último valor se siguen
actualizando, así que sirve para comprobar un mando durante el show. Prepare las asignaciones antes de activar SHOW (capítulo 5).

![Mapping con el modo SHOW activo](../versiones/img/0.10.0-beta.8/d-05-show-normal-oscuro.png)

## Las direcciones OSC

Si el control OSC está activo, la tabla enseña al final tres filas **Remoto**, de sólo lectura, con las direcciones que el motor
entiende: `/ws/snapshot/recall` (con el número del cue), `/ws/snapshot/step` (+1 o −1) y `/ws/param/<plugin>/<parámetro>`
(valor de 0 a 1). Son informativas: no se aprenden ni se quitan.

## Qué no hace todavía

- El **fader de canal** (la ganancia con un fader MIDI) llega en la 1.1.
- Una asignación de mando no se puede **mover de acción** una vez creada: quítela y añada otra.
- La tablet y el teléfono ven Mapping en sólo lectura en una versión posterior (capítulo 15).

Versión del manual: 0.10.0-beta.26