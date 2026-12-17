# Protocolo motor ↔ clientes (v1.0)

Diseño de WS-006; lo implementa WS-017. Decisiones de transporte, descubrimiento y caídas en
ADR-0003. Fuente de verdad en C++:
`core/include/backlinedsp/protocol/` (`Protocol.h`, `Messages.h`, `Commands.h`, `Codec.h`, `ProtocolServer.h`).
Los ejemplos de este documento se validan con `python -m json.tool` (evidencia de WS-006).

## 1. Transporte y convenciones

- WebSocket en `ws://127.0.0.1:9470/ws` (9471–9479 si el puerto está ocupado; el real está en `engine.json`). La LAN
  sólo se abre con `network.set {lan: true}` (WS-037, sección 6) y entonces escucha en `0.0.0.0`. Un mensaje JSON
  UTF-8 por frame de texto.
- Sobre común: `{"type": "...", "id": 17, "data": {...}}`. `id` (entero ≥ 1, único por conexión) sólo aparece en
  comandos y en su `result`. `data` siempre es un objeto, aunque esté vacío.
- Ids como en la sesión (ADR-0004): canales `"ch3"`, plugins `"pl12"`, snapshots `"sn1"`, parámetros `"1001"` (id
  nativo en decimal). En v1, `nodeId` es el id de un plugin.
- Unidades: parámetros normalizados 0–1, ganancias en dB, canales físicos desde 1, medidores lineales (1.0 = 0 dBFS).
  Un límite de edición ilimitado se escribe `null`.
- Semántica estado + eventos: el cliente recibe el estado completo y luego deltas. Un comando es una
  intención; el motor la valida (límites de edición, modo show), la aplica, emite los `delta` que provoca y después
  el `result`. La UI sólo pinta lo confirmado.
- HTTP: `GET /api/health` (sin token) devuelve `{"ok": true, "instanceId", "protocolVersion", "engineVersion"}`;
  `GET /api/state` con `Authorization: Bearer <token>` devuelve el documento de estado; el resto de rutas sirve los
  estáticos del remoto web (WS-037): `GET /` (`index.html`) y `GET /assets/*` desde `EngineOptions::remoteUiDirectory`
  (por defecto `remote-ui/` junto al ejecutable; `--remote-ui=<carpeta>` la cambia y vacía no sirve nada), con el tipo
  MIME por extensión y `Cache-Control` corto (`no-cache` el HTML, 60 s lo demás). Las rutas se decodifican (`%XX`) y se
  normalizan: un segmento `..` o que empiece por `.`, una barra invertida, `:` o NUL dan 400; un directorio o un archivo
  inexistente, 404; nunca se lista una carpeta ni se sale de ella (tampoco por enlaces simbólicos). `/api/*` desconocido
  da 404 JSON. Va en el mismo puerto con `ix::HttpServer`, comprobado en WS-017 (ADR-0003 §c.3): `httpPort` de
  `engine.json` es siempre el puerto WebSocket. La
  comprobación de identidad también funciona sin HTTP: `welcome` trae el mismo `instanceId`.
- El motor abre el servidor antes que el dispositivo de audio: la UI conecta en menos de 1 s y ve
  `engine.audio.state = "starting"` mientras carga los plugins de la sesión y `"opening"` mientras abre el dispositivo
  (WASAPI tarda 1,2–3,5 s, medidos en WS-003 y WS-007, más la sonda de cadencia). Orden (WS-056, arranque del
  motor): servidor, plugins de uno en uno, dispositivo; el primer bloque de audio ya suena con la cadena completa. El
  dispositivo se abre fuera del hilo principal (WS-060 b): durante `opening` el motor sigue respondiendo comandos.
- Audio por rol (WS-056): `--engine` y `--headless` abren un dispositivo real por defecto (el de la sesión o el del
  sistema). Para pruebas, capturas y scripts: `--audio=off` (sin audio; `engine.audio.state` queda `closed` y
  `audio.setDevice` responde `audio.deviceFailed`) o `--audio=simulated` (backend `Simulated`, dispositivo
  `BacklineDSP Simulated I/O` (las sesiones guardadas con el nombre antiguo `Workstage Simulated I/O` lo siguen encontrando) con 8 entradas y 8 salidas sintéticas). `--headless --selftest` nunca abre audio.
  `--audio=simulated-loopback[=<salida>:<entrada>:<extra>]` (WS-054) es el simulado con un cable de la salida a la
  entrada (por defecto 1:1:0): la vuelta es 2 × buffer + `extra` muestras, con ruido de −84 dBFS y paso alto de 5 Hz,
  e informa la latencia como JUCE (un buffer por lado), así que `audio.loopback.start` da `hostAddedSamples` = `extra`.

## 2. Handshake

`hello` → `welcome` → `state.full` → `delta`… Sin token válido, con un `Origin` de navegador no permitido o con otra
versión mayor, el motor responde `error` y cierra.

```json
{"type": "hello", "data": {"protocolVersion": "1.0", "clientKind": "desktop", "clientName": "BacklineDSP UI", "token": "q8Zr1v0kQ2yWm7Xc"}}
```

```json
{"type": "welcome", "data": {"protocolVersion": "1.0", "engineVersion": "0.1.0", "product": "BacklineDSP Free", "instanceId": "7c1e4a52-5b0e-4f7e-9d6b-2f1d3c4b5a69", "clientId": 7, "modules": [], "limits": {"channels": 4, "pluginInstances": 5, "remoteClients": 1}}}
```

```json
{"type": "error", "data": {"code": "limit.remoteClients", "message": "BacklineDSP Free admite 1 cliente remoto y ya hay uno conectado", "details": {"used": 1, "max": 1}}}
```

`welcome.modules` (WS-260 e2): ids de los módulos del motor que arrancaron, en orden (`[]` en la Free, que no tiene
módulos). Un módulo que no pudo arrancar no sale aquí y deja el aviso `engine.moduleUnavailable` (sección 7).

`hello` admite además `pid` (WS-198, opcional): el identificador del proceso del cliente, un entero entre 1 y 4294967295 (cualquier otro
valor se ignora = «no lo dice»). El motor **sólo lo acepta de un cliente `desktop` local** (token de `engine.json` desde
127.0.0.1) y lo vigila para saber si el proceso de la interfaz muere (ver «Supervisión de la interfaz»); de un `cli`, un
`remote` o un `desktop` con token de emparejamiento se ignora. `{"type": "hello", "data": {..., "pid": 18244}}`.

`clientKind`: `desktop`, `remote`, `cli`, `mirror`. La UI de escritorio con el token de `engine.json` no cuenta en
`limits.remoteClients` (ADR-0003 §c.6). El motor lo decide así (WS-037): es "local" el cliente que presenta el token de
`engine.json` **desde 127.0.0.1 y no se declara `remote`**; todo lo demás cuenta como remoto. Por eso la app web, que
envía `clientKind: "remote"`, ocupa el único sitio de Free aunque se abra en la misma máquina. El `Origin` de un
navegador se admite si es de loopback, si el motor lo permite expresamente o si coincide con la cabecera `Host` de la
petición (la página se cargó del propio motor, p. ej. `http://192.168.1.20:9470`); cualquier otro da
`auth.originRejected`.

### Token entre relanzamientos del motor (WS-110)

El motor genera el token (32 caracteres hex) en cada arranque y lo publica en `engine.json`. Para que una caída del
motor en mitad de un directo no obligue a emparejar de nuevo las tablets, la app **conserva la llave al relanzar un motor
caído** dentro de la misma sesión de la app:

- El motor acepta un token ya generado: `EngineOptions::token`, que `--engine`/`--headless` leen de la variable de entorno
  `BACKLINEDSP_ENGINE_TOKEN` y **limpian del entorno** al leerla. Nunca va en la línea de comandos (se vería en el
  administrador de tareas) ni en un archivo. Si no es válido (no son 32 caracteres hex en minúscula) se ignora, se avisa
  por stderr y se genera uno nuevo. Un motor arrancado a mano sin la variable no cambia de comportamiento.
- `instanceId` **sí** cambia en cada arranque: identifica el proceso. El remoto lo usa para vaciar su caché de
  miniaturas, que está indexada por `nodeId` y revisión y podría repetirse con otro contenido.
- La app sólo pasa la llave en `relaunchEngine` (botón «Reintentar» tras una caída del motor que ella lanzó). El primer
  arranque de una sesión de la app genera una llave nueva; cerrar y abrir la app también.
- El token no se escribe en disco fuera de `engine.json` (protegido como hasta ahora).

Cliente remoto: ante un corte reintenta con el **mismo token** (100 ms y luego 1, 2, 4… hasta 30 s) y muestra
«Reconectando con el motor… N s». Si tras haber estado conectado el motor responde `auth.invalidToken`, el remoto no
reintenta y dice «El motor se reinició con otra llave: escanea el QR de nuevo» con un botón que lleva a la pantalla de
conexión (internamente lo marca con el código local `auth.keyChanged`, que el motor no envía).

### Supervisión de la interfaz (WS-198)

El motor `--engine` sobrevive a su interfaz de escritorio (el audio no se corta nunca porque la ventana caiga). WS-198
añade que **sabe** cuándo el proceso de la interfaz ha muerto y que la relanza. Todo es aditivo: `protocolVersion` sigue en 1.0.

- **Línea de comandos del motor.** `--ui-pid=<n>` (entero entre 1 y 4294967295; otro valor se ignora): el proceso de la interfaz que lo
  lanzó. `--ui-relaunch=on|off|log`: `--engine` = `on`, `--headless` = `off`; `log` vale en ambos (anota la decisión en
  stderr como `[motor] relanzar interfaz (modo log)` y la cuenta, sin lanzar nada); `on` en `--headless` se ignora y se
  avisa por stderr (un motor sin interfaz nunca relanza).
- **`engine.json`** lleva `role`: `"engine"` (motor de la aplicación: cualquier interfaz que lo lance o lo adopte lo cierra
  al salir) o `"headless"` (independiente: ninguna interfaz lo cierra al salir). Un `engine.json` sin `role` (motor
  anterior a WS-198) lo leen las interfaces como independiente. El estado repite el rol en `engine.role`.
- **Qué se vigila.** El proceso de `--ui-pid` y el de cada `hello.pid` de un cliente `desktop` local. Sólo cuenta la muerte
  del **proceso**: una conexión que se cierra con el proceso vivo (interfaz colgada, `network.set`) no hace nada.
  Una «interfaz de escritorio» es un cliente `desktop` con el token local; el remoto web y la CLI no cuentan.
- **`hello.pid` en detalle.** Lo manda la interfaz de escritorio con su propio pid en cada `hello`, también al reconectar
  (WS-198 c1; hasta entonces la app no lo manda). El motor lo vigila desde ese `hello` aunque el cliente se vaya después.
  Si falta (o el vigilante no puede abrir ese proceso: ya terminó, es de otro usuario), la interfaz cuenta como viva
  mientras siga conectada, pero su caída no se detecta (el cierre del socket solo no dispara nada): ni `uiLoss` ni
  relanzamiento por ella. Si no coincide con `--ui-pid` no es un error: una interfaz que adopta el motor no es la que lo
  lanzó; los dos procesos se vigilan por separado y la muerte de cualquiera cuenta según las reglas de abajo (el de
  `--ui-pid` cuenta aunque nunca llegara a conectar). Si coincide, es el mismo proceso: se vigila una vez.
- **Vigilante del sistema (WS-198 b)** (Windows: un handle `SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION` por proceso,
  consultado sin esperar cada 250 ms desde el hilo principal; macOS: `kqueue`; Linux: `pidfd_open` o sondeo; estos dos,
  sin probar). En `--engine` vigila `--ui-pid` y todo `hello.pid`, salvo con `--ui-relaunch=off` y sin `--ui-pid` (no
  hay vigilante). En `--headless` sólo hay vigilante con `--ui-pid` o `--ui-relaunch=log`: sin ellos no abre ningún
  proceso y tampoco vigila los `hello.pid` (no registra `uiLoss`). El proceso de `--ui-pid` debe haber nacido antes que
  el motor (si no, es un pid reutilizado y se ignora); un `hello.pid` se acepta si el proceso existe al conectarse. La
  interfaz que relanza el motor se vigila con el handle con que se creó (Windows; en POSIX es hija del motor y su pid no
  se reutiliza hasta que el vigilante la recoge).
- **Cuándo se relanza** (sólo con rol `engine` y modo `on`): el proceso murió; en su última conexión no dijo `bye`; su código
  de salida no es 0 (si se conoce); tras 1 s de gracia no queda ninguna otra interfaz de escritorio viva; y el motor no se
  está cerrando. Se relanza el propio ejecutable **sin rol**, que adopta el motor al ver el bloqueo. Como mucho **3
  relanzamientos seguidos**: «seguidos» = sin que una interfaz haya estado conectada 60 s. Un relanzado que no conecta en
  20 s cuenta como fallido y se decide de nuevo; agotado el tercero el motor deja de relanzar (`gaveUp`) hasta que una
  interfaz conecte y aguante 60 s. El motor **nunca se apaga solo** por nada de esto.
- **`state.engine.uiLoss`**: `null` si nunca se perdió la interfaz; si no, la última pérdida:
  `{"id": 1, "at": 5210, "wallTime": 1763409180000, "cause": "crash", "relaunches": 1, "gaveUp": false}`. `id` crece con
  cada pérdida (la interfaz muestra el aviso una vez por `id`); `at` es el reloj del motor (el de `pong.clockMs`) y
  `wallTime`, los milisegundos desde 1970 al morir el proceso; `cause` = `crash` (código de salida ≥ `0xC0000000` o 3),
  `killed` (código 1, «Finalizar tarea») o `unknown` (otro código o desconocido, p. ej. en macOS); `relaunches` = los de la
  serie actual a día de hoy (se actualiza con un delta al relanzar); `gaveUp` = se agotaron. Se registra aunque no se relance
  (motor `headless`, modo `off`, otra interfaz viva); no se registra con `bye`, con salida 0 ni con el motor cerrándose.
- **`engine.shutdown {save}` guarda sólo si hay cambios (WS-233).** Con `save: true` el motor escribe la sesión únicamente si hay cambios: está sucia (`dirty`), o la sesión viva —tras volcar los parámetros pendientes y capturar el estado de cada plugin— difiere de la **línea base** (la serialización de la sesión tal como quedó al cargarla ya corregida, al crear una nueva y tras cada guardado correcto). Así cuentan también los cambios que nadie notificó (lo que hizo el usuario dentro de la carátula de un plugin: presets, muestras) y los que ya estaban en memoria sin marcar la sesión (un plugin que re-declara sus parámetros). La captura al cerrar cuesta lo que tarde el `getState` de cada plugin (~1,5 ms medido con un plugin de prueba y uno solo; con plugins reales y muchos, más). En la duda (un plugin no entrega su estado, o no hay línea base) se guarda. Una sesión abierta y cerrada sin tocar —aunque al cargarla diera avisos— deja su archivo byte a byte y sin `.bak`; si el archivo ya no es un archivo normal (borrado, o una carpeta) se intenta guardar y, si no se puede, el cierre se rechaza. **Sesión de esquema más nuevo (WS-236)** (`session.newerSchema`, sólo lectura). Qué garantiza el motor: (1) ningún guardado —`session.save` sin ruta, `session.save` con la ruta del archivo original escrita de cualquier forma (mayúsculas en Windows, `..`, `.`, barra final, relativa, enlace), `engine.shutdown {save}`— escribe sobre el archivo original de una sesión de sólo lectura: se rechaza con el mismo error (`session.readOnly`, «usa Guardar como»); sólo «Guardar como» a OTRO archivo, que conserva lo desconocido; (2) si tiene cambios (marcada sucia o con estado vivo distinto de la línea base) el cierre escribe un autoguardado final y **no lo descarta** (`<datos>/Autosave/<id>.backline`, con el esquema actual); la condición de sólo lectura viaja DENTRO de ese archivo (clave reservada `x-backlinedsp-readOnly` (antes `x-workstage-readOnly`, que se sigue leyendo) en la raíz: `{schemaVersion, original}`), inseparable de él; (3) el siguiente arranque sin `--session` (el normal de la aplicación) lo recupera como sólo lectura (también si falta la clave, mientras el archivo original siga existiendo y declare un esquema más nuevo): repite `session.newerSchema` y se cumple (1); «Guardar como» descarta el autoguardado recuperado; (4) sin cambios no se deja nada. Regla general: ningún guardado (de cualquier sesión, «Guardar como» incluido) escribe sobre un archivo que ya existe y es una sesión de un esquema MÁS NUEVO que el que esta versión entiende; se rechaza con el mismo error (`session.readOnly`, «Ese archivo es de una versión más nueva… elige otro nombre»); si el destino no se puede leer o no es una sesión, se permite. **Qué cuenta como sesión (WS-238):** sólo un archivo cuya raíz es un objeto con `format` igual a `"backlinedsp.session"` o `"workstage.session"` y `schemaVersion` entero mayor que el nuestro; un JSON ajeno (sin `format`, con otro `format`, o con `schemaVersion` sólo anidado o dentro de una cadena) se sobrescribe como cualquier otro archivo. La comprobación no lee el destino entero: si pesa menos de 64 KiB se analiza completo; si es mayor se sondean sus primeros 64 KiB con un analizador incremental (SAX) que mira sólo las claves de la raíz y se detiene al decidir (nuestro serializador escribe `format` y `schemaVersion` al principio: 100 MB se comprueban en ~8 ms en vez de ~4 s); si ahí no aparecen las dos claves se recurre a la lectura entera. El sondeo sólo decide el caso positivo (`format` correcto y `schemaVersion` entero, sin repetidos en los 64 KiB); `format` ajeno, `schemaVersion` no entero o una clave repetida en ese tramo se resuelven con la lectura entera, que es la referencia (la última clave repetida gana, como en el cargador); los enteros sin signo ≥ 2^63 se saturan igual en ambas rutas. Límites conocidos: un archivo grande con cabecera de sesión de esquema mayor se rechaza aunque esté truncado o lleve basura al final (lado seguro; usa «Guardar como»), y una clave repetida más allá de los 64 KiB no se ve (puede rechazar de más; un `schemaVersion` menor o igual al actual en la cabecera seguido de otro mayor a partir del byte 65536, o partido en ese byte, sí se sobrescribiría: límite aceptado, nuestro serializador no escribe claves repetidas). La clave reservada sólo la escribe el motor: una que llegue en un archivo de sesión se quita al cargar y no se vuelve a escribir, y en un autoguardado sólo cuenta si su `original` es la ruta de la sesión que se recupera (la defensa del archivo original no depende de ella). Comparación de rutas probada con mayúsculas, `..`, `.`, relativa, barra final y barras de Windows; con enlaces simbólicos NO está probada (sin privilegio para crearlos en el equipo de pruebas; `fs::equivalent` debería cubrirlos). NO garantiza: recuperar un autoguardado cuando el motor se lanza con `--session`, ni conservar el cambio silencioso de un plugin si el motor muere sin cierre limpio. Antes de WS-236, `session.save` con la ruta explícita del original sí sobrescribía el archivo de una sesión de sólo lectura (esquema 2 → 1). Si el archivo cargado dio avisos de nivel Warning o más Y guardarlo lo cambiaría (se corrigió, descartó o recortó algo; los avisos de «se conserva» como `foreignDataKept` o las claves desconocidas no cuentan), la primera vez que se sobrescribe (por `session.save` o por este cierre) se copia antes su contenido original a `<nombre>.original-AAAAMMDD-HHMMSS.bak` (con `-2`…`-9` si existe; nunca se pisa); el `.bak` normal (`<nombre>.bak`) se sobrescribe en cada guardado y guarda sólo la versión anterior. Si esa copia no se puede hacer, la sesión se guarda igualmente y el motor emite el aviso `session.originalCopyFailed` (`warning`): «No se pudo guardar una copia del archivo original de «<archivo>»; la sesión se guardó igualmente.». `session.save` explícito guarda siempre, salvo una sesión de sólo lectura sobre su archivo original (ver arriba).
- **`engine.shutdown {onlyIfLastUi: true}`** (opcional; ausente = parar como antes): con otra interfaz de escritorio
  conectada el motor contesta `ok` con `data: {"kept": true}` y sigue; si no queda otra, se para (sin `kept`). La
  interfaz lo manda al cerrarse para que cerrar una de dos ventanas no apague el motor de la otra.
- **Qué hace la interfaz (WS-198 c1).** Al lanzar el motor pasa `--ui-pid=<su pid>` (y `--ui-relaunch=off` las pruebas, demos
  y `--selftest-app`: **nunca** una prueba deja que el motor abra la aplicación) y declara `hello.pid` en cada conexión. Al salir
  manda `bye` y, **sólo si el motor es de la aplicación** (lo lanzó ella, o lo adoptó y su `engine.json` dice
  `role: "engine"`), `engine.shutdown {save, onlyIfLastUi: true}` desde un cliente breve; si contesta `kept`, deja el motor
  (un único intento: cerrar la ventana nunca espera). Un motor lanzado por ella que no
  termina se mata por su handle; uno adoptado nunca se mata (se espera a que libere `engine.lock`); uno independiente
  (`headless` o sin `role`) sólo recibe el `bye`. Una excepción C++ sin capturar en la interfaz escribe el motivo en
  `<datos>/logs/ui-crash-AAAAMMDD-HHMMSS.txt` (`std::set_terminate`) y termina como siempre; no se usa
  `JUCE_CATCH_UNHANDLED_EXCEPTIONS` (una excepción acabaría en el cierre normal, que apagaría el motor y cortaría el audio).

## 3. Documento de estado y `state.full`

El estado se indexa por id (no por posición) para que las rutas de los deltas sean estables; el orden va aparte
(`channelOrder`, `paramOrder`, `snapshotOrder`). Los snapshots publican además los valores que guardan (WS-025 b),
para que la UI pinte diferencias con el estado actual sin pedirlos aparte. Ejemplo recortado a 2 canales y 1 plugin con 1 parámetro:

```json
{
  "type": "state.full",
  "data": {
    "revision": 1234,
    "state": {
      "engine": {
        "audio": {"state": "running", "backend": "ASIO", "deviceName": "Universal Audio Volt", "sampleRate": 48000, "bufferSize": 64,
                  "effectiveBufferSize": 64, "measuredPeriodMs": 1.333, "inputLatencySamples": 96, "outputLatencySamples": 112,
                  "cpuLoad": 0.23, "driverXruns": 0, "overruns": 0, "callbackGaps": 0, "numInputs": 2, "numOutputs": 2,
                  "maxGapNs": 1342000, "maxCallbackNs": 212000, "peakGapNs": 2710000, "peakCallbackNs": 655000,
                  "xruns": {"total": 0, "overload": 0, "late": 0, "driver": 0, "startup": 1, "interruptions": 0,
                            "since": {"atMs": 2410, "wallTimeMs": 1762978443120, "wallTime": "2026-11-12T21:14:03.120+01:00", "reason": "open"},
                            "last": null, "lastSeq": 2},
                  "lastError": null, "inputDevice": "Universal Audio Volt", "outputDevice": "Universal Audio Volt",
                  "device": {"backend": "ASIO", "inputNames": ["In 1", "In 2"], "outputNames": ["Out 1", "Out 2"], "method": "openDevice"},
                  "render": {"nonFiniteOutputs": 0, "oversizeBlocks": 0, "recallRetries": 0, "graphGeneration": 7}},
        "showLocked": false,
        "role": "engine",
        "uiLoss": null
      },
      "network": {"lan": false, "port": 9470, "addresses": ["192.168.1.20"]},
      "limits": {"channels": {"used": 2, "max": 4}, "pluginInstances": {"used": 1, "max": 5}, "remoteClients": {"used": 0, "max": 1}},
      "session": {"id": "3253b3eb-8300-4ab1-8bbc-6f3c512f5e49", "name": "Bar La Ruta - viernes",
                  "path": "C:/Users/tecnico/Documents/BacklineDSP/bar-la-ruta.backline", "dirty": false, "readOnly": false, "latencyBudgetMs": 0,
                  "importedFrom": null,
                  "recent": [{"path": "C:/Users/tecnico/Documents/BacklineDSP/bar-la-ruta.backline", "name": "bar-la-ruta", "exists": true, "usedAt": "2026-11-24T10:00:00Z"}],
                  "recovered": null},
      "channelOrder": ["ch1", "ch2"],
      "channels": {
        "ch1": {"name": "Voz principal", "color": "#E0A030", "in": [1], "out": [1], "gainDb": 0.0,
                "inputGainDb": 6.0, "mute": false,
                "solo": false, "listenInput": false, "active": true, "chain": ["pl2"], "latencySamples": 64, "compensationSamples": 0,
                "kind": "input", "busWidth": null, "busRole": null, "outBus": null,
                "sends": [{"id": "nd7", "to": "ch3", "pre": false, "gainDb": -12.0, "mute": false, "from": "trim"}],
                "nodes": [], "routing": [], "shape": "linear"},
        "ch2": {"name": "Voz 2", "color": "#30A0E0", "in": [2], "out": [2], "gainDb": 0.0,
                "inputGainDb": 0.0, "mute": false,
                "solo": false, "listenInput": false, "active": true, "chain": [], "latencySamples": 0, "compensationSamples": 0,
                "kind": "input", "busWidth": null, "busRole": null, "outBus": null, "sends": [], "nodes": [],
                "routing": [], "shape": "linear"},
        "ch3": {"name": "Bus FX", "color": "#A060E0", "in": [], "out": [5, 6], "gainDb": 0.0,
                "inputGainDb": 0.0, "mute": false,
                "solo": false, "listenInput": false, "active": true, "chain": [], "latencySamples": 0, "compensationSamples": 0,
                "kind": "bus", "busWidth": 2, "busRole": "fx", "outBus": null, "sends": [], "nodes": [],
                "routing": [], "shape": "linear"}
      },
      "plugins": {
        "pl2": {"label": "Dinámica voz", "bypass": false, "active": true, "missing": false, "hasEditor": true, "sidechainChannels": 2,
                "latencySamples": 64, "instance": "ready", "nonFiniteBlocks": 0,
                "thumbnail": {"revision": 1761751200123, "width": 640, "height": 462, "source": "live"},
                "editorSize": {"width": 800, "height": 536, "resizable": true, "minWidth": 600, "minHeight": 402,
                               "maxWidth": 0, "maxHeight": 0, "scalable": true},
                "ref": {"format": "VST3", "uid": "0F1E2D3C4B5A69788796A5B4C3D2E1F0", "name": "TDR Nova", "vendor": "Tokyo Dawn Labs", "version": "2.0.0"},
                "paramOrder": ["1001"],
                "params": {
                  "1001": {"name": "Band 1 Threshold", "value": 0.62, "text": "-18.0 dB", "unit": "dB", "default": 0.5,
                           "steps": 0, "flags": ["automatable"], "gesture": null}
                }}
      },
      "snapshotOrder": ["sn1"],
      "snapshots": {"sn1": {"name": "Canción 1 - balada", "trigger": {"midi": {"type": "programChange", "channel": 1, "program": 0}},
                            "color": "#E0A030", "keyTrigger": "F1",
                            "channels": {"ch1": {"gainDb": 1.5, "mute": false}, "ch2": {"gainDb": 0.0, "mute": true}},
                            "plugins": {"pl2": {"bypass": false, "params": {"1001": 0.62}}},
                            "sends": {"nd7": {"gainDb": -12.0, "mute": false}}}},
      "activeSnapshot": "sn1",
      "editors": {"pl2": {"visibility": "hidden", "bounds": {"x": 1920, "y": 0, "width": 1280, "height": 800}, "display": 1, "fullscreen": false, "frame": "native",
                          "scale": 1.0, "clipped": false, "fitBy": "resize"}},
      "latency": {"generation": 7, "maxOutputSamples": 64,
                  "nodes": {"ch1.in": {"in": 0, "out": 0}, "pl2": {"in": 0, "out": 64}, "ch1.out": {"in": 64, "out": 64}},
                  "delays": [{"from": "ch2.trim", "to": "ch2.out", "samples": 64}]},
      "scanner": {"running": false, "filesDone": 0, "filesTotal": 0, "currentFile": null, "lastSummary": null,
   "roots": [{"format": "VST3", "path": "C:/Program Files/Common Files/VST3"}, {"format": "CLAP", "path": "C:/Program Files/Common Files/CLAP"}]},
      "clients": [{"clientId": 7, "kind": "desktop", "name": "BacklineDSP UI"}],
      "control": {
        "map": {"midiDevice": "Mi Controlador", "bindingOrder": ["bd1"],
                "bindings": {"bd1": {"label": "Canción 1", "source": "pc:1:5:b129", "action": {"kind": "recallSnapshot", "snapshot": "sn1"}}},
                "osc": {"enabled": true, "inPort": 9000, "outHost": "192.168.1.20", "outPort": 9001}},
        "learn": {"armed": false}, "midiOpen": true, "oscOpen": true, "oscPort": 9000, "dropped": 0, "lastError": null,
        "lastMessage": {"kind": "controlChange", "channel": 1, "number": 7, "value": 100, "ageMs": 3}
      }
    }
  }
}
```

- `modules` (WS-260 e2, ADR-0015; **opcional y aditivo**, `protocolVersion` sigue en 1.0): objeto `id de módulo → lo que ese
  módulo publica` (cualquier JSON, como mucho 64 KiB por módulo; p. ej. `"modules": {"<module>": {"state": "trial"}}`).
  **La clave no existe** si ningún módulo ha publicado nada (la Free nunca la tiene): quien no la conoce la ignora. Cada
  módulo escribe sólo en su propia clave y el cambio llega como un `delta` más (`/modules/<id>`, sin `cause` si no vino de
  una orden). `welcome.modules` lista los ids de los módulos que arrancaron, en el orden en que arrancaron.
- `active: false` marca canales y plugins por encima de los límites de la edición, cuando los hay (la Free no limita canales
  ni plugins desde WS-187; el mecanismo sigue para límites inyectados): se ven en gris, no procesan y se guardan.
- Routing libre (WS-024, ADR-0006 anexo E). Cada canal publica siempre `kind` (`input` o `bus`), `busWidth` (1 o 2 en
  un bus, `null` en uno de entrada), `sends`, `nodes` y `routing`, con las mismas claves y el mismo texto que la sesión:
  envío `{id: "nd7", to: "ch4" | "pl9:sidechain", pre, gainDb, mute}`, nodo `{id: "nd5", kind: "sum" | "send"}` y
  conexión `{from, to, port?}` donde `from`/`to` son `in`, `pre`, `trim`, `chN.in`, `plN` o `ndN` y `port` sólo aparece
  como `"sidechain"`. Un bus tiene `in: []`. Los snapshots añaden `color` (`"#RRGGBB"` o `""`) y `keyTrigger` (tecla
  textual como `"F1"` o `"ctrl+1"`, `""` = ninguna; la interpreta la UI). Los comandos que editan el routing están en
  la sección 6 (WS-025). `shape` (WS-025) es la forma del canal según `classifyChannel` de ADR-0006: `linear` (el Rack lo
  pinta como columna), `parallel` (ramas), `sidechainRouting` (key por routing), `hostNodes` (nodos propios) o
  `notAChain`; así el Rack decide sin recalcular. Un envío, aunque vaya a un bus o a una key, no quita la forma `linear`.
- Salida a bus y toma de los envíos (WS-165, ADR-0013; aditivo, `protocolVersion` sigue en 1.0). Cada canal publica
  siempre `outBus` (`"ch5"` o `null`: además de `out`, la salida del canal entra en ese bus, como un subgrupo de mesa) y
  `busRole` (`"fx"` o `"group"` en un bus; `null` en un canal de entrada). Cada envío publica siempre `from`, la toma
  **ya resuelta**, para que el cliente dibuje el cable sin conocer la regla de `pre`: `"trim"` (clásica, tras el fader),
  `"pre"` (clásica, tras toda la cadena y antes del fader), `"in"` (la entrada del canal), `"plN"` (tras ese plugin) o
  `"ndN"` (tras esa unión). `pre` sigue publicándose con el significado de siempre. Los deltas son los de siempre
  (`/channels/ch1/outBus`, `/channels/ch1/sends/0/from`...). Un cliente que no conoce las claves nuevas las ignora.
- Ganancia de entrada (WS-211, ADR-0017; aditivo, `protocolVersion` sigue en 1.0). Cada canal, también un bus, publica
  siempre `inputGainDb` (antes del primer plugin), en dB, de −24 a +12 (WS-229 b; hasta la beta.20, +24) y `0.0` por defecto; **no** es `gainDb` (el fader).
  Los deltas son los de siempre (`/channels/ch1/inputGainDb`). Un cliente que no conoce la clave la ignora; para uno que se
  conecta a un motor anterior la clave falta (no la muestra). No forma parte de los snapshots: ni `snapshot.save` ni
  `snapshot.update` la guardan ni `snapshot.recall` la aplica (P1 de WS-211, por defecto).
  **WS-215: la ganancia de salida de la cadena (`chainOutGainDb`) se retiró** (la hace el fader). El estado ya no la
  publica; la beta.17 y la beta.18 la publicaban en cada canal. Un cliente que la espere la verá faltar: debe tratarla como
  0 dB y no exigirla para enseñar la ganancia de entrada.
- `network` (WS-037): `lan` = el servidor escucha en `0.0.0.0` (si no, sólo en 127.0.0.1); `port` = puerto real (HTTP y
  WebSocket); `addresses` = IPv4 de las interfaces activas de la máquina (sin loopback ni 169.254.x.x) para armar la URL
  `http://<dirección>:<port>/` del remoto. Se refresca al arrancar, con `network.set` y al conectarse la UI local. El
  ajuste `lan` se guarda en `prefs.json` de la carpeta de datos del usuario (no en la sesión).
- Valores de un snapshot (WS-025 b): `snapshots.<id>.channels.<chN>` `{gainDb, mute}`, `.plugins.<plN>` `{bypass, params:
  {<paramId>: valor 0..1}}` y `.sends.<ndN>` `{gainDb, mute}`. Un objeto vacío si no guarda nada de ese tipo. El motor
  quita de los snapshots lo que ya no existe (plugin, canal o envío borrado). Como en los canales y envíos vivos, un
  `gainDb` de −60 o menos es silencio (WS-186, ver `channel.set`) y el máximo es +6 dB: un valor guardado por encima
  carga saturado a +6 con el aviso `session.gainOutOfRange` (WS-188).
- `channels.<id>.solo` (WS-025 b): el canal está en solo. Es estado de ejecución del motor, no se guarda en la sesión ni
  la ensucia, y se vacía al crear o abrir una sesión; varios canales pueden estar en solo a la vez. El audio lo aplica el
  grafo (WS-056): silencia los demás canales sin tocar su `mute`.
- `channels.<id>.listenInput` (WS-219 b2, ADR-0018): algún cliente mantiene «Escuchar entrada» en el canal (`channel.listenInput`):
  mientras sea `true` el canal suena sin su cadena. Siempre presente (`false` por defecto). Estado de ejecución del
  motor: no se guarda en la sesión ni la ensucia, no entra en snapshots ni en cues, y se vacía al crear o abrir una sesión
  y al borrar el canal.
- `listen` y `solo` (WS-252 b): el bus de escucha por el que suenan los solos y los canales en solo; ver «Bus de escucha»
  en la sección 6 (`designated`, `outputs`, `point`, `levelDb`, `available`, `reason`, `missing`, `overlapping`,
  `freeOutputs`; `solo.active`, `solo.routing`). Siempre presentes. La escucha se guarda en la sesión; los solos no.
- `plugins.<id>.listenBypass` (WS-220 a): algún cliente mantiene «Escuchar sin plugin» en el plugin (`plugin.listenBypass`):
  mientras sea `true` el plugin se procesa como en bypass. Aparte de `plugins.<id>.bypass`, que **no cambia**: es el
  guardado en la sesión. Siempre presente (`false` por defecto). Estado de ejecución del motor: no se guarda en la
  sesión ni la ensucia, no entra en snapshots ni en cues, y se vacía al crear o abrir una sesión, al quitar o mover el
  plugin y al borrar su canal.
- `session.latencyBudgetMs` (WS-048 a): presupuesto de latencia por canal en ms; `0` = sin presupuesto. El motor sólo lo
  guarda en la sesión (clave raíz `latencyBudgetMs`, omitida si vale 0) y lo publica; no lo aplica: la UI avisa al
  insertar un plugin que lo supere. Se cambia con `session.set`.
- `plugins.<id>.sidechainChannels` (WS-025 b): ancho del bus de sidechain con el que se preparó el plugin; `0` = sin bus
  (`routing.noSidechain` si se le conecta una key), `null` = aún no se sabe (plugin sin instanciar o sesión sin esa
  información).
- Metadatos de parámetro (WS-025 b): cada parámetro publica siempre `unit` (`""` si no hay), `default` (0..1), `steps`
  (0 = continuo) y `flags`, una lista de `automatable`, `discrete`, `boolean`, `readOnly`, `hidden` y `bypass`. Salen de
  la instancia del plugin; un parámetro sin esa información publica `unit ""`, `default 0`, `steps 0` y
  `["automatable"]`.
- `engine.showLocked` (WS-025): el modo SHOW del motor está activo. No se guarda en la sesión: lo cambia `show.set`.
- `engine.panic` (WS-050 a): botón de pánico, `{"on": bool, "since": ms | null}`. Con `on` cada canal activo da su
  entrada una sola vez en su salida, en seco y con el PDC del canal, y los envíos a bus quedan en silencio (ver
  `panic.set`, WS-050 c). `since` es el reloj monótono del motor (ms desde que arrancó) en el momento de activarlo y
  `null` si está desactivado; el mismo reloj llega en cada
  `pong` (`clockMs`), así que la UI calcula "activo desde hace N s" como `clockMs − since` más el tiempo local desde ese
  `pong`. No se guarda en la sesión ni en los snapshots, `session.load`/`session.new` no lo quitan y un cliente que se
  conecta después lo ve en su `state.full`.
- `gesture`: `null`, `{"source": "plugin"}` o `{"source": "client", "clientId": 9}` mientras alguien arrastra el control.
- `engine.audio.state`: `closed`, `starting`, `opening` (WS-060 b), `running`, `deviceLost`, `error`.
  `effectiveBufferSize` sale de la cadencia medida tras abrir: el driver puede no cumplir el buffer pedido
  (SPIKE-juce-host, riesgo 1).
- `engine.audio.inputDevice` / `outputDevice` / `device` (WS-022): entrada y salida por separado (WASAPI y DirectSound
  las separan; en ASIO son el mismo nombre) y la descripción del dispositivo abierto, con la misma forma que el
  resultado de `audio.describeDevice` (`method: "openDevice"`); no aparecen mientras no haya dispositivo abierto.
  `deviceName` se mantiene: es la salida, o la entrada si no hay salida.
- `engine.audio` con audio real (WS-056; es el `io` que lee la pantalla I/O). `state` pasa por `starting` mientras se
  cargan los plugins de la sesión y por `opening` mientras se sonda y se abre un dispositivo (al arrancar, con
  `audio.setDevice`, con una sesión que pide otro y al reabrir por canales; WS-060 b), y queda en `running`,
  `deviceLost` (el motor lo reintenta) o `error` (sólo cuando no hay nada abierto). Durante `opening`, `backend` y
  `deviceName` son los pedidos y `device` es `null`; `sampleRate` y `bufferSize` reflejan siempre lo abierto: los del
  anterior mientras sigue sonando (la sonda) y, sin nada abierto (mientras el hilo abre o tras un fallo), los de la
  preferencia de la sesión, como con `closed`; nunca los de un dispositivo que falló. `lastError` = texto del último
  fallo de apertura o del driver (`null` si no hay): una apertura correcta lo deja vacío; tras un fallo que volvió al
  anterior, `state` es `running` y `lastError` sigue con el motivo hasta la siguiente apertura correcta. **`lastErrorCode` y
  `lastErrorArgs` (WS-334 fase 3a, opcionales):** cuando el texto lo escribió el propio motor, llegan a la vez con el mismo
  `lastError` (que no cambia, para los clientes anteriores): `lastErrorCode` es `audio.lastError` y `lastErrorArgs` es
  `{"cause": {"code": "device.noOutput", "args": {…}}}`. El cliente compone `engine.status.<lastErrorCode>` con `lastErrorArgs`
  (la plantilla es sólo `{cause}`) y la causa con `engine.cause.<code>`; ver «Textos libres del estado» en la sección 7. Un
  texto del driver o del sistema (el `openError` de JUCE, el texto de una excepción) y el que junta dos motivos («…; tampoco se
  pudo volver al anterior: …») no llevan esos campos: se enseña `lastError`. `openMs` (WS-060 b) = lo que tardó el último `open()` en el hilo de
  dispositivos, con la vuelta al anterior si la hubo (`null` si aún no hubo ninguno). `numInputs`/`numOutputs`
  = canales físicos abiertos de verdad: los que usa la sesión recortados a los del dispositivo (ninguno = los dos
  primeros); si un comando usa un canal físico que el dispositivo tiene pero no está abierto, el motor reabre.
  WS-112, para atribuir saltos y xruns, medidos en el callback con el reloj monotónico (sin asignar ni bloquear):
  `maxGapNs` = mayor intervalo entre inicios de callback y `maxCallbackNs` = callback más largo, ambos de la última
  ventana completa de 1 s (la lleva el propio hilo de audio; cambian como mucho una vez por segundo); `peakGapNs` y
  `peakCallbackNs` = lo mismo desde que se abrió el dispositivo o desde el último `audio.resetXruns`. En
  nanosegundos; el periodo del buffer es `bufferSize / sampleRate` (1,333 ms con 64 a 48 kHz) y un `callbackGaps`
  cuenta un hueco de más de 2 periodos.
  `driverXruns`, `overruns` y `callbackGaps` cuentan **en bruto** (no cambian con WS-153): xruns que informa el driver
  desde la apertura (JUCE: discontinuidades de la entrada en WASAPI, `kAsioOverload` en ASIO, su estimación en
  DirectSound), callbacks más largos que su periodo y huecos de más de 2 periodos, desde la apertura o el último
  `audio.resetXruns`.
  Contadores (`cpuLoad`, `driverXruns`, `overruns`, `callbackGaps`, los cuatro anteriores y `xruns`, WS-153) refrescados como mucho 4 veces por segundo
  (`kAudioStatusRefreshHz`) para no inundar de deltas; `cpuLoad` con dos decimales. `render`: `nonFiniteOutputs`
  (bloques con NaN/Inf saneados a 0 a la salida de algún plugin), `oversizeBlocks` (bloques del driver mayores que el
  buffer, troceados), `recallRetries` (recalls reenviados a un plugin que se reinició y los perdió, WS-014) y
  `graphGeneration` (generación del grafo vivo; sólo cambia al recompilar). Con el motor sin audio (`--audio=off`, los
  tests de protocolo y el selftest) `engine.audio` sigue como en WS-017/022: `closed` y sin `render` ni `loopback`
  (`xruns` sale con todo a 0, `since` y `last` a `null`).
- `engine.audio.xruns` (WS-153): los **cortes de audio** clasificados, que son lo que enseñan la UI y el remoto.
  `total` = `overload` + `late` + `driver`. Desde `since` (apertura del dispositivo, recuperación o
  `audio.resetXruns`):
  - `overload`: callbacks más largos que su periodo (proceso del host y de los plugins; también un hilo expulsado
    dentro del callback).
  - `late`: llamada tardía del sistema, hueco de más de 2 periodos y hasta 1 s entre inicios de callback. Tras una
    sobrecarga, el hueco sólo cuenta como `late` si, quitando lo que duró ese callback, la espera pasa de 2 periodos
    (si no, es su consecuencia: regla 1).
  - `driver`: cortes que avisa el driver y que no coinciden con ninguno del callback (sucesos; cuántos xruns hubo va en
    cada entrada del historial).
  - `startup`: una sobrecarga, una llamada tardía o un corte del driver dentro de la **ventana de gracia** de 2 s que se
    rearma en cada arranque del stream (abrir el dispositivo, recuperarlo y el rearranque al conectar el grafo). No
    cuenta en `total`.
  - `interruptions`: huecos de más de 1 s (suspensión del equipo, sistema parado), **también dentro de la gracia**:
    la interrupción manda sobre `startup`. Tras una sobrecarga, con la misma regla que `late`: sólo si la espera sin ese
    callback pasa de 2 periodos. No cuenta en `total`.

  **Deduplicación** (un mismo suceso cuenta una vez):
  - (1) El hueco que sigue a una sobrecarga es su consecuencia y no suma, salvo que, quitando lo que duró ese
    callback, la espera hasta el siguiente pase de 2 periodos. Una llamada tardía seguida de una sobrecarga en el mismo
    callback suma las dos: son dos causas.
  - (2) Un incremento del contador del driver leído en T ocurrió entre la lectura anterior y T. Si en ese intervalo,
    ensanchado 250 ms por cada lado, hay un corte del callback, es el mismo suceso: se anota en su `driverXruns` y no
    suma.
  - (3) Si no lo hay, sale como corte `driver` cuando la ventana ya pasó, así que puede publicarse hasta ~300 ms más
    tarde. Varias lecturas seguidas de un mismo parón (hasta 1 s) son un solo corte. Si se acumulan 32 lecturas sin
    clasificar, la más antigua se clasifica en el acto: ningún corte hereda xruns de otro parón.

  Campos:
  - `since` = `{atMs, wallTimeMs, wallTime, reason}`, con `reason` `open` | `user` | `deviceRestored`, o `null` antes
    de la primera apertura. `atMs` va en el reloj de `pong.clockMs`, `wallTimeMs` en ms desde 1970 UTC y `wallTime` es
    la hora local legible.
  - `last` = el corte más reciente del historial (la misma forma que una entrada de `audio.xrunLog`), o `null`.
  - `lastSeq` = `seq` de la última entrada del historial (cortes y marcas): si cambia, hay entradas nuevas en
    `audio.xrunLog`.

  La UI de escritorio y el remoto enseñan `total`. Con un motor anterior, sin `xruns`, enseñan `overruns` +
  máx(`driverXruns`, `callbackGaps`).
- `engine.audio.loopback` (WS-054): la última medida de latencia real con un cable de una salida a una entrada (ver
  `audio.loopback.start`). `phase`: `idle` (sin medir, o la última se canceló o se perdió: `error` dice por qué; con forma
  (WS-334 3a) lo acompañan `errorCode` (`audio.loopbackError`) y `errorArgs`, opcionales),
  `measuring`, `done` o `noSignal` (no volvió el impulso: falta el cable o la entrada es otra). `id` = número de la
  medida (0 = nunca), `output`/`input` = canales físicos desde 1. Con `done`: `latencySamples`/`latencyMs` = vuelta
  completa medida (mediana de `repetitions` repeticiones, cada una en `measurementsSamples`, `spreadSamples` = máximo −
  mínimo); `reportedInputSamples`/`reportedOutputSamples`/`reportedMs` = lo que informa el driver (en JUCE ya incluye un
  buffer por lado: WASAPI suma el buffer a la latencia del dispositivo, CoreAudio suma latencia, safety offset y
  `BufferFrameSize`, ASIO da lo de `ASIOGetLatencies`, que por especificación incluye el buffer); `bufferSamples` = el
  buffer efectivo, ya contado en lo informado; `hostAddedSamples` = medido − (`reportedInputSamples` +
  `reportedOutputSamples`): lo que nadie declara (búferes del host o un conversor que el driver no informa; negativo si
  el driver informa de más). Con `done` y `noSignal`: `peakDb` (pico de llegada más bajo, o el máximo recibido sin
  señal), `noiseFloorDb` (pico del fondo sin DC medido antes del impulso) y `confidenceDb` (pico sobre fondo). Los
  campos que no aplican a la fase van a `null`.
- Latencias (WS-056). `channels.<id>.latencySamples` = latencia total del canal medida a la entrada de su salida física
  (cadena + compensación del PDC; sin salida física, a la salida de su trim) y `compensationSamples` = la parte que
  añade el PDC para alinearlo con los canales que comparten salida (en Free se alinean las salidas que comparten canal
  físico; ADR-0006). `plugins.<id>.latencySamples` = la que declara la instancia (0 si no hay instancia; WS-271: también
  0 mientras la instancia está `loadFailed` por no dejarse preparar con el formato del dispositivo, porque suena en seco
  y el grafo la cuenta así).
  `latency` = informe del grafo vivo para la vista Cadena (WS-044 b): `generation` (= `engine.audio.render.graphGeneration`),
  `maxOutputSamples` (la mayor latencia en una salida física), `nodes` (llegada de la señal a cada nodo, `in` en sus
  puertos ya alineados y `out` tras la latencia del plugin; claves `chN.in`, `chN.pre`, `chN.trim`, `chN.out`, `plN`,
  `ndN`) y `delays` (cada conexión en la que el PDC inserta retardo: `from`, `to`, `samples` y `port: "sidechain"` si
  va a la key). Un cambio de latencia en caliente (el plugin la cambia solo) recompila el PDC tras `kLatencySettleMs`
  (100 ms) y publica un delta con la generación nueva.
- `plugins.<id>.instance` (WS-056): estado de la instancia en el motor. `ready` (suena), `loading` (AU asíncrono: suena
  en seco hasta que llega), `notInCatalog` (el catálogo de plugins de esta máquina no lo conoce: en seco; con el
  catálogo vacío, nunca escaneado, `missing` sigue en `false`, como en WS-013), `loadFailed` (no se pudo crear; o,
  desde WS-268, no se pudo preparar con el formato del dispositivo abierto: suena en seco, su `latencySamples` vale 0
  mientras dure (WS-271) y vuelve a `ready` solo cuando una apertura posterior lo prepara), `layoutUnsupported` (no acepta el ancho del canal), `formatUnavailable` (formato no disponible en este SO, p. ej. AU fuera de macOS) o
  `none` (sin instancia: inactivo por límite de edición o canal inactivo). `hasEditor` sale de la instancia y
  `nonFiniteBlocks` cuenta sus bloques con NaN/Inf saneados. El motor nunca describe archivos de plugin (eso es el
  escáner, ADR-0004 §4): sólo instancia lo que está en el catálogo, por formato + `uid`.
- `plugins.<id>.thumbnail` (WS-086 b, ADR-0009): siempre presente. `null` o `{revision, width, height, source}`: los
  metadatos de la miniatura del editor del plugin, nunca la imagen (se pide con `plugin.thumbnail`, sección 6).
  `source` es `live` si la imagen es de esta instancia y `catalog` si es la última vista de ese tipo de plugin
  (formato + `uid`), que el motor guarda en disco entre arranques; `width` y `height` son los de la imagen maestra
  (como mucho 640 px de ancho). Sin audio real (procesador nulo) es siempre `null`. Las sesiones `.backline` no guardan
  miniaturas.
- `plugins.<id>.editorSize` (WS-115): siempre presente. `null` (sin instancia, sin editor o aún sin medir) o
  `{width, height, resizable, minWidth, minHeight, maxWidth, maxHeight, scalable}`: el tamaño natural del editor del
  plugin y sus límites, en píxeles lógicos, a escala 1, **sin** la barra de host ni el marco nativo. Un editor no
  redimensionable tiene `min* = max* = width/height`; en uno redimensionable `maxWidth`/`maxHeight` = 0 es «sin
  límite». `scalable`: admite escala de contenido (VST3 `IPlugViewContentScaleSupport`, CLAP `gui.set_scale` en Windows)
  y no la rechazó al probarla con la ventana abierta (`false` = el ajuste nunca la usa: recorte). Lo da la ventana al
  **primer `editor.open`** de ese tipo de plugin (sin coste: el editor ya se crea para abrirlo) y queda en la caché del
  catálogo (`catalog.json`, por formato + `uid` + versión); desde entonces se publica en cuanto el plugin carga, **antes**
  de abrir el editor. Un archivo de plugin nuevo o cambiado pierde la caché. Medirlo en frío al cargar (crear el editor
  sin ventana, leerlo y destruirlo) cuesta 236-290 ms la primera vez en un proceso con VST3 reales (TDR Nova, Pro-Q 4,
  UA; medido en el motor), por encima de los 150 ms admitidos, así que está desactivado
  (`EngineOptions::coldEditorMeasure`). Los clientes tratan `null` como «desconocido»: el motor hace caber el editor
  igualmente.
- `control` (WS-018): control externo. `map` es la clave `control` de la sesión con los bindings indexados por id
  (`bindingOrder` fija el orden); el `trigger.midi` de cada snapshot actúa además como binding implícito PC -> recall y
  no aparece en `bindings`. `source` es `tipo:canal:número[:bBanco]` (`pc`, `note`, `cc`; canal 1-16 o `*` = omni;
  banco = CC0*128 + CC32, sólo para `pc`). `action.kind`: `recallSnapshot` (`snapshot`), `stepSnapshot` (`step` +1/-1,
  dando la vuelta: tras el último va el primero y al revés), `setParam` (`node`, `param`, `min`, `max`, `inverted`), `setBypass` (`node`), `setMute`
  (`channel`) y `panic` (WS-050 a, sin campos: `panic.set`; con `note` es momentáneo, on al pulsar y off al soltar, con
  `cc` on desde 64 y off por debajo, con `pc` alterna). `learn.armed`: hay un MIDI learn esperando mensaje (caduca a los 30 s). `midiOpen`/`oscOpen`: el
  dispositivo y el socket están abiertos; `oscPort` es el puerto UDP real. `dropped`: mensajes de control perdidos por
  cola llena. `lastError`: texto del último fallo (dispositivo MIDI inexistente, puerto OSC ocupado, acción que no se
  pudo aplicar) o `null`; con forma (WS-334 3a) lo acompañan `lastErrorCode` (`control.lastError`) y `lastErrorArgs`
  (`{"cause": {…}}`, `engine.cause.control.*`), opcionales. La lista de dispositivos MIDI no va en el estado: llega con el comando `control.devices`
  (sección 6). Una ráfaga de CC (un fader que manda decenas por segundo) publica un solo `delta` por `pump()` con el
  último valor. Direcciones OSC de entrada: `/ws/snapshot/recall i` (parte numérica del id, sn3 = 3),
  `/ws/snapshot/step i`, `/ws/param/<nodeId>/<paramId> f` (0..1); de salida: `/ws/snapshot/active i s`.
- `editors`: ventanas de editor que existen en el motor, por `nodeId`, con `visibility` `visible` u `hidden` y `frame`
  (WS-086 b: `native` o `none`, el marco con el que se creó la ventana; ver `editor.open`). WS-115: `scale` (escala de
  contenido aplicada, 1 = natural), `clipped` (el editor no cabe y se ve recortado con barras de desplazamiento) y
  `fitBy` (`none`, `resize`, `scale` o `clip`: el mecanismo que lo hizo caber; ver «Ajuste del editor»). WS-123:
  `owner`, la ventana dueña de la del editor (HWND como número, leído del SO al publicar; 0 = ninguna; ver «Editor con
  dueño»). WS-134: `window`, el HWND actual de la ventana del editor (número, 0 = sin ventana), leído del
  SO igual que `owner`; WS-242: en macOS es el `windowNumber` de la ventana (global en el servidor de ventanas; antes
  salía el puntero del `NSView`, sin uso fuera del motor) y `owner` es siempre 0. Cambia cuando el motor recrea la ventana (WS-126, escala rechazada): léelo del estado antes
  de capturar o de colocar algo respecto a ella, no uses el `window` de `editor.open`/`editor.show`, que queda
  obsoleto. Un editor oculto retiene su memoria; `editor.close` lo destruye. Con audio real (WS-056) los `editor.*` actúan sobre la
  instancia del plugin; sin instancia o sin editor responden `plugin.noEditor` (también `editor.close`). Las flechas de
  la barra del editor recorren la cadena del canal y su botón de bypass equivale a `plugin.bypass`. Quitar, sustituir o
  re-instanciar un plugin, o cambiar de sesión, cierra antes su editor.

## 4. `delta`

Subconjunto de JSON Patch (RFC 6902: `add`, `replace`, `remove`) con rutas JSON Pointer sobre el documento de
estado. `revision` sube de uno en uno; si el cliente ve un salto, envía `state.get`. `cause` aparece cuando el cambio
lo provocó un comando (`{"clientId", "id"}`) o el control externo (`{"source": "midi"}` o `{"source": "osc"}`, sin
`clientId` ni `id`; WS-018). Las miniaturas nuevas de los editores llegan en su propio delta con `{"source":
"thumbnail"}` (WS-086 b), después de los demás cambios del mismo ciclo. Los cambios de parámetros se agregan cada 20 ms
(`kDeltaFlushIntervalMs`).

Desde WS-107 el motor calcula el delta de forma incremental (`StatePublisher`, `core/src/engine/`): el documento que
resulta es el mismo, pero la granularidad de las operaciones puede variar. Un valor de parámetro llega como `replace` de
la hoja (`/plugins/pl2/params/1001/value`); si cambia la lista de parámetros de un plugin (`plugin.replace`, una sesión
cargada con el mismo id) llegan `replace` de `params` y `paramOrder` enteros, y si cambia la forma de un snapshot,
`replace` de `snapshots.<id>.plugins`. Si el motor no puede aplicar su propio parche (no debería pasar), envía un
`replace` de la raíz (`"path": ""`) con el documento entero. Los clientes aplican el parche tal cual, sin suponer una
granularidad concreta.

```json
{"type": "delta", "data": {"revision": 1235, "cause": {"clientId": 7, "id": 42}, "ops": [{"op": "replace", "path": "/plugins/pl2/params/1001/value", "value": 0.55}, {"op": "replace", "path": "/plugins/pl2/params/1001/text", "value": "-21.0 dB"}]}}
```

Recall por Program Change MIDI (la causa es el origen, no un cliente):

```json
{"type": "delta", "data": {"revision": 1237, "cause": {"source": "midi"}, "ops": [{"op": "replace", "path": "/activeSnapshot", "value": "sn2"}, {"op": "replace", "path": "/channels/ch1/gainDb", "value": -6.0}]}}
```

Cambio hecho en el editor del propio plugin (sin `cause`) y plugin añadido por otro cliente:

```json
{"type": "delta", "data": {"revision": 1236, "ops": [{"op": "replace", "path": "/plugins/pl2/params/1001", "value": {"name": "Band 1 Threshold", "value": 0.7, "text": "-14.0 dB", "unit": "dB", "default": 0.5, "steps": 0, "flags": ["automatable"], "gesture": {"source": "plugin"}}}, {"op": "add", "path": "/channels/ch2/chain/0", "value": "pl3"}, {"op": "replace", "path": "/limits/pluginInstances/used", "value": 2}]}}
```

## 5. `result`

Llega después de los deltas del comando; `revision` es la del estado ya con el comando aplicado.

```json
{"type": "result", "id": 50, "data": {"ok": true, "revision": 1240, "data": {"nodeId": "pl3"}}}
```

```json
{"type": "result", "id": 51, "data": {"ok": false, "revision": 1240, "error": {"code": "limit.pluginInstances", "message": "Has alcanzado el límite de 5 plugins de esta edición. Quita un plugin para añadir otro.", "details": {"used": 5, "max": 5}, "args": {"max": 5}}}}
```

**`error.args` (WS-334 fases 2a1, 2a2 y 2a3, ADR-0019 §9).** Igual que `args` en los avisos (sección 7): objeto JSON plano con lo que un
cliente necesita para componer el texto en su idioma. El cliente toma la clave `engine.error.<code>` (o
`engine.error.<code>.<form>` si `args` trae `form`) de `i18n/engine/<idioma>.json` y rellena sus marcadores. `message` siempre
va en español como respaldo (CLI, informe, clientes antiguos y errores sin forma). `args` es **propio**: `details` sigue
siendo dato para la lógica del cliente (`{"used": 5, "max": 5}`) y no se reutiliza. Opcional: sólo se escribe si no está vacío
y se lee como un objeto (otro tipo se ignora sin perder el resto del error); vale en `result.error` y en el `error` del
saludo. Los datos que no se traducen (ids como `pl2` o `ch3`, el nombre de un plugin) van tal cual como texto; un error sin
nombre de plugin («un plugin») no manda `args`. `form` es un nombre reservado: ningún marcador de plantilla se llama así. Las plantillas en español están en
`core/src/protocol/EngineTexts.cpp` (tabla única de avisos y errores), y un
test (`ws334 engine text forms: es catalog equals the engine templates`) comprueba que coinciden con `es.json` y que el
catálogo reconstruye `message`.

Errores con `args` hoy (fases 2a1, 2a2, 2a3 y 3a): `routing.cycle` (formas: base, `busSelf`, `output`), `routing.noSidechain`, `routing.notLinear`,
`routing.badEndpoint` (formas `notInChain`, `sourcePreTrim`, `targetNotAllowed`, `sidechainNotPlugin`, `tapOtherInput`,
`nodeNotSum`, `nodeNotSumOfChannel`, `lastConnection`, `nodeHasBranches`, `notBus`, `anchorPreTrim`, `anchorOtherChannel`,
`parallelNoInput`, `parallelNeedsPlugin`, `parallelNoPorts`), `routing.listenOverlap` (base, `channels`, `channelsMore`),
`plugin.loadFailed` y `plugin.layoutUnsupported` de `plugin.load`/reconciliación (con causa `engine.cause.*` o forma `noCause`),
`limit.channels` (base y `inactive`: el canal pasa del límite de la edición), `limit.pluginInstances` y `limit.remoteClients`
(`args.max`). Fase 2a2: `notFound.channel`, `notFound.node` (base e `inChannel`), `notFound.snapshot`, `notFound.param`,
`notFound.plugin`, `notFound.blacklist`, `notFound.connection` y `notFound.endpoint` (`channel`, `plugin`, `nodeInChannel`,
`node`, `notInAnyChain`), con los ids como datos (`channel`, `node`, `snapshot`, `param`, `binding`: `ch2`, `pl1`, `nd3`, `sn4`,
`bd5`); `control.invalidSource`, `control.notFoundBinding`, `control.deviceNotFound` y `control.oscPortBusy` (fase 2a3: formas
`inPortBusy` con `port`, `receiveFailed` con `port` y `outputFailed` con `host`, `port` y `inPort`; la base, con `port`, sólo sale
si el motor no sabe cuál de las tres falló; el texto que escribe `Osc.cpp` sigue en el registro); `session.nothingToRevert`,
`session.readOnly` (base y `targetNewer`) y `session.io` (formas `noPath`, `openFailed`, `saveFailed`, `reportFolder`,
`reportWrite`, `chainWrite`, `fileOpenFailed`, `notRfxChain`; `path` es un dato). `reason` (fase 2a3) es **una causa**
`{"code", "args"}` cuando la escribe el motor, y el cliente la compone con `engine.cause.*` igual que `{cause}`:
`engine.cause.io.*` (`createFolder` y `backupFailed`/`renameFailed` llevan `detail`, el texto del sistema, que no se traduce;
`openTemp`, `writeTemp`, `flushTemp`, `interrupted`) para las escrituras a disco (`saveFailed`, `reportWrite`, `chainWrite`) y
`engine.cause.session.fileUnreadable` (forma `open` o `read`) para `openFailed`. Cuando el motivo es del sistema
(`reportFolder`), `reason` es texto y no se traduce. Si es un problema del contenido del archivo de sesión (JSON mal formado,
esquema, tipos), `reason` es por ahora el texto del motor en español, sin forma: pasa a tener forma en la fase 4 (avisos de
carga `session.*`). `show.locked` (base y `module`);
`engine.busy` (`scanRunning`, `loopbackRunning`, `loopbackNotReady`, `stopping`); `plugin.noEditor` (`noWindows`, `noEditor`,
`createFailed`, `notOpen`); `plugin.noThumbnail` (base y `noRole`); `channel.inputNotAudible` (con `channel` sólo si el canal
tiene nombre propio; sin él, «Canal 3» y sin `args`); y los `protocol.badMessage` que la interfaz puede provocar con una
carrera (`listenNoOut`; fase 2a3: `slotRange` e `indexRange` con `max`, `loopbackOutputClosed` con `output` y `open` y
`loopbackInputClosed` con `input` y `open`) o, por seguridad, un valor fuera de rango (`latencyBudgetRange`: la interfaz sólo ofrece valores fijos). **No llevan `args`, y es deliberado:** los demás errores de un
cliente mal hecho (`protocol.*`, campos ausentes o fuera de rango, incluida la cola de órdenes llena de `engine.busy`),
`protocol.unknownType`, `internal`, `auth.*` y `protocol.versionMismatch` (los dos clientes ya los
traducen), y el texto del compilador del grafo con ids (`commitErrorInfo`: «El audio rechazó el cambio: …»; su `routing.cycle`,
`routing.badEndpoint` y `plugin.layoutUnsupported` salen sin `args`). El mismo código puede llegar con y sin `args`: sin ellos,
el cliente muestra `message`.

`audio.deviceFailed` (fase 3a): la forma base lleva `{"cause": …}` con **una causa** del motor (`engine.cause.device.*`, p. ej.
`device.noOutput`, `device.rateUnsupported`, `asio.noDriver`); el mensaje es exactamente la causa. Un fallo con texto del driver
(`openError` de JUCE) no lleva `args`. Formas fijas: `noRole`, `noAudio`,
`noOpenDevice` y `noDuplex` (sin marcadores) y `timedOut` (`cause`, la de la sonda: `device.timedOut` o `device.stuck`).

## 6. Comandos

Todos llevan `id`. Los marcados con † los atiende el propio servidor, no el motor.

| `type` | `data` | `result.data` si ok |
|---|---|---|
| `param.set` | `nodeId`, `paramId`, `value` | — |
| `param.gesture` | `nodeId`, `paramId`, `phase` (`begin`/`end`) | — |
| `plugin.load` | `channelId`, `slot`?, `ref` (`format` + `uid`), `place`? (WS-202: `{"after": …}` o `{"parallelWith": "plN"}`, excluyente con `slot`) | `nodeId` (cuando ya suena), `joinId` (WS-202, sólo con `parallelWith`: la unión, `ndN` o `"pre"`), `latencySamples` (WS-048 a: latencia real de la instancia; `null` si aún no está lista) |
| `plugin.remove` · `plugin.bypass` · `plugin.rename` | `nodeId` + `bypass` / `label` | — |
| `plugin.move` | `nodeId`, `channelId`, `slot` | — |
| `plugin.replace` | `nodeId`, `ref` | — |
| `plugin.copy` (WS-025 b) | `nodeId`, `channelId`, `slot`? | `nodeId` (el nuevo) |
| `editor.open` | `nodeId`, `bounds`, `display`, `fullscreen`, `focus`, `frame`? (`native`/`none`, WS-086 b), `fit`? (`auto`/`none`, WS-115), `maxScale`? (0,5 a 2, 1), `ownerWindow`? (HWND de la app, sólo UI local en Windows, WS-123) | `foreground`, `window` (sólo UI local en Windows, WS-086 b; y en macOS, `windowNumber`, WS-242) |
| `editor.show` · `editor.hide` · `editor.close` | `nodeId` (+ `focus`, y opcionales `bounds`, `display`, `fullscreen` en `show`, WS-063; `fit` y `maxScale` con ellos, WS-115; `ownerWindow`? en `show`, WS-123) | `foreground` y `window` en `show` |
| `plugin.thumbnail` (WS-086 b) | `nodeId` o `ref` (`format` + `uid`), `maxWidth`? (32 a 1280, 320), `refresh`? | `thumbnailRevision`, `width`, `height`, `source`, `mime`, `data` (JPEG en base64) |
| `snapshot.save` | `name` | `snapshotId` |
| `snapshot.update` · `snapshot.recall` · `snapshot.delete` | `snapshotId` | — |
| `snapshot.rename` · `snapshot.move` · `snapshot.setTrigger` | `snapshotId` + `name` / `index` / `midi` (o `null`) | — |
| `snapshot.setColour` (WS-025 b) | `snapshotId`, `argb` | — |
| `snapshot.setKeyTrigger` (WS-025 b) | `snapshotId`, `key` (`""` = ninguna) | — |
| `channel.solo` (WS-025 b) | `channelId`, `solo` | — |
| `channel.listenInput` (WS-219 b2) | `channelId`, `on` | `leaseMs` (sólo con `on: true`) |
| `plugin.listenBypass` (WS-220 a) | `pluginId`, `on` | `leaseMs` (sólo con `on: true`) |
| `listen.set` (WS-252 b) | `out`? (1 o 2 salidas), `point`? (`pfl`/`afl`), `gainDb`? (hasta +6) | — |
| `listen.clear` (WS-252 b) | — | — |
| `audio.resetXruns` (WS-025 b) | — | `applied` |
| `audio.xrunLog` (WS-153) | `sinceSeq`? (0 = todo lo que queda) | `entries`, `lastSeq`, `dropped`, `since`, `capacity` |
| `system.processes` (WS-159) | `top`? (1 a 50, 15), `sort`? (`cpu`/`memory`, `cpu`) | `supported`, `warmingUp`, `sort`, `intervalMs`, `sampledAtMs`, `wallTimeMs`, `wallTime`, `cpuTotalPercent`, `processes` |
| `audio.loopback.start` (WS-054) | `output`?, `input`? (físicos desde 1), `levelDb`? (−40 a −6) | `id`, `output`, `input` |
| `audio.loopback.cancel` (WS-054) | — | `cancelled` |
| `channel.add` | `name`, `in` (1 o 2 puertos, desde 1, sin repetir: WS-217, como `channel.set`), `out` | `channelId` |
| `channel.remove` · `channel.set` | `channelId` + campos opcionales (WS-165: `outBus`? y `busRole`?; WS-211: `inputGainDb`?, de −24 a +12 dB (WS-229 b: una orden con más de +12 se rechaza, como antes con más de +24); WS-215: `chainOutGainDb` se ignora con el aviso `channel.chainOutGainRetired`) | — |
| `channel.move` (WS-135) | `channelId`, `index` (0 = primero, sobre toda la lista de canales y buses) | — |
| `session.new` · `session.load` · `session.save` | `name`? (WS-348, sólo `session.new`) / `path` / `path`? | — |
| `session.revert` (WS-249 a) | — | — (error `session.nothingToRevert` si la sesión no viene de un autoguardado) |
| `session.recent.remove` (WS-249 a) | `path` | — |
| `session.recent.clear` (WS-249 a) | — | — |
| `session.set` (WS-048 a) | `latencyBudgetMs`? (0 a 1000 ms; 0 = sin presupuesto) | — |
| `audio.listDevices` · `audio.setDevice` | `backend`?, `detail`? / dispositivo | `backends` / — |
| `audio.describeDevice` (WS-022) | `backend`, `inputDevice`?, `outputDevice`? | descripción (ver abajo) |
| `plugins.catalog` (alias `plugins.list`) | — | `plugins` (cada uno con `thumbnail`, WS-086 b) |
| `scanner.start` (alias `plugins.scan`) | `formats`?, `extraPaths`?, `rescanAll`? | — |
| `scanner.cancel` | — | — |
| `scanner.blacklist` | — | `files` (`[{path, reason, when}]`) |
| `scanner.unblacklist` | `path` | `removed` |
| `routing.connect` · `routing.disconnect` | `channelId`, `from`, `to`, `port`? (`main`/`sidechain`) | — |
| `routing.addNode` | `channelId`, `kind` (`sum`) | `nodeId` |
| `routing.removeNode` | `channelId`, `nodeId` (WS-217: puentea su única entrada a sus destinos; con dos o más entradas responde `routing.badEndpoint`) | — |
| `routing.toLinear` | `channelId` | — |
| `send.add` | `channelId`, `to` (`{bus}` o `{sidechain}`), `pre`?, `gainDb`? y `mute`? (iniciales, WS-161), `from`? (toma, WS-165) | `nodeId` |
| `send.remove` | `channelId`, `nodeId` | — |
| `send.set` | `channelId`, `nodeId`, `gainDb`?, `mute`?, `pre`?, `to`? (nuevo destino, WS-161), `from`? (nueva toma o `null`, WS-165) | — |
| `channel.addBus` | `name`, `width`, `out`?, `plugin`? y `sendFrom`? (WS-161), `busRole`? y `outFrom`? (WS-165) | `channelId`, `pluginId`?, `nodeId`? |
| `show.set` | `on` | — |
| `panic.set` (WS-050 a) | `on` | — |
| `diagnostics.report` (WS-051 a) | `format`? (`markdown` por defecto o `json`), `includeNotices`? (por defecto `true`) | `format`, `text` |
| `diagnostics.save` (WS-051 a) | `path`? (absoluta), `format`?, `includeNotices`? | `path`, `bytes`, `format` |
| `network.set` | `lan` | — |
| `control.devices` | — | `devices` (`[{id, name}]`) |
| `control.setDevice` | `device` (id o nombre; `""` = ninguno) | — |
| `control.setOsc` | `enabled`, `inPort`, `outHost`, `outPort` | — |
| `control.learn.start` · `control.learn.cancel` | `action`, `label`? / — | — |
| `control.binding.add` | `source`, `action`, `label`? | `bindingId` |
| `control.binding.update` · `control.binding.remove` | `bindingId` + `source`?, `action`?, `label`? / `bindingId` | — |
| `chain.exportRfx` · `chain.importRfx` | `channelId`, `path` (+ `includeState`? en export, `slot`? en import) | `exported` / `imported` y avisos |
| `meters.subscribe`† · `meters.unsubscribe`† | `rateHz`, `points` / — | — |
| `state.get`† | — | — (llega un `state.full`) |
| `engine.shutdown` | `save`, `onlyIfLastUi`? (WS-198) | `kept: true` si no se paró (otra interfaz de escritorio viva) |
| `<module>.<command>` (WS-260 e1) | las de cada módulo del motor que aporta la edición (ADR-0015): tres o más segmentos `[a-z][A-Za-z0-9]*` separados por un punto, el id del módulo (dos o más segmentos) y la orden, hasta 128 caracteres ASCII; siempre con `id` | las del módulo. Sin un módulo activo con ese prefijo: `protocol.unknownType`, como un tipo desconocido (contestada por el hilo de red, con `revision` 0). La Free no tiene módulos |

### Parámetros

```json
{"type": "param.set", "id": 42, "data": {"nodeId": "pl2", "paramId": "1001", "value": 0.55}}
```

```json
{"type": "param.gesture", "id": 41, "data": {"nodeId": "pl2", "paramId": "1001", "phase": "begin"}}
```

### Plugins y editor

```json
{"type": "plugin.load", "id": 50, "data": {"channelId": "ch2", "slot": 0, "ref": {"format": "VST3", "uid": "0F1E2D3C4B5A69788796A5B4C3D2E1F0"}}}
```

```json
{"type": "plugin.remove", "id": 52, "data": {"nodeId": "pl3"}}
```

```json
{"type": "plugin.move", "id": 53, "data": {"nodeId": "pl3", "channelId": "ch1", "slot": 1}}
```

```json
{"type": "plugin.bypass", "id": 54, "data": {"nodeId": "pl2", "bypass": true}}
```

```json
{"type": "plugin.replace", "id": 55, "data": {"nodeId": "pl1", "ref": {"format": "CLAP", "uid": "com.fabfilter.pro-q.4"}}}
```

```json
{"type": "plugin.rename", "id": 56, "data": {"nodeId": "pl1", "label": "EQ voz (sala)"}}
```

```json
{"type": "plugin.copy", "id": 69, "data": {"nodeId": "pl2", "channelId": "ch3", "slot": 0}}
```

`plugin.copy` duplica el plugin (referencia, etiqueta, bypass, estado y valores de parámetros) en `channelId` y responde
`{"nodeId": "pl9"}` con el nuevo; sin `slot` va al final. Mismos errores que `plugin.load` (`limit.pluginInstances`,
canal fuera de la edición, `slot` fuera de rango, `notFound.node`, `notFound.channel`) y también lo bloquea el modo
SHOW. El plugin nuevo no entra en los snapshots que ya existen.

`plugin.load` y `plugin.copy` sobre un canal con routing explícito que es una cadena (`classifyChannel` = lineal) lo
devuelven antes a forma lineal, así el plugin nuevo queda conectado en su sitio.

**`plugin.load {place}` (WS-202, ADR-0013 anexo A).** Aditivo en 1.x: sin `place` el mensaje es el de siempre. `place` es
un objeto con exactamente una de estas claves y la orden es atómica (un solo cambio de grafo; si algo falla no cambian la
sesión, la `revision` ni el audio):

```json
{"type": "plugin.load", "id": 170, "data": {"channelId": "ch2", "ref": {"format": "VST3", "uid": "…"}, "place": {"parallelWith": "pl3"}}}
{"type": "plugin.load", "id": 171, "data": {"channelId": "ch2", "ref": {"format": "VST3", "uid": "…"}, "place": {"after": "pl3"}}}
```

- `parallelWith: "plN"` (plugin del mismo canal): el plugin nuevo recibe las mismas fuentes principales que `plN` (no su
  key). Si `plN` sale por el puerto principal a un único punto que ya suma (un nodo Sum `ndK` o el fin del canal, `pre`),
  el nuevo sale también a ese punto; si no, el motor crea un Sum `ndK`: `plN → ndK`, `nuevo → ndK`, y `ndK` toma los
  destinos principales de `plN`. Respuesta `{"nodeId": "pl9", "joinId": "nd6"}`; `joinId` es `"pre"` si la unión es el fin
  del canal. Un `plN` sin fuente o sin destino principal da `routing.badEndpoint`.
- `after: "in" | "plN" | "ndN"`: en serie. Los destinos principales de ese punto pasan a salir del plugin nuevo, que
  recibe del punto (los cables de key que salían de `plN` se quedan en `plN`). En un canal lineal equivale a `slot` y el
  canal sigue lineal. `"pre"`, `"trim"` y extremos de otro canal dan `routing.badEndpoint`; un `plN` o `ndN` que no
  existe da `notFound.node`.
- Sin `place`, en un canal con ramas (routing que no es una cadena): lo que entraba al `pre` por el puerto principal pasa
  por el plugin nuevo («antes del fader»); con `slot`, además ocupa ese hueco de `chain`. Lo mismo hace `plugin.copy`.
  Antes de WS-202 el plugin quedaba en `chain` sin conectar. En un canal lineal, `slot` como siempre.
- `place` y `slot` juntos: `protocol.badMessage`. Además: `notFound.channel`, `routing.cycle`, `limit.pluginInstances`,
  `plugin.layoutUnsupported` y `show.locked` como hasta ahora.

**Quitar un plugin del routing (WS-202).** `plugin.remove` (y `plugin.move` en el canal de origen) sustituye el plugin por un
cable: lo que entraba por su puerto principal pasa a sus destinos. Excepción: si el destino es una unión (un Sum o el
`pre`) que, sin contar el plugin, ya recibe por otra entrada señal derivada de esa fuente por un camino que no pasa por el
plugin (una rama hermana), no se puentea, para no sumar la misma señal dos veces. Si la otra entrada no deriva de la fuente
(p. ej. un envío de otro canal al `pre`) sí se puentea. La unión `ndK` que queda con una sola entrada se deshace (su
entrada pasa a sus destinos) y la que queda sin entradas también, salvo que de ella salga un cable de key.

**Casos límite de `place` (WS-202).** `parallelWith` o `after` con un plugin o nodo que no existe: `notFound.node`; con
uno de otro canal, la entrada (en `parallelWith`), `pre`, `trim` o la entrada de otro canal: `routing.badEndpoint`.
`protocol.badMessage` queda para JSON mal formado, un extremo ilegible o `place` + `slot`. Sin `place`, si el `pre` no tiene
entradas principales, el plugin se conecta al `pre` sin entrada (no suena hasta que se le dé una); `after` sobre un punto
sin salida principal conecta el plugin nuevo al `pre`.

`focus.bringToFront` sólo vale `true` cuando la orden nace de un clic: en Windows la UI llama a
`AllowSetForegroundWindow(pid del motor)` dentro del manejador del clic, justo antes de enviar, y el motor llama a
`SetForegroundWindow` (SPIKE-ipc: 9/9 así y 0/9 con `toFront` de JUCE, matriz de `06-focus.log`). Las órdenes de MIDI, remoto o snapshots
envían `false` para no robar el foco. `clientPid` deja al motor devolver el primer plano a la UI al ocultar o cerrar.
Si `result.data.foreground` es `false`, la UI ofrece "Mostrar plugin" para reintentar desde un clic.

**El motor no roba el primer plano (WS-125).** Sin `focus.bringToFront`, ninguna ventana del motor se activa mientras el
primer plano es de otra aplicación. En Windows un gancho `WH_CBT` del hilo de mensajes rechaza la activación: también la
que provoca la propia vista del plugin, la recreación de la ventana del ajuste o Windows al ocultar la ventana activa.
Mientras se crea o se muestra un editor sin `bringToFront`, las ventanas nuevas del motor nacen sin activación
(`WS_EX_NOACTIVATE`, que se quita al terminar): la ventana con la que JUCE incrusta la vista de un VST3 tampoco se
activa mientras el hilo principal está bloqueado creando un editor pesado (WS-133).
Hay dos excepciones, además de `bringToFront: true` (las activaciones de los 2 s siguientes son del cliente):
- un **gesto del usuario**: cualquier entrada de ratón o teclado en los últimos 500 ms (un clic o un atajo dentro del
  editor que abre un diálogo del plugin, la barra de tareas, Alt+Tab);
- un botón del ratón pulsado sobre una ventana del motor.
Si aun así una ventana del motor toma el primer plano (una ventana creada en otro hilo del plugin, un
`SetForegroundWindow` del propio plugin o la primera activación del proceso, que Windows hace antes de preguntar al
gancho: un parpadeo de 12,5 a 53,3 ms medido en WS-125), el motor lo devuelve a la aplicación que lo tenía, como mucho
10 veces por segundo, y anota cada devolución en el registro del informe de diagnóstico (`diagnostics.report`, entrada `source: "engine"`, `code: "editor.foregroundReturned"`, nivel info). No se
envía como `notice` a los clientes. Motivo: el proceso del motor hereda el permiso de primer plano de quien lo lanza
(WS-012) y entonces cualquier activación se lo quitaría a la aplicación del usuario (TouchDesigner, Reaper...), también
con el usuario inactivo. Con editor con dueño (`ownerWindow`, WS-123) el guardián actúa igual: la app es otro proceso, y
un robo con dueño sube a la vez el editor y la app por encima de la aplicación del usuario. Se apaga con
`EngineOptions::foregroundGuardian = false` o arrancando el motor con `BACKLINEDSP_NO_FOREGROUND_GUARDIAN=1`, por si
molestara con algún plugin.

**Al cerrar u ocultar un editor con el primer plano (WS-183, Windows).** Si la ventana de un editor tiene el primer plano
(el usuario estaba en ella) cuando se destruye o se oculta, el motor lo cede justo antes, para que Windows no lo pase a otra
aplicación. Afecta a la X del marco, «Cerrar» de la barra de host, `editor.close`, `editor.hide`, el cierre del plugin o de
la sesión y la petición del propio plugin. El destino es:
- **la otra flotante visible más alta** del orden Z, si queda alguna (también sin dueña);
- **la ventana dueña** (la principal de la app, `ownerWindow`), si era la última;
- **la ventana dueña siempre**, con `editor.hide` (p. ej. al tapar PÁNICO);
- **el editor al que se pasa**, con Anterior/Siguiente de la barra de host, y nunca la dueña.

Si el primer plano es de otra aplicación o de la propia app, o si la dueña está minimizada u oculta, no se toca nada. Una
cesión que el sistema rechaza, o tras la que el primer plano no está en el destino, no se reintenta: se anota en el registro
del informe (`code: "editor.foregroundHandoff"`, nivel info). Se apaga con `BACKLINEDSP_NO_FOREGROUND_HANDOFF=1`, que deja el
comportamiento anterior y sirve para pruebas A/B.

**Colocación de la ventana (WS-063).** `bounds`, `display` y `fullscreen` de `editor.open` (y de `editor.show` si los lleva)
se aplican de verdad, en píxeles lógicos de JUCE (`Desktop::getDisplays()`, sin convertir a mano: cada pantalla ya trae su
escala) y `bounds` es el **área cliente** de la ventana, es decir, barra de host más editor, sin el marco nativo del SO:
- `fullscreen: true`: la ventana ocupa el área útil de `display` (descontado el marco nativo). Si `display` no existe, se usa la
  principal. Un editor no redimensionable, o con un tamaño máximo menor, queda centrado en esa área con su tamaño.
- `fullscreen: false` con `bounds.width` y `bounds.height` mayores que 0: el editor redimensionable se adapta a esa área (JUCE
  `setSize` dentro de sus límites; CLAP `adjust_size` + `set_size`, que puede redondear a pasos); si no es redimensionable, la ventana
  toma el tamaño del plugin y se centra dentro de `bounds`. Si `bounds` es menor que el editor, con `fit: "auto"` (por
  defecto, WS-115) el editor se ajusta para caber (ver «Ajuste del editor»); con `fit: "none"` queda anclada a su esquina,
  sin recortar (lo de WS-063).
- `fullscreen: false` con `width`/`height` a 0: el editor conserva su tamaño y sólo se coloca en `x`, `y`.
- Un `display` que no existe (monitor desconectado) lleva la ventana al área útil de la pantalla principal.
- `editor.show` con `bounds`/`display`/`fullscreen` recoloca antes de mostrar, también si la ventana ya está visible
  («Fijar» sin cerrar). Sin ellos no mueve nada. Con `bounds`, `fullscreen` ausente vale `false`; en `editor.open` ausente vale `true`.
- Nunca se pide el primer plano por colocar la ventana: sólo `focus.bringToFront`.

**Ajuste del editor (WS-115).** El editor **siempre cabe** en el área que le da el cliente. `editor.open` y `editor.show`
(con `bounds`, `display` o `fullscreen`) aceptan `fit`: `"auto"` (por defecto) o `"none"`, y `maxScale` (de 0,5 a 2; 1 por
defecto). Con `fit: "auto"`, por este orden:
1. **Redimensión** (`fitBy: "resize"`): un editor redimensionable toma el área dentro de sus límites; si el plugin fija la
   proporción (VST3 `checkSizeConstraint`, CLAP `adjust_size`, proporción fija de JUCE) se conserva y el editor queda
   centrado.
2. **Escala de contenido** (`fitBy: "scale"`): si no es redimensionable (o ni su tamaño mínimo cabe), factor
   `min(área.ancho / ancho, área.alto / alto)` en pasos de 0,05 hacia abajo, acotado a [0,5, `maxScale`]: VST3
   `IPlugViewContentScaleSupport::setContentScaleFactor` (JUCE `AudioProcessorEditor::setScaleFactor` sobre el editor
   alojado), CLAP `gui.set_scale` (Windows; en macOS CLAP trabaja en píxeles lógicos y no hay escala de contenido). Se
   aplica con la vista del plugin ya incrustada (al mostrarse la ventana: antes, algunos plugins escalan su vista interna
   y luego la deshacen a medias) y se comprueba con el tamaño real resultante: si no cambia más de un 2 %, o el plugin
   vuelve después a su tamaño natural, la escala se da por rechazada, la ventana se recrea sin escala (una vez por
   instancia; UA escala su vista interna sin cambiar el tamaño que declara) y se pasa al recorte; `scalable` pasa a
   `false` en la caché. Con `maxScale` mayor que 1, un editor no redimensionable con escala se **amplía** hasta llenar el
   área (pantallas táctiles); con menos de 1, el tope reduce aunque quepa. Un redimensionable nunca se amplía con escala.
   **Cambio tardío (WS-126):** tras cada ajuste automático y cada vez que se muestra, la ventana vigila durante 2 s
   (cada 25 ms los primeros 600 ms, después cada 100 ms) dos cosas:
   - que su rectángulo según el SO siga dentro del área;
   - que, con escala aplicada, ninguna ventana nativa del plugin sea mayor que el editor.
   Dos lecturas seguidas fuera cuentan como escala no aplicada: la escala se rechaza (recreación sin escala y recorte,
   como arriba); sin escala, se vuelve a recortar dentro del área. Como mucho 2 correcciones por ajuste; cuesta menos de
   1 ms por `editor.show`. Caso real: TDR Nova declara el tamaño escalado (581×419 a 0,70) pero pinta a su tamaño natural
   (su ventana nativa sigue en 830×598) y se veía cortado («Precise» y la fila inferior). Ahora queda recortado con
   barras, con `scale: 1`, `clipped: true` y `fitBy: "clip"`, y la UI dice «recortado».
3. **Recorte con desplazamiento** (`fitBy: "clip"`, `clipped: true`): si tampoco cabe (o la escala mínima no basta), el
   editor queda a su tamaño dentro de un `Viewport` de la ventana del motor con barras finas (8 px) y la ventana mide
   exactamente el área. La rueda y el arrastre táctil desplazan sobre las barras y sobre los editores JUCE; sobre la vista
   nativa de un plugin la rueda es del plugin (sus mandos la usan). En Windows la vista nativa recibe una región de
   ventana con sólo su parte visible, para no tapar las barras ni la barra de host, y una ventana visible que cambia de
   tamaño con la vista recortada se oculta y se vuelve a mostrar (sin activarse) para que se recomponga entera; moverla
   sin cambiar de tamaño (el editor en el hueco sigue a la app) no lo necesita. macOS: el recorte de la vista nativa
   (NSView) no está hecho ni probado (WS-042).

La ventana nunca sale de `bounds` (con `fit: "auto"` `bounds` se acota además al área útil de la pantalla) y **nunca es
mayor que el área útil de su pantalla**, tampoco con `fit: "none"` (la ventana flotante a tamaño natural): si lo sería, se
aplica igualmente escala o recorte (sin ampliar) en esa área, directamente, sin pasar por una ventana mayor. Si después
el plugin cambia de tamaño por su cuenta, la ventana sigue sin pasar del área: se recorta y se vuelve a centrar en ella.
Una ventana sin marco (`frame: "none"`) puede medir menos de 128 px (antes JUCE imponía ese mínimo). `bounds` publica la
ventana real; el tamaño natural está en `plugins.<id>.editorSize`.

```json
{"type": "editor.open", "id": 73, "data": {"nodeId": "pl2", "bounds": {"x": 412, "y": 160, "width": 1000, "height": 500}, "display": 0, "fullscreen": false, "frame": "none", "fit": "auto", "focus": {"bringToFront": false, "clientPid": 11872}}}
```

```json
{"type": "delta", "data": {"revision": 1260, "cause": {"clientId": 7, "id": 73}, "ops": [{"op": "replace", "path": "/editors/pl2", "value": {"visibility": "visible", "bounds": {"x": 412, "y": 182, "width": 1000, "height": 456}, "display": 0, "fullscreen": false, "frame": "none", "scale": 0.65, "clipped": false, "fitBy": "scale"}}]}}
```

`state.editors[nodeId]` publica **lo aplicado**, no lo pedido: `bounds` es la posición y el tamaño reales de la ventana,
`display` la pantalla donde está (la que más se le solapa) y `fullscreen` es `true` sólo si la ventana cubre el área útil de esa
pantalla (con una tolerancia de 16 px por eje por el redondeo de algunos plugins). Si el usuario o el plugin cambian el tamaño
después, la entrada se actualiza (p. ej. `fullscreen` pasa a `false`). Pendiente de WS-042 con escritorio real: DPI mixto (mover
una ventana entre pantallas de escala distinta tras crearla) y segundo monitor físico; los tests usan pantallas virtuales.

```json
{"type": "editor.open", "id": 57, "data": {"nodeId": "pl2", "bounds": {"x": 1920, "y": 0, "width": 1280, "height": 800}, "display": 1, "fullscreen": false, "focus": {"bringToFront": true, "clientPid": 11872}}}
```

```json
{"type": "result", "id": 57, "data": {"ok": true, "revision": 1241, "data": {"foreground": true}}}
```

```json
{"type": "editor.show", "id": 58, "data": {"nodeId": "pl2", "focus": {"bringToFront": false, "clientPid": 11872}}}
```

```json
{"type": "editor.show", "id": 60, "data": {"nodeId": "pl2", "bounds": {"x": 100, "y": 80, "width": 900, "height": 600}, "display": 0, "fullscreen": false, "focus": {"bringToFront": true, "clientPid": 11872}}}
```

```json
{"type": "editor.hide", "id": 59, "data": {"nodeId": "pl2"}}
```

```json
{"type": "editor.close", "id": 67, "data": {"nodeId": "pl2"}}
```

**Editor sin marco (WS-086 b, ADR-0009 decisión 6).** `editor.open` acepta `frame`: `native` (por defecto: marco del
SO y barra de host con anterior, siguiente, bypass y cerrar) o `none` (sólo el editor del plugin, sin marco nativo ni
barra de host, para colocarlo exactamente sobre el hueco de la pantalla de plugin). El marco se decide al crear la
ventana: con la ventana ya creada se ignora, y para cambiarlo hay que cerrar y volver a abrir (recrearla robaría el
primer plano, WS-012). Con `none`, `bounds` es sólo el editor. `state.editors[nodeId].frame` publica el real. El
`result` de `editor.open` y `editor.show` lleva además `window`, el handle nativo de la ventana (HWND) como número, sólo
para la UI local (loopback con el token de `engine.json`) y sólo en Windows y macOS: la UI lo usa para el orden Z y
`DeferWindowPos` (ADR-0009 decisión 6). WS-242: en macOS es el `windowNumber` de la `NSWindow` del editor, que la app
usa con `-[NSWindow orderWindow:NSWindowBelow relativeTo:]`; mismo campo, opcional, sin cambio de formato. Los clientes
remotos nunca lo reciben.

```json
{"type": "editor.open", "id": 70, "data": {"nodeId": "pl2", "bounds": {"x": 412, "y": 160, "width": 900, "height": 560}, "display": 0, "fullscreen": false, "frame": "none", "focus": {"bringToFront": false, "clientPid": 11872}}}
```

```json
{"type": "result", "id": 70, "data": {"ok": true, "revision": 1250, "data": {"foreground": false, "window": 3409872}}}
```

**Editor con dueño (WS-123, enmienda a ADR-0009 decisión 6).** `editor.open` y `editor.show` aceptan `ownerWindow`: el
HWND de la ventana de la app como número (el mismo formato que `window`). El motor hace a esa ventana **dueña** de la
del editor (`SetWindowLongPtr(GWLP_HWNDPARENT)`) con la ventana del editor ya creada y aún oculta, antes de incrustar la
vista del plugin y de mostrarla, y le quita `WS_EX_APPWINDOW`. Una ventana con dueño queda siempre encima de su dueña,
no sale en Alt+Tab ni en la barra de tareas, se oculta y vuelve con ella al minimizarla y restaurarla, y al volver a la
app (Alt+Tab, clic en la barra de tareas) sube con ella: la UI ya no necesita `placeBelow` ni el sondeo de 250 ms.
Vale con `frame: "none"` (el hueco) y con `native` (flotantes). Reglas:

- Sólo la UI local (como `window`): de un cliente remoto se ignora y la orden se aplica sin dueño. Sólo Windows; en el
  resto se ignora (macOS: `-[NSWindow addChildWindow:ordered:]` es el equivalente, sin implementar: WS-042).
- Se fija al crear la ventana (`editor.open`) o al mostrarla estando oculta (`editor.show`, `editor.open` sobre una
  ventana oculta). Con la ventana **visible** no se cambia de dueño: el cliente la cierra y la vuelve a abrir.
  `ownerWindow` ausente o 0 no quita el dueño que tenga (un `editor.show` del remoto, de MIDI o de un snapshot lo
  conserva). Un handle que no es una ventana, la propia ventana del editor o un ciclo de dueños se ignoran.
- `state.editors[nodeId].owner` publica el dueño que dice el SO. Si la ventana dueña se destruye (la app se cierra o
  muere) con el editor abierto, el SO deja la ventana del editor sin dueño (no la destruye: es de otro proceso) y
  `owner` pasa a 0 en la siguiente publicación de ese editor. Si el motor muere, sus ventanas desaparecen con él y la
  app no queda con ventanas owned huérfanas.
- Con dueño, minimizar la app oculta el editor sin que cambie `visibility` (sigue `visible`): no hace falta
  `editor.hide`, y un `editor.show` mientras la app está minimizada lo mostraría solo, fuera de su dueña.
- Riesgo medido (WS-123): con dueño, la app y main del motor quedan acoplados. Mientras main del motor está
  bloqueado (crear un editor, cargar un plugin, un plugin colgado), la app sigue repintando, pero traerla al frente o
  minimizarla la congela hasta que el motor vuelve a atender mensajes, sin el corte de 5 s de las ventanas «que no
  responden» (7 s de bloqueo: 6,7 s congelada); `WS_EX_NOACTIVATE` no lo evita. Al revés, con la app ocupada, mostrar
  u ocultar un editor con dueño puede dejar main del motor esperando a la app. Que la app suelte la propiedad
  (`SetWindowLongPtr(editor, GWLP_HWNDPARENT, 0)`) con el motor ocupado tardó 1,2 ms en proceso, pero 121,6 ms entre
  procesos desde el hilo de mensajes de la app mientras el motor creaba otro editor. Desde un hilo auxiliar de la app,
  entre procesos y con main bloqueado 1,5 s, tardó ≤ 1 ms y la app no se congeló. Con el motor libre, soltar cuesta
  0,3–0,7 ms y volver a ser dueña 0,1–0,6 ms. La UI suelta en dos capas, preventiva y reactiva (esta última en un hilo
  auxiliar): ver ADR-0009 (enmienda WS-123, anexo D).

```json
{"type": "editor.open", "id": 74, "data": {"nodeId": "pl2", "bounds": {"x": 412, "y": 160, "width": 900, "height": 560}, "display": 0, "fullscreen": false, "frame": "none", "ownerWindow": 3933470, "focus": {"bringToFront": false, "clientPid": 11872}}}
```

```json
{"type": "delta", "data": {"revision": 1251, "cause": {"clientId": 3, "id": 74}, "ops": [{"op": "add", "path": "/editors/pl2", "value": {"visibility": "visible", "bounds": {"x": 412, "y": 160, "width": 900, "height": 560}, "display": 0, "fullscreen": false, "frame": "none", "scale": 1.0, "clipped": false, "fitBy": "resize", "owner": 3933470, "window": 4720118}}]}}
```

**Miniaturas del editor (WS-086 b, ADR-0009).** El motor captura la ventana del editor en main, sólo con ella visible y
sin minimizar (capturar una ventana oculta sale negra y deja main ocupado: nunca se hace), recorta la barra de host y
la codifica a JPEG de calidad 80 en un hilo de trabajo de prioridad baja: una maestra de 640 px de ancho como mucho y la
variante de 320 px. Ninguna imagen pasa de 96 KB (si no cabe, calidad 60 y después más estrecha) y todas juntas de
8 MB en memoria (LRU). Cadencia: a los 800 ms y a los 3 s de mostrarse el editor, justo antes de ocultarlo o cerrarlo
(aún visible) y cada 15 s mientras sigue visible; como mucho 6 capturas por minuto y editor, ninguna durante un gesto de
parámetro (de un cliente con `param.gesture` o del propio plugin) y, si una captura bloquea main más de 40 ms, la
periódica de ese editor pasa a 60 s. Una captura igual a la anterior de la misma instancia no crea revisión. La
miniatura sobrevive al cierre del editor; desaparece al quitar el plugin o con `plugin.replace`. La última captura de
cada tipo de plugin (formato + `uid`) se guarda en `<datos>/thumbnails/<formato>-<uid>.jpg` con un tope de 32 MB (se
purgan las más antiguas) y se recupera al arrancar: es la miniatura de `source: "catalog"` y la de la biblioteca.
`revision` es un contador del motor que arranca en el reloj Unix en ms, así no se repite entre arranques; los
clientes guardan la imagen por `(nodeId o ref, thumbnailRevision, maxWidth)` y sólo la vuelven a pedir cuando cambia
`plugins.<id>.thumbnail.revision`. Nada de esto toca el hilo de audio.

`plugin.thumbnail` lleva exactamente uno de `nodeId` (la miniatura viva de esa instancia o, si no tiene, la de catálogo
de su tipo) o `ref` (sólo `format` + `uid`: la de catálogo). `maxWidth` (32 a 1280, 320 por defecto) es el ancho
máximo: el motor nunca amplía, así que `width` puede ser menor. Con `refresh: true` y el editor visible, el motor captura
antes de responder (dentro del tope por minuto); si no, devuelve lo guardado. Nunca abre un editor para capturarlo. La
respuesta puede llegar en un ciclo posterior (derivar otro ancho, leer el disco o `refresh`), como `audio.setDevice`.
Sólo lee: no lo bloquea el modo SHOW. Errores: `notFound.node` (no existe el nodo), `notFound.plugin` (la `ref` no está
en el catálogo), `protocol.badMessage` (los dos campos clave, ninguno o `maxWidth` fuera de rango) y
`plugin.noThumbnail` (ni imagen viva ni de catálogo; lo normal en un plugin que nunca se abrió). Los errores de
`plugin.thumbnail` no se anotan en el informe de diagnóstico. macOS: la captura no está implementada todavía (WS-042),
así que no hay miniaturas vivas; el protocolo es el mismo y sirve las de catálogo que haya en `<datos>/thumbnails`.
WS-120: una captura sin contenido (negra o de un solo color, típica de los editores sin marco con GPU) no se guarda: se
conserva la miniatura viva anterior o se sirve la de catálogo, y el motor publica una vez por plugin el aviso
`thumbnail.unavailable` (WS-257: con `nodeId` y el nombre del plugin, «No se pudo capturar el editor de EQ voz (imagen sin contenido): se conserva la miniatura anterior o la del catálogo»; antes decía `plN`). El protocolo no cambia.

```json
{"type": "plugin.thumbnail", "id": 71, "data": {"nodeId": "pl2", "maxWidth": 320}}
```

```json
{"type": "result", "id": 71, "data": {"ok": true, "revision": 1251, "data": {"thumbnailRevision": 1761751200123, "width": 320, "height": 231, "source": "live", "mime": "image/jpeg", "data": "/9j/4AAQSkZJRgABAQ..."}}}
```

```json
{"type": "plugin.thumbnail", "id": 72, "data": {"ref": {"format": "CLAP", "uid": "com.fabfilter.pro-q.4"}, "maxWidth": 640}}
```

```json
{"type": "delta", "data": {"revision": 1252, "cause": {"source": "thumbnail"}, "ops": [{"op": "replace", "path": "/plugins/pl2/thumbnail", "value": {"revision": 1761751200140, "width": 640, "height": 462, "source": "live"}}]}}
```

### Snapshots

```json
{"type": "snapshot.save", "id": 60, "data": {"name": "Canción 2 - rock"}}
```

```json
{"type": "snapshot.update", "id": 61, "data": {"snapshotId": "sn1"}}
```

```json
{"type": "snapshot.recall", "id": 62, "data": {"snapshotId": "sn2"}}
```

`snapshot.recall` aplica canales, envíos, bypass y parámetros en un único bloque de audio (ADR-0005 §7). Con audio real
(WS-112) sólo viajan al plugin los parámetros cuyo valor guardado difiere del que ya tiene la instancia: el resultado y
los deltas son los mismos, con menos trabajo en main y en el bloque del recall (WS-107 vio 949 parámetros enviados a
Saturn 2 para cambiar 9). Si otro recall está aún en camino al audio, éste va completo. `diagnostics.report` cuenta los
parámetros enviados y ahorrados en `performance.recall`. WS-274: lo que se recuerde o se cambie (`param.set`, MIDI,
OSC, el editor del plugin) mientras el audio está parado o el dispositivo perdido se aplica al volver en el orden en que
se hizo, y cada plugin vuelve **desde el primer bloque** con lo que enseña el estado, también tras una pérdida del
dispositivo que el motor recupera solo (WS-275). Dos excepciones: un cambio hecho desde el propio plugin (su editor)
justo antes de volver el dispositivo **se pierde**: el recall pendiente lo pisa, y plugin y estado acaban los dos con
el valor de ese recall; y un plugin que sólo se deja preparar al volver suena ≈ 1,75 s con los valores de antes y
después se corrige (cifra leída en el código, no medida). Un plugin sustituido (`plugin.replace`, otro ancho de
canal) no recibe el recall pendiente pensado para el anterior.

```json
{"type": "snapshot.delete", "id": 63, "data": {"snapshotId": "sn2"}}
```

```json
{"type": "snapshot.rename", "id": 64, "data": {"snapshotId": "sn1", "name": "Canción 1 - balada acústica"}}
```

```json
{"type": "snapshot.move", "id": 65, "data": {"snapshotId": "sn2", "index": 0}}
```

```json
{"type": "snapshot.setTrigger", "id": 66, "data": {"snapshotId": "sn2", "midi": {"type": "programChange", "channel": 1, "program": 1}}}
```

`snapshot.setColour` lleva el color como entero ARGB (la UI usa una paleta de ocho; el canal alfa se ignora y `0` quita
el color). La sesión lo guarda como `"#RRGGBB"` y el estado lo publica así en `snapshots.<id>.color`.
`snapshot.setKeyTrigger` guarda la tecla textual (`"F1"`, `"ctrl+1"`); el motor no la interpreta y sólo rechaza textos
de más de 32 bytes o con caracteres de control (`protocol.badMessage`). Ninguno de los dos lo bloquea el modo SHOW.

```json
{"type": "snapshot.setColour", "id": 67, "data": {"snapshotId": "sn1", "argb": 4293219147}}
```


WS-127: con SHOW el motor responde `show.locked` a `snapshot.setKeyTrigger` (cambiarla en directo puede romper el disparo,
WS-103); el color y el Program Change siguen editables.
```json
{"type": "snapshot.setKeyTrigger", "id": 68, "data": {"snapshotId": "sn1", "key": "ctrl+1"}}
```

### Canales

```json
{"type": "channel.add", "id": 70, "data": {"name": "Teclado", "in": [7, 8], "out": [7, 8]}}
```

```json
{"type": "channel.remove", "id": 71, "data": {"channelId": "ch4"}}
```

`channel.move` (WS-135) lleva el canal a la posición `index` de `session.channels` (0 = primero; el índice cuenta canales
y buses juntos). Reordena `state.channelOrder` y la lista `channels` del `.backline`; el audio no cambia. Errores:
`notFound.channel`, `protocol.badMessage` si `index` está fuera de 0..n-1 (como `snapshot.move`) y `show.locked`.
Reordenar puede cambiar el orden de suma de canales que van a la misma salida: diferencias ≤ 1 ULP (inaudibles).

```json
{"type": "channel.move", "id": 74, "data": {"channelId": "ch3", "index": 0}}
```

```json
{"type": "channel.set", "id": 72, "data": {"channelId": "ch1", "gainDb": -1.5, "mute": false}}
```

**El mínimo es silencio (WS-186).** Un `gainDb` de **−60 dB o menos** es silencio (ganancia lineal 0), no 60 dB de
atenuación. Vale para el fader (trim) de un canal (`channel.set`), para el nivel de un envío (`send.add`, `send.set`,
`sendFrom` de `channel.addBus`) y para esos mismos valores en los snapshots (`snapshot.recall`). Es el fondo del fader que
la interfaz y el remoto rotulan «−∞». El valor se guarda, se publica y se transmite tal cual (`-60.0` sigue siendo
`-60.0`): no cambia el formato de la sesión ni el del protocolo (`protocolVersion` sigue en 1.0), sólo su significado.
Entrar en el mínimo y salir de él usa la rampa de siempre de los controles de host (10 ms): sin clics. Por encima del
mínimo la ley no cambia (10^(dB/20)); el motor no recorta, así que un cliente que mande menos de −60 obtiene también
silencio. `mute` sigue siendo independiente: un canal en mute guarda su `gainDb`.

**El máximo es +6 dB (WS-188).** El rango de `gainDb` del fader de un canal y del nivel de un envío es **hasta +6 dB**,
el tope del fader y de los envíos de la interfaz y del fader del remoto; por abajo no hay tope (−60 o menos es silencio,
párrafo anterior). `channel.set`, `send.add`, `send.set` y `sendFrom` de `channel.addBus` con un `gainDb` **mayor que
+6** o **no finito** responden `protocol.badMessage` (el protocolo no tiene un código de error de rango) con un mensaje
que da el máximo (`gainDb fuera de rango: el máximo es +6 dB (llegó 1000)`), y la orden no cambia nada: ni el resto de
sus campos, ni ids, ni el grafo. Un número que no cabe en un `float` (p. ej. `1e39`) cuenta como no finito; uno que no
cabe ni en un double (`1e400`) lo rechaza el lector JSON antes de ser una orden (mensaje `error` con `protocol.badMessage`). `send.add` y `sendFrom` siguen
rechazando en el códec |`gainDb`| > 10⁶ (WS-161).
Lo que ya estaba **guardado** fuera de rango (una sesión editada a mano o de otra herramienta: canales, envíos y valores
de snapshot) **no se rechaza**: carga saturado (por encima de +6 → +6; lo que no cabe en un `float` por abajo → −60,
silencio) con un aviso `session.gainOutOfRange` por valor (ver «Avisos»), y al guardar se escribe ya saturado. Como red
de seguridad, el motor también satura al pasar a ganancia lineal (10^(dB/20) con dB como mucho +6): un fader, un envío o
un recall nunca llevan infinitos ni NaN a la salida. Sin cambio de formato: `protocolVersion` sigue en 1.0.

**Ganancia de entrada (WS-211, ADR-0017).** `channel.set` acepta `inputGainDb` (se aplica a la entrada del canal, antes
del primer plugin, de la toma de `from: "in"` y del seco del pánico), **de −24 a +12 dB** (WS-229 b: hasta la beta.20 llegaba a +24; sin suelo de silencio: −24 es
0,063, no silencio; para callar está el `mute`). Vale en canales de entrada y en buses, sola o combinada con
`gainDb`/`mute` en la misma orden, y el cambio usa la rampa de 10 ms de los controles de host (sin clics y sin recompilar
el grafo). Es mezcla, como el fader: **el modo SHOW no la bloquea** (`in`/`out`/`outBus`/`busRole` en la misma orden
siguen dando `show.locked`).

```json
{"type": "channel.set", "id": 76, "data": {"channelId": "ch1", "inputGainDb": 6.0}}
```

**Ganancia de salida de la cadena: retirada (WS-215).** La beta.17 y la beta.18 aceptaban también `chainOutGainDb` (tras
el último plugin y antes del fader). Ya no existe: el nivel tras la cadena es el fader. Para no romper un cliente antiguo,
un `channel.set` que la trae (con cualquier valor que no sea `null`) **no falla**: la clave se ignora sin validarla, el
resto de la orden se aplica igual (también con SHOW) y el motor manda a todos, antes del `result`, el aviso
`channel.chainOutGainRetired` (warning) con el nombre del canal. `null` cuenta como ausente y no avisa.

```json
{"type": "channel.set", "id": 79, "data": {"channelId": "ch1", "chainOutGainDb": 0.0, "gainDb": -2.0}}
{"type": "notice", "data": {"level": "warning", "code": "channel.chainOutGainRetired", "message": "Voz principal: la ganancia de salida de la cadena ya no existe; chainOutGainDb se ignora. Ajusta el fader si hace falta."}}
{"type": "result", "id": 79, "data": {"ok": true, "revision": 1251}}
```

Un valor **fuera de [−24, +12]**, **NaN** o **infinito** (un número que no cabe en un `float`, como `1e39`, cuenta como
infinito) responde `protocol.badMessage` con el campo, el rango y el valor recibido, y la orden **no cambia nada** (todo o
nada con el resto de sus campos). Un número que no cabe ni en un double (`1e400`) lo rechaza ya el lector JSON del servidor
(comprobado contra el motor real): no llega a ser una orden y no hay `result`, sino un mensaje `error` con
`protocol.badMessage` y `el mensaje no es un objeto JSON`; el estado tampoco cambia. `null` en `inputGainDb` cuenta
como campo **ausente** (como en `gainDb` y el resto de campos): la orden vale y no cambia esa ganancia. NaN no se puede
escribir en JSON; sólo llega por código y el editor lo rechaza igual. (WS-215: `chainOutGainDb` ya no se valida; se
ignora con aviso, y con `null` cuenta como ausente.)

```json
{"type": "result", "id": 77, "data": {"ok": false, "revision": 1240, "error": {"code": "protocol.badMessage", "message": "inputGainDb fuera de rango: de -24 a +12 dB (llegó 30)"}}}
```

El mensaje de un valor no finito es `inputGainDb debe ser un número finito`. Lo guardado en una sesión fuera de rango no
se rechaza: carga saturado a [−24, +12]. Por debajo del mínimo (o NaN) avisa con `session.gainOutOfRange`, uno por valor; por encima de +12 (hasta la beta.20 el tope era +24), con UN solo aviso `session.inputGainClamped` que nombra los canales (ver «Avisos»). Un `chainOutGainDb` guardado por
la beta.17 o la beta.18 no se aplica ni se satura: avisa con `session.chainOutGainRetired` y se descarta, así que al
guardar desaparece (WS-215, ver «Avisos»).
`notFound.channel` si el canal no existe.

**Patch de un canal (WS-148).** `in` y/o `out` de `channel.set` **sustituyen la lista completa** de canales físicos de
ese lado (desde 1, sin repetidos) en una sola orden: el motor la aplica de una vez (mismo cambio de grafo que
cualquier cambio de puerto) y el estado publicado pasa de la lista vieja a la nueva sin pasar por la unión de las dos.
Para cambiar «Ent 1» por «Ent 3-4» se envía `{"channelId": "ch1", "in": [3, 4]}`; no hace falta añadir y luego quitar.
Un puerto < 1 o repetido responde `error.protocol.badMessage` (con `details.commitError = "invalidChannel"`) y no
cambia nada. `in` admite como mucho **2** puertos (el nodo de entrada es mono o estéreo; una lista mayor fallaría al
compilar el grafo): con más de dos responde `error.protocol.badMessage` (con `details.commitError = "invalidNode"`)
sin tocar la sesión. `out` no tiene ese límite (un canal puede salir por 3 o más canales físicos). La carga de sesión no
aplica esta validación: una sesión guardada con 3 entradas en un canal sigue cargando y el motor deja ese canal sin
sonar con el aviso `audio.channelRejected`, como antes. El motor NO comprueba el techo contra el dispositivo: un puerto >= 1 que el dispositivo actual no tiene se
acepta y queda como canal físico ausente (`MissingPhysicalChannel` del compilador del grafo: el canal no recibe ni
emite por él); las interfaces gráficas validan el techo antes de enviar. `notFound.channel` si el canal no existe; con
el modo SHOW, `show.locked`. La validación es de la orden: una sesión guardada con otra lista sigue cargando como antes. Un cliente
que alterna un solo puerto (la matriz de Dispositivo) lee la lista publicada, la modifica y envía la lista completa.

```json
{"type": "channel.set", "id": 75, "data": {"channelId": "ch1", "in": [3, 4]}}
```

```json
{"type": "channel.solo", "id": 73, "data": {"channelId": "ch1", "solo": true}}
```

`channel.solo` pone o quita el solo del canal (`channels.<id>.solo`, ver la sección 3). Repetirlo no cambia nada;
`notFound.channel` si el canal no existe. Es control continuo: el modo SHOW no lo bloquea.

```json
{"type": "channel.listenInput", "id": 140, "data": {"channelId": "ch1", "on": true}}
```

`channel.listenInput` (WS-219 b2, ADR-0018) es «Escuchar entrada»: **orden momentánea** que hace sonar el canal sin su
cadena (la entrada con su ganancia de entrada) mientras se mantiene pulsada. Se oye por la salida del canal. Responde
`{"leaseMs": 2000}` con `on: true` y nada con `on: false`; el estado se publica en `channels.<id>.listenInput` (sección 3).

- **Retención por cliente.** El canal escucha mientras **algún** cliente la mantiene; cada cliente sólo suelta la suya
  (un `on: false` de quien no la mantenía no cambia nada, y repetir `on: true` es la renovación, sin delta).
- **Caducidad.** `on: true` vale `kInputListenLeaseMs` (2 000 ms). El cliente la **renueva repitiendo la orden cada
  `kInputListenRenewMs` (500 ms) desde su hilo de interfaz**, nunca desde el hilo de red que manda el `ping` (si no, una
  interfaz colgada con el botón pulsado no caducaría nunca). Sin renovar, el motor la suelta, publica el delta y avisa con
  el `notice` `channel.listenExpired` (warning; sólo si el canal deja de escuchar). El motor caduca después de despachar
  las órdenes de cada vuelta y **sólo con la cola de órdenes vacía** (`commandQueueStats().pending == 0`): tras un parón de
  main, una renovación ya recibida aunque aún esté en el backlog (cada vuelta despacha como mucho `kPumpCommandBudgetMs`) no
  deja caducar a quien sí renovó; una interfaz colgada, que no envía nada, sí caduca.
- **Caída del cliente.** Cuando un cliente cae (cierre del socket, o tres latidos perdidos, ≈ 1 s) el motor suelta todas
  sus retenciones en el acto y publica el delta; las de otros clientes siguen.
- **Ciclo de vida.** `channel.remove` suelta las de ese canal; `session.new` y `session.load` las de todos. No se guarda en
  la sesión (`session.save` no la escribe), no ensucia el documento, no entra en un `snapshot.save` ni en un cue y
  `snapshot.recall` no la quita. Con el PÁNICO activo la orden se acepta igual (manda el pánico).
- **Errores.** `notFound.channel`; `protocol.badMessage` sin `channelId` o sin `on` (o de otro tipo);
  **`channel.inputNotAudible`** si la entrada del canal no llega a su salida (sólo va como key o el canal genera su propio
  sonido): la orden no hace nada, para que pulsar nunca deje el canal mudo por sorpresa; soltar (`on: false`) siempre se
  puede. Con `--audio=off` responde `ok` y sólo se publica el estado.
- **SHOW.** Permitida: es control continuo, como `channel.solo` y `plugin.bypass`.

```json
{"type": "result", "id": 140, "data": {"ok": true, "revision": 1402, "data": {"leaseMs": 2000}}}
{"type": "delta", "data": {"revision": 1402, "cause": {"clientId": 3, "id": 140}, "ops": [{"op": "replace", "path": "/channels/ch1/listenInput", "value": true}]}}
{"type": "notice", "data": {"level": "warning", "code": "channel.listenExpired", "message": "«Escuchar entrada» de Voz se soltó: el cliente dejó de confirmar la pulsación"}}
```

```json
{"type": "plugin.listenBypass", "id": 141, "data": {"pluginId": "pl2", "on": true}}
```

`plugin.listenBypass` (WS-220 a) es «Escuchar sin plugin»: **orden momentánea** que procesa el plugin como si estuviera en
bypass mientras se mantiene pulsada, **sin editar la sesión**. Sustituye a mandar `plugin.bypass true` al pulsar y
`plugin.bypass false` al soltar, que dejaba el plugin en bypass, y guardado así, si la interfaz caía con el botón pulsado.
Responde `{"leaseMs": 2000}` con `on: true` y nada con `on: false`; el estado se publica en
`plugins.<id>.listenBypass` (sección 3).

- **Bypass efectivo.** El que recibe el grafo es `bypass guardado O alguien lo escucha`: el mismo control, con la misma
  rampa (sin clics) y el mismo PDC que `plugin.bypass`; no recompila el grafo y no cambia la latencia (la línea de seco
  retrasada ya existe). `plugins.<id>.bypass` no cambia nunca por esta orden. Si el plugin ya estaba en bypass la orden se
  acepta y no cambia nada audible, y al soltar sigue en bypass. Un `snapshot.recall` o un `plugin.bypass` con la escucha
  activa cambian el bypass guardado pero el plugin sigue sin sonar hasta soltar.
- **Retención, caducidad, caída del cliente.** Las mismas reglas que `channel.listenInput` (misma lógica en el motor):
  retención por cliente, caduca a los `kInputListenLeaseMs` (2 000 ms) sin renovar (el cliente repite la orden cada
  `kInputListenRenewMs`, 500 ms, desde su hilo de interfaz) y avisa con el `notice` `plugin.listenExpired` (warning); sólo
  se evalúa con la cola de órdenes vacía; un cliente que cae suelta las suyas en el acto.
- **Ciclo de vida.** `plugin.remove`, `plugin.move` (cualquier movimiento, también reordenar dentro del mismo canal) y `channel.remove` sueltan las del plugin;
  `session.new` y `session.load` las de todos. No se guarda en la sesión, no ensucia el documento, no entra en un
  `snapshot.save` ni en un cue y `snapshot.recall` no la quita.
- **Errores.** `notFound.node` si el plugin no existe; `protocol.badMessage` sin `pluginId` o sin `on` (o de otro tipo).
  Con un plugin ausente (`missing`) se acepta y no cambia nada audible.
- **SHOW.** Permitida, como `plugin.bypass`. Con el PÁNICO activo se acepta igual (manda el pánico).

### Bus de escucha: por dónde suenan los solos (WS-252 b)

```json
{"type": "listen.set", "id": 150, "data": {"out": [3, 4], "point": "pfl", "gainDb": -10}}
```

```json
{"type": "listen.set", "id": 151, "data": {"gainDb": -18}}
```

```json
{"type": "listen.clear", "id": 152, "data": {}}
```

Con una escucha designada y disponible, el solo de un canal o de un bus (`channel.solo`) no calla a los demás en la PA: su
señal sale por las salidas de la escucha (auriculares, cuña) y **la PA no cambia**. Sin escucha disponible el solo es el de
siempre, en el sitio. La escucha forma parte de la sesión (clave raíz `listen`, ADR-0004; ver el estado más abajo).

- **`listen.set {out?, point?, gainDb?}`.** `out`: una (mono) o dos salidas físicas desde 1 y sin repetir; con `out` se
  designa la escucha o se cambian sus salidas. `point`: `"pfl"` (antes del fader y del mute, por defecto) o `"afl"` (después).
  `gainDb`: nivel de la escucha, hasta +6 dB (−60 o menos es silencio); al designarla nace en −10 dB. Hace falta al menos un
  campo; `point` y `gainDb` solos exigen una escucha ya designada. Designar salidas que el dispositivo aún no tiene abiertas
  lo reabre (el audio se corta entre 1,5 y 5 s, como mandar un canal a una salida nueva). Ensucia la sesión.
- **`listen.clear`.** Quita la escucha (y su punto y nivel; la próxima nace con los de fábrica). Sin escucha designada es un
  `ok` sin efecto y no ensucia la sesión.
- **Cambiar el destino de los solos los quita.** Si con algún solo puesto cambian las salidas de la escucha, se quita o
  se pierde su disponibilidad (otro dispositivo de salida, falta una salida, solape), el motor quita **todos** los solos y
  envía UN `notice` `solo.cleared` con `reason` `listenOutputsChanged` (la escucha se designó, cambió de salidas o se quitó) o
  `deviceChanged` (otro dispositivo de salida, uno que no se pudo abrir o que vuelve a abrirse tras no poder, o que abre sin
  esas salidas; WS-257; `listenChanged` es el valor legado de los motores hasta la beta.30): un solo nunca cambia de destino
  por sorpresa. Cambiar sólo el `point` o el nivel no los quita. Una pérdida del dispositivo que el motor reintenta solo
  (`audio.deviceLost`) no cambia el destino de los solos y no los quita (WS-271: el dispositivo sigue siendo el mismo
  mientras se reintenta).
- **Errores.** `routing.listenOverlap` si alguna salida de `out` es la salida de un canal o un bus (`details.channels`: los
  canales que chocan), y a la inversa: `channel.set {out}`, `channel.add {out}` y `channel.addBus {out}` hacia una salida de
  la escucha se rechazan con el mismo código (`details.outputs`: las salidas en conflicto) y no cambian nada;
  `protocol.badMessage` si `out` tiene más de dos salidas, repetidas o menores que 1, `point` no es `pfl`/`afl`, `gainDb`
  no es finito o pasa de +6 dB, la orden no trae ningún campo o no hay escucha a la que ajustar; `show.locked` (abajo).
- **SHOW (E5).** `listen.set` con `out` y `listen.clear` se bloquean (cambian por dónde suenan los solos); `listen.set` sólo
  con `point` y/o `gainDb` es mezcla y sigue operativa.
- **Sesión.** `session.new` no hereda la escucha; `session.load` la restaura; el audio recibe la de la sesión de arranque.

El estado publica siempre las claves `listen` y `solo` (un motor anterior no las trae):

```json
"listen": {"designated": true, "outputs": [3, 4], "point": "pfl", "levelDb": -10.0, "available": true, "reason": "ok",
           "missing": [], "overlapping": [], "freeOutputs": [3, 4, 5, 6, 7, 8]},
"solo": {"active": ["ch1"], "routing": "listen"}
```

- `listen.designated` / `outputs` / `point` / `levelDb`: lo guardado en la sesión (`outputs` vacío sin escucha).
- `listen.available`: los solos suenan por la escucha. `listen.reason`: `"ok"`, `"none"` (sin escucha designada),
  `"invalid"` (salidas mal formadas, sólo con una sesión editada a mano), `"overlap"` (alguna salida es la de un canal),
  `"missingChannels"` (al dispositivo abierto le faltan salidas) o `"noDevice"` (sin dispositivo abierto, p. ej. con
  `--audio=off` o mientras el dispositivo de salida se cambia). `missing`: las salidas de la escucha que el dispositivo no
  tiene abiertas; `overlapping`: los canales que chocan. Se refrescan en el pump siguiente a la orden. Designar salidas que
  el dispositivo tiene pero aún no abre (P3) deja `missingChannels` unos segundos, hasta que el motor lo reabre con ellas;
  el dispositivo las **tiene** si cada salida de `missing` es ≤ el número de `engine.audio.device.outputNames`, y entonces no
  hay aviso.
- `listen.freeOutputs`: las salidas del dispositivo que no usa ningún canal ni bus, las que se pueden ofrecer como escucha
  (las de la propia escucha cuentan como libres); vacío sin dispositivo.
- `solo.active`: los canales en solo (la misma lista que las claves `channels.<id>.solo`). `solo.routing`: `"listen"` si los
  solos suenan por la escucha o `"inPlace"` si callan a los demás en la PA (sin escucha disponible: la interfaz avisa en
  rojo «solo en la PA»).
- Aviso `listen.unavailable` (warning, `reason`: `missingChannels` u `overlap`) cuando una escucha designada pasa a no estar
  disponible porque al dispositivo le FALTAN sus salidas (tiene menos) o porque se solapa con un canal; no se emite por una
  salida que el dispositivo tiene y sólo está abriéndose. Va acompañado de `solo.cleared` si había solos.
- Medidor: `meters.listen` (ver Medidores).

### Sesión

```json
{"type": "session.new", "id": 80, "data": {}}
```

**`session.new {"name"?: string}` (WS-348, aditivo).** `name` es el nombre de la sesión sin guardar: un cliente que quiere
«Untitled» (o «Sin título» en su idioma) lo manda; sin él, el motor usa «Sin título» como siempre, así que un cliente antiguo no
cambia. El motor lo recorta (espacios y tabuladores de los extremos), cambia los caracteres de control por espacios y lo corta
en 200 bytes sin partir un carácter UTF-8; si queda vacío (`""`, sólo espacios) usa «Sin título». `null` cuenta como ausente. Un
`name` que no es texto (número, lista, objeto) se rechaza como cualquier orden mal formada (`protocol.badMessage`, el campo
`name` en el mensaje). El nombre vale mientras la sesión no tenga ruta (`state.session.name`); al guardar o cargar manda el del
archivo, y un `session.new` sin campo, o `session.revert` a una sesión vacía, vuelve a «Sin título».

```json
{"type": "session.load", "id": 81, "data": {"path": "C:/Users/tecnico/Documents/BacklineDSP/bar-la-ruta.backline"}}
```

**Formato, extensión e importación (WS-230 b).** Una sesión se guarda siempre como `.backline` con
`"format": "backlinedsp.session"` (esquema `docs/schema/backline-1.schema.json`). Las sesiones de versiones anteriores
(`.wstage`, `"format": "workstage.session"`) **sólo se importan**: `session.load` y `--session` las abren igual (el
lector acepta los dos valores de `format` sea cual sea la extensión), el motor cambia la ruta de guardado a la misma con
la extensión `.backline` y lo publica en `state.session.importedFrom` = `{"path": "<el .wstage original>", "format":
"workstage.session"}` (`null` en cualquier otra sesión). `session.save` sin ruta escribe `state.session.path` (el
`.backline`) y nunca toca el original; si ese `.backline` ya existe con otro contenido, la ruta propuesta es
`<nombre> (importada).backline` (`(importada 2)`, …) para no pisarlo. Tras guardar, `importedFrom` vuelve a `null`; una
sesión nueva o cargada de otro archivo también lo borra. `engine.shutdown {save: true}` sobre una sesión importada crea
el `.backline` (se «convierte al abrirla») y deja el `.wstage` como estaba. Un `session.save` con ruta explícita escribe
justo donde se pide (también si la ruta acaba en `.wstage`: el formato del contenido es siempre el nuevo). La regla de
«ningún guardado escribe sobre una sesión de un esquema más nuevo» (WS-236) vale para los dos valores de `format`. La
clave reservada del autoguardado de sólo lectura se llama ahora `x-backlinedsp-readOnly`; `x-workstage-readOnly` se lee
igual (autoguardados de la beta anterior) pero nunca se escribe. Los autoguardados se escriben como
`<datos>/Autosave/<id>.backline`; los `<id>.wstage` que dejó la versión anterior se recuperan igual y desaparecen al
guardar o al cerrar con limpieza.

**Nombre, sesiones recientes y recuperación (WS-249 a).**

- **`state.session.name`** es el nombre del archivo sin extensión (`Gira norte.backline` → `Gira norte`) y «Sin título»
  mientras la sesión no tenga ruta. Cambia al guardar con otra ruta (el nombre que se escribe dentro del archivo en un
  «Guardar como» con otra ruta es el del archivo nuevo; guardar sobre la misma ruta no toca nada). **Abrir y guardar sin cambios deja el archivo idéntico salvo `savedWith`**
  (la aplicación, versión y sistema que guardan ahora; se actualiza en cada guardado, como siempre): el nombre interno
  y todo lo demás se conservan (criterio ajustado tras la revisión, 2026-11-23; probado con los golden del
  repositorio). Una sesión importada de un `.wstage` se llama como su `.backline`
  de destino.
- **`state.session.recent`**: las 8 últimas rutas abiertas o guardadas, la más reciente primero:
  `[{"path": "C:/…/Gira norte.backline", "name": "Gira norte", "exists": true, "usedAt": "2026-11-24T10:00:00Z"}, …]`.
  `usedAt` (UTC, ISO 8601, a segundos; se ordena como texto) es el instante en que se abrió o guardó por última vez esa
  ruta; una repetida lo renueva. Una entrada que viene de un archivo de recientes antiguo (sin fecha) **no lleva el campo**:
  no se inventa, y el cliente debe tolerar su ausencia. `path` va en UTF-8 con `/`;
  `exists` es `false` («no se encuentra») si el archivo ya no está en el disco (el motor lo vuelve a mirar cada pocos
  segundos y publica el cambio). Se anota una ruta al abrirla con éxito (`session.load`, `--session`, la última reciente
  del arranque) y al guardarla (`session.save`, con o sin ruta); una ruta repetida sube al principio sin duplicarse (se
  comparan como rutas: `..`, `.`, barra final y, en Windows, mayúsculas no cuentan). Una `.wstage` importada cuenta con
  su ruta de origen (la `.backline` que se escribirá al guardar aún no existe; cuando se guarda, entra también). Lo que
  no se pudo abrir no se anota. La lista vive en `<datos>/recent-sessions.json` (`{"format": "backlinedsp.recentSessions",
  "version": 1, "paths": [{"path": "...", "usedAt": "..."}, ...]}`; un archivo antiguo con rutas sueltas, sin fecha, se lee
  igual), nunca dentro de una sesión; un archivo ausente o ilegible es una lista vacía. Si el archivo
  tiene contenido que no es una lista (JSON roto o ajeno) no se sobrescribe en silencio: se aparta como
  `recent-sessions.json.corrupto`; si ya hay una copia, la nueva es `.corrupto.2`, `.corrupto.3`… (nunca se pisa una
  anterior) y la lista empieza vacía.
- **`session.recent.remove {path}`** quita una ruta (una que no está es un `ok` sin efecto) y **`session.recent.clear`**
  las vacía. Ninguna cambia el rack: valen con el modo SHOW.
- **Arranque.** El motor abre, por este orden: (1) `--session`; (2) un autoguardado más nuevo que su original (queda
  sucia, como siempre); (3) la primera sesión reciente cuyo archivo exista (la opción `reopenLastSession` de
  `EngineOptions`, activa por defecto); (4) una sesión vacía. Si (1) o (3) no se pueden leer, **el motor arranca igual**
  con una sesión vacía y un aviso `session.openFailed` (warning, con `loadId`, como los avisos de carga: llega a los
  clientes que se conecten después) que dice qué archivo falló y por qué (`args` = `{path, reason}`; `reason` es una causa
  `engine.cause.session.fileUnreadable.*` o, si el lector encontró un problema en el contenido, el texto del motor en español, sin forma hasta la fase 4). No se prueba una segunda reciente.
- **`state.session.recovered`** es `null` salvo que la sesión actual venga de un autoguardado recuperado al arrancar:
  entonces `{"at": <ms Unix del autoguardado>, "original": "<archivo guardado al que corresponde>" | null}`
  (`original` es `null` si la sesión nunca se guardó). Pasa a `null` al guardar, al `session.new`, al `session.load` de
  otro archivo y con `session.revert` (también cuando el autoguardado no se pudo apartar: ver abajo). Una sesión recuperada llega con `dirty: true`.
- **Qué se descarta y dónde queda (WS-249 a, ronda 4).** El objetivo es que **nunca se pierda ni se confunda un
  autoguardado**. Cuando el usuario abandona una sesión (`session.new`, `session.load` con éxito, `session.revert`), se
  **apartan sin borrar** dos cosas, dentro de `<datos>/Autosave/`: (1) el autoguardado **de la sesión que se abandona**
  (el último que escribió el motor, también si nunca vino de una recuperación: «No guardar» sobre una sesión con
  cambios) y (2) el autoguardado recuperado al arrancar, si lo había. Cada uno pasa a `<id>.backline.descartado` (y su
  metadato a `<id>.meta.json.descartado`). Normalmente hay **una sola copia por autoguardado**: un segundo descarte del
  mismo `<id>` sustituye a la anterior. Si ese nombre no se puede escribir, se prueba un nombre alternativo **que no
  exista** (`.descartado.2`, `.descartado.3`… hasta 20 intentos) y nunca pisa otra copia. Esas copias **no se recuperan
  solas**: el arranque sólo ofrece archivos `.backline`/`.wstage`, nunca un `.descartado`; para usarlas hay que quitarles
  el sufijo a mano. Un `session.load` que falla no toca nada.
- **Si no se puede apartar de ninguna forma (disco lleno, permisos).** La orden (`session.new`, `session.load`,
  `session.revert`) se cumple igualmente y el motor emite un aviso `warning` con código `session.recoveryKept`. El
  autoguardado se queda **intacto** donde estaba. **La sesión nueva o cargada NO figura como recuperada**:
  `state.session.recovered` es `null` y `session.revert` contesta `session.nothingToRevert` (antes de la ronda 4 la
  sesión nueva seguía publicando `recovered` y «Volver a la versión guardada» habría cargado la sesión anterior). Esa
  copia **conservada no se sobrescribe jamás** durante la ejecución: si la sesión en curso tiene el mismo `id` (abrir el
  propio archivo original de la copia, que lleva el mismo `id`), su autoguardado se escribe en
  `<id>.activo.backline` en vez de en `<id>.backline`. El cierre limpio borra sólo lo que escribió el motor en esta
  ejecución, nunca la copia conservada.
- **Qué se ofrece al arrancar.** El autoguardado más nuevo cuyo archivo original (si lo tiene) sea **más antiguo** que
  él. Una copia conservada sigue siendo una recuperación legítima de su sesión y se ofrece como siempre, tantas veces
  como arranques haya hasta que se resuelva. **Qué la limpia:** guardar esa sesión recuperada (se borra: ya está a salvo
  en su archivo, «Guardar como» incluido) o descartarla con éxito (`session.new`, `session.load`, `session.revert`: se
  aparta). No se acumulan: hay a lo sumo una copia viva por sesión y una `.descartado` por autoguardado. Tras un cierre
  limpio (`engine.shutdown` / parada normal) **no queda ningún autoguardado ofrecible**, salvo los conservados por fallo
  de apartado y los de sesiones de sólo lectura con cambios (WS-236). Límite conocido: si tras un fallo de apartado el
  motor muere sin cierre limpio, el siguiente arranque ve dos copias del mismo `id` (la conservada y
  `<id>.activo.backline`) y ofrece la más nueva; la otra queda en la carpeta y, si su original se guardó después, el
  arranque la ignora.
- **`session.revert`** descarta lo recuperado y carga el archivo guardado (`original`), o deja una sesión vacía si no
  tenía ruta; aparta el autoguardado (ver «Qué se descarta y dónde queda»). Es una orden sin preguntas (la confirmación es de la interfaz). Errores:
  `session.nothingToRevert` si la sesión no viene de un autoguardado; `session.io` si el archivo guardado ya no se
  puede leer (no cambia nada: lo recuperado sigue ahí). Lo bloquea el modo SHOW.
- **`dirty` y las carátulas.** Mientras un plugin tiene su carátula abierta, el motor compara su estado vivo (sólo el
  de ese plugin, nunca la sesión entera) con una referencia y marca `dirty` si difiere: también lo que se cambia sólo
  dentro de la carátula (un preset, una muestra) y nadie notifica. La referencia se toma cuando el estado se estabiliza
  tras abrir la carátula (la primera muestra ~1 s después y dos muestras seguidas iguales: lo que algunos plugins
  cambian al abrirla no ensucia la sesión) y se renueva al guardar y tras un cue; con referencia, un cambio se ve en
  ~1 s. Una comprobación (un `getState` del plugin) por vuelta del motor como mucho, y cada plugin espaciado según lo
  que tarda (≥ 1 s; uno lento, menos a menudo). Sin carátulas abiertas no hace nada (el cierre sigue guardando esos
  cambios, WS-233). Lo que se cambie en el primer segundo o dos tras abrir la carátula sin tocar ningún parámetro no
  se distingue de lo que el plugin cambia al abrirla y no pone `dirty`. La comprobación sigue corriendo con la sesión
  ya modificada (WS-254; antes se detenía): cada cambio se cuenta una vez, porque la referencia pasa a ser lo último
  que se vio cambiar.
- **Qué captura el autoguardado (WS-254).** El autoguardado escribe la sesión viva en `<datos>/Autosave/` cada
  `autosaveInterval` (30 s por defecto) si hubo algún cambio desde el anterior. Del estado opaco de los plugins pide
  `getState` sólo a los marcados desde el autoguardado anterior; el resto conserva el último blob conocido. Se marcan:
  (1) los que notifican un cambio de estado; (2) con la carátula abierta, los que la comprobación de la carátula ve
  cambiar, **también con la sesión ya modificada**; (3) con la sesión modificada, cada carátula abierta en cuanto su
  estado se estabiliza (lo que se tocó mientras tanto: ~2 s tras abrirla, ~1 s tras un cue); (4) todas las carátulas
  abiertas cuando la sesión pasa de limpia a modificada (lo que se tocó en ellas sin poner `dirty`); (5) con la sesión
  modificada, la de una carátula que se cierra (lo último que se tocó antes de cerrarla). Así, lo que se cambia sólo
  dentro de una carátula llega al autoguardado y a la recuperación tras un cierre forzado aunque la sesión ya
  estuviera sucia. **Retraso máximo** desde el cambio hasta el archivo: el de su detección (la siguiente pasada de ese
  plugin: ≤ 1 s con un `getState` de menos de 10 ms, que es lo medido con plugins reales; `100 ×` lo que tarde su
  `getState`, con tope de 30 s, si es más lento; más ≤ 0,2 s de la lista de carátulas abiertas; si la carátula se
  acaba de abrir, lo que tarde su estado en estabilizarse, ~2 s) **más** el intervalo del autoguardado (≤ 30 s) más la
  escritura en el hilo Disk. Con plugins normales y el intervalo por defecto, ≤ ~33 s; el peor caso (plugin muy lento
  que acaba de abrir su carátula), ≤ ~62 s. **No captura** (lo recogen el guardado a mano y el cierre, WS-233): lo que
  cambie un plugin cuyo estado no se estabiliza nunca después de abrir la carátula (no fija referencia), ni lo que un
  plugin cambie por su cuenta sin carátula abierta y sin notificarlo. Coste: el de la comprobación (un `getState` de un
  plugin por vuelta del motor como mucho), en el hilo principal; con la sesión modificada no se añade ninguna pasada,
  sólo deja de pararse; nada en el hilo de audio.
- **Sólo lectura.** `session.save` sin ruta (o con la del propio archivo) en una sesión de esquema más nuevo responde
  `session.readOnly` (código estable, no sólo texto): la interfaz lo convierte en «Guardar como…». Con otra ruta guarda y
  la sesión deja de ser de sólo lectura.
- **Rutas.** `session.load` y `session.save {path}` reciben rutas absolutas en UTF-8. Lo mismo `--session` (y
  `--session=`): los argumentos de la línea de órdenes viajan en UTF-8 de la interfaz al motor y dentro de la interfaz
  (antes pasaban por la página ANSI de Windows y las tildes se estropeaban; probado a nivel de función). La comparación
  de rutas de las recientes en Windows pasa a minúsculas sólo ASCII: una ruta que sólo difiere en mayúsculas acentuadas
  (`É` frente a `é`) no se considera repetida (comportamiento actual, anotado).

WS-188: una sesión con valores fuera de rango carga igual, con avisos (`session.gainOutOfRange`, ver `channel.set`). Un
archivo con un número que no cabe ni en un double (p. ej. `1e400`) no es JSON válido para el motor: `session.io` y la
sesión abierta no cambia (antes la excepción del lector salía de la carga y tumbaba el motor).

```json
{"type": "session.set", "id": 83, "data": {"latencyBudgetMs": 5}}
```

`session.set` cambia ajustes de la sesión (cambio parcial). Hoy sólo `latencyBudgetMs` (WS-048 a), el presupuesto de
latencia por canal en ms: se guarda en la sesión y se publica en `state.session.latencyBudgetMs`; el motor no lo aplica.
Un valor fuera de 0 a 1000 o no finito responde `protocol.badMessage`. Lo bloquea el modo SHOW.

```json
{"type": "session.save", "id": 82, "data": {"path": "C:/Users/tecnico/Documents/BacklineDSP/bar-la-ruta-sabado.backline"}}
```

### Audio y catálogo de plugins

`audio.listDevices` (forma de WS-022) devuelve, por backend, los nombres de entradas (`inputs`) y salidas (`outputs`) sin
cargar drivers ni crear dispositivos (milisegundos), si entrada y salida pueden ser dispositivos distintos
(`separateInputsAndOutputs`: WASAPI y DirectSound sí, ASIO no) y los dispositivos del sistema (`defaultInput`,
`defaultOutput`; `null` en ASIO, que no tiene). `devices` lista cada nombre una vez con `isInput`/`isOutput`; con
`"detail": true` cada entrada trae además canales, tasas y buffers (y `error` si el driver no se pudo describir, p. ej.
una interfaz desconectada), descritos en el hilo de dispositivos del motor: el `result` llega cuando terminan todos,
cada uno con como mucho `kProbeTimeoutMs` (6 s). `backend` filtra un solo tipo. Un cliente anterior que mande `{}` y lea
`devices[].name` sigue funcionando.

WS-241 (macOS): la primera orden `audio.listDevices`/`audio.describeDevice` de un motor sin audio abierto puede esperar a
que el sistema conecte el proceso con CoreMIDI y CoreAudio (0,1 s lo normal, varios segundos con el servidor MIDI
parado). Esa espera va en un hilo propio: el motor sigue contestando `ping` y el resto de órdenes y el `result` llega al
terminar, con el mismo contenido. Si el motor se cierra antes, la orden se contesta con `engine.busy` y `details`
`{"reason": "engineStopping"}`. En Windows no cambia nada.

```json
{"type": "audio.listDevices", "id": 90, "data": {}}
```

```json
{"type": "result", "id": 90, "data": {"ok": true, "revision": 1240, "data": {"backends": [{"name": "Windows Audio", "separateInputsAndOutputs": true, "inputs": ["Varios micrófonos (Realtek(R) Audio)"], "outputs": ["Altavoces (Realtek(R) Audio)"], "defaultInput": "Varios micrófonos (Realtek(R) Audio)", "defaultOutput": "Altavoces (Realtek(R) Audio)", "devices": [{"name": "Altavoces (Realtek(R) Audio)", "isInput": false, "isOutput": true}, {"name": "Varios micrófonos (Realtek(R) Audio)", "isInput": true, "isOutput": false}]}, {"name": "ASIO", "separateInputsAndOutputs": false, "inputs": ["Universal Audio Volt"], "outputs": ["Universal Audio Volt"], "defaultInput": null, "defaultOutput": null, "devices": [{"name": "Universal Audio Volt", "isInput": true, "isOutput": true}]}]}}}
```

```json
{"type": "audio.listDevices", "id": 190, "data": {"backend": "ASIO", "detail": true}}
```

```json
{"type": "result", "id": 190, "data": {"ok": true, "revision": 1240, "data": {"backends": [{"name": "ASIO", "separateInputsAndOutputs": false, "inputs": ["Universal Audio Volt"], "outputs": ["Universal Audio Volt"], "defaultInput": null, "defaultOutput": null, "devices": [{"name": "Universal Audio Volt", "isInput": true, "isOutput": true, "inputNames": ["In 1", "In 2"], "outputNames": ["Out 1", "Out 2"], "sampleRates": [44100, 48000, 96000], "bufferSizes": [32, 64, 128, 256], "defaultSampleRate": 48000, "defaultBufferSize": 64, "error": null}]}]}}}
```

`audio.describeDevice` (WS-022) describe un par entrada/salida sin abrir el stream: ASIO lee los metadatos del driver
(`method: "driverQuery"`, sin `createBuffers` ni `start`, así que no corta el audio de otras aplicaciones), WASAPI y
DirectSound crean el objeto de dispositivo (`"deviceObject"`: en modo exclusivo sólo pregunta formatos con
`IsFormatSupported`) y el dispositivo que el motor tenga abierto sale de lo que ya sabe (`"openDevice"`). Si el backend o
un dispositivo no existen en esta máquina se describe el del sistema y `warnings` lo explica (ADR-0004). Los canales por
defecto son los dos primeros de cada lado. Responde al terminar la sonda; si el driver no contesta en `kProbeTimeoutMs`
o falla, `error` con código `audio.deviceFailed` y la descripción parcial en `details`. Cuando el texto de `error` lo escribió el
motor (WS-334 3a), el dispositivo de la lista y la descripción llevan además `errorCode` (`audio.deviceError`) y `errorArgs`
(`{"cause": {…}}`), opcionales, y el `error` del resultado lleva `args` (ver «Errores con `args`» en la sección 5). Cada elemento de
`warnings` (dispositivo de la lista y descripción) puede llevar su causa en `warningCauses` (WS-334, fase 4): una lista del mismo
tamaño y orden que `warnings`, con `{"code", "args"}` o `null` si ese aviso no tiene forma; opcional, y el cliente la ignora si su
tamaño no coincide con el de `warnings`.

```json
{"type": "audio.describeDevice", "id": 191, "data": {"backend": "Windows Audio", "inputDevice": "Varios micrófonos (Realtek(R) Audio)", "outputDevice": "Altavoces (Realtek(R) Audio)"}}
```

```json
{"type": "result", "id": 191, "data": {"ok": true, "revision": 1240, "data": {"backend": "Windows Audio", "inputDevice": "Varios micrófonos (Realtek(R) Audio)", "outputDevice": "Altavoces (Realtek(R) Audio)", "inputNames": ["Input channel 1", "Input channel 2"], "outputNames": ["Output channel 1", "Output channel 2"], "sampleRates": [48000], "bufferSizes": [480], "defaultSampleRate": 48000, "defaultBufferSize": 480, "currentSampleRate": 0, "defaultInputChannels": [1, 2], "defaultOutputChannels": [1, 2], "method": "deviceObject", "warnings": [], "error": null, "elapsedMs": 41.2}}}
```

```json
{"type": "audio.setDevice", "id": 91, "data": {"backend": "ASIO", "inputDevice": "Universal Audio Volt", "outputDevice": "Universal Audio Volt", "sampleRate": 48000, "bufferSize": 64, "inputChannels": [], "outputChannels": []}}
```

```json
{"type": "audio.resetXruns", "id": 94, "data": {}}
```

`audio.resetXruns` (WS-025 b) pone a cero los contadores de xruns del motor de audio y responde `{"applied": true}`. Sin
dispositivo abierto (motor sin audio o apertura fallida) responde ok sin efecto con `{"applied": false}`. No lo
bloquea el modo SHOW. WS-153: pone a cero también `engine.audio.xruns`. Su `since` pasa a la hora del reinicio con
`reason: "user"` y el historial **no se borra**: gana una entrada `reset` que marca desde dónde cuenta la medida nueva.

```json
{"type": "audio.xrunLog", "id": 95, "data": {"sinceSeq": 12}}
```

`audio.xrunLog` (WS-153) devuelve el historial de cortes de audio que el motor guarda en main. Son como mucho las 200
entradas más recientes (`capacity`) con `seq` mayor que `sinceSeq`, que es 0 si se omite. No cambia el audio ni la
sesión y vale en modo SHOW, pero no es una lectura pura: antes recoge los cortes que el motor ya clasificó (pasan al
historial y suben `engine.audio.xruns.lastSeq`) y vuelca a disco el registro pendiente.
- **Respuesta**: `{"entries": [...], "lastSeq": 17, "dropped": 0, "droppedEvents": 0, "since": {...} | null,
  "capacity": 200}`.
  - `dropped` = entradas posteriores a `sinceSeq` que ya se perdieron por el tope del historial.
  - `droppedEvents` = cortes reales que nunca llegaron al historial desde que arrancó el motor: los de la cola del
    callback llena (256), los que pasaron del tope de pendientes en main y los que estaban sin entregar al reabrir o
    cerrar el dispositivo. No cuenta los de la sonda de apertura, que por diseño nunca cuentan. Nunca baja, tampoco
    durante una reapertura. También va en el informe de diagnóstico (`performance.xrunLost`).
  - `since` es el mismo de `engine.audio.xruns`.
- **Cada entrada** lleva `seq` (desde 1, creciente en la vida del motor), `type`, `atMs` (reloj de `pong.clockMs`),
  `wallTimeMs` (ms desde 1970 UTC) y `wallTime` (hora local legible). Según `type`:
  - `cut` (un corte de audio):
    - `kind` es `overload` | `late` | `driver` | `startup` | `interruption`.
    - `source` es `callback` | `gap` | `driver`.
    - `valueMs` es la duración del bloque o el intervalo sin audio; 0 en `driver`.
    - `periodMs` es el periodo del bloque.
    - `msSinceStreamStart` cuenta desde el primer callback del arranque del stream, o `null` si no se sabe.
    - `driverXruns` son los xruns del driver fundidos en el corte o, en `driver`, cuántos hubo.
    - `topProcesses` (WS-159, sólo si el monitor de procesos estaba activo): ver `system.processes`.
  - `reset`: `audio.resetXruns`, con `reason: "user"`.
  - `deviceOpened`: `backend`, `device`, `sampleRate`, `bufferSize`. Los contadores empiezan de cero.
  - `deviceLost`: `backend`, `device` y `reason`, el motivo del motor. Si el motivo tiene forma (WS-334, fase 4) lleva
    además `reasonCause` (`{"code", "args"}`, opcional): el cliente compone `engine.status.audio.lastError` con
    `{"cause": reasonCause}`. El texto de `reason` y el del disco siguen en español.
  - `deviceRestored`: `backend` y `device`. Los contadores empiezan de cero.

Un cliente que lleva la cuenta pide `sinceSeq` = el último `seq` que vio cuando cambia `engine.audio.xruns.lastSeq`.
Las mismas entradas se escriben, por lotes y desde main (nunca desde el hilo de audio), en el registro rotativo
`<carpeta de datos>/logs/audio-cuts.log`, que rota a los 256 KB y conserva 2 anteriores, `audio-cuts.1.log` y
`audio-cuts.2.log`. Si no se puede rotar (otro programa tiene abierto el archivo, un destino ocupado), el archivo se
vacía y empieza con una línea que lo dice; si tampoco se puede vaciar, ese lote no se escribe. El registro nunca crece
por encima del tope más un lote. Las líneas que no se pudieron escribir se cuentan en el informe de diagnóstico
(`performance.xrunLogNotWritten`). Las 20 últimas entradas van también en el informe de diagnóstico
(`performance.xrunHistory`).

```json
{"type": "result", "id": 95, "data": {"ok": true, "revision": 1242, "data": {"entries": [
  {"seq": 13, "type": "cut", "atMs": 61234, "wallTimeMs": 1762978502354, "wallTime": "2026-11-12T21:15:02.354+01:00",
   "kind": "late", "source": "gap", "valueMs": 41.6, "periodMs": 1.333, "msSinceStreamStart": 58821.4, "driverXruns": 1},
  {"seq": 14, "type": "reset", "atMs": 70010, "wallTimeMs": 1762978511130, "wallTime": "2026-11-12T21:15:11.130+01:00",
   "reason": "user"}], "lastSeq": 14, "dropped": 0,
  "droppedEvents": 0,
  "since": {"atMs": 70010, "wallTimeMs": 1762978511130, "wallTime": "2026-11-12T21:15:11.130+01:00", "reason": "user"},
  "capacity": 200}}}
```

#### `system.processes` (WS-159): procesos del sistema por consumo de CPU

```json
{"type": "system.processes", "id": 120, "data": {"top": 10, "sort": "cpu"}}
```

Para el monitor de rendimiento: qué programas del equipo trabajan más mientras suena el audio. **Sólo informa**:
BacklineDSP no cierra, suspende ni cambia la prioridad de ningún proceso ajeno. No cambia el audio ni la sesión, así que
vale en modo SHOW. Nunca corre en el hilo de audio ni en main: un hilo propio de baja prioridad lee el sistema.
- **Petición**: `top` es el número de procesos que se devuelven (se acota a 1-50; 15 si se omite). `sort` es `"cpu"`
  (por defecto) o `"memory"`, y es el criterio por el que se **ordena y se recorta**: con `cpu` los `top` son los N que más
  CPU gastan, y con `memory` los N que más memoria usan. **Ojo (UI)**: reordenar por memoria en la interfaz una lista pedida
  con `sort: "cpu"` sólo reordena esos N; para ver los que más memoria usan hay que pedir `sort: "memory"`. Un `sort` que no
  sea `cpu` ni `memory` se rechaza. Cada petición mantiene
  vivo el muestreador: el hilo arranca con la primera y se para solo tras unos 10 s sin peticiones, así que el cliente
  la repite (la UI, cada 3 s) mientras el monitor esté abierto. Sin peticiones no hay hilo y el coste es cero. Quien la
  hace recibe una copia de la última muestra; nunca espera por la lectura del sistema.
- **Respuesta**: `{"supported": true, "warmingUp": false, "sort": "cpu", "intervalMs": 2000, "sampledAtMs": 123456,
  "wallTimeMs": 1762978502354, "wallTime": "2026-11-12T21:15:02.354+01:00", "cpuTotalPercent": 41.0,
  "processes": [{"name": "chrome.exe", "pid": 1234, "cpuPercent": 28.4, "memoryMb": 812.5, "self": false}, ...]}`.
  - `processes` va ordenada y recortada a `top` según `sort`: por `cpuPercent` descendente (empate: más memoria, luego
    pid) o por `memoryMb` descendente (empate: el orden por CPU).
  - `cpuPercent` es sobre el total de la máquina (100 = todos los núcleos) y se calcula entre dos muestras (cada 2 s).
    `cpuTotalPercent` es la CPU de toda la máquina en el mismo intervalo. `memoryMb` es la memoria de trabajo.
  - `self` es `true` para Workstage: el pid propio y cualquier ejecutable cuyo nombre empiece por `workstage` o `backlinedsp` (WS-230 b: los ejecutables cambian de nombre en la parte c; la
    interfaz y el motor son procesos distintos).
  - `warmingUp: true` en la primera respuesta (y en la primera tras una parada por inactividad): aún no hay dos muestras,
    así que la CPU no se puede calcular. Lleva `processes: []` y `sampledAtMs`, `wallTimeMs`, `wallTime` y
    `cpuTotalPercent` a `null` en lugar de ceros engañosos; a los ~2 s hay datos.
  - `supported: false` en los sistemas sin implementación (macOS por ahora): sin hilo y sin error. La forma exacta es
    `{"supported": false, "warmingUp": false, "sort": "cpu", "intervalMs": 2000, "sampledAtMs": null, "wallTimeMs": null,
    "wallTime": null, "cpuTotalPercent": null, "processes": []}`: nunca una hora de 1970 ni ceros.
  - `sampledAtMs` usa el reloj de `pong.clockMs`.
- **Privacidad**: de cada proceso sólo se publica el nombre del ejecutable (sin ruta ni línea de órdenes ni usuario), el
  pid, la CPU y la memoria. Se leen sólo los datos que el sistema deja ver sin elevar privilegios ni pedir permisos.
- **Relación con los cortes**: mientras el muestreador esté activo (hay una muestra completa y una petición en los
  últimos ~10 s), cada entrada `cut` **nueva** de `audio.xrunLog` lleva además `topProcesses: [{"name", "cpuPercent"}]`
  con los 3 procesos con más CPU de la última muestra, tomados en main al registrar el corte (nunca en el hilo de
  audio; pueden tener hasta ~2 s de antigüedad). Sin muestreador activo el campo no aparece. **Es coincidencia en el
  tiempo, no causa demostrada**: un programa muy activo cuando hubo un corte puede ser la causa o no. `topProcesses` no va
  en `engine.audio.xruns.last` ni en el informe de diagnóstico (que no lleva nombres de programas del usuario) ni en el
  registro en disco.

`audio.setDevice` acepta `inputDevice` y `outputDevice` por separado; canales vacíos = los que usa la sesión (o los dos
primeros de cada lado si no usa ninguno; WS-022 y WS-056). El motor lo abre en segundo plano (sonda en el hilo de
sondas y `open()` en el hilo de dispositivos, WS-060 b) y el `result` llega al abrir o al fallar; mientras tanto
`engine.audio.state` es `opening` y el motor sigue atendiendo comandos. Es estricto: un `backend`, `inputDevice` u
`outputDevice` que no existe en esta máquina falla (no se sustituye por el del sistema; eso sólo se hace con la
preferencia de una sesión, ADR-0004). Si abre, la preferencia pasa a la sesión (`audio.deviceHint` con `input` y
`output`, `sampleRate`, `bufferSize`) y la ensucia. Si falla, `error` con código `audio.deviceFailed`, el motivo en
`message` y `details = {"restored": true}` si había un dispositivo abierto y el motor vuelve a él (si falló la sonda o
el nombre no existe, el anterior ni se llega a cerrar): `engine.audio` vuelve a `running` con el anterior y `lastError`
con el motivo. Sin anterior, o si tampoco se pudo reabrir, `details = {"restored": false}` (con `restoreError`) y el
motor queda sin audio con `engine.audio.state = "error"` hasta el siguiente `audio.setDevice`. En los dos casos la
sesión no cambia. Un `audio.setDevice` que llega con otro abriéndose espera a que ése termine y recibe su propio
`result`. Lo bloquea el modo SHOW.

```json
{"type": "plugins.list", "id": 92, "data": {}}
```

```json
{"type": "scanner.start", "id": 93, "data": {"formats": ["VST3"], "extraPaths": ["D:/Plugins"], "rescanAll": false}}
```

`scanner.start` lanza el escaneo en un proceso aparte (el propio ejecutable con `--scan-worker`) y responde de inmediato;
falla con `engine.busy` si ya hay uno. `plugins.scan` es el mismo comando sin filtros. El progreso llega como deltas de
`/scanner` (como mucho unos 10 por segundo): `running`, `filesDone`, `filesTotal`, `currentFile` y, al terminar,
`lastSummary` `{found, fromCache, failures: [{file, reason}], cancelled}`. `reason` es `crashed`, `timedOut`,
`notAPlugin` (el archivo no contiene plugins del formato) o `loadError` (el formato informó de un error). Un plugin que
crashea o se cuelga (30 s) se anota además en la lista negra y el escaneo sigue; los otros dos no. `scanner.cancel` no hace nada si no hay escaneo. El catálogo no va en
`state.full` por tamaño:

```json
{"type": "plugins.catalog", "id": 92, "data": {}}
```

devuelve `{"plugins": [PluginDescription...]}` (`plugins.list` es un alias). Desde WS-048 (a) cada descripción lleva
`latencySamples48k` (latencia medida por el escáner al instanciar el plugin con `ProcessSetup {48000, 64, 2}`; `-1` si
no se pudo medir, p. ej. un instrumento, un plugin que no acepta estéreo o una entrada de una caché anterior) y
`latencyVariesWithBuffer` (`true` si la latencia cambia al preparar con bloques de 128). A otra tasa, la UI escala
`latencySamples48k * tasa / 48000`. La caché de plugins (`catalog.json`, versión 2) lee también la versión 1 sin
re-escanear; las entradas antiguas quedan con `-1` hasta que el usuario pulse "Buscar de nuevo" (`rescanAll`).

Desde WS-086 (b) cada descripción lleva `thumbnail`: `null` o `{revision, width, height}`, la última miniatura vista de
ese tipo de plugin (la que sirve `plugin.thumbnail {ref}`; sin audio real, siempre `null`).

Desde WS-089 cada descripción lleva además `absolutePath` (sólo si el cliente es la UI local por loopback; los clientes
`remote`, aunque usen el token local, no lo reciben): la ruta real del archivo o bundle en la máquina del motor
(`.vst3`, `.clap`, `.component`), a diferencia de `path`, la ruta simbólica que se guarda en la sesión. Una caché
anterior sin el campo se completa al leer con la ruta de la entrada, sin re-escanear. `state.full.scanner.roots` lista
`[{format, path}]` con las carpetas estándar que escanea el motor en esta máquina (las de cada formato más `CLAP_PATH`),
se publica al arrancar y tras cada escaneo y no incluye las `extraPaths` de `scanner.start`.

`scanner.start` con `rescanAll: true` (y sin cancelar) reconstruye el catálogo sólo con lo encontrado en las carpetas
estándar más las `extraPaths` recibidas: los plugins de carpetas que ya no se escanean desaparecen del catálogo y de
la caché. Si se pasa `formats`, sólo se purgan esos formatos. La lista negra se conserva, pero sólo con archivos que
siguen existiendo. Con `rescanAll: false` el escaneo es incremental y nunca purga.

```json
{"type": "scanner.blacklist", "id": 120, "data": {}}
```

devuelve `{"files": [{"path": "C:/Plugins/malo.vst3", "reason": "crashed", "when": "2026-10-28T10:00:00Z"}]}` (`reason`:
`crashed` o `timedOut`, con esa grafía también en `lastSummary.failures`; una lista guardada por una versión anterior con
`Crashed`/`TimedOut` se lee normalizada).

```json
{"type": "scanner.unblacklist", "id": 121, "data": {"path": "C:/Plugins/malo.vst3"}}
```

saca el archivo de la lista negra para reintentarlo en el próximo escaneo y responde `{"removed": true}`. Si el archivo no
estaba en la lista responde el error `notFound.blacklist` (antes `removed: false`). No lo bloquea el modo SHOW.

### Cadenas de Reaper (`.RfxChain`, WS-038)

```json
{"type": "chain.exportRfx", "id": 101, "data": {"channelId": "ch1", "path": "C:/Users/tecnico/Documents/voz.RfxChain"}}
{"type": "chain.importRfx", "id": 102, "data": {"channelId": "ch2", "path": "C:/Users/tecnico/Documents/voz.RfxChain"}}
```

`chain.exportRfx` escribe la cadena del canal como texto de Reaper (identidad, orden, bypass y nombre de cada plugin) y
responde `{"exported": 3, "path": "...", "warnings": []}`; un canal con routing libre exporta sólo su `chain` en orden y
lo avisa en `warnings`. `includeState: true` añade el estado (apagado por defecto). Desde WS-099 es el **estado vivo**: antes de
escribir, el motor pide `getState()` a las instancias de los plugins de ese canal (en el hilo principal, como al guardar;
nunca en el hilo de audio), así que un plugin recién cargado o ajustado con `param.set` sale con sus ajustes. Cada llamada
se cronometra y avisa con `plugin.slowState` si pasa de 5 ms. Un plugin que no entrega estado (sin instancia, fallido o con
un códec no reconocido) se exporta sin él y `warnings` lo dice con un texto que empieza por `plugin.noState:`; si el plugin tenía un estado anterior en la sesión y el vivo falla, se exporta el anterior y `warnings` también lo anota (WS-101). Exportar no marca la sesión como modificada salvo que algún blob capturado haya cambiado. Formato del
estado por tipo: `<VST` con la cabecera provisional no verificada con Reaper; CLAP como campo final opcional (base64) de la
línea propia `# WS-CLAP <bypass> "<id>" "<nombre>" "<fabricante>" [<estado base64>]`; AU como línea propia
`# WS-AU-STATE <base64>` justo tras su bloque `<AU` (el bloque de estado de AU en Reaper no está verificado). Las líneas
propias son comentarios que sólo lee BacklineDSP y la lectura acepta la línea CLAP sin el campo. `chain.importRfx` restaura
el estado de VST3, CLAP y AU si el plugin se resuelve con el mismo formato (para AU, mismo nombre); si no, lo guarda en bruto
y lo lista en `stateNotImported`. Añade los plugins al final de la cadena del canal, o desde la posición `slot` (opcional,
desde 0; ausente o fuera de rango = al final), y responde
`{"imported", "missing": [], "stateNotImported": [], "substituted": [], "warnings": []}`: lo que no está en el catálogo
queda `missing` y su estado se conserva en bruto. Falla con `limit.pluginInstances` (sin cambiar nada) si no caben,
`notFound.channel`, `limit.channels` (canal fuera de la edición) o `session.io` (archivo ilegible o que no es una cadena).
`chain.importRfx` queda bloqueado por el modo SHOW; `chain.exportRfx` no.

**`warningCauses` (WS-334, fase 4ab L3).** Los dos resultados llevan, junto a `warnings`, una lista paralela `warningCauses` del
mismo tamaño y orden: la causa `{"code": "chain.*", "args": {…}}` de cada aviso (`null` si ese aviso no tiene forma). Sólo aparece
si alguno la tiene. El cliente compone cada elemento con `engine.status.chain.warning` = `{cause}` y `{"cause": elemento}`
(la plantilla de la causa está en `engine.cause.chain.*`: `exportFreeRouting`, `exportPluginMissing`, `exportLv2`, `exportClap`,
`exportNoState`, `exportCodec`, `exportLiveState`, `importFreeRouting`, `importFormat` y, en `chain.importRfx`, los de la lectura
del archivo: `parseUnclosed`, `parseNotAChain`, `parseBadState`, `parseUnsupportedBlock`, `parseNoName`, `parseBadClassId`). El
texto español de `warnings` no cambia, tampoco el prefijo «plugin.noState: » de los dos avisos de estado (el inglés no lo lleva).
Un cliente que no conozca el campo enseña `warnings`.

### Routing libre, envíos y buses (WS-025)

Editan el routing que la sesión ya guarda (ADR-0006, anexo E). Los extremos tienen el texto de la sesión: `in`, `pre`,
`trim` (del propio canal), `chN.in` (entrada de otro canal, p. ej. una key), `plN` y `ndN`. `from` es una salida (`in`,
`chN.in`, `plN`, `ndN`) y `to` una entrada (`plN`, `ndN` o `pre`); `pre -> trim -> salida` y la toma de los envíos los
pone siempre el motor. `port` es `main` salvo `sidechain`, que sólo vale hacia un plugin. Conectar o añadir un nodo a un
canal lineal lo pasa antes a forma libre; repetir una conexión no cambia nada. El motor edita la sesión y publica los
deltas (`routing`, `nodes`, `sends` y `shape` del canal); aplicar el grafo al audio es otra tarea (WS-011 c).

```json
{"type": "routing.connect", "id": 100, "data": {"channelId": "ch1", "from": "in", "to": "pl2", "port": "main"}}
```

```json
{"type": "routing.connect", "id": 101, "data": {"channelId": "ch1", "from": "ch2.in", "to": "pl2", "port": "sidechain"}}
```

```json
{"type": "routing.disconnect", "id": 102, "data": {"channelId": "ch1", "from": "in", "to": "pl2", "port": "main"}}
```

```json
{"type": "routing.addNode", "id": 103, "data": {"channelId": "ch1", "kind": "sum"}}
```

```json
{"type": "routing.removeNode", "id": 104, "data": {"channelId": "ch1", "nodeId": "nd5"}}
```

```json
{"type": "send.add", "id": 105, "data": {"channelId": "ch1", "to": {"bus": "ch3"}, "pre": false}}
```

```json
{"type": "send.add", "id": 106, "data": {"channelId": "ch2", "to": {"sidechain": "pl2"}, "pre": true}}
```

```json
{"type": "send.set", "id": 107, "data": {"channelId": "ch1", "nodeId": "nd7", "gainDb": -9.0, "mute": false}}
```

```json
{"type": "send.remove", "id": 108, "data": {"channelId": "ch1", "nodeId": "nd7"}}
```

```json
{"type": "channel.addBus", "id": 109, "data": {"name": "Bus FX", "width": 2, "out": [5, 6]}}
```

```json
{"type": "routing.toLinear", "id": 110, "data": {"channelId": "ch1"}}
```

- `routing.addNode`, `send.add` y `channel.addBus` responden con `{"nodeId": "nd5"}` o `{"channelId": "ch6"}`.
  Los nodos Host (`ndN`, envíos y nodos propios) comparten numeración y no se reutilizan.
- `send.add` a un bus necesita un canal `kind: "bus"`; a una key, un plugin que esté en la cadena de algún canal.
  `routing.cycle` si el envío o la conexión cerraría un bucle (un bus que se envía a sí mismo, o la key de un plugin
  alimentada desde su propio canal); el modelo queda intacto. `routing.noSidechain` si el plugin se preparó sin bus de
  sidechain. `routing.badEndpoint` para una dirección imposible (`pre`/`trim` como origen, `in` como destino, un plugin
  de otro canal) y para quitar la última conexión de un canal libre, porque un `routing` vacío significa forma lineal
  (usa `routing.toLinear`). `notFound.endpoint` si el extremo no existe y `notFound.connection` si no existe el cable.
- `routing.toLinear` pasa el canal a forma lineal si `shape` lo permite (`classifyChannel == Linear`); si no responde
  `routing.notLinear`. En un canal ya lineal no hace nada.
- Al borrar un plugin se quitan las conexiones que lo nombran (reconectando sus orígenes con sus destinos para no
  cortar la señal) y los envíos a su key; al borrar un canal, los envíos hacia él y las tomas de su entrada. Un plugin
  que cambia de canal pierde sus cables en el canal de origen.
- Con `send.set`, la ganancia y el mute son control continuo (valen en modo SHOW); cambiar `pre` o el destino (`to`)
  altera el grafo y se bloquea.

#### Reverb compartida en pocas órdenes (WS-161, aditivo: `protocolVersion` sigue en 1.0)

```json
{"type": "send.add", "id": 140, "data": {"channelId": "ch1", "to": {"bus": "ch5"}, "pre": false, "gainDb": -60.0, "mute": false}}
```

```json
{"type": "send.set", "id": 141, "data": {"channelId": "ch1", "nodeId": "nd7", "to": {"bus": "ch6"}}}
```

```json
{"type": "channel.addBus", "id": 142, "data": {"name": "Reverb", "width": 2, "out": [1, 2],
  "plugin": {"format": "VST3", "uid": "0F1E2D3C4B5A69788796A5B4C3D2E1F0"},
  "sendFrom": {"channelId": "ch1", "pre": false, "gainDb": -60.0}}}
```

- `send.add` acepta `gainDb`? y `mute`? iniciales: el envío nace ya con ellos, sin pasar por 0 dB. Sin ellos nace a
  0 dB y abierto, como antes (que un envío nuevo nazca cerrado lo decide el cliente mandando `gainDb`, p. ej. `-60`;
  desde WS-186, −60 dB o menos es silencio real, ver «El mínimo es silencio» en `channel.set`).
  Un `gainDb` que no es un número finito o que pasa de +6 dB responde `protocol.badMessage` (WS-188, ver «El máximo es
  +6 dB» en `channel.set`); igual en `send.set` y en `sendFrom`.
- `send.set` acepta `to` (`{bus}` o `{sidechain}`, exactamente uno): cambia el destino **conservando `nodeId`, `gainDb`,
  `mute`, `pre` y los valores del envío en los snapshots**. Valida como `send.add`: `notFound.channel` (el bus no existe),
  `routing.badEndpoint` (no es un bus), `notFound.node` y `routing.noSidechain` (key), `notFound.endpoint` (el plugin no
  está en ninguna cadena), `routing.cycle` (el cambio cierra un bucle) y `limit.channels` (canal fuera de la edición).
  Si falla, la sesión queda intacta. Se puede combinar con `gainDb`/`mute`/`pre` en la misma orden (se aplica todo o
  nada). Es estructural: con SHOW activo responde `show.locked`; `send.set` sólo con `gainDb`/`mute` sigue permitido.
- `channel.addBus` acepta `plugin`? (`ref` como en `plugin.load`: `format`, `uid`, `name`?) y `sendFrom`?
  (`{channelId, pre?, gainDb?, mute?}`): crea el bus, carga el plugin en su cadena y crea el envío del canal indicado
  hacia el bus **en una sola orden**, sobre una copia de la sesión (regla de copia, sección 9). Responde
  `{"channelId": "ch6", "pluginId": "pl9", "nodeId": "nd12"}` (`pluginId` sólo con `plugin`; `nodeId`, el envío, sólo con
  `sendFrom`). Si falla cualquier parte (`limit.channels`, `limit.pluginInstances`, `plugin.layoutUnsupported`, o los de
  `send.add` para `sendFrom`: `notFound.channel`, `routing.cycle`...) no se crea nada: ni sesión, ni `revision`, ni audio,
  ni ids gastados. Un plugin que no está en el catálogo se acepta como faltante, igual que `plugin.load`. Con SHOW activo
  se bloquea, con o sin `plugin`/`sendFrom`. A diferencia de `plugin.load`, la respuesta de `channel.addBus` **no** incluye
  `latencySamples`: léela del estado (`plugins.<id>`) cuando el plugin esté listo.
- Los snapshots guardan el nivel y el mute de un envío **por su `nodeId`, no por su destino**: tras `send.set {to}` los
  valores guardados siguen valiendo para el mismo envío, ahora hacia el destino nuevo.

### Salida a bus, toma de los envíos y papel del bus (WS-165, fase 2 de routing)

Aditivo: `protocolVersion` sigue en 1.0, un cliente que no manda los campos nuevos no cambia nada y uno que no los conoce
los ignora al leer el estado. Diseño en ADR-0013 (decisiones 6 y 7).

```json
{"type": "channel.set", "id": 150, "data": {"channelId": "ch1", "out": [], "outBus": "ch5"}}
{"type": "channel.set", "id": 151, "data": {"channelId": "ch1", "outBus": null, "out": [1, 2]}}
{"type": "channel.set", "id": 152, "data": {"channelId": "ch5", "busRole": "group"}}
{"type": "send.add",    "id": 153, "data": {"channelId": "ch1", "to": {"bus": "ch4"}, "from": "pl1", "pre": false, "gainDb": -60.0}}
{"type": "send.set",    "id": 154, "data": {"channelId": "ch1", "nodeId": "nd7", "from": "nd5"}}
{"type": "send.set",    "id": 155, "data": {"channelId": "ch1", "nodeId": "nd7", "from": null}}
{"type": "channel.addBus", "id": 156, "data": {"name": "Batería", "width": 2, "busRole": "group", "outFrom": "ch3"}}
```

- **`channel.set {outBus}`**: `"chN"` (un bus) o `null` (quitar). Además de `out` (el motor admite salida física y grupo a
  la vez), la señal entera del canal, tras su fader, entra en el bus: sin nivel propio, sin entrar en los cues y el
  PÁNICO no la calla. Con `out` en la misma orden se aplican **de una vez** (un solo cambio de grafo y un solo delta,
  como el patch de WS-148). Un bus puede salir a otro bus (Bombo → Batería → Máster). Sin `outBus` la salida a bus
  no cambia. Errores (si falla, no cambia nada de la orden): `notFound.channel` (el canal o el bus no existen),
  `routing.badEndpoint` (el destino no es un bus), `routing.cycle` (el propio bus o un bucle, p. ej. A → B → A),
  `limit.channels` (el canal o el bus están fuera de la edición) y `protocol.badMessage` (no es un id de canal).
  `outBus` sobre sí mismo: un canal de entrada responde `routing.badEndpoint` (no es un bus) y un bus `routing.cycle`.
  Un bucle que pasa por envíos (un bus que envía a otro que sale de vuelta por `outBus`) también es `routing.cycle`.
  `outBus` sí pasa la comprobación de canal activo (`limit.channels`); `busRole` **no** (sólo es de la sesión, no procesa).
- **`channel.set {busRole}`**: `"fx"` (bus de efecto, el valor por defecto de todo bus) o `"group"`. Sólo guarda el papel
  del bus en la sesión para que las interfaces lo ofrezcan en el sitio correcto: no cambia el grafo ni el audio. En un
  canal de entrada, o con otro valor, responde `protocol.badMessage`. El estado lo publica en `channels.<id>.busRole`.
- **`send.add` / `send.set {from}`**: de dónde toma la señal el envío, siempre **del propio canal**:
  `"in"` (la entrada, antes de todo), `"plN"` (tras ese plugin de la cadena), `"ndN"` (tras esa unión Sum),
  `"pre"` (la toma clásica tras toda la cadena y antes del fader) o `"trim"` (la clásica tras el fader). `"chN.in"` del
  propio canal equivale a `"in"`. `"pre"` y `"trim"` se normalizan a la toma clásica: ponen `pre` a `true`/`false`
  (mandan sobre el `pre` de la misma orden) y no guardan `from`. Con una toma intermedia, `pre: false` hace que el envío
  siga el fader, el mute y el solo del canal, y `pre: true` lo deja independiente. `send.set {from: null}` vuelve a la
  toma clásica que diga `pre` (`from: null` en `send.add` es lo mismo que no mandarlo). `send.set {from}` conserva `nodeId`,
  nivel, mute y los valores de los snapshots. Errores (no cambia nada): `notFound.endpoint` (`plN`/`ndN` inexistente),
  `routing.badEndpoint` (de otro canal, `chN.in` ajeno, o un `ndN` que no es una suma: un envío o un nodo Send del propio
  canal no son toma), `routing.cycle` (la toma cierra un bucle, p. ej. un envío a la key de `pl1` tomado tras `pl1`),
  `notFound.node` (`send.set` de un envío que no existe), `limit.channels` y `protocol.badMessage` (texto que no es un
  extremo). Si el plugin o la unión de una toma se borra, el envío vuelve a su toma clásica y sigue existiendo.
- **`channel.addBus {busRole, outFrom}`**: `busRole` (`"fx"` por defecto) fija el papel del bus nuevo. `outFrom: "chN"` es
  la orden compuesta de «+ Nuevo grupo…»: crea un grupo que recibe las salidas físicas de `chN` (y su salida a otro
  bus, si la tenía) y deja a `chN` saliendo sólo por él (`outBus` = el bus nuevo, `out: []`), todo en **una orden
  atómica**. Con `outFrom`, `busRole` vale `"group"` aunque no venga; `out` debe ir vacío (`"fx"` o `out` con valores →
  `protocol.badMessage`) y no se combina con `sendFrom`. Responde `{"channelId": "ch6"}` (+ `pluginId` si trae
  `plugin`). Si algo falla (`notFound.channel`, `limit.channels`, `limit.pluginInstances`...) no se crea nada ni se gastan
  ids ni cambia la `revision`.
- **Estado publicado**: ver la sección 3 (`outBus`, `busRole` y `from` resuelto en cada envío).
- **SHOW**: cambiar el routing se bloquea con `show.locked`: `channel.set` con `outBus` (también `null`) o `busRole`,
  `send.set` con `from` (también `null`), `send.add` y `channel.addBus` (con o sin `busRole`/`outFrom`). El nivel y el mute
  del canal y de los envíos siguen funcionando.
- **Compatibilidad con la sesión**: `outBus`, `busRole` y `sends[].from` ya se guardan desde WS-164 (ADR-0004, enmienda).
  Una beta anterior que abra una sesión con salidas a bus conserva `outBus` sin aplicarlo y pierde `from` al guardar.

### Modo SHOW (WS-025)

```json
{"type": "show.set", "id": 111, "data": {"on": true}}
```

Con el modo SHOW activo (`engine.showLocked`), el motor responde `show.locked` a: `plugin.load`, `plugin.remove`,
`plugin.move`, `plugin.replace`, `channel.add`, `channel.addBus`, `channel.remove`, `channel.move` (WS-135), `channel.set` con `in`, `out`, `outBus` o `busRole` (WS-165),
`audio.setDevice`, `snapshot.update`, `snapshot.delete`, `plugin.copy`, `session.set` (WS-048), `routing.*`, `send.add`, `send.remove`, `send.set` con `pre`, `to` (WS-161) o `from` (WS-165) y
`chain.importRfx` (WS-038), `snapshot.setKeyTrigger`, `session.new`, `session.load` y `session.revert` (WS-127, WS-249; `session.save`, `session.recent.remove` y `session.recent.clear` siguen permitidas), y (WS-062) a `control.setDevice`, `control.setOsc`, `control.binding.add`,
`control.binding.update`, `control.binding.remove` y `control.learn.start`, y a `audio.loopback.start` (WS-054). Si
hay un learn armado al activar SHOW, el motor lo cancela y publica el delta de `state.control.learn.armed`; una medida de
loopback en curso también se cancela (`audio.loopback.cancel` sigue permitido). `control.devices` y `control.learn.cancel` siguen
permitidos.
Es la misma lista que `ShowModePolicy` de la UI. Siguen operativos los parámetros, el bypass, el mute y la ganancia,
`channel.set` con `inputGainDb` (WS-211: es mezcla, como el fader; WS-215: con `chainOutGainDb`, que se ignora con aviso), `send.set` con `gainDb`/`mute`, `channel.solo`, `channel.listenInput` (WS-219 b2), `listen.set` sin `out` (sólo punto y nivel, WS-252 b E5; con `out` y `listen.clear` sí se bloquean), `audio.resetXruns`, `audio.xrunLog`, `snapshot.save`/`recall`/`rename`/`setColour`/
`setTrigger`, el resto del control externo (`control.devices`, `control.learn.cancel`), la lista negra
y el botón de pánico (`panic.set`, WS-050), que nunca se bloquea. Los bindings MIDI ya aprendidos (también los de
pánico) siguen actuando en SHOW: lo bloqueado es cambiarlos.

### Órdenes de los módulos (WS-260 e3)

Un módulo del motor que aporta la edición (ADR-0015) atiende las órdenes que empiezan por su id más un punto
(`<module>.<command>`; la Free no tiene módulos). La orden lleva `id` y su `data` es un objeto JSON:

```json
{"type": "<module>.<command>", "id": 120, "data": {"x": 1}}
```

- **Prefijo.** Sólo llegan al módulo las órdenes cuyo `type` empieza por su id más un punto. Si el módulo no existe, no
  arrancó o no atiende órdenes, el hilo de red contesta `protocol.unknownType` (con `revision` 0), como a cualquier tipo
  desconocido.
- **Ids reservados (WS-265 h3).** El primer segmento del id de un módulo no puede ser un espacio de nombres de core: el de
  una orden, el de un código de error (`protocol`, `auth`, `limit`, `notFound`…) ni los que core usa en avisos y diagnósticos
  (`connection`, `data`, `internal`, `license`, `module`, `solo`, `thumbnail`). Ese módulo no arranca y deja
  `engine.moduleUnavailable`.
- **SHOW.** Lo decide cada módulo (`ProtocolExtension::allowedInShow`). Con el modo SHOW activo y una orden que el módulo
  no permite, el motor responde `show.locked` sin llamar al módulo; la lista de arriba no incluye las órdenes de módulo.
- **Orden de llegada.** Lo que el módulo publica (`modules.<id>`) o avisa mientras atiende la orden sale en un `delta`
  con `cause {clientId, id}` **antes** del `result`. Una orden de módulo no marca la sesión como modificada.
- **`result.data`.** Es el objeto JSON que devuelve el módulo; sin `data` si no devuelve nada.
- **Errores.** Un módulo puede devolver un código de core (`protocol.badMessage`, `notFound.snapshot`…; llega sin
  cambios), uno propio con su prefijo (`<module>.<motivo>`) o `license.required` (§9). Si el módulo lanza una excepción, o
  devuelve un `data` o unos `details` que no son un objeto JSON, o falla sin código, el motor responde `internal` y sigue
  con la orden siguiente. Los errores también quedan en el informe de diagnóstico.

### Botón de pánico (WS-050 a y c)

```json
{"type": "panic.set", "id": 120, "data": {"on": true}}
```

Con `on: true` cada canal activo deja pasar su entrada una sola vez (WS-050 c). La salida de su `pre`, que es la suma
de todas sus ramas, cruza hacia la entrada del canal retrasada la ruta más larga del canal hasta el `pre` (su PDC): la
señal llega a la misma muestra con y sin pánico, así que al volver no hay salto de fase. Da igual cuántas ramas
paralelas tenga el canal: dos ramas iguales dan exactamente la entrada, no el doble. Los plugins siguen procesando
detrás del cruce, sin oírse, y su estado sigue siendo real para la vuelta. Los envíos a bus (`send.add` con `bus`) se
silencian, así que un bus queda en silencio; los envíos a la key de un plugin no se tocan. Un canal sin plugins ni ramas
no cambia. Si la entrada de un canal no llega a su `pre` (por ejemplo, sólo entra como key de un generador), el canal da
silencio: el pánico no hace sonar lo que no se oía. El cruce dura `kPanicRampMs` (5 ms), sin clics y sin asignar
memoria en el audio. Trim, mute, solo y patch siguen funcionando sobre el seco. Es un control del motor, no una
edición: no cambia la sesión ni la marca sucia, no recompila el grafo, no entra en snapshots y `snapshot.recall` no lo
quita (el recall se aplica debajo: parámetros, bypass y niveles cambian y suenan al desactivarlo). `plugin.bypass` y
`send.set` durante el pánico se guardan igual y se oyen al salir. `panic.set` con `on: false` devuelve cada canal a la
suma de sus ramas y cada envío a su nivel. Si con el pánico activo el PDC de un canal cambia (por ejemplo, un plugin
dispara su latencia), el grafo se recompila como siempre y el seco pasa al retardo nuevo con un fundido: sin clic, con
un hueco igual al aumento de latencia. Repetir el mismo valor responde `ok` sin aviso. Vale en modo SHOW, desde el
remoto y desde la CLI (`backlinedsp-cli panic on|off`). Al cambiar, el motor envía `notice` `panic.on` (warning) o
`panic.off` (info) y publica `engine.panic`.

**Prioridad: PÁNICO funciona siempre (WS-179 c).** `panic.set` no ocupa hueco en la cola de órdenes (sección 8) y main
lo despacha en su siguiente vuelta antes que los `ping` y que el resto de órdenes pendientes (los `panic.set` entre sí,
en su orden de llegada). Tiene su propia cola, de `kMaxPendingPanicPerClient` (16) por cliente: por encima, y sólo
entonces, el hilo de red contesta `engine.busy` con `details` `{"reason": "panicQueueFull", "scope": "client", "limit":
16}` (un cliente que inunda no llena la memoria ni deja a main sin servicio; las 16 encoladas se aplican en orden y la
rechazada se puede reintentar; el rechazo cuenta en `rejectedClient` del diagnóstico, junto con los `commandQueueFull`);
la cola llena de órdenes normales nunca la afecta. Además, `on: true` de un cliente que ya recibió `welcome` no
espera a main: el hilo de red pide el pánico al audio al recibirlo y el bloque siguiente ya cruza al seco con la rampa de
5 ms, aunque main esté ocupado (cargando un plugin, midiendo un editor, adoptando un estado) o tenga cientos de órdenes
por delante. El pedal hace lo mismo desde el hilo MIDI: un binding de pánico con `note` (al pulsar), con `cc` (desde 64)
o con `pc` (sólo si el pánico está apagado y ningún binding de `pc` con banco del mismo programa le puede ganar) actúa al
llegar el mensaje, salvo con un learn armado; como mucho 16 bindings de pánico usan el atajo (el resto, por main). Con la
bandeja MIDI llena el mensaje del pedal se pierde, pero no su petición. **Apagar nunca usa el atajo**: `on: false`,
soltar la nota, el `cc` por debajo de 64 y el `pc` que apaga los aplica main (también se adelantan en la cola). Y lo que
el atajo pidió, main lo aplica y lo publica siempre como activar antes de soltarlo, aunque entretanto el cliente se haya
desconectado, el motor se esté cerrando o el mapa MIDI haya cambiado (otra sesión, un binding quitado, un learn armado):
el audio sólo sale del pánico con una orden explícita de apagar. Si llegan `on` y `off` casi a la vez gana el último,
como siempre; un `off` que main despache antes de un `on` urgente posterior no lo quita. Como `panic.set` se adelanta, su
`result` puede llegar antes que los de órdenes anteriores del mismo cliente. El `result`, el aviso `panic.on` y
`engine.panic` siguen saliendo de main: con main ocupado salen en su primera vuelta tras la operación larga (anunciada
con `pong.busy`), así que mientras dura el audio ya está en pánico y `engine.panic.on` aún dice `false`; otro toque en el
botón manda otro `on` (sin efecto), nunca un `off`.

Garantía, con el dispositivo en marcha: el audio empieza a cruzar al seco, como mucho, **dos bloques del dispositivo**
después de que el motor recibe la orden (o el mensaje MIDI), sin depender de main; en tiempo depende del búfer (2,7 ms con
64 muestras a 48 kHz; unos 85 ms con 2 048) y a eso se suman lo que tarde el sistema en entregar el mensaje al hilo de
red o MIDI y la latencia de salida del driver, como a cualquier control. Sin dispositivo abierto, o durante su
reapertura, no hay audio que silenciar: el pánico queda pedido y el primer bloque al volver ya sale en seco. Un plugin
o un canal que entra en el grafo mientras el pánico está pedido y aún sin aplicar nace ya cruzado. El presupuesto de
20 ms por vuelta de main no corta una orden larga ya empezada: el `result` de `panic.set` puede esperar a que esa orden
acabe (el audio no). Medido con el motor real y el dispositivo simulado de 64 muestras a 48 kHz (1,33 ms por bloque), en
Windows, del envío del cliente al primer bloque que ya cruza al seco (mediana / máximo, segunda ronda de WS-179 c): 1,5 / 1,7 ms con main libre (antes 2,6 / 2,7) y 1,0 / 1,6 ms con main
ocupado (antes 1 203 ms, lo que le quedaba a la carga); el pedal, 0,01 / 2,0 ms con main libre y 0,00 / 0,26 ms con main ocupado (antes 1 202 ms); con
la cola de órdenes llena, 0,6 / 1,0 ms (antes `engine.busy`: no se aplicaba). Con una cola larga main despacha
`panic.set` tras la vuelta en curso: 20 ms con 200 órdenes de 1 ms por delante (antes, detrás de toda la cola: 216 ms). Main «ocupado» en esa
medida es una carga en frío **simulada**: el plugin de pruebas (TestPlugin) con 1,5 s de retardo inyectado al
instanciarse, declarada con `pong.busy` como una real; no se ha medido con un VST3 real.

Propuesta para una tarea de UI (no implementada): un campo aditivo en el `pong` (sólo si es `true`, como `busy`) con lo
que suena ahora, `audioPanic` = petición urgente sin confirmar o pánico aplicado, que el hilo de red puede calcular en
el `pong.busy`; la UI pintaría «PÁNICO activo (el motor confirmará)» y el remoto lo usaría al vencer su plazo de 5 s en
vez de «El motor no respondió».

### Medida de loopback (WS-054)

```json
{"type": "audio.loopback.start", "id": 130, "data": {"output": 3, "input": 3}}
{"type": "audio.loopback.cancel", "id": 131, "data": {}}
```

Mide la latencia real del dispositivo con un cable de la salida `output` a la entrada `input` (canales físicos desde 1;
sin valor, la primera salida y la primera entrada abiertas; deben estar abiertas, si no `protocol.badMessage`). Responde
al momento con `{"id": 1, "output": 3, "input": 3}` y `engine.audio.loopback.phase` pasa a `measuring`; el resultado
llega en el estado (`done` o `noSignal`) y con un `notice` `audio.loopback`, en como mucho 2 s más 5 ms de rampa. El
motor no toca el grafo: el renderer del dispositivo lo envuelve y, durante la medida, deja la salida elegida sólo para
la señal de prueba y le pasa al grafo la entrada elegida en silencio (el retorno no entra en la sesión ni sale por la
PA), con una rampa de 5 ms al entrar y al salir; el resto de canales sigue igual. Por repetición: 100 ms de silencio
(en los últimos 50 se mide el fondo: offset DC y pico de ruido), un impulso de una muestra a `levelDb` (por defecto y
como máximo −6 dBFS) y hasta 1 s de escucha; la llegada es el pico de |x − DC| en los 2 ms que siguen al primer cruce de
max(4 × fondo, −60 dBFS). Tres repeticiones y mediana; si no cruza en 1 s, `noSignal`. Errores: `audio.deviceFailed`
sin dispositivo abierto (o con uno abriéndose, o sin audio en este rol), `engine.busy` con otra medida en curso,
`show.locked` en modo SHOW. `audio.loopback.cancel` (nunca bloqueado) responde `{"cancelled": true}` si había una
medida y la deja en `idle` con `error: "medida cancelada"`; `show.set` con `on: true` cancela la medida en curso.
Cerrar o reabrir el dispositivo durante la medida la deja en `idle` con su `error`; si el stream deja de entregar
bloques, el motor la da por perdida a los 5 s (`kLoopbackWatchdogMs`). Desde la CLI: `backlinedsp-cli loopback
[<salida> <entrada>] [--level=<dBFS>]` (espera el resultado; sale 0 con `done`) y `backlinedsp-cli loopback cancel`.

### Datos del usuario, migración y variables de entorno (WS-230 b)

**Carpeta de datos.** Una sola función (`userDataDirectory()` en `core`; la interfaz la llama, no tiene copia):
`BACKLINEDSP_DATA_DIR` si está definida (alias antiguo `WORKSTAGE_DATA_DIR`; si están las dos manda la nueva); si no,
`%LOCALAPPDATA%\BacklineDSP`, `~/Library/Application Support/BacklineDSP` o `$XDG_DATA_HOME/BacklineDSP`
(`~/.local/share/BacklineDSP`). Las sesiones nuevas se proponen en `Documentos/BacklineDSP`; `Documentos/Workstage` no se
mueve ni se borra.

**Migración.** Si existe la carpeta antigua `…/Workstage` y NO la nueva, la aplicación y el motor la mueven entera al
arrancar, **antes de leer nada de ella** (`main` de Free y Pro llama a `migrateUserData()`; la hace el primero que
llega —normalmente la interfaz— y el segundo encuentra la carpeta ya movida; ni los autotests ni el proceso del escáner
la tocan; con `BACKLINEDSP_DATA_DIR`/`WORKSTAGE_DATA_DIR` definida no hay migración). Se mueve con un `rename` de la
carpeta; si falla (otro volumen, un archivo en uso) pasa a archivo a archivo: copia, verifica (tamaño y contenido) y
sólo entonces borra el origen, así que nunca se pierde un archivo; lo que no se pueda mover se queda en la carpeta
antigua y se reintenta en el próximo arranque (`partial`). Si hay un `engine.lock` vivo en la carpeta antigua (un motor
de Workstage en marcha) no se mueve nada (`postponed`): BacklineDSP arranca con datos vacíos y deja en la carpeta nueva
un marcador, que **no** cuenta como «migrada»: el siguiente arranque, con el motor antiguo ya cerrado, mezcla (lo que ya
existe en la nueva manda; lo antiguo en conflicto se deja donde estaba). Resultado: `moved`, `postponed`, `partial`,
`nothingToMigrate` o `skipped` (variable definida).

**Dónde se publica.** `<carpeta de datos>/migration.json` (`status`, `from`, `to`, `at`, `files`, `pending`,
`announced`; no existe si no hubo nada que migrar) y, al arrancar, el motor lo convierte en los avisos `data.migrated`,
`data.migrationPartial` y `data.migrationPostponed` (sección 7), que recibe cada cliente al conectar (junto a los
avisos de la última carga de sesión). El aviso de `moved`/`partial` se da una vez por vida del registro; el de
`postponed` en cada arranque.

**Variables de entorno de ejecución.** Nombre nuevo `BACKLINEDSP_*`; el nombre antiguo `WORKSTAGE_*` se acepta como alias
y, si están los dos, manda el nuevo. Un valor vacío cuenta como no definida. Son: `DATA_DIR` (carpeta de datos),
`ENGINE_TOKEN` (llave del motor relanzado, ver «Token entre relanzamientos»: la interfaz la pasa con el nombre nuevo y
el motor limpia las dos), `LICENSE` (sólo Pro: ruta de la licencia), `NO_FOREGROUND_GUARDIAN=1`,
`NO_FOREGROUND_HANDOFF=1`, `SIM_FAULTS` y `SIM_AUDIO_WARMUP_MS` (pruebas con el audio simulado). Las variables de las
herramientas de medida y capturas (`DUMP_FILE`, `MEASURE_LISTEN`, `MEASURE_STAGE_GAIN`, `MEASURE_STAGE_METERS`,
`WS215_CAPTURE_DIR`, `WS219_DEMO_DIR`) pasan al prefijo `BACKLINEDSP_` sin alias.

### Informe de diagnóstico (WS-051 a)

```json
{"type": "diagnostics.report", "id": 130, "data": {"format": "markdown", "includeNotices": true}}
{"type": "diagnostics.save", "id": 131, "data": {"format": "json"}}
```

`diagnostics.report` compone el informe en el hilo principal a partir del documento de estado y devuelve el texto en
`result.data.text` (siempre una cadena: en `json` es el JSON serializado con sangría y un salto final). `format` solo
admite `markdown` y `json`; otro valor, o un campo con tipo equivocado, da `protocol.badMessage`. Con
`includeNotices: false` se omiten los últimos avisos (`notices` es `null` en el JSON). Solo lee: vale en modo SHOW y no
cambia la sesión ni la `revision`.

`diagnostics.save` escribe ese mismo informe de forma atómica (temporal y renombrado; sin `.bak`). Sin `path` va a
`<carpeta de datos>/diagnostics/backlinedsp-<AAAAMMDD>-<HHMMSS>.md` (o `.json`) en hora local, con sufijo `-2`, `-3`… si ya
existe; la carpeta de datos es la de `engine.json` (`%LOCALAPPDATA%\BacklineDSP`, `~/Library/Application Support/BacklineDSP`,
`$XDG_DATA_HOME/BacklineDSP`; `BACKLINEDSP_DATA_DIR` la sustituye, ver «Datos del usuario»). Con `path` debe ser absoluta y no una carpeta (si no,
`protocol.badMessage`); se crean las carpetas que falten. Un fallo de disco da `session.io`. El `result` lleva `path`
(con barras `/`), `bytes` y `format`. Tampoco cambia la sesión y vale en modo SHOW.

El informe contiene el nombre del equipo y rutas locales (carpeta de datos, sesión y plugins con fallo); la UI lo
avisa antes de exportarlo. El anillo de avisos guarda los últimos 50 `notice` que el motor envía y los comandos que
rechaza (`source` `notice` o `command`), de más antiguo a más reciente, con `atMs` en el reloj de `pong.clockMs`; los
propios `diagnostics.*` rechazados no entran. Los avisos que llevan `reason` (`solo.cleared`: `listenOutputsChanged` o
`deviceChanged`; `listen.unavailable`: `missingChannels`…, WS-252) lo conservan: es la clave `reason` del JSON y, en la tabla
de Markdown, «(motivo: …)» tras el mensaje. Los que llevan sujeto (WS-257) conservan `nodeId` o `channelId` (claves del JSON)
y en la tabla de Markdown se escribe «(pl3)» o «(ch2)» tras el mensaje: el texto ya no dice qué plugin o canal era. Secciones del Markdown, en este orden: 1 Aplicación y motor, 2 Sistema,
3 Dispositivo de audio, 4 Rendimiento (CPU y xruns), 5 Latencia por canal y ruta, 6 Plugins cargados, 7 Escáner y lista
negra, 8 Avisos y errores recientes, 9 Control MIDI y OSC, 10 Red, 11 Sesión; cabecera con versión y fecha UTC y línea
final `Generado por BacklineDSP <versión>`.

Forma del JSON (`schemaVersion: 1`; los campos desconocidos se ignoran al leer, los nuevos solo se añaden):

```json
{"schemaVersion": 1, "generatedAt": "2026-10-29T22:45:15Z", "generator": "BacklineDSP 0.9.0-beta.1",
 "app": {"product", "version", "protocolVersion", "uptimeMs", "showLocked", "panic"},
 "system": {"os", "cpu", "cores", "memoryMb", "hostName"},
 "audio": {"state", "backend", "deviceName", "inputDevice", "outputDevice", "sampleRate", "bufferSize",
           "effectiveBufferSize", "numInputs", "numOutputs", "inputLatencySamples", "outputLatencySamples",
           "deviceLatencyMs", "openMs", "lastError", "lastErrorCode"?, "lastErrorArgs"?,
           "device": {"method", "inputs", "outputs"}},
 "performance": {"xruns" (WS-153: el mismo `engine.audio.xruns`), "xrunHistory" (las 20 últimas entradas de
                 `audio.xrunLog`, o null sin audio), "xrunLost" (cortes que no llegaron al historial, o null),
                 "xrunLogNotWritten" (líneas del registro en disco que no se pudieron escribir, o null),
                 "cpuLoad", "measuredPeriodMs", "driverXruns", "overruns", "callbackGaps",
                 "maxGapNs", "maxCallbackNs", "peakGapNs", "peakCallbackNs",
                 "recall": {"recalls", "fullRecalls", "paramsSent", "paramsSkipped"} | null, "nonFiniteOutputs",
                 "oversizeBlocks", "recallRetries", "graphGeneration"},
 "latency": {"maxOutputSamples", "maxOutputMs", "generation", "budgetMs",
             "channels": [{"id", "name", "kind", "shape", "active", "latencySamples", "latencyMs", "compensationSamples"}],
             "delays": [{"from", "to", "samples", "port"?}]},
 "plugins": [{"id", "channel", "label", "format", "name", "vendor", "version", "latencySamples", "latencyMs",
              "instance", "bypass", "missing", "active"}],
 "scanner": {"running", "lastSummary", "blacklist": [{"path", "reason", "when"}]},
 "notices": [{"atMs", "source", "level", "code", "message", "reason"?}] | null,
 "control": {"midiDevice", "midiOpen", "bindings", "lastMessage", "dropped", "oscOpen", "oscPort", "lastError",
             "lastErrorCode"?, "lastErrorArgs"?},
 "network": {"lan", "port", "addresses", "clients": [{"kind", "name"}],
             "commandQueue": {"pending", "peakPending", "limitPerClient", "limit", "rejectedClient", "rejectedEngine",
                              "maxWaitMs", "dispatched", "busyPongs"} | null},
 "session": {"name", "id", "path", "sizeBytes", "dirty", "readOnly", "channels", "plugins", "snapshots",
             "latencyBudgetMs", "dataDirectory"}}
```

Desde la línea de comandos: `backlinedsp-cli diagnostics [--json] [--no-notices]` imprime el informe tal cual y
`backlinedsp-cli diagnostics [--json] --save | <ruta>` lo guarda y muestra el `result` (una ruta relativa se hace absoluta
con la carpeta actual).

### Red y remoto web (WS-037)

```json
{"type": "network.set", "id": 112, "data": {"lan": true}}
```

**Lectura y escritura en el mismo socket en Windows (WS-179 c).** ixwebsocket 12.1.0 esperaba para escribir con
`WSAEventSelect` sobre el mismo socket en que el hilo de red espera para leer, y Windows sólo admite una asociación por
socket: tras llenarse el socket de salida de un cliente, el motor dejaba de leerle (sus órdenes, `panic.set` incluido, se
perdían hasta que el latido lo daba por caído). El motor compila en Windows una copia de `IXSocket.cpp` con una línea
cambiada para que la espera de escritura use `select()` (`cmake/BacklineDSPDependencies.cmake`). Limitación que queda, propia de la biblioteca: mientras el socket hacia un
cliente está lleno porque ese cliente lee despacio, el motor no lee sus órdenes, tampoco su `panic.set` ni el atajo al
audio que éste dispara, durante 0,5–2 s acotados por su latido; sólo afecta a ese cliente. El pedal MIDI de pánico no
depende de la red.

`network.set` abre (`lan: true`) o cierra la escucha del motor en la LAN. ixwebsocket no permite reatar un servidor en
marcha, así que el motor cierra el socket y lo vuelve a abrir en el mismo puerto: **todos los clientes se cortan** y
reconectan (la UI de escritorio ya lo hace con su backoff; la app web también). El `result` y el `delta` de
`network.lan` salen antes del corte (el motor espera hasta 500 ms a vaciar las colas). Si el puerto no se puede reatar,
el motor restaura la escucha anterior, deja `network.lan` como estaba y envía un `notice` `network.lanFailed`. No lo
bloquea el modo SHOW. Con el remoto web abierto en la LAN, el token de `engine.json` es la llave (ADR-0003); no hay otra
autenticación.

### Control externo (WS-025, entrega b de WS-018)

```json
{"type": "control.devices", "id": 112, "data": {}}
```

devuelve `{"devices": [{"id": "dev-1", "name": "Mi Controlador"}]}`.

```json
{"type": "control.setDevice", "id": 113, "data": {"device": "Mi Controlador"}}
```

```json
{"type": "control.setOsc", "id": 114, "data": {"enabled": true, "inPort": 9000, "outHost": "192.168.1.20", "outPort": 9001}}
```

```json
{"type": "control.learn.start", "id": 115, "data": {"action": {"kind": "setMute", "channel": "ch1"}, "label": "Mute voz"}}
```

```json
{"type": "control.learn.cancel", "id": 116, "data": {}}
```

```json
{"type": "control.binding.add", "id": 117, "data": {"source": "pc:1:5:b129", "action": {"kind": "recallSnapshot", "snapshot": "sn2"}, "label": "Canción 2"}}
```

```json
{"type": "control.binding.update", "id": 118, "data": {"bindingId": "bd1", "source": "pc:2:9", "label": "Balada"}}
```

```json
{"type": "control.binding.remove", "id": 119, "data": {"bindingId": "bd1"}}
```

- `control.setDevice` guarda el `id` del dispositivo aunque se pida por nombre; `control.deviceNotFound` si no está en la
  lista. `""` quita el dispositivo.
- `control.setOsc` abre el puerto; si no puede (`control.oscPortBusy`) conserva la configuración anterior.
- `control.learn.start` arma el MIDI learn (`state.control.learn.armed`); el siguiente mensaje MIDI crea el binding con la
  acción y la etiqueta dadas (si no hay etiqueta, una descriptiva) y el delta lleva `cause.source = "midi"`. Caduca a los
  30 s. `action` tiene la forma de `state.control.map.bindings.<id>.action`. El destino de la acción debe existir
  (`notFound.snapshot`, `notFound.node`, `notFound.param`, `notFound.channel`).
- `control.binding.add` responde `{"bindingId": "bd3"}`. `control.invalidSource` si `source` no es un origen válido (tipo,
  canal 1-16 o `*`, número 0-127, banco sólo en `pc`); `control.notFoundBinding` en `update`/`remove` si no existe.

- `state.control.lastMessage` (WS-062) es el último mensaje MIDI recibido: `{kind: "programChange"|"controlChange"|"note",
  channel, number, value, ageMs}`, o `null` si no ha llegado ninguno. Para un PC `value` vale 0; para una nota es la
  velocidad. El motor lo publica como mucho cada 100 ms: en una ráfaga sólo viaja el último mensaje de cada ventana.
  `ageMs` es la edad al publicar y no se refresca después (evita deltas continuos); si el cliente quiere la edad viva,
  la cuenta desde que recibe el delta. También refleja los mensajes que consume el learn. Lo permite el modo SHOW.

### Medidores, estado y cierre

```json
{"type": "meters.subscribe", "id": 94, "data": {"rateHz": 30, "points": ["in", "out", "channel"]}}
```

`points` vacío o ausente = los cuatro puntos clásicos (`in`, `out`, `channel`, `plugin`). WS-211: `channelIn` (la
entrada del canal tras su ganancia de entrada) se mide **bajo demanda**: sólo se envía a quien lo pide por su nombre, y
el motor sólo lo mide mientras algún cliente conectado lo tiene suscrito (al darse de baja, cambiar la lista o cerrar la
conexión, se apaga; el sonido no cambia). Una suscripción sin él recibe exactamente lo de antes. **WS-215:** `chainOut`
(la salida de la cadena, retirada con su ganancia) se sigue **aceptando** en `points` para no romper un cliente antiguo,
pero no da datos nunca (como un punto «sin dato»: `chainsOut` no sale en el cuadro) ni enciende la medición; una lista
con sólo `"chainOut"` no equivale a la lista vacía.

```json
{"type": "meters.subscribe", "id": 98, "data": {"points": ["channel", "channelIn"]}}
```

```json
{"type": "meters.unsubscribe", "id": 95, "data": {}}
```

```json
{"type": "state.get", "id": 96, "data": {}}
```

```json
{"type": "engine.shutdown", "id": 97, "data": {"save": true}}
```

```json
{"type": "engine.shutdown", "id": 98, "data": {"save": true, "onlyIfLastUi": true}}
```

`onlyIfLastUi` (WS-198): si hay otra interfaz de escritorio conectada, el `result` es `ok` con `"data": {"kept": true}` y el
motor sigue (sin guardar ni parar); si no, se comporta como sin el campo.

## 7. Medidores, avisos, latido y despedida

`meters` (motor → suscritos, como máximo 30 Hz): `in`/`out` por canal físico (índice 0 = canal 1), `channels` y
`plugins` por id; cada par es `[pico, rms]` por línea de audio. `points` de `meters.subscribe`: `in`, `out`, `channel`,
`plugin`, `channelIn` (WS-211, bajo demanda) y `chainOut` (WS-215: aceptado, sin datos). En v1.1 pasa a binario.

```json
{"type": "meters", "data": {"seq": 812, "in": [[0.51, 0.2], [0.48, 0.19]], "out": [[0.62, 0.25], [0.6, 0.24]], "channels": {"ch1": [[0.62, 0.25]], "ch2": [[0.0, 0.0]]}}}
```

WS-211: con `channelIn` suscrito, el cuadro añade `channelsIn` (entrada del canal tras su ganancia de entrada; también
un bus), por id de canal con `[pico, rms]` por línea, como `channels` (WS-215: `chainsOut`, de la beta.17 y la beta.18,
ya no sale):

```json
{"type": "meters", "data": {"seq": 813, "in": [], "out": [], "channels": {"ch1": [[0.31, 0.12]]}, "plugins": {}, "channelsIn": {"ch1": [[0.50, 0.20]]}}}
```

**«Sin dato» no viaja como un nivel.** Mientras no se mide (recién suscrito, hasta el primer bloque medido) el motor no
tiene dato de un canal: ese canal **falta** en `channelsIn` (no hay `null`, ni 0, ni −1 —el 0 es silencio—) y la clave
`channelsIn` falta del cuadro si no trae ningún canal. Un cliente trata «falta» como «sin dato» y no dibuja nada para ese
canal. Los cuadros sin ella son idénticos a los de antes de WS-211.

WS-252 (bus de escucha): con una salida de escucha designada y el punto `channel` suscrito, el cuadro añade `listen`: el
nivel que sale por la escucha (tras su nivel de escucha), `[pico, rms]` por línea (una con escucha mono, dos con un par).
Sin solos sale en silencio (`[0, 0]`); sin escucha designada la clave falta y el cuadro es idéntico al de antes. El bus de
escucha es interno: no aparece en `channels` ni en `channelsIn` (su id reservado, `ch16777215`, nunca se publica).

```json
{"type": "meters", "data": {"seq": 814, "in": [], "out": [], "channels": {"ch1": [[0.62, 0.25]]}, "plugins": {}, "listen": [[0.20, 0.08], [0.20, 0.08]]}}
```

`notice` (motor → todos): avisos que no son estado.

```json
{"type": "notice", "data": {"level": "warning", "code": "session.pluginMissing", "message": "Falta TDR Nova (VST3); se conservan su estado y sus parámetros"}}
```

`level` es `info`, `warning` o `error`; `code` es estable y `message` está en español: es el texto de respaldo (CLI, informe,
logs, clientes antiguos y avisos sin `args`), no necesariamente el que se enseña (ver `args` más abajo). Campos
opcionales (se escriben sólo si tienen valor y quien no los conoce los ignora): `loadId` (WS-195 f), `reason` (WS-252 b), `args` (WS-334) y,
desde WS-257, el **sujeto** del aviso: `nodeId` (`"pl3"`, el plugin) o `channelId` (`"ch2"`, el canal o bus). Un aviso lleva
como mucho uno de los dos: los de un plugin llevan `nodeId` y no su canal (el plugin puede moverse de canal con
`plugin.move`). Un valor que no es un id de su tipo (un número, `"ch2"` en `nodeId`) se ignora al leerlo, sin perder el
resto del aviso. El texto ya no lleva `plN`, `chN` ni `ndN`: nombra al plugin (su etiqueta; si no, el nombre del catálogo;
si no, el uid) o al canal (su nombre; si no, «Canal N»), y el cliente usa el sujeto para relacionar el aviso con su plugin
o su canal (apagar la fila al quitarlo). Un motor anterior no envía los campos y sus textos llevan `plN`: el cliente trata
ese aviso como antes.

```json
{"type": "notice", "data": {"level": "error", "code": "plugin.loadFailed", "message": "No se pudo cargar EQ voz: no acepta 2 canales a 96000 Hz. Suena en seco.", "nodeId": "pl3", "args": {"plugin": "EQ voz", "cause": {"code": "plugin.rejected", "args": {"count": 2, "rate": 96000}}}}}
```

**`args` (WS-334, ADR-0019 §9, enmienda M1–M3).** Objeto JSON plano con lo que un cliente necesita para componer el texto en
su idioma: el cliente toma la clave `engine.notice.<code>` de su catálogo (`i18n::trJson`, `i18n/engine/<idioma>.json`) y
rellena sus marcadores con `args`. Reglas:

- **M2 · Presencia.** Sólo se escribe cuando el `message` de ese aviso tiene su forma en `i18n/engine/es.json`; aunque sea
  `{}`. Un aviso sin forma (la mayoría, por ahora), sin `args`, o con algo que el cliente no puede componer (clave o causa
  desconocida, marcador sin valor, JSON ilegible), se muestra con `message`. Un motor o un cliente anteriores se ignoran
  entre sí sin romperse. Al leer sólo se acepta un objeto: otro tipo se ignora sin perder el resto del aviso.
- **M3 · Contenido.** (1) Los textos que son datos van tal cual y no se traducen: el nombre de un plugin o de un canal (`plugin`,
  `channel`), el formato (`format`), la excepción o el texto de un plugin o de un driver (`exception`). (2) Los enteros van sin
  formato (`count` elige el plural; `rate`, `expected`). (3) `form` es la variante de la frase: la clave pasa a ser
  `engine.notice.<code>.<form>` (p. ej. `plugin.loadFailed` con `"form": "noCause"`). (4) Como mucho una **causa**
  `{"code": c, "args": {…}}`, que el cliente compone antes con `engine.cause.<c>` y entra como texto tras «:»; una causa
  que es texto de un plugin o del cargador va como texto. Un aviso sin nombre de plugin o de canal (se mostraría «un plugin»
  o «Canal N») no manda `args` hasta que los nombres por defecto los ponga el cliente.
- **M5 · Paridad.** El catálogo `es` del motor reproduce carácter a carácter el `message` de cada forma con sus `args`
  (test `ws334 engine notices: the es catalog rebuilds the message`): nada visible cambia en español.
- **M6 · Hilos.** El motor arma `args` en su hilo principal, donde ya arma `message`; nunca en el hilo de audio. El cliente
  compone en su hilo de interfaz.
- **M7 · Identidad.** La deduplicación y el seguimiento de un aviso siguen usando `code`, el sujeto, `reason` y `message`, nunca
  el texto compuesto.

Los textos de los avisos con `args` salen de la misma tabla que los de los errores (`core/src/protocol/EngineTexts.h`): `message` y
`args` se generan juntos, de modo que no pueden separarse (WS-334 2a1, R1).

**Textos libres del estado (WS-334 fase 3a, ADR-0019 §9).** Cuatro campos del documento de estado llevan un texto en español
que escribe el motor: `engine.audio.lastError`, `error` de cada dispositivo (lista de `audio.listDevices` y `engine.audio.device`),
`engine.audio.loopback.error` y `control.lastError`. El texto de siempre no cambia. Cuando lo escribió el propio motor, el campo lleva
al lado dos opcionales, con el prefijo del campo (`lastErrorCode`/`lastErrorArgs`, `errorCode`/`errorArgs`):

| Campo | `…Code` | Cliente compone |
|---|---|---|
| `engine.audio.lastError` | `audio.lastError` | `engine.status.audio.lastError` |
| `error` del dispositivo (lista y descripción) | `audio.deviceError` | `engine.status.audio.deviceError` |
| `engine.audio.loopback.error` | `audio.loopbackError` | `engine.status.audio.loopbackError` |
| `control.lastError` | `control.lastError` | `engine.status.control.lastError` |

`…Args` es siempre `{"cause": {"code": c, "args": {…}}}`: la plantilla del estado es sólo `{cause}` y la causa se compone con
`engine.cause.<c>` (`device.*`, `asio.*`, `loopback.*`, `control.*`; con `"form"` dentro de `args` si la causa tiene variantes,
p. ej. `device.noChannel` con `input`/`output`). Desde la fase 4 una causa puede llevar otras en sus `args`, hasta dos niveles
contados desde el texto (texto → causa → causa; enmienda de M3): un texto que junta dos motivos (la apertura que falla y,
además, la vuelta al dispositivo anterior) es la causa `device.restoreFailed` con `cause` y `restoreCause` (cada una, una causa
o el texto del driver). Un número con decimales viaja como **objeto número** `{"number": x, "decimals": n[, "sign": "always"]}`
(`n` de 0 a 3; `x` ya redondeado a `n` decimales; el cliente lo escribe con el separador decimal del idioma y el menos U+2212;
el motor no lo manda si `x` no es finito o `|x| ≥ 1e6`: ese texto sale sin `args`). La unidad la escribe la plantilla. Lo que viene del driver, del sistema o de una excepción
(`detail`, `exception`, el nombre de un dispositivo) viaja como dato y no se traduce; un texto que es todo del driver (el
`openError` de JUCE) no lleva campos nuevos: el cliente enseña el campo de texto. Los campos nuevos aparecen y desaparecen con
el texto (un delta los quita al limpiarse el error); un cliente anterior ignora lo que no conoce. Los motivos nunca se arman
en el hilo de audio: nacen en el hilo principal, en el de dispositivos o en el de sondas.

Quedan sin forma (siguen sólo como texto): el texto del driver de `AudioEngine::open()`, el motivo de un `deviceLost` que es
texto del driver, la parte de `control.lastError` que copia el error de otra orden y el texto que un test inyecta como si fuera
del motor (`failNextOpens`: hace de texto del driver). Desde la fase 4 tienen forma: el resultado de la medida de latencia
(`audio.loopback`, `"form": "measured"`, con `latencyMs` como objeto número), el aviso de «no se cumple el buffer»
(`device.cadenceFailed`, con `deliveredPct`), los dos motivos juntos (`device.restoreFailed`), el texto de cada elemento de
`warnings` de la descripción de un dispositivo y de `audio.deviceMissing` (`device.useSystem.*`, `device.outputSubstituted`,
`device.inputSubstituted`, `device.simulated.*`) y `reason` de las entradas `deviceLost` de `audio.xrunLog`.

**Listas paralelas (fase 4).** `warnings` de cada descripción de dispositivo (`audio.devices[]` y la respuesta de
`audio.describeDevice`) puede llevar al lado `warningCauses`: una lista del mismo tamaño y orden que `warnings` con la causa
`{"code", "args"}` de cada aviso o `null` si ese aviso no tiene forma; sólo aparece si alguno la tiene. El cliente compone cada
elemento con `engine.status.audio.deviceWarning` = `{cause}`. Las entradas `deviceLost` de `audio.xrunLog` llevan `reasonCause`
(la misma causa que `lastError`; sólo si existe): el cliente compone `engine.status.audio.lastError` con `{"cause":
reasonCause}`. El texto del disco sigue en español.

Avisos con `args` hoy (WS-334): `plugin.loadFailed`, `plugin.notInCatalog`, `session.pluginMissing`,
`plugin.stateRejected`, `plugin.nonFinite`, `plugin.noState`, `plugin.latencyDiffers`, `plugin.exception`,
`engine.internalError`, `audio.channelRejected`, desde la fase 2a3 `session.openFailed` (`path` y `reason`, ver sección 5) y, desde la
fase 3a, `audio.deviceLost` (`reason`: una causa o el texto del driver; sin motivo, `"form": "noReason"`), `audio.deviceRestored`,
`audio.deviceFailed` (`detail`: una causa o el texto del driver, que es también el que inyecta un test; `"form": "keepsPrevious"` añade `device`, el que sigue sonando),
`audio.loopback` (`"form": "noSignal"`, con `output` e `input`; `"form": "stalled"`; y, desde la fase 4, `"form": "measured"` con `output`, `input`, `latencyMs` (objeto número de 2 decimales), `latency`, `reportedInput`, `reportedOutput` y `undeclared`), `audio.reopening` y, desde la fase 4,
`channel.listenExpired` y `plugin.listenExpired` (`channel` o `plugin` con el nombre propio; un plugin sin nombre, sin `args`; un canal sin nombre propio manda `channel` como la causa `{"code": "session.label.channel", "args": {"number": N}}` (WS-348: «Canal N»); `"form": "inChannel"` añade `channel`), `license.overLimit`, `listen.unavailable` (`"form": "missingChannels"` con `outputs`, o `"overlap"`), `panic.on`, `panic.off`,
`network.lanFailed` (`port`, `host`, `detail`; `"form": "restoreFailed"` o `"notStarted"`; `ServerStartResult::errorArgs` los trae del servidor), `session.recoveryKept`, `session.originalCopyFailed` (`file`), `channel.chainOutGainRetired` (`channel`),
`solo.cleared` (sin `args` propios; `"form": "listenOutputsChanged"`, `"deviceChanged"` o ninguna), `engine.moduleUnavailable` (`module`; `"form": "noId"`), `plugin.slowState` (`plugin`, `ms`), `thumbnail.unavailable` (`plugin`),
`audio.deviceMissing` (`cause`), `data.migrated`, `data.migrationPartial` (`files`; `"form": "more"` añade `more`), `data.migrationPostponed`, `session.newerSchema` (`schema`, `supported`) y el error `internal` (`"form": "command"`, con `command`). Los avisos de los módulos (`ModuleNotice.args`) pasan tal cual si son un objeto JSON.

**Avisos de la carga de sesión con `args` (WS-334, fase 4ab C3).** Todos los avisos `Warning` que `parseSession` deja al abrir
una sesión llevan `args` con `"form"` cuando la plantilla tiene varias formas: `session.gainOutOfRange` (`"above"`,
`"aboveNode"`, `"invalid"`, `"invalidNode"`, `"inputNotNumber"`, `"inputRange"`; `where` y `what` son piezas y las cantidades,
objetos número de un decimal con `"sign": "always"`), `session.chainOutGainRetired` y `session.inputGainClamped` (sin forma,
`"two"`, `"three"` o `"many"` según los canales; `"many"` (cuatro o más, WS-348) lleva `a`, `b` y `c` (los tres primeros) y `count` (cuántos más): «A, B, C y 2 más: …»), `session.unknownChannelKind`, `session.invalidBusWidth`,
`session.busHasInput`, `session.invalidBusRole`, `session.unknownBusRole`, `session.invalidRouting` (`"outBus"`, `"sends"`,
`"nodes"`, `"routing"`, `"sendTap"`), `session.missingField` / `session.invalidType` / `session.invalidId` y los de un destino,
un tipo de nodo, un extremo o un puerto no válidos (`"form": "routing"`, `"routingElement"` o `"routingField"`; sus `args` son
`channel`, `what` y, a veces, `field`), `session.duplicateNode` (`"sends"`, `"nodes"`), `session.danglingReference` (doce
formas), `session.sidechainPort` (`"send"`, `"connectionNotPlugin"`, `"connection"`), `session.invalidConnection`,
`session.routingCycle` (`"outBus"`, `"sendTap"`), `session.pluginStateEncoding`, `session.pluginStateHash`,
`session.unknownScope`, `session.invalidColor`, `session.unknownTrigger`, `session.ndAboveNext`, `session.badLatencyBudget`,
`session.badListen`, `session.invalidControl` (ocho formas; `binding` y `problem` son piezas), `session.foreignDataKept`
(`"one"`, `"two"`, `"three"` y las mismas con `Routing`) y `session.newerSchema`. Los sujetos de cada texto («Canal 2 · Guitarra»,
«Cue 4», «Plugin «Gate» (canal 3)», «un envío», «de la entrada del canal 3») son **piezas**: causas `{"code", "args"}` de
`engine.cause.session.*` (`label.*`, `endpoint.from.*`, `endpoint.to.*`, `part.*`, `field.*`, `foreign.*`, `control.*`) que el
cliente compone dentro del texto, nunca a más de dos niveles contados desde el texto. Los ids internos (`nd7`, `pl9`), lo que
viene del archivo (`kind`, `role`, `color`, la toma guardada) y el nombre de un canal o de un plugin son datos y no se traducen.
Un aviso sin `args` (un número que no cabe en un objeto número, un esquema mayor que 2^31)
se enseña con `message`. Los `Info` del lector (`session.foreignKept`) no se reenvían a ningún cliente.

**El motivo de que una sesión no abra** (`session.io.openFailed`, `session.openFailed`): `args.reason` es una causa
`{"code": "session.<código>", "args": {…}}` que el cliente compone con `engine.cause.session.<código>[.<forma>]` cuando el
error del lector la lleva (`invalidJson` con `"form": "syntax"` o `"root"`, `notASession`, `invalidSchemaVersion`, `invalidType`
con las piezas `session.type.expected.*` y `session.type.actual.*`, `missingField`, `outOfRange`, `invalidId`, `unknownFormat`,
`duplicateId`) y `session.noReason` si no queda ningún motivo; si no la lleva, el texto tal cual (`"reason": "…"`). Sólo
un error cuyos `args` no pasen de un nivel dentro de la causa se publica así; un aviso que haga de motivo sale como texto.

Los avisos no se guardan: un cliente que se conecta después no los recibe (lo que sigue siendo cierto está en el estado). Códigos
que emite el motor (WS-025 b):

| `code` | Nivel | Cuándo |
|---|---|---|
| `session.pluginMissing` | warning | (lleva `nodeId`, WS-257) un plugin de la sesión no está en el catálogo: al abrir una sesión con el catálogo ya escaneado o al terminar un escaneo que lo deja sin binario. Uno por plugin; `plugins.<id>.missing` pasa a `true` |
| `license.overLimit` | warning | la sesión recién abierta pasa de los límites de la edición (canales o instancias): se conserva entera pero lo que sobra no suena (`active: false`) |
| `network.lanFailed` | error | `network.set` no pudo abrir la escucha en la LAN (WS-037) |
| `solo.cleared` | warning | WS-252 b: se quitaron TODOS los solos porque cambió por dónde suenan (otras salidas de escucha, escucha quitada o que deja de estar disponible, otro dispositivo de salida). Uno solo por cambio. Lleva `reason` (campo opcional del aviso, igual que `loadId`: se escribe sólo si no está vacío y quien no lo conoce lo ignora) con la causa (WS-257): `listenOutputsChanged` (`listen.set` designó la escucha o cambió sus salidas, o `listen.clear` la quitó) o `deviceChanged` (cambió el dispositivo de salida con el que se juzga la escucha: otro dispositivo, uno que no se pudo abrir o que vuelve a abrirse tras no poder; también si abre sin esas salidas. Una pérdida que el motor reintenta solo, `audio.deviceLost`, no cambia ese dispositivo y no quita los solos: WS-271). Si el destino cambia sin tocar las salidas y sin cambiar de dispositivo (p. ej. una sesión cargada con la escucha solapada por un canal, que deja de solaparse al quitarlo), no hay causa: `reason` vacío (se omite) y el texto genérico «Se han quitado los solos: ha cambiado por dónde suenan (la salida de escucha o el dispositivo).». Textos: «Se han quitado los solos: la salida de escucha cambió o se quitó.» y «Se han quitado los solos: el dispositivo de audio cambió o dejó de estar disponible.». `listenChanged` es el valor **legado** de los motores hasta la beta.30 (cualquier causa; ya no se emite): un cliente lo trata como «sin causa» y enseña un texto genérico. No hay causa «sesión»: abrir, crear o revertir una sesión vacía los solos sin aviso. Cambiar sólo el nivel o el punto no cambia el destino y no avisa |
| `listen.unavailable` | warning | WS-252 b: la escucha designada dejó de estar disponible porque al dispositivo le faltan sus salidas (tiene menos; `reason: "missingChannels"`) o una de ellas es la de un canal (`"overlap"`); los solos suenan en la PA hasta que se arregle. No se emite por una salida que el dispositivo sí tiene y se está abriendo |
| `channel.listenExpired` | warning | (lleva `channelId`, WS-257) WS-219 b2: «Escuchar entrada» se soltó porque el cliente dejó de renovarla en `kInputListenLeaseMs` (2 s); sólo cuando el canal deja de escuchar (ningún otro cliente la mantiene). Una caída del cliente la suelta sin aviso (ya no hay a quién avisar) |
| `panic.on` · `panic.off` | warning · info | el botón de pánico se activó o se desactivó (`panic.set`, la CLI o un binding MIDI, WS-050 a); sólo en los cambios reales |
| `data.migrated` | info | WS-230 (b): el arranque movió la carpeta de datos de Workstage (`…/Workstage`) a la de BacklineDSP. Se entrega **una vez** (el motor deja `announced: true` en `migration.json`) a cada cliente que conecta mientras ese motor viva; un cliente que se reconecta puede recibirlo de nuevo y debe recordar que ya lo enseñó (por `code`). `Documentos/Workstage` no se mueve |
| `data.migrationPartial` | warning | WS-230 (b): se movieron los datos, pero algunos archivos (en uso, error de disco) siguen en la carpeta antigua; se reintentan en el próximo arranque. Una vez, como `data.migrated` |
| `data.migrationPostponed` | warning | WS-230 (b): había un motor de Workstage en marcha (su `engine.lock` vivo) y los datos no se movieron: BacklineDSP arranca con datos vacíos. **Se repite en cada arranque** hasta que se complete la migración |
| `session.*` | warning/error | problemas de lectura de la sesión (`session.invalidType`, `session.danglingReference`…) |
| `session.gainOutOfRange` | warning | WS-188: la sesión abierta guarda un `gainDb` de canal, envío o snapshot por encima de +6 dB (o que no cabe en un `float`); se carga saturado (+6, o −60 por abajo) y el resto de la sesión carga igual. WS-211: lo mismo con un `inputGainDb` de canal fuera de [−24, +24] dB (se carga saturado a ±24; NaN, a 0). Uno por valor, con el control y el valor guardado en `message`. Con `session.load` llega a los clientes; con la sesión de arranque (`--session`, recuperación de autoguardado) no hay clientes aún y queda sólo en los avisos de `diagnostics.report`, como el resto de avisos de carga de esa sesión |
| `session.inputGainClamped` | warning | WS-229 (b): la sesión abierta guarda en uno o varios canales una ganancia de entrada (`inputGainDb`) por encima del tope nuevo de +12 dB (la beta.20 llegaba a +24); se carga en +12 dB. **Uno solo por sesión**, con todos los canales afectados y su valor guardado: con un canal, «Voz (+18,0 dB): la ganancia de entrada llega ahora hasta +12 dB; se carga en +12 dB. Al guardar la sesión queda así y este aviso desaparece.»; con varios, «Voz (+18,0 dB), Bajo (+24,0 dB): …». Al guardar queda +12 y el aviso ya no vuelve. Llega a los clientes igual que `session.gainOutOfRange` y la interfaz de escritorio lo enseña con su aviso flotante. Los snapshots no guardan esta ganancia (WS-211), así que no hay nada que recortar en ellos |
| `session.chainOutGainRetired` | warning | WS-215: la sesión abierta (guardada por la beta.17 o la beta.18) trae en un canal un `chainOutGainDb` numérico distinto de 0, la ganancia de salida de la cadena que ya no existe. No se aplica ni se pliega en el fader (el envío pre-fader la llevaba): el canal suena como si valiera 0 dB. **Uno solo por sesión**, con todos los canales afectados (la interfaz enseña un aviso flotante cada vez): con un canal, «Voz: la ganancia de salida de la cadena (−3,0 dB) ya no existe y no se aplica. Ajusta el fader si hace falta; al guardar la sesión, este aviso desaparece.»; con varios, «Voz (−3,0 dB), Bajo (+2,0 dB): la ganancia de salida de la cadena ya no existe y no se aplica. Ajusta el fader si hace falta; al guardar la sesión, este aviso desaparece.» La clave **se descarta**: al guardar desaparece y el aviso ya no vuelve a salir (decisión del proyecto, 2026-11-17; una beta anterior que abra la sesión guardada verá 0 dB). Llega a los clientes igual que `session.gainOutOfRange`; la interfaz de escritorio lo enseña con su aviso flotante |
| (avisos de carga: `loadId`) | — | WS-195 (f): los avisos de CARGA de sesión (`session.*`: `foreignDataKept`, `inputGainClamped`, `chainOutGainRetired`, `gainOutOfRange`…) llevan un campo opcional `loadId` (entero > 0, crece con cada sesión cargada, nueva o de arranque; ausente en el resto de avisos, y un cliente que no lo conoce lo ignora). El motor guarda los avisos de la ÚLTIMA carga y, tras el `state.full` de cada conexión nueva, se los manda a ella sola (una vez por conexión): así los avisos de la sesión de ARRANQUE (`--session`, la asociación de `.wstage`, la sesión reciente), que se cargan antes de que haya ningún cliente, llegan a la interfaz y al remoto que se conectan después. Los clientes ya conectados los reciben en el momento de la carga, como siempre. Una carga nueva, o una sesión nueva, sustituye la lista (vacía si no hay avisos). Al reconectar, el motor reenvía los de la última carga: un cliente que quiera no repetirlos en pantalla recuerda `(loadId, code)` (la interfaz de escritorio lo hace; se olvida al cambiar de `instanceId`). El remoto web no conoce el campo: al conectarse tarde enseña los avisos de la última carga como un aviso más, y los vuelve a enseñar si se reconecta |
| `session.openFailed` | warning | WS-249 (a): la sesión de arranque (`--session` o la última reciente) no se pudo abrir; el motor arranca con una sesión vacía. El texto dice el archivo y el motivo. Lleva `loadId` (llega a los clientes que se conecten después, como los avisos de carga) |
| `session.recoveryKept` | warning | WS-249 (a): `session.new`, `session.load` o `session.revert` se cumplieron, pero un autoguardado (el recuperado o el de la sesión abandonada) no se pudo apartar ni con un nombre alternativo (disco lleno, permisos): se queda intacto en su carpeta, no se sobrescribe y se ofrecerá otra vez al abrir. La sesión nueva o cargada **no** figura como recuperada (`recovered: null`). Sin `loadId` |
| `session.foreignDataKept` | warning | WS-195 (f): la sesión abierta trae cosas de una versión posterior de Workstage (más nueva, o la Pro) que esta no usa y que se **conservan tal cual** al guardar. **Uno solo por carga**, nunca en sesiones sin nada desconocido ni en sólo lectura (`session.newerSchema`). El motor compone el texto (el escritorio y el remoto lo enseñan tal cual): «Esta sesión trae cosas de otra versión de Workstage (más nueva, o la Pro) que esta no usa: 2 asignaciones de control, 3 piezas de ruteo y otros ajustes. No se aplican, pero se guardan tal cual.»; cada categoría sólo si es mayor que 0 («1 asignación de control», «1 pieza de ruteo», «otros ajustes») y, si hay piezas de ruteo, se añade «Si cambias el ruteo de un canal que las tiene, las de ese canal se pierden.». Las piezas de ruteo (nodos, envíos y conexiones que esta versión no sabe leer) no entran en el grafo ni en el estado y se escriben mientras no cambie la topología conocida de su canal; ver `session.foreignKept` para el detalle por elemento |
| `session.ndAboveNext` | warning | WS-024: la sesión abierta trae un nodo o envío con un id `ndN` igual o mayor que su `nextId.nd`; se sube el contador para no reutilizarlo. Desde WS-195 (e) cuentan también los ids de las piezas de ruteo desconocidas |
| `session.duplicateNode` | warning | WS-024: un envío o nodo de un canal repite un id `ndN` ya usado en la sesión; se descarta el segundo |
| `session.missingField` | warning | WS-024: un elemento del ruteo (envío, nodo o conexión) no trae un campo obligatorio (por ejemplo el `id` de un envío); se descarta con su puntero. En otros sitios de la sesión un campo obligatorio ausente es un error de carga |
| `session.foreignKept` | info | WS-195: la sesión abierta trae un valor o elemento de una versión posterior (o de la Pro) que esta no interpreta y que se **conserva tal cual** al guardar; `pointer` dice dónde. Hasta ahora: un `outBus` con un texto que no es `chN` (`/channels/N/outBus`; el canal no sale a ningún bus). WS-195 d: la toma `from` de un envío con un texto que no se reconoce (`/channels/N/sends/M/from`; el envío sale de su toma clásica). WS-195 c: una asignación de `control` con origen que no es `pc`/`note`/`cc` o acción desconocida (`/control/bindings/N`; no se aplica ni se publica). WS-195 e: una pieza ENTERA del ruteo de un canal que esta versión no sabe leer (un nodo de tipo desconocido, un envío a un destino desconocido, una conexión con un extremo, puerto o nodo desconocidos, o la toma de un envío que nombra un nodo desconocido; `/channels/N/nodes/M`, `.../sends/M`, `.../routing/M`): no entra en el grafo ni en el estado y reserva su id; se escribe al guardar mientras la topología conocida de ese canal no cambie. No se notifica a los clientes (sólo `diagnostics.report` y los avisos de carga) |
| `session.unknownChannelKind` | warning | un canal trae un `kind` distinto de `input` y `bus`: se trata como canal de entrada y, desde WS-195, el texto **se conserva** al guardar («…se trata como canal de entrada y se conserva») |
| `engine.moduleUnavailable` | warning | WS-260 (e2): un módulo del motor no pudo arrancar (su `start` devolvió false o lanzó, o su id no vale: repetido, mal formado o con un espacio de nombres de core) y el motor sigue sin él. `reason` (opcional) dice el motivo. Se entrega a cada cliente que conecta, tras el `state.full` y los avisos de datos y antes de los de carga |
| `engine.internalError` | warning | WS-264 (b): una etapa de la vuelta de main del motor (`Engine::pump()`) lanzó una excepción C++ que nada contuvo antes (un fallo del propio motor, `std::bad_alloc`; las de los plugins y las órdenes ya tienen su barrera: `plugin.exception`, `internal`). El motor sigue: las demás etapas de esa vuelta corren y la siguiente vuelve a intentarlo. `reason` es la etapa: `server`, `modules`, `lan`, `scanner`, `control`, `audioCommands`, `audio` (el audio se reconcilia con la sesión en la vuelta siguiente), `inputListen`, `pluginListen`, `uiSupervision`, `housekeeping`, `autosave`. Texto (WS-264 c1, corto y sin jerga): «El motor tuvo un error interno y sigue funcionando.»; la etapa va en `reason` y el detalle sólo en el informe. **Como mucho uno por etapa cada 60 s**; cada fallo queda además en `diagnostics.report` (`source: "engine"`, mismo código, «<etapa>: <detalle>»), hasta 5 por etapa y ventana (los que sobran se cuentan y se anotan juntos al abrirse la siguiente). Si una vuelta de control lanza, el pánico urgente que pidió el pedal se aplica y se confirma igual. Lo que escapa de una función `noexcept`, de un destructor, del hilo de audio, de la ABI en C de CLAP o un fallo de memoria del plugin no es esto: sigue terminando el proceso |
| `<id del módulo>.<aviso>` | cualquiera | WS-260 (e2): avisos que emite un módulo del motor. Su `code` empieza **siempre** por el id del módulo más un punto (p. ej. `<id>.trialEnding`; ejemplo, ningún módulo real existe aún); el motor rechaza un aviso sin ese prefijo o sin mensaje. Un aviso que el módulo emite durante su arranque (aún no hay servidor) sólo llega al informe de diagnóstico: lo que la interfaz deba ver al conectar, el módulo lo publica en `modules.<id>` |
| `channel.chainOutGainRetired` | warning | WS-215: un `channel.set` trajo `chainOutGainDb` (un cliente de la beta.17 o la beta.18). La clave se ignora y el resto de la orden se aplica; el aviso lleva el nombre del canal (o «Canal N» si no lo tiene) y su `channelId` (WS-257) |

Con audio real (WS-056):

| `code` | Nivel | Cuándo |
|---|---|---|
| `plugin.notInCatalog` | warning | (lleva `nodeId`, WS-257; «Reverb sala no está en el catálogo de plugins de esta máquina. Suena en seco. Escanea los plugins o sustitúyelo.») el motor no puede instanciar un plugin porque el catálogo de esta máquina no lo conoce (o está vacío): suena en seco. Uno por plugin; no se repite si el motor ya avisó con `session.pluginMissing` |
| `plugin.loadFailed` | error | (lleva `nodeId`, WS-257) al arrancar, al abrir una sesión o tras un escaneo, un plugin no se pudo crear o no acepta el ancho del canal: suena en seco (con un comando, el `result` lleva el error y la sesión no cambia). WS-268: también al abrir o reabrir el dispositivo de audio (arranque, `audio.setDevice`, otra sesión, el reintento tras perderlo) si un plugin ya cargado no se deja preparar con el formato nuevo (devuelve `false` o lanza): mismo texto, «No se pudo cargar Valhalla Room: no acepta 2 canales a 96000 Hz. Suena en seco.» (WS-257: el nombre del plugin, sin `plN` ni formato; antes «No se pudo cargar pl3: pl3 (Valhalla Room, VST3) no acepta…»), con «(excepción del plugin: …)» antes del punto si lanzó; los otros motivos, con el mismo comienzo y «Suena en seco.» al final: «el formato vst3 no está disponible aquí», «el plugin lanzó una excepción al crearse: <detalle>», el error del formato, «el formato no devolvió ninguna instancia», «el motor ya tenía una instancia de ese plugin». El `result` de una orden estricta que no pudo cargar dice «No se pudo cargar <nombre>: <motivo>» (sin «Suena en seco.»: la sesión no cambia); la tasa es la del dispositivo y el bloque no sale en el texto. Una vez por formato rechazado (otra apertura que falla con el mismo texto no lo repite) y su instancia se publica `loadFailed` mientras dure (con `latencySamples` 0, WS-271). Cuando una apertura posterior lo prepara, la instancia vuelve a `ready` sola y recibe los parámetros del modelo (también los de los recalls hechos mientras tanto, que no le llegaron; WS-271: si otro recall llega antes de que el audio tome ese reenvío, también con el audio parado porque el dispositivo se está reabriendo, se vuelve a enviar en cuanto el grafo no tenga ningún recall pendiente); no hay aviso de «se recuperó»: el escritorio relaciona el aviso con el plugin por `nodeId` y apaga la fila al recuperarse o al quitar el plugin. WS-271: también al **volver a crear** la instancia de un plugin ya cargado (otro ancho de canal con `channel.set`, `plugin.replace`) si la nueva no se deja crear o preparar (el aviso no cambia el `result` de la orden: lo normal es `ok`, porque la anterior ya se retiró; si una orden estricta falla después por otro motivo, el aviso ya salió y la instancia queda así hasta la reconciliación siguiente), y en la **llegada asíncrona** de un AUv3 (macOS) si no llega instancia o no se deja preparar; la instancia se publica `loadFailed` o `layoutUnsupported`, el texto es el de los otros motivos (sin el prefijo `plugin.loadFailed: ` del cargador) y la reconciliación siguiente no lo repite |
| `plugin.latencyDiffers` | warning | (lleva `nodeId`; «EQ voz: la latencia real es de 64 muestras y el catálogo anunciaba 32.», WS-257) WS-048 (a): al terminar `plugin.load`, la latencia real del plugin difiere en más de un bloque de la que midió el escáner (escalada a la tasa real). El `result` ya lleva `latencySamples` |
| `plugin.stateRejected` | warning | (lleva `nodeId`, WS-257) el plugin rechazó el estado guardado en la sesión: arranca con sus valores por defecto: «EQ voz rechazó su estado guardado: arranca con sus valores por defecto.». WS-264: si el plugin lanzó una excepción al recibirlo, el texto sigue con «(excepción del plugin: <detalle>)» antes del punto |
| `plugin.exception` | warning | (lleva `nodeId`, WS-257) WS-264 (a): el código de un plugin lanzó una excepción C++ en el hilo main del motor al hacer algo que no tiene camino de fallo propio. El motor la contiene, sigue con la reserva y avisa **una vez por instancia y operación** hasta que la instancia se recree (como `plugin.noState`); no hace nada automático con el plugin, que sigue sonando. `reason` es la operación: `valueToText` (mostrar el texto de un valor: se muestra el valor normalizado con tres decimales, `"0.800"`; en un recall, el recall se aplica **entero** y su `result` es `ok`), `setValue` (fijar un parámetro con `param.set`, MIDI u OSC: el parámetro conserva el valor de la instancia y el `result` es `ok`, como cuando el plugin cuantiza; al crear la instancia, se queda en su valor por defecto; en un recall con el audio parado —sin dispositivo, reabriéndose o tras la recuperación de un reintento que falló por un error interno del motor (WS-271 a2)—, ese parámetro conserva su valor, el resto del recall se aplica y el `result` es `ok`; durante una pérdida del dispositivo que el motor reintenta solo, el recall no se aplica en ese momento: queda pendiente hasta que vuelve el audio), `hasEditor` (se trata como un plugin sin editor), `editor` (medir su editor en frío) y `events` (atender sus avisos de latencia o de parámetros). Texto (WS-264 c1, corto: nombre del plugin, sin `plN`, formato ni detalle): «Valhalla Room dio un error interno al mostrar un valor. El recall se aplicó entero.». Una frase por operación: «… al mostrar un valor. El recall se aplicó entero.» / «… al mostrar un valor. Se muestra el valor sin formato.» / «… al fijar un parámetro. El parámetro conserva su valor.» (al crear la instancia: «El parámetro se queda en su valor por defecto.»; en un recall con el audio parado: «Ese parámetro conserva su valor; el resto del recall se aplicó.») / «… al empezar o terminar un gesto. El gesto no se le comunica.» / «… al decir si tiene editor. Se trata como un plugin sin editor.» / «… al medir su editor. Su editor se abrirá sin tamaño guardado.» / «… al atender sus avisos. Sigue sonando.». El detalle de la excepción (etiqueta completa «pl3 (Valhalla Room, vst3)» y lo que dijo el plugin) va **sólo** a `diagnostics.report`, en una línea propia de código `plugin.exceptionDetail` (warning, mismo `reason`, una por aviso; no se difunde a los clientes). Un fallo al registrar un gesto (`param.gesture`) pasa por la misma barrera y avisa igual, pero **sin** `reason`: lo que lanza ahí es código del motor, no del plugin. `setState`, `prepare`, la creación de la instancia y `createEditorSurface` no lo emiten: llevan la excepción en su aviso o `result` de siempre (`plugin.stateRejected`; `plugin.layoutUnsupported`/`plugin.loadFailed`; `plugin.noEditor`); un `prepare` que lanza al abrir el dispositivo deja el plugin en seco, igual que uno que no acepta el formato, y avisa `plugin.loadFailed` (WS-268). También queda en `diagnostics.report`. Un fallo de memoria del plugin (violación de acceso) o una excepción en el hilo de audio no es esto: siguen terminando el proceso |
| `thumbnail.unavailable` | warning | (lleva `nodeId`, WS-257) WS-120: la captura del editor de un plugin salió sin contenido; se conserva la miniatura anterior. Uno por plugin |
| `plugin.noState` | warning | (lleva `nodeId`; «EQ voz no entregó su estado: se conserva el último conocido.», WS-257) WS-101: el plugin no entregó estado al guardar, autoguardar o exportar (excepción o blob vacío); la sesión conserva el último conocido. Un aviso por instancia hasta que vuelva a entregarlo |
| `plugin.slowState` | warning | (lleva `nodeId`; «EQ voz tardó 812 ms en entregar su estado.», WS-257) el plugin tardó más de `kSlowStateCallWarnMs` en entregar su estado al guardar |
| `plugin.nonFinite` | warning | (lleva `nodeId`; «EQ voz entrega muestras NaN o infinitas: el motor las silencia.», WS-257) la salida de un plugin trae NaN o Inf: el motor la silencia (`plugins.<id>.nonFiniteBlocks`). Uno por instancia |
| `audio.channelRejected` | error | al arrancar o abrir una sesión, un canal no compila en el grafo (ancho de 3 o más, canal físico 0…): ese canal queda en silencio y el resto suena. WS-257: lleva `channelId` y el texto es «Voz no suena: no se pudo montar en el motor.» (el nombre del canal, o «Canal N»); el motivo y el detalle técnico, con sus ids de nodo, van sólo a `diagnostics.report` en una línea `audio.channelRejectedDetail` (error, con `channelId`; no se difunde) |
| `audio.deviceMissing` | warning | el dispositivo (o el backend) de la sesión no existe en esta máquina: se abre el del sistema |
| `audio.deviceFailed` | error | no se pudo abrir el dispositivo: si había uno abierto el motor vuelve a él y lo dice el texto (WS-060 b); si no, sigue sin audio (`engine.audio.state = "error"`, `lastError`) |
| `audio.reopening` | info | un comando empezó a usar un canal físico que el dispositivo tiene pero no estaba abierto: se reabre |
| `audio.deviceLost` · `audio.deviceRestored` | warning · info | el driver perdió el dispositivo (se reintenta) y cuando vuelve |
| `audio.loopback` | info · warning | WS-054: terminó una medida de loopback: la latencia medida y la informada (info), o no volvió el impulso o el stream dejó de entregar bloques (warning) |

`ping` (cliente → motor) y `pong` (motor → cliente): latido de aplicación, ver la sección 8.

```json
{"type": "ping", "data": {"seq": 3021}}
```

```json
{"type": "pong", "data": {"seq": 3021, "revision": 1241, "audioBlocks": 880411, "clockMs": 5230117}}
```

`busy: true` (WS-112) sólo aparece en los `pong` que contesta el hilo de red mientras main está en una operación
larga declarada (instanciar un plugin; ver la sección 8): `revision` y `audioBlocks` son los del momento en que empezó
y `clockMs` sigue avanzando. Un `pong` sin el campo es uno normal, contestado por main.

`clockMs` (WS-050 a) es el reloj monótono del motor en ms desde que arrancó, el de `engine.panic.since`. Un motor
anterior no lo envía (el cliente lo lee como 0).

`bye` (cliente → motor) antes de cerrar a propósito; sin él, el cierre cuenta como caída (ADR-0003 §b).

```json
{"type": "bye", "data": {"reason": "user-quit"}}
```

## 8. Latido, contrapresión y reconexión

- Latido de aplicación (SPIKE-ipc, recomendación 2): el cliente envía `ping` cada 333 ms y el motor contesta `pong`
  desde su hilo de mensajes, no desde el de red. Sin `pong` en 3 intervalos (≈ 1 s) el cliente da el motor por
  colgado; si llega `pong` pero `audioBlocks` no avanza, el audio está parado. Sin `ping` en 3 intervalos, el motor
  da el cliente por caído (ADR-0003 §b). El ping WebSocket de ixwebsocket no sirve: va en segundos enteros y lo
  contesta el hilo de red, así que no detecta un motor colgado.
- WS-219 b2: al caer un cliente (cierre del socket o tres latidos perdidos) el motor suelta sus retenciones de «Escuchar
  entrada» (`channel.listenInput`) en el acto; las que sigue manteniendo caducan a los 2 s si no se renuevan (ver la orden).
- Un crash se detecta antes, por el cierre del socket (WS-007: como máximo 2 ms tras morir el proceso). La UI que
  lanzó el motor espera además el handle de su proceso.
- WS-198: el motor distingue entre el cierre de un **cliente** (socket o latido: no dice si la interfaz sigue viva) y la
  muerte del **proceso** de la interfaz (vigilado por `--ui-pid` y `hello.pid`); sólo ésta, sin `bye` previo, dispara el
  relanzamiento y `engine.uiLoss` (ver «Supervisión de la interfaz»). `bye` deja de ser sólo informativo: una interfaz que se
  despide no se relanza.
- Cola de salida de 256 mensajes por cliente: si se llena, se descartan sus deltas y recibe un `state.full` nuevo.
- Cola de entrada (WS-112): como mucho 256 órdenes por cliente (`kMaxPendingCommandsPerClient`) y 1 024 en total
  (`kMaxPendingCommands`) recibidas y aún sin despachar por main. La que pasa del tope no entra: el hilo de red
  contesta en el acto un `result` con `engine.busy` y `details` `{"reason": "commandQueueFull", "scope": "client" |
  "engine", "limit": N}`; el cliente puede reintentarla cuando le lleguen respuestas. `ping`, `bye`, `hello` y los
  cierres nunca se rechazan; `panic.set` no ocupa hueco en esta cola y cada vuelta de main lo despacha antes que los
  `ping` y que ella; tiene la suya, de 16 por cliente (`panicQueueFull` por encima; ver «Botón de pánico», WS-179 c). Cada vuelta de main contesta primero los `ping` pendientes y dedica como mucho
  `kPumpCommandBudgetMs` (20 ms) a las órdenes; lo que quede sigue en el mismo orden en la vuelta siguiente. Antes no
  había tope: con main saturado (WS-107) la memoria y la espera crecían sin límite. `diagnostics.report` lleva el
  estado de la cola en `network.commandQueue`.
- Main ocupado (WS-112): mientras main instancia un plugin (una carga en frío tardó 1,1 s en WS-107), el hilo de red
  contesta él mismo los `ping` de los clientes ya listos con `busy: true`, durante como mucho `kMainBusyPongMaxMs`
  (10 s) desde que empezó la carga. Pasado ese tope deja de contestar, así que un main colgado de verdad (o cualquier
  otro bloqueo, que no se declara) sigue dando el motor por colgado en el cliente. La UI de escritorio tolera ~3 s sin
  `pong` y el remoto web ~1 s.
- El cliente reconecta sin límite con backoff: 100 ms el primer reintento y luego 1, 2, 4… hasta 30 s (WS-110; antes 100 ms a 2 s); cada
  reconexión empieza con `hello` y recibe `state.full`.
- Las constantes viven en `Protocol.h`. Medido en WS-007 por localhost: 0,3 ms de la UI al `setValue` del motor,
  0,5 ms de ida y vuelta, 5,3 ms de media (p95 9,7) hasta el bloque de audio a 480 muestras, y reconexión al motor
  relanzado en 1,8–4,6 s.

## 9. Códigos de error

| Código | Cuándo |
|---|---|
| `protocol.badMessage` · `protocol.unknownType` | JSON ilegible o `type` desconocido |
| `protocol.versionMismatch` · `protocol.handshakeRequired` | otra versión mayor; comando antes de `hello` |
| `auth.invalidToken` · `auth.originRejected` | token inválido; `Origin` de navegador no permitido |
| `limit.channels` · `limit.pluginInstances` · `limit.remoteClients` | límite de edición alcanzado (`details`: `used`, `max`; `args`: `max`, WS-334). `limit.channels` también si el canal pasa del límite y no se puede editar (`args.form = "inactive"`, `args.channel`) |
| `notFound.node` · `notFound.channel` · `notFound.param` · `notFound.snapshot` · `notFound.plugin` | id inexistente (`notFound.plugin`: no está en el catálogo) |
| `plugin.loadFailed` · `plugin.layoutUnsupported` · `plugin.noEditor` | fallo al instanciar; no acepta el ancho del canal; sin editor |
| `session.io` · `session.readOnly` | error de disco; sesión de un esquema más nuevo (sólo "Guardar como") |
| `session.nothingToRevert` | WS-249 a: `session.revert` sin una sesión recuperada de un autoguardado |
| `audio.deviceFailed` | no se pudo abrir el dispositivo (o describirlo: driver que falla o no responde en `kProbeTimeoutMs`, WS-022); en `audio.setDevice`, `details.restored` dice si sigue sonando el anterior (WS-060 b) |
| `notFound.endpoint` · `notFound.connection` | extremo de conexión inexistente (canal, plugin o nodo); el cable a quitar no existe |
| `routing.cycle` · `routing.noSidechain` | la conexión, el envío, la toma de un envío (`from`) o la salida a bus (`outBus`) cerraría un ciclo; el plugin no tiene bus de sidechain |
| `routing.notLinear` · `routing.badEndpoint` | el canal no es una cadena; dirección o destino imposible (o última conexión de un canal libre) |
| `control.invalidSource` · `control.notFoundBinding` | origen MIDI no válido; el binding no existe |
| `control.deviceNotFound` · `control.oscPortBusy` | dispositivo MIDI fuera de la lista; el puerto OSC no abre |
| `notFound.blacklist` | `scanner.unblacklist` de un archivo que no está en la lista negra |
| `plugin.noThumbnail` | `plugin.thumbnail` sin miniatura viva ni de catálogo (WS-086 b) |
| `channel.inputNotAudible` | `channel.listenInput` con `on: true` en un canal cuya entrada no llega a su salida (sólo va como key o el canal genera su propio sonido): no hay entrada que escuchar (WS-219 b2) |
| `routing.listenOverlap` | WS-252 b: `listen.set` con una salida que es la de un canal o un bus (`details.channels`), o `channel.set`/`channel.add`/`channel.addBus` con una salida que es la de la escucha (`details.outputs`) |
| `show.locked` | modo show activo (`show.set`, WS-025); lista de comandos bloqueados en la sección 6 |
| `engine.busy` · `internal` | operación incompatible en curso (o, WS-112, cola de órdenes llena: `details.reason = "commandQueueFull"`, ver la sección 8; WS-179 c: más de 16 `panic.set` pendientes del mismo cliente, `"panicQueueFull"`); error inesperado. WS-264 (a): `internal` es también **una excepción mientras se aplica una orden**. El motor sigue, contesta exactamente un `result` («Error interno al aplicar «snapshot.recall»: el motor sigue», `details` `{"command": "<tipo>", "detail": "<texto de la excepción>"}`) y lo anota en `diagnostics.report`. Qué queda: una orden de **estructura** (la regla de copia de abajo) que contesta `internal` **no se aplicó**: la sesión no cambia y el grafo se reconcilia con ella en la vuelta siguiente, así que se puede repetir. Un **control** o un **recall** pudo quedar aplicado al modelo (el editor de sesión lo aplica entero antes de llamar al plugin): el motor deja **el audio igual que el modelo** y manda el estado publicado (repetirlo es inocuo). En ese caso la sesión queda marcada como modificada, aunque la orden no llegara a cambiar nada; con un recall así, los módulos no reciben `onSnapshotRecalled`. Una vez decidida la orden (aplicada o rechazada), lo que falle al terminarla (podas internas, el informe, publicar el delta) **no cambia el `result`**: sólo queda en el informe, y el cliente puede no recibir el delta de esa orden (`state.get` lo resincroniza). `session.load`, `session.new` y `session.revert` no contestan `internal` por un fallo de la parte de audio: la carga termina hacia delante (`ok`, sesión nueva sin cambios, avisos de carga, recientes y módulos), queda `internal` en el informe y el audio se reconcilia con la sesión nueva en la vuelta siguiente. Lo que viene de MIDI, OSC o la barra del editor no tiene `result`: va a `control.lastError` (MIDI y OSC; la siguiente acción que sale bien lo vacía) y al informe, y el resto de la tanda se aplica (también el pánico urgente del pedal). Una excepción de un plugin que el motor contiene **no** da `internal`: ver `plugin.exception` |

**Códigos de módulo (WS-260 e1).** Una orden `<module>.<command>` puede fallar con un código de su módulo en
`result.error.code` (`license.required`, `<id>.<motivo>`), que no está en la tabla de arriba: quien no lo conozca lo trata
como un error sin más (en C++ llega como `ErrorInfo::code == Internal` y el texto en `ErrorInfo::moduleCode`). Los
códigos de core no cambian de forma.

Regla de copia del audio real (WS-056): un comando que cambia la estructura del grafo (`plugin.load`/`remove`/`move`/
`replace`/`copy`, `channel.add`/`remove`/`addBus`, `channel.set` con `in`, `out` u `outBus` (WS-165), `routing.*`,
`send.add`/`remove`, `send.set` con `pre`, `to` o `from`, `chain.importRfx`) se aplica a una copia de la sesión, se instancian sus plugins y se compila el
grafo; si la carga o el commit fallan, la copia se descarta: ni la sesión ni la `revision` ni el audio cambian, y el
`result` lleva el error. Los fallos del grafo no tienen códigos propios: `Cycle` da `routing.cycle`,
`InvalidConnection` `routing.badEndpoint`, `LayoutMismatch` `plugin.layoutUnsupported`, `InvalidChannel` e
`InvalidNode` `protocol.badMessage` y el resto `internal`, con `details.commitError` (`cycle`, `invalidConnection`,
`layoutMismatch`, `invalidChannel`, `invalidNode`, `unknownPlugin`, `pluginReused`) y `details.detail` si el grafo da
más contexto. Un plugin que no está en el catálogo no es un error: se acepta como faltante (`plugins.<id>.missing`,
`instance: "notInCatalog"`) y avisa con `plugin.notInCatalog`. Los controles (`param.set`, `plugin.bypass`,
`channel.set` sin `in`/`out`/`outBus` (el `busRole` sólo cambia la sesión), `send.set` sin `pre`, `to` ni `from`, `snapshot.recall`, `channel.solo`, `channel.listenInput`) van al grafo sin recompilar.

## 10. Correspondencia con C++

| JSON | C++ (`namespace backlinedsp`) |
|---|---|
| sobre `type`/`id`/`data` | `ClientMessage`, `ServerMessage`, `CommandEnvelope` (`Codec.h`, `Commands.h`); el `id` del sobre es `requestId` en `CommandEnvelope`, `Result` y `DeltaCause` |
| `hello`, `welcome`, `state.full`, `delta`, `result`, `error`, `notice`, `meters`, `ping`, `pong`, `bye` | `Hello`, `Welcome`, `StateFull`, `Delta`, `Result`, `ErrorMessage`, `Notice`, `MetersFrame`, `Ping`, `Pong`, `Bye` (`Messages.h`); `protocolVersion` "1.0" es `ProtocolVersion`; `error` aplana su `ErrorInfo`; `meters` agrupa las `MeterReading` por `MeterPoint` (`in`, `out`, `channels`, `plugins`) |
| cada comando | struct con `static constexpr type` en `Commands.h`; `editor.open` aplana `EditorPlacement` en `bounds`/`display`/`fullscreen` y lleva `EditorFocus` en `focus`, y `audio.setDevice` aplana `AudioDeviceSetup` (`audio.describeDevice` usa de él `backend`, `inputDevice` y `outputDevice`; su resultado es `AudioDeviceDescription` de `AudioDevice.h`, WS-022) |
| códigos de error | `ErrorCode` + `kErrorCodeNames` (`Protocol.h`) |
| `<module>.<command>`, códigos de módulo (WS-260 e1) | `ExtensionCommand` (`name` = el `type` del cable; su `type` estático es sólo un marcador; `commandType()` devuelve `name`) e `isExtensionCommandType()`, `kMaxExtensionTypeLength` (`Commands.h`); el códec la construye sólo con `id` y forma válida; `ServerConfig::extensionPrefixes` (`ProtocolServer.h`): el hilo de red contesta `protocol.unknownType` a las que no tienen un prefijo activo; `ErrorInfo::moduleCode` (`Messages.h`); `ProtocolExtension`, `ExtensionCaller` y `ExtensionResult` (`EngineExtension.h`, WS-260 e3): el motor reparte la orden al módulo por prefijo (`dispatchExtension`) |
| `routing.*`, `send.*`, `channel.addBus` | `RoutingConnect`… `ChannelAddBus` (`Commands.h`); los extremos son `Endpoint` de `SessionModel.h`, el texto el de `endpointToString`; la edición vive en `core/src/engine/RoutingEditor.cpp` |
| `channel.set {outBus, busRole}`, `send.add/set {from}`, `channel.addBus {busRole, outFrom}`, `channels.<id>.outBus/busRole`, `sends[].from` (WS-165) | `ChannelSet::outBus` (`ChannelId{}` = `null`) y `busRole`, `SendAdd::from`, `SendSet::from` (`optional<optional<Endpoint>>`: el interior vacío es `null`), `ChannelAddBus::busRole/outFrom` (`Commands.h`); `BusRole` y `busRoleToString()` (`SessionModel.h`, `StripBridge.h`); validación en `RoutingEditor::validateOutBus()`, `resolveTap()` y `RoutingEditor::addBus()`; estado en `StateDocument.cpp` |
| `session.set` | `SessionSet` (`Commands.h`, WS-048 a); la edición, en `SessionEditor.cpp` |
| `channel.solo`, `audio.resetXruns`, `snapshot.setColour`, `snapshot.setKeyTrigger`, `plugin.copy` | `ChannelSolo`, `AudioResetXruns`, `SnapshotSetColour`, `SnapshotSetKeyTrigger`, `PluginCopy` (`Commands.h`, WS-025 b); el solo vive en `EngineImpl` (`soloed_`) y sale por `StateInputs::soloed`; la edición del modelo, en `SessionEditor.cpp` |
| `channel.listenInput`, `channels.<id>.listenInput`, `channel.inputNotAudible`, `channel.listenExpired` (WS-219 b2) | `ChannelListenInput` (`Commands.h`), `ErrorCode::ChannelInputNotAudible`, `kInputListenLeaseMs`/`kInputListenRenewMs` (`Protocol.h`); las retenciones viven en `InputListenHolds` (`core/src/engine/InputListenHolds.{h,cpp}`, lógica pura con el reloj inyectado) dentro de `EngineImpl` (`listenHolds_`), que las lleva al audio con `AudioHost::setInputListen`; el estado sale por `StateInputs::listenInput` |
| `listen.set`, `listen.clear`, `listen`, `solo`, `solo.cleared`, `listen.unavailable` (WS-252 b) | `ListenSet`, `ListenClear` (`Commands.h`), `ErrorCode::RoutingListenOverlap`, `Notice::reason` (`Messages.h`); la escucha vive en `SessionModel::listen` (`ListenModel`) y la lleva al audio `EngineImpl::syncListenToAudio()` con `AudioHost::setListen()`; la edición y los solapes, en `SessionEditor.cpp` (`checkOutAgainstListen()`, `listenOverlap()` de `core/src/engine/Listen.h`); el estado sale por `StateInputs::listen` (`ListenRuntime`) y `StateInputs::soloed` |
| `network.set`, `state.network` | `NetworkSet` (`Commands.h`); `ProtocolServer::setAllowLan()`; `NetworkRuntime` (`core/src/engine/StateDocument.h`) |
| `engine.audio` con audio real, `latency`, `plugins.<id>.instance`, `editors` | `AudioRuntime` (`core/src/engine/AudioHost.h`), volcado por `applyAudioRuntime` (`core/src/engine/AudioState.cpp`); `LatencyReport`, `RenderDiagnostics` (`graph/AudioGraph.h`); `EngineOptions::audio` (`EngineAudioMode`, `engine/Engine.h`) |
| `control.*`, `show.set`, `scanner.blacklist` | `ControlDevices`… `ControlBindingRemove`, `ShowSet`, `ScannerBlacklist`, `ScannerUnblacklist`; `action` se codifica como en `core/src/control/ControlJson.cpp` |
| `panic.set`, `engine.panic`, `pong.clockMs`, acción `panic` | `PanicSet` (`Commands.h`), `Pong::clockMs` (`Messages.h`), `ControlActionKind::Panic` y `MidiKind::NoteOff` (`control/`); el estado vive en `EngineImpl` (`panic_`, `panicSinceMs_`) y sale por `StateInputs::panic`; el audio, en `AudioGraph::setPanic()` (`graph/AudioGraph.h`, `kPanicRampMs` y `ChannelPanicBlock` en `core/src/graph/HostControls.h`; el cruce en el `pre`, en el paso 4f de `GraphCompiler.cpp` y en `PlanExecutor.cpp`); prioridad y atajo (WS-179 c): `UrgentPanic` (`audio/UrgentPanic.h`), `ServerConfig::urgentPanic`/`urgentPanicDone` y `kMaxPendingPanicPerClient` (`ProtocolServer.h`), `MidiInbox::setUrgentPanic`/`setUrgentPanicTriggers`/`drainWithUrgency`/`takeUrgentOverflow` y `UrgentPanicMarks` (`control/MidiInput.h`), `AudioGraphOptions::urgentPanic` y `AudioGraphImpl::panicTarget()` (`core/src/graph/AudioGraphImpl.h`) |
| `audio.loopback.*`, `engine.audio.loopback` | `AudioLoopbackStart`, `AudioLoopbackCancel` (`Commands.h`, WS-054); `AudioHost::startLoopback()`/`cancelLoopback()` y `LoopbackRuntime` (`core/src/engine/AudioHost.h`), volcado por `applyAudioRuntime`; la medida, en `audio_detail::LoopbackProbe` (`core/src/audio/LoopbackProbe.h`); el cable simulado, `SimulatedLoopback` (`core/src/audio/SimulatedAudioEngine.h`) |
| `system.processes` (WS-159) | `SystemProcesses` (`Commands.h`); muestreador `procmon::ProcessSampler`, `computeSnapshot()` y `processSnapshotJson()` en `core/src/system/ProcessSampler.h`, fuente de Windows (`NtQuerySystemInformation`) o «no disponible» en `SystemProcessSource.cpp`; `AudioHostOptions::topProcesses` y `XrunEntry::topProcesses` para los cortes |
| `audio.xrunLog`, `engine.audio.xruns` (WS-153) | `AudioXrunLog` (`Commands.h`); clasificación en el hilo de audio en `audio_detail::XrunDetector` (`XrunClass`, gracia `kXrunStartupGraceNs`, interrupción `kXrunInterruptionNs`); en main, `audio_detail::XrunTracker` (`core/src/audio/XrunTracker.h`: hora de pared y fusión con el driver) y `AudioEngine::takeXrunCuts()`/`XrunCut` (`backlinedsp/audio/`); historial, `since` y registro en disco en `XrunHistory`/`XrunDiskLog` (`core/src/engine/XrunHistory.h`), alimentados por `AudioHost` y volcados por `applyAudioRuntime`; fallos del simulado `SimulatedFault` y `BACKLINEDSP_SIM_FAULTS` (`core/src/audio/SimulatedAudioEngine.h`) |
| `plugins.<id>.editorSize`, `editor.open.fit`/`maxScale`, `editors.<id>.scale`/`clipped`/`fitBy` (WS-115) | `EditorSize` (`plugins/PluginTypes.h`, también en la caché `PluginDescription::editorSize` y `PluginCatalog::rememberEditorSize`), `EditorFit`, `EditorFitBy` y `EditorPlacement::fit/maxScale/scale/clipped/fitBy` (`plugins/PluginEditor.h`); medida en frío `HostedPluginInstance::measureEditor()` y ajuste `EditorSurface::arrange()` (`core/src/plugins/HostedPluginInstance.h`, `EditorWindow.cpp`); `AudioRuntime::Plugin::editorSize` y `AudioHost::editorMeasurements()` (`core/src/engine/AudioHost.h`) |
| `editor.open.ownerWindow`, `editor.show.ownerWindow`, `editors.<id>.owner` (WS-123) | `EditorFocus::ownerWindow` (lo pedido) y `EditorPlacement::owner` (lo aplicado, leído del SO) en `plugins/PluginEditor.h`; `EditorSurfaceOptions::ownerWindow`, `EditorSurface::ownerWindow()`/`setOwnerWindow()` (`core/src/plugins/HostedPluginInstance.h`, `EditorWindow.cpp`); filtro de clientes remotos en `EditorCommandContext::ownerAllowed` (`core/src/plugins/EditorCommands.h`) |
| `plugin.thumbnail`, `plugins.<id>.thumbnail`, `editor.open.frame`, `editors.<id>.frame`, `result.window` | `PluginThumbnail` (`Commands.h`), `EditorFrame` y `EditorPlacement::frame` (`plugins/PluginEditor.h`), `ErrorCode::PluginNoThumbnail` (`Protocol.h`), WS-086 b; captura en `core/src/plugins/EditorCapture.*`, JPEG, memoria y disco en `ThumbnailStore.*`, cadencia en `ThumbnailScheduler.*`; `AudioHost::requestThumbnail()`/`commitThumbnails()` y `AudioRuntime::Plugin::thumbnail` (`core/src/engine/AudioHost.h`) |
| `state.control` y `cause.source` | `ControlMap`, `Binding`, `ControlAction`, `MidiSource` (`control/ControlMap.h`); `DeltaCause::source` (`Messages.h`) |
| constantes | `kDefaultPort`, `kPingIntervalMs`, `kClientOutboxCapacity`, `kDeltaFlushIntervalMs`; WS-112: `kMaxPendingCommandsPerClient`, `kMaxPendingCommands`, `kPumpCommandBudgetMs`, `kMainBusyPongMaxMs` (`Protocol.h`) |
| `pong.busy`, `network.commandQueue`, `engine.audio.maxGapNs`… | `Pong::busy` (`Messages.h`); `CommandQueueStats`, `ProtocolServer::commandQueueStats()` y `setMainBusy()` (`ProtocolServer.h`), que llama `AudioHostOptions::longOperation` alrededor de cada instanciación; `AudioEngineStatus::maxGapNs`… (`audio/AudioDevice.h`), medidos por `XrunDetector` (`core/src/audio/XrunDetector.h`, ventana `kXrunWindowNs`) |
