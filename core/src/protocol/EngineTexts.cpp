// WS-334 (fases 2a1, 2a2 y 2a3): tabla de formas y funciones de EngineTexts.h. Vive en protocol/ (R1 de 2a1) porque la
// usan el motor, el módulo de sesión y el de edición, y ninguno de los dos debe incluir engine/.

#include "protocol/EngineTexts.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

namespace backlinedsp::engine_texts
{
namespace
{
using F = FormId;

// Las plantillas en español son las de `i18n/engine/es.json` (el test `ws334 engine text forms` lo comprueba) y, a la
// vez, el texto que el motor siempre publicó en `message`: no se cambia ni un carácter sin cambiar el catálogo.
constexpr std::array<TextForm, static_cast<std::size_t>(FormId::Count)> kForms{{
    // --- Avisos ---
    {F::ExceptionRecallWhole, "notice", "plugin.exception", "valueToText.recallWhole",
     "{plugin} dio un error interno al mostrar un valor. El recall se aplicó entero.", ""},
    {F::ExceptionRawText, "notice", "plugin.exception", "valueToText.rawText",
     "{plugin} dio un error interno al mostrar un valor. Se muestra el valor sin formato.", ""},
    {F::ExceptionStoppedRecall, "notice", "plugin.exception", "setValue.stoppedRecall",
     "{plugin} dio un error interno al fijar un parámetro. Ese parámetro conserva su valor; el resto del recall se "
     "aplicó.",
     ""},
    {F::ExceptionKeepsValue, "notice", "plugin.exception", "setValue.keepsValue",
     "{plugin} dio un error interno al fijar un parámetro. El parámetro conserva su valor.", ""},
    {F::ExceptionDefaultValue, "notice", "plugin.exception", "setValue.defaultValue",
     "{plugin} dio un error interno al fijar un parámetro. El parámetro se queda en su valor por defecto.", ""},
    {F::ExceptionGesture, "notice", "plugin.exception", "gesture",
     "{plugin} dio un error interno al empezar o terminar un gesto. El gesto no se le comunica.", ""},
    {F::ExceptionHasEditor, "notice", "plugin.exception", "hasEditor",
     "{plugin} dio un error interno al decir si tiene editor. Se trata como un plugin sin editor.", ""},
    {F::ExceptionEditor, "notice", "plugin.exception", "editor",
     "{plugin} dio un error interno al medir su editor. Su editor se abrirá sin tamaño guardado.", ""},
    {F::ExceptionEvents, "notice", "plugin.exception", "events",
     "{plugin} dio un error interno al atender sus avisos. Sigue sonando.", ""},
    {F::PluginLatencyDiffers, "notice", "plugin.latencyDiffers", "",
     "{plugin}: la latencia real es de {count} muestras y el catálogo anunciaba {expected}.", ""},
    {F::PluginLoadFailed, "notice", "plugin.loadFailed", "", "No se pudo cargar {plugin}: {cause}. Suena en seco.", ""},
    {F::PluginLoadFailedNoCause, "notice", "plugin.loadFailed", "noCause", "No se pudo cargar {plugin}. Suena en seco.",
     ""},
    {F::PluginNoState, "notice", "plugin.noState", "", "{plugin} no entregó su estado: se conserva el último conocido.",
     ""},
    {F::PluginNonFinite, "notice", "plugin.nonFinite", "",
     "{plugin} entrega muestras NaN o infinitas: el motor las silencia.", ""},
    {F::PluginNotInCatalog, "notice", "plugin.notInCatalog", "",
     "{plugin} no está en el catálogo de plugins de esta máquina. Suena en seco. Escanea los plugins o sustitúyelo.",
     ""},
    {F::PluginNotInCatalogEmpty, "notice", "plugin.notInCatalog", "emptyCatalog",
     "{plugin} no se puede cargar: el catálogo de plugins está vacío. Suena en seco. Escanea los plugins o "
     "sustitúyelo.",
     ""},
    {F::PluginStateRejected, "notice", "plugin.stateRejected", "",
     "{plugin} rechazó su estado guardado: arranca con sus valores por defecto.", ""},
    {F::PluginStateRejectedThrew, "notice", "plugin.stateRejected", "threw",
     "{plugin} rechazó su estado guardado: arranca con sus valores por defecto (excepción del plugin: {exception}).",
     ""},
    // Sin punto final, como siempre salió: decisión abierta E8 (ADR-0019).
    {F::SessionPluginMissing, "notice", "session.pluginMissing", "",
     "Falta {plugin} ({format}); se conservan su estado y sus parámetros", ""},
    {F::AudioChannelRejected, "notice", "audio.channelRejected", "",
     "{channel} no suena: no se pudo montar en el motor.", ""},
    {F::EngineInternalError, "notice", "engine.internalError", "",
     "El motor tuvo un error interno y sigue funcionando.", ""},
    // --- Causas ---
    {F::CauseCreateThrew, "cause", "plugin.createThrew", "", "el plugin lanzó una excepción al crearse: {exception}",
     ""},
    {F::CauseDuplicate, "cause", "plugin.duplicate", "", "el motor ya tenía una instancia de ese plugin", ""},
    {F::CauseFormatUnavailable, "cause", "plugin.formatUnavailable", "", "el formato {format} no está disponible aquí",
     ""},
    {F::CauseNoInstance, "cause", "plugin.noInstance", "", "el formato no devolvió ninguna instancia", ""},
    {F::CauseRejected, "cause", "plugin.rejected", "", "no acepta {count} canales a {rate} Hz",
     "no acepta {count} canal a {rate} Hz"},
    {F::CauseRejectedThrew, "cause", "plugin.rejectedThrew", "",
     "no acepta {count} canales a {rate} Hz (excepción del plugin: {exception})",
     "no acepta {count} canal a {rate} Hz (excepción del plugin: {exception})"},
    {F::CauseUnprepared, "cause", "plugin.unprepared", "", "no se pudo preparar", ""},
    // --- Errores de órdenes ---
    {F::RoutingCycle, "error", "routing.cycle", "", "La conexión crearía un ciclo en el grafo del canal", ""},
    {F::RoutingCycleBusSelf, "error", "routing.cycle", "busSelf", "Un bus no puede salir por sí mismo", ""},
    {F::RoutingCycleOutput, "error", "routing.cycle", "output", "La salida a {channel} crearía un ciclo en el grafo",
     ""},
    {F::RoutingNoSidechain, "error", "routing.noSidechain", "", "El plugin {node} se preparó sin bus de sidechain", ""},
    {F::RoutingNotLinear, "error", "routing.notLinear", "",
     "El routing de {channel} no es una cadena y no se puede volver a forma lineal", ""},
    {F::BadEndpointNotInChain, "error", "routing.badEndpoint", "notInChain",
     "El plugin {node} no está en la cadena de {channel}", ""},
    {F::BadEndpointSourcePreTrim, "error", "routing.badEndpoint", "sourcePreTrim",
     "«pre» y «trim» no son orígenes: su salida va fija hacia el trim y la salida del canal", ""},
    {F::BadEndpointTargetNotAllowed, "error", "routing.badEndpoint", "targetNotAllowed",
     "El destino de una conexión debe ser un plugin, un nodo propio o el pre del canal", ""},
    {F::BadEndpointSidechainNotPlugin, "error", "routing.badEndpoint", "sidechainNotPlugin",
     "Sólo un plugin tiene puerto de sidechain", ""},
    {F::BadEndpointTapOtherInput, "error", "routing.badEndpoint", "tapOtherInput",
     "La toma de un envío es del propio canal (in, plN, ndN, pre o trim), no la entrada de {channel}", ""},
    {F::BadEndpointNodeNotSum, "error", "routing.badEndpoint", "nodeNotSum", "El nodo {node} no es una suma", ""},
    {F::BadEndpointNodeNotSumOfChannel, "error", "routing.badEndpoint", "nodeNotSumOfChannel",
     "El nodo {node} no es una suma de {channel}", ""},
    {F::BadEndpointLastConnection, "error", "routing.badEndpoint", "lastConnection",
     "No se puede quitar la última conexión de un canal libre (un routing vacío significa forma lineal); usa "
     "routing.toLinear",
     ""},
    {F::BadEndpointNodeHasBranches, "error", "routing.badEndpoint", "nodeHasBranches",
     "El nodo {node} recibe varias ramas: quita antes las ramas sobrantes", ""},
    {F::BadEndpointNotBus, "error", "routing.badEndpoint", "notBus", "El canal {channel} no es un bus", ""},
    {F::BadEndpointAnchorPreTrim, "error", "routing.badEndpoint", "anchorPreTrim",
     "El ancla de place no puede ser «pre» ni «trim»", ""},
    {F::BadEndpointAnchorOtherChannel, "error", "routing.badEndpoint", "anchorOtherChannel",
     "El ancla de place debe ser del propio canal", ""},
    {F::BadEndpointParallelNoInput, "error", "routing.badEndpoint", "parallelNoInput",
     "parallelWith necesita un plugin del canal, no la entrada", ""},
    {F::BadEndpointParallelNeedsPlugin, "error", "routing.badEndpoint", "parallelNeedsPlugin",
     "parallelWith necesita un plugin del canal", ""},
    {F::BadEndpointParallelNoPorts, "error", "routing.badEndpoint", "parallelNoPorts",
     "El plugin {node} no tiene fuente y destino principales: no se puede poner una rama en paralelo", ""},
    {F::ListenOverlapOutput, "error", "routing.listenOverlap", "",
     "La salida {output} es la de la escucha (auriculares): elige otra salida o cambia la escucha", ""},
    {F::ListenOverlapChannels, "error", "routing.listenOverlap", "channels",
     "Esas salidas ya son las de {channel}: la escucha necesita las suyas", ""},
    {F::ListenOverlapChannelsMore, "error", "routing.listenOverlap", "channelsMore",
     "Esas salidas ya son las de {channel} y otros: la escucha necesita las suyas", ""},
    {F::ErrorPluginLoadFailed, "error", "plugin.loadFailed", "", "No se pudo cargar {plugin}: {cause}", ""},
    {F::ErrorPluginLoadFailedNoCause, "error", "plugin.loadFailed", "noCause", "No se pudo cargar {plugin}", ""},
    {F::ErrorPluginLayoutUnsupported, "error", "plugin.layoutUnsupported", "", "No se pudo cargar {plugin}: {cause}",
     ""},
    {F::ErrorPluginLayoutUnsupportedNoCause, "error", "plugin.layoutUnsupported", "noCause",
     "No se pudo cargar {plugin}", ""},
    {F::LimitChannels, "error", "limit.channels", "",
     "Has alcanzado el límite de {max} canales de esta edición. Quita un canal para añadir otro.", ""},
    {F::LimitChannelInactive, "error", "limit.channels", "inactive",
     "El canal {channel} está fuera de la edición y no se puede editar", ""},
    {F::LimitPluginInstances, "error", "limit.pluginInstances", "",
     "Has alcanzado el límite de {max} plugins de esta edición. Quita un plugin para añadir otro.", ""},
    {F::LimitRemoteClients, "error", "limit.remoteClients", "",
     "Has alcanzado el límite de {max} clientes remotos de esta edición.", ""},
    // --- Errores de órdenes, fase 2a2 ---
    {F::NotFoundChannel, "error", "notFound.channel", "", "No existe el canal {channel}", ""},
    {F::NotFoundNode, "error", "notFound.node", "", "No existe el nodo {node}", ""},
    {F::NotFoundNodeInChannel, "error", "notFound.node", "inChannel", "No existe el nodo {node} en {channel}", ""},
    {F::NotFoundSnapshot, "error", "notFound.snapshot", "", "No existe el snapshot {snapshot}", ""},
    {F::NotFoundParam, "error", "notFound.param", "", "El plugin {node} no tiene el parámetro {param}", ""},
    {F::NotFoundPlugin, "error", "notFound.plugin", "", "El catálogo no tiene el plugin {plugin}", ""},
    {F::NotFoundBlacklist, "error", "notFound.blacklist", "", "El archivo no está en la lista negra: {path}", ""},
    {F::NotFoundEndpointChannel, "error", "notFound.endpoint", "channel", "No existe el canal {channel}", ""},
    {F::NotFoundEndpointPlugin, "error", "notFound.endpoint", "plugin", "No existe el plugin {node}", ""},
    {F::NotFoundEndpointNodeInChannel, "error", "notFound.endpoint", "nodeInChannel",
     "No existe el nodo {node} en {channel}", ""},
    {F::NotFoundEndpointNode, "error", "notFound.endpoint", "node", "No existe el nodo {node}", ""},
    {F::NotFoundEndpointNotInAnyChain, "error", "notFound.endpoint", "notInAnyChain",
     "El plugin {node} no está en la cadena de ningún canal", ""},
    {F::NotFoundConnection, "error", "notFound.connection", "", "No existe la conexión {from} -> {to} en {channel}",
     ""},
    {F::ControlInvalidSource, "error", "control.invalidSource", "",
     "Origen MIDI no válido: canal 0-16 (0 = omni), número 0-127 y banco 0-16383 sólo en Program Change", ""},
    {F::ControlNotFoundBinding, "error", "control.notFoundBinding", "", "No existe el binding {binding}", ""},
    {F::ControlDeviceNotFound, "error", "control.deviceNotFound", "", "No hay ningún dispositivo MIDI \"{device}\"",
     ""},
    {F::ControlOscPortBusy, "error", "control.oscPortBusy", "", "No se pudo abrir el puerto OSC {port}", ""},
    {F::SessionNothingToRevert, "error", "session.nothingToRevert", "",
     "La sesión no viene de un autoguardado: no hay nada que descartar", ""},
    {F::SessionReadOnly, "error", "session.readOnly", "", "La sesión es de una versión más nueva: usa Guardar como",
     ""},
    {F::SessionReadOnlyTargetNewer, "error", "session.readOnly", "targetNewer",
     "Ese archivo es de una versión más nueva de BacklineDSP y no se puede sobrescribir: elige otro nombre", ""},
    {F::SessionIoNoPath, "error", "session.io", "noPath", "La sesión aún no tiene ruta: indica una", ""},
    {F::SessionIoOpenFailed, "error", "session.io", "openFailed", "No se pudo abrir la sesión: {reason}", ""},
    {F::SessionIoSaveFailed, "error", "session.io", "saveFailed", "No se pudo guardar la sesión: {reason}", ""},
    {F::SessionIoReportFolder, "error", "session.io", "reportFolder",
     "No se pudo crear la carpeta del informe: {reason}", ""},
    {F::SessionIoReportWrite, "error", "session.io", "reportWrite", "No se pudo escribir el informe: {reason}", ""},
    {F::SessionIoChainWrite, "error", "session.io", "chainWrite", "No se pudo escribir la cadena: {reason}", ""},
    {F::SessionIoFileOpenFailed, "error", "session.io", "fileOpenFailed", "No se pudo abrir {path}", ""},
    {F::SessionIoNotRfxChain, "error", "session.io", "notRfxChain",
     "El archivo no es una cadena de Reaper (.RfxChain): {path}", ""},
    {F::ShowLocked, "error", "show.locked", "",
     "El modo SHOW está activo: desactívalo para cambiar el routing, cargar plugins, cambiar de dispositivo, tocar el "
     "control externo, medir la latencia (loopback) o borrar y actualizar snapshots",
     ""},
    {F::ShowLockedModule, "error", "show.locked", "module",
     "El modo SHOW está activo: «{command}» no se puede usar durante un show", ""},
    {F::BusyScanRunning, "error", "engine.busy", "scanRunning", "Ya hay un escaneo de plugins en curso", ""},
    {F::BusyLoopbackRunning, "error", "engine.busy", "loopbackRunning", "Ya hay una medida de loopback en curso", ""},
    {F::BusyLoopbackNotReady, "error", "engine.busy", "loopbackNotReady", "El motor de audio no está listo para medir",
     ""},
    {F::BusyStopping, "error", "engine.busy", "stopping",
     "El motor se está cerrando: la orden esperaba a los servicios de audio y MIDI del sistema", ""},
    {F::NoEditorNoWindows, "error", "plugin.noEditor", "noWindows",
     "Este rol del motor aún no tiene ventanas de editor", ""},
    {F::NoEditorNone, "error", "plugin.noEditor", "noEditor", "El plugin {node} no tiene editor", ""},
    {F::NoEditorCreateFailed, "error", "plugin.noEditor", "createFailed", "No se pudo crear el editor de {node}", ""},
    {F::NoEditorNotOpen, "error", "plugin.noEditor", "notOpen", "El editor de {node} no está abierto: usa editor.open",
     ""},
    {F::NoThumbnail, "error", "plugin.noThumbnail", "", "No hay miniatura de {plugin}", ""},
    {F::NoThumbnailNoRole, "error", "plugin.noThumbnail", "noRole",
     "Este rol del motor no tiene editores ni miniaturas", ""},
    {F::InputNotAudible, "error", "channel.inputNotAudible", "",
     "La entrada de {channel} no llega a su salida (sólo va como key o el canal genera su propio sonido): no hay "
     "entrada que escuchar",
     ""},
    {F::BadMessageListenNoOut, "error", "protocol.badMessage", "listenNoOut", "No hay escucha designada: indica out",
     ""},
    {F::BadMessageLatencyBudgetRange, "error", "protocol.badMessage", "latencyBudgetRange",
     "latencyBudgetMs debe estar entre 0 y 1000", ""},
    // --- Fase 2a3 ---
    {F::ControlOscInPortBusy, "error", "control.oscPortBusy", "inPortBusy",
     "No se pudo abrir el puerto OSC UDP {port} (¿está en uso?)", ""},
    {F::ControlOscReceiveFailed, "error", "control.oscPortBusy", "receiveFailed",
     "No se pudo iniciar la recepción OSC en el puerto {port}", ""},
    {F::ControlOscOutputFailed, "error", "control.oscPortBusy", "outputFailed",
     "No se pudo abrir la salida OSC hacia {host}:{port} (entrada {inPort} cerrada)", ""},
    {F::BadMessageSlotRange, "error", "protocol.badMessage", "slotRange", "slot fuera de rango (0 a {max})", ""},
    {F::BadMessageIndexRange, "error", "protocol.badMessage", "indexRange", "index fuera de rango (0 a {max})", ""},
    {F::BadMessageLoopbackOutputClosed, "error", "protocol.badMessage", "loopbackOutputClosed",
     "La salida {output} no está abierta (abiertas: {open})", ""},
    {F::BadMessageLoopbackInputClosed, "error", "protocol.badMessage", "loopbackInputClosed",
     "La entrada {input} no está abierta (abiertas: {open})", ""},
    {F::CauseIoCreateFolder, "cause", "io.createFolder", "", "no se pudo crear la carpeta: {detail}", ""},
    {F::CauseIoOpenTemp, "cause", "io.openTemp", "", "no se pudo abrir el temporal para escribir", ""},
    {F::CauseIoWriteTemp, "cause", "io.writeTemp", "", "error al escribir el temporal (¿disco lleno?)", ""},
    {F::CauseIoFlushTemp, "cause", "io.flushTemp", "", "no se pudo volcar el temporal a disco (FlushFileBuffers/fsync)",
     ""},
    {F::CauseIoInterrupted, "cause", "io.interrupted", "", "escritura interrumpida antes de renombrar", ""},
    {F::CauseIoBackupFailed, "cause", "io.backupFailed", "", "no se pudo crear la copia .bak: {detail}", ""},
    {F::CauseIoRenameFailed, "cause", "io.renameFailed", "", "no se pudo renombrar el temporal: {detail}", ""},
    {F::CauseSessionFileOpen, "cause", "session.fileUnreadable", "open", "No se pudo abrir el archivo de sesión.", ""},
    {F::CauseSessionFileRead, "cause", "session.fileUnreadable", "read", "Error al leer el archivo de sesión.", ""},
    // Con el punto de más cuando el motivo ya acaba en punto («…de sesión.. BacklineDSP…»): así salió siempre.
    {F::SessionOpenFailed, "notice", "session.openFailed", "",
     "No se pudo abrir la sesión «{path}»: {reason}. BacklineDSP ha empezado con una sesión vacía.", ""},
    // --- Fase 3a: causas de los textos libres del estado (en minúscula y sin punto, como las demás causas) ---
    {F::CauseDeviceBackendUnavailable, "cause", "device.backendUnavailable", "",
     "backend de audio no disponible: {backend}", ""},
    {F::CauseDeviceNoneGiven, "cause", "device.noneGiven", "", "no se indicó dispositivo de entrada ni de salida", ""},
    {F::CauseDeviceNoOutput, "cause", "device.noOutput", "", "no existe la salida '{device}' en {backend}", ""},
    {F::CauseDeviceNoInput, "cause", "device.noInput", "", "no existe la entrada '{device}' en {backend}", ""},
    {F::CauseDeviceNoChannelInput, "cause", "device.noChannel", "input",
     "el dispositivo no tiene el canal de entrada {number} (tiene {available})", ""},
    {F::CauseDeviceNoChannelOutput, "cause", "device.noChannel", "output",
     "el dispositivo no tiene el canal de salida {number} (tiene {available})", ""},
    {F::CauseDeviceCreateFailed, "cause", "device.createFailed", "", "el driver no pudo crear el dispositivo", ""},
    {F::CauseDeviceRateUnsupported, "cause", "device.rateUnsupported", "", "el dispositivo no admite {rate} Hz", ""},
    {F::CauseDeviceBufferInvalid, "cause", "device.bufferInvalid", "", "buffer no válido: {size}", ""},
    {F::CauseDeviceDriverError, "cause", "device.driverError", "", "error del driver: {detail}", ""},
    {F::CauseDeviceNotListed, "cause", "device.notListed", "", "el dispositivo ya no aparece en la lista del sistema",
     ""},
    {F::CauseDeviceStreamStopped, "cause", "device.streamStopped", "", "el driver detuvo el stream", ""},
    {F::CauseDeviceStreamEnded, "cause", "device.streamEnded", "", "el stream del dispositivo dejó de correr", ""},
    {F::CauseDeviceInternalReopen, "cause", "device.internalError", "reopen",
     "error interno al reabrir el dispositivo: {detail}", ""},
    {F::CauseDeviceInternalLost, "cause", "device.internalError", "lost",
     "error interno al dar por perdido el dispositivo: {detail}", ""},
    {F::CauseDeviceInternalReopenUnknown, "cause", "device.internalError", "reopenUnknown",
     "error interno al reabrir el dispositivo: excepción desconocida", ""},
    {F::CauseDeviceInternalLostUnknown, "cause", "device.internalError", "lostUnknown",
     "error interno al dar por perdido el dispositivo: excepción desconocida", ""},
    {F::CauseDeviceNoBackend, "cause", "device.noBackend", "",
     "no existe el backend de audio '{backend}' en esta máquina", ""},
    {F::CauseDeviceNoOpen, "cause", "device.noOpen", "", "este motor no abre dispositivos de audio", ""},
    {F::CauseDeviceNoAnswer, "cause", "device.noAnswer", "", "el dispositivo no respondió a tiempo", ""},
    {F::CauseDeviceSameDevice, "cause", "device.sameDevice", "",
     "{backend} usa el mismo dispositivo para entrada y salida ('{input}' / '{output}')", ""},
    {F::CauseDeviceDescribeFailed, "cause", "device.describeFailed", "", "error al describir el dispositivo: {detail}",
     ""},
    {F::CauseDeviceDescribeUnknown, "cause", "device.describeUnknown", "",
     "error desconocido al describir el dispositivo", ""},
    {F::CauseDeviceNoTypes, "cause", "device.noTypes", "", "no hay ningún tipo de dispositivo de audio en esta máquina",
     ""},
    {F::CauseDeviceNoDescribe, "cause", "device.noDescribe", "",
     "esta implementación de AudioEngine no describe dispositivos", ""},
    {F::CauseDeviceEngineNoDescribe, "cause", "device.engineNoDescribe", "", "este motor no describe dispositivos", ""},
    {F::CauseDeviceTimedOut, "cause", "device.timedOut", "", "el dispositivo no respondió en {ms} ms", ""},
    {F::CauseDeviceStuck, "cause", "device.stuck", "",
     "el hilo de dispositivos sigue esperando a otro driver que no responde ({ms} ms)", ""},
    {F::CauseDeviceOpenThrew, "cause", "device.openThrew", "", "error del driver al abrir el dispositivo: {detail}",
     ""},
    {F::CauseDeviceOpenUnknown, "cause", "device.openUnknown", "",
     "error desconocido del driver al abrir el dispositivo", ""},
    {F::CauseDeviceBusyOpening, "cause", "device.busyOpening", "",
     "el motor está abriendo el dispositivo de audio: vuelve a pedirlo cuando termine", ""},
    {F::CauseAsioNoDriver, "cause", "asio.noDriver", "", "no existe el driver ASIO '{name}' en el registro", ""},
    {F::CauseAsioFaulted, "cause", "asio.faulted", "",
     "el driver falló en la fase {stage} (excepción {exception}); se aisló sin cerrar el proceso", ""},
    {F::CauseAsioLoadFailed, "cause", "asio.loadFailed", "", "no se pudo cargar el driver (CoCreateInstance {code})",
     ""},
    {F::CauseAsioInitFailed, "cause", "asio.initFailed", "", "el driver no se inicializa (¿interfaz desconectada?)",
     ""},
    {F::CauseAsioInitFailedDetail, "cause", "asio.initFailed", "withDetail",
     "el driver no se inicializa: {detail} (¿interfaz desconectada?)", ""},
    {F::CauseAsioNoChannels, "cause", "asio.noChannels", "", "el driver no informa de sus canales (error ASIO {code})",
     ""},
    {F::CauseAsioNoBuffers, "cause", "asio.noBuffers", "",
     "el driver no informa de los tamaños de buffer (error ASIO {code})", ""},
    {F::CauseAsioReleaseFaulted, "cause", "asio.releaseFaulted", "",
     "el driver falló al liberarse (excepción {exception})", ""},
    {F::CauseAsioNotCompiled, "cause", "asio.notCompiled", "",
     "ASIO no está compilado en este build (JUCE_ASIO=0): '{name}'", ""},
    {F::CauseLoopbackCancelled, "cause", "loopback.cancelled", "", "medida cancelada", ""},
    {F::CauseLoopbackStalled, "cause", "loopback.stalled", "",
     "el dispositivo dejó de entregar bloques durante la medida", ""},
    {F::CauseLoopbackDeviceClosed, "cause", "loopback.deviceClosed", "",
     "el dispositivo se cerró o se reabrió durante la medida", ""},
    {F::CauseLoopbackChannelClosed, "cause", "loopback.channelClosed", "",
     "la salida o la entrada elegida no llega abierta del driver", ""},
    {F::CauseControlMidiNotFound, "cause", "control.midiNotFound", "",
     "No se encontró el dispositivo MIDI \"{device}\"", ""},
    {F::CauseControlMidiOpenFailed, "cause", "control.midiOpenFailed", "",
     "No se pudo abrir el dispositivo MIDI \"{device}\"", ""},
    {F::CauseControlOscInPortBusy, "cause", "control.oscInPortBusy", "",
     "No se pudo abrir el puerto OSC UDP {port} (¿está en uso?)", ""},
    {F::CauseControlOscReceiveFailed, "cause", "control.oscReceiveFailed", "",
     "No se pudo iniciar la recepción OSC en el puerto {port}", ""},
    {F::CauseControlOscOutputFailed, "cause", "control.oscOutputFailed", "",
     "No se pudo abrir la salida OSC hacia {host}:{port} (entrada {inPort} cerrada)", ""},
    {F::CauseControlNoNode, "cause", "control.noNode", "", "No existe el nodo {node}", ""},
    {F::CauseControlNoChannel, "cause", "control.noChannel", "", "No existe el canal {channel}", ""},
    {F::CauseControlNoSnapshots, "cause", "control.noSnapshots", "", "No hay snapshots", ""},
    {F::CauseControlInternal, "cause", "control.internal", "",
     "Error interno al aplicar «{command}» ({origin}): el motor sigue ({detail})", ""},
    // --- Fase 3a: los campos de texto libre del estado: la plantilla es sólo la causa ---
    {F::StatusAudioLastError, "status", "audio.lastError", "", "{cause}", ""},
    {F::StatusAudioDeviceError, "status", "audio.deviceError", "", "{cause}", ""},
    {F::StatusAudioLoopbackError, "status", "audio.loopbackError", "", "{cause}", ""},
    {F::StatusControlLastError, "status", "control.lastError", "", "{cause}", ""},
    // --- Fase 3a: avisos `audio.*` y errores `audio.deviceFailed` ---
    {F::AudioDeviceLost, "notice", "audio.deviceLost", "",
     "Se perdió el dispositivo de audio: {reason}. El motor lo reintenta.", ""},
    {F::AudioDeviceLostNoReason, "notice", "audio.deviceLost", "noReason",
     "Se perdió el dispositivo de audio. El motor lo reintenta.", ""},
    {F::AudioDeviceRestored, "notice", "audio.deviceRestored", "", "El dispositivo de audio volvió", ""},
    {F::AudioDeviceFailed, "notice", "audio.deviceFailed", "", "No se pudo abrir el dispositivo de audio: {detail}",
     ""},
    {F::AudioDeviceFailedKeepsPrevious, "notice", "audio.deviceFailed", "keepsPrevious",
     "No se pudo abrir el dispositivo de audio: {detail}. Sigue sonando el anterior, {device}", ""},
    {F::AudioLoopbackNoSignal, "notice", "audio.loopback", "noSignal",
     "No volvió el impulso (salida {output} -> entrada {input}): conecta esa salida a esa entrada con un cable", ""},
    {F::AudioLoopbackStalled, "notice", "audio.loopback", "stalled",
     "La medida de latencia no terminó: el dispositivo dejó de entregar audio", ""},
    {F::AudioReopening, "notice", "audio.reopening", "",
     "Se reabre el dispositivo para usar los canales físicos que pide la sesión", ""},
    {F::ErrorAudioDeviceFailed, "error", "audio.deviceFailed", "", "{cause}", ""},
    {F::ErrorAudioDeviceFailedNoRole, "error", "audio.deviceFailed", "noRole",
     "Este rol del motor aún no abre dispositivos de audio", ""},
    {F::ErrorAudioDeviceFailedNoAudio, "error", "audio.deviceFailed", "noAudio",
     "Este rol del motor no tiene audio (--audio=off): no hay dispositivo con el que medir la latencia", ""},
    {F::ErrorAudioDeviceFailedNoOpenDevice, "error", "audio.deviceFailed", "noOpenDevice",
     "No hay dispositivo de audio abierto: abre uno antes de medir la latencia", ""},
    {F::ErrorAudioDeviceFailedNoDuplex, "error", "audio.deviceFailed", "noDuplex",
     "El dispositivo abierto no tiene a la vez salida y entrada: no se puede medir", ""},
    {F::ErrorAudioDeviceFailedTimedOut, "error", "audio.deviceFailed", "timedOut",
     "El dispositivo no respondió a tiempo: {cause}", ""},
    {F::ChannelListenExpired, "notice", "channel.listenExpired", "",
     "«Escuchar entrada» de {channel} se soltó: el cliente dejó de confirmar la pulsación", ""},
    {F::PluginListenExpired, "notice", "plugin.listenExpired", "",
     "«Escuchar sin plugin» de {plugin} se soltó: el cliente dejó de confirmar la pulsación", ""},
    {F::PluginListenExpiredInChannel, "notice", "plugin.listenExpired", "inChannel",
     "«Escuchar sin plugin» de {plugin} ({channel}) se soltó: el cliente dejó de confirmar la pulsación", ""},
    {F::LicenseOverLimit, "notice", "license.overLimit", "",
     "La sesión tiene {channels} canales y {plugins} plugins; {product} procesa {activeChannels} y {activePlugins}. El "
     "resto se conserva pero no suena.",
     ""},
    {F::ListenUnavailableMissingChannels, "notice", "listen.unavailable", "missingChannels",
     "La escucha no está disponible: el dispositivo no tiene la salida {outputs}. Los solos suenan en la PA hasta que "
     "elijas otras salidas.",
     ""},
    {F::ListenUnavailableOverlap, "notice", "listen.unavailable", "overlap",
     "La escucha no está disponible: una de sus salidas es también la de un canal. Los solos suenan en la PA hasta que "
     "cambies una de las dos.",
     ""},
    {F::PanicOn, "notice", "panic.on", "", "PÁNICO activo: todos los plugins en bypass y los envíos a bus en silencio",
     ""},
    {F::PanicOff, "notice", "panic.off", "",
     "Pánico desactivado: cada plugin vuelve a su bypass y cada envío a su nivel", ""},
    {F::NetworkLanFailed, "notice", "network.lanFailed", "", "No se pudo reatar el puerto {port} en {host}: {detail}",
     ""},
    {F::NetworkLanFailedRestoreFailed, "notice", "network.lanFailed", "restoreFailed",
     "No se pudo reatar el puerto {port} en {host}: {detail} (tampoco se pudo restaurar la escucha anterior)", ""},
    {F::NetworkLanFailedNotStarted, "notice", "network.lanFailed", "notStarted", "El servidor no está arrancado", ""},
    {F::SessionRecoveryKept, "notice", "session.recoveryKept", "",
     "No se pudo apartar un autoguardado: se conserva en su carpeta y se ofrecerá otra vez al abrir BacklineDSP.", ""},
    {F::SessionOriginalCopyFailed, "notice", "session.originalCopyFailed", "",
     "No se pudo guardar una copia del archivo original de «{file}»; la sesión se guardó igualmente.", ""},
    {F::ChannelChainOutGainRetired, "notice", "channel.chainOutGainRetired", "",
     "{channel}: la ganancia de salida de la cadena ya no existe; chainOutGainDb se ignora. Ajusta el fader si hace "
     "falta.",
     ""},
    {F::SoloCleared, "notice", "solo.cleared", "",
     "Se han quitado los solos: ha cambiado por dónde suenan (la salida de escucha o el dispositivo).", ""},
    {F::SoloClearedListenOutputsChanged, "notice", "solo.cleared", "listenOutputsChanged",
     "Se han quitado los solos: la salida de escucha cambió o se quitó.", ""},
    {F::SoloClearedDeviceChanged, "notice", "solo.cleared", "deviceChanged",
     "Se han quitado los solos: el dispositivo de audio cambió o dejó de estar disponible.", ""},
    {F::EngineModuleUnavailable, "notice", "engine.moduleUnavailable", "",
     "El módulo «{module}» no se pudo arrancar; BacklineDSP sigue sin él.", ""},
    {F::EngineModuleUnavailableNoId, "notice", "engine.moduleUnavailable", "noId",
     "El módulo «sin id» no se pudo arrancar; BacklineDSP sigue sin él.", ""},
    {F::PluginSlowState, "notice", "plugin.slowState", "", "{plugin} tardó {ms} ms en entregar su estado.", ""},
    {F::ThumbnailUnavailable, "notice", "thumbnail.unavailable", "",
     "No se pudo capturar el editor de {plugin} (imagen sin contenido): se conserva la miniatura anterior o la del "
     "catálogo",
     ""},
    {F::AudioLoopbackMeasured, "notice", "audio.loopback", "measured",
     "Latencia real (salida {output} -> entrada {input}): {latencyMs} ms ({latency} muestras); el driver informa "
     "{reportedInput} + {reportedOutput} y quedan {undeclared} sin declarar",
     ""},
    {F::AudioDeviceMissing, "notice", "audio.deviceMissing", "", "{cause}", ""},
    {F::DataMigrated, "notice", "data.migrated", "",
     "Tus ajustes, plugins y plantillas de Workstage se han movido a BacklineDSP. Workstage ya no los encontrará.", ""},
    {F::DataMigrationPartial, "notice", "data.migrationPartial", "",
     "Tus ajustes, plugins y plantillas de Workstage se han movido a BacklineDSP, menos: {files}. Siguen en Workstage; "
     "se reintentará al abrir BacklineDSP.",
     ""},
    {F::DataMigrationPartialMore, "notice", "data.migrationPartial", "more",
     "Tus ajustes, plugins y plantillas de Workstage se han movido a BacklineDSP, menos: {files} y {more} más. Siguen "
     "en Workstage; se reintentará al abrir BacklineDSP.",
     ""},
    {F::DataMigrationPostponed, "notice", "data.migrationPostponed", "",
     "Workstage sigue abierto: ciérralo y vuelve a abrir BacklineDSP para traer tus ajustes.", ""},
    {F::SessionNewerSchema, "notice", "session.newerSchema", "",
     "Esta sesión se guardó con una versión más nueva de BacklineDSP. Se abre en sólo lectura: usa «Guardar como» para "
     "conservarla (esquema {schema}; esta versión entiende hasta {supported}).",
     ""},
    {F::ErrorInternalCommand, "error", "internal", "command", "Error interno al aplicar «{command}»: el motor sigue",
     ""},
    {F::StatusAudioDeviceWarning, "status", "audio.deviceWarning", "", "{cause}", ""},
    {F::CausePluginFormatCreateFailed, "cause", "plugin.formatCreateFailed", "", "el formato no creó la instancia", ""},
    {F::CausePluginInvalidVst3Uid, "cause", "plugin.invalidVst3Uid", "",
     "uid VST3 no válido (se esperan 32 dígitos hexadecimales)", ""},
    {F::CausePluginInvalidAuUid, "cause", "plugin.invalidAuUid", "",
     "uid AU no válido (se espera tipo:subtipo:fabricante)", ""},
    {F::CausePluginEmptyClapUid, "cause", "plugin.emptyClapUid", "", "uid CLAP vacío", ""},
    {F::CausePluginNoPath, "cause", "plugin.noPath", "", "la descripción no tiene ruta en esta máquina", ""},
    {F::CausePluginClapBinary, "cause", "plugin.clapBinary", "", "no se pudo cargar el binario ({detail})", ""},
    {F::CausePluginClapBundle, "cause", "plugin.clapBundle", "", "no se pudo cargar el bundle", ""},
    {F::CausePluginClapNoEntry, "cause", "plugin.clapNoEntry", "", "el binario no exporta clap_entry", ""},
    {F::CausePluginClapVersion, "cause", "plugin.clapVersion", "", "versión de CLAP incompatible ({version})", ""},
    {F::CausePluginClapEntryInit, "cause", "plugin.clapEntryInit", "", "clap_entry.init devolvió false", ""},
    {F::CausePluginClapNoFactory, "cause", "plugin.clapNoFactory", "", "el binario no ofrece clap.plugin-factory", ""},
    {F::CausePluginClapUnknownId, "cause", "plugin.clapUnknownId", "", "create_plugin no conoce el id '{uid}'", ""},
    {F::CausePluginClapPluginInit, "cause", "plugin.clapPluginInit", "", "init de '{uid}' devolvió false", ""},
    {F::CauseDeviceCadenceFailed, "cause", "device.cadenceFailed", "",
     "el driver no cumple el buffer de {size} muestras: entregó el {deliveredPct} % del audio en tiempo real", ""},
    {F::CauseDeviceRestoreFailed, "cause", "device.restoreFailed", "",
     "{cause}; tampoco se pudo volver al anterior: {restoreCause}", ""},
    {F::CauseDeviceUseSystemNoBackend, "cause", "device.useSystem", "noBackend",
     "no existe el tipo de dispositivo '{backend}' en esta máquina: se usa '{systemBackend}' con los dispositivos del "
     "sistema (entrada '{input}', salida '{output}')",
     ""},
    {F::CauseDeviceUseSystemNoDevice, "cause", "device.useSystem", "noDevice",
     "no existe '{device}' en {backend} en esta máquina: se usa '{systemBackend}' con los dispositivos del sistema "
     "(entrada '{input}', salida '{output}')",
     ""},
    {F::CauseDeviceOutputSubstituted, "cause", "device.outputSubstituted", "",
     "no existe la salida '{device}' en {backend} en esta máquina: se usa la del sistema ('{fallback}')", ""},
    {F::CauseDeviceInputSubstituted, "cause", "device.inputSubstituted", "",
     "no existe la entrada '{device}' en {backend} en esta máquina: se usa la del sistema ('{fallback}')", ""},
    {F::CauseDeviceSimulatedBackend, "cause", "device.simulated", "backend",
     "no existe el backend '{backend}' en esta máquina: se usa '{fallback}'", ""},
    {F::CauseDeviceSimulatedOutput, "cause", "device.simulated", "output",
     "no existe la salida '{device}' en {backend} en esta máquina: se usa '{fallback}'", ""},
    {F::CauseDeviceSimulatedInput, "cause", "device.simulated", "input",
     "no existe la entrada '{device}' en {backend} en esta máquina: se usa '{fallback}'", ""},
    {F::SnGainOutOfRangeAbove, "notice", "session.gainOutOfRange", "above",
     "{where}: {what} guardado ({savedDb} dB) pasa del máximo permitido ({maxDb} dB); se carga en {loadedDb} dB.", ""},
    {F::SnGainOutOfRangeAboveNode, "notice", "session.gainOutOfRange", "aboveNode",
     "{where}: {what} guardado ({savedDb} dB) pasa del máximo permitido ({maxDb} dB); se carga en {loadedDb} dB "
     "({node}).",
     ""},
    {F::SnGainOutOfRangeInvalid, "notice", "session.gainOutOfRange", "invalid",
     "{where}: {what} guardado ({savedDb} dB) no es un valor válido; se carga como silencio ({loadedDb} dB).", ""},
    {F::SnGainOutOfRangeInvalidNode, "notice", "session.gainOutOfRange", "invalidNode",
     "{where}: {what} guardado ({savedDb} dB) no es un valor válido; se carga como silencio ({loadedDb} dB) ({node}).",
     ""},
    {F::SnGainOutOfRangeInputNotNumber, "notice", "session.gainOutOfRange", "inputNotNumber",
     "{where}: la ganancia de entrada guardada no es un número válido; se carga en {loadedDb} dB.", ""},
    {F::SnGainOutOfRangeInputRange, "notice", "session.gainOutOfRange", "inputRange",
     "{where}: la ganancia de entrada guardada ({savedDb} dB) está fuera del rango permitido (de {minDb} dB a {maxDb} "
     "dB); se carga en {loadedDb} dB.",
     ""},
    {F::SnChainOutGainRetired, "notice", "session.chainOutGainRetired", "",
     "{channel}: la ganancia de salida de la cadena ({amountDb} dB) ya no existe y no se aplica. Ajusta el fader si "
     "hace falta; al guardar la sesión, este aviso desaparece.",
     ""},
    {F::SnChainOutGainRetiredTwo, "notice", "session.chainOutGainRetired", "two",
     "{a}, {b}: la ganancia de salida de la cadena ya no existe y no se aplica. Ajusta el fader si hace falta; al "
     "guardar la sesión, este aviso desaparece.",
     ""},
    {F::SnChainOutGainRetiredThree, "notice", "session.chainOutGainRetired", "three",
     "{a}, {b}, {c}: la ganancia de salida de la cadena ya no existe y no se aplica. Ajusta el fader si hace falta; al "
     "guardar la sesión, este aviso desaparece.",
     ""},
    // WS-348: con cuatro canales o más salen los tres primeros y cuántos faltan.
    {F::SnChainOutGainRetiredMany, "notice", "session.chainOutGainRetired", "many",
     "{a}, {b}, {c} y {count} más: la ganancia de salida de la cadena ya no existe y no se aplica. Ajusta el fader si "
     "hace falta; al guardar la sesión, este aviso desaparece.",
     ""},
    {F::SnInputGainClamped, "notice", "session.inputGainClamped", "",
     "{a}: la ganancia de entrada llega ahora hasta +{top} dB; se carga en +{top} dB. Al guardar la sesión queda así y "
     "este aviso desaparece.",
     ""},
    {F::SnInputGainClampedTwo, "notice", "session.inputGainClamped", "two",
     "{a}, {b}: la ganancia de entrada llega ahora hasta +{top} dB; se carga en +{top} dB. Al guardar la sesión queda "
     "así y este aviso desaparece.",
     ""},
    {F::SnInputGainClampedThree, "notice", "session.inputGainClamped", "three",
     "{a}, {b}, {c}: la ganancia de entrada llega ahora hasta +{top} dB; se carga en +{top} dB. Al guardar la sesión "
     "queda así y este aviso desaparece.",
     ""},
    {F::SnInputGainClampedMany, "notice", "session.inputGainClamped", "many",
     "{a}, {b}, {c} y {count} más: la ganancia de entrada llega ahora hasta +{top} dB; se carga en +{top} dB. Al "
     "guardar la sesión queda así y este aviso desaparece.",
     ""},
    {F::SnUnknownChannelKind, "notice", "session.unknownChannelKind", "",
     "{channel}: es de un tipo que esta versión no conoce («{kind}»); funciona como un canal de entrada y se conserva "
     "al guardar.",
     ""},
    {F::SnInvalidBusWidth, "notice", "session.invalidBusWidth", "",
     "{channel}: el ancho guardado del bus no es válido (mono o estéreo); se usa estéreo.", ""},
    {F::SnBusHasInput, "notice", "session.busHasInput", "",
     "{channel}: es un bus y no puede tener entradas físicas; se quitan las que traía.", ""},
    {F::SnInvalidBusRole, "notice", "session.invalidBusRole", "",
     "{channel}: no es un bus, así que no puede ser un grupo; se ignora.", ""},
    {F::SnUnknownBusRole, "notice", "session.unknownBusRole", "",
     "{channel}: tiene un papel de bus que esta versión no conoce («{role}»); se trata como un bus de efecto y se "
     "conserva al guardar.",
     ""},
    {F::SnInvalidRoutingOutBus, "notice", "session.invalidRouting", "outBus",
     "{channel}: su salida a otro bus no es válida; se ignora y sale sólo por sus salidas físicas.", ""},
    {F::SnInvalidRoutingSends, "notice", "session.invalidRouting", "sends",
     "{channel}: la lista de envíos no es válida; se ignora.", ""},
    {F::SnInvalidRoutingNodes, "notice", "session.invalidRouting", "nodes",
     "{channel}: la lista de nodos internos no es válida; se ignora.", ""},
    {F::SnInvalidRoutingRouting, "notice", "session.invalidRouting", "routing",
     "{channel}: la lista de conexiones no es válida; se ignora.", ""},
    {F::SnInvalidRoutingSendTap, "notice", "session.invalidRouting", "sendTap",
     "{channel}: un envío tiene una toma que no es válida ({tap}); sale de su toma normal ({send}).", ""},
    {F::SnMissingFieldRouting, "notice", "session.missingField", "routing",
     "{channel}: {what} no trae {field}; se descarta.", ""},
    {F::SnInvalidTypeRoutingElement, "notice", "session.invalidType", "routingElement",
     "{channel}: {what} no tiene el formato esperado; se descarta.", ""},
    {F::SnInvalidTypeRoutingField, "notice", "session.invalidType", "routingField",
     "{channel}: {what} tiene {field} con un valor que no corresponde; se descarta.", ""},
    {F::SnInvalidIdRouting, "notice", "session.invalidId", "routing",
     "{channel}: {what} tiene un identificador interno que no vale; se descarta.", ""},
    {F::SnInvalidSendTargetRouting, "notice", "session.invalidSendTarget", "routing",
     "{channel}: {what} no es válido; se descarta.", ""},
    {F::SnInvalidNodeKindRouting, "notice", "session.invalidNodeKind", "routing",
     "{channel}: {what} no es válido; se descarta.", ""},
    {F::SnInvalidEndpointRouting, "notice", "session.invalidEndpoint", "routing",
     "{channel}: {what} no es válido; se descarta.", ""},
    {F::SnInvalidPortRouting, "notice", "session.invalidPort", "routing",
     "{channel}: {what} no es válido; se descarta.", ""},
    {F::SnDuplicateNodeSends, "notice", "session.duplicateNode", "sends",
     "{channel}: hay dos envíos con el mismo identificador interno; se descarta el segundo ({ids}).", ""},
    {F::SnDuplicateNodeNodes, "notice", "session.duplicateNode", "nodes",
     "{channel}: hay dos nodos internos con el mismo identificador interno; se descarta el segundo ({ids}).", ""},
    {F::SnDanglingReferenceOutBusSelf, "notice", "session.danglingReference", "outBusSelf",
     "{channel}: su salida a otro bus apunta a sí mismo; sale sólo por sus salidas físicas.", ""},
    {F::SnDanglingReferenceOutBusMissing, "notice", "session.danglingReference", "outBusMissing",
     "{channel}: su salida a otro bus apunta a un canal que no existe; sale sólo por sus salidas físicas ({ids}).", ""},
    {F::SnDanglingReferenceOutBusNotBus, "notice", "session.danglingReference", "outBusNotBus",
     "{channel}: su salida a otro bus apunta a {target}, que no es un bus; sale sólo por sus salidas físicas.", ""},
    {F::SnDanglingReferenceSendTap, "notice", "session.danglingReference", "sendTap",
     "{channel}: un envío toma la señal {from}, que no es la entrada, un plugin ni un punto donde se juntan ramas de "
     "este canal; sale de su toma normal ({ids}).",
     ""},
    {F::SnDanglingReferenceSendKeyMissing, "notice", "session.danglingReference", "sendKeyMissing",
     "{channel}: un envío iba a la entrada de sidechain de un plugin que no existe; se descarta el envío ({ids}).", ""},
    {F::SnDanglingReferenceSendBusMissing, "notice", "session.danglingReference", "sendBusMissing",
     "{channel}: un envío iba a un canal que no existe; se descarta el envío ({ids}).", ""},
    {F::SnDanglingReferenceSendNotBus, "notice", "session.danglingReference", "sendNotBus",
     "{channel}: un envío iba a {target}, que no es un bus; se descarta el envío ({ids}).", ""},
    {F::SnDanglingReferenceConnectionPlugin, "notice", "session.danglingReference", "connectionPlugin",
     "{channel}: una conexión usa un plugin que no existe; se descarta la conexión ({ids}).", ""},
    {F::SnDanglingReferenceConnectionChannel, "notice", "session.danglingReference", "connectionChannel",
     "{channel}: una conexión usa la entrada de un canal que no existe; se descarta la conexión ({ids}).", ""},
    {F::SnDanglingReferenceConnectionNode, "notice", "session.danglingReference", "connectionNode",
     "{channel}: una conexión usa un nodo interno que no es de este canal; se descarta la conexión ({ids}).", ""},
    {F::SnDanglingReferenceChainHole, "notice", "session.danglingReference", "chainHole",
     "{channel}: su cadena menciona un plugin que no está guardado en la sesión; ese hueco queda vacío y se conserva "
     "al guardar ({ids}).",
     ""},
    {F::SnDanglingReferenceCueSendLevel, "notice", "session.danglingReference", "cueSendLevel",
     "{cue}: guarda el nivel de un envío que ya no existe; se descarta ese nivel ({ids}).", ""},
    {F::SnSidechainPortSend, "notice", "session.sidechainPort", "send",
     "{channel}: un envío va a la entrada de sidechain {plugin}, que no tiene entrada de sidechain; se descarta el "
     "envío ({ids}).",
     ""},
    {F::SnSidechainPortConnectionNotPlugin, "notice", "session.sidechainPort", "connectionNotPlugin",
     "{channel}: una conexión a la entrada de sidechain va a algo que no es un plugin (sólo los plugins tienen entrada "
     "de sidechain); se descarta.",
     ""},
    {F::SnSidechainPortConnection, "notice", "session.sidechainPort", "connection",
     "{channel}: una conexión va a la entrada de sidechain {plugin}, que no tiene entrada de sidechain; se descarta la "
     "conexión.",
     ""},
    {F::SnInvalidConnection, "notice", "session.invalidConnection", "",
     "{channel}: una conexión {from} {to} no tiene sentido en un canal; se descarta.", ""},
    {F::SnRoutingCycleOutBus, "notice", "session.routingCycle", "outBus",
     "{channel}: su salida a otro bus ({target}) cerraría un bucle; sale sólo por sus salidas físicas.", ""},
    {F::SnRoutingCycleSendTap, "notice", "session.routingCycle", "sendTap",
     "{channel}: un envío que toma la señal {from} cerraría un bucle; sale de su toma normal ({ids}).", ""},
    {F::SnPluginStateEncoding, "notice", "session.pluginStateEncoding", "",
     "{plugin}: su estado guardado está dañado (no se puede leer); se carga sin estado.", ""},
    {F::SnPluginStateHash, "notice", "session.pluginStateHash", "",
     "{plugin}: su estado guardado está dañado (no coincide con lo que se guardó); se carga sin estado.", ""},
    {F::SnUnknownScope, "notice", "session.unknownScope", "",
     "{cue}: su alcance es de una versión que esta no conoce; se usa el alcance normal (todo) y se conserva al "
     "guardar.",
     ""},
    {F::SnInvalidColor, "notice", "session.invalidColor", "",
     "{cue}: su color («{color}») no es válido (se espera algo como #E04040); se ignora.", ""},
    {F::SnUnknownTrigger, "notice", "session.unknownTrigger", "",
     "{cue}: su disparo MIDI es de un tipo que esta versión no conoce; el cue no se dispara con él y se conserva al "
     "guardar.",
     ""},
    {F::SnNdAboveNext, "notice", "session.ndAboveNext", "",
     "El contador de identificadores de envíos y nodos de la sesión estaba por debajo de los que hay; se corrige y no "
     "cambia nada de lo que suena ({ids}).",
     ""},
    {F::SnBadLatencyBudget, "notice", "session.badLatencyBudget", "",
     "El presupuesto de latencia guardado no es válido (debe estar entre 0 y 1000 ms); se ignora.", ""},
    {F::SnBadListen, "notice", "session.badListen", "",
     "La escucha guardada no es válida (1 o 2 salidas desde 1, punto pfl o afl, nivel hasta +6 dB); se ignora.", ""},
    {F::SnInvalidControlNotObject, "notice", "session.invalidControl", "notObject",
     "Control externo: los ajustes guardados no tienen el formato esperado; se ignoran.", ""},
    {F::SnInvalidControlMidiDevice, "notice", "session.invalidControl", "midiDevice",
     "Control externo: el nombre guardado del controlador MIDI no es un texto; se ignora.", ""},
    {F::SnInvalidControlBindings, "notice", "session.invalidControl", "bindings",
     "Control externo: la lista guardada de asignaciones no es válida; se ignora.", ""},
    {F::SnInvalidControlBinding, "notice", "session.invalidControl", "binding", "{binding}: {problem}; se descarta.",
     ""},
    {F::SnInvalidControlDuplicate, "notice", "session.invalidControl", "duplicate",
     "{binding}: repite el identificador de otra asignación; se descarta ({id}).", ""},
    {F::SnInvalidControlOscNotObject, "notice", "session.invalidControl", "oscNotObject",
     "Control externo (OSC): los ajustes guardados no tienen el formato esperado; se ignoran.", ""},
    {F::SnInvalidControlOscInPort, "notice", "session.invalidControl", "oscInPort",
     "Control externo (OSC): el puerto de entrada guardado no es válido (debe estar entre 0 y 65535); se usa el puerto "
     "por defecto.",
     ""},
    {F::SnInvalidControlOscOutPort, "notice", "session.invalidControl", "oscOutPort",
     "Control externo (OSC): el puerto de salida guardado no es válido (debe estar entre 1 y 65535); se usa el puerto "
     "por defecto.",
     ""},
    {F::SnForeignDataKeptOne, "notice", "session.foreignDataKept", "one",
     "Esta sesión trae cosas de otra versión de BacklineDSP (más nueva, o la Pro) que esta no usa: {a}. No se aplican, "
     "pero se guardan tal cual.",
     ""},
    {F::SnForeignDataKeptTwo, "notice", "session.foreignDataKept", "two",
     "Esta sesión trae cosas de otra versión de BacklineDSP (más nueva, o la Pro) que esta no usa: {a} y {b}. No se "
     "aplican, pero se guardan tal cual.",
     ""},
    {F::SnForeignDataKeptThree, "notice", "session.foreignDataKept", "three",
     "Esta sesión trae cosas de otra versión de BacklineDSP (más nueva, o la Pro) que esta no usa: {a}, {b} y {c}. No "
     "se aplican, pero se guardan tal cual.",
     ""},
    {F::SnForeignDataKeptOneRouting, "notice", "session.foreignDataKept", "oneRouting",
     "Esta sesión trae cosas de otra versión de BacklineDSP (más nueva, o la Pro) que esta no usa: {a}. No se aplican, "
     "pero se guardan tal cual. Si cambias el ruteo de un canal que las tiene, las de ese canal se pierden.",
     ""},
    {F::SnForeignDataKeptTwoRouting, "notice", "session.foreignDataKept", "twoRouting",
     "Esta sesión trae cosas de otra versión de BacklineDSP (más nueva, o la Pro) que esta no usa: {a} y {b}. No se "
     "aplican, pero se guardan tal cual. Si cambias el ruteo de un canal que las tiene, las de ese canal se pierden.",
     ""},
    {F::SnForeignDataKeptThreeRouting, "notice", "session.foreignDataKept", "threeRouting",
     "Esta sesión trae cosas de otra versión de BacklineDSP (más nueva, o la Pro) que esta no usa: {a}, {b} y {c}. No "
     "se aplican, pero se guardan tal cual. Si cambias el ruteo de un canal que las tiene, las de ese canal se "
     "pierden.",
     ""},
    {F::ScInvalidJsonSyntax, "cause", "session.invalidJson", "syntax", "El archivo no es JSON válido: {detail}", ""},
    {F::ScInvalidJsonRoot, "cause", "session.invalidJson", "root", "La raíz del archivo debe ser un objeto JSON.", ""},
    {F::ScNotASession, "cause", "session.notASession", "",
     "No es una sesión de BacklineDSP (falta \"format\": \"backlinedsp.session\").", ""},
    {F::ScInvalidSchemaVersionMissing, "cause", "session.invalidSchemaVersion", "missing",
     "Falta \"schemaVersion\" o no es un número entero.", ""},
    {F::ScInvalidSchemaVersionBelowOne, "cause", "session.invalidSchemaVersion", "belowOne",
     "\"schemaVersion\" debe ser 1 o mayor.", ""},
    {F::ScInvalid, "cause", "session.invalid", "", "Sesión no válida: {detail}", ""},
    {F::ScInvalidType, "cause", "session.invalidType", "", "se esperaba {expected} y hay {actual}", ""},
    {F::ScMissingField, "cause", "session.missingField", "", "falta el campo \"{field}\"", ""},
    {F::ScOutOfRangeInteger, "cause", "session.outOfRange", "integer", "entero fuera de rango", ""},
    {F::ScOutOfRangeCounter, "cause", "session.outOfRange", "counter", "el contador debe estar entre 1 y 4294967295",
     ""},
    {F::ScOutOfRangePorts, "cause", "session.outOfRange", "ports", "las entradas y salidas se numeran desde 1", ""},
    {F::ScOutOfRangeSidechainChannels, "cause", "session.outOfRange", "sidechainChannels",
     "sidechainChannels debe estar entre 0 y 2", ""},
    {F::ScOutOfRangeMidiChannel, "cause", "session.outOfRange", "midiChannel", "el canal MIDI debe estar entre 1 y 16",
     ""},
    {F::ScOutOfRangeMidiProgram, "cause", "session.outOfRange", "midiProgram",
     "el programa MIDI debe estar entre 0 y 127", ""},
    {F::ScInvalidId, "cause", "session.invalidId", "", "identificador no válido \"{id}\" (formato esperado: {example})",
     ""},
    {F::ScInvalidIdNode, "cause", "session.invalidId", "node",
     "identificador de nodo no válido \"{id}\" (formato esperado: nd1)", ""},
    {F::ScInvalidIdNodeKey, "cause", "session.invalidId", "nodeKey", "identificador de nodo no válido \"{id}\"", ""},
    {F::ScInvalidIdParam, "cause", "session.invalidId", "param", "identificador de parámetro no válido \"{id}\"", ""},
    {F::ScInvalidIdChannel, "cause", "session.invalidId", "channel", "identificador de canal no válido \"{id}\"", ""},
    {F::ScInvalidIdPlugin, "cause", "session.invalidId", "plugin", "identificador de plugin no válido \"{id}\"", ""},
    {F::ScUnknownFormat, "cause", "session.unknownFormat", "",
     "{plugin}: usa un formato de plugin que esta versión no conoce («{format}»); la sesión no se puede abrir.", ""},
    {F::ScDuplicateId, "cause", "session.duplicateId", "", "identificador repetido {id}", ""},
    {F::ScNoReason, "cause", "session.noReason", "", "error desconocido", ""},
    {F::ScTypeExpectedObject, "cause", "session.type.expected", "object", "un objeto", ""},
    {F::ScTypeExpectedArray, "cause", "session.type.expected", "array", "una lista", ""},
    {F::ScTypeExpectedString, "cause", "session.type.expected", "string", "texto", ""},
    {F::ScTypeExpectedBoolean, "cause", "session.type.expected", "boolean", "un booleano", ""},
    {F::ScTypeExpectedNumber, "cause", "session.type.expected", "number", "un número", ""},
    {F::ScTypeExpectedInteger, "cause", "session.type.expected", "integer", "un entero", ""},
    {F::ScTypeActualNull, "cause", "session.type.actual", "null", "null", ""},
    {F::ScTypeActualBoolean, "cause", "session.type.actual", "boolean", "booleano", ""},
    {F::ScTypeActualNumber, "cause", "session.type.actual", "number", "número", ""},
    {F::ScTypeActualString, "cause", "session.type.actual", "string", "texto", ""},
    {F::ScTypeActualArray, "cause", "session.type.actual", "array", "lista", ""},
    {F::ScTypeActualObject, "cause", "session.type.actual", "object", "objeto", ""},
    {F::ScLabelChannel, "cause", "session.label.channel", "", "Canal {number}", ""},
    {F::ScLabelChannelNamed, "cause", "session.label.channel", "named", "Canal {number} · {name}", ""},
    {F::ScLabelChannelLower, "cause", "session.label.channelLower", "", "canal {number}", ""},
    {F::ScLabelChannelLowerNamed, "cause", "session.label.channelLower", "named", "canal {number} · {name}", ""},
    {F::ScLabelChannelMissing, "cause", "session.label.channelMissing", "", "un canal que no existe", ""},
    {F::ScLabelCue, "cause", "session.label.cue", "", "Cue {number}", ""},
    {F::ScLabelCueNamed, "cause", "session.label.cue", "named", "Cue {number} · {name}", ""},
    {F::ScLabelPluginNamed, "cause", "session.label.plugin", "named", "Plugin «{name}»", ""},
    {F::ScLabelPluginNamedInChannel, "cause", "session.label.plugin", "namedInChannel",
     "Plugin «{name}» (canal {number})", ""},
    {F::ScLabelPluginNamedInChannelNamed, "cause", "session.label.plugin", "namedInChannelNamed",
     "Plugin «{name}» (canal {number} · {channelName})", ""},
    {F::ScLabelPluginUnnamed, "cause", "session.label.plugin", "unnamed", "Plugin sin nombre ({format})", ""},
    {F::ScLabelPluginUnnamedInChannel, "cause", "session.label.plugin", "unnamedInChannel",
     "Plugin sin nombre ({format}) (canal {number})", ""},
    {F::ScLabelPluginUnnamedInChannelNamed, "cause", "session.label.plugin", "unnamedInChannelNamed",
     "Plugin sin nombre ({format}) (canal {number} · {channelName})", ""},
    {F::ScLabelPluginLowerNamed, "cause", "session.label.pluginLower", "named", "plugin «{name}»", ""},
    {F::ScLabelPluginLowerNamedInChannel, "cause", "session.label.pluginLower", "namedInChannel",
     "plugin «{name}» (canal {number})", ""},
    {F::ScLabelPluginLowerNamedInChannelNamed, "cause", "session.label.pluginLower", "namedInChannelNamed",
     "plugin «{name}» (canal {number} · {channelName})", ""},
    {F::ScLabelPluginLowerUnnamed, "cause", "session.label.pluginLower", "unnamed", "plugin sin nombre ({format})", ""},
    {F::ScLabelPluginLowerUnnamedInChannel, "cause", "session.label.pluginLower", "unnamedInChannel",
     "plugin sin nombre ({format}) (canal {number})", ""},
    {F::ScLabelPluginLowerUnnamedInChannelNamed, "cause", "session.label.pluginLower", "unnamedInChannelNamed",
     "plugin sin nombre ({format}) (canal {number} · {channelName})", ""},
    {F::ScLabelOfPlugin, "cause", "session.label.ofPlugin", "", "del {plugin}", ""},
    {F::ScEndpointFromIn, "cause", "session.endpoint.from", "in", "de su entrada", ""},
    {F::ScEndpointFromPre, "cause", "session.endpoint.from", "pre", "de su salida antes del fader", ""},
    {F::ScEndpointFromTrim, "cause", "session.endpoint.from", "trim", "de su salida tras el fader", ""},
    {F::ScEndpointFromOtherIn, "cause", "session.endpoint.from", "otherIn", "de la entrada del {channel}", ""},
    {F::ScEndpointFromOtherInMissing, "cause", "session.endpoint.from", "otherInMissing",
     "de la entrada de un canal que no existe", ""},
    {F::ScEndpointFromPlugin, "cause", "session.endpoint.from", "plugin", "del {plugin}", ""},
    {F::ScEndpointFromPluginMissing, "cause", "session.endpoint.from", "pluginMissing", "de un plugin que no existe",
     ""},
    {F::ScEndpointFromNode, "cause", "session.endpoint.from", "node", "de un nodo interno", ""},
    {F::ScEndpointFromOther, "cause", "session.endpoint.from", "other", "de un punto del canal", ""},
    {F::ScEndpointToIn, "cause", "session.endpoint.to", "in", "a su entrada", ""},
    {F::ScEndpointToPre, "cause", "session.endpoint.to", "pre", "a su salida antes del fader", ""},
    {F::ScEndpointToTrim, "cause", "session.endpoint.to", "trim", "a su salida tras el fader", ""},
    {F::ScEndpointToOtherIn, "cause", "session.endpoint.to", "otherIn", "a la entrada del {channel}", ""},
    {F::ScEndpointToOtherInMissing, "cause", "session.endpoint.to", "otherInMissing",
     "a la entrada de un canal que no existe", ""},
    {F::ScEndpointToPlugin, "cause", "session.endpoint.to", "plugin", "al {plugin}", ""},
    {F::ScEndpointToPluginMissing, "cause", "session.endpoint.to", "pluginMissing", "a un plugin que no existe", ""},
    {F::ScEndpointToNode, "cause", "session.endpoint.to", "node", "a un nodo interno", ""},
    {F::ScEndpointToOther, "cause", "session.endpoint.to", "other", "a un punto del canal", ""},
    {F::ScPartSend, "cause", "session.part.send", "", "un envío", ""},
    {F::ScPartNode, "cause", "session.part.node", "", "un nodo interno", ""},
    {F::ScPartConnection, "cause", "session.part.connection", "", "una conexión", ""},
    {F::ScFieldId, "cause", "session.field.id", "", "su identificador interno", ""},
    {F::ScFieldTo, "cause", "session.field.to", "", "su destino", ""},
    {F::ScFieldFrom, "cause", "session.field.from", "", "su origen", ""},
    {F::ScFieldKind, "cause", "session.field.kind", "", "su tipo", ""},
    {F::ScFieldPre, "cause", "session.field.pre", "", "si sale antes del fader", ""},
    {F::ScFieldGainDb, "cause", "session.field.gainDb", "", "su nivel", ""},
    {F::ScFieldMute, "cause", "session.field.mute", "", "su mute", ""},
    {F::ScFieldPort, "cause", "session.field.port", "", "su puerto", ""},
    {F::ScFieldOther, "cause", "session.field.other", "", "uno de sus datos", ""},
    {F::ScPartFaderLevel, "cause", "session.part.faderLevel", "", "el nivel del fader", ""},
    {F::ScPartSendLevel, "cause", "session.part.sendLevel", "", "el nivel de un envío", ""},
    {F::ScPartChannelLevel, "cause", "session.part.channelLevel", "", "el nivel de {channel}", ""},
    {F::ScPartChannelAmount, "cause", "session.part.channelAmount", "", "{channel} ({amountDb} dB)", ""},
    {F::ScForeignControlAssignments, "cause", "session.foreign.controlAssignments", "",
     "{count} asignaciones de control", "{count} asignación de control"},
    {F::ScForeignRoutingPieces, "cause", "session.foreign.routingPieces", "", "{count} piezas de ruteo",
     "{count} pieza de ruteo"},
    {F::ScForeignOtherSettings, "cause", "session.foreign.otherSettings", "", "otros ajustes", ""},
    {F::ScControlBindingMidi, "cause", "session.control.binding", "midi", "Asignación MIDI {kind} {number} omni", ""},
    {F::ScControlBindingMidiChannel, "cause", "session.control.binding", "midiChannel",
     "Asignación MIDI {kind} {number} canal {channel}", ""},
    {F::ScControlBindingMidiBank, "cause", "session.control.binding", "midiBank",
     "Asignación MIDI {kind} {number} omni banco {bank}", ""},
    {F::ScControlBindingMidiChannelBank, "cause", "session.control.binding", "midiChannelBank",
     "Asignación MIDI {kind} {number} canal {channel} banco {bank}", ""},
    {F::ScControlBindingIndex, "cause", "session.control.binding", "index", "Asignación n.º {number}", ""},
    {F::ScControlMidiKindPc, "cause", "session.control.midiKind", "pc", "PC", ""},
    {F::ScControlMidiKindNote, "cause", "session.control.midiKind", "note", "Nota", ""},
    {F::ScControlMidiKindCc, "cause", "session.control.midiKind", "cc", "CC", ""},
    {F::ScControlProblemNotBinding, "cause", "session.control.problem", "notBinding", "no es una asignación válida",
     ""},
    {F::ScControlProblemNoId, "cause", "session.control.problem", "noId", "no tiene identificador", ""},
    {F::ScControlProblemBadId, "cause", "session.control.problem", "badId", "su identificador («{id}») no es válido",
     ""},
    {F::ScControlProblemNoSource, "cause", "session.control.problem", "noSource", "no dice qué mensaje MIDI la dispara",
     ""},
    {F::ScControlProblemNoAction, "cause", "session.control.problem", "noAction", "no dice qué hace", ""},
    {F::ScControlProblemBadAction, "cause", "session.control.problem", "badAction", "lo que hace no está bien escrito",
     ""},
    {F::ScControlProblemNoKind, "cause", "session.control.problem", "noKind", "no dice qué tipo de acción es", ""},
    {F::ScControlProblemCue, "cause", "session.control.problem", "cue", "su acción no apunta a un cue válido", ""},
    {F::ScControlProblemStep, "cause", "session.control.problem", "step",
     "su acción debe ir al cue siguiente o al anterior", ""},
    {F::ScControlProblemParam, "cause", "session.control.problem", "param",
     "el parámetro que mueve o su rango no son válidos", ""},
    {F::ScControlProblemPlugin, "cause", "session.control.problem", "plugin", "su acción no apunta a un plugin válido",
     ""},
    {F::ScControlProblemChannel, "cause", "session.control.problem", "channel", "su acción no apunta a un canal válido",
     ""},
    {F::ScControlProblemAction, "cause", "session.control.problem", "action", "su acción no es válida", ""},
    {F::ScControlProblemSource, "cause", "session.control.problem", "source",
     "su origen MIDI no es válido (canal de 1 a 16 o todos, número de 0 a 127)", ""},
    {F::ScChainExportFreeRouting, "cause", "chain.exportFreeRouting", "",
     "El canal {channel} tiene routing libre: se exporta sólo su cadena en orden, sin paralelos ni envíos", ""},
    {F::ScChainExportPluginMissing, "cause", "chain.exportPluginMissing", "",
     "El plugin {plugin} no existe en la sesión: se omite", ""},
    {F::ScChainExportLv2, "cause", "chain.exportLv2", "", "{plugin}: LV2 no existe en Reaper, se omite", ""},
    {F::ScChainExportClap, "cause", "chain.exportClap", "",
     "CLAP {plugin}: la forma de Reaper no está verificada, se exporta como comentario", ""},
    {F::ScChainExportNoState, "cause", "chain.exportNoState", "",
     "plugin.noState: {plugin} no entregó estado, se exporta sin él", ""},
    {F::ScChainExportCodec, "cause", "chain.exportCodec", "",
     "El estado de {plugin} no se exporta (códec {codec} no reconocido)", ""},
    {F::ScChainExportLiveState, "cause", "chain.exportLiveState", "",
     "plugin.noState: {plugin} no entregó su estado vivo, se exporta el último conocido", ""},
    {F::ScChainImportFreeRouting, "cause", "chain.importFreeRouting", "",
     "El canal {channel} tiene routing libre: los plugins se añaden al final de la cadena sin conexiones", ""},
    {F::ScChainImportFormat, "cause", "chain.importFormat", "",
     "{plugin}: formato {format} no soportado por este host, queda como faltante", ""},
    {F::ScChainParseUnclosed, "cause", "chain.parseUnclosed", "", "El bloque del último plugin no se cierra con '>'",
     ""},
    {F::ScChainParseNotAChain, "cause", "chain.parseNotAChain", "", "El texto no contiene una cadena de FX de Reaper",
     ""},
    {F::ScChainParseBadState, "cause", "chain.parseBadState", "",
     "El estado de {plugin} no es base64 válido: se ignora", ""},
    {F::ScChainParseUnsupportedBlock, "cause", "chain.parseUnsupportedBlock", "",
     "Bloque '{block}' no soportado (JSFX u otro): se omite", ""},
    {F::ScChainParseNoName, "cause", "chain.parseNoName", "", "Bloque de plugin sin nombre", ""},
    {F::ScChainParseBadClassId, "cause", "chain.parseBadClassId", "",
     "El class ID del plugin {plugin} no tiene 32 dígitos hexadecimales", ""},
    {F::SsChainWarning, "status", "chain.warning", "", "{cause}", ""},
    {F::ScLoopbackFailed, "cause", "loopback.failed", "", "la medida falló", ""},
}};

/// Cada fila está en la posición de su `FormId`: una forma añadida al enum sin fila (o en otro orden) no compila.
constexpr bool tableInOrder()
{
    for (std::size_t i = 0; i < kForms.size(); ++i)
        if (static_cast<std::size_t>(kForms[i].id) != i)
            return false;
    return true;
}
static_assert(tableInOrder(), "EngineTexts: la tabla de formas no sigue el orden de FormId");

bool isMarkerChar(char c)
{
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.' || c == '-';
}

const TextForm* findCause(std::string_view code, std::string_view form)
{
    for (const auto& row : kForms)
        if (row.channel == "cause" && row.code == code && row.form == form)
            return &row;
    return nullptr;
}

std::string renderCauseObject(const json& cause);

/// Un objeto número en español: `n` decimales fijos, coma decimal, menos U+2212 (−0 incluido) y «+» si `sign`.
std::string numberText(const json& number)
{
    const double x = number.value("number", 0.0);
    const int decimals = number.value("decimals", 0);
    std::array<char, 64> buf{};
    const auto res =
        std::to_chars(buf.data(), buf.data() + buf.size(), std::fabs(x), std::chars_format::fixed, decimals);
    std::string out(buf.data(), res.ptr);
    std::replace(out.begin(), out.end(), '.', ',');
    if (std::signbit(x))
        return "\xE2\x88\x92" + out;
    return number.value("sign", "") == "always" ? "+" + out : out;
}

/// El valor de un argumento como texto; nullopt = no es texto, entero ni causa (se ignora, como en i18n::trJson).
std::optional<std::string> valueText(const json& value)
{
    if (value.is_string())
        return value.get<std::string>();
    if (value.is_number_integer())
        return std::to_string(value.get<std::int64_t>());
    if (value.is_number_unsigned())
        return std::to_string(value.get<std::uint64_t>());
    if (value.is_object())
        return value.contains("number") ? numberText(value) : renderCauseObject(value);
    return std::nullopt;
}

/// Una sola pasada: `{nombre}` se sustituye; `{{` y `}}` son llaves literales; el valor no se vuelve a leer; un
/// marcador sin argumento queda visible (el test de formas lo detecta).
std::string interpolate(std::string_view tpl, const json& args)
{
    std::string out;
    out.reserve(tpl.size() + 24);
    for (std::size_t i = 0; i < tpl.size(); ++i)
    {
        const char c = tpl[i];
        if (c == '{' && i + 1 < tpl.size() && tpl[i + 1] == '{')
        {
            out += '{';
            ++i;
        }
        else if (c == '}' && i + 1 < tpl.size() && tpl[i + 1] == '}')
        {
            out += '}';
            ++i;
        }
        else if (c == '{')
        {
            std::size_t j = i + 1;
            while (j < tpl.size() && isMarkerChar(tpl[j]))
                ++j;
            if (j < tpl.size() && tpl[j] == '}' && j > i + 1)
            {
                const std::string name(tpl.substr(i + 1, j - i - 1));
                const auto it = name == "form" ? args.end() : args.find(name);
                if (it != args.end())
                {
                    if (const auto text = valueText(*it))
                    {
                        out += *text;
                        i = j;
                        continue;
                    }
                }
                out.append(tpl.substr(i, j - i + 1));
                i = j;
            }
            else
                out += c;
        }
        else
            out += c;
    }
    return out;
}

/// `count == 1` elige la plantilla singular si la forma la tiene (`_one`); cualquier otro valor, la plural (`_other`).
std::string_view templateFor(const TextForm& form, const json& args)
{
    if (!form.esOne.empty())
        if (const auto it = args.find("count");
            it != args.end() && it->is_number_integer() && it->get<std::int64_t>() == 1)
            return form.esOne;
    return form.es;
}

std::string renderCauseObject(const json& cause)
{
    const auto code = cause.find("code");
    if (code == cause.end() || !code->is_string())
        return {};
    static const json kNoArgs = json::object();
    const auto args = cause.find("args");
    const json& causeArgs = args != cause.end() && args->is_object() ? *args : kNoArgs;
    std::string_view formName;
    if (const auto form = causeArgs.find("form"); form != causeArgs.end() && form->is_string())
        formName = form->get_ref<const std::string&>();
    const TextForm* row = findCause(code->get_ref<const std::string&>(), formName);
    if (row == nullptr)
        return code->get<std::string>(); // causa sin forma: el código (el test de formas lo detecta)
    return interpolate(templateFor(*row, causeArgs), causeArgs);
}

/// `args` publicados: texto JSON compacto; los bytes que no son UTF-8 (un texto de plugin) se sustituyen, como en el
/// resto del protocolo.
std::string dumpArgs(const json& args)
{
    return args.dump(-1, ' ', false, json::error_handler_t::replace);
}

EngineText make(FormId id, json args, bool publish = true)
{
    const TextForm& form = formOf(id);
    EngineText text;
    text.message = interpolate(templateFor(form, args), args);
    if (publish)
    {
        if (!form.form.empty())
            args["form"] = std::string(form.form);
        text.args = dumpArgs(args);
    }
    return text;
}

/// WS-348: el «Canal N» que el motor inventa para un canal sin nombre propio, como dato: la causa
/// `session.label.channel` con `number` (el cliente la compone en su idioma). Con cualquier otro texto, nada.
std::optional<json> unnamedChannelPiece(std::string_view shown)
{
    constexpr std::string_view kPrefix = "Canal ";
    if (shown.size() <= kPrefix.size() || shown.substr(0, kPrefix.size()) != kPrefix)
        return std::nullopt;
    const auto digits = shown.substr(kPrefix.size());
    std::size_t number = 0;
    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), number);
    if (error != std::errc{} || end != digits.data() + digits.size() || std::to_string(number) != digits)
        return std::nullopt;
    return sessionChannelLabel(number, {}, false);
}

/// Con nombre: `args` con `marker`; sin él: el texto heredado `fallback` en `message` y sin `args`. WS-348: un canal
/// sin nombre propio cuyo texto heredado es «Canal N» sale con `args` (`marker` = la causa del número de canal).
EngineText makeNamed(FormId id, const char* marker, std::string_view name, json extra, std::string_view fallback)
{
    if (name.empty())
    {
        if (std::string_view(marker) == "channel")
            if (auto piece = unnamedChannelPiece(fallback))
            {
                extra[marker] = std::move(*piece);
                return make(id, std::move(extra));
            }
        extra[marker] = std::string(fallback);
        return make(id, std::move(extra), false);
    }
    extra[marker] = std::string(name);
    return make(id, std::move(extra));
}

FormId exceptionForm(Consequence consequence) noexcept
{
    switch (consequence)
    {
    case Consequence::RecallWhole:
        return F::ExceptionRecallWhole;
    case Consequence::RawText:
        return F::ExceptionRawText;
    case Consequence::StoppedRecall:
        return F::ExceptionStoppedRecall;
    case Consequence::KeepsValue:
        return F::ExceptionKeepsValue;
    case Consequence::DefaultValue:
        return F::ExceptionDefaultValue;
    case Consequence::GestureNotPassed:
        return F::ExceptionGesture;
    case Consequence::NoEditor:
        return F::ExceptionHasEditor;
    case Consequence::EditorNoSize:
        return F::ExceptionEditor;
    case Consequence::KeepsPlaying:
        return F::ExceptionEvents;
    }
    return F::ExceptionKeepsValue;
}

/// La causa sale de la tabla: el código es el de la fila `cause` de `id`, así que una errata no compila ni pasa.
json causeObject(FormId id, json args = json::object())
{
    const TextForm& row = kForms[static_cast<std::size_t>(id)];
    assert(row.channel == "cause");
    if (!row.form.empty())
        args["form"] = std::string(row.form);
    return json{{"code", std::string(row.code)}, {"args", std::move(args)}};
}

/// Fase 3a: un motivo ausente se compone como un texto vacío (el `message` heredado era «…: » sin más).
Cause orEmpty(const Cause& cause)
{
    return cause.is_null() ? Cause(std::string()) : cause;
}

json withCause(const Cause& cause)
{
    json extra = json::object();
    if (!cause.is_null())
        extra["cause"] = cause;
    return extra;
}
} // namespace

std::optional<json> decimal(double x, int decimals, bool alwaysSign)
{
    if (!std::isfinite(x) || std::fabs(x) >= 1.0e6 || decimals < 0 || decimals > 3)
        return std::nullopt;
    std::array<char, 64> buf{};
    const auto res =
        std::to_chars(buf.data(), buf.data() + buf.size(), std::fabs(x), std::chars_format::fixed, decimals);
    // Los dígitos de `to_chars` se leen como entero (|x| < 1e6 y n <= 3 dan menos de 1e9) y se dividen por 10^n: los
    // dos operandos son exactos y la división IEEE da el double más cercano al decimal, igual que `strtod`. No se usa
    // `from_chars(double)`: la libc++ de macOS 13.3 no lo tiene.
    std::int64_t digits = 0;
    for (const char* it = buf.data(); it != res.ptr; ++it)
        if (*it != '.')
            digits = digits * 10 + (*it - '0');
    static constexpr std::array<double, 4> kPow10{1.0, 10.0, 100.0, 1000.0};
    double rounded = static_cast<double>(digits) / kPow10[static_cast<std::size_t>(decimals)];
    if (x < 0.0)
        rounded = -rounded; // un negativo que redondea a cero queda −0 (paridad con `signedDbText`)
    json number{{"number", rounded}, {"decimals", decimals}};
    if (alwaysSign)
        number["sign"] = "always";
    return number;
}

int argsDepth(const json& args)
{
    if (!args.is_object())
        return 0;
    int deepest = 0;
    for (const auto& [name, value] : args.items())
    {
        if (!value.is_object() || value.contains("number") || !value.contains("code"))
            continue; // un dato, un texto o un objeto número: no cuenta como nivel
        const auto inner = value.find("args");
        deepest = std::max(deepest, 1 + (inner == value.end() ? 0 : argsDepth(*inner)));
    }
    return deepest;
}

std::span<const TextForm> textForms() noexcept
{
    return kForms;
}

const TextForm& formOf(FormId id) noexcept
{
    return kForms[static_cast<std::size_t>(id)];
}

std::string catalogKey(const TextForm& form)
{
    std::string key = "engine.";
    key += form.channel;
    key += '.';
    key += form.code;
    if (!form.form.empty())
    {
        key += '.';
        key += form.form;
    }
    return key;
}

EngineText render(FormId id, const json& args, bool publish)
{
    return make(id, args.is_object() ? args : json::object(), publish);
}

// --- Causas -------------------------------------------------------------------------------------------------------

Cause causeRejected(int channels, int sampleRate, std::string_view thrown)
{
    json args{{"count", channels}, {"rate", sampleRate}};
    if (thrown.empty())
        return causeObject(F::CauseRejected, std::move(args));
    args["exception"] = std::string(thrown);
    return causeObject(F::CauseRejectedThrew, std::move(args));
}

Cause causeDuplicate()
{
    return causeObject(F::CauseDuplicate);
}

Cause causeFormatUnavailable(std::string_view format)
{
    return causeObject(F::CauseFormatUnavailable, {{"format", std::string(format)}});
}

Cause causeCreateThrew(std::string_view what)
{
    return causeObject(F::CauseCreateThrew, {{"exception", std::string(what)}});
}

Cause causeNoInstance()
{
    return causeObject(F::CauseNoInstance);
}

Cause causeUnprepared()
{
    return causeObject(F::CauseUnprepared);
}

Cause causeText(std::string text)
{
    return Cause(std::move(text));
}

Cause causeIo(std::string_view code, std::string_view detail, std::string_view text)
{
    for (const auto id : {F::CauseIoCreateFolder, F::CauseIoOpenTemp, F::CauseIoWriteTemp, F::CauseIoFlushTemp,
                          F::CauseIoInterrupted, F::CauseIoBackupFailed, F::CauseIoRenameFailed})
    {
        const TextForm& row = formOf(id);
        if (row.code != code)
            continue;
        json args = json::object();
        if (row.es.find("{detail}") != std::string_view::npos)
            args["detail"] = std::string(detail);
        return causeObject(id, std::move(args));
    }
    return causeText(std::string(text));
}

Cause causeSessionFile(std::string_view form)
{
    return causeObject(form == "read" ? F::CauseSessionFileRead : F::CauseSessionFileOpen);
}

std::string causeMessage(const Cause& cause)
{
    if (cause.is_string())
        return cause.get<std::string>();
    if (cause.is_object())
        return renderCauseObject(cause);
    return {};
}

// --- Avisos -------------------------------------------------------------------------------------------------------

EngineText pluginException(std::string_view name, Consequence consequence)
{
    return makeNamed(exceptionForm(consequence), "plugin", name, json::object(), "Un plugin");
}

EngineText pluginLatencyDiffers(std::string_view name, std::int64_t real, std::int64_t expected)
{
    return makeNamed(F::PluginLatencyDiffers, "plugin", name, {{"count", real}, {"expected", expected}}, "");
}

EngineText pluginLoadFailed(std::string_view name, const Cause& cause)
{
    return makeNamed(cause.is_null() ? F::PluginLoadFailedNoCause : F::PluginLoadFailed, "plugin", name,
                     withCause(cause), "un plugin");
}

EngineText pluginNoState(std::string_view name)
{
    return makeNamed(F::PluginNoState, "plugin", name, json::object(), "");
}

EngineText pluginNonFinite(std::string_view name)
{
    return makeNamed(F::PluginNonFinite, "plugin", name, json::object(), "Un plugin");
}

EngineText pluginNotInCatalog(std::string_view name, bool catalogKnown)
{
    return makeNamed(catalogKnown ? F::PluginNotInCatalog : F::PluginNotInCatalogEmpty, "plugin", name, json::object(),
                     "");
}

EngineText pluginStateRejected(std::string_view name, const std::optional<std::string>& thrown)
{
    json extra = json::object();
    if (thrown)
        extra["exception"] = *thrown;
    return makeNamed(thrown ? F::PluginStateRejectedThrew : F::PluginStateRejected, "plugin", name, std::move(extra),
                     "");
}

EngineText sessionPluginMissing(std::string_view name, std::string_view format)
{
    return makeNamed(F::SessionPluginMissing, "plugin", name, {{"format", std::string(format)}}, "");
}

EngineText audioChannelRejected(std::string_view ownName, std::string_view fallbackName)
{
    return makeNamed(F::AudioChannelRejected, "channel", ownName, json::object(), fallbackName);
}

EngineText engineInternalError()
{
    // Texto fijo con forma en los catálogos: `args` es un objeto vacío, no «sin forma».
    EngineText text = make(F::EngineInternalError, json::object());
    return text;
}

// --- Errores de órdenes -------------------------------------------------------------------------------------------

EngineText routingCycle()
{
    return make(F::RoutingCycle, json::object());
}

EngineText routingCycleBusSelf()
{
    return make(F::RoutingCycleBusSelf, json::object());
}

EngineText routingCycleOutput(std::string_view channel)
{
    return make(F::RoutingCycleOutput, {{"channel", std::string(channel)}});
}

EngineText routingNoSidechain(std::string_view node)
{
    return make(F::RoutingNoSidechain, {{"node", std::string(node)}});
}

EngineText routingNotLinear(std::string_view channel)
{
    return make(F::RoutingNotLinear, {{"channel", std::string(channel)}});
}

EngineText badEndpointNotInChain(std::string_view node, std::string_view channel)
{
    return make(F::BadEndpointNotInChain, {{"node", std::string(node)}, {"channel", std::string(channel)}});
}

EngineText badEndpointSourcePreTrim()
{
    return make(F::BadEndpointSourcePreTrim, json::object());
}

EngineText badEndpointTargetNotAllowed()
{
    return make(F::BadEndpointTargetNotAllowed, json::object());
}

EngineText badEndpointSidechainNotPlugin()
{
    return make(F::BadEndpointSidechainNotPlugin, json::object());
}

EngineText badEndpointTapOtherInput(std::string_view channel)
{
    return make(F::BadEndpointTapOtherInput, {{"channel", std::string(channel)}});
}

EngineText badEndpointNodeNotSum(std::string_view node)
{
    return make(F::BadEndpointNodeNotSum, {{"node", std::string(node)}});
}

EngineText badEndpointNodeNotSumOfChannel(std::string_view node, std::string_view channel)
{
    return make(F::BadEndpointNodeNotSumOfChannel, {{"node", std::string(node)}, {"channel", std::string(channel)}});
}

EngineText badEndpointLastConnection()
{
    return make(F::BadEndpointLastConnection, json::object());
}

EngineText badEndpointNodeHasBranches(std::string_view node)
{
    return make(F::BadEndpointNodeHasBranches, {{"node", std::string(node)}});
}

EngineText badEndpointNotBus(std::string_view channel)
{
    return make(F::BadEndpointNotBus, {{"channel", std::string(channel)}});
}

EngineText badEndpointAnchorPreTrim()
{
    return make(F::BadEndpointAnchorPreTrim, json::object());
}

EngineText badEndpointAnchorOtherChannel()
{
    return make(F::BadEndpointAnchorOtherChannel, json::object());
}

EngineText badEndpointParallelNoInput()
{
    return make(F::BadEndpointParallelNoInput, json::object());
}

EngineText badEndpointParallelNeedsPlugin()
{
    return make(F::BadEndpointParallelNeedsPlugin, json::object());
}

EngineText badEndpointParallelNoPorts(std::string_view node)
{
    return make(F::BadEndpointParallelNoPorts, {{"node", std::string(node)}});
}

EngineText listenOverlapOutput(int output)
{
    return make(F::ListenOverlapOutput, {{"output", output}});
}

EngineText listenOverlapChannels(std::string_view first, bool more)
{
    return make(more ? F::ListenOverlapChannelsMore : F::ListenOverlapChannels, {{"channel", std::string(first)}});
}

EngineText pluginLoadFailedError(bool layoutUnsupported, std::string_view name, const Cause& cause)
{
    const bool hasCause = !cause.is_null();
    const FormId id = layoutUnsupported
                          ? (hasCause ? F::ErrorPluginLayoutUnsupported : F::ErrorPluginLayoutUnsupportedNoCause)
                          : (hasCause ? F::ErrorPluginLoadFailed : F::ErrorPluginLoadFailedNoCause);
    return makeNamed(id, "plugin", name, withCause(cause), "un plugin");
}

EngineText limitChannels(int max)
{
    return make(F::LimitChannels, {{"max", max}});
}

EngineText limitChannelInactive(std::string_view channel)
{
    return make(F::LimitChannelInactive, {{"channel", std::string(channel)}});
}

EngineText limitPluginInstances(int max)
{
    return make(F::LimitPluginInstances, {{"max", max}});
}

EngineText limitRemoteClients(int max)
{
    return make(F::LimitRemoteClients, {{"max", max}});
}

// --- Errores de órdenes, fase 2a2 ---------------------------------------------------------------------------------

EngineText notFoundChannel(std::string_view channel)
{
    return make(F::NotFoundChannel, {{"channel", std::string(channel)}});
}

EngineText notFoundNode(std::string_view node)
{
    return make(F::NotFoundNode, {{"node", std::string(node)}});
}

EngineText notFoundNodeInChannel(std::string_view node, std::string_view channel)
{
    return make(F::NotFoundNodeInChannel, {{"node", std::string(node)}, {"channel", std::string(channel)}});
}

EngineText notFoundSnapshot(std::string_view snapshot)
{
    return make(F::NotFoundSnapshot, {{"snapshot", std::string(snapshot)}});
}

EngineText notFoundParam(std::string_view node, std::string_view param)
{
    return make(F::NotFoundParam, {{"node", std::string(node)}, {"param", std::string(param)}});
}

EngineText notFoundPlugin(std::string_view plugin)
{
    return make(F::NotFoundPlugin, {{"plugin", std::string(plugin)}});
}

EngineText notFoundBlacklist(std::string_view path)
{
    return make(F::NotFoundBlacklist, {{"path", std::string(path)}});
}

EngineText notFoundEndpointChannel(std::string_view channel)
{
    return make(F::NotFoundEndpointChannel, {{"channel", std::string(channel)}});
}

EngineText notFoundEndpointPlugin(std::string_view node)
{
    return make(F::NotFoundEndpointPlugin, {{"node", std::string(node)}});
}

EngineText notFoundEndpointNodeInChannel(std::string_view node, std::string_view channel)
{
    return make(F::NotFoundEndpointNodeInChannel, {{"node", std::string(node)}, {"channel", std::string(channel)}});
}

EngineText notFoundEndpointNode(std::string_view node)
{
    return make(F::NotFoundEndpointNode, {{"node", std::string(node)}});
}

EngineText notFoundEndpointNotInAnyChain(std::string_view node)
{
    return make(F::NotFoundEndpointNotInAnyChain, {{"node", std::string(node)}});
}

EngineText notFoundConnection(std::string_view from, std::string_view to, std::string_view channel)
{
    return make(F::NotFoundConnection,
                {{"from", std::string(from)}, {"to", std::string(to)}, {"channel", std::string(channel)}});
}

EngineText controlInvalidSource()
{
    return make(F::ControlInvalidSource, json::object());
}

EngineText controlNotFoundBinding(std::string_view binding)
{
    return make(F::ControlNotFoundBinding, {{"binding", std::string(binding)}});
}

EngineText controlDeviceNotFound(std::string_view device)
{
    return make(F::ControlDeviceNotFound, {{"device", std::string(device)}});
}

EngineText controlOscPortBusy(int port)
{
    return make(F::ControlOscPortBusy, {{"port", port}});
}

EngineText sessionNothingToRevert()
{
    return make(F::SessionNothingToRevert, json::object());
}

EngineText sessionReadOnly()
{
    return make(F::SessionReadOnly, json::object());
}

EngineText sessionReadOnlyTargetNewer()
{
    return make(F::SessionReadOnlyTargetNewer, json::object());
}

EngineText sessionIoNoPath()
{
    return make(F::SessionIoNoPath, json::object());
}

EngineText sessionIoOpenFailed(const Cause& reason)
{
    return make(F::SessionIoOpenFailed, {{"reason", reason}});
}

EngineText sessionIoSaveFailed(const Cause& reason)
{
    return make(F::SessionIoSaveFailed, {{"reason", reason}});
}

EngineText sessionIoReportFolder(std::string_view reason)
{
    return make(F::SessionIoReportFolder, {{"reason", std::string(reason)}});
}

EngineText sessionIoReportWrite(const Cause& reason)
{
    return make(F::SessionIoReportWrite, {{"reason", reason}});
}

EngineText sessionIoChainWrite(const Cause& reason)
{
    return make(F::SessionIoChainWrite, {{"reason", reason}});
}

EngineText sessionIoFileOpenFailed(std::string_view path)
{
    return make(F::SessionIoFileOpenFailed, {{"path", std::string(path)}});
}

EngineText sessionIoNotRfxChain(std::string_view path)
{
    return make(F::SessionIoNotRfxChain, {{"path", std::string(path)}});
}

EngineText showLocked()
{
    return make(F::ShowLocked, json::object());
}

EngineText showLockedModule(std::string_view command)
{
    return make(F::ShowLockedModule, {{"command", std::string(command)}});
}

EngineText engineBusyScanRunning()
{
    return make(F::BusyScanRunning, json::object());
}

EngineText engineBusyLoopbackRunning()
{
    return make(F::BusyLoopbackRunning, json::object());
}

EngineText engineBusyLoopbackNotReady()
{
    return make(F::BusyLoopbackNotReady, json::object());
}

EngineText engineBusyStopping()
{
    return make(F::BusyStopping, json::object());
}

EngineText pluginNoEditorNoWindows()
{
    return make(F::NoEditorNoWindows, json::object());
}

EngineText pluginNoEditorNone(std::string_view node)
{
    return make(F::NoEditorNone, {{"node", std::string(node)}});
}

EngineText pluginNoEditorCreateFailed(std::string_view node)
{
    return make(F::NoEditorCreateFailed, {{"node", std::string(node)}});
}

EngineText pluginNoEditorNotOpen(std::string_view node)
{
    return make(F::NoEditorNotOpen, {{"node", std::string(node)}});
}

EngineText pluginNoThumbnail(std::string_view plugin)
{
    return make(F::NoThumbnail, {{"plugin", std::string(plugin)}});
}

EngineText pluginNoThumbnailNoRole()
{
    return make(F::NoThumbnailNoRole, json::object());
}

EngineText badMessageListenNoOut()
{
    return make(F::BadMessageListenNoOut, json::object());
}

EngineText badMessageLatencyBudgetRange()
{
    return make(F::BadMessageLatencyBudgetRange, json::object());
}

EngineText channelInputNotAudible(std::string_view ownName, std::string_view fallbackName)
{
    return makeNamed(F::InputNotAudible, "channel", ownName, json::object(), fallbackName);
}

// --- Fase 2a3 -----------------------------------------------------------------------------------------------------

EngineText controlOscInPortBusy(int port)
{
    return make(F::ControlOscInPortBusy, {{"port", port}});
}

EngineText controlOscReceiveFailed(int port)
{
    return make(F::ControlOscReceiveFailed, {{"port", port}});
}

EngineText controlOscOutputFailed(std::string_view host, int port, int inPort)
{
    return make(F::ControlOscOutputFailed, {{"host", std::string(host)}, {"port", port}, {"inPort", inPort}});
}

EngineText badMessageSlotRange(std::int64_t max)
{
    return make(F::BadMessageSlotRange, {{"max", max}});
}

EngineText badMessageIndexRange(std::int64_t max)
{
    return make(F::BadMessageIndexRange, {{"max", max}});
}

EngineText badMessageLoopbackOutputClosed(int output, std::string_view open)
{
    return make(F::BadMessageLoopbackOutputClosed, {{"output", output}, {"open", std::string(open)}});
}

EngineText badMessageLoopbackInputClosed(int input, std::string_view open)
{
    return make(F::BadMessageLoopbackInputClosed, {{"input", input}, {"open", std::string(open)}});
}

EngineText sessionOpenFailedNotice(std::string_view path, const Cause& reason)
{
    return make(F::SessionOpenFailed, {{"path", std::string(path)}, {"reason", reason}});
}

// --- Fase 3a: estado y dispositivo --------------------------------------------------------------------------------

Cause causeDeviceBackendUnavailable(std::string_view backend)
{
    return causeObject(F::CauseDeviceBackendUnavailable, {{"backend", std::string(backend)}});
}

Cause causeDeviceNoneGiven()
{
    return causeObject(F::CauseDeviceNoneGiven);
}

Cause causeDeviceNoOutput(std::string_view device, std::string_view backend)
{
    return causeObject(F::CauseDeviceNoOutput, {{"device", std::string(device)}, {"backend", std::string(backend)}});
}

Cause causeDeviceNoInput(std::string_view device, std::string_view backend)
{
    return causeObject(F::CauseDeviceNoInput, {{"device", std::string(device)}, {"backend", std::string(backend)}});
}

Cause causeDeviceNoChannel(bool input, int number, int available)
{
    return causeObject(input ? F::CauseDeviceNoChannelInput : F::CauseDeviceNoChannelOutput,
                       {{"number", number}, {"available", available}});
}

Cause causeDeviceCreateFailed()
{
    return causeObject(F::CauseDeviceCreateFailed);
}

Cause causeDeviceRateUnsupported(int rate)
{
    return causeObject(F::CauseDeviceRateUnsupported, {{"rate", rate}});
}

Cause causeDeviceBufferInvalid(int size)
{
    return causeObject(F::CauseDeviceBufferInvalid, {{"size", size}});
}

Cause causeDeviceDriverError(std::string_view detail)
{
    return causeObject(F::CauseDeviceDriverError, {{"detail", std::string(detail)}});
}

Cause causeDeviceNotListed()
{
    return causeObject(F::CauseDeviceNotListed);
}

Cause causeDeviceStreamStopped()
{
    return causeObject(F::CauseDeviceStreamStopped);
}

Cause causeDeviceStreamEnded()
{
    return causeObject(F::CauseDeviceStreamEnded);
}

Cause causeDeviceInternal(bool reopening, std::string_view detail)
{
    return causeObject(reopening ? F::CauseDeviceInternalReopen : F::CauseDeviceInternalLost,
                       {{"detail", std::string(detail)}});
}

Cause causeDeviceInternalUnknown(bool reopening)
{
    return causeObject(reopening ? F::CauseDeviceInternalReopenUnknown : F::CauseDeviceInternalLostUnknown);
}

Cause causeDeviceNoBackend(std::string_view backend)
{
    return causeObject(F::CauseDeviceNoBackend, {{"backend", std::string(backend)}});
}

Cause causeDeviceNoOpen()
{
    return causeObject(F::CauseDeviceNoOpen);
}

Cause causeDeviceNoAnswer()
{
    return causeObject(F::CauseDeviceNoAnswer);
}

Cause causeDeviceSameDevice(std::string_view backend, std::string_view input, std::string_view output)
{
    return causeObject(
        F::CauseDeviceSameDevice,
        {{"backend", std::string(backend)}, {"input", std::string(input)}, {"output", std::string(output)}});
}

Cause causeDeviceDescribeFailed(std::string_view detail)
{
    return causeObject(F::CauseDeviceDescribeFailed, {{"detail", std::string(detail)}});
}

Cause causeDeviceDescribeUnknown()
{
    return causeObject(F::CauseDeviceDescribeUnknown);
}

Cause causeDeviceNoTypes()
{
    return causeObject(F::CauseDeviceNoTypes);
}

Cause causeDeviceNoDescribe()
{
    return causeObject(F::CauseDeviceNoDescribe);
}

Cause causeDeviceEngineNoDescribe()
{
    return causeObject(F::CauseDeviceEngineNoDescribe);
}

Cause causeDeviceTimedOut(int ms)
{
    return causeObject(F::CauseDeviceTimedOut, {{"ms", ms}});
}

Cause causeDeviceStuck(int ms)
{
    return causeObject(F::CauseDeviceStuck, {{"ms", ms}});
}

Cause causeDeviceOpenThrew(std::string_view detail)
{
    return causeObject(F::CauseDeviceOpenThrew, {{"detail", std::string(detail)}});
}

Cause causeDeviceOpenUnknown()
{
    return causeObject(F::CauseDeviceOpenUnknown);
}

Cause causeDeviceBusyOpening()
{
    return causeObject(F::CauseDeviceBusyOpening);
}

Cause causeAsioNoDriver(std::string_view name)
{
    return causeObject(F::CauseAsioNoDriver, {{"name", std::string(name)}});
}

Cause causeAsioFaulted(int stage, std::string_view exception)
{
    return causeObject(F::CauseAsioFaulted, {{"stage", stage}, {"exception", std::string(exception)}});
}

Cause causeAsioLoadFailed(std::string_view code)
{
    return causeObject(F::CauseAsioLoadFailed, {{"code", std::string(code)}});
}

Cause causeAsioInitFailed(std::string_view detail)
{
    if (detail.empty())
        return causeObject(F::CauseAsioInitFailed);
    return causeObject(F::CauseAsioInitFailedDetail, {{"detail", std::string(detail)}});
}

Cause causeAsioNoChannels(int code)
{
    return causeObject(F::CauseAsioNoChannels, {{"code", code}});
}

Cause causeAsioNoBuffers(int code)
{
    return causeObject(F::CauseAsioNoBuffers, {{"code", code}});
}

Cause causeAsioReleaseFaulted(std::string_view exception)
{
    return causeObject(F::CauseAsioReleaseFaulted, {{"exception", std::string(exception)}});
}

Cause causeAsioNotCompiled(std::string_view name)
{
    return causeObject(F::CauseAsioNotCompiled, {{"name", std::string(name)}});
}

Cause causeLoopbackCancelled()
{
    return causeObject(F::CauseLoopbackCancelled);
}

Cause causeLoopbackStalled()
{
    return causeObject(F::CauseLoopbackStalled);
}

Cause causeLoopbackDeviceClosed()
{
    return causeObject(F::CauseLoopbackDeviceClosed);
}

Cause causeLoopbackChannelClosed()
{
    return causeObject(F::CauseLoopbackChannelClosed);
}

Cause causeControlMidiNotFound(std::string_view device)
{
    return causeObject(F::CauseControlMidiNotFound, {{"device", std::string(device)}});
}

Cause causeControlMidiOpenFailed(std::string_view device)
{
    return causeObject(F::CauseControlMidiOpenFailed, {{"device", std::string(device)}});
}

Cause causeControlOscInPortBusy(int port)
{
    return causeObject(F::CauseControlOscInPortBusy, {{"port", port}});
}

Cause causeControlOscReceiveFailed(int port)
{
    return causeObject(F::CauseControlOscReceiveFailed, {{"port", port}});
}

Cause causeControlOscOutputFailed(std::string_view host, int port, int inPort)
{
    return causeObject(F::CauseControlOscOutputFailed,
                       {{"host", std::string(host)}, {"port", port}, {"inPort", inPort}});
}

Cause causeControlNoNode(std::string_view node)
{
    return causeObject(F::CauseControlNoNode, {{"node", std::string(node)}});
}

Cause causeControlNoChannel(std::string_view channel)
{
    return causeObject(F::CauseControlNoChannel, {{"channel", std::string(channel)}});
}

Cause causeControlNoSnapshots()
{
    return causeObject(F::CauseControlNoSnapshots);
}

Cause causeControlInternal(std::string_view command, std::string_view origin, std::string_view detail)
{
    return causeObject(
        F::CauseControlInternal,
        {{"command", std::string(command)}, {"origin", std::string(origin)}, {"detail", std::string(detail)}});
}

std::string causeToText(const Cause& cause)
{
    return cause.is_object() ? dumpArgs(cause) : std::string();
}

Cause causeFromText(std::string_view text)
{
    if (text.empty())
        return Cause();
    auto parsed = json::parse(text, nullptr, false);
    if (!parsed.is_object() || !parsed.contains("code"))
        return Cause();
    return parsed;
}

namespace
{
std::string statusCodeOf(StatusField field)
{
    switch (field)
    {
    case StatusField::AudioLastError:
        return std::string(formOf(F::StatusAudioLastError).code);
    case StatusField::AudioDeviceError:
        return std::string(formOf(F::StatusAudioDeviceError).code);
    case StatusField::AudioLoopbackError:
        return std::string(formOf(F::StatusAudioLoopbackError).code);
    case StatusField::ControlLastError:
        return std::string(formOf(F::StatusControlLastError).code);
    }
    return {};
}
} // namespace

StatusPublish statusPublish(StatusField field, std::string_view causeText)
{
    const auto cause = causeFromText(causeText);
    if (cause.is_null())
        return {};
    return {statusCodeOf(field), dumpArgs(json{{"cause", cause}})};
}

void addStatusCause(json& object, const char* codeKey, const char* argsKey, StatusField field,
                    std::string_view causeText)
{
    auto cause = causeFromText(causeText); // una sola lectura: sin pasar por el texto de `args`
    if (cause.is_null())
        return;
    object[codeKey] = statusCodeOf(field);
    object[argsKey] = json{{"cause", std::move(cause)}};
}

std::string statusMessage(std::string_view causeText)
{
    return causeMessage(causeFromText(causeText));
}

EngineText audioDeviceLost(const Cause& reason)
{
    if (reason.is_null() || (reason.is_string() && reason.get_ref<const std::string&>().empty()))
        return make(F::AudioDeviceLostNoReason, json::object());
    return make(F::AudioDeviceLost, {{"reason", reason}});
}

EngineText audioDeviceRestored()
{
    return make(F::AudioDeviceRestored, json::object());
}

EngineText audioDeviceFailed(const Cause& detail)
{
    return make(F::AudioDeviceFailed, {{"detail", orEmpty(detail)}});
}

EngineText audioDeviceFailedKeepsPrevious(const Cause& detail, std::string_view device)
{
    return make(F::AudioDeviceFailedKeepsPrevious, {{"detail", orEmpty(detail)}, {"device", std::string(device)}});
}

EngineText audioLoopbackNoSignal(int output, int input)
{
    return make(F::AudioLoopbackNoSignal, {{"output", output}, {"input", input}});
}

EngineText audioLoopbackStalled()
{
    return make(F::AudioLoopbackStalled, json::object());
}

EngineText audioReopening()
{
    return make(F::AudioReopening, json::object());
}

EngineText errorAudioDeviceFailed(const Cause& reason)
{
    // Un motivo que es texto del driver no tiene forma que componer: sin `args`, el cliente enseña `message`.
    return make(F::ErrorAudioDeviceFailed, {{"cause", orEmpty(reason)}}, reason.is_object());
}

EngineText errorAudioDeviceFailedNoRole()
{
    return make(F::ErrorAudioDeviceFailedNoRole, json::object());
}

EngineText errorAudioDeviceFailedNoAudio()
{
    return make(F::ErrorAudioDeviceFailedNoAudio, json::object());
}

EngineText errorAudioDeviceFailedNoOpenDevice()
{
    return make(F::ErrorAudioDeviceFailedNoOpenDevice, json::object());
}

EngineText errorAudioDeviceFailedNoDuplex()
{
    return make(F::ErrorAudioDeviceFailedNoDuplex, json::object());
}

EngineText errorAudioDeviceFailedTimedOut(const Cause& reason)
{
    return make(F::ErrorAudioDeviceFailedTimedOut, {{"cause", orEmpty(reason)}}, reason.is_object());
}

// --- Fase 4 (C2)
// --------------------------------------------------------------------------------------------------------

EngineText channelListenExpired(std::string_view ownName, std::string_view fallbackName)
{
    return makeNamed(F::ChannelListenExpired, "channel", ownName, json::object(), fallbackName);
}

EngineText pluginListenExpired(std::string_view plugin, bool inChannel, std::string_view channelOwnName,
                               std::string_view channelShown)
{
    json args{{"plugin", plugin.empty() ? std::string("Un plugin") : std::string(plugin)}};
    bool publish = !plugin.empty();
    if (inChannel)
    {
        if (!channelOwnName.empty())
            args["channel"] = std::string(channelOwnName);
        else if (auto piece = unnamedChannelPiece(channelShown)) // WS-348
            args["channel"] = std::move(*piece);
        else
        {
            args["channel"] = std::string(channelShown);
            publish = false;
        }
    }
    return make(inChannel ? F::PluginListenExpiredInChannel : F::PluginListenExpired, std::move(args), publish);
}

EngineText licenseOverLimit(std::size_t channels, std::size_t plugins, std::string_view product,
                            std::size_t activeChannels, std::size_t activePlugins)
{
    return make(F::LicenseOverLimit, {{"channels", channels},
                                      {"plugins", plugins},
                                      {"product", std::string(product)},
                                      {"activeChannels", activeChannels},
                                      {"activePlugins", activePlugins}});
}

EngineText listenUnavailableMissingChannels(std::string_view outputs)
{
    return make(F::ListenUnavailableMissingChannels, {{"outputs", std::string(outputs)}});
}

EngineText listenUnavailableOverlap()
{
    return make(F::ListenUnavailableOverlap, json::object());
}

EngineText panicOn()
{
    return make(F::PanicOn, json::object());
}

EngineText panicOff()
{
    return make(F::PanicOff, json::object());
}

EngineText networkLanFailed(int port, std::string_view host, std::string_view detail, bool restoreFailed)
{
    return make(restoreFailed ? F::NetworkLanFailedRestoreFailed : F::NetworkLanFailed,
                {{"port", port}, {"host", std::string(host)}, {"detail", std::string(detail)}});
}

EngineText networkLanNotStarted()
{
    return make(F::NetworkLanFailedNotStarted, json::object());
}

EngineText sessionRecoveryKept()
{
    return make(F::SessionRecoveryKept, json::object());
}

EngineText sessionOriginalCopyFailed(std::string_view file)
{
    return make(F::SessionOriginalCopyFailed, {{"file", std::string(file)}});
}

EngineText channelChainOutGainRetired(std::string_view ownName, std::string_view fallbackName)
{
    return makeNamed(F::ChannelChainOutGainRetired, "channel", ownName, json::object(), fallbackName);
}

EngineText soloCleared(std::string_view reason)
{
    return make(reason == "listenOutputsChanged" ? F::SoloClearedListenOutputsChanged
                : reason == "deviceChanged"      ? F::SoloClearedDeviceChanged
                                                 : F::SoloCleared,
                json::object());
}

EngineText moduleUnavailable(std::string_view id)
{
    if (id.empty())
        return make(F::EngineModuleUnavailableNoId, json::object());
    return make(F::EngineModuleUnavailable, {{"module", std::string(id)}});
}

EngineText pluginSlowState(std::string_view name, int ms)
{
    return make(F::PluginSlowState, {{"plugin", std::string(name)}, {"ms", ms}});
}

EngineText thumbnailUnavailable(std::string_view name)
{
    return makeNamed(F::ThumbnailUnavailable, "plugin", name, json::object(), "un plugin");
}

EngineText audioLoopbackMeasured(int output, int input, double latencyMs, std::int64_t latencySamples,
                                 int reportedInput, int reportedOutput, int undeclared)
{
    json args{{"output", output},
              {"input", input},
              {"latency", latencySamples},
              {"reportedInput", reportedInput},
              {"reportedOutput", reportedOutput},
              {"undeclared", undeclared}};
    if (const auto number = decimal(latencyMs, 2))
    {
        args["latencyMs"] = *number;
        return make(F::AudioLoopbackMeasured, std::move(args));
    }
    char text[64];
    std::snprintf(text, sizeof(text), "%.2f", latencyMs);
    std::replace(text, text + std::strlen(text), '.', ','); // QA C3: la reserva también lleva coma (D1)
    args["latencyMs"] = std::string(text);                  // no cabe en un objeto número: el texto sale sin `args`
    return make(F::AudioLoopbackMeasured, std::move(args), false);
}

EngineText audioDeviceMissing(const Cause& cause)
{
    return make(F::AudioDeviceMissing, {{"cause", orEmpty(cause)}}, cause.is_object()); // R5: un texto sale sin `args`
}

EngineText dataMigrated()
{
    return make(F::DataMigrated, json::object());
}

EngineText dataMigrationPartial(std::string_view files, std::size_t more)
{
    if (more == 0)
        return make(F::DataMigrationPartial, {{"files", std::string(files)}});
    return make(F::DataMigrationPartialMore, {{"files", std::string(files)}, {"more", more}});
}

EngineText dataMigrationPostponed()
{
    return make(F::DataMigrationPostponed, json::object());
}

EngineText sessionNewerSchema(int schema, int supported)
{
    return make(F::SessionNewerSchema, {{"schema", schema}, {"supported", supported}});
}

EngineText internalCommandError(std::string_view command)
{
    return make(F::ErrorInternalCommand, {{"command", std::string(command)}});
}

// --- Cargador de plugins ------------------------------------------------------------------------------------------

namespace
{
constexpr std::array<FormId, 13> kLoaderRows{
    F::CausePluginFormatCreateFailed, F::CausePluginInvalidVst3Uid, F::CausePluginInvalidAuUid,
    F::CausePluginEmptyClapUid,       F::CausePluginNoPath,         F::CausePluginClapBinary,
    F::CausePluginClapBundle,         F::CausePluginClapNoEntry,    F::CausePluginClapVersion,
    F::CausePluginClapEntryInit,      F::CausePluginClapNoFactory,  F::CausePluginClapUnknownId,
    F::CausePluginClapPluginInit};

std::string loaderText(FormId id, const char* marker = nullptr, std::string_view value = {})
{
    json args = json::object();
    if (marker != nullptr)
        args[marker] = std::string(value);
    return interpolate(formOf(id).es, args);
}
} // namespace

std::string loaderFormatCreateFailed()
{
    return loaderText(F::CausePluginFormatCreateFailed);
}
std::string loaderInvalidVst3Uid()
{
    return loaderText(F::CausePluginInvalidVst3Uid);
}
std::string loaderInvalidAuUid()
{
    return loaderText(F::CausePluginInvalidAuUid);
}
std::string loaderEmptyClapUid()
{
    return loaderText(F::CausePluginEmptyClapUid);
}
std::string loaderNoPath()
{
    return loaderText(F::CausePluginNoPath);
}
std::string loaderClapBinary(std::string_view detail)
{
    return loaderText(F::CausePluginClapBinary, "detail", detail);
}
std::string loaderClapBundle()
{
    return loaderText(F::CausePluginClapBundle);
}
std::string loaderClapNoEntry()
{
    return loaderText(F::CausePluginClapNoEntry);
}
std::string loaderClapVersion(std::string_view version)
{
    return loaderText(F::CausePluginClapVersion, "version", version);
}
std::string loaderClapEntryInit()
{
    return loaderText(F::CausePluginClapEntryInit);
}
std::string loaderClapNoFactory()
{
    return loaderText(F::CausePluginClapNoFactory);
}
std::string loaderClapUnknownId(std::string_view uid)
{
    return loaderText(F::CausePluginClapUnknownId, "uid", uid);
}
std::string loaderClapPluginInit(std::string_view uid)
{
    return loaderText(F::CausePluginClapPluginInit, "uid", uid);
}

Cause loaderCause(std::string_view text)
{
    for (const FormId id : kLoaderRows)
    {
        const std::string_view tpl = formOf(id).es;
        const auto open = tpl.find('{');
        if (open == std::string_view::npos)
        {
            if (text == tpl)
                return causeObject(id);
            continue;
        }
        const auto close = tpl.find('}', open);
        const std::string_view prefix = tpl.substr(0, open);
        const std::string_view suffix = tpl.substr(close + 1);
        if (text.size() < prefix.size() + suffix.size() || text.substr(0, prefix.size()) != prefix ||
            text.substr(text.size() - suffix.size()) != suffix)
            continue;
        const std::string name(tpl.substr(open + 1, close - open - 1));
        return causeObject(
            id, {{name, std::string(text.substr(prefix.size(), text.size() - prefix.size() - suffix.size()))}});
    }
    return causeText(std::string(text)); // texto de JUCE, del sistema o de un plugin: no se traduce
}

// --- Dispositivo, fase 4 ------------------------------------------------------------------------------------------

Cause causeDeviceCadenceFailed(int size, double deliveredPct)
{
    if (const auto number = decimal(deliveredPct, 1))
        return causeObject(F::CauseDeviceCadenceFailed, {{"size", size}, {"deliveredPct", *number}});
    char text[200];
    std::snprintf(text, sizeof(text),
                  "el driver no cumple el buffer de %d muestras: entregó el %.1f %% del audio en tiempo real", size,
                  deliveredPct);
    std::replace(text, text + std::strlen(text), '.', ','); // QA C3: la reserva también lleva coma (D1)
    return causeText(text);
}

Cause causeDeviceRestoreFailed(const Cause& cause, const Cause& restoreCause)
{
    return causeObject(F::CauseDeviceRestoreFailed,
                       {{"cause", orEmpty(cause)}, {"restoreCause", orEmpty(restoreCause)}});
}

Cause causeDeviceUseSystemNoBackend(std::string_view backend, std::string_view systemBackend, std::string_view input,
                                    std::string_view output)
{
    return causeObject(F::CauseDeviceUseSystemNoBackend, {{"backend", std::string(backend)},
                                                          {"systemBackend", std::string(systemBackend)},
                                                          {"input", std::string(input)},
                                                          {"output", std::string(output)}});
}

Cause causeDeviceUseSystemNoDevice(std::string_view device, std::string_view backend, std::string_view systemBackend,
                                   std::string_view input, std::string_view output)
{
    return causeObject(F::CauseDeviceUseSystemNoDevice, {{"device", std::string(device)},
                                                         {"backend", std::string(backend)},
                                                         {"systemBackend", std::string(systemBackend)},
                                                         {"input", std::string(input)},
                                                         {"output", std::string(output)}});
}

Cause causeDeviceSubstituted(bool input, std::string_view device, std::string_view backend, std::string_view fallback)
{
    return causeObject(
        input ? F::CauseDeviceInputSubstituted : F::CauseDeviceOutputSubstituted,
        {{"device", std::string(device)}, {"backend", std::string(backend)}, {"fallback", std::string(fallback)}});
}

Cause causeDeviceSimulated(std::string_view side, std::string_view device, std::string_view backend,
                           std::string_view fallback)
{
    if (side == "backend")
        return causeObject(F::CauseDeviceSimulatedBackend,
                           {{"backend", std::string(device)}, {"fallback", std::string(fallback)}});
    return causeObject(
        side == "input" ? F::CauseDeviceSimulatedInput : F::CauseDeviceSimulatedOutput,
        {{"device", std::string(device)}, {"backend", std::string(backend)}, {"fallback", std::string(fallback)}});
}

// --- Fase 4 (C3): el lector de sesión -----------------------------------------------------------------------------

namespace
{
/// «−3,0», «+2,5»: lo que `signedDbText` del lector escribía sin la unidad (la escribe la plantilla). Con |db| >= 1e6
/// o no finito, el número corto de siempre («+1e+30»).
std::string legacySignedAmount(double db)
{
    std::string amount;
    if (std::abs(db) < 1.0e6)
    {
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "%.1f", std::abs(db));
        amount = buffer;
        std::replace(amount.begin(), amount.end(), '.', ',');
    }
    else
    {
        char buffer[32];
        const auto res = std::to_chars(buffer, buffer + sizeof(buffer), std::abs(db));
        amount = res.ec == std::errc{} ? std::string(buffer, res.ptr) : std::string("?");
    }
    return (db < 0.0 ? "\xE2\x88\x92" : "+") + amount;
}

/// `args[name]` = el objeto número con signo de `db` (un decimal). Si no cabe, el texto de siempre y `formed = false`.
void putDb(json& args, const char* name, double db, bool& formed)
{
    if (auto number = decimal(db, 1, true))
        args[name] = std::move(*number);
    else
    {
        args[name] = legacySignedAmount(db);
        formed = false;
    }
}

/// Una forma que termina en « ({ids})»: sin ids el texto sale sin esa parte y sin `args`.
EngineText makeWithIds(FormId id, json args, std::string_view ids)
{
    if (!ids.empty())
    {
        args["ids"] = std::string(ids);
        return make(id, std::move(args));
    }
    std::string tpl(templateFor(formOf(id), args));
    if (const auto at = tpl.find(" ({ids})"); at != std::string::npos)
        tpl.erase(at, 8);
    EngineText text;
    text.message = interpolate(tpl, args);
    return text;
}

template <typename Row, std::size_t N>
FormId formByName(const std::array<Row, N>& table, std::string_view name, FormId fallback)
{
    for (const auto& [key, id] : table)
        if (key == name)
            return id;
    return fallback;
}
} // namespace

Cause sessionChannelLabel(std::size_t number, std::string_view name, bool lower)
{
    json args{{"number", number}};
    const bool named = !name.empty();
    if (named)
        args["name"] = std::string(name);
    if (lower)
        return causeObject(named ? F::ScLabelChannelLowerNamed : F::ScLabelChannelLower, std::move(args));
    return causeObject(named ? F::ScLabelChannelNamed : F::ScLabelChannel, std::move(args));
}

Cause sessionChannelMissing()
{
    return causeObject(F::ScLabelChannelMissing);
}

Cause sessionCueLabel(std::size_t number, std::string_view name)
{
    json args{{"number", number}};
    if (!name.empty())
        args["name"] = std::string(name);
    return causeObject(name.empty() ? F::ScLabelCue : F::ScLabelCueNamed, std::move(args));
}

Cause sessionPluginLabel(std::string_view name, std::string_view format, std::size_t channelNumber,
                         std::string_view channelName, bool lower)
{
    static constexpr std::array<FormId, 6> kUpper{
        F::ScLabelPluginNamed,   F::ScLabelPluginNamedInChannel,   F::ScLabelPluginNamedInChannelNamed,
        F::ScLabelPluginUnnamed, F::ScLabelPluginUnnamedInChannel, F::ScLabelPluginUnnamedInChannelNamed};
    static constexpr std::array<FormId, 6> kLower{F::ScLabelPluginLowerNamed,
                                                  F::ScLabelPluginLowerNamedInChannel,
                                                  F::ScLabelPluginLowerNamedInChannelNamed,
                                                  F::ScLabelPluginLowerUnnamed,
                                                  F::ScLabelPluginLowerUnnamedInChannel,
                                                  F::ScLabelPluginLowerUnnamedInChannelNamed};
    json args = json::object();
    const bool named = !name.empty();
    if (named)
        args["name"] = std::string(name);
    else
        args["format"] = std::string(format);
    const std::size_t variant = channelNumber == 0 ? 0 : (channelName.empty() ? 1 : 2);
    if (variant > 0)
        args["number"] = channelNumber;
    if (variant == 2)
        args["channelName"] = std::string(channelName);
    return causeObject((lower ? kLower : kUpper)[(named ? 0 : 3) + variant], std::move(args));
}

Cause sessionOfPlugin(const Cause& pluginLower)
{
    return causeObject(F::ScLabelOfPlugin, {{"plugin", pluginLower}});
}

Cause sessionEndpoint(bool to, EndpointShape shape, const Cause& piece)
{
    static constexpr std::array<FormId, 9> kFrom{F::ScEndpointFromIn,
                                                 F::ScEndpointFromPre,
                                                 F::ScEndpointFromTrim,
                                                 F::ScEndpointFromOtherIn,
                                                 F::ScEndpointFromOtherInMissing,
                                                 F::ScEndpointFromPlugin,
                                                 F::ScEndpointFromPluginMissing,
                                                 F::ScEndpointFromNode,
                                                 F::ScEndpointFromOther};
    static constexpr std::array<FormId, 9> kTo{F::ScEndpointToIn,
                                               F::ScEndpointToPre,
                                               F::ScEndpointToTrim,
                                               F::ScEndpointToOtherIn,
                                               F::ScEndpointToOtherInMissing,
                                               F::ScEndpointToPlugin,
                                               F::ScEndpointToPluginMissing,
                                               F::ScEndpointToNode,
                                               F::ScEndpointToOther};
    json args = json::object();
    if (shape == EndpointShape::OtherIn)
        args["channel"] = piece;
    else if (shape == EndpointShape::Plugin)
        args["plugin"] = piece;
    return causeObject((to ? kTo : kFrom)[static_cast<std::size_t>(shape)], std::move(args));
}

Cause sessionPart(SessionPart part)
{
    switch (part)
    {
    case SessionPart::Send:
        return causeObject(F::ScPartSend);
    case SessionPart::Node:
        return causeObject(F::ScPartNode);
    case SessionPart::Connection:
        return causeObject(F::ScPartConnection);
    }
    return causeObject(F::ScPartSend);
}

Cause sessionField(std::string_view key)
{
    static constexpr std::array<std::pair<std::string_view, FormId>, 8> kFields{{{"id", F::ScFieldId},
                                                                                 {"to", F::ScFieldTo},
                                                                                 {"from", F::ScFieldFrom},
                                                                                 {"kind", F::ScFieldKind},
                                                                                 {"pre", F::ScFieldPre},
                                                                                 {"gainDb", F::ScFieldGainDb},
                                                                                 {"mute", F::ScFieldMute},
                                                                                 {"port", F::ScFieldPort}}};
    return causeObject(formByName(kFields, key, F::ScFieldOther));
}

Cause sessionPartFaderLevel()
{
    return causeObject(F::ScPartFaderLevel);
}

Cause sessionPartSendLevel()
{
    return causeObject(F::ScPartSendLevel);
}

Cause sessionPartChannelLevel(const Cause& channel)
{
    return causeObject(F::ScPartChannelLevel, {{"channel", channel}});
}

Cause sessionChannelAmount(std::string_view channel, double amountDb)
{
    if (auto number = decimal(amountDb, 1, true))
        return causeObject(F::ScPartChannelAmount, {{"channel", std::string(channel)}, {"amountDb", *number}});
    return causeText(std::string(channel) + " (" + legacySignedAmount(amountDb) + " dB)");
}

Cause sessionForeignControlAssignments(std::size_t count)
{
    return causeObject(F::ScForeignControlAssignments, {{"count", count}});
}

Cause sessionForeignRoutingPieces(std::size_t count)
{
    return causeObject(F::ScForeignRoutingPieces, {{"count", count}});
}

Cause sessionForeignOtherSettings()
{
    return causeObject(F::ScForeignOtherSettings);
}

Cause sessionTypeExpected(std::string_view form)
{
    static constexpr std::array<std::pair<std::string_view, FormId>, 6> kForms6{
        {{"object", F::ScTypeExpectedObject},
         {"array", F::ScTypeExpectedArray},
         {"string", F::ScTypeExpectedString},
         {"boolean", F::ScTypeExpectedBoolean},
         {"number", F::ScTypeExpectedNumber},
         {"integer", F::ScTypeExpectedInteger}}};
    return causeObject(formByName(kForms6, form, F::ScTypeExpectedObject));
}

Cause sessionTypeActual(std::string_view form)
{
    static constexpr std::array<std::pair<std::string_view, FormId>, 6> kForms6{{{"null", F::ScTypeActualNull},
                                                                                 {"boolean", F::ScTypeActualBoolean},
                                                                                 {"number", F::ScTypeActualNumber},
                                                                                 {"string", F::ScTypeActualString},
                                                                                 {"array", F::ScTypeActualArray},
                                                                                 {"object", F::ScTypeActualObject}}};
    return causeObject(formByName(kForms6, form, F::ScTypeActualNull));
}

Cause sessionBindingMidi(std::string_view midiKind, int number, int channel, int bank)
{
    static constexpr std::array<std::pair<std::string_view, FormId>, 3> kKinds{
        {{"pc", F::ScControlMidiKindPc}, {"note", F::ScControlMidiKindNote}, {"cc", F::ScControlMidiKindCc}}};
    json args{{"kind", causeObject(formByName(kKinds, midiKind, F::ScControlMidiKindPc))}, {"number", number}};
    if (channel != 0)
        args["channel"] = channel;
    if (bank >= 0)
        args["bank"] = bank;
    const bool withBank = bank >= 0;
    const FormId id = channel == 0 ? (withBank ? F::ScControlBindingMidiBank : F::ScControlBindingMidi)
                                   : (withBank ? F::ScControlBindingMidiChannelBank : F::ScControlBindingMidiChannel);
    return causeObject(id, std::move(args));
}

Cause sessionBindingIndex(std::size_t index)
{
    return causeObject(F::ScControlBindingIndex, {{"number", index}});
}

Cause sessionControlProblem(std::string_view form, std::string_view id)
{
    static constexpr std::array<std::pair<std::string_view, FormId>, 14> kProblems{
        {{"notBinding", F::ScControlProblemNotBinding},
         {"noId", F::ScControlProblemNoId},
         {"badId", F::ScControlProblemBadId},
         {"noSource", F::ScControlProblemNoSource},
         {"noAction", F::ScControlProblemNoAction},
         {"badAction", F::ScControlProblemBadAction},
         {"noKind", F::ScControlProblemNoKind},
         {"cue", F::ScControlProblemCue},
         {"step", F::ScControlProblemStep},
         {"param", F::ScControlProblemParam},
         {"plugin", F::ScControlProblemPlugin},
         {"channel", F::ScControlProblemChannel},
         {"action", F::ScControlProblemAction},
         {"source", F::ScControlProblemSource}}};
    const FormId found = formByName(kProblems, form, F::ScControlProblemAction);
    json args = json::object();
    if (found == F::ScControlProblemBadId)
        args["id"] = std::string(id);
    return causeObject(found, std::move(args));
}

EngineText sessionGainAbove(const Cause& where, const Cause& what, double savedDb, double maxDb, double loadedDb,
                            std::string_view node)
{
    json args{{"where", where}, {"what", what}};
    bool formed = true;
    putDb(args, "savedDb", savedDb, formed);
    putDb(args, "maxDb", maxDb, formed);
    putDb(args, "loadedDb", loadedDb, formed);
    if (!node.empty())
        args["node"] = std::string(node);
    return make(node.empty() ? F::SnGainOutOfRangeAbove : F::SnGainOutOfRangeAboveNode, std::move(args), formed);
}

EngineText sessionGainInvalid(const Cause& where, const Cause& what, double savedDb, double loadedDb,
                              std::string_view node)
{
    json args{{"where", where}, {"what", what}};
    bool formed = true;
    putDb(args, "savedDb", savedDb, formed);
    putDb(args, "loadedDb", loadedDb, formed);
    if (!node.empty())
        args["node"] = std::string(node);
    return make(node.empty() ? F::SnGainOutOfRangeInvalid : F::SnGainOutOfRangeInvalidNode, std::move(args), formed);
}

EngineText sessionGainInputNotNumber(const Cause& where, double loadedDb)
{
    json args{{"where", where}};
    bool formed = true;
    putDb(args, "loadedDb", loadedDb, formed);
    return make(F::SnGainOutOfRangeInputNotNumber, std::move(args), formed);
}

EngineText sessionGainInputRange(const Cause& where, double savedDb, double minDb, double maxDb, double loadedDb)
{
    json args{{"where", where}};
    bool formed = true;
    putDb(args, "savedDb", savedDb, formed);
    putDb(args, "minDb", minDb, formed);
    putDb(args, "maxDb", maxDb, formed);
    putDb(args, "loadedDb", loadedDb, formed);
    return make(F::SnGainOutOfRangeInputRange, std::move(args), formed);
}

namespace
{
/// Una lista de 2 o 3 piezas en `a`, `b` y `c`; con más (WS-348), las tres primeras y `count` = cuántas faltan.
EngineText listForm(FormId two, FormId three, FormId many, std::span<const ChannelAmount> channels, json args)
{
    std::vector<Cause> pieces;
    if (channels.empty())
        return {};
    for (const auto& item : channels)
        pieces.push_back(sessionChannelAmount(item.channel, item.amountDb));
    if (pieces.size() == 2)
    {
        args["a"] = pieces[0];
        args["b"] = pieces[1];
        return make(two, std::move(args));
    }
    if (pieces.size() == 3)
    {
        args["a"] = pieces[0];
        args["b"] = pieces[1];
        args["c"] = pieces[2];
        return make(three, std::move(args));
    }
    // WS-348: cuatro o más: los tres primeros y cuántos faltan (la forma `many`).
    args["a"] = pieces[0];
    args["b"] = pieces[1];
    args["c"] = pieces[2];
    args["count"] = pieces.size() - 3;
    return make(many, std::move(args));
}
} // namespace

EngineText sessionChainOutGainRetired(std::span<const ChannelAmount> channels)
{
    if (channels.size() == 1)
    {
        json args{{"channel", channels[0].channel}};
        bool formed = true;
        putDb(args, "amountDb", channels[0].amountDb, formed);
        return make(F::SnChainOutGainRetired, std::move(args), formed);
    }
    return listForm(F::SnChainOutGainRetiredTwo, F::SnChainOutGainRetiredThree, F::SnChainOutGainRetiredMany, channels,
                    json::object());
}

EngineText sessionInputGainClamped(std::span<const ChannelAmount> channels, std::string_view top)
{
    json args{{"top", std::string(top)}};
    if (channels.size() == 1)
    {
        args["a"] = sessionChannelAmount(channels[0].channel, channels[0].amountDb);
        return make(F::SnInputGainClamped, std::move(args));
    }
    return listForm(F::SnInputGainClampedTwo, F::SnInputGainClampedThree, F::SnInputGainClampedMany, channels,
                    std::move(args));
}

EngineText sessionChannelIssue(ChannelIssue issue, const Cause& channel, std::string_view data)
{
    json args{{"channel", channel}};
    FormId id = F::SnInvalidBusWidth;
    switch (issue)
    {
    case ChannelIssue::UnknownKind:
        id = F::SnUnknownChannelKind;
        args["kind"] = std::string(data);
        break;
    case ChannelIssue::InvalidBusWidth:
        id = F::SnInvalidBusWidth;
        break;
    case ChannelIssue::BusHasInput:
        id = F::SnBusHasInput;
        break;
    case ChannelIssue::InvalidBusRole:
        id = F::SnInvalidBusRole;
        break;
    case ChannelIssue::UnknownBusRole:
        id = F::SnUnknownBusRole;
        args["role"] = std::string(data);
        break;
    case ChannelIssue::InvalidOutBus:
        id = F::SnInvalidRoutingOutBus;
        break;
    case ChannelIssue::InvalidSends:
        id = F::SnInvalidRoutingSends;
        break;
    case ChannelIssue::InvalidNodes:
        id = F::SnInvalidRoutingNodes;
        break;
    case ChannelIssue::InvalidRouting:
        id = F::SnInvalidRoutingRouting;
        break;
    }
    return make(id, std::move(args));
}

EngineText sessionInvalidSendTap(const Cause& channel, std::string_view tap, std::string_view send)
{
    return make(F::SnInvalidRoutingSendTap,
                {{"channel", channel}, {"tap", std::string(tap)}, {"send", std::string(send)}});
}

EngineText sessionRoutingElement(std::string_view code, const Cause& channel, const Cause& what, const Cause& field,
                                 bool elementOfList)
{
    json args{{"channel", channel}, {"what", what}};
    if (code == "session.missingField")
    {
        args["field"] = field;
        return make(F::SnMissingFieldRouting, std::move(args));
    }
    if (code == "session.invalidType")
    {
        if (elementOfList)
            return make(F::SnInvalidTypeRoutingElement, std::move(args));
        args["field"] = field;
        return make(F::SnInvalidTypeRoutingField, std::move(args));
    }
    if (code == "session.invalidId")
        return make(F::SnInvalidIdRouting, std::move(args));
    if (code == "session.invalidSendTarget")
        return make(F::SnInvalidSendTargetRouting, std::move(args));
    if (code == "session.invalidNodeKind")
        return make(F::SnInvalidNodeKindRouting, std::move(args));
    if (code == "session.invalidEndpoint")
        return make(F::SnInvalidEndpointRouting, std::move(args));
    if (code == "session.invalidPort")
        return make(F::SnInvalidPortRouting, std::move(args));
    return make(F::SnInvalidSendTargetRouting, std::move(args), false); // un código que no se espera: sin forma
}

EngineText sessionDuplicateNode(bool sends, const Cause& channel, std::string_view ids)
{
    return makeWithIds(sends ? F::SnDuplicateNodeSends : F::SnDuplicateNodeNodes, {{"channel", channel}}, ids);
}

EngineText sessionDangling(Dangling kind, const Cause& subject, const Cause& other, std::string_view ids)
{
    FormId id = F::SnDanglingReferenceOutBusSelf;
    const char* otherName = nullptr;
    switch (kind)
    {
    case Dangling::OutBusSelf:
        id = F::SnDanglingReferenceOutBusSelf;
        break;
    case Dangling::OutBusMissing:
        id = F::SnDanglingReferenceOutBusMissing;
        break;
    case Dangling::OutBusNotBus:
        id = F::SnDanglingReferenceOutBusNotBus;
        otherName = "target";
        break;
    case Dangling::SendTap:
        id = F::SnDanglingReferenceSendTap;
        otherName = "from";
        break;
    case Dangling::SendKeyMissing:
        id = F::SnDanglingReferenceSendKeyMissing;
        break;
    case Dangling::SendBusMissing:
        id = F::SnDanglingReferenceSendBusMissing;
        break;
    case Dangling::SendNotBus:
        id = F::SnDanglingReferenceSendNotBus;
        otherName = "target";
        break;
    case Dangling::ConnectionPlugin:
        id = F::SnDanglingReferenceConnectionPlugin;
        break;
    case Dangling::ConnectionChannel:
        id = F::SnDanglingReferenceConnectionChannel;
        break;
    case Dangling::ConnectionNode:
        id = F::SnDanglingReferenceConnectionNode;
        break;
    case Dangling::ChainHole:
        id = F::SnDanglingReferenceChainHole;
        break;
    case Dangling::CueSendLevel:
        id = F::SnDanglingReferenceCueSendLevel;
        break;
    }
    json args = json::object();
    args[kind == Dangling::CueSendLevel ? "cue" : "channel"] = subject;
    if (otherName != nullptr)
        args[otherName] = other;
    if (formOf(id).es.find("{ids}") == std::string_view::npos)
        return make(id, std::move(args));
    return makeWithIds(id, std::move(args), ids);
}

EngineText sessionSidechainPort(SidechainProblem kind, const Cause& channel, const Cause& plugin, std::string_view ids)
{
    json args{{"channel", channel}};
    switch (kind)
    {
    case SidechainProblem::Send:
        args["plugin"] = plugin;
        return makeWithIds(F::SnSidechainPortSend, std::move(args), ids);
    case SidechainProblem::ConnectionNotPlugin:
        return make(F::SnSidechainPortConnectionNotPlugin, std::move(args));
    case SidechainProblem::Connection:
        args["plugin"] = plugin;
        return make(F::SnSidechainPortConnection, std::move(args));
    }
    return make(F::SnSidechainPortConnection, std::move(args));
}

EngineText sessionInvalidConnection(const Cause& channel, const Cause& from, const Cause& to)
{
    return make(F::SnInvalidConnection, {{"channel", channel}, {"from", from}, {"to", to}});
}

EngineText sessionRoutingCycleOutBus(const Cause& channel, const Cause& target, std::string_view ids)
{
    auto text = make(F::SnRoutingCycleOutBus, {{"channel", channel}, {"target", target}});
    if (!ids.empty()) // el canal de la salida no existe: el texto lleva su id y no tiene forma
    {
        text.message.pop_back();
        text.message += " (" + std::string(ids) + ").";
        text.args.clear();
    }
    return text;
}

EngineText sessionRoutingCycleSendTap(const Cause& channel, const Cause& from, std::string_view ids)
{
    return makeWithIds(F::SnRoutingCycleSendTap, {{"channel", channel}, {"from", from}}, ids);
}

EngineText sessionPluginState(bool hashMismatch, const Cause& plugin)
{
    return make(hashMismatch ? F::SnPluginStateHash : F::SnPluginStateEncoding, {{"plugin", plugin}});
}

EngineText sessionCueIssue(CueIssue issue, const Cause& cue, std::string_view color)
{
    json args{{"cue", cue}};
    switch (issue)
    {
    case CueIssue::UnknownScope:
        return make(F::SnUnknownScope, std::move(args));
    case CueIssue::InvalidColor:
        args["color"] = std::string(color);
        return make(F::SnInvalidColor, std::move(args));
    case CueIssue::UnknownTrigger:
        return make(F::SnUnknownTrigger, std::move(args));
    }
    return make(F::SnUnknownScope, std::move(args));
}

EngineText sessionNdAboveNext(std::string_view ids)
{
    return makeWithIds(F::SnNdAboveNext, json::object(), ids);
}

EngineText sessionBadLatencyBudget()
{
    return make(F::SnBadLatencyBudget, json::object());
}

EngineText sessionBadListen()
{
    return make(F::SnBadListen, json::object());
}

EngineText sessionInvalidControl(ControlIssue issue, const Cause& binding, const Cause& problem, std::string_view id)
{
    switch (issue)
    {
    case ControlIssue::NotObject:
        return make(F::SnInvalidControlNotObject, json::object());
    case ControlIssue::MidiDevice:
        return make(F::SnInvalidControlMidiDevice, json::object());
    case ControlIssue::Bindings:
        return make(F::SnInvalidControlBindings, json::object());
    case ControlIssue::Binding:
        return make(F::SnInvalidControlBinding, {{"binding", binding}, {"problem", problem}});
    case ControlIssue::Duplicate:
        return make(F::SnInvalidControlDuplicate, {{"binding", binding}, {"id", std::string(id)}});
    case ControlIssue::OscNotObject:
        return make(F::SnInvalidControlOscNotObject, json::object());
    case ControlIssue::OscInPort:
        return make(F::SnInvalidControlOscInPort, json::object());
    case ControlIssue::OscOutPort:
        return make(F::SnInvalidControlOscOutPort, json::object());
    }
    return make(F::SnInvalidControlNotObject, json::object());
}

EngineText sessionForeignDataKept(std::size_t controlAssignments, std::size_t routingPieces, bool otherSettings)
{
    std::vector<Cause> items;
    if (controlAssignments > 0)
        items.push_back(sessionForeignControlAssignments(controlAssignments));
    if (routingPieces > 0)
        items.push_back(sessionForeignRoutingPieces(routingPieces));
    if (otherSettings)
        items.push_back(sessionForeignOtherSettings());
    const bool routing = routingPieces > 0;
    json args = json::object();
    static constexpr std::array<const char*, 3> kNames{"a", "b", "c"};
    for (std::size_t i = 0; i < items.size() && i < kNames.size(); ++i)
        args[kNames[i]] = items[i];
    if (items.size() >= 3)
        return make(routing ? F::SnForeignDataKeptThreeRouting : F::SnForeignDataKeptThree, std::move(args));
    if (items.size() == 2)
        return make(routing ? F::SnForeignDataKeptTwoRouting : F::SnForeignDataKeptTwo, std::move(args));
    return make(routing ? F::SnForeignDataKeptOneRouting : F::SnForeignDataKeptOne, std::move(args));
}

EngineText sessionInvalidJsonSyntax(std::string_view detail)
{
    return make(F::ScInvalidJsonSyntax, {{"detail", std::string(detail)}});
}

EngineText sessionInvalidJsonRoot()
{
    return make(F::ScInvalidJsonRoot, json::object());
}

EngineText sessionNotASession()
{
    return make(F::ScNotASession, json::object());
}

EngineText sessionInvalidSchemaVersion(bool belowOne)
{
    return make(belowOne ? F::ScInvalidSchemaVersionBelowOne : F::ScInvalidSchemaVersionMissing, json::object());
}

EngineText sessionInvalidDetail(std::string_view detail)
{
    return make(F::ScInvalid, {{"detail", std::string(detail)}});
}

EngineText sessionInvalidType(std::string_view expectedForm, std::string_view actualForm)
{
    return make(F::ScInvalidType,
                {{"expected", sessionTypeExpected(expectedForm)}, {"actual", sessionTypeActual(actualForm)}});
}

EngineText sessionMissingField(std::string_view field)
{
    return make(F::ScMissingField, {{"field", std::string(field)}});
}

EngineText sessionOutOfRange(OutOfRange which)
{
    static constexpr std::array<FormId, 6> kForms6{F::ScOutOfRangeInteger,     F::ScOutOfRangeCounter,
                                                   F::ScOutOfRangePorts,       F::ScOutOfRangeSidechainChannels,
                                                   F::ScOutOfRangeMidiChannel, F::ScOutOfRangeMidiProgram};
    return make(kForms6[static_cast<std::size_t>(which)], json::object());
}

EngineText sessionInvalidId(IdKind kind, std::string_view id, std::string_view example)
{
    json args{{"id", std::string(id)}};
    switch (kind)
    {
    case IdKind::Generic:
        args["example"] = std::string(example);
        return make(F::ScInvalidId, std::move(args));
    case IdKind::Node:
        return make(F::ScInvalidIdNode, std::move(args));
    case IdKind::NodeKey:
        return make(F::ScInvalidIdNodeKey, std::move(args));
    case IdKind::Param:
        return make(F::ScInvalidIdParam, std::move(args));
    case IdKind::Channel:
        return make(F::ScInvalidIdChannel, std::move(args));
    case IdKind::Plugin:
        return make(F::ScInvalidIdPlugin, std::move(args));
    }
    return make(F::ScInvalidId, std::move(args));
}

EngineText sessionUnknownFormat(const Cause& plugin, std::string_view format)
{
    return make(F::ScUnknownFormat, {{"plugin", plugin}, {"format", std::string(format)}});
}

EngineText sessionDuplicateId(std::string_view id)
{
    return make(F::ScDuplicateId, {{"id", std::string(id)}});
}

std::optional<Cause> sessionIssueCause(std::string_view code, std::string_view argsText)
{
    auto args = json::parse(argsText, nullptr, false);
    if (!args.is_object() || argsDepth(args) > 1)
        return std::nullopt;
    return Cause{{"code", std::string(code)}, {"args", std::move(args)}};
}

Cause causeSessionNoReason()
{
    return causeObject(F::ScNoReason);
}

// --- Fase 4 (L3): avisos de las cadenas de Reaper -----------------------------------------------------------------

Cause causeChainExportFreeRouting(std::string_view channel)
{
    return causeObject(F::ScChainExportFreeRouting, {{"channel", std::string(channel)}});
}

Cause causeChainExportPluginMissing(std::string_view plugin)
{
    return causeObject(F::ScChainExportPluginMissing, {{"plugin", std::string(plugin)}});
}

Cause causeChainExportLv2(std::string_view plugin)
{
    return causeObject(F::ScChainExportLv2, {{"plugin", std::string(plugin)}});
}

Cause causeChainExportClap(std::string_view plugin)
{
    return causeObject(F::ScChainExportClap, {{"plugin", std::string(plugin)}});
}

Cause causeChainExportNoState(std::string_view plugin)
{
    return causeObject(F::ScChainExportNoState, {{"plugin", std::string(plugin)}});
}

Cause causeChainExportCodec(std::string_view plugin, std::string_view codec)
{
    return causeObject(F::ScChainExportCodec, {{"plugin", std::string(plugin)}, {"codec", std::string(codec)}});
}

Cause causeChainExportLiveState(std::string_view plugin)
{
    return causeObject(F::ScChainExportLiveState, {{"plugin", std::string(plugin)}});
}

Cause causeChainImportFreeRouting(std::string_view channel)
{
    return causeObject(F::ScChainImportFreeRouting, {{"channel", std::string(channel)}});
}

Cause causeChainImportFormat(std::string_view plugin, std::string_view format)
{
    return causeObject(F::ScChainImportFormat, {{"plugin", std::string(plugin)}, {"format", std::string(format)}});
}

Cause causeChainParseUnclosed()
{
    return causeObject(F::ScChainParseUnclosed);
}

Cause causeChainParseNotAChain()
{
    return causeObject(F::ScChainParseNotAChain);
}

Cause causeChainParseBadState(std::string_view plugin)
{
    return causeObject(F::ScChainParseBadState, {{"plugin", std::string(plugin)}});
}

Cause causeChainParseUnsupportedBlock(std::string_view block)
{
    return causeObject(F::ScChainParseUnsupportedBlock, {{"block", std::string(block)}});
}

Cause causeChainParseNoName()
{
    return causeObject(F::ScChainParseNoName);
}

Cause causeChainParseBadClassId(std::string_view plugin)
{
    return causeObject(F::ScChainParseBadClassId, {{"plugin", std::string(plugin)}});
}
} // namespace backlinedsp::engine_texts
