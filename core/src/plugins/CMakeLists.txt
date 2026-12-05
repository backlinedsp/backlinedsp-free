# WS-013 añade catálogo, escáner y proceso hijo (PluginCatalogImpl, PluginScannerImpl, ScanProtocol, ScanWorker).
# WS-012: hosting de plugins (core/src/plugins). Se compila dentro de backlinedsp-core. El puente JUCE (instancia,
# formatos VST3/AU y host de editores) usa backlinedsp-juce, enlazado en PRIVATE en core/CMakeLists.txt (WS-023), que ya
# trae juce_audio_processors con JUCE_PLUGINHOST_VST3=1 y JUCE_PLUGINHOST_AU=1. Las cabeceras públicas siguen sin JUCE.
set(BACKLINEDSP_PLUGINS_SOURCES
    # WS-014 b: interfaz común de instancias (listener unificado), ventana de editor común y órdenes editor.*.
    "${CMAKE_CURRENT_SOURCE_DIR}/EditorCommands.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/EditorWindow.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/HostedPluginInstance.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/JucePluginEditorHost.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/JucePluginFormats.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/JucePluginInstance.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/LatencyProbe.cpp" # WS-048 a
    "${CMAKE_CURRENT_SOURCE_DIR}/ParamProjection.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ParamStateTable.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/PluginCatalogImpl.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/PluginFormatRegistry.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/PluginScannerImpl.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ScanProtocol.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ScanWorker.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/PluginUid.cpp"
    # WS-086 b: miniaturas del editor (captura en main, JPEG y caché en un hilo de trabajo, cadencia).
    "${CMAKE_CURRENT_SOURCE_DIR}/EditorCapture.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ThumbnailScheduler.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ThumbnailStore.cpp"
    # WS-014: hosting CLAP propio sobre los headers MIT de clap (backlinedsp-core ya enlaza `clap` en PUBLIC).
    "${CMAKE_CURRENT_SOURCE_DIR}/clap/ClapEditorSurface.cpp" # WS-014 b: GUI (clap.gui)
    "${CMAKE_CURRENT_SOURCE_DIR}/clap/ClapLibrary.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/clap/ClapPluginFormat.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/clap/ClapPluginInstance.cpp")
file(GLOB BACKLINEDSP_PLUGINS_HEADERS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.h"
     "${CMAKE_CURRENT_SOURCE_DIR}/clap/*.h")

target_sources(backlinedsp-core PRIVATE ${BACKLINEDSP_PLUGINS_SOURCES} ${BACKLINEDSP_PLUGINS_HEADERS})
source_group("src/plugins" FILES ${BACKLINEDSP_PLUGINS_SOURCES} ${BACKLINEDSP_PLUGINS_HEADERS})

if(MSVC)
    set_source_files_properties(${BACKLINEDSP_PLUGINS_SOURCES} PROPERTIES COMPILE_OPTIONS "/utf-8")
endif()

# WS-014: carga de binarios CLAP. Windows: LoadLibraryW (kernel32); macOS: CFBundle (CoreFoundation, ya enlazado por
# JUCE); Linux: dlopen.
if(UNIX AND NOT APPLE)
    target_link_libraries(backlinedsp-core PRIVATE ${CMAKE_DL_LIBS})
endif()

# WS-243: captura del editor para su miniatura en macOS (AppKit y QuartzCore, que ya enlaza JUCE). Con ARC, como
# platform/MacWindowing.mm. La propiedad se fija en el directorio de backlinedsp-core, que es donde se compila.
if(APPLE)
    target_sources(backlinedsp-core PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/EditorCapture_mac.mm")
    set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/EditorCapture_mac.mm"
        DIRECTORY "${PROJECT_SOURCE_DIR}/core" "${CMAKE_CURRENT_SOURCE_DIR}"
        PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
endif()
