# 10. Conexión por mesa

Este capítulo explica cómo usar BacklineDSP como rack de inserts externo de una mesa digital. La mesa envía canales
a la computadora, BacklineDSP los procesa y los devuelve. Los datos vienen de fabricantes y de foros, y cada uno lleva su
enlace. Donde no hay cifra fiable, el texto dice "sin dato público fiable".

**Antes de nada:** ninguna cifra de esta guía sustituye a una medición propia. La latencia depende de la computadora, del
driver y del buffer. La prueba de loopback integrada ([capítulo 2](02-primer-sonido.md)) mide la interfaz de audio, no la mesa. Para la mesa,
mida con un cable de retorno en la propia mesa (apartado "Antes del bolo").

## Tabla resumen

| Mesa | Conexión | Canales | Driver | Latencia aproximada de ida y vuelta | Fuente |
|---|---|---|---|---|---|
| Behringer X32 / Midas M32 | Tarjeta USB X-USB (ya no se fabrica) | 32 entradas y 32 salidas | ASIO/WDM en Windows, Core Audio en Mac | 5,6 ms con buffer de 16 muestras (medida de un tercero) | [Behringer](https://www.behringer.com/en/products/0606-ABV), [Brashler](https://drewbrashler.com/2026/alpha-labs-defeedback-x32-usb-xlive/) |
| Behringer X32 / Midas M32 | Tarjeta Dante X-DANTE | sin dato público fiable | Dante Virtual Soundcard (DVS) o tarjeta PCIe | sin cifra oficial; ver apartado | [Behringer World](https://behringer.world/viewtopic.php?p=10832) |
| Behringer Wing | USB integrado | 48 entradas y 48 salidas, 24 bits | USB ASIO 6.0.0, sólo Windows en la página oficial | sin dato público fiable | [Behringer](https://www.behringer.com/en/products/0603-AEN) |
| Yamaha TF | USB integrado | 34 entradas y 34 salidas, 24 bits | Yamaha Steinberg USB Driver en Windows, Core Audio en Mac | sin dato público fiable | [Yamaha](https://usa.yamaha.com/products/proaudio/mixers/tf/specs.html) |
| Yamaha CL / QL | Dante (tarjeta o DVS) | hasta 64 con DVS según Yamaha | DVS (ASIO o Core Audio) | DVS entre 12,9 y 22 ms en SQ y Avantis; sin cifra para CL/QL | [Yamaha QL guide](https://de.yamaha.com/files/download/other_assets/9/868039/ql_live_recording_guide_v11_en.pdf) |
| Allen & Heath SQ | USB integrado | 32 entradas y 32 salidas a 96 kHz | ASIO/WDM en Windows, Core Audio en Mac | alrededor de 10 ms en Mac, 6 ms en un caso en Windows (foro) | [Foro A&H](https://forums.allen-heath.com/t/latency-of-usb-interface-of-sq/8124) |
| Allen & Heath dLive | Dante (tarjeta o DVS) o Waves | 64 canales por tarjeta M-Dante | DVS o tarjeta PCIe | sin dato público fiable para dLive | [Foro A&H](https://forums.allen-heath.com/t/usb-3-0-low-latency-i-o-card-for-live-plugin-hosting-and-recording/31507) |
| Reaper como mesa | Interfaz de audio propia | las de la interfaz | ASIO o Core Audio | la que muestra Reaper en su ventana de driver | [ProRec](https://ProRec.com/?p=4825) |

## Reglas comunes

- **Reloj:** la mesa manda. BacklineDSP debe abrir el dispositivo a la tasa de la mesa (48 kHz salvo que se haya cambiado).
- **ASIO exclusivo:** cierre cualquier otra aplicación que use la misma interfaz ([capítulo 2](02-primer-sonido.md)).
- **Un insert, un canal:** cada insert de la mesa sirve a un solo canal.
- **Latencia total:** es la suma de la mesa, el transporte, el buffer del driver y los plugins. Los plugins se ven
  en el [capítulo 13](13-latencia-y-presupuesto.md).
- **Dónde poner el host:** en un insert de grupo o de bus caben menos puntos de fallo que en 32 inserts de canal.
  Es un criterio de BacklineDSP, no un dato de fabricante. Evite inserts en las mezclas de monitores de retorno
  personal, porque un buffer grande se nota al cantante.

## Behringer X32 / Midas M32

**Cómo llevar canales:** la X32 sólo ofrece USB de audio con la tarjeta opcional X-USB. La página del producto dice
"32-channel, bi-directional audio interface via USB 2.0" y que "ultra-low latency ASIO drivers for Windows PC" están
disponibles, con Core Audio en Mac ([Behringer X-USB](https://www.behringer.com/en/products/0606-ABV)). La misma
página indica que ya no se fabrica. La página no lista tasas de muestreo. Un comerciante la describe a 44,1 y 48 kHz,
sin fuente oficial. Para la M32 no se encontró documento propio, por lo que se asume el mismo esquema (sin dato
público fiable).

**Insert:** un tercero describe este ajuste, con la tarjeta en 32 entradas y 32 salidas
([Brashler](https://drewbrashler.com/2026/alpha-labs-defeedback-x32-usb-xlive/)):

1. En "Setup, Card", fije 32 de entrada y 32 de salida.
2. En "Routing, Card", envíe un bloque de salidas auxiliares a los canales USB.
3. En "Routing, Input", lleve "Aux In" a los canales USB de retorno.
4. En "Routing, Aux", ponga la salida auxiliar elegida en "Insert".
5. Asigne el insert al bus desde "Home, Config".

El mismo autor recomienda un insert de bus en posición post fader y desaconseja los inserts de canal para retornos de
monitor. Aviso: si los canales también van directos a Main LR, el seco y el procesado se suman y suena con fase rara.

**Latencia medida por un tercero** (48 kHz, insert auxiliar, con un host que no es BacklineDSP):

| Buffer | Ida y vuelta |
|---|---|
| 16 muestras | 5,6 ms |
| 64 muestras | 6,73 ms |
| 256 muestras | 15,73 ms |

Los buffers de 16 a 64 sólo eran estables con el "Safe Mode" del driver. Un usuario del foro de Behringer menciona unos
8 ms con X-USB, sin cifra oficial. La mesa añade 0,8 ms de analógica a analógica según un responsable de Behringer
([Behringer World](https://behringer.world/viewtopic.php?p=10832)).

## Behringer Wing

**Cómo llevar canales:** la página oficial indica "USB 2.0 type B device (48 x 48 ch 24-bit audio and MIDI I/O)" y una
ranura de expansión de 64 x 64 canales con tarjetas opcionales. Lista un driver "USB ASIO" 6.0.0 sólo para Windows
([Behringer Wing](https://www.behringer.com/en/products/0603-AEN)). Un reporte de usuario dice que en Mac aparece como
dispositivo USB estándar ([ShowRecorder, issue 417](https://github.com/ericdahl-dev/ShowRecorder/issues/417)).

**Insert y latencia:** la latencia de entrada a salida de la mesa es de 1,0 ms según la misma página. No se halló
documentación oficial de cómo enrutar un insert hacia los canales USB, ni tasas de muestreo, ni latencia de ida y
vuelta. Todo ello queda como "sin dato público fiable". Consulte el manual de la Wing antes de ir a un bolo.

## Yamaha TF

**Cómo llevar canales:** las TF1, TF3 y TF5 ofrecen una interfaz USB de 34 entradas y 34 salidas a 24 bits. En Windows
hace falta el Yamaha Steinberg USB Driver y en Mac se usa Core Audio ([Yamaha TF, especificaciones](https://usa.yamaha.com/products/proaudio/mixers/tf/specs.html);
dato leído en un resumen de búsqueda, la página no se pudo abrir). Un usuario confirma que Cubase ve 34 entradas y 34
salidas ([Steinberg](https://forums.steinberg.net/t/yamaha-tf5-as-an-audio-interface/675660)).

**Insert y latencia:** sin dato público fiable. Un hilo de usuarios señala que sólo las salidas 33 y 34 se pueden
asignar libremente a USB; las demás son salidas directas de canal ([vMix](https://forums.vmix.com/posts/t22564-only-two-USB-channels-are-sent-to-vMix-from-a-digital-Mixer--Yamaha-TF3)).
Esto limita su uso como insert y debe comprobarse en la mesa.

## Yamaha CL / QL

**Cómo llevar canales:** Dante. Todas las consolas incluyen una licencia de Dante Virtual Soundcard y Yamaha describe
la grabación en directo con DVS o con una tarjeta Dante ([guía de grabación QL](https://de.yamaha.com/files/download/other_assets/9/868039/ql_live_recording_guide_v11_en.pdf)).
La tarjeta Dante MY16-AUD sólo admite 48 y 96 kHz ([Yamaha](https://hu.yamaha.com/files/download/other_assets/2/1203362/live_recording_guide_dante_en.pdf)).
El enrutado entre la mesa y la computadora se hace en Dante Controller.

**Latencia de DVS:** los valores de "Dante Latency" son 4, 6 y 10 ms, y 20 y 40 ms sólo en DVS Pro. Audinate dice
que "4ms can be used where Dante Virtual Soundcard is running on a high-spec computer with low scheduling jitter"
([Audinate](https://dev.audinate.com/GA/dvs/userguide/webhelp/content/dante_latency.htm)). No se halló cifra de ida y
vuelta publicada para CL o QL. Para el insert, la guía no se leyó: siga el manual de la mesa (sin dato público fiable).

## Allen & Heath SQ

**Cómo llevar canales:** USB-B integrado de 32 x 32 a 96 kHz, con Core Audio en Mac y driver ASIO y WDM en Windows
(respuesta oficial en el [foro de A&H](https://forums.allen-heath.com/t/latency-of-usb-interface-of-sq/8124)).

**Latencia:** el soporte de A&H da "less than 0.7ms" para la mesa de analógica a analógica y no da cifra de USB. Dice
que para procesado crítico en directo es algo que "we would not generally recommend". Medidas de usuarios en el mismo
hilo, que son anecdóticas:

- En macOS con Ableton: unos 10 ms con 32 muestras y unos 20 ms con 512 muestras.
- En una estación potente con 16 muestras: "My typical latency is 6 msec".
- En Windows con ASIO: la latencia cambiaba entre grabaciones sin cambiar el buffer.

**Insert:** no se leyó el manual de la SQ, así que el procedimiento de insert hacia USB queda sin verificar
(sin dato público fiable en esta guía).

## Allen & Heath dLive

**Cómo llevar canales:** tarjeta Dante, o Waves si la tarjeta lo permite. BacklineDSP no soporta SoundGrid. Un vendedor lista la M-DANTE de 64 x 64 a 48 kHz con latencia
"sub-millisecond" ([AVL Gear](https://avlgear.com/collections/professional-audio-consoles/products/allen-heath-m-dante-64-x-64-dante-card)),
dato de comercio y no de A&H.

**Insert:** un usuario describe fijar el envío de insert a un canal Dante en la página de inserts y enrutar en Dante
Controller en ambos sentidos ([foro A&H](https://community.allen-heath.com/?p=41813), descripción de segunda mano).

**Latencia con DVS:** el único dato cercano viene de una consola de la misma familia. Un usuario con Reaper y DVS mide
"12.9ms (not including any plugin latency)" a 48 kHz, y con tarjeta PCIe Dante unos "5.6ms" ([foro A&H, SQ5 + Dante](https://forums.allen-heath.com/t/sq5-dante-uad/9773?page=2)).
Otro usuario estima unos 6 a 7 ms con DVS y unos 2 ms con una tarjeta USB hipotética ([foro A&H](https://forums.allen-heath.com/t/usb-3-0-low-latency-i-o-card-for-live-plugin-hosting-and-recording/31507)).
Una tarjeta Dante PCIe suele dar menos latencia que DVS, pero no hay medición publicada para dLive.

## Reaper como mesa software

**Cómo llevar canales:** use ASIO en Windows o Core Audio en Mac. Para pasar audio entre Reaper y BacklineDSP en la misma
computadora se necesita un cable virtual (ReaRoute en Windows, BlackHole o Loopback en Mac, según el sistema). La documentación oficial de ReaRoute no se leyó y la integración con
Reaper real no está probada. Consulte la [guía de usuario de Reaper](https://www.reaper.fm/userguide.php).

**Latencia:** Reaper muestra la latencia de ida y vuelta en su ventana de driver. Una guía de terceros considera
aceptable estar por debajo de 25 ms ([ProRec](https://ProRec.com/?p=4825)). Cada salto virtual entre aplicaciones añade
un buffer: mida el total.

## Punto de partida de buffer

Estas cifras son una sugerencia de BacklineDSP, no un dato de fabricante.

| Vía | Buffer inicial | Comentario |
|---|---|---|
| USB de la mesa (X-USB, Wing, TF, SQ) | 128 muestras | Baje a 64 si no sube el contador de xruns. Los casos medidos con 16 muestras necesitaron ajustes del driver |
| Dante con DVS | 128 muestras y Dante Latency en 6 ms | Con 4 ms sólo en una computadora potente |
| Dante con tarjeta PCIe | 64 muestras | Sin medición propia, empiece alto |

Observe el contador de xruns de la pantalla "I/O" ([capítulo 2](02-primer-sonido.md)). Si sube, aumente el buffer.

## Antes del bolo

- [ ] **Prueba de loopback manual:** envíe un tono por un insert y devuélvalo; mida la diferencia en la mesa o en un
  osciloscopio. La prueba integrada de la pantalla I/O no la sustituye ([capítulo 2](02-primer-sonido.md)).
- [ ] **Tasa y reloj:** la mesa y BacklineDSP a la misma tasa, y la mesa como fuente de reloj.
- [ ] **Latencia de la cadena:** revise el presupuesto de latencia ([capítulo 13](13-latencia-y-presupuesto.md)).
- [ ] **Xruns a cero:** déjelo funcionando un rato con el show cargado y vea que el contador no sube.
- [ ] **Botón de pánico:** sepa dónde está y qué hace ([capítulo 5](05-modo-show-y-remoto.md), apartado "Pánico").
- [ ] **Plan B en la mesa:** deje el insert de la mesa en bypass listo, por si BacklineDSP falla.
- [ ] **Cues:** grabe y pruebe el recall ([capítulo 4](04-snapshots.md)) y el Program Change ([capítulo 9](09-ajustes.md)).
- [ ] **Modo SHOW:** actívelo al terminar la prueba ([capítulo 5](05-modo-show-y-remoto.md)).
- [ ] **Ventanas cerradas:** ninguna otra aplicación de audio abierta ([capítulo 2](02-primer-sonido.md)).
- [ ] **Si algo falla:** consulte el [capítulo 7](07-problemas-frecuentes.md).

Versión del manual: 0.10.0-beta.26