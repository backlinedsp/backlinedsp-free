include(Catch)

# WS-250: temporales de test dentro de build/<preset>/t (ver cmake/BacklineDSPTestTmp.cmake).
link_libraries(backlinedsp-test-tmp)

add_executable(backlinedsp-ui-tests UiLogicTests.cpp)
target_link_libraries(backlinedsp-ui-tests PRIVATE backlinedsp-ui-logic Catch2::Catch2WithMain)
if(MSVC)
    target_compile_options(backlinedsp-ui-tests PRIVATE /W4 /permissive- /utf-8)
endif()
catch_discover_tests(backlinedsp-ui-tests PROPERTIES LABELS parallel) # WS-138: sin ventanas, puertos ni motor real

# --- WS-031: lógica de la vista Rack y accesibilidad ---
add_executable(backlinedsp-rack-tests RackLogicTests.cpp ShowModeTests.cpp SnapshotTests.cpp IoTests.cpp
    ChainStateTests.cpp ChainCommandTests.cpp ChainLogicTests.cpp PluginLibraryTests.cpp
    PluginScreenTests.cpp TopBarLayoutTests.cpp KeyMapTests.cpp QrCodeTests.cpp PairingTests.cpp SettingsTests.cpp PanicTests.cpp Ws051bLogicTests.cpp Ws085Tests.cpp Ws072Tests.cpp Ws074Tests.cpp Ws073Tests.cpp Ws116Tests.cpp Ws249bLogicTests.cpp Ws277Tests.cpp) # Ws277Tests: WS-277 (a) # Ws249bLogicTests: WS-249 (b) # Ws073Tests: WS-073 # Ws072Tests: WS-072 (tokens, tipografia, metricas, familia, iconos) # Ws085Tests: WS-085 # SettingsTests: WS-061 # KeyMapTests: WS-059 # QrCodeTests y PairingTests: WS-037 (b)
# # PluginScreenTests: WS-032 # ShowModeTests: WS-036 # TopBarLayoutTests: WS-039 (c)
target_link_libraries(backlinedsp-rack-tests PRIVATE backlinedsp-rack Catch2::Catch2WithMain)
target_compile_definitions(backlinedsp-rack-tests PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-rack-tests PRIVATE /W4 /permissive- /utf-8)
endif()
catch_discover_tests(backlinedsp-rack-tests PROPERTIES LABELS parallel) # WS-138: sin ventanas, puertos ni motor real

add_executable(backlinedsp-ui-widget-tests RackWidgetTests.cpp ShowModeWidgetTests.cpp SnapshotsWidgetTests.cpp IoWidgetTests.cpp
    ChainWidgetTests.cpp Ws185WidgetTests.cpp PluginLibraryWidgetTests.cpp
    PluginScreenWidgetTests.cpp Ws072WidgetTests.cpp Ws074WidgetTests.cpp Ws116WidgetTests.cpp Ws277WidgetTests.cpp Ws277bWidgetTests.cpp Ws279WidgetTests.cpp) # Ws279WidgetTests: WS-279 # Ws277WidgetTests, Ws277bWidgetTests: WS-277 (a), (b) # Ws072WidgetTests: WS-072 # PluginScreenWidgetTests: WS-032 # ShowModeWidgetTests: WS-036
target_link_libraries(backlinedsp-ui-widget-tests PRIVATE backlinedsp-ui Catch2::Catch2WithMain)
target_compile_definitions(backlinedsp-ui-widget-tests PRIVATE
    "BACKLINEDSP_UI_FONTS_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/../resources/fonts\"" # WS-072: Plex de resources/fonts
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ui-widget-tests PRIVATE /W4 /permissive- /utf-8)
endif()
# WS-222: lo etiquetado [serial-timing] mide tiempo de pared contra un umbral (ws097 regresion): corre en la pasada en
# serie de tools/build.sh (sin la etiqueta `parallel`), sin competir con otros tests. El umbral no cambia.
catch_discover_tests(backlinedsp-ui-widget-tests TEST_SPEC "~[serial-timing]" PROPERTIES LABELS parallel) # WS-138: sin ventanas, puertos ni motor real
catch_discover_tests(backlinedsp-ui-widget-tests TEST_SPEC "[serial-timing]" PROPERTIES RUN_SERIAL TRUE)
# WS-034: capturas de la pantalla I/O sin ventana (no es un test: se lanza a mano)
add_executable(backlinedsp-io-capture IoCapture.cpp)
target_link_libraries(backlinedsp-io-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-io-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-io-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# WS-044: capturas de la vista Cadena sin ventana (no es un test: se lanza a mano)
add_executable(backlinedsp-chain-capture ChainCapture.cpp)
target_link_libraries(backlinedsp-chain-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-chain-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# WS-033: capturas de la biblioteca de plugins sin ventana (no es un test: se lanza a mano)
add_executable(backlinedsp-plugins-capture PluginLibraryCapture.cpp)
target_link_libraries(backlinedsp-plugins-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-plugins-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-plugins-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# WS-032: capturas de la pantalla del plugin sin ventana (no es un test: se lanza a mano)
add_executable(backlinedsp-plugin-capture PluginScreenCapture.cpp)
target_link_libraries(backlinedsp-plugin-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-plugin-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-plugin-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-031 ---

# --- WS-039 (a): ProtocolRackSource contra el motor real en proceso (puertos y carpeta de datos propios, sin ventanas
# ni dispositivos de audio) y la proyección del documento de estado sin red ---
add_executable(backlinedsp-protocol-source-tests StateProjectionTests.cpp ProtocolRackSourceTests.cpp
    ProtocolLibraryTests.cpp ChainProtocolTests.cpp IoProtocolTests.cpp PairingProtocolTests.cpp
    Ws060aProtocolTests.cpp Ws060aProjectionTests.cpp SettingsProjectionTests.cpp Ws061ProtocolTests.cpp
    Ws050bProtocolTests.cpp Ws051bProtocolTests.cpp Ws054bTests.cpp Ws334fTests.cpp Ws334lTests.cpp) # WS-061: SettingsProjectionTests y Ws061ProtocolTests # PairingProtocolTests: WS-037 (b) # IoProtocolTests: WS-034 (b) # ChainProtocolTests: WS-044 (b) # ProtocolLibraryTests: WS-039 (c), con el hijo de prueba del escáner (WS-013)
target_link_libraries(backlinedsp-protocol-source-tests PRIVATE backlinedsp-protocol-source nlohmann_json::nlohmann_json
    Catch2::Catch2WithMain)
target_include_directories(backlinedsp-protocol-source-tests PRIVATE "${PROJECT_SOURCE_DIR}/core/tests/protocol")
target_compile_definitions(backlinedsp-protocol-source-tests PRIVATE
    "BACKLINEDSP_UI_FIXTURES_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/fixtures\"") # WS-060 (a): estado del motor simulado
target_compile_definitions(backlinedsp-protocol-source-tests PRIVATE
    "BACKLINEDSP_TEST_FIXTURES_DIR=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures\""
    WS_FAKE_WORKER_EXE="$<TARGET_FILE:backlinedsp-scan-fake-worker>")
add_dependencies(backlinedsp-protocol-source-tests backlinedsp-scan-fake-worker)
if(MSVC)
    target_compile_options(backlinedsp-protocol-source-tests PRIVATE /W4 /permissive- /utf-8)
endif()
catch_discover_tests(backlinedsp-protocol-source-tests)
# --- fin WS-039 (a) ---

# --- WS-039 (b): AppShell (lógica, widgets sobre MockEngine, y la shell sobre el motor real en proceso) y sus capturas
# sin ventana (no es un test: se lanza a mano) ---
add_executable(backlinedsp-appshell-tests AppShellTests.cpp AppShellCloseTests.cpp
    ChainRealTests.cpp KeyboardTests.cpp PairingWidgetTests.cpp SettingsWidgetTests.cpp
    Ws032bRealTests.cpp Ws050bWidgetTests.cpp Ws051bWidgetTests.cpp Ws085WidgetTests.cpp Ws110Tests.cpp
    Ws249bTests.cpp Ws278AppRootTests.cpp Ws286Captures.cpp Ws295AppRootTests.cpp Ws324Tests.cpp Ws344Tests.cpp Ws344RealTests.cpp) # Ws344Tests: WS-344 (selector de idioma) # Ws324Tests: WS-324 # Ws286Captures: WS-286 (capturas de la web, sólo con WS_286_OUT) # Ws278AppRootTests: WS-278 # Ws032bRealTests: WS-032 (b), editor real del motor (ventanas fuera del escritorio, con guarda) # SettingsWidgetTests: WS-061 # KeyboardTests: WS-059 # PairingWidgetTests: WS-037 (b)
# # AppShellCloseTests: WS-039 (c) # ChainRealTests: WS-044 (b)
target_link_libraries(backlinedsp-appshell-tests PRIVATE backlinedsp-ui nlohmann_json::nlohmann_json Catch2::Catch2WithMain)
target_include_directories(backlinedsp-appshell-tests PRIVATE "${PROJECT_SOURCE_DIR}/core/tests/protocol"
    "${PROJECT_SOURCE_DIR}/core/tests/plugins/clap") # WindowTestGate.h (WS-032 b)
target_compile_definitions(backlinedsp-appshell-tests PRIVATE
    "BACKLINEDSP_TEST_FIXTURES_DIR=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures\""
    WS_FAKE_WORKER_EXE="$<TARGET_FILE:backlinedsp-scan-fake-worker>"
    WS110_ENV_ECHO_EXE="$<TARGET_FILE:backlinedsp-env-echo>") # WS-110
add_dependencies(backlinedsp-appshell-tests backlinedsp-scan-fake-worker backlinedsp-env-echo)
if(MSVC)
    target_compile_options(backlinedsp-appshell-tests PRIVATE /W4 /permissive- /utf-8)
endif()
catch_discover_tests(backlinedsp-appshell-tests)

add_executable(backlinedsp-appshell-capture AppShellCapture.cpp)
target_link_libraries(backlinedsp-appshell-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-appshell-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-appshell-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-039 (b) ---

# --- WS-039 (c): capturas de la barra superior en SHOW, del cierre con confirmación y de la biblioteca real (sin ventana;
# no es un test: se lanza a mano) ---
add_executable(backlinedsp-appshell-c-capture AppShellCloseCapture.cpp)
target_link_libraries(backlinedsp-appshell-c-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-appshell-c-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\""
    WS_FAKE_WORKER_EXE="$<TARGET_FILE:backlinedsp-scan-fake-worker>")
add_dependencies(backlinedsp-appshell-c-capture backlinedsp-scan-fake-worker)
if(MSVC)
    target_compile_options(backlinedsp-appshell-c-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-039 (c) ---

# --- WS-044 (b): capturas de la vista Cadena sobre el motor real en proceso (sin ventana; no es un test: se lanza a mano) ---
add_executable(backlinedsp-chain-real-capture ChainRealCapture.cpp)
target_link_libraries(backlinedsp-chain-real-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-chain-real-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\""
    "BACKLINEDSP_UI_FIXTURES_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/fixtures\"" # WS-060 (a)
    WS_FAKE_WORKER_EXE="$<TARGET_FILE:backlinedsp-scan-fake-worker>")
add_dependencies(backlinedsp-chain-real-capture backlinedsp-scan-fake-worker)
if(MSVC)
    target_compile_options(backlinedsp-chain-real-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-044 (b) ---


# --- WS-059: capturas de la paleta de comandos, del botón de la barra y de la barra del plugin (sin ventana; no es un
# test: se lanza a mano) ---
add_executable(backlinedsp-keyboard-capture KeyboardCapture.cpp)
target_link_libraries(backlinedsp-keyboard-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-keyboard-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-keyboard-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-059 ---

# --- WS-037 (b): capturas del panel de emparejamiento de tablets (sin ventana; no es un test: se lanza a mano) ---
add_executable(backlinedsp-pairing-capture PairingCapture.cpp)
target_link_libraries(backlinedsp-pairing-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-pairing-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-pairing-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-037 (b) ---

# --- WS-061: capturas de la pantalla Ajustes (sin ventana; no es un test: se lanza a mano) ---
add_executable(backlinedsp-settings-capture SettingsCapture.cpp)
target_link_libraries(backlinedsp-settings-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-settings-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-settings-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-061 ---

# --- WS-344: capturas de Ajustes › Idioma (sin ventana; no es un test: se lanza a mano) ---
add_executable(backlinedsp-ws344-capture Ws344Capture.cpp)
target_link_libraries(backlinedsp-ws344-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws344-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws344-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-344 ---

# --- WS-085: capturas del Rack y de Ajustes con tres tamaños de texto (sin ventana; no es un test: se lanza a mano) ---
add_executable(backlinedsp-ws085-capture Ws085Capture.cpp)
target_link_libraries(backlinedsp-ws085-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws085-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws085-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-085 ---

# --- WS-048 (b): latencia por plugin, aviso al insertar y presupuesto por canal. Se añaden con target_sources para no tocar las
# listas de arriba. Ws048ProtocolTests carga ws-test.clap (CLAP de prueba del núcleo) en el motor real con audio simulado ---
target_sources(backlinedsp-rack-tests PRIVATE Ws048LogicTests.cpp)
target_sources(backlinedsp-protocol-source-tests PRIVATE Ws048ProjectionTests.cpp Ws048ProtocolTests.cpp)
if(APPLE)
    target_compile_definitions(backlinedsp-protocol-source-tests PRIVATE WS_TEST_CLAP="$<TARGET_BUNDLE_DIR:ws-test-clap>")
else()
    target_compile_definitions(backlinedsp-protocol-source-tests PRIVATE WS_TEST_CLAP="$<TARGET_FILE:ws-test-clap>")
endif()
add_dependencies(backlinedsp-protocol-source-tests ws-test-clap)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws048WidgetTests.cpp)
# Capturas sin ventana (no es un test: se lanza a mano)
add_executable(backlinedsp-ws048-capture Ws048Capture.cpp)
target_link_libraries(backlinedsp-ws048-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws048-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws048-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-048 (b) ---

# --- WS-050 (b): capturas del botón de pánico (sin ventana; no es un test: se lanza a mano) ---
add_executable(backlinedsp-panic-capture PanicCapture.cpp)
target_link_libraries(backlinedsp-panic-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-panic-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-panic-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-050 (b) ---

# --- WS-051 (b): informe de diagnóstico exportable. Las pruebas se añaden con target_sources a los ejecutables de arriba;
# las capturas (sin ventana, no es un test: se lanza a mano) son un ejecutable aparte ---
add_executable(backlinedsp-ws051b-capture Ws051bCapture.cpp)
target_link_libraries(backlinedsp-ws051b-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws051b-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws051b-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-051 (b) ---

# --- WS-087: carpetas de escaneo personalizadas. Se añaden con target_sources para no tocar las listas de arriba.
# Ws087ProtocolTests copia ws-test.clap a una carpeta temporal y la usa como carpeta extra (worker falso del escáner) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws087LogicTests.cpp)
target_link_libraries(backlinedsp-rack-tests PRIVATE nlohmann_json::nlohmann_json)
target_sources(backlinedsp-appshell-tests PRIVATE Ws087WidgetTests.cpp)
target_sources(backlinedsp-protocol-source-tests PRIVATE Ws087ProtocolTests.cpp)
# Capturas sin ventana (no es un test: se lanza a mano)
add_executable(backlinedsp-ws087-capture Ws087Capture.cpp)
target_link_libraries(backlinedsp-ws087-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws087-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws087-capture PRIVATE /W4 /permissive- /utf-8)
endif()

# --- WS-090: quitar buses y canales desde la app (lógica, widgets, protocolo contra el motor real con audio simulado) y
# capturas sin ventana (no es un test: se lanza a mano) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws090LogicTests.cpp Ws162LogicTests.cpp Ws200Tests.cpp) # Ws162LogicTests: WS-162; Ws200Tests: WS-200 (palabras de mesa y puertos de la Cadena)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws090WidgetTests.cpp)
target_sources(backlinedsp-protocol-source-tests PRIVATE Ws090ProtocolTests.cpp)
add_executable(backlinedsp-ws090-capture Ws090Capture.cpp)
target_link_libraries(backlinedsp-ws090-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws090-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-090 ---

# --- WS-072: capturas de la galeria v2 sin ventana y medida de la carga de fuentes (no es un test: se lanza a mano) ---
add_executable(backlinedsp-gallery-capture Ws072Capture.cpp)
target_link_libraries(backlinedsp-gallery-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-gallery-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-072 ---
# --- WS-074: capturas de la pantalla de plugin con pines "Clave" sin ventana (no es un test: se lanza a mano) ---
add_executable(backlinedsp-keyparams-capture Ws074Capture.cpp)
target_link_libraries(backlinedsp-keyparams-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-keyparams-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-keyparams-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-074 ---

# --- WS-081: Snapshots v2 (que cambiara, cambios desde el recall, vista previa en el Rack). Se añaden con target_sources
# para no tocar las listas de arriba; capturas sin ventana (no es un test: se lanza a mano) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws081LogicTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws081WidgetTests.cpp)
target_sources(backlinedsp-protocol-source-tests PRIVATE Ws081ProtocolTests.cpp)
add_executable(backlinedsp-ws081-capture Ws081Capture.cpp)
target_link_libraries(backlinedsp-ws081-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws081-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws081-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-081 ---

# --- WS-073: tarjeta de plugin y mini-panel sobre datos reales. Lógica pura (Ws073Tests), widgets sobre MockEngine
# (Ws073WidgetTests), proyección del documento (Ws073ProjectionTests) y, contra el motor real en proceso con pantalla
# virtual, Ws073RealTests. Las capturas (sin ventana; no es un test: se lanza a mano)
# son un ejecutable aparte ---
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws073WidgetTests.cpp)
target_sources(backlinedsp-protocol-source-tests PRIVATE Ws073ProjectionTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws073RealTests.cpp)
# --- fin WS-073 ---

# --- WS-075: medida de CPU del Rack sin ventana, comparable entre versiones (no es un test: se lanza a mano) ---
add_executable(backlinedsp-rack-measure RackMeasure.cpp)
target_link_libraries(backlinedsp-rack-measure PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-rack-measure PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-rack-measure PRIVATE /W4 /permissive- /utf-8)
endif()
add_executable(backlinedsp-ws075-capture Ws075Capture.cpp)
target_link_libraries(backlinedsp-ws075-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws075-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws075-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-075 (medida) ---

# --- WS-075: Rack v2. Lógica pura (Ws075Tests), widgets sobre MockEngine (Ws075WidgetTests) y, contra el motor real en
# proceso con audio simulado, Ws075RealTests ---
target_sources(backlinedsp-rack-tests PRIVATE Ws075Tests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws075WidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws075RealTests.cpp)
# --- fin WS-075 ---

# --- WS-080: Cadena v2 (nodos con identidad, puertos con zona grande, dos toques, pellizco, medidores y miniaturas por
# nodo). Lógica pura (Ws080LogicTests), widgets sobre MockEngine (Ws080WidgetTests) y, contra el motor real en proceso con
# audio simulado, Ws080RealTests. Las capturas (sin ventana; no es un test: se lanza a mano) son un ejecutable aparte ---
target_sources(backlinedsp-rack-tests PRIVATE Ws080LogicTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws080WidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws080RealTests.cpp)
add_executable(backlinedsp-ws080-capture Ws080Capture.cpp)
target_link_libraries(backlinedsp-ws080-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws080-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-080 ---

# --- WS-076: arrastrar y soltar en el rack. Lógica pura (Ws076Tests), widgets sobre MockEngine (Ws076WidgetTests) y,
# contra el motor real en proceso con audio simulado, Ws076ProtocolTests. Las capturas (sin ventana; no es un test: se
# lanza a mano) son un ejecutable aparte ---
target_sources(backlinedsp-rack-tests PRIVATE Ws076Tests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws076WidgetTests.cpp Ws105WidgetTests.cpp)
target_sources(backlinedsp-protocol-source-tests PRIVATE Ws076ProtocolTests.cpp)
add_executable(backlinedsp-ws076-capture Ws076Capture.cpp)
target_link_libraries(backlinedsp-ws076-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws076-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws076-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-076 ---

# --- WS-079: pantalla de plugin v2 (Clave en tarjetas, grupos plegables con busqueda, A/B, escuchar sin plugin).
# Logica pura (Ws079Tests), widgets sobre MockEngine (Ws079WidgetTests) y, contra el motor real en proceso con audio
# simulado, Ws079RealTests. Las capturas (sin ventana; no es un test: se lanza a mano) son un ejecutable aparte ---
target_sources(backlinedsp-rack-tests PRIVATE Ws079Tests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws079WidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws079RealTests.cpp)
add_executable(backlinedsp-ws079-capture Ws079Capture.cpp)
target_link_libraries(backlinedsp-ws079-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws079-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws079-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-079 ---

# --- WS-091: barras superior e inferior v2, barra de la pantalla de plugin y avisos flotantes. Logica pura (Ws091Tests:
# reparto de las barras y cola de avisos) y widgets sobre MockEngine (Ws091WidgetTests). Las capturas (sin ventana; no es
# un test: se lanza a mano) son un ejecutable aparte ---
target_sources(backlinedsp-rack-tests PRIVATE Ws091Tests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws091WidgetTests.cpp)
add_executable(backlinedsp-ws091-capture Ws091Capture.cpp)
target_link_libraries(backlinedsp-ws091-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws091-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws091-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-091 ---

# --- WS-092: editor nativo por defecto en la pantalla de plugin (hueco, sin marco, siguiendo a la ventana). Logica pura
# (Ws092Tests), widgets sobre MockEngine con un doble del orden Z (Ws092WidgetTests) y, contra el motor real en proceso
# con pantalla virtual, Ws092RealTests. Las capturas (sin ventana; no es un test: se lanza a mano) son un ejecutable aparte ---
target_sources(backlinedsp-rack-tests PRIVATE Ws092Tests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws092WidgetTests.cpp)
# WS-242: avisos del sistema de EditorWindowSync (macOS) en la pantalla de plugin; widgets sin ventana con un doble
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws242WidgetTests.cpp)
# WS-243: regresión del fallo de memoria de WS-242 con avisos reales del sistema (macOS, Objective-C++ sin la PCH)
if(APPLE)
    target_sources(backlinedsp-ui-widget-tests PRIVATE Ws243EditorWindowSyncMacTests.mm)
    set_source_files_properties(Ws243EditorWindowSyncMacTests.mm PROPERTIES
        COMPILE_OPTIONS "-fobjc-arc" SKIP_PRECOMPILE_HEADERS ON)
endif()
target_sources(backlinedsp-appshell-tests PRIVATE Ws092RealTests.cpp)
add_executable(backlinedsp-ws092-capture Ws092Capture.cpp)
target_link_libraries(backlinedsp-ws092-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws092-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws092-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-092 ---

# --- WS-078: biblioteca como cajon lateral. Logica pura (Ws078Tests: ancho, filtros, decisiones de soltar), widgets sobre
# MockEngine (Ws078WidgetTests: cajon, tarjetas, vista previa, arrastre por la API de destino de JUCE, auditoria de
# solapes) y, contra el motor real en proceso con audio simulado, Ws078RealTests. Las capturas (sin ventana; no es un
# test: se lanza a mano) son un ejecutable aparte ---
target_sources(backlinedsp-rack-tests PRIVATE Ws078Tests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws078WidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws078RealTests.cpp)
# --- fin WS-078 ---

# --- WS-078 (capturas) ---
add_executable(backlinedsp-ws078-capture Ws078Capture.cpp)
target_link_libraries(backlinedsp-ws078-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws078-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws078-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-078 (capturas) ---

# --- WS-093: miniaturas del catalogo en la biblioteca con el motor real y ajuste "Reducir movimiento". Logica pura
# (Ws093Tests: preferencia), proyeccion del catalogo (Ws093ProjectionTests), widgets sobre MockEngine con un envoltorio
# que cuenta peticiones (Ws093WidgetTests) y, contra el motor real en proceso con audio simulado y un JPEG de catalogo en
# disco, Ws093RealTests. Las capturas (sin ventana; no es un test: se lanza a mano)
# son un ejecutable aparte ---
target_sources(backlinedsp-rack-tests PRIVATE Ws093Tests.cpp)
target_sources(backlinedsp-protocol-source-tests PRIVATE Ws093ProjectionTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws093WidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws093RealTests.cpp)
add_executable(backlinedsp-ws093-capture Ws093Capture.cpp)
target_link_libraries(backlinedsp-ws093-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws093-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\""
    WS_FAKE_WORKER_EXE="$<TARGET_FILE:backlinedsp-scan-fake-worker>")
add_dependencies(backlinedsp-ws093-capture backlinedsp-scan-fake-worker)
if(MSVC)
    target_compile_options(backlinedsp-ws093-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-093 ---

# --- WS-096: interruptores en la heuristica de claves (logica pura y proyeccion de flags) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws096LogicTests.cpp)
target_sources(backlinedsp-protocol-source-tests PRIVATE Ws096ProjectionTests.cpp)
# --- fin WS-096 ---

# --- WS-227: se retira la vista Directo. Logica pura (Ws227Tests: cinco modos, teclas 1 a 5, paleta, ayudas y preferencias
# antiguas) y widgets sobre MockEngine (Ws227WidgetTests: franja con cinco botones, acciones y arranque en el Rack).
# La captura (sin ventana; no es un test: se lanza a mano) es un ejecutable aparte ---
target_sources(backlinedsp-rack-tests PRIVATE Ws227Tests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws227WidgetTests.cpp)
add_executable(backlinedsp-ws227-capture Ws227Capture.cpp)
target_link_libraries(backlinedsp-ws227-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws227-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws227-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-227 ---

# --- WS-083: colecciones de plugins, plantillas de canal y copiar la cadena de un canal. Logica pura y motor simulado
# (Ws083LogicTests), widgets sobre MockEngine (Ws083WidgetTests) y, contra el motor real en proceso con audio simulado
# (plugin de prueba con estado), Ws083RealTests. Las capturas (sin ventana; no es un test: se lanza a mano) son un ejecutable aparte ---
target_sources(backlinedsp-rack-tests PRIVATE Ws083LogicTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws083WidgetTests.cpp Ws083RealTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws308WidgetTests.cpp) # WS-308: ramas de error de las plantillas y de Copiar cadena a…
add_executable(backlinedsp-ws083-capture Ws083Capture.cpp)
target_link_libraries(backlinedsp-ws083-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws083-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-083 ---

# --- WS-097: coste del repintado del Rack (cache de iconos, desglose por componente y regresion de tiempo). El
# desglose lo comparte `backlinedsp-rack-measure --profile` (RackProfile.h). ---
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws097Tests.cpp)
# --- fin WS-097 ---

# --- WS-103: tecla de disparo y color del snapshot desde la pantalla de Snapshots. Lógica pura (Ws103LogicTests),
# widgets sobre MockEngine (Ws103WidgetTests) y, contra el motor real en proceso con audio simulado, Ws103RealTests. Las
# capturas (sin ventana; no es un test: se lanza a mano) son un ejecutable aparte ---
target_sources(backlinedsp-rack-tests PRIVATE Ws103LogicTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws103WidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws103RealTests.cpp)
add_executable(backlinedsp-ws103-capture Ws103Capture.cpp)
target_link_libraries(backlinedsp-ws103-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws103-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws103-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-103 ---

# --- WS-113: panel de edición v3 (carátula como vista, pestañas de la cadena, ventanas flotantes que persisten, el editor
# cabe, menos pasos). Lógica pura (Ws113Tests), widgets sobre MockEngine (Ws113WidgetTests) y, contra el motor real en
# proceso con pantalla virtual, Ws113RealTests (plugins de prueba siempre; TDR Nova y Supermassive con WS_PLUGIN_TESTS=1, WS-255).
# Las capturas (sin ventana; no es un test: se lanza a mano) son un ejecutable
# aparte ---
target_sources(backlinedsp-rack-tests PRIVATE Ws113Tests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws113WidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws113RealTests.cpp)
# El caso con plugins reales (WS_PLUGIN_TESTS=1) escanea con el hijo real `backlinedsp-free --scan-worker`; sin
# add_dependencies (como en core/tests): el build completo de tools/build.sh lo compila.
target_compile_definitions(backlinedsp-appshell-tests PRIVATE WS_SCAN_WORKER_APP="$<TARGET_FILE:backlinedsp-free>")
add_executable(backlinedsp-ws113-capture Ws113Capture.cpp)
target_link_libraries(backlinedsp-ws113-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws113-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws113-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-113 ---

# --- WS-116 (b): temas seleccionables. Logica pura (Ws116Tests: tokens, contraste por tema, prefs, colores de sesion),
# widgets (Ws116WidgetTests: Ajustes, cambio en caliente, acabado, galeria) y, con el motor real en proceso y pantalla
# virtual, Ws116RealTests (plugin de prueba siempre; Supermassive con WS_PLUGIN_TESTS=1, WS-255). Las capturas (sin ventana;
# no es un test: se lanza a mano) son un ejecutable aparte ---
target_sources(backlinedsp-appshell-tests PRIVATE Ws116RealTests.cpp)
add_executable(backlinedsp-ws116-capture Ws116Capture.cpp)
target_link_libraries(backlinedsp-ws116-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws116-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws116-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-116 (b) ---

# --- WS-114 (b): navegacion por modos (ModeNav, teclas 1 a 6, SHOW por contenido) y paridad de la politica de SHOW con
# la lista comun core/tests/fixtures/show-policy-parity.json. Logica pura (Ws114Tests), widgets sobre MockEngine
# (Ws114WidgetTests) y, con el motor real en proceso, Ws114RealTests. Las capturas (sin ventana; no es un test: se lanza a
# mano) son un ejecutable aparte ---
target_sources(backlinedsp-rack-tests PRIVATE Ws114Tests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws114WidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws114ShellTests.cpp Ws227ShellTests.cpp Ws114RealTests.cpp)
target_compile_definitions(backlinedsp-rack-tests PRIVATE
    "BACKLINEDSP_PARITY_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/show-policy-parity.json\"")
target_link_libraries(backlinedsp-rack-tests PRIVATE nlohmann_json::nlohmann_json)
add_executable(backlinedsp-ws114-capture Ws114Capture.cpp)
target_link_libraries(backlinedsp-ws114-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws114-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws114-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-114 (b) ---

# --- WS-114 (d): modo Mapping (la tabla unica de lo que dispara cosas). Logica pura (Ws114dTests: filas, filtro, cabecera,
# ordenes por edicion, columnas, borrador de «Anadir asignacion»), widgets sobre MockEngine (Ws114dWidgetTests), la app
# completa (Ws114dShellTests) y, contra el motor real en proceso, Ws114dProtocolTests. ---
target_sources(backlinedsp-rack-tests PRIVATE Ws114dTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws114dWidgetTests.cpp Ws114dAddWidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws114dShellTests.cpp Ws114dRealTests.cpp Ws114dRealPluginTests.cpp)
target_sources(backlinedsp-protocol-source-tests PRIVATE Ws114dProjectionTests.cpp Ws114dProtocolTests.cpp)
add_executable(backlinedsp-ws114d-capture Ws114dCapture.cpp)
target_link_libraries(backlinedsp-ws114d-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws114d-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws114d-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-114 (d) ---

# --- WS-140: formato unico de numeros (dB, Hz, ms, %) y convencion Ent/Sal. Logica pura. ---
target_sources(backlinedsp-rack-tests PRIVATE Ws140Tests.cpp)
target_compile_definitions(backlinedsp-rack-tests PRIVATE "BACKLINEDSP_UI_SOURCES_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/..\"")
# --- fin WS-140 ---

# --- WS-114 (c): modo Canales (lista de canales y buses con su ficha, y la subpestana Dispositivo que absorbe la pantalla
# I/O). Logica pura (Ws114cTests: filas, textos del patch, color, nombre, trim, orden, limites, SHOW y ordenes por
# edicion), widgets sobre MockEngine (Ws114cWidgetTests), la app completa (Ws114cShellTests) y, contra el motor real en
# proceso con audio simulado, Ws114cProtocolTests. Las capturas (sin ventana) son un ejecutable aparte. ---
target_sources(backlinedsp-rack-tests PRIVATE Ws114cTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws114cWidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws114cShellTests.cpp Ws114cRealTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws140RealTests.cpp) # WS-140: demostración con el motor real
target_sources(backlinedsp-protocol-source-tests PRIVATE Ws114cProtocolTests.cpp)
add_executable(backlinedsp-ws114c-capture Ws114cCapture.cpp)
target_link_libraries(backlinedsp-ws114c-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws114c-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws114c-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-114 (c) ---

# --- WS-123 (parte UI): ventana del editor como owned de la app y mitigacion «soltar y recuperar». Logica pura
# (Ws123UiLogicTests), widgets sobre MockEngine con dobles de OwnedWindows y del orden Z (Ws123UiWidgetTests) y, contra el
# motor real en proceso con pantalla virtual, Ws123UiRealTests ([ws123][ui][real]). ---
target_sources(backlinedsp-rack-tests PRIVATE Ws123UiLogicTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws123UiWidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws123UiRealTests.cpp Ws123UiDemo.cpp)
target_sources(backlinedsp-protocol-source-tests PRIVATE Ws123UiProtocolTests.cpp)
# --- fin WS-123 (parte UI) ---

# --- WS-124: que es cada nodo de la Cadena (ChainNodeHelp) y auditoria de las capas sobre el editor nativo
# (EditorLayers). Logica pura (Ws124LogicTests), widgets sobre MockEngine (Ws124WidgetTests: la
# Cadena; Ws124ShellTests: una prueba por fila de la matriz con la app completa) y, con el motor real en proceso y
# pantalla virtual, Ws124RealTests (4 casos). Las capturas (sin ventana; no es un test: se lanza a mano) son un ejecutable aparte ---
target_sources(backlinedsp-rack-tests PRIVATE Ws124LogicTests.cpp)
target_compile_definitions(backlinedsp-rack-tests PRIVATE
    "BACKLINEDSP_DOCS_MANUAL_CHAINS=\"${PROJECT_SOURCE_DIR}/docs/manual/03-plugins-y-cadenas.md\"")
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws124WidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws124ShellTests.cpp Ws124RealTests.cpp)
add_executable(backlinedsp-ws124-capture Ws124Capture.cpp)
target_link_libraries(backlinedsp-ws124-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws124-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws124-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# Las pruebas [finding] de Ws124ShellTests quedaron invertidas a casos normales en WS-128 (la matriz esta 21/21).
# --- fin WS-124 ---

# --- WS-128: ninguna capa queda debajo del editor nativo. Logica pura (Ws128LogicTests: rectangulos), la app completa
# sobre MockEngine (Ws128ShellTests: capas sobre flotantes y avisos fuera del hueco) y, con el motor real en proceso y
# pantalla virtual, Ws128RealTests (apoyo compartido con WS-124 en Ws124RealSupport.h). ---
target_sources(backlinedsp-rack-tests PRIVATE Ws128LogicTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws128ShellTests.cpp Ws128RealTests.cpp)
# WS-131: vigilancia de primer plano en las pruebas reales; Ws131ForegroundTests (oculta) prueba que un robo hace fallar.
target_sources(backlinedsp-appshell-tests PRIVATE Ws131ForegroundTests.cpp)
# --- fin WS-128 ---

# --- WS-143: reparto vertical del Rack y tarjeta vacia de Directo. Capturas y geometria sin ventana (no es un test: se
# lanza a mano); logica pura en Ws143Tests y widgets sobre MockEngine en
# Ws143WidgetTests. ---
target_sources(backlinedsp-rack-tests PRIVATE Ws143Tests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws143WidgetTests.cpp)
# --- WS-146: Rack Tactil en una fila / con desplazamiento horizontal; pozo de salida alineado. ---
target_sources(backlinedsp-rack-tests PRIVATE Ws146Tests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws146WidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws146RealTests.cpp) # WS-146: demostración con el motor real
add_executable(backlinedsp-ws146-capture Ws146Capture.cpp)
target_link_libraries(backlinedsp-ws146-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws146-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws146-capture PRIVATE /W4 /permissive- /utf-8)
endif()
add_executable(backlinedsp-ws143-capture Ws143Capture.cpp)
target_link_libraries(backlinedsp-ws143-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws143-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws143-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-143 ---

# --- WS-139: fila unica del panel de edicion (planPanelBar). Logica pura en Ws139Tests; widgets en Ws139WidgetTests. ---
target_sources(backlinedsp-rack-tests PRIVATE Ws139Tests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws139WidgetTests.cpp)
add_executable(backlinedsp-ws139-capture Ws139Capture.cpp)
target_link_libraries(backlinedsp-ws139-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws139-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws139-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-139 ---

# --- WS-141: ambar para todo lo activo (el azul sólo es foco de teclado) y monoespaciada sólo en números. Capturas sin
# ventana de las pantallas de la capa antigua (no es un test: se lanza a mano) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws141Tests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws141WidgetTests.cpp)
add_executable(backlinedsp-ws141-capture Ws141Capture.cpp)
target_link_libraries(backlinedsp-ws141-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws141-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws141-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-141 ---

# --- WS-144: densidad de Mapping y Canales (patch por menu desplegable, tabla mas arriba, lista de parametros alineada).
# Los tests van en Ws114cTests / Ws114cWidgetTests / Ws114dWidgetTests / Ws114dAddWidgetTests; las capturas y medidas (sin
# ventana; no es un test: se lanza a mano) son un ejecutable aparte ---
add_executable(backlinedsp-ws144-capture Ws144Capture.cpp)
target_link_libraries(backlinedsp-ws144-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws144-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws144-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-144 ---

# --- WS-142: vista Cadena con el lenguaje visual v3 (una sola banda, IconButton, titulo «Canal N · nombre», inspector
# en fuente de interfaz, barra de desplazamiento con color del tema). Logica y fuentes (Ws142Tests), widgets sobre
# MockEngine (Ws142WidgetTests), demostracion con el motor real (Ws142RealTests) y capturas sin ventana aparte. ---
target_sources(backlinedsp-rack-tests PRIVATE Ws142Tests.cpp)
target_compile_definitions(backlinedsp-rack-tests PRIVATE "BACKLINEDSP_UI_SOURCES_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/..\"")
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws142WidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws142RealTests.cpp)
add_executable(backlinedsp-ws142-capture Ws142Capture.cpp)
target_link_libraries(backlinedsp-ws142-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws142-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-142 ---

# --- WS-145: «cue» en los textos visibles (test que recorre las cadenas de core/ui, y sesion antigua con sus nombres) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws145Tests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws145RealTests.cpp)
target_compile_definitions(backlinedsp-rack-tests PRIVATE "BACKLINEDSP_UI_SOURCES_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/..\"")
# --- fin WS-145 ---

add_executable(backlinedsp-ws145-capture Ws145Capture.cpp)
target_link_libraries(backlinedsp-ws145-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws145-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws145-capture PRIVATE /W4 /permissive- /utf-8)
endif()

# --- WS-138: cabecera precompilada compartida para todos los tests y capturas de esta carpeta (ver
# cmake/BacklineDSPTestPch.cmake; -DBACKLINEDSP_TEST_PCH=OFF la desactiva). Los que enlazan backlinedsp-ui (widgets, shell,
# capturas) reutilizan la PCH con JUCE; los de lógica pura y protocolo, la básica. ---
get_directory_property(_ws_ui_test_targets BUILDSYSTEM_TARGETS)
foreach(_t IN LISTS _ws_ui_test_targets)
    get_target_property(_type ${_t} TYPE)
    if(NOT _type STREQUAL "EXECUTABLE")
        continue()
    endif()
    get_target_property(_libs ${_t} LINK_LIBRARIES)
    if("backlinedsp-ui" IN_LIST _libs)
        backlinedsp_test_pch(${_t} ui)
    else()
        backlinedsp_test_pch(${_t} basic)
    endif()
endforeach()
# --- fin WS-138 ---

# --- WS-154: ayuda emergente y modo ayuda («?»). Lógica pura de la burbuja (Ws154Tests) y widgets sin ventana sobre
# MockEngine, con el test de cobertura de ayuda de todos los modos (Ws154WidgetTests) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws154Tests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws154WidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws154ShellTests.cpp) # Esc sale del modo ayuda desde la ventana principal
add_executable(backlinedsp-ws154-capture Ws154Capture.cpp)
target_link_libraries(backlinedsp-ws154-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws154-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws154-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-154 ---

# --- WS-160: ayuda en las capas de la ventana principal (Ajustes, paleta, emparejado, cierre, franja de conexión) y despacho
# del toque a PANICO. Los tests viven en Ws154WidgetTests.cpp (backlinedsp-ui-widget-tests, sin ventanas); capturas offscreen
# con backlinedsp-ws160-capture ---
add_executable(backlinedsp-ws160-capture Ws160Capture.cpp)
target_link_libraries(backlinedsp-ws160-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws160-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws160-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-160 ---

# --- WS-194: la ayuda flotante sólo sale con el modo «?»; en la Cadena explica el nodo o el cable señalado. Los tests viven
# en Ws154WidgetTests.cpp (backlinedsp-ui-widget-tests, sin ventanas); capturas offscreen con backlinedsp-ws194-capture ---
add_executable(backlinedsp-ws194-capture Ws194Capture.cpp)
target_link_libraries(backlinedsp-ws194-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws194-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws194-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-194 ---

# --- WS-200: base común de claridad de la Cadena (palabras de mesa, puertos a la vista). Tests en Ws200Tests.cpp
# (backlinedsp-rack-tests) y Ws090WidgetTests.cpp; capturas offscreen con backlinedsp-ws200-capture ---
add_executable(backlinedsp-ws200-capture Ws200Capture.cpp)
target_link_libraries(backlinedsp-ws200-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws200-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws200-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-200 ---

# --- WS-155: ojo «ver en ventana flotante» en el Rack y la Cadena. Lógica pura (Ws155Tests) y widgets sin ventana sobre
# MockEngine (Ws155WidgetTests); capturas offscreen con backlinedsp-ws155-capture ---
target_sources(backlinedsp-rack-tests PRIVATE Ws155Tests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws155WidgetTests.cpp)
add_executable(backlinedsp-ws155-capture Ws155Capture.cpp)
target_link_libraries(backlinedsp-ws155-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws155-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws155-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-155 ---

# --- WS-153 (fase c): interfaz de los cortes de audio. Lógica pura (Ws153UiTests, con la lista común de consejos que lee
# también el remoto), widgets sin ventana sobre MockEngine (Ws153UiWidgetTests), proyección y protocolo sobre el motor real
# con audio simulado (Ws153cProjectionTests); capturas offscreen con backlinedsp-ws153c-capture ---
target_sources(backlinedsp-rack-tests PRIVATE Ws153UiTests.cpp)
target_compile_definitions(backlinedsp-rack-tests PRIVATE
    "BACKLINEDSP_CUTS_PARITY_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/ws153-cuts-advice-parity.json\"")
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws153UiWidgetTests.cpp Ws153ShellTests.cpp) # Ws153ShellTests: la ventana (AppShell) offscreen
target_sources(backlinedsp-protocol-source-tests PRIVATE Ws153cProjectionTests.cpp Ws153cDemoTests.cpp)
add_executable(backlinedsp-ws153c-capture Ws153cCapture.cpp)
target_link_libraries(backlinedsp-ws153c-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws153c-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws153c-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-153 (fase c) ---

# --- WS-159 (fase b): lectura de la respuesta de `system.processes` (Ws159bProjectionTests: la MEDIDA se queda en core).
# WS-261: la presentación de «Procesos» (lógica pura, widgets, capturas) pasó a la edición de pago (tests de esa edición) ---
target_sources(backlinedsp-protocol-source-tests PRIVATE Ws159bProjectionTests.cpp)
# --- fin WS-159 (fase b) ---

# --- WS-261 (parte c de WS-190): lo que la Free ya no tiene al llevarse «Procesos» a la Pro. Lógica pura y escaneo de
# fuentes (Ws261LogicTests: ni la presentación de «Procesos» ni la línea sobre la Pro están en core/ui) y widgets sin
# ventana (Ws261WidgetTests: panel sin pestaña ni frase, paleta sin entrada, ayuda sin `procesos.*`, hueco de Ajustes) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws261LogicTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws261WidgetTests.cpp)
# --- fin WS-261 ---

# --- WS-179 (b): «PÁNICO funciona siempre» en el escritorio. Lógica pura y pruebas estructurales (Ws179bTests, escanea las
# fuentes: ningún TextEditor crudo ni menú sin la guarda de PÁNICO) y widgets sin ventana sobre MockEngine
# (Ws179bWidgetTests: despacho de Ctrl+Espacio con cada campo de texto, flotantes sobre la barra, menús) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws179bTests.cpp)
# WS-180 (a): tokens de la dirección A «Consola» (contraste AA, estado por luminancia, escala tipográfica)
target_sources(backlinedsp-rack-tests PRIVATE Ws180aTests.cpp)
# WS-180 (c): tira de canal, fader con escala real y medidores por segmentos (lógica pura y widgets sin ventana)
target_sources(backlinedsp-rack-tests PRIVATE Ws180cTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws180cWidgetTests.cpp)
# WS-180 (b): módulo de plugin de la dirección A (reparto de celdas, estado -> aspecto, familia -> miniatura de trazo)
target_sources(backlinedsp-rack-tests PRIVATE Ws180bTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws180bWidgetTests.cpp)
add_executable(backlinedsp-ws180b-capture Ws180bCapture.cpp)
target_link_libraries(backlinedsp-ws180b-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws180b-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws180b-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# WS-180 (e): el resto de vistas y el remoto con el lenguaje «Consola» (contraste, tema por defecto, prueba estructural de
# colores y radios literales; widgets sin ventana sobre MockEngine, en el ejecutable de AppShell)
target_sources(backlinedsp-rack-tests PRIVATE Ws180eTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws180eWidgetTests.cpp)
add_executable(backlinedsp-ws180e-capture Ws180eCapture.cpp) # capturas de ConfirmButton armado/enganchado (no es un test)
target_link_libraries(backlinedsp-ws180e-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws180e-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# WS-180 (d): vista Cadena «Consola» (nodos con el módulo, puertos redondos y cables curvos). Lógica pura (Ws180dTests) y
# widgets sin ventana (Ws180dWidgetTests); las capturas (no es un test: se lanza a mano) son un ejecutable aparte
target_sources(backlinedsp-rack-tests PRIVATE Ws180dTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws180dWidgetTests.cpp)
add_executable(backlinedsp-ws180d-capture Ws180dCapture.cpp)
target_link_libraries(backlinedsp-ws180d-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws180d-capture PRIVATE WS180D_AFTER=1)
if(MSVC)
    target_compile_options(backlinedsp-ws180d-capture PRIVATE /W4 /permissive- /utf-8)
endif()
target_compile_definitions(backlinedsp-rack-tests PRIVATE "BACKLINEDSP_SOURCE_ROOT=\"${PROJECT_SOURCE_DIR}\"")
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws179bWidgetTests.cpp)
# Capturas sin ventana (no es un test: se lanza a mano)
add_executable(backlinedsp-ws179b-capture Ws179bCapture.cpp)
target_link_libraries(backlinedsp-ws179b-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws179b-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws179b-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-179 (b) ---

# --- WS-196: un canal cuyo patch apunta a una entrada o salida que el dispositivo no tiene (cierre de la beta.12). Lógica
# pura con el reproductor determinista del menú de patch (Ws196Tests) y la app completa sin ventana sobre MockEngine y
# sobre el motor real en proceso con audio simulado 2x2 (Ws196ShellTests: añadir el tercer canal y tocarlo en todas las
# vistas, re-patchearlo y quitarlo) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws196Tests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws196ShellTests.cpp)
# --- fin WS-196 ---

# --- WS-197: cualquier canal se quita, también el último (AppShell sobre MockEngine y sobre el motor real en proceso) ---
target_sources(backlinedsp-appshell-tests PRIVATE Ws197ShellTests.cpp)
# --- fin WS-197 ---

# --- WS-203: «+ Rama en paralelo» y «+ Plugin detrás» desde el menú del plugin, sin botón «Suma», un plugin nuevo nunca
# queda suelto. Lógica pura y MockEngine (Ws203Tests), widgets sobre el Rack con MockEngine (Ws203WidgetTests) y el motor
# real en proceso (Ws203RealTests); capturas offscreen con backlinedsp-ws203-capture ---
target_sources(backlinedsp-rack-tests PRIVATE Ws203Tests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws203WidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws203RealTests.cpp)
add_executable(backlinedsp-ws203-capture Ws203Capture.cpp)
target_link_libraries(backlinedsp-ws203-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws203-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws203-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-203 ---

# --- WS-204: la key (sidechain) se elige en el plugin que la recibe: «Key desde: 3 Bombo». Lógica pura y MockEngine
# (Ws204Tests), widgets sobre el Rack con MockEngine (Ws204WidgetTests) y el motor real en proceso (Ws204RealTests);
# capturas offscreen con backlinedsp-ws204-capture ---
target_sources(backlinedsp-rack-tests PRIVATE Ws204Tests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws204WidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws204RealTests.cpp)
add_executable(backlinedsp-ws204-capture Ws204Capture.cpp)
target_link_libraries(backlinedsp-ws204-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws204-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-204 ---

# --- WS-205: el pie de cada tira del Rack dice por dónde sale el canal («→ Sal 1-2») y a qué buses manda, y «Va a» lo
# cambia ahí mismo. Lógica pura y MockEngine (Ws205Tests), widgets sobre el Rack con MockEngine (Ws205WidgetTests) y el
# motor real en proceso (Ws205RealTests); capturas offscreen con backlinedsp-ws205-capture ---
target_sources(backlinedsp-rack-tests PRIVATE Ws205Tests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws205WidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws205RealTests.cpp)
add_executable(backlinedsp-ws205-capture Ws205Capture.cpp)
target_link_libraries(backlinedsp-ws205-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws205-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-205 ---

# --- WS-166 (a): «Va a» con grupos (columna de la Cadena, pie del Rack y Canales). Lógica pura y MockEngine
# (Ws166aTests), widgets con MockEngine (Ws166aWidgetTests) y el motor real en proceso (Ws166aRealTests); capturas
# offscreen con backlinedsp-ws166a-capture ---
target_sources(backlinedsp-rack-tests PRIVATE Ws166aTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws166aWidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws166aRealTests.cpp)
add_executable(backlinedsp-ws166a-capture Ws166aCapture.cpp)
target_link_libraries(backlinedsp-ws166a-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws166a-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-166 (a) ---

# --- WS-166 (b): avisos (quitar un grupo, latencia de «Va a») y toma del envío. Lógica pura y MockEngine
# (Ws166bTests), widgets con MockEngine (Ws166bWidgetTests) y el motor real en proceso (Ws166bRealTests); capturas
# offscreen con backlinedsp-ws166b-capture ---
target_sources(backlinedsp-rack-tests PRIVATE Ws166bTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws166bWidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws166bRealTests.cpp)
add_executable(backlinedsp-ws166b-capture Ws166bCapture.cpp)
target_link_libraries(backlinedsp-ws166b-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws166b-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-166 (b) ---

# --- WS-163 (a): la Cadena como una consola: lienzo con lo de dentro del canal (Entrada -> plugins y ramas -> fin de
# canal), la unión como punto ⊕ y la Entrada editable. Lógica pura y MockEngine (Ws163aTests), widgets sobre el Rack con
# MockEngine (Ws163aWidgetTests) y el motor real en proceso (Ws163aRealTests); capturas offscreen con
# backlinedsp-ws163a-capture ---
target_sources(backlinedsp-rack-tests PRIVATE Ws163aTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws163aWidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws163aRealTests.cpp)
add_executable(backlinedsp-ws163a-capture Ws163aCapture.cpp)
target_link_libraries(backlinedsp-ws163a-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws163a-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-163 (a) ---

# --- WS-163 (b): columna «Salida y envíos» de la Cadena. Medida del repintado al mover el fader de un envío
# (backlinedsp-ws163b-measure); lógica (Ws163bTests), widgets (Ws163bWidgetTests), motor real (Ws163bRealTests) y capturas
# offscreen (backlinedsp-ws163b-capture) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws163bTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws163bWidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws163bRealTests.cpp)
add_executable(backlinedsp-ws163b-capture Ws163bCapture.cpp)
target_link_libraries(backlinedsp-ws163b-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws163b-capture PRIVATE /W4 /permissive- /utf-8)
endif()
add_executable(backlinedsp-ws163b-measure Ws163bMeasure.cpp)
target_link_libraries(backlinedsp-ws163b-measure PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws163b-measure PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-163 (b) ---

# --- WS-163 (c): «+ Bus de efecto» y «Recibe de» en la Cadena del bus. Lógica (Ws163cTests), widgets (Ws163cWidgetTests),
# motor real (Ws163cRealTests) y capturas offscreen (backlinedsp-ws163c-capture) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws163cTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws163cWidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws163cRealTests.cpp)
add_executable(backlinedsp-ws163c-capture Ws163cCapture.cpp)
target_link_libraries(backlinedsp-ws163c-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws163c-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-163 (c) ---

# --- WS-210: botón «Miniaturas» de la Cadena: módulo alto con la captura del editor. Lógica pura (Ws210Tests), widgets sobre
# el Rack con MockEngine (Ws210WidgetTests), capturas offscreen (backlinedsp-ws210-capture) y medida del alto del lienzo y
# del coste de refresh (backlinedsp-ws210-measure) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws210Tests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws210WidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws210RealTests.cpp)
add_executable(backlinedsp-ws210-capture Ws210Capture.cpp)
target_link_libraries(backlinedsp-ws210-capture PRIVATE backlinedsp-ui)
add_executable(backlinedsp-ws210-measure Ws210Measure.cpp)
target_link_libraries(backlinedsp-ws210-measure PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws210-capture PRIVATE /W4 /permissive- /utf-8)
    target_compile_options(backlinedsp-ws210-measure PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-210 ---

# --- WS-209 (a): botón de acceso rápido a la pantalla de plugin en la cabecera de la tira del Rack. Lógica pura
# (Ws209Tests), widgets sobre el Rack con MockEngine (Ws209WidgetTests) y capturas offscreen + guion de uso
# (backlinedsp-ws209a-capture) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws209Tests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws209WidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws209RealTests.cpp)
add_executable(backlinedsp-ws209a-capture Ws209aCapture.cpp)
target_link_libraries(backlinedsp-ws209a-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws209a-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-209 (a) ---

# --- WS-209 (b): columna derecha del canal (niveles, fader y mute) en la pantalla de plugin. Lógica pura (Ws209bTests),
# widgets sobre el Rack con MockEngine (Ws209bWidgetTests), motor real en proceso (Ws209bRealTests) y capturas offscreen
# + guion de uso (backlinedsp-ws209b-capture) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws209bTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws209bWidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws209bRealTests.cpp)
add_executable(backlinedsp-ws209b-capture Ws209bCapture.cpp)
target_link_libraries(backlinedsp-ws209b-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws209b-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-209 (b) ---

# --- WS-209 (c): columna izquierda (la cadena en tarjetas) y regla de plegado. Lógica pura (Ws209cTests), widgets sobre
# el Rack con MockEngine (Ws209cWidgetTests), motor real en proceso (Ws209cRealTests) y capturas offscreen + guion de uso
# (backlinedsp-ws209c-capture) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws209cTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws209cWidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws209cRealTests.cpp)
add_executable(backlinedsp-ws209c-capture Ws209cCapture.cpp)
target_link_libraries(backlinedsp-ws209c-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws209c-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-209 (c) ---

# --- WS-211 (c) y WS-214: ganancia de entrada de la cadena del canal. Lógica pura y MockEngine (Ws211cTests, Ws214Tests: anchos,
# plano de la franja y geometría de la Entrada), la fuente y los medidores de etapa contra un servidor de mentira
# (Ws211cProtocolTests), widgets sobre el Rack con MockEngine (Ws214WidgetTests) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws211cTests.cpp Ws214Tests.cpp)
target_sources(backlinedsp-protocol-source-tests PRIVATE Ws211cProtocolTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws214WidgetTests.cpp)
# motor real en proceso con audio simulado (Ws214RealTests) y capturas offscreen + guion de uso (backlinedsp-ws214-capture)
target_sources(backlinedsp-appshell-tests PRIVATE Ws214RealTests.cpp)
add_executable(backlinedsp-ws214-capture Ws214Capture.cpp)
target_link_libraries(backlinedsp-ws214-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws214-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-211 (c) y WS-214 ---

# --- WS-229 (b): ganancia de entrada de -24 a +12 dB. Capturas offscreen del fader de entrada (backlinedsp-ws229b-capture); los
# tests van en Ws211cTests, Ws214WidgetTests y Ws211cProtocolTests ---
add_executable(backlinedsp-ws229b-capture Ws229bCapture.cpp)
target_link_libraries(backlinedsp-ws229b-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws229b-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-229 (b) ---

# --- WS-195 (f): aviso session.foreignDataKept. Motor real en proceso con audio simulado (Ws195fRealTests) y capturas offscreen del
# aviso flotante con el texto de una y de dos frases (backlinedsp-ws195f-capture) ---
target_sources(backlinedsp-appshell-tests PRIVATE Ws195fRealTests.cpp)
add_executable(backlinedsp-ws195f-capture Ws195fCapture.cpp)
target_link_libraries(backlinedsp-ws195f-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws195f-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws195f-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-195 (f) ---

# --- WS-219 (a): columnas de fader de ancho ajustable en la pantalla de plugin. Lógica pura (Ws219aTests: tres tamaños, hueco
# del editor, regla de plegado, planos, preferencia) y widgets sobre el Rack con MockEngine (Ws219aWidgetTests: arrastre del
# borde con el orden real de eventos, doble toque, persistencia, plegado automático) y capturas offscreen
# (backlinedsp-ws219a-capture) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws219aTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws219aWidgetTests.cpp)
add_executable(backlinedsp-ws219a-capture Ws219aCapture.cpp)
target_link_libraries(backlinedsp-ws219a-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws219a-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-219 (a) ---

# --- WS-219 (b3): «Escuchar entrada». Fuente del protocolo contra un servidor de mentira (Ws219b3ProtocolTests), widgets sobre
# el Rack con MockEngine (Ws219b3WidgetTests) y capturas offscreen del botón en reposo y pulsado (backlinedsp-ws219b3-capture) ---
target_sources(backlinedsp-protocol-source-tests PRIVATE Ws219b3ProtocolTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws219b3WidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws219b3RealTests.cpp)
add_executable(backlinedsp-ws219b3-capture Ws219b3Capture.cpp)
target_link_libraries(backlinedsp-ws219b3-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws219b3-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-219 (b3) ---

# --- WS-220 (b): «Escuchar sin plugin» como orden momentánea (`plugin.listenBypass`). Fuente del protocolo contra un servidor
# de mentira (Ws220bProtocolTests), widgets sobre el Rack con MockEngine (Ws220bWidgetTests) y motor real en proceso con
# audio simulado: el plugin deja de procesar y la sesión sigue limpia (Ws220bRealTests) ---
target_sources(backlinedsp-protocol-source-tests PRIVATE Ws220bProtocolTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws220bWidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws220bRealTests.cpp Ws220bScreenTests.cpp) # Ws220bScreenTests: caída de la conexión con el botón pulsado
add_executable(backlinedsp-ws220b-capture Ws220bCapture.cpp)
target_link_libraries(backlinedsp-ws220b-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws220b-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-220 (b) ---

# --- WS-225 (a): bancos de seis faders en el Rack. Lógica pura (Ws225aTests: bancos, barra, geometría, actividad, marcas,
# preferencia), widgets sobre el Rack con MockEngine (Ws225aWidgetTests: toque con el orden real de eventos, «Todos»,
# persistencia, SHOW, punto de actividad, «Va a», misma tira en dos bancos) y capturas offscreen (backlinedsp-ws225a-capture) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws225aTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws225aWidgetTests.cpp)
# motor real en proceso con audio simulado (Ws225aRealTests)
target_sources(backlinedsp-appshell-tests PRIVATE Ws225aRealTests.cpp)
add_executable(backlinedsp-ws225a-capture Ws225aCapture.cpp)
target_link_libraries(backlinedsp-ws225a-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws225a-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-225 (a) ---

# --- WS-225 (b): vista general de medidores («Todos»). Lógica pura (Ws225bTests: fichas, retención de picos, textos, salto
# de banco, geometría), widgets sobre el Rack con MockEngine (Ws225bWidgetTests) y capturas offscreen (backlinedsp-ws225b-capture) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws225bTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws225bWidgetTests.cpp)
# el buzón de medidores no pierde el pico más alto (Ws225bProtocolTests) y motor real en proceso con audio simulado (Ws225bRealTests)
target_sources(backlinedsp-protocol-source-tests PRIVATE Ws225bProtocolTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws225bRealTests.cpp)
add_executable(backlinedsp-ws225b-capture Ws225bCapture.cpp)
target_link_libraries(backlinedsp-ws225b-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws225b-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-225 (b) ---

# --- WS-225 (a2): el nombre del canal es el botón de edición (sin botón de acceso rápido), bancos de cinco en Táctil estrecho
# y grupos con el mismo nombre. Lógica pura (Ws225a2Tests), widgets sobre el Rack con MockEngine (Ws225a2WidgetTests) y
# capturas offscreen de la cabecera (backlinedsp-ws225a2-capture) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws225a2Tests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws225a2WidgetTests.cpp)
add_executable(backlinedsp-ws225a2-capture Ws225a2Capture.cpp)
target_link_libraries(backlinedsp-ws225a2-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws225a2-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-225 (a2) ---

# --- WS-219 (c): retoques de la revisión v3. Lógica pura (Ws219cTests: hueco de los bordes, cifras de Táctil antes y después,
# texto de la franja de escucha), widgets (Ws219cWidgetTests: borde en reposo / encima / foco / arrastre, zona de agarre de
# 24 px, icono de auriculares, franja en la tira del Rack con captura comparada) y capturas offscreen (backlinedsp-ws219c-capture) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws219cTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws219cWidgetTests.cpp)
add_executable(backlinedsp-ws219c-capture Ws219cCapture.cpp)
target_link_libraries(backlinedsp-ws219c-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws219c-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-219 (c) ---

# --- WS-218: capturas offscreen de la guía de nodos (una imagen por ficha, usos e interconexiones) ---
add_executable(backlinedsp-ws218-capture Ws218Capture.cpp)
target_link_libraries(backlinedsp-ws218-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws218-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-218 ---

# --- WS-217: «Quitar envío» de un nodo Send propio y «Quitar unión» de una entrada. MockEngine como el motor real
# (Ws217Tests) y motor real en proceso (Ws217RealTests); capturas de los rótulos de cable con backlinedsp-ws217-capture ---
target_sources(backlinedsp-rack-tests PRIVATE Ws217Tests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws217RealTests.cpp)
add_executable(backlinedsp-ws217-capture Ws217Capture.cpp)
target_link_libraries(backlinedsp-ws217-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws217-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-217 ---

# --- WS-226: nodos de la Cadena (selector dentro del nodo), números de dB en los faders estrechos y canal sin plugins en la
# pantalla de plugin (geometría pura, widgets sin ventana y MockEngine) ---
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws226Tests.cpp)
add_executable(backlinedsp-ws226-capture Ws226Capture.cpp)
target_link_libraries(backlinedsp-ws226-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws226-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-226 ---

# --- WS-228: latencia del canal en la cabecera del nodo de salida de la Cadena (lógica, geometría y widgets con MockEngine) y
# capturas offscreen (backlinedsp-ws228-capture) ---
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws228Tests.cpp)
add_executable(backlinedsp-ws228-capture Ws228Capture.cpp)
target_link_libraries(backlinedsp-ws228-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws228-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-228 ---

# --- WS-229: (a) la biblioteca como lateral dentro de la pantalla de plugin (Ws229aWidgetTests sobre MockEngine, Ws229aRealTests
# sobre el motor real en proceso) y (c) «Escuchar entrada» / «Escuchar sin plugin» con un clic (Ws229cWidgetTests; el umbral de
# 0,5 s con un reloj inyectado) ---
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws229aWidgetTests.cpp Ws229cWidgetTests.cpp)
# --- WS-239: pantalla de plugin sin botón de ajuste ni avisos de confirmación redundantes ---
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws239WidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws229aRealTests.cpp)
add_executable(backlinedsp-ws229-capture Ws229Capture.cpp)
target_link_libraries(backlinedsp-ws229-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws229-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-229 ---
# --- WS-234: el ojo del Rack con dos plugins en un canal abre solo el editor del tocado (Ws234WidgetTests sobre MockEngine) ---
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws234WidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws234RealTests.cpp)
# --- fin WS-234 ---
# --- WS-235: seguimiento de WS-234 (Ws235WidgetTests sobre MockEngine; Ws235RealTests con ventana offscreen y motor real) ---
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws235WidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws235RealTests.cpp)
# --- fin WS-235 ---
# --- WS-198 (c1): propiedad del motor al salir (logica pura y motor real en proceso, sin lanzar nada), argumentos del motor
# (--ui-pid, --ui-relaunch=off) y el canario del manejador de std::terminate de la interfaz (proceso de consola sin ventana,
# SetErrorMode sin dialogos; escribe solo en una carpeta temporal). Ningun proceso real de la app. ---
add_executable(backlinedsp-terminate-canary Ws198cTerminateCanary.cpp "${CMAKE_CURRENT_SOURCE_DIR}/../src/UiCrashHandler.cpp")
target_include_directories(backlinedsp-terminate-canary PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../include")
target_compile_features(backlinedsp-terminate-canary PRIVATE cxx_std_20)
set_target_properties(backlinedsp-terminate-canary PROPERTIES FOLDER "tests")
if(MSVC)
    target_compile_options(backlinedsp-terminate-canary PRIVATE /W4 /permissive- /utf-8)
endif()
target_sources(backlinedsp-appshell-tests PRIVATE Ws198cTests.cpp Ws198cExitTests.cpp)
target_compile_definitions(backlinedsp-appshell-tests PRIVATE WS198_UI_STUB_EXE="$<TARGET_FILE:backlinedsp-ui-stub>") # senuelo de consola (core/tests): hace de motor en Ws198cExitTests
add_dependencies(backlinedsp-appshell-tests backlinedsp-ui-stub)
target_compile_definitions(backlinedsp-appshell-tests PRIVATE WS198C_TERMINATE_CANARY_EXE="$<TARGET_FILE:backlinedsp-terminate-canary>")
add_dependencies(backlinedsp-appshell-tests backlinedsp-terminate-canary)
# --- fin WS-198 (c1) ---

# --- WS-223 (a), adaptado en WS-253 (a): reparto de un texto en líneas (Ws223Tests); filas de la lista de avisos con textos largos
# sobre el NoticePanel, sin ventana (Ws223WidgetTests). Las cajas flotantes y su captura (backlinedsp-ws223-capture) se retiraron ---
target_sources(backlinedsp-rack-tests PRIVATE Ws223Tests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws223WidgetTests.cpp)
# (retirada en WS-253 a: la captura enseñaba las cajas flotantes que ya no existen; ver backlinedsp-ws253a-capture)
# --- fin WS-223 (a) ---

# --- WS-198 (c2): avisos V1–V4 de «cuando la interfaz se cierra sola». Lógica pura con el texto exacto (Ws198c2Tests), shell sobre
# MockEngine sin ventana (Ws198c2WidgetTests), motor real EN PROCESO con vigilante falso y lanzador inyectado, nunca la
# aplicación (Ws198c2RealTests) y capturas offscreen (la de las cajas flotantes, backlinedsp-ws198c2-capture, se retiró en WS-253 a) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws198c2Tests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws198c2WidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws198c2RealTests.cpp)
# (retirada en WS-253 a: la captura enseñaba las cajas flotantes que ya no existen; ver backlinedsp-ws253a-capture)
# --- fin WS-198 (c2) ---

# --- WS-223 (b y c): «uno a la vez» y resumen de la carga. Lógica pura del centro de avisos y del resumen (Ws223bTests), franja,
# lista de avisos y detalles sobre MockEngine sin ventana (Ws223bWidgetTests), motor real en proceso con una sesión que da varios
# avisos (Ws223bRealTests); la captura de la franja «uno a la vez» (backlinedsp-ws223bc-capture) se retiró en WS-253 a ---
target_sources(backlinedsp-rack-tests PRIVATE Ws223bTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws223bWidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws223bRealTests.cpp)
# (retirada en WS-253 a: la captura enseñaba las cajas flotantes que ya no existen; ver backlinedsp-ws253a-capture)
# --- fin WS-223 (b y c) ---

# --- WS-198 (c2, correcciones tras la QA): el reinicio del motor no corta audio que no debe. Shell sobre MockEngine (Ws198c2rWidgetTests:
# otra ventana, motor independiente, SHOW, cambios sin guardar, doble toque, cerrar durante el reinicio) y motor real en proceso con el
# lanzador inyectado (Ws198c2rRealTests: Kept, la sesión abierta, guardar antes de parar) ---
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws198c2rWidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws198c2rRealTests.cpp)
# --- fin WS-198 (c2r) ---

# --- WS-348 (clientes): session.new con el nombre en el idioma, «Canal N» como causa y forma many (motor real en proceso) ---
target_sources(backlinedsp-appshell-tests PRIVATE Ws348Tests.cpp)
# --- fin WS-348 ---

# (retirada en WS-253 a: la captura enseñaba las cajas flotantes que ya no existen; ver backlinedsp-ws253a-capture)

# --- WS-230 (d): marca «BACKLINE»+«DSP» de la barra, avisos de migración e importación y diálogos de sesión. Lógica pura
# (Ws230dTests), barra y shell sobre MockEngine sin ventana (Ws230dWidgetTests), motor real en proceso con migration.json y
# una sesión workstage.session (Ws230dRealTests) y capturas offscreen
# (backlinedsp-ws230d-capture) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws230dTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws230dWidgetTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws230dRealTests.cpp)
add_executable(backlinedsp-ws230d-capture Ws230dCapture.cpp)
target_link_libraries(backlinedsp-ws230d-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws230d-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws230d-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-230 (d) ---

# --- WS-190 (b): enchufe de la interfaz (ADR-0015, I1). Lógica de la paleta con entradas aportadas (Ws190bLogicTests, sin
# JUCE) y widgets sobre MockEngine con una extensión falsa en cada estado: pestaña, paleta, ayuda, `cutDetail`, Locked,
# readOnlyWhenLocked y Hidden (Ws190bWidgetTests, sin ventanas). Capturas offscreen del panel de cortes y la paleta, antes y
# después del enchufe, para compararlas píxel a píxel (backlinedsp-ws190b-capture) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws190bLogicTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws190bWidgetTests.cpp)
add_executable(backlinedsp-ws190b-capture Ws190bCapture.cpp)
target_link_libraries(backlinedsp-ws190b-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws190b-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws190b-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-190 (b) ---

# --- WS-353 (d): entradas de menú aportadas por una extensión (widgets sobre MockEngine, sin ventanas) ---
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws353dWidgetTests.cpp)

# --- WS-353 (c): contenedor de capas aportadas por extensiones (`openLayer`) y `goToChannel` (widgets sin ventanas) ---
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws353cLayerWidgetTests.cpp)

# --- WS-263: reparto del ancho de las pestañas del panel de cortes (rótulos enteros con tres pestañas) ---
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws263WidgetTests.cpp)
add_executable(backlinedsp-ws263-capture Ws263Capture.cpp)
target_link_libraries(backlinedsp-ws263-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws263-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-263 ---

# --- WS-269 (d2a): las extensiones siguen los cambios de la fuente y su disponibilidad se rehace en caliente; la paleta
# atenúa lo bloqueado; MockEngine con módulos del motor. Lógica y MockEngine sin JUCE (Ws269aLogicTests), widgets sin
# ventanas (Ws269aWidgetTests) y capturas offscreen (backlinedsp-ws269a-capture) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws269aLogicTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws269aWidgetTests.cpp)
add_executable(backlinedsp-ws269a-capture Ws269aCapture.cpp)
target_link_libraries(backlinedsp-ws269a-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws269a-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws269a-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-269 (d2a) ---

# --- WS-269 (d2b): lo que la ventana presta a las extensiones (avisos en la lista, reinicio del motor sin la pregunta,
# diálogo de archivo, secciones de Ajustes aportadas y el ciclo de vida de `refreshExtensions`): widgets sobre AppShell y
# MockEngine sin ventanas (Ws269bWidgetTests) y capturas offscreen (backlinedsp-ws269b-capture) ---
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws269bWidgetTests.cpp)
add_executable(backlinedsp-ws269b-capture Ws269bCapture.cpp)
target_link_libraries(backlinedsp-ws269b-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws269b-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws269b-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-269 (d2b) ---

# --- WS-252 (b): el bus de escucha en la interfaz (sin tocar componentes visuales): MockEngine (Ws252bMockTests), proyeccion
# del estado y fuente del protocolo contra un servidor de mentira (Ws252bProtocolTests) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws252bMockTests.cpp)
target_sources(backlinedsp-protocol-source-tests PRIVATE Ws252bProtocolTests.cpp)
# --- fin WS-252 (b) ---

# --- WS-249 (a): sesiones (nueva, abrir, guardar como, volver a lo guardado, recientes) en MockEngine y en la fuente del
# protocolo contra un servidor de mentira, sin ventanas ---
target_sources(backlinedsp-rack-tests PRIVATE Ws249aMockTests.cpp)
target_sources(backlinedsp-protocol-source-tests PRIVATE Ws249aProtocolTests.cpp)
target_sources(backlinedsp-appshell-tests PRIVATE Ws249aArgvTests.cpp) # WS-249 (a): --session con tildes
# --- fin WS-249 (a) ---

# --- WS-252 (c): el bus de escucha en la interfaz y el remoto. Lógica pura (Ws252cTests: disponibilidad, opciones de «Sale por»,
# textos, indicador de solo, reparto de la barra, política de SHOW, marca en el menú de patch), widgets sobre MockEngine sin
# ventana (Ws252cWidgetTests: bloque de Dispositivo, indicador de la barra a los anchos mínimos, aviso de solos quitados, ayuda),
# fuente del protocolo contra un servidor de mentira (Ws252cProtocolTests: SHOW, medidor `meters.listen`, avisos) y capturas
# offscreen (backlinedsp-ws252c-capture) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws252cTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws252cWidgetTests.cpp)
target_sources(backlinedsp-protocol-source-tests PRIVATE Ws252cProtocolTests.cpp)
add_executable(backlinedsp-ws252c-real-capture Ws252cRealCapture.cpp)
target_link_libraries(backlinedsp-ws252c-real-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws252c-real-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\""
    WS_FAKE_WORKER_EXE="$<TARGET_FILE:backlinedsp-scan-fake-worker>")
add_dependencies(backlinedsp-ws252c-real-capture backlinedsp-scan-fake-worker)
if(MSVC)
    target_compile_options(backlinedsp-ws252c-real-capture PRIVATE /W4 /permissive- /utf-8)
endif()
add_executable(backlinedsp-ws252c-capture Ws252cCapture.cpp)
target_link_libraries(backlinedsp-ws252c-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws252c-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws252c-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-252 (c) ---

# --- WS-253 (a): avisos menos intrusivos. Lógica pura (Ws253aTests: la lista de avisos, la línea de motivo, la tabla de
# canales y el reparto de la barra superior y de la franja de modos), widgets sobre MockEngine sin ventana (Ws253aWidgetTests)
# y capturas offscreen (backlinedsp-ws253a-capture) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws253aTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws253aWidgetTests.cpp)
add_executable(backlinedsp-ws253a-capture Ws253aCapture.cpp)
target_link_libraries(backlinedsp-ws253a-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws253a-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws253a-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-253 (a) ---

# --- WS-347: restos en español con la interfaz en inglés (nombres por defecto, literales sueltos, datos de los motores
# simulados). Lógica pura y un solo test de idioma (Ws347Tests) y capturas offscreen (backlinedsp-ws347-capture) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws347Tests.cpp)
add_executable(backlinedsp-ws347-capture Ws347Capture.cpp)
target_link_libraries(backlinedsp-ws347-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws347-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws347-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-347 ---

# --- WS-346: ayudas («?») en el catálogo i18n/help/ y UN solo test de idioma (inglés) ---
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws346Tests.cpp)
# --- fin WS-346 ---


# --- WS-253 (b): reclasificación de los avisos (tabla de códigos del motor, confirmaciones, línea de motivo, sucesos,
# medidor y etiqueta de la escucha) y capturas offscreen (backlinedsp-ws253b-capture) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws253bTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws253bWidgetTests.cpp)
add_executable(backlinedsp-ws253b-capture Ws253bCapture.cpp)
target_link_libraries(backlinedsp-ws253b-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws253b-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws253b-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-253 (b) ---

# --- WS-258: flecos visibles de los avisos tras la beta.27 (campana del indicador en reposo, ⊗ de la fila vigente,
# insignia corta de SHOW sólo con candado, cue de 4 cifras, suelo de los mínimos de ventana, carrera de `clearSession`) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws258Tests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws258WidgetTests.cpp)
# --- fin WS-258 ---

# --- WS-264 (c2): filas `plugin.exception` y `engine.internalError`, y la fila `plugin.loadFailed` que se apaga sola;
# capturas offscreen (backlinedsp-ws264c-capture) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws264cTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws264cWidgetTests.cpp)
add_executable(backlinedsp-ws264c-capture Ws264cCapture.cpp)
target_link_libraries(backlinedsp-ws264c-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws264c-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws264c-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-264 (c2) ---

# --- WS-257 (b): el sujeto de los avisos (`nodeId`/`channelId`) en el escritorio: claves por instancia, filas rojas que se
# apagan al quitar o sustituir el plugin o el canal, textos de `solo.cleared` por causa; la fuente del protocolo
# (Ws257bProtocolTests) y capturas offscreen (backlinedsp-ws257b-capture) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws257bTests.cpp)
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws257bWidgetTests.cpp)
target_sources(backlinedsp-protocol-source-tests PRIVATE Ws257bProtocolTests.cpp)
add_executable(backlinedsp-ws257b-capture Ws257bCapture.cpp)
target_link_libraries(backlinedsp-ws257b-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws257b-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws257b-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-257 (b) ---

# --- WS-249 (b): capturas de la barra de menús y de las sesiones sin ventana (no es un test: se lanza a mano) ---
add_executable(backlinedsp-ws249b-capture Ws249bCapture.cpp)
target_link_libraries(backlinedsp-ws249b-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws249b-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws249b-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-249 (b) ---

# --- WS-260 (e5): la interfaz habla con los modulos del motor (`engineModules()`, `sendExtensionCommand`): servidor de
# mentira, una ExtensionView en un Rack sin shell y la demostracion con el ejecutable de prueba del motor
# (backlinedsp-ws260-module-host, proceso hijo con timeout; datos en build/tmp-ws-260/e5, puerto 29965) ---
target_sources(backlinedsp-appshell-tests PRIVATE Ws260e5UiTests.cpp)
if(TARGET backlinedsp-ws260-module-host)
    target_compile_definitions(backlinedsp-appshell-tests PRIVATE
        WS260E5_MODULE_HOST_EXE="$<TARGET_FILE:backlinedsp-ws260-module-host>"
        WS260E5_TMP_DIR="${PROJECT_SOURCE_DIR}/build/tmp-ws-260/e5")
    add_dependencies(backlinedsp-appshell-tests backlinedsp-ws260-module-host)
endif()
# --- fin WS-260 (e5) ---

# --- WS-259 / ADR-0019: el listener de Catch2 vuelve a `es` antes de cada caso en los ejecutables de tests de Catch2 ---
target_sources(backlinedsp-rack-tests PRIVATE I18nResetTests.cpp Ws295Tests.cpp) # Ws295Tests: WS-295 (d), idioma inicial
foreach(_t backlinedsp-ui-tests backlinedsp-rack-tests backlinedsp-ui-widget-tests backlinedsp-protocol-source-tests
        backlinedsp-appshell-tests)
    target_link_libraries(${_t} PRIVATE backlinedsp-i18n-test-listener)
endforeach()
# --- fin WS-259 ---

# --- WS-292: nombres con tilde, «ñ», «ü» y «Ω» por el protocolo, la sesión guardada y lo que pinta la interfaz ---
target_sources(backlinedsp-appshell-tests PRIVATE Ws292Tests.cpp)
# --- fin WS-292 ---

# --- WS-292 (guardas de codificación sobre las fuentes; sin JUCE ni motor) ---
target_sources(backlinedsp-rack-tests PRIVATE Ws292LintTests.cpp)
target_sources(backlinedsp-rack-tests PRIVATE Ws297Tests.cpp) # WS-297 (c): números por idioma y guarda de i18n::tr
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws297TrTests.cpp Ws297WidgetTests.cpp) # WS-297 (c5): ui::tr; (c3): widgets
target_sources(backlinedsp-rack-tests PRIVATE Ws300Tests.cpp) # WS-300 (i1): textos del Rack y la vista general por clave
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws300WidgetTests.cpp) # WS-300 (i1): nombres accesibles de los widgets
target_sources(backlinedsp-rack-tests PRIVATE Ws299Tests.cpp) # WS-299 (h1): textos de la barra superior y del marco por clave
target_sources(backlinedsp-appshell-tests PRIVATE Ws299WidgetTests.cpp) # WS-299 (h1): nombres accesibles de la barra superior
target_sources(backlinedsp-rack-tests PRIVATE Ws301Tests.cpp) # WS-301 (j): textos de la Cadena por clave
target_sources(backlinedsp-rack-tests PRIVATE Ws306Tests.cpp) # WS-306 (h2): textos del resto del marco por clave
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws301WidgetTests.cpp) # WS-301 (j): nombres accesibles de los widgets de la Cadena
add_executable(backlinedsp-ws301-capture Ws301Capture.cpp) # WS-301 (j): las capturas de la Cadena con BACKLINEDSP_TEST_LANG (no es un test)
target_link_libraries(backlinedsp-ws301-capture PRIVATE backlinedsp-ui)
if(MSVC)
    target_compile_options(backlinedsp-ws301-capture PRIVATE /W4 /permissive- /utf-8)
endif()
target_sources(backlinedsp-rack-tests PRIVATE Ws334bTests.cpp) # WS-334 (1b, 2b): composeEngineText, planEngineAlert y errorTextOf con args
# WS-334 (2b): capturas offscreen de errores de órdenes compuestos con `error.args` (no es un test: se lanza a mano)
add_executable(backlinedsp-ws334e-capture Ws334eCapture.cpp)
target_link_libraries(backlinedsp-ws334e-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws334e-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws334e-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# WS-334 (3b): capturas offscreen de los textos libres del estado compuestos con su causa (no es un test: se lanza a mano)
add_executable(backlinedsp-ws334f-capture Ws334fCapture.cpp)
target_link_libraries(backlinedsp-ws334f-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws334f-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws334f-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# WS-334 (4c, escritorio): capturas offscreen de los textos con `args` y causas de la ronda 4ab (no es un test: se lanza a mano)
add_executable(backlinedsp-ws334l-capture Ws334lCapture.cpp)
target_link_libraries(backlinedsp-ws334l-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws334l-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws334l-capture PRIVATE /W4 /permissive- /utf-8)
endif()
target_sources(backlinedsp-rack-tests PRIVATE Ws305Tests.cpp) # WS-305 (k1): textos de la pantalla de plugin por clave
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws305WidgetTests.cpp) # WS-305 (k1): nombres accesibles de la pantalla de plugin
foreach(ws305_capture IN ITEMS Ws305Capture Ws305bCapture Ws305cCapture)
    string(TOLOWER "${ws305_capture}" ws305_name)
    string(REPLACE "capture" "-capture" ws305_name "${ws305_name}")
    add_executable(backlinedsp-${ws305_name} ${ws305_capture}.cpp) # WS-305 (k1): capturas de la pantalla de plugin con BACKLINEDSP_TEST_LANG (no es un test)
    target_link_libraries(backlinedsp-${ws305_name} PRIVATE backlinedsp-ui)
    target_compile_definitions(backlinedsp-${ws305_name} PRIVATE
        "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
    if(MSVC)
        target_compile_options(backlinedsp-${ws305_name} PRIVATE /W4 /permissive- /utf-8)
    endif()
endforeach()
target_sources(backlinedsp-rack-tests PRIVATE Ws309Tests.cpp) # WS-309 (i2): textos de la vista Canales y de «Quitar canal» por clave
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws309WidgetTests.cpp) # WS-309 (i2): nombres accesibles de la vista Canales
foreach(ws309_capture IN ITEMS Ws309Capture Ws309bCapture Ws309cCapture)
    string(TOLOWER "${ws309_capture}" ws309_name)
    string(REPLACE "capture" "-capture" ws309_name "${ws309_name}")
    add_executable(backlinedsp-${ws309_name} ${ws309_capture}.cpp) # WS-309 (i2): capturas de la vista Canales con BACKLINEDSP_TEST_LANG (no es un test)
    target_link_libraries(backlinedsp-${ws309_name} PRIVATE backlinedsp-ui)
    target_compile_definitions(backlinedsp-${ws309_name} PRIVATE
        "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
    if(MSVC)
        target_compile_options(backlinedsp-${ws309_name} PRIVATE /W4 /permissive- /utf-8)
    endif()
endforeach()
# --- fin WS-292 (guardas) ---
target_sources(backlinedsp-protocol-source-tests PRIVATE Ws302Tests.cpp) # WS-302: niveles fijos para capturas de test
target_sources(backlinedsp-rack-tests PRIVATE Ws310Tests.cpp) # WS-310 (l): textos de Cues y Mapping por clave
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws310WidgetTests.cpp) # WS-310 (l): nombres accesibles de Cues y Mapping
foreach(ws310_capture IN ITEMS Ws310Capture Ws310bCapture Ws310cCapture)
    string(TOLOWER "${ws310_capture}" ws310_name)
    string(REPLACE "capture" "-capture" ws310_name "${ws310_name}")
    add_executable(backlinedsp-${ws310_name} ${ws310_capture}.cpp) # WS-310 (l): capturas de Cues y Mapping con BACKLINEDSP_TEST_LANG (no es un test)
    target_link_libraries(backlinedsp-${ws310_name} PRIVATE backlinedsp-ui)
    target_compile_definitions(backlinedsp-${ws310_name} PRIVATE
        "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
    if(MSVC)
        target_compile_options(backlinedsp-${ws310_name} PRIVATE /W4 /permissive- /utf-8)
    endif()
endforeach()
target_sources(backlinedsp-rack-tests PRIVATE Ws312Tests.cpp) # WS-312 (m): textos de Ajustes, Dispositivo, cortes y tablet por clave
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws312WidgetTests.cpp) # WS-312 (m): nombres accesibles de Ajustes, Dispositivo, cortes y tablet
foreach(ws312_capture IN ITEMS Ws312Capture Ws312bCapture Ws312cCapture Ws312dCapture Ws312eCapture Ws312fCapture)
    string(TOLOWER "${ws312_capture}" ws312_name)
    string(REPLACE "capture" "-capture" ws312_name "${ws312_name}")
    add_executable(backlinedsp-${ws312_name} ${ws312_capture}.cpp) # WS-312 (m): capturas de Ajustes, Dispositivo, tablet y cortes con BACKLINEDSP_TEST_LANG (no es un test)
    target_link_libraries(backlinedsp-${ws312_name} PRIVATE backlinedsp-ui)
    target_compile_definitions(backlinedsp-${ws312_name} PRIVATE
        "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
    if(MSVC)
        target_compile_options(backlinedsp-${ws312_name} PRIVATE /W4 /permissive- /utf-8)
    endif()
endforeach()
target_sources(backlinedsp-rack-tests PRIVATE Ws314Tests.cpp) # WS-314 (k2 + i3): textos de la biblioteca y las plantillas por clave
target_sources(backlinedsp-ui-widget-tests PRIVATE Ws314WidgetTests.cpp) # WS-314 (k2 + i3): botones y nombres accesibles de la biblioteca
foreach(ws314_capture IN ITEMS Ws314Capture Ws314bCapture Ws314cCapture Ws314dCapture Ws314eCapture)
    string(TOLOWER "${ws314_capture}" ws314_name)
    string(REPLACE "capture" "-capture" ws314_name "${ws314_name}")
    add_executable(backlinedsp-${ws314_name} ${ws314_capture}.cpp) # WS-314 (k2 + i3): capturas de la biblioteca, plantillas y Ajustes › Plugins con BACKLINEDSP_TEST_LANG (no es un test)
    target_link_libraries(backlinedsp-${ws314_name} PRIVATE backlinedsp-ui)
    target_compile_definitions(backlinedsp-${ws314_name} PRIVATE
        "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
    if(MSVC)
        target_compile_options(backlinedsp-${ws314_name} PRIVATE /W4 /permissive- /utf-8)
    endif()
endforeach()
# --- WS-317: el hilo de red de ProtocolRackSource no compone texto (el contador de WS-313 se queda en 0) ---
target_sources(backlinedsp-protocol-source-tests PRIVATE Ws317Tests.cpp)
target_sources(backlinedsp-rack-tests PRIVATE Ws317LogicTests.cpp) # las líneas de snapshot idénticas a las de antes, en es y en
add_executable(backlinedsp-ws317-capture Ws317Capture.cpp) # capturas de la pantalla Snapshots con BACKLINEDSP_TEST_LANG (no es un test)
target_link_libraries(backlinedsp-ws317-capture PRIVATE backlinedsp-ui)
target_compile_definitions(backlinedsp-ws317-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws317-capture PRIVATE /W4 /permissive- /utf-8)
endif()
# --- fin WS-317 ---
target_sources(backlinedsp-rack-tests PRIVATE Ws321Tests.cpp) # WS-321: términos del glosario en inglés (G1 a G14) y «Exit» / «Quit BacklineDSP» por plataforma
target_sources(backlinedsp-rack-tests PRIVATE Ws327Tests.cpp) # WS-327: el nivel de escucha y el cero de la ganancia de entrada siguen el formato de números del idioma
target_sources(backlinedsp-rack-tests PRIVATE Ws322Tests.cpp) # WS-322: una muestra de los términos nuevos del español visible (interfaz, buffer, suma, Reemplazar, conexión, Sobrecarga de CPU)
