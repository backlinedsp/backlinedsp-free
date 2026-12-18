# backlinedsp-core: motor compartido (AGPLv3). Nunca incluye free/ ni el código de la edición de pago.
add_library(backlinedsp-core STATIC src/backlinedsp/core/Version.cpp)

# WS-015: módulo de sesión (sin JUCE). nlohmann/json es detalle de implementación: no se expone en cabeceras públicas.
target_sources(backlinedsp-core PRIVATE
    src/session/Ids.cpp
    src/session/BlobCodec.cpp
    src/session/PathRoots.cpp
    src/session/AtomicFile.cpp
    src/session/RenameRetry.cpp # WS-365
    src/session/SessionIo.cpp
    src/session/StripBridge.cpp
    src/session/PluginPlacement.cpp # WS-202
    src/session/RoutingControls.cpp # WS-164
    src/session/AutosaveService.cpp
    src/session/RecentSessions.cpp) # WS-249 (a)
target_link_libraries(backlinedsp-core PRIVATE nlohmann_json::nlohmann_json)
find_package(Threads REQUIRED)
target_link_libraries(backlinedsp-core PRIVATE Threads::Threads)
# fin WS-015
add_library(backlinedsp::core ALIAS backlinedsp-core)

# --- WS-016: límites de edición (core/src/edition) ---
target_sources(backlinedsp-core PRIVATE
    src/edition/ActiveSet.cpp
    src/edition/ModuleRegistry.cpp
    src/edition/LimitChecks.cpp)
if(MSVC)
    # Cadenas en español con tildes en los fuentes (UTF-8 sin BOM): sin /utf-8 MSVC las codifica con la página ANSI.
    target_compile_options(backlinedsp-core PRIVATE /utf-8)
endif()
# --- fin WS-016 ---

# --- WS-017: protocolo (ixwebsocket), módulo engine y backlinedsp-cli ---
# ixwebsocket y nlohmann/json son detalle de implementación (PRIVATE): las cabeceras públicas no los exponen.
target_sources(backlinedsp-core PRIVATE
    src/protocol/Codec.cpp
    src/protocol/Discovery.cpp
    src/protocol/DataMigration.cpp # WS-230 (b)
    src/protocol/Scratch.cpp # WS-278: carpeta de trabajo (BACKLINEDSP_SCRATCH_DIR)
    src/protocol/ProtocolServer.cpp
    src/protocol/EngineTexts.cpp # WS-334: textos y argumentos de avisos y errores del motor (R1 de 2a1: fuera de engine/)
    src/protocol/EngineClient.cpp
    src/engine/SessionEditor.cpp
    src/engine/RoutingEditor.cpp
    src/engine/RfxCommands.cpp # WS-038
    src/session/RfxChain.cpp   # WS-038
    src/engine/StateDocument.cpp
    src/engine/StatePublisher.cpp # WS-107: publicación incremental del estado
    src/engine/UiSupervisor.cpp # WS-198: política de supervisión de la interfaz
    src/engine/SystemProcess.cpp # WS-198 (b): valores por defecto, comando del relanzamiento
    src/engine/ProcessWatchWin.cpp # WS-198 (b): vigilante y lanzador en Windows (vacío en otros sistemas)
    src/engine/ProcessWatchPosix.cpp # WS-198 (b): vigilante y lanzador en macOS/Linux (vacío en Windows)
    src/engine/DiagnosticsReport.cpp # WS-051
    src/engine/AudioCommands.cpp # WS-022
    src/engine/NetworkInfo.cpp # WS-037
    src/engine/LiveDirtyWatch.cpp # WS-249 (a): dirty con carátula abierta, acotado
    src/engine/EngineImpl.cpp
    src/engine/EngineRoles.cpp
    src/engine/EngineRunner.cpp)
# WS-023: JUCE llega por la biblioteca única backlinedsp-juce (PRIVATE: las cabeceras públicas de core no exponen JUCE).
target_link_libraries(backlinedsp-core PRIVATE ixwebsocket backlinedsp-juce)

# --- WS-018: control externo (core/src/control): MIDI in con learn y OSC mínimo. JUCE (devices, juce_osc) sólo en los .cpp ---
target_sources(backlinedsp-core PRIVATE
    src/control/ControlJson.cpp
    src/control/ControlMap.cpp
    src/control/ControlRouter.cpp
    src/control/ControlService.cpp
    src/control/MidiInput.cpp
    src/control/Osc.cpp)
# --- fin WS-018 ---

# --- WS-056: audio real en el rol motor (AudioHost: dispositivo + grafo + plugins + editores) y dispositivo simulado ---
target_sources(backlinedsp-core PRIVATE
    src/engine/AudioHost.cpp
    src/engine/AudioState.cpp
    src/engine/XrunHistory.cpp # WS-153: historial de cortes de audio y registro en disco
    src/audio/SimulatedAudioEngine.cpp)
# --- fin WS-056 ---

# --- WS-252 (a): bus de escucha (disponibilidad, solapes y expansión del layout; funciones puras que usa AudioHost) ---
target_sources(backlinedsp-core PRIVATE src/engine/Listen.cpp)
# --- fin WS-252 (a) ---

# --- WS-242: AppKit del proceso motor en macOS (política accessory, Cmd+Q a la app, número de ventana del editor) ---
if(APPLE)
    target_sources(backlinedsp-core PRIVATE src/platform/MacWindowing.mm)
    set_source_files_properties(src/platform/MacWindowing.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
endif()
# --- fin WS-242 ---

# --- WS-159: muestreador de procesos del sistema (monitor de rendimiento; sólo informa) ---
target_sources(backlinedsp-core PRIVATE
    src/system/ProcessSampler.cpp
    src/system/SystemProcessSource.cpp)
# --- fin WS-159 ---

add_executable(backlinedsp-cli src/cli/main.cpp)
target_link_libraries(backlinedsp-cli PRIVATE backlinedsp-core nlohmann_json::nlohmann_json)
if(MSVC)
    target_compile_options(backlinedsp-cli PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(backlinedsp-cli PRIVATE -Wall -Wextra -Wpedantic)
endif()
# --- fin WS-017 ---

# Cabeceras públicas (WS-006): core/include/backlinedsp/<modulo>/*.h, namespace backlinedsp, sin JUCE. La lista la usa
# core/tests para comprobar que cada cabecera compila sola.
file(GLOB_RECURSE BACKLINEDSP_CORE_PUBLIC_HEADERS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/include/backlinedsp/*.h")
target_sources(backlinedsp-core PRIVATE ${BACKLINEDSP_CORE_PUBLIC_HEADERS})
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/include" PREFIX include FILES ${BACKLINEDSP_CORE_PUBLIC_HEADERS})

target_include_directories(backlinedsp-core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(backlinedsp-core PUBLIC cxx_std_20)
target_link_libraries(backlinedsp-core PUBLIC clap)
target_compile_definitions(backlinedsp-core PUBLIC BACKLINEDSP_VERSION_STRING="${BACKLINEDSP_VERSION_FULL}")

if(MSVC)
    target_compile_options(backlinedsp-core PRIVATE /W4 /permissive-)
else()
    target_compile_options(backlinedsp-core PRIVATE -Wall -Wextra -Wpedantic)
endif()

# --- WS-010: motor de audio (core/src/audio; puente JUCE privado) ---
add_subdirectory(src/audio)
# --- fin WS-010 ---

# --- WS-011: grafo de audio (core/src/graph; sin JUCE) ---
add_subdirectory(src/graph)
# --- fin WS-011 ---

# --- WS-012: hosting de plugins (core/src/plugins; puente JUCE privado vía backlinedsp-juce) ---
add_subdirectory(src/plugins)
# --- fin WS-012 ---

# --- WS-259 / ADR-0019: biblioteca de textos por clave estable (C++20 sin JUCE). Los catálogos de i18n/ se incrustan en el
# binario (cmake/BacklineDSPI18n.cmake); ninguna pantalla la usa todavía ---
include(BacklineDSPI18n)
add_library(backlinedsp-i18n STATIC src/i18n/I18n.cpp)
target_include_directories(backlinedsp-i18n PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_features(backlinedsp-i18n PUBLIC cxx_std_20)
target_link_libraries(backlinedsp-i18n PRIVATE nlohmann_json::nlohmann_json)
backlinedsp_embed_catalogs(backlinedsp-i18n core "${PROJECT_SOURCE_DIR}/i18n")
if(MSVC)
    target_compile_options(backlinedsp-i18n PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(backlinedsp-i18n PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_library(backlinedsp::i18n ALIAS backlinedsp-i18n)
if(BACKLINEDSP_BUILD_TESTS)
    # Listener de Catch2: vuelve a `es` (resetForTests) antes de cada caso. Biblioteca de interfaz: su fuente se compila
    # dentro de cada ejecutable de tests que la enlaza (una biblioteca estática perdería el registro del listener).
    add_library(backlinedsp-i18n-test-listener INTERFACE)
    target_sources(backlinedsp-i18n-test-listener INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/tests/support/I18nTestListener.cpp")
    target_link_libraries(backlinedsp-i18n-test-listener INTERFACE backlinedsp-i18n)
endif()
# --- fin WS-259 ---

if(BACKLINEDSP_BUILD_TESTS)
    add_subdirectory(tests)
endif()

# --- WS-030: sistema de diseño JUCE (backlinedsp-ui) ---
add_subdirectory(ui)
# --- fin WS-030 ---
