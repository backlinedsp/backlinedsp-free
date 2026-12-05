# WS-023: biblioteca única de JUCE para todo el árbol.
#
# Antes cada target (backlinedsp-core, backlinedsp-ui, backlinedsp-free...) enlazaba los módulos de JUCE. Los módulos de JUCE
# son bibliotecas INTERFACE cuyas fuentes (.cpp/.mm) se compilan DENTRO de cada target que los enlaza (y, si se enlazan
# en PUBLIC, también dentro de sus dependientes): varias copias de JUCE en un mismo ejecutable (riesgo de ODR/LNK2005)
# y unos 36 MB extra por biblioteca estática.
#
# Ahora hay un solo target, `backlinedsp-juce` (STATIC), que:
#   - enlaza los módulos en PRIVATE: sus fuentes se compilan una sola vez, aquí;
#   - re-exporta en PUBLIC sólo los requisitos de uso de los módulos (directorio de módulos, JUCE_MODULE_AVAILABLE_*,
#     definiciones estándar) y la configuración común (JUCE_WEB_BROWSER=0, JUCE_USE_CURL=0...), sin sus fuentes;
#   - lleva todas las definiciones JUCE en un único sitio, así que no pueden divergir entre targets.
# `backlinedsp-core` (y `backlinedsp-ui`, free, pro, tests y spikes) enlazan `backlinedsp-juce` y nunca `juce::*` directamente.
# Las dependencias estáticas PRIVATE de backlinedsp-juce (frameworks, ws2_32, etc.) llegan al enlace final por sí solas.
#
# JUCE_ASIO (ASIO SDK bajo GPLv3 incluido en JUCE 8): sólo en Free. Como la biblioteca es única por árbol de build, ASIO
# se decide por árbol con BACKLINEDSP_JUCE_ASIO:
#   - árbol sólo Free (preset win-msvc): ASIO=1.
#   - árbol con otra edición: ASIO se puede desactivar por configuración (-DBACKLINEDSP_JUCE_ASIO=OFF o el valor por
#     defecto BACKLINEDSP_JUCE_ASIO_DEFAULT que fije el cableado de esa edición). Los instaladores de Free se generan
#     siempre desde un árbol sin esa edición.

if(NOT DEFINED juce_SOURCE_DIR)
    message(FATAL_ERROR "BacklineDSPJuce.cmake necesita JUCE de cmake/BacklineDSPDependencies.cmake")
endif()

if(WIN32)
    set(_ws_asio_default ON)
    if(DEFINED BACKLINEDSP_JUCE_ASIO_DEFAULT) # lo fija, si existe, el cableado de otra edición antes de este archivo
        set(_ws_asio_default ${BACKLINEDSP_JUCE_ASIO_DEFAULT})
    endif()
    option(BACKLINEDSP_JUCE_ASIO "Compila ASIO (SDK GPLv3 de JUCE) en backlinedsp-juce; por defecto ON salvo que otra edición lo desactive" ${_ws_asio_default})
    if(BACKLINEDSP_JUCE_ASIO)
        set(BACKLINEDSP_JUCE_ASIO_VALUE 1)
    else()
        set(BACKLINEDSP_JUCE_ASIO_VALUE 0)
    endif()
else()
    set(BACKLINEDSP_JUCE_ASIO_VALUE 0) # ASIO sólo existe en Windows
endif()
message(STATUS "backlinedsp-juce: JUCE_ASIO=${BACKLINEDSP_JUCE_ASIO_VALUE}")

# Módulos necesarios hoy: motor de audio (devices/basics), UI (gui_basics/graphics/data_structures/events), alojamiento de
# plugins (audio_processors y su dependencia headless/gui_extra, WS-012), control externo por OSC (juce_osc, WS-018) y los spikes (audio_utils). audio_formats lo exige audio_utils.
set(BACKLINEDSP_JUCE_MODULES
    juce_core
    juce_events
    juce_osc
    juce_data_structures
    juce_graphics
    juce_gui_basics
    juce_audio_basics
    juce_audio_devices
    juce_audio_formats
    juce_audio_processors_headless
    juce_gui_extra
    juce_audio_processors
    juce_audio_utils)

add_library(backlinedsp-juce STATIC "${CMAKE_CURRENT_LIST_DIR}/BacklineDSPJuceAnchor.cpp")
add_library(backlinedsp::juce ALIAS backlinedsp-juce)

foreach(_module IN LISTS BACKLINEDSP_JUCE_MODULES)
    target_link_libraries(backlinedsp-juce PRIVATE ${_module})
    # Requisitos de uso (sin fuentes) de cada módulo, re-exportados a los consumidores.
    target_include_directories(backlinedsp-juce SYSTEM PUBLIC "$<TARGET_PROPERTY:${_module},INTERFACE_INCLUDE_DIRECTORIES>")
    target_compile_definitions(backlinedsp-juce PUBLIC "$<TARGET_PROPERTY:${_module},INTERFACE_COMPILE_DEFINITIONS>")
endforeach()

# Configuración común (la misma para el código de JUCE y para quien incluya sus cabeceras: evita ODR por macros).
target_compile_definitions(backlinedsp-juce PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    # runDispatchLoopUntil (ScopedJuceRuntime, tests y herramientas de consola) y bucles modales de los spikes.
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_ASIO=${BACKLINEDSP_JUCE_ASIO_VALUE}
    # Alojamiento de plugins: VST3 en todas las plataformas, AU en macOS (JUCE lo ignora donde no existe). CLAP va aparte.
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_AU=1
    JUCE_PLUGINHOST_LV2=0
    JUCE_PLUGINHOST_LADSPA=0
    JUCE_PLUGINHOST_VST=0
    JUCE_PLUGINHOST_ARA=0)
target_compile_features(backlinedsp-juce PUBLIC cxx_std_20)

target_link_libraries(backlinedsp-juce PRIVATE
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)
if(MSVC)
    target_compile_options(backlinedsp-juce PRIVATE /utf-8)
endif()
if(WIN32)
    target_link_libraries(backlinedsp-juce PUBLIC psapi) # RAM de proceso en los spikes (GetProcessMemoryInfo)
endif()
set_target_properties(backlinedsp-juce PROPERTIES FOLDER "third-party")
