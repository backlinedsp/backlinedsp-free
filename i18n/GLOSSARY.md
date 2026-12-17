# Glosario español → inglés de BacklineDSP

> Estado: **borrador de referencia**, 2026-12-09 (WS-296). Este documento está en español porque es la fuente de la
> traducción; la versión pública de la regla de uso está en [README.md](README.md).

## Regla de uso (criterio f3)

**Una traducción hecha por agentes necesita revisión de un hablante nativo con vocabulario de sonido en directo antes de ser
oficial.** Hasta entonces, cualquier traducción es «propuesta» y el idioma no se marca como `official` en `languages.json`.
Las opciones marcadas como «sin comprobar» no se han verificado contra ningún programa del sector; el revisor las confirma o
las cambia.

## Cómo se ha hecho

- Textos de pantalla leídos en las capturas de referencia de la interfaz (IMG-01 rack, IMG-02 cadena, IMG-06 cues, IMG-07
  vista general, IMG-08 mapping, IMG-05b remoto en directo). En la columna «Nota» se cita la captura cuando el rótulo sale tal cual.
- Textos de código con `grep` en `core/ui/src/` y `remote-ui/src/`. Cuando una cadena sólo aparece en el código y no en
  pantalla, se dice en la nota.
- Manual de usuario en `docs/manual/` (capítulos 03, 04, 05, 13, 17, 18, 20, 21).
- Decisiones ya tomadas en ADR-0019 (multi-idioma), por ejemplo «avisos» → «alerts», «envío» → «send»,
  «presupuesto de latencia» → «latency budget»).

Abreviaturas de pantalla y su regla: `sig.:` → `next:`; `Ent` → `In`; `Sal` → `Out`; `PC` → `PC` (no se traduce).
Mayúsculas: en el catálogo el texto va en su forma normal («Rack», «Cues», «Pánico»). Donde la pantalla lo enseña en mayúsculas
(`PÁNICO`, `SHOW`, `RACK`, `CUES`) las pone el código al pintar (p. ej. `IconButton.cpp`); escribirlas en el catálogo cambiaría los
nombres accesibles y los tests (hallazgo de WS-294). En este glosario las mayúsculas sólo indican cómo se ve en pantalla.

## 1. No se traduce

Estos términos se quedan tal cual en todos los idiomas. Son vocabulario profesional, nombres de formatos o nombres de
interfaces de la plataforma.

| Término | Dónde sale | Nota |
|---|---|---|
| plugin | «Añadir plugin», «Plugins (7)» | Igual en todos los idiomas de sonido. |
| bypass | «Bypass», «Bypass global» (MAPPING) | |
| fader | «Fader» en la cadena y el canal | |
| key / KEY | «KEY» (entrada de sidechain en la cadena) | Ver también «Tecla» en la sección 6. |
| cue | «Cues», «Cue» | El término del producto. |
| rack | pestaña «RACK» | |
| PA | «Hasta la PA» | |
| bus | «Buses», «BUS · Envíos» | |
| mute / MUTE | botón «M», «MUTE» | |
| solo / SOLO | botón «S», «SOLO» | |
| xrun | «xruns» (texto antiguo, en el manual) | El producto usa hoy «cortes». |
| SHOW | botón «SHOW», «Modo SHOW» | |
| sidechain | ayuda de la entrada KEY | |
| VST3, CLAP, Audio Units | formatos de plugin | Nombres de formato. |
| ASIO, WASAPI, Core Audio | drivers | Nombres de la plataforma. |
| Program Change | «Program Change: canal 1, programa 1» | Nombre del mensaje MIDI. |
| PC | «PC 1:1» | Abreviatura de Program Change. |
| MIDI | «Mapping», «Ajustes › MIDI» | |
| Mapping | pestaña «MAPPING» | Ya es inglés. |
| Post / Pre | «Post», «Pre» en el envío | Abreviaturas del sector. |

## 2. Términos principales

Columna «Español» como sale en pantalla o en el código. Las marcas «DUDOSO» remiten a la sección 3.

| Español | English (propuesta) | Nota |
|---|---|---|
| Archivo | File | Menú. |
| Ver | View | Menú. |
| Audio | Audio | Menú. |
| Ayuda | Help | Menú. |
| Ajustes | Settings | Pantalla «Ajustes»; «Ajustes › MIDI» (IMG-08). |
| Idioma | Language | Apartado de Ajustes y fila del remoto. Cada idioma se escribe en su propia lengua: «Español», «English» (a secas, por decisión del proyecto). |
| Confirmar | Confirm | Botón del cambio de idioma; la confirmación es bilingüe a propósito («Confirmar / Confirm»). |
| Cancelar | Cancel | Ídem («Cancelar / Cancel»). |
| Reiniciar la interfaz | Restart the interface | Sólo la ventana de la aplicación; el motor sigue sonando (distinto de «Reiniciar el motor»). |
| Sesión | Session | Archivo de sesión. |
| Ventana | Window | |
| Pantalla de plugin | Plugin view | Vista del editor de un plugin. |
| Editor de plugin | Plugin editor | |
| Parámetros | Parameters | Pestaña o botón en la pantalla de plugin. |
| Rack | Rack | No se traduce (sección 1). |
| Cadena | Chain | DUDOSO (3.3). |
| Cues | Cues | Pestaña «CUES» (IMG-06). |
| Canales | Channels | Pestaña «CANALES» (IMG-04). |
| Canal | Channel | «Canal {n}» por defecto. |
| Canal: Todos | Channel: All | Filtro del Mapping (IMG-08). |
| Plugin nuevo | New plugin | Nombre por defecto de un plugin añadido sin biblioteca (WS-347). |
| plantilla | template | Nombre de archivo de reserva de una plantilla de cadena (WS-347). |
| Sin título | Untitled | Sesión nueva sin guardar (WS-347). |
| Remoto | Remote | Interfaz de tablet o teléfono. |
| Tablet | Tablet | |
| Emparejar | Pair | «Emparejar una tablet…» (menú Audio). |
| Dispositivo | Device | «Dispositivo…» (menú Audio). |
| Dispositivo de audio | Audio device | Mensaje del motor `audio.deviceFailed`. |
| Reiniciar el motor | Restart the engine | Menú Audio. |
| Informe de diagnóstico | Diagnostic report | Sólo en español para el desarrollo (ADR-0019 §11). |
| Latencia | Latency | Barra superior: «Latencia 7,7 ms» (IMG-01). |
| Frecuencia de muestreo | Sample rate | Sale como «48 kHz», sin palabra. |
| Muestras | Samples | Unidad de latencia. |
| Cambios | Changes | «2 cambios» (IMG-01). Plural: «2 changes». |
| Sin cambios desde el recall | No changes since recall | Detalle del cue (IMG-06). |
| Cortes | Dropouts | DUDOSO (3.1). Contador «0 cortes» (IMG-01). |
| Pánico / PÁNICO | Panic / PANIC | DUDOSO (3.2). Botón rojo. |
| SHOW | SHOW | No se traduce (sección 1). |
| Directo | Live | DUDOSO (3.9). Pestaña del remoto (IMG-05b). |
| Ahora | Now | Panel de cue del remoto (IMG-05b). |
| Siguiente | Next | Panel de cue del remoto (IMG-05b). |
| sig.: | next: | Abreviatura de la barra superior (IMG-01, «sig.: Rock»). |
| Avisos | Alerts | DUDOSO (3.4). |
| Miniaturas | Thumbnails | DUDOSO (3.13). Botón «Miniaturas» (IMG-02). |
| Ganancia de entrada | Input gain | Fader de entrada de la cadena (IMG-02). |
| Entrada | Input | |
| Salida | Output | «Salida» de la columna final (IMG-01). |
| Ent | In | Abreviatura: «Ent 1», «Ent 2 · mono». |
| Sal | Out | Abreviatura: «Sal 1», «Sal 1-2» (IMG-01). |
| Va a: | Goes to: | Selector de salida de la cadena (IMG-02). Ancho corto. |
| Hasta la PA | To PA | DUDOSO (3.7). |
| Presupuesto de latencia | Latency budget | DUDOSO (3.6). |
| Escuchar sin plugin | Listen without plugin | Botón de la pantalla de plugin (ayuda en el código). |
| Escuchar entrada | Listen to input | Entrada escuchada sin procesar. |
| Flotante | Floating | DUDOSO (3.5). Botón «Flotante» de la pantalla de plugin. |
| Envío / envíos | Send / sends | Según ADR-0019 («envío» → «send»). «Envíos a buses» → «Sends to buses». |
| Bus de efecto | Effect bus | «BUS · Envíos» (IMG-01). |
| Buses | Buses | Filtro del rack (IMG-07). |
| Grupo | Group | |
| Toma | Tap | DUDOSO (3.8). «Toma: Final del canal» (cadena). |
| Ganancia | Gain | |
| Quitar canal | Remove channel | Botón del rack, forma corta «Quitar» (ADR-0019, `.short`). |
| Añadir plugin | Add plugin | Hueco de la cadena del rack (IMG-01). |
| Añadir asignación | Add mapping | Botón del Mapping (IMG-08). |
| Borrar picos | Clear peaks | Botón de la vista RACK (IMG-07). |
| Saturaron | clipped | DUDOSO (3.10). «22 canales · 2 saturaron» (IMG-07). |
| Sin color | No color | Botón de color de cue (IMG-06). |
| Renombrar | Rename | Botón de cue (IMG-06). |
| Color | Color | |
| Activo | Active | Estado del cue: «ACTIVO» (IMG-06). |
| Canal {n} | Channel {n} | Nombre por defecto que pone el cliente (ADR-0019 §10). |
| Mantén pulsado | Hold | Texto de ayuda de los botones que piden mantener (IMG-06, «Borrar (mantén 1 s)»). |
| Borrar (mantén 1 s) | Delete (hold 1 s) | Botón rojo de cue (IMG-06). |
| Quitar | Remove | Forma corta de «Quitar canal» y de Mapping. |
| Guardar nuevo | Save new | Botón de cues (IMG-06). |
| Actualizar | Update | DUDOSO (3.12). Botón de cue. |
| Recuperar cue | Recall cue | Acción del Mapping (IMG-08). |
| Recall | Recall | DUDOSO (3.11). Botón del detalle de cue (IMG-06). |
| Disparadores | Triggers | «Disparadores · ocultar» (IMG-06). |
| Tecla | Key | DUDOSO (3.14). «Tecla: F5» (IMG-06). |
| Programa | Program | «PROGRAMA» en el detalle de cue. |
| Canal (MIDI) | Channel | «CANAL 1» en el detalle de cue. |
| Asignar | Assign | Botón de cue (IMG-06). |
| Aprender | Learn | Botón del Mapping (IMG-08). |
| Cambiar | Change | Botón del Mapping para la tecla (IMG-08). |
| Sin asignar | Unassigned | Filtro del Mapping (IMG-08). |
| Filtrar por texto | Filter by text | Campo del Mapping (IMG-08). |
| Fuente | Source | Cabecera del Mapping. |
| Detalle | Detail | Cabecera del Mapping. |
| Acción | Action | Cabecera del Mapping. |
| Objetivo | Target | Cabecera del Mapping. |
| Opciones | Options | Cabecera del Mapping. |
| Valor | Value | Cabecera del Mapping. |
| Todas / Todos | All | Filtros del Mapping (IMG-08) y del rack (IMG-07). |
| Sin dispositivo MIDI | No MIDI device | Estado del Mapping (IMG-08). |
| Aún no ha llegado ningún mensaje MIDI | No MIDI message has arrived yet | Estado del Mapping (IMG-08). |
| Más | More | Pestaña del remoto (IMG-05b). |
| Modo | Mode | «Modo SHOW». |
| Sin dato del motor | No data from the engine | Resumen de latencia sin dato (`app.chain.toPa.noData`). |

## 3. Decisiones dudosas

Cada entrada da las opciones, la propuesta y el motivo. «Sin comprobar» significa que no se ha verificado cómo lo llama un
programa concreto del sector; no se afirma nada que no se haya comprobado.

> **Las dudas de término de esta sección están resueltas en el glosario vigente del proyecto** (regla
> de 2026-12-10: la interfaz usa el término habitual del mercado del audio). Donde ese glosario y las marcas «DUDOSO»
> de abajo difieran, vale el glosario vigente; esta sección queda como historia de la decisión y como guía del traductor.

**3.1 Cortes** («0 cortes», «Cortes de audio»). Contador de fallos de audio (el motor no llegó a tiempo al buffer).
- Opciones: *dropouts*, *xruns*, *glitches*, *audio interruptions*.
- **Propuesta: _dropouts_.** El manual dice que antes el contador decía «N xruns» y ahora dice «cortes» (`docs/manual/20-cortes-de-audio.md`);
  *xrun* es el término de JACK/ALSA, que entienden los técnicos y no todos los usuarios.
- Programas de referencia: sin comprobar.

**3.2 Pánico / PÁNICO.** Pasa todos los plugins a bypass de golpe y silencia los envíos; el sonido limpio sigue pasando (no es un silencio).
- Opciones: *Panic*, *Bypass all*, *Kill*.
- **Propuesta: _PANIC_** en el botón (corto, en mayúsculas como sale en pantalla). *Bypass all* describe la acción con
  exactitud, pero es largo para el botón. En el Mapping la acción sale como «Bypass global» (IMG-08): ahí, _Global bypass_.
- Programas de referencia: sin comprobar. «Panic» es el nombre habitual de la función de emergencia en software MIDI
  («MIDI panic»), pero no se ha comprobado en un programa concreto.

**3.3 Cadena.** La vista de plugins y su orden por canal (IMG-02).
- Opciones: *Chain*, *Signal chain*, *Path*.
- **Propuesta: _Chain_** (ADR-0019). En textos largos, *signal chain*.
- Programas de referencia: sin comprobar.

**3.4 Avisos.** Indicador que reúne avisos y errores del motor.
- Opciones: *Alerts*, *Warnings*, *Notices*.
- **Propuesta: _Alerts_** (ADR-0019). *Warnings* dejaría fuera los errores; *Notices* suena a información.
- Programas de referencia: sin comprobar.

**3.5 Flotante** (ventana del editor de plugin que sigue abierta al volver al rack).
- Opciones: *Floating*, *Detached*, *Pop out*.
- **Propuesta: _Floating_** (botón «Flotante»; «ventana flotante» en el manual). *Detached* describe mejor que la ventana
  sale del rack; hay que decidirlo viendo el botón.
- Programas de referencia: sin comprobar.

**3.6 Presupuesto de latencia** (la latencia máxima que el usuario fija por canal).
- Opciones: *latency budget*, *latency target*, *delay budget*.
- **Propuesta: _latency budget_** (ADR-0019).
- Programas de referencia: sin comprobar.

**3.7 Hasta la PA** (latencia hasta la salida a la PA).
- Opciones: *To PA*, *To FOH*, *Up to PA*.
- **Propuesta: _To PA_**: «PA» no se traduce (sección 1) y el valor es la latencia hasta la salida del sistema de
  sonido. *FOH* es la mesa de sonorización, un punto distinto; no es sinónimo.
- Programas de referencia: sin comprobar.

**3.8 Toma** (de dónde toma el envío la señal: «Final del canal», Post, Pre).
- Opciones: *Tap*, *Source*, *Pickup point*, *Tap point*.
- **Propuesta: _Tap_** en el rótulo corto («Tap: Channel end»); en textos largos, *tap point*.
- Programas de referencia: sin comprobar.

**3.9 Directo** (pestaña del remoto y modo de uso en vivo).
- Opciones: *Live*, *Stage*, *Performance*.
- **Propuesta: _Live_**. Corto y lo entienden los músicos. En la pestaña, «LIVE».
- Programas de referencia: sin comprobar.

**3.10 Saturaron** (canales cuyo medidor ha llegado al máximo desde el último «Borrar picos», IMG-07).
- Opciones: *clipped*, *saturated*, *overloaded*.
- **Propuesta: _clipped_** («22 channels · 2 clipped»). *Saturated* tiene también el sentido de distorsión deseada y puede
  confundir.
- Programas de referencia: sin comprobar.

**3.11 Recall.** Recuperar un cue (cargar el estado guardado).
- Opciones: *Recall*, *Load*, *Restore*.
- **Propuesta: _Recall_**, que se mantiene: es la palabra del botón y de la frase «Sin cambios desde el recall». Es habitual
  en consolas digitales («scene recall»), pero no se ha comprobado en un manual concreto.

**3.12 Actualizar** (sobrescribir el cue con el estado actual, botón de IMG-06).
- Opciones: *Update*, *Overwrite*, *Store*.
- **Propuesta: _Update_**. *Store* es el término de algunas consolas; no se ha comprobado.

**3.13 Miniaturas** (vista pequeña del editor del plugin en la cadena y en el rack).
- Opciones: *Thumbnails*, *Previews*, *Mini views*.
- **Propuesta: _Thumbnails_**.
- Programas de referencia: sin comprobar.

**3.14 Tecla** (el atajo de teclado asignado a un cue, «Tecla: F5»). Conflicto con **KEY** (entrada de sidechain, no se traduce).
- Opciones: *Key* (y KEY sin traducir), *Keyboard*, *Shortcut*.
- **Propuesta: _Key_** para el atajo, manteniendo **KEY** en la cadena. En la cabecera del Mapping, «Source» ya dice
  de dónde viene; se puede usar *Keyboard* si el revisor prefiere evitar el choque.
- Decisión abierta para el dueño y el revisor.

**3.15 Mando** (control MIDI que mueve un parámetro, un bypass o un silencio).
- Opciones: *Control*, *Knob*, *Controller*.
- **Propuesta: _Control_** (como en «control change»). *Controller* es el dispositivo, no el mensaje.

**3.16 Cue** (el término del producto).
- Opciones: *Cue*, *Scene*, *Preset*, *Snapshot*.
- **Propuesta: _Cue_**. En la interfaz ya es el nombre; *Scene* es el término de algunas consolas y *snapshot* aparece sólo
  en el código. No se cambia el término del producto sin una decisión del proyecto.

**3.17 Consola** (nombre del diseño de la vista de routing en cuadrícula).
- Opciones: *Console*, *Mixer*.
- **Propuesta: _Console_** para el nombre del diseño; *Mixer* si se refiere a la vista de canales.

**3.18 Escuchar entrada / Escuchar sin plugin.**
- Opciones: *Listen to input*, *Monitor input*, *Listen dry* (sin plugin).
- **Propuesta: _Listen to input_** y _Listen without plugin_ (no «dry», que es jerga de efectos).
- Programas de referencia: sin comprobar.

**3.19 Borrar frente a Quitar.** «Borrar» elimina un dato (cue, pico); «Quitar» saca un elemento de una lista (canal,
asignación, tecla).
- **Propuesta: _Delete_ para «Borrar» y _Remove_ para «Quitar».** Se mantiene la diferencia en inglés.

## 4. Textos del remoto

El remoto (IMG-05b, IMG-05c, IMG-05d) usa los mismos términos. Las pestañas que se ven en la captura son **Directo**
(«Live»), **Cues**, **Rack** y **Más** («More»). El panel de cue muestra **Ahora** («Now») y **Siguiente** («Next») con los
botones **‹ ›**. Las columnas usan el mismo rótulo que el escritorio. (La captura IMG-05c no se ha revisado para este glosario.)

## 5. Notas de ancho

- Los rótulos en huecos fijos (barra superior, pestañas, botones de cue, columna «Va a:», franja de modos) tienen clase
  `width` en `context.json`. Hoy no hay medidas: el límite de caracteres sale de la prueba de ajuste (ADR-0019 anexo C),
  **pendiente**.
- Regla de longitud: la forma corta (`.short`) la decide el traductor. Un texto que no cabe nunca se corta a media palabra.
- El alemán es el caso peor de longitud (anexo C). Los rótulos de abreviatura («Sal», «Ent», «sig.:») deben seguir siendo
  cortos en inglés: *Out*, *In*, *next:*.

## 6. Fuera de este glosario

- Textos de plugins (nombres de parámetros, valores), nombres de dispositivos, textos del sistema y de drivers: no se traducen.
- Textos del usuario (nombre de sesión, canal, cue): no se traducen nunca.
- CLI, informe de diagnóstico y logs: sólo en español (ADR-0019 §11).
