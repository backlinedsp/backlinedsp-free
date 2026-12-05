# Dependencias de terceros. Todas llegan por FetchContent con tag fijo; nunca "latest" ni ramas.
# Al cambiar una versión, anotarlo en el documento de decisiones tecnológicas y en un ADR.
include(FetchContent)

# --- JUCE 8 (incluye el SDK de VST3) -------------------------------------------------------------
set(BACKLINEDSP_JUCE_TAG "8.0.16-security" CACHE STRING "Tag fijo de JUCE")
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG ${BACKLINEDSP_JUCE_TAG}
    GIT_SHALLOW ON)

# --- CLAP (sólo headers) -------------------------------------------------------------------------
set(BACKLINEDSP_CLAP_TAG "1.2.10" CACHE STRING "Tag fijo de free-audio/clap")
FetchContent_Declare(
    clap
    GIT_REPOSITORY https://github.com/free-audio/clap.git
    GIT_TAG ${BACKLINEDSP_CLAP_TAG}
    GIT_SHALLOW ON)

FetchContent_MakeAvailable(JUCE clap)

# --- WS-015: nlohmann/json (MIT, sólo headers; sesión .wstage, ADR-0004) -------------------------
set(BACKLINEDSP_NLOHMANN_JSON_TAG "v3.12.0" CACHE STRING "Tag fijo de nlohmann/json")
set(JSON_BuildTests OFF CACHE INTERNAL "")
set(JSON_Install OFF CACHE INTERNAL "")
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG ${BACKLINEDSP_NLOHMANN_JSON_TAG}
    GIT_SHALLOW ON)
FetchContent_MakeAvailable(nlohmann_json)
# --- fin WS-015 -----------------------------------------------------------------------------------

# --- WS-017: ixwebsocket (BSD-3; servidor WebSocket + HTTP del protocolo, ADR-0003) ----------------
# v12.1.0 = commit bf7ad53c (SPIKE-ipc). Sin TLS (sólo localhost hasta WS-037) y sin zlib (mensajes pequeños: no hay
# permessage-deflate; USE_ZLIB viene activado por defecto y rompe la configuración en Windows sin zlib). Las opciones
# se fijan como variables de función para no filtrarse al resto de dependencias.
set(BACKLINEDSP_IXWEBSOCKET_TAG "v12.1.0" CACHE STRING "Tag fijo de machinezone/IXWebSocket")

# WS-179 (c) ronda 3: parche de ixwebsocket 12.1.0 en Windows (el servidor dejaba de leer a un cliente).
# El servidor envía en modo bloqueante: si el socket se llena, el hilo que envía (el escritor de cada cliente, en
# ProtocolServer.cpp) espera a poder escribir con Socket::isReadyToWrite(), que en Windows hace WSAEventSelect sobre el
# mismo socket en el que el hilo de red de ixwebsocket espera para leer. WSAEventSelect es una sola asociación por
# socket (la última gana y, al acabar, se deshace), así que el hilo de red se quedaba esperando sin tiempo máximo un
# evento que ya no recibía nada: el servidor no leía a ese cliente (un `panic.set` incluido) hasta el siguiente atasco.
# Arreglo: en Windows isReadyToWrite() espera con select() y sin la interrupción, el camino que ixwebsocket ya usa al
# conectar (SocketConnect), y el único que asocia el socket es su hilo de red. Se compila una copia parcheada de
# IXSocket.cpp en el árbol de build; las fuentes descargadas no se tocan. Si el texto no aparece (otro tag), la
# configuración falla: revisar el parche. Test: `ws179 server: a client whose socket congested...`.
function(backlinedsp_patch_ixwebsocket source_dir)
    if(NOT WIN32)
        return()
    endif()
    set(original "${source_dir}/ixwebsocket/IXSocket.cpp")
    file(READ "${original}" text)
    string(FIND "${text}" "PollResultType Socket::isReadyToWrite(int timeoutMs)" function_at)
    if(function_at EQUAL -1)
        message(FATAL_ERROR "WS-179: no se encuentra Socket::isReadyToWrite en ${original}; revisar el parche")
    endif()
    # La llamada a poll() que se cambia es la del cuerpo de isReadyToWrite (antes de la función siguiente).
    string(SUBSTRING "${text}" ${function_at} -1 tail)
    set(call "poll(readyToRead, timeoutMs, _sockfd, _selectInterrupt);")
    string(FIND "${tail}" "${call}" call_at)
    string(FIND "${tail}" "    bool Socket::" next_function_at)
    if(call_at EQUAL -1 OR (NOT next_function_at EQUAL -1 AND call_at GREATER next_function_at))
        message(FATAL_ERROR "WS-179: Socket::isReadyToWrite de ${original} ya no es la de 12.1.0; revisar el parche")
    endif()
    math(EXPR call_end "${function_at} + ${call_at}")
    string(SUBSTRING "${text}" 0 ${call_end} head)
    string(LENGTH "${call}" call_length)
    math(EXPR rest_at "${call_end} + ${call_length}")
    string(SUBSTRING "${text}" ${rest_at} -1 rest)
    set(patched_call "poll(readyToRead, timeoutMs, _sockfd, nullptr); // WS-179: ver cmake/BacklineDSPDependencies.cmake")
    set(patched_dir "${CMAKE_BINARY_DIR}/ws-patches/ixwebsocket")
    file(WRITE "${patched_dir}/IXSocket.cpp.new" "${head}${patched_call}${rest}")
    file(COPY_FILE "${patched_dir}/IXSocket.cpp.new" "${patched_dir}/IXSocket.cpp" ONLY_IF_DIFFERENT)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${original}")
    set_source_files_properties("${original}" TARGET_DIRECTORY ixwebsocket PROPERTIES HEADER_FILE_ONLY ON)
    target_sources(ixwebsocket PRIVATE "${patched_dir}/IXSocket.cpp")
    target_include_directories(ixwebsocket PRIVATE "${source_dir}/ixwebsocket")
endfunction()

function(backlinedsp_fetch_ixwebsocket)
    set(USE_TLS OFF)
    set(USE_ZLIB OFF)
    set(BUILD_DEMO OFF)
    set(IXWEBSOCKET_INSTALL OFF)
    set(BUILD_SHARED_LIBS OFF)
    FetchContent_Declare(
        ixwebsocket
        GIT_REPOSITORY https://github.com/machinezone/IXWebSocket.git
        GIT_TAG ${BACKLINEDSP_IXWEBSOCKET_TAG}
        GIT_SHALLOW ON
        SYSTEM)
    FetchContent_MakeAvailable(ixwebsocket)
    backlinedsp_patch_ixwebsocket("${ixwebsocket_SOURCE_DIR}") # WS-179 (c) ronda 3
endfunction()
backlinedsp_fetch_ixwebsocket()
# --- fin WS-017 -------------------------------------------------------------------------------------

# --- Catch2 v3 (sólo si se construyen los tests) -------------------------------------------------
if(BACKLINEDSP_BUILD_TESTS)
    set(BACKLINEDSP_CATCH2_TAG "v3.16.1" CACHE STRING "Tag fijo de Catch2")
    FetchContent_Declare(
        Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG ${BACKLINEDSP_CATCH2_TAG}
        GIT_SHALLOW ON)
    FetchContent_MakeAvailable(Catch2)
    list(APPEND CMAKE_MODULE_PATH "${catch2_SOURCE_DIR}/extras")
endif()
