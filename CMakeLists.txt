cmake_minimum_required(VERSION 3.25)

project(BacklineDSP VERSION 0.10.0 LANGUAGES C CXX)

# Sufijo de prelanzamiento (semver): "beta.1" → 0.9.0-beta.1; vacío en una versión final. Free y Pro comparten número.
set(BACKLINEDSP_VERSION_SUFFIX "beta.31" CACHE STRING "Sufijo de prelanzamiento de la versión (vacío en una versión final)")
if(BACKLINEDSP_VERSION_SUFFIX STREQUAL "")
    set(BACKLINEDSP_VERSION_FULL "${PROJECT_VERSION}")
else()
    set(BACKLINEDSP_VERSION_FULL "${PROJECT_VERSION}-${BACKLINEDSP_VERSION_SUFFIX}")
endif()
message(STATUS "BacklineDSP ${BACKLINEDSP_VERSION_FULL}")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

option(BACKLINEDSP_BUILD_TESTS "Construir backlinedsp-tests y registrarlo en ctest" ON)
option(BACKLINEDSP_BUILD_TORTURE "Construir el plugin VST3 de tortura (WS-020, tools/torture-plugin) que usan los tests del host" ON)
option(BACKLINEDSP_BUILD_REMOTE_UI "Construir el remoto web (remote-ui/, WS-037): npm ci + npm run build y copiarlo junto al ejecutable. Necesita Node >= 22" OFF)
option(BACKLINEDSP_BUILD_SPIKES "Construir herramientas de spike (AudioPluginHost de JUCE y ws-spike-host, WS-003; ws-spike-ipc, WS-007)" OFF)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# Cableado opcional de otras ediciones (WS-284): opciones, parte 1. Si el archivo no existe (árbol público), no pasa nada.
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/internal/EditionsOptions.cmake" OPTIONAL)

# Dependencias con versión fija (JUCE, clap, Catch2). Ver cmake/BacklineDSPDependencies.cmake.
include(BacklineDSPDependencies)
# WS-023: única biblioteca JUCE del árbol (backlinedsp-juce). Todos los targets enlazan ésta y nunca juce::* directamente.
include(BacklineDSPJuce)
include(BacklineDSPTestPch) # WS-138: PCH sólo para tests
include(BacklineDSPTestTmp) # WS-250: temporales de los tests dentro del repositorio

if(BACKLINEDSP_BUILD_TESTS)
    enable_testing()
endif()

# WS-020: plugin de tortura. Va antes de core/ para que core/tests/CMakeLists.txt vea el target.
if(BACKLINEDSP_BUILD_TORTURE AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tools/torture-plugin/CMakeLists.txt")
    add_subdirectory(tools/torture-plugin)
endif()

add_subdirectory(core)
add_subdirectory(free)
if(BACKLINEDSP_BUILD_REMOTE_UI)
    add_subdirectory(remote-ui) # WS-037
endif()

# WS-041: target package-free (zip portable + instalador); usa tools/package.sh. Ver cmake/BacklineDSPPackaging.cmake.
include(BacklineDSPPackaging)
backlinedsp_add_package_target()

# Cableado opcional de otras ediciones (WS-284): targets, parte 2.
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/internal/EditionsTargets.cmake" OPTIONAL)

# Spikes: nunca en el build por defecto. Ver tools/spike-host/CMakeLists.txt.
if(BACKLINEDSP_BUILD_SPIKES)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tools/spike-host/CMakeLists.txt")
        add_subdirectory(tools/spike-host)
        # WS-007: motor + UI por WebSocket. Trae ixwebsocket sólo para este target (tools/spike-ipc/CMakeLists.txt).
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tools/spike-ipc/CMakeLists.txt")
            add_subdirectory(tools/spike-ipc)
        endif()
    else()
        message(WARNING "BACKLINEDSP_BUILD_SPIKES=ON pero no existe tools/spike-host/ (WS-003): se ignora")
    endif()
endif()
