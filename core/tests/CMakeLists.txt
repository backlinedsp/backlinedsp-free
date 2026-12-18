include(Catch)

# WS-250: los temporales de los tests (y del producto que ejecutan) viven en build/<preset>/t, nunca en la carpeta del sistema.
link_libraries(backlinedsp-test-tmp)

add_executable(backlinedsp-tests VersionTests.cpp HeadersCompile.cpp)
target_link_libraries(backlinedsp-tests PRIVATE backlinedsp-core Catch2::Catch2WithMain)
target_sources(backlinedsp-tests PRIVATE support/Ws250TestTmpTests.cpp) # WS-250 (a)
target_sources(backlinedsp-tests PRIVATE protocol/Ws278ScratchTests.cpp) # WS-278
target_sources(backlinedsp-tests PRIVATE control/Ws289MidiCuesTests.cpp) # WS-289

# WS-015: tests de sesión y autosave (usan cabeceras internas de core/src/session y el fixture de ADR-0004).
target_sources(backlinedsp-tests PRIVATE SessionTests.cpp AutosaveTests.cpp SessionMeasure.cpp)
target_link_libraries(backlinedsp-tests PRIVATE nlohmann_json::nlohmann_json)
target_compile_definitions(backlinedsp-tests PRIVATE BACKLINEDSP_TEST_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
# fin WS-015

# --- WS-230 (b): datos del usuario, migración desde Workstage, sesiones antiguas (importación) y variables con alias.
# Las carpetas de estos tests viven SIEMPRE dentro de `build/` (nunca la carpeta de datos real del usuario). ---
target_sources(backlinedsp-tests PRIVATE protocol/Ws230bDataTests.cpp session/Ws230bSessionTests.cpp)
target_compile_definitions(backlinedsp-tests PRIVATE BACKLINEDSP_TEST_SCRATCH_DIR="${CMAKE_BINARY_DIR}/tmp-ws-230b")
target_compile_definitions(backlinedsp-tests PRIVATE BACKLINEDSP_TEST_SCRATCH_249A="${CMAKE_BINARY_DIR}/tmp-ws-249a") # WS-249 (a)
target_compile_definitions(backlinedsp-tests PRIVATE BACKLINEDSP_I18N_SRC="${CMAKE_SOURCE_DIR}/i18n") # WS-300: el test CA7 de ws259 cuenta las claves de es desde el repositorio
# --- fin WS-230 (b) ---

# --- WS-010: tests del motor de audio (bloques sintéticos; el de dispositivo real exige WS_AUDIO_DEVICE_TESTS=1) ---
target_sources(backlinedsp-tests PRIVATE
    audio/AudioCallbackCoreTests.cpp
    audio/AudioEngineDeviceTests.cpp
    audio/AudioQueuesTests.cpp
    audio/CadenceProbeTests.cpp
    audio/EngineStateTests.cpp
    audio/MeterBankTests.cpp
    audio/XrunDetectorTests.cpp)
# --- fin WS-010 ---

# --- WS-016: tests de límites de edición ---
target_sources(backlinedsp-tests PRIVATE EditionTests.cpp)
# --- fin WS-016 ---

# --- WS-017: tests de protocolo, motor, engine.json y lock (puertos 29470+ y carpeta de datos temporal) ---
target_sources(backlinedsp-tests PRIVATE
    protocol/ProtocolCodecTests.cpp
    protocol/ProtocolServerTests.cpp
    protocol/EngineTests.cpp
    protocol/DiscoveryTests.cpp)
# --- fin WS-017 ---

# --- WS-011 ---
# Grafo de audio: describeRack, compilador, PDC, intercambio y ejecutor del plan con fakes de coste nulo (ADR-0006 anexo H).
# Entrega (b): AudioGraph completo como AudioRenderer (GraphHost), T19 sin asignaciones y medidas ocultas ([.][measure]).
# Entrega (c): T27/T28 con audio, saneado de NaN/Inf, T32 y la medida de kLatencySettleMs con el plugin de tortura
# (AudioGraphTortureTests.cpp usa WS_TORTURE_VST3 del bloque WS-020; sin él hace SKIP).
target_sources(backlinedsp-tests PRIVATE
    graph/FakePlugin.cpp
    graph/GraphTestUtils.cpp
    graph/GraphHost.cpp
    graph/DescribeRackTests.cpp
    graph/CompileTests.cpp
    graph/PdcTests.cpp
    graph/ExchangeTests.cpp
    graph/PlanTests.cpp
    graph/MeasureTests.cpp
    graph/AudioGraphTests.cpp
    graph/AudioGraphHostTests.cpp
    graph/AudioGraphRtTests.cpp
    graph/AudioGraphMeasureTests.cpp
    graph/AudioGraphLimitsTests.cpp
    graph/AudioGraphTortureTests.cpp
    graph/T32MeasureTests.cpp
    graph/AudioGraphTapTests.cpp)
# --- fin WS-011 ---

# --- WS-012: hosting de plugins con el TestPlugin interno (juce::AudioPluginInstance propio) ---
# Los tests con plugins reales (RealPluginTests.cpp) hacen SKIP salvo con WS_PLUGIN_TESTS=1. AllocationCounter.cpp
# reemplaza operator new/delete globales del ejecutable: sólo cuenta en el hilo que arma un ScopedAllocationCounter.
# El TestPlugin incluye cabeceras de JUCE: backlinedsp-juce aporta los requisitos de uso (WS-023).
target_sources(backlinedsp-tests PRIVATE
    plugins/AllocationCounter.cpp
    plugins/TestPlugin.cpp
    plugins/PluginInstanceTests.cpp
    plugins/PluginUtilTests.cpp
    plugins/RealPluginTests.cpp)
target_link_libraries(backlinedsp-tests PRIVATE backlinedsp-juce)
# --- fin WS-012 ---

# --- WS-018: control externo (MIDI sin hardware: se inyectan mensajes; OSC por loopback UDP con puerto efímero) ---
target_sources(backlinedsp-tests PRIVATE
    control/MidiSourceTests.cpp
    control/ControlRouterTests.cpp
    control/MidiInboxTests.cpp
    control/ControlSessionTests.cpp
    control/OscTests.cpp
    control/ControlEngineTests.cpp)
# --- fin WS-018 ---

if(MSVC)
    target_compile_options(backlinedsp-tests PRIVATE /W4 /permissive- /utf-8)
endif()

# WS-006: una unidad de traducción por cabecera pública, con avisos como errores. Garantiza que cada cabecera compila
# sola (sin depender del orden de inclusión), que se puede incluir dos veces y que no genera avisos en /W4.
set(BACKLINEDSP_HEADER_CHECK_SOURCES "")
foreach(header IN LISTS BACKLINEDSP_CORE_PUBLIC_HEADERS)
    file(RELATIVE_PATH header_rel "${PROJECT_SOURCE_DIR}/core/include" "${header}")
    string(MAKE_C_IDENTIFIER "${header_rel}" header_id)
    set(header_tu "${CMAKE_CURRENT_BINARY_DIR}/header-check/${header_id}.cpp")
    file(CONFIGURE OUTPUT "${header_tu}"
         CONTENT "// Generado por core/tests/CMakeLists.txt (WS-006). No editar.\n#include \"${header_rel}\"\n#include \"${header_rel}\"\n"
         @ONLY)
    list(APPEND BACKLINEDSP_HEADER_CHECK_SOURCES "${header_tu}")
endforeach()

add_library(backlinedsp-header-check OBJECT ${BACKLINEDSP_HEADER_CHECK_SOURCES})
target_link_libraries(backlinedsp-header-check PRIVATE backlinedsp-core)
if(MSVC)
    target_compile_options(backlinedsp-header-check PRIVATE /W4 /WX /permissive- /utf-8)
else()
    target_compile_options(backlinedsp-header-check PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
target_link_libraries(backlinedsp-tests PRIVATE backlinedsp-header-check)

# --- WS-024: sesion con routing libre (claves del anexo E de ADR-0006), puente con graph/ y state.full ---
target_sources(backlinedsp-tests PRIVATE session/RoutingSessionTests.cpp)
# --- fin WS-024 ---

# --- WS-013: escáner de plugins. El hijo de prueba habla el protocolo de `--scan-worker` con archivos sintéticos y
# puede simular un crash o un cuelgue (WS_SCAN_FAKE); los tests no cargan plugins reales ni abren ventanas. ---
add_executable(backlinedsp-scan-fake-worker plugins/FakeScanWorker.cpp)
target_link_libraries(backlinedsp-scan-fake-worker PRIVATE backlinedsp-core)
if(MSVC)
    target_compile_options(backlinedsp-scan-fake-worker PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(backlinedsp-scan-fake-worker PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_dependencies(backlinedsp-tests backlinedsp-scan-fake-worker)
target_sources(backlinedsp-tests PRIVATE plugins/ScannerTests.cpp plugins/ScannerEngineTests.cpp
    plugins/RealScannerTests.cpp)
target_compile_definitions(backlinedsp-tests PRIVATE WS_FAKE_WORKER_EXE="$<TARGET_FILE:backlinedsp-scan-fake-worker>")
# --- fin WS-013 ---

# --- WS-020: tests contra el plugin VST3 de tortura (tools/torture-plugin). Cargan el binario del arbol de build por ruta;
# el de crash lanza este mismo ejecutable como proceso hijo. Si BACKLINEDSP_BUILD_TORTURE=OFF, un unico test hace SKIP. ---
target_sources(backlinedsp-tests PRIVATE plugins/TortureTests.cpp)
if(TARGET ws-torture_VST3)
    add_dependencies(backlinedsp-tests ws-torture_VST3)
    target_compile_definitions(backlinedsp-tests PRIVATE
        WS_TORTURE_VST3="$<TARGET_FILE_DIR:ws-torture_VST3>/../..")
endif()
# --- fin WS-020 ---

# --- WS-025: comandos de routing, show, control.* (entrega b de WS-018) y lista negra por el protocolo. Motor real en un hilo,
# MIDI por midiInbox (sin hardware), OSC en puertos efimeros de loopback y docs/protocol.md comparado con Commands.h. ---
target_sources(backlinedsp-tests PRIVATE
    protocol/RoutingCommandsTests.cpp
    protocol/RoutingCodecTests.cpp
    protocol/RoutingEngineTests.cpp
    protocol/CliDemoTests.cpp
    control/ControlCommandsTests.cpp
    control/Ws062Tests.cpp
    control/PortBlocker.cpp)
target_compile_definitions(backlinedsp-tests PRIVATE WS_PROTOCOL_DOC="${CMAKE_SOURCE_DIR}/docs/protocol.md"
    WS_CLI_EXE="$<TARGET_FILE:backlinedsp-cli>")
add_dependencies(backlinedsp-tests backlinedsp-cli)
# --- fin WS-025 ---

# --- WS-025 (b): huecos del protocolo (solo, xruns, color y tecla de snapshot, plugin.copy, valores de snapshots) ---
target_sources(backlinedsp-tests PRIVATE protocol/ProtocolGapsTests.cpp)
# --- fin WS-025 (b) ---

# --- WS-114 (b): paridad de la politica de SHOW con la lista comun (fixtures/show-policy-parity.json) ---
target_sources(backlinedsp-tests PRIVATE protocol/Ws114ParityTests.cpp)
# WS-135: channel.move (orden de canales)
target_sources(backlinedsp-tests PRIVATE protocol/Ws135ChannelMoveTests.cpp)
# WS-148: channel.set con la lista completa de puertos
target_sources(backlinedsp-tests PRIVATE protocol/Ws148ChannelPatchTests.cpp)
# --- fin WS-114 (b) ---
# WS-161: protocolo de routing, fase 1 (nivel inicial en send.add, destino en send.set, channel.addBus con plugin y envio)
target_sources(backlinedsp-tests PRIVATE protocol/Ws161RoutingTests.cpp protocol/Ws161LayoutTests.cpp)
# WS-187: la Free no limita canales ni plugins
target_sources(backlinedsp-tests PRIVATE protocol/Ws187FreeUnlimitedTests.cpp)

# --- WS-127: SHOW rechaza snapshot.setKeyTrigger, session.new y session.load ---
target_sources(backlinedsp-tests PRIVATE protocol/Ws127Tests.cpp)
# --- fin WS-127 ---

# --- WS-037: remoto web en el motor (estaticos, network.set, limite de remotos). Los de LAN piden WS_LAN_TESTS=1. ---
target_sources(backlinedsp-tests PRIVATE protocol/RemoteUiTests.cpp)
# --- fin WS-037 ---

# --- WS-038: export e import de cadenas .RfxChain de Reaper (fixtures escritos a mano en session/fixtures/rfx) ---
target_sources(backlinedsp-tests PRIVATE session/RfxChainTests.cpp)
# --- fin WS-038 ---

# --- WS-048 (a): latencia en el catalogo, plugin.load con latencia, presupuesto de sesion y session.set ---
target_sources(backlinedsp-tests PRIVATE plugins/Ws048ScanTests.cpp engine/Ws048EngineTests.cpp protocol/Ws048Tests.cpp)
# --- fin WS-048 (a) ---

# --- WS-050 (a): botón de pánico (grafo, control MIDI, codec, motor por protocolo y AudioHost con el simulado) ---
target_sources(backlinedsp-tests PRIVATE
    graph/Ws050PanicGraphTests.cpp
    control/Ws050PanicControlTests.cpp
    protocol/Ws050PanicEngineTests.cpp
    engine/Ws050PanicHostTests.cpp)
# --- fin WS-050 (a) ---
# --- WS-051 (a): informe de diagnostico (puro, motor sin audio, codec); el caso con audio simulado va en AudioEngineTests ---
target_sources(backlinedsp-tests PRIVATE protocol/Ws051DiagnosticsTests.cpp)
target_sources(backlinedsp-tests PRIVATE protocol/Ws252DiagnosticsReasonTests.cpp) # WS-252 (condicion 9 de la QA)
# --- fin WS-051 (a) ---

# --- WS-054: medida de loopback de latencia (probe + cable simulado, AudioHost, codec y motor por el protocolo) ---
target_sources(backlinedsp-tests PRIVATE
    audio/Ws054LoopbackTests.cpp
    engine/Ws054LoopbackHostTests.cpp
    protocol/Ws054LoopbackProtocolTests.cpp)
# --- fin WS-054 ---

# --- WS-159 (a): muestreador de procesos del sistema (monitor de rendimiento) ---
target_sources(backlinedsp-tests PRIVATE system/Ws159ProcessSamplerTests.cpp)
# --- fin WS-159 (a) ---

catch_discover_tests(backlinedsp-tests)

# --- WS-014 ---
# Hosting CLAP propio (core/src/plugins/clap) contra el plugin de prueba ws-test.clap: sólo headers de clap, sin JUCE,
# cargado por la ruta del árbol de build y nunca copiado a carpetas del sistema. El test del escáner lanza el hijo real
# `backlinedsp-free --scan-worker`. Los tests con plugins CLAP instalados (ClapRealPluginTests.cpp) hacen SKIP salvo con
# WS_PLUGIN_TESTS=1. Sin add_dependencies sobre backlinedsp-free (para no atar el build de los tests de core al enlace de
# la UI): el build completo (tools/build.sh) lo compila; si falta, el test del escáner falla diciendo por qué.
add_library(ws-test-clap MODULE plugins/clap/TestClapPlugin.cpp)
target_link_libraries(ws-test-clap PRIVATE clap)
target_compile_features(ws-test-clap PRIVATE cxx_std_20)
set_target_properties(ws-test-clap PROPERTIES OUTPUT_NAME "ws-test" PREFIX "" SUFFIX ".clap" FOLDER "tests")
if(APPLE)
    set_target_properties(ws-test-clap PROPERTIES BUNDLE TRUE BUNDLE_EXTENSION "clap")
endif()
if(MSVC)
    target_compile_options(ws-test-clap PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(ws-test-clap PRIVATE -Wall -Wextra -Wpedantic -fvisibility=hidden)
endif()
add_dependencies(backlinedsp-tests ws-test-clap)
target_sources(backlinedsp-tests PRIVATE
    plugins/clap/ClapGuiTests.cpp # WS-014 b: GUI de CLAP, host de editores comun y listener unificado
    plugins/EditorPlacementTests.cpp # WS-063: bounds, display y fullscreen de la ventana del editor
    plugins/clap/ClapPluginTests.cpp
    plugins/clap/ClapRealPluginTests.cpp
    plugins/clap/ClapScannerTests.cpp)
if(APPLE)
    target_compile_definitions(backlinedsp-tests PRIVATE WS_TEST_CLAP="$<TARGET_BUNDLE_DIR:ws-test-clap>")
else()
    target_compile_definitions(backlinedsp-tests PRIVATE WS_TEST_CLAP="$<TARGET_FILE:ws-test-clap>")
endif()
target_compile_definitions(backlinedsp-tests PRIVATE WS_SCAN_WORKER_APP="$<TARGET_FILE:backlinedsp-free>")
# --- fin WS-014 ---

# --- WS-132: `backlinedsp-free --version/--help` como proceso (sin ventanas); reutiliza WS_SCAN_WORKER_APP ---
target_sources(backlinedsp-tests PRIVATE Ws132VersionFlagTests.cpp)
# --- fin WS-132 ---

# --- WS-022: dispositivos de audio. Herramienta de estrés de la enumeración (no es parte de ctest: se lanza a mano en bucle) ---
add_executable(backlinedsp-audio-enum-stress audio/AudioEnumStress.cpp)
target_link_libraries(backlinedsp-audio-enum-stress PRIVATE backlinedsp-core)
if(MSVC)
    target_compile_options(backlinedsp-audio-enum-stress PRIVATE /W4 /permissive- /utf-8)
endif()
set_target_properties(backlinedsp-audio-enum-stress PROPERTIES FOLDER "tests")
# Tests sin hardware: catalogo y sondas con backends simulados, sonda ASIO (funciones puras) y audio.* por el
# protocolo con un AudioEngine simulado. AudioDescribeDeviceTests describe dispositivos reales sin abrirlos; el de
# toda la maquina hace SKIP salvo con WS_AUDIO_DEVICE_TESTS=1.
target_sources(backlinedsp-tests PRIVATE
    audio/DeviceCatalogTests.cpp
    audio/DeviceProberTests.cpp
    audio/AudioDescribeDeviceTests.cpp
    protocol/AudioCommandsTests.cpp)
# --- fin WS-022 ---

# --- WS-056: audio real del rol motor (AudioHost) sin hardware: SimulatedAudioEngine en modo manual, TestPlugin,
# FakePlugin y, si estan en el arbol, ws-test.clap (WS_TEST_CLAP) y el plugin de tortura (WS_TORTURE_VST3). AudioEngineTests:
# el motor completo con el dispositivo simulado en tiempo real (`--audio=simulated`) y un catalogo sembrado. ---
target_sources(backlinedsp-tests PRIVATE engine/AudioHostTests.cpp engine/AudioEngineTests.cpp)
# --- fin WS-056 ---

# --- WS-068 (a): EngineOptions::editorDisplayProvider (pantallas virtuales del host de editores) ---
target_sources(backlinedsp-tests PRIVATE engine/Ws068EngineTests.cpp)
# --- fin WS-068 (a) ---

# --- WS-099: chain.exportRfx con el estado vivo de los plugins (AudioHost + TestPlugin) ---
target_sources(backlinedsp-tests PRIVATE engine/Ws099RfxLiveTests.cpp engine/Ws101CaptureStatesTests.cpp)
# --- fin WS-099 ---

# --- WS-107: publicación incremental del documento de estado (StatePublisher); medida oculta [ws107-measure] ---
target_sources(backlinedsp-tests PRIVATE engine/Ws107StatePublisherTests.cpp)
# --- fin WS-107 ---

# --- WS-112: hallazgos del soak: tope de la cola de órdenes, latido con main ocupado, maxGapNs/maxCallbackNs, MMCSS
# en el simulado, recall por diferencias y carga en frío; medida oculta [ws112-measure] ---
target_sources(backlinedsp-tests PRIVATE protocol/Ws112ProtocolTests.cpp engine/Ws112AudioTests.cpp)
# --- fin WS-112 ---

# --- WS-086 (a): spike de miniaturas del editor (PrintWindow/BitBlt/createComponentSnapshot) y de SetParent entre
# procesos. Oculto ([.ws086-spike]): no entra en ctest; se lanza a mano (ver la cabecera del archivo). ---
target_sources(backlinedsp-tests PRIVATE plugins/Ws086ThumbnailSpike.cpp)
# --- fin WS-086 (a) ---

# --- WS-086 (b): miniaturas del editor (captura, almacen con JPEG y disco, cadencia, protocolo y motor). Las ventanas
# se abren en pantallas virtuales fuera del escritorio real y con la guarda de primer plano e inactividad. ---
target_sources(backlinedsp-tests PRIVATE plugins/Ws086ThumbnailTests.cpp)
# --- fin WS-086 (b) ---

# --- WS-115: el editor siempre cabe (editorSize antes de abrir, redimension/escala/recorte, fit y maxScale). Las ventanas
# se abren en pantallas virtuales fuera del escritorio real y con la guarda de primer plano e inactividad; el caso con un
# VST3 real ([ws115][real]) hace SKIP salvo con WS_PLUGIN_TESTS=1. ---
target_sources(backlinedsp-tests PRIVATE plugins/Ws115EditorFitTests.cpp)
# --- fin WS-115 ---

# --- WS-123: la ventana del editor es propiedad (owned) de la ventana de la app (`ownerWindow`, `editors.<id>.owner`).
# La app de prueba es una ventana propia en su propio hilo, fuera del escritorio real, con la guarda de primer plano e
# inactividad; los casos con TDR Nova y Supermassive ([ws123][real]; WS-255) hacen SKIP salvo con WS_PLUGIN_TESTS=1 y la
# demostracion con el motor de produccion en otro proceso es oculta ([.][ws123-demo]). ---
target_sources(backlinedsp-tests PRIVATE plugins/Ws123OwnerTests.cpp plugins/Ws123RealTests.cpp)
# --- fin WS-123 ---

# --- WS-126: el editor nunca se sale del hueco aunque el plugin deshaga la escala despues de aplicarla (vigilancia del
# ajuste en WindowedEditorSurface). TestPlugin "rebelde" en tres modos; el caso real ([ws126][real]) hace SKIP salvo con
# WS_PLUGIN_TESTS=1. Ventanas en la pantalla virtual con la guarda de primer plano e inactividad. ---
target_sources(backlinedsp-tests PRIVATE plugins/Ws126FitTests.cpp)
# --- fin WS-126 ---

# --- WS-125: ninguna ventana de prueba ni de editor roba el primer plano (WindowTestGate: ForegroundWatch y
# NoForegroundSteal), guardian del motor (decision, opcion, variable de entorno, registro); diagnostico oculto
# [.][ws125-diagnose]. Ventanas en la pantalla virtual con la guarda. ---
target_sources(backlinedsp-tests PRIVATE plugins/Ws125ForegroundTests.cpp engine/Ws125GuardianTests.cpp)
# --- fin WS-125 ---

# --- WS-133: el primer editor de un plugin pesado no roba el primer plano con main bloqueado (plugin lento propio,
# reales, coste de editor.open; diagnostico oculto [.][ws133-first] por proceso). Ventanas en la pantalla virtual. ---
target_sources(backlinedsp-tests PRIVATE plugins/Ws133ForegroundTests.cpp)
# --- fin WS-133 ---

# --- WS-183: al cerrar u ocultar la ventana de un editor con el primer plano, el host lo cede antes a la otra flotante
# visible mas alta o, si era la ultima, a la ventana principal; nunca a otra aplicacion. Logica pura y host real con
# dobles de instancia, superficie y sistema de ventanas (sin ventanas); probe oculto con ventanas reales en dos procesos
# ([.][ws183-real], se ejecuta a mano con el equipo libre). ---
target_sources(backlinedsp-tests PRIVATE plugins/Ws183ForegroundHandoffTests.cpp)
# --- fin WS-183 ---

# --- WS-120: miniaturas de editores sin marco (isBlankFrame, metodos de captura); ventanas en la pantalla virtual ---
target_sources(backlinedsp-tests PRIVATE plugins/Ws120CaptureTests.cpp)
# --- fin WS-120 ---

# --- WS-089: carpetas estandar reales (scanner.roots), absolutePath en el catalogo y purga al re-escanear todo ---
target_sources(backlinedsp-tests PRIVATE plugins/Ws089Tests.cpp)
# --- fin WS-089 ---

# --- WS-189: catalogo y lista negra danados no impiden arrancar ni se modifican ---
target_sources(backlinedsp-tests PRIVATE plugins/Ws189Tests.cpp)
# --- fin WS-189 ---

# --- WS-193: copia .damaged-<fecha> antes de sobrescribir un archivo ilegible; puertos de engine.json validados ---
target_sources(backlinedsp-tests PRIVATE plugins/Ws193Tests.cpp)
# --- fin WS-193 ---

# --- WS-110: el motor relanzado conserva el token (opción EngineOptions::token, BACKLINEDSP_ENGINE_TOKEN) ---
target_sources(backlinedsp-tests PRIVATE engine/Ws110TokenTests.cpp)
# Proceso hijo que imprime sus argumentos y BACKLINEDSP_ENGINE_TOKEN (lo usa el test de EngineProcess en core/ui/tests).
add_executable(backlinedsp-env-echo engine/Ws110EnvEcho.cpp)
if(MSVC)
    target_compile_options(backlinedsp-env-echo PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-110 ---

# --- WS-153: cortes de audio clasificados: detector (gracia, rearme, deduplicacion, interrupcion), lado main
# (XrunTracker: hora de pared y fusion con el driver), fallos del simulado, historial, registro en disco, AudioHost y el
# motor completo con audio.xrunLog. Sin hardware ni ventanas. ---
target_sources(backlinedsp-tests PRIVATE audio/Ws153XrunTrackerTests.cpp engine/Ws153XrunHistoryTests.cpp
                                       engine/Ws153DiskLogTests.cpp)
# --- fin WS-153 ---

# --- WS-179 (c): el pánico se atiende siempre con prioridad (cola del servidor y atajo atómico hasta el audio);
# medida oculta [ws179-measure] con el motor real y el simulado en tiempo real. Sin hardware ni ventanas. ---
target_sources(backlinedsp-tests PRIVATE graph/Ws179PanicGraphTests.cpp engine/Ws179PanicHostTests.cpp
                                       protocol/Ws179PanicProtocolTests.cpp engine/Ws179PanicMeasureTests.cpp)
# --- fin WS-179 (c) ---

# --- WS-186: el mínimo del fader y de los envíos (-60 dB) es silencio: linearGain, grafo (silencio exacto, rampa sin
# clics, sin asignaciones en el audio) y AudioHost con el dispositivo simulado en modo manual. Sin hardware ni ventanas. ---
target_sources(backlinedsp-tests PRIVATE graph/Ws186GainFloorGraphTests.cpp engine/Ws186GainFloorHostTests.cpp)
# --- fin WS-186 ---

# --- WS-188: tope de las ganancias de host (+6 dB): rango, codec, editor de sesion (cada orden rechaza lo que pasa
# del maximo o no es finito sin tocar la sesion), sesiones y snapshots guardados que cargan saturados con aviso (tambien
# la sesion de arranque del motor), red de seguridad en linearGain y salida siempre finita sin asignaciones en el audio.
# Sin hardware ni ventanas. ---
target_sources(backlinedsp-tests PRIVATE protocol/Ws188GainRangeTests.cpp graph/Ws188GainCeilingGraphTests.cpp
                                       engine/Ws188GainRangeHostTests.cpp)
# --- fin WS-188 ---

# --- WS-192: los snapshots conservan las claves desconocidas (y un scope desconocido) al guardar ---
target_sources(backlinedsp-tests PRIVATE session/Ws192SnapshotUnknownTests.cpp)
# --- fin WS-192 ---

# --- WS-195 (a): campos nuevos de la sesion y eraseUnknownKey; golden de lo conocido ---
target_sources(backlinedsp-tests PRIVATE session/Ws195aHeadersTests.cpp)
# --- fin WS-195 (a) ---

# --- WS-195 (b): claves de audio, nextId y ref; textos desconocidos de kind y outBus ---
target_sources(backlinedsp-tests PRIVATE session/Ws195bUnknownKeysTests.cpp)
# --- fin WS-195 (b) ---

# --- WS-195 (c): `control` conserva lo desconocido (claves y asignaciones enteras) ---
target_sources(backlinedsp-tests PRIVATE control/Ws195cControlUnknownTests.cpp)
# --- fin WS-195 (c) ---

# --- WS-195 (d): claves desconocidas de envios, nodos y conexiones; `from` ilegible ---
target_sources(backlinedsp-tests PRIVATE session/Ws195dRoutingKeysTests.cpp)
# --- fin WS-195 (d) ---

# --- WS-195 (e): piezas enteras desconocidas del ruteo (envios, nodos, conexiones), huella de topologia y niveles de cue ---
target_sources(backlinedsp-tests PRIVATE session/Ws195eForeignRoutingTests.cpp)
# --- fin WS-195 (e) ---

# --- WS-229 (b): ganancia de entrada de -24 a +12 dB; aviso unico al cargar una sesion con mas ---
target_sources(backlinedsp-tests PRIVATE session/Ws229bSessionTests.cpp)
# --- fin WS-229 (b) ---

# --- WS-195 (f): aviso unico session.foreignDataKept al cargar una sesion con cosas de una version posterior ---
target_sources(backlinedsp-tests PRIVATE session/Ws195fForeignDataTests.cpp)
target_sources(backlinedsp-tests PRIVATE protocol/Ws195fStartupNoticesTests.cpp)
# --- fin WS-195 (f) ---

# --- WS-232: avisos de carga del motor en lenguaje llano ---
target_sources(backlinedsp-tests PRIVATE session/Ws232LoadNoticesTests.cpp)
# --- fin WS-232 ---

# --- WS-233: guardar al cerrar sólo con cambios y copia del original ---
target_sources(backlinedsp-tests PRIVATE session/Ws233SaveOnCloseTests.cpp engine/Ws233LiveStateTests.cpp)
target_sources(backlinedsp-tests PRIVATE engine/Ws249aTests.cpp engine/Ws249aLiveDirtyTests.cpp) # WS-249 (a)
# WS-249 (a): la comprobación de dirty con carátula abierta, acotada (LiveDirtyWatch, probeState y openEditors)
target_sources(backlinedsp-tests PRIVATE engine/Ws249aLiveDirtyWatchTests.cpp)
# Con plugins reales (sólo WS_PLUGIN_TESTS=1; en otro caso SKIP): abrir la caratula no ensucia una sesion limpia.
target_sources(backlinedsp-tests PRIVATE plugins/Ws249aRealTests.cpp)
# --- fin WS-233 ---

# --- WS-255: la lista única de plugins reales permitidos en los tests (sólo gratuitos) y la carga mínima de Valhalla
# Supermassive sin carátula (ésta sólo con WS_PLUGIN_TESTS=1) ---
target_sources(backlinedsp-tests PRIVATE plugins/Ws255AllowListTests.cpp plugins/Ws255StructureTests.cpp)
# --- fin WS-255 ---

# --- WS-238: esquema del destino del guardado sin leerlo entero y sólo si es una sesión ---
target_sources(backlinedsp-tests PRIVATE session/Ws238SchemaProbeTests.cpp)
target_sources(backlinedsp-tests PRIVATE session/Ws365RenameRetryTests.cpp) # WS-365
target_sources(backlinedsp-tests PRIVATE protocol/Ws366PortTests.cpp) # WS-366
# --- fin WS-238 ---

# --- WS-196: el motor con un canal patcheado a una entrada o salida que el dispositivo no tiene (dispositivo
# simulado 2x2): silencio por los puertos ausentes, los demás canales bit a bit, re-patchear y quitar ---
target_sources(backlinedsp-tests PRIVATE engine/Ws196PatchOutOfRangeTests.cpp)
# --- fin WS-196 ---

# --- WS-202: plugin.load {place}, union creada por el motor, plugin nuevo antes del fader y quitar una rama sin camino
# seco (codec, editor, funciones puras, AudioHost con dispositivo simulado y transicion del grafo). Sin hardware ---
target_sources(backlinedsp-tests PRIVATE protocol/Ws202PlaceTests.cpp engine/Ws202HostTests.cpp
                                       graph/Ws202GraphTests.cpp)
# --- fin WS-202 ---

# --- WS-164: salida de un canal a un bus (outBus), toma intermedia de los envíos (from/tap) y papel del bus (busRole):
# descripción, ciclos, PDC, transición y pánico en el grafo; sesión; borrados del editor; ganancia combinada, recall y
# solo en AudioHost con dispositivo simulado; T19 con salidas a bus y tomas. Sin hardware ---
target_sources(backlinedsp-tests PRIVATE graph/Ws164GraphTests.cpp graph/Ws164RtTests.cpp session/Ws164SessionTests.cpp
                                       protocol/Ws164RoutingTests.cpp engine/Ws164HostTests.cpp)
# --- fin WS-164 ---

# --- WS-165: protocolo de routing, fase 2 (`outBus`, `busRole`, `from`, `outFrom`): códec, editor, SHOW y estado
# publicado con un motor real. Sin hardware ---
target_sources(backlinedsp-tests PRIVATE protocol/Ws165RoutingTests.cpp)
# --- fin WS-165 ---

# --- WS-211 (a): ganancia de entrada del canal (ADR-0017): rango, grafo (sin nodos nuevos ni recompilacion, senal en la
# cadena, keys, tomas, panico y buses, rampa sin escalones, medidor ChannelInput), sesion y esquema, AudioHost con el
# dispositivo simulado y snapshots que no la tocan (P1). WS-215 retiro la ganancia de salida de la cadena. Sin
# hardware. T19 ampliado en AudioGraphRtTests.cpp y Ws164RtTests.cpp ---
target_sources(backlinedsp-tests PRIVATE graph/Ws211StageGraphTests.cpp session/Ws211SessionTests.cpp
                                       engine/Ws211HostTests.cpp)
# --- fin WS-211 (a) ---

# --- WS-211 (b): protocolo de la ganancia de entrada: `channel.set`, estado publicado, SHOW, punto de medidor
# `channelIn` (codec y servidor) y validacion del indice de etapa del plan. Los medidores de etapa con el motor completo
# y el dispositivo simulado van en engine/AudioEngineTests.cpp ([ws211b]). Sin hardware ---
target_sources(backlinedsp-tests PRIVATE protocol/Ws211bProtocolTests.cpp)
# --- fin WS-211 (b) ---

# --- WS-215: retirada de la ganancia de salida de la cadena: sesion de la beta.17 (un aviso por sesion, no se aplica, se
# descarta al guardar), `channel.set {chainOutGainDb}` ignorado con aviso, estado sin la clave, `chainOut` aceptado sin
# datos, render igual que a 0 dB y medidores del grafo. Sin hardware ---
target_sources(backlinedsp-tests PRIVATE protocol/Ws215ProtocolTests.cpp engine/Ws215HostTests.cpp)
# --- fin WS-215 ---

# --- WS-217: `routing.removeNode` puentea la unión de una entrada y rechaza la de dos o más; `channel.add` valida `in`.
# Sin hardware ---
target_sources(backlinedsp-tests PRIVATE protocol/Ws217Tests.cpp)
# --- fin WS-217 ---

# --- WS-219 b1: «Escuchar entrada» en el motor (ADR-0018): interruptor por canal en el cruce del panico (senal alineada,
# ramas, sin clics, sin asignar ni recompilar, filas del anexo A, panico, persistencia, InputListenKind, tamanos) y
# AudioHost con el dispositivo simulado. La demostracion [.][ws219b1-demo] no corre en ctest. Sin hardware ---
target_sources(backlinedsp-tests PRIVATE graph/Ws219ListenGraphTests.cpp engine/Ws219HostTests.cpp)
target_sources(backlinedsp-tests PRIVATE graph/Ws219MeasureTests.cpp) # b1-CA8: medida fina (oculta; igual en la base)
# --- fin WS-219 b1 ---

# --- WS-219 b2: protocolo de «Escuchar entrada» (ADR-0018): retenciones con reloj inyectado, codec, SHOW, estado, caducidad,
# caida del cliente y ciclo de vida contra un motor real en un hilo. Sin hardware ---
target_sources(backlinedsp-tests PRIVATE engine/Ws219HoldsTests.cpp protocol/Ws219ProtocolTests.cpp)
# --- fin WS-219 b2 ---

# --- WS-220 (a): «Escuchar sin plugin»: retenciones genericas con reloj inyectado, AudioHost::setListenBypass (bypass
# efectivo = guardado O escuchado, sin recompilar ni tocar la sesion) y el protocolo contra un motor real en un hilo
# (plugin.listenBypass, estado, caducidad, caida del cliente, ciclo de vida y audio simulado). Sin hardware ---
target_sources(backlinedsp-tests PRIVATE engine/Ws220HostTests.cpp protocol/Ws220ProtocolTests.cpp)
# --- fin WS-220 (a) ---

# --- WS-252 (a1): bus de escucha en el motor: funciones puras (disponibilidad, solapes, layout), medidor `meters.listen`
# del codec, reglas R1-R3 del compilador con el GraphRig (PA idéntica muestra a muestra con y sin tomas, informe de
# latencia, líneas, pánico, alineación) y AudioHost con el dispositivo SIMULADO (PFL/AFL, suma, bus, mono, sin escucha,
# medidor, rampa, pánico, recall, 0 asignaciones). La demostración [.][ws252a-demo] no corre en ctest. Sin hardware ---
target_sources(backlinedsp-tests PRIVATE engine/Ws252ListenTests.cpp graph/Ws252ListenGraphTests.cpp
                                         engine/Ws252ListenHostTests.cpp)
# --- fin WS-252 (a1) ---

# --- WS-252 (a2): disponibilidad y transiciones de la escucha (los cinco estados, nunca solapada, candado de solos al
# cambiar el destino, cambio de dispositivo de salida con un segundo dispositivo simulado, reapertura del mismo, tomas
# retiradas, identidad de la PA con bus, envíos, mute y pánico, commit tolerante) y la medida oculta del render
# [.][ws252a-measure]; la demostración [.][ws252a2-demo] no corre en ctest. Sin hardware ---
target_sources(backlinedsp-tests PRIVATE engine/Ws252ListenTransitionTests.cpp graph/Ws252MeasureTests.cpp)
# --- fin WS-252 (a2) ---

# --- WS-252 (b): la escucha en la sesión (clave `listen`, bytes iguales sin ella, enmienda de ADR-0004), su edición
# (listen.set / listen.clear, solapes con routing.listenOverlap, SHOW), el codec (órdenes y `reason` del aviso) y el motor
# real: estado `listen` y `solo`, sesión, y con el dispositivo SIMULADO el aviso único `solo.cleared` (CA-b5) y el
# cambio a un dispositivo sin las salidas. Sin hardware ni ventanas ---
target_sources(backlinedsp-tests PRIVATE session/Ws252bSessionTests.cpp protocol/Ws252bEngineTests.cpp)
# --- fin WS-252 (b) ---

# --- WS-198 (a): supervisión de la interfaz por el motor: política pura (UiSupervisor, reloj inyectado), línea de comandos,
# `role` de engine.json, codec de `hello.pid` y `engine.shutdown {onlyIfLastUi}`, y el motor real en proceso con un vigilante
# de procesos y un lanzador FALSOS (ningún proceso real). Sin hardware ---
target_sources(backlinedsp-tests PRIVATE engine/Ws198aSupervisorTests.cpp protocol/Ws198aProtocolTests.cpp)
# --- fin WS-198 (a) ---

# --- WS-198 (b): vigilante de procesos y lanzador de la interfaz del sistema con procesos reales. El «proceso de interfaz»
# es el señuelo backlinedsp-ui-stub (consola, sin ventana); el motor fuera de proceso es backlinedsp-free --headless con audio
# simulado, puerto propio (29800+) y carpeta de datos temporal (WS_SCAN_WORKER_APP; sin add_dependencies, como WS-014).
# Nunca --ui-relaunch=on ni la interfaz real. Medida oculta [.][ws198b-measure] y demostración [.][ws198b-demo]. ---
add_executable(backlinedsp-ui-stub engine/Ws198UiStub.cpp)
if(MSVC)
    target_compile_options(backlinedsp-ui-stub PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(backlinedsp-ui-stub PRIVATE -Wall -Wextra -Wpedantic)
endif()
set_target_properties(backlinedsp-ui-stub PROPERTIES FOLDER "tests")
add_dependencies(backlinedsp-tests backlinedsp-ui-stub)
target_sources(backlinedsp-tests PRIVATE engine/Ws198bProcessTests.cpp)
target_compile_definitions(backlinedsp-tests PRIVATE WS198_UI_STUB_EXE="$<TARGET_FILE:backlinedsp-ui-stub>")
# --- fin WS-198 (b) ---

# --- WS-242: AppKit del proceso motor en macOS (política accessory, Cmd+Q a la app, número de ventana). Sin ventanas ---
target_sources(backlinedsp-tests PRIVATE engine/Ws242MacWindowingTests.cpp)
# --- fin WS-242 ---

# --- WS-241: audio.listDevices no bloquea el hilo de órdenes mientras se calienta el sistema (CoreMIDI y HAL en
# macOS). Calentamiento lento inyectado y AudioEngine simulado: sin hardware ni ventanas ---
target_sources(backlinedsp-tests PRIVATE engine/Ws241ListDevicesTests.cpp)
# --- fin WS-241 ---

# --- WS-259 / ADR-0019: biblioteca de textos por clave (sin JUCE). El listener vuelve a `es` antes de cada caso. Las
# carpetas de usuario de los tests viven SIEMPRE dentro de `build/` ---
target_sources(backlinedsp-tests PRIVATE i18n/Ws259I18nTests.cpp i18n/Ws259DemoTests.cpp i18n/Ws259Round2Tests.cpp i18n/Ws313I18nTests.cpp)
target_link_libraries(backlinedsp-tests PRIVATE backlinedsp-i18n-test-listener)
target_compile_definitions(backlinedsp-tests PRIVATE BACKLINEDSP_TEST_SCRATCH_259="${CMAKE_BINARY_DIR}/tmp-ws-259")
# --- fin WS-259 ---

# --- WS-138: cabecera precompilada básica (std + Catch2 + nlohmann) para los tests del núcleo; ver
# cmake/BacklineDSPTestPch.cmake (-DBACKLINEDSP_TEST_PCH=OFF la desactiva) ---
backlinedsp_test_pch(backlinedsp-tests juce)
# --- fin WS-138 ---

# --- WS-243: miniaturas del editor en macOS (EditorCapture_mac.mm). Vistas fuera de pantalla, sin ventanas en el
# escritorio. Objective-C++ con ARC y sin la PCH de C++ ---
if(APPLE)
    target_sources(backlinedsp-tests PRIVATE plugins/Ws243MacCaptureTests.mm)
    set_source_files_properties(plugins/Ws243MacCaptureTests.mm PROPERTIES
        COMPILE_OPTIONS "-fobjc-arc" SKIP_PRECOMPILE_HEADERS ON)
endif()
# --- fin WS-243 ---

# --- WS-260 (e1): enchufe del motor, protocolo de las ordenes de modulo. Golden de la Free (fixtures/ws260) y
# compatibilidad del cable; la carpeta de datos del golden vive dentro de `build/` ---
target_sources(backlinedsp-tests PRIVATE protocol/Ws260FreeGoldenTests.cpp protocol/Ws260e1ProtocolTests.cpp)
target_compile_definitions(backlinedsp-tests PRIVATE BACKLINEDSP_TEST_SCRATCH_260="${CMAKE_BINARY_DIR}/tmp-ws-260")
# --- fin WS-260 (e1) ---

# --- WS-260 (e2): modulos del motor y su anfitrion. `test.probe` (engine/Ws260TestModule.h) lo amplian e3 y e4. El
# ejecutable de prueba backlinedsp-ws260-module-host (motor sin audio con `test.probe`) sirve para la demostracion: se
# niega a arrancar sin BACKLINEDSP_DATA_DIR, no se instala ni se empaqueta. Las carpetas de los tests, en `build/` ---
add_executable(backlinedsp-ws260-module-host engine/Ws260ModuleHost.cpp)
target_link_libraries(backlinedsp-ws260-module-host PRIVATE backlinedsp-core)
if(MSVC)
    target_compile_options(backlinedsp-ws260-module-host PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(backlinedsp-ws260-module-host PRIVATE -Wall -Wextra -Wpedantic)
endif()
set_target_properties(backlinedsp-ws260-module-host PROPERTIES FOLDER "tests")
target_sources(backlinedsp-tests PRIVATE engine/Ws260e2ModuleTests.cpp)
# --- fin WS-260 (e2) ---

# --- WS-260 (e3): ordenes de los modulos (ProtocolExtension, prefijos, SHOW, errores). `test.probe` las atiende ---
target_sources(backlinedsp-tests PRIVATE engine/Ws260e3CommandTests.cpp)
# --- fin WS-260 (e3) ---

# --- WS-260 (e4): observadores (EngineObserver) y ajuste del recall (RecallShaper), con y sin el simulado en marcha.
# `test.probe` los amplia en TestObserverModule y TestShaperModule; el ejecutable de prueba admite --audio=simulated ---
target_sources(backlinedsp-tests PRIVATE engine/Ws260e4ObserverTests.cpp)
# --- fin WS-260 (e4) ---

# --- WS-264 (a): un plugin que lanza en main no tumba el motor (barrera por llamada al plugin y por orden). Plugin de
# prueba con fallos programables (engine/FaultyPluginFormat.h) y el simulado en tiempo real; sin plugins, ventanas ni
# dispositivos reales. Las carpetas de datos, en `build/tmp-ws-264/` ---
target_sources(backlinedsp-tests PRIVATE engine/Ws264PluginExceptionTests.cpp)
target_compile_definitions(backlinedsp-tests PRIVATE
    BACKLINEDSP_TEST_SCRATCH_264="${PROJECT_SOURCE_DIR}/build/tmp-ws-264")
# --- fin WS-264 (a) ---

# --- WS-265 (h3): espacios de nombres reservados para los ids de modulo (motor real sin audio; carpetas en build/tmp-ws-265h3) ---
target_sources(backlinedsp-tests PRIVATE engine/Ws265h3ReservedIdsTests.cpp)
target_compile_definitions(backlinedsp-tests PRIVATE BACKLINEDSP_TEST_SCRATCH_265H3="${CMAKE_BINARY_DIR}/tmp-ws-265h3")
# --- fin WS-265 (h3) ---

# --- WS-257 (a): los avisos de plugin y de canal llevan su sujeto (`nodeId`/`channelId`) y su texto los nombra; causa de
# `solo.cleared`. Plugin de prueba de WS-264, banco de WS-056 y motor real con el simulado; sin plugins, ventanas ni
# dispositivos reales ---
target_sources(backlinedsp-tests PRIVATE protocol/Ws257aCodecTests.cpp engine/Ws257aNoticeTests.cpp
                                         protocol/Ws257aEngineTests.cpp)
# --- fin WS-257 (a) ---

# --- WS-334 (a): `Notice::args` (códec), `i18n::trJson` y la paridad del catálogo `es` del motor con `message`.
# Sin ventanas ni dispositivos reales (el simulado en modo manual) ---
target_sources(backlinedsp-tests PRIVATE protocol/Ws334NoticeArgsCodecTests.cpp i18n/Ws334TrJsonTests.cpp
                                         engine/Ws334NoticeArgsTests.cpp)
# --- fin WS-334 (a) ---

# --- WS-334 (fase 4ab) / WS-343: tabla de casos de `trJson` (la misma que leerá vitest en 4c) ---
target_sources(backlinedsp-tests PRIVATE i18n/Ws343TrJsonCaseTableTests.cpp engine/Ws334Phase4abTests.cpp
                                            session/Ws334SessionIssuesTests.cpp)
target_compile_definitions(backlinedsp-tests PRIVATE BACKLINEDSP_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/i18n/data")
# --- fin WS-334 (fase 4ab) ---

# --- WS-334 (2a1): tabla de formas (paridad con el catálogo es), `ErrorInfo::args` en el códec, errores de órdenes con
# `args` e instantánea de los mensajes del motor (sólo escribe con WS334_DUMP_DIR) ---
target_sources(backlinedsp-tests PRIVATE engine/Ws334TextSnapshotTests.cpp engine/Ws334EngineTextFormsTests.cpp
                                         protocol/Ws334ErrorArgsCodecTests.cpp)
# --- fin WS-334 (2a1) ---
