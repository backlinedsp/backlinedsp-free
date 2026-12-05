#include "backlinedsp/ui/HelpTexts.h"

#include <algorithm>
#include <string>
#include <unordered_map>

namespace backlinedsp::ui::help
{
namespace
{
const juce::Identifier kProperty{"wsHelp"};

// Cada frase se comprobó contra el onClick / la orden que ejecuta el control (WS-154). El modo SHOW
// bloquea el routing y los plugins (invariante 5): sólo se dice «bloqueado en SHOW» donde el código de verdad lo
// bloquea.
const std::vector<Entry>& table()
{
    static const std::vector<Entry> t = {
        // ---- Barra superior
        {"topbar.cue-prev", "Recupera el cue anterior. Mantén pulsado para ver qué cambiaría, sin aplicarlo."},
        {"topbar.cue-next", "Recupera el cue siguiente. Mantén pulsado para ver qué cambiaría, sin aplicarlo."},
        {"topbar.cue-block", "Cue actual y el siguiente. Tócalo para abrir la vista Cues."},
        {"topbar.show",
         "Modo SHOW: bloquea el routing y la carga de plugins para que nada se mueva en directo. Para quitarlo, mantén "
         "pulsado 1 s o toca dos veces."},
        {"topbar.panic",
         "PÁNICO: pone todo en bypass al instante. Para apagarlo, mantén pulsado 1 s. Atajo: Ctrl+Espacio (Cmd+Espacio "
         "en macOS), también con SHOW, en modo ayuda y escribiendo en un campo. No llega si el foco está en la ventana "
         "de un plugin o en un diálogo del sistema: ahí usa este botón o el pedal MIDI."},
        {"topbar.status", "Frecuencia de muestreo, tamaño del búfer y carga de CPU del motor de audio."},
        {"topbar.solo-listen",
         "Hay solos puestos y suenan sólo por la escucha (auriculares): la PA no cambia. Tócalo para quitar todos los "
         "solos."},
        {"topbar.solo-pa",
         "Hay solos puestos y suenan en la PA: el público los oye y los demás canales se callan. Tócalo para quitar "
         "todos los solos. Para oírlos sólo tú, elige una salida de escucha en Canales › Dispositivo."},
        {"notice.solo-cleared",
         "Los solos se quitaron porque cambió la salida de escucha o el dispositivo de audio. Un solo nunca cambia de "
         "destino por sorpresa. «Canales › Dispositivo» abre dónde elegir la escucha."},
        {"mode.reason", "Motivo: cuando algo no se puede (por ejemplo, con el modo SHOW activo) lo dice aquí en una "
                        "línea que se borra "
                        "sola."},
        {"topbar.xruns",
         "Cortes de audio (xruns) y avisos: «N cortes»: veces que el sonido no llegó a tiempo a la tarjeta de sonido; "
         "«M avisos» (campana), en ámbar, lo ocurrido sin que lo pidieras; todo en rojo si algo afecta al sonido. Con "
         "poco sitio: «7 · 3» o un icono. Tócalo para ver los avisos y la causa de cada corte."}, // ---- Franja de
                                                                                                  // modos
        {"mode.rack", "Rack: todos los canales con su fader, mute, solo y la cadena de plugins de cada uno. Tecla 1."},
        {"mode.chain",
         "Cadena: el camino de la señal de un canal, con ramas en paralelo, envíos, key (sidechain) y sumas. Tecla 2."},
        {"mode.cues", "Cues: guarda y recupera el estado de la mesa. Tecla 3."},
        {"mode.channels",
         "Canales: añade, ordena y configura canales y buses. La pestaña Dispositivo elige la interfaz de audio, la "
         "frecuencia y el búfer. Tecla 4."},
        {"mode.mapping", "Mapping: asigna mandos y notas MIDI a parámetros, bypass, mute, cues o al pánico. Tecla 5."},
        {"mode.library", "Biblioteca de plugins: busca y añade plugins al canal. Con el modo SHOW no se abre."},
        {"mode.palette", "Paleta de comandos: busca y lanza cualquier acción por su nombre (Ctrl+K, Cmd+K en macOS)."},
        {"mode.settings", "Ajustes de la aplicación: MIDI, tablet, apariencia, plugins y datos de la sesión."},
        {"mode.help",
         "Ayuda: con «?» activado, pasa el ratón o toca cualquier control para ver qué hace, sin ejecutarlo. Fuera de "
         "este modo no salen burbujas al dejar el ratón quieto. Vuelve a tocar «?» o pulsa Esc para salir."},
        {"mode.counter", "Uso de los límites de la edición Free: canales y plugins en uso frente al máximo."},
        {"mode.latency", "Latencia total de la peor cadena, sumando la de sus plugins."},
        // ---- Rack
        {"rack.channel-chain", "Este canal tiene ramas en paralelo, envíos o key: en el Rack se ve resumido. Tócalo "
                               "para editarlo en la vista Cadena."},
        {"rack.channel-open-panel",
         "El nombre del canal (con una flecha ›) abre la pantalla de plugin del canal, en el último plugin que "
         "tocaste (o el primero). Sin plugins, la abre en estado vacío. Con SHOW abre la pantalla igual; en un canal "
         "vacío, «+ Añadir plugin» sale atenuado y explica que añadir está bloqueado."},
        {"rack.channel-menu",
         "Menú del canal: copiar su cadena a otro canal, guardarla o aplicar una plantilla, y quitar el canal."},
        {"rack.channel-route", "Por dónde sale este canal: «→ Sal 1-2» («n/d» = esa salida no existe en el "
                               "dispositivo). Tócalo y elige en «Va a» otra "
                               "salida (con SHOW, la lista sale atenuada y no cambia nada)."},
        {"rack.channel-sends", "Los envíos de este canal a buses y su nivel: «↗ Reverb −12 · Delay −∞» («↗ 2» si no "
                               "caben). Tócalo para verlos y "
                               "editarlos en la vista Cadena."},
        {"rack.add-plugin", "Añade un plugin al final de este canal desde la biblioteca. Bloqueado con SHOW y en "
                            "canales con ramas en paralelo."},
        {"rack.meter-in",
         "Medidor de entrada del canal, por segmentos: verdes hasta −12 dB, ámbar hasta 0 dBFS y rojos por encima. El "
         "segmento suelto es el pico retenido y el cuadro de arriba se enciende en rojo si hubo clip."},
        {"rack.meter-out",
         "Medidor de salida del canal, por segmentos: verdes hasta −12 dB, ámbar hasta 0 dBFS y rojos por encima. El "
         "segmento suelto es el pico retenido y el cuadro de arriba se enciende en rojo si hubo clip."},
        {"rack.trim",
         "Fader del canal. La cifra de arriba es su valor en dB y la escala de la derecha marca +6, 0, −6, "
         "−12, −24, −48 y −∞ justo donde el fader vale eso. Coge el mando y arrástralo (el carril no lo mueve); la "
         "rueda del ratón lo sube o baja 1 dB; doble toque sobre el mando lo deja en 0 dB."},
        {"rack.mute", "Mute: silencia el canal."},
        {"rack.solo", "Solo: deja sonar sólo este canal (y los que también estén en solo)."},
        {"rack.bypass-chain",
         "Bypass de la cadena: puentea todos los plugins de este canal a la vez. Encendido se ve en ámbar con rayas."},
        {"rack.card",
         "Plugin del canal. Toca el nombre para ver sus parámetros clave (si no caben, abre su pantalla); toca "
         "el dibujo o las iniciales (el tipo de plugin) para abrir su pantalla. Mantén pulsado o clic derecho "
         "para el menú; arrástralo (no con SHOW). Si el ojo no cabe en la tira, la ventana flotante se abre "
         "desde su pantalla."},
        {"rack.card-bypass",
         "ON / BYP: toca para pasar este plugin en bypass (la señal lo salta sin descargarlo: LED hueco, nombre "
         "tachado, "
         "rayado ámbar y «BYP») o para activarlo de nuevo (LED verde y «ON»). «LÍM.» = inactivo por el límite de la "
         "edición."},
        // WS-155: el ojo (Rack y Cadena comparten texto)
        {"plugin.eye",
         "Ojo: abre el editor de este plugin en una ventana flotante, sin salir de esta vista. Vuelve a tocarlo para "
         "cerrarla; en ámbar mientras está abierta. Puedes tener hasta 8 ventanas a la vez."},
        {"plugin.eye-noeditor",
         "Este plugin no tiene editor propio, así que no hay ventana que abrir. Sus parámetros se editan desde la "
         "pantalla del plugin."},
        {"plugin.eye-unavailable",
         "No hay editor que abrir: el plugin falta, no ha terminado de cargar o está inactivo por el límite de la "
         "edición."},
        {"plugin.eye-panic-hidden",
         "Ventana oculta: tapaba PÁNICO, SHOW o los cues y BacklineDSP no pudo apartarla. El plugin sigue procesando. "
         "Toca el ojo (en rojo) para buscarle un sitio libre y mostrarla de nuevo."},
        {"plugin.eye-panic-over",
         "Esta ventana está sobre PÁNICO, SHOW o los cues. Muévela tú, o toca el ojo (en rojo): BacklineDSP la aparta "
         "en "
         "el "
         "acto; si no hay sitio, intenta ocultarla, y no puede si el motor ya tiene 2 ventanas ocultas."},
        {"topbar.panic-hidden",
         "Si una ventana de plugin queda sobre PÁNICO, SHOW o los cues, BacklineDSP lo avisa de forma fija (en la "
         "barra "
         "o, si no cabe, en una franja bajo ella) y trata de apartarla u ocultarla. Toca el aviso (o el ojo en rojo "
         "del plugin) para apartarla o volver a mostrarla."},
        {"rack.more-card", "Plugins que no caben en la tira. Tócala para verlos todos en la vista Cadena."},
        {"rack.mini-more", "Más acciones del plugin abierto."},
        {"rack.mini-open-all", "Abre la pantalla del plugin con todos sus parámetros."},
        {"rack.param",
         "Parámetro clave del plugin. Arrastra para cambiarlo (Mayús = más fino); doble toque lo deja en su valor por "
         "defecto."},
        {"rack.output",
         "Salida del equipo: nivel de cada salida física, con los mismos segmentos que los canales; el número de abajo "
         "es la salida y el de arriba su pico. Tócala para abrir Dispositivo (no con SHOW)."},
        {"rack.bank",
         "Banco de seis tiras: tócalo para verlas. Hay numerados, uno por grupo y «Buses». El punto avisa: verde, hay "
         "señal; rojo, algo satura; hueco, silencio. Una «S» o una «M» dice que hay un solo o un mute en un banco que "
         "no ves. Cambiar de banco no toca el audio y vale con SHOW."},
        {"rack.overview", "Vista general: una ficha por canal con la luz de pico, los medidores de entrada y salida, "
                          "el número, el nombre y "
                          "«M» o «S» si está en mute o en solo. Toca una ficha para ir a su banco."},
        {"rack.overview-tile", "Ficha del canal. La luz roja se queda encendida si el canal saturó, hasta «Borrar "
                               "picos». Tócala para ir al banco "
                               "del canal, con su tira resaltada."},
        {"rack.overview-clear", "Apaga las luces de pico de todas las fichas. No toca el audio y vale con SHOW."},
        {"rack.bank-all", "Vista general: una ficha por canal con su luz de pico y sus medidores de entrada y salida. "
                          "La luz roja se queda "
                          "encendida hasta «Borrar picos»; el punto de este botón avisa si algún canal saturó. Cambiar "
                          "de banco no toca el "
                          "audio y vale con SHOW."},
        {"notice.action", "Botón de este aviso: hace lo que dice (abrir el detalle, ir a donde se arregla, guardar el "
                          "informe, reiniciar el "
                          "motor). Sólo «Reiniciar el motor» toca el audio, y antes pide confirmación."},
        {"notice.close", "Cierra el panel de avisos y cortes (o los detalles de la carga). No descarta ningún aviso ni "
                         "toca el audio."},
        {"notice.copy",
         "Copia al portapapeles el listado de la carga de la sesión, con su fecha, para pegarlo donde haga falta."},
        {"notice.done", "Cierra los detalles de la carga. El resumen sigue en la lista de avisos."},
        {"notice.panel", "Pestaña «Avisos»: lo que ha pasado desde que abriste la sesión, con su hora y, si la tiene, "
                         "su botón. Está en el panel de avisos y cortes, que cuelga bajo la franja de modos; se cierra "
                         "con Esc o tocando fuera. Verla no cambia nada del audio."}, // ---- Cadena
        {"chain.canvas",
         "Lo de dentro del canal: de la Entrada («Ent 2 ▾») a la Salida. Cada plugin es un módulo con ON/BYP, ojo "
         "y "
         "«…» (menú). Toca un nodo para seleccionarlo; toca una salida y luego una entrada para conectarlas. Con «?» "
         "activado, señala un nodo o un cable; sin él, mantenlo pulsado. Fader, «Va a» y envíos: a la derecha."},
        {"chain.node-bypass",
         "ON / BYP del plugin: toca para pasarlo en bypass (la señal lo salta sin descargarlo: LED hueco, nombre "
         "tachado, rayado ámbar y «BYP») o para activarlo de nuevo (LED verde y «ON»). Funciona también con SHOW. "
         "«LÍM.» = inactivo por el límite de la edición."},
        {"chain.prev", "Pasa al canal anterior."},
        {"chain.next", "Pasa al canal siguiente."},
        {"chain.back", "Vuelve al Rack."},
        {"chain.to-linear",
         "Vuelve a cadena lineal este canal con ramas. Sólo aparece cuando sus ramas se pueden reducir a una "
         "cadena (sin ramas, envíos ni sidechain). Bloqueado con SHOW."},
        {"chain.zoom-out", "Aleja el lienzo."},
        {"chain.zoom-in", "Acerca el lienzo."},
        {"chain.fit", "Ajusta toda la cadena a la pantalla."},
        {"chain.thumbs",
         "Miniaturas: cada plugin crece y enseña la captura de su editor, tal como se vio la última vez que estuvo "
         "abierto (no es una imagen en vivo). Un plugin que nunca se abrió enseña su dibujo de familia. En la vista "
         "general no se ven."},
        {"chain.help", "Qué es cada nodo de la cadena (entrada, plugin, unión ⊕, salida) y qué hay en la columna "
                       "de la derecha."},
        {"chain.remove-channel", "Quita este canal o bus. Con SHOW está bloqueado."},
        {"chain.add-plugin", "Añade un plugin a la cadena: abre la biblioteca para elegirlo. Bloqueado con SHOW."},
        {"chain.column",
         "Salida y envíos del canal: por dónde sale («Va a»), su fader (el mismo que el del Rack), un envío a cada bus "
         "(sube el fader de una fila para crearlo) y las keys que manda. Con muchos buses, la lista se desplaza."},
        {"chain.col-route", "Por dónde sale este canal: una salida de la interfaz («Sal 1-2») o un grupo («6 "
                            "Batería»). Toca y elige otra; «no disponible» = esa salida no existe en el dispositivo. "
                            "Con SHOW la lista sale atenuada y no cambia nada."},
        {"chain.route-group",
         "Hace que este canal salga por el grupo, como un subgrupo de mesa: su señal pasa por el fader y los plugins "
         "del grupo. Para volver, elige una salida de la interfaz. Bloqueado con SHOW."},
        {"chain.route-group-off",
         "Este grupo no se puede elegir ahora: cerraría un bucle (el grupo ya llega a este canal) o el modo SHOW "
         "bloquea el routing. Tócalo para ver el motivo."},
        {"chain.route-new-group",
         "Crea un grupo nuevo con la salida de este canal y hace que el canal salga por él. Pide el nombre. Luego "
         "otros canales pueden elegirlo en «Va a». Bloqueado con SHOW."},
        {"chain.col-fader",
         "Fader del canal: el mismo nivel que el del Rack. Coge el mando y arrástralo (tocar el carril no lo mueve); "
         "la "
         "rueda del ratón lo sube o baja 1 dB. Toca el valor para escribirlo. Vale también con SHOW."},
        {"chain.col-fader-value", "Valor del fader en dB. Toca para escribir un nivel («−12», «0», «−∞») y acepta."},
        {"chain.col-send-fader",
         "Nivel del envío a este bus: coge el mando y arrástralo (tocar el carril no lo mueve); la rueda del ratón lo "
         "sube o baja 1 dB. Una fila a −∞ aún no tiene envío: arrastra el mando y suéltalo para crearlo con ese nivel. "
         "Con SHOW sólo mueve los envíos que ya existen."},
        {"chain.col-send-value",
         "Nivel del envío en dB. Toca para escribirlo («−12», «−∞»); en una fila sin envío, aceptar lo crea con ese "
         "nivel."},
        {"chain.col-send-tap",
         "Post/Pre: con la toma de siempre (el final del canal), Post sale después del fader del canal y Pre antes. "
         "Con una toma elegida en «⋯», Post sigue el fader, el mute y el solo del canal y Pre lo deja independiente. "
         "Bloqueado con SHOW; sin envío, primero sube el fader de la fila."},
        {"chain.col-send-more",
         "Toma del envío: de dónde sale la señal del propio canal. Final del canal (la de siempre), después de una "
         "unión o de un plugin de la cadena, o la entrada (señal seca). Con SHOW se ve pero no cambia."},
        {"chain.col-send-mute",
         "M: silencia o reactiva este envío sin quitarlo. Vale también con SHOW. Sin envío, primero sube el fader de "
         "la fila."},
        {"chain.col-send-open", "Abre la Cadena de este bus: sus plugins, su fader y su salida."},
        {"chain.col-send-remove", "Quita este envío: la fila vuelve a −∞. Bloqueado con SHOW."},
        {"chain.col-key-remove",
         "Quita esta key: el plugin deja de recibir la señal de este canal. Bloqueado con SHOW."},
        {"chain.add-effect-bus",
         "Crea un bus de efecto nuevo (una reverb compartida, por ejemplo): se abre la biblioteca y, al tocar un "
         "plugin, "
         "se crean el bus, el plugin y el envío de este canal de una vez. La fila nueva sale a −∞: súbela para "
         "enviarle. Bloqueado con SHOW."},
        {"chain.receives",
         "Quién le manda a este bus: una fila por canal, con su fader, M y Post/Pre. Una fila a −∞ aún no tiene envío: "
         "al soltar su fader se crea. Toca fuera o «Cerrar» para volver."},
        {"chain.receives-close", "Cierra la lista de canales que mandan a este bus."},
        {"chain.recv-send-open", "Abre la Cadena de este canal: sus plugins, su fader y su salida."},
        {"chain.side-open", "Abre la pantalla de este plugin."},
        {"chain.side-connect",
         "Empieza un cable desde la salida de este nodo; después toca la entrada de destino. Bloqueado con SHOW."},
        {"chain.side-options",
         "Opciones del nodo: bypass, añadir una rama en paralelo o un plugin detrás, o quitarlo."},
        {"chain.side-edge-remove",
         "Quita el cable seleccionado. Los cables fijos los pone siempre el motor; con SHOW está bloqueado."},
        {"chain.node-parallel",
         "Pone otro plugin en paralelo con este: los dos reciben la misma señal y se juntan solos en un punto ⊕ más "
         "adelante. Abre la biblioteca para elegirlo. Bloqueado con SHOW."},
        {"chain.node-after",
         "Pone otro plugin justo detrás de este, en serie. Abre la biblioteca para elegirlo. Bloqueado con SHOW."},
        {"chain.node-key",
         "Key (sidechain) de este plugin: de qué canal toma la señal que vigila, p. ej. el bombo para un compresor. "
         "Toca y elige «Key desde: 3 Bombo»; «—» la quita. Por debajo es un envío del canal elegido, antes del fader y "
         "a 0 dB. Bloqueado con SHOW."},
        {"chain.node-patch",
         "Entrada del canal: de qué entrada de la interfaz toma el sonido («Ent 2»). Toca y elige otra, un par "
         "estéreo o «Sin entrada». Si cambia de mono a estéreo, avisa de que los plugins se reiniciarán. Bloqueado con "
         "SHOW."},
        {"chain.key-port",
         "Entrada key (sidechain) del plugin. Sin conexión a medias, tócala para elegir de qué canal viene («Key "
         "desde…»); con una salida armada, conecta ese cable aquí. Bloqueado con SHOW."},
        {"chain.key-option",
         "Pone este canal como la key del plugin: crea un envío suyo a la key, antes del fader y a 0 dB, y quita el "
         "anterior. «—» quita la key."},
        {"chain.key-option-off",
         "Este canal no puede dar la key ahora: cerraría un bucle, la key llega por un cable de la Cadena o el modo "
         "SHOW bloquea el routing. Tócalo para ver el motivo."},
        {"chain.choice-option", "Elige esta opción: el texto dice lo que hace."},
        {"chain.tap-option",
         "Toma del envío: el envío sale de ese punto de la cadena del propio canal. No cambia el audio del canal."},
        {"chain.choice-option-off", "Opción no disponible ahora (SHOW o un límite la bloquean)."},
        {"chain.choice-cancel", "Cierra la lista sin elegir nada."},
        {"chain.help-close", "Cierra la ayuda de la cadena."},
        // ---- Cues
        {"cues.save", "Guarda el estado actual de la mesa como un cue nuevo."},
        {"cues.rename", "Cambia el nombre del cue seleccionado."},
        {"cues.rename-ok", "Acepta el nuevo nombre."},
        {"cues.rename-cancel", "Descarta el cambio de nombre."},
        {"cues.rename-editor", "Escribe el nombre del cue. Intro acepta y Esc cancela."},
        {"cues.prev", "Recupera el cue anterior: se aplica de inmediato."},
        {"cues.next", "Recupera el cue siguiente: se aplica de inmediato."},
        {"cues.recall", "Aplica el cue seleccionado a la mesa. El botón dice cuántos cambios traerá."},
        {"cues.update", "Sobrescribe el cue seleccionado con el estado actual de la mesa. Bloqueado con SHOW."},
        {"cues.delete", "Borra el cue seleccionado: mantén pulsado 1 s. Bloqueado con SHOW."},
        {"cues.colour", "Color del cue: sólo sirve para reconocerlo en la lista."},
        {"cues.no-colour", "Quita el color del cue seleccionado."},
        {"cues.channel", "Canal MIDI del Program Change que dispara este cue."},
        {"cues.program", "Número de programa (0 a 127) del Program Change que dispara este cue."},
        {"cues.assign", "Asigna ese Program Change al cue: al recibirlo, la mesa recupera el cue."},
        {"cues.clear", "Quita el Program Change del cue."},
        {"cues.show-all", "Despliega u oculta el detalle de los cambios que traería el cue."},
        {"cues.triggers", "Muestra u oculta los disparadores del cue: Program Change y tecla."},
        {"cues.key",
         "Tecla que dispara el cue: púlsalo y luego la tecla. Hace falta un teclado físico; bloqueado con SHOW."},
        {"cues.key-clear", "Quita la tecla de disparo del cue. Bloqueado con SHOW."},
        {"cues.key-reassign", "Quita esa tecla al otro cue y se la asigna a este."},
        {"cues.key-cancel", "Deja la tecla como estaba."},
        {"cues.row", "Cue de la lista. Tócalo para seleccionarlo; el botón ▶ lo aplica."},
        {"cues.row-recall", "Aplica este cue a la mesa."},
        // ---- Canales
        {"channels.row", "Canal o bus de la lista. Tócalo para configurarlo en la ficha de la derecha."},
        {"channels.tab-channels", "Lista de canales y buses y su ficha."},
        {"channels.tab-device", "Dispositivo de audio: interfaz, frecuencia, búfer, latencia y diagnóstico."},
        {"channels.add-channel", "Añade un canal nuevo. Bloqueado con SHOW y al llegar al límite de la edición."},
        {"channels.add-bus", "Añade un bus nuevo. Bloqueado con SHOW."},
        {"channels.rename", "Cambia el nombre del canal seleccionado."},
        {"channels.colour", "Color del canal en el Rack y en las listas."},
        {"channels.colour-custom", "Elige otro color escribiendo su código #RRGGBB."},
        {"channels.trim-down", "Baja el fader del canal 0,5 dB."},
        {"channels.trim-up", "Sube el fader del canal 0,5 dB."},
        {"channels.trim-reset", "Deja el fader del canal en 0 dB."},
        {"channels.mute", "Mute: silencia el canal."},
        {"channels.solo", "Solo: deja sonar sólo este canal (y los que también estén en solo)."},
        {"channels.input", "Entradas físicas del canal. Abre un menú para elegirlas. Bloqueado con SHOW."},
        {"channels.output",
         "Por dónde sale el canal: salidas físicas o un grupo (también puedes crear uno nuevo). Abre un menú para "
         "elegir. Bloqueado con SHOW."},
        {"channels.open-chain", "Abre este canal en la vista Cadena para editar sus envíos."},
        {"channels.move-up", "Sube el canal un puesto en el orden del Rack. Bloqueado con SHOW."},
        {"channels.move-down", "Baja el canal un puesto en el orden del Rack. Bloqueado con SHOW."},
        {"channels.remove", "Quita el canal o bus seleccionado. Bloqueado con SHOW."},
        // ---- Dispositivo
        {"io.back", "Vuelve al Rack."},
        {"io.device-row", "Dispositivo de audio. Tócalo para usarlo. Bloqueado con SHOW."},
        {"io.backend", "Tipo de controlador de audio (por ejemplo WASAPI o ASIO): enseña sus dispositivos; no cambia "
                       "el que está en uso."},
        {"io.rescan", "Busca de nuevo los dispositivos de este tipo. Bloqueado con SHOW."},
        {"io.detail", "Pide a cada dispositivo del tipo su detalle: canales, frecuencias y búfer. Bloqueado con SHOW."},
        {"io.rate", "Frecuencia de muestreo del dispositivo. Bloqueado con SHOW."},
        {"io.buffer",
         "Tamaño del búfer en muestras. Más grande da más margen contra cortes de audio pero más latencia. Bloqueado "
         "con SHOW."},
        {"io.budget",
         "Presupuesto de latencia por canal: al añadir un plugin que lo supere, la aplicación pide confirmación. "
         "Bloqueado con SHOW."},
        {"io.xruns", "Cortes de audio: las veces que el sonido no llegó a tiempo a la tarjeta de sonido, desde que se "
                     "abrió el audio o desde la última vez que lo pusiste a cero. Es el número del indicador de la "
                     "barra superior, donde puedes ver la causa de cada uno."},
        {"io.reset", "Pone a cero el contador de cortes de audio para medir a partir de ahora. No borra el "
                     "historial. Vale también con SHOW."},
        {"io.loopback",
         "Mide la latencia real: emite una señal por una salida y la escucha por una entrada unidas con un cable. "
         "Bloqueado con SHOW."},
        {"io.cancel-loopback", "Cancela la medida de latencia."},
        {"io.export", "Guarda un informe de diagnóstico con el estado del equipo y del audio, para revisarlo o "
                      "enviarlo si hay cortes."},
        {"io.export-as", "Guarda el informe de diagnóstico en la carpeta que elijas."},
        // ---- WS-252 (c): bus de escucha (por dónde suenan los solos)
        {"io.listen", "Escucha (auriculares): por dónde suenan los solos. Con unas salidas elegidas, un solo se oye "
                      "sólo por ellas y "
                      "la PA no cambia. Sin escucha, el solo se oye en la PA y la barra lo avisa en rojo."},
        {"io.listen-output",
         "Salidas del dispositivo por las que suena la escucha: un par o una sola salida, entre las que ningún canal "
         "usa. «Sin escucha» la quita. Con SHOW no se cambia."},
        {"io.listen-point",
         "PFL: oyes el canal antes de su fader, aunque esté bajado. AFL: lo oyes después de su fader y su mute. Vale "
         "para toda la sesión y funciona también con SHOW."},
        {"io.listen-level",
         "Nivel de la escucha, hasta +6 dB. Coge el tirador y arrástralo (tocar la pista no lo mueve); la rueda del "
         "ratón lo sube o baja 1 dB; doble toque sobre el tirador lo deja en −10 dB. La franja de debajo mide lo que "
         "sale por la escucha. Funciona también con SHOW."},
        {"io.patch-in",
         "Entradas físicas a canales: cada casilla conecta o desconecta una entrada con un canal. Bloqueado "
         "con SHOW."},
        {"io.patch-out",
         "Canales a salidas físicas: cada casilla conecta o desconecta un canal con una salida. Bloqueado con "
         "SHOW."},
        // ---- Mapping
        {"mapping.filter", "Filtra la tabla por texto, sin distinguir mayúsculas ni tildes. Esc lo borra."},
        {"mapping.all-sources", "Quita el filtro de fuente y muestra todas las asignaciones."},
        {"mapping.source-chip",
         "Muestra sólo las asignaciones de esta fuente. Vuelve a tocarla para quitar el filtro."},
        {"mapping.unassigned", "Muestra u oculta las filas todavía sin asignar."},
        {"mapping.settings-link", "Abre Ajustes en MIDI, para elegir el dispositivo de entrada."},
        {"mapping.channel-select", "Filtra la tabla por canal."},
        {"mapping.source-select", "Filtra la tabla por fuente: PC, CC, nota, tecla o remoto."},
        {"mapping.add",
         "Añade una asignación: un mando MIDI para un parámetro, bypass, mute, cue o pánico. Bloqueado con SHOW."},
        {"mapping.cancel-learn", "Cancela el aprendizaje en curso."},
        {"mapping.reassign", "Quita la tecla al otro cue y se la asigna a este."},
        {"mapping.reassign-cancel", "Deja la tecla como estaba."},
        {"mapping.row-learn",
         "Aprender: mueve un mando o toca una nota y se asigna a esta fila (en las teclas, pulsa la tecla). Bloqueado "
         "con SHOW."},
        {"mapping.row-remove", "Quita la asignación de esta fila. Bloqueado con SHOW."},
        {"mapping.row-range", "Ajusta el rango del parámetro y si el mando va invertido. Bloqueado con SHOW."},
        {"mapping.range-from", "Valor del parámetro con el mando al mínimo, en %."},
        {"mapping.range-to", "Valor del parámetro con el mando al máximo, en %."},
        {"mapping.range-inverted", "Invertido: con el mando al máximo, el parámetro toma el valor «de»."},
        {"mapping.range-accept", "Guarda el rango."},
        {"mapping.range-cancel", "Cierra sin cambiar el rango."},
        {"mapping.add-back", "Vuelve al paso anterior."},
        {"mapping.add-cancel", "Cierra sin añadir nada."},
        {"mapping.add-search", "Busca el parámetro por nombre."},
        {"mapping.add-action", "Qué hará la asignación. Elige una."},
        {"mapping.add-target", "Elige este destino para la asignación."},
        {"mapping.add-midi-channel", "Canal MIDI del mensaje; 0 acepta cualquier canal."},
        {"mapping.add-number", "Número del mensaje MIDI, de 0 a 127."},
        {"mapping.add-kind-cc", "Mensaje CC: un mando o un fader."},
        {"mapping.add-kind-note", "Mensaje de nota: un botón o un pedal."},
        {"mapping.add-kind-pc", "Mensaje Program Change."},
        {"mapping.add-learn", "Aprender: mueve el mando o toca la nota y se rellena solo."},
        {"mapping.add-manual", "Añade la asignación con el mensaje escrito a mano."},
        // ---- Pantalla de plugin
        {"plugin.back", "Vuelve al Rack (o a la vista desde la que abriste el plugin)."},
        {"plugin.previous", "Pasa al slot anterior; puede ser de otro canal."},
        {"plugin.next", "Pasa al slot siguiente; puede ser de otro canal."},
        {"plugin.bypass", "Bypass de este plugin: la señal lo salta sin descargarlo."},
        {"plugin.editor", "Reintenta abrir el editor del plugin en el hueco de esta pantalla."},
        {"plugin.params", "Parámetros: abre la lista genérica de parámetros sobre el editor."},
        {"plugin.float",
         "Flotante: el editor pasa a una ventana propia que se queda abierta. Con la ventana ya abierta, la devuelve "
         "al hueco."},
        {"plugin.close-all", "Cierra todas las ventanas flotantes de plugins."},
        {"plugin.more", "Más acciones: lo que no cabe en la fila."},
        {"plugin.reset-keys", "Restablece los parámetros clave de este plugin a los de por defecto."},
        {"plugin.listen", "Escuchar sin plugin: pulsa para encender o apagar; mantén para escuchar sólo mientras "
                          "aprietas. Oyes la señal "
                          "sin este plugin. Se apaga sola al volver, cambiar de plugin o canal, o perder la conexión."},
        {"plugin.ab-a", "Estado A del plugin. Tócalo para pasar a él."},
        {"plugin.ab-b", "Estado B del plugin. Tócalo para pasar a él."},
        {"plugin.copy-ab", "Copia el estado A sobre el B."},
        {"plugin.open-all", "Abre o cierra todos los grupos de parámetros."},
        {"plugin.clear-search", "Borra la búsqueda de parámetros."},
        {"plugin.search", "Busca un parámetro por nombre."},
        {"plugin.add-first",
         "Abre la biblioteca para elegir el primer plugin de este canal. Al elegirlo se carga aquí y se abre su "
         "pantalla. Con SHOW activo no se pueden añadir plugins."},
        {"plugin.dock-back", "Cierra la ventana flotante y devuelve el editor al hueco de esta pantalla."},
        {"panel.chain-column",
         "La cadena de este canal en tarjetas, en orden de proceso. Toca una tarjeta para pasar a ese plugin; su "
         "editor se oculta (no se cierra) y se abre el del elegido. «‹» la pliega a una franja de iniciales."},
        {"panel.chain-fold-auto",
         "La cadena se plegó sola porque el editor no cabe a tamaño real. Tócala para desplegarla: mientras sigas con "
         "este plugin el editor se verá reducido. Al cambiar de plugin vuelve a decidir sola."},
        {"panel.channel-fold",
         "Pliega o despliega la columna del canal. Plegada deja sólo el medidor de salida y «M»: el fader NO está a "
         "mano hasta que la reabras con el botón «‹» de arriba de la franja. Lo que plegues a mano se recuerda."},
        {"panel.channel-fold-auto",
         "La columna del canal se plegó sola porque el editor no cabe a tamaño real; mientras está plegada el fader no "
         "está a mano. Tócala («‹») para reabrirla: mientras sigas con este plugin el editor se verá reducido."},
        {"panel.fader-edge",
         "Ensancha las columnas de fader. Arrástralo (o usa las flechas) y se quedan en el tamaño más cercano de "
         "tres; las dos columnas cambian a la vez. Doble toque: tamaño de serie. Se recuerda por densidad."},
        {"panel.input-listen",
         "Escuchar entrada: pulsa para encender o apagar; mantén para escuchar sólo mientras aprietas. Oyes este canal "
         "sin "
         "su cadena (la entrada con su ganancia) por la PA; cambian también los envíos y las keys. Se apaga sola al "
         "volver, cambiar de canal o perder la conexión. Si otro cliente lo mantiene, se ve encendido."},
        {"panel.input-strip",
         "Ganancia de entrada de la cadena, de −24 a +12 dB: lo que llega al primer plugin. A su lado, el medidor de "
         "entrada, ya con la ganancia aplicada. Se pliega junto con la cadena (la flecha «‹»). No cambia con el cue y "
         "vale con el modo SHOW."},
        {"panel.input-strip-value",
         "Valor de la ganancia de entrada. Toca para escribirlo («6», «+6,5», «-2.5») y acepta con Intro; Esc lo "
         "cancela."},
        {"panel.input-strip-fader",
         "Fader de la ganancia de entrada, de −24 a +12 dB, con sus números junto al carril "
         "y el 0 dB marcado. Coge el mando y arrástralo; la rueda "
         "lo mueve 1 dB; doble toque sobre el mando, o teclear 0, la deja en 0. Cada décima distinta manda una orden."},
        {"panel.input-strip-meter",
         "Nivel de entrada del canal después de la ganancia de entrada. Si el motor no lo mide, queda en silencio."},
        {"chain.node-gain-line",
         "Ganancia de entrada del canal (sólo lectura): se aplica antes del primer plugin. Se cambia en la fila "
         "«Ganancia de entrada» de la columna derecha; tócala para ir a ella."},
        {"chain.node-route",
         "SALIDA: por dónde sale la señal tras la cadena (físicas y grupos). Toca para elegir otra; con el "
         "modo SHOW la lista se ve atenuada y dice por qué no se puede cambiar. En la cabecera, la latencia del canal "
         "(estimada o del motor). "
         "La "
         "ganancia de entrada se cambia en la columna de la derecha."},
        {"chain.col-gain",
         "Ganancia de entrada de la cadena, de −24 a +12 dB: lo que llega al primer plugin y a las tomas de envío "
         "«desde la entrada». Coge el mando y arrástralo (tocar el carril no lo mueve); la rueda del ratón lo sube o "
         "baja "
         "1 dB. Toca el valor para escribirlo. Vale con el modo SHOW."},
        {"chain.col-gain-value",
         "Valor de la ganancia de entrada en dB. Toca para escribirlo («6», «+6,5», «-2.5») y acepta."},
        {"panel.chain-card",
         "Un plugin de la cadena: nombre, miniatura de su editor (o el dibujo de su tipo) y su nivel de salida. "
         "Toca la tarjeta para pasar a ese plugin; el que estás editando lleva borde y barra de color."},
        {"panel.chain-card-bypass",
         "ON/BYP de este plugin: pone o quita su bypass sin salir de la pantalla. Con bypass la tarjeta se ve "
         "rayada y el nombre tachado. Sigue vivo con el modo SHOW."},
        {"panel.chain-fold",
         "Pliega o despliega la columna de la cadena. Plegada deja una franja de iniciales y el editor gana sitio. "
         "Lo que plegues a mano se recuerda; si se plegó sola, el punto de color lo indica."},
        {"panel.chain-rail",
         "Plugin de la cadena, en la franja plegada: tócalo para pasar a él. El que editas lleva borde de color; en "
         "bypass se ve atenuado y tachado."},
        {"panel.chain-add",
         "Añade un plugin detrás del activo desde la biblioteca. Con el modo SHOW está bloqueado: al tocarlo sólo "
         "dice el motivo."},
        {"panel.channel-column",
         "El canal de este plugin: niveles de entrada y salida, fader y mute. Es el mismo del Rack y de la Cadena: lo "
         "que muevas aquí cambia allí."},
        {"panel.channel-meters",
         "Niveles del canal: a la izquierda la entrada (las entradas físicas del patch; si el motor publica la "
         "ganancia de entrada, ese medidor está en la franja «ENTRADA», a la izquierda de la cadena), a la derecha la "
         "salida, después del fader. Un bus no tiene entrada física: su medidor de entrada sale atenuado con «—»."},
        {"panel.channel-fader",
         "Fader del canal, el mismo del Rack. La cifra de arriba es su valor en dB y la escala (+6, 0, −6 … −∞) va "
         "junto al carril. Coge el mando y arrástralo (el carril no lo mueve); la rueda del ratón lo sube o baja 1 dB; "
         "doble toque "
         "sobre el mando lo deja en 0 dB. Sigue vivo con el modo SHOW."},
        {"panel.channel-mute", "Mute del canal, el mismo del Rack: silencia el canal. Sigue vivo con el modo SHOW."},
        {"plugin.tab", "Plugin de la cadena de este canal. Tócalo para pasar a él."},
        {"plugin.channel-tab", "Canal. Tócalo para ver la cadena de plugins de ese canal."},
        {"plugin.tab-more", "Pestañas que no caben. Tócalo para elegir una de la lista."},
        {"plugin.tab-add", "Añade un plugin detrás del activo desde la biblioteca. Bloqueado con SHOW."},
        {"plugin.param",
         "Parámetro: arrastra o toca el carril para cambiarlo; doble toque lo deja en su valor por defecto; toca el "
         "valor para escribirlo. La estrella lo marca como clave y sale en el Rack."},
        {"plugin.section-key", "Parámetros clave de este plugin: son los que salen en el Rack."},
        {"plugin.section-group", "Grupo de parámetros. Tócalo para abrirlo o cerrarlo."},
        // ---- Biblioteca de plugins
        {"library.close", "Cierra la biblioteca."},
        {"library.search", "Busca plugins por nombre o descripción."},
        {"library.clear-search", "Borra la búsqueda."},
        {"library.filters", "Muestra u oculta todos los filtros."},
        {"library.clear-filters", "Quita todos los filtros."},
        {"library.tab-plugins", "Lista de plugins instalados."},
        {"library.tab-failed", "Archivos que fallaron al escanearse, y por qué."},
        {"library.tab-templates", "Plantillas de canal guardadas."},
        {"library.collection", "Filtra por colección de plugins."},
        {"library.preview-collection", "Añade o quita el plugin seleccionado de una colección."},
        {"library.choose", "Carga el plugin seleccionado en el canal y cierra la biblioteca."},
        {"library.choose-stay", "Añade el plugin seleccionado y deja la biblioteca abierta para seguir eligiendo."},
        {"library.cancel-insert", "No añade el plugin: supera el presupuesto de latencia."},
        {"library.add-to-channel", "Añade el plugin seleccionado a ese canal."},
        {"library.scan", "Escanea sólo los plugins nuevos."},
        {"library.scan-all", "Vuelve a escanear todos los plugins."},
        {"library.cancel-scan", "Cancela el escaneo en curso."},
        {"library.folders", "Carpetas donde se buscan plugins: añadir discos y carpetas."},
        {"library.card",
         "Plugin de la lista. Tócalo para seleccionarlo, la estrella lo marca como favorito, y arrástralo a un "
         "canal para añadirlo (no con SHOW)."},
        {"library.chip-format", "Muestra sólo los plugins de este formato."},
        {"library.chip-vendor", "Muestra sólo los plugins de este fabricante."},
        {"library.chip-category", "Muestra sólo los plugins de esta categoría."},
        {"library.chip-favorites", "Muestra sólo los favoritos."},
        {"library.chip-recent", "Muestra sólo los usados hace poco."},
        {"library.chip-latency",
         "Muestra sólo los plugins con esa latencia o menos; los que no se midieron quedan fuera."},
        {"library.chip-sort", "Ordena la lista por nombre o por latencia."},
        {"library.template-apply", "Aplica la plantilla a ese canal. Bloqueado con SHOW."},
        // ---- Panel de cortes de audio (WS-153 c)
        {"cortes.panel",
         "Panel de avisos y cortes de audio, con dos pestañas: «Avisos» (lo ocurrido en la sesión) e «Historial de "
         "cortes» (cuántos hay, por qué se producen y qué probar primero). Se cierra con Esc o tocando fuera."},
        {"cortes.avisos", "Pestaña «Avisos»: lo que ha pasado desde que abriste la sesión, con su hora y su botón."},
        {"cortes.cerrar", "Cierra el panel de avisos y cortes. También con Esc o tocando fuera de él."},
        {"cortes.reset",
         "Pone el contador a cero para medir a partir de ahora. No borra el historial. Funciona también con SHOW "
         "activo."},
        {"cortes.desde", "Desde cuándo cuenta el contador: la apertura del audio, la última vez que lo pusiste a cero "
                         "o la vuelta de la "
                         "tarjeta."},
        {"cortes.causa.overload",
         "Cortes porque el equipo tardó más en procesar un bloque de audio que lo que dura ese bloque."},
        {"cortes.causa.late",
         "Cortes porque el sistema llamó a BacklineDSP más tarde de lo debido. Suele deberse a otro "
         "programa, a un driver "
         "o al ahorro de energía."},
        {"cortes.causa.driver", "Cortes que avisó la propia tarjeta de sonido o su driver."},
        {"cortes.startup",
         "Cortes de los 2 primeros segundos tras abrir el audio. Son normales y no se suman al total."},
        {"cortes.interrupciones",
         "Parones de más de 1 segundo del equipo (suspensión, bloqueo). No se suman al total."},
        {"cortes.ultimo", "El último corte: hace cuánto, de qué tipo y cuántos milisegundos duró."},
        {"cortes.consejo", "Qué probar primero según la causa más frecuente y el tipo de dispositivo que usas."},
        {"cortes.historial",
         "Lista de cortes y de cambios del dispositivo, con su hora. Toca uno para ver el detalle."},
        {"cortes.filtro", "Elige qué sucesos ver: los de la medida actual, solo los cortes o todo."},
        {"cortes.exportar",
         "Guarda un informe de texto con el estado del audio y el historial, para enseñarlo a quien te ayude."},
        {"cortes.copiar", "Copia al portapapeles un resumen de los cortes."},
        {"cortes.irdispositivo", "Abre Canales › Dispositivo, donde se elige la interfaz, la frecuencia y el búfer."},
        // ---- Pestañas del panel de cortes (los textos de «Procesos» son de la edición de pago)
        {"cortes.pestana",
         "Pestaña «Historial de cortes»: cuántos cortes hay, su causa, el historial y qué probar primero."},
        // ---- Descripciones de sección
        {"rack.channel-header",
         "Un canal del Rack: arriba su cabecera (el número en un bloque del color del canal, su nombre y su entrada y "
         "tipo); debajo, sus plugins, medidores, fader, mute, solo y bypass."},
        {"rack.plugin-zone",
         "Plugins de este canal, en el orden en que suena la señal. Toca uno para abrirlo; arrastra para reordenar."},
        {"chain.inspector", "Inspector de la Cadena: muestra y edita lo que has seleccionado en el lienzo (un plugin, "
                            "una unión, la salida o un cable)."},
        {"cues.list",
         "Lista de cues: cada fila es un estado guardado de la mesa. Toca una para seleccionarla y ▶ para aplicarla."},
        {"mapping.table", "Tabla de Mapping: cada fila es algo que se puede disparar (parámetro, bypass, mute, cue, "
                          "pánico, tecla) y el mando o mensaje MIDI asignado."},
        {"io.panel",
         "Panel de Dispositivo: interfaz de audio en uso, frecuencia, búfer, latencia, diagnóstico (cortes de audio) "
         "y el patch de entradas y salidas."},
        {"stepper.minus10", "Baja el valor de 10 en 10."},
        {"stepper.minus1", "Baja el valor de 1 en 1."},
        {"stepper.plus1", "Sube el valor de 1 en 1."},
        {"stepper.plus10", "Sube el valor de 10 en 10."},
        // ---- Texto
        {"entry.name", "Escribe el nombre. Intro acepta y Esc cancela."},
        {"entry.description", "Descripción opcional. Intro acepta y Esc cancela."},
        {"entry.confirm", "Acepta lo escrito."},
        {"entry.cancel", "Cierra sin cambiar nada."},
        // ---- WS-160: Ajustes, paleta de comandos, emparejado del remoto, diálogo de cierre y franja de conexión
        {"settings.close", "Cierra Ajustes y vuelve a la vista que había debajo. También con Esc."},
        {"settings.section-midi", "MIDI: elige la entrada MIDI y busca dispositivos nuevos."},
        {"settings.section-tablet", "Tablet: estado de la red local para las tablets y acceso al emparejado."},
        {"settings.section-appearance",
         "Apariencia: densidad, tema, tamaño del texto, miniaturas, movimiento y barra de modos."},
        {"settings.section-plugins", "Plugins: carpetas donde buscar plugins, colecciones y plantillas de canal."},
        {"settings.section-data",
         "Datos y sesión: carpeta de datos, sesión actual, versiones, licencias e informe de diagnóstico."},
        {"settings.midi-none",
         "Deja de escuchar cualquier entrada MIDI. Bloqueado con SHOW y sin enlace con el motor."},
        {"settings.midi-device", "Escucha esta entrada MIDI para los cues, el pánico y los mandos asignados. El que "
                                 "pone «en uso» es el activo. "
                                 "Bloqueado con SHOW y sin enlace con el motor."},
        {"settings.midi-refresh",
         "Vuelve a buscar los dispositivos MIDI conectados. Funciona también con SHOW; necesita enlace con el motor."},
        {"settings.midi-mapping",
         "Abre el modo Mapping, donde se asignan el Program Change de cada cue, el pánico, las teclas y los mandos. "
         "Cierra Ajustes."},
        {"settings.tablet-pairing",
         "Abre el panel de emparejado, donde se abre o cierra la red local y se ve el código QR para la tablet. "
         "Este botón sólo abre el panel; necesita enlace con el motor."},
        {"settings.density-compact", "Densidad Compacto: controles de 32 px, pensados para ratón. Bloqueado con SHOW."},
        {"settings.density-normal", "Densidad Normal: controles de 44 px. Bloqueado con SHOW."},
        {"settings.density-touch", "Densidad Táctil: controles de 56 px, para pantallas táctiles. Bloqueado con SHOW."},
        {"settings.theme-estudio", "Tema Estudio: negro neutro con acento cian. Bloqueado con SHOW."},
        {"settings.theme-escenario",
         "Tema Escenario: alto contraste para poca luz y pantalla táctil. Bloqueado con SHOW."},
        {"settings.theme-consola",
         "Tema Consola (v2), el antiguo: grafito cálido con acento bermellón. Bloqueado con SHOW."},
        {"settings.theme-dark",
         "Tema Clásico oscuro, el de por defecto en una instalación nueva: carbón neutro y color sólo para el estado. "
         "Bloqueado con SHOW."},
        {"settings.theme-light", "Tema Clásico claro, con el aspecto nuevo (rediseño). Bloqueado con SHOW."},
        {"settings.scale-normal", "Texto Normal: tamaño de letra base, sin cambiar los controles. Bloqueado con SHOW."},
        {"settings.scale-large", "Texto Grande: letra un 15 % mayor, sin cambiar los controles. Con una ventana "
                                 "estrecha pide algo más de ancho. Bloqueado con SHOW."},
        {"settings.scale-xlarge", "Texto Muy grande: letra un 30 % mayor, sin cambiar los controles. La ventana "
                                  "crece hasta el ancho que necesita la barra superior. Bloqueado con SHOW."},
        {"settings.thumbs-yes",
         "Con Sí, la biblioteca y la Cadena (con «Miniaturas» encendido) enseñan la captura del editor del plugin. "
         "Bloqueado con SHOW."},
        {"settings.thumbs-no",
         "Con No, se enseña el dibujo de la familia del plugin, sin captura. Bloqueado con SHOW."},
        {"settings.motion-yes",
         "Con Sí, las transiciones desaparecen: el cajón de la biblioteca se abre de golpe. Bloqueado con SHOW."},
        {"settings.motion-no", "Con No, el cajón de la biblioteca se desliza al abrirse. Bloqueado con SHOW."},
        {"settings.compact-yes",
         "Con Sí, la franja de modos enseña sólo los iconos, con el mismo alto. Bloqueado con SHOW."},
        {"settings.compact-no",
         "Con No, la franja de modos enseña iconos con rótulo cuando caben. Bloqueado con SHOW."},
        {"settings.folder-remove",
         "Quita esta carpeta de la lista de búsqueda; no borra nada del disco. Bloqueado con SHOW."},
        {"settings.folder-add",
         "Elige una carpeta del disco para buscar plugins en ella además de las estándar. Bloqueado con SHOW."},
        {"settings.folder-scan",
         "Escanea las carpetas estándar y las tuyas y actualiza la biblioteca. Bloqueado con SHOW, sin enlace con el "
         "motor y mientras escanea."},
        {"settings.collection-rename", "Cambia el nombre de la colección. Bloqueado con SHOW."},
        {"settings.collection-remove", "Borra la colección; los plugins no se desinstalan. Pide un segundo toque para "
                                       "confirmar. Bloqueado con SHOW."},
        {"settings.collection-item-remove", "Saca este plugin de la colección; no lo desinstala. Bloqueado con SHOW."},
        {"settings.collection-new", "Crea una colección vacía para ordenar plugins. Bloqueado con SHOW."},
        {"settings.template-rename", "Cambia el nombre de la plantilla de canal. Bloqueado con SHOW."},
        {"settings.template-remove",
         "Borra la plantilla y su archivo. Pide un segundo toque para confirmar. Bloqueado con SHOW."},
        {"settings.template-import",
         "Copia un archivo .RfxChain de Reaper a la carpeta de plantillas para usarlo como plantilla. Bloqueado con "
         "SHOW."},
        {"settings.template-reveal", "Abre la carpeta de plantillas en el explorador. Bloqueado con SHOW."},
        {"settings.data-copy-dir", "Copia al portapapeles la ruta de la carpeta de datos."},
        {"settings.data-copy-session",
         "Copia al portapapeles la ruta del archivo de la sesión; atenuado si la sesión aún no se ha guardado."},
        {"settings.data-notices",
         "Abre THIRD_PARTY_NOTICES.md con las licencias de los componentes de terceros; atenuado si no se encuentra el "
         "archivo."},
        {"settings.diag-export",
         "Guarda el informe de diagnóstico en la carpeta de datos y avisa de dónde ha quedado. Funciona también con "
         "SHOW."},
        {"settings.diag-save-as", "Elige dónde guardar el informe de diagnóstico. Funciona también con SHOW."},
        {"palette.search",
         "Escribe para filtrar los comandos. Flechas para elegir, Intro para ejecutar; Esc o Ctrl+K (Cmd+K en macOS) "
         "cierran la paleta."},
        {"palette.rows",
         "Lista de comandos: toca uno para ejecutarlo y cerrar la paleta. Arrastra para desplazar la lista."},
        {"pairing.close", "Cierra el panel de emparejado. También con Esc."},
        {"pairing.toggle",
         "Abre o cierra la red local para que las tablets conecten. La conexión se reinicia un instante. Necesita "
         "enlace con el motor."},
        {"pairing.address",
         "Dirección de este equipo con la que se genera el código QR. Prueba con otra si la tablet no conecta."},
        {"pairing.token",
         "Muestra u oculta el token escrito bajo la dirección. El código QR ya lo lleva dentro: no lo compartas."},
        {"close.save", "Guarda la sesión y cierra BacklineDSP cuando el motor termine. Si falla, vuelve a preguntar."},
        {"close.discard", "Cierra BacklineDSP sin guardar: se pierden los cambios de la sesión."},
        {"close.quit", "Cierra BacklineDSP ahora; con SHOW activo, el audio del show se detiene."},
        {"close.cancel", "Vuelve a BacklineDSP sin cerrar nada. También con Esc."},
        {"close.session-save",
         "Guarda la sesión actual y después sigue con lo que pediste (abrir otra sesión o crear una nueva). Si aún no "
         "tiene archivo, pide el nombre y la carpeta."},
        {"close.session-discard", "Sigue con lo que pediste sin guardar: se pierden los cambios de la sesión actual."},
        {"close.revert",
         "Descarta los cambios recuperados del autoguardado y abre la versión guardada de la sesión. No se puede "
         "deshacer."},
        {"close.restart",
         "Cierra y vuelve a arrancar el motor de audio. El audio se corta unos segundos; los cambios sin guardar se "
         "guardan antes."},
        {"shell.menubar",
         "Menús de la ventana: Archivo (sesiones, ajustes y salir), Ver (pantallas y paleta), Audio (dispositivo, "
         "pánico, modo SHOW y tablets) y Ayuda. Alt+A, Alt+V, Alt+D y Alt+Y los abren con el teclado."},
        {"settings.data-reveal-session",
         "Abre el explorador con el archivo de la sesión seleccionado; atenuado si la sesión aún no se ha guardado."},
        {"shell.retry",
         "Cierra el motor de audio (si lo lanzó esta ventana) y lo vuelve a arrancar. Las tablets emparejadas siguen "
         "valiendo."},
        {"shell.report-folder", "Abre en el explorador la carpeta donde se guardó el informe de diagnóstico."},
    };
    return t;
}
} // namespace

const std::vector<Entry>& entries()
{
    return table();
}

namespace
{
/// Núcleo de la tabla: índice por id de las entradas de core.
const std::unordered_map<std::string_view, const Entry*>& coreIndex()
{
    static const std::unordered_map<std::string_view, const Entry*> index = []
    {
        std::unordered_map<std::string_view, const Entry*> m;
        for (const auto& e : table())
            m.emplace(e.id, &e);
        return m;
    }();
    return index;
}

/// Entradas contribuidas por las extensiones (WS-190 b). unordered_map: los punteros a sus valores sobreviven a un
/// rehash. Sólo el hilo de mensajes.
std::unordered_map<std::string_view, Entry>& contributed()
{
    static std::unordered_map<std::string_view, Entry> m;
    return m;
}
} // namespace

const Entry* find(std::string_view id)
{
    const auto& index = coreIndex();
    if (const auto it = index.find(id); it != index.end())
        return it->second;
    const auto& extra = contributed();
    const auto it = extra.find(id);
    return it == extra.end() ? nullptr : &it->second;
}

bool registerEntries(const std::vector<Entry>& entries)
{
    std::vector<std::string_view> batch;
    for (const auto& e : entries)
    {
        const bool repeated = std::find(batch.begin(), batch.end(), e.id) != batch.end();
        if (e.id.empty() || repeated || find(e.id) != nullptr)
        {
            juce::Logger::writeToLog("ui.help: texto de ayuda rechazado, el id «" +
                                     juce::String::fromUTF8(e.id.data(), static_cast<int>(e.id.size())) +
                                     "» ya existe o se repite: no se añade ninguna entrada del lote");
            return false;
        }
        batch.push_back(e.id);
    }
    for (const auto& e : entries)
        contributed().emplace(e.id, e);
    return true;
}

void unregisterEntries(const std::vector<Entry>& entries)
{
    for (const auto& e : entries)
        contributed().erase(e.id);
}

std::vector<Entry> registeredEntries()
{
    std::vector<Entry> out;
    for (const auto& [id, entry] : contributed())
        out.push_back(entry);
    std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) { return a.id < b.id; });
    return out;
}

void set(juce::Component& c, std::string_view id)
{
    c.getProperties().set(kProperty, juce::String(std::string(id)));
}

void clear(juce::Component& c)
{
    c.getProperties().remove(kProperty);
}

juce::String idOf(const juce::Component& c)
{
    return c.getProperties()[kProperty].toString();
}

juce::Component* ownerOf(juce::Component* c)
{
    for (; c != nullptr; c = c->getParentComponent())
        if (c->getProperties().contains(kProperty))
            return c;
    return nullptr;
}

juce::String textFor(const juce::Component* c)
{
    auto* owner = ownerOf(const_cast<juce::Component*>(c));
    if (owner == nullptr)
        return {};
    const auto id = idOf(*owner).toStdString();
    const auto* entry = find(id);
    return entry == nullptr ? juce::String()
                            : juce::String::fromUTF8(entry->text.data(), static_cast<int>(entry->text.size()));
}
} // namespace backlinedsp::ui::help
